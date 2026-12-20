/* Local TLS test server for the std.net TLS tests. Test-only: built by scripts/build_tls_fixture.sh
 * from the vendored Mbed TLS with tests/tls_fixture/fixture_mbedtls_config.h. */
#include <errno.h>
#include <stdarg.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"
#include "psa/crypto.h"
#include "runtime_tls.h"

enum mode { MODE_ECHO, MODE_SEND_DROP, MODE_SEND_CLOSE, MODE_HOLD, MODE_SILENT };

static FILE* g_log;
static int g_sni_seen;
static const char* g_http_reply;
static int g_http_drop;

static void log_line(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void log_line(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static void usage(void) {
    fprintf(stderr, "usage: tls_fixture_server --cert FILE --key FILE --port-file FILE --log-file FILE "
                    "[--alpn LIST] [--bind ADDR] [--client-ca FILE] [--version 1.2|1.3] [--starttls on] [--mode echo|send-drop|send-close|hold|silent] [--http-reply FILE] [--http-end notify|drop]\n");
    exit(2);
}

static int bio_send(void* ctx, const unsigned char* buf, size_t len) {
    int fd = *(int*)ctx;
    ssize_t n = send(fd, buf, len, MSG_NOSIGNAL);
    if (n >= 0) return (int)n;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_WRITE;
    return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int bio_recv(void* ctx, unsigned char* buf, size_t len) {
    int fd = *(int*)ctx;
    ssize_t n = recv(fd, buf, len, 0);
    if (n >= 0) return (int)n;
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_READ;
    return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int sni_cb(void* p, mbedtls_ssl_context* ssl, const unsigned char* name, size_t len) {
    (void)p; (void)ssl;
    g_sni_seen = 1;
    log_line("sni %.*s", (int)len, (const char*)name);
    return 0;
}

static int write_all(mbedtls_ssl_context* ssl, const unsigned char* buf, size_t len) {
    while (len > 0) {
        int n = mbedtls_ssl_write(ssl, buf, len);
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (n < 0) return n;
        buf += n;
        len -= (size_t)n;
    }
    return 0;
}

static void serve_after_handshake(mbedtls_ssl_context* ssl, int fd, enum mode mode) {
    unsigned char buf[4096 + 8];
    if (mode == MODE_SEND_DROP) {
        write_all(ssl, (const unsigned char*)"hello", 5);
        close(fd);
        return;
    }
    if (mode == MODE_SEND_CLOSE) {
        write_all(ssl, (const unsigned char*)"hello", 5);
        mbedtls_ssl_close_notify(ssl);
        close(fd);
        return;
    }
    for (;;) {
        int n;
        if (mode == MODE_ECHO) {
            memcpy(buf, "echo:", 5);
            n = mbedtls_ssl_read(ssl, buf + 5, 4096);
        } else {
            n = mbedtls_ssl_read(ssl, buf, 4096);
        }
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            mbedtls_ssl_close_notify(ssl);
            break;
        }
        if (n <= 0) break;
        if (mode == MODE_ECHO && write_all(ssl, buf, (size_t)n + 5) < 0) break;
    }
    close(fd);
}

/* Reads one HTTP request head, logs its request line, and answers with the bytes of the reply file.
 * The connection then ends with a close message, or with none when --http-end drop is set. */
static void serve_http_reply(mbedtls_ssl_context* ssl, int fd) {
    unsigned char req[8192];
    size_t have = 0;
    while (have < sizeof req - 1) {
        int n = mbedtls_ssl_read(ssl, req + have, sizeof req - 1 - have);
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (n <= 0) break;
        have += (size_t)n;
        req[have] = 0;
        if (strstr((const char*)req, "\r\n\r\n")) break;
    }
    req[have] = 0;
    char* eol = strstr((char*)req, "\r\n");
    if (eol) *eol = 0;
    log_line("request %s", (const char*)req);
    FILE* f = fopen(g_http_reply, "rb");
    if (f) {
        static unsigned char reply[1 << 16];
        size_t len;
        while ((len = fread(reply, 1, sizeof reply, f)) > 0) write_all(ssl, reply, len);
        fclose(f);
    }
    if (!g_http_drop) mbedtls_ssl_close_notify(ssl);
    close(fd);
}

/* --starttls: the client sends one plain text line before the handshake, and the server
 * answers READY and then starts TLS on the same socket. */
static int g_starttls = 0;

static void starttls_greeting(int fd) {
    char c;
    for (;;) {
        ssize_t n = read(fd, &c, 1);
        if (n <= 0 || c == '\n') break;
    }
    ssize_t w = write(fd, "READY\n", 6);
    (void)w;
    log_line("starttls");
}

static void handle(mbedtls_ssl_config* conf, int fd, enum mode mode) {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_init(&ssl);
    g_sni_seen = 0;
    log_line("accept");
    if (g_starttls) starttls_greeting(fd);
    if (mode == MODE_SILENT) {
        /* Takes the connection and never answers, so the client's handshake stalls. */
        sleep(30);
        close(fd);
        goto done;
    }
    if (mbedtls_ssl_setup(&ssl, conf) != 0) {
        log_line("handshake_failed %x", 0);
        close(fd);
        goto done;
    }
    mbedtls_ssl_set_bio(&ssl, &fd, bio_send, bio_recv, NULL);
    int rc;
    while ((rc = mbedtls_ssl_handshake(&ssl)) == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
    }
    if (rc != 0) {
        if (!g_sni_seen) log_line("sni none");
        log_line("handshake_failed %x", (unsigned)-rc);
        close(fd);
        goto done;
    }
    if (!g_sni_seen) log_line("sni none");
    const char* alpn = mbedtls_ssl_get_alpn_protocol(&ssl);
    log_line("alpn %s", alpn ? alpn : "none");
    const mbedtls_x509_crt* peer = mbedtls_ssl_get_peer_cert(&ssl);
    if (peer != NULL) {
        char subject[256];
        mbedtls_x509_dn_gets(subject, sizeof subject, &peer->subject);
        log_line("client_cert %s verify %x", subject, (unsigned)mbedtls_ssl_get_verify_result(&ssl));
    } else {
        log_line("client_cert none");
    }
    log_line("version %s", mbedtls_ssl_get_version_number(&ssl) == MBEDTLS_SSL_VERSION_TLS1_3 ? "TLSv1.3" : "TLSv1.2");
    if (g_http_reply) serve_http_reply(&ssl, fd);
    else serve_after_handshake(&ssl, fd, mode);
done:
    mbedtls_ssl_free(&ssl);
    log_line("closed");
}

int main(int argc, char** argv) {
    const char *cert = NULL, *key = NULL, *port_file = NULL, *log_file = NULL, *alpn_arg = NULL, *ver = NULL;
    const char *bind_arg = "127.0.0.1", *client_ca = NULL;
    enum mode mode = MODE_ECHO;
    for (int i = 1; i < argc; i++) {
        if (i + 1 >= argc) usage();
        const char* name = argv[i];
        const char* val = argv[++i];
        if (!strcmp(name, "--cert")) cert = val;
        else if (!strcmp(name, "--key")) key = val;
        else if (!strcmp(name, "--port-file")) port_file = val;
        else if (!strcmp(name, "--log-file")) log_file = val;
        else if (!strcmp(name, "--alpn")) alpn_arg = val;
        else if (!strcmp(name, "--bind")) bind_arg = val;
        else if (!strcmp(name, "--client-ca")) client_ca = val;
        else if (!strcmp(name, "--http-reply")) g_http_reply = val;
        else if (!strcmp(name, "--http-end")) {
            if (!strcmp(val, "drop")) g_http_drop = 1;
            else if (strcmp(val, "notify")) usage();
        }
        else if (!strcmp(name, "--starttls")) g_starttls = !strcmp(val, "on");
        else if (!strcmp(name, "--version")) {
            if (strcmp(val, "1.2") && strcmp(val, "1.3")) usage();
            ver = val;
        } else if (!strcmp(name, "--mode")) {
            if (!strcmp(val, "echo")) mode = MODE_ECHO;
            else if (!strcmp(val, "send-drop")) mode = MODE_SEND_DROP;
            else if (!strcmp(val, "send-close")) mode = MODE_SEND_CLOSE;
            else if (!strcmp(val, "hold")) mode = MODE_HOLD;
            else if (!strcmp(val, "silent")) mode = MODE_SILENT;
            else usage();
        } else usage();
    }
    if (!cert || !key || !port_file || !log_file) usage();

    signal(SIGPIPE, SIG_IGN);
    g_log = fopen(log_file, "a");
    if (!g_log) { perror("log-file"); return 1; }

    if (psa_crypto_init() != PSA_SUCCESS) { fprintf(stderr, "psa_crypto_init failed\n"); return 1; }

    mbedtls_ssl_config conf;
    mbedtls_x509_crt crt;
    mbedtls_pk_context pk;
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&crt);
    mbedtls_pk_init(&pk);

    int rc;
    if ((rc = mbedtls_x509_crt_parse_file(&crt, cert)) != 0) { fprintf(stderr, "cert: -0x%x\n", (unsigned)-rc); return 1; }
    if ((rc = mbedtls_pk_parse_keyfile(&pk, key, NULL, blink_tls_rng, NULL)) != 0) { fprintf(stderr, "key: -0x%x\n", (unsigned)-rc); return 1; }
    if ((rc = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)) != 0) {
        fprintf(stderr, "config: -0x%x\n", (unsigned)-rc);
        return 1;
    }
    mbedtls_ssl_conf_rng(&conf, blink_tls_rng, NULL);
    mbedtls_x509_crt client_roots;
    mbedtls_x509_crt_init(&client_roots);
    if (client_ca) {
        /* Asks the client for a certificate and accepts none too; the log tells what came. */
        if ((rc = mbedtls_x509_crt_parse_file(&client_roots, client_ca)) != 0) { fprintf(stderr, "client-ca: -0x%x\n", (unsigned)-rc); return 1; }
        mbedtls_ssl_conf_ca_chain(&conf, &client_roots, NULL);
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_OPTIONAL);
    } else {
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
    }
    if ((rc = mbedtls_ssl_conf_own_cert(&conf, &crt, &pk)) != 0) { fprintf(stderr, "own_cert: -0x%x\n", (unsigned)-rc); return 1; }
    mbedtls_ssl_conf_sni(&conf, sni_cb, NULL);

    if (ver) {
        mbedtls_ssl_protocol_version v = !strcmp(ver, "1.2") ? MBEDTLS_SSL_VERSION_TLS1_2 : MBEDTLS_SSL_VERSION_TLS1_3;
        mbedtls_ssl_conf_min_tls_version(&conf, v);
        mbedtls_ssl_conf_max_tls_version(&conf, v);
    }

    /* Mbed TLS keeps the pointer, so the list and its strings live for the whole run. */
    static const char* alpn_list[17];
    if (alpn_arg) {
        char* copy = strdup(alpn_arg);
        int n = 0;
        for (char* tok = strtok(copy, ","); tok && n < 16; tok = strtok(NULL, ",")) alpn_list[n++] = tok;
        alpn_list[n] = NULL;
        if ((rc = mbedtls_ssl_conf_alpn_protocols(&conf, alpn_list)) != 0) { fprintf(stderr, "alpn: -0x%x\n", (unsigned)-rc); return 1; }
    }

    int v6 = strchr(bind_arg, ':') != NULL;
    int lfd = socket(v6 ? AF_INET6 : AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_storage addr;
    memset(&addr, 0, sizeof addr);
    if (v6) {
        struct sockaddr_in6* a6 = (struct sockaddr_in6*)&addr;
        a6->sin6_family = AF_INET6;
        if (inet_pton(AF_INET6, bind_arg, &a6->sin6_addr) != 1) usage();
    } else {
        struct sockaddr_in* a4 = (struct sockaddr_in*)&addr;
        a4->sin_family = AF_INET;
        if (inet_pton(AF_INET, bind_arg, &a4->sin_addr) != 1) usage();
    }
    if (bind(lfd, (struct sockaddr*)&addr, sizeof addr) != 0 || listen(lfd, 16) != 0) { perror("listen"); return 1; }
    socklen_t alen = sizeof addr;
    getsockname(lfd, (struct sockaddr*)&addr, &alen);
    int port_num = ntohs(v6 ? ((struct sockaddr_in6*)&addr)->sin6_port : ((struct sockaddr_in*)&addr)->sin_port);

    char tmp[4096];
    snprintf(tmp, sizeof tmp, "%s.tmp", port_file);
    FILE* pf = fopen(tmp, "w");
    if (!pf) { perror("port-file"); return 1; }
    fprintf(pf, "%d\n", port_num);
    fclose(pf);
    if (rename(tmp, port_file) != 0) { perror("rename"); return 1; }

    for (;;) {
        int fd = accept(lfd, NULL, NULL);
        if (fd < 0) {
            if (errno == EINTR) continue;
            perror("accept");
            return 1;
        }
        handle(&conf, fd, mode);
    }
}
