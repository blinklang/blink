#ifndef BLINK_RUNTIME_HTTP_SERVER_H
#define BLINK_RUNTIME_HTTP_SERVER_H

/* The connections of one net.serve call (spec §4.4.2 *Server limits*). One thread, the one that
   calls blink_http_server_next, accepts clients, reads requests and looks at the clocks. A task
   gets a request only when all of it is here, so a slow or idle client holds no thread. */

#include <netinet/tcp.h>
#include <sys/ioctl.h>

#define BLINK_HTTP_DONE 0
#define BLINK_HTTP_REQUEST 1
#define BLINK_HTTP_BAD 2
#define BLINK_HTTP_HEAD_TOO_LARGE 3
#define BLINK_HTTP_BODY_TOO_LARGE 4
#define BLINK_HTTP_READ_TIMEOUT 5
#define BLINK_HTTP_HANDLER_TIMEOUT 6
#define BLINK_HTTP_DRAIN_TIMEOUT 7
/* The drain started, and it reached its deadline with open requests. These two have no exchange. */
#define BLINK_HTTP_DRAIN_START 8
#define BLINK_HTTP_DRAIN_PASSED 9
/* The drain deadline passed before the whole request was here. */
#define BLINK_HTTP_DRAIN_UNREAD 10

/* The loop looks at its clocks and at a stop of its scope this often. */
#define BLINK_HTTP_TICK_MS 25
/* After a refusal the server drops what the client still sends for this long: a close with unread
   bytes makes the kernel send a reset, and the client can lose the response. */
#define BLINK_HTTP_LINGER_NS 2000000000LL
#define BLINK_HTTP_ACCEPT_PAUSE_NS 100000000LL
#define BLINK_HTTP_CHUNK_LINE_MAX 4096
/* Bytes that one connection may read in one pass, so a fast sender does not hold up the others. */
#define BLINK_HTTP_PASS_BYTES 262144
#define BLINK_HTTP_PEEK 16384

enum { BLINK_HTTP_READING, BLINK_HTTP_IDLE, BLINK_HTTP_BUSY, BLINK_HTTP_LINGER, BLINK_HTTP_CLOSED };

enum {
    BLINK_HTTP_IN_HEAD, BLINK_HTTP_IN_BODY,
    BLINK_HTTP_CHUNK_SIZE, BLINK_HTTP_CHUNK_SIZE_LF, BLINK_HTTP_CHUNK_DATA,
    BLINK_HTTP_CHUNK_CR, BLINK_HTTP_CHUNK_LF,
    BLINK_HTTP_TRAILER, BLINK_HTTP_TRAILER_LINE, BLINK_HTTP_TRAILER_LF, BLINK_HTTP_LAST_LF
};

struct blink_http_server;
struct blink_http_conn;

/* One request and its response. A handler that the server stopped waiting for keeps its exchange
   while the connection goes on to the next one. */
typedef struct blink_http_exchange {
    struct blink_http_server* server;
    struct blink_http_conn* conn;
    struct blink_http_exchange* next;
    blink_bytes* head;
    blink_bytes* body;
    const char* problem;
    int kind;
    int part;
    int keep;
    int64_t left;
    int chunk_digits;
    int chunk_ext;
    int64_t line_bytes;
    int64_t trailer_bytes;
    int64_t handler_deadline;
    int queued;
    int expired;
    int started;
    int running;
} blink_http_exchange;

typedef struct blink_http_conn {
    int fd;
    int state;
    int64_t since;
    int64_t deadline;
    blink_http_exchange* ex;
} blink_http_conn;

typedef struct blink_http_server {
    blink_signal_server signals;
    pthread_mutex_t mu;
    blink_tcp_handle* listener;
    int wake_r;
    int wake_w;
    int polling;
    int64_t read_ns;
    int64_t idle_ns;
    int64_t write_ns;
    int64_t handler_ns;
    int64_t header_bytes;
    int64_t body_bytes;
    int64_t connections;
    /* Clients still to accept, or -1 for a server with no end. A server with a count answers one
       request on each connection and does not close the listener. */
    int64_t accept_left;
    int64_t accept_after;
    blink_http_conn** conns;
    int64_t conn_count;
    int64_t conn_cap;
    int64_t open;
    struct pollfd* fds;
    blink_http_conn** polled;
    int64_t fds_cap;
    blink_http_exchange* ready;
    blink_http_exchange* ready_last;
    blink_http_exchange* current;
    int closed;
    /* The drain (spec §4.4.2 *Stopping a server*). stop_cause is a signal number, or
       BLINK_HTTP_STOP_ON, and 0 while nothing has asked for a stop. */
    int64_t drain_ns;
    blink_channel* stop_on;
    int holds;
    int signalled;
    int stop_cause;
    int stopping;
    int drain_passed;
    int64_t drain_from;
    int64_t drain_deadline;
    int64_t open_requests;
    /* How many of open_requests have a handler that runs, at the drain deadline. */
    int64_t open_handlers;
    /* Exchanges that next gave out and whose task has not ended. */
    int64_t tasks;
    int64_t sent_408;
    int64_t sent_413;
    int64_t sent_431;
} blink_http_server;

#define BLINK_HTTP_STOP_ON (-1)

