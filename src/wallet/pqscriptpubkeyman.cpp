// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <wallet/pqscriptpubkeyman.h>

#include <crypto/hmac_sha512.h>
#include <hash.h>
#include <key.h>
#include <logging.h>
#include <random.h>
#include <script/signingprovider.h>
#include <script/standard.h>
#include <support/cleanse.h>
#include <util/memory.h>
#include <util/strencodings.h>
#include <util/system.h>
#include <util/translation.h>
#include <wallet/crypter.h>
#include <wallet/walletdb.h>

#include <algorithm>
#include <limits>

const uint32_t PQScriptPubKeyMan::DEFAULT_LOOKAHEAD = 100;
const uint32_t PQScriptPubKeyMan::MAX_LOOKAHEAD = 10000;
const uint32_t PQScriptPubKeyMan::MAX_IMPORT_INDEX = 100000;
const uint32_t PQScriptPubKeyMan::ACCOUNT_RECEIVE = 0;
const uint32_t PQScriptPubKeyMan::ACCOUNT_CHANGE = 1;

namespace {
const size_t SECRET_SIZE = 32;
//! No address index at or above this is derived or handed out, so that the counters exportpqsecret
//! reports are always accepted by importpqsecret.
const uint32_t MAX_INDEX = PQScriptPubKeyMan::MAX_IMPORT_INDEX;

slhdsa::PublicKey ToPubKey(const std::vector<unsigned char>& v)
{
    slhdsa::PublicKey pk{};
    std::copy(v.begin(), v.end(), pk.begin());
    return pk;
}

std::vector<unsigned char> ToBytes(const slhdsa::PublicKey& pk)
{
    return std::vector<unsigned char>(pk.begin(), pk.end());
}
} // namespace

uint32_t PQScriptPubKeyMan::LookAhead()
{
    const int64_t n = gArgs.GetArg("-pqkeypool", DEFAULT_LOOKAHEAD);
    return static_cast<uint32_t>(std::max<int64_t>(1, std::min<int64_t>(n, MAX_LOOKAHEAD)));
}

uint256 PQScriptPubKeyMan::ManagerID()
{
    return (CHashWriter(SER_GETHASH, 0) << std::string{"Pepecoin post-quantum ScriptPubKeyMan"}).GetSHA256();
}

bool PQScriptPubKeyMan::IsSetUp() const
{
    LOCK(cs_pq);
    return m_have_check_pubkey && (!m_secret.empty() || !m_crypted_secret.empty());
}

uint256 PQScriptPubKeyMan::SecretIV() const
{
    return Hash(m_check_pubkey);
}

bool PQScriptPubKeyMan::GetSecret(CKeyingMaterial& secret) const
{
    if (!m_secret.empty()) {
        secret = m_secret;
        return true;
    }
    if (m_crypted_secret.empty() || m_storage.IsLocked()) return false;
    return DecryptSecret(m_storage.GetEncryptionKey(), m_crypted_secret, SecretIV(), secret) && secret.size() == SECRET_SIZE;
}

void PQScriptPubKeyMan::AddKey(uint32_t account, uint32_t index, const slhdsa::PublicKey& pubkey)
{
    m_keys[KeyId(account, index)] = pubkey;
    m_scripts[p2mr::BuildSingleKeyOutput(pubkey).script_pubkey] = KeyId(account, index);
}

bool PQScriptPubKeyMan::HasAnyState() const
{
    LOCK(cs_pq);
    return m_have_check_pubkey || !m_secret.empty() || !m_crypted_secret.empty() || !m_keys.empty() || m_next[0] != 0 || m_next[1] != 0;
}

std::string PQScriptPubKeyMan::ValidateLoadedState() const
{
    LOCK(cs_pq);
    if (!HasAnyState()) return "";
    if (!m_have_check_pubkey) return "the post-quantum check key record is missing";
    if (m_secret.empty() && m_crypted_secret.empty()) return "the post-quantum secret record is missing";
    if (!m_secret.empty() && !m_crypted_secret.empty()) return "both a plaintext and an encrypted post-quantum secret are present";
    const auto first = m_keys.find(KeyId(ACCOUNT_RECEIVE, 0));
    if (first != m_keys.end() && first->second != m_check_pubkey) return "the first post-quantum key does not match the check key";
    for (uint32_t account : {ACCOUNT_RECEIVE, ACCOUNT_CHANGE}) {
        // Every index that was handed out must have its public key, or its coins would not be recognised.
        // (A next index beyond the number of stored keys cannot be complete: do not walk a corrupt value.)
        if (m_next[account] > m_keys.size()) return "the public key of a post-quantum address that was handed out is missing";
        for (uint32_t index = 0; index < m_next[account]; ++index) {
            if (!m_keys.count(KeyId(account, index))) return "the public key of a post-quantum address that was handed out is missing";
        }
    }
    return "";
}

