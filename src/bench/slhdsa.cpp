// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>
#include <crypto/slhdsa.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/p2mr.h>
#include <script/script_error.h>

#include <cassert>
#include <vector>

namespace {
struct Fixture {
    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    std::vector<unsigned char> msg = std::vector<unsigned char>(32, 0x5a);
    std::vector<unsigned char> sig;
    Fixture()
    {
        const std::vector<unsigned char> a(slhdsa::SEED_SIZE, 1), b(slhdsa::SEED_SIZE, 2), c(slhdsa::SEED_SIZE, 3);
        const bool ok = slhdsa::KeyGen(a, b, c, sk, pk) && slhdsa::Sign(sk, msg, sig);
        assert(ok);
    }
};
} // namespace

//! The cost that matters for block validation: one verification per P2MR input.
static void SLHDSAVerify(benchmark::Bench& bench)
{
    const Fixture f;
    bench.run([&] {
        const bool ok = slhdsa::Verify(f.pk, f.msg, f.sig);
        assert(ok);
    });
}

static void SLHDSASign(benchmark::Bench& bench)
{
    const Fixture f;
    std::vector<unsigned char> sig;
    bench.minEpochIterations(1).epochs(3).run([&] {
        const bool ok = slhdsa::Sign(f.sk, f.msg, sig);
        assert(ok);
    });
}

static void SLHDSAKeyGen(benchmark::Bench& bench)
{
    const std::vector<unsigned char> a(slhdsa::SEED_SIZE, 1), b(slhdsa::SEED_SIZE, 2), c(slhdsa::SEED_SIZE, 3);
    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    bench.minEpochIterations(1).epochs(5).run([&] {
        const bool ok = slhdsa::KeyGen(a, b, c, sk, pk);
        assert(ok);
    });
}

namespace {
/** A one-input transaction that spends a single-key P2MR output through its post-quantum leaf. */
struct P2MRSpend {
    CTxOut prevout;
    CMutableTransaction tx;
    PrecomputedTransactionData txdata;
    P2MRSpend()
    {
        const std::vector<unsigned char> secret(32, 0x42);
        slhdsa::SecretKey sk;
        slhdsa::PublicKey pk;
        bool ok = p2mr::DeriveKey(secret, 0, 0, sk, pk);
        assert(ok);
        prevout = CTxOut(50 * COIN, p2mr::BuildSingleKeyOutput(pk).script_pubkey);
        tx.nVersion = 2;
        tx.vin.emplace_back(COutPoint(uint256::ONE, 0));
        tx.vout.emplace_back(49 * COIN, prevout.scriptPubKey);
        ok = p2mr::SignInput(tx, 0, {prevout}, sk);
        assert(ok);
        txdata.Init(tx, {prevout});
    }
    void Verify() const
    {
        static constexpr unsigned int flags = SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_TAPROOT | SCRIPT_VERIFY_P2MR | SCRIPT_VERIFY_NO_EC;
        ScriptError err;
        const bool ok = VerifyScript(tx.vin[0].scriptSig, prevout.scriptPubKey, &tx.vin[0].scriptWitness, flags,
                                     MutableTransactionSignatureChecker(&tx, 0, prevout.nValue, txdata), &err);
        assert(ok && err == SCRIPT_ERR_OK);
    }
};
} // namespace

//! VerifyScript of one P2MR input through the post-quantum leaf (the signature check dominates).
static void P2MRVerifyInput(benchmark::Bench& bench)
{
    const P2MRSpend spend;
    bench.run([&] { spend.Verify(); });
}

//! About a full block of P2MR spends: 490 inputs of about 8,100 weight units each fill 4,000,000 WU.
//! Script checks only, on one thread (no UTXO lookups, no signature cache); the node checks on several.
static void P2MRVerifyBlock490(benchmark::Bench& bench)
{
    const P2MRSpend spend;
    bench.minEpochIterations(1).epochs(3).run([&] {
        for (int i = 0; i < 490; ++i) spend.Verify();
    });
}

BENCHMARK(SLHDSAVerify);
BENCHMARK(P2MRVerifyInput);
BENCHMARK(P2MRVerifyBlock490);
BENCHMARK(SLHDSASign);
BENCHMARK(SLHDSAKeyGen);
