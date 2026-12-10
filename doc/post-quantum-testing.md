# Testing the post-quantum upgrade

This guide is for people (and their software agents) who want to build this
branch, run its tests and try the upgrade by hand. What the upgrade does is
described in [post-quantum.md](post-quantum.md); what has and has not been
verified is in [post-quantum-status.md](post-quantum-status.md). Instructions
written for automated agents are in [../AGENTS.md](../AGENTS.md).

## 1. Status

- **Draft.** The code is a proposal. It has had no human audit of its
  consensus rules or its cryptography. All review so far was done by AI
  models (see the status document).
- **No mainnet or testnet heights.** On mainnet and testnet the three
  post-quantum heights are disabled (the largest possible integer). Nothing in
  this guide changes that. The upgrade can be exercised only on regtest (with
  command-line heights) and on the separate `pepetestpq` test network (with
  fixed heights).
- Test coins have no value. Never use mainnet wallets, keys or data
  directories for anything in this guide (see section 9).

All commands below were run from the top of the source tree on the code of
this branch, unless a section says otherwise. Durations are those measured on
the machines named; yours will differ.

## 2. Building

The build is the usual autotools build of the code base this project is based
on. Post-quantum support needs no extra library: SLH-DSA is part of the source
tree. A wallet build needs Berkeley DB 5.3 (with `--with-incompatible-bdb`)
and Boost; the versions used below are Boost 1.71 and BDB 5.3.28.

### 2.1 macOS (Apple Silicon, tested on macOS 26)

Dependencies used: Boost 1.71 (static) and BDB 5.3.28 in a private prefix
`$PREFIX`, and libevent and openssl@3 from Homebrew. Export the paths so that
configure finds them:

```bash
export BREW=disabled   # stops configure from adding another Homebrew OpenSSL
export BDB_CFLAGS="-I$PREFIX/include" BDB_LIBS="-L$PREFIX/lib -ldb_cxx-5.3"
export CPPFLAGS="-I$PREFIX/include -I/opt/homebrew/opt/libevent/include -I/opt/homebrew/opt/openssl@3/include"
export LDFLAGS="-L$PREFIX/lib -L/opt/homebrew/opt/libevent/lib -L/opt/homebrew/opt/openssl@3/lib"
export PKG_CONFIG_PATH="/opt/homebrew/opt/libevent/lib/pkgconfig:/opt/homebrew/opt/openssl@3/lib/pkgconfig"

./autogen.sh
./configure --without-gui --without-miniupnpc --enable-wallet --with-incompatible-bdb \
  --disable-bench --disable-zmq --enable-tests \
  --with-boost=$PREFIX --with-boost-libdir=$PREFIX/lib \
  'CXXFLAGS=-O2 -g0 -Wno-deprecated-declarations'
make -C src -j8 pepecoind pepecoin-cli pepecoin-tx pepecoin-wallet test/test_dogecoin
```

With the graphical wallet and the benchmarks (Qt 5 from Homebrew, `qt@5`):

```bash
PKG_CONFIG_PATH=/opt/homebrew/opt/qt@5/lib/pkgconfig:$PKG_CONFIG_PATH \
./configure --with-gui=qt5 --with-qrencode=no --without-miniupnpc --enable-wallet \
  --with-incompatible-bdb --enable-bench --disable-zmq --enable-tests \
  --with-boost=$PREFIX --with-boost-libdir=$PREFIX/lib \
  'CXXFLAGS=-O2 -g0 -Wno-deprecated-declarations'
make -j10
```

With AddressSanitizer and UndefinedBehaviorSanitizer (a separate build tree):
add `--with-sanitizers=address,undefined` and use
`CXXFLAGS='-O1 -g -fno-omit-frame-pointer'`. Run the tests with
`ASAN_OPTIONS=detect_container_overflow=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`.

### 2.2 Linux (tested on Ubuntu 26.04.1, GCC 15.2, Python 3.14)

The test machine had no development packages installed, so Boost, BDB and
fmt were built from source into a prefix `$P`. With distribution packages
(`libboost-*-dev`, `libevent-dev`, a BDB 5.3 build) the configure line is the
same without the prefix options; that variant was not tested.

```bash
# Berkeley DB 5.3.28.NC: rename a function that clashes with a GCC builtin
cd db-5.3.28.NC
sed -i 's/__atomic_compare_exchange/__atomic_compare_exchange_db/g' src/dbinc/atomic.h
cd build_unix
CFLAGS="-O2 -fPIC -std=gnu17 -Wno-implicit-function-declaration -Wno-int-conversion -Wno-incompatible-pointer-types" \
  ../dist/configure --enable-cxx --disable-shared --disable-replication --with-pic --prefix=$P
make libdb_cxx-5.3.a libdb-5.3.a && make install_lib install_include

# Boost 1.71
cd boost_1_71_0
./bootstrap.sh --with-libraries=system,filesystem,thread,chrono,test,program_options
./b2 link=static runtime-link=shared threading=multi variant=release cxxflags="-fPIC -std=c++14" --prefix=$P install
```

