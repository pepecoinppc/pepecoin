#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""A node that learns the post-quantum rules only after they started to apply did not check the blocks
it accepted in the meantime. It must refuse to start until the block database is rebuilt.

On regtest this is only a warning unless -pqstrictupgrade is given (mainnet and testnet always refuse).
"""
from test_framework.test_framework import BitcoinTestFramework
from test_framework.test_node import ErrorMatch
from test_framework.util import assert_equal

PQ_HEIGHT = 300
BLOCKS = 310
PQ_ARGS = ["-pqheight=%d" % PQ_HEIGHT, "-pqstrictupgrade=1"]
MESSAGE = "This node was upgraded after the post-quantum rules started to apply"


class PQUpgradeTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2

    def run_test(self):
        node, early = self.nodes
        self.log.info("A node upgraded inside the guard window, before activation, checks those blocks itself")
        node.generatetoaddress(250, node.get_deterministic_priv_key().address)
        self.sync_all()
        self.restart_node(1, PQ_ARGS)
        assert_equal(early.getblockcount(), 250)
        self.restart_node(1, PQ_ARGS)  # and has recorded it
        self.connect_nodes(0, 1)
        self.log.info("The chain grows past activation on a node that still has no such rules")
        node.generatetoaddress(BLOCKS - 250, node.get_deterministic_priv_key().address)
        self.sync_all()
        tip = node.getbestblockhash()

        self.log.info("Started with the rules, the node refuses: its blocks were not validated under them")
        self.stop_node(0)
        node.assert_start_raises_init_error(PQ_ARGS, MESSAGE, match=ErrorMatch.PARTIAL_REGEX)

        self.log.info("After a reindex it starts, and keeps starting")
        self.start_node(0, PQ_ARGS + ["-reindex"])
        self.wait_until(lambda: node.getblockcount() == BLOCKS)
        assert_equal(node.getbestblockhash(), tip)
        assert_equal(node.getblockchaininfo()["softforks"]["pq"]["active"], True)
        self.restart_node(0, PQ_ARGS)
        assert_equal(node.getbestblockhash(), tip)

        self.log.info("A schedule value that is not a number is refused, not read as 0")
        self.stop_node(0)
        node.assert_start_raises_init_error(["-pqheight=abc"], "Invalid value for -pqheight: abc", match=ErrorMatch.PARTIAL_REGEX)
        node.assert_start_raises_init_error(["-pqheight=%d" % PQ_HEIGHT, "-pqphaseadelay=10x"], "Invalid value for -pqphaseadelay: 10x", match=ErrorMatch.PARTIAL_REGEX)
        self.start_node(0, PQ_ARGS)


if __name__ == '__main__':
    PQUpgradeTest().main()