BLINK_RT_FN blink_http_server* blink_http_server_new(int64_t read_ns, int64_t idle_ns, int64_t write_ns, int64_t handler_ns, int64_t header_bytes, int64_t body_bytes, int64_t connections, int64_t drain_ns, int64_t accept_count);
BLINK_RT_FN void blink_http_server_accept_from(blink_http_server* s, blink_tcp_handle* listener);
BLINK_RT_FN int64_t blink_http_server_next(blink_http_server* s);
BLINK_RT_FN blink_http_exchange* blink_http_server_exchange(blink_http_server* s);
BLINK_RT_FN void blink_http_server_close(blink_http_server* s);
BLINK_RT_FN blink_channel* blink_http_stop_channel(blink_channel* ch);
BLINK_RT_FN void blink_http_server_stop_on(blink_http_server* s, blink_channel* ch);
BLINK_RT_FN int64_t blink_http_server_hold_signals(blink_http_server* s);
BLINK_RT_FN const char* blink_http_server_stop_cause(blink_http_server* s);
BLINK_RT_FN const char* blink_http_server_ends_on(blink_http_server* s);
BLINK_RT_FN int64_t blink_http_server_open_requests(blink_http_server* s);
BLINK_RT_FN int64_t blink_http_server_open_handlers(blink_http_server* s);
BLINK_RT_FN int64_t blink_http_server_drain_time(blink_http_server* s);
BLINK_RT_FN int64_t blink_http_server_sent(blink_http_server* s, int64_t status);
BLINK_RT_FN blink_bytes* blink_http_exchange_head(blink_http_exchange* ex);
BLINK_RT_FN blink_bytes* blink_http_exchange_body(blink_http_exchange* ex);
BLINK_RT_FN const char* blink_http_exchange_problem(blink_http_exchange* ex);
BLINK_RT_FN int64_t blink_http_exchange_handler_limit(blink_http_exchange* ex);
BLINK_RT_FN int64_t blink_http_exchange_keeps(blink_http_exchange* ex);
BLINK_RT_FN void blink_http_exchange_count(blink_http_exchange* ex, int64_t status);
BLINK_RT_FN int64_t blink_http_handler_start(blink_http_exchange* ex);
BLINK_RT_FN int64_t blink_http_handler_end(blink_http_exchange* ex);
BLINK_RT_FN int64_t blink_http_respond(blink_http_exchange* ex, int64_t late, int64_t closing, blink_bytes* data);
BLINK_RT_FN void blink_http_exchange_done(blink_http_exchange* ex);

#ifndef BLINK_RUNTIME_DECLS_ONLY

/* A wait of the server on its sockets gives the slot back like a foreign wait, but takes no place
   under BLINK_MAX_FOREIGN_WAITS (§4.4.2 *Waits of the server*). */
static int blink_http_wait_enter(void) {
    blink_threadpool* pool = __blink_pool;
    if (__blink_in_foreign || !pool || !__blink_holds_slot) return 0;
    pthread_mutex_lock(&pool->mutex);
    blink_slot_give_locked(pool);
    pool->foreign_waiting++;
    int grown = blink_threadpool_grow_locked(pool);
    int n = pool->workers;
    if (pool->slot_waiters > 0) pthread_cond_signal(&pool->slot_cond);
    if (pool->queued > 0) pthread_cond_signal(&pool->cond);
    if (!grown) {
        pool->foreign_waiting--;
        blink_slot_take_locked(pool);
        pthread_mutex_unlock(&pool->mutex);
        blink_threadpool_grow_failed(n);
    }
    pthread_mutex_unlock(&pool->mutex);
    __blink_in_foreign = 1;
    return 1;
}

static void blink_http_wait_exit(int entered) {
    if (!entered) return;
    blink_threadpool* pool = __blink_pool;
    __blink_in_foreign = 0;
    pthread_mutex_lock(&pool->mutex);
    pool->foreign_waiting--;
    blink_slot_take_locked(pool);
    pthread_mutex_unlock(&pool->mutex);
}

static int64_t blink_http_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
}

/* A limit near the largest Int must not wrap round to a time in the past. */
static int64_t blink_http_after(int64_t now, int64_t ns) {
    return ns > INT64_MAX - now ? INT64_MAX : now + ns;
}

static int blink_http_again(int e) {
    return e == EAGAIN || e == EWOULDBLOCK || e == EINTR;
}

static void blink_http_fd_flags(int fd) {
    int fl = fcntl(fd, F_GETFL);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int fdfl = fcntl(fd, F_GETFD);
    if (fdfl >= 0) fcntl(fd, F_SETFD, fdfl | FD_CLOEXEC);
}

/* Caller holds s->mu. */
static void blink_http_wake(blink_http_server* s) {
    if (!s->polling || s->wake_w < 0) return;
    s->polling = 0;
    ssize_t n = write(s->wake_w, "w", 1);
    (void)n;
}

static void blink_http_conn_close(blink_http_server* s, blink_http_conn* c) {
    if (c->state == BLINK_HTTP_CLOSED) return;
    close(c->fd);
    c->fd = -1;
    c->state = BLINK_HTTP_CLOSED;
    c->ex = NULL;
    s->open--;
}

static blink_http_exchange* blink_http_exchange_new(blink_http_server* s, blink_http_conn* c) {
    blink_http_exchange* ex = (blink_http_exchange*)blink_alloc_shared(sizeof(blink_http_exchange));
    memset(ex, 0, sizeof *ex);
    ex->server = s;
    ex->conn = c;
    ex->head = blink_bytes_new();
    ex->body = blink_bytes_new();
    ex->problem = BLINK_STR_EMPTY;
    c->ex = ex;
    return ex;
}

/* The other kinds are answers of the server to bytes that made no request. */
static int blink_http_has_request(int kind) {
    return kind == BLINK_HTTP_REQUEST || kind == BLINK_HTTP_HANDLER_TIMEOUT || kind == BLINK_HTTP_DRAIN_TIMEOUT;
}

/* The connection waits for a task from here on, and the loop does not read from it. */
static void blink_http_ready(blink_http_server* s, blink_http_exchange* ex, int kind) {
    ex->kind = kind;
    ex->queued = 1;
    if (!blink_http_has_request(kind)) ex->keep = 0;
    ex->conn->state = BLINK_HTTP_BUSY;
    ex->next = NULL;
    if (s->ready_last) s->ready_last->next = ex;
    else s->ready = ex;
    s->ready_last = ex;
}

static int blink_http_bad(blink_http_exchange* ex, const char* why) {
    ex->problem = blink_str_from_bytes_gc(why, (int64_t)strlen(why));
    return BLINK_HTTP_BAD;
}

static void blink_http_append(blink_bytes* b, const uint8_t* p, int64_t n) {
    if (n <= 0) return;
    blinkrt_bytes_reserve(b, n);
    memcpy(b->data + b->len, p, (size_t)n);
    b->len += n;
}

static int blink_http_same(const uint8_t* p, int64_t n, const char* word) {
    return n == (int64_t)strlen(word) && strncasecmp((const char*)p, word, (size_t)n) == 0;
}

static void blink_http_trim(const uint8_t** p, int64_t* n) {
    while (*n > 0 && (**p == ' ' || **p == '\t')) { (*p)++; (*n)--; }
    while (*n > 0 && ((*p)[*n - 1] == ' ' || (*p)[*n - 1] == '\t')) (*n)--;
}

