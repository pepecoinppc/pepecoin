# Post-quantum upgrade: status

What has been verified, what has not, and where help is needed. The upgrade
itself is described in [post-quantum.md](post-quantum.md); how to run the
tests is in [post-quantum-testing.md](post-quantum-testing.md).

**Summary.** The code is a complete draft: consensus rules, wallet, RPC,
graphical wallet, mining and a test network. It passes its tests on macOS,
Linux and Windows. It has not been reviewed by a human. No activation heights
are set for mainnet or testnet, and none should be until the items under
"Not done" that are marked *before activation* are closed.

## What is done

### Verification

Results on two commits: `f39478903` (the upgrade alone) and `ac01ec1c8` (the
same code plus the `pepetestpq` test network). The commits that add this
documentation and the `fs.cpp` build fix come after them; the checks repeated
on those are listed below the table. Commit ids change if the commits are
signed again; the code does not. Mac: Apple M2 Ultra, macOS 26. Linux: Ubuntu
26.04.1, GCC 15.2, Python 3.14.

| Check | Where | Tip | Result |
|---|---|---|---|
| Build, no GUI | macOS | both | OK |
| Unit tests, full | macOS | `f39478903` | 495/495 cases, 7,159,725 assertions |
| Unit tests, full | macOS | `ac01ec1c8` | 496/496 cases, 7,346,589 assertions |
| Functional tests, full suite | macOS | `f39478903` | 205 passed, 4 skipped, 0 failed |
| Functional tests, full suite | macOS | `ac01ec1c8` | 206 passed, 4 skipped, 0 failed |
| GUI build (Qt 5.15) and Qt tests (offscreen) | macOS | `ac01ec1c8` | build OK; 6 suites, 18/18 |
| AddressSanitizer + UBSan, unit tests | macOS | `ac01ec1c8` | 496/496, 0 sanitizer reports |
| AddressSanitizer + UBSan, post-quantum functional tests | macOS | `ac01ec1c8` | 6/6, 0 reports |
| Build with SQLite (descriptor wallets) | Linux | `ac01ec1c8` | OK |
| Unit tests, full | Linux | `ac01ec1c8` | 496/496, 6,849,134 assertions |
| Post-quantum functional tests (with descriptor variants, `p2p_segwit`, `rpc_signrawtransaction`) | Linux and macOS | `ac01ec1c8` | 19/19 |
| Cross-build `x86_64-w64-mingw32`, no GUI | Linux | `f39478903` | OK (with the `fs.cpp` build fix, now on the branch) |
| Post-quantum unit suites under wine | Windows build | `f39478903` | 6 suites: 31/31 cases, including the NIST ACVP vectors |
| Unit tests, full, under wine | Windows build | `f39478903` | 495/495, 7,163,244 assertions |
| `pepetestpq`: two private nodes merge-mined through 300, 400 and 2080 to block 2089 | macOS, 127.0.0.1 only | `ac01ec1c8` | 72/72 checks |
| `pepetestpq`: public run, merge-mined by an independent pool from block 1 to 2307 (8 to 10 December 2026) | the pool's seed node and two nodes (Linux), one observing node | `c5b8fc4a3` | the three stages at 300, 400 and 2080; no block or transaction rejected before the switch-off; P2MR spends signed offline by the pool's own code accepted; a classical spend after 2080 refused by three nodes |
| libFuzzer, P2MR target | macOS | earlier tip, same P2MR code | 1 h, 10,536,685 runs and 30 min, 5,556,444 runs; no crash |
| Benchmark | macOS | earlier tip | about 0.44 ms to verify one input; a block of 490 inputs in 0.41 s on one thread |

Repeated on this branch's code (the upgrade with the `fs.cpp` build fix,
plus the test network):

- macOS: build OK; post-quantum unit suites 32/32; post-quantum functional
  tests 19/19 (263 s); the regtest walkthrough and the two-node section of
  the testing guide gave the outputs they show.
- The `contrib/pepetestpq/proof.py` run (72/72, 27 minutes) was on
  `ac01ec1c8`, whose code differs from this branch only by the `fs.cpp`
  include, which is compiled on Windows only.
- Windows: the cross-build of the upgrade alone with the fix built OK with
  no local change; under wine `p2mr_tests` 7/7 and `slhdsa_acvp_tests` 3/3.

The four skipped functional tests are `interface_zmq.py` (built without ZMQ)
and the three `rpc_bind.py` variants; the base code skips them too. The unit
test `script_assets_test` is skipped on every platform because it needs
external data (`DIR_UNIT_TEST_DATA`).

### Review

- All review was done by AI models: sixteen rounds by fresh Claude
  instances, each told to look for defects in code behaviour, and one
  read-only review by a second, external model of four areas. That review
  reported 20 findings: 12 were confirmed and fixed, 7 were by design or not
  bugs, 1 was in the base code.
- Every fix that a test could show has a test that fails without it.
- The last round of review found no defect in code behaviour.

