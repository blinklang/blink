#ifndef BLINK_RUNTIME_STDIO_H
#define BLINK_RUNTIME_STDIO_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <pthread.h>
#include <unistd.h>
#include <poll.h>

/* The one reader of standard input. io.read_bytes, io.read_line and io.read_all all take
   bytes from the front of this buffer, so any mix of calls sees one stream in order. Bytes in
   [start, end) came from fd 0 and are not given out yet; `taken` counts the bytes given out,
   so a panic can say where in the input it stopped. The buffer is libc memory: it outlives
   every arena, and it holds no pointer the GC must see. End of input is not remembered: a
   read that finds the buffer empty asks fd 0 again, as the derived bodies of §4.4.9 would. */
typedef struct {
    uint8_t* data;
    int64_t start;
    int64_t end;
    int64_t cap;
    int64_t taken;
} blink_stdin_reader_t;

#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    blink_stdin_reader_t blink_stdin_reader = {0};
    pthread_mutex_t blink_stdin_mu = PTHREAD_MUTEX_INITIALIZER;
  #else
    extern blink_stdin_reader_t blink_stdin_reader;
    extern pthread_mutex_t blink_stdin_mu;
  #endif
#else
static blink_stdin_reader_t blink_stdin_reader = {0};
static pthread_mutex_t blink_stdin_mu = PTHREAD_MUTEX_INITIALIZER;
#endif

#define BLINK_STDIN_CHUNK 65536

/* Gives out the next n buffered bytes. A drained buffer starts again at offset 0, and one
   that a large read grew goes back to the system, so a read_all of a big input does not
   hold that memory for the life of the process. */
