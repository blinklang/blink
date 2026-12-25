# TLS backend

This note describes the C library that gives Blink its TLS client. It is a build note. The
language spec does not name the library (`sections/` must stay free of it).

CVE owner: Nick Humrich

## Version and location

| Field | Value |
| --- | --- |
| Library | Mbed TLS |
| Version | 3.6.8 (the 3.6 LTS line) |
| Source in this repo | `bootstrap/vendor/mbedtls/` (`LICENSE`, `include/`, `library/`) |
| Pin record | `bootstrap/vendor/mbedtls/VENDORED.md` (version, URL, SHA-256 of the tarball) |
| Licence | Apache-2.0 OR GPL-2.0-or-later. Blink uses Apache-2.0. |

No upstream file is changed. The CMake files and the Makefile are removed. The files that are
ours:

- `blink_mbedtls_config.h`: the configuration, set with `MBEDTLS_CONFIG_FILE`.
- `blink_tls_glue.c`: the random source, the start-up call and the PEM checks.
- `sources.txt`: the library files that hold code under our configuration.
- `bootstrap/runtime_tls.h`: the C prototypes that the runtime exposes. It holds no engine type.

Each release archive carries `share/blink/libblink_tls.a` and `share/blink/LICENSE-mbedtls`.
The Apache-2.0 text must travel with every binary that holds the engine.

## Argon2

`libblink_tls.a` also holds the Argon2 reference core for `std.password`. The archive is already built per target, staged and linked, so the core needs no step of its own.

- Source in this repo: `bootstrap/vendor/argon2/` (`VENDORED.md` has the pin and the SHA-256 of each file).
- `blink_argon2_glue.c`: the one entry point, `blink_argon2id_raw`, which checks the ranges.
- `blink_argon2_rename.h`: renames each global symbol of the core to `blink_vendor_<name>`, so no program symbol can clash.
- `bootstrap/runtime_argon2.h`: the wrapper that the runtime calls.
- The core builds with `-DARGON2_NO_THREADS`. It allocates its work memory with `malloc`, wipes it and frees it before it returns.

The release archive also carries `share/blink/LICENSE-argon2` (CC0-1.0 or Apache-2.0).

## Configuration

`blink_mbedtls_config.h` turns on only what a client needs:

- TLS 1.2 and TLS 1.3, client only. The minimum version is TLS 1.2. There is no server, no
  DTLS and no `net_sockets` module. Blink does its own socket I/O.
- X.509 parse and verify, PEM, SNI and ALPN. The trust store loads from files (`FS_IO`).
- AES-GCM, ChaCha20-Poly1305, SHA-2, ECDHE, ECDSA (P-256, P-384, P-521), X25519 and RSA.
  There is no MD5 code and no CBC suite. RSA-PSS certificates parse.
- SHA-1 is on for X.509 only: roots in system bundles are still signed with it, and without the
  OIDs such a root does not parse. The default verify profile refuses a SHA-1 signature on a
  non-root certificate, and SHA-1 is not in the TLS signature list. A test holds this.
- Random bytes come from the OS and nowhere else (see the next section).

A file that holds no code under this configuration is not in `sources.txt`.

## Random bytes

The configuration sets `MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG` and `MBEDTLS_NO_PLATFORM_ENTROPY`. It
does not use the library entropy module or a DRBG. All random bytes come from
`mbedtls_psa_external_get_random` in `blink_tls_glue.c`:

- Linux: `getrandom(2)`, repeated until all bytes are read.
- macOS: `getentropy(3)`, 256 bytes at a time.

The client code of 3.6 still reads `conf->f_rng`, so a caller must set
`mbedtls_ssl_conf_rng(&conf, blink_tls_rng, NULL)`. `blink_tls_rng` takes the same OS bytes.

A failed read does not fall back to another source. `blink_tls_random_bytes` returns the errno
and the engine call that asked for the bytes fails. The call waits while the source is not ready
(`EAGAIN`). The spec rule (section 4.4.12) is a catchable panic with the text of the host. The
engine has no panic, and the runtime bodies must not call it, because `monolith.o` is one
object and would then need the engine at link time. So the caller of the engine (the TLS API
layer) takes the errno with `blink_tls_random_error_take()` and panics with
`tls: the OS entropy source failed: ` and the host text. A target with no known source does not
compile (`#error`).

A handshake against `openssl s_server` (TLS 1.2 and 1.3, SNI host check, ALPN `h2`) passed
with this configuration when the engine was vendored. The test suite has no network test; `tests/test_tls_connect_checks_the_server_and_moves_data.bl` uses a local server.

## How a program uses the engine

`lib/std/net_tls.bl` calls `blink_tlsrt_*` wrappers (`bootstrap/runtime_tls.h`), which call the
plain-C session API in `blink_tls_glue.c` (`blink_tls_open`, `read`, `write`, `close`, and the
rest). The wrappers are in `monolith.o`, so `libblink_std.a` refers to the engine. A program
that does not call `net.tls_connect` keeps none of those references after `--gc-sections`, so
its binary has no `mbedtls_` or `psa_` symbol and does not change in size.

`blink build` passes `libblink_tls.a` after `libblink_std.a`:

- Installed blink: `share/blink/libblink_tls.a` for the host, and
  `share/blink/tls/<os>-<arch>/libblink_tls.a` for `blink build -T`.
