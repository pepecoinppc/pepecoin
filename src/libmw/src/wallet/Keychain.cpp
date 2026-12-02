#include <mw/wallet/Keychain.h>
#include <mw/crypto/Hasher.h>
#include <mw/crypto/SecretKeys.h>
#include <mw/exceptions/CryptoException.h>
#include <mw/models/tx/OutputMask.h>
#include <wallet/scriptpubkeyman.h>
#include <key_io.h>

MW_NAMESPACE

bool Keychain::RewindOutput(const Output& output, mw::Coin& coin) const
{
    assert(!GetScanSecret().IsNull());
    if (RewindOutput(output, m_scanSecret, coin)) return true;
    for (const SecretKey& old_scan_secret : m_oldScanSecrets) {
        if (RewindOutput(output, old_scan_secret, coin)) return true;
    }
    return false;
}

bool Keychain::RewindOutput(const Output& output, const SecretKey& scan_secret, mw::Coin& coin) const
{
    if (!output.HasStandardFields()) {
        return false;
    }

    if (!output.Ko().IsValid() || !output.Ke().IsValid()) {
        return false;
    }

    try {
        PublicKey shared_secret = output.Ke().Mul(scan_secret);
        uint8_t view_tag = Hashed(EHashTag::TAG, shared_secret)[0];
        if (view_tag != output.GetViewTag()) {
            return false;
        }

        SecretKey t = SecretKey::FromHash(Hashed(EHashTag::DERIVE, shared_secret));
        PublicKey B_i = output.Ko().Div(SecretKey::FromHash(Hashed(EHashTag::OUT_KEY, t)));

        // Check if B_i belongs to wallet
        StealthAddress address(B_i.Mul(scan_secret), B_i);
        auto pMetadata = m_spk_man.GetMetadata(address);
        if (!pMetadata) {
            return false;
        }

        // Calc blinding factor and unmask nonce and amount.
        OutputMask mask = OutputMask::FromShared(t);
        uint64_t value = mask.MaskValue(output.GetMaskedValue());
        BigInt<16> n = mask.MaskNonce(output.GetMaskedNonce());

        if (mask.SwitchCommit(value) != output.GetCommitment()) {
            return false;
        }

        // Calculate Carol's sending key 's' and check that s*B ?= Ke
        SecretKey s = SecretKey::FromHash(Hasher(EHashTag::SEND_KEY)
            .Append(address.A())
            .Append(address.B())
            .Append(value)
            .Append(n)
            .hash());
        if (output.Ke() != address.B().Mul(s)) {
            return false;
        }

        mw::Coin rewound_coin;

        // v0.21.2 incorrectly generated MWEB keys from the pre-split keypool for upgraded wallets.
        // These keys will not have an mweb_index, so we set the address_index as CUSTOM_KEY.
        rewound_coin.address_index = pMetadata->mweb_index.get_value_or(CUSTOM_KEY);
        rewound_coin.blind = boost::make_optional(mask.GetRawBlind());
        rewound_coin.amount = value;
        rewound_coin.output_id = output.GetOutputID();
        rewound_coin.address = address;
        rewound_coin.shared_secret = boost::make_optional(std::move(t));
        // The spend key is not filled in here: it is derived when the coin is spent.

        coin = std::move(rewound_coin);
        return true;
    } catch (const CryptoException&) {
        return false;
    }
}

boost::optional<SecretKey> Keychain::CalculateOutputKey(const mw::Coin& coin) const
{
    // If we already calculated the spend key, there's no need to calculate it again.
    if (coin.HasSpendKey()) {
        return coin.spend_key;
    }

    if (!coin.HasSharedSecret() || !coin.IsMine()) {
        return boost::none;
    }

    auto derive_output_key = [](const SecretKey& spend_key, const SecretKey& shared_secret) -> SecretKey {
        return SecretKeys::From(spend_key)
            .Mul(SecretKey::FromHash(Hashed(EHashTag::OUT_KEY, shared_secret)))
            .Total();
    };

    // Deviation from Litecoin: the address key is looked up in the wallet's key
    // store first, by the public key of the address the coin was sent to. The
    // index only gives the right key for the current seed; after `sethdseed` the
    // coins of the old seed would get a wrong key. A locked wallet returns no key.
    if (coin.HasAddress()) {
        CKey key;
        if (m_spk_man.GetKey(coin.address->B().GetID(), key)) {
            return derive_output_key(SecretKey(key.begin()), *coin.shared_secret);
        }
    }

    // An address_index of CUSTOM_KEY means the spend key was not generated from the
    // MWEB keychain, so only the key store can provide it.
    // Watch-only or locked wallets will not have the spend secret.
    if (coin.address_index == CUSTOM_KEY || !HasSpendSecret()) {
        return boost::none;
    }

    // The index gives the key of the current seed. If the coin records the
    // address it was sent to, that key must be the key of this address; a key
    // of another seed would sign with a wrong output key without any error here.
    const SecretKey index_key = GetSpendKey(coin.address_index);
    if (coin.HasAddress() && !(PublicKey::From(index_key) == coin.address->B())) {
        return boost::none;
    }

    return derive_output_key(index_key, *coin.shared_secret);
}

StealthAddress Keychain::GetStealthAddress(const uint32_t index) const
{
    assert(!m_spendSecret.IsNull());

    PublicKey Bi = PublicKey::From(GetSpendKey(index));
    PublicKey Ai = Bi.Mul(m_scanSecret);

    return StealthAddress(Ai, Bi);
}

SecretKey Keychain::GetSpendKey(const uint32_t index) const
{
    assert(!m_spendSecret.IsNull());

    SecretKey mi = SecretKey::FromHash(Hasher(EHashTag::ADDRESS)
        .Append<uint32_t>(index)
        .Append(m_scanSecret)
        .hash());

    return SecretKeys::From(m_spendSecret).Add(mi).Total();
}

END_NAMESPACE
