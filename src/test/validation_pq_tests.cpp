// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.
//
// The three height-activated post-quantum stages on a regtest chain. Pepecoin's
// regtest coinbase maturity is 240 blocks, so the stages start after a 240-block chain:
//   PQHeight       = 242  P2MR + SLH-DSA leaf validated
//   PQPhaseAHeight = 244  new outputs must be P2MR
//   PQECOffHeight  = 246  secp256k1 signatures are invalid

#include <amount.h>
#include <chainparams.h>
#include <consensus/consensus.h>
#include <consensus/validation.h>
#include <crypto/slhdsa.h>
#include <key.h>
#include <key_io.h>
#include <miner.h>
#include <net.h>
#include <node/context.h>
#include <pow.h>
#include <primitives/transaction.h>
#include <rpc/client.h>
#include <rpc/request.h>
#include <rpc/server.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <script/standard.h>
#include <test/util/net.h>
#include <test/util/setup_common.h>
#include <txmempool.h>
#include <univalue.h>
#include <util/ref.h>
#include <validation.h>

#include <boost/algorithm/string.hpp>
#include <boost/test/unit_test.hpp>

// Defined (and instantiated for CMutableTransaction) in script/interpreter.cpp, but not declared in
// script/interpreter.h in this tree.
template <typename T>
bool SignatureHashSchnorr(uint256& hash_out, const ScriptExecutionData& execdata, const T& tx_to, uint32_t in_pos, uint8_t hash_type, SigVersion sigversion, const PrecomputedTransactionData& cache);

namespace {

constexpr int PQ_HEIGHT = COINBASE_MATURITY + 2;
// Fee of every test transaction. The minimum relay fee is 0.001 per kB plus
// a dust fee, and a post-quantum spend is about 2 kvB.
constexpr CAmount FEE = COIN / 10;

// Like TestChain240Setup, with the post-quantum stages two, four and six blocks after the coinbase maturity.
struct PQChainSetup : public TestingSetup {
    PQChainSetup()
        : TestingSetup(CBaseChainParams::REGTEST, {"-pqheight=242", "-pqphaseadelay=2", "-pqecoffdelay=4"})
    {
        constexpr std::array<unsigned char, 32> key_bytes = {
            {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}};
        coinbaseKey.Set(key_bytes.begin(), key_bytes.end(), true);
        const CScript script = CScript() << ToByteVector(coinbaseKey.GetPubKey()) << OP_CHECKSIG;
        for (int i = 0; i < COINBASE_MATURITY; ++i) {
            const CBlock block = CreateAndProcessBlock({}, script);
            m_coinbase_txns.push_back(block.vtx[0]);
        }
    }

    CKey coinbaseKey;
    std::vector<CTransactionRef> m_coinbase_txns;

    CBlock CreateAndProcessBlock(const std::vector<CMutableTransaction>& txns, const CScript& coinbase_script)
    {
        const CChainParams& chainparams = Params();
        CTxMemPool empty_pool;
        CBlock block = BlockAssembler(empty_pool, chainparams).CreateNewBlock(coinbase_script)->block;
        BOOST_REQUIRE_EQUAL(block.vtx.size(), 1U);
        for (const CMutableTransaction& tx : txns) block.vtx.push_back(MakeTransactionRef(tx));
        RegenerateCommitments(block);
        while (!CheckProofOfWork(block.GetPoWHash(), block.nBits, chainparams.GetConsensus())) ++block.nNonce;
        m_node.chainman->ProcessNewBlock(chainparams, std::make_shared<const CBlock>(block), true, nullptr);
        return block;
    }

    slhdsa::SecretKey sk;
    slhdsa::PublicKey pk;
    std::vector<unsigned char> leaf;
    uint256 hleaf, hsib;
    CScript p2mr;
    CScript p2pk;

