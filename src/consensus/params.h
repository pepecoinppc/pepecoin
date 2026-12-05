// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2019 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_CONSENSUS_PARAMS_H
#define BITCOIN_CONSENSUS_PARAMS_H

#include <consensus/consensus.h>
#include <uint256.h>
#include <limits>

namespace Consensus {

enum DeploymentPos
{
    DEPLOYMENT_TESTDUMMY,
    DEPLOYMENT_TAPROOT, // Deployment of Schnorr/Taproot (BIPs 340-342)
    // NOTE: Also add new deployments to VersionBitsDeploymentInfo in versionbits.cpp
    MAX_VERSION_BITS_DEPLOYMENTS
};

/**
 * Struct for each individual consensus rule change using BIP9.
 */
struct BIP9Deployment {
    /** Bit position to select the particular bit in nVersion. */
    int bit;
    /** Start MedianTime for version bits miner confirmation. Can be a date in the past */
    int64_t nStartTime;
    /** Timeout/expiry MedianTime for the deployment attempt. */
    int64_t nTimeout;
    /** If lock in occurs, delay activation until at least this block
     *  height.  Note that activation will only occur on a retarget
     *  boundary.
     */
    int min_activation_height{0};

    /** Constant for nTimeout very far in the future. */
    static constexpr int64_t NO_TIMEOUT = std::numeric_limits<int64_t>::max();

    /** Special value for nStartTime indicating that the deployment is always active.
     *  This is useful for testing, as it means tests don't need to deal with the activation
     *  process (which takes at least 3 BIP9 intervals). Only tests that specifically test the
     *  behaviour during activation cannot use this. */
    static constexpr int64_t ALWAYS_ACTIVE = -1;

