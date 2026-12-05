#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Post-quantum (P2MR) payments and spends under Pepecoin's own fee and dust policy.

The other post-quantum tests run with the Bitcoin-scale policy the framework writes (see
initialize_datadir). Here those settings are removed, so the node uses Pepecoin's defaults (relay fee
0.001 PEPE/kB, wallet fee 0.01 PEPE/kB, soft dust limit 0.01 PEPE, hard dust limit 0.001 PEPE), as in
feature_pepecoin_policy.py. A P2MR spend is about 2,000 virtual bytes per input, so its fee is about
0.02 PEPE per input at the wallet's default rate."""

import os
from decimal import Decimal

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_greater_than, assert_greater_than_or_equal, assert_raises_rpc_error

PQ_HEIGHT = 300
P2MR_PREFIX = "rpep1z"
SLHDSA_SIG_SIZE = 7856
POLICY_KEYS = ("minrelaytxfee", "incrementalrelayfee", "blockmintxfee", "mintxfee", "maxtxfee", "dustlimit", "harddustlimit", "fallbackfee")


class PQPepecoinPolicyTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-pqheight=%d" % PQ_HEIGHT, "-pqphaseadelay=1000", "-pqecoffdelay=2000"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def setup_network(self):
        # Drop the Bitcoin-scale policy the framework writes, so the node uses Pepecoin's defaults.
        conf = os.path.join(self.options.tmpdir, "node0", "pepecoin.conf")
        with open(conf, encoding="utf8") as f:
            lines = [l for l in f if l.split("=")[0] not in POLICY_KEYS]
        with open(conf, "w", encoding="utf8") as f:
            f.writelines(lines)
        self.setup_nodes()

    def fee_rate(self, txid):
        entry = self.nodes[0].getmempoolentry(txid)
        return entry["fees"]["base"] * 1000 / entry["vsize"], entry

    def run_test(self):
        node = self.nodes[0]
        info = node.getnetworkinfo()
        assert_equal(info["relayfee"], Decimal("0.001"))

        legacy = node.getnewaddress()
        node.generatetoaddress(PQ_HEIGHT - 1, legacy)

        self.log.info("Paying a P2MR address at the default wallet fee")
        pq = node.getnewaddress()
        assert pq.startswith(P2MR_PREFIX)
        txid = node.sendtoaddress(pq, 10)
        rate, _ = self.fee_rate(txid)
        assert_greater_than_or_equal(rate, Decimal("0.01"))
        node.generatetoaddress(1, legacy)

        self.log.info("Payments to a P2MR address below the soft dust limit are refused, as for classical ones")
        assert_raises_rpc_error(-6, "Transaction amount too small", node.sendtoaddress, node.getnewaddress(), Decimal("0.005"))

        self.log.info("Spending a P2MR coin: about 2 kvB, at least 0.01 PEPE/kB, change to P2MR above the dust limit")
        utxo = next(u for u in node.listunspent() if u["txid"] == txid and u["address"].startswith(P2MR_PREFIX))
        dest = node.getnewaddress()
        psbt = node.walletcreatefundedpsbt([{"txid": utxo["txid"], "vout": utxo["vout"]}], [{dest: 4}], 0, {"add_inputs": False})["psbt"]
        signed = node.walletprocesspsbt(psbt)
        assert signed["complete"], signed
        final = node.finalizepsbt(signed["psbt"])
        assert final["complete"], final
        decoded = node.decoderawtransaction(final["hex"])
        assert_equal(len(bytes.fromhex(decoded["vin"][0]["txinwitness"][0])), SLHDSA_SIG_SIZE)
        for vout in decoded["vout"]:
            assert vout["scriptPubKey"]["type"] == "witness_v2_p2mr", vout
            assert_greater_than_or_equal(vout["value"], Decimal("0.01"))
        res = node.testmempoolaccept([final["hex"]])[0]
        assert res["allowed"], res
        spend = node.sendrawtransaction(final["hex"])
        rate, entry = self.fee_rate(spend)
        assert_greater_than(entry["vsize"], 2000)
        assert_greater_than_or_equal(rate, Decimal("0.01"))
        assert_greater_than_or_equal(entry["fees"]["base"], Decimal("0.02"))
        node.generatetoaddress(1, legacy)
        assert_equal(node.gettransaction(spend)["confirmations"], 1)

        self.log.info("sendtoaddress from P2MR coins only (classical coins locked)")
        node.lockunspent(False, [{"txid": u["txid"], "vout": u["vout"]} for u in node.listunspent() if not u["address"].startswith(P2MR_PREFIX)])
        send = node.sendtoaddress(node.getnewaddress(), 1)
        rate, entry = self.fee_rate(send)
        assert_greater_than_or_equal(rate, Decimal("0.01"))
        node.generatetoaddress(1, legacy)
        assert_equal(node.gettransaction(send)["confirmations"], 1)


if __name__ == "__main__":
    PQPepecoinPolicyTest().main()
