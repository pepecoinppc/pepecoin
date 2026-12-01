// Copyright (c) 2020 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <key.h>
#include <key_io.h>
#include <util/strencodings.h>
#include <bech32.h>
#include <mweb/mweb_models.h>
#include <mw/models/tx/Output.h>
#include <mw/models/tx/Transaction.h>
#include <script/standard.h>
#include <test/util/setup_common.h>
#include <wallet/scriptpubkeyman.h>
#include <wallet/wallet.h>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(scriptpubkeyman_tests, BasicTestingSetup)

namespace {

PublicKey MalformedPublicKey()
{
    std::array<uint8_t, 33> bytes{};
    bytes[0] = 0x04;
    return PublicKey(bytes.data());
}

Output WithMWEBKeys(const Output& output, const PublicKey& key_exchange, const PublicKey& output_key)
{
    OutputMessage message{
        output.GetFeatures(),
        key_exchange,
        output.GetViewTag(),
        output.GetMaskedValue(),
        output.GetMaskedNonce()
    };

    return Output{
        output.GetCommitment(),
        output.GetSenderPubKey(),
        output_key,
        std::move(message),
        output.GetRangeProof(),
        output.GetSignature()
    };
}

CTransactionRef MWEBTransaction(Output output)
{
    Kernel kernel = Kernel::Create(
        BlindingFactor::Random(),
        boost::none,
        0,
        boost::none,
        std::vector<PegOutCoin>{},
        boost::none
    );

    CMutableTransaction tx;
    tx.mweb_tx = MWEB::Tx{mw::Transaction::Create(
        BlindingFactor::Random(),
        BlindingFactor::Random(),
        std::vector<Input>{},
        std::vector<Output>{std::move(output)},
        std::vector<Kernel>{std::move(kernel)}
    )};
    return MakeTransactionRef(std::move(tx));
}

} // namespace

// Test LegacyScriptPubKeyMan::CanProvide behavior, making sure it returns true
// for recognized scripts even when keys may not be available for signing.
BOOST_AUTO_TEST_CASE(CanProvide)
{
    // Set up wallet and keyman variables.
    NodeContext node;
    std::unique_ptr<interfaces::Chain> chain = interfaces::MakeChain(node);
    CWallet wallet(chain.get(), "", CreateDummyWalletDatabase());
    LegacyScriptPubKeyMan& keyman = *wallet.GetOrCreateLegacyScriptPubKeyMan();

    // Make a 1 of 2 multisig script
    std::vector<CKey> keys(2);
    std::vector<CPubKey> pubkeys;
    for (CKey& key : keys) {
        key.MakeNewKey(true);
        pubkeys.emplace_back(key.GetPubKey());
    }
    CScript multisig_script = GetScriptForMultisig(1, pubkeys);
    CScript p2sh_script = GetScriptForDestination(ScriptHash(multisig_script));
    SignatureData data;

    // Verify the p2sh(multisig) script is not recognized until the multisig
    // script is added to the keystore to make it solvable
    BOOST_CHECK(!keyman.CanProvide(p2sh_script, data));
    keyman.AddCScript(multisig_script);
    BOOST_CHECK(keyman.CanProvide(p2sh_script, data));
}

// The expected addresses are Litecoin's vectors. Key derivation is the same
// (same seed, m/0'/100'), only the address prefix differs, so the comparison
// encodes with Litecoin's prefix.
static std::string LitecoinVector(const StealthAddress& address)
{
    std::vector<uint8_t> serialized = address.Serialized();
    std::vector<uint8_t> converted = {0};
    ConvertBits<8, 5, true>([&](unsigned char c) { converted.push_back(c); }, serialized.begin(), serialized.end());
    return bech32::Encode(bech32::Encoding::BECH32, "ltcmweb", converted);
}

