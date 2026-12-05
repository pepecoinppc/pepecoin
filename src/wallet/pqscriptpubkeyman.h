// Copyright (c) 2026 The Pepecoin developers
// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_WALLET_PQSCRIPTPUBKEYMAN_H
#define BITCOIN_WALLET_PQSCRIPTPUBKEYMAN_H

#include <crypto/slhdsa.h>
#include <script/p2mr.h>
#include <wallet/scriptpubkeyman.h>

#include <atomic>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

/** Keys and addresses for single-key post-quantum (P2MR + SLH-DSA) outputs.
 *
 *  One 32-byte secret per wallet, generated from fresh entropy (it is NOT derived from the HD seed, so a
 *  wallet backup made before this manager was created does not contain it). Keys are derived with
 *  p2mr::DeriveKey(secret, account, index): account 0 for receiving, account 1 for change.
 *
 *  The public key of every derived index is stored, so addresses can be recognised and handed out while
 *  the wallet is locked. Deriving new keys and signing need the secret.
 *
 *  The manager works the same way in legacy and in descriptor wallets. It is registered in the wallet's
 *  list of managers under ManagerID(), but it is never the "active" manager of an output type.
 */
class PQScriptPubKeyMan : public ScriptPubKeyMan
{
public:
    //! Default number of unused keys kept derived ahead of the next index, per account (-pqkeypool).
    //! Coins paid to an address further ahead than this are not seen when an older backup is restored,
    //! until the pool is extended (keypoolrefill) and the chain rescanned.
    static const uint32_t DEFAULT_LOOKAHEAD;
    //! Upper bound for -pqkeypool and keypoolrefill: deriving a key takes tens of milliseconds.
    static const uint32_t MAX_LOOKAHEAD;
    //! The configured number of keys kept ahead.
    static uint32_t LookAhead();
    static const uint32_t ACCOUNT_RECEIVE;
    static const uint32_t ACCOUNT_CHANGE;

    explicit PQScriptPubKeyMan(WalletStorage& storage) : ScriptPubKeyMan(storage) {}

    //! The id under which the (single) manager is registered in the wallet.
    static uint256 ManagerID();

    //! Create the secret and the first keys, in one database transaction. Fails if the wallet is locked or
    //! if ANY post-quantum record already exists: an existing secret is never replaced, even with force.
    bool SetupGeneration(bool force = false) override;
    //! Set the manager up from a given secret (an exported one), deriving `keys` keys per account
    //! (0: the configured pool). Same conditions as SetupGeneration.
    //! next_receive / next_change restore how many addresses were already handed out, so that none is
    //! handed out twice; keys are derived up to those indexes plus the pool.
    bool SetupWithSecret(const CKeyingMaterial& secret, uint32_t next_receive = 0, uint32_t next_change = 0);
    //! The post-quantum secret of a wallet whose HD master private key is `master`:
    //! the first 32 bytes of HMAC-SHA512(key = "PEPE-PQ-SECRET-v1", data = the 32-byte private key).
    //! Only ever fed with private material: nothing derivable from an extended public key.
    static void SecretFromHDMaster(const CKey& master, CKeyingMaterial& secret);
    //! The secret all post-quantum keys are derived from. Fails while the wallet is locked, and if the
    //! secret does not derive this wallet's first key (a damaged record must not pass as a backup).
    bool ExportSecret(CKeyingMaterial& secret) const;
    //! Short identifier of a secret (from its first public key), to detect a mistyped or wrong secret.
    static bool Fingerprint(const CKeyingMaterial& secret, std::string& fingerprint);
    //! Upper bound for the address counters accepted by an import (each key takes tens of milliseconds).
    static const uint32_t MAX_IMPORT_INDEX;
    bool IsSetUp() const;
    //! True if any post-quantum record was loaded or created (complete or not).
    bool HasAnyState() const;
    //! Check the loaded records for consistency. Returns an error description, or an empty string if they
    //! are complete (or if there are none at all).
    std::string ValidateLoadedState() const;

    bool GetNewDestination(const OutputType type, CTxDestination& dest, std::string& error) override;
    bool GetReservedDestination(const OutputType type, bool internal, CTxDestination& address, int64_t& index, CKeyPool& keypool) override;
    isminetype IsMine(const CScript& script) const override;
    bool CheckDecryptionKey(const CKeyingMaterial& master_key, bool accept_no_keys = false) override;
    bool Encrypt(const CKeyingMaterial& master_key, WalletBatch* batch) override;
    bool TopUp(unsigned int size = 0) override;
    void MarkUnusedAddresses(const CScript& script) override;
    bool CanGetAddresses(bool internal = false) const override;
    bool HavePrivateKeys() const override { return IsSetUp(); }
    unsigned int GetKeyPoolSize() const override;
    //! The creation time of the secret is not recorded, so a rescan cannot skip any block for these keys.
    //! A manager without records has nothing to look for.
    int64_t GetTimeFirstKey() const override;
    std::unique_ptr<SigningProvider> GetSolvingProvider(const CScript& script) const override;
    bool CanProvide(const CScript& script, SignatureData& sigdata) override;
    //! P2MR inputs of a PSBT are signed in CWallet::FillPSBT, which sees the previous output of every input.
    //! Contribute nothing here, and do not fail: the wallet asks every manager, also for transactions that
    //! have no post-quantum input.
    TransactionError FillPSBT(PartiallySignedTransaction&, int = 1 /* SIGHASH_ALL */, bool = true, bool = false, int* n_signed = nullptr) const override
    {
        if (n_signed) *n_signed = 0;
        return TransactionError::OK;
    }
    uint256 GetID() const override { return ManagerID(); }
    std::set<CScript> GetScriptPubKeys() const;

