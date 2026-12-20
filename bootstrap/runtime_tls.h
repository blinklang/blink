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

#endif /* BLINK_RUNTIME_TLS_H */