Then, in the source tree:

```bash
./autogen.sh
./configure --without-gui --without-miniupnpc --enable-wallet --with-incompatible-bdb \
  --disable-bench --disable-zmq --enable-tests --with-boost=$P --with-boost-libdir=$P/lib \
  BDB_CFLAGS="-I$P/include" BDB_LIBS="-L$P/lib -ldb_cxx-5.3" CPPFLAGS="-I$P/include" \
  LDFLAGS="-L$P/lib -static-libstdc++ -static-libgcc" CXXFLAGS="-O1 -g0"
make -C src -j"$(nproc)" pepecoind pepecoin-cli pepecoin-tx pepecoin-wallet test/test_dogecoin
```

To also test descriptor wallets, configure with SQLite (`--with-sqlite=yes`,
and `SQLITE_CFLAGS`/`SQLITE_LIBS` if it is not found on its own). The
descriptor variants of the functional tests are skipped without it.

### 2.3 Windows (cross-build on Linux, tested with MinGW-w64 GCC 13 and wine 10.0)

Packages: `g++-mingw-w64-x86-64-posix binutils-mingw-w64-x86-64 nsis wine64`
(select the POSIX thread model of MinGW if your distribution asks).

```bash
make -C depends HOST=x86_64-w64-mingw32 NO_QT=1 NO_ZMQ=1 NO_UPNP=1 \
  FALLBACK_DOWNLOAD_PATH=https://bitcoincore.org/depends-sources -j3
./autogen.sh
CONFIG_SITE=$PWD/depends/x86_64-w64-mingw32/share/config.site \
  ./configure --prefix=/ --disable-bench --enable-tests --without-gui --disable-zmq --without-miniupnpc
make -C src -j3 pepecoind.exe pepecoin-cli.exe pepecoin-tx.exe pepecoin-wallet.exe test/test_dogecoin.exe
```

The depends step took about 6 minutes on a 4-core machine. The GUI was not
built for Windows (`NO_QT=1`); see the status document.

Run the unit tests under wine from `src/`:

```bash
export WINEPREFIX=$HOME/.wine-pq WINEDEBUG=-all
wine64 wineboot -i
cd src && wine64 test/test_dogecoin.exe --run_test=p2mr_tests --log_level=test_suite --report_level=short
```

### 2.4 Build pitfalls

- **depends downloads.** Some upstream download sites for the depends
  packages move or disappear. Pass
  `FALLBACK_DOWNLOAD_PATH=https://bitcoincore.org/depends-sources`, which
  holds the same files (their hashes are checked either way).
- **MinGW GCC 13 and `src/fs.cpp`.** Without `#include <limits>` in
  `src/fs.cpp` the Windows build fails with an error about
  `std::numeric_limits`. This branch has the include; add it if you build an
  older tree.
- **Run the unit tests from `src/`.** `pow_tests` reads its data relative to
  the current directory and fails elsewhere.
- **Unit tests leave files in `src/`.** The `wallet_tests` suite, run from
  `src/`, can leave `wallet.dat`, `database/` and `.walletlock` there. Delete
  them after the run; do not commit them.
- **Qt tests need a display.** Run them with `QT_QPA_PLATFORM=offscreen`
  on a machine without one (and on macOS from a terminal).
- **Ports.** The functional tests open ports from a range chosen with
  `--portseed`. If something else on the machine listens in that range,
  nodes fail to start. Pick another seed (any small integer); the runs below
  used 61, 71 and 37.

## 3. Unit tests

Run all of them from `src/` (about 70 seconds on an Apple M2 Ultra):

```bash
cd src && ./test/test_dogecoin --log_level=test_suite
```

Expected: `Running 496 test cases...`, exit code 0, every case
passed (the last run reported 7,346,589 assertions). One warning about
`script_assets_test` being skipped is expected: it needs
`DIR_UNIT_TEST_DATA`, which is not set.

The post-quantum suites:

| Suite | What it covers |
|---|---|
| `slhdsa_tests` | SLH-DSA-SHA2-128s key generation, signing and verification, malformed input |
| `slhdsa_acvp_tests` | NIST ACVP known-answer vectors for SLH-DSA-SHA2-128s (FIPS 205) |
| `p2mr_tests` | P2MR scripts, the leaf and tree hashes, signature hash, script verification flags |
| `p2mr_wallet_tests` | signing P2MR inputs in the wallet, size and fee estimates |
| `validation_pq_tests` | block and transaction rules at each stage, the guard window, the schedule checks |
| `pq_wallet_tests` | post-quantum key storage, encryption, export/import, the rescan record |

Run only those (41 seconds on the M2 Ultra while another job used all its
CPUs; the suites run one after another):

