#ifndef BLINK_RUNTIME_TCP_H
#define BLINK_RUNTIME_TCP_H

#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>

/* TcpSocket, TcpListener and the std.net Unix sockets hold a pointer to one of these boxes,
 * never the bare fd. Close takes the fd out and leaves the GC-owned box alive, so every copy
 * of a handle sees the closed state and a second close cannot reach an fd number the OS has
 * given to a new socket. The box is never in an arena: promotion copies the handle out of a
 * `with arena` block but cannot copy an opaque box, so an arena box would die at the `}`. */
typedef struct {
    int64_t fd;            /* -1 once closed, -2 once upgraded to TLS, -3 while an upgrade stores its site */
    int64_t timeout_ms;    /* the last set_timeout value, 0 when none */
    const char* upgraded_at; /* file:line:col of the tls_upgrade call; stored by the one upgrade that won, before fd becomes -2 */
} blink_tcp_handle;

BLINK_RT_FN blink_tcp_handle* blink_tcp_handle_new(int64_t fd);
#ifndef BLINK_RUNTIME_DECLS_ONLY
/* The box holds a pointer to the upgrade site text, so the collector must scan it. */
BLINK_RT_FN blink_tcp_handle* blink_tcp_handle_new(int64_t fd) {
    blink_tcp_handle* h = (blink_tcp_handle*)blink_alloc_in(NULL, sizeof(blink_tcp_handle));
    h->fd = fd < 0 ? -1 : fd;
    return h;
}
#endif

/* The fd, or -1 once the handle was closed. A handle that was upgraded to TLS panics: every
 * method of the old stream reads the fd here, so this is the one place that names the upgrade
 * site. The hot path is one load and one compare. */
BLINK_RT_FN int64_t blink_tcp_handle_fd(blink_tcp_handle* h);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_UNUSED static void blink_tcp_handle_upgraded_panic(blink_tcp_handle* h) {
    /* The winner publishes -2 right after it stores the site, so wait out the -3 between. */
    while (__atomic_load_n(&h->fd, __ATOMIC_ACQUIRE) == -3) { }
    __blink_panic_dispatch(blink_str_format("panic: TcpStream was upgraded to TLS at %s; use the TlsStream", h->upgraded_at ? h->upgraded_at : "<unknown>"));
}
BLINK_RT_FN int64_t blink_tcp_handle_fd(blink_tcp_handle* h) {
    if (!h) return -1;
    int64_t v = __atomic_load_n(&h->fd, __ATOMIC_ACQUIRE);
    if (__builtin_expect(v >= 0, 1)) return v;
    if (v == -2 || v == -3) blink_tcp_handle_upgraded_panic(h);
    return -1;
}
#endif

/* The exchange lets exactly one close, of any copy on any thread, get the live fd. A close
 * after an upgrade must leave the upgrade mark, so it takes the fd only while it is live. */
