// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.
//
// Test vectors for signing single-key P2MR inputs outside the node (doc/p2mr-signing.md).
// Data: test/data/p2mr_signing_vectors.json, written by this file's generator:
//   P2MR_SIGNING_VECTORS_OUT=/path/to/p2mr_signing_vectors.json test_dogecoin --run_test=p2mr_signing_tests/write_vectors
// Every field is recomputed here from the vector's inputs: with the node's code and, for the
// signature hash, with an independent implementation of the message layout the document describes.

#include <chainparams.h>
#include <core_io.h>
#include <crypto/sha256.h>
#include <crypto/slhdsa.h>
#include <hash.h>
#include <key_io.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/p2mr.h>
#include <script/script_error.h>
#include <script/standard.h>
#include <streams.h>
#include <test/data/p2mr_signing_vectors.json.h>
#include <test/util/setup_common.h>
#include <util/strencodings.h>
#include <version.h>

#include <univalue.h>

#include <boost/test/unit_test.hpp>

#include <cstdlib>
#include <fstream>

// The BIP 341/342 signature hash (script/interpreter.cpp), to build the wrong-message case.
template <class T>
bool SignatureHashSchnorr(uint256& hash_out, const ScriptExecutionData& execdata, const T& tx_to, uint32_t in_pos, uint8_t hash_type, SigVersion sigversion, const PrecomputedTransactionData& cache);