```bash
cd src && ./test/test_dogecoin --run_test=p2mr_tests,p2mr_wallet_tests,slhdsa_tests,slhdsa_acvp_tests,validation_pq_tests,pq_wallet_tests --report_level=short
```

Expected:

```
Test module "Bitcoin Core Test Suite" has passed with:
  32 test cases out of 32 passed
  1794 assertions out of 1794 passed
```

The Qt test suites (graphical build only), from `src/`:

```bash
QT_QPA_PLATFORM=offscreen ./qt/test/test_dogecoin-qt
```

Expected: 6 suites, 18 tests, all passed.

## 4. Functional tests

Python 3 is needed. The post-quantum tests, with the two existing tests that
touch the same code most (run from the top of the tree, so that the shell
expands `test/functional/feature_pq_*.py`):

```bash
python3 test/functional/test_runner.py --jobs=3 --portseed=71 --timeout-factor=4 \
  test/functional/feature_pq_*.py "feature_pq_wallet.py --descriptors" "feature_pq_edge.py --descriptors" \
  "feature_pq_psbt.py --descriptors" "feature_pq_rescan.py --descriptors" \
  "feature_pq_getauxblock.py --descriptors" p2p_segwit.py rpc_signrawtransaction.py
```

Expected: 19 tests, all `✓ Passed`, then `ALL | ✓ Passed` and a
`Runtime:` line. The runtime was 320 s on the M2 Ultra and 670 s on the Linux
machine above (4 cores). The
`--descriptors` variants need a build with SQLite.

| Test | What it proves |
|---|---|
| `feature_pq_wallet.py` | The whole life cycle with the wallet: post-quantum addresses from activation, migration, spends, Phase A, the switch-off, frozen coins. |
| `feature_pq_edge.py` | Reorganisations across each stage boundary, the mempool at each boundary, damaged post-quantum wallet records, wallets without private keys. |
| `feature_pq_psbt.py` | PSBTs with post-quantum inputs, mixed with classical inputs and across two wallets. |
| `feature_pq_rawsign.py` | `signrawtransactionwithkey` and `combinerawtransaction` keep the post-quantum witness and judge completeness by the next block's rules. |
| `feature_pq_change.py` | Post-quantum change addresses are used up only by transactions that pay change. |
| `feature_pq_resend.py` | Pending wallet transactions return to the mempool right after a stage boundary empties it. |
| `feature_pq_rescan.py` | A locked wallet that cannot follow its post-quantum addresses records that it needs a rescan, and only a proper rescan clears it. |
| `feature_pq_getauxblock.py` | `getauxblock` payouts per stage, one payout address per wallet instance, locked pool wallets. |
| `feature_pq_upgrade.py` | A node that learns the rules after they started to apply refuses to start until `-reindex`. |
| `feature_pq_rules_marker.py` | The block database marker that records which schedule a node enforced. |
| `feature_pq_pepecoin_policy.py` | Post-quantum payments and spends under Pepecoin's own fee and dust defaults. |
| `feature_pq_pepetestpq.py` | The `pepetestpq` network: fixed schedule, overrides ignored, address formats, two nodes merge-mining and syncing. |

The full functional suite:

```bash
python3 test/functional/test_runner.py --jobs=4 --portseed=61 --timeout-factor=2
```

Expected (macOS, M2 Ultra): 206 passed, 4 skipped, 0 failed,
runtime 1,348 s. The four skipped tests are `interface_zmq.py` (built
without ZMQ) and the three `rpc_bind.py` variants (they need special network
setup). A test that fails because a node "failed to start" or because a port
is in use is usually an environment problem: re-run that test alone, with
another `--portseed` (section 8).

## 5. Regtest walkthrough

This walkthrough runs one regtest node in a throwaway directory and goes
through all three stages in about a minute and a half (67 and 76 s on the
M2 Ultra). Run the blocks in order in **one
bash shell** from the top of the built source tree: later blocks use
variables set by earlier ones. Python 3 is used to read JSON. The ports
19644/19645 are arbitrary; change them if they are in use.

The schedule: activation at 300, Phase A at 320 (`-pqphaseadelay=20`), the
switch-off at 340 (`-pqecoffdelay=40`). Such short windows are allowed only on
regtest; the node logs a warning that mainnet would refuse them.

### 5.1 Start a node and create a wallet

```bash
export PATH="$PWD/src:$PATH"
D=$(mktemp -d)
pepecoind -regtest -datadir="$D" -port=19644 -rpcport=19645 \
  -pqheight=300 -pqphaseadelay=20 -pqecoffdelay=40 -fallbackfee=0.01 -daemon
cli() { pepecoin-cli -regtest -datadir="$D" -rpcport=19645 "$@"; }
cli -rpcwait getblockcount
cli createwallet alice
```

Expected: `0`, then a JSON object with `"name": "alice"`.

### 5.2 Before activation

