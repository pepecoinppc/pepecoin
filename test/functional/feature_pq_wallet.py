#!/usr/bin/env python3
# Copyright (c) 2026 The Pepecoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""Post-quantum upgrade end to end with the wallet: migrate coins to post-quantum (P2MR) addresses and
spend them.

Stages on this regtest chain: PQHeight 300, Phase A 305, EC switch-off 312. They come after the coinbase
maturity (240) so the wallet has spendable coins before the first stage.
"""
from decimal import Decimal
import os
import shutil

from test_framework.auxpow import compute_auxpow, reverse_hex
from test_framework.test_framework import BitcoinTestFramework
from test_framework.segwit_addr import encode_segwit_address
from test_framework.util import assert_equal, assert_greater_than, assert_raises_rpc_error

PQ_HEIGHT = 300
PHASE_A = 305
EC_OFF = 312
P2MR_PREFIX = "rpep1z"
CHAIN_ID = 63  # Pepecoin AuxPoW chain ID
# Fee of the hand-made transactions. A single-key P2MR spend is about 2.1 kvB (7,856-byte signature).
RAW_FEE = Decimal("0.1")
PQ_KEYPOOL = 20  # -pqkeypool of the test framework


class PQWalletTest(BitcoinTestFramework):
    def set_test_params(self):
        self.setup_clean_chain = True
        self.num_nodes = 2
        args = ["-pqheight=%d" % PQ_HEIGHT, "-pqphaseadelay=%d" % (PHASE_A - PQ_HEIGHT), "-pqecoffdelay=%d" % (EC_OFF - PQ_HEIGHT),
                "-whitelist=noban@127.0.0.1", "-txindex=1"]
        self.extra_args = [args, args]

    def skip_test_if_missing_module(self):
        self.skip_if_no_wallet()

    def is_p2mr(self, node, txid, vout):
        spk = node.getrawtransaction(txid, True)["vout"][vout]["scriptPubKey"]
        return spk["hex"].startswith("5220") and len(spk["hex"]) == 68

    def mine_aux(self, node):
        """Mine one block through getauxblock; returns the scriptPubKey (JSON) its coinbase pays."""
        aux = node.getauxblock()
        assert_equal(aux["chainid"], CHAIN_ID)
        assert_equal(node.getauxblock(), aux)  # the same payout as long as no block was found
        assert node.getauxblock(aux["hash"], compute_auxpow(aux["hash"], reverse_hex(aux["target"]), True))
        assert_equal(node.getbestblockhash(), aux["hash"])
        self.sync_all()
        return node.getblock(aux["hash"], 2)["tx"][0]["vout"][0]["scriptPubKey"]

    def run_test(self):
        node, other = self.nodes
        legacy = node.getnewaddress()
        assert not legacy.startswith(P2MR_PREFIX)
        node.generatetoaddress(295, legacy)
        assert_equal(node.getblockcount(), 295)

        self.log.info("Before activation: the wallet hands out no P2MR address, and paying to one is refused")
        assert_raises_rpc_error(-4, "not available before the post-quantum upgrade activates", node.getnewaddress, "", "p2mr")
        assert_equal(node.getwalletinfo()["pq_keys"], False)
        early_backup = os.path.join(self.nodes[1].datadir, "before-pq-keys.dat")
        node.backupwallet(early_backup)  # restored at the end: it has no post-quantum record at all
        self.log.info("keypoolrefill prepares the post-quantum keys ahead of time, still without an address")
        node.keypoolrefill()
        assert_equal(node.getwalletinfo()["pq_keys"], True)  # the downgrade guard is set and reported
        assert_equal(other.getwalletinfo()["pq_keys"], False)
        assert_raises_rpc_error(-4, "not available before the post-quantum upgrade activates", node.getnewaddress, "", "p2mr")
        pq_early = encode_segwit_address("rpep", 2, bytes([0x11] * 32))  # somebody else's P2MR address
        assert pq_early.startswith(P2MR_PREFIX)
        assert_equal(node.getaddressinfo(pq_early)["witness_version"], 2)
        assert_raises_rpc_error(-8, "cannot be paid before the post-quantum upgrade activates", node.createauxblock, pq_early)
        tmpl = node.getblocktemplate({"rules": ["segwit"]})
        assert_equal(tmpl["coinbase_p2mr_allowed"], False)
        assert_equal(tmpl["coinbase_p2mr_required"], False)
        assert_equal(tmpl["pq_phase_a_height"], PHASE_A)
        assert_raises_rpc_error(-6, "cannot be paid before the post-quantum upgrade activates", node.sendtoaddress, pq_early, 1)
        assert_equal(node.getrawmempool(), [])
        self.log.info("The same holds for outputs the wallet adds itself: custom change")
        raw = node.createrawtransaction([], [{legacy: 1}])
        assert_raises_rpc_error(-4, "cannot be paid before the post-quantum upgrade activates", node.fundrawtransaction, raw, {"changeAddress": pq_early})
        self.log.info("Holding post-quantum keys does not break classical PSBT signing")
        psbt = node.walletcreatefundedpsbt([], [{legacy: 1}])["psbt"]
        assert node.walletprocesspsbt(psbt)["complete"]
        self.log.info("New addresses are still classical, and so is the getauxblock payout")
        assert not node.getnewaddress().startswith(P2MR_PREFIX)
        assert not node.getrawchangeaddress().startswith(P2MR_PREFIX)
        if self.options.descriptors:
            # getauxblock pays to a key of the legacy key pool; a descriptor wallet has none before PQHeight.
            assert_raises_rpc_error(-32603, "No coinbase script available", node.getauxblock)
            node.generatetoaddress(1, legacy)
        else:
            assert_equal(self.mine_aux(node)["type"], "pubkey")
        assert_equal(node.getblockcount(), 296)

        self.log.info("At PQHeight new addresses and change are P2MR")
        assert "classical" not in node.getbalances()["mine"]  # nothing to report before the upgrade
        node.generatetoaddress(PQ_HEIGHT - 1 - node.getblockcount(), legacy)
        self.log.info("The wallet reports what is still to migrate, and how long is left")
        mine = node.getbalances()["mine"]
        assert_equal(mine["classical"], mine["trusted"] + mine["immature"])
        assert_equal(mine["classical_immature"], mine["immature"])  # newly mined, cannot be moved yet
        assert_equal(mine["frozen"], 0)
        assert_equal(mine["classical_switchoff_height"], EC_OFF)
        assert_equal(mine["classical_blocks_left"], EC_OFF - PQ_HEIGHT)
        pq1 = node.getnewaddress()
        assert pq1.startswith(P2MR_PREFIX)
        assert node.getnewaddress("", "legacy").startswith(P2MR_PREFIX)  # whatever type is asked for
        assert node.getrawchangeaddress().startswith(P2MR_PREFIX)
        txid = node.sendtoaddress(pq1, 10)
        tx = node.getrawtransaction(txid, True)
        assert_equal(len(tx["vout"]), 2)
        for i in range(2):
            assert self.is_p2mr(node, txid, i)  # the payment and the change
            assert_equal(tx["vout"][i]["scriptPubKey"]["type"], "witness_v2_p2mr")
        self.sync_mempools()
        self.log.info("From PQHeight getauxblock pays the coinbase to a wallet P2MR address")
        aux_spk1 = self.mine_aux(node)  # 300
        assert_equal(aux_spk1["type"], "witness_v2_p2mr")
        assert node.getaddressinfo(aux_spk1["addresses"][0])["ismine"]
        assert_equal(node.getblockcount(), PQ_HEIGHT)
        assert_equal(node.gettransaction(txid)["confirmations"], 1)

        self.log.info("Spend a P2MR output: raw transaction signed by the wallet")
        utxo = next(u for u in node.listunspent() if u["txid"] == txid and u["amount"] == Decimal("10"))
        assert utxo["spendable"] and utxo["solvable"]
        dest = other.getnewaddress()
        assert dest.startswith(P2MR_PREFIX)
        raw = node.createrawtransaction([{"txid": utxo["txid"], "vout": utxo["vout"]}], [{dest: Decimal("10") - RAW_FEE}])
        self.log.info("A previous output given without its amount cannot be signed for")
        spk = node.getrawtransaction(utxo["txid"], True)["vout"][utxo["vout"]]["scriptPubKey"]["hex"]
        no_amount = node.signrawtransactionwithwallet(raw, [{"txid": utxo["txid"], "vout": utxo["vout"], "scriptPubKey": spk}])
        assert not no_amount["complete"]
        assert "amount of every input" in no_amount["errors"][0]["error"]
        single = node.signrawtransactionwithwallet(raw, [], "SINGLE")
        assert not single["complete"]
        assert "DEFAULT/ALL" in single["errors"][0]["error"]
        signed = node.signrawtransactionwithwallet(raw)
        assert signed["complete"], signed
        decoded = node.decoderawtransaction(signed["hex"])
        assert_equal(len(bytes.fromhex(decoded["vin"][0]["txinwitness"][0])), 7856)  # SLH-DSA-SHA2-128s signature
        node.sendrawtransaction(signed["hex"])
        self.sync_mempools()
        node.generatetoaddress(1, legacy)  # 301
        self.sync_all()
        assert_equal(other.getbalance(), Decimal("10") - RAW_FEE)

        self.log.info("Spend through coin selection: P2MR and legacy inputs in one transaction")
        node.sendtoaddress(pq1, 20)
        self.sync_mempools()
        self.log.info("The other wallet spends its P2MR coin with sendtoaddress (fee estimated for the large witness)")
        back = other.sendtoaddress(node.getnewaddress(), Decimal("5"))
        fee = -other.gettransaction(back)["fee"]
        assert_greater_than(fee, Decimal("0.0004"))  # about 2.1 kvB at the framework's 0.0002/kvB
        assert_greater_than(Decimal("0.0005"), fee)
        self.sync_mempools()
        node.generatetoaddress(PHASE_A - 1 - node.getblockcount(), legacy)  # 304
        self.sync_all()
        assert_equal(other.gettransaction(back)["confirmations"] > 0, True)

        self.log.info("Phase A: every new output must be P2MR, including the coinbase")
        assert_raises_rpc_error(-6, "can only be sent to post-quantum", node.sendtoaddress, legacy, 1)
        assert_raises_rpc_error(-1, "pq-output-not-p2mr", node.generatetoaddress, 1, legacy)
        assert_raises_rpc_error(-8, "must be paid to a post-quantum", node.createauxblock, legacy)
        assert_equal(node.getblocktemplate({"rules": ["segwit"]})["coinbase_p2mr_required"], True)
        assert_equal(node.getblocktemplate({"rules": ["segwit"]})["coinbase_p2mr_allowed"], True)
        mining_addr = node.getnewaddress()
        node.generatetoaddress(1, mining_addr)  # 305
        self.log.info("getauxblock keeps working, with a new P2MR address after each block it found")
        self.log.info("...and its block includes a pending P2MR spend (a SegWit transaction)")
        pq_coin = next(u for u in node.listunspent() if self.is_p2mr(node, u["txid"], u["vout"]) and u["amount"] >= 1)
        raw_aux = node.createrawtransaction([{"txid": pq_coin["txid"], "vout": pq_coin["vout"]}], [{node.getnewaddress(): pq_coin["amount"] - RAW_FEE}])
        in_aux = node.sendrawtransaction(node.signrawtransactionwithwallet(raw_aux)["hex"])
        aux_spk2 = self.mine_aux(node)  # 306
        assert_equal(node.gettransaction(in_aux)["confirmations"], 1)
        assert_equal(node.getrawmempool(), [])
        assert_equal(aux_spk2["type"], "witness_v2_p2mr")
        assert aux_spk2["hex"] != aux_spk1["hex"]
        assert node.getaddressinfo(aux_spk2["addresses"][0])["ismine"]
        self.log.info("Legacy coins can still be moved into P2MR (the migration)")
        migrate = node.sendtoaddress(node.getnewaddress(), 30)
        self.sync_mempools()
        node.generatetoaddress(1, mining_addr)  # 307
        assert_equal(node.gettransaction(migrate)["confirmations"], 1)

        self.log.info("Wallet encryption: locked wallets cannot sign P2MR inputs, unlocked ones can")
        node.encryptwallet("pass")
        utxo = next(u for u in node.listunspent() if self.is_p2mr(node, u["txid"], u["vout"]) and u["amount"] >= 1)
        raw = node.createrawtransaction([{"txid": utxo["txid"], "vout": utxo["vout"]}], [{pq1: utxo["amount"] - RAW_FEE}])
        assert_raises_rpc_error(-13, "Please enter the wallet passphrase", node.signrawtransactionwithwallet, raw)
        node.walletpassphrase("pass", 600)
        signed = node.signrawtransactionwithwallet(raw)
        assert signed["complete"], signed
        node.sendrawtransaction(signed["hex"])
        self.sync_mempools()

        self.log.info("Restart: keys, addresses and balances survive, also while locked")
        balance_before = node.getbalance()
        self.restart_node(0)
        self.connect_nodes(0, 1)
        assert node.getaddressinfo(pq1)["ismine"]
        assert_equal(node.getwalletinfo()["pq_keys"], True)
        assert_equal(node.getbalance(), balance_before)
        assert node.getnewaddress().startswith(P2MR_PREFIX)  # from the stored lookahead, wallet locked
        self.log.info("A locked wallet cannot sign, and signs again after unlocking")
        raw = node.createrawtransaction([{"txid": signed_txid, "vout": 0} for signed_txid in [node.decoderawtransaction(signed["hex"])["txid"]]],
                                        [{pq1: utxo["amount"] - 2 * RAW_FEE}])
        assert_raises_rpc_error(-13, "Please enter the wallet passphrase", node.signrawtransactionwithwallet, raw)
        assert_raises_rpc_error(-14, "wallet passphrase entered was incorrect", node.walletpassphrase, "wrong", 600)
        node.walletpassphrase("pass", 600)
        assert node.signrawtransactionwithwallet(raw)["complete"]

        self.log.info("A backup made now restores the post-quantum keys: same addresses, same balance")
        backup = os.path.join(self.nodes[1].datadir, "pq-backup.dat")
        node.backupwallet(backup)
        self.log.info("After the backup, a payment arrives at an address beyond the backup's key pool")
        far = [node.getnewaddress() for _ in range(PQ_KEYPOOL + 10)][-1]
        far_amount = Decimal("7")
        far_txid = node.sendtoaddress(far, far_amount)
        self.sync_mempools()
        node.generatetoaddress(1, mining_addr)
        self.sync_all()
        assert_equal(node.gettransaction(far_txid)["confirmations"], 1)
        restored_dir = os.path.join(self.nodes[1].datadir, self.chain, "wallets", "restored")
        os.makedirs(restored_dir)
        shutil.copyfile(backup, os.path.join(restored_dir, self.wallet_data_filename))
        other.loadwallet("restored")
        restored = other.get_wallet_rpc("restored")
        assert_equal(restored.getwalletinfo()["pq_keys"], True)
        assert restored.getaddressinfo(pq1)["ismine"]
        assert_equal(restored.getbalance(), node.getbalance() - far_amount)
        self.log.info("The restored wallet signs for the P2MR coin too")
        assert_raises_rpc_error(-13, "Please enter the wallet passphrase", restored.signrawtransactionwithwallet, raw)
        restored.walletpassphrase("pass", 600)
        assert restored.signrawtransactionwithwallet(raw)["complete"]
        self.log.info("A full rescan finds the same P2MR coins, but not the one beyond the key pool")
        restored.rescanblockchain()
        assert not restored.getaddressinfo(far)["ismine"]
        assert_equal(restored.getbalance(), node.getbalance() - far_amount)
        self.log.info("Extending the pool (keypoolrefill) and rescanning recovers it")
        restored.keypoolrefill(PQ_KEYPOOL + 20)
        assert restored.getaddressinfo(far)["ismine"]
        restored.rescanblockchain()
        assert_equal(restored.getbalance(), node.getbalance())
        other.unloadwallet("restored")

        self.log.info("The post-quantum secret can be exported and imported into another wallet")
        exported = node.exportpqsecret()
        assert_equal(len(exported["secret"]), 64)
        assert_greater_than(exported["next_receive"], PQ_KEYPOOL)
        other.createwallet(wallet_name="imported")
        imported = other.get_wallet_rpc("imported")
        assert_raises_rpc_error(-4, "has no post-quantum keys", imported.exportpqsecret)
        assert_raises_rpc_error(-8, "64 hexadecimal characters", imported.importpqsecret, "abcd")
        assert_equal(len(exported["fingerprint"]), 8)
        wrong = "%08x" % (int(exported["fingerprint"], 16) ^ 1)
        assert_raises_rpc_error(-4, "does not have the given fingerprint", imported.importpqsecret, exported["secret"], 0, 0, wrong)
        assert_equal(imported.getwalletinfo()["pq_keys"], False)
        imported.importpqsecret(exported["secret"], exported["next_receive"], exported["next_change"], exported["fingerprint"])
        self.log.info("With the counters, the imported wallet does not hand out an address that was already given")
        again = imported.exportpqsecret()
        assert_equal((again["next_receive"], again["next_change"], again["fingerprint"]),
                     (exported["next_receive"], exported["next_change"], exported["fingerprint"]))
        assert_equal(imported.getnewaddress(), node.getnewaddress())
        assert_equal(imported.getwalletinfo()["pq_keys"], True)
        assert imported.getaddressinfo(pq1)["ismine"] and imported.getaddressinfo(far)["ismine"]
        def p2mr_coins(w):
            return sorted((u["txid"], u["vout"]) for u in w.listunspent() if self.is_p2mr(node, u["txid"], u["vout"]))
        assert_greater_than(len(p2mr_coins(node)), 1)
        assert_equal(p2mr_coins(imported), p2mr_coins(node))  # the rescan found every post-quantum coin
        assert_equal(imported.exportpqsecret()["secret"], exported["secret"])
        assert_raises_rpc_error(-4, "already has post-quantum keys in use", imported.importpqsecret, exported["secret"])
        self.log.info("The imported keys sign")
        coin = imported.listunspent()[0]
        raw_imp = imported.createrawtransaction([{"txid": coin["txid"], "vout": coin["vout"]}], [{pq1: coin["amount"] - RAW_FEE}])
        assert imported.signrawtransactionwithwallet(raw_imp)["complete"]
        other.unloadwallet("imported")

        self.log.info("A backup made before the post-quantum keys existed does not hold them: the secret is random, never derived from the HD seed")
        early_dir = os.path.join(self.nodes[1].datadir, self.chain, "wallets", "early")
        os.makedirs(early_dir)
        shutil.copyfile(early_backup, os.path.join(early_dir, self.wallet_data_filename))
        other.loadwallet("early")
        early = other.get_wallet_rpc("early")
        assert_equal(early.getwalletinfo()["pq_keys"], False)
        assert not early.getaddressinfo(pq1)["ismine"]
        assert_equal(p2mr_coins(early), [])
        early.keypoolrefill()  # the same HD seed, but new post-quantum keys
        assert early.exportpqsecret()["secret"] != exported["secret"]
        assert not early.getaddressinfo(pq1)["ismine"]
        other.unloadwallet("early")
        self.log.info("...the exported secret is what restores them (or a backup made after the keys were created)")
        os.makedirs(early_dir + "2")
        shutil.copyfile(early_backup, os.path.join(early_dir + "2", self.wallet_data_filename))
        other.loadwallet("early2")
        early2 = other.get_wallet_rpc("early2")
        early2.importpqsecret(exported["secret"], exported["next_receive"], exported["next_change"], exported["fingerprint"])
        assert early2.getaddressinfo(pq1)["ismine"]
        found = p2mr_coins(early2)
        assert_greater_than(len(found), 0)
        assert set(found) <= set(p2mr_coins(node))
        other.unloadwallet("early2")
        self.log.info("A blank wallet with an imported secret hands out post-quantum receive and change addresses")
        other.createwallet(wallet_name="blank", blank=True)
        blank = other.get_wallet_rpc("blank")
        assert_raises_rpc_error(-4, "has no available keys", blank.getnewaddress)
        blank.importpqsecret(exported["secret"], exported["next_receive"], exported["next_change"], exported["fingerprint"])
        assert blank.getnewaddress().startswith(P2MR_PREFIX)
        assert blank.getrawchangeaddress().startswith(P2MR_PREFIX)
        blank.keypoolrefill(20)  # derives post-quantum keys; there is no classical pool to fill
        assert_equal(blank.exportpqsecret()["fingerprint"], exported["fingerprint"])
        other.unloadwallet("blank")
        node.walletlock()
        assert_raises_rpc_error(-13, "Please enter the wallet passphrase", node.exportpqsecret)
        node.walletpassphrase("pass", 600)

        self.log.info("Post-quantum keys created in an encrypted wallet: only while it is unlocked")
        other.createwallet(wallet_name="crypted", passphrase="pass2")
        crypted = other.get_wallet_rpc("crypted")
        assert_equal(crypted.getwalletinfo()["pq_keys"], False)
        assert_raises_rpc_error(-4, "unlock the wallet first", crypted.getnewaddress, "", "p2mr")
        assert_raises_rpc_error(-12, "unlock the wallet first", crypted.getnewaddress)  # P2MR is the only kind now
        assert_equal(crypted.getwalletinfo()["pq_keys"], False)
        crypted.walletpassphrase("pass2", 600)
        pq_crypted = crypted.getnewaddress()
        assert pq_crypted.startswith(P2MR_PREFIX)
        assert_equal(crypted.getwalletinfo()["pq_keys"], True)
        other.unloadwallet("crypted")
        other.loadwallet("crypted")
        crypted = other.get_wallet_rpc("crypted")
        assert crypted.getaddressinfo(pq_crypted)["ismine"]
        pq_locked = crypted.getnewaddress()  # locked: from the stored lookahead
        assert pq_locked.startswith(P2MR_PREFIX) and pq_locked != pq_crypted
        assert_raises_rpc_error(-14, "wallet passphrase entered was incorrect", crypted.walletpassphrase, "pass", 600)
        crypted.walletpassphrase("pass2", 600)
        other.unloadwallet("crypted")

        self.log.info("EC switch-off: legacy coins are frozen, P2MR coins keep working")
        node.generatetoaddress(EC_OFF - 1 - node.getblockcount(), mining_addr)  # 311
        self.sync_all()
        legacy_utxos = [u for u in node.listunspent() if not self.is_p2mr(node, u["txid"], u["vout"])]
        assert_greater_than(len(legacy_utxos), 0)
        assert all(not u["spendable"] for u in legacy_utxos)
        u = legacy_utxos[0]
        raw = node.createrawtransaction([{"txid": u["txid"], "vout": u["vout"]}], [{pq1: u["amount"] - RAW_FEE}])
        frozen = node.signrawtransactionwithwallet(raw)
        assert not frozen["complete"]  # signed, but not spendable any more: the wallet says so
        assert "disabled" in frozen["errors"][0]["error"]
        assert_raises_rpc_error(-26, "secp256k1 signatures are disabled", node.sendrawtransaction, frozen["hex"])
        self.log.info("The same through PSBT: not complete")
        frozen_psbt = node.walletprocesspsbt(node.converttopsbt(raw))
        assert not frozen_psbt["complete"]
        finalized = node.finalizepsbt(frozen_psbt["psbt"])
        assert not finalized["complete"]
        assert "frozen" in finalized["warning"]
        assert "hex" not in finalized
        final = node.sendtoaddress(other.getnewaddress(), 3)  # coin selection uses P2MR coins only
        for vin in node.getrawtransaction(final, True)["vin"]:
            assert self.is_p2mr(node, vin["txid"], vin["vout"])
        self.sync_mempools()
        node.generatetoaddress(2, mining_addr)  # 312, 313
        self.sync_all()
        assert_equal(node.gettransaction(final)["confirmations"], 2)
        self.log.info("Frozen coins are reported on their own and are in no other balance")
        mine = node.getbalances()["mine"]
        assert_greater_than(mine["frozen"], 0)
        assert_equal(mine["classical"], 0)
        assert_equal(mine["classical_immature"], 0)
        assert_equal(mine["classical_blocks_left"], 0)
        spendable = [u for u in node.listunspent() if u["spendable"]]
        assert all(self.is_p2mr(node, u["txid"], u["vout"]) for u in spendable)
        assert_equal(mine["trusted"], sum(u["amount"] for u in spendable))
        assert_equal(node.getbalance(), mine["trusted"])
        frozen_utxos = [u for u in node.listunspent() if not u["spendable"]]
        assert_greater_than(mine["frozen"] + Decimal("0.00000001"), sum(u["amount"] for u in frozen_utxos))
        assert_raises_rpc_error(-6, "frozen by the post-quantum upgrade", node.sendtoaddress, pq1, mine["trusted"] + 1)
        assert_equal(other.getblockcount(), EC_OFF + 1)

        self.log.info("A pool wallet that is locked: no keys, a clear error; with keys, mining never stops")
        self.restart_node(1, extra_args=self.extra_args[1] + ["-pqkeypool=2"])
        self.connect_nodes(0, 1)
        other.createwallet(wallet_name="pool", passphrase="pass3")
        pool = other.get_wallet_rpc("pool")
        assert_raises_rpc_error(-12, "unlock it and call keypoolrefill", pool.getauxblock)
        pool.walletpassphrase("pass3", 600)
        pool.keypoolrefill()
        pool.walletlock()
        spks = [self.mine_aux(pool)["hex"] for _ in range(4)]
        assert spks[0] != spks[1]  # two keys were prepared
        assert_equal(spks[2], spks[1])  # pool used up while locked: the last address is paid again
        assert_equal(spks[3], spks[1])
        pool.walletpassphrase("pass3", 600)
        assert self.mine_aux(pool)["hex"] not in spks  # unlocked: new addresses again


if __name__ == '__main__':
    PQWalletTest().main()
