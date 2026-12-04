// Copyright (c) 2026 The Pepecoin developers
// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.
//
// Single-key P2MR output, key derivation and input signing (script/p2mr.h). Ported from Pepecoin
// (PEPE-PQ-001 W4a). Pepecoin uses leaf version P2MR_LEAF_PQ (0xc4) for the post-quantum leaf.

#include <chainparams.h>
#include <key_io.h>
#include <script/interpreter.h>
#include <script/p2mr.h>
#include <script/script_error.h>
#include <script/standard.h>
#include <test/util/setup_common.h>
#include <util/strencodings.h>

#include <key.h>
#include <wallet/pqscriptpubkeyman.h>
#include <wallet/crypter.h>
#include <boost/test/unit_test.hpp>

namespace {

constexpr unsigned int PQ_FLAGS = SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_TAPROOT | SCRIPT_VERIFY_P2MR;

bool VerifyInput(const CMutableTransaction& tx, unsigned int n_in, const std::vector<CTxOut>& spent, unsigned int flags, ScriptError& err)
{
    PrecomputedTransactionData txdata;
    txdata.Init(tx, std::vector<CTxOut>{spent});
    MutableTransactionSignatureChecker checker(&tx, n_in, spent[n_in].nValue, txdata);
    return VerifyScript(tx.vin[n_in].scriptSig, spent[n_in].scriptPubKey, &tx.vin[n_in].scriptWitness, flags, checker, &err);
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(p2mr_wallet_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(derive_key)
{
    const std::vector<unsigned char> secret(32, 0x11);
    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    BOOST_REQUIRE(p2mr::DeriveKey(secret, 0, 5, sk, pk));

    // Seeds computed independently (Python hmac/hashlib):
    //   HMAC-SHA512("PEPE-PQ-SLHDSA-v1", 0x11*32 || be32(0) || be32(5))
    const auto sk_seed = ParseHex("f741ff7410aae34fee0dde4315ba11d1");
    const auto sk_prf = ParseHex("686da9650804e80d7e2c94187353bd16");
    const auto pk_seed = ParseHex("2274b25cf28120acd2b556f8a469d9a0");
    slhdsa::SecretKey sk_expected;
    slhdsa::PublicKey pk_expected;
    BOOST_REQUIRE(slhdsa::KeyGen(sk_seed, sk_prf, pk_seed, sk_expected, pk_expected));
    BOOST_CHECK(sk == sk_expected);
    BOOST_CHECK(pk == pk_expected);
    // FIPS 205 layout: the public key starts with PK.seed and is the second half of the secret key.
    BOOST_CHECK(std::equal(pk_seed.begin(), pk_seed.end(), pk.begin()));
    BOOST_CHECK(std::equal(pk.begin(), pk.end(), sk.begin() + 32));

    // Deterministic, and every index, account and secret gives a different key.
    slhdsa::SecretKey sk2;
    slhdsa::PublicKey pk2;
    BOOST_REQUIRE(p2mr::DeriveKey(secret, 0, 5, sk2, pk2));
    BOOST_CHECK(pk == pk2);
    BOOST_REQUIRE(p2mr::DeriveKey(secret, 0, 6, sk2, pk2));
    BOOST_CHECK(pk != pk2);
    BOOST_REQUIRE(p2mr::DeriveKey(secret, 1, 5, sk2, pk2));
    BOOST_CHECK(pk != pk2);
    std::vector<unsigned char> other(32, 0x11);
    other[31] = 0x10;
    BOOST_REQUIRE(p2mr::DeriveKey(other, 0, 5, sk2, pk2));
    BOOST_CHECK(pk != pk2);
    // Wrong secret size.
    BOOST_CHECK(!p2mr::DeriveKey(MakeSpan(secret).first(31), 0, 5, sk2, pk2));
}

BOOST_AUTO_TEST_CASE(single_key_output_and_address)
{
    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    BOOST_REQUIRE(p2mr::DeriveKey(std::vector<unsigned char>(32, 0x11), 0, 5, sk, pk));
    const p2mr::SingleKeyOutput out = p2mr::BuildSingleKeyOutput(pk);

    BOOST_CHECK(out.script_pubkey.IsPayToMerkleRoot());
    BOOST_CHECK_EQUAL(out.leaf.size(), 33U);
    BOOST_CHECK_EQUAL(out.leaf[0], PQ_ALG_SLHDSA_SHA2_128S);
    BOOST_CHECK_EQUAL(out.control.size(), 33U); // depth 1: never the anyone-can-spend depth-0 form
    BOOST_CHECK_EQUAL(out.control[0], static_cast<unsigned char>(P2MR_LEAF_PQ | 1));
    BOOST_CHECK(out.leaf_hash == ComputeTapleafHash(P2MR_LEAF_PQ, out.leaf));
    // The program is the Merkle root of the PQ leaf and the OP_RETURN padding leaf.
    const uint256 root = ComputeP2MRMerkleRoot(out.control, out.leaf_hash);
    BOOST_CHECK(std::equal(root.begin(), root.end(), out.script_pubkey.begin() + 2));

    // Address round trip on mainnet and regtest (Bech32m, witness v2).
    CTxDestination dest;
    BOOST_REQUIRE(ExtractDestination(out.script_pubkey, dest));
    SelectParams(CBaseChainParams::MAIN);
    const std::string main_address = EncodeDestination(dest);
    BOOST_CHECK_EQUAL(main_address.substr(0, 6), "pep1z");
    BOOST_CHECK(GetScriptForDestination(DecodeDestination(main_address)) == out.script_pubkey);
    SelectParams(CBaseChainParams::REGTEST);
    BOOST_CHECK_EQUAL(EncodeDestination(dest).substr(0, 7), "rpep1z");
    SelectParams(CBaseChainParams::MAIN);
}

BOOST_AUTO_TEST_CASE(sign_inputs)
{
    const std::vector<unsigned char> secret(32, 0x22);
    slhdsa::SecretKey sk0, sk1;
    slhdsa::PublicKey pk0, pk1;
    BOOST_REQUIRE(p2mr::DeriveKey(secret, 0, 0, sk0, pk0));
    BOOST_REQUIRE(p2mr::DeriveKey(secret, 0, 1, sk1, pk1));
    const p2mr::SingleKeyOutput out0 = p2mr::BuildSingleKeyOutput(pk0);
    const p2mr::SingleKeyOutput out1 = p2mr::BuildSingleKeyOutput(pk1);
    const std::vector<CTxOut> spent{CTxOut{3 * COIN, out0.script_pubkey}, CTxOut{2 * COIN, out1.script_pubkey}};

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.vin.emplace_back(COutPoint{uint256::ONE, 0});
    tx.vin.emplace_back(COutPoint{uint256::ONE, 1});
    tx.vout.emplace_back(5 * COIN - 20000, out0.script_pubkey);

    // The wrong key for an input is refused, and nothing is written.
    BOOST_CHECK(!p2mr::SignInput(tx, 0, spent, sk1));
    BOOST_CHECK(tx.vin[0].scriptWitness.IsNull());
    BOOST_CHECK(!p2mr::SignInput(tx, 2, spent, sk0));
    BOOST_CHECK(!p2mr::SignInput(tx, 0, {spent[0]}, sk0));

    BOOST_REQUIRE(p2mr::SignInput(tx, 0, spent, sk0));
    BOOST_REQUIRE(p2mr::SignInput(tx, 1, spent, sk1));
    BOOST_CHECK_EQUAL(tx.vin[0].scriptWitness.stack.size(), 3U);
    BOOST_CHECK_EQUAL(tx.vin[0].scriptWitness.stack[0].size(), slhdsa::SIGNATURE_SIZE);

    ScriptError err;
    for (unsigned int i = 0; i < 2; ++i) {
        BOOST_CHECK(VerifyInput(tx, i, spent, PQ_FLAGS, err));
        BOOST_CHECK(VerifyInput(tx, i, spent, PQ_FLAGS | SCRIPT_VERIFY_NO_EC, err)); // survives the EC switch-off
    }

    // Each signature commits to every input's previous output (amount and script) and to the outputs.
    std::vector<CTxOut> spent_changed = spent;
    spent_changed[1].nValue -= 1;
    BOOST_CHECK(!VerifyInput(tx, 0, spent_changed, PQ_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_SIG);
    CMutableTransaction tx_changed = tx;
    tx_changed.vout[0].nValue += 1;
    BOOST_CHECK(!VerifyInput(tx_changed, 1, spent, PQ_FLAGS, err));
    // A signature is bound to its input position.
    CMutableTransaction swapped = tx;
    std::swap(swapped.vin[0].scriptWitness, swapped.vin[1].scriptWitness);
    BOOST_CHECK(!VerifyInput(swapped, 0, spent, PQ_FLAGS, err));

    // The padding leaf is committed but can never be used to spend.
    CMutableTransaction pad = tx;
    const std::vector<unsigned char> padding_leaf{OP_RETURN};
    std::vector<unsigned char> control{TAPROOT_LEAF_TAPSCRIPT | 1};
    control.insert(control.end(), out0.leaf_hash.begin(), out0.leaf_hash.end());
    pad.vin[0].scriptWitness.stack = {padding_leaf, control};
    BOOST_CHECK(!VerifyInput(pad, 0, spent, PQ_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_OP_RETURN);
    BOOST_CHECK(!VerifyInput(pad, 0, spent, PQ_FLAGS | SCRIPT_VERIFY_NO_EC, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_REQUIRED);
}

// The derivation of the post-quantum secret from the HD master key must never change: coins would be
// lost. Known answer: HMAC-SHA512(key = "PEPE-PQ-SECRET-v1", data = 32 bytes of 0x01), first 32 bytes.
BOOST_AUTO_TEST_CASE(pq_secret_from_hd_master_known_answer)
{
    const std::vector<unsigned char> raw(32, 0x01);
    CKey master;
    master.Set(raw.begin(), raw.end(), true);
    BOOST_REQUIRE(master.IsValid());
    CKeyingMaterial secret;
    PQScriptPubKeyMan::SecretFromHDMaster(master, secret);
    BOOST_CHECK_EQUAL(HexStr(secret), "4a42d839417bf7ea05de866517d451d03744bc4513b475cdba7252f66440f1a1");
}

BOOST_AUTO_TEST_SUITE_END()
