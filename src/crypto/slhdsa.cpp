// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <crypto/slhdsa.h>

extern "C" {
#include <crypto/slhdsa/slh_dsa.h>
}

namespace slhdsa {

// The context string is empty. Pass a non-null pointer: the C code hands it to memcpy with length 0,
// which is undefined for a null pointer.
static const unsigned char EMPTY_CTX[1] = {0};

bool Verify(Span<const unsigned char> pubkey, Span<const unsigned char> msg, Span<const unsigned char> sig)
{
    if (pubkey.size() != PUBLIC_KEY_SIZE || sig.size() != SIGNATURE_SIZE) return false;
    return slh_verify(msg.data(), msg.size(), sig.data(), sig.size(), EMPTY_CTX, 0, pubkey.data(), &slh_dsa_sha2_128s) == 1;
}

bool KeyGen(Span<const unsigned char> sk_seed, Span<const unsigned char> sk_prf, Span<const unsigned char> pk_seed,
            SecretKey& sk, PublicKey& pk)
{
    if (sk_seed.size() != SEED_SIZE || sk_prf.size() != SEED_SIZE || pk_seed.size() != SEED_SIZE) return false;
    return slh_keygen_internal(sk.data(), pk.data(), sk_seed.data(), sk_prf.data(), pk_seed.data(), &slh_dsa_sha2_128s) == 0;
}

bool Sign(const SecretKey& sk, Span<const unsigned char> msg, std::vector<unsigned char>& sig)
{
    sig.resize(SIGNATURE_SIZE);
    return slh_sign(sig.data(), msg.data(), msg.size(), EMPTY_CTX, 0, sk.data(), nullptr, &slh_dsa_sha2_128s) == SIGNATURE_SIZE;
}

} // namespace slhdsa
