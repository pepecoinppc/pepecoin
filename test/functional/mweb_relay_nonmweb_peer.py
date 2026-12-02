#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""MWEB-only transactions are not offered or served to peers without MWEB support.

Such a peer could only be given the transaction without its MWEB part, which is
a transaction with no inputs and no outputs. Older nodes penalise the sender of
one. Peers with MWEB support still get the whole transaction, and every peer
still gets ordinary transactions and peg-ins."""

import time

from test_framework.messages import (
    CInv,
    CTransaction,
    MSG_TX,
    MSG_WTX,
    NODE_NETWORK,
    msg_getdata,
    msg_verack,
)
from test_framework.p2p import P2PTxInvStore, p2p_lock
from test_framework.test_framework import BitcoinTestFramework
from test_framework.ltc_util import setup_mweb_chain
from test_framework.util import assert_equal


class Peer(P2PTxInvStore):
    def __init__(self):
        super().__init__()
        self.txs = []
        self.notfound = []

    def on_tx(self, message):
        self.txs.append(CTransaction(message.tx))  # a copy: received messages share one transaction object

    def on_notfound(self, message):
        self.notfound.extend(i.hash for i in message.vec)


class OldPeer(Peer):
    """Like a node from before MWEB: no MWEB service bit, no wtxid relay."""
    def on_version(self, message):
        self.send_message(msg_verack())
        self.nServices = message.nServices


class MWEBRelayNonMWEBPeerTest(BitcoinTestFramework):
    def set_test_params(self):
        self.mweb = True
        self.setup_clean_chain = True
        self.num_nodes = 1

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def run_test(self):
        node = self.nodes[0]
        setup_mweb_chain(node)
        node.generate(1)

        old = node.add_p2p_connection(OldPeer(), services=NODE_NETWORK)
        new = node.add_p2p_connection(Peer())

        self.log.info("A peg-in reaches the peer without MWEB support")
        mweb_balance = sum(u['amount'] for u in node.listunspent(0) if 'mweb' in u.get('address', ''))
        pegin_txid = node.sendtoaddress(node.getnewaddress(address_type='mweb'), mweb_balance + 10)
        pegin = node.getrawtransaction(pegin_txid, True)
        assert any('txid' in i for i in pegin['vin']), "expected a peg-in with ordinary inputs: {}".format(pegin['vin'])
        self.wait_until(lambda: int(pegin_txid, 16) in old.get_invs(), timeout=120)
        self.wait_until(lambda: any(t.rehash() == pegin_txid for t in old.txs), timeout=60)
        node.generate(1)
        assert_equal(node.getrawmempool(), [])

        self.log.info("An MWEB-only transaction, then an ordinary one")
        mweb_txid = node.sendtoaddress(node.getnewaddress(address_type='mweb'), 2)
        mweb_wtxid = node.getmempoolentry(mweb_txid)['wtxid']
        mweb_ids = {int(mweb_txid, 16), int(mweb_wtxid, 16)}
        coin = [u for u in node.listunspent() if 'mweb' not in u.get('address', '') and u['amount'] > 2][0]
        raw = node.createrawtransaction([{'txid': coin['txid'], 'vout': coin['vout']}], {node.getnewaddress(address_type='legacy'): coin['amount'] - 1})
        plain_txid = node.sendrawtransaction(node.signrawtransactionwithwallet(raw)['hex'], 0)

        self.log.info("The peer with MWEB support is offered both and receives the MWEB-only one whole")
        self.wait_until(lambda: mweb_ids & set(new.get_invs()), timeout=120)
        self.wait_until(lambda: any(t.mweb_tx is not None and not t.vin and not t.vout for t in new.txs), timeout=60)

        self.log.info("The peer without MWEB support is offered the ordinary one only")
        self.wait_until(lambda: int(plain_txid, 16) in old.get_invs(), timeout=120)
        self.wait_until(lambda: any(t.rehash() == plain_txid for t in old.txs), timeout=60)
        old.sync_with_ping()
        assert not mweb_ids & set(old.get_invs())

        self.log.info("Asked for it anyway, once anyone may ask for it, that peer is told 'not found'")
        node.setmocktime(int(time.time()) + 300)  # past the delay after which mempool transactions are served to any peer
        old.send_message(msg_getdata([CInv(MSG_TX, int(mweb_txid, 16)), CInv(MSG_TX, int(plain_txid, 16))]))
        self.wait_until(lambda: int(mweb_txid, 16) in old.notfound, timeout=60)
        old.sync_with_ping()
        with p2p_lock:
            assert all(t.vin for t in old.txs), "a transaction without inputs was sent to a peer without MWEB support"
            assert_equal(len([t for t in old.txs if t.rehash() == plain_txid]), 2)

        self.log.info("The peer with MWEB support is still served it")
        before = len(new.txs)
        new.send_message(msg_getdata([CInv(MSG_WTX, int(mweb_wtxid, 16))]))
        self.wait_until(lambda: len(new.txs) > before, timeout=60)
        assert new.txs[-1].mweb_tx is not None

        self.log.info("A request for the form without MWEB data ('tx') is answered 'not found' for any peer")
        new.send_message(msg_getdata([CInv(MSG_TX, int(mweb_txid, 16))]))
        self.wait_until(lambda: int(mweb_txid, 16) in new.notfound, timeout=60)
        new.sync_with_ping()
        with p2p_lock:
            assert all(t.vin or t.mweb_tx is not None for t in new.txs), "a transaction without inputs and without MWEB data was sent"


if __name__ == '__main__':
    MWEBRelayNonMWEBPeerTest().main()
