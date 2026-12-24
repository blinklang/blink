#ifndef BLINK_RUNTIME_ARGON2_H
#define BLINK_RUNTIME_ARGON2_H

#include <stddef.h>
#include <stdint.h>

/* Entry point of the vendored Argon2 core (bootstrap/vendor/argon2). It uses plain C types, so
 * this header needs no engine header. The body is in vendor/argon2/blink_argon2_glue.c, built
 * into libblink_tls.a by scripts/build_tls_engine.sh. The core takes its work memory from
 * malloc, wipes it and frees it before it returns; it never uses the GC heap.
 *
 * Writes the Argon2id hash (RFC 9106, version 0x13, no secret, no associated data) of
 * pwd[0..pwd_len) with salt[0..salt_len), `t` passes, `m_kib` KiB and `p` lanes to
 * out[0..out_len). 0 on success, else a negative Argon2 error code. */
int64_t blink_argon2id_raw(const uint8_t* pwd, int64_t pwd_len, const uint8_t* salt, int64_t salt_len,
                           int64_t t, int64_t m_kib, int64_t p, uint8_t* out, int64_t out_len);

#ifdef BLINK_RT_FN
/* As for TLS: a single-TU build must not emit a wrapper its program never calls, since the body
 * names the core and a program that does not use std.password links no core. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
#define BLINK_ARGON2_RT_FN
#else
#define BLINK_ARGON2_RT_FN static inline
#endif

/* The Argon2id hash as Bytes of out_len bytes; empty Bytes when the core fails: a refused input or no memory for its work area. */
BLINK_ARGON2_RT_FN blink_bytes* blink_pwdrt_argon2id(blink_bytes* pwd, blink_bytes* salt, int64_t t, int64_t m_kib, int64_t p, int64_t out_len);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_ARGON2_RT_FN blink_bytes* blink_pwdrt_argon2id(blink_bytes* pwd, blink_bytes* salt, int64_t t, int64_t m_kib, int64_t p, int64_t out_len) {
    blink_bytes* r = blink_bytes_new();
    if (out_len < 0) return r;
    int w = blink_foreign_wait_enter();
    uint8_t* buf = (uint8_t*)malloc((size_t)(out_len > 0 ? out_len : 1));
    if (buf == NULL) {
        blink_foreign_wait_exit(w);
        return r;
    }
    int64_t rc = blink_argon2id_raw(pwd->data, pwd->len, salt->data, salt->len, t, m_kib, p, buf, out_len);
    blink_foreign_wait_exit(w);
    if (rc == 0) {
        for (int64_t i = 0; i < out_len; i++) blink_bytes_push(r, (int64_t)buf[i]);
    }
    // A volatile pointer keeps the compiler from dropping the wipe before the free.
    volatile uint8_t* wipe = buf;
    for (int64_t i = 0; i < out_len; i++) wipe[i] = 0;
    free(buf);
    return r;
}
#endif
#endif /* BLINK_RT_FN */

#endif /* BLINK_RUNTIME_ARGON2_H */