static int blink_http_token(const uint8_t* p, int64_t n) {
    for (int64_t i = 0; i < n; i++) {
        uint8_t c = p[i];
        int alnum = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (!alnum && (c == 0 || !strchr("!#$%&'*+-.^_`|~", c))) return 0;
    }
    return n > 0;
}

/* A proxy in front can read a bare LF, a folded line or a malformed name in its own way, and then
   the two do not agree on where the request ends. */
static const char* blink_http_line_fault(const uint8_t* h, int64_t n) {
    for (int64_t i = 0; i < n; i++) {
        if (h[i] == 0) return "the head has a NUL byte";
        if (h[i] == '\n' && (i == 0 || h[i - 1] != '\r')) return "a line of the head ends with a bare LF";
        if (h[i] == '\r' && (i + 1 == n || h[i + 1] != '\n')) return "a line of the head has a bare CR";
    }
    return NULL;
}

/* Reads the lines that say where the body ends and if the connection stays open. Returns 0 to
   read a body, or the kind of the exchange. */
static int blink_http_framing(blink_http_server* s, blink_http_exchange* ex) {
    const uint8_t* h = ex->head->data;
    int64_t n = ex->head->len;
    int64_t length = -1;
    int chunked = 0, encodings = 0, wants_close = 0, wants_keep = 0;
    int64_t i = 0;
    const char* fault = blink_http_line_fault(h, n);
    if (fault) return blink_http_bad(ex, fault);
    while (i < n && h[i] != '\r') i++;
    int v11 = i >= 9 && memcmp(h + i - 9, " HTTP/1.1", 9) == 0;
    int v10 = i >= 9 && memcmp(h + i - 9, " HTTP/1.0", 9) == 0;
    while (i < n) {
        i += 2;
        int64_t start = i;
        while (i < n && h[i] != '\r') i++;
        if (h[start] == ' ' || h[start] == '\t') return blink_http_bad(ex, "a header line starts with a space");
        const uint8_t* colon = (const uint8_t*)memchr(h + start, ':', (size_t)(i - start));
        if (!colon) return blink_http_bad(ex, "a header line has no colon");
        const uint8_t* name = h + start;
        int64_t name_len = colon - name;
        const uint8_t* val = colon + 1;
        int64_t val_len = h + i - val;
        blink_http_trim(&val, &val_len);
        if (name_len > 0 && (name[name_len - 1] == ' ' || name[name_len - 1] == '\t')) {
            return blink_http_bad(ex, "a header name has a space before its colon");
        }
        if (!blink_http_token(name, name_len)) return blink_http_bad(ex, "a header name is empty or has a character that no name can have");
        if (blink_http_same(name, name_len, "content-length")) {
            int64_t v = 0;
            int ok = val_len > 0;
            for (int64_t k = 0; ok && k < val_len; k++) {
                if (val[k] < '0' || val[k] > '9') ok = 0;
                else v = v > INT64_MAX / 10 - 1 ? INT64_MAX : v * 10 + (val[k] - '0');
            }
            if (!ok) return blink_http_bad(ex, "the Content-Length is not a length");
            if (length >= 0 && length != v) return blink_http_bad(ex, "two Content-Length lines differ");
            length = v;
        } else if (blink_http_same(name, name_len, "transfer-encoding")) {
            encodings++;
            chunked = blink_http_same(val, val_len, "chunked");
        } else if (blink_http_same(name, name_len, "connection")) {
            int64_t k = 0;
            while (k < val_len) {
                int64_t from = k;
                while (k < val_len && val[k] != ',') k++;
                const uint8_t* word = val + from;
                int64_t word_len = k - from;
                blink_http_trim(&word, &word_len);
                if (blink_http_same(word, word_len, "close")) wants_close = 1;
                if (blink_http_same(word, word_len, "keep-alive")) wants_keep = 1;
                k++;
            }
        }
    }
    ex->keep = !wants_close && (v11 || (v10 && wants_keep));
    if (s->accept_left >= 0) ex->keep = 0;
    if (encodings) {
        if (encodings > 1 || !chunked) return blink_http_bad(ex, "the Transfer-Encoding is not `chunked`");
        /* A proxy in front can take the other line as the length, so no second request is read. */
        if (length >= 0 || v10) ex->keep = 0;
        ex->part = BLINK_HTTP_CHUNK_SIZE;
        return 0;
    }
    if (length > s->body_bytes) return BLINK_HTTP_BODY_TOO_LARGE;
    if (length <= 0) return BLINK_HTTP_REQUEST;
    ex->left = length;
    ex->part = BLINK_HTTP_IN_BODY;
    return 0;
}

/* Drops the piece of a line at the end of the head, so no check sees it. */
static void blink_http_whole_lines(blink_http_exchange* ex) {
    int64_t n = ex->head->len;
    while (n > 0 && !(n >= 2 && ex->head->data[n - 2] == '\r' && ex->head->data[n - 1] == '\n')) n--;
    ex->head->len = n >= 2 ? n - 2 : 0;
}

/* A request with two faults gets its 400 first. */
static int blink_http_head_too_large(blink_http_server* s, blink_http_exchange* ex) {
    return blink_http_framing(s, ex) == BLINK_HTTP_BAD ? BLINK_HTTP_BAD : BLINK_HTTP_HEAD_TOO_LARGE;
}

/* Takes the bytes of the head from buf. Sets *used to the count that belongs to it. */
static int blink_http_take_head(blink_http_server* s, blink_http_exchange* ex, const uint8_t* buf, int64_t n, int64_t* used) {
    int64_t skip = 0;
    if (ex->head->len == 0) {
        while (skip < n && (buf[skip] == '\r' || buf[skip] == '\n')) skip++;
    }
    int64_t old = ex->head->len;
    blink_http_append(ex->head, buf + skip, n - skip);
    const uint8_t* h = ex->head->data;
    for (int64_t i = old > 3 ? old - 3 : 0; i + 3 < ex->head->len; i++) {
        if (h[i] == '\r' && h[i + 1] == '\n' && h[i + 2] == '\r' && h[i + 3] == '\n') {
            *used = skip + i + 4 - old;
            ex->head->len = i;
            if (i + 2 > s->header_bytes) return blink_http_head_too_large(s, ex);
            return blink_http_framing(s, ex);
        }
    }
    *used = n;
    if (ex->head->len - 1 > s->header_bytes) {
        blink_http_whole_lines(ex);
        return blink_http_head_too_large(s, ex);
    }
    return 0;
}

