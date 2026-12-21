# Vendored Argon2 (reference implementation)

| Field | Value |
| --- | --- |
| Upstream | https://github.com/P-H-C/phc-winner-argon2 |
| Commit | `f57e61e19229e23c4445b85494dbf7c07de721cb` (master, 2021-06-25) |
| Licence | CC0 1.0 OR Apache-2.0 (the file `LICENSE` is the upstream text). Blink takes Apache-2.0. |

Only the portable reference code is here (`src/ref.c`, no SSE `opt.c`), and only the files that
Argon2id needs. No upstream file is changed. The SHA-256 of each file, as it is in the commit:

```
25ed629feca91ca9d361441160c6fbc10318bb0fb3757555b418ed47b705b35b  include/argon2.h
b1289ec7134e8502e9113396fdac89402bf2575ee1b35e33fb7410f2fb63bb6d  src/argon2.c
7eb2f3faac14c532fb75f645f518686f3ef0db4c7b9849a1ffc73d262b596281  src/blake2/blake2b.c
196cd9adf0660474ea04cb686c122f3ca8c758445c5ff0806f438e6412ac8423  src/blake2/blake2.h
ec9884fe834c30eb362f0cef3432a43a5c496b0d6d1d637a5a590a45bec4d79c  src/blake2/blake2-impl.h
8d5fc886bbc0b55af10ac6f1e9a5995a4e8d4abace46642fb1832c84d38c3007  src/blake2/blamka-round-ref.h
d6ddc9e28c51d2c3b0d542c0c4678c4d9d788da048e4f557166030d0ef62618b  src/core.c
32f6ab8c0c313d9336d2731a001426b68d246bba5b362fabeaf593c333da7d37  src/core.h
7b9a0c019abc6fca7e6e0a9abd2f7b22a885f8831827cfbd4bfd4502dd9f7806  src/encoding.c
a4e0681ef4b0eb229a35760b603b7a32e9019cfe98c31732f747f087e5e39828  src/encoding.h
9ac347fd8dc737af69bbb93d56ac8b4ab5488152f606880c8d7fc4592e207647  src/ref.c
650e713fb584de2e6aeb307e64228f95cef733ea667faa0bb111960aaace30ef  src/thread.h
```

The files that are ours:

- `blink_argon2_glue.c`: the one entry point, `blink_argon2id_raw`, that
  `bootstrap/runtime_argon2.h` declares.
- `blink_argon2_rename.h`: gives each global symbol of the core the prefix `blink_vendor_`
  (forced with `-include`).
- `sources.txt`: the files that are built.

The core builds with `-DARGON2_NO_THREADS`: each lane runs in turn on the calling thread. Its
19 MiB work area comes from `malloc`, and the core wipes it and frees it before it returns; the
GC heap never holds it. `scripts/build_tls_engine.sh` builds the core into `libblink_tls.a`, with
the TLS engine, so a program that does not use `std.password` links none of it.

To bump the pin, copy the files from the new commit, update the table and the hashes, and
regenerate `blink_argon2_rename.h` from `nm -g --defined-only` of the objects.
CVE owner: Nick Humrich
