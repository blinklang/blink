#define _GNU_SOURCE 1
/* Blink's side of the vendored engine: the random source, the start-up call and the checks
 * that bootstrap/runtime_tls.h declares. Built with the engine, with no runtime.h and no GC. */

#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/types.h>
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

/* ---- TLS client sessions ---------------------------------------------------------------
 * A session owns the socket and the engine state. Every engine call runs under the session
 * lock; a wait for the socket runs outside it, so a close from another thread can wake it. */

#include <arpa/inet.h>
#include <dirent.h>
#include <netdb.h>
#include <netinet/in.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>

#include "mbedtls/ssl.h"
#include "mbedtls/x509.h"

#ifdef MSG_NOSIGNAL
#define BLINK_SEND_FLAGS MSG_NOSIGNAL
#else
#define BLINK_SEND_FLAGS 0
#endif

typedef struct blink_tls_session {
    int fd;
    int refs;
    int closed;
    int handshaken;
    int eof;
    int target_is_ip;
    int verify;
    unsigned char target_ip[16];
    size_t target_ip_len;
    int64_t timeout_ms;
    int adopted; /* the socket came from tls_upgrade, so the tls_connect help does not apply */
    int io_errno;
    pthread_mutex_t mu;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt own_roots;
    int has_own_roots;
    mbedtls_x509_crt own_chain;
    mbedtls_pk_context own_key;
    char* alpn_store;
    const char** alpn_list;
    char peer_names[512];
    char host[256];
    char name[256];
    int64_t port;
} blink_tls_session;

/* Socket errors the engine has no code for; the engine only passes them back. */
#define BLINK_ERR_RECV_FAILED (-0x6F01)
#define BLINK_ERR_SEND_FAILED (-0x6F02)
#define BLINK_ERR_CONN_RESET (-0x6F03)

static pthread_mutex_t g_slot_mu = PTHREAD_MUTEX_INITIALIZER;

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* The table from an engine error to a TlsFailure kind (spec 4.4.6 "TLS failure kinds").
 * phase 0 is the handshake, phase 1 is after it. -1 means a fault of the library itself. */
int64_t blink_tls_classify(int64_t code, int64_t flags, int64_t phase) {
    switch ((int)code) {
    case MBEDTLS_ERR_SSL_ALLOC_FAILED:
    case MBEDTLS_ERR_SSL_BAD_INPUT_DATA:
    case MBEDTLS_ERR_SSL_INTERNAL_ERROR:
    case MBEDTLS_ERR_SSL_BUFFER_TOO_SMALL:
    case MBEDTLS_ERR_SSL_HW_ACCEL_FAILED:
        return -1;
    default:
        break;
    }
    if (phase == 0) {
        if ((int)code == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
            uint32_t f = (uint32_t)flags;
            if (f & (MBEDTLS_X509_BADCERT_NOT_TRUSTED | MBEDTLS_X509_BADCERT_REVOKED)) return 0;
            if (f & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)) return 1;
            if (f & MBEDTLS_X509_BADCERT_CN_MISMATCH) return 2;
        }
        return 4;
    }
    if ((int)code == MBEDTLS_ERR_SSL_CONN_EOF || (int)code == BLINK_ERR_CONN_RESET) return 6;
    return 5;
}

/* ---- system trust store ---- */

static pthread_once_t g_roots_once = PTHREAD_ONCE_INIT;
static mbedtls_x509_crt g_roots;
static int g_roots_count;
static char g_roots_report[1280];
static char g_roots_note[512];
static pthread_mutex_t g_note_mu = PTHREAD_MUTEX_INITIALIZER;

static void note_skipped(const char* where) {
    pthread_mutex_lock(&g_note_mu);
    size_t n = strlen(g_roots_note);
    if (n + 1 < sizeof g_roots_note) {
        snprintf(g_roots_note + n, sizeof g_roots_note - n, "%sskipped an unreadable certificate in %s",
                 n ? "; " : "", where);
    }
    pthread_mutex_unlock(&g_note_mu);
}

/* Parses each CERTIFICATE block alone, so one bad block costs only itself. Returns the count
 * of certificates added. */
static int add_pem_blocks(mbedtls_x509_crt* chain, const char* text, size_t len, const char* where) {
    static const char begin[] = "-----BEGIN CERTIFICATE-----";
    static const char end[] = "-----END CERTIFICATE-----";
    int added = 0;
    const char* p = text;
    const char* limit = text + len;
    while (p < limit) {
        const char* b = memmem(p, (size_t)(limit - p), begin, sizeof begin - 1);
        if (b == NULL) break;
        const char* e = memmem(b, (size_t)(limit - b), end, sizeof end - 1);
        if (e == NULL) break;
        e += sizeof end - 1;
        size_t n = (size_t)(e - b);
        unsigned char* buf = (unsigned char*)malloc(n + 1);
        if (buf == NULL) break;
        memcpy(buf, b, n);
        buf[n] = 0;
        if (mbedtls_x509_crt_parse(chain, buf, n + 1) == 0) added++;
        else note_skipped(where);
        free(buf);
        p = e;
    }
    return added;
}