```bash
cli -rpcwallet=alice getnewaddress "" p2mr
A=$(cli -rpcwallet=alice getnewaddress)
echo "$A"
cli generatetoaddress 299 "$A" > /dev/null
cli getblockcount
cli -rpcwallet=alice getbalances
```

Expected: the first command is refused:

```
error code: -4
error message:
Post-quantum (P2MR) addresses are not available before the post-quantum upgrade activates: until then anyone could spend coins sent to one.
```

`$A` is a classical address (it starts with `m` or `n` on regtest). The
height is `299`. `getbalances` shows the new fields; all coins are classical:

```
"classical": 112000000.00000000,
"classical_immature": 82500000.00000000,
"frozen": 0.00000000,
"classical_switchoff_height": 340,
"classical_blocks_left": 40
```

### 5.3 Activation: a post-quantum address

The next block (300) is the activation block, so the wallet now hands out
post-quantum addresses. The first one takes several seconds: the wallet
derives its post-quantum keys (100 ahead by default, `-pqkeypool`).

```bash
Q1=$(cli -rpcwallet=alice getnewaddress)
echo "$Q1"
cli -rpcwallet=alice getwalletinfo | grep pq_
cli getblockchaininfo | python3 -c 'import json,sys; f=json.load(sys.stdin)["softforks"]; [print(k, f[k]["height"], f[k]["active"]) for k in ("pq","pq_phase_a","pq_ec_off")]'
```

Expected: an address starting with `rpep1z`, `"pq_keys": true`, and

```
pq 300 True
pq_phase_a 320 False
pq_ec_off 340 False
```

(`active` refers to the next block, so `pq` already reads `True` at 299.)

**Back up now.** From this moment the wallet holds a post-quantum secret
that is not derived from its HD seed; older backups do not cover it.

### 5.4 Receive and spend post-quantum coins

A second wallet, `bob`, receives post-quantum coins and spends them, so the
spend has a post-quantum input:

```bash
cli generatetoaddress 1 "$A" > /dev/null
cli createwallet bob > /dev/null
B1=$(cli -rpcwallet=bob getnewaddress)
cli -rpcwallet=alice sendtoaddress "$B1" 500
cli generatetoaddress 1 "$A" > /dev/null
cli -rpcwallet=bob getbalances
Q2=$(cli -rpcwallet=alice getnewaddress)
T=$(cli -rpcwallet=bob sendtoaddress "$Q2" 100)
cli getrawtransaction "$T" 1 | python3 -c 'import json,sys; t=json.load(sys.stdin); print(t["vsize"], [len(w)//2 for w in t["vin"][0]["txinwitness"]], [o["scriptPubKey"]["type"] for o in t["vout"]])'
```

Expected: bob's `trusted` is `500.00000000` and his `classical` is `0`. The
last line shows the spend: about 2,120 virtual bytes, a witness of a
7,856-byte signature, the 33-byte leaf script and a 33-byte control block,
and two post-quantum outputs (payment and change):

```
2120 [7856, 33, 33] ['witness_v2_p2mr', 'witness_v2_p2mr']
```

### 5.5 Migrate classical coins

Move every mature classical coin to a post-quantum address of the same wallet
(the fee is taken from the amount):

```bash
cli generatetoaddress 1 "$A" > /dev/null
Q3=$(cli -rpcwallet=alice getnewaddress)
AMT=$(cli -rpcwallet=alice getbalances | python3 -c 'import json,sys,decimal; m=json.load(sys.stdin,parse_float=decimal.Decimal)["mine"]; print(m["classical"]-m["classical_immature"])')
echo "$AMT"
M1=$(cli -rpcwallet=alice sendtoaddress "$Q3" "$AMT" "" "" true)
cli getrawtransaction "$M1" 1 | python3 -c 'import json,sys; t=json.load(sys.stdin); print(len(t["vin"]), [o["scriptPubKey"]["type"] for o in t["vout"]])'
```

Expected: `30500000.00000000`, then `61 ['witness_v2_p2mr']` (61 classical
inputs, one post-quantum output).

### 5.6 Phase A: classical outputs are refused

Mine up to the block before Phase A and try to pay a classical address:

```bash
cli generatetoaddress 17 "$A" > /dev/null
cli getblockcount
cli -rpcwallet=alice sendtoaddress "$A" 10
cli generatetoaddress 1 "$A"
```

Expected: `319`, then two refusals. The wallet refuses the payment:

```
error code: -6
error message:
Since the post-quantum upgrade, payments can only be sent to post-quantum (P2MR) addresses
```

and a block whose coinbase pays the classical address `$A` is invalid
(`pq-output-not-p2mr`):

```
error code: -1
error message:
CreateNewBlock: TestBlockValidity failed: pq-output-not-p2mr, transaction ... violates the post-quantum rules
```

From now on mine to a post-quantum address. Classical coins can still be
spent, but only to post-quantum addresses: migrate the coins that matured
since 5.5.

