// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <bench/bench.h>
#include <crypto/slhdsa.h>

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

BENCHMARK(SLHDSAVerify);
BENCHMARK(SLHDSASign);
BENCHMARK(SLHDSAKeyGen);
