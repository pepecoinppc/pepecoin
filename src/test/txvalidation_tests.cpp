// Copyright (c) 2017-2020 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <consensus/validation.h>
#include <consensus/tx_verify.h>
#include <consensus/params.h>
#include <consensus/coinbase_maturity.h>
#include <coins.h>
#include <chainparams.h>
#include <hash.h>
#include <streams.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <test/util/setup_common.h>
#include <validation.h>

#include <boost/test/unit_test.hpp>
#include <univalue.h>
#include <fstream>
#include <cstdlib>


BOOST_AUTO_TEST_SUITE(txvalidation_tests)

/**
 * Ensure that the mempool won't accept coinbase transactions.
 */
BOOST_FIXTURE_TEST_CASE(tx_mempool_reject_coinbase, TestChain240Setup)
{
    CScript scriptPubKey = CScript() << ToByteVector(coinbaseKey.GetPubKey()) << OP_CHECKSIG;
    CMutableTransaction coinbaseTx;

    coinbaseTx.nVersion = 1;
    coinbaseTx.vin.resize(1);
    coinbaseTx.vout.resize(1);
    coinbaseTx.vin[0].scriptSig = CScript() << OP_11 << OP_EQUAL;
    coinbaseTx.vout[0].nValue = 1 * CENT;
    coinbaseTx.vout[0].scriptPubKey = scriptPubKey;

    BOOST_CHECK(CTransaction(coinbaseTx).IsCoinBase());

    TxValidationState state;

    LOCK(cs_main);

    unsigned int initialPoolSize = m_node.mempool->size();

    BOOST_CHECK_EQUAL(
            false,
            AcceptToMemoryPool(*m_node.mempool, state, MakeTransactionRef(coinbaseTx),
                nullptr /* plTxnReplaced */,
                true /* bypass_limits */));

    // Check that the transaction hasn't been added to mempool.
    BOOST_CHECK_EQUAL(m_node.mempool->size(), initialPoolSize);

    // Check that the validation state reflects the unsuccessful attempt.
    BOOST_CHECK(state.IsInvalid());
    BOOST_CHECK_EQUAL(state.GetRejectReason(), "coinbase");
    BOOST_CHECK(state.GetResult() == TxValidationResult::TX_CONSENSUS);
}


/** Laboratory seam: Pepecoin's historical 1000 switch, without network activation. */
BOOST_FIXTURE_TEST_CASE(pepecoin_creation_height_maturity, BasicTestingSetup)
{
    Consensus::Params pepe{};
    pepe.fShortEarlyCoinbase = true;
    pepe.nCoinbaseMaturitySwitch = 1000;
    Consensus::Params doge = pepe;
    doge.nCoinbaseMaturitySwitch = COINBASE_MATURITY_SWITCH;
    Consensus::Params uniform = pepe;
    uniform.fShortEarlyCoinbase = false;

    struct Boundary { int creation; int depth; bool pepe; bool doge; bool uniform; };
    // Expectations are explicit: a global 240 or retained 145000 is not equivalent.
    const Boundary cases[] = {
        {999,29,false,false,false}, {999,30,true,true,false},
        {999,239,true,true,false}, {999,240,true,true,true},
        {1000,29,false,false,false}, {1000,30,false,true,false},
        {1000,239,false,true,false}, {1000,240,true,true,true},
        {1001,30,false,true,false}, {1001,239,false,true,false},
        {1001,240,true,true,true},
        {144999,30,false,true,false}, {144999,239,false,true,false},
        {144999,240,true,true,true},
        {145000,30,false,false,false}, {145000,239,false,false,false},
        {145000,240,true,true,true},
        {145001,30,false,false,false}, {145001,239,false,false,false},
        {145001,240,true,true,true}
    };
    const COutPoint outpoint(uint256S("01"), 0);
    CMutableTransaction spend;
    spend.vin.emplace_back(outpoint);
    spend.vout.emplace_back(9 * COIN, CScript() << OP_TRUE);
    const CTransaction tx(spend);
    BOOST_REQUIRE(!tx.IsCoinBase());

    const auto validate = [&](int creation, int depth, bool coinbase,
                              const Consensus::Params& params, bool expected) {
        CCoinsView empty;
        CCoinsViewCache view(&empty);
        view.AddCoin(outpoint, Coin(CTxOut(10 * COIN, CScript() << OP_TRUE), creation, coinbase), false);
        BOOST_REQUIRE(view.HaveInputs(tx));
        CAmount fee = -1;
        TxValidationState state;
        const bool accepted = Consensus::CheckTxInputs(tx, state, view, creation + depth, fee, params);
        BOOST_CHECK_MESSAGE(accepted == expected, "maturity acceptance: creation=" << creation
                            << " depth=" << depth << " switch=" << params.nCoinbaseMaturitySwitch
                            << " short=" << params.fShortEarlyCoinbase);
        if (accepted) {
            BOOST_CHECK(state.IsValid());
            BOOST_CHECK_EQUAL(fee, COIN);
        } else {
            BOOST_CHECK(state.GetResult() == TxValidationResult::TX_PREMATURE_SPEND);
            BOOST_CHECK_EQUAL(state.GetRejectReason(), "bad-txns-premature-spend-of-coinbase");
        }
    };
    for (const auto& c : cases) {
        validate(c.creation, c.depth, true, pepe, c.pepe);
        validate(c.creation, c.depth, true, doge, c.doge);
        validate(c.creation, c.depth, true, uniform, c.uniform);
    }
    validate(1000, 1, false, pepe, true); // maturity applies only to coinbase
    validate(999, 30, true, pepe, true); // spend height 1029 must not select new maturity

    CCoinsView empty;
    CCoinsViewCache missing(&empty);
    TxValidationState missing_state;
    CAmount fee = -1;
    BOOST_CHECK(!Consensus::CheckTxInputs(tx, missing_state, missing, 1240, fee, pepe));
    BOOST_CHECK(missing_state.GetResult() == TxValidationResult::TX_MISSING_INPUTS);
    BOOST_CHECK_EQUAL(missing_state.GetRejectReason(), "bad-txns-inputs-missingorspent");
}