bool PQScriptPubKeyMan::SetupGeneration(bool)
{
    LOCK(cs_pq);
    // Never generate over existing records: a secret that exists, even with other records missing or
    // damaged, may still be needed to recover funds.
    if (HasAnyState()) return false;
    if (m_storage.IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) return false;
    if (m_storage.HasEncryptionKeys() && m_storage.IsLocked()) return false;

    CKeyingMaterial secret(SECRET_SIZE);
    GetStrongRandBytes(secret.data(), SECRET_SIZE);
    return SetupWithSecret(secret);
}

bool PQScriptPubKeyMan::ExportSecret(CKeyingMaterial& secret) const
{
    LOCK(cs_pq);
    if (!IsSetUp() || !GetSecret(secret)) return false;
    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    const bool ok = p2mr::DeriveKey(secret, ACCOUNT_RECEIVE, 0, sk, pk) && pk == m_check_pubkey;
    memory_cleanse(sk.data(), sk.size());
    if (!ok) {
        LogPrintf("ERROR: the post-quantum secret does not match its check key; it is not exported. The wallet file may be corrupt.\n");
        CKeyingMaterial().swap(secret);
    }
    return ok;
}

bool PQScriptPubKeyMan::Fingerprint(const CKeyingMaterial& secret, std::string& fingerprint)
{
    if (secret.size() != SECRET_SIZE) return false;
    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    const bool ok = p2mr::DeriveKey(secret, ACCOUNT_RECEIVE, 0, sk, pk);
    memory_cleanse(sk.data(), sk.size());
    if (!ok) return false;
    const uint256 hash = Hash(pk);
    fingerprint = HexStr(Span<const unsigned char>(hash.begin(), 4));
    return true;
}

uint256 PQScriptPubKeyMan::ComputeKeysHash() const
{
    CHashWriter hasher(SER_GETHASH, 0);
    hasher << std::string{"Pepecoin post-quantum key records v2"};
    hasher.write((const char*)m_check_pubkey.data(), m_check_pubkey.size());
    // The encrypted secret is covered too: a locked wallet cannot decrypt it to check it, and a damaged one
    // must not let it hand out addresses whose coins it could never sign for. (A plaintext secret is
    // checked directly against the check key, and is never hashed into a record.)
    hasher << m_crypted_secret;
    for (const auto& key : m_keys) { // ordered by (account, index)
        hasher << key.first.first << key.first.second;
        hasher.write((const char*)key.second.data(), key.second.size());
    }
    return hasher.GetSHA256();
}

bool PQScriptPubKeyMan::HasIssuedAddresses() const
{
    LOCK(cs_pq);
    return m_next[ACCOUNT_RECEIVE] != 0 || m_next[ACCOUNT_CHANGE] != 0;
}

bool PQScriptPubKeyMan::ReplaceUnusedSecret(const CKeyingMaterial& secret, uint32_t next_receive, uint32_t next_change)
{
    LOCK(cs_pq);
    if (!IsSetUp() || HasIssuedAddresses()) return false;
    return SetupInternal(secret, next_receive, next_change, /* replace */ true);
}

bool PQScriptPubKeyMan::WriteKeysHash(WalletBatch& batch)
{
    const uint256 hash = ComputeKeysHash();
    if (m_keys_authentic && m_have_keys_hash && hash == m_loaded_keys_hash) return true;
    if (!batch.WritePQKeysHash(hash)) return false;
    m_loaded_keys_hash = hash;
    m_have_keys_hash = true;
    m_keys_authentic = true;
    return true;
}

void PQScriptPubKeyMan::LoadKeysHash(const uint256& hash)
{
    LOCK(cs_pq);
    m_loaded_keys_hash = hash;
    m_have_keys_hash = true;
}