    void InitKeys()
    {
        std::vector<unsigned char> seed(48, 0x5a);
        BOOST_REQUIRE(slhdsa::KeyGen(MakeSpan(seed).subspan(0, 16), MakeSpan(seed).subspan(16, 16), MakeSpan(seed).subspan(32, 16), sk, pk));
        leaf = {PQ_ALG_SLHDSA_SHA2_128S};
        leaf.insert(leaf.end(), pk.begin(), pk.end());
        hleaf = ComputeTapleafHash(P2MR_LEAF_PQ, leaf);
        // Second leaf: an unspendable tapscript (OP_RETURN) so the tree has depth 1.
        hsib = ComputeTapleafHash(TAPROOT_LEAF_TAPSCRIPT, std::vector<unsigned char>{OP_RETURN});
        const uint256 root = ComputeTapbranchHash(hleaf, hsib);
        p2mr = CScript() << OP_2 << std::vector<unsigned char>(root.begin(), root.end());
        p2pk = CScript() << ToByteVector(coinbaseKey.GetPubKey()) << OP_CHECKSIG;
    }

    int Height() { return WITH_LOCK(::cs_main, return ::ChainActive().Height()); }

    /** Spend a P2PK output (the test coinbases) with an ECDSA signature. */
    CMutableTransaction SpendP2PK(const COutPoint& out, CAmount value, const CScript& dest)
    {
        CMutableTransaction tx;
        tx.nVersion = 2;
        tx.vin.emplace_back(out);
        tx.vout.emplace_back(value - FEE, dest);
        const uint256 hash = SignatureHash(p2pk, tx, 0, SIGHASH_ALL, value, SigVersion::BASE);
        std::vector<unsigned char> sig;
        BOOST_REQUIRE(coinbaseKey.Sign(hash, sig));
        sig.push_back(SIGHASH_ALL);
        tx.vin[0].scriptSig << sig;
        return tx;
    }

    /** Spend a P2MR output through the SLH-DSA leaf. */
    CMutableTransaction SpendP2MR(const COutPoint& out, CAmount value, const CScript& dest, bool corrupt = false)
    {
        CMutableTransaction tx;
        tx.nVersion = 2;
        tx.vin.emplace_back(out);
        tx.vout.emplace_back(value - FEE, dest);
        tx.vin[0].scriptWitness.stack = {std::vector<unsigned char>{0x00}};
        PrecomputedTransactionData txdata;
        txdata.Init(tx, {CTxOut{value, p2mr}});
        ScriptExecutionData execdata;
        execdata.m_annex_init = true;
        execdata.m_annex_present = false;
        execdata.m_tapleaf_hash_init = true;
        execdata.m_tapleaf_hash = hleaf;
        execdata.m_codeseparator_pos_init = true;
        execdata.m_codeseparator_pos = 0xFFFFFFFF;
        uint256 sighash;
        BOOST_REQUIRE(SignatureHashSchnorr(sighash, execdata, tx, 0, SIGHASH_DEFAULT, SigVersion::P2MR_PQ, txdata));
        std::vector<unsigned char> sig;
        BOOST_REQUIRE(slhdsa::Sign(sk, sighash, sig));
        if (corrupt) sig[100] ^= 1;
        std::vector<unsigned char> control{static_cast<unsigned char>(P2MR_LEAF_PQ | 1)};
        control.insert(control.end(), hsib.begin(), hsib.end());
        tx.vin[0].scriptWitness.stack = {sig, leaf, control};
        return tx;
    }

    /** Try to connect a block with the given transactions; returns true if the tip advanced. */
    bool Mine(const std::vector<CMutableTransaction>& txns, const CScript& coinbase_script)
    {
        const int before = Height();
        CreateAndProcessBlock(txns, coinbase_script);
        return Height() == before + 1;
    }

    std::string MempoolReject(const CMutableTransaction& tx)
    {
        LOCK(::cs_main);
        TxValidationState state;
        const bool ok = AcceptToMemoryPool(*m_node.mempool, state, MakeTransactionRef(tx), nullptr /* plTxnReplaced */, false /* bypass_limits */);
        return ok ? "" : state.GetRejectReason();
    }

