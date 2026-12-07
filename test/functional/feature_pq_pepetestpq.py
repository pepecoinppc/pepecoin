#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""The public post-quantum test network (-chain=pepetestpq).

Checks the fixed schedule (SegWit, CSV, CHECKLOCKTIMEVERIFY and strict DER from block 1, P2MR at 300, Phase A at 400, classical signatures
off at 2080), that the regtest overrides do not move it, the address formats, and that two nodes on the
network merge-mine (AuxPoW chain ID 0x5051) and sync at the network's real difficulty.

The network retargets every block (DigiShield), so the blocks are paced 60 seconds apart with setmocktime,
as a real miner's would be. The full life cycle on this network is too long for the test suite (2,080
blocks at about 65,000 scrypt hashes each); the stages themselves are tested on regtest."""

import hashlib
import struct
import time

from test_framework.auxpow import double_hash_hex, reverse_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal

GENESIS = "c1d5bb32bda438a3b8c51616f117ba7cbc0384a8a73e0f45574638b95326e85b"
CHAIN_ID = 0x5051
PQ_HEIGHT = 300
PHASE_A_HEIGHT = 400
EC_OFF_HEIGHT = 2080


def solve_auxpow(block_hash, target_hex):
    """An auxpow for block_hash whose parent header meets the target (big-endian hex), 32-bit nonce."""
    target = int(target_hex, 16)
    coinbase = "fabe" + (b"m" * 2).hex() + block_hash + "01000000" + "00" * 4
    vin = "01" + "00" * 32 + "ff" * 4 + "%02x" % (len(coinbase) // 2) + coinbase + "ff" * 4
    tx = "01000000" + vin + "00" + "00" * 4
    prefix = bytes.fromhex("01000000" + "00" * 32 + reverse_hex(double_hash_hex(tx)) + "00" * 8)
    for nonce in range(1 << 32):
        header = prefix + struct.pack("<I", nonce)
        if int.from_bytes(hashlib.scrypt(header, salt=header, n=1024, r=1, p=1, dklen=32), "little") <= target:
            break
    return tx + double_hash_hex(header.hex()) + "00" + "00" * 4 + "00" + "00" * 4 + header.hex()


class PepetestPQTest(BitcoinTestFramework):
    def set_test_params(self):
        self.chain = "pepetestpq"
        self.setup_clean_chain = True
        self.num_nodes = 2
        # The regtest-only schedule overrides are ignored on this network.
        self.extra_args = [["-maxtipage=100000000"], ["-maxtipage=100000000", "-pqheight=900", "-segwitheight=800"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def init_wallet(self, i):
        # The framework's deterministic keys are regtest keys: this network only gets a fresh wallet.
        self.nodes[i].createwallet(wallet_name=self.default_wallet_name, descriptors=self.options.descriptors, load_on_startup=True)

    def mine_aux(self, node):
        self.time += 60
        for x in self.nodes:
            x.setmocktime(self.time)
        aux = node.getauxblock()
        assert_equal(aux["chainid"], CHAIN_ID)
        assert node.getauxblock(aux["hash"], solve_auxpow(aux["hash"], reverse_hex(aux["target"])))
        self.sync_blocks()
        return aux

    def run_test(self):
        # Mock time runs from now (never behind the clock, or peers time out on each other).
        self.time = int(time.time())
        for node in self.nodes:
            info = node.getblockchaininfo()
            assert_equal(info["chain"], "pepetestpq")
            assert_equal(node.getblockhash(0), GENESIS)
            forks = info["softforks"]
            assert_equal(forks["segwit"]["height"], 1)
            assert_equal(forks["csv"]["height"], 1)
            assert_equal(forks["bip65"]["height"], 1)
            assert_equal(forks["bip66"]["height"], 1)
            assert_equal(forks["pq"]["height"], PQ_HEIGHT)
            assert_equal(forks["pq_phase_a"]["height"], PHASE_A_HEIGHT)
            assert_equal(forks["pq_ec_off"]["height"], EC_OFF_HEIGHT)

        node = self.nodes[0]
        legacy = node.getnewaddress("", "legacy")
        assert legacy.startswith("p"), legacy
        assert node.getnewaddress("", "bech32").startswith("tpepq1q")
        assert node.validateaddress(legacy)["isvalid"]
        # A regtest address is not valid here.
        assert not node.validateaddress("mjSk1Ny9spzU2fouzYgLqGUD8U41iR35QN")["isvalid"]

        self.log.info("The relay policy is mainnet's: a non-standard transaction is refused")
        raw = node.createrawtransaction([{"txid": "11" * 32, "vout": 0}], [{legacy: 1}])
        assert raw.startswith("02000000")
        res = node.testmempoolaccept(["03000000" + raw[8:]])[0]  # version 3 is not standard
        assert_equal((res["allowed"], res["reject-reason"]), (False, "version"))

        self.log.info("Merge-mining three blocks at the network's difficulty, 60 seconds apart")
        bits = []
        for height in range(1, 4):
            aux = self.mine_aux(self.nodes[height % 2])
            assert_equal(self.nodes[0].getblockcount(), height)
            bits.append(aux["bits"])
        # DigiShield: block 1 is retargeted from the genesis block alone (a zero timespan, damped to
        # 52.5 s); block 2 follows a long gap since the genesis block and is back at the limit; blocks
        # 60 seconds apart then keep the difficulty where it is.
        assert_equal(bits, ["1f00e221", "1f00ffff", "1f00ffff"])
        for node in self.nodes:
            info = node.getblockchaininfo()
            assert_equal(info["bestblockhash"], aux["hash"])
            assert_equal(info["initialblockdownload"], False)
            assert info["softforks"]["segwit"]["active"]
            assert info["softforks"]["csv"]["active"]
            assert not info["softforks"]["pq"]["active"]
        # The coinbase is paid to the wallet (classical before PQHeight) and carries the witness commitment.
        coinbase = node.getblock(aux["hash"], 2)["tx"][0]
        payout = coinbase["vout"][0]["scriptPubKey"]
        assert_equal(payout["type"], "pubkey")  # getauxblock pays a classical key before PQHeight
        assert node.getaddressinfo(payout["addresses"][0])["ismine"] or self.nodes[1].getaddressinfo(payout["addresses"][0])["ismine"]
        assert any(o["scriptPubKey"]["hex"].startswith("6a24aa21a9ed") for o in coinbase["vout"])


if __name__ == "__main__":
    PepetestPQTest().main()