bool PQScriptPubKeyMan::SetupWithSecret(const CKeyingMaterial& secret, uint32_t next_receive, uint32_t next_change)
{
    LOCK(cs_pq);
    return SetupInternal(secret, next_receive, next_change, /* replace */ false);
}

bool PQScriptPubKeyMan::SetupInternal(const CKeyingMaterial& secret, uint32_t next_receive, uint32_t next_change, bool replace)
{
    if (secret.size() != SECRET_SIZE) return false;
    if (!replace && HasAnyState()) return false;
    if (m_storage.IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS)) return false;
    if (m_storage.HasEncryptionKeys() && m_storage.IsLocked()) return false;
    if (next_receive > MAX_IMPORT_INDEX || next_change > MAX_IMPORT_INDEX) return false;
    const uint32_t lookahead = LookAhead();
    const uint32_t next[2] = {next_receive, next_change};
    slhdsa::PublicKey check{};
    std::vector<std::pair<KeyId, slhdsa::PublicKey>> keys;
    for (uint32_t account : {ACCOUNT_RECEIVE, ACCOUNT_CHANGE}) {
        const uint32_t end = std::min<uint64_t>(uint64_t{next[account]} + lookahead, MAX_INDEX);
        for (uint32_t index = 0; index < end; ++index) {
            slhdsa::SecretKey sk;
            slhdsa::PublicKey pk;
            if (!p2mr::DeriveKey(secret, account, index, sk, pk)) return false;
            memory_cleanse(sk.data(), sk.size());
            if (account == ACCOUNT_RECEIVE && index == 0) check = pk;
            keys.emplace_back(KeyId(account, index), pk);
        }
    }
    const uint256 iv = Hash(check);
    std::vector<unsigned char> crypted;
    if (m_storage.HasEncryptionKeys() && !EncryptSecret(m_storage.GetEncryptionKey(), secret, iv, crypted)) return false;

    // One transaction: either the whole initial state is on disk, or none of it.
    WalletBatch batch(m_storage.GetDatabase());
    if (!batch.TxnBegin()) return false;
    bool ok = true;
    if (replace) {
        // Only ever reached for keys that were never handed out (ReplaceUnusedSecret).
        for (const auto& old : m_keys) ok = ok && batch.ErasePQKey(old.first.first, old.first.second);
        if (crypted.empty()) ok = ok && batch.ErasePQCryptedSecret();
        if (m_secret_from_master) ok = ok && batch.ErasePQSecretFromMaster(); // the new secret is random
    }
    ok = ok && batch.WritePQCheckPubKey(ToBytes(check));
    ok = ok && (crypted.empty() ? batch.WritePQSecret(secret) : batch.WritePQCryptedSecret(crypted));
    for (const auto& key : keys) {
        ok = ok && batch.WritePQKey(key.first.first, key.first.second, ToBytes(key.second));
    }
    ok = ok && batch.WritePQNextIndex(ACCOUNT_RECEIVE, next_receive) && batch.WritePQNextIndex(ACCOUNT_CHANGE, next_change);
    if (!ok) {
        batch.TxnAbort();
        return false;
    }
    if (!batch.TxnCommit()) return false;

    if (replace) {
        m_keys.clear();
        m_scripts.clear();
        CKeyingMaterial().swap(m_secret);
        m_crypted_secret.clear();
        m_keys_authentic = false;
        m_secret_from_master = false;
    }
    m_check_pubkey = check;
    m_have_check_pubkey = true;
    if (crypted.empty()) {
        m_secret = secret;
    } else {
        m_crypted_secret = std::move(crypted);
        m_decryption_checked = true;
    }
    for (const auto& key : keys) AddKey(key.first.first, key.first.second, key.second);
    m_next[ACCOUNT_RECEIVE] = next_receive;
    m_next[ACCOUNT_CHANGE] = next_change;
    m_unissued_keys_verified = true;
    WalletBatch hash_batch(m_storage.GetDatabase());
    WriteKeysHash(hash_batch); // best effort: without it a locked wallet asks to be unlocked once
    return true;
}