BOOST_AUTO_TEST_CASE(StealthAddresses)
{
    // Set up wallet and keyman variables.
    NodeContext node;
    std::unique_ptr<interfaces::Chain> chain = interfaces::MakeChain(node);
    CKey key = DecodeSecret("6JtH8dBkBqpxHLyDeXxZqRHmNNGZZzB1Ye6XmCqGQZGYL5s67oz" /* Litecoin's test key 6usgJoGK..., re-encoded with the Dogecoin secret key prefix */);

    // Deviation from Litecoin: an HD-split wallet that was not upgraded to MWEB gets no MWEB keychain.
    {
        CWallet split_wallet(chain.get(), "", CreateMockWalletDatabase());
        split_wallet.SetMinVersion(WalletFeature::FEATURE_HD_SPLIT);
        LegacyScriptPubKeyMan& split_keyman = *split_wallet.GetOrCreateLegacyScriptPubKeyMan();
        split_keyman.SetHDSeed(split_keyman.DeriveNewSeed(key));
        split_keyman.TopUp();
        BOOST_CHECK(split_keyman.GetMWEBKeychain() == nullptr);
        BOOST_CHECK_EQUAL(split_wallet.GetVersion(), static_cast<int>(WalletFeature::FEATURE_HD_SPLIT));
    }

    CWallet wallet(chain.get(), "", CreateMockWalletDatabase());
    wallet.SetMinVersion(WalletFeature::FEATURE_MWEB); // Litecoin uses FEATURE_HD_SPLIT here
    LegacyScriptPubKeyMan& keyman = *wallet.GetOrCreateLegacyScriptPubKeyMan();

    // Set HD seed
    CPubKey seed = keyman.DeriveNewSeed(key);
    keyman.SetHDSeed(seed);
    keyman.TopUp();

    // Check generated MWEB keychain
    mw::Keychain::Ptr mweb_keychain = keyman.GetMWEBKeychain();
    BOOST_CHECK(mweb_keychain != nullptr);
    BOOST_CHECK(mweb_keychain->GetSpendSecret().ToHex() == "2396e5c33b07dfa2d9e70da1dcbdad0ad2399e5672ff2d4afbe3b20bccf3ba1b");
    BOOST_CHECK(mweb_keychain->GetScanSecret().ToHex() == "918271168655385e387907612ee09d755be50c4685528f9f53eabae380ecba97");

    // Check "change" (idx=0) address is USED
    StealthAddress change_address = mweb_keychain->GetStealthAddress(0);
    BOOST_CHECK(LitecoinVector(change_address) == "ltcmweb1qq20e2arnhvxw97katjkmsd35agw3capxjkrkh7dk8d30rczm8ypxuq329nwh2twmchhqn3jqh7ua4ps539f6aazh79jy76urqht4qa59ts3at6gf");
    BOOST_CHECK(keyman.IsMine(change_address) == ISMINE_SPENDABLE);
    BOOST_CHECK(keyman.GetAllReserveKeys().find(change_address.B().GetID()) == keyman.GetAllReserveKeys().end());
    BOOST_CHECK(*keyman.GetMetadata(change_address)->mweb_index == 0);

    // Check "peg-in" (idx=1) address is USED
    StealthAddress pegin_address = mweb_keychain->GetStealthAddress(1);
    BOOST_CHECK(LitecoinVector(pegin_address) == "ltcmweb1qqg5hddkl4uhspjwg9tkmatxa4s6gswdaq9swl8vsg5xxznmye7phcqatzc62mzkg788tsrfcuegxe9q3agf5cplw7ztqdusqf7x3n2tl55x4gvyt");
    BOOST_CHECK(keyman.IsMine(pegin_address) == ISMINE_SPENDABLE);
    BOOST_CHECK(keyman.GetAllReserveKeys().find(pegin_address.B().GetID()) == keyman.GetAllReserveKeys().end());
    BOOST_CHECK(*keyman.GetMetadata(pegin_address)->mweb_index == 1);

    // Check first receive (idx=2) address is UNUSED
    StealthAddress receive_address = mweb_keychain->GetStealthAddress(2);
    BOOST_CHECK(LitecoinVector(receive_address) == "ltcmweb1qq0yq03ewm830ugmkkvrvjmyyeslcpwk8ayd7k27qx63sryy6kx3ksqm3k6jd24ld3r5dp5lzx7rm7uyxfujf8sn7v4nlxeqwrcq6k6xxwqdc6tl3");
    BOOST_CHECK(keyman.IsMine(receive_address) == ISMINE_SPENDABLE);
    BOOST_CHECK(keyman.GetAllReserveKeys().find(receive_address.B().GetID()) != keyman.GetAllReserveKeys().end());
    BOOST_CHECK(*keyman.GetMetadata(receive_address)->mweb_index == 2);

    BOOST_CHECK(keyman.GetHDChain().nMWEBIndexCounter == 1002);
}

