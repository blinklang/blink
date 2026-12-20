# Vendored Mbed TLS

| Field | Value |
| --- | --- |
| Version | 3.6.8 (3.6 LTS) |
| URL | https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2 |
| SHA-256 of the tarball | `bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b` |
| Licence | Apache-2.0 OR GPL-2.0-or-later (the file `LICENSE` is the upstream text). Blink takes Apache-2.0. |

`include/` and `library/` are the upstream directories with the two CMake files and the Makefile
removed. No upstream file is changed. The files that are ours:

- `blink_mbedtls_config.h`: the build configuration (set with `MBEDTLS_CONFIG_FILE`).
- `blink_tls_glue.c`: the random source, the start-up call and the checks that
  `bootstrap/runtime_tls.h` declares.
- `sources.txt`: the library files that hold code under our configuration. The other upstream
  files compile to nothing.

`scripts/build_tls_engine.sh` builds them. `docs/build/tls-backend.md` says how to bump the
version.