bool PQScriptPubKeyMan::VerifyUnissuedKeys(const CKeyingMaterial& secret, WalletBatch& batch)
{
    if (m_unissued_keys_verified) return true;
    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    if (!p2mr::DeriveKey(secret, ACCOUNT_RECEIVE, 0, sk, pk)) return false;
    memory_cleanse(sk.data(), sk.size());
    if (pk != m_check_pubkey) {
        LogPrintf("ERROR: the post-quantum secret does not match its check key. The wallet file may be corrupt.\n");
        return false;
    }
    for (auto it = m_keys.begin(); it != m_keys.end(); ++it) {
        const uint32_t account = it->first.first;
        const uint32_t index = it->first.second;
        if (index < m_next[account]) continue; // handed out already: leave as recorded
        if (!p2mr::DeriveKey(secret, account, index, sk, pk)) return false;
        memory_cleanse(sk.data(), sk.size());
        if (pk == it->second) continue;
        LogPrintf("ERROR: stored post-quantum public key %u/%u was corrupt and has been replaced.\n", account, index);
        m_scripts.erase(p2mr::BuildSingleKeyOutput(it->second).script_pubkey);
        if (!batch.WritePQKey(account, index, ToBytes(pk))) return false;
        it->second = pk;
        m_scripts[p2mr::BuildSingleKeyOutput(pk).script_pubkey] = KeyId(account, index);
    }
    m_unissued_keys_verified = true;
    return true;
}

bool PQScriptPubKeyMan::TopUp(unsigned int size)
{
    LOCK(cs_pq);
    if (!IsSetUp()) return false;
    CKeyingMaterial secret;
    if (!GetSecret(secret)) return false; // locked: cannot verify or derive keys now
    WalletBatch batch(m_storage.GetDatabase());
    if (!VerifyUnissuedKeys(secret, batch)) return false;
    // Derive first, outside the database transaction (each key takes tens of milliseconds).
    std::vector<std::pair<KeyId, slhdsa::PublicKey>> added;
    for (uint32_t account : {ACCOUNT_RECEIVE, ACCOUNT_CHANGE}) {
        // An explicit size (keypoolrefill) is honoured; 0 means the configured pool. Keys are only ever added.
        const uint32_t lookahead = size > 0 ? std::min<uint32_t>(size, MAX_LOOKAHEAD) : LookAhead();
        const uint64_t end = uint64_t{m_next[account]} + lookahead; // 64-bit: no wrap near the top of the index range
        for (uint64_t i = m_next[account]; i < end && i < MAX_INDEX; ++i) {
            const uint32_t index = static_cast<uint32_t>(i);
            if (m_keys.count(KeyId(account, index))) continue;
            slhdsa::SecretKey sk;
            slhdsa::PublicKey pk;
            if (!p2mr::DeriveKey(secret, account, index, sk, pk)) return false;
            memory_cleanse(sk.data(), sk.size());
            added.emplace_back(KeyId(account, index), pk);
        }
    }
    if (added.empty()) {
        // Every stored key that can still be handed out is known to come from the secret.
        WriteKeysHash(batch);
        return true;
    }
    // The new keys and the commitment that covers them in one transaction: a key record must never be on
    // disk without the commitment (a locked wallet would refuse to hand out addresses), nor the commitment
    // without its keys. On failure the in-memory state is put back as it was.
    const uint256 old_hash = m_loaded_keys_hash;
    const bool old_have_hash = m_have_keys_hash;
    const bool old_authentic = m_keys_authentic;
    bool ok = batch.TxnBegin();
    for (size_t i = 0; ok && i < added.size(); ++i) {
        ok = batch.WritePQKey(added[i].first.first, added[i].first.second, ToBytes(added[i].second));
        if (ok) AddKey(added[i].first.first, added[i].first.second, added[i].second);
    }
    ok = ok && WriteKeysHash(batch) && batch.TxnCommit();
    if (!ok) {
        batch.TxnAbort();
        for (const auto& key : added) {
            const auto it = m_keys.find(key.first);
            if (it == m_keys.end()) continue;
            m_scripts.erase(p2mr::BuildSingleKeyOutput(it->second).script_pubkey);
            m_keys.erase(it);
        }
        m_loaded_keys_hash = old_hash;
        m_have_keys_hash = old_have_hash;
        m_keys_authentic = old_authentic;
        LogPrintf("ERROR: could not write new post-quantum keys to the wallet database.\n");
        return false;
    }
    return true;
}

