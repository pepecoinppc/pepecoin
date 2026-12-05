// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_WALLET_PQSCRIPTPUBKEYMAN_H
#define BITCOIN_WALLET_PQSCRIPTPUBKEYMAN_H

#include <crypto/slhdsa.h>
#include <optional.h>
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
 *  One 32-byte secret per wallet, generated from fresh entropy and stored with the wallet's other private
 *  keys (encrypted if the wallet is). It is never derived from the HD seed or master key: their public key
 *  is in clear in the wallet file and in descriptor and xpub exports, and a quantum attacker who has it can
 *  compute the private key and everything derived from it. So a wallet backup made before this manager was
 *  created does not contain the secret: back up again, or use exportpqsecret. Keys are derived with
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
    //! The secret all post-quantum keys are derived from. Fails while the wallet is locked, and if the
    //! secret does not derive this wallet's first key (a damaged record must not pass as a backup).
    bool ExportSecret(CKeyingMaterial& secret) const;
    //! Short identifier of a secret (from its first public key), to detect a mistyped or wrong secret.
    static bool Fingerprint(const CKeyingMaterial& secret, std::string& fingerprint);
    //! Upper bound for the address counters: indexes below it are handed out, and an import accepts counters
    //! up to it (it derives every key below them, each taking tens of milliseconds). The same bound for both,
    //! so that what exportpqsecret reports can always be imported.
    static const uint32_t MAX_IMPORT_INDEX;
    bool IsSetUp() const;
    //! True if any post-quantum record was loaded or created (complete or not).
    bool HasAnyState() const;
    //! Check the loaded records for consistency. Returns an error description, or an empty string if they
    //! are complete (or if there are none at all).
    std::string ValidateLoadedState() const;

    bool GetNewDestination(const OutputType type, CTxDestination& dest, std::string& error) override;
    //! Reserves the next unused index of the account in memory only: KeepDestination records it as used,
    //! ReturnDestination gives it back (a transaction built without change, or not committed).
    bool GetReservedDestination(const OutputType type, bool internal, CTxDestination& address, int64_t& index, CKeyPool& keypool) override;
    void KeepDestination(int64_t index, const OutputType& type) override;
    void ReturnDestination(int64_t index, bool internal, const CTxDestination& addr) override;
    isminetype IsMine(const CScript& script) const override;
    bool CheckDecryptionKey(const CKeyingMaterial& master_key, bool accept_no_keys = false) override;
    bool Encrypt(const CKeyingMaterial& master_key, WalletBatch* batch) override;
    /** Whether Encrypt can succeed: the secret must match its check key (a damaged file must not stop the
     *  node half-way through encrypting). Also repairs stored unissued public keys, as TopUp does. */
    bool CheckCanEncrypt(std::string& error);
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

    //! True if P2MR coins may be missing until a rescan: a used address was found (by a block or a rescan)
    //! while the wallet was locked and the pool could not be extended, or the wallet processed blocks from
    //! PQHeight on while locked with no unused key left in an account. Pending (in memory) until a block at or
    //! after PQHeight is processed, then recorded ("pqrescan", with that block's height), so that it survives
    //! a restart after the wallet's locator has moved past the block. Also set by a rescan that found an address
    //! in use and derived keys it did not hold when it started (CWallet::ScanForWalletTransactions): recorded
    //! at once, with the rescan's start height or PQHeight if that is higher.
    bool RescanRecommended() const;
    //! The block at which the need was recorded (the lowest such block), if it was recorded.
    Optional<int> RescanNoticedAt() const;
    //! Set the pending flag (see RescanRecommended).
    void MarkRescanPending(const std::string& reason);
    //! If the flag is pending, record it with `height` (the lowest recorded height is kept).
    void RecordRescanIfPending(int height);
    //! Called when a rescan starts with the wallet unlocked (it can derive keys as it goes): returns a token
    //! for FinishRescan. A need flagged but not recorded yet stays pending: it is recorded at the next block at
    //! or after PQHeight that the scan processes, which a scan from at or below PQHeight then covers.
    uint64_t StartRescan();
    //! Called when a rescan that started unlocked completed successfully, without a stop height, from at or
    //! below PQHeight, with the wallet still unlocked (the caller checks these): the record is erased if
    //! nothing was flagged during the scan. Payments in blocks before the recorded one, to keys the locked
    //! wallet could not derive, were missed too: that is why the scan must start at or below PQHeight.
    void FinishRescan(uint64_t token);
    void LoadRescanNoticedAt(int height);

    //! True if the script is one of this manager's addresses and was handed out (or seen in use): its index
    //! is below the account's next index. A key of the pool that was not handed out yet gives false.
    bool IsHandedOut(const CScript& script) const;
    //! Next index that will be handed out for an account.
    uint32_t GetNextIndex(uint32_t account) const;
    //! How many times a transaction showed an address at or after its account's next index in use (each
    //! one moves the next index and extends the pool). Addresses handed out by the wallet are not counted.
    uint64_t GetFoundInUseCount() const;
    //! One past the highest index whose key is stored for an account (0 if none).
    uint32_t GetKeyEnd(uint32_t account) const;
    //! The key ends of both accounts and the found-in-use count, taken when a rescan starts.
    struct ScanMark {
        uint32_t receive_end{0};
        uint32_t change_end{0};
        uint64_t found{0};
    };
    ScanMark GetScanMark() const;
    //! True if keys were derived past the mark's key ends, for any reason (an address found in use, handed
    //! out, or a top-up). A rescan during which this happened looked for those keys only in the blocks after
    //! it, so it does not clear a recorded need for a rescan.
    bool KeysDerivedSince(const ScanMark& mark) const;
    //! True if, since `mark`, an address was found in use and keys were derived past the key ends of then: the
    //! rescan records a need for another. Keys derived for addresses the wallet hands out alone do not count
    //! (such a rescan records nothing, but does not clear either); neither does an address found in use whose
    //! key, and the look-ahead after it, were already stored at the mark (a pool filled with keypoolrefill).
    bool FoundNewKeysSince(const ScanMark& mark) const;

    // Loading from the wallet database.
    bool LoadSecret(const std::vector<unsigned char>& secret);
    bool LoadCryptedSecret(const std::vector<unsigned char>& crypted_secret);
    bool LoadCheckPubKey(const std::vector<unsigned char>& pubkey);
    bool LoadKey(uint32_t account, uint32_t index, const std::vector<unsigned char>& pubkey);
    bool LoadNextIndex(uint32_t account, uint32_t next);
    void LoadKeysHash(const uint256& hash);
    //! A test build before this one could derive the secret from the HD master key ("pqhd" record). Such a
    //! secret is not safe against a quantum attacker (the master public key is in clear): the wallet warns.
    void LoadSecretFromMaster(bool from_master) { m_secret_from_master = from_master; }
    bool SecretFromMaster() const { return m_secret_from_master; }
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
    uint64_t m_found_in_use GUARDED_BY(cs_pq){0}; //!< see GetFoundInUseCount (memory only)
    //! Indexes at or after m_next handed out by GetReservedDestination, not kept or returned yet (memory only).
    std::set<uint32_t> m_reserved[2] GUARDED_BY(cs_pq);
    bool m_rescan_pending GUARDED_BY(cs_pq){false};     //!< noticed, not recorded yet
    Optional<int> m_rescan_noticed_at GUARDED_BY(cs_pq); //!< recorded ("pqrescan")
    uint64_t m_rescan_epoch GUARDED_BY(cs_pq){0};        //!< counts MarkRescanPending calls
    //! Commitment to the stored public keys, written whenever they were derived from the secret. It
    //! lets a locked wallet tell that the keys it hands out are the ones that were derived.
    uint256 m_loaded_keys_hash GUARDED_BY(cs_pq);
    bool m_have_keys_hash GUARDED_BY(cs_pq){false};
    bool m_keys_authentic GUARDED_BY(cs_pq){false};
    std::atomic<bool> m_secret_from_master{false};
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
    //! reserve: do not record the index as used, only hold it in m_reserved until it is kept or returned.
    bool NextDestination(uint32_t account, CTxDestination& dest, std::string& error, uint32_t* index_out = nullptr, bool reserve = false) EXCLUSIVE_LOCKS_REQUIRED(cs_pq);
    //! Record index as used (the next index becomes index + 1, if that is higher). Returns false on a write error.
    bool MarkIndexUsed(uint32_t account, uint32_t index) EXCLUSIVE_LOCKS_REQUIRED(cs_pq);
};

#endif // BITCOIN_WALLET_PQSCRIPTPUBKEYMAN_H