BOOST_FIXTURE_TEST_CASE(pepecoin_main_identity_and_eras, BasicTestingSetup)
{
    const auto p = CreateChainParams(gArgs, CBaseChainParams::MAIN);
    BOOST_CHECK_EQUAL(p->NetworkIDString(), "main");
    BOOST_CHECK_EQUAL(CreateBaseChainParams("main")->RPCPort(), 33873);
    BOOST_CHECK_EQUAL(p->GetDefaultPort(), 33874);
    BOOST_CHECK_EQUAL(HexStr(p->MessageStart()), "c0a0f0e0");
    BOOST_CHECK_EQUAL(p->DNSSeeds().size(), 2U);
    BOOST_CHECK(!p->FixedSeeds().empty());
    CDataStream bytes(SER_NETWORK, PROTOCOL_VERSION);
    bytes << p->GenesisBlock();
    BOOST_REQUIRE(bytes.size() > 80);
    BOOST_CHECK_EQUAL(Hash(std::vector<unsigned char>(bytes.begin(), bytes.begin()+80)).GetHex(),
                     "37981c0c48b8d48965376c8a42ece9a0838daadb93ff975cb091f57f8c2a5faa");
    for (int height : {0,999,1000,41999,42000}) {
        const auto& c = p->GetConsensus(height);
        BOOST_CHECK(c.fPepecoin);
        BOOST_CHECK_EQUAL(c.nHeightEffective, height < 1000 ? 0 : height < 42000 ? 1000 : 42000);
        BOOST_CHECK_EQUAL(c.nCoinbaseMaturity, height < 1000 ? 30 : 240);
        BOOST_CHECK_EQUAL(c.fAllowLegacyBlocks, height < 42000);
        BOOST_CHECK_EQUAL(c.nAuxpowChainId, 63);
        BOOST_CHECK_EQUAL(c.nAuxPowHeight, 42000);
        BOOST_CHECK_EQUAL(c.BIP34Height,1000);
        BOOST_CHECK_EQUAL(c.BIP65Height,1000);
        BOOST_CHECK_EQUAL(c.BIP66Height,1000);
        BOOST_CHECK(c.fDigishieldDifficultyCalculation);
        BOOST_CHECK_EQUAL(c.nPowTargetTimespan,60);
        BOOST_CHECK_EQUAL(c.nPowTargetSpacing,60);
        BOOST_CHECK(c.fSimplifiedRewards);
        BOOST_CHECK_EQUAL(c.defaultAssumeValid, uint256S("0x479d8f991b543cfd785f0a479ffbb2de18987a5d0ba7af33707ba69bc1a5f8b8"));
        BOOST_CHECK_EQUAL(c.SegwitHeight, std::numeric_limits<int>::max());
        BOOST_CHECK_EQUAL(c.CSVHeight, std::numeric_limits<int>::max());
    }
    BOOST_CHECK_EQUAL(p->Checkpoints().mapCheckpoints.size(),3U);
    const auto t = CreateChainParams(gArgs, CBaseChainParams::TESTNET);
    BOOST_CHECK_EQUAL(t->GenesisBlock().GetHash().GetHex(), "f9f4ea4ae7f6ea4c55040ede2019ba0a53e262f46ec9bce3dcda2cb11f96fc52");
    BOOST_CHECK_EQUAL(t->GetDefaultPort(), 44874);
    BOOST_CHECK_EQUAL(HexStr(t->MessageStart()), "fec1dbcc");
    for (int height : {0,999,1000,1249,1250,41999,42000}) {
        const auto& c = t->GetConsensus(height);
        BOOST_CHECK(c.fPepecoin);
        BOOST_CHECK(!c.fStrictChainId);
        BOOST_CHECK_EQUAL(c.fPowAllowMinDifficultyBlocks, height < 1000 || height >= 1250);
        BOOST_CHECK_EQUAL(c.fAllowLegacyBlocks, height < 42000);
        BOOST_CHECK_EQUAL(c.nCoinbaseMaturity, height < 1000 ? 30 : 240);
    }
    const auto r = CreateChainParams(gArgs, CBaseChainParams::REGTEST);
    BOOST_CHECK(r->GetConsensus().fPepecoin);
    BOOST_CHECK_EQUAL(r->GenesisBlock().GetHash().GetHex(),
                     "770975b0f98319520694563de107ff94fd501c0d1c16f3a405868faf36b51c28");
}