bool PQScriptPubKeyMan::NextDestination(uint32_t account, CTxDestination& dest, std::string& error, uint32_t* index_out, bool reserve)
{
    if (!IsSetUp()) {
        error = _("Error: post-quantum keys are not set up in this wallet.").translated;
        return false;
    }
    // Never hand out an address before the secret is known to match the stored keys, whenever the secret
    // can be read: coins sent to a key that the secret does not derive could never be spent. A locked
    // wallet cannot check here; its secret is checked against the check key when it is unlocked.
    if (!m_unissued_keys_verified) {
        CKeyingMaterial secret;
        if (GetSecret(secret)) {
            WalletBatch batch(m_storage.GetDatabase());
            if (!VerifyUnissuedKeys(secret, batch)) {
                error = _("Error: the post-quantum secret of this wallet does not match its keys. The wallet file may be corrupt: restore a backup.").translated;
                return false;
            }
        } else {
            // Locked: the keys cannot be re-derived. Hand one out only if the stored keys still match
            // the commitment written when they were derived; coins sent to a damaged key would be lost.
            if (!m_keys_authentic) m_keys_authentic = m_have_keys_hash && ComputeKeysHash() == m_loaded_keys_hash;
            if (!m_keys_authentic) {
                error = _("Error: the post-quantum keys of this wallet have to be checked before a new address is handed out. Unlock the wallet once.").translated;
                return false;
            }
        }
    }
    // The next index that is neither used nor reserved by a transaction being built.
    uint32_t index = m_next[account];
    while (m_reserved[account].count(index)) ++index;
    if (index >= MAX_INDEX) {
        error = strprintf(_("Error: post-quantum address indexes are exhausted (%u per account). Create a new wallet for new addresses.").translated, MAX_INDEX);
        return false;
    }
    auto it = m_keys.find(KeyId(account, index));
    if (it == m_keys.end()) {
        TopUp();
        it = m_keys.find(KeyId(account, index));
        if (it == m_keys.end()) {
            error = _("Error: no post-quantum addresses left. Unlock the wallet so that new keys can be derived.").translated;
            return false;
        }
    }
    const CScript script = p2mr::BuildSingleKeyOutput(it->second).script_pubkey;
    CTxDestination result;
    if (!ExtractDestination(script, result)) {
        error = "Error: cannot encode the post-quantum address";
        return false;
    }
    if (reserve) {
        // Held in memory until KeepDestination (recorded before the transaction is committed) or
        // ReturnDestination. An address that was only reserved holds no coins after a crash.
        m_reserved[account].insert(index);
    } else if (!MarkIndexUsed(account, index)) {
        // Persist the new index before the address leaves this function: after a crash it must not be issued twice.
        error = _("Error: could not write to the wallet database").translated;
        return false;
    }
    if (index_out) *index_out = index;
    dest = result;
    return true;
}

bool PQScriptPubKeyMan::MarkIndexUsed(uint32_t account, uint32_t index)
{
    AssertLockHeld(cs_pq);
    if (index < m_next[account]) {
        m_reserved[account].erase(index);
        return true;
    }
    // On a failed write the index stays reserved, so that this session does not hand it out again.
    if (!WalletBatch(m_storage.GetDatabase()).WritePQNextIndex(account, index + 1)) return false;
    m_next[account] = index + 1;
    // Reservations below the new next index are covered by it (such an address is never handed out again).
    m_reserved[account].erase(m_reserved[account].begin(), m_reserved[account].lower_bound(m_next[account]));
    TopUp(); // best effort; fails silently while the wallet is locked
    return true;
}

bool PQScriptPubKeyMan::GetNewDestination(const OutputType, CTxDestination& dest, std::string& error)
{
    LOCK(cs_pq);
    return NextDestination(ACCOUNT_RECEIVE, dest, error);
}

bool PQScriptPubKeyMan::GetReservedDestination(const OutputType, bool internal, CTxDestination& address, int64_t& index, CKeyPool& keypool)
{
    LOCK(cs_pq);
    uint32_t used{0};
    std::string error;
    const uint32_t account = internal ? ACCOUNT_CHANGE : ACCOUNT_RECEIVE;
    if (!NextDestination(account, address, error, &used, /*reserve=*/true)) return false;
    // The account goes into the upper half of the index handed back to Keep/ReturnDestination.
    index = (int64_t{account} << 32) | used;
    keypool.fInternal = internal;
    return true;
}

