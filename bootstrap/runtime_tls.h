#ifndef BLINK_RUNTIME_TLS_H
#define BLINK_RUNTIME_TLS_H

#include <stddef.h>
#include <stdint.h>

/* Entry points of the TLS engine. They use plain C types only, so this header needs no engine
 * header and every runtime.h user can include it. The bodies are in
 * vendor/mbedtls/blink_tls_glue.c, built into libblink_tls.a by scripts/build_tls_engine.sh.
 * A program that calls none of them links none of the engine. */

/* Starts the engine. 0 on success, a negative engine error code otherwise. Safe to call from
 * many threads, and more than once. */
int64_t blink_tls_engine_init(void);

/* The engine version as text, such as "3.6.8". */
const char* blink_tls_engine_version(void);

/* Fills out[0..n) from the OS random source. Returns 0, or the errno of the failed read. It
 * waits while the source is not ready, and never takes bytes from another source. */
int64_t blink_tls_random_bytes(uint8_t* out, int64_t n);

/* The errno of the last failed random read on this thread (0 when there is none), cleared by
 * the call. A failed random read ends an engine call with an error code; the caller then
 * takes this errno and panics with "the OS entropy source failed: " and the host text. The
 * engine itself has no panic, and the runtime bodies must not call it (monolith.o would then
 * need the engine at link time). */
int64_t blink_tls_random_error_take(void);

/* The random callback that mbedtls_ssl_conf_rng wants (the TLS 1.2 and 1.3 client code reads it
 * even with PSA random). It takes the same OS bytes and has the same failure rule. 0 on success; on failure the error is set for blink_tls_random_error_take. */
int blink_tls_rng(void* ctx, unsigned char* out, size_t n);

/* Parses the first PEM certificate in pem[0..len) and reports one field:
 *   field 0: the X.509 version (1 to 3).
 *   field 1: the subject, as text, copied to out[0..cap) with a final NUL; the result is the
 *            text length, or -1 when cap is too small.
 * A negative engine error code is returned when the text is not a certificate. */
int64_t blink_tls_cert_pem_field(const char* pem, int64_t len, int64_t field, char* out, int64_t cap);

/* Checks the chain in chain_pem against the trust anchors in trust_pem for the host name.
 * 0 when the chain is good, a positive engine verify flag set when it is not, a negative engine
 * error code when a text does not parse. */
int64_t blink_tls_cert_pem_verify(const char* trust_pem, int64_t trust_len,
                                  const char* chain_pem, int64_t chain_len, const char* host);

/* ---- TLS client streams ----------------------------------------------------------------
 * A stream is a session in the engine archive. The runtime holds it in a slot, a box that
 * lives in the GC heap; close takes the session out, so every copy of a stream sees it. */
typedef struct {
    void* sess;
} blink_tls_slot;

/* The outcome of one call. stage 0 is success. Stages: 1 DNS failure, 2 connection refused,
 * 3 connect timeout, 4 handshake timeout, 5 TLS failure (kind is the TlsFailure index: 0
 * Untrusted, 1 Expired, 2 NameMismatch, 3 NoTrustRoots, 4 Handshake, 5 Protocol, 6
 * Truncated), 6 OS error (os_errno, text names the call), 7 the OS entropy source failed
 * (os_errno), 8 a fault of the library itself, 9 a bad name or port, 10 the stream is
 * closed, 11 a read or write timeout. text is the message. */
typedef struct {
    int64_t stage;
    int64_t kind;
    int64_t code;
    int64_t flags;
    int64_t os_errno;
    char text[1024];
} blink_tls_err;

/* Connects, then runs the handshake. One deadline of timeout_ms (0 or less: none) covers both;
 * the DNS lookup is outside it. name is the server name. verify is 0 Full, 1 ChainOnly, 2
 * Insecure. alpn is the offered protocols joined by newlines, or NULL. roots_pem replaces the
 * system store when it is not NULL. cert_pem and key_pem are the client identity, or NULL. Fills the slot and returns 0, or returns -1 with err set. */
int64_t blink_tls_open(blink_tls_slot* slot, blink_tls_err* err, const char* host, int64_t port,
                       const char* name, int64_t verify, const char* alpn,
                       const char* roots_pem, int64_t roots_len,
                       const char* cert_pem, int64_t cert_len, const char* key_pem, int64_t key_len,
                       int64_t timeout_ms);

/* The handshake on an open socket, with the rules of blink_tls_open. The session owns fd from
 * the call on: any failure closes it once, and so does a later close. The deadline of
 * timeout_ms covers the handshake only. host is the server name. io_timeout_ms is the first
 * bound of each read and write. Fills the slot and returns 0, or returns -1 with err set. */