static int blink_http_hex(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int blink_http_take_chunks(blink_http_server* s, blink_http_exchange* ex, const uint8_t* buf, int64_t n, int64_t* used) {
    int64_t i = 0;
    int kind = 0;
    while (i < n && !kind) {
        uint8_t c = buf[i];
        switch (ex->part) {
        case BLINK_HTTP_CHUNK_DATA: {
            int64_t take = n - i < ex->left ? n - i : ex->left;
            blink_http_append(ex->body, buf + i, take);
            ex->left -= take;
            i += take;
            if (ex->left == 0) ex->part = BLINK_HTTP_CHUNK_CR;
            continue;
        }
        case BLINK_HTTP_CHUNK_SIZE: {
            int d = ex->chunk_ext ? -1 : blink_http_hex(c);
            if (++ex->line_bytes > BLINK_HTTP_CHUNK_LINE_MAX) kind = blink_http_bad(ex, "a chunk size line is too long");
            else if (d >= 0) {
                ex->left = ex->left > (INT64_MAX >> 8) ? INT64_MAX : ex->left * 16 + d;
                ex->chunk_digits = 1;
            }
            else if (!ex->chunk_digits) kind = blink_http_bad(ex, "a chunk has no size");
            else if (c == '\r') ex->part = BLINK_HTTP_CHUNK_SIZE_LF;
            else if (c == '\n') kind = blink_http_bad(ex, "a chunk size line has no CR");
            else if (c == ';') ex->chunk_ext = 2;
            else if (c == ' ' || c == '\t') ex->chunk_ext = ex->chunk_ext ? ex->chunk_ext : 1;
            else if (ex->chunk_ext < 2) kind = blink_http_bad(ex, "a chunk size is not a number");
            break;
        }
        case BLINK_HTTP_CHUNK_SIZE_LF:
            if (c != '\n') kind = blink_http_bad(ex, "a chunk size line has no LF");
            else if (ex->left == 0) ex->part = BLINK_HTTP_TRAILER;
            else if (ex->left > s->body_bytes - ex->body->len) kind = BLINK_HTTP_BODY_TOO_LARGE;
            else ex->part = BLINK_HTTP_CHUNK_DATA;
            break;
        case BLINK_HTTP_CHUNK_CR:
            if (c != '\r') kind = blink_http_bad(ex, "a chunk is longer than its size");
            ex->part = BLINK_HTTP_CHUNK_LF;
            break;
        case BLINK_HTTP_CHUNK_LF:
            if (c != '\n') kind = blink_http_bad(ex, "a chunk is longer than its size");
            ex->part = BLINK_HTTP_CHUNK_SIZE;
            ex->left = 0;
            ex->chunk_digits = 0;
            ex->chunk_ext = 0;
            ex->line_bytes = 0;
            break;
        case BLINK_HTTP_TRAILER:
            if (c == '\n') kind = blink_http_bad(ex, "a trailer line ends with a bare LF");
            ex->part = c == '\r' ? BLINK_HTTP_LAST_LF : BLINK_HTTP_TRAILER_LINE;
            break;
        case BLINK_HTTP_TRAILER_LINE:
            if (c == '\n') kind = blink_http_bad(ex, "a trailer line ends with a bare LF");
            if (c == '\r') ex->part = BLINK_HTTP_TRAILER_LF;
            break;
        case BLINK_HTTP_TRAILER_LF:
            if (c != '\n') kind = blink_http_bad(ex, "a trailer line has a bare CR");
            ex->part = BLINK_HTTP_TRAILER;
            break;
        default:
            kind = c == '\n' ? BLINK_HTTP_REQUEST : blink_http_bad(ex, "the last chunk has no end");
            break;
        }
        i++;
        if (!kind && ex->part >= BLINK_HTTP_TRAILER && ++ex->trailer_bytes > s->header_bytes) kind = BLINK_HTTP_HEAD_TOO_LARGE;
    }
    *used = i;
    return kind;
}

/* Reads what is here. Returns 0 to wait for more, -1 when the connection is gone, or the kind of
   the exchange. It peeks first where the end is not known, and takes no byte past the request. */
static int blink_http_read_some(blink_http_server* s, blink_http_conn* c) {
    int64_t pass = 0;
    uint8_t buf[BLINK_HTTP_PEEK];
    while (pass < BLINK_HTTP_PASS_BYTES) {
        blink_http_exchange* ex = c->ex;
        int exact = ex && ex->part == BLINK_HTTP_IN_BODY;
        size_t want = exact && ex->left < (int64_t)sizeof buf ? (size_t)ex->left : sizeof buf;
        ssize_t got = recv(c->fd, buf, want, exact ? MSG_DONTWAIT : MSG_PEEK | MSG_DONTWAIT);
        if (got < 0) return blink_http_again(errno) ? 0 : -1;
        if (got == 0) {
            if (!ex || ex->head->len == 0) return -1;
            if (ex->part == BLINK_HTTP_IN_HEAD) blink_http_whole_lines(ex);
            return blink_http_bad(ex, "the connection ended before the end of the request");
        }
        pass += got;
        if (!ex) ex = blink_http_exchange_new(s, c);
        if (exact) {
            blink_http_append(ex->body, buf, got);
            ex->left -= got;
            if (ex->left == 0) return BLINK_HTTP_REQUEST;
            continue;
        }
        int64_t used = 0;
        int kind = ex->part == BLINK_HTTP_IN_HEAD
            ? blink_http_take_head(s, ex, buf, got, &used)
            : blink_http_take_chunks(s, ex, buf, got, &used);
        if (used > 0) {
            ssize_t took = recv(c->fd, buf, (size_t)used, MSG_DONTWAIT);
            if (took != used) return -1;
        }
        if (kind) return kind;
    }
    return 0;
}

static void blink_http_conn_read(blink_http_server* s, blink_http_conn* c, int64_t now) {
    if (c->state == BLINK_HTTP_LINGER) {
        uint8_t sink[BLINK_HTTP_PEEK];
        ssize_t got = 0;
        for (int64_t pass = 0; pass < BLINK_HTTP_PASS_BYTES; pass += got) {
            got = recv(c->fd, sink, sizeof sink, MSG_DONTWAIT);
            if (got < 0 && blink_http_again(errno)) return;
            if (got <= 0) { blink_http_conn_close(s, c); return; }
        }
        return;
    }
    if (c->state == BLINK_HTTP_IDLE) {
        /* Some clients end a body with a line break that no length counts. It starts no request. */
        uint8_t first[64];
        size_t extra = 0;
        for (int64_t pass = 0; ; pass += (int64_t)extra) {
            if (pass >= BLINK_HTTP_PASS_BYTES) return;
            ssize_t got = recv(c->fd, first, sizeof first, MSG_PEEK | MSG_DONTWAIT);
            if (got < 0 && blink_http_again(errno)) return;
            if (got <= 0) { blink_http_conn_close(s, c); return; }
            for (extra = 0; extra < (size_t)got && (first[extra] == '\r' || first[extra] == '\n');) extra++;
            if (!extra) break;
            if (recv(c->fd, first, extra, MSG_DONTWAIT) != (ssize_t)extra) { blink_http_conn_close(s, c); return; }
        }
        c->state = BLINK_HTTP_READING;
        c->deadline = blink_http_after(now, s->read_ns);
    }
    int kind = blink_http_read_some(s, c);
    if (kind < 0) blink_http_conn_close(s, c);
    else if (kind > 0) blink_http_ready(s, c->ex, kind);
}

/* Closes the connection that has been idle for the longest time. Returns 0 when there is none. A
   connection that lingers is not idle: a close now can take its last response from the client. */
static int blink_http_evict(blink_http_server* s, int64_t now) {
    for (;;) {
        blink_http_conn* pick = NULL;
        for (int64_t i = 0; i < s->conn_count; i++) {
            blink_http_conn* c = s->conns[i];
            if (c->state == BLINK_HTTP_IDLE && (!pick || c->since < pick->since)) pick = c;
        }
        if (!pick) return 0;
        /* A request that came in after the poll makes it busy. */
        blink_http_conn_read(s, pick, now);
        if (pick->state != BLINK_HTTP_IDLE && pick->state != BLINK_HTTP_CLOSED) continue;
        blink_http_conn_close(s, pick);
        return 1;
    }
}

static int blink_http_has_spare(blink_http_server* s) {
    for (int64_t i = 0; i < s->conn_count; i++) {
        if (s->conns[i]->state == BLINK_HTTP_IDLE) return 1;
    }
    return 0;
}

static void blink_http_accept(blink_http_server* s, int lfd, int64_t now) {
    for (int taken = 0; s->accept_left != 0; taken++) {
        if (s->open >= s->connections && (taken > 0 || !blink_http_evict(s, now))) return;
        int fd = accept(lfd, NULL, NULL);
        if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED) continue;
            if (errno == EMFILE || errno == ENFILE) {
                /* The process can have fewer descriptors than `connections`. */
                if (taken > 0) return;
                if (blink_http_evict(s, now)) continue;
            }
            /* A failure that stays leaves the listener readable. */
            if (!blink_http_again(errno)) s->accept_after = now + BLINK_HTTP_ACCEPT_PAUSE_NS;
            return;
        }
        blink_http_fd_flags(fd);
        blink_socket_nosigpipe(fd);
        int on = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
        blink_http_conn* c = (blink_http_conn*)blink_alloc_shared(sizeof(blink_http_conn));
        memset(c, 0, sizeof *c);
        c->fd = fd;
        c->state = BLINK_HTTP_READING;
        c->since = now;
        c->deadline = blink_http_after(now, s->read_ns);
        if (s->conn_count == s->conn_cap) {
            int64_t cap = s->conn_cap ? s->conn_cap * 2 : 16;
            blink_http_conn** grown = (blink_http_conn**)blink_alloc_shared(cap * (int64_t)sizeof(blink_http_conn*));
            if (s->conn_count) memcpy(grown, s->conns, (size_t)s->conn_count * sizeof(blink_http_conn*));
            s->conns = grown;
            s->conn_cap = cap;
        }
        s->conns[s->conn_count++] = c;
        s->open++;
        if (s->accept_left > 0) s->accept_left--;
        blink_http_conn_read(s, c, now);
    }
}