void PQScriptPubKeyMan::KeepDestination(int64_t index, const OutputType&)
{
    LOCK(cs_pq);
    const uint32_t account = uint32_t(index >> 32) == ACCOUNT_CHANGE ? ACCOUNT_CHANGE : ACCOUNT_RECEIVE;
    if (!MarkIndexUsed(account, uint32_t(index & 0xffffffff))) {
        LogPrintf("Error: could not record post-quantum %s index %u as used\n", account == ACCOUNT_CHANGE ? "change" : "receive", uint32_t(index & 0xffffffff));
    }
}

void PQScriptPubKeyMan::ReturnDestination(int64_t index, bool, const CTxDestination&)
{
    LOCK(cs_pq);
    const uint32_t account = uint32_t(index >> 32) == ACCOUNT_CHANGE ? ACCOUNT_CHANGE : ACCOUNT_RECEIVE;
    m_reserved[account].erase(uint32_t(index & 0xffffffff));
}

isminetype PQScriptPubKeyMan::IsMine(const CScript& script) const
{
    LOCK(cs_pq);
    return m_scripts.count(script) ? ISMINE_SPENDABLE : ISMINE_NO;
}

void PQScriptPubKeyMan::MarkUnusedAddresses(const CScript& script)
{
    LOCK(cs_pq);
    const auto it = m_scripts.find(script);
    if (it == m_scripts.end()) return;
    const uint32_t account = it->second.first;
    const uint32_t index = it->second.second;
    if (index >= m_next[account] && index < MAX_INDEX) {
        if (!WalletBatch(m_storage.GetDatabase()).WritePQNextIndex(account, index + 1)) {
            // Keep going with the in-memory value: it still prevents reuse until the next restart.
            LogPrintf("ERROR: could not record that post-quantum address %u/%u was used.\n", account, index);
        }
        m_next[account] = index + 1;
        ++m_found_in_use;
        if (!TopUp()) {
            // Locked: the pool cannot follow the addresses that are being found in use. Coins on
            // addresses beyond the stored keys are not seen until the wallet is unlocked and rescanned.
            MarkRescanPending("a used post-quantum address was found while the wallet is locked, and the key pool could not be extended.");
        }
    }
}

bool PQScriptPubKeyMan::RescanRecommended() const
{
    LOCK(cs_pq);
    return m_rescan_pending || bool(m_rescan_noticed_at);
}

Optional<int> PQScriptPubKeyMan::RescanNoticedAt() const
{
    LOCK(cs_pq);
    return m_rescan_noticed_at;
}

void PQScriptPubKeyMan::MarkRescanPending(const std::string& reason)
{
    LOCK(cs_pq);
    ++m_rescan_epoch;
    if (m_rescan_pending) return;
    m_rescan_pending = true;
    LogPrintf("WARNING: %s Unlock the wallet and run rescanblockchain: coins on later post-quantum addresses may be missing.\n", reason);
}

void PQScriptPubKeyMan::RecordRescanIfPending(int height)
{
    LOCK(cs_pq);
    if (!m_rescan_pending) return;
    if (!m_rescan_noticed_at || height < *m_rescan_noticed_at) {
        if (!WalletBatch(m_storage.GetDatabase()).WritePQRescan(height)) {
            LogPrintf("ERROR: could not record that the wallet needs a rescan (noticed at block %d).\n", height);
            return; // stays pending: tried again at the next block
        }
        m_rescan_noticed_at = height;
        LogPrintf("Post-quantum keys: recorded that a rescan is needed (noticed at block %d).\n", height);
    }
    m_rescan_pending = false;
}

uint64_t PQScriptPubKeyMan::StartRescan()
{
    LOCK(cs_pq);
    return m_rescan_epoch;
}

void PQScriptPubKeyMan::FinishRescan(uint64_t token)
{
    LOCK(cs_pq);
    if (token != m_rescan_epoch || m_rescan_pending || !m_rescan_noticed_at) return;
    if (!WalletBatch(m_storage.GetDatabase()).ErasePQRescan()) return;
    LogPrintf("Post-quantum keys: the completed rescan covers the recorded need for a rescan (noticed at block %d).\n", *m_rescan_noticed_at);
    m_rescan_noticed_at.reset();
}

void PQScriptPubKeyMan::LoadRescanNoticedAt(int height)
{
    LOCK(cs_pq);
    m_rescan_noticed_at = height;
}