int64_t blink_tls_upgrade(blink_tls_slot* slot, blink_tls_err* err, int64_t fd, const char* host,
                          int64_t verify, const char* alpn,
                          const char* roots_pem, int64_t roots_len,
                          const char* cert_pem, int64_t cert_len, const char* key_pem, int64_t key_len,
                          int64_t timeout_ms, int64_t io_timeout_ms);

/* Checks PEM text the way TlsRoots.from_pem and ClientIdentity.from_pem must: every CERTIFICATE
 * block is read, none is skipped, and a key must match the first certificate. Returns 0, or -1
 * with a message in msg. */
int64_t blink_tls_check_roots(const char* pem, int64_t len, char* msg, int64_t cap);
int64_t blink_tls_check_identity(const char* cert, int64_t clen, const char* key, int64_t klen, char* msg, int64_t cap);

/* Reads up to cap bytes. Returns the count, 0 at a TLS close message, or -1 with err set. */
int64_t blink_tls_read(blink_tls_slot* slot, blink_tls_err* err, uint8_t* buf, int64_t cap);

/* Sends all of buf. Returns 0, or -1 with err set. */
int64_t blink_tls_write(blink_tls_slot* slot, blink_tls_err* err, const uint8_t* buf, int64_t len);

/* The bound of each read and write, in ms; 0 or less means no bound. */
void blink_tls_set_timeout(blink_tls_slot* slot, int64_t ms);

/* The protocol the server picked, copied to out with a NUL; its length, or -1 for none. */
int64_t blink_tls_alpn(blink_tls_slot* slot, char* out, int64_t cap);

/* Sends a TLS close message, closes the socket and frees the session. Does nothing on a
 * closed slot. */
void blink_tls_close(blink_tls_slot* slot);

/* The table from an engine error code to a TlsFailure kind index. phase 0 is the handshake,
 * 1 is after it. flags are the engine verify flags. -1 is a fault of the library itself. */
int64_t blink_tls_classify(int64_t code, int64_t flags, int64_t phase);

/* The note about certificates of the system store that the client skipped, copied to out and
 * cleared; its length. */
int64_t blink_tls_roots_note_take(char* out, int64_t cap);

/* ---- Runtime side: the Blink types of the calls above -------------------------------------
 * Only a file that has the runtime core sees these (the engine glue includes this header
 * without it). They run in monolith.o and reach the engine through the plain calls above. */
#ifdef BLINK_RT_FN
/* A single-TU build must not emit a wrapper its program never calls: the body names the
 * engine, and a C program that does not use TLS links no engine. `static inline` is dropped
 * when unused, even at -O0. The archive keeps its external definitions in monolith.o. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
#define BLINK_TLS_RT_FN
#else
#define BLINK_TLS_RT_FN static inline
#endif


BLINK_TLS_RT_FN blink_tls_slot* blink_tlsrt_slot_new(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_TLS_RT_FN blink_tls_slot* blink_tlsrt_slot_new(void) {
    blink_tls_slot* s = (blink_tls_slot*)blink_alloc_atomic_in(NULL, sizeof(blink_tls_slot));
    s->sess = NULL;
    return s;
}
#endif

BLINK_TLS_RT_FN int64_t blink_tlsrt_slot_live(blink_tls_slot* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_TLS_RT_FN int64_t blink_tlsrt_slot_live(blink_tls_slot* s) {
    return s && __atomic_load_n(&s->sess, __ATOMIC_ACQUIRE) != NULL;
}
#endif

BLINK_TLS_RT_FN blink_tls_err* blink_tlsrt_err_new(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_TLS_RT_FN blink_tls_err* blink_tlsrt_err_new(void) {
    blink_tls_err* e = (blink_tls_err*)blink_alloc_atomic_in(NULL, sizeof(blink_tls_err));
    memset(e, 0, sizeof *e);
    return e;
}
#endif

BLINK_TLS_RT_FN int64_t blink_tlsrt_err_stage(blink_tls_err* e);
BLINK_TLS_RT_FN int64_t blink_tlsrt_err_kind(blink_tls_err* e);
BLINK_TLS_RT_FN int64_t blink_tlsrt_err_errno(blink_tls_err* e);
BLINK_TLS_RT_FN const char* blink_tlsrt_err_text(blink_tls_err* e);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_TLS_RT_FN int64_t blink_tlsrt_err_stage(blink_tls_err* e) { return e->stage; }
BLINK_TLS_RT_FN int64_t blink_tlsrt_err_kind(blink_tls_err* e) { return e->kind; }
BLINK_TLS_RT_FN int64_t blink_tlsrt_err_errno(blink_tls_err* e) { return e->os_errno; }
BLINK_TLS_RT_FN const char* blink_tlsrt_err_text(blink_tls_err* e) {
    return blink_str_from_bytes(e->text, (int64_t)strlen(e->text));
}
#endif

/* roots is the PEM text that replaces the system store; has_roots is 0 for the system store. */
BLINK_TLS_RT_FN int64_t blink_tlsrt_open(blink_tls_slot* slot, blink_tls_err* err, const char* host, int64_t port,
                                     const char* name, int64_t verify, const char* alpn,
                                     blink_bytes* roots, int64_t has_roots,
                                     blink_bytes* cert, blink_bytes* key, int64_t has_identity, int64_t timeout_ms);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_TLS_RT_FN int64_t blink_tlsrt_open(blink_tls_slot* slot, blink_tls_err* err, const char* host, int64_t port,
                                     const char* name, int64_t verify, const char* alpn,
                                     blink_bytes* roots, int64_t has_roots,
                                     blink_bytes* cert, blink_bytes* key, int64_t has_identity, int64_t timeout_ms) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_tls_open(slot, err, host, port, name, verify, alpn,
                               has_roots ? (const char*)roots->data : NULL, has_roots ? roots->len : 0,
                               has_identity ? (const char*)cert->data : NULL, has_identity ? cert->len : 0,
                               has_identity ? (const char*)key->data : NULL, has_identity ? key->len : 0, timeout_ms);
    blink_foreign_wait_exit(w);
    return r;
}
#endif

