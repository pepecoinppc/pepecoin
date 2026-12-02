// Additive serialization and the old constructors.
#include <boost/test/unit_test.hpp>
#include <primitives/transaction.h>
#include <streams.h>
#include <mw/models/crypto/RangeProof.h>
#include <mw/models/block/Header.h>

#ifndef PHASE1_ORACLE_L
struct LegacyReadProbe {
    int value;
    LegacyReadProbe() = delete;
    template<typename Stream> LegacyReadProbe(deserialize_type, Stream& s) { s >> value; }
};
static_assert(!MwebSharedPtrDefaultRead<CTransaction>::value, "old transaction path");
static_assert(!MwebSharedPtrDefaultRead<LegacyReadProbe>::value, "old generic path");
static_assert(MwebSharedPtrDefaultRead<RangeProof>::value, "literal rangeproof path");
static_assert(MwebSharedPtrDefaultRead<mw::Header>::value, "literal header path");

#endif // node-only constructor-path assertions

BOOST_AUTO_TEST_SUITE(phase1_serialization)
BOOST_AUTO_TEST_CASE(old_transaction_bytes_and_ctor)
{
    CMutableTransaction mutable_tx;
    mutable_tx.vin.emplace_back(COutPoint(uint256S("01"), 7));
    mutable_tx.vout.emplace_back(123, CScript() << OP_TRUE);
    const CTransaction tx(mutable_tx);
    CDataStream raw(SER_NETWORK, PROTOCOL_VERSION); raw << tx;
    CDataStream via_ptr(SER_NETWORK, PROTOCOL_VERSION);
    via_ptr << MakeTransactionRef(mutable_tx);
    BOOST_CHECK_EQUAL_COLLECTIONS(raw.begin(),raw.end(),via_ptr.begin(),via_ptr.end());
    CTransactionRef decoded; via_ptr >> decoded;
    BOOST_REQUIRE(via_ptr.empty()); BOOST_REQUIRE(decoded);
    BOOST_CHECK_EQUAL(decoded->GetHash().ToString(),tx.GetHash().ToString());
    CDataStream back(SER_NETWORK,PROTOCOL_VERSION); back << *decoded;
    BOOST_CHECK_EQUAL_COLLECTIONS(raw.begin(),raw.end(),back.begin(),back.end());
    #ifndef PHASE1_ORACLE_L
    CDataStream probe(SER_NETWORK,PROTOCOL_VERSION); probe << int(12345);
    std::shared_ptr<const LegacyReadProbe> legacy; probe >> legacy;
    BOOST_CHECK_EQUAL(legacy->value,12345); BOOST_CHECK(probe.empty());
    #endif
}
BOOST_AUTO_TEST_CASE(literal_optional_forms)
{
    CDataStream bytes(SER_NETWORK,PROTOCOL_VERSION);
    boost::optional<uint8_t> present{42}, absent;
    bytes << present << absent;
    BOOST_REQUIRE_EQUAL(bytes.size(),3U);
    BOOST_CHECK_EQUAL((uint8_t)bytes[0],1); BOOST_CHECK_EQUAL((uint8_t)bytes[1],42); BOOST_CHECK_EQUAL((uint8_t)bytes[2],0);
    boost::optional<uint8_t> a,b; bytes >> a >> b;
    BOOST_REQUIRE(a); BOOST_CHECK_EQUAL(*a,42); BOOST_CHECK(!b); BOOST_CHECK(bytes.empty());
    // Preserve Litecoin's literal handling: a non-1 tag consumes only the tag,
    // and does not reset an already-populated optional.
    bytes << uint8_t(2); bytes >> a;
    BOOST_REQUIRE(a); BOOST_CHECK_EQUAL(*a,42); BOOST_CHECK(bytes.empty());
    RangeProof::CPtr empty;
    bytes << WrapOptionalPtr(empty);
    BOOST_CHECK_EQUAL(bytes.size(),1U); BOOST_CHECK_EQUAL((uint8_t)bytes[0],0);
    bytes >> WrapOptionalPtr(empty); BOOST_CHECK(!empty);
    RangeProof::CPtr original=std::make_shared<RangeProof>(std::vector<uint8_t>(675,9));
    bytes << WrapOptionalPtr(original);
    RangeProof::CPtr restored; bytes >> WrapOptionalPtr(restored);
    BOOST_REQUIRE(restored); BOOST_CHECK(*original==*restored); BOOST_CHECK(bytes.empty());
}
BOOST_AUTO_TEST_SUITE_END()