namespace {

constexpr unsigned int PQ_FLAGS = SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_TAPROOT | SCRIPT_VERIFY_P2MR;

std::vector<unsigned char> Hex(const UniValue& v) { return ParseHex(v.get_str()); }

template <typename T>
std::string SerHex(const T& obj, int version = PROTOCOL_VERSION)
{
    CDataStream ss(SER_NETWORK, version);
    ss << obj;
    return HexStr(ss);
}

uint256 Sha256(const CDataStream& ss)
{
    uint256 out;
    CSHA256().Write(reinterpret_cast<const unsigned char*>(ss.data()), ss.size()).Finalize(out.begin());
    return out;
}

uint256 TaggedSha256(const std::string& tag, Span<const unsigned char> msg)
{
    uint256 tag_hash;
    CSHA256().Write(reinterpret_cast<const unsigned char*>(tag.data()), tag.size()).Finalize(tag_hash.begin());
    uint256 out;
    CSHA256().Write(tag_hash.begin(), 32).Write(tag_hash.begin(), 32).Write(msg.data(), msg.size()).Finalize(out.begin());
    return out;
}

/** The P2MR single-key signature hash, written from doc/p2mr-signing.md and not from the interpreter:
 *  BIP 341 SigMsg with hash_type 0x00 (SIGHASH_DEFAULT), spend_type 2 (ext_flag 1, no annex), then the
 *  BIP 342 extension with key_version 1, under the "TapSighash" tag with epoch 0. */
uint256 IndependentSighash(const CMutableTransaction& tx, uint32_t n_in, const std::vector<CTxOut>& spent, const uint256& leaf_hash)
{
    CDataStream prevouts(SER_GETHASH, 0), amounts(SER_GETHASH, 0), scripts(SER_GETHASH, 0), sequences(SER_GETHASH, 0), outputs(SER_GETHASH, 0);
    for (const CTxIn& in : tx.vin) {
        prevouts << in.prevout;
        sequences << in.nSequence;
    }
    for (const CTxOut& out : spent) {
        amounts << out.nValue;
        scripts << out.scriptPubKey;
    }
    for (const CTxOut& out : tx.vout) outputs << out;

    CDataStream msg(SER_GETHASH, 0);
    msg << uint8_t{0x00};       // epoch
    msg << uint8_t{0x00};       // hash_type: SIGHASH_DEFAULT
    msg << tx.nVersion << tx.nLockTime;
    msg << Sha256(prevouts) << Sha256(amounts) << Sha256(scripts) << Sha256(sequences) << Sha256(outputs);
    msg << uint8_t{0x02};       // spend_type: ext_flag 1, no annex
    msg << n_in;
    msg << leaf_hash << uint8_t{0x01} << uint32_t{0xFFFFFFFF}; // tapleaf_hash, key_version 1, codesep_pos
    return TaggedSha256("TapSighash", Span<const unsigned char>(reinterpret_cast<const unsigned char*>(msg.data()), msg.size()));
}

bool VerifyInput(const CMutableTransaction& tx, unsigned int n_in, const std::vector<CTxOut>& spent, unsigned int flags, ScriptError& err)
{
    PrecomputedTransactionData txdata;
    txdata.Init(tx, std::vector<CTxOut>{spent});
    MutableTransactionSignatureChecker checker(&tx, n_in, spent[n_in].nValue, txdata);
    return VerifyScript(tx.vin[n_in].scriptSig, spent[n_in].scriptPubKey, &tx.vin[n_in].scriptWitness, flags, checker, &err);
}

struct KeyRef {
    std::vector<unsigned char> secret;
    uint32_t account;
    uint32_t index;
};

/** One vector: the transaction spends one P2MR input per key (amounts given), pays `outputs`, signs input n_in. */
UniValue MakeVector(const std::string& description, const std::vector<KeyRef>& keys, const std::vector<CAmount>& amounts,
                    const std::vector<CTxOut>& tx_outputs, uint32_t n_in, uint32_t locktime)
{
    std::vector<slhdsa::SecretKey> sks(keys.size());
    std::vector<p2mr::SingleKeyOutput> outs;
    std::vector<CTxOut> spent;
    for (size_t i = 0; i < keys.size(); ++i) {
        slhdsa::PublicKey pk;
        BOOST_REQUIRE(p2mr::DeriveKey(keys[i].secret, keys[i].account, keys[i].index, sks[i], pk));
        outs.push_back(p2mr::BuildSingleKeyOutput(pk));
        spent.emplace_back(amounts[i], outs.back().script_pubkey);
    }

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.nLockTime = locktime;
    for (size_t i = 0; i < keys.size(); ++i) {
        uint256 prev_txid;
        CSHA256().Write(reinterpret_cast<const unsigned char*>(description.data()), description.size()).Finalize(prev_txid.begin());
        tx.vin.emplace_back(COutPoint{prev_txid, static_cast<uint32_t>(i)}, CScript(), CTxIn::SEQUENCE_FINAL - 1);
    }
    tx.vout = tx_outputs;
    const std::string unsigned_tx = SerHex(tx, PROTOCOL_VERSION | SERIALIZE_TRANSACTION_NO_WITNESS);

    uint256 sighash;
    BOOST_REQUIRE(p2mr::SignatureHash(tx, n_in, spent, outs[n_in].leaf_hash, sighash));
    BOOST_REQUIRE(p2mr::SignInput(tx, n_in, spent, sks[n_in]));

    UniValue v(UniValue::VOBJ);
    v.pushKV("description", description);
    UniValue key(UniValue::VOBJ);
    key.pushKV("wallet_secret", HexStr(keys[n_in].secret));
    key.pushKV("account", static_cast<int64_t>(keys[n_in].account));
    key.pushKV("index", static_cast<int64_t>(keys[n_in].index));
    key.pushKV("secret_key", HexStr(sks[n_in]));
    key.pushKV("public_key", HexStr(MakeSpan(sks[n_in]).last(slhdsa::PUBLIC_KEY_SIZE)));
    v.pushKV("key", key);

    const p2mr::SingleKeyOutput& out = outs[n_in];
    const std::vector<unsigned char> padding_leaf{OP_RETURN};
    UniValue output(UniValue::VOBJ);
    output.pushKV("pq_leaf", HexStr(out.leaf));
    output.pushKV("pq_leaf_hash", HexStr(out.leaf_hash));
    output.pushKV("padding_leaf", HexStr(padding_leaf));
    output.pushKV("padding_leaf_hash", HexStr(ComputeTapleafHash(TAPROOT_LEAF_TAPSCRIPT, padding_leaf)));
    const uint256 root = ComputeP2MRMerkleRoot(out.control, out.leaf_hash);
    output.pushKV("merkle_root", HexStr(root));
    output.pushKV("script_pubkey", HexStr(out.script_pubkey));
    output.pushKV("control_block", HexStr(out.control));
    CTxDestination dest;
    BOOST_REQUIRE(ExtractDestination(out.script_pubkey, dest));
    SelectParams(CBaseChainParams::MAIN);
    output.pushKV("address_mainnet", EncodeDestination(dest));
    SelectParams(CBaseChainParams::TESTNET);
    output.pushKV("address_testnet", EncodeDestination(dest));
    SelectParams(CBaseChainParams::REGTEST);
    output.pushKV("address_regtest", EncodeDestination(dest));
    SelectParams(CBaseChainParams::MAIN);
    v.pushKV("output", output);

    UniValue spent_arr(UniValue::VARR);
    for (const CTxOut& s : spent) {
        UniValue o(UniValue::VOBJ);
        o.pushKV("amount", s.nValue);
        o.pushKV("script_pubkey", HexStr(s.scriptPubKey));
        spent_arr.push_back(o);
    }
    v.pushKV("spent_outputs", spent_arr);
    v.pushKV("unsigned_tx", unsigned_tx);
    v.pushKV("input_index", static_cast<int64_t>(n_in));
    v.pushKV("sighash", HexStr(sighash));
    UniValue witness(UniValue::VARR);
    for (const auto& item : tx.vin[n_in].scriptWitness.stack) witness.push_back(HexStr(item));
    v.pushKV("witness", witness);
    v.pushKV("signed_tx", SerHex(tx));
    return v;
}

UniValue ExpectedVectors()
{
    std::vector<unsigned char> secret_a(32), secret_b(32);
    for (int i = 0; i < 32; ++i) {
        secret_a[i] = static_cast<unsigned char>(i);
        secret_b[i] = static_cast<unsigned char>(0xa0 + i);
    }
    // A plain P2PKH output and a P2MR output as destinations.
    const CScript p2pkh = CScript() << OP_DUP << OP_HASH160 << std::vector<unsigned char>(20, 0x5e) << OP_EQUALVERIFY << OP_CHECKSIG;
    slhdsa::SecretKey sk_dest;
    slhdsa::PublicKey pk_dest;
    BOOST_REQUIRE(p2mr::DeriveKey(secret_b, 0, 7, sk_dest, pk_dest));
    const CScript p2mr_dest = p2mr::BuildSingleKeyOutput(pk_dest).script_pubkey;

    UniValue vectors(UniValue::VARR);
    vectors.push_back(MakeVector("one P2MR input, one P2PKH output",
                                 {{secret_a, 0, 0}}, {1000 * COIN}, {CTxOut{1000 * COIN - 100000, p2pkh}}, 0, 0));
    vectors.push_back(MakeVector("two P2MR inputs from different wallets, sign the second; P2MR and P2PKH outputs, locktime set",
                                 {{secret_a, 0, 1}, {secret_b, 1, 3}}, {250 * COIN, 7 * COIN + 12345},
                                 {CTxOut{200 * COIN, p2mr_dest}, CTxOut{57 * COIN, p2pkh}}, 1, 600000));
    UniValue file(UniValue::VOBJ);
    file.pushKV("_comment", "Single-key P2MR signing vectors for Pepecoin (doc/p2mr-signing.md). Generated by src/test/p2mr_signing_tests.cpp; do not edit by hand.");
    file.pushKV("vectors", vectors);
    return file;
}

UniValue FileVectors()
{
    UniValue v;
    BOOST_REQUIRE(v.read(std::string(json_tests::p2mr_signing_vectors, json_tests::p2mr_signing_vectors + sizeof(json_tests::p2mr_signing_vectors))) && v.isObject());
    return v;
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(p2mr_signing_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(write_vectors)
{
    // Only writes when asked to; the checks below run on the committed file.
    const char* path = std::getenv("P2MR_SIGNING_VECTORS_OUT");
    if (!path) return;
    std::ofstream f(path);
    f << ExpectedVectors().write(2) << "\n";
    BOOST_REQUIRE(f.good());
}

BOOST_AUTO_TEST_CASE(vectors_match_node)
{
    // The committed file equals what the node's code produces now.
    BOOST_CHECK_EQUAL(FileVectors().write(), ExpectedVectors().write());
}

BOOST_AUTO_TEST_CASE(vectors_recomputed)
{
    const UniValue vectors = FileVectors()["vectors"];
    BOOST_REQUIRE(vectors.size() >= 2);
    for (size_t vi = 0; vi < vectors.size(); ++vi) {
        const UniValue& v = vectors[vi];
        BOOST_TEST_MESSAGE(v["description"].get_str());

        // Key derivation and the output.
        const UniValue& key = v["key"];
        slhdsa::SecretKey sk;
        slhdsa::PublicKey pk;
        BOOST_REQUIRE(p2mr::DeriveKey(Hex(key["wallet_secret"]), key["account"].get_int(), key["index"].get_int(), sk, pk));
        BOOST_CHECK_EQUAL(HexStr(sk), key["secret_key"].get_str());
        BOOST_CHECK_EQUAL(HexStr(pk), key["public_key"].get_str());

        const UniValue& output = v["output"];
        std::vector<unsigned char> leaf{PQ_ALG_SLHDSA_SHA2_128S};
        leaf.insert(leaf.end(), pk.begin(), pk.end());
        BOOST_CHECK_EQUAL(HexStr(leaf), output["pq_leaf"].get_str());
        const uint256 leaf_hash = ComputeTapleafHash(P2MR_LEAF_PQ, leaf);
        BOOST_CHECK_EQUAL(HexStr(leaf_hash), output["pq_leaf_hash"].get_str());
        // Independently: TapLeaf tagged hash of leaf_version || compact_size(len) || leaf.
        std::vector<unsigned char> leaf_msg{P2MR_LEAF_PQ, static_cast<unsigned char>(leaf.size())};
        leaf_msg.insert(leaf_msg.end(), leaf.begin(), leaf.end());
        BOOST_CHECK(TaggedSha256("TapLeaf", leaf_msg) == leaf_hash);
        const std::vector<unsigned char> padding_msg{TAPROOT_LEAF_TAPSCRIPT, 0x01, OP_RETURN};
        const uint256 padding_hash = TaggedSha256("TapLeaf", padding_msg);
        BOOST_CHECK_EQUAL(HexStr(padding_hash), output["padding_leaf_hash"].get_str());
        // TapBranch of the two hashes, smaller first.
        std::vector<unsigned char> branch;
        const bool leaf_first = std::lexicographical_compare(leaf_hash.begin(), leaf_hash.end(), padding_hash.begin(), padding_hash.end());
        const uint256& a = leaf_first ? leaf_hash : padding_hash;
        const uint256& b = leaf_first ? padding_hash : leaf_hash;
        branch.insert(branch.end(), a.begin(), a.end());
        branch.insert(branch.end(), b.begin(), b.end());
        const uint256 root = TaggedSha256("TapBranch", branch);
        BOOST_CHECK_EQUAL(HexStr(root), output["merkle_root"].get_str());
        std::vector<unsigned char> spk{0x52, 0x20}; // OP_2, push 32
        spk.insert(spk.end(), root.begin(), root.end());
        BOOST_CHECK_EQUAL(HexStr(spk), output["script_pubkey"].get_str());
        std::vector<unsigned char> control{static_cast<unsigned char>(P2MR_LEAF_PQ | 1)};
        control.insert(control.end(), padding_hash.begin(), padding_hash.end());
        BOOST_CHECK_EQUAL(HexStr(control), output["control_block"].get_str());
        SelectParams(CBaseChainParams::MAIN);
        BOOST_CHECK(GetScriptForDestination(DecodeDestination(output["address_mainnet"].get_str())) == CScript(spk.begin(), spk.end()));
        SelectParams(CBaseChainParams::TESTNET);
        BOOST_CHECK(GetScriptForDestination(DecodeDestination(output["address_testnet"].get_str())) == CScript(spk.begin(), spk.end()));
        SelectParams(CBaseChainParams::REGTEST);
        BOOST_CHECK(GetScriptForDestination(DecodeDestination(output["address_regtest"].get_str())) == CScript(spk.begin(), spk.end()));
        SelectParams(CBaseChainParams::MAIN);

        // The transaction and the signature hash.
        std::vector<CTxOut> spent;
        for (const UniValue& s : v["spent_outputs"].getValues()) {
            const std::vector<unsigned char> script = Hex(s["script_pubkey"]);
            spent.emplace_back(s["amount"].get_int64(), CScript(script.begin(), script.end()));
        }
        const uint32_t n_in = v["input_index"].get_int();
        BOOST_REQUIRE(spent[n_in].scriptPubKey == CScript(spk.begin(), spk.end()));
        CMutableTransaction tx;
        BOOST_REQUIRE(DecodeHexTx(tx, v["unsigned_tx"].get_str(), /*try_no_witness=*/true, /*try_witness=*/false));
        BOOST_REQUIRE_EQUAL(tx.vin.size(), spent.size());
        uint256 sighash;
        BOOST_REQUIRE(p2mr::SignatureHash(tx, n_in, spent, leaf_hash, sighash));
        BOOST_CHECK_EQUAL(HexStr(sighash), v["sighash"].get_str());
        BOOST_CHECK(IndependentSighash(tx, n_in, spent, leaf_hash) == sighash);

        // The signature: SLH-DSA-SHA2-128s, pure, empty context, deterministic, message = the 32-byte sighash.
        const UniValue& witness = v["witness"];
        BOOST_REQUIRE_EQUAL(witness.size(), 3U);
        const std::vector<unsigned char> sig = Hex(witness[0]);
        BOOST_CHECK_EQUAL(sig.size(), slhdsa::SIGNATURE_SIZE);
        std::vector<unsigned char> resig;
        BOOST_REQUIRE(slhdsa::Sign(sk, sighash, resig));
        BOOST_CHECK(resig == sig);
        BOOST_CHECK(slhdsa::Verify(pk, sighash, sig));
        BOOST_CHECK_EQUAL(witness[1].get_str(), HexStr(leaf));
        BOOST_CHECK_EQUAL(witness[2].get_str(), HexStr(control));

        // The signed transaction verifies, before and after the classical switch-off.
        CMutableTransaction signed_tx;
        BOOST_REQUIRE(DecodeHexTx(signed_tx, v["signed_tx"].get_str(), /*try_no_witness=*/false, /*try_witness=*/true));
        BOOST_CHECK(signed_tx.vin[n_in].scriptWitness.stack == std::vector<std::vector<unsigned char>>({sig, leaf, control}));
        ScriptError err;
        BOOST_CHECK(VerifyInput(signed_tx, n_in, spent, PQ_FLAGS, err));
        BOOST_CHECK(VerifyInput(signed_tx, n_in, spent, PQ_FLAGS | SCRIPT_VERIFY_NO_EC, err));

        // What an outside implementation gets wrong must fail.
        {
            CMutableTransaction t = signed_tx;
            t.vin[n_in].scriptWitness.stack[0][100] ^= 0x01; // flipped signature byte
            BOOST_CHECK(!VerifyInput(t, n_in, spent, PQ_FLAGS, err));
        }
        {
            CMutableTransaction t = signed_tx;
            t.vin[n_in].scriptWitness.stack[0].push_back(0x01); // a sighash type byte (SIGHASH_ALL) appended
            BOOST_CHECK(!VerifyInput(t, n_in, spent, PQ_FLAGS, err));
            BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_SIG_SIZE);
        }
        {
            std::vector<CTxOut> changed = spent;
            changed[n_in].nValue += 1; // the amount signed differs from the amount spent
            BOOST_CHECK(!VerifyInput(signed_tx, n_in, changed, PQ_FLAGS, err));
        }
        {
            CMutableTransaction t = signed_tx;
            t.vin[n_in].scriptWitness.stack[2][0] = P2MR_LEAF_PQ; // control byte low bit 0
            BOOST_CHECK(!VerifyInput(t, n_in, spent, PQ_FLAGS, err));
            BOOST_CHECK_EQUAL(err, SCRIPT_ERR_P2MR_BAD_CONTROL_BYTE);
        }
        {
            // A signature over a tapscript-style message (key_version 0) is not valid for the PQ leaf.
            ScriptExecutionData execdata;
            execdata.m_annex_init = true;
            execdata.m_annex_present = false;
            execdata.m_tapleaf_hash_init = true;
            execdata.m_tapleaf_hash = leaf_hash;
            execdata.m_codeseparator_pos_init = true;
            execdata.m_codeseparator_pos = 0xFFFFFFFFUL;
            CMutableTransaction t = tx;
            for (CTxIn& in : t.vin) in.scriptWitness.stack.emplace_back();
            PrecomputedTransactionData txdata;
            txdata.Init(t, std::vector<CTxOut>{spent});
            uint256 tapscript_hash;
            BOOST_REQUIRE(SignatureHashSchnorr(tapscript_hash, execdata, tx, n_in, SIGHASH_DEFAULT, SigVersion::TAPSCRIPT, txdata));
            BOOST_CHECK(tapscript_hash != sighash);
            std::vector<unsigned char> wrong_sig;
            BOOST_REQUIRE(slhdsa::Sign(sk, tapscript_hash, wrong_sig));
            CMutableTransaction s = signed_tx;
            s.vin[n_in].scriptWitness.stack[0] = wrong_sig;
            BOOST_CHECK(!VerifyInput(s, n_in, spent, PQ_FLAGS, err));
        }
    }
}

BOOST_AUTO_TEST_CASE(depth_zero_is_anyone_can_spend)
{
    // The warning of doc/p2mr-signing.md: a P2MR output built from the PQ leaf ALONE (Merkle root = leaf
    // hash, 1-byte control block) can be spent by anyone, without a signature, until the switch-off,
    // and is frozen after it. The node's wallet never builds one (BuildSingleKeyOutput adds the padding leaf).
    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    BOOST_REQUIRE(p2mr::DeriveKey(std::vector<unsigned char>(32, 0x33), 0, 0, sk, pk));
    std::vector<unsigned char> leaf{PQ_ALG_SLHDSA_SHA2_128S};
    leaf.insert(leaf.end(), pk.begin(), pk.end());
    const uint256 leaf_hash = ComputeTapleafHash(P2MR_LEAF_PQ, leaf);
    const CScript spk = CScript() << OP_2 << std::vector<unsigned char>(leaf_hash.begin(), leaf_hash.end());
    CScriptWitness wit;
    wit.stack = {std::vector<unsigned char>{}, leaf, std::vector<unsigned char>{static_cast<unsigned char>(P2MR_LEAF_PQ | 1)}};
    ScriptError err;
    BOOST_CHECK(VerifyScript(CScript(), spk, &wit, PQ_FLAGS, BaseSignatureChecker(), &err));
    BOOST_CHECK(!VerifyScript(CScript(), spk, &wit, PQ_FLAGS | SCRIPT_VERIFY_NO_EC, BaseSignatureChecker(), &err));
}

BOOST_AUTO_TEST_SUITE_END()