    UniValue CallRPC(const std::string& args)
    {
        std::vector<std::string> v;
        boost::split(v, args, boost::is_any_of(" "));
        util::Ref context{m_node};
        JSONRPCRequest request(context);
        request.strMethod = v[0];
        v.erase(v.begin());
        request.params = RPCConvertValues(request.strMethod, v);
        request.fHelp = false;
        if (RPCIsInWarmup(nullptr)) SetRPCWarmupFinished();
        try {
            return tableRPC.execute(request);
        } catch (const UniValue& e) {
            throw std::runtime_error(find_value(e, "message").get_str());
        }
    }

    void RunStages();
};

void PQChainSetup::RunStages()
{
    InitKeys();
    // The stage heights are chain-wide: they live in the base consensus parameters.
    const Consensus::Params& params = Params().GetConsensus();
    BOOST_CHECK_EQUAL(params.PQHeight, PQ_HEIGHT);
    BOOST_CHECK_EQUAL(params.PQPhaseAHeight, PQ_HEIGHT + 2);
    BOOST_CHECK_EQUAL(params.PQECOffHeight, PQ_HEIGHT + 4);
    BOOST_REQUIRE_EQUAL(Height(), PQ_HEIGHT - 2);

    auto cb = [&](int i) { return COutPoint{m_coinbase_txns[i]->GetHash(), 0}; };
    auto cbv = [&](int i) { return m_coinbase_txns[i]->vout[0].nValue; };

    // --- Before activation (next block 241): paying to witness v2 is not relayed.
    const CMutableTransaction to_p2mr_0 = SpendP2PK(cb(0), cbv(0), p2mr);
    BOOST_CHECK_EQUAL(MempoolReject(to_p2mr_0), "p2mr-not-active");
    BOOST_REQUIRE(Mine({}, p2pk)); // 241

    // --- PQHeight = 242: P2MR outputs are relayed and mined.
    BOOST_CHECK_EQUAL(MempoolReject(to_p2mr_0), "");
    BOOST_REQUIRE(Mine({to_p2mr_0}, p2pk)); // 242
    const COutPoint p2mr_out_0{to_p2mr_0.GetHash(), 0};
    const CAmount p2mr_val_0 = to_p2mr_0.vout[0].nValue;

    // 243: a bad SLH-DSA signature makes the block invalid; a good one is accepted.
    BOOST_CHECK(!Mine({SpendP2MR(p2mr_out_0, p2mr_val_0, p2mr, /*corrupt=*/true)}, p2pk));
    const CMutableTransaction pq_spend = SpendP2MR(p2mr_out_0, p2mr_val_0, p2mr);
    // Also create an output that needs no signature at all (allowed before Phase A).
    const CMutableTransaction to_true = SpendP2PK(cb(2), cbv(2), CScript() << OP_TRUE);
    BOOST_REQUIRE(Mine({pq_spend, to_true}, p2pk)); // 243
    const COutPoint p2mr_out_1{pq_spend.GetHash(), 0};
    const CAmount p2mr_val_1 = pq_spend.vout[0].nValue;

    // --- Phase A = 244: every new output must be P2MR.
    // Mempool applies the next block's rule.
    const CMutableTransaction to_p2pk = SpendP2PK(cb(1), cbv(1), p2pk);
    BOOST_CHECK_EQUAL(MempoolReject(to_p2pk), "pq-output-not-p2mr");
    // A coinbase paying to a legacy script cannot even be templated.
    BOOST_CHECK_THROW(CreateAndProcessBlock({}, p2pk), std::runtime_error);
    BOOST_CHECK_EQUAL(Height(), PQ_HEIGHT + 1);
    // A block containing a transaction with a legacy output is rejected.
    BOOST_CHECK(!Mine({to_p2pk}, p2mr));
    // Legacy coins can still be moved INTO P2MR with an ECDSA signature (this is the migration).
    const CMutableTransaction migrate = SpendP2PK(cb(1), cbv(1), p2mr);
    BOOST_REQUIRE(Mine({migrate}, p2mr)); // 244
    BOOST_REQUIRE(Mine({}, p2mr));        // 245

    // --- EC off = 246: ECDSA spends are invalid, frozen coins stay in the UTXO set.
    const CMutableTransaction late = SpendP2PK(cb(3), cbv(3), p2mr);
    BOOST_CHECK_EQUAL(MempoolReject(late), "mandatory-script-verify-flag-failed (secp256k1 signatures are disabled (post-quantum upgrade); output is frozen)");
    BOOST_CHECK(!Mine({late}, p2mr));
    BOOST_CHECK_EQUAL(Height(), PQ_HEIGHT + 3);
    {
        LOCK(::cs_main);
        BOOST_CHECK(::ChainstateActive().CoinsTip().HaveCoin(cb(3))); // frozen, not burned
    }
    // Outputs that need no signature are frozen as well, so nobody can sweep them.
    {
        CMutableTransaction sweep;
        sweep.nVersion = 2;
        sweep.vin.emplace_back(COutPoint{to_true.GetHash(), 0});
        sweep.vout.emplace_back(to_true.vout[0].nValue - FEE, p2mr);
        BOOST_CHECK(!Mine({sweep}, p2mr));
        BOOST_CHECK_EQUAL(Height(), PQ_HEIGHT + 3);
    }
    // Post-quantum spends keep working.
    const CMutableTransaction pq_spend_2 = SpendP2MR(p2mr_out_1, p2mr_val_1, p2mr);
    BOOST_CHECK_EQUAL(MempoolReject(pq_spend_2), "");
    BOOST_REQUIRE(Mine({pq_spend_2}, p2mr)); // 246
    BOOST_REQUIRE(Mine({SpendP2MR(COutPoint{migrate.GetHash(), 0}, migrate.vout[0].nValue, p2mr)}, p2mr)); // 247
    BOOST_CHECK_EQUAL(Height(), PQ_HEIGHT + 5);
}

/** getblocktemplate refuses to run without a peer, even on regtest: register a dummy one for the test. */
struct DummyPeer {
    ConnmanTestMsg& connman;
    explicit DummyPeer(CConnman& c) : connman{static_cast<ConnmanTestMsg&>(c)}
    {
        CAddress addr(CService(), NODE_NONE);
        connman.AddTestNode(*new CNode{0, NODE_NETWORK, 0, INVALID_SOCKET, addr, 0, 0, CAddress(), "", ConnectionType::OUTBOUND_FULL_RELAY});
    }
    ~DummyPeer() { connman.ClearTestNodes(); }
};

} // namespace