BOOST_AUTO_TEST_CASE(MalformedMWEBOutputKeys)
{
    NodeContext node;
    std::unique_ptr<interfaces::Chain> chain = interfaces::MakeChain(node);
    CWallet wallet(chain.get(), "", CreateMockWalletDatabase());
    wallet.SetMinVersion(WalletFeature::FEATURE_MWEB); // Litecoin uses FEATURE_HD_SPLIT here
    LegacyScriptPubKeyMan& keyman = *wallet.GetOrCreateLegacyScriptPubKeyMan();

    CKey seed_key = DecodeSecret("6JtH8dBkBqpxHLyDeXxZqRHmNNGZZzB1Ye6XmCqGQZGYL5s67oz" /* Litecoin's test key 6usgJoGK..., re-encoded with the Dogecoin secret key prefix */);
    keyman.SetHDSeed(keyman.DeriveNewSeed(seed_key));
    keyman.TopUp();

    mw::Keychain::Ptr mweb_keychain = keyman.GetMWEBKeychain();
    BOOST_REQUIRE(mweb_keychain != nullptr);

    constexpr CAmount amount = 1'234'567;
    Output valid_output = Output::Create(
        nullptr,
        SecretKey::Random(),
        mweb_keychain->GetStealthAddress(2),
        amount
    );

    mw::Coin valid_coin;
    BOOST_REQUIRE(mweb_keychain->RewindOutput(valid_output, valid_coin));
    BOOST_CHECK_EQUAL(valid_coin.address_index, 2);
    BOOST_CHECK_EQUAL(valid_coin.amount, amount);
    BOOST_CHECK(valid_coin.output_id == valid_output.GetOutputID());
    BOOST_CHECK(!valid_coin.HasSpendKey()); // deviation from Litecoin: derived when spent, see MWEBSpendKeyNotStored

    const PublicKey malformed_key = MalformedPublicKey();
    const Output malformed_ke = WithMWEBKeys(valid_output, malformed_key, valid_output.Ko());
    const Output malformed_ko = WithMWEBKeys(valid_output, valid_output.Ke(), malformed_key);

    auto check_rewind_failure = [&](const Output& output) {
        mw::Coin coin = valid_coin;
        const std::vector<uint8_t> original_coin = coin.Serialized();
        bool rewound = true;
        BOOST_CHECK_NO_THROW(rewound = mweb_keychain->RewindOutput(output, coin));
        BOOST_CHECK(!rewound);
        BOOST_CHECK(coin.Serialized() == original_coin);
    };

    check_rewind_failure(malformed_ke);
    check_rewind_failure(malformed_ko);

    auto check_callback_ignores_output = [&](const Output& output) {
        const CTransactionRef tx = MWEBTransaction(output);
        size_t wallet_size;
        {
            LOCK(wallet.cs_wallet);
            wallet_size = wallet.mapWallet.size();
        }

        BOOST_CHECK_NO_THROW(wallet.transactionAddedToMempool(tx, 0));

        {
            LOCK(wallet.cs_wallet);
            BOOST_CHECK_EQUAL(wallet.mapWallet.size(), wallet_size);
        }
        mw::Coin stored_coin;
        BOOST_CHECK(!wallet.GetMWWallet()->GetCoin(output.GetOutputID(), stored_coin));
    };

    check_callback_ignores_output(malformed_ke);
    check_callback_ignores_output(malformed_ko);

    const CTransactionRef valid_tx = MWEBTransaction(valid_output);
    BOOST_CHECK_NO_THROW(wallet.transactionAddedToMempool(valid_tx, 0));
    {
        LOCK(wallet.cs_wallet);
        BOOST_CHECK_EQUAL(wallet.mapWallet.count(valid_tx->GetHash()), 1);
    }

    mw::Coin stored_coin;
    BOOST_REQUIRE(wallet.GetMWWallet()->GetCoin(valid_output.GetOutputID(), stored_coin));
    BOOST_CHECK_EQUAL(stored_coin.address_index, 2);
    BOOST_CHECK_EQUAL(stored_coin.amount, amount);
}