BLINK_RT_FN int64_t blink_tcp_handle_take(blink_tcp_handle* h);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_tcp_handle_take(blink_tcp_handle* h) {
    if (!h) return -1;
    int64_t v = __atomic_load_n(&h->fd, __ATOMIC_ACQUIRE);
    while (v >= 0) {
        if (__atomic_compare_exchange_n(&h->fd, &v, (int64_t)-1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return v;
    }
    return -1;
}
#endif

/* Records the value that set_timeout was given, so an upgrade can carry it over. */
BLINK_RT_FN void blink_tcp_handle_note_timeout(blink_tcp_handle* h, int64_t ms);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_tcp_handle_note_timeout(blink_tcp_handle* h, int64_t ms) {
    if (h && ms > 0) __atomic_store_n(&h->timeout_ms, ms, __ATOMIC_RELEASE);
}
#endif

/* Marks the handle as upgraded and takes the fd out of it. The one upgrade that wins the
 * exchange claims the handle with -3, stores its site, and then publishes -2, so a loser
 * never overwrites the site and a method that sees the mark reads the winner's site. Returns
 * the fd, -1 when the handle was closed, and panics when it was upgraded already. The
 * timeout goes out through timeout_ms. The exchange lets exactly one upgrade, of any copy
 * on any thread, take the fd. */
BLINK_RT_FN int64_t blink_tcp_handle_upgrade(blink_tcp_handle* h, const char* site, int64_t* timeout_ms);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_tcp_handle_upgrade(blink_tcp_handle* h, const char* site, int64_t* timeout_ms) {
    if (!h) return -1;
    int64_t v = __atomic_load_n(&h->fd, __ATOMIC_ACQUIRE);
    while (v >= 0) {
        if (__atomic_compare_exchange_n(&h->fd, &v, (int64_t)-3, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&h->upgraded_at, site, __ATOMIC_RELEASE);
            *timeout_ms = __atomic_load_n(&h->timeout_ms, __ATOMIC_ACQUIRE);
            __atomic_store_n(&h->fd, (int64_t)-2, __ATOMIC_RELEASE);
            return v;
        }
    }
    if (v == -2 || v == -3) blink_tcp_handle_upgraded_panic(h);
    return -1;
}
#endif

/* Where send() has no MSG_NOSIGNAL (macOS), the socket itself must be told not to raise
   SIGPIPE. Set on each fd, since accept() need not pass the option on. Shared with the
   Unix sockets of runtime_unix_socket.h. */
BLINK_RT_FN void blink_socket_nosigpipe(int fd);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_socket_nosigpipe(int fd) {
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#else
    (void)fd;
#endif
}
#endif

/* A write to a socket whose peer is gone returns -1 with EPIPE. A plain write(2) would
   raise SIGPIPE and end the process. Returns 0 when all len bytes went out, -2 when the send
   timeout ended the call, else -1. */
BLINK_RT_FN int blink_tcp_send_all(int64_t fd, const char* data, int64_t len);
#ifndef BLINK_RUNTIME_DECLS_ONLY

/* The receive timeout of fd in ms, or -1 for none. */
BLINK_UNUSED static int blink_sock_rcv_timeout_ms(int fd) {
    struct timeval tv;
    socklen_t tl = sizeof(tv);
    if (getsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, &tl) == 0 && (tv.tv_sec || tv.tv_usec)) {
        return (int)(tv.tv_sec * 1000 + (tv.tv_usec + 999) / 1000);
    }
    return -1;
}

/* recv(2) that a stop of the scope can end while nothing has arrived. It always polls first, so a
   signal never ends a receive timeout early. It polls in slices, then reads with MSG_DONTWAIT: a task that lost the
   bytes to another reader goes back to the wait and never blocks in recv, where no stop reaches
   it. The receive timeout counts once, across the waits. A stop sets *stopped and returns -1; the
   timeout returns -1 with EAGAIN, as the blocking recv does. Once bytes are taken the caller does
   not check the stop again, so no byte is taken and then dropped: such a read passes a NULL
   `stopped` and its poll ignores the stop. */
BLINK_UNUSED static ssize_t blink_sock_recv(int fd, void* buf, size_t n, int flags, int* stopped) {
    if (n == 0) return 0;
    int64_t limit = blink_sock_rcv_timeout_ms(fd);
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        int64_t left = -1;
        if (limit >= 0) {
            struct timespec t1;
            clock_gettime(CLOCK_MONOTONIC, &t1);
            int64_t spent = blink_elapsed_ms(&t0, &t1);
            left = limit - spent;
            if (left < 0) left = 0;
        }
        struct pollfd p;
        p.fd = fd;
        p.events = POLLIN;
        p.revents = 0;
        int rc = stopped ? blink_stoppable_poll(&p, 1, (int)left)
                         : poll(&p, 1, (int)left);
        if (rc == -2) { *stopped = 1; return -1; }
        if (rc == 0 && left == 0 && limit >= 0) { errno = EAGAIN; return -1; }
        if (rc > 0) {
            ssize_t r = recv(fd, buf, n, flags | MSG_DONTWAIT);
            if (r >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) return r;
        } else if (rc < 0 && errno != EINTR) {
            return -1;
        }
    }
}
/* EAGAIN ends a call on a blocking socket because of its timeout only when one is set. */
BLINK_UNUSED static int blink_sock_timed_out(int fd, int err, int optname) {
    if (err != EAGAIN && err != EWOULDBLOCK) return 0;
    struct timeval tv;
    socklen_t tl = sizeof(tv);
    return getsockopt(fd, SOL_SOCKET, optname, &tv, &tl) == 0 && (tv.tv_sec || tv.tv_usec);
}

BLINK_UNUSED static int blink_tcp_send_all_blocking(int64_t fd, const char* data, int64_t len) {
#ifdef MSG_NOSIGNAL
    int flags = MSG_NOSIGNAL;
#else
    int flags = 0;
#endif
    int64_t total = 0;
    while (total < len) {
        ssize_t n = send((int)fd, data + total, (size_t)(len - total), flags);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && blink_sock_timed_out((int)fd, errno, SO_SNDTIMEO)) return -2;
        if (n <= 0) return -1;
        total += (int64_t)n;
    }
    return 0;
}

BLINK_RT_FN int blink_tcp_send_all(int64_t fd, const char* data, int64_t len) {
    int w = blink_foreign_wait_enter();
    int r = blink_tcp_send_all_blocking(fd, data, len);
    blink_foreign_wait_exit(w);
    return r;
}
#endif

/* Returns the fd, -1 when the port is out of range, -(1000 + errno) when the socket, bind, listen or
   fcntl call failed, and -2 when host does not resolve. The host is never replaced by INADDR_ANY: a
   caller that wants every interface says "0.0.0.0". */
