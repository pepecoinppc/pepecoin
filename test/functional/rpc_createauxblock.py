#!/usr/bin/env python3
# Copyright (c) 2014-2015 Daniel Kraft
# Copyright (c) 2015-2020 The Dogecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Pepecoin: the createauxblock and submitauxblock merge-mining RPCs.

Ported from Pepecoin v1.1.0's qa/rpc-tests/createauxblock.py: several payout templates cached at the same
height, mining to P2PKH and P2SH, a competing cached solution making a second chain tip, a stale template
refused once new work was asked for, and the Namecoin API.

Not in v1.1.0: a template older than 60 seconds is replaced even when the mempool did not change, so that
the block time follows the clock; replaced templates can still be submitted, up to a bound."""

from decimal import Decimal
import time

from test_framework.auxpow import compute_auxpow, reverse_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error

CHAIN_ID = 63
DUMMY_P2PKH = "mmMP9oKFdADezYzduwJFcLNmmi8JHUKdx9"
DUMMY_P2SH = "2Mwvgpd2H7wDPXx8jWe3Vqiciix6JqSbsyz"


class CreateAuxBlockTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.extra_args = [["-txindex"], ["-rpcnamecoinapi"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def solve(self, auxblock, ok=True, target_key="target"):
        return compute_auxpow(auxblock["hash"], reverse_hex(auxblock[target_key]), ok)

    def run_test(self):
        node0, node1 = self.nodes
        node0.generate(260)
        self.sync_all()
        node1.generate(1)
        self.sync_all()

        auxblock = node0.createauxblock(DUMMY_P2PKH)
        template = node0.getblocktemplate({"rules": ["segwit"]})
        assert_equal(auxblock["coinbasevalue"], template["coinbasevalue"])
        assert_equal(auxblock["bits"], template["bits"])
        assert_equal(auxblock["height"], template["height"])
        assert_equal(auxblock["previousblockhash"], template["previousblockhash"])
        assert_equal(reverse_hex(auxblock["target"]), template["target"])
        assert_equal(auxblock["chainid"], CHAIN_ID)
        assert_equal(auxblock["height"], node0.getblockcount() + 1)
        assert_equal(auxblock["previousblockhash"], node0.getblockhash(auxblock["height"] - 1))
        assert_equal(node0.createauxblock(DUMMY_P2PKH), auxblock)
        assert_raises_rpc_error(-8, None, node0.createauxblock, "x")

        # Another payout address gives another block with the same parameters.
        addr2 = node0.getnewaddress()
        auxblock3 = node0.createauxblock(addr2)
        assert auxblock3["hash"] != auxblock["hash"]
        for key in ("coinbasevalue", "bits", "height", "previousblockhash", "chainid", "target"):
            assert_equal(auxblock[key], auxblock3[key])

        # A new block empties the template cache.
        node1.generate(1)
        self.sync_all()
        auxblock4 = node0.createauxblock(DUMMY_P2PKH)
        assert auxblock["hash"] != auxblock4["hash"]
        assert_raises_rpc_error(-8, None, node0.submitauxblock, auxblock["hash"], "x")
        assert_raises_rpc_error(-1, None, node0.submitauxblock, auxblock4["hash"], "x")

        # A block with a transaction.
        node0.generate(1)
        txid = node0.sendtoaddress(node1.getnewaddress(), 1)
        self.sync_all()
        assert_equal(node1.getrawmempool(), [txid])
        auxblock = node0.createauxblock(DUMMY_P2PKH)
        assert not node0.submitauxblock(auxblock["hash"], self.solve(auxblock, False))
        apow = self.solve(auxblock)
        assert node0.submitauxblock(auxblock["hash"], apow)
        self.sync_all()
        assert_equal(node1.getrawmempool(), [])
        assert_equal(node1.getblockcount(), auxblock["height"])
        assert_equal(node1.getblockhash(auxblock["height"]), auxblock["hash"])
        self.check_mined_block(auxblock, apow, DUMMY_P2PKH, txid)

        # Several cached templates; mine the P2SH one.
        auxblock1 = node0.createauxblock(DUMMY_P2PKH)
        auxblock2 = node0.createauxblock(DUMMY_P2SH)
        auxblock3 = node0.createauxblock(addr2)
        apow = self.solve(auxblock2)
        assert node0.submitauxblock(auxblock2["hash"], apow)
        self.sync_all()
        self.check_mined_block(auxblock2, apow, DUMMY_P2SH)

        # The first cached template, solved before new work is asked for, is still accepted: a second tip.
        assert node0.submitauxblock(auxblock1["hash"], self.solve(auxblock1))
        tips = [t["hash"] for t in node0.getchaintips()]
        assert auxblock1["hash"] in tips and auxblock2["hash"] in tips

        # After new work is asked for, the old templates are gone.
        node0.createauxblock(DUMMY_P2PKH)
        assert_raises_rpc_error(-8, None, node0.submitauxblock, auxblock3["hash"], self.solve(auxblock3))
        self.sync_all()

        # The Namecoin API.
        nmc = node1.createauxblock(DUMMY_P2PKH)
        assert "target" not in nmc and "_target" in nmc
        apow = self.solve(nmc, target_key="_target")
        assert node1.submitauxblock(nmc["hash"], apow)
        self.sync_all()
        self.check_mined_block(nmc, apow, DUMMY_P2PKH)

        # A template is reused for 60 seconds, then replaced, with nothing new in the mempool.
        assert_equal(node0.getrawmempool(), [])
        now = int(time.time())
        node0.setmocktime(now)
        first = node0.createauxblock(DUMMY_P2PKH)
        other = node0.createauxblock(DUMMY_P2SH)
        node0.setmocktime(now + 60)
        assert_equal(node0.createauxblock(DUMMY_P2PKH), first)
        node0.setmocktime(now + 61)
        fresh = node0.createauxblock(DUMMY_P2PKH)
        assert fresh["hash"] != first["hash"]
        for key in ("coinbasevalue", "bits", "height", "previousblockhash", "chainid", "target"):
            assert_equal(first[key], fresh[key])
        assert_equal(node0.createauxblock(DUMMY_P2PKH), fresh)
        # Each payout has its own age: this one was built at the same time and is replaced too.
        assert node0.createauxblock(DUMMY_P2SH)["hash"] != other["hash"]
        # The replaced template is still known (a wrong proof is refused, the hash is not unknown)...
        assert not node0.submitauxblock(first["hash"], self.solve(first, False))
        # ...and the new one carries the time it was built at.
        apow = self.solve(fresh)
        assert node0.submitauxblock(fresh["hash"], apow)
        self.sync_all()
        self.check_mined_block(fresh, apow, DUMMY_P2PKH)
        assert_equal(node1.getblock(fresh["hash"])["time"], now + 61)

        # Replaced templates are kept up to a bound (100 for one tip); the current one always is.
        oldest = node0.createauxblock(DUMMY_P2PKH)
        for i in range(1, 102):
            node0.setmocktime(now + 61 + 61 * i)
            latest = node0.createauxblock(DUMMY_P2PKH)
        assert_raises_rpc_error(-8, "block hash unknown", node0.submitauxblock, oldest["hash"], self.solve(oldest, False))
        assert not node0.submitauxblock(latest["hash"], self.solve(latest, False))
        node0.setmocktime(0)

    def check_mined_block(self, auxblock, apow, addr, txid=None):
        data = self.nodes[1].getblock(auxblock["hash"])
        assert_equal(data["auxpow"]["index"], 0)
        assert_equal(data["auxpow"]["parentblock"], apow[-160:])
        coinbase = self.nodes[0].getrawtransaction(data["tx"][0], True)
        assert coinbase["vout"][0]["value"] >= Decimal("1")
        assert_equal(coinbase["vout"][0]["scriptPubKey"]["addresses"][0], addr)
        if txid is not None:
            assert txid in data["tx"]


if __name__ == '__main__':
    CreateAuxBlockTest().main()