// `salvage` drops key metadata. A wallet that still holds its MWEB address keys
// must get their MWEB index back when the keychain is loaded, or it cannot
// recognise any of its MWEB outputs.
BOOST_AUTO_TEST_CASE(MWEBKeyMetadataRepair)
{
    NodeContext node;
    std::unique_ptr<interfaces::Chain> chain = interfaces::MakeChain(node);
    CWallet wallet(chain.get(), "", CreateMockWalletDatabase());
    wallet.SetMinVersion(WalletFeature::FEATURE_MWEB);
    LegacyScriptPubKeyMan& keyman = *wallet.GetOrCreateLegacyScriptPubKeyMan();
    CKey key = DecodeSecret("6JtH8dBkBqpxHLyDeXxZqRHmNNGZZzB1Ye6XmCqGQZGYL5s67oz");
    keyman.SetHDSeed(keyman.DeriveNewSeed(key));
    keyman.TopUp();

    mw::Keychain::Ptr keychain = keyman.GetMWEBKeychain();
    BOOST_REQUIRE(keychain != nullptr);
    const std::vector<uint32_t> indexes{0, 1, 2, 7};
    for (uint32_t index : indexes) {
        auto meta = keyman.GetMetadata(keychain->GetStealthAddress(index));
        BOOST_REQUIRE(meta != nullptr);
        BOOST_REQUIRE(!!meta->mweb_index);
        BOOST_CHECK_EQUAL(*meta->mweb_index, index);
    }

    // What salvage leaves behind: the keys, without their metadata.
    {
        LOCK(keyman.cs_KeyStore);
        keyman.mapKeyMetadata.clear();
    }
    BOOST_CHECK(keyman.GetMetadata(keychain->GetStealthAddress(2)) == nullptr);

    keyman.LoadMWEBKeychain();
    keychain = keyman.GetMWEBKeychain();
    BOOST_REQUIRE(keychain != nullptr);
    for (uint32_t index : indexes) {
        auto meta = keyman.GetMetadata(keychain->GetStealthAddress(index));
        BOOST_REQUIRE(meta != nullptr);
        BOOST_REQUIRE(!!meta->mweb_index);
        BOOST_CHECK_EQUAL(*meta->mweb_index, index);
    }

    // An interrupted repair (index 0 present, a later one missing) and a wrong
    // stored index are both corrected on the next load.
    {
        LOCK(keyman.cs_KeyStore);
        const auto id = [&](uint32_t index) { return keychain->GetStealthAddress(index).B().GetID(); };
        keyman.mapKeyMetadata.erase(id(7));
        keyman.mapKeyMetadata[id(2)].mweb_index = 5;
        keyman.mapKeyMetadata[id(2)].nVersion = CKeyMetadata::VERSION_WITH_MWEB_INDEX;
    }
    BOOST_CHECK(keyman.GetMetadata(keychain->GetStealthAddress(7)) == nullptr);

    keyman.LoadMWEBKeychain();
    keychain = keyman.GetMWEBKeychain();
    BOOST_REQUIRE(keychain != nullptr);
    for (uint32_t index : indexes) {
        auto meta = keyman.GetMetadata(keychain->GetStealthAddress(index));
        BOOST_REQUIRE(meta != nullptr);
        BOOST_REQUIRE(!!meta->mweb_index);
        BOOST_CHECK_EQUAL(*meta->mweb_index, index);
    }
}