static char* slurp(const char* path, size_t* len) {
    FILE* f = fopen(path, "rb");
    if (f == NULL) return NULL;
    size_t cap = 1 << 16, n = 0;
    char* buf = (char*)malloc(cap);
    while (buf != NULL) {
        size_t got = fread(buf + n, 1, cap - n, f);
        n += got;
        if (n < cap) break;
        cap *= 2;
        char* grown = (char*)realloc(buf, cap);
        if (grown == NULL) { free(buf); buf = NULL; break; }
        buf = grown;
    }
    fclose(f);
    *len = n;
    return buf;
}

static int add_pem_file(mbedtls_x509_crt* chain, const char* path) {
    size_t n = 0;
    char* text = slurp(path, &n);
    if (text == NULL) return 0;
    int added = add_pem_blocks(chain, text, n, path);
    free(text);
    return added;
}

/* Files already loaded, by device and inode: a hashed link such as 5ad8a5d6.0 is a second
 * name of a certificate file, and a c_rehash directory may hold only the hashed names. */
typedef struct { dev_t dev; ino_t ino; } seen_file;
typedef struct { seen_file* v; size_t n, cap; } seen_set;

static int seen_add(seen_set* set, const struct stat* st) {
    for (size_t i = 0; i < set->n; i++) {
        if (set->v[i].dev == st->st_dev && set->v[i].ino == st->st_ino) return 0;
    }
    if (set->n == set->cap) {
        size_t cap = set->cap ? set->cap * 2 : 64;
        seen_file* grown = (seen_file*)realloc(set->v, cap * sizeof *grown);
        if (grown == NULL) return 1;
        set->v = grown;
        set->cap = cap;
    }
    set->v[set->n].dev = st->st_dev;
    set->v[set->n].ino = st->st_ino;
    set->n++;
    return 1;
}

/* Why a store source gave nothing: errno text for a path that cannot be read, else "no certificate". */
static void why_empty(const char* path, int want_dir, char* out, size_t cap) {
    struct stat st;
    if (stat(path, &st) != 0) {
        snprintf(out, cap, "%.200s: %s", path, errno == ENOENT ? "no such file" : strerror(errno));
    } else if (want_dir && !S_ISDIR(st.st_mode)) {
        snprintf(out, cap, "%.200s: not a directory", path);
    } else {
        snprintf(out, cap, "%.200s: no certificate", path);
    }
}

static int add_pem_dir(mbedtls_x509_crt* chain, const char* dir, seen_set* seen) {
    DIR* d = opendir(dir);
    if (d == NULL) return 0;
    int added = 0;
    struct dirent* ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char path[1024];
        if (snprintf(path, sizeof path, "%s/%s", dir, ent->d_name) >= (int)sizeof path) continue;
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        if (!seen_add(seen, &st)) continue;
        added += add_pem_file(chain, path);
    }
    closedir(d);
    return added;
}

static const char* const os_store_paths[] = {
    "/etc/ssl/certs/ca-certificates.crt",
    "/etc/pki/tls/certs/ca-bundle.crt",
    "/etc/ssl/cert.pem",
};

/* The first source that yields a certificate is the store: $SSL_CERT_FILE, $SSL_CERT_DIR, then
 * the OS paths. A variable that is set but gives nothing falls through to the next source. */
static void load_system_roots(void) {
    mbedtls_x509_crt_init(&g_roots);
    const char* file = getenv("SSL_CERT_FILE");
    const char* dir = getenv("SSL_CERT_DIR");
    int n = 0;
    char file_desc[400], dir_desc[400], why[320];
    snprintf(file_desc, sizeof file_desc, "$SSL_CERT_FILE (not set)");
    snprintf(dir_desc, sizeof dir_desc, "$SSL_CERT_DIR (not set)");
    if (file != NULL && file[0] != 0) {
        n = add_pem_file(&g_roots, file);
        if (n == 0) {
            why_empty(file, 0, why, sizeof why);
            snprintf(file_desc, sizeof file_desc, "$SSL_CERT_FILE (%s)", why);
        }
    }
    if (n == 0 && dir != NULL && dir[0] != 0) {
        seen_set seen = {0};
        char* copy = strdup(dir);
        char* save = NULL;
        int missing = 0, parts = 0;
        for (char* part = strtok_r(copy, ":", &save); part != NULL; part = strtok_r(NULL, ":", &save)) {
            parts++;
            struct stat st;
            if (stat(part, &st) != 0 || !S_ISDIR(st.st_mode)) missing++;
            n += add_pem_dir(&g_roots, part, &seen);
        }
        free(copy);
        free(seen.v);
        if (n == 0) {
            if (parts == 1 && missing == 1) {
                why_empty(dir, 1, why, sizeof why);
                snprintf(dir_desc, sizeof dir_desc, "$SSL_CERT_DIR (%s)", why);
            } else {
                snprintf(dir_desc, sizeof dir_desc, "$SSL_CERT_DIR (%.200s: no certificate)", dir);
            }
        }
    }
    for (size_t i = 0; i < sizeof os_store_paths / sizeof os_store_paths[0] && n == 0; i++) {
        n += add_pem_file(&g_roots, os_store_paths[i]);
    }
    g_roots_count = n;
    snprintf(g_roots_report, sizeof g_roots_report,
             "no TLS trust store found: tried %s, %s,\n/etc/ssl/certs/ca-certificates.crt, "
             "/etc/pki/tls/certs/ca-bundle.crt, /etc/ssl/cert.pem\n"
             "fix: install the CA certificates (`apk add ca-certificates` or `apt-get install ca-certificates`),\n"
             "set SSL_CERT_FILE to a PEM bundle, or give trust roots with `TlsOptions { roots: Some(...) }`",
             file_desc, dir_desc);
}

