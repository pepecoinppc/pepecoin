// Copyright (c) 2015-2019 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chain.h>
#include <chainparams.h>
#include <pow.h>
#include <test/util/setup_common.h>

#include <boost/test/unit_test.hpp>
#include <fstream>

#include <auxpow.h>
#include <dogecoin.h>
#include <cstdlib>
#include <streams.h>
#include <version.h>
#include <util/strencodings.h>
BOOST_FIXTURE_TEST_SUITE(pow_tests, BasicTestingSetup)

/* Test calculation of next difficulty target with no constraints applying */
BOOST_AUTO_TEST_CASE(get_next_work)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    int64_t nLastRetargetTime = 1388149872; // Block #30240
    CBlockIndex pindexLast;
    pindexLast.nHeight = 30479;
    pindexLast.nTime = 1388163922; // Block #30479
    pindexLast.nBits = 0x1c00974f;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, chainParams->GetConsensus()), 0x1c0093a1U);
}

/* Test the constraint on the upper bound for next work */
BOOST_AUTO_TEST_CASE(get_next_work_pow_limit)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    int64_t nLastRetargetTime = 1231006505; // Block #0
    CBlockIndex pindexLast;
    pindexLast.nHeight = 2015;
    pindexLast.nTime = 1233061996;  // Block #2015
    pindexLast.nBits = 0x1d00ffff;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, chainParams->GetConsensus()), 0x1d03fffcU);
}

/* Test the constraint on the lower bound for actual time taken */
BOOST_AUTO_TEST_CASE(get_next_work_lower_limit_actual)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    int64_t nLastRetargetTime = 1279008237; // Block #66528
    CBlockIndex pindexLast;
    pindexLast.nHeight = 66767;
    pindexLast.nTime = 1279008237 + (239 * 60 / 4 - 1); // Bitcoin Block #66528 + less than a quarter of the target timespan
    pindexLast.nBits = 0x1c05a3f4;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, chainParams->GetConsensus()), 0x1c0168fdU);
}