// The output spend key is derived from the wallet's own keys and is never part
// of what the wallet writes for a coin.
BOOST_AUTO_TEST_CASE(MWEBSpendKeyNotStored)
{
    NodeContext node;
    std::unique_ptr<interfaces::Chain> chain = interfaces::MakeChain(node);
    CWallet wallet(chain.get(), "", CreateMockWalletDatabase());
    wallet.SetMinVersion(WalletFeature::FEATURE_MWEB);
    LegacyScriptPubKeyMan& keyman = *wallet.GetOrCreateLegacyScriptPubKeyMan();
    CKey seed_key = DecodeSecret("6JtH8dBkBqpxHLyDeXxZqRHmNNGZZzB1Ye6XmCqGQZGYL5s67oz");
    keyman.SetHDSeed(keyman.DeriveNewSeed(seed_key));
    keyman.TopUp();
    mw::Keychain::Ptr keychain = keyman.GetMWEBKeychain();
    BOOST_REQUIRE(keychain != nullptr);

    auto contains = [](const std::vector<uint8_t>& hay, const std::vector<uint8_t>& needle) {
        return std::search(hay.begin(), hay.end(), needle.begin(), needle.end()) != hay.end();
    };

    const Output output = Output::Create(nullptr, SecretKey::Random(), keychain->GetStealthAddress(3), 5'000'000);
    mw::Coin coin;
    BOOST_REQUIRE(keychain->RewindOutput(output, coin));
    BOOST_CHECK(!coin.HasSpendKey());
    BOOST_CHECK(coin.HasSharedSecret());

    // 1. The derived key is the key of the output.
    boost::optional<SecretKey> derived = keychain->CalculateOutputKey(coin);
    BOOST_REQUIRE(!!derived);
    BOOST_CHECK(PublicKey::From(*derived) == output.GetReceiverPubKey());

    // 2. A coin that carries its key in memory does not write it.
    mw::Coin with_key = coin;
    with_key.spend_key = derived;
    const std::vector<uint8_t> bytes = with_key.Serialized();
    BOOST_CHECK(!contains(bytes, derived->vec()));
    BOOST_CHECK(bytes == coin.Serialized());
    mw::Coin read_back;
    CDataStream(bytes, SER_DISK, PROTOCOL_VERSION) >> read_back;
    BOOST_CHECK(!read_back.HasSpendKey());
    BOOST_CHECK(!read_back.stored_spend_key);
    BOOST_CHECK(read_back.HasSharedSecret());

    // 3. The same holds inside a wallet transaction record.
    MWEB::WalletTxInfo info(with_key);
    BOOST_CHECK(!contains(ParseHex(info.ToHex()), derived->vec()));

    // 4. A record written by an earlier build is read with its key and keeps
    //    writing it until the wallet has cleaned it.
    mw::Coin old_record = with_key;
    old_record.stored_spend_key = true;
    const std::vector<uint8_t> old_bytes = old_record.Serialized();
    BOOST_CHECK(contains(old_bytes, derived->vec()));
    mw::Coin old_read;
    CDataStream(old_bytes, SER_DISK, PROTOCOL_VERSION) >> old_read;
    BOOST_CHECK(old_read.HasSpendKey() && old_read.stored_spend_key);
    BOOST_CHECK(old_read.Serialized() == old_bytes);

    // 5. The key comes from the key store by address, so it does not depend on
    //    the address index: a wrong index still gives the right key.
    mw::Coin wrong_index = coin;
    wrong_index.address_index = 7;
    boost::optional<SecretKey> by_address = keychain->CalculateOutputKey(wrong_index);
    BOOST_REQUIRE(!!by_address);
    BOOST_CHECK(*by_address == *derived);

    // 6. Without an address the index is used.
    mw::Coin no_address = coin;
    no_address.address = boost::none;
    boost::optional<SecretKey> by_index = keychain->CalculateOutputKey(no_address);
    BOOST_REQUIRE(!!by_index);
    BOOST_CHECK(*by_index == *derived);

    // 7. A locked keychain derives nothing from the index.
    keychain->Lock();
    BOOST_CHECK(!keychain->CalculateOutputKey(no_address));
}