    /** Special value for nStartTime indicating that the deployment is never active.
     *  This is useful for integrating the code changes for a new feature
     *  prior to deploying it on some or all networks. */
    static constexpr int64_t NEVER_ACTIVE = -2;
};

/**
 * Parameters that influence chain consensus.
 */
struct Params {
    uint256 hashGenesisBlock;
    int nSubsidyHalvingInterval;
    /* Block hash that is excepted from BIP16 enforcement */
    uint256 BIP16Exception;
    /** Block height and hash at which BIP34 becomes active */
    int BIP34Height;
    uint256 BIP34Hash;
    /** Block height at which BIP65 becomes active */
    int BIP65Height;
    /** Block height at which BIP66 becomes active */
    int BIP66Height;
    /** Block height at which CSV (BIP68, BIP112 and BIP113) becomes active */
    int CSVHeight;
    /** Block height at which Segwit (BIP141, BIP143 and BIP147) becomes active.
     * Note that segwit v0 script rules are enforced on all blocks except the
     * BIP 16 exception blocks. */
    int SegwitHeight;
    /** Don't warn about unknown BIP 9 activations below this height.
     * This prevents us from warning about the CSV and segwit activations. */
    int MinBIP9WarningHeight;
    /** Post-quantum upgrade. All three are heights of the candidate block, the same for every era.
     *  Disabled on every network until activation heights are chosen.
     *  PQHeight:       P2MR (witness v2) and the SLH-DSA leaf are validated. Needs segwit active.
     *  PQPhaseAHeight: new outputs must be P2MR (or unspendable).
     *  PQECOffHeight:  every secp256k1 signature check fails; only post-quantum leaves can be spent. */
    int PQHeight{std::numeric_limits<int>::max()};
    int PQPhaseAHeight{std::numeric_limits<int>::max()};
    int PQECOffHeight{std::numeric_limits<int>::max()};
    bool IsPQActive(int height) const { return height >= PQHeight; }
    bool IsPQPhaseA(int height) const { return height >= PQPhaseAHeight; }
    bool IsPQECOff(int height) const { return height >= PQECOffHeight; }
    /** Blocks the classical switch-off must leave after Phase A, on top of the coinbase maturity.
     *  From Phase A every coinbase output is P2MR, so the last classical coinbase is in block
     *  PQPhaseAHeight - 1. With this gap it matures and its owner still has a day to migrate it:
     *  no mined coin can be frozen while immature. */
    static constexpr int PQ_MIN_BLOCKS_AFTER_MATURITY{1440};
    /** Whether the three heights are ordered, leave that gap, and come after segwit (P2MR is a witness
     *  program: before segwit anyone could spend it). A disabled upgrade is sane. */
    bool IsPQScheduleSane(int coinbase_maturity) const
    {
        const int never = std::numeric_limits<int>::max();
        // Disabled means all three: a later stage cannot be scheduled without the first.
        if (PQHeight == never) return PQPhaseAHeight == never && PQECOffHeight == never;
        if (PQHeight < SegwitHeight) return false;
        // A P2MR script leaf runs under the block's script flags: its timelocks must be enforced from activation.
        if (PQHeight < BIP65Height || PQHeight < CSVHeight) return false;
        if (PQPhaseAHeight < 1) return false; // the genesis block pays a classical script
        if (PQHeight > PQPhaseAHeight || PQPhaseAHeight > PQECOffHeight) return false;
        return int64_t{PQECOffHeight} - PQPhaseAHeight >= int64_t{coinbase_maturity} + PQ_MIN_BLOCKS_AFTER_MATURITY;
    }
    /** Blocks before PQHeight in which no P2MR output may be created. Below PQHeight a witness v2
     *  output can be spent by anyone. Wallets start paying to P2MR when the next block is PQHeight;
     *  without this rule a miner who reorganises the chain back below PQHeight could confirm such a
     *  payment early and take its output in the same block. The attacker would now have to replace
     *  more than this many blocks. */
    static constexpr int PQ_PRE_ACTIVATION_GUARD{1440};
    bool IsPQPreActivationGuard(int height) const
    {
        return PQHeight != std::numeric_limits<int>::max() && height < PQHeight &&
               int64_t{height} >= int64_t{PQHeight} - PQ_PRE_ACTIVATION_GUARD;
    }
    /** True when height is the first block of any PQ stage. */
    bool IsPQBoundary(int height) const { return height == PQHeight || height == PQPhaseAHeight || height == PQECOffHeight; }
    /**
     * Minimum blocks including miner confirmation of the total of 2016 blocks in a retargeting period,
     * (nPowTargetTimespan / nPowTargetSpacing) which is also used for BIP9 deployments.
     * Examples: 1916 for 95%, 1512 for testchains.
     */
    uint32_t nRuleChangeActivationThreshold;
    uint32_t nMinerConfirmationWindow;
    BIP9Deployment vDeployments[MAX_VERSION_BITS_DEPLOYMENTS];
    /** Proof of work parameters */
    uint256 powLimit;
    bool fPowAllowMinDifficultyBlocks;
    bool fPowNoRetargeting;
    int64_t nPowTargetSpacing;
    int64_t nPowTargetTimespan;
    int64_t DifficultyAdjustmentInterval() const { return nPowTargetTimespan / nPowTargetSpacing; }
    /** The best chain should have at least this much work */
    uint256 nMinimumChainWork;
    /** By default assume that the signatures in ancestors of this block are valid */
    uint256 defaultAssumeValid;
    /** Minimum interval an assumed valid block must be buried, to be valid. */
    int64_t nAssumeValidMinTime;

    /**
     * If true, witness commitments contain a payload equal to a Bitcoin Script solution
     * to the signet challenge. See BIP325.
     */
    bool signet_blocks{false};
    std::vector<uint8_t> signet_challenge;

    // Pepecoin's rules; false on Dogecoin's networks, which keep their original behaviour.
    bool fPepecoin{false};
    /** Pepecoin requires the parent coinbase index to be zero; disabled for Dogecoin. */
    bool fAuxpowRequireZeroParentIndex{false};
    /** Validate the complete AuxPoW header using Pepecoin's rules. */
    bool fValidateAuxpow{false};
    bool fDigishieldDifficultyCalculation{false};
    int nHeightEffective{0};
    int nCoinbaseMaturity{COINBASE_MATURITY};
    /** Declared coinbase maturity (regtest); other networks use the creation-height rule. */
    bool fUseDeclaredCoinbaseMaturity{false};
    bool fAllowLegacyBlocks{true};

    bool fSimplifiedRewards;
    bool fShortEarlyCoinbase;
    /** Creation height at which early coinbase maturity ends (not spend height). */
    int nCoinbaseMaturitySwitch{COINBASE_MATURITY_SWITCH};

    /** Auxpow parameters */
    int32_t nAuxpowChainId;
    bool fStrictChainId;
    int nAuxPowHeight; // 0 for "always on"
};
} // namespace Consensus

#endif // BITCOIN_CONSENSUS_PARAMS_H