BOOST_AUTO_TEST_SUITE(validation_pq_tests)

BOOST_FIXTURE_TEST_CASE(pq_stages, PQChainSetup)
{
    RunStages();
}

// Before PQPhaseAHeight the PQ transaction and block rules do nothing (in Pepecoin PQHeight only turns on
// P2MR validation; there is no MWEB to pause).
BOOST_FIXTURE_TEST_CASE(pq_rules_inactive_before_phase_a, PQChainSetup)
{
    InitKeys();
    const Consensus::Params& params = Params().GetConsensus();
    CMutableTransaction legacy_out = SpendP2PK(COutPoint{m_coinbase_txns[0]->GetHash(), 0}, m_coinbase_txns[0]->vout[0].nValue, p2pk);
    const CTransaction tx{legacy_out};
    std::string reason;
    for (int h : {0, params.PQHeight - 1, params.PQHeight, params.PQPhaseAHeight - 1}) {
        BOOST_CHECK(CheckPQTransactionRules(tx, h, params, reason));
        BOOST_CHECK(reason.empty());
    }
    BOOST_CHECK(!CheckPQTransactionRules(tx, params.PQPhaseAHeight, params, reason));
    BOOST_CHECK_EQUAL(reason, "pq-output-not-p2mr");
}

// Mining RPCs at the first Phase A height: the template must be buildable, and pools must be able to
// request work that pays to a P2MR address.
BOOST_FIXTURE_TEST_CASE(pq_mining_rpcs_at_phase_a, PQChainSetup)
{
    InitKeys();
    DummyPeer peer{*m_node.connman};
    BOOST_REQUIRE(Mine({}, p2pk)); // 241
    BOOST_REQUIRE(Mine({}, p2pk)); // 242
    BOOST_REQUIRE(Mine({}, p2pk)); // 243, next block is the first of Phase A
    BOOST_REQUIRE_EQUAL(Height(), PQ_HEIGHT + 1);

    const UniValue gbt = CallRPC(R"(getblocktemplate {"rules":["segwit"]})");
    BOOST_CHECK_EQUAL(gbt["height"].get_int(), PQ_HEIGHT + 2);

    CTxDestination dest;
    BOOST_REQUIRE(ExtractDestination(p2mr, dest));
    const std::string address = EncodeDestination(dest);
    BOOST_CHECK_EQUAL(address.substr(0, 6), "rpep1z"); // regtest hrp + witness v2
    UniValue aux;
    try {
        aux = CallRPC("createauxblock " + address);
    } catch (const std::exception& e) {
        BOOST_ERROR("createauxblock with a P2MR payout address threw: " << e.what());
    }
    if (aux.isObject()) {
        BOOST_CHECK_EQUAL(aux["height"].get_int(), PQ_HEIGHT + 2);
    } else {
        BOOST_ERROR("createauxblock " + address + " returned no template");
    }
    // A legacy payout address cannot produce a valid Phase A block.
    BOOST_REQUIRE(ExtractDestination(CScript() << OP_DUP << OP_HASH160 << ToByteVector(coinbaseKey.GetPubKey().GetID()) << OP_EQUALVERIFY << OP_CHECKSIG, dest));
    // (It must fail on the Phase A rule, not on the address.)
    BOOST_CHECK_EXCEPTION(CallRPC("createauxblock " + EncodeDestination(dest)), std::runtime_error, [](const std::runtime_error& e) {
        BOOST_TEST_MESSAGE("createauxblock with a legacy payout address: " << e.what());
        return std::string{e.what()}.find("must be paid to a post-quantum") != std::string::npos;
    });
}