BOOST_FIXTURE_TEST_CASE(coinbase_maturity_helper_scope, BasicTestingSetup)
{
    unsigned checked = 0;
    for (const auto& name : {CBaseChainParams::MAIN, CBaseChainParams::TESTNET, CBaseChainParams::SIGNET}) {
        auto network = CreateChainParams(*m_node.args, name);
        auto params = network->GetConsensus();
        BOOST_CHECK(!params.fUseDeclaredCoinbaseMaturity);
        for (bool early : {false, true}) for (int boundary : {-1, 0, 1, 999, 1000, 145000, 2147483647}) {
            params.fShortEarlyCoinbase = early; params.nCoinbaseMaturitySwitch = boundary;
            for (int height : {0, 1, 998, 999, 1000, 1001, 144999, 145000, 145001, 2147483646, 2147483647}) {
                const int old = early && height < boundary ? COINBASE_MATURITY_OLD : COINBASE_MATURITY;
                BOOST_CHECK_EQUAL(Consensus::CoinbaseMaturity(params, height), old);
                BOOST_CHECK_EQUAL(Consensus::CoinbaseMaturity(params, height, Consensus::MaturityUse::LEGACY_POLICY), 240);
                params.fUseDeclaredCoinbaseMaturity = true; params.nCoinbaseMaturity = 60;
                BOOST_CHECK_EQUAL(Consensus::CoinbaseMaturity(params, height), 60);
                BOOST_CHECK_EQUAL(Consensus::CoinbaseMaturity(params, height, Consensus::MaturityUse::LEGACY_POLICY), 60);
                params.fUseDeclaredCoinbaseMaturity = false;
                ++checked;
            }
        }
    }
    BOOST_CHECK_EQUAL(checked, 462U);
}