static void blink_http_clocks(blink_http_server* s, int64_t now) {
    for (int64_t i = 0; i < s->conn_count; i++) {
        blink_http_conn* c = s->conns[i];
        if (c->state == BLINK_HTTP_BUSY) {
            blink_http_exchange* ex = c->ex;
            if (ex->handler_deadline && now >= ex->handler_deadline) {
                ex->handler_deadline = 0;
                ex->expired = 1;
                blink_http_ready(s, ex, BLINK_HTTP_HANDLER_TIMEOUT);
            }
        } else if (c->state != BLINK_HTTP_CLOSED && now >= c->deadline) {
            if (c->state == BLINK_HTTP_READING) {
                if (!c->ex) blink_http_exchange_new(s, c);
                blink_http_ready(s, c->ex, BLINK_HTTP_READ_TIMEOUT);
            } else {
                blink_http_conn_close(s, c);
            }
        }
    }
}

static int64_t blink_http_poll_set(blink_http_server* s, int lfd, int* listens, int64_t now) {
    int64_t kept = 0;
    for (int64_t i = 0; i < s->conn_count; i++) {
        if (s->conns[i]->state != BLINK_HTTP_CLOSED) s->conns[kept++] = s->conns[i];
    }
    for (int64_t i = kept; i < s->conn_count; i++) s->conns[i] = NULL;
    s->conn_count = kept;
    if (s->fds_cap < kept + 2) {
        int64_t cap = kept * 2 + 16;
        struct pollfd* fds = (struct pollfd*)realloc(s->fds, (size_t)cap * sizeof(struct pollfd));
        if (fds) s->fds = fds;
        blink_http_conn** polled = (blink_http_conn**)realloc(s->polled, (size_t)cap * sizeof(blink_http_conn*));
        if (polled) s->polled = polled;
        if (!fds || !polled) {
            fprintf(stderr, "blink: out of memory\n");
            exit(1);
        }
        s->fds_cap = cap;
    }
    int64_t n = 0;
    s->fds[n].fd = s->wake_r;
    s->fds[n].events = POLLIN;
    s->polled[n++] = NULL;
    *listens = lfd >= 0 && s->accept_left != 0 && now >= s->accept_after
        && (s->open < s->connections || blink_http_has_spare(s));
    if (*listens) {
        s->fds[n].fd = lfd;
        s->fds[n].events = POLLIN;
        s->polled[n++] = NULL;
    }
    for (int64_t i = 0; i < kept; i++) {
        blink_http_conn* c = s->conns[i];
        if (c->state == BLINK_HTTP_BUSY) continue;
        s->fds[n].fd = c->fd;
        s->fds[n].events = POLLIN;
        s->polled[n++] = c;
    }
    for (int64_t i = 0; i < n; i++) s->fds[i].revents = 0;
    return n;
}

