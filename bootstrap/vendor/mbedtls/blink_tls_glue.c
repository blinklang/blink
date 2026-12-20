/* Blink's side of the vendored engine: the random source, the start-up call and the checks
 * that bootstrap/runtime_tls.h declares. Built with the engine, with no runtime.h and no GC. */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <sys/random.h>
#elif defined(__linux__)
#include <sys/random.h>
#else
#error "blink: the TLS engine has no OS random source for this target"
#endif

#include "mbedtls/build_info.h"
#include "mbedtls/error.h"
#include "mbedtls/ssl.h"
#include "mbedtls/version.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

#include "runtime_tls.h"

/* The errno of the last failed random read on this thread, kept until a caller takes it. The
 * engine can only see "no entropy", so the host text travels here. */
static _Thread_local int rng_errno = 0;

int64_t blink_tls_random_bytes(uint8_t* out, int64_t n) {
    size_t got = 0;
    size_t want = n > 0 ? (size_t)n : 0;
    while (got < want) {
#if defined(__APPLE__)
        /* getentropy gives at most 256 bytes a call. */
        size_t chunk = want - got > 256 ? 256 : want - got;
        if (getentropy(out + got, chunk) != 0) {
            if (errno == EINTR) continue;
            return errno;
        }
        got += chunk;
#else
        ssize_t r = getrandom(out + got, want - got, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            /* The pool is not ready yet: wait for it, as the spec says. */
            if (errno == EAGAIN) {
                usleep(1000);
                continue;
            }
            return errno;
        }
        got += (size_t)r;
#endif
    }
    return 0;
}

int64_t blink_tls_random_error_take(void) {
    int e = rng_errno;
    rng_errno = 0;
    return e;
}

/* The hook MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG asks for: every random byte the engine uses comes
 * from here. A failure never falls back to another source. */
psa_status_t mbedtls_psa_external_get_random(mbedtls_psa_external_random_context_t* context, uint8_t* output, size_t output_size, size_t* output_length) {
    (void)context;
    int64_t e = blink_tls_random_bytes(output, (int64_t)output_size);
    if (e != 0) {
        rng_errno = (int)e;
        *output_length = 0;
        return PSA_ERROR_INSUFFICIENT_ENTROPY;
    }
    *output_length = output_size;
    return PSA_SUCCESS;
}

int blink_tls_rng(void* ctx, unsigned char* out, size_t n) {
    (void)ctx;
    int64_t e = blink_tls_random_bytes(out, (int64_t)n);
    if (e != 0) {
        rng_errno = (int)e;
        return MBEDTLS_ERR_ERROR_GENERIC_ERROR;
    }
    return 0;
}

int64_t blink_tls_engine_init(void) {
    psa_status_t st = psa_crypto_init();
    if (st != PSA_SUCCESS) return (int64_t)st;
    /* The client defaults must build: this reaches the TLS layer, not only the crypto. */
    mbedtls_ssl_config conf;
    mbedtls_ssl_config_init(&conf);
    int rc = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    mbedtls_ssl_conf_rng(&conf, blink_tls_rng, NULL);
    mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_config_free(&conf);
    return (int64_t)rc;
}

const char* blink_tls_engine_version(void) {
    return MBEDTLS_VERSION_STRING;
}

/* A PEM text must end in a NUL that the parser counts, so each call copies its text.
 * The parser returns a positive count when some blocks failed and others parsed: that is not an
 * error while one certificate is held. 0 or a negative engine error code. */
static int parse_pem(mbedtls_x509_crt* crt, const char* pem, int64_t len) {
    if (len < 0) return MBEDTLS_ERR_X509_BAD_INPUT_DATA;
    unsigned char* buf = (unsigned char*)malloc((size_t)len + 1);
    if (buf == NULL) return MBEDTLS_ERR_X509_ALLOC_FAILED;
    memcpy(buf, pem, (size_t)len);
    buf[len] = 0;
    int rc = mbedtls_x509_crt_parse(crt, buf, (size_t)len + 1);
    free(buf);
    if (rc < 0) return rc;
    return crt->raw.p != NULL ? 0 : MBEDTLS_ERR_X509_CERT_UNKNOWN_FORMAT;
}

int64_t blink_tls_cert_pem_field(const char* pem, int64_t len, int64_t field, char* out, int64_t cap) {
    mbedtls_x509_crt crt;
    mbedtls_x509_crt_init(&crt);
    int rc = parse_pem(&crt, pem, len);
    int64_t result = rc;
    if (rc == 0) {
        if (field == 0) {
            result = crt.version;
        } else if (field == 1 && cap > 0) {
            int n = mbedtls_x509_dn_gets(out, (size_t)cap, &crt.subject);
            if (n < 0 || n >= cap) {
                result = -1;
            } else {
                out[n] = 0;
                result = n;
            }
        } else {
            result = -1;
        }
    }
    mbedtls_x509_crt_free(&crt);
    return result;
}

int64_t blink_tls_cert_pem_verify(const char* trust_pem, int64_t trust_len,
                                  const char* chain_pem, int64_t chain_len, const char* host) {
    mbedtls_x509_crt trust, chain;
    mbedtls_x509_crt_init(&trust);
    mbedtls_x509_crt_init(&chain);
    int64_t result;
    int rc = parse_pem(&trust, trust_pem, trust_len);
    if (rc == 0) rc = parse_pem(&chain, chain_pem, chain_len);
    if (rc != 0) {
        result = rc;
    } else {
        uint32_t flags = 0;
        rc = mbedtls_x509_crt_verify(&chain, &trust, NULL, host, &flags, NULL, NULL);
        result = rc == 0 ? 0 : (flags != 0 ? (int64_t)flags : (int64_t)rc);
    }
    mbedtls_x509_crt_free(&trust);
    mbedtls_x509_crt_free(&chain);
    return result;
}