bool PQScriptPubKeyMan::IsHandedOut(const CScript& script) const
{
    LOCK(cs_pq);
    const auto it = m_scripts.find(script);
    return it != m_scripts.end() && it->second.second < m_next[it->second.first];
}

bool PQScriptPubKeyMan::CanGetAddresses(bool internal) const
{
    LOCK(cs_pq);
    const uint32_t account = internal ? ACCOUNT_CHANGE : ACCOUNT_RECEIVE;
    return m_keys.count(KeyId(account, m_next[account])) > 0;
}

unsigned int PQScriptPubKeyMan::GetKeyPoolSize() const
{
    LOCK(cs_pq);
    unsigned int n{0};
    for (const auto& key : m_keys) {
        if (key.first.second >= m_next[key.first.first]) ++n;
    }
    return n;
}

int64_t PQScriptPubKeyMan::GetTimeFirstKey() const
{
    return HasAnyState() ? 0 : std::numeric_limits<int64_t>::max();
}

uint32_t PQScriptPubKeyMan::GetNextIndex(uint32_t account) const
{
    LOCK(cs_pq);
    return account < 2 ? m_next[account] : 0;
}

uint64_t PQScriptPubKeyMan::GetFoundInUseCount() const
{
    LOCK(cs_pq);
    return m_found_in_use;
}

PQScriptPubKeyMan::ScanMark PQScriptPubKeyMan::GetScanMark() const
{
    ScanMark mark;
    mark.receive_end = GetKeyEnd(ACCOUNT_RECEIVE);
    mark.change_end = GetKeyEnd(ACCOUNT_CHANGE);
    mark.found = GetFoundInUseCount();
    return mark;
}

bool PQScriptPubKeyMan::KeysDerivedSince(const ScanMark& mark) const
{
    return GetKeyEnd(ACCOUNT_RECEIVE) > mark.receive_end || GetKeyEnd(ACCOUNT_CHANGE) > mark.change_end;
}

bool PQScriptPubKeyMan::FoundNewKeysSince(const ScanMark& mark) const
{
    return GetFoundInUseCount() != mark.found && KeysDerivedSince(mark);
}

uint32_t PQScriptPubKeyMan::GetKeyEnd(uint32_t account) const
{
    LOCK(cs_pq);
    if (account > 1) return 0;
    const auto it = m_keys.lower_bound(KeyId(account + 1, 0));
    if (it == m_keys.begin()) return 0;
    const auto last = std::prev(it);
    return last->first.first == account ? last->first.second + 1 : 0;
}

std::unique_ptr<SigningProvider> PQScriptPubKeyMan::GetSolvingProvider(const CScript& script) const
{
    // There is nothing for the classical signing code to solve. A non-null provider only tells the
    // wallet that this output is ours; sizes and signatures are handled by the P2MR-specific code.
    if (IsMine(script) == ISMINE_NO) return nullptr;
    return MakeUnique<FlatSigningProvider>();
}

bool PQScriptPubKeyMan::CanProvide(const CScript& script, SignatureData&)
{
    return IsMine(script) != ISMINE_NO;
}

std::set<CScript> PQScriptPubKeyMan::GetScriptPubKeys() const
{
    LOCK(cs_pq);
    std::set<CScript> result;
    for (const auto& entry : m_scripts) result.insert(entry.first);
    return result;
}

int PQScriptPubKeyMan::SignInputs(CMutableTransaction& tx, const std::vector<CTxOut>& spent_outputs, std::map<int, std::string>& input_errors) const
{
    LOCK(cs_pq);
    if (spent_outputs.size() != tx.vin.size()) return 0;
    CKeyingMaterial secret;
    bool have_secret = false;
    int n_signed{0};
    for (unsigned int i = 0; i < tx.vin.size(); ++i) {
        const auto it = m_scripts.find(spent_outputs[i].scriptPubKey);
        if (it == m_scripts.end()) continue;
        if (!have_secret) {
            if (!GetSecret(secret)) {
                input_errors[i] = "The wallet is locked: cannot sign the post-quantum input";
                continue;
            }
            have_secret = true;
        }
        slhdsa::SecretKey sk;
        slhdsa::PublicKey pk;
        // The derived key must be the one the address was built from (guards against a corrupt record).
        const bool ok = p2mr::DeriveKey(secret, it->second.first, it->second.second, sk, pk) &&
                        pk == m_keys.at(it->second) && p2mr::SignInput(tx, i, spent_outputs, sk);
        memory_cleanse(sk.data(), sk.size());
        if (ok) {
            ++n_signed;
            input_errors.erase(i);
        } else {
            input_errors[i] = "Could not sign the post-quantum input";
        }
    }
    return n_signed;
}

