// Differential fixtures derived from mainnet 42034; oracle is pinned R.
BOOST_AUTO_TEST_CASE(pepelab_auxpow_differential)
{
    REVIEW3_SETUP
    const char* directory=std::getenv("PEPELAB_AUXPOW_INPUTS");
    if (!directory) directory="test/data/pepelab_auxpow"; // run from src/
    std::ifstream cases(std::string(directory)+"/cases.tsv"); BOOST_REQUIRE(cases.good());
    std::ofstream results(std::string(directory)+"/"+REVIEW3_LABEL+"-results.tsv");
    std::string name; int expected; unsigned count=0;
    while (cases >> name >> expected) {
        BOOST_TEST_CONTEXT(name) {
            std::ifstream file(std::string(directory)+"/"+name+".hex"); std::string hex; file >> hex;
            const auto raw=ParseHex(hex); BOOST_REQUIRE(!raw.empty());
            const int version=PROTOCOL_VERSION | SERIALIZE_TRANSACTION_NO_WITNESS;
            CDataStream stream(raw,SER_NETWORK,version); CBlock block; stream >> block;
            BOOST_REQUIRE(stream.empty()); BOOST_REQUIRE(block.auxpow);
            const bool actual=block.auxpow->check(block.GetHash(),block.GetChainId(),params);
            BOOST_CHECK_EQUAL(actual,expected);
            // Includes the actual nonzero legacy hashBlock field and nIndex=1.
            CDataStream roundtrip(SER_NETWORK,version); roundtrip << block;
            const std::vector<unsigned char> encoded(roundtrip.begin(),roundtrip.end());
            BOOST_CHECK_EQUAL_COLLECTIONS(raw.begin(),raw.end(),encoded.begin(),encoded.end());
            results << name << ' ' << actual << '\n'; ++count;
            if (name=="parent-chain-id") {
                auto relaxed=params; relaxed.fStrictChainId=false;
                BOOST_CHECK(block.auxpow->check(block.GetHash(),block.GetChainId(),relaxed));
            }
#ifdef REVIEW3_HEADER_CHECKS
            if (name=="parent-pow-bad") {
                BOOST_REQUIRE(!CheckProofOfWork(block.auxpow->getParentBlockPoWHash(),block.nBits,params));
                BOOST_CHECK(!CheckAuxPowProofOfWork(block,params));
            }
            if (name=="parent-branch-bad") {
                BOOST_REQUIRE(CheckProofOfWork(block.auxpow->getParentBlockPoWHash(),block.nBits,params));
                BOOST_CHECK(!CheckAuxPowProofOfWork(block,params));
            }
            if (name=="real-valid" || name=="index-one" || name=="index-minus-one") {
                BOOST_REQUIRE(CheckProofOfWork(block.auxpow->getParentBlockPoWHash(),block.nBits,params));
                BOOST_CHECK_EQUAL(CheckAuxPowProofOfWork(block,params),name=="real-valid");
                if (name=="real-valid") {
                    block.nVersion ^= (1<<16);
                    BOOST_CHECK(!CheckAuxPowProofOfWork(block,params));
                    block.nVersion ^= (1<<16);
                    block.SetAuxpowFlag(false);
                    BOOST_CHECK(!CheckAuxPowProofOfWork(block,params));
                    block.SetAuxpowFlag(true); block.auxpow.reset();
                    BOOST_CHECK(!CheckAuxPowProofOfWork(block,params));
                }
            }
#endif
        }
    }
    BOOST_CHECK_EQUAL(count,34U);
}