int64_t blink_tls_roots_note_take(char* out, int64_t cap) {
    pthread_mutex_lock(&g_note_mu);
    int64_t n = (int64_t)strlen(g_roots_note);
    if (n >= cap) n = cap > 0 ? cap - 1 : 0;
    if (cap > 0) { memcpy(out, g_roots_note, (size_t)n); out[n] = 0; }
    g_roots_note[0] = 0;
    pthread_mutex_unlock(&g_note_mu);
    return n;
}

/* ---- session plumbing ---- */

static void err_set(blink_tls_err* e, int64_t stage, int64_t kind, int64_t code, const char* fmt, ...) {
    e->stage = stage;
    e->kind = kind;
    e->code = code;
    e->flags = 0;
    e->os_errno = 0;
    e->text[0] = 0;
    if (fmt != NULL) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(e->text, sizeof e->text, fmt, ap);
        va_end(ap);
    }
}

static void engine_text(int code, char* out, size_t cap) {
    char msg[200];
    mbedtls_strerror(code, msg, sizeof msg);
    snprintf(out, cap, "%s (engine code -0x%04x)", msg, (unsigned)-code);
}

static int recv_cb(void* ctx, unsigned char* buf, size_t len) {
    blink_tls_session* s = (blink_tls_session*)ctx;
    ssize_t n = recv(s->fd, buf, len, 0);
    if (n < 0) s->io_errno = errno;
    if (n > 0) return (int)n;
    if (n == 0) return MBEDTLS_ERR_SSL_CONN_EOF;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_READ;
    if (errno == ECONNRESET) return BLINK_ERR_CONN_RESET;
    return BLINK_ERR_RECV_FAILED;
}

static int send_cb(void* ctx, const unsigned char* buf, size_t len) {
    blink_tls_session* s = (blink_tls_session*)ctx;
    ssize_t n = send(s->fd, buf, len, BLINK_SEND_FLAGS);
    if (n < 0) s->io_errno = errno;
    if (n >= 0) return (int)n;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_WRITE;
    if (errno == ECONNRESET || errno == EPIPE) return BLINK_ERR_CONN_RESET;
    return BLINK_ERR_SEND_FAILED;
}

static void session_free(blink_tls_session* s) {
    mbedtls_ssl_free(&s->ssl);
    mbedtls_ssl_config_free(&s->conf);
    if (s->has_own_roots) mbedtls_x509_crt_free(&s->own_roots);
    mbedtls_x509_crt_free(&s->own_chain);
    mbedtls_pk_free(&s->own_key);
    free(s->alpn_store);
    free(s->alpn_list);
    if (s->fd >= 0) close(s->fd);
    pthread_mutex_destroy(&s->mu);
    free(s);
}

static void session_release(blink_tls_session* s) {
    pthread_mutex_lock(&g_slot_mu);
    int last = --s->refs == 0;
    pthread_mutex_unlock(&g_slot_mu);
    if (last) session_free(s);
}

static blink_tls_session* slot_acquire(blink_tls_slot* slot) {
    pthread_mutex_lock(&g_slot_mu);
    blink_tls_session* s = (blink_tls_session*)slot->sess;
    if (s != NULL) s->refs++;
    pthread_mutex_unlock(&g_slot_mu);
    return s;
}

/* Waits for the socket. 1 when ready, 0 on timeout, -1 on error. deadline < 0 means no limit. */
static int wait_fd(int fd, int want_write, int64_t deadline) {
    for (;;) {
        int wait = -1;
        if (deadline >= 0) {
            int64_t left = deadline - now_ms();
            if (left <= 0) return 0;
            wait = left > 1000000 ? 1000000 : (int)left;
        }
        struct pollfd p = { fd, want_write ? POLLOUT : POLLIN, 0 };
        int r = poll(&p, 1, wait);
        if (r > 0) return 1;
        if (r < 0 && errno != EINTR) return -1;
        if (r == 0 && deadline < 0) continue;
        if (r == 0) return 0;
    }
}

static int name_is_ip(const char* name, unsigned char* out, size_t* len) {
    if (inet_pton(AF_INET, name, out) == 1) { *len = 4; return 1; }
    if (inet_pton(AF_INET6, name, out) == 1) { *len = 16; return 1; }
    return 0;
}

static void collect_names(blink_tls_session* s, const mbedtls_x509_crt* crt) {
    size_t used = 0;
    s->peer_names[0] = 0;
    for (const mbedtls_x509_sequence* sq = &crt->subject_alt_names; sq != NULL; sq = sq->next) {
        if (sq->buf.p == NULL || sq->buf.len == 0) continue;
        char one[64];
        if (sq->buf.tag == (MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_X509_SAN_DNS_NAME)) {
            snprintf(one, sizeof one, "%.*s", (int)(sq->buf.len < 63 ? sq->buf.len : 63), sq->buf.p);
        } else if (sq->buf.tag == (MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_X509_SAN_IP_ADDRESS)) {
            if (sq->buf.len == 4) inet_ntop(AF_INET, sq->buf.p, one, sizeof one);
            else if (sq->buf.len == 16) inet_ntop(AF_INET6, sq->buf.p, one, sizeof one);
            else continue;
        } else {
            continue;
        }
        size_t need = strlen(one) + (used ? 2 : 0);
        if (used + need + 1 >= sizeof s->peer_names) break;
        used += (size_t)snprintf(s->peer_names + used, sizeof s->peer_names - used, "%s%s", used ? ", " : "", one);
    }
}

