#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Pepecoin: the node's default fee and dust policy, and the behaviour where segwit never activates.

The other functional tests run with Bitcoin's fee scale (see initialize_datadir). This test removes those
settings and checks Pepecoin v1.1.0's defaults: relay fee 0.001 PEP/kB, incremental fee 0.0001 PEP/kB,
soft dust limit 0.01 PEP (each output below it adds 0.01 PEP to the fee), hard dust limit 0.001 PEP,
wallet minimum and fallback fee 0.01 PEP/kB. With -segwitheight=-1, as on Pepecoin mainnet and testnet,
the wallet makes only legacy addresses and getblocktemplate does not ask for the segwit rule."""

import os
from decimal import Decimal

from test_framework.messages import CTransaction, CTxInWitness, FromHex
from test_framework.script import hash160
from test_framework.test_framework import BitcoinTestFramework
from test_framework.test_node import ErrorMatch
from test_framework.util import assert_equal, assert_raises_rpc_error, assert_greater_than_or_equal

POLICY_KEYS = ("minrelaytxfee", "incrementalrelayfee", "blockmintxfee", "mintxfee", "maxtxfee", "dustlimit", "harddustlimit", "fallbackfee")


class PepecoinPolicyTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 3
        self.extra_args = [[], ["-segwitheight=-1"], ["-segwitheight=-1"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def setup_network(self):
        # Drop the Bitcoin-scale policy the framework writes, so the nodes use Pepecoin's defaults.
        for i in range(self.num_nodes):
            conf = os.path.join(self.options.tmpdir, "node%d" % i, "pepecoin.conf")
            with open(conf, encoding="utf8") as f:
                lines = [l for l in f if l.split("=")[0] not in POLICY_KEYS]
            with open(conf, "w", encoding="utf8") as f:
                f.writelines(lines)
        self.setup_nodes()
        # node1 and node2 run without segwit, as Pepecoin mainnet; node0 has regtest's segwit.
        self.connect_nodes(1, 2)

    def run_test(self):
        node = self.nodes[0]
        node.generate(260)

        self.log.info("default relay fees")
        info = node.getnetworkinfo()
        assert_equal(info['relayfee'], Decimal("0.001"))
        assert_equal(info['incrementalfee'], Decimal("0.0001"))

        self.log.info("the wallet pays at least 0.01 PEP/kB with no fee estimate")
        txid = node.sendtoaddress(node.getnewaddress(), 10)
        entry = node.getmempoolentry(txid)
        assert_greater_than_or_equal(entry['fees']['base'] * 1000 / entry['vsize'], Decimal("0.01"))

        self.log.info("the wallet refuses payments below the soft dust limit, as v1.1.0")
        dest = node.getnewaddress()
        assert_raises_rpc_error(-6, "Transaction amount too small", node.sendtoaddress, dest, Decimal("0.005"))
        assert_raises_rpc_error(-4, "Transaction amount too small", node.fundrawtransaction,
                                node.createrawtransaction([], [{dest: Decimal("0.005")}]))
        assert_raises_rpc_error(-4, "Transaction amount too small", node.walletcreatefundedpsbt, [], [{dest: Decimal("0.005")}])
        # Subtracting the fee may take a payment below the limit: refused cleanly, not an internal error.
        assert_raises_rpc_error(-6, "too small to send after the fee has been deducted",
                                node.sendtoaddress, dest, Decimal("0.0105"), "", "", True)
        assert_raises_rpc_error(-6, "too small to send after the fee has been deducted",
                                node.sendmany, "", {dest: Decimal("0.0105"), node.getnewaddress(): 1}, 0, "", [dest])
        txid = node.sendtoaddress(dest, Decimal("0.5"), "", "", True)
        assert txid in node.getrawmempool()
        # Change never ends below the soft dust limit.
        for i in range(5):
            tx = node.getrawtransaction(node.sendtoaddress(node.getnewaddress(), Decimal("0.03") + Decimal(i) / 1000), 1)
            for vout in tx['vout']:
                assert_greater_than_or_equal(vout['value'], Decimal("0.01"))

        self.log.info("sendrawtransaction allows ordinary Pepecoin fees (default maxfeerate 100 PEP/kB)")
        utxo = [u for u in node.listunspent() if u['amount'] > 100][0]
        raw = node.createrawtransaction([{"txid": utxo['txid'], "vout": utxo['vout']}],
                                        [{node.getnewaddress("", "legacy"): utxo['amount'] - 1}])
        res = node.testmempoolaccept([node.signrawtransactionwithwallet(raw)['hex']])[0]
        assert res['allowed'], res

        self.log.info("getcoincount and bloom filters, as v1.1.0")
        assert_equal(node.getcoincount(), 500000 * node.getblockcount())
        assert_equal(node.getcoincount(100), 500000 * 100)
        assert "BLOOM" in node.getnetworkinfo()['localservicesnames']

        self.log.info("relay: the soft dust fee is required, the hard dust limit is enforced")
        utxo = [u for u in node.listunspent() if u['amount'] > 100][0]
        address = node.getnewaddress("", "legacy")

        def spend(outputs_value, fee):
            raw = node.createrawtransaction([{"txid": utxo['txid'], "vout": utxo['vout']}],
                                            [{address: outputs_value}, {node.getnewaddress("", "legacy"): utxo['amount'] - outputs_value - fee}])
            return node.signrawtransactionwithwallet(raw)['hex']

        small_fee = Decimal("0.001")  # enough for the relay fee of a 1-in 2-out transaction, not for dust
        res = node.testmempoolaccept([spend(Decimal("0.005"), small_fee)])[0]
        assert_equal(res['reject-reason'], "min relay fee not met")
        res = node.testmempoolaccept([spend(Decimal("0.005"), small_fee + Decimal("0.01"))])[0]
        assert res['allowed'], res
        res = node.testmempoolaccept([spend(Decimal("0.0009"), small_fee + Decimal("0.01"))])[0]
        assert_equal(res['reject-reason'], "dust")
        res = node.testmempoolaccept([spend(Decimal("0.02"), small_fee)])[0]
        assert res['allowed'], res

        self.log.info("-segwitheight=-1, as Pepecoin mainnet and testnet: legacy addresses only")
        node1 = self.nodes[1]
        assert node1.getnewaddress().startswith(("m", "n"))
        for address_type in ("bech32", "p2sh-segwit"):
            assert_raises_rpc_error(-12, "segwit is not active", node1.getnewaddress, "", address_type)
            assert_raises_rpc_error(-12, "segwit is not active", node1.getrawchangeaddress, address_type)
        pubkey = node1.getaddressinfo(node1.getnewaddress())['pubkey']
        assert_raises_rpc_error(-8, "segwit is not active", node1.addmultisigaddress, 1, [pubkey], "", "bech32")
        self.stop_node(1)
        node1.assert_start_raises_init_error(["-segwitheight=-1", "-addresstype=bech32"], "segwit is not active", match=ErrorMatch.PARTIAL_REGEX)
        node1.assert_start_raises_init_error(["-segwitheight=-1", "-changetype=p2sh-segwit"], "segwit is not active", match=ErrorMatch.PARTIAL_REGEX)
        self.start_node(1, ["-segwitheight=-1"])
        node1 = self.nodes[1]
        self.connect_nodes(1, 2)
        node1.generate(1)  # out of initial block download

        self.log.info("-segwitheight=-1: no payments to segwit addresses, createmultisig legacy only")
        node1.generate(241)
        self.sync_blocks(self.nodes[1:])
        assert_raises_rpc_error(-6, "segwit is not active", node1.sendtoaddress, node.getnewaddress("", "bech32"), 1)
        assert_raises_rpc_error(-8, "segwit is not active", node1.createmultisig, 1, [pubkey], "p2sh-segwit")
        assert_raises_rpc_error(-8, "segwit is not active", node1.createmultisig, 1, [pubkey], "bech32")
        node1.createmultisig(1, [pubkey], "legacy")

        self.log.info("-segwitheight=-1: the mempool refuses witness outputs and witness data, as v1.1.0")
        utxo = node1.listunspent()[0]
        raw = node1.createrawtransaction([{"txid": utxo['txid'], "vout": utxo['vout']}],
                                         [{node.getnewaddress("", "bech32"): utxo['amount'] - 1}])
        res = node1.testmempoolaccept([node1.signrawtransactionwithwallet(raw)['hex']])[0]
        assert_equal(res['reject-reason'], "scriptpubkey")
        raw = node1.createrawtransaction([{"txid": utxo['txid'], "vout": utxo['vout']}],
                                         [{node1.getnewaddress(): utxo['amount'] - 1}])
        tx = FromHex(CTransaction(), node1.signrawtransactionwithwallet(raw)['hex'])
        tx.wit.vtxinwit = [CTxInWitness()]
        tx.wit.vtxinwit[0].scriptWitness.stack = [b'\x01']
        res = node1.testmempoolaccept([tx.serialize_with_witness().hex()])[0]
        assert_equal(res['reject-reason'], "no-witness-yet")
        res = node1.testmempoolaccept([node1.signrawtransactionwithwallet(raw)['hex']])[0]
        assert res['allowed'], res

        self.log.info("-segwitheight=-1: a payment to the P2SH-segwit form of our key is not ours")
        node2 = self.nodes[2]
        pubkey2 = node2.getaddressinfo(node2.getnewaddress())['pubkey']
        p2sh_p2wpkh = node1.decodescript("0014" + hash160(bytes.fromhex(pubkey2)).hex())['p2sh']
        node1.sendtoaddress(p2sh_p2wpkh, 5)
        node1.generate(1)
        self.sync_blocks(self.nodes[1:])
        assert_equal(node2.getbalances()['mine']['trusted'] + node2.getbalances()['mine']['immature'], 0)
        assert_equal(node2.listunspent(0), [])

        self.log.info("-segwitheight=-1: getblocktemplate works without the segwit rule and has coinbaseaux.flags, as v1.1.0")
        template = node1.getblocktemplate()
        assert_equal(template['coinbaseaux'], {"flags": ""})
        assert "!segwit" not in template['rules']
        # Where segwit is active, the rule is still required (mining_basic.py covers that).


if __name__ == '__main__':
    PepecoinPolicyTest().main()