```bash
P=$(cli -rpcwallet=alice getnewaddress)
cli generatetoaddress 1 "$P" > /dev/null
AMT=$(cli -rpcwallet=alice getbalances | python3 -c 'import json,sys,decimal; m=json.load(sys.stdin,parse_float=decimal.Decimal)["mine"]; print(m["classical"]-m["classical_immature"])')
echo "$AMT"
cli -rpcwallet=alice sendtoaddress "$(cli -rpcwallet=alice getnewaddress)" "$AMT" "" "" true
cli generatetoaddress 1 "$P" > /dev/null
cli -rpcwallet=alice getbalances
```

Expected: the amount is the classical coins that matured since 5.5
(`9000000.00000000`), then a transaction id. In the final `getbalances`,
`classical` (`74500000.11383000`) is almost all `classical_immature`
(`74000000.11383000`): newly mined coins that cannot be moved yet, plus one
coinbase that matured in the last block.

### 5.7 The switch-off freezes classical coins

```bash
cli generatetoaddress 18 "$P" > /dev/null
cli getblockcount
cli -rpcwallet=alice getbalances
```

Expected: height `339`. Because the next block is the switch-off block,
`frozen` now holds every classical coin left (`74500000.11383000`),
`classical` is `0` and `classical_blocks_left` is `0`. Most of them are the
coinbases of the blocks just before Phase A: with this short regtest
schedule they cannot mature in time, which is exactly what the mainnet
minimum (maturity plus 1,440 blocks between Phase A and the switch-off)
prevents. The rest matured but were not migrated. Post-quantum
coins keep working:

```bash
cli generatetoaddress 1 "$P" > /dev/null
cli -rpcwallet=alice sendtoaddress "$(cli -rpcwallet=alice getnewaddress)" 1000
```

Expected: a transaction id.

### 5.8 Back up and restore the post-quantum secret

```bash
cli -rpcwallet=bob exportpqsecret > "$D/bob-pq.json"
set -- $(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["secret"], d["next_receive"], d["next_change"], d["fingerprint"])' "$D/bob-pq.json")
cli createwallet bob2 false true > /dev/null
echo "next_receive $2 next_change $3 fingerprint $4"
cli -rpcwallet=bob2 importpqsecret "$1" "$2" "$3" "$4"
cli -rpcwallet=bob getbalance
cli -rpcwallet=bob2 getbalance
cli -rpcwallet=bob2 getwalletinfo | grep pq_
```

Expected: `next_receive 1 next_change 1` (bob handed out one receive address
and one change address) and an eight-digit hex fingerprint; the import prints
nothing; both balances are `399.97880000` (500 received, 100 sent, 0.0212
fee); bob2 reports `"pq_keys": true`. The second argument of
`createwallet` (`false`) keeps private keys enabled; the third (`true`) makes
the wallet blank. Keep the secret offline: anyone who has it can spend the
wallet's post-quantum coins.

### 5.9 Encrypted wallets

```bash
cli createwallet carol false false "test passphrase" > /dev/null
cli -rpcwallet=carol getnewaddress
cli -rpcwallet=carol walletpassphrase "test passphrase" 60
cli -rpcwallet=carol getnewaddress
cli -rpcwallet=carol walletlock
cli -rpcwallet=carol getnewaddress
```

Expected: the first `getnewaddress` is refused with `Error: unlock the
wallet first so that the post-quantum keys can be created.`; after unlocking
the wallet creates its keys and returns an address; locked again it still
returns addresses from the keys it stored.

### 5.10 Stop

```bash
cli stop
```

Remove `$D` when you are done (it holds only test data).

### 5.11 What to look at

| RPC | Fields |
|---|---|
| `getblockchaininfo` | `softforks.pq`, `softforks.pq_phase_a`, `softforks.pq_ec_off` (height, active for the next block) |
| `getbalances` | `mine.classical`, `classical_immature`, `frozen`, `classical_switchoff_height`, `classical_blocks_left` |
| `getwalletinfo` | `pq_keys`; and, only when a rescan is needed, `pq_rescan_needed`, `pq_rescan_from`, `pq_rescan_noticed_at` |
| `exportpqsecret` | `secret`, `next_receive`, `next_change`, `fingerprint` |
| `getblocktemplate` | `coinbase_p2mr_allowed`, `coinbase_p2mr_required`, `pq_phase_a_height` (needs a connected peer) |

### 5.12 The rescan rule (`pq_rescan_needed`)

Post-quantum keys are derived from the random secret, 100 ahead of the last
used address. A wallet can miss coins on addresses beyond its stored keys: a
locked wallet cannot derive more, and a restored backup knows only the
addresses handed out before it was made. When that can have happened, the
wallet records it in its file and `getwalletinfo` reports
`pq_rescan_needed: true`, `pq_rescan_from` (the activation height) and
`pq_rescan_noticed_at`; the wallet also warns every time it is loaded.