bool PQScriptPubKeyMan::CheckDecryptionKey(const CKeyingMaterial& master_key, bool)
{
    LOCK(cs_pq);
    if (!m_secret.empty()) return false; // an unencrypted secret in a wallet that is being unlocked
    if (m_crypted_secret.empty()) return true; // nothing to decrypt
    CKeyingMaterial secret;
    if (!DecryptSecret(master_key, m_crypted_secret, SecretIV(), secret) || secret.size() != SECRET_SIZE) return false;
    // Cheap check once the key is known to be right: the ciphertext must still decrypt.
    if (m_decryption_checked) return true;
    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    if (!p2mr::DeriveKey(secret, ACCOUNT_RECEIVE, 0, sk, pk)) return false;
    memory_cleanse(sk.data(), sk.size());
    if (pk != m_check_pubkey) return false;
    m_decryption_checked = true;
    return true;
}

bool PQScriptPubKeyMan::CheckCanEncrypt(std::string& error)
{
    LOCK(cs_pq);
    if (!m_crypted_secret.empty()) {
        error = "the wallet file holds an encrypted post-quantum secret, but the wallet is not encrypted";
        return false;
    }
    if (m_secret.empty()) return true;
    WalletBatch batch(m_storage.GetDatabase());
    if (!VerifyUnissuedKeys(m_secret, batch)) {
        error = "the post-quantum keys could not be checked against the secret (the secret does not match its check key, or a repaired key could not be written): the wallet file may be damaged";
        return false;
    }
    return true;
}

bool PQScriptPubKeyMan::Encrypt(const CKeyingMaterial& master_key, WalletBatch* batch)
{
    LOCK(cs_pq);
    if (!m_crypted_secret.empty()) return false;
    if (m_secret.empty()) return true; // not set up yet: nothing to encrypt
    // The commitment written below vouches for the stored keys: check them against the secret first.
    if (!VerifyUnissuedKeys(m_secret, *batch)) return false;
    std::vector<unsigned char> crypted;
    if (!EncryptSecret(master_key, m_secret, SecretIV(), crypted)) return false;
    if (!batch->WritePQCryptedSecret(crypted)) return false;
    m_crypted_secret = std::move(crypted);
    CKeyingMaterial().swap(m_secret); // release (and thereby cleanse) the plaintext buffer, not just empty it
    m_decryption_checked = true;
    // The commitment covers the encrypted secret: write it again, in the same batch, for the new record.
    m_keys_authentic = false;
    return WriteKeysHash(*batch);
}

bool PQScriptPubKeyMan::LoadSecret(const std::vector<unsigned char>& secret)
{
    LOCK(cs_pq);
    if (secret.size() != SECRET_SIZE) return false;
    m_secret.assign(secret.begin(), secret.end());
    return true;
}

bool PQScriptPubKeyMan::LoadCryptedSecret(const std::vector<unsigned char>& crypted_secret)
{
    LOCK(cs_pq);
    if (crypted_secret.empty()) return false;
    m_crypted_secret = crypted_secret;
    return true;
}

bool PQScriptPubKeyMan::LoadCheckPubKey(const std::vector<unsigned char>& pubkey)
{
    LOCK(cs_pq);
    if (pubkey.size() != slhdsa::PUBLIC_KEY_SIZE) return false;
    m_check_pubkey = ToPubKey(pubkey);
    m_have_check_pubkey = true;
    return true;
}

bool PQScriptPubKeyMan::LoadKey(uint32_t account, uint32_t index, const std::vector<unsigned char>& pubkey)
{
    LOCK(cs_pq);
    if (account > ACCOUNT_CHANGE || pubkey.size() != slhdsa::PUBLIC_KEY_SIZE) return false;
    AddKey(account, index, ToPubKey(pubkey));
    return true;
}

bool PQScriptPubKeyMan::LoadNextIndex(uint32_t account, uint32_t next)
{
    LOCK(cs_pq);
    if (account > ACCOUNT_CHANGE) return false;
    m_next[account] = next;
    return true;
}
