// Copyright (c) 2026 The Pepecoin developers
// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <script/p2mr.h>

#include <crypto/common.h>
#include <crypto/hmac_sha512.h>
#include <script/interpreter.h>
#include <support/cleanse.h>

#include <algorithm>
#include <array>

namespace p2mr {

SingleKeyOutput BuildSingleKeyOutput(const slhdsa::PublicKey& pubkey)
{
    SingleKeyOutput out;
    out.leaf.reserve(1 + pubkey.size());
    out.leaf.push_back(PQ_ALG_SLHDSA_SHA2_128S);
    out.leaf.insert(out.leaf.end(), pubkey.begin(), pubkey.end());
    out.leaf_hash = ComputeTapleafHash(P2MR_LEAF_PQ, out.leaf);

    const std::vector<unsigned char> padding_leaf{OP_RETURN};
    const uint256 padding_hash = ComputeTapleafHash(TAPROOT_LEAF_TAPSCRIPT, padding_leaf);
    const uint256 root = ComputeTapbranchHash(out.leaf_hash, padding_hash);

    out.script_pubkey = CScript() << OP_2 << std::vector<unsigned char>(root.begin(), root.end());
    out.control.reserve(1 + padding_hash.size());
    out.control.push_back(P2MR_LEAF_PQ | 1);
    out.control.insert(out.control.end(), padding_hash.begin(), padding_hash.end());
    return out;
}

bool DeriveKey(Span<const unsigned char> secret, uint32_t account, uint32_t index, slhdsa::SecretKey& sk, slhdsa::PublicKey& pk)
{
    if (secret.size() != 32) return false;
    // Not std::string_view: this tree builds as C++11. The key is the 17 tag bytes, without the terminating NUL.
    static constexpr char DERIVATION_TAG[] = "PEPE-PQ-SLHDSA-v1";
    unsigned char path[8];
    WriteBE32(path, account);
    WriteBE32(path + 4, index);
    std::array<unsigned char, CHMAC_SHA512::OUTPUT_SIZE> seeds;
    {
        // The hasher buffers the secret: wipe it, it has no cleansing destructor.
        CHMAC_SHA512 hmac(reinterpret_cast<const unsigned char*>(DERIVATION_TAG), sizeof(DERIVATION_TAG) - 1);
        hmac.Write(secret.data(), secret.size()).Write(path, sizeof(path)).Finalize(seeds.data());
        memory_cleanse(&hmac, sizeof(hmac));
    }
    const Span<const unsigned char> s{seeds};
    const bool ok = slhdsa::KeyGen(s.subspan(0, slhdsa::SEED_SIZE), s.subspan(slhdsa::SEED_SIZE, slhdsa::SEED_SIZE),
                                   s.subspan(2 * slhdsa::SEED_SIZE, slhdsa::SEED_SIZE), sk, pk);
    memory_cleanse(seeds.data(), seeds.size());
    return ok;
}

bool SignatureHash(const CMutableTransaction& tx, unsigned int n_in, const std::vector<CTxOut>& spent_outputs, const uint256& leaf_hash, uint256& hash_out)
{
    if (n_in >= tx.vin.size() || spent_outputs.size() != tx.vin.size()) return false;
    // PrecomputedTransactionData::Init in this tree has no `force` argument: it prepares the BIP 341 data only
    // for inputs that carry a witness and spend a 34-byte OP_1/OP_2 output. An unsigned transaction has no
    // witnesses, so the data is prepared from a copy with a placeholder witness on every input. The BIP 341
    // signature hash commits to no witness data, so the copy yields the same precomputed hashes as tx.
    CMutableTransaction tx_for_cache = tx;
    for (CTxIn& in : tx_for_cache.vin) {
        if (in.scriptWitness.IsNull()) in.scriptWitness.stack.emplace_back();
    }
    PrecomputedTransactionData txdata;
    txdata.Init(tx_for_cache, std::vector<CTxOut>{spent_outputs});
    // Would otherwise be an assertion failure in SignatureHashSchnorr (no input spends a witness v1/v2 output).
    if (!txdata.m_bip341_taproot_ready || !txdata.m_spent_outputs_ready) return false;
    ScriptExecutionData execdata;
    execdata.m_annex_init = true;
    execdata.m_annex_present = false;
    execdata.m_tapleaf_hash_init = true;
    execdata.m_tapleaf_hash = leaf_hash;
    execdata.m_codeseparator_pos_init = true;
    execdata.m_codeseparator_pos = 0xFFFFFFFFUL;
    return SignatureHashSchnorr(hash_out, execdata, tx, n_in, SIGHASH_DEFAULT, SigVersion::P2MR_PQ, txdata);
}

bool SignInput(CMutableTransaction& tx, unsigned int n_in, const std::vector<CTxOut>& spent_outputs, const slhdsa::SecretKey& sk)
{
    if (n_in >= tx.vin.size() || spent_outputs.size() != tx.vin.size()) return false;
    // FIPS 205 secret key layout: SK.seed || SK.prf || PK.seed || PK.root; the public key is the second half.
    slhdsa::PublicKey pk;
    std::copy(sk.begin() + slhdsa::SECRET_KEY_SIZE - slhdsa::PUBLIC_KEY_SIZE, sk.end(), pk.begin());
    const SingleKeyOutput out = BuildSingleKeyOutput(pk);
    if (spent_outputs[n_in].scriptPubKey != out.script_pubkey) return false;
    uint256 sighash;
    if (!SignatureHash(tx, n_in, spent_outputs, out.leaf_hash, sighash)) return false;
    std::vector<unsigned char> sig;
    if (!slhdsa::Sign(sk, sighash, sig)) return false;
    tx.vin[n_in].scriptSig.clear();
    tx.vin[n_in].scriptWitness.stack = {std::move(sig), out.leaf, out.control};
    return true;
}

} // namespace p2mr