static int ip_matches(const blink_tls_session* s, const mbedtls_x509_crt* crt) {
    for (const mbedtls_x509_sequence* sq = &crt->subject_alt_names; sq != NULL; sq = sq->next) {
        if (sq->buf.tag == (MBEDTLS_ASN1_CONTEXT_SPECIFIC | MBEDTLS_X509_SAN_IP_ADDRESS)
            && sq->buf.len == s->target_ip_len && memcmp(sq->buf.p, s->target_ip, s->target_ip_len) == 0) {
            return 1;
        }
    }
    return 0;
}

/* verify: 0 Full, 1 ChainOnly, 2 Insecure. The engine checks a DNS name itself; an IP target
 * is checked here against the IP entries, because the engine would send it as SNI. */
static int verify_cb(void* ctx, mbedtls_x509_crt* crt, int depth, uint32_t* flags) {
    blink_tls_session* s = (blink_tls_session*)ctx;
    if (depth == 0) {
        collect_names(s, crt);
        if (s->target_is_ip && !ip_matches(s, crt)) *flags |= MBEDTLS_X509_BADCERT_CN_MISMATCH;
    }
    if (s->verify >= 1) *flags &= ~(uint32_t)MBEDTLS_X509_BADCERT_CN_MISMATCH;
    return 0;
}

static int64_t finish_engine_error(blink_tls_session* s, blink_tls_err* e, int rc, int phase) {
    int64_t random_errno = blink_tls_random_error_take();
    if (random_errno != 0) {
        err_set(e, 7, 0, rc, NULL);
        e->os_errno = random_errno;
        return -1;
    }
    if (rc == BLINK_ERR_RECV_FAILED || rc == BLINK_ERR_SEND_FAILED) {
        err_set(e, 6, 0, rc, "%s", rc == BLINK_ERR_RECV_FAILED ? "read" : "write");
        e->os_errno = s->io_errno;
        return -1;
    }
    uint32_t flags = 0;
    if (phase == 0 && rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) flags = mbedtls_ssl_get_verify_result(&s->ssl);
    int64_t kind = blink_tls_classify(rc, flags, phase);
    char detail[300];
    engine_text(rc, detail, sizeof detail);
    if (kind < 0) {
        err_set(e, 8, 0, rc, "%s", detail);
        return -1;
    }
    err_set(e, 5, kind, rc, NULL);
    e->flags = flags;
    switch (kind) {
    case 0:
        snprintf(e->text, sizeof e->text, "TLS certificate of %s is not trusted: the chain does not lead to a trust root (verify flags 0x%x)",
                 s->host, (unsigned)flags);
        break;
    case 1:
        snprintf(e->text, sizeof e->text, "TLS certificate of %s is expired or not yet valid (verify flags 0x%x)", s->host, (unsigned)flags);
        break;
    case 2:
        snprintf(e->text, sizeof e->text, "TLS certificate does not name %s: it names %s", s->name,
                 s->peer_names[0] ? s->peer_names : "no host name");
        if (s->target_is_ip && !s->adopted) {
            size_t n = strlen(e->text);
            snprintf(e->text + n, sizeof e->text - n,
                     "\nhelp: to connect to an address and check a host name, use `tls_connect(\"%s\", %lld, server_name: Some(\"api.example.com\"))`",
                     s->host, (long long)s->port);
        }
        break;
    case 6:
        snprintf(e->text, sizeof e->text, "the connection to %s:%lld ended with no TLS close message", s->host, (long long)s->port);
        break;
    case 5:
        snprintf(e->text, sizeof e->text, "TLS protocol error on the connection to %s:%lld: %s", s->host, (long long)s->port, detail);
        break;
    default:
        if (rc == MBEDTLS_ERR_SSL_BAD_PROTOCOL_VERSION) {
            snprintf(e->text, sizeof e->text, "TLS handshake with %s:%lld failed: no TLS version in common; this client needs TLS 1.2 or TLS 1.3",
                     s->host, (long long)s->port);
        } else {
            snprintf(e->text, sizeof e->text, "TLS handshake with %s:%lld failed: %s", s->host, (long long)s->port, detail);
        }
        break;
    }
    return -1;
}

static pthread_once_t g_engine_once = PTHREAD_ONCE_INIT;
static int64_t g_engine_rc;
static void engine_once(void) { g_engine_rc = blink_tls_engine_init(); }

/* ---- PEM credential checks (TlsRoots.from_pem, ClientIdentity.from_pem) ---- */

static const char der_hint[] =
    "this looks like DER, and the client reads PEM only\n"
    "fix: convert it with `openssl x509 -inform der -in ca.der -out ca.pem`";

/* Parses every CERTIFICATE block of text into chain. A block that cannot be read fails the
 * call. Returns the block count, or -1 with msg set. */
