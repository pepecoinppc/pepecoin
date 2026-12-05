// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.
//
// SLH-DSA-SHA2-128s (FIPS 205) and the P2MR post-quantum leaf (P2MR_LEAF_PQ, 0xc4 in Pepecoin).

#include <crypto/sha256.h>
#include <crypto/slhdsa.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <script/script_error.h>
#include <test/util/setup_common.h>
#include <uint256.h>
#include <util/strencodings.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <vector>

extern "C" {
#include <crypto/slhdsa/slh_dsa.h>
}

// Defined (and instantiated for CMutableTransaction) in script/interpreter.cpp, but not declared in
// script/interpreter.h in this tree.
template <typename T>
bool SignatureHashSchnorr(uint256& hash_out, const ScriptExecutionData& execdata, const T& tx_to, uint32_t in_pos, uint8_t hash_type, SigVersion sigversion, const PrecomputedTransactionData& cache);

namespace {

constexpr unsigned int PQ_FLAGS = SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_TAPROOT | SCRIPT_VERIFY_P2MR;

struct TestKey {
    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    explicit TestKey(unsigned char first)
    {
        std::vector<unsigned char> seed(48);
        for (size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<unsigned char>(first + i);
        BOOST_REQUIRE(slhdsa::KeyGen(MakeSpan(seed).subspan(0, 16), MakeSpan(seed).subspan(16, 16), MakeSpan(seed).subspan(32, 16), sk, pk));
    }
    std::vector<unsigned char> Leaf() const
    {
        std::vector<unsigned char> leaf{PQ_ALG_SLHDSA_SHA2_128S};
        leaf.insert(leaf.end(), pk.begin(), pk.end());
        return leaf;
    }
};

std::vector<unsigned char> Control(uint8_t leaf_version, const uint256& sibling)
{
    std::vector<unsigned char> c{static_cast<unsigned char>(leaf_version | 1)};
    c.insert(c.end(), sibling.begin(), sibling.end());
    return c;
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(slhdsa_tests, BasicTestingSetup)

// Known answer produced by OpenSSL 3.6.5 (pq-research/poc/slhdsa-interop/kat.c), an independent implementation:
// SK.seed = 00..0f, SK.prf = 10..1f, PK.seed = 20..2f, msg = 32 x 0x42, deterministic, empty context.
BOOST_AUTO_TEST_CASE(slhdsa_openssl_known_answer)
{
    const TestKey key{0x00};
    BOOST_CHECK_EQUAL(HexStr(key.pk), "202122232425262728292a2b2c2d2e2f990ce6298792b128846a8e4a3a68954c");

    const std::vector<unsigned char> msg(32, 0x42);
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(slhdsa::Sign(key.sk, msg, sig));
    BOOST_CHECK_EQUAL(sig.size(), slhdsa::SIGNATURE_SIZE);
    BOOST_CHECK_EQUAL(HexStr(MakeSpan(sig).first(16)), "be6102f3ddfbec1df198604d53f961e6");
    unsigned char h[32];
    CSHA256().Write(sig.data(), sig.size()).Finalize(h);
    BOOST_CHECK_EQUAL(HexStr(h), "59c261075b177ab26bff544fbf316b2e89eb31a0ca1d9ced7c52096633948bce");

    BOOST_CHECK(slhdsa::Verify(key.pk, msg, sig));
    // Any single-bit change is rejected: signature (three regions), message, public key.
    for (size_t pos : {size_t{0}, size_t{4000}, slhdsa::SIGNATURE_SIZE - 1}) {
        auto bad = sig;
        bad[pos] ^= 1;
        BOOST_CHECK(!slhdsa::Verify(key.pk, msg, bad));
    }
    auto msg2 = msg;
    msg2[31] ^= 1;
    BOOST_CHECK(!slhdsa::Verify(key.pk, msg2, sig));
    auto pk2 = key.pk;
    pk2[20] ^= 1;
    BOOST_CHECK(!slhdsa::Verify(pk2, msg, sig));
    // Wrong sizes.
    BOOST_CHECK(!slhdsa::Verify(key.pk, msg, MakeSpan(sig).first(slhdsa::SIGNATURE_SIZE - 1)));
    BOOST_CHECK(!slhdsa::Verify(MakeSpan(key.pk).first(31), msg, sig));
}

// Full spend of a P2MR output through the post-quantum leaf.
BOOST_AUTO_TEST_CASE(p2mr_pq_leaf_spend)
{
    const TestKey key{0x30};
    const TestKey other{0x70};
    const std::vector<unsigned char> leaf = key.Leaf();
    const uint256 hleaf = ComputeTapleafHash(P2MR_LEAF_PQ, leaf);
    // Sibling: a second PQ leaf (so the tree is not depth 0 and contains no classical path).
    const uint256 hsib = ComputeTapleafHash(P2MR_LEAF_PQ, other.Leaf());
    const uint256 root = ComputeTapbranchHash(hleaf, hsib);
    const CScript spk = CScript() << OP_2 << std::vector<unsigned char>(root.begin(), root.end());
    const CTxOut prevout{50 * COIN, spk};

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.vin.emplace_back(COutPoint{uint256::ONE, 0});
    tx.vout.emplace_back(49 * COIN, spk);
    tx.vin[0].scriptWitness.stack = {std::vector<unsigned char>{0x00}}; // placeholder so precomputation sees a witness

    auto sighash_for = [&](const CMutableTransaction& t) {
        PrecomputedTransactionData txdata;
        txdata.Init(t, {prevout});
        ScriptExecutionData execdata;
        execdata.m_annex_init = true;
        execdata.m_annex_present = false;
        execdata.m_tapleaf_hash_init = true;
        execdata.m_tapleaf_hash = hleaf;
        execdata.m_codeseparator_pos_init = true;
        execdata.m_codeseparator_pos = 0xFFFFFFFF;
        uint256 h;
        BOOST_REQUIRE(SignatureHashSchnorr(h, execdata, t, 0, SIGHASH_DEFAULT, SigVersion::P2MR_PQ, txdata));
        // Domain separation from tapscript signatures over the same leaf hash.
        uint256 h_tapscript;
        BOOST_REQUIRE(SignatureHashSchnorr(h_tapscript, execdata, t, 0, SIGHASH_DEFAULT, SigVersion::TAPSCRIPT, txdata));
        BOOST_CHECK(h != h_tapscript);
        return h;
    };
    auto verify = [&](const CMutableTransaction& t, unsigned int flags, ScriptError& err) {
        PrecomputedTransactionData txdata;
        txdata.Init(t, {prevout});
        MutableTransactionSignatureChecker checker(&t, 0, prevout.nValue, txdata);
        return VerifyScript(CScript(), spk, &t.vin[0].scriptWitness, flags, checker, &err);
    };

    std::vector<unsigned char> sig;
    BOOST_REQUIRE(slhdsa::Sign(key.sk, sighash_for(tx), sig));
    const std::vector<unsigned char> control = Control(P2MR_LEAF_PQ, hsib);
    ScriptError err;

    // Valid spend.
    tx.vin[0].scriptWitness.stack = {sig, leaf, control};
    BOOST_CHECK(verify(tx, PQ_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_OK);
    // Standardness flags do not reject it.
    BOOST_CHECK(verify(tx, PQ_FLAGS | SCRIPT_VERIFY_DISCOURAGE_UPGRADABLE_TAPROOT_VERSION | SCRIPT_VERIFY_DISCOURAGE_UPGRADABLE_WITNESS_PROGRAM, err));

    // The post-quantum leaf is the one kind of spend that survives the EC switch-off.
    BOOST_CHECK(verify(tx, PQ_FLAGS | SCRIPT_VERIFY_NO_EC, err));

    // Tampered signature.
    {
        auto t = tx;
        t.vin[0].scriptWitness.stack[0][1234] ^= 1;
        BOOST_CHECK(!verify(t, PQ_FLAGS, err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_SIG);
    }
    // The signature commits to the outputs.
    {
        auto t = tx;
        t.vout[0].nValue -= 1;
        BOOST_CHECK(!verify(t, PQ_FLAGS, err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_SIG);
    }
    // Wrong signature size.
    {
        auto t = tx;
        t.vin[0].scriptWitness.stack[0].pop_back();
        BOOST_CHECK(!verify(t, PQ_FLAGS, err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_SIG_SIZE);
        t.vin[0].scriptWitness.stack[0].clear(); // an empty signature is not a "false" result: it is invalid
        BOOST_CHECK(!verify(t, PQ_FLAGS, err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_SIG_SIZE);
    }
    // Extra witness elements are not allowed.
    {
        auto t = tx;
        t.vin[0].scriptWitness.stack = {std::vector<unsigned char>{0x01}, sig, leaf, control};
        BOOST_CHECK(!verify(t, PQ_FLAGS, err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_LEAF_FORMAT);
    }
    // The other key's leaf is in the tree, but this signature does not satisfy it.
    {
        auto t = tx;
        t.vin[0].scriptWitness.stack = {sig, other.Leaf(), Control(P2MR_LEAF_PQ, hleaf)};
        BOOST_CHECK(!verify(t, PQ_FLAGS, err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_SIG);
    }
    // Unknown algorithm byte / wrong key length: invalid (fail closed), even though the leaf is committed.
    for (const std::vector<unsigned char>& bad_leaf : {std::vector<unsigned char>(33, 0x02), std::vector<unsigned char>(34, 0x01), std::vector<unsigned char>{0x01}}) {
        const uint256 hb = ComputeTapleafHash(P2MR_LEAF_PQ, bad_leaf);
        const uint256 r = ComputeTapbranchHash(hb, hsib);
        const CScript spk_bad = CScript() << OP_2 << std::vector<unsigned char>(r.begin(), r.end());
        CScriptWitness w;
        w.stack = {sig, bad_leaf, control};
        BOOST_CHECK(!VerifyScript(CScript(), spk_bad, &w, PQ_FLAGS, BaseSignatureChecker(), &err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_LEAF_FORMAT);
    }
    // With an annex the sighash changes, so the same signature is invalid; re-signing over the annex works.
    {
        auto t = tx;
        t.vin[0].scriptWitness.stack.push_back({ANNEX_TAG, 0x00});
        BOOST_CHECK(!verify(t, PQ_FLAGS, err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_SIG);
    }
    // A checker without transaction data can never validate a PQ leaf.
    BOOST_CHECK(!VerifyScript(CScript(), spk, &tx.vin[0].scriptWitness, PQ_FLAGS, BaseSignatureChecker(), &err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_SIG);
    // Before activation (flag unset) witness v2 is still an unknown program.
    BOOST_CHECK(verify(tx, PQ_FLAGS & ~SCRIPT_VERIFY_P2MR, err));
}

static int FailingRandomGenerator(uint8_t*, size_t) { return -1; }

// The vendored C entry points refuse a signature of the wrong length before reading any of it (the node
// checks the length itself, but the C functions must not depend on that), and key generation fails, with
// no key, when its random generator fails.
BOOST_AUTO_TEST_CASE(slhdsa_c_api_guards)
{
    const slh_param_t* prm = &slh_dsa_sha2_128s;
    const std::vector<uint8_t> pk(slh_pk_sz(prm), 0x01), msg(32, 0x42);
    const uint8_t ctx[1] = {0};
    for (const size_t len : {size_t{0}, size_t{1}, size_t{15}, size_t{16}, slh_sig_sz(prm) - 1, slh_sig_sz(prm) + 1}) {
        const std::vector<uint8_t> sig(len, 0x5a); // heap-allocated to its exact size: a read past it is caught by ASan
        BOOST_CHECK_EQUAL(slh_verify(msg.data(), msg.size(), sig.data(), sig.size(), ctx, 0, pk.data(), prm), 0);
        BOOST_CHECK_EQUAL(slh_verify_internal(msg.data(), msg.size(), sig.data(), sig.size(), pk.data(), prm), 0);
    }
    std::vector<uint8_t> sk(slh_sk_sz(prm), 0xff), pk2(slh_pk_sz(prm), 0xff);
    BOOST_CHECK_EQUAL(slh_keygen(sk.data(), pk2.data(), FailingRandomGenerator, prm), -1);
    BOOST_CHECK(std::all_of(sk.begin(), sk.end(), [](uint8_t b) { return b == 0; }));
    BOOST_CHECK(std::all_of(pk2.begin(), pk2.end(), [](uint8_t b) { return b == 0; }));
}

BOOST_AUTO_TEST_SUITE_END()
