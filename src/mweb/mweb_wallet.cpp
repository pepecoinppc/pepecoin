#include <mweb/mweb_wallet.h>
#include <wallet/wallet.h>
#include <wallet/coincontrol.h>
#include <util/bip32.h>

using namespace MWEB;

size_t Wallet::CleanStoredSpendKeys()
{
    AssertLockHeld(m_pWallet->cs_wallet);
    mw::Keychain::Ptr keychain = GetKeychain();
    WalletDatabase& database = m_pWallet->GetDatabase();

    // A cleaning that was interrupted after rewriting records but before the
    // file was compacted is finished here.
    bool compact = WalletBatch(database).HasMWEBCleanPending();

    auto derivable = [&](const mw::Coin& coin, bool& mismatch) {
        if (!keychain) return false;
        mw::Coin bare = coin;
        bare.spend_key = boost::none;
        bare.stored_spend_key = false;
        boost::optional<SecretKey> derived;
        try {
            derived = keychain->CalculateOutputKey(bare);
        } catch (const std::exception&) {
            return false; // keep the record as it is
        }
        if (!derived) return false;
        if (!(*derived == *coin.spend_key)) {
            mismatch = true;
            return false;
        }
        return true;
    };

    size_t cleaned = 0, remaining = 0, mismatched = 0;
    {
        WalletBatch batch(database);
        auto begin = [&]() {
            if (cleaned == 0 && !compact) {
                if (!batch.WriteMWEBCleanPending()) return false;
            }
            return true;
        };

        for (auto& entry : m_coins) {
            mw::Coin& coin = entry.second;
            if (!coin.stored_spend_key || !coin.HasSpendKey()) continue;
            bool mismatch = false;
            if (!derivable(coin, mismatch)) {
                ++remaining;
                if (mismatch) ++mismatched;
                continue;
            }
            mw::Coin clean = coin;
            clean.spend_key = boost::none;
            clean.stored_spend_key = false;
            if (!begin() || !batch.WriteMWEBCoin(clean)) {
                ++remaining;
                continue;
            }
            coin = clean;
            ++cleaned;
        }

        for (auto& entry : m_pWallet->mapWallet) {
            CWalletTx& wtx = entry.second;
            if (!wtx.mweb_wtx_info || !wtx.mweb_wtx_info->received_coin) continue;
            mw::Coin& coin = *wtx.mweb_wtx_info->received_coin;
            if (!coin.stored_spend_key || !coin.HasSpendKey()) continue;
            bool mismatch = false;
            if (!derivable(coin, mismatch)) {
                ++remaining;
                if (mismatch) ++mismatched;
                continue;
            }
            const mw::Coin old = coin;
            coin.spend_key = boost::none;
            coin.stored_spend_key = false;
            if (!begin() || !batch.WriteTx(wtx)) {
                coin = old;
                ++remaining;
                continue;
            }
            ++cleaned;
        }
    }

    if (mismatched > 0) {
        m_pWallet->WalletLogPrintf("MWEB: %u stored spend keys differ from the derived key and were left in the wallet file\n", (unsigned)mismatched);
    }

    if (cleaned > 0 || compact) {
        // The old bytes stay in free pages of the file until it is rewritten.
        // An in-memory database (the unit tests' mock, which has no file name)
        // has no file to rewrite.
        bool compacted = false;
        if (database.Filename().empty()) {
            compacted = WalletBatch(database).EraseMWEBCleanPending();
        } else if (database.Rewrite()) {
            database.ReloadDbEnv();
            compacted = WalletBatch(database).EraseMWEBCleanPending();
        }
        m_pWallet->WalletLogPrintf("MWEB: rewrote %u records without their stored spend key, %u remain\n", (unsigned)cleaned, (unsigned)remaining);
        if (!compacted) {
            m_pWallet->WalletLogPrintf("MWEB: the wallet file could not be compacted; old key bytes may remain in it until the next successful attempt\n");
        }
    }

    return remaining;
}