/* A server with a count does not wait for its last clients to close. */
static int blink_http_all_answered(blink_http_server* s) {
    int64_t now = blink_http_now();
    for (int64_t i = 0; i < s->conn_count; i++) {
        blink_http_conn* c = s->conns[i];
        if (c->state == BLINK_HTTP_LINGER) blink_http_conn_read(s, c, now);
        else if (c->state != BLINK_HTTP_CLOSED) return 0;
    }
    return 1;
}

static int blink_http_channel_stops(blink_channel* ch) {
    if (!ch) return 0;
    pthread_mutex_lock(&ch->mutex);
    int stops = ch->closed || ch->count > 0;
    if (ch->count > 0) {
        ch->head = (ch->head + 1) % ch->capacity;
        ch->count--;
        blink_waitq_wake_all(&ch->send_waiters);
        pthread_cond_broadcast(&ch->send_cond);
    }
    pthread_mutex_unlock(&ch->mutex);
    return stops;
}

/* Closes the listener and each connection with no request on it. */
static void blink_http_drain_start(blink_http_server* s, int64_t now) {
    s->stopping = 1;
    s->drain_from = now;
    s->drain_deadline = blink_http_after(now, s->drain_ns);
    int64_t lfd = blink_tcp_handle_take(s->listener);
    if (lfd >= 0) close((int)lfd);
    s->open_requests = 0;
    for (int64_t i = 0; i < s->conn_count; i++) {
        blink_http_conn* c = s->conns[i];
        /* A request can be here that the poll has not shown yet. */
        if (c->state == BLINK_HTTP_IDLE || (c->state == BLINK_HTTP_READING && !c->ex)) blink_http_conn_read(s, c, now);
        if (c->state == BLINK_HTTP_IDLE || (c->state == BLINK_HTTP_READING && !c->ex)) blink_http_conn_close(s, c);
        if (c->state == BLINK_HTTP_READING || c->state == BLINK_HTTP_BUSY) s->open_requests++;
    }
}

/* Ends each request that is still open: one with no started response gets the answer of the drain,
   the others lose their connection. */
static void blink_http_drain_pass(blink_http_server* s) {
    s->drain_passed = 1;
    s->open_requests = 0;
    s->open_handlers = 0;
    for (int64_t i = 0; i < s->conn_count; i++) {
        blink_http_conn* c = s->conns[i];
        if (c->state == BLINK_HTTP_READING) {
            s->open_requests++;
            if (!c->ex) blink_http_exchange_new(s, c);
            blink_http_ready(s, c->ex, BLINK_HTTP_DRAIN_UNREAD);
        } else if (c->state == BLINK_HTTP_BUSY) {
            blink_http_exchange* ex = c->ex;
            s->open_requests++;
            s->open_handlers += ex->running;
            ex->handler_deadline = 0;
            if (ex->started) {
                shutdown(c->fd, SHUT_RDWR);
            } else if (ex->kind == BLINK_HTTP_REQUEST) {
                ex->expired = 1;
                if (ex->queued) ex->kind = BLINK_HTTP_DRAIN_TIMEOUT;
                else blink_http_ready(s, ex, BLINK_HTTP_DRAIN_TIMEOUT);
            }
        }
    }
}

/* The loop stays in its wait while a handler runs. Only a second signal ends a handler that waits
   for ever, and a scope exit in place of this wait would be a deadlock with no server to stop. */
static int blink_http_drained(blink_http_server* s) {
    if (s->tasks > 0) return 0;
    for (int64_t i = 0; i < s->conn_count; i++) {
        if (s->conns[i]->state != BLINK_HTTP_CLOSED) return 0;
    }
    return 1;
}

/* The drain event that is due, or 0. */
static int blink_http_drain_event(blink_http_server* s) {
    if (!s->stopping) {
        if (!s->stop_cause && blink_http_channel_stops(s->stop_on)) s->stop_cause = BLINK_HTTP_STOP_ON;
        if (!s->stop_cause) return 0;
        blink_http_drain_start(s, blink_http_now());
        return BLINK_HTTP_DRAIN_START;
    }
    if (!s->drain_passed && blink_http_now() >= s->drain_deadline) {
        blink_http_drain_pass(s);
        if (s->open_requests > 0) return BLINK_HTTP_DRAIN_PASSED;
    }
    return 0;
}