BLINK_RT_FN int64_t blink_tcp_listen(const char* host, int64_t port);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_UNUSED static int64_t blink_tcp_listen_blocking(const char* host, int64_t port) {
    if (port < 0 || port > 65535) return -1;
    if (host[0] == '\0') return -2;
    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%lld", (long long)port);
    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    int gai = getaddrinfo(host, port_str, &hints, &res);
    if (gai != 0) return -2;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        int e = errno;
        freeaddrinfo(res);
        return -(1000 + (int64_t)(e ? e : EIO));
    }
    blink_socket_nosigpipe(fd);
    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    if (bind(fd, res->ai_addr, res->ai_addrlen) < 0) {
        int e = errno;
        freeaddrinfo(res);
        close(fd);
        return -(1000 + (int64_t)(e ? e : EIO));
    }
    freeaddrinfo(res);
    if (listen(fd, 128) < 0) {
        int e = errno;
        close(fd);
        return -(1000 + (int64_t)(e ? e : EIO));
    }
    int lfl = fcntl(fd, F_GETFL);
    if (lfl < 0 || fcntl(fd, F_SETFL, lfl | O_NONBLOCK) < 0) {
        int e = errno;
        close(fd);
        return -(1000 + (int64_t)(e ? e : EIO));
    }
    return (int64_t)fd;
}

BLINK_RT_FN int64_t blink_tcp_listen(const char* host, int64_t port) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_tcp_listen_blocking(host, port);
    blink_foreign_wait_exit(w);
    return r;
}
#endif

BLINK_RT_FN int64_t blink_tcp_accept(int64_t listen_fd);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_UNUSED static int64_t blink_tcp_accept_blocking(int64_t listen_fd, int* stopped) {
    for (;;) {
        struct pollfd p;
        p.fd = (int)listen_fd;
        p.events = POLLIN;
        p.revents = 0;
        int rc = blink_stoppable_poll(&p, 1, -1);
        if (rc == -2) { *stopped = 1; return -1; }
        if (rc < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        /* The listener never blocks: a second task that woke for the same client goes back to the
           wait, where a stop reaches it. The client fd blocks, whatever the listener is. */
        int client = accept((int)listen_fd, NULL, NULL);
        if (client < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK || errno == ECONNABORTED) continue;
            /* A failure that stays (EMFILE) would make a caller that loops on accept spin. */
            struct timespec backoff = { 0, 10000000 };
            nanosleep(&backoff, NULL);
            return -1;
        }
        int fl = fcntl(client, F_GETFL);
        if (fl >= 0 && (fl & O_NONBLOCK)) fcntl(client, F_SETFL, fl & ~O_NONBLOCK);
        blink_socket_nosigpipe(client);
        return (int64_t)client;
    }
}

BLINK_RT_FN int64_t blink_tcp_accept(int64_t listen_fd) {
    int w = blink_foreign_wait_enter();
    int stopped = 0;
    int64_t r = blink_tcp_accept_blocking(listen_fd, &stopped);
    blink_foreign_wait_exit(w);
    if (stopped) blink_stop_unwind();
    return r;
}
#endif

BLINK_RT_FN const char* blink_tcp_read(int64_t fd, int64_t max_bytes);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_UNUSED static const char* blink_tcp_read_blocking(int64_t fd, int64_t max_bytes, int* stopped) {
    if (max_bytes < 0) max_bytes = 0;
    char* buf = blink_str_alloc(max_bytes);
    ssize_t n = blink_sock_recv((int)fd, buf, (size_t)max_bytes, 0, stopped);
    if (*stopped) return "";
    if (n < 0) n = 0;
    const char* nul = n > 0 ? (const char*)memchr(buf, 0, (size_t)n) : NULL;
    blink_str_shrink(buf, nul ? (int64_t)(nul - buf) : (int64_t)n);
    blink_str_count_and_set_cps(buf);
    return buf;
}

BLINK_RT_FN const char* blink_tcp_read(int64_t fd, int64_t max_bytes) {
    int w = blink_foreign_wait_enter();
    int stopped = 0;
    const char* r = blink_tcp_read_blocking(fd, max_bytes, &stopped);
    blink_foreign_wait_exit(w);
    if (stopped) blink_stop_unwind();
    return r;
}
#endif

BLINK_RT_FN void blink_tcp_write(int64_t fd, const char* data);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_tcp_write(int64_t fd, const char* data) {
    (void)blink_tcp_send_all(fd, data, blink_str_len(data));
}
#endif

/* Binary-safe read: returns a blink_bytes with up to max_bytes read from fd.
   No null-termination, no strlen — b->len is the authoritative size. Uses a
   single read() call matching tcp_read semantics. On error, sets b->len to -1,
   or to -2 when the receive timeout ended the call, so the Blink wrapper can tell
   both from EOF (len == 0). */