// A spend key found in a wallet file is removed only when the wallet derives
// the same key. A stored key that differs is kept and stays usable.
BOOST_AUTO_TEST_CASE(MWEBStoredSpendKeyCleaning)
{
    NodeContext node;
    std::unique_ptr<interfaces::Chain> chain = interfaces::MakeChain(node);
    CWallet wallet(chain.get(), "", CreateMockWalletDatabase());
    wallet.SetMinVersion(WalletFeature::FEATURE_MWEB);
    LegacyScriptPubKeyMan& keyman = *wallet.GetOrCreateLegacyScriptPubKeyMan();
    CKey seed_key = DecodeSecret("6JtH8dBkBqpxHLyDeXxZqRHmNNGZZzB1Ye6XmCqGQZGYL5s67oz");
    keyman.SetHDSeed(keyman.DeriveNewSeed(seed_key));
    keyman.TopUp();
    mw::Keychain::Ptr keychain = keyman.GetMWEBKeychain();
    BOOST_REQUIRE(keychain != nullptr);
    const std::shared_ptr<MWEB::Wallet>& mweb = wallet.GetMWWallet();

    auto make = [&](uint32_t index, CAmount amount) {
        const Output output = Output::Create(nullptr, SecretKey::Random(), keychain->GetStealthAddress(index), amount);
        mw::Coin coin;
        BOOST_REQUIRE(keychain->RewindOutput(output, coin));
        return coin;
    };

    mw::Coin good = make(2, 1'000'000);
    const SecretKey good_key = *keychain->CalculateOutputKey(good);
    good.spend_key = good_key;
    good.stored_spend_key = true;

    mw::Coin bad = make(3, 2'000'000);
    const SecretKey bad_key = SecretKey::Random();
    bad.spend_key = bad_key;
    bad.stored_spend_key = true;

    mw::Coin plain = make(4, 3'000'000);

    mweb->LoadToWallet(good);
    mweb->LoadToWallet(bad);
    mweb->LoadToWallet(plain);

    {
        LOCK(wallet.cs_wallet);
        BOOST_CHECK_EQUAL(mweb->CleanStoredSpendKeys(), 1U);
        // A second pass changes nothing.
        BOOST_CHECK_EQUAL(mweb->CleanStoredSpendKeys(), 1U);
    }

    mw::Coin c;
    BOOST_REQUIRE(mweb->GetCoin(good.output_id, c));
    BOOST_CHECK(!c.HasSpendKey() && !c.stored_spend_key);
    BOOST_REQUIRE(mweb->GetCoin(bad.output_id, c));
    BOOST_CHECK(c.HasSpendKey() && c.stored_spend_key && *c.spend_key == bad_key);
    BOOST_REQUIRE(mweb->GetCoin(plain.output_id, c));
    BOOST_CHECK(!c.HasSpendKey());

    // Spending gets the derived key, or the stored one where it was kept. The
    // copy handed out is never one that would be written with its key.
    mw::Coin spendable;
    BOOST_REQUIRE(mweb->GetCoin(good.output_id, c));
    BOOST_REQUIRE(mweb->GetSpendableCoin(c, spendable));
    BOOST_CHECK(*spendable.spend_key == good_key && !spendable.stored_spend_key);
    BOOST_REQUIRE(mweb->GetCoin(bad.output_id, c));
    BOOST_REQUIRE(mweb->GetSpendableCoin(c, spendable));
    BOOST_CHECK(*spendable.spend_key == bad_key && !spendable.stored_spend_key);
    BOOST_CHECK(mweb->CanSpend(c));

    // A coin that is not ours cannot be spent.
    mw::Coin foreign = plain;
    foreign.address_index = mw::UNKNOWN_INDEX;
    BOOST_CHECK(!mweb->CanSpend(foreign));
    BOOST_CHECK(!mweb->GetSpendableCoin(foreign, spendable));
}

