// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Post-quantum (P2MR) key manager of the wallet: how the secret is made and how its records are protected.

#include <wallet/pqscriptpubkeyman.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>

#include <chainparams.h>
#include <fs.h>
#include <interfaces/chain.h>
#include <key.h>
#include <test/util/setup_common.h>
#include <util/system.h>
#include <util/translation.h>
#include <validation.h>

#include <boost/test/unit_test.hpp>

namespace {

//! A small key pool: every post-quantum key takes tens of milliseconds to derive.
struct PQWalletSetup : public TestChain240Setup {
    PQWalletSetup()
    {
        gArgs.ForceSetArg("-pqkeypool", "2");
        // The default wallet is made in this test's own data directory. A suite that runs earlier
        // (init_tests) can leave -walletdir set to a directory that no longer exists, and the wallet would
        // then be made in the working directory, where a wallet of an earlier run may still be.
        const fs::path wallet_dir{GetDataDir() / "wallets"};
        fs::create_directories(wallet_dir);
        gArgs.ForceSetArg("-walletdir", wallet_dir.string());
    }
    ~PQWalletSetup() { gArgs.ForceSetArg("-pqkeypool", std::to_string(PQScriptPubKeyMan::DEFAULT_LOOKAHEAD)); }
};

std::shared_ptr<CWallet> LoadDefaultWallet(interfaces::Chain& chain)
{
    DatabaseOptions options;
    DatabaseStatus status;
    bilingual_str error;
    std::vector<bilingual_str> warnings;
    auto database = MakeWalletDatabase("", options, status, error);
    BOOST_REQUIRE(database);
    auto wallet = CWallet::Create(chain, "", std::move(database), options.create_flags, error, warnings);
    BOOST_REQUIRE(wallet);
    wallet->postInitProcess();
    return wallet;
}

void UnloadDefaultWallet(std::shared_ptr<CWallet>&& wallet)
{
    SyncWithValidationInterfaceQueue();
    wallet->m_chain_notifications_handler.reset();
    UnloadWallet(std::move(wallet));
}

CKeyingMaterial ExportSecret(CWallet& wallet)
{
    CKeyingMaterial secret;
    uint32_t next_receive, next_change;
    std::string error;
    BOOST_REQUIRE_MESSAGE(wallet.ExportPQSecret(secret, next_receive, next_change, error), error);
    return secret;
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(pq_wallet_tests, PQWalletSetup)

// The post-quantum secret is random. It must not come from the HD seed or master key: their public key is
// in clear in the wallet file and in exports, and a quantum attacker who has it computes the private key.
// Two wallets with the same HD seed therefore get different post-quantum keys.
// An unused secret is replaced without asking only while the chain has never been past activation: a reorg
// back below PQHeight leaves the best header past it, and another copy of the wallet may have handed out
// addresses in the meantime.
BOOST_AUTO_TEST_CASE(pq_secret_replaceable_only_below_activation_headers)
{
    auto& consensus = const_cast<Consensus::Params&>(Params().GetConsensus());
    const Consensus::Params saved = consensus;
    consensus.PQHeight = 300;
    consensus.PQPhaseAHeight = 400;
    consensus.PQECOffHeight = 2080;
    CWallet wallet(m_node.chain.get(), "", CreateMockWalletDatabase());
    CBlockIndex* const best_header = WITH_LOCK(cs_main, return pindexBestHeader);
    CBlockIndex ahead;
    ahead.nHeight = 299; // the next block is the first post-quantum one
    {
        LOCK(wallet.cs_wallet);
        BOOST_REQUIRE(!m_node.chain->isInitialBlockDownload());
        BOOST_CHECK(wallet.PQSecretReplaceableWithoutAsking()); // tip and headers at 240
        WITH_LOCK(cs_main, pindexBestHeader = &ahead);
        BOOST_CHECK(!wallet.PQSecretReplaceableWithoutAsking());
        ahead.nHeight = 298;
        BOOST_CHECK(wallet.PQSecretReplaceableWithoutAsking());
        WITH_LOCK(cs_main, pindexBestHeader = best_header);
    }
    consensus = saved;
}

BOOST_AUTO_TEST_CASE(pq_secret_not_from_hd_seed)
{
    CKey seed;
    seed.MakeNewKey(true);
    std::vector<CKeyingMaterial> secrets;
    for (int i = 0; i < 2; ++i) {
        CWallet wallet(m_node.chain.get(), "", CreateMockWalletDatabase());
        wallet.SetupLegacyScriptPubKeyMan();
        LegacyScriptPubKeyMan* legacy = wallet.GetLegacyScriptPubKeyMan();
        BOOST_REQUIRE(legacy);
        {
            LOCK2(wallet.cs_wallet, legacy->cs_KeyStore);
            legacy->SetHDSeed(legacy->DeriveNewSeed(seed));
        }
        BOOST_REQUIRE(legacy->IsHDEnabled());
        std::string error;
        BOOST_REQUIRE_MESSAGE(wallet.PreparePQKeys(0, error), error);
        secrets.push_back(ExportSecret(wallet));
        BOOST_CHECK_EQUAL(secrets.back().size(), 32U);
    }
    BOOST_CHECK(secrets[0] != secrets[1]);
}

// A locked wallet cannot decrypt its post-quantum secret to check it. The commitment to the key records
// covers the encrypted secret, so a damaged one stops the locked wallet from handing out addresses whose
// coins it could never sign for.
BOOST_AUTO_TEST_CASE(pq_commitment_covers_encrypted_secret)
{
    const SecureString passphrase{"pass"};
    {
        auto wallet = LoadDefaultWallet(*m_node.chain);
        BOOST_REQUIRE(wallet->EncryptWallet(passphrase));
        BOOST_REQUIRE(wallet->Unlock(passphrase));
        std::string error;
        BOOST_REQUIRE_MESSAGE(wallet->PreparePQKeys(0, error), error);
        BOOST_REQUIRE(wallet->Lock());
        UnloadDefaultWallet(std::move(wallet));
    }
    {
        // Intact records: the locked wallet hands out an address.
        auto wallet = LoadDefaultWallet(*m_node.chain);
        BOOST_REQUIRE(wallet->IsLocked());
        PQScriptPubKeyMan* pq = WITH_LOCK(wallet->cs_wallet, return wallet->GetPQScriptPubKeyMan());
        BOOST_REQUIRE(pq);
        CTxDestination dest;
        std::string error;
        BOOST_CHECK_MESSAGE(pq->GetNewDestination(OutputType::LEGACY, dest, error), error);
        // Damage the encrypted secret on disk (same length, other bytes).
        const std::vector<unsigned char> damaged(48, 0x5a);
        BOOST_REQUIRE(WalletBatch(wallet->GetDatabase()).WritePQCryptedSecret(damaged));
        UnloadDefaultWallet(std::move(wallet));
    }
    {
        auto wallet = LoadDefaultWallet(*m_node.chain);
        BOOST_REQUIRE(wallet->IsLocked());
        PQScriptPubKeyMan* pq = WITH_LOCK(wallet->cs_wallet, return wallet->GetPQScriptPubKeyMan());
        BOOST_REQUIRE(pq);
        CTxDestination dest;
        std::string error;
        BOOST_CHECK(!pq->GetNewDestination(OutputType::LEGACY, dest, error));
        BOOST_CHECK(error.find("have to be checked") != std::string::npos);
        UnloadDefaultWallet(std::move(wallet));
    }
}

// The wallet hands out no address index that importpqsecret would refuse: the counters exportpqsecret
// reports are always importable.
BOOST_AUTO_TEST_CASE(pq_counters_stay_importable)
{
    CWallet wallet(m_node.chain.get(), "", CreateMockWalletDatabase());
    wallet.SetupLegacyScriptPubKeyMan();
    std::string error;
    BOOST_REQUIRE_MESSAGE(wallet.PreparePQKeys(0, error), error);
    PQScriptPubKeyMan* pq = WITH_LOCK(wallet.cs_wallet, return wallet.GetPQScriptPubKeyMan());
    BOOST_REQUIRE(pq);
    // Jump the receive counter to just below the bound (the pool is derived from the counter on).
    const uint32_t bound = PQScriptPubKeyMan::MAX_IMPORT_INDEX;
    BOOST_REQUIRE(pq->LoadNextIndex(PQScriptPubKeyMan::ACCOUNT_RECEIVE, bound - 1));
    BOOST_REQUIRE(pq->TopUp());
    CTxDestination dest;
    BOOST_CHECK_MESSAGE(pq->GetNewDestination(OutputType::LEGACY, dest, error), error);
    BOOST_CHECK(!pq->GetNewDestination(OutputType::LEGACY, dest, error));
    BOOST_CHECK(error.find("exhausted") != std::string::npos);
    CKeyingMaterial secret;
    uint32_t next_receive, next_change;
    BOOST_REQUIRE_MESSAGE(wallet.ExportPQSecret(secret, next_receive, next_change, error), error);
    BOOST_CHECK_EQUAL(next_receive, bound);
    BOOST_CHECK(next_receive <= PQScriptPubKeyMan::MAX_IMPORT_INDEX);
    BOOST_CHECK_EQUAL(pq->GetNextIndex(PQScriptPubKeyMan::ACCOUNT_RECEIVE), bound);
}

// A rescan records that another one is needed only when it found addresses in use beyond the next index:
// addresses the wallet hands out while it scans must not count, or every rescan of a busy wallet would ask
// for another one.
BOOST_AUTO_TEST_CASE(pq_found_in_use_counts_only_addresses_seen_in_use)
{
    CWallet wallet(m_node.chain.get(), "", CreateMockWalletDatabase());
    wallet.SetupLegacyScriptPubKeyMan();
    std::string error;
    BOOST_REQUIRE_MESSAGE(wallet.PreparePQKeys(0, error), error);
    PQScriptPubKeyMan* pq = WITH_LOCK(wallet.cs_wallet, return wallet.GetPQScriptPubKeyMan());
    BOOST_REQUIRE(pq);
    const uint64_t start = pq->GetFoundInUseCount();
    // What a rescan records at its start (ScanForWalletTransactions asks for another rescan if FoundNewKeysSince).
    const PQScriptPubKeyMan::ScanMark mark = pq->GetScanMark();

    // Handed out by the wallet: a new receive address, a change address kept by a transaction.
    CTxDestination dest, kept, seen;
    BOOST_REQUIRE_MESSAGE(pq->GetNewDestination(OutputType::LEGACY, dest, error), error);
    int64_t id;
    CKeyPool keypool;
    BOOST_REQUIRE(pq->GetReservedDestination(OutputType::LEGACY, true, kept, id, keypool));
    pq->KeepDestination(id, OutputType::LEGACY);
    BOOST_CHECK_EQUAL(pq->GetNextIndex(PQScriptPubKeyMan::ACCOUNT_RECEIVE), 1U);
    BOOST_CHECK_EQUAL(pq->GetNextIndex(PQScriptPubKeyMan::ACCOUNT_CHANGE), 1U);
    BOOST_CHECK_EQUAL(pq->GetFoundInUseCount(), start);
    // Seen in use again (the wallet's own transactions): already below the next index.
    pq->MarkUnusedAddresses(GetScriptForDestination(dest));
    pq->MarkUnusedAddresses(GetScriptForDestination(kept));
    BOOST_CHECK_EQUAL(pq->GetFoundInUseCount(), start);
    // The hand-outs derived keys past the mark's key ends, but nothing was found: a rescan records nothing,
    // and does not clear either (a hand-out can hide an address found in use).
    BOOST_CHECK(pq->GetKeyEnd(PQScriptPubKeyMan::ACCOUNT_RECEIVE) > mark.receive_end);
    BOOST_CHECK(pq->KeysDerivedSince(mark));
    BOOST_CHECK(!pq->FoundNewKeysSince(mark));

    // A pool address not handed out by this wallet (another copy did) found in use: counted once.
    BOOST_REQUIRE(pq->GetReservedDestination(OutputType::LEGACY, true, seen, id, keypool));
    pq->ReturnDestination(id, true, seen);
    pq->MarkUnusedAddresses(GetScriptForDestination(seen));
    BOOST_CHECK_EQUAL(pq->GetNextIndex(PQScriptPubKeyMan::ACCOUNT_CHANGE), 2U);
    BOOST_CHECK_EQUAL(pq->GetFoundInUseCount(), start + 1);
    BOOST_CHECK(pq->FoundNewKeysSince(mark));
    // Found again: not counted, nothing new.
    const PQScriptPubKeyMan::ScanMark later = pq->GetScanMark();
    pq->MarkUnusedAddresses(GetScriptForDestination(seen));
    BOOST_CHECK_EQUAL(pq->GetFoundInUseCount(), start + 1);
    BOOST_CHECK(!pq->FoundNewKeysSince(later));
    BOOST_CHECK(!pq->KeysDerivedSince(later));

    // Found in use deep inside a pool filled beforehand (keypoolrefill): counted, but its key and the keys
    // after it were stored when the scan started, so every block was searched for them: nothing new.
    BOOST_REQUIRE(pq->TopUp(PQScriptPubKeyMan::LookAhead() + 10));
    const PQScriptPubKeyMan::ScanMark filled = pq->GetScanMark();
    // Another copy of the wallet (same secret) hands out receive addresses up to `deep`.
    const CKeyingMaterial secret = ExportSecret(wallet);
    std::string fingerprint;
    BOOST_REQUIRE(PQScriptPubKeyMan::Fingerprint(secret, fingerprint));
    CWallet copy(m_node.chain.get(), "", CreateMockWalletDatabase());
    copy.SetupLegacyScriptPubKeyMan();
    BOOST_REQUIRE_MESSAGE(copy.ImportPQSecret(secret, 0, 0, fingerprint, error), error);
    PQScriptPubKeyMan* copy_pq = WITH_LOCK(copy.cs_wallet, return copy.GetPQScriptPubKeyMan());
    BOOST_REQUIRE(copy_pq);
    const uint32_t deep = pq->GetNextIndex(PQScriptPubKeyMan::ACCOUNT_RECEIVE) + 3;
    BOOST_REQUIRE(deep + PQScriptPubKeyMan::LookAhead() + 1 < filled.receive_end);
    CTxDestination deep_dest;
    while (copy_pq->GetNextIndex(PQScriptPubKeyMan::ACCOUNT_RECEIVE) <= deep) {
        BOOST_REQUIRE_MESSAGE(copy_pq->GetNewDestination(OutputType::LEGACY, deep_dest, error), error);
    }
    BOOST_REQUIRE(!pq->IsHandedOut(GetScriptForDestination(deep_dest)));
    pq->MarkUnusedAddresses(GetScriptForDestination(deep_dest));
    BOOST_CHECK_EQUAL(pq->GetNextIndex(PQScriptPubKeyMan::ACCOUNT_RECEIVE), deep + 1);
    BOOST_CHECK_EQUAL(pq->GetFoundInUseCount(), start + 2);
    BOOST_CHECK_EQUAL(pq->GetKeyEnd(PQScriptPubKeyMan::ACCOUNT_RECEIVE), filled.receive_end);
    BOOST_CHECK_EQUAL(pq->GetKeyEnd(PQScriptPubKeyMan::ACCOUNT_CHANGE), filled.change_end);
    BOOST_CHECK(!pq->KeysDerivedSince(filled));
    BOOST_CHECK(!pq->FoundNewKeysSince(filled));
}

// A change address reserved for a transaction is recorded as used only when it is kept; a returned one is
// handed out again. Otherwise every transaction built (fee quotes, sends without change, the alternative
// built for avoid-partial-spends) would use up a change index.
BOOST_AUTO_TEST_CASE(pq_change_reservation)
{
    CWallet wallet(m_node.chain.get(), "", CreateMockWalletDatabase());
    wallet.SetupLegacyScriptPubKeyMan();
    std::string error;
    BOOST_REQUIRE_MESSAGE(wallet.PreparePQKeys(0, error), error);
    PQScriptPubKeyMan* pq = WITH_LOCK(wallet.cs_wallet, return wallet.GetPQScriptPubKeyMan());
    BOOST_REQUIRE(pq);
    const auto change = PQScriptPubKeyMan::ACCOUNT_CHANGE;
    BOOST_CHECK_EQUAL(pq->GetNextIndex(change), 0U);

    CTxDestination a, b, c;
    int64_t ia, ib, ic;
    CKeyPool keypool;
    BOOST_REQUIRE(pq->GetReservedDestination(OutputType::LEGACY, true, a, ia, keypool));
    BOOST_REQUIRE(pq->GetReservedDestination(OutputType::LEGACY, true, b, ib, keypool));
    BOOST_CHECK(a != b); // two transactions being built at once get different addresses
    BOOST_CHECK_EQUAL(pq->GetNextIndex(change), 0U);

    // Returned: nothing is recorded, and the address is handed out again.
    pq->ReturnDestination(ia, true, a);
    BOOST_CHECK_EQUAL(pq->GetNextIndex(change), 0U);
    BOOST_REQUIRE(pq->GetReservedDestination(OutputType::LEGACY, true, c, ic, keypool));
    BOOST_CHECK(c == a);

    // Kept: recorded as used, never handed out again.
    pq->KeepDestination(ib, OutputType::LEGACY);
    BOOST_CHECK_EQUAL(pq->GetNextIndex(change), 2U);
    pq->ReturnDestination(ic, true, c); // below the next index now: nothing changes
    BOOST_CHECK_EQUAL(pq->GetNextIndex(change), 2U);
    CTxDestination d;
    int64_t id;
    BOOST_REQUIRE(pq->GetReservedDestination(OutputType::LEGACY, true, d, id, keypool));
    BOOST_CHECK(d != a && d != b);
    // The receive account is not touched.
    BOOST_CHECK_EQUAL(pq->GetNextIndex(PQScriptPubKeyMan::ACCOUNT_RECEIVE), 0U);
}

// A damaged unencrypted wallet whose post-quantum secret does not match its check key is not encrypted, and
// the node does not stop (encryption used to fail half-way, which ends in an assertion).
BOOST_AUTO_TEST_CASE(pq_encrypt_refuses_damaged_secret)
{
    {
        auto wallet = LoadDefaultWallet(*m_node.chain);
        std::string error;
        BOOST_REQUIRE_MESSAGE(wallet->PreparePQKeys(0, error), error);
        CKeyingMaterial other(32, 0x42);
        BOOST_REQUIRE(WalletBatch(wallet->GetDatabase()).WritePQSecret(other));
        UnloadDefaultWallet(std::move(wallet));
    }
    auto wallet = LoadDefaultWallet(*m_node.chain);
    std::string error;
    BOOST_CHECK(!wallet->CheckPQCanEncrypt(error));
    BOOST_CHECK(error.find("does not match its check key") != std::string::npos);
    BOOST_CHECK(!wallet->EncryptWallet(SecureString{"pass"}));
    BOOST_CHECK(!wallet->IsCrypted());
    UnloadDefaultWallet(std::move(wallet));
}

// A rescan that cannot extend the key pool before it starts (here: a damaged secret) looks for no key past the
// stored ones, so it must not clear a recorded need for a rescan.
BOOST_AUTO_TEST_CASE(pq_rescan_without_topup_keeps_record)
{
    {
        auto wallet = LoadDefaultWallet(*m_node.chain);
        std::string error;
        BOOST_REQUIRE_MESSAGE(wallet->PreparePQKeys(0, error), error);
        BOOST_REQUIRE(WalletBatch(wallet->GetDatabase()).WritePQSecret(CKeyingMaterial(32, 0x42)));
        UnloadDefaultWallet(std::move(wallet));
    }
    auto wallet = LoadDefaultWallet(*m_node.chain);
    PQScriptPubKeyMan* pq = WITH_LOCK(wallet->cs_wallet, return wallet->GetPQScriptPubKeyMan());
    BOOST_REQUIRE(pq && pq->IsSetUp());
    BOOST_REQUIRE(!pq->TopUp());
    pq->MarkRescanPending("test");
    pq->RecordRescanIfPending(1);
    BOOST_REQUIRE(pq->RescanRecommended());
    {
        WalletRescanReserver reserver(*wallet);
        BOOST_REQUIRE(reserver.reserve());
        const CWallet::ScanResult result = wallet->ScanForWalletTransactions(Params().GetConsensus().hashGenesisBlock, 0, {}, reserver, true);
        BOOST_CHECK(result.status == CWallet::ScanResult::SUCCESS);
    }
    BOOST_CHECK(pq->RescanRecommended());
    UnloadDefaultWallet(std::move(wallet));
}

// A wallet file with post-quantum records but without the flag (a salvaged file keeps only key records)
// gets the flag back when it is loaded.
BOOST_AUTO_TEST_CASE(pq_flag_restored_at_load)
{
    {
        auto wallet = LoadDefaultWallet(*m_node.chain);
        std::string error;
        BOOST_REQUIRE_MESSAGE(wallet->PreparePQKeys(0, error), error);
        BOOST_REQUIRE(wallet->IsWalletFlagSet(WALLET_FLAG_PQ_KEYS));
        wallet->UnsetWalletFlag(WALLET_FLAG_PQ_KEYS); // also on disk
        BOOST_REQUIRE(!wallet->IsWalletFlagSet(WALLET_FLAG_PQ_KEYS));
        UnloadDefaultWallet(std::move(wallet));
    }
    auto wallet = LoadDefaultWallet(*m_node.chain);
    BOOST_CHECK(wallet->IsWalletFlagSet(WALLET_FLAG_PQ_KEYS));
    UnloadDefaultWallet(std::move(wallet));
}

BOOST_AUTO_TEST_SUITE_END()