static int parse_chain_strict(mbedtls_x509_crt* chain, const char* text, size_t len, const char* what, char* msg, size_t cap) {
    static const char begin[] = "-----BEGIN CERTIFICATE-----";
    static const char end[] = "-----END CERTIFICATE-----";
    int count = 0;
    const char* p = text;
    const char* limit = text + len;
    while (p < limit) {
        const char* b = memmem(p, (size_t)(limit - p), begin, sizeof begin - 1);
        if (b == NULL) break;
        const char* e = memmem(b, (size_t)(limit - b), end, sizeof end - 1);
        count++;
        if (e == NULL) {
            snprintf(msg, cap, "%s: certificate %d has no END CERTIFICATE line\nfix: give the whole PEM text", what, count);
            return -1;
        }
        e += sizeof end - 1;
        size_t n = (size_t)(e - b);
        unsigned char* buf = (unsigned char*)malloc(n + 1);
        if (buf == NULL) { snprintf(msg, cap, "%s: out of memory", what); return -1; }
        memcpy(buf, b, n);
        buf[n] = 0;
        int rc = mbedtls_x509_crt_parse(chain, buf, n + 1);
        free(buf);
        if (rc != 0) {
            char detail[200];
            engine_text(rc, detail, sizeof detail);
            snprintf(msg, cap, "%s: certificate %d cannot be read (%s)\nfix: give a valid X.509 certificate in PEM", what, count, detail);
            return -1;
        }
        p = e;
    }
    if (count == 0) {
        if (len > 0 && (unsigned char)text[0] == 0x30 && memmem(text, len, "-----BEGIN", 10) == NULL) {
            snprintf(msg, cap, "%s: %s", what, der_hint);
        } else {
            snprintf(msg, cap, "%s: the PEM text holds no CERTIFICATE block\nfix: give text with `-----BEGIN CERTIFICATE-----` lines", what);
        }
        return -1;
    }
    return count;
}

int64_t blink_tls_check_roots(const char* pem, int64_t len, char* msg, int64_t cap) {
    pthread_once(&g_engine_once, engine_once);
    mbedtls_x509_crt chain;
    mbedtls_x509_crt_init(&chain);
    int n = parse_chain_strict(&chain, pem, (size_t)len, "trust roots", msg, (size_t)cap);
    mbedtls_x509_crt_free(&chain);
    if (n < 0) return -1;
    msg[0] = 0;
    return 0;
}

static int parse_key(mbedtls_pk_context* pk, const char* key, size_t len, char* msg, size_t cap) {
    if (len > 0 && (unsigned char)key[0] == 0x30 && memmem(key, len, "-----BEGIN", 10) == NULL) {
        snprintf(msg, cap, "client key: this looks like DER, and the client reads PEM only\n"
                 "fix: convert it with `openssl pkey -inform der -in key.der -out key.pem`");
        return -1;
    }
    unsigned char* buf = (unsigned char*)malloc(len + 1);
    if (buf == NULL) { snprintf(msg, cap, "client key: out of memory"); return -1; }
    memcpy(buf, key, len);
    buf[len] = 0;
    int rc = mbedtls_pk_parse_key(pk, buf, len + 1, NULL, 0, blink_tls_rng, NULL);
    free(buf);
    if (rc != 0) {
        char detail[200];
        engine_text(rc, detail, sizeof detail);
        snprintf(msg, cap, "client key cannot be read (%s)\nfix: give an unencrypted private key in PEM (PKCS#8, PKCS#1 or SEC1)", detail);
        return -1;
    }
    return 0;
}

static int check_pair(mbedtls_x509_crt* chain, mbedtls_pk_context* pk, char* msg, size_t cap) {
    if (mbedtls_pk_check_pair(&chain->pk, pk, blink_tls_rng, NULL) != 0) {
        char subject[200];
        if (mbedtls_x509_dn_gets(subject, sizeof subject, &chain->subject) < 0) snprintf(subject, sizeof subject, "(unreadable)");
        snprintf(msg, cap, "key does not match the certificate (subject %s)\nfix: give the private key that belongs to the first certificate", subject);
        return -1;
    }
    return 0;
}

int64_t blink_tls_check_identity(const char* cert, int64_t clen, const char* key, int64_t klen, char* msg, int64_t cap) {
    pthread_once(&g_engine_once, engine_once);
    mbedtls_x509_crt chain;
    mbedtls_pk_context pk;
    mbedtls_x509_crt_init(&chain);
    mbedtls_pk_init(&pk);
    int64_t r = -1;
    if (parse_chain_strict(&chain, cert, (size_t)clen, "client certificate", msg, (size_t)cap) >= 0
        && parse_key(&pk, key, (size_t)klen, msg, (size_t)cap) == 0
        && check_pair(&chain, &pk, msg, (size_t)cap) == 0) {
        msg[0] = 0;
        r = 0;
    }
    mbedtls_x509_crt_free(&chain);
    mbedtls_pk_free(&pk);
    return r;
}

static int64_t open_fail_errno(blink_tls_err* e, int fd, int err, const char* host, int64_t port, int64_t timeout_ms) {
    if (fd >= 0) close(fd);
    if (err == ECONNREFUSED) {
        err_set(e, 2, 0, 0, "connection to %s:%lld refused", host, (long long)port);
    } else if (err == ETIMEDOUT) {
        err_set(e, 3, 0, 0, "TCP connect to %s:%lld did not finish in %lld ms", host, (long long)port, (long long)timeout_ms);
    } else {
        err_set(e, 6, 0, 0, "connect");
        e->os_errno = err;
    }
    return -1;
}