static int64_t blink_http_next_blocking(blink_http_server* s, int* stopped) {
    pthread_mutex_lock(&s->mu);
    for (;;) {
        int event = blink_http_drain_event(s);
        if (event) {
            pthread_mutex_unlock(&s->mu);
            return event;
        }
        int lfd = (int)blink_tcp_handle_fd(s->listener);
        if (s->ready) {
            blink_http_exchange* ex = s->ready;
            s->ready = ex->next;
            if (!s->ready) s->ready_last = NULL;
            ex->next = NULL;
            ex->queued = 0;
            s->current = ex;
            s->tasks++;
            int kind = ex->kind;
            pthread_mutex_unlock(&s->mu);
            return kind;
        }
        if (s->stopping && blink_http_drained(s)) {
            pthread_mutex_unlock(&s->mu);
            return BLINK_HTTP_DONE;
        }
        /* A listener that another task closed brings no more clients. */
        if ((s->accept_left == 0 || (s->accept_left > 0 && lfd < 0)) && blink_http_all_answered(s)) {
            pthread_mutex_unlock(&s->mu);
            return BLINK_HTTP_DONE;
        }
        int listens = 0;
        int64_t n = blink_http_poll_set(s, lfd, &listens, blink_http_now());
        s->polling = 1;
        pthread_mutex_unlock(&s->mu);
        int rc = blink_stoppable_poll(s->fds, (unsigned long)n, BLINK_HTTP_TICK_MS);
        if (rc == -1) {
            struct timespec pause = { 0, BLINK_HTTP_TICK_MS * 1000000L };
            nanosleep(&pause, NULL);
        }
        int64_t now = blink_http_now();
        pthread_mutex_lock(&s->mu);
        s->polling = 0;
        if (rc == -2) {
            *stopped = 1;
            pthread_mutex_unlock(&s->mu);
            return BLINK_HTTP_DONE;
        }
        if (rc > 0) {
            if (s->fds[0].revents) {
                char sink[64];
                while (read(s->wake_r, sink, sizeof sink) > 0) {}
            }
            for (int64_t i = 0; i < n; i++) {
                blink_http_conn* c = s->polled[i];
                if (c && s->fds[i].revents) blink_http_conn_read(s, c, now);
            }
            if (listens && s->fds[1].revents) blink_http_accept(s, lfd, now);
        }
        blink_http_clocks(s, now);
    }
}

BLINK_RT_FN blink_http_server* blink_http_server_new(int64_t read_ns, int64_t idle_ns, int64_t write_ns, int64_t handler_ns, int64_t header_bytes, int64_t body_bytes, int64_t connections, int64_t drain_ns, int64_t accept_count) {
    blink_http_server* s = (blink_http_server*)blink_alloc_shared(sizeof(blink_http_server));
    memset(s, 0, sizeof *s);
    pthread_mutex_init(&s->mu, NULL);
    s->read_ns = read_ns;
    s->idle_ns = idle_ns;
    s->write_ns = write_ns;
    s->handler_ns = handler_ns;
    s->header_bytes = header_bytes;
    s->body_bytes = body_bytes;
    s->connections = connections;
    s->drain_ns = drain_ns;
    s->accept_left = accept_count;
    int ends[2];
    /* With no pipe the loop still sees a connection that comes back, at its next tick. */
    if (pipe(ends) == 0) {
        blink_http_fd_flags(ends[0]);
        blink_http_fd_flags(ends[1]);
        s->wake_r = ends[0];
        s->wake_w = ends[1];
    } else {
        s->wake_r = -1;
        s->wake_w = -1;
    }
    return s;
}

/* A server holds its signals before its port opens, so the listener comes after the server. */
BLINK_RT_FN void blink_http_server_accept_from(blink_http_server* s, blink_tcp_handle* listener) { s->listener = listener; }

BLINK_RT_FN int64_t blink_http_server_next(blink_http_server* s) {
    /* What the loop makes outlives the arena of the block that is open now. */
    blink_arena_t* arena = __blink_current_arena;
    int entered = blink_http_wait_enter();
    int stopped = 0;
    __blink_current_arena = NULL;
    int64_t kind = blink_http_next_blocking(s, &stopped);
    __blink_current_arena = arena;
    blink_http_wait_exit(entered);
    if (stopped) blink_stop_unwind();
    return kind;
}

BLINK_RT_FN blink_http_exchange* blink_http_server_exchange(blink_http_server* s) {
    return s->current;
}

/* The channel with no element type: the server looks only at whether a value is there. */
BLINK_RT_FN blink_channel* blink_http_stop_channel(blink_channel* ch) { return ch; }

BLINK_RT_FN void blink_http_server_stop_on(blink_http_server* s, blink_channel* ch) { s->stop_on = ch; }

static int blink_http_signalled(void* server, int sig) {
    blink_http_server* s = (blink_http_server*)server;
    pthread_mutex_lock(&s->mu);
    int again = s->signalled;
    s->signalled = 1;
    if (!s->stop_cause) s->stop_cause = sig;
    blink_http_wake(s);
    pthread_mutex_unlock(&s->mu);
    return again;
}

/* SIGTERM and SIGINT start the drain from here to the close of the server. Returns 0 or an errno. */
BLINK_RT_FN int64_t blink_http_server_hold_signals(blink_http_server* s) {
    s->signals.signalled = blink_http_signalled;
    s->signals.server = s;
    s->holds = 1;
    return blink_signal_serve_begin(&s->signals);
}

static const char* blink_http_text(const char* t) { return blink_str_from_bytes_gc(t, (int64_t)strlen(t)); }

BLINK_RT_FN const char* blink_http_server_stop_cause(blink_http_server* s) {
    return blink_http_text(s->stop_cause == SIGTERM ? "SIGTERM" : s->stop_cause == SIGINT ? "SIGINT" : "stop_on");
}

/* The signals that end the program when they come during this drain, or "". */
BLINK_RT_FN const char* blink_http_server_ends_on(blink_http_server* s) {
    if (s->stop_cause == BLINK_HTTP_STOP_ON) return BLINK_STR_EMPTY;
    int term = blink_signal_is_servers(SIGTERM), intr = blink_signal_is_servers(SIGINT);
    return blink_http_text(term && intr ? "SIGTERM or SIGINT" : term ? "SIGTERM" : intr ? "SIGINT" : "");
}

BLINK_RT_FN int64_t blink_http_server_open_requests(blink_http_server* s) { return s->open_requests; }
BLINK_RT_FN int64_t blink_http_server_open_handlers(blink_http_server* s) { return s->open_handlers; }
BLINK_RT_FN int64_t blink_http_server_drain_time(blink_http_server* s) { return blink_http_now() - s->drain_from; }

BLINK_RT_FN int64_t blink_http_server_sent(blink_http_server* s, int64_t status) {
    pthread_mutex_lock(&s->mu);
    int64_t n = status == 408 ? s->sent_408 : status == 413 ? s->sent_413 : s->sent_431;
    pthread_mutex_unlock(&s->mu);
    return n;
}

BLINK_RT_FN void blink_http_exchange_count(blink_http_exchange* ex, int64_t status) {
    blink_http_server* s = ex->server;
    pthread_mutex_lock(&s->mu);
    if (status == 408) s->sent_408++;
    else if (status == 413) s->sent_413++;
    else if (status == 431) s->sent_431++;
    pthread_mutex_unlock(&s->mu);
}

