#!/usr/bin/env python3
# Copyright (c) 2014-2015 Daniel Kraft
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Pepecoin: the merge-mining RPCs getauxblock, createauxblock and submitauxblock.

Ported from Pepecoin v1.1.0's qa/rpc-tests/getauxblock.py and createauxblock.py, plus a check that
getauxblock and wallet payments at the same time do not deadlock (the wallet lock fix)."""

import threading
import time
from decimal import Decimal

from test_framework.auxpow import compute_auxpow, reverse_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error, get_rpc_proxy

CHAIN_ID = 63


class GetAuxBlockTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        self.extra_args = [["-keypool=1"], ["-rpcnamecoinapi"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def run_test(self):
        node0, node1 = self.nodes
        # Past the AuxPoW start height (20 on regtest) and coinbase maturity (240).
        node0.generate(260)
        self.sync_all()

        self.log.info("getauxblock matches getblocktemplate")
        auxblock = node0.getauxblock()
        template = node0.getblocktemplate({"rules": ["segwit"]})
        assert_equal(auxblock['coinbasevalue'], template['coinbasevalue'])
        assert_equal(auxblock['bits'], template['bits'])
        assert_equal(auxblock['height'], template['height'])
        assert_equal(auxblock['previousblockhash'], template['previousblockhash'])
        assert_equal(reverse_hex(auxblock['target']), template['target'])
        assert_equal(auxblock['chainid'], CHAIN_ID)
        assert_equal(auxblock['height'], node0.getblockcount() + 1)
        assert_equal(node0.getauxblock(), auxblock)

        self.log.info("a new block replaces the work; stale and malformed submissions fail")
        node1.generate(1)
        self.sync_all()
        auxblock2 = node0.getauxblock()
        assert auxblock['hash'] != auxblock2['hash']
        assert_raises_rpc_error(-8, None, node0.getauxblock, auxblock['hash'], "x")
        assert_raises_rpc_error(-1, None, node0.getauxblock, auxblock2['hash'], "x")

        self.log.info("a block with a transaction, mined through getauxblock")
        node0.generate(1)
        txid = node0.sendtoaddress(node1.getnewaddress(), 1)
        self.sync_all()
        assert_equal(node1.getrawmempool(), [txid])
        auxblock = node0.getauxblock()
        target = reverse_hex(auxblock['target'])
        assert not node0.getauxblock(auxblock['hash'], compute_auxpow(auxblock['hash'], target, False))
        apow = compute_auxpow(auxblock['hash'], target, True)
        assert node0.getauxblock(auxblock['hash'], apow)
        self.sync_all()
        assert_equal(node1.getrawmempool(), [])
        height = node1.getblockcount()
        assert_equal(height, auxblock['height'])
        assert_equal(node1.getblockhash(height), auxblock['hash'])
        data = node1.getblock(auxblock['hash'])
        assert_equal(data['auxpow']['index'], 0)
        assert_equal(data['auxpow']['parentblock'], apow[-160:])
        assert 'auxpow' not in node1.getblock(node1.getblockhash(10))
        tx = [t for t in node0.listtransactions("*", 20) if t.get('blockhash') == auxblock['hash'] and t.get('generated')]
        assert_equal(len(tx), 1)
        assert_equal(tx[0]['category'], "immature")

        self.log.info("a parent block with Pepecoin's own chain ID is refused")
        auxblock = node0.getauxblock()
        target = reverse_hex(auxblock['target'])
        assert not node0.getauxblock(auxblock['hash'], compute_auxpow(auxblock['hash'], target, True, parent_chain_id=CHAIN_ID))

        self.log.info("the Namecoin API gives _target")
        nmc = node1.getauxblock()
        assert "target" not in nmc and "_target" in nmc
        assert node1.getauxblock(nmc['hash'], compute_auxpow(nmc['hash'], reverse_hex(nmc['_target']), True))
        self.sync_all()

        self.log.info("createauxblock and submitauxblock pay the given address")
        address = node1.getnewaddress()
        auxblock = node0.createauxblock(address)
        assert_equal(auxblock['chainid'], CHAIN_ID)
        assert_equal(node0.createauxblock(address), auxblock)
        assert_raises_rpc_error(-8, "Invalid coinbase payout address", node0.createauxblock, "x")
        target = reverse_hex(auxblock['target'])
        assert not node0.submitauxblock(auxblock['hash'], compute_auxpow(auxblock['hash'], target, False))
        assert node0.submitauxblock(auxblock['hash'], compute_auxpow(auxblock['hash'], target, True))
        self.sync_all()
        coinbase = node1.getblock(auxblock['hash'], 2)['tx'][0]
        assert_equal(coinbase['vout'][0]['scriptPubKey']['addresses'], [address])
        assert coinbase['vout'][0]['value'] >= Decimal("250000")

        self.log.info("getauxblock and wallet payments at the same time do not deadlock")
        # -keypool=1 makes each getauxblock top up the key pool, so the lock orders meet often.
        stop = time.time() + 20
        errors = []
        counts = {'aux': 0, 'send': 0}

        def worker(kind):
            rpc = get_rpc_proxy(node0.url, 0, timeout=60)
            try:
                sent = 0
                while time.time() < stop:
                    if kind == 'send' and sent >= 8:  # stay within the wallet's coins and chain limits
                        break
                    if kind == 'aux':
                        rpc.getauxblock()
                    else:
                        rpc.sendtoaddress(rpc.getnewaddress(), 1)
                        sent += 1
                    counts[kind] += 1
            except Exception as e:
                errors.append((kind, repr(e)))

        threads = [threading.Thread(target=worker, args=(kind,)) for kind in ('aux', 'aux', 'send', 'send')]
        for t in threads:
            t.start()
        for t in threads:
            t.join(120)
        assert not any(t.is_alive() for t in threads), "a call is stuck"
        assert_equal(errors, [])
        assert counts['aux'] > 0 and counts['send'] > 0, counts
        node0.getblockcount()


if __name__ == '__main__':
    GetAuxBlockTest().main()
