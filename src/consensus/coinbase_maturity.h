// Copyright (c) 2026 The Pepecoin laboratory contributors
// Distributed under the MIT software license, see COPYING.
#ifndef BITCOIN_CONSENSUS_COINBASE_MATURITY_H
#define BITCOIN_CONSENSUS_COINBASE_MATURITY_H
#include <consensus/params.h>
namespace Consensus {
// Existing policy consumers intentionally retain their old fixed maturity.
// General creation-era policy repair is outside the pepereg experiment.
enum class MaturityUse { CONSENSUS, LEGACY_POLICY };
inline int CoinbaseMaturity(const Params& params, int coinHeight, MaturityUse use = MaturityUse::CONSENSUS)
{
    if (params.fUseDeclaredCoinbaseMaturity) return params.nCoinbaseMaturity;
    if (use == MaturityUse::LEGACY_POLICY) return COINBASE_MATURITY;
    return params.fShortEarlyCoinbase && coinHeight < params.nCoinbaseMaturitySwitch
        ? COINBASE_MATURITY_OLD : COINBASE_MATURITY;
}
}
#endif