/* The upgrade of an open TcpStream. The handle goes out of use whatever happens: it is marked
 * as upgraded (site is where tls_upgrade was called), and the fd is the new session's, or is
 * closed here when a check failed before the handshake (fault_text is then its message, and
 * has_fault is 1). A stream that was closed already gives stage 10. */
BLINK_TLS_RT_FN int64_t blink_tlsrt_upgrade(blink_tls_slot* slot, blink_tls_err* err, blink_tcp_handle* tcp, const char* site,
                                        const char* host, int64_t verify, const char* alpn,
                                        blink_bytes* roots, int64_t has_roots,
                                        blink_bytes* cert, blink_bytes* key, int64_t has_identity, int64_t timeout_ms,
                                        int64_t has_fault, const char* fault_text);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_TLS_RT_FN int64_t blink_tlsrt_upgrade(blink_tls_slot* slot, blink_tls_err* err, blink_tcp_handle* tcp, const char* site,
                                        const char* host, int64_t verify, const char* alpn,
                                        blink_bytes* roots, int64_t has_roots,
                                        blink_bytes* cert, blink_bytes* key, int64_t has_identity, int64_t timeout_ms,
                                        int64_t has_fault, const char* fault_text) {
    int64_t io_timeout_ms = 0;
    /* The upgrade takes the fd out of the handle, so the stop point comes before it. */
    blink_stop_point();
    int64_t fd = blink_tcp_handle_upgrade(tcp, site, &io_timeout_ms);
    if (fd < 0) {
        memset(err, 0, sizeof *err);
        err->stage = 10;
        return -1;
    }
    if (has_fault) {
        close((int)fd);
        memset(err, 0, sizeof *err);
        err->stage = 9;
        snprintf(err->text, sizeof err->text, "%s", fault_text);
        return -1;
    }
    int w = blink_foreign_wait_enter_held();
    int64_t r = blink_tls_upgrade(slot, err, fd, host, verify, alpn,
                                  has_roots ? (const char*)roots->data : NULL, has_roots ? roots->len : 0,
                                  has_identity ? (const char*)cert->data : NULL, has_identity ? cert->len : 0,
                                  has_identity ? (const char*)key->data : NULL, has_identity ? key->len : 0,
                                  timeout_ms, io_timeout_ms);
    blink_foreign_wait_exit(w);
    return r;
}
#endif

/* The bytes read, 0 bytes at a TLS close message; a length below 0 is a failed read. */
BLINK_TLS_RT_FN blink_bytes* blink_tlsrt_read_bytes(blink_tls_slot* slot, blink_tls_err* err, int64_t max_bytes);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_TLS_RT_FN blink_bytes* blink_tlsrt_read_bytes(blink_tls_slot* slot, blink_tls_err* err, int64_t max_bytes) {
    blink_bytes* b = blink_bytes_new();
    err->stage = 0;
    if (max_bytes <= 0) return b;
    blinkrt_bytes_reserve(b, max_bytes);
    int w = blink_foreign_wait_enter();
    int64_t n = blink_tls_read(slot, err, b->data, max_bytes);
    blink_foreign_wait_exit(w);
    b->len = n < 0 ? -1 : n;
    return b;
}
#endif

