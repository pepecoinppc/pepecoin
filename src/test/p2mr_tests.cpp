// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.
//
// BIP 360 Pay-to-Merkle-Root (P2MR) validation.
// Pepecoin uses leaf version P2MR_LEAF_PQ (0xc4) for the post-quantum leaf; 0xc2 is an unknown version.

#include <coins.h>
#include <crypto/slhdsa.h>
#include <key.h>
#include <policy/policy.h>
#include <primitives/transaction.h>
#include <pubkey.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <script/script_error.h>
#include <test/util/setup_common.h>
#include <uint256.h>
#include <util/strencodings.h>

#include <secp256k1.h>
#include <secp256k1_extrakeys.h>
#include <secp256k1_schnorrsig.h>

#include <boost/test/unit_test.hpp>

// Defined (and instantiated for CMutableTransaction) in script/interpreter.cpp, but not declared in
// script/interpreter.h in this tree.
template <typename T>
bool SignatureHashSchnorr(uint256& hash_out, const ScriptExecutionData& execdata, const T& tx_to, uint32_t in_pos, uint8_t hash_type, SigVersion sigversion, const PrecomputedTransactionData& cache);

namespace {

constexpr unsigned int P2MR_FLAGS = SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_TAPROOT | SCRIPT_VERIFY_P2MR;

// Leaf versions with no meaning in Pepecoin: 0xc2 and 0xc6.
constexpr uint8_t UNKNOWN_LEAF_VERSIONS[] = {0xc2, 0xc6};

CScript P2MRScriptPubKey(const uint256& root)
{
    return CScript() << OP_2 << std::vector<unsigned char>(root.begin(), root.end());
}

std::vector<unsigned char> Bytes(std::initializer_list<unsigned char> b) { return std::vector<unsigned char>(b); }

std::vector<unsigned char> Control(uint8_t leaf_version, const std::vector<uint256>& path)
{
    std::vector<unsigned char> c{static_cast<unsigned char>(leaf_version | 1)};
    for (const auto& n : path) c.insert(c.end(), n.begin(), n.end());
    return c;
}

bool Verify(const CScript& spk, const CScriptWitness& wit, unsigned int flags, ScriptError& err)
{
    return VerifyScript(CScript(), spk, &wit, flags, BaseSignatureChecker(), &err);
}

/** BIP 340 signature with the secp256k1 schnorrsig module (CKey has no SignSchnorr in this tree). */
bool SignSchnorr(const CKey& key, const uint256& msg, std::vector<unsigned char>& sig)
{
    secp256k1_context* ctx = secp256k1_context_create(SECP256K1_CONTEXT_SIGN | SECP256K1_CONTEXT_VERIFY);
    secp256k1_keypair keypair;
    bool ok = secp256k1_keypair_create(ctx, &keypair, key.begin());
    sig.resize(64);
    ok = ok && secp256k1_schnorrsig_sign(ctx, sig.data(), msg.begin(), &keypair, nullptr, nullptr);
    secp256k1_context_destroy(ctx);
    return ok;
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(p2mr_tests, BasicTestingSetup)

// Official vector bitcoin/bips bip-0360/ref-impl/common/tests/data/p2mr_construction.json "p2mr_different_version_leaves".
BOOST_AUTO_TEST_CASE(p2mr_bip360_vector_root)
{
    const auto s0 = ParseHex("20387671353e273264c495656e27e39ba899ea8fee3bb69fb2a680e22093447d48ac");
    const auto s1 = ParseHex("06424950333431");
    const uint256 l0 = ComputeTapleafHash(0xc0, s0);
    const uint256 l1 = ComputeTapleafHash(0xfa, s1);
    BOOST_CHECK_EQUAL(HexStr(l0), "8ad69ec7cf41c2a4001fd1f738bf1e505ce2277acdcaa63fe4765192497f47a7");
    BOOST_CHECK_EQUAL(HexStr(l1), "f224a923cd0021ab202ab139cc56802ddb92dcfc172b9212261a539df79a112a");
    const uint256 root = ComputeTapbranchHash(l0, l1);
    BOOST_CHECK_EQUAL(HexStr(root), "6c2dc106ab816b73f9d07e3cd1ef2c8c1256f519748e0813e4edd2405d277bef");
    // Control blocks from the vector: leaf 0 -> c1 || l1, leaf 1 -> fb || l0.
    BOOST_CHECK(ComputeP2MRMerkleRoot(Control(0xc0, {l1}), l0) == root);
    BOOST_CHECK(ComputeP2MRMerkleRoot(Control(0xfa, {l0}), l1) == root);
    BOOST_CHECK_EQUAL(HexStr(P2MRScriptPubKey(root)), "52206c2dc106ab816b73f9d07e3cd1ef2c8c1256f519748e0813e4edd2405d277bef");
}

BOOST_AUTO_TEST_CASE(p2mr_script_path_rules)
{
    const std::vector<unsigned char> leaf_true = Bytes({OP_TRUE});
    const std::vector<unsigned char> leaf_false = Bytes({OP_FALSE});
    const uint256 h_true = ComputeTapleafHash(0xc0, leaf_true);
    const uint256 h_false = ComputeTapleafHash(0xc0, leaf_false);
    const uint256 root = ComputeTapbranchHash(h_true, h_false);
    const CScript spk = P2MRScriptPubKey(root);
    ScriptError err;

    // Valid depth-1 spend of the OP_TRUE leaf.
    CScriptWitness ok;
    ok.stack = {leaf_true, Control(0xc0, {h_false})};
    BOOST_CHECK(Verify(spk, ok, P2MR_FLAGS, err));

    // The OP_FALSE leaf is committed but evaluates to false.
    CScriptWitness f;
    f.stack = {leaf_false, Control(0xc0, {h_true})};
    BOOST_CHECK(!Verify(spk, f, P2MR_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_EVAL_FALSE);

    // Wrong sibling: root mismatch.
    CScriptWitness bad_path;
    bad_path.stack = {leaf_true, Control(0xc0, {h_true})};
    BOOST_CHECK(!Verify(spk, bad_path, P2MR_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_WITNESS_PROGRAM_MISMATCH);

    // Low bit of the control byte must be 1.
    CScriptWitness low_bit = ok;
    low_bit.stack.back()[0] = 0xc0;
    BOOST_CHECK(!Verify(spk, low_bit, P2MR_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_P2MR_BAD_CONTROL_BYTE);

    // Control size must be 1 + 32*m.
    CScriptWitness bad_size = ok;
    bad_size.stack.back().push_back(0x00);
    BOOST_CHECK(!Verify(spk, bad_size, P2MR_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_P2MR_WRONG_CONTROL_SIZE);

    // A Taproot-style control block (control byte + 32-byte internal key + path) is parsed as a P2MR path:
    // 33 bytes is a valid depth-1 size, so a Taproot internal key in it just fails the root check.
    CScriptWitness taproot_style;
    std::vector<unsigned char> c33(33, 0x01);
    c33[0] = 0xc1;
    taproot_style.stack = {leaf_true, c33};
    BOOST_CHECK(!Verify(spk, taproot_style, P2MR_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_WITNESS_PROGRAM_MISMATCH);

    // Fewer than two witness elements.
    CScriptWitness one;
    one.stack = {leaf_true};
    BOOST_CHECK(!Verify(spk, one, P2MR_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_P2MR_WITNESS_SIZE);
    CScriptWitness none;
    BOOST_CHECK(!Verify(spk, none, P2MR_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_WITNESS_PROGRAM_WITNESS_EMPTY);

    // Exactly two elements with an annex-tagged last element is invalid.
    CScriptWitness annex2;
    annex2.stack = {leaf_true, Bytes({ANNEX_TAG, 0x00})};
    BOOST_CHECK(!Verify(spk, annex2, P2MR_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_P2MR_WITNESS_SIZE);

    // With an annex as a third element the spend is valid.
    CScriptWitness annex3 = ok;
    annex3.stack.push_back(Bytes({ANNEX_TAG, 0x01}));
    BOOST_CHECK(Verify(spk, annex3, P2MR_FLAGS, err));

    // Before activation (no P2MR flag) witness v2 is an upgradable program.
    BOOST_CHECK(Verify(spk, bad_path, P2MR_FLAGS & ~SCRIPT_VERIFY_P2MR, err));
    BOOST_CHECK(!Verify(spk, ok, (P2MR_FLAGS & ~SCRIPT_VERIFY_P2MR) | SCRIPT_VERIFY_DISCOURAGE_UPGRADABLE_WITNESS_PROGRAM, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_DISCOURAGE_UPGRADABLE_WITNESS_PROGRAM);
}

BOOST_AUTO_TEST_CASE(p2mr_depth_zero_and_leaf_versions)
{
    ScriptError err;
    // Depth 0: root == leaf hash, control block is the single control byte.
    // BIP 360 makes these anyone-can-spend: the leaf is NOT executed (OP_FALSE still passes).
    const std::vector<unsigned char> leaf_false = Bytes({OP_FALSE});
    const uint256 h0 = ComputeTapleafHash(0xc0, leaf_false);
    CScriptWitness w0;
    w0.stack = {leaf_false, Control(0xc0, {})};
    BOOST_CHECK(Verify(P2MRScriptPubKey(h0), w0, P2MR_FLAGS, err));
    // ...but the root must still match (red team PQ-03).
    CScriptWitness w0_bad;
    w0_bad.stack = {Bytes({OP_TRUE}), Control(0xc0, {})};
    BOOST_CHECK(!Verify(P2MRScriptPubKey(h0), w0_bad, P2MR_FLAGS, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_WITNESS_PROGRAM_MISMATCH);

    // Unknown leaf versions are upgradable (P2MR_LEAF_PQ = 0xc4 is the PQ leaf; 0xc2 has no meaning
    // here).
    BOOST_CHECK(P2MR_LEAF_PQ == 0xc4);
    for (const uint8_t unknown : UNKNOWN_LEAF_VERSIONS) {
        BOOST_TEST_MESSAGE("unknown leaf version " << int{unknown});
        const std::vector<unsigned char> leaf_unknown = Bytes({0x01, 0x02});
        const uint256 hu = ComputeTapleafHash(unknown, leaf_unknown);
        const uint256 hsib = ComputeTapleafHash(0xc0, Bytes({OP_TRUE}));
        const CScript spk = P2MRScriptPubKey(ComputeTapbranchHash(hu, hsib));
        CScriptWitness wu;
        wu.stack = {leaf_unknown, Control(unknown, {hsib})};
        BOOST_CHECK(Verify(spk, wu, P2MR_FLAGS, err));
        BOOST_CHECK(!Verify(spk, wu, P2MR_FLAGS | SCRIPT_VERIFY_DISCOURAGE_UPGRADABLE_TAPROOT_VERSION, err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_DISCOURAGE_UPGRADABLE_TAPROOT_VERSION);
    }
}

// Relay policy for P2MR spends: no annex, no depth-0 tree, tapscript stack items capped as in Taproot.
BOOST_AUTO_TEST_CASE(p2mr_witness_policy)
{
    const std::vector<unsigned char> leaf_true = Bytes({OP_TRUE});
    const uint256 sibling = ComputeTapleafHash(0xc0, Bytes({OP_FALSE}));

    CCoinsView dummy;
    CCoinsViewCache coins(&dummy);
    const auto spend = [&](const CScript& spk, const std::vector<std::vector<unsigned char>>& stack, unsigned int flags) {
        static uint32_t n = 0;
        CMutableTransaction tx;
        tx.vin.resize(1);
        tx.vin[0].prevout = COutPoint(uint256S("11"), n++);
        tx.vin[0].scriptWitness.stack = stack;
        tx.vout.emplace_back(1, CScript() << OP_TRUE);
        coins.AddCoin(tx.vin[0].prevout, Coin(CTxOut(COIN, spk), 1, false), false);
        // Every case here is valid by consensus: only policy tells them apart.
        ScriptError err;
        BOOST_CHECK(Verify(spk, tx.vin[0].scriptWitness, flags, err));
        return IsWitnessStandard(CTransaction(tx), coins);
    };

    // Depth 1, tapscript leaf: standard. The tapscript leaf is `OP_DROP OP_TRUE` so it takes one stack item.
    const std::vector<unsigned char> leaf_drop = Bytes({OP_DROP, OP_TRUE});
    const CScript spk_drop = P2MRScriptPubKey(ComputeTapbranchHash(ComputeTapleafHash(0xc0, leaf_drop), sibling));
    const std::vector<unsigned char> control = Control(0xc0, {sibling});
    BOOST_CHECK(spend(spk_drop, {std::vector<unsigned char>(80, 0x42), leaf_drop, control}, P2MR_FLAGS));
    // ...but not with a stack item above the Taproot policy limit.
    BOOST_CHECK(!spend(spk_drop, {std::vector<unsigned char>(81, 0x42), leaf_drop, control}, P2MR_FLAGS));

    // An annex is valid but not standard.
    const CScript spk_true = P2MRScriptPubKey(ComputeTapbranchHash(ComputeTapleafHash(0xc0, leaf_true), sibling));
    BOOST_CHECK(spend(spk_true, {leaf_true, control}, P2MR_FLAGS));
    BOOST_CHECK(!spend(spk_true, {leaf_true, control, Bytes({ANNEX_TAG, 0x01})}, P2MR_FLAGS));

    // A depth-0 tree is anyone-can-spend by consensus and never standard.
    BOOST_CHECK(!spend(P2MRScriptPubKey(ComputeTapleafHash(0xc0, leaf_true)), {leaf_true, Control(0xc0, {})}, P2MR_FLAGS));
}

// A signed tapscript leaf inside P2MR, in a transaction whose only spent output is P2MR.
// Exercises the precomputation fix (red team PQ-02): without it this aborts in SignatureHashSchnorr.
BOOST_AUTO_TEST_CASE(p2mr_signed_tapscript_leaf_precompute)
{
    CKey key;
    key.MakeNewKey(true);
    const CPubKey pubkey = key.GetPubKey();
    const XOnlyPubKey xpk{Span<const unsigned char>(pubkey.begin() + 1, 32)};
    const std::vector<unsigned char> leaf = [&] {
        CScript s = CScript() << std::vector<unsigned char>(xpk.data(), xpk.data() + xpk.size()) << OP_CHECKSIG;
        return std::vector<unsigned char>(s.begin(), s.end());
    }();
    const uint256 hleaf = ComputeTapleafHash(0xc0, leaf);
    const uint256 hsib = ComputeTapleafHash(0xc0, Bytes({OP_FALSE}));
    const uint256 root = ComputeTapbranchHash(hleaf, hsib);
    const CScript spk = P2MRScriptPubKey(root);
    const CTxOut prevout{50 * COIN, spk};

    CMutableTransaction tx;
    tx.nVersion = 2;
    tx.vin.emplace_back(COutPoint{uint256::ONE, 0});
    tx.vout.emplace_back(49 * COIN, CScript() << OP_TRUE);
    // Precomputation only considers witness-bearing inputs (as during real validation).
    tx.vin[0].scriptWitness.stack = {Bytes({0x00})};

    PrecomputedTransactionData txdata;
    txdata.Init(tx, {prevout});
    BOOST_CHECK(txdata.m_bip341_taproot_ready);

    ScriptExecutionData execdata;
    execdata.m_annex_init = true;
    execdata.m_annex_present = false;
    execdata.m_tapleaf_hash_init = true;
    execdata.m_tapleaf_hash = hleaf;
    execdata.m_codeseparator_pos_init = true;
    execdata.m_codeseparator_pos = 0xFFFFFFFF;
    uint256 sighash;
    BOOST_REQUIRE(SignatureHashSchnorr(sighash, execdata, tx, 0, SIGHASH_DEFAULT, SigVersion::TAPSCRIPT, txdata));
    std::vector<unsigned char> sig;
    BOOST_REQUIRE(SignSchnorr(key, sighash, sig));
    BOOST_REQUIRE(xpk.VerifySchnorr(sighash, sig));

    CScriptWitness wit;
    wit.stack = {sig, leaf, Control(0xc0, {hsib})};
    tx.vin[0].scriptWitness = wit;
    PrecomputedTransactionData txdata2;
    txdata2.Init(tx, {prevout});
    MutableTransactionSignatureChecker checker(&tx, 0, prevout.nValue, txdata2);
    ScriptError err;
    BOOST_CHECK(VerifyScript(CScript(), spk, &tx.vin[0].scriptWitness, P2MR_FLAGS, checker, &err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_OK);

    // Tampered signature fails.
    tx.vin[0].scriptWitness.stack[0][5] ^= 1;
    MutableTransactionSignatureChecker checker_bad(&tx, 0, prevout.nValue, txdata2);
    BOOST_CHECK(!VerifyScript(CScript(), spk, &tx.vin[0].scriptWitness, P2MR_FLAGS, checker_bad, &err));
}

// SCRIPT_VERIFY_NO_EC: only a positive-depth post-quantum leaf of a native P2MR output can be spent.
BOOST_AUTO_TEST_CASE(no_ec_flag)
{
    ScriptError err;
    const unsigned int flags = P2MR_FLAGS | SCRIPT_VERIFY_NO_EC;
    const std::vector<unsigned char> key32(32, 0x02);
    const uint256 hsib = ComputeTapleafHash(0xc0, Bytes({OP_RETURN}));
    auto spend_leaf = [&](const CScript& leaf_script, std::vector<std::vector<unsigned char>> args, unsigned int f) {
        const std::vector<unsigned char> leaf(leaf_script.begin(), leaf_script.end());
        const uint256 root = ComputeTapbranchHash(ComputeTapleafHash(0xc0, leaf), hsib);
        CScriptWitness w;
        w.stack = std::move(args);
        w.stack.push_back(leaf);
        w.stack.push_back(Control(0xc0, {hsib}));
        return Verify(P2MRScriptPubKey(root), w, f, err);
    };
    // Tapscript leaves are valid before the switch-off and frozen after it, with or without signature opcodes.
    const CScript checksig_not = CScript() << key32 << OP_CHECKSIG << OP_NOT;
    using LeafCase = std::pair<CScript, std::vector<std::vector<unsigned char>>>;
    for (const auto& [leaf, args] : {LeafCase{CScript() << OP_TRUE, std::vector<std::vector<unsigned char>>{}},
                                     LeafCase{checksig_not, std::vector<std::vector<unsigned char>>{{}}}}) {
        BOOST_CHECK(spend_leaf(leaf, args, P2MR_FLAGS));
        BOOST_CHECK(!spend_leaf(leaf, args, flags));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_REQUIRED);
        // NO_EC implies P2MR validation even if the P2MR flag is missing.
        BOOST_CHECK(!spend_leaf(leaf, args, (flags & ~SCRIPT_VERIFY_P2MR)));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_REQUIRED);
    }

    // Depth-0 P2MR trees and unknown leaf versions are frozen too.
    const std::vector<unsigned char> leaf_true = Bytes({OP_TRUE});
    CScriptWitness w0;
    w0.stack = {leaf_true, Control(0xc0, {})};
    BOOST_CHECK(Verify(P2MRScriptPubKey(ComputeTapleafHash(0xc0, leaf_true)), w0, P2MR_FLAGS, err));
    BOOST_CHECK(!Verify(P2MRScriptPubKey(ComputeTapleafHash(0xc0, leaf_true)), w0, flags, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_REQUIRED);
    for (const uint8_t unknown : UNKNOWN_LEAF_VERSIONS) {
        BOOST_TEST_MESSAGE("unknown leaf version " << int{unknown});
        CScriptWitness wu;
        wu.stack = {leaf_true, Control(unknown, {hsib})};
        const CScript spk_unknown = P2MRScriptPubKey(ComputeTapbranchHash(ComputeTapleafHash(unknown, leaf_true), hsib));
        BOOST_CHECK(Verify(spk_unknown, wu, P2MR_FLAGS, err));
        BOOST_CHECK(!Verify(spk_unknown, wu, flags, err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_REQUIRED);
    }

    // Everything that is not native P2MR is frozen, including outputs that need no signature.
    CScriptWitness none;
    const std::vector<unsigned char> key33(33, 0x02);
    CScriptWitness keypath;
    keypath.stack = {std::vector<unsigned char>(64, 0x01)};
    CScriptWitness any;
    any.stack = {Bytes({0x01})};
    const std::vector<std::tuple<CScript, CScript, const CScriptWitness*>> frozen{
        {CScript() << OP_0, CScript() << key33 << OP_CHECKSIG << OP_NOT, &none},                               // bare CHECKSIG
        {CScript() << OP_0 << OP_0, CScript() << OP_1 << key33 << OP_1 << OP_CHECKMULTISIG << OP_NOT, &none}, // bare multisig
        {CScript(), CScript() << OP_TRUE, &none},                                                             // anyone-can-spend
        {CScript(), CScript() << OP_1 << key32, &keypath},                                                    // Taproot key path
        {CScript(), CScript() << OP_3 << key32, &any},                                                        // unknown witness version
        {CScript(), CScript() << OP_2 << std::vector<unsigned char>(20, 0x02), &any},                         // witness v2, wrong size
    };
    for (const auto& [script_sig, spk, wit] : frozen) {
        BOOST_CHECK(!VerifyScript(script_sig, spk, wit, flags, BaseSignatureChecker(), &err));
        BOOST_CHECK_EQUAL(err, SCRIPT_ERR_EC_DISABLED);
    }
    // Pepecoin has no MWEB in this series: a witness v8 output is an unknown witness version like
    // any other and is frozen as well.
    BOOST_CHECK(!VerifyScript(CScript(), CScript() << OP_8 << key32, &none, flags & ~SCRIPT_VERIFY_CLEANSTACK, BaseSignatureChecker(), &err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_EC_DISABLED);
}

// The shared classifier (PSBT finalize/analyze, the wallet's complete check, abandoning invalid transactions)
// agrees with VerifyScript under SCRIPT_VERIFY_NO_EC on the witness shape.
BOOST_AUTO_TEST_CASE(classify_spend_after_ec_off)
{
    using C = PQSpendAfterECOff;
    std::vector<unsigned char> leaf(1 + slhdsa::PUBLIC_KEY_SIZE, 0x07);
    leaf[0] = PQ_ALG_SLHDSA_SHA2_128S;
    const std::vector<unsigned char> sig(slhdsa::SIGNATURE_SIZE, 1);
    const uint256 hleaf = ComputeTapleafHash(P2MR_LEAF_PQ, leaf);
    const uint256 hsib = ComputeTapleafHash(TAPROOT_LEAF_TAPSCRIPT, Bytes({OP_TRUE}));
    const CScript spk = P2MRScriptPubKey(ComputeTapbranchHash(hleaf, hsib));
    CScriptWitness good;
    good.stack = {sig, leaf, Control(P2MR_LEAF_PQ, {hsib})};
    BOOST_CHECK(ClassifySpendAfterECOff(&spk, CScript(), good) == C::VALID);
    // With an annex (three or more elements).
    CScriptWitness annexed{good};
    annexed.stack.push_back(Bytes({ANNEX_TAG, 0x00}));
    BOOST_CHECK(ClassifySpendAfterECOff(&spk, CScript(), annexed) == C::VALID);
    // Unknown spent output: the witness is a post-quantum leaf, so it cannot be told.
    BOOST_CHECK(ClassifySpendAfterECOff(nullptr, CScript(), good) == C::UNKNOWN);
    // Not final: unknown, never valid.
    BOOST_CHECK(ClassifySpendAfterECOff(&spk, CScript(), CScriptWitness{}) == C::UNKNOWN);
    BOOST_CHECK(ClassifySpendAfterECOff(nullptr, CScript(), CScriptWitness{}) == C::UNKNOWN);
    // A classical output is frozen, final or not.
    const CScript p2wpkh = CScript() << OP_0 << std::vector<unsigned char>(20, 1);
    BOOST_CHECK(ClassifySpendAfterECOff(&p2wpkh, CScript(), CScriptWitness{}) == C::FROZEN);
    // A classical-looking final witness or a final scriptSig is frozen even without the spent output.
    CScriptWitness ec;
    ec.stack = {std::vector<unsigned char>(71, 1), std::vector<unsigned char>(33, 0x02)};
    BOOST_CHECK(ClassifySpendAfterECOff(nullptr, CScript(), ec) == C::FROZEN);
    ec.stack.back()[0] = 0x03; // parity bit set, leaf version 0x02
    BOOST_CHECK(ClassifySpendAfterECOff(nullptr, CScript(), ec) == C::FROZEN);
    BOOST_CHECK(ClassifySpendAfterECOff(nullptr, CScript() << OP_TRUE, CScriptWitness{}) == C::FROZEN);
    // Script leaf, depth 0, wrong root, bad control size, annex with two elements.
    CScriptWitness script_leaf;
    const uint256 hts = ComputeTapleafHash(TAPROOT_LEAF_TAPSCRIPT, Bytes({OP_TRUE}));
    script_leaf.stack = {Bytes({OP_TRUE}), Control(TAPROOT_LEAF_TAPSCRIPT, {hleaf})};
    const CScript spk2 = P2MRScriptPubKey(ComputeTapbranchHash(hts, hleaf));
    BOOST_CHECK(ClassifySpendAfterECOff(&spk2, CScript(), script_leaf) == C::FROZEN);
    CScriptWitness depth0;
    depth0.stack = {sig, leaf, Control(P2MR_LEAF_PQ, {})};
    const CScript spk0 = P2MRScriptPubKey(hleaf);
    BOOST_CHECK(ClassifySpendAfterECOff(&spk0, CScript(), depth0) == C::FROZEN);
    const CScript other = P2MRScriptPubKey(hsib);
    BOOST_CHECK(ClassifySpendAfterECOff(&other, CScript(), good) == C::FROZEN);
    CScriptWitness badsize{good};
    badsize.stack.back().push_back(0);
    BOOST_CHECK(ClassifySpendAfterECOff(&spk, CScript(), badsize) == C::FROZEN);
    CScriptWitness two;
    two.stack = {leaf, Bytes({ANNEX_TAG})};
    BOOST_CHECK(ClassifySpendAfterECOff(&spk, CScript(), two) == C::FROZEN);
    // The post-quantum leaf itself: an extra stack element, another key length or algorithm, another
    // signature size all fail in consensus (SCRIPT_ERR_PQ_LEAF_FORMAT / SCRIPT_ERR_PQ_SIG_SIZE).
    const auto variant = [&](std::vector<unsigned char> s, std::vector<unsigned char> l, bool extra) {
        const uint256 h = ComputeTapleafHash(P2MR_LEAF_PQ, l);
        const CScript spk_v = P2MRScriptPubKey(ComputeTapbranchHash(h, hsib));
        CScriptWitness w;
        if (extra) w.stack.push_back(Bytes({0x01}));
        w.stack.push_back(s);
        w.stack.push_back(l);
        w.stack.push_back(Control(P2MR_LEAF_PQ, {hsib}));
        ScriptError e;
        const bool shape_ok = !Verify(spk_v, w, P2MR_FLAGS | SCRIPT_VERIFY_NO_EC, e) && e == SCRIPT_ERR_PQ_SIG;
        return std::make_pair(ClassifySpendAfterECOff(&spk_v, CScript(), w), shape_ok);
    };
    std::vector<unsigned char> leaf_alg{leaf};
    leaf_alg[0] = 0x02;
    for (const auto& [verdict, shape_ok] : {variant(sig, leaf, true), variant(sig, std::vector<unsigned char>(leaf.begin(), leaf.end() - 1), false),
                                            variant(sig, leaf_alg, false), variant(std::vector<unsigned char>(sig.size() - 1, 1), leaf, false)}) {
        BOOST_CHECK(verdict == C::FROZEN);
        BOOST_CHECK(!shape_ok); // consensus refuses it before the signature check
    }
    // The well-formed one reaches the signature check.
    const auto [verdict_ok, shape_ok] = variant(sig, leaf, false);
    BOOST_CHECK(verdict_ok == C::VALID);
    BOOST_CHECK(shape_ok);
    // The same verdicts as VerifyScript with NO_EC on the shape (the signature itself is not judged here).
    ScriptError err;
    BOOST_CHECK(Verify(spk2, script_leaf, P2MR_FLAGS, err)); // valid before the switch-off
    BOOST_CHECK(!Verify(spk2, script_leaf, P2MR_FLAGS | SCRIPT_VERIFY_NO_EC, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_REQUIRED);
    BOOST_CHECK(!Verify(spk0, depth0, P2MR_FLAGS | SCRIPT_VERIFY_NO_EC, err));
    BOOST_CHECK_EQUAL(err, SCRIPT_ERR_PQ_REQUIRED);
}

BOOST_AUTO_TEST_SUITE_END()