/* The one path of tls_connect and tls_upgrade, so the name, certificate and error rules cannot
 * differ. adopt_fd < 0 connects to host:port first; adopt_fd >= 0 is an open socket whose
 * handshake starts at once, and the session owns it from the call on: every failure closes it
 * once. io_timeout_ms is the first read and write bound of an adopted socket. */
static int64_t open_session(blink_tls_slot* slot, blink_tls_err* e, const char* host, int64_t port, const char* name,
                            int64_t verify, const char* alpn, const char* roots_pem, int64_t roots_len,
                            const char* cert_pem, int64_t cert_len, const char* key_pem, int64_t key_len, int64_t timeout_ms,
                            int adopt_fd, int64_t io_timeout_ms) {
    pthread_once(&g_engine_once, engine_once);
    if (g_engine_rc != 0) {
        if (adopt_fd >= 0) close(adopt_fd);
        err_set(e, 8, 0, g_engine_rc, "the TLS engine did not start (code %lld)", (long long)g_engine_rc);
        return -1;
    }
    if (strlen(host) >= 256 || strlen(name) >= 256 || port < 0 || port > 65535) {
        if (adopt_fd >= 0) close(adopt_fd);
        err_set(e, 9, 0, 0, "%s", host);
        return -1;
    }
    int64_t deadline = timeout_ms > 0 ? now_ms() + timeout_ms : -1;

    blink_tls_session* s = (blink_tls_session*)calloc(1, sizeof *s);
    if (s == NULL) {
        if (adopt_fd >= 0) close(adopt_fd);
        err_set(e, 8, 0, 0, "out of memory");
        return -1;
    }
    s->fd = -1;
    s->refs = 1;
    s->verify = (int)verify;
    s->port = port;
    snprintf(s->host, sizeof s->host, "%s", host);
    snprintf(s->name, sizeof s->name, "%s", name);
    pthread_mutex_init(&s->mu, NULL);
    mbedtls_ssl_init(&s->ssl);
    mbedtls_ssl_config_init(&s->conf);
    mbedtls_x509_crt_init(&s->own_roots);
    mbedtls_x509_crt_init(&s->own_chain);
    mbedtls_pk_init(&s->own_key);
    s->has_own_roots = 1;
    if (adopt_fd >= 0) {
        s->fd = adopt_fd;
        s->adopted = 1;
        s->timeout_ms = io_timeout_ms;
        fcntl(s->fd, F_SETFL, fcntl(s->fd, F_GETFL, 0) | O_NONBLOCK);
        fcntl(s->fd, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
        { int one = 1; setsockopt(s->fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one); }
#endif
    }
    s->target_is_ip = name_is_ip(name, s->target_ip, &s->target_ip_len);

    const mbedtls_x509_crt* ca = NULL;
    if (verify != 2) {
        if (roots_pem != NULL) {
            if (add_pem_blocks(&s->own_roots, roots_pem, (size_t)roots_len, "the given roots") == 0) {
                err_set(e, 5, 3, 0, "no TLS trust roots: the given roots hold no certificate");
                goto fail;
            }
            ca = &s->own_roots;
        } else {
            pthread_once(&g_roots_once, load_system_roots);
            if (g_roots_count == 0) {
                err_set(e, 5, 3, 0, "%s", g_roots_report);
                goto fail;
            }
            ca = &g_roots;
        }
    }

    if (adopt_fd < 0) {
        char port_str[16];
        snprintf(port_str, sizeof port_str, "%lld", (long long)port);
        struct addrinfo hints, *res = NULL;
        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host, port_str, &hints, &res) != 0 || res == NULL) {
            err_set(e, 1, 0, 0, NULL);
            goto fail;
        }
        /* Each address gets a try under the one deadline; the error of the last one is the answer. */
        int cerr = 0;
        for (struct addrinfo* ai = res; ai != NULL; ai = ai->ai_next) {
            s->fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
            if (s->fd < 0) { cerr = errno; continue; }
            fcntl(s->fd, F_SETFL, fcntl(s->fd, F_GETFL, 0) | O_NONBLOCK);
            fcntl(s->fd, F_SETFD, FD_CLOEXEC);
    #ifdef SO_NOSIGPIPE
            { int one = 1; setsockopt(s->fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one); }
    #endif
            int cr = connect(s->fd, ai->ai_addr, ai->ai_addrlen);
            cerr = cr < 0 ? errno : 0;
            if (cr < 0 && cerr == EINPROGRESS) {
                int w = wait_fd(s->fd, 1, deadline);
                if (w == 0) {
                    freeaddrinfo(res);
                    err_set(e, 3, 0, 0, "TCP connect to %s:%lld did not finish in %lld ms", host, (long long)port, (long long)timeout_ms);
                    goto fail;
                }
                int soerr = 0;
                socklen_t sl = sizeof soerr;
                getsockopt(s->fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
                cerr = w < 0 ? errno : soerr;
            }
            if (cerr == 0) break;
            close(s->fd);
            s->fd = -1;
        }
        freeaddrinfo(res);
        if (cerr != 0 || s->fd < 0) {
            open_fail_errno(e, -1, cerr != 0 ? cerr : EIO, host, port, timeout_ms);
            goto fail;
        }

    }

    int rc = mbedtls_ssl_config_defaults(&s->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc != 0) { finish_engine_error(s, e, rc, 0); goto fail; }
    mbedtls_ssl_conf_rng(&s->conf, blink_tls_rng, NULL);
    mbedtls_ssl_conf_min_tls_version(&s->conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_authmode(&s->conf, verify == 2 ? MBEDTLS_SSL_VERIFY_NONE : MBEDTLS_SSL_VERIFY_REQUIRED);
    if (ca != NULL) mbedtls_ssl_conf_ca_chain(&s->conf, (mbedtls_x509_crt*)ca, NULL);
    mbedtls_ssl_conf_verify(&s->conf, verify_cb, s);
    if (cert_pem != NULL) {
        char why[512];
        if (parse_chain_strict(&s->own_chain, cert_pem, (size_t)cert_len, "client certificate", why, sizeof why) < 0
            || parse_key(&s->own_key, key_pem, (size_t)key_len, why, sizeof why) != 0
            || check_pair(&s->own_chain, &s->own_key, why, sizeof why) != 0) {
            err_set(e, 9, 0, 0, "%s", why);
            goto fail;
        }
        rc = mbedtls_ssl_conf_own_cert(&s->conf, &s->own_chain, &s->own_key);
        if (rc != 0) { finish_engine_error(s, e, rc, 0); goto fail; }
    }
    if (alpn != NULL && alpn[0] != 0) {
        /* One protocol per line; the caller has checked that none is empty or over 255 bytes. */
        size_t count = 1;
        for (const char* c = alpn; *c; c++) if (*c == '\n') count++;
        s->alpn_store = strdup(alpn);
        s->alpn_list = (const char**)calloc(count + 1, sizeof(char*));
        if (s->alpn_store == NULL || s->alpn_list == NULL) { err_set(e, 8, 0, 0, "out of memory"); goto fail; }
        size_t n = 0;
        char* save = NULL;
        for (char* tok = strtok_r(s->alpn_store, "\n", &save); tok != NULL; tok = strtok_r(NULL, "\n", &save)) {
            if (tok[0] == 0 || strlen(tok) > 255) { err_set(e, 9, 0, 0, "ALPN protocol %s", tok); goto fail; }
            s->alpn_list[n++] = tok;
        }
        s->alpn_list[n] = NULL;
        rc = mbedtls_ssl_conf_alpn_protocols(&s->conf, s->alpn_list);
        if (rc != 0) { finish_engine_error(s, e, rc, 0); goto fail; }
    }
    rc = mbedtls_ssl_setup(&s->ssl, &s->conf);
    if (rc != 0) { finish_engine_error(s, e, rc, 0); goto fail; }
    // An IP target sends no SNI. NULL still counts as the engine's "name decided", and the
    // verify callback checks the IP entries itself.
    rc = mbedtls_ssl_set_hostname(&s->ssl, s->target_is_ip ? NULL : name);
    if (rc != 0) { err_set(e, 9, 0, 0, "%s", name); goto fail; }
    mbedtls_ssl_set_bio(&s->ssl, s, send_cb, recv_cb, NULL);

    for (;;) {
        pthread_mutex_lock(&s->mu);
        rc = mbedtls_ssl_handshake(&s->ssl);
        pthread_mutex_unlock(&s->mu);
        if (rc == 0) break;
        if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
            int w = wait_fd(s->fd, rc == MBEDTLS_ERR_SSL_WANT_WRITE, deadline);
            if (w == 0) {
                err_set(e, 4, 0, 0, "TLS handshake with %s:%lld did not finish in %lld ms", host, (long long)port, (long long)timeout_ms);
                goto fail;
            }
            if (w < 0) { err_set(e, 6, 0, 0, "poll"); e->os_errno = errno; goto fail; }
            continue;
        }
        finish_engine_error(s, e, rc, 0);
        goto fail;
    }
    s->handshaken = 1;
    err_set(e, 0, 0, 0, NULL);
    pthread_mutex_lock(&g_slot_mu);
    slot->sess = s;
    pthread_mutex_unlock(&g_slot_mu);
    return 0;

fail:
    session_free(s);
    return -1;
}

