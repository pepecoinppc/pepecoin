#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""The "pqrules" marker in the block database.

A node must have enforced the post-quantum rules from the first height where one applies (PQHeight minus
the guard window). Without the marker:
- tip below the first rule height: the marker is written;
- tip in the guard window (below PQHeight): the blocks from the first rule height are read and checked
  against the guard rule; clean, the marker is written; a violation refuses the start (rebuild with -reindex);
- tip at or past PQHeight: mainnet and testnet refuse to start (-reindex); regtest only warns (unless
  -pqstrictupgrade), so that tests can change the schedule of an existing chain. A start that only warns
  does not write the marker.
The marker records the schedule (PQHeight, Phase A, switch-off, guard window). Under another schedule it counts
as missing. It also records the last two tips validated under the rules, written before each coins flush.
Active-chain blocks above the highest common ancestor of a recorded tip and the active tip were accepted
without the rules (a temporary downgrade, simulated here by a start without -pqheight) and are treated as above.
"""
import re

from test_framework.segwit_addr import encode_segwit_address
from test_framework.test_framework import BitcoinTestFramework
from test_framework.test_node import ErrorMatch
from test_framework.util import assert_equal

WARNING = "already has blocks from height 1, where post-quantum rules apply"
CHECKED = "Post-quantum rules: blocks 1 to 50 follow them"
CHECKING = "Post-quantum rules: checking"
STALE = "Post-quantum rules: the marker was written for PQHeight"


class PQRulesMarkerTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 6
        self.extra_args = [[], ["-pqheight=3000"], [], [], [], []]

    def setup_network(self):
        self.setup_nodes()  # the nodes are not connected

    def mine(self, node, n, address=None):
        return node.generatetoaddress(n, address or node.get_deterministic_priv_key().address)

    def run_test(self):
        old, new = self.nodes[0], self.nodes[1]
        self.log.info("A node that starts below the first post-quantum rule height writes the marker silently")
        self.mine(new, 10)
        with new.assert_debug_log(expected_msgs=[], unexpected_msgs=[WARNING, CHECKING]):
            self.restart_node(1, extra_args=["-pqheight=3000"])

        self.log.info("A node that gets a schedule only at or after PQHeight must rebuild (regtest: a warning)")
        self.mine(old, 50)
        with old.assert_debug_log(expected_msgs=[WARNING]):
            self.restart_node(0, extra_args=["-pqheight=40"])
        self.log.info("...and again at the next start: a start that only warns does not write the marker")
        with old.assert_debug_log(expected_msgs=[WARNING]):
            self.restart_node(0, extra_args=["-pqheight=40"])
        self.log.info("...and with -pqstrictupgrade (as on mainnet and testnet) it refuses to start")
        self.stop_node(0)
        old.assert_start_raises_init_error(
            extra_args=["-pqheight=40", "-pqstrictupgrade=1"],
            expected_msg="This node was upgraded after the post-quantum rules started to apply, or ran software without them: blocks from height 1 on",
            match=ErrorMatch.PARTIAL_REGEX)

        self.log.info("Tip in the guard window, below PQHeight: the blocks are checked instead of a rebuild")
        late = self.nodes[2]
        self.mine(late, 50)
        with late.assert_debug_log(expected_msgs=[CHECKED], unexpected_msgs=[WARNING]):
            self.restart_node(2, extra_args=["-pqheight=100"])
        with late.assert_debug_log(expected_msgs=[], unexpected_msgs=[WARNING, CHECKING]):
            self.restart_node(2, extra_args=["-pqheight=100"])

        self.log.info("Another schedule: the marker counts as missing, the window is checked again")
        with late.assert_debug_log(expected_msgs=[STALE + " 100, Phase A 40420", CHECKED], unexpected_msgs=[WARNING]):
            self.restart_node(2, extra_args=["-pqheight=100", "-pqphaseadelay=3000"])
        with late.assert_debug_log(expected_msgs=[], unexpected_msgs=[STALE, CHECKING]):
            self.restart_node(2, extra_args=["-pqheight=100", "-pqphaseadelay=3000"])
        self.log.info("...and a schedule whose PQHeight the chain has passed asks for a rebuild (regtest: a warning)")
        with late.assert_debug_log(expected_msgs=[STALE, WARNING]):
            self.restart_node(2, extra_args=["-pqheight=40"])

        self.log.info("A reindex validates every block again and writes the marker")
        with late.assert_debug_log(expected_msgs=[], unexpected_msgs=[WARNING]):
            self.restart_node(2, extra_args=["-pqheight=1000", "-reindex"])
        self.wait_until(lambda: late.getblockcount() == 50)
        with late.assert_debug_log(expected_msgs=[], unexpected_msgs=[WARNING, CHECKING]):
            self.restart_node(2, extra_args=["-pqheight=1000"])

        self.log.info("A block in the guard window that pays to P2MR: the node refuses to start, -reindex drops it")
        dirty = self.nodes[3]
        self.mine(dirty, 10)
        p2mr = encode_segwit_address("rpep", 2, b"\x09" * 32)
        bad_hash = self.mine(dirty, 1, p2mr)[0]
        self.mine(dirty, 5)
        self.stop_node(3)
        dirty.assert_start_raises_init_error(
            extra_args=["-pqheight=100"],
            expected_msg=re.escape("Block 11 (%s), accepted by software without the post-quantum rules, violates them (pq-output-premature)" % bad_hash),
            match=ErrorMatch.PARTIAL_REGEX)
        self.start_node(3, extra_args=["-pqheight=100", "-reindex"])
        self.wait_until(lambda: dirty.getblockcount() == 10)
        dirty.syncwithvalidationinterfacequeue()
        assert_equal(dirty.getbestblockhash(), dirty.getblockhash(10))
        assert bad_hash not in [t["hash"] for t in dirty.getchaintips() if t["status"] == "active"]

        self.log.info("Downgrade: blocks added without the rules above the recorded tip are checked")
        down = self.nodes[4]
        self.restart_node(4, extra_args=["-pqheight=100"])
        self.mine(down, 10)
        with down.assert_debug_log(expected_msgs=[], unexpected_msgs=[CHECKING]):
            self.restart_node(4, extra_args=["-pqheight=100"])
        self.restart_node(4, extra_args=[])  # no schedule: the marker is neither checked nor written
        self.mine(down, 5)
        with down.assert_debug_log(expected_msgs=["Post-quantum rules: blocks 11 to 15 follow them"], unexpected_msgs=[WARNING]):
            self.restart_node(4, extra_args=["-pqheight=100"])
        self.restart_node(4, extra_args=[])
        bad_hash = self.mine(down, 1, p2mr)[0]
        self.mine(down, 2)
        self.stop_node(4)
        down.assert_start_raises_init_error(
            extra_args=["-pqheight=100"],
            expected_msg=re.escape("Block 16 (%s), accepted by software without the post-quantum rules, violates them (pq-output-premature)" % bad_hash),
            match=ErrorMatch.PARTIAL_REGEX)

        self.log.info("Downgrade past PQHeight: a permissive (warn-only) start, then a checked one below PQHeight")
        perm = self.nodes[5]
        self.restart_node(5, extra_args=["-pqheight=100"])
        self.mine(perm, 50)
        self.restart_node(5, extra_args=[])
        self.mine(perm, 70)  # height 120, past PQHeight
        with perm.assert_debug_log(expected_msgs=["already has blocks from height 51, where post-quantum rules apply"]):
            self.restart_node(5, extra_args=["-pqheight=100"])
        self.mine(perm, 5)  # connected by a start that only warns: not recorded
        perm.invalidateblock(perm.getblockhash(61))
        assert_equal(perm.getblockcount(), 60)
        with perm.assert_debug_log(expected_msgs=["Post-quantum rules: blocks 51 to 60 follow them"]):
            self.restart_node(5, extra_args=["-pqheight=100"])
        with perm.assert_debug_log(expected_msgs=[], unexpected_msgs=[CHECKING, WARNING]):
            self.restart_node(5, extra_args=["-pqheight=100"])


if __name__ == '__main__':
    PQRulesMarkerTest().main()
