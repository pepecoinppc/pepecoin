// Copyright (c) 2026 The Pepecoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.
//
// NIST ACVP known-answer tests for SLH-DSA-SHA2-128s (FIPS 205).
// Data: test/data/slhdsa_acvp.json, trimmed from usnistgov/ACVP-Server commit
// c719d09ba78c58c8a2083f0967c23fafb2e088bc (see the file's _comment).
//
// Pepecoin signs with the pure (external) interface, an empty context and the deterministic
// variant (crypto/slhdsa.h). The vectors also cover the internal interface, non-empty contexts and
// the randomized variant; those go straight to the vendored C API. HashSLH-DSA (pre-hash) is not
// vendored, so its groups are left out of the data file.

#include <crypto/sha256.h>
#include <crypto/slhdsa.h>
#include <test/data/slhdsa_acvp.json.h>
#include <test/util/setup_common.h>
#include <util/strencodings.h>

#include <univalue.h>

#include <boost/test/unit_test.hpp>

extern "C" {
#include <crypto/slhdsa/slh_dsa.h>
}

namespace {

UniValue AcvpData()
{
    UniValue v;
    // The file is an object (read_json() wants an array).
    BOOST_REQUIRE(v.read(std::string(json_tests::slhdsa_acvp, json_tests::slhdsa_acvp + sizeof(json_tests::slhdsa_acvp))) && v.isObject());
    return v;
}

std::vector<unsigned char> Hex(const UniValue& v) { return ParseHex(v.get_str()); }

// Non-null pointer for empty buffers: the C code passes them to memcpy.
const uint8_t* Ptr(const std::vector<unsigned char>& v)
{
    static const uint8_t dummy[1] = {0};
    return v.empty() ? dummy : v.data();
}

std::string Sha256Hex(const std::vector<unsigned char>& data)
{
    unsigned char h[CSHA256::OUTPUT_SIZE];
    CSHA256().Write(data.data(), data.size()).Finalize(h);
    return HexStr(h);
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(slhdsa_acvp_tests, BasicTestingSetup)

// keyGen: (SK.seed, SK.prf, PK.seed) -> (sk, pk), through the slhdsa:: wrapper.
BOOST_AUTO_TEST_CASE(slhdsa_acvp_keygen)
{
    const UniValue cases = AcvpData()["keyGen"];
    BOOST_REQUIRE_EQUAL(cases.size(), 10U);
    for (size_t i = 0; i < cases.size(); ++i) {
        const UniValue& t = cases[i];
        BOOST_TEST_CONTEXT("keyGen tcId " << t[0].get_int())
        {
            slhdsa::SecretKey sk;
            slhdsa::PublicKey pk;
            BOOST_REQUIRE(slhdsa::KeyGen(Hex(t[1]), Hex(t[2]), Hex(t[3]), sk, pk));
            BOOST_CHECK_EQUAL(HexStr(sk), ToLower(t[4].get_str()));
            BOOST_CHECK_EQUAL(HexStr(pk), ToLower(t[5].get_str()));
        }
    }
}

// sigGen: exact signature bytes (compared by SHA-256 of the 7856-byte signature).
BOOST_AUTO_TEST_CASE(slhdsa_acvp_siggen)
{
    const UniValue cases = AcvpData()["sigGen"];
    BOOST_REQUIRE_EQUAL(cases.size(), 18U);
    size_t wrapper_cases{0};
    for (size_t i = 0; i < cases.size(); ++i) {
        const UniValue& t = cases[i];
        BOOST_TEST_CONTEXT("sigGen tcId " << t[0].get_int())
        {
            const bool internal{t[1].get_str() == "internal"};
            const bool deterministic{t[2].get_bool()};
            const auto sk{Hex(t[3])};
            const auto pk{Hex(t[4])};
            const auto addrnd{Hex(t[5])};
            const auto ctx{Hex(t[6])};
            const auto msg{Hex(t[7])};
            const std::string expected{ToLower(t[8].get_str())};
            BOOST_REQUIRE_EQUAL(sk.size(), slhdsa::SECRET_KEY_SIZE);
            BOOST_REQUIRE_EQUAL(pk.size(), slhdsa::PUBLIC_KEY_SIZE);
            BOOST_REQUIRE_EQUAL(addrnd.size(), deterministic ? 0U : slhdsa::SEED_SIZE);

            std::vector<unsigned char> sig(slhdsa::SIGNATURE_SIZE);
            const uint8_t* rnd{deterministic ? nullptr : addrnd.data()};
            size_t len;
            if (internal) {
                len = slh_sign_internal(sig.data(), Ptr(msg), msg.size(), sk.data(), rnd, &slh_dsa_sha2_128s);
            } else {
                len = slh_sign(sig.data(), Ptr(msg), msg.size(), Ptr(ctx), ctx.size(), sk.data(), rnd, &slh_dsa_sha2_128s);
            }
            BOOST_REQUIRE_EQUAL(len, slhdsa::SIGNATURE_SIZE);
            BOOST_CHECK_EQUAL(Sha256Hex(sig), expected);

            // The produced signature verifies.
            if (internal) {
                BOOST_CHECK_EQUAL(slh_verify_internal(Ptr(msg), msg.size(), sig.data(), sig.size(), pk.data(), &slh_dsa_sha2_128s), 1);
            } else {
                BOOST_CHECK_EQUAL(slh_verify(Ptr(msg), msg.size(), sig.data(), sig.size(), Ptr(ctx), ctx.size(), pk.data(), &slh_dsa_sha2_128s), 1);
            }

            // Exactly the configuration P2MR uses: pure, deterministic, empty context. Run it through the wrapper.
            if (!internal && deterministic && ctx.empty()) {
                ++wrapper_cases;
                slhdsa::SecretKey sk_arr;
                std::copy(sk.begin(), sk.end(), sk_arr.begin());
                std::vector<unsigned char> sig2;
                BOOST_REQUIRE(slhdsa::Sign(sk_arr, msg, sig2));
                BOOST_CHECK_EQUAL(Sha256Hex(sig2), expected);
                BOOST_CHECK(slhdsa::Verify(pk, msg, sig2));
            }
        }
    }
    BOOST_CHECK_EQUAL(wrapper_cases, 1U);
}

// sigVer: pass/fail, including truncated, extended and modified (R, SIGFORS, SIGHT) signatures and modified messages.
BOOST_AUTO_TEST_CASE(slhdsa_acvp_sigver)
{
    const UniValue cases = AcvpData()["sigVer"];
    BOOST_REQUIRE_EQUAL(cases.size(), 15U);
    size_t wrapper_cases{0};
    for (size_t i = 0; i < cases.size(); ++i) {
        const UniValue& t = cases[i];
        BOOST_TEST_CONTEXT("sigVer tcId " << t[0].get_int() << " (" << t[7].get_str() << ")")
        {
            const bool internal{t[1].get_str() == "internal"};
            const bool expected{t[2].get_bool()};
            const auto pk{Hex(t[3])};
            const auto ctx{Hex(t[4])};
            const auto msg{Hex(t[5])};
            const auto sig{Hex(t[6])};
            int res;
            if (internal) {
                res = slh_verify_internal(Ptr(msg), msg.size(), Ptr(sig), sig.size(), pk.data(), &slh_dsa_sha2_128s);
            } else {
                res = slh_verify(Ptr(msg), msg.size(), Ptr(sig), sig.size(), Ptr(ctx), ctx.size(), pk.data(), &slh_dsa_sha2_128s);
            }
            BOOST_CHECK_EQUAL(res == 1, expected);
            if (!internal && ctx.empty()) {
                ++wrapper_cases;
                BOOST_CHECK_EQUAL(slhdsa::Verify(pk, msg, sig), expected);
            }
        }
    }
    BOOST_CHECK_EQUAL(wrapper_cases, 1U);
}

BOOST_AUTO_TEST_SUITE_END()