/* The text read, "" at the end, on an error and on a closed stream. */
BLINK_TLS_RT_FN const char* blink_tlsrt_read(blink_tls_slot* slot, blink_tls_err* err, int64_t max_bytes);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_TLS_RT_FN const char* blink_tlsrt_read(blink_tls_slot* slot, blink_tls_err* err, int64_t max_bytes) {
    if (max_bytes < 0) max_bytes = 0;
    char* buf = blink_str_alloc(max_bytes);
    int64_t n = 0;
    if (max_bytes > 0) {
        int w = blink_foreign_wait_enter();
        n = blink_tls_read(slot, err, (uint8_t*)buf, max_bytes);
        blink_foreign_wait_exit(w);
        if (n < 0) n = 0;
    }
    const char* nul = n > 0 ? (const char*)memchr(buf, 0, (size_t)n) : NULL;
    blink_str_shrink(buf, nul ? (int64_t)(nul - buf) : n);
    blink_str_count_and_set_cps(buf);
    return buf;
}
#endif

BLINK_TLS_RT_FN int64_t blink_tlsrt_write_bytes(blink_tls_slot* slot, blink_tls_err* err, blink_bytes* data);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_TLS_RT_FN int64_t blink_tlsrt_write_bytes(blink_tls_slot* slot, blink_tls_err* err, blink_bytes* data) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_tls_write(slot, err, data->data, data->len);
    blink_foreign_wait_exit(w);
    return r;
}
#endif

BLINK_TLS_RT_FN int64_t blink_tlsrt_write(blink_tls_slot* slot, blink_tls_err* err, const char* data);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_TLS_RT_FN int64_t blink_tlsrt_write(blink_tls_slot* slot, blink_tls_err* err, const char* data) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_tls_write(slot, err, (const uint8_t*)data, (int64_t)strlen(data));
    blink_foreign_wait_exit(w);
    return r;
}
#endif

BLINK_TLS_RT_FN void blink_tlsrt_set_timeout(blink_tls_slot* slot, int64_t ms);
BLINK_TLS_RT_FN const char* blink_tlsrt_alpn(blink_tls_slot* slot);
BLINK_TLS_RT_FN void blink_tlsrt_close(blink_tls_slot* slot);
BLINK_TLS_RT_FN const char* blink_tlsrt_roots_note(void);
BLINK_TLS_RT_FN const char* blink_tlsrt_check_roots(blink_bytes* pem);
BLINK_TLS_RT_FN const char* blink_tlsrt_check_identity(blink_bytes* cert, blink_bytes* key);
#ifndef BLINK_RUNTIME_DECLS_ONLY
/* "" when the PEM is good, else the message of the first fault. */
BLINK_TLS_RT_FN const char* blink_tlsrt_check_roots(blink_bytes* pem) {
    char msg[1024];
    if (blink_tls_check_roots((const char*)pem->data, pem->len, msg, (int64_t)sizeof msg) == 0) return blink_str_from_bytes("", 0);
    return blink_str_from_bytes(msg, (int64_t)strlen(msg));
}
BLINK_TLS_RT_FN const char* blink_tlsrt_check_identity(blink_bytes* cert, blink_bytes* key) {
    char msg[1024];
    if (blink_tls_check_identity((const char*)cert->data, cert->len, (const char*)key->data, key->len, msg, (int64_t)sizeof msg) == 0) {
        return blink_str_from_bytes("", 0);
    }
    return blink_str_from_bytes(msg, (int64_t)strlen(msg));
}
BLINK_TLS_RT_FN void blink_tlsrt_set_timeout(blink_tls_slot* slot, int64_t ms) { blink_tls_set_timeout(slot, ms); }
/* "" when the server picked no protocol. */
BLINK_TLS_RT_FN const char* blink_tlsrt_alpn(blink_tls_slot* slot) {
    char buf[256];
    int64_t n = blink_tls_alpn(slot, buf, (int64_t)sizeof buf);
    return blink_str_from_bytes(buf, n < 0 ? 0 : n);
}
BLINK_TLS_RT_FN void blink_tlsrt_close(blink_tls_slot* slot) {
    /* An explicit close frees the slot, so a stop must not unwind before it. */
    int w = blink_foreign_wait_enter_held();
    blink_tls_close(slot);
    blink_foreign_wait_exit(w);
}
BLINK_TLS_RT_FN const char* blink_tlsrt_roots_note(void) {
    char buf[512];
    int64_t n = blink_tls_roots_note_take(buf, (int64_t)sizeof buf);
    return blink_str_from_bytes(buf, n);
}
#endif

#endif /* BLINK_TLS_RT_FN */

#endif /* BLINK_RUNTIME_TLS_H */