int64_t blink_tls_open(blink_tls_slot* slot, blink_tls_err* e, const char* host, int64_t port, const char* name,
                       int64_t verify, const char* alpn, const char* roots_pem, int64_t roots_len,
                       const char* cert_pem, int64_t cert_len, const char* key_pem, int64_t key_len, int64_t timeout_ms) {
    return open_session(slot, e, host, port, name, verify, alpn, roots_pem, roots_len, cert_pem, cert_len, key_pem, key_len,
                        timeout_ms, -1, 0);
}

int64_t blink_tls_upgrade(blink_tls_slot* slot, blink_tls_err* e, int64_t fd, const char* host,
                          int64_t verify, const char* alpn, const char* roots_pem, int64_t roots_len,
                          const char* cert_pem, int64_t cert_len, const char* key_pem, int64_t key_len,
                          int64_t timeout_ms, int64_t io_timeout_ms) {
    int64_t port = 0;
    struct sockaddr_storage peer;
    socklen_t pl = sizeof peer;
    if (getpeername((int)fd, (struct sockaddr*)&peer, &pl) == 0) {
        if (peer.ss_family == AF_INET) port = ntohs(((struct sockaddr_in*)&peer)->sin_port);
        else if (peer.ss_family == AF_INET6) port = ntohs(((struct sockaddr_in6*)&peer)->sin6_port);
    }
    return open_session(slot, e, host, port, host, verify, alpn, roots_pem, roots_len, cert_pem, cert_len, key_pem, key_len,
                        timeout_ms, (int)fd, io_timeout_ms);
}