To clear it: unlock the wallet and run `rescanblockchain` from
`pq_rescan_from` or lower, with no stop height. Repeat until
`getwalletinfo` no longer reports it. A rescan clears the record only if it
completed, had no stop height, started at or below the activation height,
the wallet was unlocked and its key pool could be extended before the scan
started, and the wallet derived no post-quantum key while it ran. A rescan
during which a key was derived (an address found in use, or one handed out
meanwhile) records the need again from its start height. The cases are
tested in `feature_pq_rescan.py` and in `pq_wallet_tests`.

## 6. Other checks that were run

- Fuzzing of the post-quantum code (libFuzzer targets in `src/test/fuzz`):
  1 hour (10,536,685 runs) and 30 minutes (5,556,444 runs), no crash.
- Benchmarks (graphical build with `--enable-bench`):
  `src/bench/bench_dogecoin -filter='P2MR.*'`; verifying one post-quantum
  input took about 0.42 to 0.44 ms on the M2 Ultra.
- AddressSanitizer and UndefinedBehaviorSanitizer: all unit tests and the
  post-quantum functional tests, no report.

## 7. What to report, and how

Report results to the maintainers through the project's issue tracker (or the
channel they name), one report per run:

```
Commit:        (git rev-parse --short=9 HEAD)
Platform:      OS and version, CPU, compiler and version, Python version
Configure:     the exact configure line
What you ran:  the exact commands
Result:        counts (passed / failed / skipped) and the runtime lines
Failures:      test name, the last 50 lines of its log, and whether it
               failed again when re-run alone with another --portseed
Walkthrough:   the step (5.x or 10.x) and the output that differs from this guide
```

Useful logs: the functional test runner prints the temporary directory of a
failed test; each node's `debug.log` is in it. Do not attach wallet files,
`exportpqsecret` output or anything from a mainnet data directory.

## 8. Real failures and environment problems

| Symptom | Usually | What to do |
|---|---|---|
| A node "failed to start", or "Address already in use" | another program holds a port in the test range | re-run the test alone with another `--portseed` |
| `feature_config_args.py` fails | something listens on port 16000 | stop it or re-run on another machine |
| Timeouts on a loaded machine | too many parallel jobs | lower `--jobs`, raise `--timeout-factor` |
| `pow_tests` fails | unit tests not run from `src/` | run from `src/` |
| Descriptor variants skipped | built without SQLite | rebuild with `--with-sqlite=yes`, or accept the skip |
| `script_assets_test` warns and skips | `DIR_UNIT_TEST_DATA` is not set | expected |

A failure that repeats when the single test is re-run alone, on an idle
machine, with a fresh `--portseed`, is a real failure: report it.

## 9. Safety rules

- Never use a mainnet wallet, key, seed phrase or data directory for testing.
  Use a new, separate data directory (`-datadir`) for every run.
- Never import a mainnet key or a mainnet `exportpqsecret` output into a test
  wallet, and never import test secrets into a mainnet wallet.
- Test coins (regtest, `pepetestpq`) have no value. Do not sell, buy or trade
  them, and do not trust anyone who offers to.
- Keep test nodes bound to 127.0.0.1 unless you intend to run a public test
  node, and then open only the P2P port, never the RPC port.
- The code is a draft. Do not run it on mainnet with real coins.

## 10. The pepetestpq network

`-chain=pepetestpq` is a separate test network with the whole schedule fixed:

