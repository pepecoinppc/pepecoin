# slhdsa-c (vendored)

FIPS 205 SLH-DSA implementation by the slhdsa-c project (originally by Markku-Juhani O. Saarinen).

- Upstream: https://github.com/slh-dsa/slhdsa-c
- Commit: 2b111e076a3bf0b6041651cf8746acf5ade56cc7 (2025-06-15)
- Licence: Apache-2.0 OR ISC OR MIT (see LICENSE)

Only the files needed for the SHA-2 parameter sets are included (no SHAKE, no pre-hash variants).
Pepecoin uses SLH-DSA-SHA2-128s only, through `crypto/slhdsa.h`.

Local change: the unused `#include "test/my_dbg.h"` line was removed from `slh_dsa.c`. No other change.

Cross-checked against OpenSSL 3.6.5: deterministic signatures are byte-identical (see `src/test/slhdsa_tests.cpp`).
