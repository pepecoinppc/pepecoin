// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Post-quantum (P2MR) spends. Two properties:
//  1. A correctly signed input verifies, and it stops verifying after ANY single change to its
//     witness, to the transaction or to the outputs it spends (unforgeability by mutation).
//  2. Arbitrary witnesses, programs and SLH-DSA inputs never crash and never verify by accident.

#include <amount.h>
#include <crypto/slhdsa.h>
#include <primitives/transaction.h>
#include <pubkey.h>
#include <script/interpreter.h>
#include <script/p2mr.h>
#include <script/script.h>
#include <script/script_error.h>
#include <test/fuzz/FuzzedDataProvider.h>
#include <test/fuzz/fuzz.h>
#include <test/fuzz/util.h>

#include <cassert>
#include <cstdint>
#include <vector>

namespace {
const unsigned int PQ_FLAGS = SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_TAPROOT | SCRIPT_VERIFY_P2MR;

struct Signed {
    CMutableTransaction tx;
    std::vector<CTxOut> spent;
};

const Signed& GetSigned()
{
    static const Signed signed_tx = [] {
        Signed s;
        const std::vector<unsigned char> secret(32, 0x42);
        slhdsa::SecretKey sk;
        slhdsa::PublicKey pk;
        assert(p2mr::DeriveKey(secret, 0, 0, sk, pk));
        const p2mr::SingleKeyOutput out = p2mr::BuildSingleKeyOutput(pk);
        s.spent = {CTxOut{3 * COIN, out.script_pubkey}, CTxOut{2 * COIN, CScript() << OP_TRUE}};
        s.tx.nVersion = 2;
        s.tx.vin.emplace_back(COutPoint{uint256::ONE, 0});
        s.tx.vin.emplace_back(COutPoint{uint256::ONE, 1});
        s.tx.vout.emplace_back(4 * COIN, out.script_pubkey);
        assert(p2mr::SignInput(s.tx, 0, s.spent, sk));
        return s;
    }();
    return signed_tx;
}

bool Verify(const CMutableTransaction& mtx, unsigned int n_in, const std::vector<CTxOut>& spent, unsigned int flags)
{
    const CTransaction tx{mtx};
    PrecomputedTransactionData txdata;
    txdata.Init(tx, std::vector<CTxOut>{spent});
    const TransactionSignatureChecker checker{&tx, n_in, spent.at(n_in).nValue, txdata};
    ScriptError err;
    const bool ret = VerifyScript(tx.vin.at(n_in).scriptSig, spent.at(n_in).scriptPubKey, &tx.vin.at(n_in).scriptWitness, flags, checker, &err);
    assert(ret == (err == SCRIPT_ERR_OK));
    return ret;
}

void FlipBit(std::vector<unsigned char>& v, FuzzedDataProvider& provider)
{
    assert(!v.empty());
    const size_t pos = provider.ConsumeIntegralInRange<size_t>(0, v.size() - 1);
    v[pos] ^= 1U << provider.ConsumeIntegralInRange<int>(0, 7);
}
} // namespace

void initialize()
{
    // Script leaves of a P2MR tree can run OP_CHECKSIG: secp256k1 verification needs its context.
    static const ECCVerifyHandle verify_handle;
    const Signed& good = GetSigned();
    assert(Verify(good.tx, 0, good.spent, PQ_FLAGS));
    assert(Verify(good.tx, 0, good.spent, PQ_FLAGS | SCRIPT_VERIFY_NO_EC));
}

