#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""getauxblock keeps one post-quantum payout address per wallet instance.

From PQHeight getauxblock pays the coinbase to a P2MR address of the wallet and keeps it until a block that
pays it is accepted. The address is remembered for the wallet that handed it out, not for its name: a wallet
file loaded again under the same name (a restored backup) whose records do not show the address as handed
out must not be paid there without recording it, or it would hand the same address out again.
"""
import os
import shutil

from test_framework.auxpow import compute_auxpow, reverse_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal

PQ_HEIGHT = 300


class PQGetAuxBlockTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-pqheight=%d" % PQ_HEIGHT, "-pqkeypool=4"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def run_test(self):
        node = self.nodes[0]
        node.generatetoaddress(PQ_HEIGHT, node.get_wallet_rpc(self.default_wallet_name).getnewaddress())
        node.createwallet(wallet_name="m")
        m = node.get_wallet_rpc("m")
        m.keypoolrefill()  # creates the post-quantum keys
        assert_equal(m.exportpqsecret()["next_receive"], 0)
        backup = os.path.join(node.datadir, "m-before-mining.dat")
        m.backupwallet(backup)

        self.log.info("getauxblock hands out a P2MR payout address and keeps it until a block pays it")
        aux = m.getauxblock()
        assert_equal(m.exportpqsecret()["next_receive"], 1)
        assert_equal(m.getauxblock(), aux)
        assert_equal(m.exportpqsecret()["next_receive"], 1)

        self.log.info("The wallet file is replaced by a backup from before that address (same name, same secret)")
        node.unloadwallet("m")
        wallet_file = os.path.join(node.datadir, self.chain, "wallets", "m", self.wallet_data_filename)
        shutil.copyfile(backup, wallet_file)
        node.loadwallet("m")
        m = node.get_wallet_rpc("m")
        assert_equal(m.exportpqsecret()["next_receive"], 0)

        self.log.info("getauxblock records the payout address in the restored wallet, which then does not hand it out again")
        aux2 = m.getauxblock()
        assert_equal(m.exportpqsecret()["next_receive"], 1)
        assert aux2["coinbasevalue"] > 0
        address = m.getnewaddress()
        assert_equal(m.getaddressinfo(address)["ismine"], True)
        assert_equal(m.exportpqsecret()["next_receive"], 2)
        self.log.info("A block found on the template pays the restored wallet")
        assert m.getauxblock(aux2["hash"], compute_auxpow(aux2["hash"], reverse_hex(aux2["target"]), True))
        assert_equal(node.getbestblockhash(), aux2["hash"])
        coinbase = node.getblock(aux2["hash"], 2)["tx"][0]["vout"][0]["scriptPubKey"]
        assert_equal(coinbase["type"], "witness_v2_p2mr")
        assert coinbase["addresses"][0] != address  # the new receive address is another one
        assert_equal(m.getaddressinfo(coinbase["addresses"][0])["ismine"], True)


if __name__ == '__main__':
    PQGetAuxBlockTest().main()