| | |
|---|---|
| Message start | `fa c2 9e 51` |
| P2P / RPC / onion ports | 44984 / 44985 / 44986 |
| Data directory | `pepetestpq/` |
| Genesis | `c1d5bb32bda438a3b8c51616f117ba7cbc0384a8a73e0f45574638b95326e85b` (2026-12-01 00:00 UTC) |
| SegWit, CSV, BIP65, BIP66 | from block 1 |
| `pq` / `pq_phase_a` / `pq_ec_off` | 300 / 400 / 2080 |
| Guard window | blocks 0 to 299 (no P2MR output may exist before activation) |
| Coinbase maturity | 240 |
| Difficulty | DigiShield, one-minute blocks, limit `0x1f00ffff` |
| Merge mining | AuxPoW chain ID 0x5051 (20561, not mainnet's 63) from block 1; plain blocks also accepted |
| Relay policy | mainnet's (`-acceptnonstdtxn` off) |

The regtest options (`-pqheight` and the others) are ignored on this network.

**There is no permanent seed node or pool.** The network was run in public
once, from 8 to 10 December 2026 (section 10.4); that chain ended at block
2307 and its seed node is shut down. To try the network, run your own nodes
and connect them with `-connect` or `-addnode`.

### 10.1 Two private nodes

On one machine, bound to 127.0.0.1 only, each with a new data directory:

```bash
A=$(mktemp -d); B=$(mktemp -d)
src/pepecoind -chain=pepetestpq -datadir="$A" -port=44984 -rpcport=44985 \
  -bind=127.0.0.1 -rpcbind=127.0.0.1 -rpcallowip=127.0.0.1 -connect=127.0.0.1:45984 \
  -dnsseed=0 -discover=0 -listenonion=0 -maxtipage=100000000 -daemon
src/pepecoind -chain=pepetestpq -datadir="$B" -port=45984 -rpcport=45985 \
  -bind=127.0.0.1 -rpcbind=127.0.0.1 -rpcallowip=127.0.0.1 -connect=127.0.0.1:44984 \
  -dnsseed=0 -discover=0 -listenonion=0 -maxtipage=100000000 -daemon
ca() { src/pepecoin-cli -chain=pepetestpq -datadir="$A" -rpcport=44985 "$@"; }
cb() { src/pepecoin-cli -chain=pepetestpq -datadir="$B" -rpcport=45985 "$@"; }
ca -rpcwait createwallet w > /dev/null
cb -rpcwait getblockhash 0
sleep 5; ca getconnectioncount
ca generatetoaddress 1 "$(ca -rpcwallet=w getnewaddress)" > /dev/null
sleep 2; cb getblockcount
ca stop; cb stop
```

Expected: the genesis hash `c1d5bb32…e85b`, `2` connections (each node
connects to the other, so A has one outbound and one inbound), and node B at
height `1`: node A mined a block at the network's difficulty and B accepted
it. Remove `$A` and `$B` afterwards.

While the tip is more than 24 hours old (the genesis block is from 2026-12-01)
nodes consider themselves in initial block download and `getauxblock` refuses
to work. `-maxtipage` (seconds) avoids that, as does mining one block with
`generatetoaddress`.

### 10.2 Mining through the stages: `contrib/pepetestpq/proof.py`

The script used to check the network runs two such nodes and mines from
genesis to past the switch-off (about 2,090 blocks), at the network's real
difficulty, by merge mining (`createauxblock` / `submitauxblock`, chain ID
0x5051). Blocks are spaced 60 seconds apart with `setmocktime`, so DigiShield
keeps the difficulty at the network's limit. Along the way it checks every
stage with the wallet (encrypted pool wallet mined to with `getauxblock`
while locked, migration, Phase A refusals, frozen coins, backup and
restore, `-reindex` across the boundaries); 72 checks in total.

```bash
mkdir -p /tmp/pqproof
c++ -O3 -std=c++17 -Isrc contrib/pepetestpq/grind.cpp src/support/cleanse.cpp \
  src/crypto/libbitcoin_crypto_base.a -o /tmp/pqproof/grind
python3 contrib/pepetestpq/proof.py /tmp/pqproof
```

`grind` searches the scrypt parent header with the node's own scrypt code,
one thread per CPU. The script prints each check and ends with
`72 checks, 72 passed`; the full log is `/tmp/pqproof/transcript.txt` and
the node logs are in `/tmp/pqproof/nodeA` and `/tmp/pqproof/nodeB`. It took 27 and 33
minutes in two runs on an M2 Ultra. It uses ports 44984/44985 and 45984/45985 on
127.0.0.1 and an RPC user and password of `t`, so run it only on a machine
whose local users you trust; it deletes and recreates the two node
directories in the work directory on every run.

### 10.3 Notes for pools (merge mining)

- `getauxblock` (with the node's wallet) and `createauxblock <address>` work
  as before on every block, with these payout rules:
  - before activation (below 300): the payout is classical;
    `createauxblock` refuses a post-quantum address (an output that anyone
    could spend before activation);
  - from activation (300) to Phase A: `getauxblock` pays a post-quantum
    address of the wallet; `createauxblock` accepts either kind;
  - from Phase A (400): the payout must be post-quantum; `createauxblock`
    refuses a classical address and a block paying one is invalid
    (`pq-output-not-p2mr`).
- A pool wallet that stays locked: unlock it once **before activation** and
  run `keypoolrefill`. That creates the post-quantum keys, so `getauxblock`
  can pay them while the wallet is locked. Without it, `getauxblock` keeps
  paying classical keys from activation (with a warning in the log) and fails
  from Phase A. Back up the wallet file after the keys are created.
- Each block found uses one payout address. When a locked wallet runs out of
  keys, `getauxblock` keeps paying the last address (with a warning) until the
  node restarts; then it stops with an error until the wallet is unlocked.
- **Join from the start, not in the middle.** The network keeps mainnet's
  difficulty rule (DigiShield): it starts at the limit and becomes at most
  about 13% harder per block when blocks come fast. A merge-mining pool brings
  far more hashrate than the network has: with Litecoin-scale scrypt hashrate
  (about 2^40 times the limit) it takes about 220 blocks for the difficulty to
  catch up, and the pool mines them in minutes. A pool that joins at block 1
  is matched before activation (300); a pool that joins later, or a second
  pool that adds much more hashrate, can mine straight through activation and
  Phase A before anyone can test them. Agree on the start with the other
  miners, and have the pool stay until the rehearsal ends: when it leaves at a
  high difficulty, the next block waits for comparable hashrate.
- `createauxblock` refusing the payout address is the signal of a stage
  change: switch the payout to a post-quantum address when it refuses a
  classical one (Phase A), instead of watching heights.
- **Payout tests.** Coinbase maturity is 240 blocks, so a coinbase from
  activation (300) only matures at block 540, after Phase A. To test
  post-quantum payouts between the stages, use P2MR coins received in an
  ordinary transaction.
- To sign payouts from P2MR outputs with your own code, follow
  [p2mr-signing.md](p2mr-signing.md) and its test vectors.
- The parent chain's coinbase is not affected.
- **The share rate sets the pace.** Each share the pool receives gives at
  most one block here, so with a high share difficulty and little hashrate
  blocks come at the share rate, whatever this network's difficulty is
  (section 10.4 has the figures of the first run).
- **Ask for work at least once a minute.** `createauxblock` and `getauxblock`
  replace a template after 60 seconds, so that the block time follows the
  clock. A replaced template can still be submitted while the tip is the
  same.
- **Keep the hashrate until the end, or expect pauses.** There is no
  minimum-difficulty rule: when hashrate leaves, the next block waits for it,
  and DigiShield then eases the difficulty only step by step.
- **A new test network needs its own chain ID.** A pool merge-mines several
  chains in one tree and tells them apart by the chain ID, so it must differ
  from the ID of every chain the pool may mine next to it, and avoid the
  values that parent chains use in the high bits of their block version
  (Litecoin and DigiByte: 0x2000 to 0x3FFF). This network first had
  mainnet's 63; the pool operator saw the clash before the run.

### 10.4 The first public run (8 to 10 December 2026)

An independent pool merge-mined the network from block 1 to block 2307 with
the build `c5b8fc4a3`. The pool operator ran the seed node, the pool and two
nodes; one more node only observed. What was seen:

| | |
|---|---|
| Stages | P2MR valid at 300, Phase A at 400, switch-off at 2080, each at its height on every node |
| Rejected blocks, and transactions before the switch-off | 0 |
| Chain tips | one at all times |
| Phase A | `createauxblock` refused the classical payout (error -8) for block 400; the pool changed to its P2MR payout without losing a block |
| Offline signing | six transactions built and signed by the pool operator's own Go code from [p2mr-signing.md](p2mr-signing.md): classical coinbases moved to P2MR (3, 167, 114 and 114 inputs) and P2MR to P2MR spends with 1 and 2 inputs (2,120 and 4,143 vB). All were accepted; the witnesses had the documented layout (7,856, 33 and 33 bytes) |
| Switch-off | a correctly signed ECDSA spend of the block 399 coinbase was refused by three nodes: `mandatory-script-verify-flag-failed (secp256k1 signatures are disabled (post-quantum upgrade); output is frozen)` |
| Time | block 1 to block 2080 in about 39 hours; 50 to 60 blocks an hour outside the pauses |

What it taught:

- **Pauses.** The chain stopped three times when rented hashrate left: 36
  minutes at block 508, 3 hours at block 1723 and 31 minutes at block 1741.
  This network has `fPowAllowMinDifficultyBlocks = false`, as mainnet. A
  testnet-style rule (a minimum-difficulty block allowed after about 20
  minutes without a block) would avoid the pauses; it is a consensus change
  for this network, to decide before the next public run, and never for
  mainnet.
- **Share difficulty.** At about 700 kH/s, share difficulty 4096 gave a block
  every 8 to 19 minutes; after the pool lowered it to 512 (around block 13)
  blocks came about once a minute.
- **Block times.** Block 1 carried a time 20 hours before it was found and
  block 2 a time 19 minutes before: the node handed out the same template
  until the mempool changed. Templates are now replaced after 60 seconds.
- **Fees.** A sweep of 167 classical coinbases (24.7 kvB) paid 0.004 PEP per
  kvB: above the relay minimum (0.001) and below what block templates take
  by default (0.01, `-blockmintxfee`). It waited in the mempool until it was
  mined.
- **Signing and verifying, per input.** The pool operator's Go code: 25 to
  108 ms to sign on all cores (144 to 401 ms on one core), 0.15 to 0.40 ms to
  verify, on three machines (Ryzen 7 4700U, EPYC 4244P, Xeon E-2236). The
  node's code on an Apple M2 Ultra, one thread: 422 to 496 ms to sign, 0.44 ms
  to verify.
- **RPC.** The address of a P2MR output (`tpepq1z…`) is in the `addresses`
  array of `getblock` (verbosity 2), `getrawtransaction` and `decodescript`,
  as for every output type. There is no single `address` field.

Not covered by this run: more than one pool, a pool joining late, reorgs
across a stage, many wallets, exchanges and explorers.
