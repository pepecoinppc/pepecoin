// Real cache -> cache -> DB batch, reopened before and after the undo of the first MWEB block.
#include <mw/node/CoinsView.h>
#include <test_framework/TestMWEB.h>
#include <test_framework/Miner.h>

BOOST_FIXTURE_TEST_SUITE(activation_undo, BasicTestingSetup)
BOOST_AUTO_TEST_CASE(first_block_undo_durable)
{
    const auto dir = GetDataDir() / "activation-undo";
    fs::create_directories(dir);
    test::Miner miner(dir);
    const auto tx = test::Tx::CreatePegIn(1000000);
    const auto block = miner.MineBlock(1600, {tx}).GetBlock();
    const auto id = tx.GetOutputs().front().GetOutputID();
    mw::BlockUndo::CPtr undo;
    {
        CDBWrapper db(dir / "db", 1 << 15);
        auto wrapper = std::make_shared<MWEB::DBWrapper>(&db);
        auto base = mw::CoinsViewDB::Open(dir, nullptr, wrapper);
        auto cache = std::make_shared<mw::CoinsViewCache>(base);
        // A virgin empty view must stay empty and need no durable batch.
        cache->Flush();
        BOOST_CHECK(base->GetBestHeader() == nullptr);
        BOOST_CHECK_EQUAL(base->GetOutputPMMR()->GetNumLeaves(), 0U);
        undo = cache->ApplyBlock(block, false);
        auto batch = wrapper->CreateBatch();
        cache->Flush(batch); batch->Commit();
        BOOST_REQUIRE(base->GetUTXO(id) != nullptr);
    }
    // Simulate process reopen with the canonical header supplied by block index.
    {
        CDBWrapper db(dir / "db", 1 << 15);
        auto wrapper = std::make_shared<MWEB::DBWrapper>(&db);
        auto base = mw::CoinsViewDB::Open(dir, block->GetHeader(), wrapper);
        auto parent = std::make_shared<mw::CoinsViewCache>(base);
        auto child = std::make_shared<mw::CoinsViewCache>(parent);
        BOOST_REQUIRE(base->GetUTXO(id) != nullptr);
        child->UndoBlock(undo); child->Flush();
        BOOST_CHECK(parent->GetBestHeader() == nullptr);
        BOOST_CHECK(parent->GetUTXO(id) == nullptr);
        BOOST_CHECK_EQUAL(parent->GetOutputPMMR()->GetNumLeaves(), 0U);
        BOOST_CHECK_EQUAL(parent->GetLeafSet()->GetNextLeafIdx().Get(), 0U);
        auto batch = wrapper->CreateBatch();
        parent->Flush(batch); batch->Commit();
        BOOST_CHECK(base->GetBestHeader() == nullptr);
        BOOST_CHECK(base->GetUTXO(id) == nullptr);
        BOOST_CHECK_EQUAL(base->GetOutputPMMR()->GetNumLeaves(), 0U);
        BOOST_CHECK_EQUAL(base->GetLeafSet()->GetNextLeafIdx().Get(), 0U);
        parent->Flush(); // After durable empty state, another empty flush is a no-op.
    }
    {
        CDBWrapper db(dir / "db", 1 << 15);
        auto wrapper = std::make_shared<MWEB::DBWrapper>(&db);
        auto base = mw::CoinsViewDB::Open(dir, nullptr, wrapper);
        BOOST_CHECK(base->GetBestHeader() == nullptr);
        BOOST_CHECK(base->GetUTXO(id) == nullptr);
        BOOST_CHECK_EQUAL(base->GetOutputPMMR()->GetNumLeaves(), 0U);
        BOOST_CHECK_EQUAL(base->GetLeafSet()->GetNextLeafIdx().Get(), 0U);
        auto cache = std::make_shared<mw::CoinsViewCache>(base);
        miner.Rewind(0);
        const auto tx2 = test::Tx::CreatePegIn(2000000);
        const auto next = miner.MineBlock(1600, {tx2}).GetBlock();
        cache->ApplyBlock(next, false);
        auto batch = wrapper->CreateBatch(); cache->Flush(batch); batch->Commit();
        BOOST_CHECK(base->GetUTXO(id) == nullptr);
        BOOST_CHECK(base->GetUTXO(tx2.GetOutputs().front().GetOutputID()) != nullptr);
        BOOST_CHECK_EQUAL(base->GetOutputPMMR()->GetNumLeaves(), 1U);
    }
}
BOOST_AUTO_TEST_SUITE_END()