// A reorg that takes the next height back below PQHeight must not leave payments to P2MR in the mempool:
// below PQHeight a witness v2 output is spendable by anyone.
BOOST_FIXTURE_TEST_CASE(pq_reorg_purges_mempool, PQChainSetup)
{
    InitKeys();
    BOOST_REQUIRE(Mine({}, p2pk)); // 241, next block is PQHeight
    const CMutableTransaction to_p2mr = SpendP2PK(COutPoint{m_coinbase_txns[0]->GetHash(), 0}, m_coinbase_txns[0]->vout[0].nValue, p2mr);
    BOOST_CHECK_EQUAL(MempoolReject(to_p2mr), "");
    BOOST_CHECK_EQUAL(m_node.mempool->size(), 1U);

    CBlockIndex* tip = WITH_LOCK(::cs_main, return ::ChainActive().Tip());
    BlockValidationState state;
    BOOST_REQUIRE(::ChainstateActive().InvalidateBlock(state, Params(), tip));
    BOOST_CHECK_EQUAL(Height(), PQ_HEIGHT - 2);
    BOOST_CHECK_EQUAL(m_node.mempool->size(), 0U);
    // It is not accepted again while the next block is below PQHeight.
    BOOST_CHECK_EQUAL(MempoolReject(to_p2mr), "p2mr-not-active");

    // Forward direction: a legacy payment accepted under the old rules is removed when the next block
    // starts Phase A (blocks here are built without the mempool, so it would otherwise stay).
    {
        LOCK(::cs_main);
        ::ChainstateActive().ResetBlockFailureFlags(tip);
    }
    BOOST_REQUIRE(::ChainstateActive().ActivateBestChain(state, Params(), nullptr));
    BOOST_REQUIRE_EQUAL(Height(), PQ_HEIGHT - 1);
    BOOST_REQUIRE(Mine({}, p2pk)); // 242
    const CMutableTransaction legacy = SpendP2PK(COutPoint{m_coinbase_txns[1]->GetHash(), 0}, m_coinbase_txns[1]->vout[0].nValue, p2pk);
    BOOST_CHECK_EQUAL(MempoolReject(legacy), "");
    BOOST_CHECK_EQUAL(m_node.mempool->size(), 1U);
    BOOST_REQUIRE(Mine({}, p2pk)); // 243, next block is the first of Phase A
    BOOST_CHECK_EQUAL(m_node.mempool->size(), 0U);
}