BLINK_RT_FN void blink_http_server_close(blink_http_server* s) {
    /* Before s->mu: the thread that brings the signals takes that lock second. */
    if (s->holds) {
        s->holds = 0;
        blink_signal_serve_end(&s->signals, s->listener != NULL);
    }
    pthread_mutex_lock(&s->mu);
    if (!s->closed) {
        s->closed = 1;
        for (int64_t i = 0; i < s->conn_count; i++) blink_http_conn_close(s, s->conns[i]);
        s->conn_count = 0;
        s->ready = s->ready_last = s->current = NULL;
        if (s->accept_left < 0 && s->listener) {
            int64_t fd = blink_tcp_handle_take(s->listener);
            if (fd >= 0) close((int)fd);
        }
        if (s->wake_r >= 0) close(s->wake_r);
        if (s->wake_w >= 0) close(s->wake_w);
        s->wake_r = s->wake_w = -1;
        free(s->fds);
        free(s->polled);
        s->fds = NULL;
        s->polled = NULL;
        s->fds_cap = 0;
    }
    pthread_mutex_unlock(&s->mu);
}

BLINK_RT_FN blink_bytes* blink_http_exchange_head(blink_http_exchange* ex) { return ex->head; }
BLINK_RT_FN blink_bytes* blink_http_exchange_body(blink_http_exchange* ex) { return ex->body; }
BLINK_RT_FN const char* blink_http_exchange_problem(blink_http_exchange* ex) { return ex->problem; }
BLINK_RT_FN int64_t blink_http_exchange_handler_limit(blink_http_exchange* ex) { return ex->server->handler_ns; }
BLINK_RT_FN int64_t blink_http_exchange_keeps(blink_http_exchange* ex) { return ex->keep; }

/* Returns 0 when the drain deadline passed first: the handler must not run. */
BLINK_RT_FN int64_t blink_http_handler_start(blink_http_exchange* ex) {
    blink_http_server* s = ex->server;
    pthread_mutex_lock(&s->mu);
    int64_t in_time = !ex->expired;
    ex->running = in_time != 0;
    if (in_time && s->handler_ns > 0) ex->handler_deadline = blink_http_after(blink_http_now(), s->handler_ns);
    pthread_mutex_unlock(&s->mu);
    return in_time;
}

/* Returns 0 when the server has stopped waiting for this handler: its response is dropped. */
BLINK_RT_FN int64_t blink_http_handler_end(blink_http_exchange* ex) {
    blink_http_server* s = ex->server;
    pthread_mutex_lock(&s->mu);
    ex->handler_deadline = 0;
    ex->running = 0;
    int64_t in_time = !ex->expired;
    pthread_mutex_unlock(&s->mu);
    return in_time;
}

/* Sends all of data before the deadline. *entered is set once the call has to wait. */
static int blink_http_send(int fd, const uint8_t* data, int64_t len, int64_t deadline, int* entered, int* stopped) {
#ifdef MSG_NOSIGNAL
    int flags = MSG_NOSIGNAL | MSG_DONTWAIT;
#else
    int flags = MSG_DONTWAIT;
#endif
    int64_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, (size_t)(len - sent), flags);
        if (n > 0) sent += n;
        else if (n == 0 || !blink_http_again(errno)) return 0;
        if (sent == len) return 1;
        int64_t left = deadline - blink_http_now();
        if (left <= 0) return 0;
        if (n > 0) continue;
        if (!*entered) *entered = blink_http_wait_enter();
        struct pollfd p = { fd, POLLOUT, 0 };
        int64_t ms = left / 1000000 + 1;
        int rc = blink_stoppable_poll(&p, 1, ms > 60000 ? 60000 : (int)ms);
        if (rc == -2) { *stopped = 1; return 0; }
        if (rc == -1) return 0;
    }
    return 1;
}

/* Sends the response of ex and gives the connection back. Returns 0 when it sent nothing, because
   another answer has the exchange: `late` says that this answer is the one of a passed limit.
   Returns 2, with nothing sent, when a drain started and data says that the connection stays open. */
BLINK_RT_FN int64_t blink_http_respond(blink_http_exchange* ex, int64_t late, int64_t closing, blink_bytes* data) {
    blink_http_server* s = ex->server;
    blink_http_conn* c = ex->conn;
    pthread_mutex_lock(&s->mu);
    if (ex->started || c->ex != ex || ex->expired != (late != 0)) {
        pthread_mutex_unlock(&s->mu);
        return 0;
    }
    if (s->stopping && !closing) {
        pthread_mutex_unlock(&s->mu);
        return 2;
    }
    ex->started = 1;
    int fd = c->fd;
    pthread_mutex_unlock(&s->mu);

    int entered = 0, stopped = 0;
    int ok = blink_http_send(fd, data->data, data->len, blink_http_after(blink_http_now(), s->write_ns), &entered, &stopped);

    pthread_mutex_lock(&s->mu);
    if (c->ex == ex) {
        int64_t now = blink_http_now();
        int unread = 0;
        c->ex = NULL;
        c->since = now;
        if (!ok) {
            blink_http_conn_close(s, c);
        } else if (ex->keep && !closing && !s->stopping) {
            c->state = BLINK_HTTP_IDLE;
            c->deadline = blink_http_after(now, s->idle_ns);
        } else if (!blink_http_has_request(ex->kind)
                   || (ioctl(fd, FIONREAD, &unread) == 0 && unread > 0)) {
            shutdown(fd, SHUT_WR);
            c->state = BLINK_HTTP_LINGER;
            c->deadline = now + BLINK_HTTP_LINGER_NS;
        } else {
            blink_http_conn_close(s, c);
        }
        blink_http_wake(s);
    }
    pthread_mutex_unlock(&s->mu);
    blink_http_wait_exit(entered);
    if (stopped) blink_stop_unwind();
    return ok;
}

/* The task of ex ends: once for each exchange that next gave. */
BLINK_RT_FN void blink_http_exchange_done(blink_http_exchange* ex) {
    blink_http_server* s = ex->server;
    pthread_mutex_lock(&s->mu);
    s->tasks--;
    blink_http_wake(s);
    pthread_mutex_unlock(&s->mu);
}
#endif

#endif /* BLINK_RUNTIME_HTTP_SERVER_H */
