# slhdsa-c (vendored)

FIPS 205 SLH-DSA implementation by the slhdsa-c project (originally by Markku-Juhani O. Saarinen).

- Upstream: https://github.com/slh-dsa/slhdsa-c
- Commit: 2b111e076a3bf0b6041651cf8746acf5ade56cc7 (2025-06-15)
- Licence: Apache-2.0 OR ISC OR MIT (see LICENSE)

Only the files needed for the SHA-2 parameter sets are included (no SHAKE, no pre-hash variants).
Pepecoin uses SLH-DSA-SHA2-128s only, through `crypto/slhdsa.h`.

Local changes (keep them when updating the vendored code):

- `slh_dsa.c`: the unused `#include "test/my_dbg.h"` line was removed; the key generation and signing
  entry points wipe their `slh_var_t` working state before returning.
- `slh_sha2.c`: a `memcpy` whose source and destination can be the same pointer is skipped in that case
  (undefined behaviour otherwise).
- `sha2_256.c`: returns early for a zero-length input instead of calling `memcpy` with a null pointer.
- `plat_local.h`: refuses to build (`#error`) when the compiler does not define the byte-order macros,
  instead of silently taking the big-endian path; defines them as little-endian for MSVC.

Cross-checked against OpenSSL 3.6.5: deterministic signatures are byte-identical (see `src/test/slhdsa_tests.cpp`).
