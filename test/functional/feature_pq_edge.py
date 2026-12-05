#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Post-quantum upgrade, edge cases: reorganisations across each stage boundary, the mempool at each
boundary, damaged post-quantum wallet records, and wallets without private keys.

Stages on this regtest chain: PQHeight 300, Phase A 305, EC switch-off 312.
"""
from decimal import Decimal
import base64
import os
import shutil
import sqlite3
import struct

from test_framework.segwit_addr import encode_segwit_address
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, assert_raises_rpc_error

PQ_HEIGHT = 300
PHASE_A = 305
EC_OFF = 312
P2MR_PREFIX = "rpep1z"
RAW_FEE = Decimal("0.1")


def db_key(name, *ints):
    return bytes([len(name)]) + name.encode() + b"".join(struct.pack("<I", i) for i in ints)


def strip_psbt_utxos(node, psbt_b64):
    """The PSBT without its inputs' UTXO information (non_witness_utxo and witness_utxo records)."""
    n_inputs = len(node.decodepsbt(psbt_b64)["inputs"])
    data = base64.b64decode(psbt_b64)
    assert data[:5] == b"psbt\xff"
    pos = 5

    def compact_size():
        nonlocal pos
        n = data[pos]
        pos += 1
        if n < 0xfd:
            return n
        size = {0xfd: 2, 0xfe: 4, 0xff: 8}[n]
        n = int.from_bytes(data[pos:pos + size], "little")
        pos += size
        return n

    def read_map():
        """[(key type, raw bytes of the record)] up to the separator, which is consumed."""
        nonlocal pos
        entries = []
        while True:
            start = pos
            key_len = compact_size()
            if key_len == 0:
                return entries
            key_type = data[pos]
            pos += key_len
            value_len = compact_size()  # (not "pos += compact_size()": pos would be read before the call)
            pos += value_len
            entries.append((key_type, data[start:pos]))

    out = bytearray(data[:5])
    for _, raw in read_map():  # global map
        out += raw
    out += b"\x00"
    for _ in range(n_inputs):
        for key_type, raw in read_map():
            if key_type not in (0x00, 0x01):  # PSBT_IN_NON_WITNESS_UTXO, PSBT_IN_WITNESS_UTXO
                out += raw
        out += b"\x00"
    out += data[pos:]  # the output maps, unchanged
    return base64.b64encode(bytes(out)).decode()


class PQEdgeTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 1
        self.extra_args = [["-pqheight=%d" % PQ_HEIGHT, "-pqphaseadelay=%d" % (PHASE_A - PQ_HEIGHT),
                            "-pqecoffdelay=%d" % (EC_OFF - PQ_HEIGHT), "-txindex=1"]]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def spend(self, node, utxo, dest):
        raw = node.createrawtransaction([{"txid": utxo["txid"], "vout": utxo["vout"]}], [{dest: utxo["amount"] - RAW_FEE}])
        signed = node.signrawtransactionwithwallet(raw)
        assert signed["complete"], signed
        return signed["hex"]

    def is_p2mr(self, node, txid, vout):
        return node.getrawtransaction(txid, True)["vout"][vout]["scriptPubKey"]["hex"].startswith("5220")

    def run_test(self):
        node = self.nodes[0]
        legacy = node.getnewaddress()
        self.frozen_address = legacy
        node.generatetoaddress(PQ_HEIGHT - 2, legacy)  # 298
        self.log.info("Guard window: a block below PQHeight cannot create a P2MR output")
        early = self.spend(node, node.listunspent()[0], encode_segwit_address("rpep", 2, bytes(range(32))))
        assert_raises_rpc_error(-26, "p2mr-not-active", node.sendrawtransaction, early)
        assert_raises_rpc_error(-25, "pq-output-premature", node.generateblock, legacy, [early])
        assert_equal(node.getblockcount(), PQ_HEIGHT - 2)
        self.log.info("Encrypting a wallet replaces post-quantum keys that were never handed out")
        node.createwallet(wallet_name="rot")
        rot = node.get_wallet_rpc("rot")
        rot.keypoolrefill()
        before = rot.exportpqsecret()
        assert_equal((before["next_receive"], before["next_change"]), (0, 0))
        message = rot.encryptwallet("pass")
        assert "NOT replaced" not in message
        assert "post-quantum keys were replaced too" in message  # an earlier exportpqsecret is stale
        rot.walletpassphrase("pass", 600)
        after = rot.exportpqsecret()
        assert after["secret"] != before["secret"]  # a new random secret
        rot.walletlock()
        node.generatetoaddress(1, legacy)  # 299: the next block is the first post-quantum one
        self.log.info("...but not keys of addresses that were handed out: they may hold coins")
        node.createwallet(wallet_name="norot")
        norot = node.get_wallet_rpc("norot")
        norot_address = norot.getnewaddress()
        assert norot_address.startswith(P2MR_PREFIX)
        before = norot.exportpqsecret()
        assert "NOT replaced" in norot.encryptwallet("pass")
        norot.walletpassphrase("pass", 600)
        assert_equal(norot.exportpqsecret()["secret"], before["secret"])
        assert norot.getaddressinfo(norot_address)["ismine"]
        self.log.info("From activation on, encrypting keeps even unused post-quantum keys: a copy may have handed them out")
        node.createwallet(wallet_name="late")
        late = node.get_wallet_rpc("late")
        late.keypoolrefill()
        late_before = late.exportpqsecret()
        assert_equal((late_before["next_receive"], late_before["next_change"]), (0, 0))
        assert "NOT replaced" in late.encryptwallet("pass")
        late.walletpassphrase("pass", 600)
        assert_equal(late.exportpqsecret()["secret"], late_before["secret"])
        node.unloadwallet("late")
        self.log.info("importpqsecret replaces keys that were never handed out, and only those")
        assert_raises_rpc_error(-4, "already has post-quantum keys in use", norot.importpqsecret, after["secret"])
        assert_raises_rpc_error(-4, "already has post-quantum keys in use", norot.importpqsecret, after["secret"], 0, 0, "", False, True)
        rot.walletpassphrase("pass", 600)
        self.log.info("...from activation on only with replace_unused")
        assert_raises_rpc_error(-4, "pass replace_unused=true", rot.importpqsecret, before["secret"], 0, 0, before["fingerprint"], False)
        assert_equal(rot.exportpqsecret()["secret"], after["secret"])
        rot.importpqsecret(before["secret"], 0, 0, before["fingerprint"], False, True)
        assert_equal(rot.exportpqsecret()["secret"], before["secret"])
        assert "pq_secret_warning" not in rot.getwalletinfo()
        node.unloadwallet("norot")
        node.unloadwallet("rot")
        pq = node.getnewaddress()
        assert pq.startswith(P2MR_PREFIX)
        self.log.info("getblockchaininfo reports the three stages, each active once the next block is under its rule")
        forks = node.getblockchaininfo()["softforks"]
        assert_equal(forks["pq"], {"type": "buried", "active": True, "height": PQ_HEIGHT})
        assert_equal(forks["pq_phase_a"], {"type": "buried", "active": False, "height": PHASE_A})
        assert_equal(forks["pq_ec_off"], {"type": "buried", "active": False, "height": EC_OFF})
        utxos = sorted(node.listunspent(), key=lambda u: u["confirmations"], reverse=True)

        self.log.info("Reorganisation across PQHeight")
        pay_hex = self.spend(node, utxos[0], pq)
        pay = node.sendrawtransaction(pay_hex)
        node.generatetoaddress(1, legacy)  # 300
        spend_hex = self.spend(node, {"txid": pay, "vout": 0, "amount": utxos[0]["amount"] - RAW_FEE}, pq)
        spend = node.sendrawtransaction(spend_hex)
        node.generatetoaddress(1, legacy)  # 301
        assert_equal(node.gettransaction(spend)["confirmations"], 1)
        old_299 = node.getblockhash(PQ_HEIGHT - 1)
        node.invalidateblock(old_299)
        assert_equal(node.getblockcount(), PQ_HEIGHT - 2)
        self.log.info("Below PQHeight again: nothing that pays or spends P2MR is left in the mempool")
        assert_equal(node.getrawmempool(), [])
        assert_raises_rpc_error(-26, "p2mr-not-active", node.sendrawtransaction, pay_hex)
        assert_equal(node.gettransaction(pay)["confirmations"], 0)
        self.log.info("A different chain crosses PQHeight; the same transactions confirm on it")
        node.generatetoaddress(1, node.getnewaddress())  # 299'
        assert node.getblockhash(PQ_HEIGHT - 1) != old_299
        # The next block is PQHeight: the wallet submits its pending payments again, and both are valid now.
        self.wait_until(lambda: sorted(node.getrawmempool()) == sorted([pay, spend]))
        node.generatetoaddress(1, legacy)  # 300'
        node.generatetoaddress(1, legacy)  # 301'
        assert_equal(node.gettransaction(pay)["confirmations"], 2)
        assert_equal(node.gettransaction(spend)["confirmations"], 2)
        self.log.info("Making the first chain valid again (same length) keeps both transactions confirmed")
        node.reconsiderblock(old_299)
        assert_equal(node.getblockcount(), PQ_HEIGHT + 1)
        assert node.gettransaction(pay)["confirmations"] >= 1
        assert node.gettransaction(spend)["confirmations"] >= 1

        self.log.info("Phase A boundary: a transaction with a classical output leaves the mempool")
        node.generatetoaddress(PHASE_A - 2 - node.getblockcount(), legacy)  # 303
        utxos = [u for u in node.listunspent() if not self.is_p2mr(node, u["txid"], u["vout"]) and u["spendable"]]
        to_legacy_hex = self.spend(node, utxos[0], legacy)
        to_legacy = node.sendrawtransaction(to_legacy_hex)
        mining = node.getnewaddress()
        node.generateblock(mining, [])  # 304, empty: the next block is Phase A
        assert_equal(node.getrawmempool(), [])
        assert_raises_rpc_error(-26, "pq-output-not-p2mr", node.sendrawtransaction, to_legacy_hex)
        self.log.info("The wallet abandoned it, so its input can be spent again")
        assert any(d.get("abandoned") for d in node.gettransaction(to_legacy)["details"])
        assert any(u["txid"] == utxos[0]["txid"] and u["vout"] == utxos[0]["vout"] for u in node.listunspent())
        self.log.info("Reorganised below Phase A, the transaction is valid again")
        node.invalidateblock(node.getblockhash(PHASE_A - 1))
        assert_equal(node.sendrawtransaction(to_legacy_hex), to_legacy)
        node.generatetoaddress(1, mining)  # 304'
        assert_equal(node.gettransaction(to_legacy)["confirmations"], 1)

        self.log.info("EC switch-off boundary: a classical spend leaves the mempool")
        node.generatetoaddress(EC_OFF - 2 - node.getblockcount(), mining)  # 310
        utxos = [u for u in node.listunspent() if not self.is_p2mr(node, u["txid"], u["vout"]) and u["spendable"]]
        migrate_hex = self.spend(node, utxos[0], pq)
        # Signed and finalized before the switch-off, never broadcast: frozen after it.
        psbt = node.createpsbt([{"txid": utxos[1]["txid"], "vout": utxos[1]["vout"]}], [{pq: utxos[1]["amount"] - RAW_FEE}])
        self.presigned_classical = node.walletprocesspsbt(psbt)
        assert self.presigned_classical["complete"]
        migrate = node.sendrawtransaction(migrate_hex)
        node.generateblock(mining, [])  # 311, empty: the next block has EC switched off
        assert_equal(node.getrawmempool(), [])
        assert_raises_rpc_error(-26, "secp256k1 signatures are disabled", node.sendrawtransaction, migrate_hex)
        assert any(d.get("abandoned") for d in node.gettransaction(migrate)["details"])
        self.log.info("A block past the switch-off that contains it is invalid")
        assert_raises_rpc_error(-25, "", node.generateblock, mining, [migrate_hex])
        assert_equal(node.getblockcount(), EC_OFF - 1)
        self.log.info("Reorganised below the switch-off, the migration is valid again and confirms")
        node.invalidateblock(node.getblockhash(EC_OFF - 1))
        assert_equal(node.sendrawtransaction(migrate_hex), migrate)
        node.generatetoaddress(1, mining)  # 311'
        assert_equal(node.gettransaction(migrate)["confirmations"], 1)
        node.generatetoaddress(2, mining)  # 312, 313
        assert_equal(node.getblockcount(), EC_OFF + 1)
        self.log.info("P2MR coins are spent normally after all of it")
        final = node.sendtoaddress(pq, 1)
        node.generatetoaddress(1, mining)
        assert_equal(node.gettransaction(final)["confirmations"], 1)
        self.psbt_after_switch_off(node, pq)

        self.wallets_without_private_keys(node, pq)
        if self.is_sqlite_compiled():
            self.damaged_records(node)

    def psbt_after_switch_off(self, node, pq):
        self.log.info("After the switch-off, a finalized classical PSBT without UTXO information is never complete")
        # Signed before the switch-off: final scriptSig/witness, and no UTXO information in the PSBT.
        assert not node.finalizepsbt(self.presigned_classical["psbt"])["complete"]  # with its UTXO: frozen
        stripped = strip_psbt_utxos(node, self.presigned_classical["psbt"])
        final = node.finalizepsbt(stripped)
        assert not final["complete"]
        assert "does not spend a P2MR output" in final["warning"], final
        analysis = node.analyzepsbt(stripped)
        assert_equal(analysis["next"], "creator")
        assert "does not spend a P2MR output" in analysis["error"], analysis
        self.log.info("...and a signed P2MR PSBT without UTXO information needs an updater first")
        coin = next(u for u in node.listunspent() if u["address"] == pq)
        psbt = node.createpsbt([{"txid": coin["txid"], "vout": coin["vout"]}], [{pq: coin["amount"] - RAW_FEE}])
        signed = node.walletprocesspsbt(psbt)
        assert signed["complete"], signed
        signed["hex"] = node.finalizepsbt(signed["psbt"])["hex"]
        stripped = strip_psbt_utxos(node, signed["psbt"])
        final = node.finalizepsbt(stripped)
        assert not final["complete"]
        assert "no UTXO information" in final["warning"], final
        assert_equal(node.analyzepsbt(stripped)["next"], "updater")
        updated = node.utxoupdatepsbt(stripped)
        assert_equal(node.analyzepsbt(updated)["next"], "extractor")
        final = node.finalizepsbt(updated)
        assert final["complete"], final
        assert_equal(final["hex"], signed["hex"])

    def wallets_without_private_keys(self, node, pq):
        self.log.info("A wallet without private keys cannot create post-quantum keys")
        node.createwallet(wallet_name="watch", disable_private_keys=True)
        watch = node.get_wallet_rpc("watch")
        assert_raises_rpc_error(-4, "", watch.getnewaddress, "", "p2mr")
        assert_equal(watch.getwalletinfo()["pq_keys"], False)
        self.log.info("...but it can watch a P2MR address")
        if self.options.descriptors:
            desc = watch.getdescriptorinfo("addr(%s)" % pq)["descriptor"]
            assert_equal(watch.importdescriptors([{"desc": desc, "timestamp": 0}])[0]["success"], True)
        else:
            watch.importaddress(pq, "", True)
        info = watch.getaddressinfo(pq)
        assert info["iswatchonly"] or info["ismine"]
        coins = [u for u in watch.listunspent() if u["address"] == pq]
        assert len(coins) > 0
        assert all(not u.get("solvable", False) or self.options.descriptors for u in coins)
        raw = node.createrawtransaction([{"txid": coins[0]["txid"], "vout": coins[0]["vout"]}], [{pq: coins[0]["amount"] - RAW_FEE}])
        assert not watch.signrawtransactionwithwallet(raw)["complete"]
        if not self.options.descriptors:
            self.log.info("Watched classical coins are reported as frozen, not as trusted balance")
            watch.importaddress(self.frozen_address, "", True)
            balances = watch.getbalances()["watchonly"]
            assert balances["frozen"] > 0
            assert_equal(balances["classical"], 0)
            p2mr_total = sum(u["amount"] for u in watch.listunspent() if u["address"].startswith(P2MR_PREFIX))
            assert_equal(balances["trusted"], p2mr_total)
        node.unloadwallet("watch")

    def damaged_records(self, node):
        self.log.info("Damaged post-quantum records (sqlite wallets)")
        node.createwallet(wallet_name="pqdb", descriptors=True)
        w = node.get_wallet_rpc("pqdb")
        addresses = [w.getnewaddress() for _ in range(2)]
        assert all(a.startswith(P2MR_PREFIX) for a in addresses)
        node.unloadwallet("pqdb")
        wallets = os.path.join(node.datadir, self.chain, "wallets")
        source = os.path.join(wallets, "pqdb", "wallet.dat")

        def variant(name, statement, args):
            os.makedirs(os.path.join(wallets, name))
            path = os.path.join(wallets, name, "wallet.dat")
            shutil.copyfile(source, path)
            conn = sqlite3.connect(path)
            assert_equal(conn.execute(statement, args).rowcount, 1)
            conn.commit()
            conn.close()

        def value(key):
            conn = sqlite3.connect(source)
            row = conn.execute("SELECT value FROM main WHERE key = ?", (key,)).fetchone()
            conn.close()
            return bytes(row[0])

        def flipped(key):
            v = bytearray(value(key))
            v[-1] ^= 0x01
            return bytes(v)

        delete = "DELETE FROM main WHERE key = ?"
        update = "UPDATE main SET value = ? WHERE key = ?"
        refused = {
            "no_check": (delete, (db_key("pqcheck"),)),
            "no_secret": (delete, (db_key("pqsecret"),)),
            "no_issued_key": (delete, (db_key("pqkey", 0, 1),)),
            "bad_check": (update, (flipped(db_key("pqcheck")), db_key("pqcheck"))),
            "short_secret": (update, (b"\x1f" + value(db_key("pqsecret"))[1:32], db_key("pqsecret"))),
            "short_key": (update, (b"\x1f" + value(db_key("pqkey", 0, 3))[1:32], db_key("pqkey", 0, 3))),
        }
        for name, (statement, args) in refused.items():
            self.log.info("  %s: the wallet does not load" % name)
            variant(name, statement, args)
            assert_raises_rpc_error(-4, "Wallet corrupted", node.loadwallet, name)
            assert name not in node.listwallets()

        self.log.info("  a wrong secret: the wallet loads, hands out no address and signs nothing")
        variant("bad_secret", update, (flipped(db_key("pqsecret")), db_key("pqsecret")))
        node.loadwallet("bad_secret")
        bad = node.get_wallet_rpc("bad_secret")
        assert bad.getaddressinfo(addresses[0])["ismine"]
        assert_raises_rpc_error(-12, "does not match its keys", bad.getnewaddress)
        node.unloadwallet("bad_secret")

        self.log.info("  encrypted and locked: an address is handed out only if the stored keys match their checksum")
        node.createwallet(wallet_name="pqenc", passphrase="pass", descriptors=True)
        enc = node.get_wallet_rpc("pqenc")
        enc.walletpassphrase("pass", 600)
        enc.getnewaddress()
        node.unloadwallet("pqenc")
        enc_source = os.path.join(wallets, "pqenc", "wallet.dat")
        os.makedirs(os.path.join(wallets, "enc_bad"))
        enc_bad_path = os.path.join(wallets, "enc_bad", "wallet.dat")
        shutil.copyfile(enc_source, enc_bad_path)
        conn = sqlite3.connect(enc_bad_path)
        key = db_key("pqkey", 0, 2)
        v = bytearray(conn.execute("SELECT value FROM main WHERE key = ?", (key,)).fetchone()[0])
        v[-1] ^= 0x01
        assert_equal(conn.execute(update, (bytes(v), key)).rowcount, 1)
        conn.commit()
        conn.close()
        node.loadwallet("pqenc")
        enc = node.get_wallet_rpc("pqenc")
        enc_expected = [enc.getnewaddress() for _ in range(3)]  # locked: indexes 1, 2, 3
        node.loadwallet("enc_bad")
        enc_bad = node.get_wallet_rpc("enc_bad")
        assert_raises_rpc_error(-12, "Unlock the wallet once", enc_bad.getnewaddress)
        enc_bad.walletpassphrase("pass", 600)
        assert_equal([enc_bad.getnewaddress() for _ in range(3)], enc_expected)
        node.unloadwallet("pqenc")
        node.unloadwallet("enc_bad")

        self.log.info("  a damaged key that was not handed out yet is repaired from the secret")
        variant("bad_unissued", update, (flipped(db_key("pqkey", 0, 2)), db_key("pqkey", 0, 2)))
        node.loadwallet("pqdb")
        expected = node.get_wallet_rpc("pqdb").getnewaddress()
        node.loadwallet("bad_unissued")
        assert_equal(node.get_wallet_rpc("bad_unissued").getnewaddress(), expected)


if __name__ == '__main__':
    PQEdgeTest().main()