// After a seed change the wallet still recognises and can spend outputs paid to
// MWEB addresses of the old seed. Also for a wallet whose seed was replaced the
// way Litecoin and earlier builds did it, without keeping the old scan key.
BOOST_AUTO_TEST_CASE(MWEBOldSeedScanKeys)
{
    NodeContext node;
    std::unique_ptr<interfaces::Chain> chain = interfaces::MakeChain(node);
    CWallet wallet(chain.get(), "", CreateMockWalletDatabase());
    wallet.SetMinVersion(WalletFeature::FEATURE_MWEB);
    LegacyScriptPubKeyMan& keyman = *wallet.GetOrCreateLegacyScriptPubKeyMan();
    CKey key1;
    key1.MakeNewKey(true);
    keyman.SetHDSeed(keyman.DeriveNewSeed(key1));
    keyman.TopUp();
    const mw::Keychain::Ptr keychain1 = keyman.GetMWEBKeychain();
    BOOST_REQUIRE(keychain1 != nullptr);
    // A wallet whose seed was never replaced scans with one key, as before.
    BOOST_CHECK(keychain1->GetOldScanSecrets().empty());
    const SecretKey scan1 = keychain1->GetScanSecret();
    const StealthAddress addr1 = keychain1->GetStealthAddress(2);
    const Output out1 = Output::Create(nullptr, SecretKey::Random(), addr1, 1'000'000);
    mw::Coin coin1;
    BOOST_REQUIRE(keychain1->RewindOutput(out1, coin1));
    const SecretKey spend1 = *keychain1->CalculateOutputKey(coin1);

    // The old way: the chain is replaced and nothing of the old seed is kept
    // but its keys.
    CKey key2;
    key2.MakeNewKey(true);
    CHDChain chain2;
    chain2.nVersion = CHDChain::VERSION_HD_MWEB;
    chain2.seed_id = keyman.DeriveNewSeed(key2).GetID();
    keyman.AddHDChain(chain2);
    keyman.LoadMWEBKeychain();
    const mw::Keychain::Ptr keychain2 = keyman.GetMWEBKeychain();
    BOOST_REQUIRE(keychain2 != nullptr && keychain2 != keychain1);
    BOOST_CHECK(!(keychain2->GetScanSecret() == scan1));
    BOOST_REQUIRE_EQUAL(keychain2->GetOldScanSecrets().size(), 1U);
    BOOST_CHECK(keychain2->GetOldScanSecrets()[0] == scan1);
    mw::Coin coin;
    BOOST_REQUIRE(keychain2->RewindOutput(out1, coin));
    BOOST_CHECK(coin.HasAddress() && *coin.address == addr1);
    BOOST_CHECK(keyman.IsMine(DestinationAddr(addr1)) == ISMINE_SPENDABLE);
    const boost::optional<SecretKey> spend = keychain2->CalculateOutputKey(coin);
    BOOST_REQUIRE(!!spend);
    BOOST_CHECK(*spend == spend1);
    // An address of nobody is still not ours.
    BOOST_CHECK(keyman.IsMine(DestinationAddr(StealthAddress(addr1.GetSpendPubKey(), addr1.GetSpendPubKey()))) == ISMINE_NO);

    // The command: the scan key of the seed it replaces is kept too, each once.
    // Index 1 (the peg-in address) is made with the keychain; the key pool was not renewed here.
    const StealthAddress addr2 = keychain2->GetStealthAddress(1);
    CKey key3;
    key3.MakeNewKey(true);
    keyman.SetHDSeed(keyman.DeriveNewSeed(key3));
    const mw::Keychain::Ptr keychain3 = keyman.GetMWEBKeychain();
    BOOST_REQUIRE_EQUAL(keychain3->GetOldScanSecrets().size(), 2U);
    BOOST_CHECK(keyman.IsMine(DestinationAddr(addr1)) == ISMINE_SPENDABLE);
    BOOST_CHECK(keyman.IsMine(DestinationAddr(addr2)) == ISMINE_SPENDABLE);
    BOOST_REQUIRE(keychain3->RewindOutput(out1, coin));
    BOOST_REQUIRE(keychain3->RewindOutput(Output::Create(nullptr, SecretKey::Random(), addr2, 2'000'000), coin));
    BOOST_CHECK(*coin.address == addr2);
    keyman.LoadMWEBKeychain();
    BOOST_CHECK_EQUAL(keyman.GetMWEBKeychain()->GetOldScanSecrets().size(), 2U);
}

BOOST_AUTO_TEST_SUITE_END()
