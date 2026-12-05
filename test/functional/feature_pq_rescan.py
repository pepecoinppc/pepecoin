#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""A locked wallet that cannot follow its post-quantum addresses records that it needs a rescan.

A locked wallet cannot derive new post-quantum keys. When a block pays its last stored key, coins on the
addresses after it are not seen; a locked wallet records the need whenever a block pays an address it had not
handed out. The need for a rescan is kept in the wallet file (it must survive a restart,
after which the wallet's locator has moved past the block), reported at every load and by getwalletinfo, and
cleared only by a rescan that starts at or below PQHeight, has no stop height, starts and ends with the wallet
unlocked, could extend the key pool before it started, and does not both find an address in use and extend the
key pool past what it held when it started.
A rescan that finds addresses in use and derives keys as it goes records the need too (an earlier block may pay one of those keys): the user rescans again.
"""
from decimal import Decimal
import os
import shutil
import subprocess

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal

PQ_HEIGHT = 300
P2MR_PREFIX = "rpep1z"
PASSPHRASE = "pass"


class PQRescanTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        # Two keys ahead per account: the third payment is beyond what the locked wallet stored.
        self.extra_args = [["-pqheight=%d" % PQ_HEIGHT, "-pqkeypool=2"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def info(self, wallet):
        info = wallet.getwalletinfo()
        return info.get("pq_rescan_needed", False), info.get("pq_rescan_from"), info.get("pq_rescan_noticed_at")

    def run_test(self):
        node = self.nodes[0]
        miner = node.get_wallet_rpc(self.default_wallet_name)
        node.generatetoaddress(PQ_HEIGHT + 2, miner.getnewaddress())

        self.log.info("An encrypted wallet with post-quantum keys, and an unencrypted twin with the same secret")
        node.createwallet(wallet_name="locked", passphrase=PASSPHRASE)
        locked = node.get_wallet_rpc("locked")
        locked.walletpassphrase(PASSPHRASE, 600)
        locked.keypoolrefill()
        exported = locked.exportpqsecret()
        locked.walletlock()
        node.createwallet(wallet_name="twin")
        twin = node.get_wallet_rpc("twin")
        twin.importpqsecret(exported["secret"], 0, 0, exported["fingerprint"], False)
        addrs = [twin.getnewaddress("", "p2mr") for _ in range(4)]
        assert all(a.startswith(P2MR_PREFIX) for a in addrs)
        assert_equal(self.info(locked), (False, None, None))

        self.log.info("A block pays the locked wallet's last stored key (index 1) and a key after it (index 3)")
        miner.sendtoaddress(addrs[1], 1)
        miner.sendtoaddress(addrs[3], 2)
        noticed = node.getblockcount() + 1
        node.generatetoaddress(1, miner.getnewaddress())
        assert_equal(locked.getbalance(), Decimal("1"))
        assert_equal(self.info(locked), (True, PQ_HEIGHT, noticed))

        self.log.info("The need for a rescan survives a restart and is reported when the wallet loads")
        self.restart_node(0)
        res = node.loadwallet("locked")
        assert "may be missing" in res["warning"], res
        assert "rescanblockchain %d" % PQ_HEIGHT in res["warning"], res
        locked = node.get_wallet_rpc("locked")
        assert_equal(self.info(locked), (True, PQ_HEIGHT, noticed))
        assert_equal(locked.getbalance(), Decimal("1"))

        if not self.options.descriptors and self.is_wallet_tool_compiled():
            self.log.info("...and a salvaged copy of the wallet file keeps it")
            wallets = os.path.join(node.datadir, self.chain, "wallets")
            os.makedirs(os.path.join(wallets, "salvaged"))
            locked.backupwallet(os.path.join(wallets, "salvaged", self.wallet_data_filename))
            tool = self.config["environment"]["BUILDDIR"] + "/src/pepecoin-wallet" + self.config["environment"]["EXEEXT"]
            subprocess.run([tool, "-datadir=%s" % node.datadir, "-chain=%s" % self.chain, "-wallet=salvaged", "salvage"],
                           check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            res = node.loadwallet("salvaged")
            assert "may be missing" in res["warning"], res
            # The salvaged file has no best-block locator, so the load rescans from the start while locked and
            # meets PQHeight with no unused key: the earliest height where it was noticed is PQHeight.
            assert_equal(self.info(node.get_wallet_rpc("salvaged")), (True, PQ_HEIGHT, PQ_HEIGHT))
            node.unloadwallet("salvaged")
            shutil.rmtree(os.path.join(wallets, "salvaged"))

        self.log.info("A rescan while locked does not clear it")
        locked.rescanblockchain(0)
        # The locked rescan meets block PQHeight with no unused receive key left (the counter is past the
        # stored keys), so the lowest block where it was noticed is now PQHeight.
        noticed = PQ_HEIGHT
        assert_equal(self.info(locked), (True, PQ_HEIGHT, noticed))

        self.log.info("Unlocked, a rescan that starts after PQHeight or has a stop height does not clear it")
        locked.walletpassphrase(PASSPHRASE, 600)
        locked.rescanblockchain(PQ_HEIGHT + 1)
        assert_equal(self.info(locked), (True, PQ_HEIGHT, noticed))
        # That rescan found index 3 and derived keys past it (and recorded again); this one finds nothing
        # new, and still does not clear the record because it starts after PQHeight.
        locked.rescanblockchain(PQ_HEIGHT + 1)
        assert_equal(self.info(locked), (True, PQ_HEIGHT, noticed))
        locked.rescanblockchain(0, node.getblockcount())
        assert_equal(self.info(locked), (True, PQ_HEIGHT, noticed))
        assert_equal(locked.getbalance(), Decimal("3"))  # the keys were topped up: index 3 is seen now

        self.log.info("A complete unlocked rescan from PQHeight clears it, also after a restart")
        locked.rescanblockchain(PQ_HEIGHT)
        assert_equal(self.info(locked), (False, None, None))
        self.restart_node(0)
        res = node.loadwallet("locked")
        assert "may be missing" not in res["warning"], res
        locked = node.get_wallet_rpc("locked")
        assert_equal(self.info(locked), (False, None, None))
        assert_equal(locked.getbalance(), Decimal("3"))

        self.log.info("A payment to an address beyond the pool that only a later payment extends it to: the rescan records")
        self.log.info("that another rescan is needed, and the next rescan sees the payment")
        miner = node.get_wallet_rpc(self.default_wallet_name)  # a new connection after the restarts
        node.createwallet(wallet_name="orig")
        orig = node.get_wallet_rpc("orig")
        orig.keypoolrefill()
        secret = orig.exportpqsecret()
        handed_out = [orig.getnewaddress("", "p2mr") for _ in range(4)]
        start = node.getblockcount() + 1
        miner.sendtoaddress(handed_out[3], 5)  # paid first, beyond the two keys a restored copy starts with
        node.generatetoaddress(1, miner.getnewaddress())
        miner.sendtoaddress(handed_out[1], 7)  # paid later, within them: the pool is extended to index 3
        node.generatetoaddress(1, miner.getnewaddress())
        node.createwallet(wallet_name="restored")
        restored = node.get_wallet_rpc("restored")
        restored.importpqsecret(secret["secret"], 0, 0, secret["fingerprint"], False)
        assert_equal(self.info(restored), (False, None, None))
        restored.rescanblockchain(start)
        # Index 3 was paid before index 1 extended the pool to it: the first rescan missed it and says so.
        assert_equal(restored.getbalance(), Decimal("7"))
        assert_equal(self.info(restored), (True, PQ_HEIGHT, start))
        # The second rescan starts with the keys up to index 3 and sees the payment to it. Finding it derives
        # keys again, so it asks for one more rescan.
        restored.rescanblockchain(PQ_HEIGHT)
        assert_equal(restored.getbalance(), Decimal("12"))
        assert_equal(self.info(restored), (True, PQ_HEIGHT, PQ_HEIGHT))
        self.log.info("A rescan that derives no key for an address found in use clears the record")
        restored.rescanblockchain(PQ_HEIGHT)
        assert_equal(restored.getbalance(), Decimal("12"))
        assert_equal(self.info(restored), (False, None, None))
        self.log.info("importpqsecret with its rescan succeeds when the rescan asks for another one")
        node.createwallet(wallet_name="imported")
        imported = node.get_wallet_rpc("imported")
        assert_equal(imported.importpqsecret(secret["secret"]), None)  # counters 0: index 1 and 3 are found
        assert_equal(self.info(imported)[0], True)
        for _ in range(3):
            if not self.info(imported)[0]:
                break
            imported.rescanblockchain(PQ_HEIGHT)
        assert_equal(self.info(imported), (False, None, None))
        assert_equal(imported.getbalance(), Decimal("12"))
        # Hand-outs during a scan are covered by the unit test pq_found_in_use_counts_only_addresses_seen_in_use.
        self.log.info("Payments to addresses the wallet handed out do not count as found")
        for _ in range(3):
            miner.sendtoaddress(restored.getnewaddress("", "p2mr"), 1)
        node.generatetoaddress(1, miner.getnewaddress())
        assert_equal(restored.getbalance(), Decimal("15"))
        restored.rescanblockchain(PQ_HEIGHT)
        assert_equal(restored.getbalance(), Decimal("15"))
        assert_equal(self.info(restored), (False, None, None))


if __name__ == '__main__':
    PQRescanTest().main()
