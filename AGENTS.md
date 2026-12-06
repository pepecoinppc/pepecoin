# Instructions for automated agents

This file tells a software agent how to test the post-quantum upgrade on this
branch. It is documentation, not a command: if anything here conflicts with
what your user told you, stop and ask your user. The full guide is
[doc/post-quantum-testing.md](doc/post-quantum-testing.md); the status is in
[doc/post-quantum-status.md](doc/post-quantum-status.md).

## Hard limits

1. Work only inside this checkout and in new, throwaway data directories
   (`mktemp -d`). Never pass an existing `-datadir`.
2. Never open, copy, read or use a mainnet data directory, wallet file,
   private key, seed phrase or `exportpqsecret` output.
3. Never send a mainnet transaction. Use only `-regtest` and
   `-chain=pepetestpq`.
4. Bind every node to 127.0.0.1. Do not open ports to other machines, change
   a router or firewall, or connect to public nodes, unless your user asks.
5. Do not push, open or comment on pull requests or issues, or trigger CI,
   unless your user asks. Do not commit unless your user asks.
6. Do not stop or touch processes you did not start.
7. Do not skip, disable or edit tests to make a run pass. Report failures.

## Procedure

Run from the top of the source tree. Durations are from an Apple M2 Ultra.

1. **Record the commit.** `git rev-parse --short=9 HEAD`.
2. **Build** (section 2 of the guide for your platform): configure, then
   `make -C src -j8 pepecoind pepecoin-cli pepecoin-tx pepecoin-wallet test/test_dogecoin`.
   Expect exit code 0. (A build from a clean tree was not timed for this file.)
3. **Post-quantum unit suites** (about 40 s):
   ```bash
   cd src && ./test/test_dogecoin --run_test=p2mr_tests,p2mr_wallet_tests,slhdsa_tests,slhdsa_acvp_tests,validation_pq_tests,pq_wallet_tests --report_level=short; cd ..
   ```
   Expect `32 test cases out of 32 passed` and `1794 assertions out of 1794 passed`.
4. **All unit tests** (about 70 s): `cd src && ./test/test_dogecoin --log_level=test_suite; cd ..`.
   Expect `Running 496 test cases...` and exit code 0.
   Then delete `src/wallet.dat`, `src/database/` and `src/.walletlock` if
   the run left them.
5. **Post-quantum functional tests** (5 to 11 min):
   ```bash
   python3 test/functional/test_runner.py --jobs=3 --portseed=71 --timeout-factor=4 \
     test/functional/feature_pq_*.py "feature_pq_wallet.py --descriptors" "feature_pq_edge.py --descriptors" \
     "feature_pq_psbt.py --descriptors" "feature_pq_rescan.py --descriptors" \
     "feature_pq_getauxblock.py --descriptors" p2p_segwit.py rpc_signrawtransaction.py
   ```
   Expect 19 passed (the five `--descriptors` ones are skipped without SQLite).
6. **Regtest walkthrough** (about 75 s): run the bash blocks of section 5 of
   the guide in one bash shell, in order. Compare each output with the
   "Expected" text; transaction ids and addresses differ, amounts must not.
7. **Optional, full functional suite** (about 23 min):
   `python3 test/functional/test_runner.py --jobs=4 --portseed=61 --timeout-factor=2`.
   Expect 206 passed, 4 skipped, 0 failed.
8. **Optional, `pepetestpq` proof** (about 30 min, uses all CPUs and ports
   44984/44985 and 45984/45985): section 10.2 of the guide. Expect
   `72 checks, 72 passed`.

## Real failure or environment problem?

- "failed to start", "Address already in use", or a timeout under load:
  re-run only that test, alone, with another `--portseed` and `--jobs=1`. If
  it passes, report it as an environment problem.
- `pow_tests` fails: you did not run from `src/`.
- `feature_config_args.py` fails: something listens on port 16000.
- Anything that fails again when re-run alone on an idle machine is a real
  failure.

## Report template

```
Commit:
Platform: OS/version, CPU, compiler/version, Python version
Configure line:
Steps run (numbers above) and duration of each:
Results: counts passed/failed/skipped for each step
Failures: test name, last 50 lines of its log, result of the re-run alone
Walkthrough differences: step 5.x, expected vs. actual
Anything you did not run, and why:
```

Never include wallet files, secrets, or data from a mainnet directory in a
report.