BLINK_RT_FN void blink_stdin_advance(int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_stdin_advance(int64_t n) {
    blink_stdin_reader_t* r = &blink_stdin_reader;
    r->start += n;
    r->taken += n;
    if (r->start < r->end) return;
    r->start = 0;
    r->end = 0;
    if (r->cap > 4 * BLINK_STDIN_CHUNK) {
        free(r->data);
        r->data = NULL;
        r->cap = 0;
    }
}
#endif

/* Why a read gave nothing back. Every read entry point fills one in while it holds
   blink_stdin_mu and raises it only after it drops the lock, so a panic never runs with
   the lock held and no path drops it twice. err is an errno; why is a static message for
   bytes a Str cannot hold, and at is where in the input they start. */
typedef struct {
    int err;
    const char* why;
    int64_t at;
} blink_stdin_fault_t;

/* Reads more of fd 0 onto the end of the buffer. Returns the count read, 0 at end of input,
   or -errno when the read fails. The caller holds blink_stdin_mu, so the caller brackets the
   lock with a foreign wait: enter before the lock, exit after the unlock. A wait that ended
   under the lock would take a slot back while a reader that holds a slot waits for the lock. */
BLINK_RT_FN int64_t blink_stdin_fill(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_stdin_fill(void) {
    blink_stdin_reader_t* r = &blink_stdin_reader;
    if (r->cap - r->end < BLINK_STDIN_CHUNK && r->start > 0) {
        memmove(r->data, r->data + r->start, (size_t)(r->end - r->start));
        r->end -= r->start;
        r->start = 0;
    }
    if (r->cap - r->end < BLINK_STDIN_CHUNK) {
        int64_t cap = r->cap > 0 ? r->cap : BLINK_STDIN_CHUNK;
        while (cap - r->end < BLINK_STDIN_CHUNK) cap *= 2;
        uint8_t* grown = (uint8_t*)realloc(r->data, (size_t)cap);
        if (!grown) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
        r->data = grown;
        r->cap = cap;
    }
    for (;;) {
        ssize_t got = read(0, r->data + r->end, (size_t)(r->cap - r->end));
        if (got >= 0) {
            r->end += (int64_t)got;
            return (int64_t)got;
        }
        if (errno == EINTR) continue;
        /* A parent can hand over fd 0 set not to block; a read still waits for input. */
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            struct pollfd pfd = { 0, POLLIN, 0 };
            if (poll(&pfd, 1, -1) >= 0 || errno == EINTR) continue;
        }
        return -(int64_t)errno;
    }
}
#endif

/* Fills until want bytes are buffered or the input ends. Records a read failure in *f. */
BLINK_RT_FN void blink_stdin_fill_to(int64_t want, blink_stdin_fault_t* f);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_stdin_fill_to(int64_t want, blink_stdin_fault_t* f) {
    blink_stdin_reader_t* r = &blink_stdin_reader;
    while (r->end - r->start < want) {
        int64_t got = blink_stdin_fill();
        if (got < 0) { f->err = (int)-got; return; }
        if (got == 0) return;
    }
}
#endif

/* Gives out the next n buffered bytes as a Str, after the check that Bytes.to_str makes,
   then skips `skip` more. The bytes are taken even when the check fails, as the derived
   bodies take them, and *f records why. The Str is on the GC heap: a line read inside
   `with arena` is not an allocation of that block. */
BLINK_RT_FN const char* blink_stdin_take_text(int64_t n, int64_t skip, blink_stdin_fault_t* f);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_stdin_take_text(int64_t n, int64_t skip, blink_stdin_fault_t* f) {
    blink_stdin_reader_t* r = &blink_stdin_reader;
    const uint8_t* p = r->data + r->start;
    const char* why = NULL;
    int64_t bad = blink_utf8_bad_offset(p, n, &why);
    if (bad >= 0) {
        f->why = why;
        f->at = r->taken + bad;
    }
    const char* s = bad < 0 ? blink_str_from_bytes_gc((const char*)p, n) : NULL;
    blink_stdin_advance(n + skip);
    return s;
}
#endif

/* The Blink call that reached this read. A second read on this thread never sees it. */
typedef struct {
    const char* file;
    int64_t line;
} blink_stdin_site_t;

BLINK_RT_FN blink_stdin_site_t blink_stdin_take_site(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_stdin_site_t blink_stdin_take_site(void) {
    blink_stdin_site_t site = {__blink_io_read_site_file, __blink_io_read_site_line};
    __blink_io_read_site_file = NULL;
    return site;
}
#endif

/* Panics for a recorded fault, naming op; returns when there is none. The caller has
   dropped blink_stdin_mu. */
BLINK_RT_FN void blink_stdin_raise(const char* op, const blink_stdin_fault_t* f, blink_stdin_site_t site);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_stdin_raise(const char* op, const blink_stdin_fault_t* f, blink_stdin_site_t site) {
    char msg[BLINK_PANIC_MSG_SIZE];
    if (f->err != 0) {
        snprintf(msg, sizeof msg, "%s: cannot read standard input: %s (errno %d)",
                 op, blink_strerror(f->err), f->err);
    } else if (f->why != NULL) {
        snprintf(msg, sizeof msg, "%s: input is not valid UTF-8; read it with io.read_bytes "
                 "(%s at byte %lld of the input)", op, f->why, (long long)f->at);
    } else {
        return;
    }
    if (site.file != NULL) __blink_panic_dispatch_at(msg, site.file, site.line);
    /* Every read Blink code writes sets the site, so only a direct C entry reaches this. */
    __blink_fatal(msg);
}
#endif

/* Exactly n bytes, or fewer only at end of input; empty at end of input. */
BLINK_RT_FN blink_bytes* blink_stdin_read_bytes(int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_stdin_read_bytes(int64_t n) {
    blink_stdin_site_t site = blink_stdin_take_site();
    if (n <= 0) {
        char msg[64];
        snprintf(msg, sizeof msg, "io.read_bytes: n must be at least 1, got %lld", (long long)n);
        /* Generated code checks the count first, so only a direct C entry reaches this. Any site
           here is stale: a handler clause that did no read left it. */
        __blink_fatal(msg);
    }
    blink_stdin_reader_t* r = &blink_stdin_reader;
    blink_stdin_fault_t f = {0, NULL, 0};
    int w = blink_foreign_wait_enter();
    pthread_mutex_lock(&blink_stdin_mu);
    blink_stdin_fill_to(n, &f);
    blink_bytes* b = NULL;
    if (f.err == 0) {
        int64_t take = r->end - r->start < n ? r->end - r->start : n;
        b = blink_bytes_new();
        if (take > b->cap) {
            b->data = (uint8_t*)blink_realloc_in(b->owner, b->data, b->cap, take);
            b->cap = take;
        }
        if (take > 0) memcpy(b->data, r->data + r->start, (size_t)take);
        b->len = take;
        blink_stdin_advance(take);
    }
    pthread_mutex_unlock(&blink_stdin_mu);
    blink_foreign_wait_exit(w);
    blink_stdin_raise("io.read_bytes", &f, site);
    return b;
}
#endif

/* The next line without its `\n` or `\r\n`, or NULL at end of input. */
BLINK_RT_FN const char* blink_stdin_read_line(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_stdin_read_line(void) {
    blink_stdin_site_t site = blink_stdin_take_site();
    blink_stdin_reader_t* r = &blink_stdin_reader;
    blink_stdin_fault_t f = {0, NULL, 0};
    const char* line = NULL;
    int w = blink_foreign_wait_enter();
    pthread_mutex_lock(&blink_stdin_mu);
    int64_t scanned = 0;
    for (;;) {
        int64_t have = r->end - r->start;
        const uint8_t* nl = have > scanned
            ? (const uint8_t*)memchr(r->data + r->start + scanned, '\n', (size_t)(have - scanned))
            : NULL;
        if (nl) {
            int64_t n = (int64_t)(nl - (r->data + r->start));
            int64_t skip = 1;
            if (n > 0 && r->data[r->start + n - 1] == '\r') { n--; skip = 2; }
            line = blink_stdin_take_text(n, skip, &f);
            break;
        }
        scanned = have;
        int64_t got = blink_stdin_fill();
        if (got < 0) { f.err = (int)-got; break; }
        if (got == 0) {
            if (r->end > r->start) line = blink_stdin_take_text(r->end - r->start, 0, &f);
            break;
        }
    }
    pthread_mutex_unlock(&blink_stdin_mu);
    blink_foreign_wait_exit(w);
    blink_stdin_raise("io.read_line", &f, site);
    return line;
}
#endif

/* All of the input that is left; empty at end of input. */
BLINK_RT_FN const char* blink_stdin_read_all(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_stdin_read_all(void) {
    blink_stdin_site_t site = blink_stdin_take_site();
    blink_stdin_fault_t f = {0, NULL, 0};
    const char* all = NULL;
    int w = blink_foreign_wait_enter();
    pthread_mutex_lock(&blink_stdin_mu);
    blink_stdin_fill_to(INT64_MAX, &f);
    if (f.err == 0) {
        all = blink_stdin_take_text(blink_stdin_reader.end - blink_stdin_reader.start, 0, &f);
    }
    pthread_mutex_unlock(&blink_stdin_mu);
    blink_foreign_wait_exit(w);
    blink_stdin_raise("io.read_all", &f, site);
    return all;
}
#endif

/* Write string to stdout with immediate flush */
BLINK_RT_FN void blink_stdout_write(const char* data);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_stdout_write(const char* data) {
    size_t len = strlen(data);
    int w = blink_foreign_wait_enter();
    fwrite(data, 1, len, stdout);
    fflush(stdout);
    blink_foreign_wait_exit(w);
}
#endif

/* Write bytes to stdout with immediate flush */
BLINK_RT_FN void blink_stdout_write_bytes(blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_stdout_write_bytes(blink_bytes* b) {
    int w = blink_foreign_wait_enter();
    fwrite(b->data, 1, (size_t)b->len, stdout);
    fflush(stdout);
    blink_foreign_wait_exit(w);
}
#endif

#endif /* BLINK_RUNTIME_STDIO_H */