BLINK_RT_FN blink_bytes* blink_tcp_read_bytes(int64_t fd, int64_t max_bytes);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_UNUSED static blink_bytes* blink_tcp_read_bytes_blocking(int64_t fd, int64_t max_bytes, int* stopped) {
    blink_bytes* b = blink_bytes_new();
    if (max_bytes <= 0) return b;
    blinkrt_bytes_reserve(b, max_bytes);
    ssize_t n = blink_sock_recv((int)fd, b->data, (size_t)max_bytes, 0, stopped);
    if (*stopped) return b;
    if (n < 0) {
        b->len = blink_sock_timed_out((int)fd, errno, SO_RCVTIMEO) ? -2 : -1;
    } else {
        b->len = (int64_t)n;
    }
    return b;
}

BLINK_RT_FN blink_bytes* blink_tcp_read_bytes(int64_t fd, int64_t max_bytes) {
    int w = blink_foreign_wait_enter();
    int stopped = 0;
    blink_bytes* r = blink_tcp_read_bytes_blocking(fd, max_bytes, &stopped);
    blink_foreign_wait_exit(w);
    if (stopped) blink_stop_unwind();
    return r;
}
#endif

/* Binary-safe write: writes exactly b->len bytes from the buffer, looping on
   partial writes. Returns 0 on full success, -2 on a send timeout, -1 on any other
   write error. */
BLINK_RT_FN int64_t blink_tcp_write_bytes(int64_t fd, blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_tcp_write_bytes(int64_t fd, blink_bytes* b) {
    return blink_tcp_send_all(fd, (const char*)b->data, b->len);
}
#endif

/* Test-only helper: AF_UNIX socketpair encoded as (a << 32) | b. Test code
   unpacks both halves. Avoids pulling in fork/thread machinery just for a
   binary round-trip smoke test. */
BLINK_RT_FN int64_t blinkrt_socketpair_packed(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blinkrt_socketpair_packed(void) {
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) < 0) return -1;
    return ((int64_t)(uint32_t)fds[0] << 32) | (int64_t)(uint32_t)fds[1];
}
#endif

BLINK_RT_FN void blink_tcp_close(int64_t fd);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_tcp_close(int64_t fd) {
    close((int)fd);
}
#endif

BLINK_RT_FN int64_t blink_tcp_connect(const char* host, int64_t port);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_UNUSED static int64_t blink_tcp_connect_blocking(const char* host, int64_t port) {
    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%lld", (long long)port);
    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    int gai = getaddrinfo(host, port_str, &hints, &res);
    if (gai != 0) return -2;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }
    if (connect(fd, res->ai_addr, res->ai_addrlen) < 0) {
        int err = errno;
        freeaddrinfo(res);
        close(fd);
        if (err == ETIMEDOUT) return -3;
        return -1;
    }
    freeaddrinfo(res);
    blink_socket_nosigpipe(fd);
    return (int64_t)fd;
}

BLINK_RT_FN int64_t blink_tcp_connect(const char* host, int64_t port) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_tcp_connect_blocking(host, port);
    blink_foreign_wait_exit(w);
    return r;
}
#endif

BLINK_RT_FN void blink_tcp_set_timeout(int64_t fd, int64_t ms);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_tcp_set_timeout(int64_t fd, int64_t ms) {
    if (ms <= 0) return;
    struct timeval tv;
    tv.tv_sec = (time_t)(ms / 1000);
    tv.tv_usec = (long)((ms % 1000) * 1000);
    setsockopt((int)fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt((int)fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}
#endif

BLINK_RT_FN const char* blink_tcp_read_all(int64_t fd);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_UNUSED static const char* blink_tcp_read_all_blocking(int64_t fd, int* stopped) {
    int64_t cap = 4096;
    int64_t len = 0;
    char* buf = (char*)blink_alloc_atomic(cap);
    while (1) {
        if (len + 1024 > cap) {
            buf = (char*)blink_realloc(buf, cap, cap * 2);
            cap *= 2;
        }
        /* Only the wait before the first byte may end on a stop: later bytes are taken already. */
        ssize_t n = len == 0 ? blink_sock_recv((int)fd, buf, (size_t)(cap - 1), 0, stopped)
                             : blink_sock_recv((int)fd, buf + len, (size_t)(cap - len - 1), 0, NULL);
        if (*stopped) return "";
        if (n <= 0) break;
        len += n;
    }
    return blink_str_from_bytes(buf, len);
}

BLINK_RT_FN const char* blink_tcp_read_all(int64_t fd) {
    int w = blink_foreign_wait_enter();
    int stopped = 0;
    const char* r = blink_tcp_read_all_blocking(fd, &stopped);
    blink_foreign_wait_exit(w);
    if (stopped) blink_stop_unwind();
    return r;
}
#endif

#endif