void test_one_input(const std::vector<uint8_t>& buffer)
{
    FuzzedDataProvider provider(buffer.data(), buffer.size());
    const Signed& good = GetSigned();

    // 1. One mutation of something the signature or the commitment covers must break the spend.
    {
        CMutableTransaction tx = good.tx;
        std::vector<CTxOut> spent = good.spent;
        auto& stack = tx.vin[0].scriptWitness.stack;
        switch (provider.ConsumeIntegralInRange<int>(0, 13)) {
        case 0: FlipBit(stack[0], provider); break; // signature
        case 1: FlipBit(stack[1], provider); break; // leaf: 0x01 || pubkey
        case 2: FlipBit(stack[2], provider); break; // control block
        case 3: stack[0].pop_back(); break;
        case 4: stack[0].push_back(provider.ConsumeIntegral<uint8_t>()); break;
        case 5: stack.insert(stack.begin(), std::vector<unsigned char>{}); break; // extra stack item
        case 6: stack[2].resize(stack[2].size() + 32, provider.ConsumeIntegral<uint8_t>()); break; // deeper path
        case 7: tx.nVersion ^= 1 << provider.ConsumeIntegralInRange<int>(0, 30); break;
        case 8: tx.nLockTime ^= 1U << provider.ConsumeIntegralInRange<int>(0, 31); break;
        case 9: tx.vin[provider.ConsumeIntegralInRange<size_t>(0, 1)].nSequence ^= 1U << provider.ConsumeIntegralInRange<int>(0, 31); break;
        case 10: tx.vin[provider.ConsumeIntegralInRange<size_t>(0, 1)].prevout.n ^= 1U << provider.ConsumeIntegralInRange<int>(0, 31); break;
        case 11: tx.vout[0].nValue ^= CAmount{1} << provider.ConsumeIntegralInRange<int>(0, 50); break;
        case 12: spent[provider.ConsumeIntegralInRange<size_t>(0, 1)].nValue ^= CAmount{1} << provider.ConsumeIntegralInRange<int>(0, 50); break;
        case 13: spent[1].scriptPubKey << provider.ConsumeIntegral<uint8_t>(); break; // script of the other input
        }
        const bool no_ec = provider.ConsumeBool();
        assert(!Verify(tx, 0, spent, PQ_FLAGS | (no_ec ? SCRIPT_VERIFY_NO_EC : 0)));
    }

    // 2. Arbitrary program and witness: must not crash. The two flag sets may only differ in the
    //    direction of the soft fork (NO_EC never makes an invalid spend valid).
    {
        CMutableTransaction tx = good.tx;
        std::vector<CTxOut> spent = good.spent;
        std::vector<unsigned char> program = provider.ConsumeBytes<unsigned char>(provider.ConsumeIntegralInRange<size_t>(2, 40));
        program.resize(std::max<size_t>(program.size(), 2));
        spent[0].scriptPubKey = CScript() << OP_2 << program;
        auto& stack = tx.vin[0].scriptWitness.stack;
        stack.clear();
        const size_t items = provider.ConsumeIntegralInRange<size_t>(0, 6);
        for (size_t i = 0; i < items; ++i) {
            if (provider.ConsumeBool()) {
                // Start from a well-formed element so that the deep paths are reached.
                std::vector<unsigned char> item = good.tx.vin[0].scriptWitness.stack[provider.ConsumeIntegralInRange<size_t>(0, 2)];
                if (provider.ConsumeBool()) FlipBit(item, provider);
                stack.push_back(std::move(item));
            } else {
                stack.push_back(ConsumeRandomLengthByteVector(provider));
            }
        }
        // Half of the time, commit to the fuzzed leaf: the program is the merkle root of the last two
        // witness items, so the leaf code runs (post-quantum leaf, script leaf, unknown leaf version,
        // tree of depth 0) instead of stopping at the program mismatch.
        if (provider.ConsumeBool()) {
            std::vector<unsigned char> control{provider.PickValueInArray<unsigned char>({0xc4, 0xc0, 0xc5, 0xc1, 0xc2, 0x50})};
            if (provider.ConsumeBool()) control[0] = provider.ConsumeIntegral<uint8_t>();
            control.resize(1 + 32 * provider.ConsumeIntegralInRange<size_t>(0, 3), provider.ConsumeIntegral<uint8_t>());
            std::vector<unsigned char> leaf = provider.ConsumeBool() ? good.tx.vin[0].scriptWitness.stack[1] : ConsumeRandomLengthByteVector(provider);
            program = ToByteVector(ComputeP2MRMerkleRoot(control, ComputeTapleafHash(control[0] & TAPROOT_LEAF_MASK, leaf)));
            spent[0].scriptPubKey = CScript() << OP_2 << program;
            stack.push_back(std::move(leaf));
            stack.push_back(std::move(control));
        }
        const bool plain = Verify(tx, 0, spent, PQ_FLAGS);
        const bool no_ec = Verify(tx, 0, spent, PQ_FLAGS | SCRIPT_VERIFY_NO_EC);
        assert(plain || !no_ec);
    }

    // 3. The signature primitive on arbitrary sizes and contents.
    {
        const std::vector<unsigned char> pubkey = ConsumeRandomLengthByteVector(provider);
        const std::vector<unsigned char> msg = ConsumeRandomLengthByteVector(provider);
        std::vector<unsigned char> sig = provider.ConsumeBool() ? good.tx.vin[0].scriptWitness.stack[0] : ConsumeRandomLengthByteVector(provider);
        (void)slhdsa::Verify(pubkey, msg, sig);
    }
}