// The switch-off must come late enough after Phase A for the last classical coinbase to mature and
// be migrated: mainnet and testnet refuse to start with a schedule that could freeze immature coins.
BOOST_AUTO_TEST_CASE(pq_schedule_sanity)
{
    Consensus::Params p;
    p.SegwitHeight = std::numeric_limits<int>::max();
    BOOST_CHECK(p.IsPQScheduleSane(COINBASE_MATURITY)); // disabled
    p.PQHeight = 1000;
    p.PQPhaseAHeight = 20000;
    p.PQECOffHeight = 50000;
    BOOST_CHECK(!p.IsPQScheduleSane(COINBASE_MATURITY)); // segwit not active: P2MR would be anyone-can-spend
    p.SegwitHeight = 1001;
    BOOST_CHECK(!p.IsPQScheduleSane(COINBASE_MATURITY));
    p.SegwitHeight = 1000;
    p.BIP65Height = 1000;
    p.CSVHeight = 1000;
    BOOST_CHECK(p.IsPQScheduleSane(COINBASE_MATURITY));
    p.BIP65Height = 1001; // OP_CHECKLOCKTIMEVERIFY would be a NOP in P2MR script leaves at first
    BOOST_CHECK(!p.IsPQScheduleSane(COINBASE_MATURITY));
    p.BIP65Height = 1000;
    p.CSVHeight = 1001; // as would OP_CHECKSEQUENCEVERIFY
    BOOST_CHECK(!p.IsPQScheduleSane(COINBASE_MATURITY));
    p.CSVHeight = 1000;
    p.PQPhaseAHeight = 2000;
    const int min_gap = COINBASE_MATURITY + int{Consensus::Params::PQ_MIN_BLOCKS_AFTER_MATURITY};
    p.PQECOffHeight = 2000 + min_gap;
    BOOST_CHECK(p.IsPQScheduleSane(COINBASE_MATURITY));
    p.PQECOffHeight = 2000 + min_gap - 1;
    BOOST_CHECK(!p.IsPQScheduleSane(COINBASE_MATURITY));
    p.PQECOffHeight = 2000 + COINBASE_MATURITY; // matures in the very block that freezes it
    BOOST_CHECK(!p.IsPQScheduleSane(COINBASE_MATURITY));
    p.PQPhaseAHeight = 900; // before activation
    p.PQECOffHeight = 100000;
    BOOST_CHECK(!p.IsPQScheduleSane(COINBASE_MATURITY));
    p.PQPhaseAHeight = 2000;
    p.PQECOffHeight = std::numeric_limits<int>::max(); // no switch-off scheduled
    BOOST_CHECK(p.IsPQScheduleSane(COINBASE_MATURITY));

    // A later stage cannot be scheduled while the first one is disabled.
    Consensus::Params q;
    q.SegwitHeight = 0;
    q.BIP65Height = 0; // no default value: set every height the check reads
    q.CSVHeight = 0;
    q.PQPhaseAHeight = 2000;
    BOOST_CHECK(!q.IsPQScheduleSane(COINBASE_MATURITY));
    q.PQPhaseAHeight = std::numeric_limits<int>::max();
    q.PQECOffHeight = 50000;
    BOOST_CHECK(!q.IsPQScheduleSane(COINBASE_MATURITY));
    // Phase A cannot start at the genesis block, which pays a classical script.
    q.PQHeight = 0;
    q.PQPhaseAHeight = 0;
    BOOST_CHECK(!q.IsPQScheduleSane(COINBASE_MATURITY));
    q.PQPhaseAHeight = 1;
    BOOST_CHECK(q.IsPQScheduleSane(COINBASE_MATURITY));

    // The guard window: the PQ_PRE_ACTIVATION_GUARD blocks below PQHeight.
    Consensus::Params g;
    BOOST_CHECK(!g.IsPQPreActivationGuard(0)); // disabled
    g.PQHeight = 5000;
    const int guard = Consensus::Params::PQ_PRE_ACTIVATION_GUARD;
    BOOST_CHECK(!g.IsPQPreActivationGuard(5000 - guard - 1));
    BOOST_CHECK(g.IsPQPreActivationGuard(5000 - guard));
    BOOST_CHECK(g.IsPQPreActivationGuard(4999));
    BOOST_CHECK(!g.IsPQPreActivationGuard(5000));
    g.PQHeight = 100; // shorter than the window: from the genesis block
    BOOST_CHECK(g.IsPQPreActivationGuard(0));
    BOOST_CHECK(!g.IsPQPreActivationGuard(100));
}