/* Test the constraint on the upper bound for actual time taken */
BOOST_AUTO_TEST_CASE(get_next_work_upper_limit_actual)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    int64_t nLastRetargetTime = 1263163443; // NOTE: Not an actual block time
    CBlockIndex pindexLast;
    pindexLast.nHeight = 46367;
    pindexLast.nTime = 1269211443;  // Block #46367
    pindexLast.nBits = 0x1c387f6f;
    BOOST_CHECK_EQUAL(CalculateNextWorkRequired(&pindexLast, nLastRetargetTime, chainParams->GetConsensus()), 0x1d00e1fdU);
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_negative_target)
{
    const auto consensus = CreateChainParams(*m_node.args, CBaseChainParams::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    nBits = UintToArith256(consensus.powLimit).GetCompact(true);
    hash.SetHex("0x1");
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_overflow_target)
{
    const auto consensus = CreateChainParams(*m_node.args, CBaseChainParams::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits = ~0x00800000;
    hash.SetHex("0x1");
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_too_easy_target)
{
    const auto consensus = CreateChainParams(*m_node.args, CBaseChainParams::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 nBits_arith = UintToArith256(consensus.powLimit);
    nBits_arith *= 2;
    nBits = nBits_arith.GetCompact();
    hash.SetHex("0x1");
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_biger_hash_than_target)
{
    const auto consensus = CreateChainParams(*m_node.args, CBaseChainParams::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith = UintToArith256(consensus.powLimit);
    nBits = hash_arith.GetCompact();
    hash_arith *= 2; // hash > nBits
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_zero_target)
{
    const auto consensus = CreateChainParams(*m_node.args, CBaseChainParams::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith{0};
    nBits = hash_arith.GetCompact();
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(GetBlockProofEquivalentTime_test)
{
    const auto chainParams = CreateChainParams(*m_node.args, CBaseChainParams::MAIN);
    std::vector<CBlockIndex> blocks(10000);
    for (int i = 0; i < 10000; i++) {
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].nHeight = i;
        blocks[i].nTime = 1269211443 + i * chainParams->GetConsensus().nPowTargetSpacing;
        blocks[i].nBits = 0x207fffff; /* target 0x7fffff000... */
        blocks[i].nChainWork = i ? blocks[i - 1].nChainWork + GetBlockProof(blocks[i - 1]) : arith_uint256(0);
    }

    for (int j = 0; j < 1000; j++) {
        CBlockIndex *p1 = &blocks[InsecureRandRange(10000)];
        CBlockIndex *p2 = &blocks[InsecureRandRange(10000)];
        CBlockIndex *p3 = &blocks[InsecureRandRange(10000)];

        int64_t tdiff = GetBlockProofEquivalentTime(*p1, *p2, *p3, chainParams->GetConsensus());
        BOOST_CHECK_EQUAL(tdiff, p1->GetBlockTime() - p2->GetBlockTime());
    }
}

void sanity_check_chainparams(const ArgsManager& args, std::string chainName)
{
    const auto chainParams = CreateChainParams(args, chainName);
    const auto consensus = chainParams->GetConsensus();

    // hash genesis is correct
    BOOST_CHECK_EQUAL(consensus.hashGenesisBlock, chainParams->GenesisBlock().GetHash());

    // target timespan is an even multiple of spacing
    BOOST_CHECK_EQUAL(consensus.nPowTargetTimespan % consensus.nPowTargetSpacing, 0);

    // genesis nBits is positive, doesn't overflow and is lower than powLimit
    arith_uint256 pow_compact;
    bool neg, over;
    pow_compact.SetCompact(chainParams->GenesisBlock().nBits, &neg, &over);
    BOOST_CHECK(!neg && pow_compact != 0);
    BOOST_CHECK(!over);
    BOOST_CHECK(UintToArith256(consensus.powLimit) >= pow_compact);

    // check max target * 4*nPowTargetTimespan doesn't overflow -- see pow.cpp:CalculateNextWorkRequired()
    if (!consensus.fPowNoRetargeting) {
        arith_uint256 targ_max("0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF");
        targ_max /= consensus.nPowTargetTimespan*4;
        BOOST_CHECK(UintToArith256(consensus.powLimit) < targ_max);
    }
}

BOOST_AUTO_TEST_CASE(ChainParams_MAIN_sanity)
{
    sanity_check_chainparams(*m_node.args, CBaseChainParams::MAIN);
}

BOOST_AUTO_TEST_CASE(ChainParams_REGTEST_sanity)
{
    sanity_check_chainparams(*m_node.args, CBaseChainParams::REGTEST);
}

BOOST_AUTO_TEST_CASE(ChainParams_TESTNET_sanity)
{
    sanity_check_chainparams(*m_node.args, CBaseChainParams::TESTNET);
}

BOOST_AUTO_TEST_CASE(ChainParams_SIGNET_sanity)
{
    sanity_check_chainparams(*m_node.args, CBaseChainParams::SIGNET);
}


BOOST_AUTO_TEST_CASE(pepelab_difficulty_differential)
{
    const auto lab = CreateChainParams(*m_node.args, CBaseChainParams::PEPELAB);
    std::ifstream fixtures("/inputs/fixtures.tsv");
    std::ofstream result("/work/source/candidate.tsv");
    std::ifstream oracle("/inputs/oracle.tsv");
    BOOST_REQUIRE(oracle.good());
    BOOST_REQUIRE(fixtures.good());
    BOOST_REQUIRE(result.good());
    std::vector<CBlockIndex> chain(145002);
    for (size_t i=0; i<chain.size(); ++i) {
        chain[i].nHeight=i;
        chain[i].nTime=1705975200+i*60;
        chain[i].pprev=i ? &chain[i-1] : nullptr;
        chain[i].BuildSkip();
    }
    int h, delta; uint32_t bits; size_t count=0;
    while (fixtures >> h >> delta >> bits) {
        BOOST_REQUIRE(h>=0 && h<static_cast<int>(chain.size()));
        const auto& params=lab->GetConsensus(h);
        CBlockIndex* last=h ? &chain[h-1] : nullptr;
        uint32_t saved_time=h ? last->nTime : 0;
        if (last) {
            last->nBits=bits;
            if (h>1) last->nTime=chain[h-2].nTime+delta;
        }
        CBlockHeader block;
        block.nTime=last ? last->nTime+60 : 1705975200;
        const uint32_t next=GetNextWorkRequired(last,&block,params);
        int oracle_h, oracle_delta; uint32_t oracle_bits, expected;
        BOOST_REQUIRE(static_cast<bool>(oracle >> oracle_h >> oracle_delta >> oracle_bits >> expected));
        BOOST_REQUIRE(h==oracle_h && delta==oracle_delta && bits==oracle_bits);
        BOOST_CHECK_MESSAGE(next==expected, "difficulty differential: height=" << h << " delta=" << delta << " bits=" << bits);
        result << h << ' ' << delta << ' ' << bits << ' ' << next << '\n';
        if (last) last->nTime=saved_time;
        ++count;
    }
    BOOST_CHECK_EQUAL(count,24192U);
}

#define REVIEW3_SETUP const auto network=CreateChainParams(*m_node.args,CBaseChainParams::PEPELAB); const auto& params=network->GetConsensus(42034);
#define REVIEW3_HEADER_CHECKS
#define REVIEW3_LABEL "D21"
#include "data/pepelab_auxpow/review3.inc"
#undef REVIEW3_SETUP
#undef REVIEW3_LABEL
#undef REVIEW3_HEADER_CHECKS

BOOST_AUTO_TEST_CASE(pepelab_auxpow_property_scope)
{
    const auto reg = CreateChainParams(*m_node.args, CBaseChainParams::PEPEREG);
    for (int height : {0,9,10,19,20,1501}) {
        BOOST_CHECK(reg->GetConsensus(height).fValidateAuxpow);
        BOOST_CHECK(reg->GetConsensus(height).fUseDeclaredCoinbaseMaturity);
        BOOST_CHECK_EQUAL(reg->GetConsensus(height).nCoinbaseMaturity,60);
    }

    for (const auto& name : {CBaseChainParams::MAIN, CBaseChainParams::TESTNET, CBaseChainParams::REGTEST}) {
        const auto p=CreateChainParams(*m_node.args,name);
        BOOST_CHECK(!p->GetConsensus().fAuxpowRequireZeroParentIndex);
        BOOST_CHECK(!p->GetConsensus().fValidateAuxpow);
    }
    const auto p=CreateChainParams(*m_node.args,CBaseChainParams::PEPELAB);
    for (int height : {0,999,1000,41999,42000,42034,43000}) {
        BOOST_CHECK(p->GetConsensus(height).fAuxpowRequireZeroParentIndex);
        BOOST_CHECK(p->GetConsensus(height).fValidateAuxpow);
    }
    const char* directory=std::getenv("PEPELAB_AUXPOW_INPUTS"); BOOST_REQUIRE(directory);
    std::ifstream input(std::string(directory)+"/index-one.hex"); std::string hex; input >> hex;
    CDataStream stream(ParseHex(hex),SER_NETWORK,PROTOCOL_VERSION); CBlock b; stream >> b;
    auto params=p->GetConsensus(42034);
    BOOST_CHECK(!b.auxpow->check(b.GetHash(),b.GetChainId(),params));
    params.fAuxpowRequireZeroParentIndex=false;
    BOOST_CHECK(b.auxpow->check(b.GetHash(),b.GetChainId(),params));
}

BOOST_AUTO_TEST_SUITE_END()