    /** Sign every input of tx that spends one of this manager's outputs. spent_outputs holds the previous
     *  output of every input. Returns the number of inputs signed; failures are reported in input_errors. */
    int SignInputs(CMutableTransaction& tx, const std::vector<CTxOut>& spent_outputs, std::map<int, std::string>& input_errors) const;

    //! True if a used address was seen while the wallet was locked and the pool could not be extended:
    //! a rescan with the wallet unlocked is needed to be sure no coin is missed.
    bool RescanRecommended() const;
    void ClearRescanRecommended();
    //! The keys were created when the chain already had post-quantum blocks: coins may be waiting.
    void SetRescanRecommended();

    //! Next index that will be handed out for an account.
    uint32_t GetNextIndex(uint32_t account) const;

    // Loading from the wallet database.
    bool LoadSecret(const std::vector<unsigned char>& secret);
    bool LoadCryptedSecret(const std::vector<unsigned char>& crypted_secret);
    bool LoadCheckPubKey(const std::vector<unsigned char>& pubkey);
    bool LoadKey(uint32_t account, uint32_t index, const std::vector<unsigned char>& pubkey);
    bool LoadNextIndex(uint32_t account, uint32_t next);
    void LoadKeysHash(const uint256& hash);
    void LoadHDDerived(bool hd_derived) { m_hd_derived = hd_derived; }
    //! Whether the secret was derived from the wallet's HD master key when the keys were created
    //! (an earlier backup of that HD seed then recovers them). Informative only.
    bool IsHDDerived() const { return m_hd_derived; }
    bool MarkHDDerived(bool hd_derived = true);
    //! Whether any address was handed out or seen in use.
    bool HasIssuedAddresses() const;
    //! Replace the secret and all keys of a manager that never handed out an address (wallet
    //! encryption: a copy of the unencrypted wallet must not be able to spend future coins).
    //! Fails, changing nothing, if an address was handed out, or if the wallet is locked.
    bool ReplaceUnusedSecret(const CKeyingMaterial& secret, uint32_t next_receive = 0, uint32_t next_change = 0);

private:
    typedef std::pair<uint32_t, uint32_t> KeyId; //!< (account, index)

    mutable RecursiveMutex cs_pq;
    CKeyingMaterial m_secret GUARDED_BY(cs_pq);                    //!< plaintext secret (unencrypted wallets)
    std::vector<unsigned char> m_crypted_secret GUARDED_BY(cs_pq); //!< encrypted secret (encrypted wallets)
    slhdsa::PublicKey m_check_pubkey GUARDED_BY(cs_pq){};          //!< public key of (0, 0): identifies the secret
    bool m_have_check_pubkey GUARDED_BY(cs_pq){false};
    bool m_decryption_checked GUARDED_BY(cs_pq){false};
    //! Whether the stored public keys that have not been handed out yet were re-derived and compared.
    bool m_unissued_keys_verified GUARDED_BY(cs_pq){false};
    std::map<KeyId, slhdsa::PublicKey> m_keys GUARDED_BY(cs_pq);
    std::map<CScript, KeyId> m_scripts GUARDED_BY(cs_pq);
    uint32_t m_next[2] GUARDED_BY(cs_pq){0, 0};
    bool m_topup_missed GUARDED_BY(cs_pq){false};
    //! Commitment to the stored public keys, written whenever they were derived from the secret. It
    //! lets a locked wallet tell that the keys it hands out are the ones that were derived.
    uint256 m_loaded_keys_hash GUARDED_BY(cs_pq);
    bool m_have_keys_hash GUARDED_BY(cs_pq){false};
    bool m_keys_authentic GUARDED_BY(cs_pq){false};
    std::atomic<bool> m_hd_derived{false};
    uint256 ComputeKeysHash() const EXCLUSIVE_LOCKS_REQUIRED(cs_pq);
    bool WriteKeysHash(WalletBatch& batch) EXCLUSIVE_LOCKS_REQUIRED(cs_pq);

    uint256 SecretIV() const EXCLUSIVE_LOCKS_REQUIRED(cs_pq);
    bool GetSecret(CKeyingMaterial& secret) const EXCLUSIVE_LOCKS_REQUIRED(cs_pq);
    void AddKey(uint32_t account, uint32_t index, const slhdsa::PublicKey& pubkey) EXCLUSIVE_LOCKS_REQUIRED(cs_pq);
    //! Re-derive the check key and every stored key that has not been handed out yet, and replace any that
    //! does not match (a corrupted record must never become an address). Returns false if the secret
    //! itself does not match the check key.
    bool VerifyUnissuedKeys(const CKeyingMaterial& secret, WalletBatch& batch) EXCLUSIVE_LOCKS_REQUIRED(cs_pq);
    bool SetupInternal(const CKeyingMaterial& secret, uint32_t next_receive, uint32_t next_change, bool replace) EXCLUSIVE_LOCKS_REQUIRED(cs_pq);
    bool NextDestination(uint32_t account, CTxDestination& dest, std::string& error, uint32_t* index_out = nullptr) EXCLUSIVE_LOCKS_REQUIRED(cs_pq);
};

#endif // BITCOIN_WALLET_PQSCRIPTPUBKEYMAN_H