// Every era of a network has the same activation heights as its main parameters, also when they are
// changed after the eras were set up (regtest's -segwitheight and -pqheight).
BOOST_AUTO_TEST_CASE(pq_heights_in_every_era)
{
    ArgsManager args;
    args.ForceSetArg("-segwitheight", "5");
    args.ForceSetArg("-pqheight", "300");
    args.ForceSetArg("-pqphaseadelay", "10");
    args.ForceSetArg("-pqecoffdelay", "2000");
    const auto check = [](const CChainParams& params) {
        const Consensus::Params& c = params.GetConsensus();
        for (const int height : {0, 1, 9, 10, 19, 20, 299, 300, 1000, 1249, 1250, 41999, 42000, 1000000}) {
            const Consensus::Params& era = params.GetConsensus(height);
            BOOST_CHECK_EQUAL(era.SegwitHeight, c.SegwitHeight);
            BOOST_CHECK_EQUAL(era.PQHeight, c.PQHeight);
            BOOST_CHECK_EQUAL(era.PQPhaseAHeight, c.PQPhaseAHeight);
            BOOST_CHECK_EQUAL(era.PQECOffHeight, c.PQECOffHeight);
        }
    };
    const auto regtest = CreateChainParams(args, CBaseChainParams::REGTEST);
    BOOST_CHECK_EQUAL(regtest->GetConsensus().PQHeight, 300);
    BOOST_CHECK_EQUAL(regtest->GetConsensus(25).PQHeight, 300);
    BOOST_CHECK_EQUAL(regtest->GetConsensus(25).SegwitHeight, 5);
    check(*regtest);
    check(*CreateChainParams(args, CBaseChainParams::MAIN));
    check(*CreateChainParams(args, CBaseChainParams::TESTNET));
}