BOOST_AUTO_TEST_CASE(review29_runtime_params)
{
    const char* output = std::getenv("PEPEREG_PARAMETERS_OUT");
    if (!output) return;
    const auto owned = CreateChainParams(gArgs, CBaseChainParams::REGTEST);
    const auto& network = *owned;
    UniValue root(UniValue::VOBJ), eras(UniValue::VARR);
    root.pushKV("genesis", network.GenesisBlock().GetHash().GetHex());
    root.pushKV("merkle", network.GenesisBlock().hashMerkleRoot.GetHex());
    root.pushKV("port", network.GetDefaultPort());
    root.pushKV("require_standard", network.RequireStandard());
    root.pushKV("magic", HexStr(network.MessageStart()));
    root.pushKV("PUBKEY_ADDRESS", HexStr(network.Base58Prefix(CChainParams::PUBKEY_ADDRESS)));
    root.pushKV("SCRIPT_ADDRESS", HexStr(network.Base58Prefix(CChainParams::SCRIPT_ADDRESS)));
    root.pushKV("SECRET_KEY", HexStr(network.Base58Prefix(CChainParams::SECRET_KEY)));
    root.pushKV("EXT_PUBLIC_KEY", HexStr(network.Base58Prefix(CChainParams::EXT_PUBLIC_KEY)));
    root.pushKV("EXT_SECRET_KEY", HexStr(network.Base58Prefix(CChainParams::EXT_SECRET_KEY)));
    for (int height : {0,9,10,19,20,1501}) {
        const auto& p=network.GetConsensus(height);
        UniValue row(UniValue::VOBJ); row.pushKV("height", height);
        row.pushKV("hashGenesisBlock", p.hashGenesisBlock.GetHex());
        row.pushKV("nSubsidyHalvingInterval", int64_t(p.nSubsidyHalvingInterval));
        row.pushKV("nMajorityEnforceBlockUpgrade", UniValue());
        row.pushKV("nMajorityRejectBlockOutdated", UniValue());
        row.pushKV("nMajorityWindow", UniValue());
        row.pushKV("BIP34Height", int64_t(p.BIP34Height));
        row.pushKV("BIP34Hash", p.BIP34Hash.GetHex());
        row.pushKV("BIP65Height", int64_t(p.BIP65Height));
        row.pushKV("BIP66Height", int64_t(p.BIP66Height));
        row.pushKV("nRuleChangeActivationThreshold", int64_t(p.nRuleChangeActivationThreshold));
        row.pushKV("nMinerConfirmationWindow", int64_t(p.nMinerConfirmationWindow));
        row.pushKV("vDeployments.TESTDUMMY.bit", int64_t(p.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].bit));
        row.pushKV("vDeployments.TESTDUMMY.nStartTime", int64_t(p.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nStartTime));
        row.pushKV("vDeployments.TESTDUMMY.nTimeout", int64_t(p.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nTimeout));
        row.pushKV("vDeployments.CSV.bit", UniValue());
        row.pushKV("vDeployments.CSV.nStartTime", UniValue());
        row.pushKV("vDeployments.CSV.nTimeout", UniValue());
        row.pushKV("vDeployments.SEGWIT.bit", UniValue());
        row.pushKV("vDeployments.SEGWIT.nStartTime", UniValue());
        row.pushKV("vDeployments.SEGWIT.nTimeout", UniValue());
        row.pushKV("nCoinbaseMaturity", int64_t(p.nCoinbaseMaturity));
        row.pushKV("powLimit", p.powLimit.GetHex());
        row.pushKV("fPowAllowMinDifficultyBlocks", p.fPowAllowMinDifficultyBlocks);
        row.pushKV("fPowNoRetargeting", p.fPowNoRetargeting);
        row.pushKV("nPowTargetSpacing", int64_t(p.nPowTargetSpacing));
        row.pushKV("nPowTargetTimespan", int64_t(p.nPowTargetTimespan));
        row.pushKV("fDigishieldDifficultyCalculation", p.fDigishieldDifficultyCalculation);
        row.pushKV("fPowAllowDigishieldMinDifficultyBlocks", UniValue());
        row.pushKV("fSimplifiedRewards", p.fSimplifiedRewards);
        row.pushKV("nMinimumChainWork", p.nMinimumChainWork.GetHex());
        row.pushKV("defaultAssumeValid", p.defaultAssumeValid.GetHex());
        row.pushKV("nAuxpowChainId", int64_t(p.nAuxpowChainId));
        row.pushKV("fStrictChainId", p.fStrictChainId);
        row.pushKV("fAllowLegacyBlocks", p.fAllowLegacyBlocks);
        row.pushKV("nHeightEffective", int64_t(p.nHeightEffective));
        row.pushKV("pLeft", UniValue());
        row.pushKV("pRight", UniValue());
        row.pushKV("fUseDeclaredCoinbaseMaturity", int64_t(p.fUseDeclaredCoinbaseMaturity));
        row.pushKV("fValidateAuxpow", int64_t(p.fValidateAuxpow));
        row.pushKV("fPepecoin", int64_t(p.fPepecoin));
        row.pushKV("CSVHeight", int64_t(p.CSVHeight));
        row.pushKV("SegwitHeight", int64_t(p.SegwitHeight));
        row.pushKV("nAuxPowHeight", int64_t(p.nAuxPowHeight));
        eras.push_back(row);
    }
    root.pushKV("eras",eras);
    std::ofstream stream(output); BOOST_REQUIRE(stream.good()); stream << root.write(2) << "\n";
}

BOOST_AUTO_TEST_CASE(pepecoin_flags_fail_closed)
{
    Consensus::Params p{};
    p.fPepecoin = true; p.fValidateAuxpow = false;
    BOOST_CHECK_THROW(CheckPepecoinConsensusFlags(p), std::runtime_error);
    p.fValidateAuxpow = true;
    BOOST_CHECK_NO_THROW(CheckPepecoinConsensusFlags(p));
    p.fPepecoin = false; p.fValidateAuxpow = false;
    BOOST_CHECK_NO_THROW(CheckPepecoinConsensusFlags(p));
}

BOOST_AUTO_TEST_SUITE_END()