bool Wallet::CanSpend(const mw::Coin& coin) const
{
    if (!coin.IsMine()) return false;
    if (m_pWallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) return false;
    return coin.HasSpendKey() || coin.HasSharedSecret();
}

bool Wallet::GetSpendableCoin(const mw::Coin& coin, mw::Coin& spendable) const
{
    spendable = coin;
    spendable.stored_spend_key = false;
    // A wallet without private keys never hands out a spend key, stored or derived.
    if (m_pWallet->IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) {
        spendable.spend_key = boost::none;
        return false;
    }
    if (!spendable.HasSpendKey()) {
        try {
            mw::Keychain::Ptr keychain = GetKeychain();
            if (keychain) {
                spendable.spend_key = keychain->CalculateOutputKey(coin);
            }
        } catch (const std::exception&) {
            // Bad record data: treat the key as unavailable.
            spendable.spend_key = boost::none;
        }
    }
    return spendable.HasSpendKey();
}

std::vector<mw::Coin> Wallet::RewindOutputs(const CTransaction& tx)
{
    std::vector<mw::Coin> coins;

    if (tx.HasMWEBTx()) {
        for (const Output& output : tx.mweb_tx.m_transaction->GetOutputs()) {
            mw::Coin mweb_coin;
            if (RewindOutput(output, mweb_coin)) {
                coins.push_back(mweb_coin);
            }
        }
    }

    return coins;
}

bool Wallet::RewindOutput(const Output& output, mw::Coin& coin)
{
    mw::Keychain::Ptr keychain = GetKeychain();

    if (GetCoin(output.GetOutputID(), coin) && coin.IsMine()) {
        // A coin with its shared secret is fully rewound: the spend key is
        // derived from it when the coin is spent.
        if (coin.HasSpendKey() || coin.HasSharedSecret() || !keychain) {
            return true;
        }
    }

    if (!keychain || !keychain->RewindOutput(output, coin)) {
        return false;
    }

    m_coins[coin.output_id] = coin;
    WalletBatch(m_pWallet->GetDatabase()).WriteMWEBCoin(coin);
    return true;
}

bool Wallet::IsChange(const StealthAddress& address) const
{
    StealthAddress change_addr;
    return GetStealthAddress(mw::CHANGE_INDEX, change_addr) && change_addr == address;
}

bool Wallet::GetStealthAddress(const mw::Coin& coin, StealthAddress& address) const
{
    if (coin.HasAddress()) {
        address = *coin.address;
        return true;
    }

    return GetStealthAddress(coin.address_index, address);
}

bool Wallet::GetStealthAddress(const uint32_t index, StealthAddress& address) const
{
    mw::Keychain::Ptr keychain = GetKeychain();
    if (!keychain || index == mw::UNKNOWN_INDEX || index == mw::CUSTOM_KEY) {
        return false;
    }

    if (keychain->GetSpendSecret().IsNull()) {
        return false;
    }

    address = keychain->GetStealthAddress(index);
    return true;
}

void Wallet::LoadToWallet(const mw::Coin& coin)
{
    m_coins[coin.output_id] = coin;
}

void Wallet::SaveToWallet(const std::vector<mw::Coin>& coins)
{
    WalletBatch batch(m_pWallet->GetDatabase());
    for (const mw::Coin& coin : coins) {
        m_coins[coin.output_id] = coin;
        batch.WriteMWEBCoin(coin);
    }
}

bool Wallet::GetCoin(const mw::Hash& output_id, mw::Coin& coin) const
{
    auto iter = m_coins.find(output_id);
    if (iter != m_coins.end()) {
        coin = iter->second;
        return true;
    }

    coin.Reset();
    return false;
}

mw::Keychain::Ptr Wallet::GetKeychain() const
{
    auto spk_man = m_pWallet->GetScriptPubKeyMan(OutputType::MWEB, false);
    return spk_man ? spk_man->GetMWEBKeychain() : nullptr;
}