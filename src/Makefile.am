# Copyright (c) 2013-2016 The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.

DIST_SUBDIRS = secp256k1 secp256k1-zkp univalue

AM_LDFLAGS = $(LIBTOOL_LDFLAGS) $(HARDENED_LDFLAGS) $(GPROF_LDFLAGS) $(SANITIZER_LDFLAGS)
AM_CXXFLAGS = $(DEBUG_CXXFLAGS) $(HARDENED_CXXFLAGS) $(WARN_CXXFLAGS) $(NOWARN_CXXFLAGS) $(ERROR_CXXFLAGS) $(GPROF_CXXFLAGS) $(SANITIZER_CXXFLAGS)
AM_CPPFLAGS = $(DEBUG_CPPFLAGS) $(HARDENED_CPPFLAGS)
AM_LIBTOOLFLAGS = --preserve-dup-deps
PTHREAD_FLAGS = $(PTHREAD_CFLAGS) $(PTHREAD_LIBS)
EXTRA_LIBRARIES =

if EMBEDDED_UNIVALUE
LIBUNIVALUE = univalue/libunivalue.la

$(LIBUNIVALUE): $(wildcard univalue/lib/*) $(wildcard univalue/include/*)
	$(AM_V_at)$(MAKE) $(AM_MAKEFLAGS) -C $(@D) $(@F)
else
LIBUNIVALUE = $(UNIVALUE_LIBS)
endif

BITCOIN_INCLUDES=-I$(builddir) -I$(srcdir)/secp256k1/include $(BDB_CPPFLAGS) $(BOOST_CPPFLAGS) $(LEVELDB_CPPFLAGS)

BITCOIN_INCLUDES += $(UNIVALUE_CFLAGS)
# MWEB: libmw and secp256k1-zkp from Litecoin Core 0.21.5.8. secp256k1-zkp is linked next to the
# consensus secp256k1 with every symbol prefixed (libmw/secp256k1-zkp-prefix.h), so it never replaces
# the consensus library's functions.
BITCOIN_INCLUDES += -I$(srcdir)/libmw/include -I$(srcdir)/libmw/deps/caches/include -I$(srcdir)/libmw/deps/ghc/include -I$(srcdir)/libmw/deps/mio/include
LIBMW = libmw.a
LIBSECP256K1_ZKP = secp256k1-zkp/libsecp256k1.la
MWEB_ZKP_PREFIX = -include $(abs_srcdir)/libmw/secp256k1-zkp-prefix.h
MWEB_LIBS = $(LIBMW) $(LIBSECP256K1_ZKP) $(FMT_LIBS)
LIBMW_CPPFLAGS = -I$(builddir) -I$(srcdir) -I$(srcdir)/libmw/include -I$(srcdir)/libmw/deps/caches/include -I$(srcdir)/libmw/deps/ghc/include -I$(srcdir)/libmw/deps/mio/include -I$(srcdir)/secp256k1-zkp/include $(BOOST_CPPFLAGS) $(MWEB_ZKP_PREFIX)

$(LIBSECP256K1_ZKP): $(srcdir)/libmw/secp256k1-zkp-prefix.h $(wildcard secp256k1-zkp/src/*.h) $(wildcard secp256k1-zkp/src/*.c) $(wildcard secp256k1-zkp/include/*)
	$(AM_V_at)$(MAKE) $(AM_MAKEFLAGS) -C $(@D) $(@F) CPPFLAGS="-include $(abs_builddir)/secp256k1-zkp/src/libsecp256k1-config.h $(MWEB_ZKP_PREFIX)"

LIBBITCOIN_SERVER=libbitcoin_server.a
LIBBITCOIN_COMMON=libbitcoin_common.a
LIBBITCOIN_CONSENSUS=libbitcoin_consensus.a
LIBBITCOIN_CLI=libbitcoin_cli.a
LIBBITCOIN_UTIL=libbitcoin_util.a
LIBBITCOIN_CRYPTO_BASE=crypto/libbitcoin_crypto_base.a
LIBBITCOINQT=qt/libbitcoinqt.a
LIBSECP256K1=secp256k1/libsecp256k1.la

if ENABLE_ZMQ
LIBBITCOIN_ZMQ=libbitcoin_zmq.a
endif
if BUILD_BITCOIN_LIBS
LIBBITCOINCONSENSUS=libbitcoinconsensus.la
endif
if ENABLE_WALLET
LIBBITCOIN_WALLET=libbitcoin_wallet.a
LIBBITCOIN_WALLET_TOOL=libbitcoin_wallet_tool.a
endif

LIBBITCOIN_CRYPTO= $(LIBBITCOIN_CRYPTO_BASE)
if ENABLE_SSE41
LIBBITCOIN_CRYPTO_SSE41 = crypto/libbitcoin_crypto_sse41.a
LIBBITCOIN_CRYPTO += $(LIBBITCOIN_CRYPTO_SSE41)
endif
if ENABLE_AVX2
LIBBITCOIN_CRYPTO_AVX2 = crypto/libbitcoin_crypto_avx2.a
LIBBITCOIN_CRYPTO += $(LIBBITCOIN_CRYPTO_AVX2)
endif
if ENABLE_SHANI
LIBBITCOIN_CRYPTO_SHANI = crypto/libbitcoin_crypto_shani.a
LIBBITCOIN_CRYPTO += $(LIBBITCOIN_CRYPTO_SHANI)
endif

$(LIBSECP256K1): $(wildcard secp256k1/src/*.h) $(wildcard secp256k1/src/*.c) $(wildcard secp256k1/include/*)
	$(AM_V_at)$(MAKE) $(AM_MAKEFLAGS) -C $(@D) $(@F)

# Make is not made aware of per-object dependencies to avoid limiting building parallelization
# But to build the less dependent modules first, we manually select their order here:
EXTRA_LIBRARIES += \
  $(LIBBITCOIN_CRYPTO) \
  $(LIBBITCOIN_UTIL) \
  $(LIBBITCOIN_COMMON) \
  $(LIBBITCOIN_CONSENSUS) \
  $(LIBBITCOIN_SERVER) \
  $(LIBBITCOIN_CLI) \
  $(LIBBITCOIN_WALLET) \
  $(LIBBITCOIN_WALLET_TOOL) \
  $(LIBBITCOIN_ZMQ)

lib_LTLIBRARIES = $(LIBBITCOINCONSENSUS)

bin_PROGRAMS =
noinst_PROGRAMS =
TESTS =
BENCHMARKS =

if BUILD_BITCOIND
  bin_PROGRAMS += pepecoind
endif

if BUILD_BITCOIN_NODE
  bin_PROGRAMS += dogecoin-node
endif

if BUILD_BITCOIN_CLI
  bin_PROGRAMS += pepecoin-cli
endif
if BUILD_BITCOIN_TX
  bin_PROGRAMS += pepecoin-tx
endif
if ENABLE_WALLET
if BUILD_BITCOIN_WALLET
  bin_PROGRAMS += pepecoin-wallet
endif
endif

.PHONY: FORCE check-symbols check-security
# bitcoin core #
BITCOIN_CORE_H = \
  addrdb.h \
  addrman.h \
  attributes.h \
  auxpow.h \
  banman.h \
  base58.h \
  bech32.h \
  blockencodings.h \
  blockfilter.h \
  bloom.h \
  chain.h \
  chainparams.h \
  chainparamsbase.h \
  chainparamsseeds.h \
  checkqueue.h \
  clientversion.h \
  coins.h \
  compat.h \
  compat/assumptions.h \
  compat/byteswap.h \
  compat/cpuid.h \
  compat/endian.h \
  compat/sanity.h \
  compressor.h \
  consensus/coinbase_maturity.h \
  consensus/consensus.h \
  consensus/tx_check.h \
  consensus/tx_verify.h \
  core_io.h \
  core_memusage.h \
  cuckoocache.h \
  dbwrapper.h \
  dogecoin.cpp \
  dogecoin.h \
  flatfile.h \
  fs.h \
  httprpc.h \
  httpserver.h \
  index/base.h \
  index/blockfilterindex.h \
  index/disktxpos.h \
  index/txindex.h \
  indirectmap.h \
  init.h \
  interfaces/chain.h \
  interfaces/handler.h \
  interfaces/node.h \
  interfaces/wallet.h \
  key.h \
  key_io.h \
  logging.h \
  logging/timer.h \
  memusage.h \
  merkleblock.h \
  miner.h \
  mweb/mweb_db.h \
  mweb/mweb_miner.h \
  mweb/mweb_models.h \
  mweb/mweb_node.h \
  mweb/mweb_policy.h \
  mweb/mweb_transact.h \
  mweb/mweb_wallet.h \
  net.h \
  net_permissions.h \
  net_processing.h \
  net_types.h \
  netaddress.h \
  netbase.h \
  netmessagemaker.h \
  node/coin.h \
  node/coinstats.h \
  node/context.h \
  node/psbt.h \
  node/transaction.h \
  node/ui_interface.h \
  node/utxo_snapshot.h \
  noui.h \
  optional.h \
  outputtype.h \
  policy/feerate.h \
  policy/fees.h \
  policy/policy.h \
  policy/rbf.h \
  policy/settings.h \
  pow.h \
  protocol.h \
  psbt.h \
  random.h \
  randomenv.h \
  reverse_iterator.h \
  rpc/blockchain.h \
  rpc/client.h \
  rpc/mining.h \
  rpc/protocol.h \
  rpc/rawtransaction_util.h \
  rpc/register.h \
  rpc/request.h \
  rpc/server.h \
  rpc/util.h \
  scheduler.h \
  script/descriptor.h \
  script/keyorigin.h \
  script/sigcache.h \
  script/sign.h \
  script/signingprovider.h \
  script/standard.h \
  script/address.h \
  shutdown.h \
  signet.h \
  streams.h \
  support/allocators/secure.h \
  support/allocators/zeroafterfree.h \
  support/cleanse.h \
  support/events.h \
  support/lockedpool.h \
  sync.h \
  threadinterrupt.h \
  threadsafety.h \
  timedata.h \
  torcontrol.h \
  txdb.h \
  txrequest.h \
  txmempool.h \
  undo.h \
  util/asmap.h \
  util/bip32.h \
  util/bytevectorhash.h \
  util/check.h \
  util/error.h \
  util/fees.h \
  util/golombrice.h \
  util/macros.h \
  util/memory.h \
  util/message.h \
  util/moneystr.h \
  util/rbf.h \
  util/ref.h \
  util/settings.h \
  util/spanparsing.h \
  util/string.h \
  util/system.h \
  util/threadnames.h \
  util/time.h \
  util/translation.h \
  util/ui_change_type.h \
  util/url.h \
  util/vector.h \
  validation.h \
  validationinterface.h \
  versionbits.h \
  versionbitsinfo.h \
  wallet/bdb.h \
  wallet/coincontrol.h \
  wallet/coinselection.h \
  wallet/context.h \
  wallet/crypter.h \
  wallet/db.h \
  wallet/feebumper.h \
  wallet/fees.h \
  wallet/ismine.h \
  wallet/load.h \
  wallet/reserve.h \
  wallet/rpcwallet.h \
  wallet/salvage.h \
  wallet/scriptpubkeyman.h \
  wallet/sqlite.h \
  wallet/txassembler.h \
  wallet/txlist.h \
  wallet/txrecord.h \
  wallet/wallet.h \
  wallet/walletdb.h \
  wallet/wallettool.h \
  wallet/walletutil.h \
  walletinitinterface.h \
  warnings.h \
  zmq/zmqabstractnotifier.h \
  zmq/zmqnotificationinterface.h \
  zmq/zmqpublishnotifier.h \
  zmq/zmqrpc.h \
  zmq/zmqutil.h


obj/build.h: FORCE
	@$(MKDIR_P) $(builddir)/obj
	@$(top_srcdir)/share/genbuild.sh "$(abs_top_builddir)/src/obj/build.h" \
	  "$(abs_top_srcdir)"
libbitcoin_util_a-clientversion.$(OBJEXT): obj/build.h

# server: shared between bitcoind and bitcoin-qt
# Contains code accessing mempool and chain state that is meant to be separated
# from wallet and gui code (see node/README.md). Shared code should go in
# libbitcoin_common or libbitcoin_util libraries, instead.
libbitcoin_server_a_CPPFLAGS = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES) $(MINIUPNPC_CPPFLAGS) $(EVENT_CFLAGS) $(EVENT_PTHREADS_CFLAGS)
libbitcoin_server_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
libbitcoin_server_a_SOURCES = \
  addrdb.cpp \
  addrman.cpp \
  banman.cpp \
  blockencodings.cpp \
  blockfilter.cpp \
  chain.cpp \
  consensus/tx_verify.cpp \
  dbwrapper.cpp \
  flatfile.cpp \
  httprpc.cpp \
  httpserver.cpp \
  index/base.cpp \
  index/blockfilterindex.cpp \
  index/txindex.cpp \
  init.cpp \
  interfaces/chain.cpp \
  interfaces/node.cpp \
  miner.cpp \
  mweb/mweb_node.cpp \
  mweb/mweb_miner.cpp \
  net.cpp \
  net_processing.cpp \
  node/coin.cpp \
  node/coinstats.cpp \
  node/context.cpp \
  node/psbt.cpp \
  node/transaction.cpp \
  node/ui_interface.cpp \
  noui.cpp \
  policy/fees.cpp \
  policy/rbf.cpp \
  policy/settings.cpp \
  pow.cpp \
  rest.cpp \
  rpc/blockchain.cpp \
  rpc/mining.cpp \
  rpc/misc.cpp \
  rpc/net.cpp \
  rpc/rawtransaction.cpp \
  rpc/server.cpp \
  script/sigcache.cpp \
  shutdown.cpp \
  signet.cpp \
  timedata.cpp \
  torcontrol.cpp \
  txdb.cpp \
  txrequest.cpp \
  txmempool.cpp \
  validation.cpp \
  validationinterface.cpp \
  versionbits.cpp \
  $(BITCOIN_CORE_H)

if ENABLE_WALLET
libbitcoin_server_a_SOURCES += wallet/init.cpp
endif
if !ENABLE_WALLET
libbitcoin_server_a_SOURCES += dummywallet.cpp
endif

if ENABLE_ZMQ
libbitcoin_zmq_a_CPPFLAGS = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES) $(ZMQ_CFLAGS)
libbitcoin_zmq_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
libbitcoin_zmq_a_SOURCES = \
  zmq/zmqabstractnotifier.cpp \
  zmq/zmqnotificationinterface.cpp \
  zmq/zmqpublishnotifier.cpp \
  zmq/zmqrpc.cpp \
  zmq/zmqutil.cpp
endif


# wallet: shared between bitcoind and bitcoin-qt, but only linked
# when wallet enabled
libbitcoin_wallet_a_CPPFLAGS = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES) $(SQLITE_CFLAGS)
libbitcoin_wallet_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
libbitcoin_wallet_a_SOURCES = \
  interfaces/wallet.cpp \
  wallet/bdb.cpp \
  wallet/coincontrol.cpp \
  wallet/context.cpp \
  wallet/crypter.cpp \
  mweb/mweb_transact.cpp \
  mweb/mweb_wallet.cpp \
  wallet/db.cpp \
  wallet/feebumper.cpp \
  wallet/fees.cpp \
  wallet/load.cpp \
  wallet/reserve.cpp \
  wallet/rpcdump.cpp \
  wallet/rpcwallet.cpp \
  wallet/salvage.cpp \
  wallet/scriptpubkeyman.cpp \
  wallet/txassembler.cpp \
  wallet/txlist.cpp \
  wallet/txrecord.cpp \
  wallet/wallet.cpp \
  wallet/walletdb.cpp \
  wallet/walletutil.cpp \
  wallet/coinselection.cpp \
  $(BITCOIN_CORE_H)

if USE_SQLITE
libbitcoin_wallet_a_SOURCES += wallet/sqlite.cpp
endif

libbitcoin_wallet_tool_a_CPPFLAGS = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES)
libbitcoin_wallet_tool_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
libbitcoin_wallet_tool_a_SOURCES = \
  wallet/wallettool.cpp \
  $(BITCOIN_CORE_H)

# crypto primitives library
crypto_libbitcoin_crypto_base_a_CPPFLAGS = $(AM_CPPFLAGS)
crypto_libbitcoin_crypto_base_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
crypto_libbitcoin_crypto_base_a_SOURCES = \
  crypto/aes.cpp \
  crypto/aes.h \
  crypto/chacha_poly_aead.h \
  crypto/chacha_poly_aead.cpp \
  crypto/chacha20.h \
  crypto/chacha20.cpp \
  crypto/common.h \
  crypto/hkdf_sha256_32.cpp \
  crypto/hkdf_sha256_32.h \
  crypto/hmac_sha256.cpp \
  crypto/hmac_sha256.h \
  crypto/hmac_sha512.cpp \
  crypto/hmac_sha512.h \
  crypto/poly1305.h \
  crypto/poly1305.cpp \
  crypto/ripemd160.cpp \
  crypto/ripemd160.h \
  crypto/scrypt.cpp \
  crypto/scrypt-sse2.cpp \
  crypto/scrypt.h \
  crypto/sha1.cpp \
  crypto/sha1.h \
  crypto/sha256.cpp \
  crypto/sha256.h \
  crypto/sha3.cpp \
  crypto/sha3.h \
  crypto/sha512.cpp \
  crypto/sha512.h \
  crypto/siphash.cpp \
  crypto/siphash.h

if USE_ASM
crypto_libbitcoin_crypto_base_a_SOURCES += crypto/sha256_sse4.cpp
endif

crypto_libbitcoin_crypto_sse41_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
crypto_libbitcoin_crypto_sse41_a_CPPFLAGS = $(AM_CPPFLAGS)
crypto_libbitcoin_crypto_sse41_a_CXXFLAGS += $(SSE41_CXXFLAGS)
crypto_libbitcoin_crypto_sse41_a_CPPFLAGS += -DENABLE_SSE41
crypto_libbitcoin_crypto_sse41_a_SOURCES = crypto/sha256_sse41.cpp

crypto_libbitcoin_crypto_avx2_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
crypto_libbitcoin_crypto_avx2_a_CPPFLAGS = $(AM_CPPFLAGS)
crypto_libbitcoin_crypto_avx2_a_CXXFLAGS += $(AVX2_CXXFLAGS)
crypto_libbitcoin_crypto_avx2_a_CPPFLAGS += -DENABLE_AVX2
crypto_libbitcoin_crypto_avx2_a_SOURCES = crypto/sha256_avx2.cpp

crypto_libbitcoin_crypto_shani_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
crypto_libbitcoin_crypto_shani_a_CPPFLAGS = $(AM_CPPFLAGS)
crypto_libbitcoin_crypto_shani_a_CXXFLAGS += $(SHANI_CXXFLAGS)
crypto_libbitcoin_crypto_shani_a_CPPFLAGS += -DENABLE_SHANI
crypto_libbitcoin_crypto_shani_a_SOURCES = crypto/sha256_shani.cpp

# consensus: shared between all executables that validate any consensus rules.
libbitcoin_consensus_a_CPPFLAGS = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES)
libbitcoin_consensus_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
libbitcoin_consensus_a_SOURCES = \
  amount.h \
  arith_uint256.cpp \
  arith_uint256.h \
  consensus/merkle.cpp \
  consensus/merkle.h \
  consensus/params.h \
  consensus/tx_check.cpp \
  consensus/validation.h \
  hash.cpp \
  hash.h \
  prevector.h \
  primitives/block.cpp \
  primitives/block.h \
  primitives/pureheader.cpp \
  primitives/pureheader.h \
  primitives/transaction.cpp \
  primitives/transaction.h \
  pubkey.cpp \
  pubkey.h \
  script/bitcoinconsensus.cpp \
  script/interpreter.cpp \
  script/interpreter.h \
  script/script.cpp \
  script/script.h \
  script/script_error.cpp \
  script/script_error.h \
  serialize.h \
  span.h \
  tinyformat.h \
  uint256.cpp \
  uint256.h \
  util/strencodings.cpp \
  util/strencodings.h \
  version.h

# common: shared between bitcoind, and bitcoin-qt and non-server tools
libbitcoin_common_a_CPPFLAGS = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES)
libbitcoin_common_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
libbitcoin_common_a_SOURCES = \
  auxpow.cpp \
  base58.cpp \
  bech32.cpp \
  bloom.cpp \
  chainparams.cpp \
  coins.cpp \
  compressor.cpp \
  core_read.cpp \
  core_write.cpp \
  key.cpp \
  key_io.cpp \
  merkleblock.cpp \
  mweb/mweb_check.cpp \
  mweb/mweb_policy.cpp \
  netaddress.cpp \
  netbase.cpp \
  net_permissions.cpp \
  outputtype.cpp \
  policy/feerate.cpp \
  policy/policy.cpp \
  protocol.cpp \
  psbt.cpp \
  rpc/rawtransaction_util.cpp \
  rpc/util.cpp \
  scheduler.cpp \
  script/descriptor.cpp \
  script/sign.cpp \
  script/signingprovider.cpp \
  script/standard.cpp \
  script/address.cpp \
  versionbitsinfo.cpp \
  warnings.cpp \
  $(BITCOIN_CORE_H)

# util: shared between all executables.
# This library *must* be included to make sure that the glibc
# backward-compatibility objects and their sanity checks are linked.
libbitcoin_util_a_CPPFLAGS = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES)
libbitcoin_util_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
libbitcoin_util_a_SOURCES = \
  support/lockedpool.cpp \
  chainparamsbase.cpp \
  clientversion.cpp \
  compat/glibc_sanity.cpp \
  compat/glibcxx_sanity.cpp \
  compat/strnlen.cpp \
  fs.cpp \
  interfaces/handler.cpp \
  logging.cpp \
  random.cpp \
  randomenv.cpp \
  rpc/request.cpp \
  support/cleanse.cpp \
  sync.cpp \
  threadinterrupt.cpp \
  util/asmap.cpp \
  util/bip32.cpp \
  util/bytevectorhash.cpp \
  util/error.cpp \
  util/fees.cpp \
  util/system.cpp \
  util/message.cpp \
  util/moneystr.cpp \
  util/rbf.cpp \
  util/settings.cpp \
  util/threadnames.cpp \
  util/spanparsing.cpp \
  util/strencodings.cpp \
  util/string.cpp \
  util/time.cpp \
  $(BITCOIN_CORE_H)

if USE_LIBEVENT
libbitcoin_util_a_CPPFLAGS += $(EVENT_CFLAGS)
libbitcoin_util_a_SOURCES += util/url.cpp
endif

if GLIBC_BACK_COMPAT
libbitcoin_util_a_SOURCES += compat/glibc_compat.cpp
AM_LDFLAGS += $(COMPAT_LDFLAGS)
endif

# cli: shared between bitcoin-cli and bitcoin-qt
libbitcoin_cli_a_CPPFLAGS = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES)
libbitcoin_cli_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
libbitcoin_cli_a_SOURCES = \
  compat/stdin.h \
  compat/stdin.cpp \
  rpc/client.cpp \
  $(BITCOIN_CORE_H)

nodist_libbitcoin_util_a_SOURCES = $(srcdir)/obj/build.h
#

# bitcoind & bitcoin-node binaries #
dogecoin_daemon_sources = bitcoind.cpp
dogecoin_bin_cppflags = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES)
dogecoin_bin_cxxflags = $(AM_CXXFLAGS) $(PIE_FLAGS)
dogecoin_bin_ldflags = $(RELDFLAGS) $(AM_LDFLAGS) $(LIBTOOL_APP_LDFLAGS) $(PTHREAD_FLAGS)

if TARGET_WINDOWS
dogecoin_daemon_sources += bitcoind-res.rc
endif

dogecoin_bin_ldadd = \
  $(LIBBITCOIN_WALLET) \
  $(LIBBITCOIN_COMMON) \
  $(LIBBITCOIN_UTIL) \
  $(LIBUNIVALUE) \
  $(LIBBITCOIN_ZMQ) \
  $(LIBBITCOIN_CONSENSUS) \
  $(LIBBITCOIN_CRYPTO) \
  $(LIBLEVELDB) \
  $(LIBLEVELDB_SSE42) \
  $(LIBMEMENV) \
  $(LIBSECP256K1)

dogecoin_bin_ldadd += $(MWEB_LIBS) $(BOOST_LIBS) $(BDB_LIBS) $(MINIUPNPC_LIBS) $(EVENT_PTHREADS_LIBS) $(EVENT_LIBS) $(ZMQ_LIBS) $(SQLITE_LIBS)

pepecoind_SOURCES = $(dogecoin_daemon_sources)
pepecoind_CPPFLAGS = $(dogecoin_bin_cppflags)
pepecoind_CXXFLAGS = $(dogecoin_bin_cxxflags)
pepecoind_LDFLAGS = $(dogecoin_bin_ldflags)
pepecoind_LDADD = $(LIBBITCOIN_SERVER) $(dogecoin_bin_ldadd)

dogecoin_node_SOURCES = $(dogecoin_daemon_sources)
dogecoin_node_CPPFLAGS = $(dogecoin_bin_cppflags)
dogecoin_node_CXXFLAGS = $(dogecoin_bin_cxxflags)
dogecoin_node_LDFLAGS = $(dogecoin_bin_ldflags)
dogecoin_node_LDADD = $(LIBBITCOIN_SERVER) $(dogecoin_bin_ldadd)

# bitcoin-cli binary #
pepecoin_cli_SOURCES = bitcoin-cli.cpp
pepecoin_cli_CPPFLAGS = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES) $(EVENT_CFLAGS)
pepecoin_cli_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
pepecoin_cli_LDFLAGS = $(RELDFLAGS) $(AM_LDFLAGS) $(LIBTOOL_APP_LDFLAGS) $(PTHREAD_FLAGS)

if TARGET_WINDOWS
pepecoin_cli_SOURCES += bitcoin-cli-res.rc
endif

pepecoin_cli_LDADD = \
  $(LIBBITCOIN_CLI) \
  $(LIBUNIVALUE) \
  $(LIBBITCOIN_UTIL) \
  $(LIBBITCOIN_CRYPTO)

pepecoin_cli_LDADD += $(MWEB_LIBS) $(BOOST_LIBS) $(EVENT_LIBS)
#

# bitcoin-tx binary #
pepecoin_tx_SOURCES = bitcoin-tx.cpp
pepecoin_tx_CPPFLAGS = $(AM_CPPFLAGS) $(BITCOIN_INCLUDES)
pepecoin_tx_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
pepecoin_tx_LDFLAGS = $(RELDFLAGS) $(AM_LDFLAGS) $(LIBTOOL_APP_LDFLAGS) $(PTHREAD_FLAGS)

if TARGET_WINDOWS
pepecoin_tx_SOURCES += bitcoin-tx-res.rc
endif

pepecoin_tx_LDADD = \
  $(LIBUNIVALUE) \
  $(LIBBITCOIN_COMMON) \
  $(LIBBITCOIN_UTIL) \
  $(LIBBITCOIN_CONSENSUS) \
  $(LIBBITCOIN_CRYPTO) \
  $(LIBSECP256K1)

pepecoin_tx_LDADD += $(MWEB_LIBS) $(BOOST_LIBS)
#

# bitcoin-wallet binary #
pepecoin_wallet_SOURCES = bitcoin-wallet.cpp
pepecoin_wallet_CPPFLAGS = $(dogecoin_bin_cppflags)
pepecoin_wallet_CXXFLAGS = $(dogecoin_bin_cxxflags)
pepecoin_wallet_LDFLAGS = $(dogecoin_bin_ldflags)
pepecoin_wallet_LDADD = $(LIBBITCOIN_WALLET_TOOL) $(dogecoin_bin_ldadd)

if TARGET_WINDOWS
pepecoin_wallet_SOURCES += bitcoin-wallet-res.rc
endif
#

# bitcoinconsensus library #
if BUILD_BITCOIN_LIBS
include_HEADERS = script/bitcoinconsensus.h
libbitcoinconsensus_la_SOURCES = support/cleanse.cpp $(crypto_libbitcoin_crypto_base_a_SOURCES) $(libbitcoin_consensus_a_SOURCES)

if GLIBC_BACK_COMPAT
  libbitcoinconsensus_la_SOURCES += compat/glibc_compat.cpp
endif

libbitcoinconsensus_la_LDFLAGS = $(AM_LDFLAGS) -no-undefined $(RELDFLAGS)
libbitcoinconsensus_la_LIBADD = $(LIBSECP256K1) $(CRYPTO_LIBS)
libbitcoinconsensus_la_CPPFLAGS = $(AM_CPPFLAGS) -I$(builddir)/obj -I$(srcdir)/secp256k1/include -I$(srcdir)/libmw/include -I$(srcdir)/libmw/deps/caches/include -I$(srcdir)/libmw/deps/ghc/include -I$(srcdir)/libmw/deps/mio/include $(BOOST_CPPFLAGS) -DBUILD_BITCOIN_INTERNAL
libbitcoinconsensus_la_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)

endif
#

CTAES_DIST =  crypto/ctaes/bench.c
CTAES_DIST += crypto/ctaes/ctaes.c
CTAES_DIST += crypto/ctaes/ctaes.h
CTAES_DIST += crypto/ctaes/README.md
CTAES_DIST += crypto/ctaes/test.c

CLEANFILES = $(EXTRA_LIBRARIES)

CLEANFILES += *.gcda *.gcno
CLEANFILES += compat/*.gcda compat/*.gcno
CLEANFILES += consensus/*.gcda consensus/*.gcno
CLEANFILES += crc32c/src/*.gcda crc32c/src/*.gcno
CLEANFILES += crypto/*.gcda crypto/*.gcno
CLEANFILES += index/*.gcda index/*.gcno
CLEANFILES += interfaces/*.gcda interfaces/*.gcno
CLEANFILES += node/*.gcda node/*.gcno
CLEANFILES += policy/*.gcda policy/*.gcno
CLEANFILES += primitives/*.gcda primitives/*.gcno
CLEANFILES += rpc/*.gcda rpc/*.gcno
CLEANFILES += script/*.gcda script/*.gcno
CLEANFILES += support/*.gcda support/*.gcno
CLEANFILES += univalue/*.gcda univalue/*.gcno
CLEANFILES += util/*.gcda util/*.gcno
CLEANFILES += wallet/*.gcda wallet/*.gcno
CLEANFILES += wallet/test/*.gcda wallet/test/*.gcno
CLEANFILES += zmq/*.gcda zmq/*.gcno
CLEANFILES += obj/build.h

EXTRA_DIST = $(CTAES_DIST)


config/bitcoin-config.h: config/stamp-h1
	@$(MAKE) -C $(top_builddir) $(subdir)/$(@)
config/stamp-h1: $(top_srcdir)/$(subdir)/config/bitcoin-config.h.in $(top_builddir)/config.status
	$(AM_V_at)$(MAKE) -C $(top_builddir) $(subdir)/$(@)
$(top_srcdir)/$(subdir)/config/bitcoin-config.h.in:  $(am__configure_deps)
	$(AM_V_at)$(MAKE) -C $(top_srcdir) $(subdir)/config/bitcoin-config.h.in

clean-local:
	-$(MAKE) -C secp256k1 clean
	-$(MAKE) -C secp256k1-zkp clean
	-$(MAKE) -C univalue clean
	-rm -f leveldb/*/*.gcda leveldb/*/*.gcno leveldb/helpers/memenv/*.gcda leveldb/helpers/memenv/*.gcno
	-rm -f config.h
	-rm -rf test/__pycache__

.rc.o:
	@test -f $(WINDRES)
	## FIXME: How to get the appropriate modulename_CPPFLAGS in here?
	$(AM_V_GEN) $(WINDRES) $(DEFS) $(DEFAULT_INCLUDES) $(INCLUDES) $(CPPFLAGS) -DWINDRES_PREPROC -i $< -o $@

check-symbols: $(bin_PROGRAMS)
if TARGET_DARWIN
	@echo "Checking macOS dynamic libraries..."
	$(AM_V_at) OTOOL=$(OTOOL) $(PYTHON) $(top_srcdir)/contrib/devtools/symbol-check.py $(bin_PROGRAMS)
endif

if TARGET_WINDOWS
	@echo "Checking Windows dynamic libraries..."
	$(AM_V_at) OBJDUMP=$(OBJDUMP) $(PYTHON) $(top_srcdir)/contrib/devtools/symbol-check.py $(bin_PROGRAMS)
endif

if GLIBC_BACK_COMPAT
	@echo "Checking glibc back compat..."
	$(AM_V_at) READELF=$(READELF) CPPFILT=$(CPPFILT) $(PYTHON) $(top_srcdir)/contrib/devtools/symbol-check.py $(bin_PROGRAMS)
endif

check-security: $(bin_PROGRAMS)
if HARDEN
	@echo "Checking binary security..."
	$(AM_V_at) READELF=$(READELF) OBJDUMP=$(OBJDUMP) OTOOL=$(OTOOL) $(PYTHON) $(top_srcdir)/contrib/devtools/security-check.py $(bin_PROGRAMS)
endif

if EMBEDDED_LEVELDB
include Makefile.crc32c.include
include Makefile.leveldb.include
endif

include Makefile.test_util.include
include Makefile.test_fuzz.include

if ENABLE_TESTS
include Makefile.test.include
endif

if ENABLE_BENCH
include Makefile.bench.include
endif

if ENABLE_QT
include Makefile.qt.include
endif

if ENABLE_QT_TESTS
include Makefile.qttest.include
endif

# libmw (MWEB library), as in Litecoin Core.
EXTRA_LIBRARIES += $(LIBMW)
libmw_a_CPPFLAGS = $(AM_CPPFLAGS) $(LIBMW_CPPFLAGS)
libmw_a_CXXFLAGS = $(AM_CXXFLAGS) $(PIE_FLAGS)
libmw_a_SOURCES = \
  libmw/src/common/Logger.cpp \
  libmw/src/crypto/Bulletproofs.cpp \
  libmw/src/crypto/ConversionUtil.cpp \
  libmw/src/crypto/Hasher.cpp \
  libmw/src/crypto/MuSig.cpp \
  libmw/src/crypto/Pedersen.cpp \
  libmw/src/crypto/PublicKeys.cpp \
  libmw/src/crypto/Schnorr.cpp \
  libmw/src/crypto/SecretKeys.cpp \
  libmw/src/db/CoinDB.cpp \
  libmw/src/db/LeafDB.cpp \
  libmw/src/db/MMRInfoDB.cpp \
  libmw/src/file/File.cpp \
  libmw/src/mmr/ILeafSet.cpp \
  libmw/src/mmr/IMMR.cpp \
  libmw/src/mmr/Index.cpp \
  libmw/src/mmr/LeafSet.cpp \
  libmw/src/mmr/LeafSetCache.cpp \
  libmw/src/mmr/MMRUtil.cpp \
  libmw/src/mmr/MemMMR.cpp \
  libmw/src/mmr/PMMR.cpp \
  libmw/src/mmr/PMMRCache.cpp \
  libmw/src/mmr/PruneList.cpp \
  libmw/src/mmr/Segment.cpp \
  libmw/src/models/block/Block.cpp \
  libmw/src/models/crypto/Commitment.cpp \
  libmw/src/models/crypto/PublicKey.cpp \
  libmw/src/models/tx/Input.cpp \
  libmw/src/models/tx/Kernel.cpp \
  libmw/src/models/tx/Output.cpp \
  libmw/src/models/tx/Transaction.cpp \
  libmw/src/models/tx/TxBody.cpp \
  libmw/src/node/BlockBuilder.cpp \
  libmw/src/node/BlockValidator.cpp \
  libmw/src/node/CoinsViewCache.cpp \
  libmw/src/node/CoinsViewDB.cpp \
  libmw/src/wallet/Keychain.cpp \
  libmw/src/wallet/TxBuilder.cpp

# Headers and other files of libmw and BLAKE3 that are in no _SOURCES list, for make dist.
EXTRA_DIST += \
  crypto/blake3/blake3.c \
  crypto/blake3/blake3.h \
  crypto/blake3/blake3_dispatch.c \
  crypto/blake3/blake3_impl.h \
  crypto/blake3/blake3_portable.c \
  libmw/LICENSE \
  libmw/README.md \
  libmw/deps/caches/LICENSE.md \
  libmw/deps/caches/README.md \
  libmw/deps/caches/include/caches/Cache.h \
  libmw/deps/caches/include/caches/internal/cache.hpp \
  libmw/deps/caches/include/caches/internal/cache_policy.hpp \
  libmw/deps/caches/include/caches/internal/fifo_cache_policy.hpp \
  libmw/deps/caches/include/caches/internal/lfu_cache_policy.hpp \
  libmw/deps/caches/include/caches/internal/lru_cache_policy.hpp \
  libmw/deps/ghc/LICENSE \
  libmw/deps/ghc/README.md \
  libmw/deps/ghc/include/ghc/filesystem.hpp \
  libmw/deps/ghc/include/ghc/fs_fwd.hpp \
  libmw/deps/ghc/include/ghc/fs_impl.hpp \
  libmw/deps/ghc/include/ghc/fs_std.hpp \
  libmw/deps/ghc/include/ghc/fs_std_fwd.hpp \
  libmw/deps/ghc/include/ghc/fs_std_impl.hpp \
  libmw/deps/mio/include/mio/mmap.hpp \
  libmw/include/mw/common/BitSet.h \
  libmw/include/mw/common/Lock.h \
  libmw/include/mw/common/Logger.h \
  libmw/include/mw/common/Macros.h \
  libmw/include/mw/common/Traits.h \
  libmw/include/mw/consensus/Aggregation.h \
  libmw/include/mw/consensus/Amount.h \
  libmw/include/mw/consensus/KernelSumValidator.h \
  libmw/include/mw/consensus/Params.h \
  libmw/include/mw/consensus/StealthSumValidator.h \
  libmw/include/mw/consensus/Weight.h \
  libmw/include/mw/crypto/Blinds.h \
  libmw/include/mw/crypto/Bulletproofs.h \
  libmw/include/mw/crypto/Hasher.h \
  libmw/include/mw/crypto/Keys.h \
  libmw/include/mw/crypto/MuSig.h \
  libmw/include/mw/crypto/Pedersen.h \
  libmw/include/mw/crypto/PublicKeys.h \
  libmw/include/mw/crypto/Schnorr.h \
  libmw/include/mw/crypto/SecretKeys.h \
  libmw/include/mw/db/CoinDB.h \
  libmw/include/mw/db/LeafDB.h \
  libmw/include/mw/db/MMRInfoDB.h \
  libmw/include/mw/exceptions/CryptoException.h \
  libmw/include/mw/exceptions/DatabaseException.h \
  libmw/include/mw/exceptions/DeserializationException.h \
  libmw/include/mw/exceptions/FileException.h \
  libmw/include/mw/exceptions/InsufficientFundsException.h \
  libmw/include/mw/exceptions/LTCException.h \
  libmw/include/mw/exceptions/NotFoundException.h \
  libmw/include/mw/exceptions/ValidationException.h \
  libmw/include/mw/file/AppendOnlyFile.h \
  libmw/include/mw/file/File.h \
  libmw/include/mw/file/FilePath.h \
  libmw/include/mw/file/MemMap.h \
  libmw/include/mw/interfaces/db_interface.h \
  libmw/include/mw/mmr/Index.h \
  libmw/include/mw/mmr/Leaf.h \
  libmw/include/mw/mmr/LeafIndex.h \
  libmw/include/mw/mmr/LeafSet.h \
  libmw/include/mw/mmr/MMR.h \
  libmw/include/mw/mmr/MMRInfo.h \
  libmw/include/mw/mmr/MMRUtil.h \
  libmw/include/mw/mmr/PruneList.h \
  libmw/include/mw/mmr/Segment.h \
  libmw/include/mw/models/block/Block.h \
  libmw/include/mw/models/block/BlockUndo.h \
  libmw/include/mw/models/block/Header.h \
  libmw/include/mw/models/crypto/BigInteger.h \
  libmw/include/mw/models/crypto/BlindingFactor.h \
  libmw/include/mw/models/crypto/Commitment.h \
  libmw/include/mw/models/crypto/Hash.h \
  libmw/include/mw/models/crypto/ProofData.h \
  libmw/include/mw/models/crypto/ProofMessage.h \
  libmw/include/mw/models/crypto/PublicKey.h \
  libmw/include/mw/models/crypto/RangeProof.h \
  libmw/include/mw/models/crypto/RewoundProof.h \
  libmw/include/mw/models/crypto/SecretKey.h \
  libmw/include/mw/models/crypto/Signature.h \
  libmw/include/mw/models/crypto/SignedMessage.h \
  libmw/include/mw/models/tx/Input.h \
  libmw/include/mw/models/tx/Kernel.h \
  libmw/include/mw/models/tx/Output.h \
  libmw/include/mw/models/tx/OutputMask.h \
  libmw/include/mw/models/tx/PegInCoin.h \
  libmw/include/mw/models/tx/PegOutCoin.h \
  libmw/include/mw/models/tx/Transaction.h \
  libmw/include/mw/models/tx/TxBody.h \
  libmw/include/mw/models/tx/UTXO.h \
  libmw/include/mw/models/wallet/Coin.h \
  libmw/include/mw/models/wallet/KeyChainPath.h \
  libmw/include/mw/models/wallet/Recipient.h \
  libmw/include/mw/models/wallet/StealthAddress.h \
  libmw/include/mw/node/BlockBuilder.h \
  libmw/include/mw/node/BlockValidator.h \
  libmw/include/mw/node/CoinsView.h \
  libmw/include/mw/util/BitUtil.h \
  libmw/include/mw/util/StringUtil.h \
  libmw/include/mw/util/VectorUtil.h \
  libmw/include/mw/wallet/Keychain.h \
  libmw/include/mw/wallet/TxBuilder.h \
  libmw/secp256k1-zkp-prefix.h \
  libmw/src/crypto/Context.h \
  libmw/src/crypto/ConversionUtil.h \
  libmw/src/crypto/secp256k1-zkp.h \
  libmw/src/db/common/DBEntry.h \
  libmw/src/db/common/DBTable.h \
  libmw/src/db/common/DBTransaction.h \
  libmw/src/db/common/Database.h \
  libmw/src/db/common/OrderedMultimap.h \
  libmw/src/db/common/SerializableVec.h \
  libmw/src/node/CoinActions.h \
  libmw/test/framework/include/test_framework/Deserializer.h \
  libmw/test/framework/include/test_framework/Miner.h \
  libmw/test/framework/include/test_framework/TestLeafSet.h \
  libmw/test/framework/include/test_framework/TestMWEB.h \
  libmw/test/framework/include/test_framework/TxBuilder.h \
  libmw/test/framework/include/test_framework/models/MinedBlock.h \
  libmw/test/framework/include/test_framework/models/Tx.h \
  libmw/test/framework/include/test_framework/models/TxInput.h \
  libmw/test/framework/include/test_framework/models/TxOutput.h
