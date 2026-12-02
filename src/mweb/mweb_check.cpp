// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Deviation from Litecoin: MWEB::Node::CheckTransaction, unchanged, moved from mweb_node.cpp (server
// library) to the common library. The wallet checks the transactions it builds with it, and
// pepecoin-wallet links the wallet library without the server library.

#include <mweb/mweb_node.h>

#include <consensus/validation.h>
#include <primitives/transaction.h>

#include <unordered_map>

using namespace MWEB;

bool Node::CheckTransaction(const CTransaction& tx, TxValidationState& state)
{
    std::unordered_map<mw::Hash, CAmount> tx_pegins;
    for (const CTxOut& out : tx.vout) {
        mw::Hash kernel_id;
        if (out.scriptPubKey.IsMWEBPegin(&kernel_id)) {
            if (tx_pegins.find(kernel_id) != tx_pegins.end()) {
                return state.Invalid(TxValidationResult::TX_RECENT_CONSENSUS_CHANGE, "duplicate-tx-pegins");
            }

            tx_pegins.insert({std::move(kernel_id), out.nValue});
        }
    }
    
    auto pegin_coins = tx.mweb_tx.GetPegIns();
    if (pegin_coins.size() != tx_pegins.size()) {
        return state.Invalid(TxValidationResult::TX_WITNESS_MUTATED, "pegin-count-mismatch");
    }

    for (const auto& pegin : pegin_coins) {
        auto iter = tx_pegins.find(pegin.GetKernelID());
        if (iter == tx_pegins.end() || pegin.GetAmount() != iter->second) {
            return state.Invalid(TxValidationResult::TX_WITNESS_MUTATED, "pegin-mismatch");
        }
    }

    // If the transaction has MWEB data, call the libmw transaction validation logic.
    if (tx.HasMWEBTx()) {
        try {
            tx.mweb_tx.m_transaction->Validate();
        } catch (const std::exception& e) {
            return state.Invalid(TxValidationResult::TX_WITNESS_MUTATED, "bad-mweb-txn");
        }
    }

    return true;
}