// The public post-quantum test network: its schedule is fixed in the chain parameters, it cannot be
// confused with another network, and the real networks keep every post-quantum stage disabled.
BOOST_AUTO_TEST_CASE(pepetestpq_params)
{
    const int never = std::numeric_limits<int>::max();
    ArgsManager args;
    const auto p = CreateChainParams(args, CBaseChainParams::PEPETESTPQ);
    const Consensus::Params& c = p->GetConsensus();
    BOOST_CHECK_EQUAL(p->NetworkIDString(), "pepetestpq");
    BOOST_CHECK_EQUAL(c.SegwitHeight, 1);
    BOOST_CHECK_EQUAL(c.CSVHeight, 1);
    BOOST_CHECK_EQUAL(c.PQHeight, 300);
    BOOST_CHECK_EQUAL(c.PQPhaseAHeight, 400);
    BOOST_CHECK_EQUAL(c.PQECOffHeight, 400 + 240 + Consensus::Params::PQ_MIN_BLOCKS_AFTER_MATURITY);
    BOOST_CHECK_EQUAL(c.nCoinbaseMaturity, 240);
    BOOST_CHECK_EQUAL(c.nAuxpowChainId, 0x5051);
    BOOST_CHECK(c.IsPQScheduleSane(c.nCoinbaseMaturity));
    // A schedule one block shorter would be refused.
    Consensus::Params shorter = c;
    shorter.PQECOffHeight -= 1;
    BOOST_CHECK(!shorter.IsPQScheduleSane(c.nCoinbaseMaturity));
    BOOST_CHECK_EQUAL(p->GenesisBlock().GetHash().GetHex(), "c1d5bb32bda438a3b8c51616f117ba7cbc0384a8a73e0f45574638b95326e85b");
    BOOST_CHECK_EQUAL(HexStr(p->MessageStart()), "fac29e51");
    BOOST_CHECK_EQUAL(p->GetDefaultPort(), 44984);
    BOOST_CHECK_EQUAL(p->Bech32HRP(), "tpepq");
    BOOST_CHECK(p->DNSSeeds().empty());
    BOOST_CHECK(p->FixedSeeds().empty());

    const auto base = CreateBaseChainParams(CBaseChainParams::PEPETESTPQ);
    BOOST_CHECK_EQUAL(base->DataDir(), "pepetestpq");
    BOOST_CHECK_EQUAL(base->RPCPort(), 44985);
    BOOST_CHECK_EQUAL(base->OnionServiceTargetPort(), 44986);

    // The regtest-only overrides do not move the public schedule.
    ArgsManager over;
    over.ForceSetArg("-pqheight", "600");
    over.ForceSetArg("-segwitheight", "500");
    const auto q = CreateChainParams(over, CBaseChainParams::PEPETESTPQ);
    BOOST_CHECK_EQUAL(q->GetConsensus().PQHeight, 300);
    BOOST_CHECK_EQUAL(q->GetConsensus().SegwitHeight, 1);
    // They are not even read: a value regtest refuses does not stop this network, and -vbparams does
    // not change its deployments.
    ArgsManager bad;
    bad.ForceSetArg("-pqheight", "-5");
    bad.ForceSetArg("-segwitheight", "-7");
    bad.ForceSetArg("-pqphaseadelay", "999999999");
    BOOST_CHECK_THROW(CreateChainParams(bad, CBaseChainParams::REGTEST), std::runtime_error);
    BOOST_CHECK_EQUAL(CreateChainParams(bad, CBaseChainParams::PEPETESTPQ)->GetConsensus().PQHeight, 300);
    ArgsManager vb;
    vb.ForceSetArg("-vbparams", "testdummy:1:2:777");
    const auto v = CreateChainParams(vb, CBaseChainParams::PEPETESTPQ);
    BOOST_CHECK_EQUAL(v->GetConsensus().vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height,
                      CreateChainParams(args, CBaseChainParams::PEPETESTPQ)->GetConsensus().vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height);
    BOOST_CHECK_EQUAL(CreateChainParams(vb, CBaseChainParams::REGTEST)->GetConsensus().vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height, 777);

    // Mainnet and testnet: SegWit and every post-quantum stage stay disabled, and their magic differs.
    for (const std::string& chain : {CBaseChainParams::MAIN, CBaseChainParams::TESTNET}) {
        const auto r = CreateChainParams(args, chain);
        const Consensus::Params& rc = r->GetConsensus();
        BOOST_CHECK_EQUAL(rc.SegwitHeight, never);
        BOOST_CHECK_EQUAL(rc.PQHeight, never);
        BOOST_CHECK_EQUAL(rc.PQPhaseAHeight, never);
        BOOST_CHECK_EQUAL(rc.PQECOffHeight, never);
        BOOST_CHECK(HexStr(r->MessageStart()) != "fac29e51");
        BOOST_CHECK(r->GetDefaultPort() != 44984);
    }
}

BOOST_AUTO_TEST_SUITE_END()