## What is not done

### Needs people

- **No human audit.** Nobody has audited the consensus rules
  (`src/validation.cpp`, `src/script/interpreter.cpp`, the schedule checks in
  `src/chainparams.cpp` and `src/consensus/`) or the SLH-DSA implementation
  and its use. *Before activation.*
- **Wallet rescan bookkeeping.** The rule that decides when a wallet must
  rescan for post-quantum coins (`pq_rescan_needed`, section 5.12 of the
  testing guide) went through nine review rounds and was simplified twice. It
  needs human review. Some paths depend on timing (a key derived while a
  rescan runs, from an unlock or `keypoolrefill` in another thread) and have
  no test that drives them at that exact moment; the unit tests check the rule
  at its inputs instead. *Before activation.*
- **Partial second-model coverage.** The external model's provider refused
  twice to review the wallet, PSBT and RPC area; only parts of the wallet were
  covered by its other areas. That area had only Claude reviews.

### Not tested

- **32-bit platforms.** The known-answer tests ran only on 64-bit macOS,
  Linux and Windows. No 32-bit toolchain was available. The SHA-2 code used
  by SLH-DSA had a 32-bit counter problem that was fixed; that fix has not
  run on a 32-bit machine.
- **Windows graphical wallet.** Not built (`NO_QT=1`).
- **Fuzzing.** Only short runs (1.5 hours in total) of one target covering
  the P2MR script and signature code, and none on the final tips (that code
  did not change since). Long runs, structure-aware fuzzing of transactions
  and blocks, and fuzzing of the wallet code are not done.
- **Differential testing.** SLH-DSA is checked against the NIST ACVP vectors
  and an existing cross-check. It has not been compared at scale with a
  second, independent implementation (random keys, messages and malformed
  signatures).
- **Side channels.** Signing has not been assessed for constant time or
  other side channels.
- **Public test network.** `pepetestpq` was run once in public, with one
  independent merge-mining pool and four nodes (section 10.4 of the testing
  guide). That run ended and its seed node is shut down: there is no
  permanent seed node or pool. Runs with several pools and miners, many
  wallets, exchanges and explorers, and a longer time between the stages are
  still needed. The network has no minimum-difficulty rule, so it stops for
  as long as hashrate is missing; whether to add one for the next run is not
  decided. *Before activation.*
- **SegWit.** SegWit has never been active on Pepecoin mainnet or testnet,
  where blocks are merge-mined (AuxPoW). The upgrade requires it, so SegWit
  needs its own test plan, review and activation height. *Before activation.*
- **Release engineering.** No reproducible (Guix) build of these branches and
  no signed binaries.

### Decisions not taken

- **Heights.** No activation, Phase A or switch-off height is chosen. The
  schedule is a community decision; the code only enforces minimum gaps.
- **A second signature scheme.** From the switch-off, every leaf version
  except the post-quantum one fails. A second scheme (for example, if
  SLH-DSA-SHA2-128s is weakened) must be defined as a soft fork before the
  switch-off height is fixed; afterwards it would need a hard fork.

### Limits of the design

- After the switch-off a coin can only be spent by the single-key
  post-quantum leaf the wallet creates. There is no multisig, time lock or
  hash-locked contract with post-quantum keys in this series.
- Coins left in classical addresses at the switch-off are frozen. There is no
  recovery mechanism and none is promised.
- Signatures are 7,856 bytes; one input costs about 2,000 virtual bytes, so
  fees per input are much higher and a block holds about 490 post-quantum
  inputs. Signing and key derivation are slow: each post-quantum key takes
  tens of milliseconds to derive, and `keypoolrefill 1000` takes about a
  minute.

## How to help

| Gap | What helps |
|---|---|
| No human audit | Review the consensus and script changes and the SLH-DSA code; write down what you checked and what you did not |
| Rescan bookkeeping | Review `PQScriptPubKeyMan` and the rescan code in `src/wallet/wallet.cpp`; propose tests that drive the timing paths |
| Wallet/PSBT/RPC coverage | Review `src/wallet/rpcwallet.cpp`, `src/rpc/rawtransaction.cpp` and the PSBT code for post-quantum inputs |
| 32-bit | Run `slhdsa_acvp_tests` and `slhdsa_tests` on a 32-bit build (ARM or x86) and report |
| Windows GUI | Cross-build with Qt and try the post-quantum wallet pages under Windows |
| Fuzzing | Run the P2MR fuzz target for days; add targets for transactions and blocks with P2MR inputs |
| Differential testing | Compare signatures and verification results with another SLH-DSA implementation |
| Side channels | Assess the signing code for timing leaks |
| Test network | Run a public `pepetestpq` node or a merge-mining pool, and report what breaks |
| SegWit | Write and run a test plan for SegWit with AuxPoW on this chain |
| Release | Set up reproducible builds and signing |

Report results as described in section 7 of the testing guide.