- Source tree: `scripts/stage_tls_engine.sh <dir>` builds the host archive into
  `build/native-cache/tls-host` and links it as `<dir>/libblink_tls.a`. `task build-cli`,
  `task regen` and `scripts/gen1.sh` run it for `build/` and `build/gen1/share/blink`, so the
  engine sits beside every `libblink_std.a` the compiler or a test reads. It also writes
  `<dir>/tls_engine_source`, the path of this tree.
- Cross build with no shipped engine: `blink build -T` for a target with no
  `tls/<os>-<arch>/` beside the stdlib archive runs `<tree>/scripts/build_tls_engine.sh` for
  that target (zig cc) where `ensure_target_archive` builds the stdlib archive, into
  `<tree>/build/native-cache/tls-<os>-<arch>`, and links it. The tree is the one in
  `tls_engine_source`. A release install has no such file and ships every engine. `task install`
  copies the host engine and each cross engine the tree has built, and writes the file.
- A link that fails on a `blink_tls_` symbol with no engine names the missing file.

The system trust store loads once per process. The first source that gives a certificate wins:
`SSL_CERT_FILE`, then `SSL_CERT_DIR`, then the OS paths. A variable that names a missing or empty
source falls through to the next one. A directory loads each file, hash-named links (`c_rehash`)
included, and a file reached by two names loads once (device and inode). When no source gives a
certificate, the `NoTrustRoots` message names each source with its state.

The connect resolves the host with `AF_UNSPEC` and tries each address under one deadline. A
client identity goes to the engine as PEM and is checked before the connect.

`scripts/build_tls_engine.sh` builds in a private directory beside the output and moves the
archive and its stamp in, so two builds into one cache directory do not break each other. The
stamp holds the contents of each vendored file, the runtime headers and the script, the compiler
line and `cc --version`; a change of any one gives a build. It does not hold the system headers.

## Tests

`tests/tls_fixture/server.c` is a small TLS server built from the vendored sources with its own
configuration (`scripts/build_tls_fixture.sh`). It does not change the shipped configuration.
The certificates in `tests/tls_fixture/certs/` come from `gen_certs.sh`.

## Bump to a new 3.6.x release

1. Read the release notes on `https://github.com/Mbed-TLS/mbedtls/releases`. Look for a change
   to a module we enable, and for a new security fix.
2. Download `mbedtls-<version>.tar.bz2` and its `sha256sum.txt` from the release. The SHA-256 of
   the tarball must match the release page and the `sha256sum.txt` file. Do not use a
   tarball whose hash you cannot match.
3. Replace `LICENSE`, `include/` and `library/` in `bootstrap/vendor/mbedtls/`. Remove
   `include/CMakeLists.txt`, `library/CMakeLists.txt` and `library/Makefile`.
4. Update `VENDORED.md` (version, URL, SHA-256) and the version in this note and in
   `tls_engine_parses_pem_and_verifies_host.c`.
5. Compile each `library/*.c` with the configuration for all four targets and rebuild
   `sources.txt`: it lists each file that has code on any target. For example `aesce.c` is empty
   on x86 and holds the ARM AES code, and `aes.c` calls it on aarch64. A file left out gives a
   link error only on the target that needs it, so build the archive for each target and check that
   no `mbedtls_` or `psa_` symbol is undefined without a definition in the archive (`llvm-nm`),
   or link a small program for aarch64 with `zig cc`.
6. Run `scripts/test_runtime_c.sh`, then `task ci`. For a release, build the four targets with
   `task build-binaries` and check that each `libblink_tls.a` builds.
7. Check that a hello-world program has no `mbedtls_`, `psa_` or `blink_tls` symbol (`nm`) and
   that its size did not grow.

## From 3.6 to 4.x

Upstream support for 3.6 ends on 28 March 2027. After that date no security fix comes for it,
so the move to 4.x must finish before then.

- 4.x splits the cryptography into a separate project, TF-PSA-Crypto. Mbed TLS 4.x keeps TLS
  and X.509 and uses TF-PSA-Crypto for all crypto. We will vendor both.
- The legacy crypto API is gone in 4.x: `mbedtls_md_*`, `mbedtls_cipher_*`, `mbedtls_pk_*`
  and similar calls give way to PSA. Our glue uses `psa_*` for random and start-up, so it
  changes little. Code that parses certificates changes where it touches `mbedtls_pk`.
- The configuration moves into two files (the TF-PSA-Crypto config and the Mbed TLS config), and
  many `MBEDTLS_*_C` options are replaced by `PSA_WANT_*` options. Rewrite
  `blink_mbedtls_config.h` from the 4.x defaults, and keep the same feature list as above.
- The entropy and DRBG modules are gone from the public API. `MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG`
  stays as the way to supply random bytes, and the hook may change its signature: check
  `crypto_extra.h`.
- TLS 1.2 and 1.3 stay. Some TLS 1.2 options (for example, CBC suites) go away.
- The build is per-file objects as now. Add the TF-PSA-Crypto source directory to
  `sources.txt` and to the include path in `scripts/build_tls_engine.sh`.
- Plan: vendor the 4.1.x LTS (or later) in a new commit, move the glue, run the same tests,
  and keep the 3.6 pin out of the release once the 4.x engine passes them.