static int64_t op_closed(blink_tls_err* e) {
    err_set(e, 10, 0, 0, NULL);
    return -1;
}

int64_t blink_tls_read(blink_tls_slot* slot, blink_tls_err* e, uint8_t* buf, int64_t cap) {
    blink_tls_session* s = slot_acquire(slot);
    if (s == NULL) return op_closed(e);
    int64_t result;
    int64_t limit = __atomic_load_n(&s->timeout_ms, __ATOMIC_RELAXED);
    int64_t deadline = limit > 0 ? now_ms() + limit : -1;
    for (;;) {
        pthread_mutex_lock(&s->mu);
        if (s->closed) { pthread_mutex_unlock(&s->mu); result = op_closed(e); break; }
        if (s->eof == 1) { pthread_mutex_unlock(&s->mu); result = 0; break; }
        // A read of 0 means the transport ended with no close message; the engine
        // cannot be used after that, so the cut stays the answer of every later read.
        int rc = s->eof == 2 ? MBEDTLS_ERR_SSL_CONN_EOF : mbedtls_ssl_read(&s->ssl, buf, (size_t)cap);
        if (rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) s->eof = 1;
        if (rc == 0) { s->eof = 2; rc = MBEDTLS_ERR_SSL_CONN_EOF; }
        pthread_mutex_unlock(&s->mu);
        if (rc > 0) { result = rc; break; }
        if (rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) { result = 0; break; }
        if (rc == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
        if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
            int w = wait_fd(s->fd, rc == MBEDTLS_ERR_SSL_WANT_WRITE, deadline);
            if (w == 0) {
                err_set(e, 11, 0, 0, "TLS read from %s:%lld timed out after %lld ms", s->host, (long long)s->port, (long long)limit);
                result = -1;
                break;
            }
            if (w < 0) { err_set(e, 6, 0, 0, "poll"); e->os_errno = errno; result = -1; break; }
            continue;
        }
        result = finish_engine_error(s, e, rc, 1);
        break;
    }
    session_release(s);
    return result;
}

int64_t blink_tls_write(blink_tls_slot* slot, blink_tls_err* e, const uint8_t* buf, int64_t len) {
    blink_tls_session* s = slot_acquire(slot);
    if (s == NULL) return op_closed(e);
    int64_t result = 0;
    int64_t limit = __atomic_load_n(&s->timeout_ms, __ATOMIC_RELAXED);
    int64_t deadline = limit > 0 ? now_ms() + limit : -1;
    int64_t off = 0;
    while (off < len) {
        pthread_mutex_lock(&s->mu);
        if (s->closed) { pthread_mutex_unlock(&s->mu); result = op_closed(e); break; }
        int rc = mbedtls_ssl_write(&s->ssl, buf + off, (size_t)(len - off));
        pthread_mutex_unlock(&s->mu);
        if (rc > 0) { off += rc; continue; }
        if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
            int w = wait_fd(s->fd, rc == MBEDTLS_ERR_SSL_WANT_WRITE, deadline);
            if (w == 0) {
                err_set(e, 11, 0, 0, "TLS write to %s:%lld timed out after %lld ms", s->host, (long long)s->port, (long long)limit);
                result = -1;
                break;
            }
            if (w < 0) { err_set(e, 6, 0, 0, "poll"); e->os_errno = errno; result = -1; break; }
            continue;
        }
        result = finish_engine_error(s, e, rc, 1);
        break;
    }
    session_release(s);
    return result;
}

void blink_tls_set_timeout(blink_tls_slot* slot, int64_t ms) {
    blink_tls_session* s = slot_acquire(slot);
    if (s == NULL) return;
    __atomic_store_n(&s->timeout_ms, ms > 0 ? ms : 0, __ATOMIC_RELAXED);
    session_release(s);
}

int64_t blink_tls_alpn(blink_tls_slot* slot, char* out, int64_t cap) {
    blink_tls_session* s = slot_acquire(slot);
    if (s == NULL) return -1;
    int64_t n = -1;
    pthread_mutex_lock(&s->mu);
    const char* p = s->closed ? NULL : mbedtls_ssl_get_alpn_protocol(&s->ssl);
    if (p != NULL && (int64_t)strlen(p) < cap) {
        n = (int64_t)strlen(p);
        memcpy(out, p, (size_t)n + 1);
    }
    pthread_mutex_unlock(&s->mu);
    session_release(s);
    return n;
}

void blink_tls_close(blink_tls_slot* slot) {
    pthread_mutex_lock(&g_slot_mu);
    blink_tls_session* s = (blink_tls_session*)slot->sess;
    slot->sess = NULL;
    pthread_mutex_unlock(&g_slot_mu);
    if (s == NULL) return;
    pthread_mutex_lock(&s->mu);
    if (!s->closed) {
        s->closed = 1;
        if (s->handshaken) mbedtls_ssl_close_notify(&s->ssl);
    }
    pthread_mutex_unlock(&s->mu);
    shutdown(s->fd, SHUT_RDWR);
    session_release(s);
}
