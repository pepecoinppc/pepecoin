// MWEB block, transaction, coin and undo formats and their persistence.
#include <boost/test/unit_test.hpp>
#include <chainparams.h>
#include <consensus/merkle.h>
#include <consensus/validation.h>
#include <consensus/tx_check.h>
#include <test/util/setup_common.h>
#include <txdb.h>
#include <undo.h>
#include <validation.h>
#include <util/system.h>
#include <fstream>
int ApplyTxInUndo(Coin&&, CCoinsViewCache&, const COutPoint&);
namespace {
constexpr int FORMAT = PROTOCOL_VERSION | SERIALIZE_MWEB_FORMAT;
CMutableTransaction BaseTx() {
    CMutableTransaction tx; tx.vin.emplace_back(COutPoint(),CScript()<<OP_1<<OP_1);
    tx.vout.emplace_back(123,CScript()<<OP_TRUE); return tx;
}
mw::Header::CPtr Header() {
    return std::make_shared<mw::Header>(42,mw::Hash{},mw::Hash{},mw::Hash{},BlindingFactor{},BlindingFactor{},0,0);
}
template<class T> std::vector<unsigned char> Bytes(const T& value,int version=PROTOCOL_VERSION) {
    CDataStream s(SER_DISK,version);s<<value;return {s.begin(),s.end()};
}
}
BOOST_FIXTURE_TEST_SUITE(mweb_format_tests, BasicTestingSetup)
BOOST_AUTO_TEST_CASE(inactive_parser_and_mutation) {
    auto tx=BaseTx();const CTransaction base(tx);tx.m_hogEx=true;const CTransaction mutated(tx);
    BOOST_CHECK(base.GetHash()==mutated.GetHash());BOOST_CHECK(base.GetWitnessHash()==mutated.GetWitnessHash());
    BOOST_CHECK(Bytes(base)==Bytes(mutated));BOOST_CHECK(Bytes(base,FORMAT)!=Bytes(mutated,FORMAT));
    auto raw=Bytes(mutated,FORMAT);CDataStream ordinary(raw,SER_NETWORK,PROTOCOL_VERSION);CMutableTransaction rejected;
    BOOST_CHECK_EXCEPTION(ordinary>>rejected,std::ios_base::failure,[](const std::ios_base::failure& e){return std::string(e.what()).find("Unknown transaction optional data")!=std::string::npos;});
    CDataStream allowed(raw,SER_DISK,FORMAT);CMutableTransaction round;allowed>>round;BOOST_CHECK(round.IsHogEx());BOOST_CHECK(allowed.empty());
    CBlock good;good.vtx.push_back(MakeTransactionRef(base));good.hashMerkleRoot=BlockMerkleRoot(good);
    CBlock bad=good;bad.vtx[0]=MakeTransactionRef(mutated);bad.fChecked=true;
    BOOST_CHECK(good.GetHash()==bad.GetHash());BOOST_CHECK(BlockMerkleRoot(good)==BlockMerkleRoot(bad));
    BOOST_CHECK_EQUAL(GetBlockWeight(good),GetBlockWeight(bad));
    BlockValidationState a;BOOST_CHECK(!CheckBlock(bad,a,Params().GetConsensus(),false,false));
    BOOST_CHECK(a.GetResult()==BlockValidationResult::BLOCK_MUTATED);
    BlockValidationState b;BOOST_CHECK(CheckBlock(good,b,Params().GetConsensus(),false,false));
    TxValidationState t;BOOST_CHECK(!CheckTransaction(mutated,t));BOOST_CHECK(t.GetResult()==TxValidationResult::TX_WITNESS_MUTATED);
    auto br=Bytes(bad,FORMAT);CDataStream bs(br,SER_DISK,FORMAT);CBlock reread;bs>>reread;
    BOOST_CHECK(bs.empty());BOOST_CHECK(reread.vtx[0]->IsHogEx());BOOST_CHECK(Bytes(reread,FORMAT)==br);
    bad.mweb_block=MWEB::Block(std::make_shared<mw::Block>(Header(),TxBody{}));
    auto extension=Bytes(bad,FORMAT);CDataStream es(extension,SER_DISK,FORMAT);CBlock eb;es>>eb;
    BOOST_CHECK(es.empty());BOOST_REQUIRE(!eb.mweb_block.IsNull());BOOST_CHECK(Bytes(eb,FORMAT)==extension);
    BOOST_CHECK_EQUAL(GetBlockWeight(good),GetBlockWeight(bad));
    tx.m_hogEx=false;tx.mweb_tx=MWEB::Tx(mw::Transaction::Create(BlindingFactor{},BlindingFactor{},{},{},{}));
    auto empty_tx=Bytes(tx,FORMAT);CDataStream empty_stream(empty_tx,SER_DISK,FORMAT);CMutableTransaction empty_read;
    BOOST_CHECK_EXCEPTION(empty_stream>>empty_read,std::ios_base::failure,[](const std::ios_base::failure& e){return std::string(e.what()).find("Transaction requires at least one kernel")!=std::string::npos;});
    // Structurally populated fixture only; no signature/consensus validity claim.
    Kernel kernel(0,boost::none,boost::none,{},boost::none,boost::none,{},Commitment{},Signature{});
    tx.mweb_tx=MWEB::Tx(std::make_shared<mw::Transaction>(BlindingFactor{},BlindingFactor{},TxBody({}, {}, {kernel})));
    auto extended_tx=Bytes(tx,FORMAT);CDataStream ts(extended_tx,SER_DISK,FORMAT);CMutableTransaction tr;ts>>tr;
    BOOST_REQUIRE(tr.HasMWEBTx());BOOST_CHECK(!tr.IsHogEx());BOOST_CHECK(ts.empty());BOOST_CHECK(Bytes(tr,FORMAT)==extended_tx);
    for(size_t i=0;i<raw.size();++i) {CDataStream s(std::vector<unsigned char>(raw.begin(),raw.begin()+i),SER_DISK,FORMAT);CMutableTransaction x;BOOST_CHECK_THROW(s>>x,std::ios_base::failure);}
}
BOOST_AUTO_TEST_CASE(index_roundtrip_and_boundaries) {
    CBlockIndex index;index.nHeight=42;index.nStatus=BLOCK_HAVE_MWEB;index.mweb_header=Header();index.hogex_hash=uint256S("1234");index.mweb_amount=456;
    CDiskBlockIndex disk(&index);auto raw=Bytes(disk);CDataStream s(raw,SER_DISK,PROTOCOL_VERSION);CDiskBlockIndex read;s>>read;
    BOOST_CHECK(s.empty());BOOST_CHECK(Bytes(read)==raw);BOOST_CHECK(read.mweb_header->GetHash()==index.mweb_header->GetHash());
    for(size_t i=0;i<raw.size();++i) {CDataStream t(std::vector<unsigned char>(raw.begin(),raw.begin()+i),SER_DISK,PROTOCOL_VERSION);CDiskBlockIndex x;BOOST_CHECK_THROW(t>>x,std::ios_base::failure);}
    disk.nStatus=0;BOOST_CHECK_THROW(Bytes(disk),std::ios_base::failure);
    disk.mweb_header.reset();disk.hogex_hash.SetNull();disk.mweb_amount=0;auto old=Bytes(disk);
    CDataStream clear(old,SER_DISK,PROTOCOL_VERSION);clear>>read;BOOST_CHECK(!read.mweb_header);BOOST_CHECK(read.hogex_hash.IsNull());BOOST_CHECK_EQUAL(read.mweb_amount,0);
    disk.nStatus=BLOCK_HAVE_MWEB;BOOST_CHECK_THROW(Bytes(disk),std::ios_base::failure);
    for(bool flag:{false,true}) {
        Coin coin(CTxOut(123,CScript()<<OP_TRUE),(1U<<30)-1,true,flag);auto bytes=Bytes(coin);CDataStream c(bytes,SER_DISK,PROTOCOL_VERSION);Coin back;c>>back;
        BOOST_CHECK_EQUAL(back.nHeight,(1U<<30)-1);BOOST_CHECK_EQUAL(back.fPegout,flag);BOOST_CHECK(Bytes(back)==bytes);
        coin.nHeight=(1U<<30);BOOST_CHECK_THROW(Bytes(coin),std::ios_base::failure);
        CTxUndo undo;undo.vprevout.push_back(coin);BOOST_CHECK_THROW(Bytes(undo),std::ios_base::failure);
    }
}
BOOST_AUTO_TEST_CASE(real_index_restart_and_undo_reorg) {
    CBlockHeader h;h.nVersion=(63<<16)|4;h.nTime=1;h.nBits=0x207fffff;uint256 hash=h.GetHash();
    CBlockIndex index(h);index.phashBlock=&hash;index.nHeight=42;index.nStatus=BLOCK_HAVE_MWEB;index.mweb_header=Header();index.hogex_hash=uint256S("5678");index.mweb_amount=789;
    {CBlockTreeDB db(1<<20,false,true);BOOST_REQUIRE(db.WriteBatchSync({},0,{&index}));}
    std::map<uint256,CBlockIndex> loaded;
    {CBlockTreeDB db(1<<20,false,false);BOOST_REQUIRE(db.LoadBlockIndexGuts(Params().GetConsensus(),[&](const uint256& key){return &loaded[key];}));}
    BOOST_REQUIRE(loaded.count(hash));auto& recovered=loaded[hash];BOOST_REQUIRE(recovered.mweb_header);
    BOOST_CHECK(recovered.mweb_header->GetHash()==index.mweb_header->GetHash());BOOST_CHECK(recovered.hogex_hash==index.hogex_hash);BOOST_CHECK_EQUAL(recovered.mweb_amount,789);
    CBlockUndo undo;CTxUndo spent;spent.vprevout.emplace_back(CTxOut(123,CScript()<<OP_TRUE),42,false,true);undo.vtxundo.push_back(spent);
    undo.mwundo=std::make_shared<mw::BlockUndo>(Header(),std::vector<UTXO>{},std::vector<mw::Hash>{});
    auto raw=Bytes(undo);auto path=GetDataDir()/"mweb-undo.dat";
    {std::ofstream f(path.string(),std::ios::binary);f.write((const char*)raw.data(),raw.size());}
    std::ifstream f(path.string(),std::ios::binary);std::vector<unsigned char> disk((std::istreambuf_iterator<char>(f)),{});CDataStream s(disk,SER_DISK,PROTOCOL_VERSION);CBlockUndo back;UnserializeBlockUndo(back,s,disk.size(),true);
    BOOST_CHECK(s.empty());BOOST_CHECK(Bytes(back)==raw);BOOST_REQUIRE(back.mwundo);BOOST_CHECK(back.mwundo->GetPreviousHeader()->GetHash()==Header()->GetHash());
    CCoinsView base;CCoinsViewCache cache(&base);COutPoint point(uint256S("42"),0);cache.AddCoin(point,Coin(spent.vprevout[0]),false);Coin removed;
    BOOST_REQUIRE(cache.SpendCoin(point,&removed));BOOST_CHECK(!cache.HaveCoin(point));
    BOOST_CHECK_EQUAL(ApplyTxInUndo(Coin(back.vtxundo[0].vprevout[0]),cache,point),DISCONNECT_OK);
    const Coin& restored=cache.AccessCoin(point);BOOST_CHECK(restored.fPegout);BOOST_CHECK_EQUAL(restored.nHeight,42);BOOST_CHECK_EQUAL(restored.out.nValue,123);
    for(size_t i=0;i<raw.size();++i) {CDataStream t(std::vector<unsigned char>(raw.begin(),raw.begin()+i),SER_DISK,PROTOCOL_VERSION);CBlockUndo x;BOOST_CHECK_THROW(UnserializeBlockUndo(x,t,raw.size(),true),std::ios_base::failure);}
}
BOOST_AUTO_TEST_SUITE_END()
