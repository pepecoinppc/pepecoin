#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Pending wallet transactions go back into the mempool right after a post-quantum stage boundary.

The node empties its mempool when the next block starts a stage (PQHeight, Phase A, the switch-off) and
when a block is disconnected back over one. The wallet must submit its pending transactions again at once
(the periodic rebroadcast comes only every 12 to 36 hours): a migration sent just before Phase A must not
wait in the wallet, shown as done, while the switch-off approaches.
"""
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal

PQ_HEIGHT = 300
PHASE_A = 305
EC_OFF = 312


class PQResendTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-pqheight=%d" % PQ_HEIGHT, "-pqphaseadelay=%d" % (PHASE_A - PQ_HEIGHT),
                            "-pqecoffdelay=%d" % (EC_OFF - PQ_HEIGHT), "-pqkeypool=4"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def empty_block_then_back(self, node, txid, mine_to):
        """Mine an empty block whose successor starts a stage: the mempool is emptied, the wallet resubmits."""
        assert txid in node.getrawmempool()
        node.generateblock(mine_to, [])
        self.wait_until(lambda: txid in node.getrawmempool())
        assert_equal(self.w.gettransaction(txid)["confirmations"], 0)
        assert not any(d.get("abandoned") for d in self.w.gettransaction(txid)["details"])

    def run_test(self):
        node = self.nodes[0]
        self.w = node.get_wallet_rpc(self.default_wallet_name)
        legacy = self.w.getnewaddress("", "legacy")
        node.generatetoaddress(PQ_HEIGHT - 3, legacy)
        # A payer whose coins are not coinbases: a disconnect can make a coinbase immature again, and a
        # payment from it then rightly cannot come back.
        node.createwallet(wallet_name="payer")
        payer = node.get_wallet_rpc("payer")
        self.w.sendtoaddress(payer.getnewaddress("", "legacy"), 1000)
        node.generatetoaddress(1, legacy)  # 298: the next block is 299

        self.log.info("Activation: a classical payment pending at the boundary is back in the mempool")
        txid = self.w.sendtoaddress(self.w.getnewaddress("", "legacy"), 1)
        with node.assert_debug_log(["Post-quantum stage boundary at height 300"]):
            self.empty_block_then_back(node, txid, legacy)  # block 299
        node.generatetoaddress(1, legacy)  # 300
        assert txid not in node.getrawmempool()

        self.log.info("Phase A: a migration to a post-quantum address pending at the boundary is back")
        node.generatetoaddress(PHASE_A - 2 - node.getblockcount(), legacy)  # 303
        p2mr = self.w.getnewaddress()
        assert p2mr.startswith("rpep1z")
        txid = self.w.sendtoaddress(p2mr, 50)
        self.empty_block_then_back(node, txid, p2mr)  # block 304, the next one is Phase A
        node.generatetoaddress(1, p2mr)  # 305
        assert_equal(self.w.gettransaction(txid)["confirmations"], 1)

        self.log.info("A disconnect back over the boundary: the pending payment is back again")
        # Lock time 0: the wallet's usual lock time (the tip height) would rightly drop the payment when the
        # tip goes back.
        raw = node.createrawtransaction([], [{self.w.getnewaddress(): 5}], 0)
        signed = payer.signrawtransactionwithwallet(payer.fundrawtransaction(raw)["hex"])["hex"]
        txid = node.sendrawtransaction(signed)
        tip = node.getbestblockhash()
        assert txid in node.getrawmempool()
        # Disconnecting block PHASE_A - 1 changes the rules of the next block back to those before Phase A:
        # the mempool is emptied, and the payment (valid under both) is submitted again.
        with node.assert_debug_log(["Post-quantum stage boundary at height %d" % PHASE_A]):
            node.invalidateblock(node.getblockhash(PHASE_A - 1))
        self.wait_until(lambda: txid in node.getrawmempool())
        node.reconsiderblock(tip)

        self.log.info("Switch-off: a post-quantum payment pending at the boundary is back")
        node.generatetoaddress(EC_OFF - 2 - node.getblockcount(), p2mr)  # 310
        txid = self.w.sendtoaddress(self.w.getnewaddress(), 2)
        self.empty_block_then_back(node, txid, p2mr)  # block 311, the next one is the switch-off
        node.generatetoaddress(1, p2mr)
        assert_equal(self.w.gettransaction(txid)["confirmations"], 1)


if __name__ == '__main__':
    PQResendTest().main()
