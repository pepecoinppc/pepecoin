// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_CRYPTO_SLHDSA_H
#define BITCOIN_CRYPTO_SLHDSA_H

#include <span.h>

#include <array>
#include <cstddef>
#include <vector>

/** SLH-DSA-SHA2-128s (FIPS 205), pure mode with an empty context string. */
namespace slhdsa {

static constexpr size_t PUBLIC_KEY_SIZE = 32;
static constexpr size_t SECRET_KEY_SIZE = 64;
static constexpr size_t SIGNATURE_SIZE = 7856;
static constexpr size_t SEED_SIZE = 16; //!< n: size of SK.seed, SK.prf and PK.seed

using PublicKey = std::array<unsigned char, PUBLIC_KEY_SIZE>;
using SecretKey = std::array<unsigned char, SECRET_KEY_SIZE>;

/** Verify a signature. Returns false for any wrong size. */
bool Verify(Span<const unsigned char> pubkey, Span<const unsigned char> msg, Span<const unsigned char> sig);

/** Deterministic key generation from the three FIPS 205 seeds (slh_keygen_internal). */
bool KeyGen(Span<const unsigned char> sk_seed, Span<const unsigned char> sk_prf, Span<const unsigned char> pk_seed,
            SecretKey& sk, PublicKey& pk);

/** Deterministic signature (opt_rand = PK.seed, as FIPS 205 specifies for the deterministic variant). */
bool Sign(const SecretKey& sk, Span<const unsigned char> msg, std::vector<unsigned char>& sig);

} // namespace slhdsa

#endif // BITCOIN_CRYPTO_SLHDSA_H
