#ifndef BLINK_RUNTIME_CORE_H
#define BLINK_RUNTIME_CORE_H

/* The feature macros of the target libc (section 9.1). They come before any header, so a
   unit and each build probe read the same prototypes. glibc is the libc that ships
   gnu/libc-version.h; the check reads no header, so it sets no macro of its own. Any other
   libc gets _POSIX_C_SOURCE alone. src/foreign_const_probe.bl writes the same block. */
#if defined(__APPLE__)
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE 1
#endif
#elif defined(__has_include)
#if __has_include(<gnu/libc-version.h>)
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE 1
#endif
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#endif
#endif
#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE) && !defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <time.h>

/* Whole milliseconds from t0 to t1, rounded down. The difference is taken in nanoseconds first:
   a wait that crosses a second boundary has a negative nanosecond part, and C division rounds a
   negative part toward zero, which would count a millisecond that has not passed. */
static inline int64_t blink_elapsed_ms(const struct timespec* t0, const struct timespec* t1) {
    int64_t ns = ((int64_t)t1->tv_sec - (int64_t)t0->tv_sec) * 1000000000LL +
                 ((int64_t)t1->tv_nsec - (int64_t)t0->tv_nsec);
    return ns <= 0 ? 0 : ns / 1000000;
}
#include <unistd.h>
#ifndef _WIN32
#include <sys/wait.h>
#endif
#include <dirent.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/time.h>
#include <setjmp.h>
#include <stdarg.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#define GC_THREADS
/* Boehm prints "GC Warning" lines to stderr at random; the program did not ask for them and they
   break stderr compares. GC_PRINT_STATS still shows them. */
#define GC_IGNORE_WARN
#include <gc.h>
#if !defined(__APPLE__)
/* A libc that gets _POSIX_C_SOURCE alone, such as musl, declares realpath only past it. The
   compiler calls an @ffi("realpath") binding through this prototype, so the unit needs one
   on every host. */
extern char* realpath(const char* __restrict path, char* __restrict resolved);
#endif
/* The vendored headers sit flat beside gc.h; a system install keeps this one under gc/. */
#if defined(__has_include)
#if __has_include(<gc_typed.h>)
#include <gc_typed.h>
#else
#include <gc/gc_typed.h>
#endif
#else
#include <gc_typed.h>
#endif

#ifdef __GNUC__
#define BLINK_UNUSED __attribute__((unused))
#else
#define BLINK_UNUSED
#endif

/* Linkage for runtime helper functions.
 * - Plain build (single-TU): per-TU `static`, --gc-sections strips unused.
 * - Archive monolith: external definitions (one set, linked by all TUs).
 * - Archive header / user TU under archive: declarations only; bodies
 *   guarded by BLINK_RUNTIME_DECLS_ONLY further down. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #define BLINK_RT_FN
  #if !defined(BLINK_RUNTIME_STORAGE_DEFINE)
    #define BLINK_RUNTIME_DECLS_ONLY 1
  #endif
#else
  #define BLINK_RT_FN BLINK_UNUSED static
#endif

/* Defined in runtime_thread.h. A runtime call that can block on the world brackets itself with
   the pair, as an `@ffi` wrapper does (see blink_foreign_wait_enter). */
BLINK_RT_FN int blink_foreign_wait_enter(void);
BLINK_RT_FN void blink_foreign_wait_exit(int entered);
BLINK_RT_FN void blink_stop_unwind(void);
BLINK_RT_FN void blink_stop_point(void);
typedef struct { int skipped; int lost; size_t mark; char reason[256]; } blink_skip_state;
BLINK_RT_FN void __blink_test_task_state_reset(void);
BLINK_RT_FN void __blink_test_skip_save(blink_skip_state* st);
BLINK_RT_FN void __blink_test_skip_restore(const blink_skip_state* st);
BLINK_RT_FN void* __blink_test_failure_set_aside(void);
BLINK_RT_FN void __blink_test_failure_put_back(void* failure);
BLINK_RT_FN void* __blink_test_skip_pending_outcome(void);
BLINK_RT_FN void __blink_test_skip_clear(void);
BLINK_RT_FN int __blink_test_skip_state(void);
BLINK_RT_FN void __blink_test_skip_passed(size_t top);
BLINK_RT_FN void __blink_cleanup_leave_skip(void* state, void (*run)(void*, int), int ok);
BLINK_RT_FN int blink_foreign_wait_enter_held(void);
BLINK_RT_FN int blink_scope_active(void);
/* The states of a skip(): called, and with a cleanup that it caused running. A `with` that such a cleanup opens is left as any other block. */
#define BLINK_SKIP_LEAVES 1
#define BLINK_SKIP_IN_CLEANUP 2
/* The values of __blink_in_cleanup_drain. A skip() is not a failure (spec 4.7.2), so a failed
   assertion in a cleanup of a skip is the first failure; a panic there is a cleanup panic in both. */
#define BLINK_DRAIN_UNWIND 1
#define BLINK_DRAIN_SKIP 2
struct pollfd;
BLINK_RT_FN int blink_stoppable_poll(struct pollfd* fds, unsigned long n, int timeout_ms);
#define BLINK_STOP_SLICE_MS 25

#define BLINK_ARENA_DEFAULT_CHUNK_SIZE ((int64_t)(64 * 1024))
/* Most blocks make little, and the collector clears each chunk that it gives. So the first chunk
   is small, and each later one is twice the size of the one before, up to the default size. */
#define BLINK_ARENA_FIRST_CHUNK_SIZE ((int64_t)1024)
#define BLINK_ARENA_ALIGN ((int64_t)16)

/* The header must be GC-scanned (GC_MALLOC) so bdwgc follows `next` and
   `data` during mark. Packing header+payload into one GC_MALLOC_ATOMIC
   allocation — as the original layout did — hides the intra-chunk `next`
   pointer from the scanner, and any collection that fires mid-arena reclaims
   non-head chunks behind the arena's back. Teardown then GC_FREEs
   already-freed large blocks and crashes. The payload stays atomic so user
   bytes don't falsely retain unrelated GC objects. */
typedef struct blink_arena_chunk {
    struct blink_arena_chunk* next;
    char* data;
    int64_t capacity;
    int64_t used;
} blink_arena_chunk;

/* parent is the innermost arena that was open when this one was made: the arena a
   `with arena` block was entered from. */
typedef struct blink_arena_t {
    blink_arena_chunk* head;
    int64_t max_chunk_size;
    struct blink_arena_t* parent;
    int64_t depth; /* 1 when `parent` is NULL, else one more than the parent's */
} blink_arena_t;

/* A thread has two arena words. __blink_open_arena is the innermost open arena of the thread.
   __blink_current_arena is where an allocation that names no place goes, and NULL is the GC
   heap. An open arena is not an allocation target: only a site whose value is proved to end
   with the block names the arena, so a value of any other site can leave the block as it is. */

/* blink_arenas_open counts the open arenas of all threads (blink_rehome_keeps). A panic past
   BLINK_PANIC_CLEANUP_MAX cleanups leaves it too high, which is safe: a store then only makes
   copies that it does not need. */

#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread blink_arena_t* __blink_open_arena = NULL;
    __thread blink_arena_t* __blink_current_arena = NULL;
    int64_t blink_arenas_open = 0;
    uint64_t blink_map_seed = 0;
  #else
    extern __thread blink_arena_t* __blink_open_arena;
    extern __thread blink_arena_t* __blink_current_arena;
    extern int64_t blink_arenas_open;
    extern uint64_t blink_map_seed;
  #endif
#else
static __thread blink_arena_t* __blink_open_arena = NULL;
static __thread blink_arena_t* __blink_current_arena = NULL;
static int64_t blink_arenas_open = 0;
static uint64_t blink_map_seed = 0;
#endif

/* ── assert_panics infrastructure (spec §2.20, decisions/assert-panics-semantics.md) ──
 *
 * `assert_panics { ... }` arms a thread-local catch frame. Inside an armed
 * frame, panic sites longjmp to the frame's setjmp landing pad instead of
 * `fprintf; exit(101)`. The state is per-test / thread-local (normative): an
 * armed assert_panics in one task must never catch a sibling task's panic.
 *
 * Cleanup-on-caught-panic: C `__attribute__((cleanup))` does NOT run on
 * `longjmp` (longjmp abandons intervening automatic storage without
 * unwinding). So `with`/`Closeable` resources opened inside an armed body
 * also push a manual cleanup entry; the dispatch runs those entries (with
 * ok=false) BEFORE longjmping. On the non-panic path the ordinary
 * attribute-cleanup runs and pops its own entry (the `done` flag prevents
 * a double exit). This is the actual mechanism behind §2.20's
 * "rolls back on the expected panic" guarantee. */
#define BLINK_PANIC_MSG_SIZE 1024
#define BLINK_PANIC_CLEANUP_MAX 256
/* Secondary cleanup-panic (E0824) buffer. A cleanup body (BlockHandler.exit /
 * Closeable.close) that itself panics during an armed unwind has its message
 * captured here instead of re-entering dispatch; the test runner drains these
 * into the per-test record's `cleanup_warnings[]`. Cap is conservative and
 * drop-past-cap is silent, mirroring the cleanup-stack convention. */
#define BLINK_CLEANUP_WARN_MAX 16
#define BLINK_CLEANUP_WARN_MSG_SIZE 1024
/* Panics of spawned tasks that came after the first outcome of a scope. The scope hands them over
 * when it raises that first outcome; the test runner drains them into `other_panics`. */
#define BLINK_OTHER_PANIC_MAX 16
#define BLINK_OTHER_PANIC_MSG_SIZE 1024

typedef struct {
    void* state;                    /* points at the per-type bh/cl state struct */
    void (*run)(void* state, int ok); /* per-type thunk → <Type>_exit / <Type>_close */
    int* done;                      /* set to 1 once run, by whichever path runs first */
    int restore;                    /* restores thread state, so an uncaught panic runs it too */
} __blink_panic_cleanup_entry;

struct blink_scope;

#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread int __blink_panic_armed = 0;
    __thread jmp_buf __blink_panic_jmp;
    __thread char __blink_panic_msg[BLINK_PANIC_MSG_SIZE] = {0};
    __thread __blink_panic_cleanup_entry __blink_panic_cleanup_stack[BLINK_PANIC_CLEANUP_MAX];
    __thread size_t __blink_panic_cleanup_top = 0;
    __thread size_t __blink_panic_cleanup_mark = 0;
    __thread int __blink_in_cleanup_drain = 0;
    __thread struct blink_scope* __blink_cleanup_floor = NULL;
    __thread struct blink_scope* __blink_panic_frame_floor = NULL;
    __thread struct blink_scope* __blink_scope_cur = NULL;
    __thread struct blink_scope* __blink_scope_own = NULL;
    __thread int __blink_unwinding = 0;
    __thread int __blink_panic_reraise_next = 0;
    __thread int __blink_panic_reraised = 0;
    __thread int64_t __blink_panic_ns = 0;
    __thread jmp_buf __blink_cleanup_thunk_jmp;
    __thread size_t __blink_cleanup_thunk_mark = 0;
    __thread char __blink_cleanup_warnings[BLINK_CLEANUP_WARN_MAX][BLINK_CLEANUP_WARN_MSG_SIZE];
    __thread int __blink_cleanup_warning_count = 0;
    __thread char __blink_other_panics[BLINK_OTHER_PANIC_MAX][BLINK_OTHER_PANIC_MSG_SIZE];
    __thread int __blink_other_panic_count = 0;
    __thread int64_t __blink_other_panic_ns[BLINK_OTHER_PANIC_MAX];
    __thread void (*__blink_panic_test_hook)(const char* msg) = NULL;
    __thread const char* __blink_io_read_site_file = NULL;
    __thread int64_t __blink_io_read_site_line = 0;
    __thread const char* __blink_task_site_file = NULL;
    __thread int64_t __blink_task_site_line = 0;
    __thread int64_t __blink_task_site_col = 0;
  #else
    extern __thread int __blink_panic_armed;
    extern __thread jmp_buf __blink_panic_jmp;
    extern __thread char __blink_panic_msg[BLINK_PANIC_MSG_SIZE];
    extern __thread __blink_panic_cleanup_entry __blink_panic_cleanup_stack[BLINK_PANIC_CLEANUP_MAX];
    extern __thread size_t __blink_panic_cleanup_top;
    extern __thread size_t __blink_panic_cleanup_mark;
    extern __thread int __blink_in_cleanup_drain;
    extern __thread struct blink_scope* __blink_cleanup_floor;
    extern __thread struct blink_scope* __blink_panic_frame_floor;
    extern __thread struct blink_scope* __blink_scope_cur;
    extern __thread struct blink_scope* __blink_scope_own;
    extern __thread int __blink_unwinding;
    extern __thread int __blink_panic_reraise_next;
    extern __thread int __blink_panic_reraised;
    extern __thread int64_t __blink_panic_ns;
    extern __thread jmp_buf __blink_cleanup_thunk_jmp;
    extern __thread size_t __blink_cleanup_thunk_mark;
    extern __thread char __blink_cleanup_warnings[BLINK_CLEANUP_WARN_MAX][BLINK_CLEANUP_WARN_MSG_SIZE];
    extern __thread int __blink_cleanup_warning_count;
    extern __thread char __blink_other_panics[BLINK_OTHER_PANIC_MAX][BLINK_OTHER_PANIC_MSG_SIZE];
    extern __thread int __blink_other_panic_count;
    extern __thread int64_t __blink_other_panic_ns[BLINK_OTHER_PANIC_MAX];
    extern __thread void (*__blink_panic_test_hook)(const char* msg);
    extern __thread const char* __blink_io_read_site_file;
    extern __thread int64_t __blink_io_read_site_line;
    extern __thread const char* __blink_task_site_file;
    extern __thread int64_t __blink_task_site_line;
    extern __thread int64_t __blink_task_site_col;
  #endif
#else
static __thread int __blink_panic_armed = 0;
static __thread jmp_buf __blink_panic_jmp;
static __thread char __blink_panic_msg[BLINK_PANIC_MSG_SIZE] = {0};
static __thread __blink_panic_cleanup_entry __blink_panic_cleanup_stack[BLINK_PANIC_CLEANUP_MAX];
static __thread size_t __blink_panic_cleanup_top = 0;
static __thread size_t __blink_panic_cleanup_mark = 0;
static __thread int __blink_in_cleanup_drain = 0;
/* While a cleanup runs: the innermost scope at its start. A stop does not stop a cleanup (spec
   4.13), so a stop of this scope or of one around it does not count here. A scope that the
   cleanup itself opens still stops its own body. */
static __thread struct blink_scope* __blink_cleanup_floor = NULL;
/* The floor at the innermost armed frame, so a deadlock can tell a frame inside a cleanup from one around it. */
static __thread struct blink_scope* __blink_panic_frame_floor = NULL;
/* The innermost scope this thread runs in, and the innermost one this thread opened. */
static __thread struct blink_scope* __blink_scope_cur = NULL;
static __thread struct blink_scope* __blink_scope_own = NULL;
/* The number of cleanup drains that run on this thread now, so a scope tells an exit by an
   unwind from a normal one. */
static __thread int __blink_unwinding = 0;
/* A panic of a task is raised again by the task that joins it. `next` is set just before that
   raise, and `reraised` tells the frame that catches a panic whether it was one, so the request
   frame reports each task panic once. */
static __thread int __blink_panic_reraise_next = 0;
static __thread int __blink_panic_reraised = 0;
/* The time at which the last caught panic began, before its cleanups ran. */
static __thread int64_t __blink_panic_ns = 0;
static __thread jmp_buf __blink_cleanup_thunk_jmp;
static __thread size_t __blink_cleanup_thunk_mark = 0;
static __thread char __blink_cleanup_warnings[BLINK_CLEANUP_WARN_MAX][BLINK_CLEANUP_WARN_MSG_SIZE];
static __thread int __blink_cleanup_warning_count = 0;
static __thread char __blink_other_panics[BLINK_OTHER_PANIC_MAX][BLINK_OTHER_PANIC_MSG_SIZE];
static __thread int __blink_other_panic_count = 0;
static __thread int64_t __blink_other_panic_ns[BLINK_OTHER_PANIC_MAX];
static __thread void (*__blink_panic_test_hook)(const char* msg) = NULL;
BLINK_UNUSED static __thread const char* __blink_io_read_site_file = NULL;
BLINK_UNUSED static __thread int64_t __blink_io_read_site_line = 0;
/* The async.spawn site of the task this thread runs now, or NULL for a thread that runs no task. */
BLINK_UNUSED static __thread const char* __blink_task_site_file = NULL;
BLINK_UNUSED static __thread int64_t __blink_task_site_line = 0;
BLINK_UNUSED static __thread int64_t __blink_task_site_col = 0;
#endif

BLINK_RT_FN size_t __blink_cleanup_depth(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN size_t __blink_cleanup_depth(void) { return __blink_panic_cleanup_top; }
#endif

/* One assert_panics frame's save of the thread's catch state. A frame can open
 * while another is armed: a closure written in a test may hold assert_panics
 * and run from an armed body, or from a cleanup that an armed unwind drains.
 * The inner frame must catch its own panic and then give the outer frame back
 * its catch point, cleanup mark, drain flag and message, or the outer panic
 * longjmps into a dead frame or matches the inner message. */
typedef struct {
    jmp_buf prev_jmp;
    size_t prev_mark;
    int prev_drain;
    struct blink_scope* prev_floor;
    struct blink_scope* prev_frame_floor;
    /* A deadlock panic leaves a scope from its join, before the scope puts these back. */
    struct blink_scope* prev_scope_cur;
    struct blink_scope* prev_scope_own;
    /* A failed assertion in a cleanup of a skip leaves __blink_cleanup_leave_skip by a jump. */
    jmp_buf prev_thunk_jmp;
    size_t prev_thunk_mark;
    char prev_msg[BLINK_PANIC_MSG_SIZE];
} __blink_panic_frame;

/* Called before the frame's own setjmp, which C only allows inline. Clears the
 * drain flag so a panic inside this frame reaches this frame, even when the
 * frame runs inside a cleanup thunk. */
BLINK_RT_FN void __blink_panic_frame_enter(__blink_panic_frame* f);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_panic_frame_enter(__blink_panic_frame* f) {
    memcpy(f->prev_jmp, __blink_panic_jmp, sizeof(jmp_buf));
    f->prev_mark = __blink_panic_cleanup_mark;
    memcpy(f->prev_thunk_jmp, __blink_cleanup_thunk_jmp, sizeof(jmp_buf));
    f->prev_thunk_mark = __blink_cleanup_thunk_mark;
    f->prev_drain = __blink_in_cleanup_drain;
    f->prev_floor = __blink_cleanup_floor;
    f->prev_frame_floor = __blink_panic_frame_floor;
    f->prev_scope_cur = __blink_scope_cur;
    f->prev_scope_own = __blink_scope_own;
    memcpy(f->prev_msg, __blink_panic_msg, BLINK_PANIC_MSG_SIZE);
    __blink_panic_cleanup_mark = __blink_panic_cleanup_top;
    __blink_in_cleanup_drain = 0;
    __blink_panic_frame_floor = __blink_cleanup_floor;
    __blink_panic_armed++;
}
#endif

/* Called on every path out of the frame before it reports: after the body
 * returned, and after the caught message was matched. */
BLINK_RT_FN void __blink_panic_frame_leave(__blink_panic_frame* f);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_panic_frame_leave(__blink_panic_frame* f) {
    __blink_panic_armed--;
    memcpy(__blink_panic_jmp, f->prev_jmp, sizeof(jmp_buf));
    __blink_panic_cleanup_mark = f->prev_mark;
    memcpy(__blink_cleanup_thunk_jmp, f->prev_thunk_jmp, sizeof(jmp_buf));
    __blink_cleanup_thunk_mark = f->prev_thunk_mark;
    __blink_in_cleanup_drain = f->prev_drain;
    __blink_cleanup_floor = f->prev_floor;
    __blink_panic_frame_floor = f->prev_frame_floor;
    __blink_scope_cur = f->prev_scope_cur;
    __blink_scope_own = f->prev_scope_own;
    memcpy(__blink_panic_msg, f->prev_msg, BLINK_PANIC_MSG_SIZE);
}
#endif

/* Push a cleanup entry for an exit()/close() (`push`), or for the restore of a handler,
 * arena or panic hook (`push_restore`). Emitted `with` setup calls these every time; an
 * entry is kept only where an unwind can leave the frame by longjmp: under an armed frame,
 * or on a thread that runs tests. Past the cap an entry is dropped with no report: its
 * exit does not run on an unwind, and a restore stays undone unless an entry below the cap
 * covers the same state. */
BLINK_RT_FN void __blink_cleanup_push_entry(void* state, void (*run)(void*, int), int* done, int restore);
BLINK_RT_FN void __blink_cleanup_push(void* state, void (*run)(void*, int), int* done);
BLINK_RT_FN void __blink_cleanup_push_restore(void* state, void (*run)(void*, int));
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_cleanup_push_entry(void* state, void (*run)(void*, int), int* done, int restore) {
    if (!__blink_panic_armed && __blink_panic_test_hook == NULL) { return; }
    if (__blink_panic_cleanup_top >= BLINK_PANIC_CLEANUP_MAX) { return; }
    __blink_panic_cleanup_stack[__blink_panic_cleanup_top].state = state;
    __blink_panic_cleanup_stack[__blink_panic_cleanup_top].run = run;
    __blink_panic_cleanup_stack[__blink_panic_cleanup_top].done = done;
    __blink_panic_cleanup_stack[__blink_panic_cleanup_top].restore = restore;
    __blink_panic_cleanup_top++;
}
BLINK_RT_FN void __blink_cleanup_push(void* state, void (*run)(void*, int), int* done) {
    __blink_cleanup_push_entry(state, run, done, 0);
}
BLINK_RT_FN void __blink_cleanup_push_restore(void* state, void (*run)(void*, int)) {
    __blink_cleanup_push_entry(state, run, NULL, 1);
}
#endif

/* The drain of a panic that no frame catches: it bypasses exit() and close() (spec 4.7.2),
 * but the handlers, arena and hook of the abandoned frames must not reach the next test. */
BLINK_RT_FN void __blink_cleanup_restore_to(size_t mark);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_cleanup_restore_to(size_t mark) {
    while (__blink_panic_cleanup_top > mark) {
        __blink_panic_cleanup_entry* e = &__blink_panic_cleanup_stack[--__blink_panic_cleanup_top];
        if (e->restore) { e->run(e->state, 0); }
    }
}
#endif

/* Pop the top entry if it belongs to `state` (the normal-exit path: the
 * attribute-cleanup fires in LIFO order, so its entry is at the top). No-op
 * if dispatch already truncated past it. */
BLINK_RT_FN void __blink_cleanup_pop(void* state);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_cleanup_pop(void* state) {
    if (__blink_panic_cleanup_top > 0 &&
        __blink_panic_cleanup_stack[__blink_panic_cleanup_top - 1].state == state) {
        __blink_panic_cleanup_top--;
        /* The exit of a guard asks __blink_cleanup_of_skip() after this; a restore does not. */
        if (__blink_panic_cleanup_stack[__blink_panic_cleanup_top].restore) __blink_test_skip_passed(__blink_panic_cleanup_top);
    }
}
#endif

/* Run cleanup entries from the top down to `mark` (exclusive), each with
 * ok=0, then truncate. Sets each entry's `done` flag so the abandoned
 * attribute-cleanup (if it ever runs) won't double-exit. */
BLINK_RT_FN void __blink_cleanup_run_to(size_t mark);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_cleanup_run_to(size_t mark) {
    /* Mark the drain so a panic raised by a cleanup thunk (E0824) is captured
     * as a secondary warning and unwinds back here instead of re-entering the
     * armed assert_panics frame (see __blink_panic_dispatch). Save/restore the
     * flag and the per-thunk recovery buffer for nesting: a thunk may open its
     * own non-armed `with` whose own dispatch re-enters this drain. */
    int __prev_in_drain = __blink_in_cleanup_drain;
    jmp_buf __prev_thunk_jmp;
    memcpy(__prev_thunk_jmp, __blink_cleanup_thunk_jmp, sizeof(jmp_buf));
    __blink_in_cleanup_drain = BLINK_DRAIN_UNWIND;
    size_t __prev_thunk_mark = __blink_cleanup_thunk_mark;
    struct blink_scope* __prev_floor = __blink_cleanup_floor;
    __blink_unwinding++;
    while (__blink_panic_cleanup_top > mark) {
        __blink_panic_cleanup_top--;
        /* A block that this entry opens takes the index of the entry: no skip() leaves it. */
        __blink_test_skip_passed(__blink_panic_cleanup_top);
        __blink_panic_cleanup_entry* e = &__blink_panic_cleanup_stack[__blink_panic_cleanup_top];
        if (e->done && *e->done) { continue; }
        /* The per-type thunk owns the `done` flag: it sets done=1 then runs
         * exit/close exactly once. Do NOT pre-set done here, or the thunk
         * sees it already set and skips the cleanup it was pushed to run.
         *
         * Set a recovery point BEFORE invoking the thunk: if its exit/close
         * body panics, dispatch longjmps back here (returning nonzero) rather
         * than RETURNING into the panicking thunk — a bare return would let the
         * thunk run its post-panic fall-through, and runtime panic-callers
         * (blink_list_get/_set/_pop, bytes set, arg index) execute their
         * unsafe OOB access right after dispatch. The longjmp abandons that
         * frame; `done` was already set, so we never re-run it; the loop then
         * proceeds to the next handler (continue-drain). */
        if (e->run) {
            __blink_cleanup_thunk_mark = __blink_panic_cleanup_top;
            if (setjmp(__blink_cleanup_thunk_jmp) == 0) {
                e->run(e->state, 0);
            } else {
                __blink_cleanup_floor = __prev_floor;
            }
        }
    }
    __blink_unwinding--;
    __blink_in_cleanup_drain = __prev_in_drain;
    __blink_cleanup_thunk_mark = __prev_thunk_mark;
    memcpy(__blink_cleanup_thunk_jmp, __prev_thunk_jmp, sizeof(jmp_buf));
    __blink_test_skip_passed(mark);
}
#endif

/* Append a cleanup-panic message to the E0824 secondary-warning buffer. Drops
 * silently past the cap (mirrors the cleanup-stack drop-past-cap convention);
 * the count keeps incrementing so the runner can report how many were lost. */
BLINK_RT_FN void __blink_cleanup_warn_push(const char* msg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_cleanup_warn_push(const char* msg) {
    if (__blink_cleanup_warning_count < BLINK_CLEANUP_WARN_MAX) {
        snprintf(__blink_cleanup_warnings[__blink_cleanup_warning_count],
                 BLINK_CLEANUP_WARN_MSG_SIZE, "%s", msg ? msg : "");
    }
    __blink_cleanup_warning_count++;
}
#endif

/* The monotonic clock in nanoseconds: the time of a failure, so panics are ordered as they came. */
static inline int64_t __blink_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + (int64_t)ts.tv_nsec;
}

/* Append a panic that came after the first outcome of a scope, at the time it began (0 is now).
 * The list stays in the order the panics began. Drops past the cap; the count keeps the true
 * total. */
BLINK_RT_FN void __blink_other_panic_push_at(const char* msg, int64_t ns);
BLINK_RT_FN void __blink_other_panic_push(const char* msg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_other_panic_push_at(const char* msg, int64_t ns) {
    if (ns == 0) ns = __blink_now_ns();
    if (__blink_other_panic_count < BLINK_OTHER_PANIC_MAX) {
        int pos = __blink_other_panic_count;
        while (pos > 0 && __blink_other_panic_ns[pos - 1] > ns) pos--;
        for (int i = __blink_other_panic_count; i > pos; i--) {
            memcpy(__blink_other_panics[i], __blink_other_panics[i - 1], BLINK_OTHER_PANIC_MSG_SIZE);
            __blink_other_panic_ns[i] = __blink_other_panic_ns[i - 1];
        }
        snprintf(__blink_other_panics[pos], BLINK_OTHER_PANIC_MSG_SIZE, "%s", msg ? msg : "");
        __blink_other_panic_ns[pos] = ns;
    }
    __blink_other_panic_count++;
}
BLINK_RT_FN void __blink_other_panic_push(const char* msg) { __blink_other_panic_push_at(msg, 0); }
#endif

/* Shared panic dispatch. If a cleanup thunk is currently draining (E0824): the
 * original panic is already load-bearing, so capture this secondary message as
 * a warning and longjmp back to the per-thunk recovery point in
 * __blink_cleanup_run_to — NOT a bare return. The longjmp abandons the
 * panicking exit/close frame (so its unsafe post-panic fall-through never
 * runs), and the drain loop then continues to the next handler (continue-drain).
 * A frame opened inside a cleanup thunk clears the drain flag for its body
 * (__blink_panic_frame_enter), so the drain branch never steals a panic that
 * the inner assert_panics should catch. Else if armed: capture
 * the message, run in-body cleanup down to the armed frame's mark, then longjmp
 * into assert_panics. Else if a test-hook is installed: the test
 * runner registered it to record the failure and longjmp back to its per-test
 * frame so an uncaught panic fails one test instead of killing the whole binary.
 * If none of those: the panic is uncaught, so report it and exit 101 (spec §2.20). */
#define BLINK_TASK_OUTCOME_SKIP 1
#define BLINK_TASK_OUTCOME_ASSERT 2
BLINK_RT_FN void* __blink_test_task_take_outcome(void);
BLINK_RT_FN void* __blink_test_task_take_drain_failure(void);
BLINK_RT_FN void* __blink_test_task_skip_outcome(void);
BLINK_RT_FN int __blink_test_task_outcome_kind(void* o);
BLINK_RT_FN int __blink_test_task_outcome_raised(void* o);
BLINK_RT_FN int64_t __blink_test_task_outcome_ns(void* o);
BLINK_RT_FN const char* __blink_test_task_outcome_text(void* o);
BLINK_RT_FN void __blink_test_task_outcome_free(void* o);
BLINK_RT_FN void __blink_test_task_outcome_raise(void* o, const char* cause);
BLINK_RT_FN void __blink_test_note_fail_time(void);
BLINK_RT_FN void __blink_test_hint_fail_time(int64_t ns);
BLINK_RT_FN int64_t __blink_test_fail_time_ns(void);
BLINK_RT_FN int __blink_test_swap_inflight(const char* first, void* outcome, int64_t first_ns);
BLINK_RT_FN void blink_scopes_abandon(const char* msg, void* limit);
BLINK_RT_FN const char* blink_scopes_abandon_first(const char* msg, void** outcome, int64_t* first_ns, void* limit);
BLINK_RT_FN void* blink_scopes_mark(void);
BLINK_RT_FN void __blink_panic_dispatch(const char* msg);
BLINK_RT_FN void blink_request_note_panic(const char* text, const char* message, const char* place);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_scopes_abandon(const char* msg, void* limit);
/* Copies a panic text into a buffer of BLINK_PANIC_MSG_SIZE. A text that does not fit loses its
   middle and keeps its " at file:line" end, and no character is split. */
static void blink_panic_text_copy(char* buf, const char* msg) {
    size_t n = msg ? strlen(msg) : 0;
    if (n < BLINK_PANIC_MSG_SIZE) {
        memcpy(buf, msg ? msg : "", n);
        buf[n] = '\0';
        return;
    }
    const char* end = msg + n;
    for (const char* p = end - 4; p > end - BLINK_PANIC_MSG_SIZE / 2; p--) {
        if (memcmp(p, " at ", 4) == 0) { end = p; break; }
    }
    size_t tail = (size_t)(msg + n - end);
    size_t head = BLINK_PANIC_MSG_SIZE - 1 - 3 - tail;
    while (head > 0 && ((unsigned char)msg[head] & 0xC0) == 0x80) head--;
    memcpy(buf, msg, head);
    memcpy(buf + head, "...", 3);
    memcpy(buf + head + 3, end, tail + 1);
}
BLINK_RT_FN void __blink_panic_dispatch(const char* msg) {
    /* The call that panics can have the arena set, and code that catches the panic runs on. */
    __blink_current_arena = NULL;
    int reraised = __blink_panic_reraise_next;
    __blink_panic_reraise_next = 0;
    if (__builtin_expect(__blink_in_cleanup_drain, 0)) {
        __blink_cleanup_warn_push(msg);
        /* A scope that raised here gave the time of a failure that is no result of the test. */
        __blink_test_hint_fail_time(0);
        /* What the thunk pushed leaves now, while its frames are alive: after the longjmp
           those entries would point into dead stack. */
        __blink_cleanup_run_to(__blink_cleanup_thunk_mark);
        longjmp(__blink_cleanup_thunk_jmp, 1);
    }
    __blink_test_note_fail_time();
    if (__builtin_expect(__blink_panic_armed, 0)) {
        int64_t began = __blink_now_ns();
        blink_panic_text_copy(__blink_panic_msg, msg);
        __blink_cleanup_run_to(__blink_panic_cleanup_mark);
        __blink_panic_reraised = reraised;
        __blink_panic_ns = began;
        longjmp(__blink_panic_jmp, 1);
    }
    if (__builtin_expect(__blink_panic_test_hook != NULL, 0)) {
        void* earlier = NULL;
        int64_t first_ns = 0;
        const char* first = blink_scopes_abandon_first(msg, &earlier, &first_ns, NULL);
        if (first) {
            if (earlier) __blink_test_task_outcome_raise(earlier, first);
            msg = first;
        }
        __blink_panic_test_hook(msg);   /* records failure + longjmps; never returns */
    }
    fprintf(stderr, "%s\n", msg ? msg : "panic");
    if (__blink_task_site_file != NULL) {
        fprintf(stderr, "  in the task spawned at %s:%lld:%lld\n", __blink_task_site_file,
                (long long)__blink_task_site_line, (long long)__blink_task_site_col);
    }
    exit(101);
}
#endif

/* A fault with no Blink line to name is not a panic: Blink code cannot act on it, so no
   hook, no assert_panics frame, no test record and no cleanup drain may take it. */
BLINK_RT_FN void __blink_fatal(const char* msg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_fatal(const char* msg) {
    fprintf(stderr, "%s\n", msg);
    exit(101);
}
#endif

BLINK_RT_FN void __blink_panic_dispatchf(const char* fmt, ...);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_panic_dispatchf(const char* fmt, ...) {
    char __buf[BLINK_PANIC_MSG_SIZE];
    va_list __ap;
    va_start(__ap, fmt);
    vsnprintf(__buf, BLINK_PANIC_MSG_SIZE, fmt, __ap);
    va_end(__ap);
    __blink_panic_dispatch(__buf);
}
#endif

BLINK_RT_FN void __blink_panic_dispatch_at(const char* what, const char* file, int64_t line);

/* A fault that Blink code caused, raised at the call that caused it. The text has no
   `blink: ` lead-in, so a panic hook sees one message form for a fault and for `panic()`. */
BLINK_RT_FN void __blink_panic_dispatchf_at(const char* file, int64_t line, const char* fmt, ...);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_panic_dispatchf_at(const char* file, int64_t line, const char* fmt, ...) {
    char __buf[BLINK_PANIC_MSG_SIZE];
    va_list __ap;
    va_start(__ap, fmt);
    vsnprintf(__buf, BLINK_PANIC_MSG_SIZE, fmt, __ap);
    va_end(__ap);
    __blink_panic_dispatch_at(__buf, file, line);
}
#endif

BLINK_RT_FN blink_arena_chunk* blink_arena_chunk_new(int64_t capacity);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_arena_chunk* blink_arena_chunk_new(int64_t capacity) {
    blink_arena_chunk* c = (blink_arena_chunk*)GC_MALLOC(sizeof(blink_arena_chunk));
    if (!c) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    /* Pad by BLINK_ARENA_ALIGN so we can re-align the payload start: bdwgc
       guarantees granule alignment (8 on 32-bit, 16 on 64-bit), and callers
       need a 16-byte boundary for their allocations. Payload must be scanned
       (not atomic): arena-resident structs can hold pointers into the GC
       heap (e.g. `Str` fields produced by interpolation), and those
       pointers need to stay reachable until arena teardown. */
    char* raw = (char*)GC_MALLOC((size_t)capacity + BLINK_ARENA_ALIGN);
    if (!raw) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    uintptr_t aligned = ((uintptr_t)raw + BLINK_ARENA_ALIGN - 1)
                        & ~(uintptr_t)(BLINK_ARENA_ALIGN - 1);
    c->next = NULL;
    c->data = (char*)aligned;
    c->capacity = capacity;
    c->used = 0;
    return c;
}
#endif

BLINK_RT_FN blink_arena_t* blink_arena_create(int64_t chunk_size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_arena_t* blink_arena_create(int64_t chunk_size) {
    blink_arena_t* a = (blink_arena_t*)GC_MALLOC(sizeof(blink_arena_t));
    if (!a) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    a->max_chunk_size = chunk_size > 0 ? chunk_size : BLINK_ARENA_DEFAULT_CHUNK_SIZE;
    a->head = blink_arena_chunk_new(a->max_chunk_size < BLINK_ARENA_FIRST_CHUNK_SIZE ? a->max_chunk_size : BLINK_ARENA_FIRST_CHUNK_SIZE);
    a->parent = __blink_open_arena;
    a->depth = a->parent ? a->parent->depth + 1 : 1;
    __atomic_fetch_add(&blink_arenas_open, 1, __ATOMIC_RELAXED);
    return a;
}
#endif

BLINK_RT_FN int64_t blink_arena_open_count(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_arena_open_count(void) {
    return __atomic_load_n(&blink_arenas_open, __ATOMIC_RELAXED);
}
#endif

/* Each way out of an arena's block calls this once: after blink_arena_destroy, or in place of
   it when a panic jumps out. A panic leaves the memory to the collector, because a task may
   still read it, and from then on a box there lives as long as a box on the heap. A count
   that is too low lets a store keep a box that ends before its container, so it is fatal.
   Inline in every TU, so a --debug build has the check. */
static inline void blink_arena_ended(void) {
    int64_t before = __atomic_fetch_sub(&blink_arenas_open, 1, __ATOMIC_RELAXED);
    (void)before;
#ifdef BLINK_DEBUG
    if (before <= 0) __blink_fatal("blink: internal error: an arena ended twice");
#endif
}

BLINK_RT_FN void blink_arena_destroy(blink_arena_t* a);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_arena_destroy(blink_arena_t* a) {
    if (!a) return;
    blink_arena_chunk* c = a->head;
    while (c) {
        blink_arena_chunk* next = c->next;
        GC_FREE(c->data);
        GC_FREE(c);
        c = next;
    }
    a->head = NULL;
    GC_FREE(a);
}
#endif

/* The end of an arena's block. In a --debug build the memory is overwritten and left to the
   collector, so a read of a value that ended with the block finds the pattern and not the old
   value. Inline in every TU, so a --debug build has it with the prebuilt archive too. */
#define BLINK_ARENA_DEAD_BYTE 0xDB
static inline void blink_arena_close(blink_arena_t* a) {
#ifdef BLINK_DEBUG
    for (blink_arena_chunk* c = a->head; c; c = c->next) memset(c->data, BLINK_ARENA_DEAD_BYTE, (size_t)c->capacity);
    a->head = NULL;
#endif
    blink_arena_destroy(a);
}

/* Exposed as `std.arena.bytes_used()`. Sums logical bump-allocated bytes
   (including alignment padding) across chunks of the active arena. */
BLINK_RT_FN int64_t blink_arena_bytes_used(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_arena_bytes_used(void) {
    blink_arena_t* a = __blink_open_arena;
    if (a == NULL) return 0;
    int64_t total = 0;
    blink_arena_chunk* c = a->head;
    while (c != NULL) {
        total += c->used;
        c = c->next;
    }
    return total;
}
#endif

BLINK_RT_FN void* blink_arena_alloc(blink_arena_t* a, int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_arena_alloc(blink_arena_t* a, int64_t size) {
    if (size <= 0) size = 1;
    int64_t aligned = (size + BLINK_ARENA_ALIGN - 1) & ~(BLINK_ARENA_ALIGN - 1);
    blink_arena_chunk* head = a->head;
    if (!head || head->used + aligned > head->capacity) {
        int64_t next = head ? head->capacity * 2 : BLINK_ARENA_FIRST_CHUNK_SIZE;
        if (next > a->max_chunk_size) next = a->max_chunk_size;
        if (aligned > next) {
            /* Splice the dedicated chunk *after* head so head's remaining free
               space stays reachable for subsequent small allocations. */
            blink_arena_chunk* big = blink_arena_chunk_new(aligned);
            big->used = aligned;
            if (head) {
                big->next = head->next;
                head->next = big;
            } else {
                a->head = big;
            }
            memset(big->data, 0, (size_t)aligned);
            return big->data;
        }
        blink_arena_chunk* fresh = blink_arena_chunk_new(next);
        fresh->next = head;
        a->head = fresh;
        head = fresh;
    }
    void* p = head->data + head->used;
    head->used += aligned;
    memset(p, 0, (size_t)aligned);
    return p;
}
#endif

/* The collector scans every arena chunk, so an arena has no atomic memory. Kept for API
   symmetry with GC_MALLOC / GC_MALLOC_ATOMIC. */
BLINK_RT_FN void* blink_arena_alloc_atomic(blink_arena_t* a, int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_arena_alloc_atomic(blink_arena_t* a, int64_t size) {
    return blink_arena_alloc(a, size);
}
#endif

BLINK_RT_FN void* blink_alloc(int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_alloc(int64_t size) {
    blink_arena_t* a = __blink_current_arena;
    if (a != NULL) return blink_arena_alloc(a, size);
    void* p = GC_MALLOC((size_t)size);
    if (!p) {
        fprintf(stderr, "blink: out of memory\n");
        exit(1);
    }
    return p;
}
#endif

/* For a block that never holds a pointer, such as string or byte data: the
   GC neither scans it nor zero-fills it, so the caller must write every byte
   it later reads. GC_REALLOC keeps the kind of an object, so blink_realloc
   keeps the block atomic. In an arena the two kinds are the same memory. */
BLINK_RT_FN void* blink_alloc_atomic(int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_alloc_atomic(int64_t size) {
    blink_arena_t* a = __blink_current_arena;
    if (a != NULL) return blink_arena_alloc_atomic(a, size);
    void* p = GC_MALLOC_ATOMIC((size_t)size);
    if (!p) {
        fprintf(stderr, "blink: out of memory\n");
        exit(1);
    }
    return p;
}
#endif

/* A heap copy of a struct whose pointer words are known. The collector scans
   only the words its descriptor marks, so a struct that is mostly integers costs
   the marker only its pointers. One cell per struct type holds the descriptor,
   built on first use from that type's pointer spans: `spans` is n pairs of
   (byte offset, byte length), and every word a span touches is marked. A
   descriptor of 0 means no word can hold a pointer, so the copy is atomic. A
   typed block must never reach GC_REALLOC, which would drop its descriptor. */
typedef struct { GC_descr descr; int ready; } blink_gc_descr_cell;

BLINK_RT_FN GC_descr blink_gc_descr_init(blink_gc_descr_cell* cell, int64_t size, const int64_t* spans, int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN GC_descr blink_gc_descr_init(blink_gc_descr_cell* cell, int64_t size, const int64_t* spans, int64_t n) {
    int64_t wsz = (int64_t)sizeof(GC_word);
    int64_t nwords = (size + wsz - 1) / wsz;
    int64_t bits = (int64_t)(8 * sizeof(GC_word));
    GC_word* bm = (GC_word*)calloc((size_t)((nwords + bits - 1) / bits + 1), sizeof(GC_word));
    if (!bm) {
        fprintf(stderr, "blink: out of memory\n");
        exit(1);
    }
    for (int64_t i = 0; i < n; i++) {
        int64_t off = spans[2 * i];
        int64_t len = spans[2 * i + 1];
        if (len <= 0) continue;
        for (int64_t w = off / wsz; w <= (off + len - 1) / wsz && w < nwords; w++) GC_set_bit(bm, w);
    }
    GC_descr d = GC_make_descriptor(bm, (size_t)nwords);
    free(bm);
    /* Two threads may both build it; they build the same value. The store is atomic, because
       two plain stores of one cell are a race whatever they write. */
    __atomic_store_n(&cell->descr, d, __ATOMIC_RELAXED);
    __atomic_store_n(&cell->ready, 1, __ATOMIC_RELEASE);
    return d;
}
#endif

static inline GC_descr blink_gc_descr_get(blink_gc_descr_cell* cell, int64_t size, const int64_t* spans, int64_t n) {
    if (__builtin_expect(__atomic_load_n(&cell->ready, __ATOMIC_ACQUIRE), 1)) return __atomic_load_n(&cell->descr, __ATOMIC_RELAXED);
    return blink_gc_descr_init(cell, size, spans, n);
}

/* Where this thread allocates for a container that `owner` holds: that arena when it is open
   on this thread, else the GC heap (NULL). An arena has no lock, so a task does not allocate
   in the arena of another task. The collector scans arena memory, so a block there may point
   to the heap. */
static inline blink_arena_t* blink_arena_here(blink_arena_t* owner) {
    if (owner == NULL) return NULL;
    for (blink_arena_t* a = __blink_open_arena; a != NULL; a = a->parent) {
        if (a == owner) return owner;
    }
    return NULL;
}

/* A typed allocation in a named arena, or on the GC heap when owner is NULL, whatever
   arena is active: an element box goes where the container that keeps it lives. */
BLINK_RT_FN void* blink_alloc_typed_in(blink_arena_t* owner, int64_t size, GC_descr d);
BLINK_RT_FN void* blink_alloc_atomic_in(blink_arena_t* owner, int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_alloc_typed_in(blink_arena_t* owner, int64_t size, GC_descr d) {
    if (owner != NULL) return blink_arena_alloc(owner, size);
    if (d == 0) return blink_alloc_atomic_in(NULL, size);
    /* The descriptor may cover the last word whole, so the block must too. */
    int64_t wsz = (int64_t)sizeof(GC_word);
    void* p = GC_MALLOC_EXPLICITLY_TYPED((size_t)((size + wsz - 1) / wsz * wsz), d);
    if (!p) {
        fprintf(stderr, "blink: out of memory\n");
        exit(1);
    }
    return p;
}
#endif

BLINK_RT_FN void* blink_alloc_typed(int64_t size, GC_descr d);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_alloc_typed(int64_t size, GC_descr d) {
    return blink_alloc_typed_in(__blink_current_arena, size, d);
}
#endif

/* A thread pool, task, handle or channel is shared with other threads and read after
   the arena it was made in closes, and arena promotion passes its pointer through
   unchanged. So it always lives on the GC heap, even inside `with arena`. */
BLINK_RT_FN void* blink_alloc_shared(int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_alloc_shared(int64_t size) {
    void* p = GC_MALLOC((size_t)size);
    if (!p) {
        fprintf(stderr, "blink: out of memory\n");
        exit(1);
    }
    return p;
}
#endif

/* Sets the current arena aside for blocks that outlive it, such as what `async.spawn` hands
   a task. Each suspend pairs with a resume of its result. */
BLINK_RT_FN blink_arena_t* blink_arena_suspend(void);
BLINK_RT_FN void blink_arena_resume(blink_arena_t* a);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_arena_t* blink_arena_suspend(void) {
    blink_arena_t* a = __blink_current_arena;
    __blink_current_arena = NULL;
    return a;
}

BLINK_RT_FN void blink_arena_resume(blink_arena_t* a) {
    __blink_current_arena = a;
}
#endif

/* Arena-aware realloc. ptr must be owned by owner: an arena, or the GC heap
   when owner is NULL. GC_REALLOC on an interior pointer into an arena chunk
   would free the whole chunk out from under us and crash on arena destroy.
   So in an arena, allocate fresh and copy; the old buffer is reclaimed
   wholesale on arena tear-down. */
BLINK_RT_FN void* blink_realloc_in(blink_arena_t* owner, void* ptr, int64_t old_size, int64_t new_size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_realloc_in(blink_arena_t* owner, void* ptr, int64_t old_size, int64_t new_size) {
    if (owner != NULL) {
        void* np = blink_arena_alloc(owner, new_size);
        if (ptr && old_size > 0) {
            int64_t copy = old_size < new_size ? old_size : new_size;
            memcpy(np, ptr, (size_t)copy);
        }
        return np;
    }
    void* p = GC_REALLOC(ptr, (size_t)new_size);
    if (!p) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    return p;
}
#endif

/* For a buffer made in this same call, so the active arena owns it. A container
   outlives the call and may grow under another arena: it uses blink_realloc_in
   with its owner. */
BLINK_RT_FN void* blink_realloc(void* ptr, int64_t old_size, int64_t new_size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_realloc(void* ptr, int64_t old_size, int64_t new_size) {
    return blink_realloc_in(__blink_current_arena, ptr, old_size, new_size);
}
#endif

/* Allocation in a named arena, or on the GC heap when owner is NULL, whatever
   arena is active. A container grows here, in the allocator that owns it: a
   List made on the GC heap and pushed to inside `with arena` must not point
   into the arena once the block destroys it. */
BLINK_RT_FN void* blink_alloc_in(blink_arena_t* owner, int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_alloc_in(blink_arena_t* owner, int64_t size) {
    if (owner != NULL) return blink_arena_alloc(owner, size);
    void* p = GC_MALLOC((size_t)size);
    if (!p) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    return p;
}
#endif

/* The growth of a container's storage. When its arena is not open on this thread, the storage
   moves to the GC heap and stays there, so `owner` becomes NULL. The heap block is scanned,
   because the container does not record whether its slots hold pointers. */
BLINK_RT_FN void* blink_grow_in(blink_arena_t** owner, void* ptr, int64_t old_size, int64_t new_size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_grow_in(blink_arena_t** owner, void* ptr, int64_t old_size, int64_t new_size) {
    if (blink_arena_here(*owner) == *owner) return blink_realloc_in(*owner, ptr, old_size, new_size);
    void* np = blink_alloc_in(NULL, new_size);
    memcpy(np, ptr, (size_t)old_size);
    *owner = NULL;
    return np;
}
#endif

BLINK_RT_FN void* blink_alloc_atomic_in(blink_arena_t* owner, int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_alloc_atomic_in(blink_arena_t* owner, int64_t size) {
    if (owner != NULL) return blink_arena_alloc_atomic(owner, size);
    void* p = GC_MALLOC_ATOMIC((size_t)size);
    if (!p) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    return p;
}
#endif

BLINK_RT_FN char* blink_strdup(const char* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN char* blink_strdup(const char* s) {
    if (!s) return NULL;
    size_t len = strlen(s) + 1;
    char* p = (char*)GC_MALLOC_ATOMIC(len);
    if (!p) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    memcpy(p, s, len);
    return p;
}
#endif

/* ── Str representation ─────────────────────────────────────────────────
   A Str points at NUL-terminated UTF-8 bytes, so C code can read it as a C
   string. The 16 bytes right before those bytes hold a header that records
   the byte length and the codepoint count, so byte_len and len are O(1) and
   no operation has to scan for the NUL. A Str cannot hold a NUL byte, so the
   length and the terminator agree.

   Every Str must come from a producer that writes the header:
   blink_str_alloc and the blink_str_from_* copies here, BLINK_STR_STATIC for
   a literal in the runtime, and the compiler for a literal in a program. A
   bare C string (argv, getenv, a C literal) is not a Str until it is copied.

   `cps_plus1` holds the codepoint count plus one; 0 means not recorded, and
   len() then counts. A codepoint is a byte that is not a continuation byte
   (10xxxxxx), the same rule for every producer and for the --debug check, so
   bytes that are not valid UTF-8 (a file read as is) still get a count and
   never a panic. A count that does not fit is stored as 0.

   A header is never written after its Str exists: compiled literals live in
   read-only memory. So the producer sets `cps_plus1` once its bytes are final
   (after any blink_str_shrink, which rewrites the header), and a compiled
   literal is not aligned, so the header is read with memcpy. `magic` sits
   right before the bytes so a check can find a pointer that never had a
   header. The compiler writes literal headers as bytes, little-endian. */
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "blink: the Str header layout assumes a little-endian target"
#endif

typedef struct {
    int64_t len;
    uint32_t cps_plus1;
    uint32_t magic;
} blink_str_hdr;

#define BLINK_STR_HDR_SIZE ((int64_t)16)
#define BLINK_STR_MAGIC ((uint32_t)0x9E3779B1u)

_Static_assert(sizeof(blink_str_hdr) == 16, "blink_str_hdr must be 16 bytes");

/* How far before the bytes `cps_plus1` sits. */
#define BLINK_STR_CPS_BACK ((int64_t)8)
_Static_assert(__builtin_offsetof(blink_str_hdr, cps_plus1) == 16 - 8, "cps_plus1 must sit 8 bytes before the Str");

/* A Str-shaped static for a literal the runtime returns. `name.d` is the Str.
   `text` must be ASCII: C cannot count codepoints at compile time, so the
   count recorded is the byte count. Every use is a C literal except the CLI
   version, and scripts/stamp_cli_version.sh rejects a version that is not
   ASCII. */
#define BLINK_STR_STATIC(name, text) \
    BLINK_UNUSED static const struct { blink_str_hdr h; char d[sizeof(text)]; } name = \
        { { (int64_t)sizeof(text) - 1, (uint32_t)sizeof(text), BLINK_STR_MAGIC }, text }

/* On by default: the check costs one load and one compare in len, and a
   pointer without a header would otherwise read garbage as a length. */
#ifndef BLINK_STR_CHECK
#define BLINK_STR_CHECK 1
#endif

BLINK_RT_FN void blink_str_bad(const char* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_str_bad(const char* s) {
    if (!s) {
        __blink_fatal("blink: internal error: a Str is NULL");
    }
    __blink_fatal("blink: internal error: a Str has no length header "
                  "(a C string reached Blink without a copy)");
}
#endif

/* Inline in every TU, archive or not: len is on the hot path of every byte loop. */
static inline int64_t blink_str_len(const char* s) {
#if BLINK_STR_CHECK
    uint32_t magic;
    if (__builtin_expect(s == NULL, 0)) { blink_str_bad(s); }
    memcpy(&magic, s - 4, sizeof(magic));
    if (__builtin_expect(magic != BLINK_STR_MAGIC, 0)) { blink_str_bad(s); }
#endif
    int64_t n;
    memcpy(&n, s - BLINK_STR_HDR_SIZE, sizeof(n));
    return n;
}

static inline int64_t blink_str_count_cps(const char* p, int64_t n) {
    int64_t c = 0;
    for (int64_t i = 0; i < n; i++) c += (((unsigned char)p[i]) & 0xC0) != 0x80;
    return c;
}

/* The raw field: count + 1, or 0 when not recorded. Tests read it to tell a
   recorded count from a fallback. */
static inline int64_t blink_str_recorded_cps(const char* s) {
    (void)blink_str_len(s);
    uint32_t c;
    memcpy(&c, s - BLINK_STR_CPS_BACK, sizeof(c));
    return (int64_t)c;
}

/* The longest Str whose recorded count a --debug len() checks with a full
   walk. `blink test` builds with --debug, so a walk on every call would make
   a loop bounded by s.len() quadratic in debug and test builds. */
#define BLINK_STR_CPS_CHECK_MAX ((int64_t)4096)

/* Inline in every TU, so a --debug build checks the calls it compiles. Only
   those: the prebuilt std archive is not built with BLINK_DEBUG, so a len()
   inside a std function trusts the count even under --debug. */
static inline int64_t blink_str_cp_len(const char* s) {
    int64_t n = blink_str_len(s);
    uint32_t c;
    memcpy(&c, s - BLINK_STR_CPS_BACK, sizeof(c));
    if (__builtin_expect(c == 0, 0)) return blink_str_count_cps(s, n);
#ifdef BLINK_DEBUG
    int64_t cps = (int64_t)c - 1;
    if (n <= BLINK_STR_CPS_CHECK_MAX) {
        int64_t walked = blink_str_count_cps(s, n);
        if (walked != cps) {
            char msg[128];
            snprintf(msg, sizeof msg, "blink: internal error: a Str records %lld codepoints but holds %lld",
                     (long long)cps, (long long)walked);
            __blink_fatal(msg);
        }
    } else if (cps > n || (cps * 4 < n && blink_str_count_cps(s, n) != cps)) {
        /* Valid text holds n/4 to n codepoints in n bytes, so only a low count costs a walk. A Str
           from fs.read or a process can hold invalid bytes, and a low count is right for those. */
        char msg[128];
        snprintf(msg, sizeof msg, "blink: internal error: a Str records %lld codepoints in %lld bytes",
                 (long long)cps, (long long)n);
        __blink_fatal(msg);
    }
#endif
    return (int64_t)c - 1;
}

/* Set by the producer once the bytes are final. */
static inline void blink_str_set_cps(char* data, int64_t cps) {
    uint32_t c = (cps >= 0 && cps < (int64_t)UINT32_MAX) ? (uint32_t)(cps + 1) : 0;
    memcpy(data - BLINK_STR_CPS_BACK, &c, sizeof(c));
}

static inline void blink_str_count_and_set_cps(char* data) {
    blink_str_set_cps(data, blink_str_count_cps(data, blink_str_len(data)));
}

static inline void blink_str_write_hdr(char* data, int64_t len) {
    blink_str_hdr h = { len, 0, BLINK_STR_MAGIC };
    memcpy(data - BLINK_STR_HDR_SIZE, &h, sizeof(h));
    data[len] = '\0';
}

/* A heap Str is the only pointer to its block and points 16 bytes past the
   start. The system libgc treats any interior pointer as live, but the
   vendored one (cross-target and release builds) is built without
   ALL_INTERIOR_POINTERS and would free the block, so the offset is
   registered. The GC checks the table at mark time, so registering on the
   first allocation is soon enough, and a repeat is harmless. */
static inline void blink_str_gc_offset(void) {
    static int registered = 0;
    if (__builtin_expect(!__atomic_load_n(&registered, __ATOMIC_RELAXED), 0)) {
        GC_register_displacement((size_t)BLINK_STR_HDR_SIZE);
        __atomic_store_n(&registered, 1, __ATOMIC_RELAXED);
    }
}

/* Room for a Str of `len` bytes, header and terminator written. The caller
   fills the bytes. Arena-aware, like every other runtime allocation. */
BLINK_RT_FN char* blink_str_alloc(int64_t len);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN char* blink_str_alloc(int64_t len) {
    blink_str_gc_offset();
    char* base = (char*)blink_alloc_atomic(BLINK_STR_HDR_SIZE + len + 1);
    char* data = base + BLINK_STR_HDR_SIZE;
    blink_str_write_hdr(data, len);
    return data;
}
#endif

/* The same on the GC heap, never in an arena, and not scanned by the GC: for
   a Str that must outlive any open `with arena` (what blink_strdup gave). */
BLINK_RT_FN char* blink_str_alloc_gc(int64_t len);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN char* blink_str_alloc_gc(int64_t len) {
    blink_str_gc_offset();
    char* base = (char*)GC_MALLOC_ATOMIC((size_t)(BLINK_STR_HDR_SIZE + len + 1));
    if (!base) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    char* data = base + BLINK_STR_HDR_SIZE;
    blink_str_write_hdr(data, len);
    return data;
}
#endif

/* A shorter length for a Str this code just allocated and nothing else has
   seen yet. */
static inline void blink_str_shrink(char* data, int64_t len) {
    blink_str_write_hdr(data, len);
}

/* A Str copy of `n` bytes from outside Blink. Bytes from a file or a socket
   can hold a NUL, which a Str cannot, so the copy ends at the first one. */
BLINK_RT_FN const char* blink_str_from_bytes(const char* p, int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_from_bytes(const char* p, int64_t n) {
    if (n < 0) n = 0;
    const char* nul = n > 0 ? (const char*)memchr(p, 0, (size_t)n) : NULL;
    if (nul) n = (int64_t)(nul - p);
    char* s = blink_str_alloc(n);
    if (n > 0) memcpy(s, p, (size_t)n);
    blink_str_count_and_set_cps(s);
    return s;
}
#endif

/* blink_str_from_bytes on the GC heap, for a Str that must outlive any open
   `with arena`. */
BLINK_RT_FN const char* blink_str_from_bytes_gc(const char* p, int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_from_bytes_gc(const char* p, int64_t n) {
    if (n < 0) n = 0;
    const char* nul = n > 0 ? (const char*)memchr(p, 0, (size_t)n) : NULL;
    if (nul) n = (int64_t)(nul - p);
    char* s = blink_str_alloc_gc(n);
    if (n > 0) memcpy(s, p, (size_t)n);
    blink_str_count_and_set_cps(s);
    return s;
}
#endif

/* A Str copy of a C string. NULL stays NULL so the caller decides what an
   absent value means. */
BLINK_RT_FN const char* blink_str_from_cstr(const char* p);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_from_cstr(const char* p) {
    if (!p) return NULL;
    int64_t n = (int64_t)strlen(p);
    char* s = blink_str_alloc(n);
    memcpy(s, p, (size_t)n);
    blink_str_count_and_set_cps(s);
    return s;
}
#endif

/* The same on the GC heap (see blink_str_alloc_gc). */
BLINK_RT_FN const char* blink_str_from_cstr_gc(const char* p);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_from_cstr_gc(const char* p) {
    if (!p) return NULL;
    int64_t n = (int64_t)strlen(p);
    char* s = blink_str_alloc_gc(n);
    memcpy(s, p, (size_t)n);
    blink_str_count_and_set_cps(s);
    return s;
}
#endif

/* A Str that a foreign function returned. The C side owns that memory and
   wrote no header, so it is copied. A NULL here cannot be a Str. */
BLINK_RT_FN const char* blink_str_from_foreign(const char* p, const char* symbol);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_from_foreign(const char* p, const char* symbol) {
    if (!p) {
        char msg[BLINK_PANIC_MSG_SIZE];
        snprintf(msg, sizeof msg, "blink: foreign function `%s` returned NULL for a Str; "
                 "declare it `-> Ptr[U8]` and use `.to_str()` to handle NULL", symbol);
        __blink_fatal(msg);
    }
    return blink_str_from_cstr(p);
}
#endif

BLINK_STR_STATIC(blink_str_empty_lit, "");
#define BLINK_STR_EMPTY (blink_str_empty_lit.d)

/* Promotion allocation: target==NULL means GC heap; else allocate in target
   arena. Bypasses __blink_current_arena because during promotion the TLS may
   still reference the inner (dying) arena. */
BLINK_RT_FN void* blink_promote_alloc(blink_arena_t* target, int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_promote_alloc(blink_arena_t* target, int64_t size) {
    return blink_alloc_in(target, size);
}
#endif

BLINK_RT_FN void* blink_promote_alloc_atomic(blink_arena_t* target, int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_promote_alloc_atomic(blink_arena_t* target, int64_t size) {
    return blink_alloc_atomic_in(target, size);
}
#endif

/* One store that moves a value's boxes to where the store keeps them. The compiler writes
   one fixer per type: it reads the copy at `place`, gives each box in it a fresh copy in
   `home`, and hands that copy to blink_rehome_later instead of fixing it in a nested call,
   so the C stack does not grow with the depth of the value. A waiting box needs no GC root:
   its parent, reached from the value being stored, already points at it. */
typedef struct blink_rehome_work blink_rehome_work;
typedef void (*blink_rehome_fixer)(void* place, blink_rehome_work* work);
typedef struct { blink_rehome_fixer fix; void* place; } blink_rehome_item;
#define BLINK_REHOME_INLINE_ITEMS 16
struct blink_rehome_work {
    blink_arena_t* home;
    blink_rehome_item* items;
    int64_t len;
    int64_t cap;
    blink_rehome_item first[BLINK_REHOME_INLINE_ITEMS];
};

/* Whether a value this thread stores can keep its boxes when the store's home is `home`. A
   live box is on the GC heap or in an open arena. When this thread opened every open arena,
   each one outlives `home`, the innermost. Another thread's arena can end first, and a
   captured or received value can have boxes there, so one such arena makes each store copy
   the boxes that blink_rehome_home_has does not find.
   A relaxed load is enough, because the operation that passes the value orders the two
   threads: the mutex of the channel (send, then recv), of the pool queue (spawn, then the
   start of the task) or of the handle (the end of the task, then await). The maker counted
   its arena before that operation and lowers the count only when the arena ends, so the
   load sees the arena. An await that runs the task inline is one thread: the waiter's
   arenas stay counted while the task runs with none of its own. */
static inline int blink_rehome_keeps(blink_arena_t* home) {
    return home == __blink_open_arena
        && __atomic_load_n(&blink_arenas_open, __ATOMIC_RELAXED) == (home ? home->depth : 0);
}

/* Whether a box that holds no box of its own is in the used part of the newest chunk of the
   store's home. Such a box lives as long as the home, so the store keeps it. A box in an
   older chunk is not found, and the store copies it. Only the thread that owns the home may
   ask, because an arena has no lock and that thread moves `head` and `used`. A home that is
   not the calling thread's arrives here as NULL (blink_arena_here). */
static inline int blink_rehome_home_has(const blink_arena_t* home, const void* box) {
    const blink_arena_chunk* c = home ? home->head : NULL;
    return c && (uintptr_t)box - (uintptr_t)c->data < (uintptr_t)c->used;
}

/* The same question for a store that did not ask blink_rehome_keeps first. The address comes
   first: it reads only memory of this thread, and all threads write the count. */
static inline int blink_rehome_stays(blink_arena_t* home, const void* box) {
    return blink_rehome_home_has(home, box) || blink_rehome_keeps(home);
}

BLINK_RT_FN void blink_rehome_later(blink_rehome_work* work, blink_rehome_fixer fix, void* place);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_rehome_later(blink_rehome_work* work, blink_rehome_fixer fix, void* place) {
    if (work->len == work->cap) {
        int64_t cap = work->cap * 2;
        size_t bytes = (size_t)cap * sizeof(blink_rehome_item);
        int on_stack = work->items == work->first;
        blink_rehome_item* grown = (blink_rehome_item*)realloc(on_stack ? NULL : work->items, bytes);
        if (!grown) {
            fprintf(stderr, "blink: out of memory\n");
            exit(1);
        }
        if (on_stack) memcpy(grown, work->first, sizeof(work->first));
        work->items = grown;
        work->cap = cap;
    }
    work->items[work->len].fix = fix;
    work->items[work->len].place = place;
    work->len++;
}
#endif

/* The last box added is fixed first, so a chain keeps one box waiting, not all of them. */
BLINK_RT_FN void blink_rehome_run(blink_arena_t* home, blink_rehome_fixer fix, void* place);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_rehome_run(blink_arena_t* home, blink_rehome_fixer fix, void* place) {
    blink_rehome_work work;
    work.home = home;
    work.items = work.first;
    work.len = 0;
    work.cap = BLINK_REHOME_INLINE_ITEMS;
    fix(place, &work);
    while (work.len > 0) {
        blink_rehome_item next = work.items[--work.len];
        next.fix(next.place, &work);
    }
    if (work.items != work.first) free(work.items);
}
#endif

/* One promotion: the value crossing one boundary and everything it reaches.
   target is where copies go (NULL: the GC heap). dying is the innermost arena
   open at the boundary; it and its parents up to target all close there, so a
   pointer into any of them must be copied and a pointer anywhere else is kept.
   fwd maps each closure record and mutable cell already copied to its copy, so
   two closures sharing a cell share the copy, and a closure that reaches
   itself through a cell ends. It lives on the stack of the boundary, never in
   thread state. */
typedef struct blink_promote_ctx {
    blink_arena_t* target;
    blink_arena_t* dying;
    void** fwd;
    int64_t fwd_len;
    int64_t fwd_cap;
} blink_promote_ctx;

#define BLINK_PROMOTE_CTX(target) (&(blink_promote_ctx){ (target), __blink_open_arena, NULL, 0, 0 })

BLINK_RT_FN void* blink_promote_ctx_alloc(blink_promote_ctx* ctx, int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_promote_ctx_alloc(blink_promote_ctx* ctx, int64_t size) {
    return blink_promote_alloc(ctx->target, size);
}
#endif

BLINK_RT_FN void* blink_promote_ctx_alloc_atomic(blink_promote_ctx* ctx, int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_promote_ctx_alloc_atomic(blink_promote_ctx* ctx, int64_t size) {
    return blink_promote_alloc_atomic(ctx->target, size);
}
#endif

BLINK_RT_FN const char* blink_promote_str(blink_promote_ctx* ctx, const char* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_promote_str(blink_promote_ctx* ctx, const char* s) {
    if (!s) return NULL;
    int64_t len = blink_str_len(s);
    blink_str_gc_offset();
    char* base = (char*)blink_promote_ctx_alloc_atomic(ctx, BLINK_STR_HDR_SIZE + len + 1);
    memcpy(base, s - BLINK_STR_HDR_SIZE, (size_t)(BLINK_STR_HDR_SIZE + len + 1));
    return base + BLINK_STR_HDR_SIZE;
}
#endif

BLINK_RT_FN int blink_promote_is_dying(const blink_promote_ctx* ctx, const void* p);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_promote_is_dying(const blink_promote_ctx* ctx, const void* p) {
    const char* q = (const char*)p;
    for (blink_arena_t* a = ctx->dying; a != NULL && a != ctx->target; a = a->parent) {
        for (blink_arena_chunk* c = a->head; c != NULL; c = c->next) {
            if (q >= c->data && q < c->data + c->capacity) return 1;
        }
    }
    return 0;
}
#endif

/* fwd is an open-addressed table of (original, copy) pairs, kept at most half
   full. It is scratch for one promotion, so it lives on the GC heap and is
   dropped with the ctx. */
static inline size_t blink_promote_fwd_slot(const void* p, int64_t cap) {
    uintptr_t h = (uintptr_t)p;
    h ^= h >> 33;
    h *= (uintptr_t)0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    return (size_t)(h & (uintptr_t)(cap - 1));
}

BLINK_RT_FN void* blink_promote_fwd_find(const blink_promote_ctx* ctx, const void* p);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_promote_fwd_find(const blink_promote_ctx* ctx, const void* p) {
    if (ctx->fwd_cap == 0) return NULL;
    size_t i = blink_promote_fwd_slot(p, ctx->fwd_cap);
    while (ctx->fwd[2 * i] != NULL) {
        if (ctx->fwd[2 * i] == p) return ctx->fwd[2 * i + 1];
        i = (i + 1) & (size_t)(ctx->fwd_cap - 1);
    }
    return NULL;
}
#endif

BLINK_RT_FN void blink_promote_fwd_add(blink_promote_ctx* ctx, void* p, void* copy);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_promote_fwd_add(blink_promote_ctx* ctx, void* p, void* copy) {
    if (2 * (ctx->fwd_len + 1) > ctx->fwd_cap) {
        void** old = ctx->fwd;
        int64_t old_cap = ctx->fwd_cap;
        ctx->fwd_cap = old_cap == 0 ? 16 : old_cap * 2;
        ctx->fwd = (void**)GC_MALLOC(sizeof(void*) * 2 * (size_t)ctx->fwd_cap);
        if (!ctx->fwd) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
        for (int64_t j = 0; j < old_cap; j++) {
            if (old[2 * j] == NULL) continue;
            size_t k = blink_promote_fwd_slot(old[2 * j], ctx->fwd_cap);
            while (ctx->fwd[2 * k] != NULL) k = (k + 1) & (size_t)(ctx->fwd_cap - 1);
            ctx->fwd[2 * k] = old[2 * j];
            ctx->fwd[2 * k + 1] = old[2 * j + 1];
        }
    }
    size_t i = blink_promote_fwd_slot(p, ctx->fwd_cap);
    while (ctx->fwd[2 * i] != NULL) i = (i + 1) & (size_t)(ctx->fwd_cap - 1);
    ctx->fwd[2 * i] = p;
    ctx->fwd[2 * i + 1] = copy;
    ctx->fwd_len++;
}
#endif

/* The cell a `let mut` capture rides. A cell outside the closing arenas is
   shared with the frame that declared it and stays; one inside is copied once,
   registered before its contents are walked so a walk that comes back to it
   finds the copy. fill writes the promoted contents; NULL copies the bytes,
   for a type that holds no arena memory. */
typedef void (*blink_capture_fill_fn)(void* dst, const void* src, blink_promote_ctx* ctx);

BLINK_RT_FN void* blink_promote_cell(blink_promote_ctx* ctx, void* cell, int64_t size, blink_capture_fill_fn fill);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_promote_cell(blink_promote_ctx* ctx, void* cell, int64_t size, blink_capture_fill_fn fill) {
    if (cell == NULL || !blink_promote_is_dying(ctx, cell)) return cell;
    void* done = blink_promote_fwd_find(ctx, cell);
    if (done != NULL) return done;
    void* out = blink_promote_ctx_alloc(ctx, size);
    blink_promote_fwd_add(ctx, cell, out);
    if (fill != NULL) fill(out, cell, ctx);
    else memcpy(out, cell, (size_t)size);
    return out;
}
#endif

typedef struct {
    void** items;
    int64_t len;
    int64_t cap;
    /* The arena that holds the storage, or NULL for the GC heap. The storage
       grows there, whichever arena is active at the time (§5.2.1). */
    blink_arena_t* owner;
} blink_list;

BLINK_RT_FN blink_list* blink_list_new(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_list_new(void) {
    blink_list* l = (blink_list*)blink_alloc(sizeof(blink_list));
    l->owner = __blink_current_arena;
    l->cap = 8;
    l->len = 0;
    l->items = (void**)blink_alloc_in(l->owner, sizeof(void*) * l->cap);
    return l;
}
#endif

/* For a list whose slots hold integer words, never pointers. The collector
   does not scan its storage, and blink_list_push grows it through
   blink_realloc_in, which keeps the block unscanned. */
BLINK_RT_FN blink_list* blink_list_new_atomic(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_list_new_atomic(void) {
    blink_list* l = (blink_list*)blink_alloc(sizeof(blink_list));
    l->owner = __blink_current_arena;
    l->cap = 8;
    l->len = 0;
    l->items = (void**)blink_alloc_atomic_in(l->owner, sizeof(void*) * l->cap);
    return l;
}
#endif

/* List.with_capacity(n). n <= 0 is new(): the spec gives every with_capacity constructor
   that rule, and a cap of 0 would never grow, since push doubles it. An n whose byte count
   does not fit in an int64_t takes the out-of-memory exit rather than wrapping to a small block. */
BLINK_RT_FN void blink_list_capacity_oom(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_capacity_oom(void) {
    fprintf(stderr, "blink: out of memory\n");
    exit(1);
}
#endif

BLINK_RT_FN blink_list* blink_list_with_capacity(int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_list_with_capacity(int64_t n) {
    if (n <= 0) return blink_list_new();
    if (n > INT64_MAX / (int64_t)sizeof(void*)) blink_list_capacity_oom();
    blink_list* l = (blink_list*)blink_alloc(sizeof(blink_list));
    l->owner = __blink_current_arena;
    l->cap = n;
    l->len = 0;
    l->items = (void**)blink_alloc_in(l->owner, (int64_t)sizeof(void*) * n);
    return l;
}
#endif

BLINK_RT_FN blink_list* blink_list_with_capacity_atomic(int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_list_with_capacity_atomic(int64_t n) {
    if (n <= 0) return blink_list_new_atomic();
    if (n > INT64_MAX / (int64_t)sizeof(void*)) blink_list_capacity_oom();
    blink_list* l = (blink_list*)blink_alloc(sizeof(blink_list));
    l->owner = __blink_current_arena;
    l->cap = n;
    l->len = 0;
    l->items = (void**)blink_alloc_atomic_in(l->owner, (int64_t)sizeof(void*) * n);
    return l;
}
#endif

BLINK_RT_FN void blink_list_push(blink_list* l, void* item);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_push(blink_list* l, void* item) {
    if (l->len >= l->cap) {
        int64_t old_cap = l->cap;
        l->cap *= 2;
        l->items = (void**)blink_grow_in(&l->owner, l->items,
            sizeof(void*) * (size_t)old_cap,
            sizeof(void*) * (size_t)l->cap);
    }
    l->items[l->len++] = item;
}
#endif

/* The panic stays out of line so the inlined reads below carry only a compare and a call. */
BLINK_RT_FN void blink_list_index_oob(int64_t index, int64_t len);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_index_oob(int64_t index, int64_t len) {
    __blink_panic_dispatchf("blink: list index out of bounds: idx=%lld len=%lld", (long long)index, (long long)len);
}
#endif

/* A walk that read the length once can run past a list its own body shrank. */
BLINK_RT_FN void blink_list_index_oob_at(int64_t index, int64_t len, const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_index_oob_at(int64_t index, int64_t len, const char* file, int64_t line) {
    __blink_panic_dispatchf_at(file, line, "list index out of bounds: idx=%lld len=%lld", (long long)index, (long long)len);
}
#endif

/* Inline in every TU, archive or not: under the archive an extern call here cost every
   list index in a program a call it could not inline. */
static inline void* blink_list_get(const blink_list* l, int64_t index) {
    if (__builtin_expect(index < 0 || index >= l->len, 0)) {
        blink_list_index_oob(index, l->len);
    }
    return l->items[index];
}

static inline void* blink_list_get_at(const blink_list* l, int64_t index, const char* file, int64_t line) {
    if (__builtin_expect(index < 0 || index >= l->len, 0)) {
        blink_list_index_oob_at(index, l->len, file, line);
    }
    return l->items[index];
}

static inline int blink_list_in_bounds(const blink_list* l, int64_t index) {
    return (index >= 0 && index < l->len);
}

static inline int64_t blink_list_len(const blink_list* l) {
    return l->len;
}

static inline int64_t blink_list_capacity(const blink_list* l) {
    return l->cap;
}

BLINK_RT_FN void blink_list_set(blink_list* l, int64_t index, void* item);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_set(blink_list* l, int64_t index, void* item) {
    if (index < 0 || index >= l->len) {
        __blink_panic_dispatchf("blink: list set index out of bounds: %lld", (long long)index);
    }
    l->items[index] = item;
}
#endif

/* The `_at` forms take the Blink call site, so the fault names the line that caused it. */
BLINK_RT_FN void blink_list_set_at(blink_list* l, int64_t index, void* item, const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_set_at(blink_list* l, int64_t index, void* item, const char* file, int64_t line) {
    if (index < 0 || index >= l->len) {
        __blink_panic_dispatchf_at(file, line, "list set index out of bounds: %lld, length %lld",
                                   (long long)index, (long long)l->len);
    }
    l->items[index] = item;
}
#endif

BLINK_RT_FN void* blink_list_pop(blink_list* l);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_list_pop(blink_list* l) {
    if (l->len <= 0) {
        __blink_panic_dispatch("blink: list pop on empty list");
    }
    l->len--;
    return l->items[l->len];
}
#endif

/* index == len appends, so insert's valid range is one wider than a read's. */
BLINK_RT_FN void blink_list_insert(blink_list* l, int64_t index, void* item);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_insert(blink_list* l, int64_t index, void* item) {
    if (index < 0 || index > l->len) blink_list_index_oob(index, l->len);
    int64_t tail = l->len - index;
    blink_list_push(l, item);
    memmove(&l->items[index + 1], &l->items[index], sizeof(void*) * (size_t)tail);
    l->items[index] = item;
}
#endif

BLINK_RT_FN void blink_list_insert_at(blink_list* l, int64_t index, void* item, const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_insert_at(blink_list* l, int64_t index, void* item, const char* file, int64_t line) {
    if (index < 0 || index > l->len) {
        __blink_panic_dispatchf_at(file, line, "list insert index out of bounds: %lld, length %lld",
                                   (long long)index, (long long)l->len);
    }
    blink_list_insert(l, index, item);
}
#endif

BLINK_RT_FN void* blink_list_remove(blink_list* l, int64_t index);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_list_remove(blink_list* l, int64_t index) {
    if (index < 0 || index >= l->len) blink_list_index_oob(index, l->len);
    void* item = l->items[index];
    memmove(&l->items[index], &l->items[index + 1], sizeof(void*) * (size_t)(l->len - index - 1));
    l->len--;
    /* The vacated slot would otherwise keep the removed element reachable to the GC. */
    l->items[l->len] = NULL;
    return item;
}
#endif

BLINK_RT_FN void* blink_list_remove_at(blink_list* l, int64_t index, const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_list_remove_at(blink_list* l, int64_t index, const char* file, int64_t line) {
    if (index < 0 || index >= l->len) {
        __blink_panic_dispatchf_at(file, line, "list remove index out of bounds: %lld, length %lld",
                                   (long long)index, (long long)l->len);
    }
    return blink_list_remove(l, index);
}
#endif

BLINK_RT_FN void blink_list_free(blink_list* l);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_free(blink_list* l) {
    if (l) {
        GC_FREE(l->items);
        GC_FREE(l);
    }
}
#endif

BLINK_RT_FN void blink_list_clear(blink_list* l);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_clear(blink_list* l) {
    l->len = 0;
}
#endif

BLINK_RT_FN blink_list* blink_list_concat(blink_list* a, blink_list* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_list_concat(blink_list* a, blink_list* b) {
    blink_list* result = blink_list_new();
    for (int64_t i = 0; i < a->len; i++) blink_list_push(result, a->items[i]);
    for (int64_t i = 0; i < b->len; i++) blink_list_push(result, b->items[i]);
    return result;
}
#endif

BLINK_RT_FN void blink_list_extend(blink_list* dst, blink_list* src);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_list_extend(blink_list* dst, blink_list* src) {
    for (int64_t i = 0; i < src->len; i++) blink_list_push(dst, src->items[i]);
}
#endif

BLINK_RT_FN blink_list* blink_list_slice(blink_list* l, int64_t start, int64_t end);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_list_slice(blink_list* l, int64_t start, int64_t end) {
    blink_list* result = blink_list_new();
    if (start < 0) start = 0;
    if (end > l->len) end = l->len;
    for (int64_t i = start; i < end; i++) blink_list_push(result, l->items[i]);
    return result;
}
#endif

/* ── Template (decomposed interpolation for injection safety) ───────── */

#define BLINK_TPL_INT    0
#define BLINK_TPL_FLOAT  1
#define BLINK_TPL_BOOL   2
#define BLINK_TPL_STR    3
#define BLINK_TPL_BYTES  4
#define BLINK_TPL_NULL   5

typedef struct {
    blink_list* parts;     /* List of const char* — literal segments */
    blink_list* values;    /* List of void* — interpolated values */
    blink_list* types;     /* List of (void*)(intptr_t)BLINK_TPL_* — type tags */
    int64_t count;         /* Number of interpolated values */
} blink_template;

BLINK_RT_FN blink_template* blink_template_new(int64_t num_values);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_template* blink_template_new(int64_t num_values) {
    blink_template* t = (blink_template*)blink_alloc(sizeof(blink_template));
    t->parts = blink_list_new();
    t->values = (num_values > 0) ? blink_list_new() : NULL;
    t->types = (num_values > 0) ? blink_list_new() : NULL;
    t->count = num_values;
    return t;
}
#endif

/* Builders: each appends to the template and answers it, so a literal's parts and values
 * build as one expression. A value keeps its own word; a double is copied bit for bit. */
BLINK_RT_FN void blink_template_push_value(blink_template* t, void* word, int64_t tag);
BLINK_RT_FN blink_template* blink_template_push_part(blink_template* t, const char* s);
BLINK_RT_FN blink_template* blink_template_push_int(blink_template* t, int64_t v);
BLINK_RT_FN blink_template* blink_template_push_float(blink_template* t, double v);
BLINK_RT_FN blink_template* blink_template_push_bool(blink_template* t, int v);
BLINK_RT_FN blink_template* blink_template_push_str(blink_template* t, const char* v);
BLINK_RT_FN blink_list* blink_template_parts(const blink_template* t);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_template_push_value(blink_template* t, void* word, int64_t tag) {
    blink_list_push(t->values, word);
    blink_list_push(t->types, (void*)(intptr_t)tag);
}
BLINK_RT_FN blink_template* blink_template_push_part(blink_template* t, const char* s) {
    blink_list_push(t->parts, (void*)s);
    return t;
}
BLINK_RT_FN blink_template* blink_template_push_int(blink_template* t, int64_t v) {
    blink_template_push_value(t, (void*)(intptr_t)v, BLINK_TPL_INT);
    return t;
}
BLINK_RT_FN blink_template* blink_template_push_float(blink_template* t, double v) {
    void* word = NULL;
    memcpy(&word, &v, sizeof(double));
    blink_template_push_value(t, word, BLINK_TPL_FLOAT);
    return t;
}
BLINK_RT_FN blink_template* blink_template_push_bool(blink_template* t, int v) {
    blink_template_push_value(t, (void*)(intptr_t)(v != 0), BLINK_TPL_BOOL);
    return t;
}
BLINK_RT_FN blink_template* blink_template_push_str(blink_template* t, const char* v) {
    blink_template_push_value(t, (void*)v, BLINK_TPL_STR);
    return t;
}
BLINK_RT_FN blink_list* blink_template_parts(const blink_template* t) {
    /* A List is a shared cell: a copy keeps a caller from changing the literal parts. */
    return blink_list_slice(t->parts, 0, t->parts->len);
}
#endif

/* ── Hash map (string-keyed) ────────────────────────────────────────── */

BLINK_RT_FN int blink_str_eq(const char* a, const char* b);

BLINK_RT_FN uint64_t blink_kops_mix_u64(uint64_t x);
BLINK_RT_FN uint64_t blink_map_hash(const char* key);
#ifndef BLINK_RUNTIME_DECLS_ONLY
static inline uint64_t blink_map_hash_step(uint64_t h, uint64_t w) {
    h ^= w;
    h *= 0x9e3779b97f4a7c15ULL;
    return h ^ (h >> 32);
}
static inline uint64_t blink_map_hash_ld64(const char* p) {
    uint64_t w;
    memcpy(&w, p, 8);
    return w;
}
static inline uint64_t blink_map_hash_ld32(const char* p) {
    uint32_t w;
    memcpy(&w, p, 4);
    return w;
}
/* Forced inline: blink_kops_hash_str runs on every Str-keyed map probe, and cc
   declined to inline a body this size, which left a second call in each probe. */
static inline __attribute__((always_inline)) uint64_t blink_map_hash_of(const char* key) {
    /* Bounded by the recorded length, the same bytes blink_str_eq compares, so
       equal Strs hash equal. A byte at a time cost a multiply per byte, and map
       probes of the compiler's own keys (median 9 bytes) spent more time here
       than in any other runtime function; so this takes a word at a time. Each
       load stays inside the n bytes: the last word of a long key overlaps the
       word before it, and a short key is read as two overlapping halves or
       three bytes. Given n, those loads still see every byte, and n goes into
       the start value, so keys of different lengths that load the same words
       still hash apart. The splitmix finish spreads the result into the low
       bits that pick a bucket. */
    int64_t n = blink_str_len(key);
    uint64_t h = (uint64_t)n * 0x9e3779b97f4a7c15ULL;
    if (n > 8) {
        int64_t i = 0;
        for (; i + 8 < n; i += 8) h = blink_map_hash_step(h, blink_map_hash_ld64(key + i));
        h = blink_map_hash_step(h, blink_map_hash_ld64(key + n - 8));
    } else if (n >= 4) {
        h = blink_map_hash_step(h, (blink_map_hash_ld32(key) << 32) | blink_map_hash_ld32(key + n - 4));
    } else if (n > 0) {
        const unsigned char* p = (const unsigned char*)key;
        h = blink_map_hash_step(h, ((uint64_t)p[0] << 16) | ((uint64_t)p[n >> 1] << 8) | p[n - 1]);
    }
    return blink_kops_mix_u64(h);
}
BLINK_RT_FN uint64_t blink_map_hash(const char* key) {
    return blink_map_hash_of(key);
}
#endif

/* ── Generic hash map (kops vtable) ──────────────────────────────────── */
/* See decisions/map-runtime-architecture.md. One runtime, per-K kops table. */

typedef struct {
    uint64_t (*hash)(const void* k);
    int      (*eq)  (const void* a, const void* b);
    size_t   key_size;     /* size of K in bytes (used when inline_key=1) */
    uint8_t  inline_key;   /* 1 = bytes stored inline in slot; 0 = pointer slot */
} blink_kops;

/* cap is always a power of two; the probe loop wraps with `& (cap-1)`. */
typedef struct {
    void* keys;            /* cap * (inline_key ? key_size : sizeof(void*)) bytes */
    void** values;
    uint8_t* states;       /* 0=empty, 1=occupied, 2=tombstone */
    int64_t len;
    int64_t used;          /* occupied + tombstone slots: a probe stops only at an empty one */
    int64_t cap;
    const blink_kops* kops;
    /* The arena that holds the storage, or NULL for the GC heap. The storage
       grows there, whichever arena is active at the time (§5.2.1). */
    blink_arena_t* owner;
} blink_map;

/* `static inline` so the compiler can fold the kops->inline_key branch
   and stride computation into the probe-loop callsites. */
static inline size_t blink_kops_stride(const blink_kops* k) {
    return k->inline_key ? k->key_size : sizeof(void*);
}

static inline const void* blink_map_key_slot(const blink_map* m, int64_t i, size_t stride) {
    void* slot = (void*)((char*)m->keys + (size_t)i * stride);
    return m->kops->inline_key ? (const void*)slot : *(const void**)slot;
}

BLINK_RT_FN blink_map* blink_map_new(const blink_kops* kops);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_map* blink_map_new(const blink_kops* kops) {
    blink_map* m = (blink_map*)blink_alloc(sizeof(blink_map));
    m->owner = __blink_current_arena;
    m->cap = 16;
    m->len = 0;
    m->used = 0;
    m->kops = kops;
    size_t stride = blink_kops_stride(kops);
    m->keys = blink_alloc_in(m->owner, (int64_t)(stride * (size_t)m->cap));
    m->values = (void**)blink_alloc_in(m->owner, sizeof(void*) * (size_t)m->cap);
    m->states = (uint8_t*)blink_alloc_atomic_in(m->owner, sizeof(uint8_t) * (size_t)m->cap);
    memset(m->states, 0, (size_t)m->cap);
    return m;
}
#endif

/* Rehashes every live entry into fresh slots, which drops the tombstones. When live entries
   are few, the rebuild keeps cap, so a map under insert/remove churn does not grow without
   bound; after a same-cap rebuild at least 30% of cap goes to new keys before the next one. */
BLINK_RT_FN void blink_map_rebuild(blink_map* m);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_map_rebuild(blink_map* m) {
    /* cap is always a power of two: initial cap is 16, this is the only
       mutator, and it doubles or keeps it. The probe paths replace `% cap` with
       `& (cap - 1)` — break the pow2 invariant and lookups silently corrupt. */
    const blink_kops* k = m->kops;
    int64_t old_cap = m->cap;
    void* old_keys = m->keys;
    void** old_values = m->values;
    uint8_t* old_states = m->states;
    size_t stride = blink_kops_stride(k);
    blink_arena_t* old_owner = m->owner;
    m->owner = blink_arena_here(old_owner);
    m->cap = (m->len * 10 >= old_cap * 4) ? old_cap * 2 : old_cap;
    int64_t mask = m->cap - 1;
    m->keys = blink_alloc_in(m->owner, (int64_t)(stride * (size_t)m->cap));
    m->values = (void**)blink_alloc_in(m->owner, sizeof(void*) * (size_t)m->cap);
    m->states = (uint8_t*)blink_alloc_atomic_in(m->owner, sizeof(uint8_t) * (size_t)m->cap);
    memset(m->states, 0, (size_t)m->cap);
    m->len = 0;
    for (int64_t i = 0; i < old_cap; i++) {
        if (old_states[i] != 1) continue;
        void* old_slot = (void*)((char*)old_keys + (size_t)i * stride);
        const void* kptr = k->inline_key ? (const void*)old_slot : *(const void**)old_slot;
        uint64_t h = k->hash(kptr);
        int64_t idx = (int64_t)(h & (uint64_t)mask);
        while (m->states[idx] != 0) idx = (idx + 1) & mask;
        void* new_slot = (void*)((char*)m->keys + (size_t)idx * stride);
        memcpy(new_slot, old_slot, stride);
        m->values[idx] = old_values[i];
        m->states[idx] = 1;
        m->len++;
    }
    m->used = m->len;
    /* A GC_FREE of arena memory would free a chunk the arena still owns. */
    if (old_owner == NULL) {
        GC_FREE(old_keys);
        GC_FREE(old_values);
        GC_FREE(old_states);
    }
}
#endif

BLINK_RT_FN void blink_map_set(blink_map* m, const void* key, void* value);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_map_set(blink_map* m, const void* key, void* value) {
    if (m->used * 10 >= m->cap * 7) blink_map_rebuild(m);
    const blink_kops* k = m->kops;
    size_t stride = blink_kops_stride(k);
    int64_t mask = m->cap - 1;
    uint64_t h = k->hash(key);
    int64_t idx = (int64_t)(h & (uint64_t)mask);
    int64_t first_tombstone = -1;
    while (1) {
        if (m->states[idx] == 0) {
            int64_t ins = (first_tombstone >= 0) ? first_tombstone : idx;
            void* slot = (void*)((char*)m->keys + (size_t)ins * stride);
            if (k->inline_key) {
                memcpy(slot, key, k->key_size);
            } else {
                *(const void**)slot = key;
            }
            m->values[ins] = value;
            if (first_tombstone < 0) m->used++;
            m->states[ins] = 1;
            m->len++;
            return;
        }
        if (m->states[idx] == 2) {
            if (first_tombstone < 0) first_tombstone = idx;
        } else {
            const void* existing = blink_map_key_slot(m, idx, stride);
            if (k->eq(existing, key)) {
                m->values[idx] = value;
                return;
            }
        }
        idx = (idx + 1) & mask;
    }
}
#endif

BLINK_RT_FN void* blink_map_get(const blink_map* m, const void* key);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_map_get(const blink_map* m, const void* key) {
    const blink_kops* k = m->kops;
    size_t stride = blink_kops_stride(k);
    int64_t mask = m->cap - 1;
    uint64_t h = k->hash(key);
    int64_t idx = (int64_t)(h & (uint64_t)mask);
    while (m->states[idx] != 0) {
        if (m->states[idx] == 1) {
            const void* existing = blink_map_key_slot(m, idx, stride);
            if (k->eq(existing, key)) return m->values[idx];
        }
        idx = (idx + 1) & mask;
    }
    return NULL;
}
#endif

/* The slot that holds key, or -1. A read that must tell absence from a stored 0 tests this
   and then reads blink_map_slot_value, so it hashes and compares the key once. */
BLINK_RT_FN int64_t blink_map_find(const blink_map* m, const void* key);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_map_find(const blink_map* m, const void* key) {
    const blink_kops* k = m->kops;
    size_t stride = blink_kops_stride(k);
    int64_t mask = m->cap - 1;
    uint64_t h = k->hash(key);
    int64_t idx = (int64_t)(h & (uint64_t)mask);
    while (m->states[idx] != 0) {
        if (m->states[idx] == 1) {
            const void* existing = blink_map_key_slot(m, idx, stride);
            if (k->eq(existing, key)) return idx;
        }
        idx = (idx + 1) & mask;
    }
    return -1;
}
#endif

BLINK_RT_FN int64_t blink_map_has(const blink_map* m, const void* key);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_map_has(const blink_map* m, const void* key) {
    const blink_kops* k = m->kops;
    size_t stride = blink_kops_stride(k);
    int64_t mask = m->cap - 1;
    uint64_t h = k->hash(key);
    int64_t idx = (int64_t)(h & (uint64_t)mask);
    while (m->states[idx] != 0) {
        if (m->states[idx] == 1) {
            const void* existing = blink_map_key_slot(m, idx, stride);
            if (k->eq(existing, key)) return 1;
        }
        idx = (idx + 1) & mask;
    }
    return 0;
}
#endif

BLINK_RT_FN int64_t blink_map_remove(blink_map* m, const void* key, void** out_value);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_map_remove(blink_map* m, const void* key, void** out_value) {
    const blink_kops* k = m->kops;
    size_t stride = blink_kops_stride(k);
    int64_t mask = m->cap - 1;
    uint64_t h = k->hash(key);
    int64_t idx = (int64_t)(h & (uint64_t)mask);
    while (m->states[idx] != 0) {
        if (m->states[idx] == 1) {
            const void* existing = blink_map_key_slot(m, idx, stride);
            if (k->eq(existing, key)) {
                if (out_value) *out_value = m->values[idx];
                m->states[idx] = 2;
                m->len--;
                return 1;
            }
        }
        idx = (idx + 1) & mask;
    }
    return 0;
}
#endif

BLINK_RT_FN int64_t blink_map_len(const blink_map* m);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_map_len(const blink_map* m) { return m->len; }
#endif

BLINK_RT_FN void blink_map_clear(blink_map* m);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_map_clear(blink_map* m) {
    m->len = 0;
    m->used = 0;
    memset(m->states, 0, sizeof(uint8_t) * (size_t)m->cap);
}
#endif

/* For inline keys, allocates one bulk buffer sized `len * key_size` and pushes
   pointers into it (avoids N small allocations on large maps). For pointer keys,
   pushes the stored pointer directly. Caller must know K to interpret. */
BLINK_RT_FN blink_list* blink_map_keys(const blink_map* m);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_map_keys(const blink_map* m) {
    blink_list* result = blink_list_new();
    const blink_kops* k = m->kops;
    size_t stride = blink_kops_stride(k);
    /* Inline keys that fit in a pointer slot (Int, Bool, Char, etc.) are
       packed into the List's void* element directly — matches how List[Int]
       already stores small ints, so `ks.get(i)` recovers via (intptr_t)elem.
       Larger inline keys spill to a bulk buffer with stored pointers. */
    if (k->inline_key && k->key_size <= sizeof(void*)) {
        for (int64_t i = 0; i < m->cap; i++) {
            if (m->states[i] != 1) continue;
            void* slot = (void*)((char*)m->keys + (size_t)i * stride);
            uintptr_t packed = 0;
            memcpy(&packed, slot, k->key_size);
            blink_list_push(result, (void*)packed);
        }
    } else if (k->inline_key && m->len > 0) {
        char* buf = (char*)blink_alloc((int64_t)((size_t)m->len * k->key_size));
        size_t out = 0;
        for (int64_t i = 0; i < m->cap; i++) {
            if (m->states[i] != 1) continue;
            void* slot = (void*)((char*)m->keys + (size_t)i * stride);
            char* dst = buf + out * k->key_size;
            memcpy(dst, slot, k->key_size);
            blink_list_push(result, (void*)dst);
            out++;
        }
    } else {
        for (int64_t i = 0; i < m->cap; i++) {
            if (m->states[i] != 1) continue;
            void* slot = (void*)((char*)m->keys + (size_t)i * stride);
            blink_list_push(result, *(void**)slot);
        }
    }
    return result;
}
#endif

BLINK_RT_FN blink_list* blink_map_values(const blink_map* m);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_map_values(const blink_map* m) {
    blink_list* result = blink_list_new();
    for (int64_t i = 0; i < m->cap; i++) {
        if (m->states[i] == 1) blink_list_push(result, m->values[i]);
    }
    return result;
}
#endif

/* ── Built-in kops tables ────────────────────────────────────────────── */

/* Seeded FNV-1a 64-bit offset basis. Used by @derive(Hash) emitters and by
   any user code that wants the same seed-mixing contract as built-in keys. */
#define BLINK_HASH_INIT (blink_map_seed ^ 0xcbf29ce484222325ULL)

BLINK_RT_FN void blink_map_set_seed(uint64_t s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_map_set_seed(uint64_t s) { blink_map_seed = s; }
#endif

/* Default-seed initialization. `deterministic` non-zero pins seed=0; otherwise
   the seed is drawn from BLINK_MAP_SEED if set, else time^pid. Called once
   from generated main() before any user code runs. */
BLINK_RT_FN void blink_map_init_seed(int deterministic);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_map_init_seed(int deterministic) {
    if (deterministic) { blink_map_seed = 0; return; }
    const char* env_s = getenv("BLINK_MAP_SEED");
    if (env_s && *env_s) {
        blink_map_seed = (uint64_t)strtoull(env_s, NULL, 10);
        return;
    }
    blink_map_seed = (uint64_t)time(NULL) ^ ((uint64_t)getpid() << 16);
}
#endif

BLINK_RT_FN uint64_t blink_kops_hash_str(const void* k);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN uint64_t blink_kops_hash_str(const void* k) {
    return blink_map_hash_of((const char*)k) ^ blink_map_seed;
}
#endif

BLINK_RT_FN int blink_kops_eq_str(const void* a, const void* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_kops_eq_str(const void* a, const void* b) {
    return blink_str_eq((const char*)a, (const char*)b);
}
#endif

/* splitmix64 finalizer — shared body for all integer widths. */
BLINK_RT_FN uint64_t blink_kops_mix_u64(uint64_t x);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN uint64_t blink_kops_mix_u64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}
#endif

#ifndef BLINK_RUNTIME_DECLS_ONLY
static uint64_t blink_kops_hash_i64(const void* k) { return blink_kops_mix_u64(blink_map_seed ^ (uint64_t)*(const int64_t*)k); }
static int      blink_kops_eq_i64  (const void* a, const void* b) { return *(const int64_t*)a == *(const int64_t*)b; }
static uint64_t blink_kops_hash_u64(const void* k) { return blink_kops_mix_u64(blink_map_seed ^ *(const uint64_t*)k); }
static int      blink_kops_eq_u64  (const void* a, const void* b) { return *(const uint64_t*)a == *(const uint64_t*)b; }
static uint64_t blink_kops_hash_i32(const void* k) { return blink_kops_mix_u64(blink_map_seed ^ (uint64_t)(int64_t)*(const int32_t*)k); }
static int      blink_kops_eq_i32  (const void* a, const void* b) { return *(const int32_t*)a == *(const int32_t*)b; }
static uint64_t blink_kops_hash_u32(const void* k) { return blink_kops_mix_u64(blink_map_seed ^ (uint64_t)*(const uint32_t*)k); }
static int      blink_kops_eq_u32  (const void* a, const void* b) { return *(const uint32_t*)a == *(const uint32_t*)b; }
static uint64_t blink_kops_hash_i16(const void* k) { return blink_kops_mix_u64(blink_map_seed ^ (uint64_t)(int64_t)*(const int16_t*)k); }
static int      blink_kops_eq_i16  (const void* a, const void* b) { return *(const int16_t*)a == *(const int16_t*)b; }
static uint64_t blink_kops_hash_u16(const void* k) { return blink_kops_mix_u64(blink_map_seed ^ (uint64_t)*(const uint16_t*)k); }
static int      blink_kops_eq_u16  (const void* a, const void* b) { return *(const uint16_t*)a == *(const uint16_t*)b; }
static uint64_t blink_kops_hash_i8 (const void* k) { return blink_kops_mix_u64(blink_map_seed ^ (uint64_t)(int64_t)*(const int8_t*)k); }
static int      blink_kops_eq_i8   (const void* a, const void* b) { return *(const int8_t*)a == *(const int8_t*)b; }
static uint64_t blink_kops_hash_u8 (const void* k) { return blink_kops_mix_u64(blink_map_seed ^ (uint64_t)*(const uint8_t*)k); }
static int      blink_kops_eq_u8   (const void* a, const void* b) { return *(const uint8_t*)a == *(const uint8_t*)b; }
static uint64_t blink_kops_hash_bool(const void* k) { return blink_kops_mix_u64(blink_map_seed ^ (*(const uint8_t*)k ? 1u : 0u)); }
static int      blink_kops_eq_bool (const void* a, const void* b) { return (*(const uint8_t*)a != 0) == (*(const uint8_t*)b != 0); }
/* Char is U32 in Blink (codepoint). */
static uint64_t blink_kops_hash_char(const void* k) { return blink_kops_mix_u64(blink_map_seed ^ (uint64_t)*(const uint32_t*)k); }
static int      blink_kops_eq_char (const void* a, const void* b) { return *(const uint32_t*)a == *(const uint32_t*)b; }
/* The unit type has one value, so its placeholder word is never read: every unit key
   hashes alike and equals every other. */
static uint64_t blink_kops_hash_unit(const void* k) { (void)k; return blink_kops_mix_u64(blink_map_seed); }
static int      blink_kops_eq_unit (const void* a, const void* b) { (void)a; (void)b; return 1; }
#endif

/* Built-in kops tables — storage follows the same archive/extern pattern as
   __blink_current_arena. Single-TU build (no archive): per-TU `static`. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    #define BLINK_KOPS_STORAGE
  #else
    #define BLINK_KOPS_STORAGE extern
  #endif
#else
  #define BLINK_KOPS_STORAGE BLINK_UNUSED static
#endif

#if defined(BLINK_USE_EXTERN_RUNTIME_STORAGE) && !defined(BLINK_RUNTIME_STORAGE_DEFINE)
BLINK_KOPS_STORAGE const blink_kops blink_kops_str;
BLINK_KOPS_STORAGE const blink_kops blink_kops_i64;
BLINK_KOPS_STORAGE const blink_kops blink_kops_u64;
BLINK_KOPS_STORAGE const blink_kops blink_kops_i32;
BLINK_KOPS_STORAGE const blink_kops blink_kops_u32;
BLINK_KOPS_STORAGE const blink_kops blink_kops_i16;
BLINK_KOPS_STORAGE const blink_kops blink_kops_u16;
BLINK_KOPS_STORAGE const blink_kops blink_kops_i8;
BLINK_KOPS_STORAGE const blink_kops blink_kops_u8;
BLINK_KOPS_STORAGE const blink_kops blink_kops_bool;
BLINK_KOPS_STORAGE const blink_kops blink_kops_char;
BLINK_KOPS_STORAGE const blink_kops blink_kops_unit;
#else
BLINK_KOPS_STORAGE const blink_kops blink_kops_str  = { blink_kops_hash_str, blink_kops_eq_str, sizeof(void*), 0 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_i64  = { blink_kops_hash_i64, blink_kops_eq_i64, sizeof(int64_t), 1 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_u64  = { blink_kops_hash_u64, blink_kops_eq_u64, sizeof(uint64_t), 1 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_i32  = { blink_kops_hash_i32, blink_kops_eq_i32, sizeof(int32_t), 1 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_u32  = { blink_kops_hash_u32, blink_kops_eq_u32, sizeof(uint32_t), 1 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_i16  = { blink_kops_hash_i16, blink_kops_eq_i16, sizeof(int16_t), 1 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_u16  = { blink_kops_hash_u16, blink_kops_eq_u16, sizeof(uint16_t), 1 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_i8   = { blink_kops_hash_i8,  blink_kops_eq_i8,  sizeof(int8_t),  1 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_u8   = { blink_kops_hash_u8,  blink_kops_eq_u8,  sizeof(uint8_t), 1 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_bool = { blink_kops_hash_bool,blink_kops_eq_bool,sizeof(uint8_t), 1 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_char = { blink_kops_hash_char,blink_kops_eq_char,sizeof(uint32_t), 1 };
BLINK_KOPS_STORAGE const blink_kops blink_kops_unit = { blink_kops_hash_unit,blink_kops_eq_unit,sizeof(int64_t), 1 };
#endif

/* ── Hash set (kops vtable) ──────────────────────────────────────────── */
/* Set is Map minus the values array (decisions/set-type-implementation.md).
   Same per-element kops table as blink_map: Str routes through &blink_kops_str
   (inline_key=0, pointer slots); Int/Char/sized-ints/bool store bytes inline. */

typedef struct {
    void* items;           /* cap * (inline_key ? key_size : sizeof(void*)) bytes */
    uint8_t* states;       /* 0=empty, 1=occupied, 2=tombstone */
    int64_t len;
    int64_t used;          /* occupied + tombstone slots: a probe stops only at an empty one */
    int64_t cap;
    const blink_kops* kops;
    /* The arena that holds the storage, or NULL for the GC heap. The storage
       grows there, whichever arena is active at the time (§5.2.1). */
    blink_arena_t* owner;
} blink_set;

static inline const void* blink_set_item_slot(const blink_set* s, int64_t i, size_t stride) {
    void* slot = (void*)((char*)s->items + (size_t)i * stride);
    return s->kops->inline_key ? (const void*)slot : *(const void**)slot;
}

BLINK_RT_FN blink_set* blink_set_new(const blink_kops* kops);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_set* blink_set_new(const blink_kops* kops) {
    blink_set* s = (blink_set*)blink_alloc(sizeof(blink_set));
    s->owner = __blink_current_arena;
    s->cap = 16;
    s->len = 0;
    s->used = 0;
    s->kops = kops;
    size_t stride = blink_kops_stride(kops);
    s->items = blink_alloc_in(s->owner, (int64_t)(stride * (size_t)s->cap));
    s->states = (uint8_t*)blink_alloc_atomic_in(s->owner, sizeof(uint8_t) * (size_t)s->cap);
    memset(s->states, 0, (size_t)s->cap);
    return s;
}
#endif

BLINK_RT_FN void blink_set_rebuild(blink_set* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_set_rebuild(blink_set* s) {
    /* cap is a power of two (initial 16, only doubled or kept here); probe wraps with
       `& (cap - 1)`. Mirrors blink_map_rebuild. */
    const blink_kops* k = s->kops;
    int64_t old_cap = s->cap;
    void* old_items = s->items;
    uint8_t* old_states = s->states;
    size_t stride = blink_kops_stride(k);
    blink_arena_t* old_owner = s->owner;
    s->owner = blink_arena_here(old_owner);
    s->cap = (s->len * 10 >= old_cap * 4) ? old_cap * 2 : old_cap;
    int64_t mask = s->cap - 1;
    s->items = blink_alloc_in(s->owner, (int64_t)(stride * (size_t)s->cap));
    s->states = (uint8_t*)blink_alloc_atomic_in(s->owner, sizeof(uint8_t) * (size_t)s->cap);
    memset(s->states, 0, (size_t)s->cap);
    s->len = 0;
    for (int64_t i = 0; i < old_cap; i++) {
        if (old_states[i] != 1) continue;
        void* old_slot = (void*)((char*)old_items + (size_t)i * stride);
        const void* kptr = k->inline_key ? (const void*)old_slot : *(const void**)old_slot;
        uint64_t h = k->hash(kptr);
        int64_t idx = (int64_t)(h & (uint64_t)mask);
        while (s->states[idx] != 0) idx = (idx + 1) & mask;
        void* new_slot = (void*)((char*)s->items + (size_t)idx * stride);
        memcpy(new_slot, old_slot, stride);
        s->states[idx] = 1;
        s->len++;
    }
    s->used = s->len;
    /* A GC_FREE of arena memory would free a chunk the arena still owns. */
    if (old_owner == NULL) {
        GC_FREE(old_items);
        GC_FREE(old_states);
    }
}
#endif

BLINK_RT_FN int64_t blink_set_insert(blink_set* s, const void* item);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_set_insert(blink_set* s, const void* item) {
    if (s->used * 10 >= s->cap * 7) blink_set_rebuild(s);
    const blink_kops* k = s->kops;
    size_t stride = blink_kops_stride(k);
    int64_t mask = s->cap - 1;
    uint64_t h = k->hash(item);
    int64_t idx = (int64_t)(h & (uint64_t)mask);
    int64_t first_tombstone = -1;
    while (1) {
        if (s->states[idx] == 0) {
            int64_t ins = (first_tombstone >= 0) ? first_tombstone : idx;
            void* slot = (void*)((char*)s->items + (size_t)ins * stride);
            if (k->inline_key) {
                memcpy(slot, item, k->key_size);
            } else {
                *(const void**)slot = item;
            }
            if (first_tombstone < 0) s->used++;
            s->states[ins] = 1;
            s->len++;
            return 1;
        }
        if (s->states[idx] == 2) {
            if (first_tombstone < 0) first_tombstone = idx;
        } else {
            const void* existing = blink_set_item_slot(s, idx, stride);
            if (k->eq(existing, item)) return 0;
        }
        idx = (idx + 1) & mask;
    }
}
#endif

BLINK_RT_FN int64_t blink_set_contains(const blink_set* s, const void* item);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_set_contains(const blink_set* s, const void* item) {
    const blink_kops* k = s->kops;
    size_t stride = blink_kops_stride(k);
    int64_t mask = s->cap - 1;
    uint64_t h = k->hash(item);
    int64_t idx = (int64_t)(h & (uint64_t)mask);
    while (s->states[idx] != 0) {
        if (s->states[idx] == 1) {
            const void* existing = blink_set_item_slot(s, idx, stride);
            if (k->eq(existing, item)) return 1;
        }
        idx = (idx + 1) & mask;
    }
    return 0;
}
#endif

BLINK_RT_FN int64_t blink_set_remove(blink_set* s, const void* item);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_set_remove(blink_set* s, const void* item) {
    const blink_kops* k = s->kops;
    size_t stride = blink_kops_stride(k);
    int64_t mask = s->cap - 1;
    uint64_t h = k->hash(item);
    int64_t idx = (int64_t)(h & (uint64_t)mask);
    while (s->states[idx] != 0) {
        if (s->states[idx] == 1) {
            const void* existing = blink_set_item_slot(s, idx, stride);
            if (k->eq(existing, item)) {
                s->states[idx] = 2;
                s->len--;
                return 1;
            }
        }
        idx = (idx + 1) & mask;
    }
    return 0;
}
#endif

BLINK_RT_FN int64_t blink_set_len(const blink_set* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_set_len(const blink_set* s) {
    return s->len;
}
#endif

/* Re-inserts every element of `a` then `b` into a fresh set carrying a's kops.
   Both operands must share the same element type (kops); the typechecker
   enforces `union(self, other: Set[T])`. */
BLINK_RT_FN blink_set* blink_set_union(const blink_set* a, const blink_set* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_set* blink_set_union(const blink_set* a, const blink_set* b) {
    blink_set* result = blink_set_new(a->kops);
    /* The hash of an element can be code of the program, whose own values are not this set's. */
    __blink_current_arena = NULL;
    size_t stride = blink_kops_stride(a->kops);
    for (int64_t i = 0; i < a->cap; i++) {
        if (a->states[i] == 1) blink_set_insert(result, blink_set_item_slot(a, i, stride));
    }
    size_t bstride = blink_kops_stride(b->kops);
    for (int64_t i = 0; i < b->cap; i++) {
        if (b->states[i] == 1) blink_set_insert(result, blink_set_item_slot(b, i, bstride));
    }
    return result;
}
#endif

/* Element iteration — same inline-key packing contract as blink_map_keys:
   inline keys that fit a pointer slot are packed directly into the List void*;
   larger inline keys spill to a bulk buffer; pointer keys are pushed as-is. */
BLINK_RT_FN blink_list* blink_set_to_list(const blink_set* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_set_to_list(const blink_set* s) {
    blink_list* result = blink_list_new();
    const blink_kops* k = s->kops;
    size_t stride = blink_kops_stride(k);
    if (k->inline_key && k->key_size <= sizeof(void*)) {
        for (int64_t i = 0; i < s->cap; i++) {
            if (s->states[i] != 1) continue;
            void* slot = (void*)((char*)s->items + (size_t)i * stride);
            uintptr_t packed = 0;
            memcpy(&packed, slot, k->key_size);
            blink_list_push(result, (void*)packed);
        }
    } else if (k->inline_key && s->len > 0) {
        char* buf = (char*)blink_alloc((int64_t)((size_t)s->len * k->key_size));
        size_t out = 0;
        for (int64_t i = 0; i < s->cap; i++) {
            if (s->states[i] != 1) continue;
            void* slot = (void*)((char*)s->items + (size_t)i * stride);
            char* dst = buf + out * k->key_size;
            memcpy(dst, slot, k->key_size);
            blink_list_push(result, (void*)dst);
            out++;
        }
    } else {
        for (int64_t i = 0; i < s->cap; i++) {
            if (s->states[i] != 1) continue;
            void* slot = (void*)((char*)s->items + (size_t)i * stride);
            blink_list_push(result, *(void**)slot);
        }
    }
    return result;
}
#endif

BLINK_RT_FN void blink_set_free(blink_set* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_set_free(blink_set* s) {
    if (s) {
        GC_FREE(s->items);
        GC_FREE(s->states);
        GC_FREE(s);
    }
}
#endif

/* Layout-compatible with the codegen-emitted blink_Result_str_str so
   runtime helpers can return it by value. */
typedef struct { int tag; union { const char* ok; const char* err; }; } blink_Result_str_str;

/* ── Byte buffer ────────────────────────────────────────────────────── */

typedef struct {
    uint8_t* data;
    int64_t len;
    int64_t cap;
    /* The arena that holds the storage, or NULL for the GC heap. The storage
       grows there, whichever arena is active at the time (§5.2.1). */
    blink_arena_t* owner;
    /* Set once a second name may read this header, and never cleared. A writer that
       finds it set writes a fresh copy, so no other name sees the write (§3.2.3). */
    int32_t shared;
    /* How many open with_mut_ptr pins hold this header. C can write the storage until each
       one closes. A pinned header has one name, so only the thread of that name reads this. */
    int32_t pins;
    /* How many open calls were given this header by a caller that still reads it. The callee
       writes a fresh copy while it is not 0, and sets `shared` before it keeps the header.
       Another thread gets a header only through a share or a keep, and nothing here counts
       once `shared` is set, so one thread uses this at a time. */
    int32_t lent;
} blink_bytes;

/* A bind, pass, return or store of a Bytes that keeps its source readable. It marks the
   header and hands back the same pointer; no byte is copied. Two tasks can mark one
   header at once, so the bit is atomic. A pinned header is copied instead, because C can
   still write it and the new name must keep the bytes it was given. */
BLINK_RT_FN blink_bytes* blink_bytes_copy(const blink_bytes* b);
static inline blink_bytes* blink_bytes_share(blink_bytes* p) {
    if (p && p->pins > 0) return blink_bytes_copy(p);
    if (p && !__atomic_load_n(&p->shared, __ATOMIC_RELAXED)) __atomic_store_n(&p->shared, 1, __ATOMIC_RELAXED);
    return p;
}

/* The header a writer may write through: `b` itself when no second name reads it and its
   storage can grow on this thread, else a copy. The copy lives where `b` lives, so it lasts
   as long as the name that takes it, or on the GC heap when `b` cannot grow here. */
static inline blink_bytes* blink_bytes_unshare(blink_bytes* b) {
    if (b == NULL) return b;
    return __atomic_load_n(&b->shared, __ATOMIC_RELAXED) || b->lent > 0 || b->owner != blink_arena_here(b->owner) ? blink_bytes_copy(b) : b;
}

/* An argument whose caller reads it after the call. blink_bytes_give_back takes the same
   header after the call. A panic can leave the call without that. The count then stays up,
   which costs one copy at the next write and changes no result. */
static inline blink_bytes* blink_bytes_lend(blink_bytes* b) {
    if (b == NULL || __atomic_load_n(&b->shared, __ATOMIC_RELAXED)) return b;
    if (b->pins > 0) return blink_bytes_copy(b);
    b->lent++;
    return b;
}
static inline blink_bytes* blink_bytes_give_back(blink_bytes* b) {
    if (b && !__atomic_load_n(&b->shared, __ATOMIC_RELAXED) && b->lent > 0) b->lent--;
    return b;
}

/* A callee's last use of a parameter that gives it another name. The caller can have lent it. */
static inline blink_bytes* blink_bytes_keep(blink_bytes* b) {
    return b && !__atomic_load_n(&b->shared, __ATOMIC_RELAXED) && b->lent > 0 ? blink_bytes_share(b) : b;
}

/* A panic can leave a pin open. Its count then stays up, which costs a copy for each new
   name and changes no result. */
static inline blink_bytes* blink_bytes_pin(blink_bytes* b) {
    if (b) b->pins++;
    return b;
}
static inline void blink_bytes_unpin(blink_bytes* b) {
    if (b && b->pins > 0) b->pins--;
}
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_bytes_copy(const blink_bytes* b) {
    blink_arena_t* owner = blink_arena_here(b->owner);
    blink_bytes* out = (blink_bytes*)blink_alloc_in(owner, (int64_t)sizeof(blink_bytes));
    out->owner = owner;
    out->shared = 0;
    out->pins = 0;
    out->lent = 0;
    out->len = b->len;
    out->cap = b->len > 16 ? b->len : 16;
    out->data = (uint8_t*)blink_alloc_atomic_in(out->owner, out->cap);
    if (b->len > 0) memcpy(out->data, b->data, (size_t)b->len);
    return out;
}
#endif

BLINK_RT_FN blink_bytes* blink_bytes_new(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_bytes_new(void) {
    blink_bytes* b = (blink_bytes*)blink_alloc(sizeof(blink_bytes));
    b->owner = __blink_current_arena;
    b->shared = 0;
    b->pins = 0;
    b->lent = 0;
    b->cap = 16;
    b->len = 0;
    b->data = (uint8_t*)blink_alloc_atomic_in(b->owner, (int64_t)b->cap);
    return b;
}
#endif

BLINK_RT_FN void blink_bytes_push(blink_bytes* b, int64_t byte);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_push(blink_bytes* b, int64_t byte) {
    if (b->len >= b->cap) {
        int64_t old_cap = b->cap;
        b->cap *= 2;
        b->data = (uint8_t*)blink_realloc_in(b->owner, b->data, (size_t)old_cap, (size_t)b->cap);
    }
    b->data[b->len++] = (uint8_t)(byte & 0xFF);
}
#endif

BLINK_RT_FN int64_t blink_bytes_get(const blink_bytes* b, int64_t index);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_get(const blink_bytes* b, int64_t index) {
    if (index < 0 || index >= b->len) return -1;
    return (int64_t)b->data[index];
}
#endif

BLINK_RT_FN void blink_bytes_set(blink_bytes* b, int64_t index, int64_t byte);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set(blink_bytes* b, int64_t index, int64_t byte) {
    if (index < 0 || index >= b->len) {
        __blink_panic_dispatchf("blink: bytes set index out of bounds: %lld", (long long)index);
    }
    b->data[index] = (uint8_t)(byte & 0xFF);
}
#endif

BLINK_RT_FN void blink_bytes_set_at(blink_bytes* b, int64_t index, int64_t byte, const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_at(blink_bytes* b, int64_t index, int64_t byte, const char* file, int64_t line) {
    if (index < 0 || index >= b->len) {
        __blink_panic_dispatchf_at(file, line, "bytes set index out of bounds: %lld, length %lld",
                                   (long long)index, (long long)b->len);
    }
    b->data[index] = (uint8_t)(byte & 0xFF);
}
#endif

BLINK_RT_FN int64_t blink_bytes_len(const blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_len(const blink_bytes* b) {
    return b->len;
}
#endif

BLINK_RT_FN uint8_t* blink_bytes_ptr(blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN uint8_t* blink_bytes_ptr(blink_bytes* b) {
    return b->data;
}
#endif

BLINK_RT_FN int64_t blink_bytes_is_empty(const blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_is_empty(const blink_bytes* b) {
    return b->len == 0;
}
#endif

/* Structural equality / ordering for Bytes (spec §3.6 Eq+Ord).
 * Lexicographic over the byte sequence; the shorter prefix sorts first. */
BLINK_RT_FN int64_t blink_bytes_eq(const blink_bytes* a, const blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_eq(const blink_bytes* a, const blink_bytes* b) {
    if (a == b) { return 1; }
    if (a == NULL || b == NULL) { return 0; }
    if (a->len != b->len) { return 0; }
    if (a->len == 0) { return 1; }
    return memcmp(a->data, b->data, (size_t)a->len) == 0;
}
#endif

BLINK_RT_FN int64_t blink_bytes_cmp(const blink_bytes* a, const blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_cmp(const blink_bytes* a, const blink_bytes* b) {
    if (a == b) { return 0; }
    int64_t alen = (a == NULL) ? 0 : a->len;
    int64_t blen = (b == NULL) ? 0 : b->len;
    int64_t n = (alen < blen) ? alen : blen;
    if (n > 0) {
        int c = memcmp(a->data, b->data, (size_t)n);
        if (c < 0) { return -1; }
        if (c > 0) { return 1; }
    }
    if (alen < blen) { return -1; }
    if (alen > blen) { return 1; }
    return 0;
}
#endif

BLINK_RT_FN blink_bytes* blink_bytes_concat(const blink_bytes* a, const blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_bytes_concat(const blink_bytes* a, const blink_bytes* b) {
    blink_bytes* r = blink_bytes_new();
    int64_t total = a->len + b->len;
    if (total > r->cap) {
        int64_t old_cap = r->cap;
        r->cap = total;
        r->data = (uint8_t*)blink_realloc_in(r->owner, r->data, (size_t)old_cap, (size_t)r->cap);
    }
    if (a->len > 0) memcpy(r->data, a->data, (size_t)a->len);
    if (b->len > 0) memcpy(r->data + a->len, b->data, (size_t)b->len);
    r->len = total;
    return r;
}
#endif

BLINK_RT_FN blink_bytes* blink_bytes_slice(const blink_bytes* b, int64_t start, int64_t end);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_bytes_slice(const blink_bytes* b, int64_t start, int64_t end) {
    if (start < 0) start = 0;
    if (end > b->len) end = b->len;
    if (start > end) start = end;
    blink_bytes* r = blink_bytes_new();
    int64_t slen = end - start;
    if (slen > 0) {
        if (slen > r->cap) {
            int64_t old_cap = r->cap;
            r->cap = slen;
            r->data = (uint8_t*)blink_realloc_in(r->owner, r->data, (size_t)old_cap, (size_t)r->cap);
        }
        memcpy(r->data, b->data + start, (size_t)slen);
        r->len = slen;
    }
    return r;
}
#endif

/* The offset of the first sequence in p[0, n) that a Str cannot hold, or -1 when it can hold
   all of it: that is valid UTF-8 with no NUL byte. *why gets a static message for that
   sequence. Bytes.to_str and the stdin reader both check with this, so io.read_line accepts
   the bytes that Bytes.to_str accepts. */
BLINK_RT_FN int64_t blink_utf8_bad_offset(const uint8_t* p, int64_t n, const char** why);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_STR_STATIC(blink_utf8_err_nul, "a Str cannot hold a NUL byte");
BLINK_STR_STATIC(blink_utf8_err_continuation, "invalid UTF-8: unexpected continuation byte");
BLINK_STR_STATIC(blink_utf8_err_invalid_byte, "invalid UTF-8: invalid byte");
BLINK_STR_STATIC(blink_utf8_err_truncated, "invalid UTF-8: truncated sequence");
BLINK_STR_STATIC(blink_utf8_err_bad_continuation, "invalid UTF-8: bad continuation byte");
BLINK_STR_STATIC(blink_utf8_err_overlong, "invalid UTF-8: overlong encoding");
BLINK_STR_STATIC(blink_utf8_err_surrogate, "invalid UTF-8: surrogate code point");
BLINK_STR_STATIC(blink_utf8_err_too_large, "invalid UTF-8: code point past U+10FFFF");
BLINK_RT_FN int64_t blink_utf8_bad_offset(const uint8_t* p, int64_t n, const char** why) {
    int64_t i = 0;
    while (i < n) {
        uint8_t c = p[i];
        /* One unsigned compare takes bytes 1-0x7F, so the NUL check costs the ASCII path
           no second branch. */
        if ((uint8_t)(c - 1) < 0x7F) { i++; continue; }
        /* Text crosses into C as a NUL-terminated string, so a NUL would end it early. */
        if (c == 0) { *why = blink_utf8_err_nul.d; return i; }
        int64_t seq_len;
        /* The second byte's range is what rules out an overlong form, a surrogate
           (U+D800-DFFF) and a code point past U+10FFFF (RFC 3629 section 4). */
        uint8_t lo = 0x80, hi = 0xBF;
        if (c < 0xC0) { *why = blink_utf8_err_continuation.d; return i; }
        else if (c < 0xC2) { *why = blink_utf8_err_overlong.d; return i; }
        else if (c < 0xE0) { seq_len = 2; }
        else if (c < 0xF0) { seq_len = 3; if (c == 0xE0) lo = 0xA0; if (c == 0xED) hi = 0x9F; }
        else if (c < 0xF5) { seq_len = 4; if (c == 0xF0) lo = 0x90; if (c == 0xF4) hi = 0x8F; }
        else { *why = blink_utf8_err_invalid_byte.d; return i; }
        if (i + seq_len > n) { *why = blink_utf8_err_truncated.d; return i; }
        for (int64_t j = 1; j < seq_len; j++) {
            if ((p[i + j] & 0xC0) != 0x80) { *why = blink_utf8_err_bad_continuation.d; return i; }
        }
        if (p[i + 1] < lo) { *why = blink_utf8_err_overlong.d; return i; }
        if (p[i + 1] > hi) {
            *why = c == 0xED ? blink_utf8_err_surrogate.d : blink_utf8_err_too_large.d;
            return i;
        }
        i += seq_len;
    }
    return -1;
}
#endif

/* Validate UTF-8. Returns NULL on success, or a static error message on failure. */
BLINK_RT_FN const char* blink_bytes_validate_utf8(const blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_bytes_validate_utf8(const blink_bytes* b) {
    const char* why = NULL;
    return blink_utf8_bad_offset(b->data, b->len, &why) < 0 ? NULL : why;
}
#endif

BLINK_RT_FN blink_Result_str_str blink_bytes_to_str_result(const blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_Result_str_str blink_bytes_to_str_result(const blink_bytes* b) {
    blink_Result_str_str r;
    const char* err = blink_bytes_validate_utf8(b);
    if (err != NULL) {
        r.tag = 1;
        r.err = err;
        return r;
    }
    r.tag = 0;
    r.ok = blink_str_from_bytes((const char*)b->data, b->len);
    return r;
}
#endif

BLINK_RT_FN const char* blink_bytes_to_hex(const blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_bytes_to_hex(const blink_bytes* b) {
    char* hex = blink_str_alloc(b->len * 2);
    for (int64_t i = 0; i < b->len; i++) {
        sprintf(hex + i * 2, "%02x", b->data[i]);
    }
    blink_str_set_cps(hex, b->len * 2);
    return hex;
}
#endif

/* Fixed-width int read/write helpers. Callers (Blink wrappers) bounds-check
   before invoking reads, so these are unchecked. Writes grow the buffer
   through the same doubling policy as blink_bytes_push. */

BLINK_RT_FN void blinkrt_bytes_reserve(blink_bytes* b, int64_t extra);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blinkrt_bytes_reserve(blink_bytes* b, int64_t extra) {
    int64_t needed = b->len + extra;
    if (needed <= b->cap) return;
    int64_t old_cap = b->cap;
    int64_t new_cap = b->cap > 0 ? b->cap : 16;
    while (new_cap < needed) new_cap *= 2;
    b->data = (uint8_t*)blink_realloc_in(b->owner, b->data, (size_t)old_cap, (size_t)new_cap);
    b->cap = new_cap;
}
#endif

/* ── Reads: big-endian ────────────────────────────────────────────────── */

BLINK_RT_FN int64_t blink_bytes_read_u16_be(blink_bytes* b, int64_t off);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_read_u16_be(blink_bytes* b, int64_t off) {
    const uint8_t* p = b->data + off;
    return (int64_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}
#endif

BLINK_RT_FN int64_t blink_bytes_read_u32_be(blink_bytes* b, int64_t off);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_read_u32_be(blink_bytes* b, int64_t off) {
    const uint8_t* p = b->data + off;
    uint32_t v = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                 ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
    return (int64_t)v;
}
#endif

BLINK_RT_FN int64_t blink_bytes_read_i32_be(blink_bytes* b, int64_t off);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_read_i32_be(blink_bytes* b, int64_t off) {
    const uint8_t* p = b->data + off;
    uint32_t v = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
                 ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
    return (int64_t)(int32_t)v;
}
#endif

BLINK_RT_FN int64_t blink_bytes_read_i64_be(blink_bytes* b, int64_t off);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_read_i64_be(blink_bytes* b, int64_t off) {
    const uint8_t* p = b->data + off;
    uint64_t v = ((uint64_t)p[0] << 56) | ((uint64_t)p[1] << 48) |
                 ((uint64_t)p[2] << 40) | ((uint64_t)p[3] << 32) |
                 ((uint64_t)p[4] << 24) | ((uint64_t)p[5] << 16) |
                 ((uint64_t)p[6] << 8)  | (uint64_t)p[7];
    return (int64_t)v;
}
#endif

/* ── Reads: little-endian ─────────────────────────────────────────────── */

BLINK_RT_FN int64_t blink_bytes_read_u16_le(blink_bytes* b, int64_t off);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_read_u16_le(blink_bytes* b, int64_t off) {
    const uint8_t* p = b->data + off;
    return (int64_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
#endif

BLINK_RT_FN int64_t blink_bytes_read_u32_le(blink_bytes* b, int64_t off);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_read_u32_le(blink_bytes* b, int64_t off) {
    const uint8_t* p = b->data + off;
    uint32_t v = (uint32_t)p[0]         | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int64_t)v;
}
#endif

BLINK_RT_FN int64_t blink_bytes_read_i32_le(blink_bytes* b, int64_t off);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_read_i32_le(blink_bytes* b, int64_t off) {
    const uint8_t* p = b->data + off;
    uint32_t v = (uint32_t)p[0]         | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int64_t)(int32_t)v;
}
#endif

BLINK_RT_FN int64_t blink_bytes_read_i64_le(blink_bytes* b, int64_t off);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_bytes_read_i64_le(blink_bytes* b, int64_t off) {
    const uint8_t* p = b->data + off;
    uint64_t v = (uint64_t)p[0]         | ((uint64_t)p[1] << 8)  |
                 ((uint64_t)p[2] << 16) | ((uint64_t)p[3] << 24) |
                 ((uint64_t)p[4] << 32) | ((uint64_t)p[5] << 40) |
                 ((uint64_t)p[6] << 48) | ((uint64_t)p[7] << 56);
    return (int64_t)v;
}
#endif

/* ── Writes: big-endian ───────────────────────────────────────────────── */

BLINK_RT_FN void blink_bytes_write_u16_be(blink_bytes* b, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_write_u16_be(blink_bytes* b, int64_t v) {
    blinkrt_bytes_reserve(b, 2);
    uint16_t u = (uint16_t)(v & 0xFFFF);
    b->data[b->len++] = (uint8_t)(u >> 8);
    b->data[b->len++] = (uint8_t)(u & 0xFF);
}
#endif

BLINK_RT_FN void blink_bytes_write_u32_be(blink_bytes* b, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_write_u32_be(blink_bytes* b, int64_t v) {
    blinkrt_bytes_reserve(b, 4);
    uint32_t u = (uint32_t)(v & 0xFFFFFFFFLL);
    b->data[b->len++] = (uint8_t)(u >> 24);
    b->data[b->len++] = (uint8_t)((u >> 16) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 8) & 0xFF);
    b->data[b->len++] = (uint8_t)(u & 0xFF);
}
#endif

BLINK_RT_FN void blink_bytes_write_i32_be(blink_bytes* b, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_write_i32_be(blink_bytes* b, int64_t v) {
    blink_bytes_write_u32_be(b, (int64_t)(uint32_t)(int32_t)v);
}
#endif

BLINK_RT_FN void blink_bytes_write_i64_be(blink_bytes* b, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_write_i64_be(blink_bytes* b, int64_t v) {
    blinkrt_bytes_reserve(b, 8);
    uint64_t u = (uint64_t)v;
    b->data[b->len++] = (uint8_t)(u >> 56);
    b->data[b->len++] = (uint8_t)((u >> 48) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 40) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 32) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 24) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 16) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 8) & 0xFF);
    b->data[b->len++] = (uint8_t)(u & 0xFF);
}
#endif

/* ── Writes: little-endian ────────────────────────────────────────────── */

BLINK_RT_FN void blink_bytes_write_u16_le(blink_bytes* b, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_write_u16_le(blink_bytes* b, int64_t v) {
    blinkrt_bytes_reserve(b, 2);
    uint16_t u = (uint16_t)(v & 0xFFFF);
    b->data[b->len++] = (uint8_t)(u & 0xFF);
    b->data[b->len++] = (uint8_t)(u >> 8);
}
#endif

BLINK_RT_FN void blink_bytes_write_u32_le(blink_bytes* b, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_write_u32_le(blink_bytes* b, int64_t v) {
    blinkrt_bytes_reserve(b, 4);
    uint32_t u = (uint32_t)(v & 0xFFFFFFFFLL);
    b->data[b->len++] = (uint8_t)(u & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 8) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 16) & 0xFF);
    b->data[b->len++] = (uint8_t)(u >> 24);
}
#endif

BLINK_RT_FN void blink_bytes_write_i32_le(blink_bytes* b, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_write_i32_le(blink_bytes* b, int64_t v) {
    blink_bytes_write_u32_le(b, (int64_t)(uint32_t)(int32_t)v);
}
#endif

BLINK_RT_FN void blink_bytes_write_i64_le(blink_bytes* b, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_write_i64_le(blink_bytes* b, int64_t v) {
    blinkrt_bytes_reserve(b, 8);
    uint64_t u = (uint64_t)v;
    b->data[b->len++] = (uint8_t)(u & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 8) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 16) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 24) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 32) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 40) & 0xFF);
    b->data[b->len++] = (uint8_t)((u >> 48) & 0xFF);
    b->data[b->len++] = (uint8_t)(u >> 56);
}
#endif

/* ── In-place sets at offset ──────────────────────────────────────────
   Callers (Blink wrappers) bounds-check off + width <= len before
   invoking, so these are unchecked. Sets write in-place; they do NOT
   grow the buffer (that's what write_*_le/be is for). */

BLINK_RT_FN void blink_bytes_set_u16_be(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_u16_be(blink_bytes* b, int64_t off, int64_t v) {
    uint16_t u = (uint16_t)(v & 0xFFFF);
    uint8_t* p = b->data + off;
    p[0] = (uint8_t)(u >> 8);
    p[1] = (uint8_t)(u & 0xFF);
}
#endif

BLINK_RT_FN void blink_bytes_set_u16_le(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_u16_le(blink_bytes* b, int64_t off, int64_t v) {
    uint16_t u = (uint16_t)(v & 0xFFFF);
    uint8_t* p = b->data + off;
    p[0] = (uint8_t)(u & 0xFF);
    p[1] = (uint8_t)(u >> 8);
}
#endif

BLINK_RT_FN void blink_bytes_set_i16_be(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_i16_be(blink_bytes* b, int64_t off, int64_t v) {
    blink_bytes_set_u16_be(b, off, (int64_t)(uint16_t)(int16_t)v);
}
#endif

BLINK_RT_FN void blink_bytes_set_i16_le(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_i16_le(blink_bytes* b, int64_t off, int64_t v) {
    blink_bytes_set_u16_le(b, off, (int64_t)(uint16_t)(int16_t)v);
}
#endif

BLINK_RT_FN void blink_bytes_set_u32_be(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_u32_be(blink_bytes* b, int64_t off, int64_t v) {
    uint32_t u = (uint32_t)(v & 0xFFFFFFFFLL);
    uint8_t* p = b->data + off;
    p[0] = (uint8_t)(u >> 24);
    p[1] = (uint8_t)((u >> 16) & 0xFF);
    p[2] = (uint8_t)((u >> 8) & 0xFF);
    p[3] = (uint8_t)(u & 0xFF);
}
#endif

BLINK_RT_FN void blink_bytes_set_u32_le(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_u32_le(blink_bytes* b, int64_t off, int64_t v) {
    uint32_t u = (uint32_t)(v & 0xFFFFFFFFLL);
    uint8_t* p = b->data + off;
    p[0] = (uint8_t)(u & 0xFF);
    p[1] = (uint8_t)((u >> 8) & 0xFF);
    p[2] = (uint8_t)((u >> 16) & 0xFF);
    p[3] = (uint8_t)(u >> 24);
}
#endif

BLINK_RT_FN void blink_bytes_set_i32_be(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_i32_be(blink_bytes* b, int64_t off, int64_t v) {
    blink_bytes_set_u32_be(b, off, (int64_t)(uint32_t)(int32_t)v);
}
#endif

BLINK_RT_FN void blink_bytes_set_i32_le(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_i32_le(blink_bytes* b, int64_t off, int64_t v) {
    blink_bytes_set_u32_le(b, off, (int64_t)(uint32_t)(int32_t)v);
}
#endif

BLINK_RT_FN void blink_bytes_set_u64_be(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_u64_be(blink_bytes* b, int64_t off, int64_t v) {
    uint64_t u = (uint64_t)v;
    uint8_t* p = b->data + off;
    p[0] = (uint8_t)(u >> 56);
    p[1] = (uint8_t)((u >> 48) & 0xFF);
    p[2] = (uint8_t)((u >> 40) & 0xFF);
    p[3] = (uint8_t)((u >> 32) & 0xFF);
    p[4] = (uint8_t)((u >> 24) & 0xFF);
    p[5] = (uint8_t)((u >> 16) & 0xFF);
    p[6] = (uint8_t)((u >> 8) & 0xFF);
    p[7] = (uint8_t)(u & 0xFF);
}
#endif

BLINK_RT_FN void blink_bytes_set_u64_le(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_u64_le(blink_bytes* b, int64_t off, int64_t v) {
    uint64_t u = (uint64_t)v;
    uint8_t* p = b->data + off;
    p[0] = (uint8_t)(u & 0xFF);
    p[1] = (uint8_t)((u >> 8) & 0xFF);
    p[2] = (uint8_t)((u >> 16) & 0xFF);
    p[3] = (uint8_t)((u >> 24) & 0xFF);
    p[4] = (uint8_t)((u >> 32) & 0xFF);
    p[5] = (uint8_t)((u >> 40) & 0xFF);
    p[6] = (uint8_t)((u >> 48) & 0xFF);
    p[7] = (uint8_t)(u >> 56);
}
#endif

BLINK_RT_FN void blink_bytes_set_i64_be(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_i64_be(blink_bytes* b, int64_t off, int64_t v) {
    blink_bytes_set_u64_be(b, off, v);
}
#endif

BLINK_RT_FN void blink_bytes_set_i64_le(blink_bytes* b, int64_t off, int64_t v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_set_i64_le(blink_bytes* b, int64_t off, int64_t v) {
    blink_bytes_set_u64_le(b, off, v);
}
#endif

BLINK_RT_FN blink_bytes* blink_bytes_zeroed(int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_bytes_zeroed(int64_t n) {
    if (n < 0) n = 0;
    blink_bytes* b = (blink_bytes*)blink_alloc(sizeof(blink_bytes));
    b->owner = __blink_current_arena;
    b->shared = 0;
    b->pins = 0;
    b->lent = 0;
    b->cap = n > 16 ? n : 16;
    b->len = n;
    b->data = (uint8_t*)blink_alloc_atomic_in(b->owner, (int64_t)b->cap);
    if (n > 0) memset(b->data, 0, (size_t)n);
    return b;
}
#endif

BLINK_RT_FN blink_bytes* blink_bytes_from_str(const char* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_bytes_from_str(const char* s) {
    blink_bytes* b = blink_bytes_new();
    int64_t slen = (int64_t)strlen(s);
    if (slen > b->cap) {
        int64_t old_cap = b->cap;
        b->cap = slen;
        b->data = (uint8_t*)blink_realloc_in(b->owner, b->data, (size_t)old_cap, (size_t)b->cap);
    }
    memcpy(b->data, s, (size_t)slen);
    b->len = slen;
    return b;
}
#endif

/* `l` is a List[U8]: each slot holds the byte as an integer word. */
BLINK_RT_FN blink_bytes* blink_bytes_from_list(const blink_list* l);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_bytes_from_list(const blink_list* l) {
    blink_bytes* b = blink_bytes_zeroed(l->len);
    for (int64_t i = 0; i < l->len; i++) b->data[i] = (uint8_t)(intptr_t)l->items[i];
    return b;
}
#endif

BLINK_RT_FN void blink_bytes_free(blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_bytes_free(blink_bytes* b) {
    if (b) {
        GC_FREE(b->data);
        GC_FREE(b);
    }
}
#endif

/* ── StringBuilder ──────────────────────────────────────────────────── */

typedef struct {
    char* data;
    int64_t len;
    int64_t cap;
    /* The arena that holds the storage, or NULL for the GC heap. The storage
       grows there, whichever arena is active at the time (§5.2.1). */
    blink_arena_t* owner;
} blink_sb;

BLINK_RT_FN blink_sb* blink_sb_new(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_sb* blink_sb_new(void) {
    blink_sb* sb = (blink_sb*)blink_alloc(sizeof(blink_sb));
    sb->owner = __blink_current_arena;
    sb->cap = 64;
    sb->len = 0;
    sb->data = (char*)blink_alloc_atomic_in(sb->owner, (int64_t)sb->cap);
    sb->data[0] = '\0';
    return sb;
}
#endif

BLINK_RT_FN blink_sb* blink_sb_with_capacity(int64_t cap);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_sb* blink_sb_with_capacity(int64_t cap) {
    if (cap <= 0) return blink_sb_new();
    if (cap < 16) cap = 16;
    blink_sb* sb = (blink_sb*)blink_alloc(sizeof(blink_sb));
    sb->owner = __blink_current_arena;
    sb->cap = cap;
    sb->len = 0;
    sb->data = (char*)blink_alloc_atomic_in(sb->owner, (int64_t)sb->cap);
    sb->data[0] = '\0';
    return sb;
}
#endif

BLINK_RT_FN void blink_sb_write_n(blink_sb* sb, const char* s, int64_t slen);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_sb_write_n(blink_sb* sb, const char* s, int64_t slen) {
    if (slen == 0) return;
    int64_t needed = sb->len + slen + 1;
    if (needed > sb->cap) {
        int64_t old_cap = sb->cap;
        int64_t new_cap = sb->cap * 2;
        while (new_cap < needed) new_cap *= 2;
        sb->cap = new_cap;
        sb->data = (char*)blink_grow_in(&sb->owner, sb->data, (size_t)old_cap, (size_t)sb->cap);
    }
    memcpy(sb->data + sb->len, s, (size_t)slen);
    sb->len += slen;
    sb->data[sb->len] = '\0';
}
#endif

BLINK_RT_FN void blink_sb_write(blink_sb* sb, const char* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_sb_write(blink_sb* sb, const char* s) {
    blink_sb_write_n(sb, s, (int64_t)strlen(s));
}
#endif

BLINK_RT_FN void blink_sb_write_char(blink_sb* sb, const char* ch);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_sb_write_char(blink_sb* sb, const char* ch) {
    blink_sb_write(sb, ch);
}
#endif

BLINK_RT_FN void blink_sb_write_int(blink_sb* sb, int64_t val);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_sb_write_int(blink_sb* sb, int64_t val) {
    char buf[32];
    int len = snprintf(buf, sizeof(buf), "%lld", (long long)val);
    blink_sb_write_n(sb, buf, (int64_t)len);
}
#endif

/* Float Text Form (sections/03_types.md §3.6): the shortest digits that read back to the
 * same binary64, nearest to the exact value, ties to the even digit. The digits come from
 * the free-format method of Steele & White as Burger & Dybvig give it, on exact big
 * integers, so the text needs no table, no printf and no locale. Every place that writes a
 * Float as text calls blink_float_text or blink_float_to_str, so no two places disagree. */
/* Writes the text form of v to buf (32 bytes or more, no NUL) and returns its length. */
BLINK_RT_FN int64_t blink_float_text(char* buf, double v);
BLINK_RT_FN const char* blink_float_to_str(double v);
/* The same text form with the digits chosen for binary32 (§3.6 rule F32). */
BLINK_RT_FN int64_t blink_f32_text(char* buf, float v);
BLINK_RT_FN const char* blink_f32_to_str(float v);
/* The Float that an F32 writes in JSON (§3.6.2 rule F32). */
BLINK_RT_FN double blink_f32_json_float(float v);
/* The F32 nearest v or n, ties to even, in one rounding. */
BLINK_RT_FN float blink_f32_from_float(double v);
BLINK_RT_FN float blink_f32_from_int(int64_t n);
/* Whether a finite v rounds to an infinity as an F32. */
BLINK_RT_FN int blink_f32_float_overflows(double v);
/* The casts std.int_conv makes after it has checked the range. */
BLINK_RT_FN uint8_t blink_cast_int_to_u8(int64_t n);
BLINK_RT_FN uint16_t blink_cast_int_to_u16(int64_t n);
BLINK_RT_FN uint32_t blink_cast_int_to_u32(int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
#define BLINK_FT_LIMBS 48

typedef struct { uint32_t w[BLINK_FT_LIMBS]; int n; } blink_ft_big;

static void blink_ft_set(blink_ft_big* a, uint64_t v) {
    a->n = 0;
    while (v) { a->w[a->n++] = (uint32_t)v; v >>= 32; }
}

static void blink_ft_mul_small(blink_ft_big* a, uint32_t m) {
    uint64_t carry = 0;
    for (int i = 0; i < a->n; i++) {
        uint64_t t = (uint64_t)a->w[i] * m + carry;
        a->w[i] = (uint32_t)t;
        carry = t >> 32;
    }
    if (carry) a->w[a->n++] = (uint32_t)carry;
}

static void blink_ft_shl(blink_ft_big* a, int bits) {
    if (a->n == 0) return;
    int words = bits / 32, rem = bits % 32;
    int n = a->n + words + 1;
    for (int i = n - 1; i >= 0; i--) {
        int src = i - words;
        uint64_t hi = (src >= 0 && src < a->n) ? a->w[src] : 0;
        uint64_t lo = (src - 1 >= 0 && src - 1 < a->n) ? a->w[src - 1] : 0;
        a->w[i] = rem ? (uint32_t)((hi << rem) | (lo >> (32 - rem))) : (uint32_t)hi;
    }
    a->n = n;
    while (a->n > 0 && a->w[a->n - 1] == 0) a->n--;
}

static int blink_ft_cmp(const blink_ft_big* a, const blink_ft_big* b) {
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (int i = a->n - 1; i >= 0; i--) {
        if (a->w[i] != b->w[i]) return a->w[i] < b->w[i] ? -1 : 1;
    }
    return 0;
}

/* a + b compared with c, without building a + b in a or b. */
static int blink_ft_cmp_sum(const blink_ft_big* a, const blink_ft_big* b, const blink_ft_big* c) {
    blink_ft_big s;
    int n = a->n > b->n ? a->n : b->n;
    uint64_t carry = 0;
    for (int i = 0; i < n; i++) {
        uint64_t t = carry + (i < a->n ? a->w[i] : 0) + (i < b->n ? b->w[i] : 0);
        s.w[i] = (uint32_t)t;
        carry = t >> 32;
    }
    s.n = n;
    if (carry) s.w[s.n++] = (uint32_t)carry;
    return blink_ft_cmp(&s, c);
}

/* a -= b, with a >= b. */
static void blink_ft_sub(blink_ft_big* a, const blink_ft_big* b) {
    int64_t borrow = 0;
    for (int i = 0; i < a->n; i++) {
        int64_t t = (int64_t)a->w[i] - (i < b->n ? b->w[i] : 0) - borrow;
        borrow = t < 0;
        a->w[i] = (uint32_t)(t + (borrow ? ((int64_t)1 << 32) : 0));
    }
    while (a->n > 0 && a->w[a->n - 1] == 0) a->n--;
}

static void blink_ft_mul_pow10(blink_ft_big* a, int p) {
    while (p >= 9) { blink_ft_mul_small(a, 1000000000u); p -= 9; }
    static const uint32_t small[9] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000};
    if (p > 0) blink_ft_mul_small(a, small[p]);
}

/* Writes to digits (no NUL) the shortest decimal in the interval from v - mm to v + mp, where
 * v, mp and mm are rv, mpv and mmv x 2^e (all of them non-zero), and returns its digit count.
 * The ends of the interval belong to it when inclusive is set. Of the decimals of that length,
 * it takes the one nearest v, and on a tie the one with an even last digit. *exp10 gets k of
 * d1.d2...dn x 10^k. */
static int blink_ft_shortest_in(uint64_t rv, uint64_t mpv, uint64_t mmv, int e, int inclusive, char* digits, int* exp10) {
    blink_ft_big r, s, mp, mm;
    blink_ft_set(&r, rv);
    blink_ft_set(&s, 1);
    blink_ft_set(&mp, mpv);
    blink_ft_set(&mm, mmv);
    if (e >= 0) {
        blink_ft_shl(&r, e);
        blink_ft_shl(&mp, e);
        blink_ft_shl(&mm, e);
    } else {
        blink_ft_shl(&s, -e);
    }

    /* An estimate of k from the bit length, at most one low; the loops below settle it. */
    int bitlen = 64 - __builtin_clzll(rv);
    int k = (int)((double)(e + bitlen - 1) * 0.30102999566398114);
    if (k >= 0) {
        blink_ft_mul_pow10(&s, k);
    } else {
        blink_ft_mul_pow10(&r, -k);
        blink_ft_mul_pow10(&mp, -k);
        blink_ft_mul_pow10(&mm, -k);
    }
    for (;;) {
        int c = blink_ft_cmp_sum(&r, &mp, &s);
        if (inclusive ? c >= 0 : c > 0) { blink_ft_mul_small(&s, 10); k++; } else break;
    }
    for (;;) {
        blink_ft_big r10 = r, mp10 = mp;
        blink_ft_mul_small(&r10, 10);
        blink_ft_mul_small(&mp10, 10);
        int c = blink_ft_cmp_sum(&r10, &mp10, &s);
        if (inclusive ? c < 0 : c <= 0) {
            r = r10; mp = mp10; blink_ft_mul_small(&mm, 10); k--;
        } else break;
    }
    /* Now v < 10^k (or v <= 10^k at an inclusive endpoint) and each digit is below 10. */
    int n = 0;
    for (;;) {
        blink_ft_mul_small(&r, 10);
        blink_ft_mul_small(&mp, 10);
        blink_ft_mul_small(&mm, 10);
        int d = 0;
        while (blink_ft_cmp(&r, &s) >= 0) { blink_ft_sub(&r, &s); d++; }
        int c1 = blink_ft_cmp(&r, &mm);
        int c2 = blink_ft_cmp_sum(&r, &mp, &s);
        int low = inclusive ? c1 <= 0 : c1 < 0;
        int high = inclusive ? c2 >= 0 : c2 > 0;
        if (!low && !high) { digits[n++] = (char)('0' + d); continue; }
        if (low && high) {
            int c = blink_ft_cmp_sum(&r, &r, &s);
            if (c > 0 || (c == 0 && (d & 1))) d++;
        } else if (high) {
            d++;
        }
        digits[n++] = (char)('0' + d);
        break;
    }
    *exp10 = k - 1;
    return n;
}

/* The shortest digits of the finite, non-zero value f x 2^e that read back to it in its own
 * format. The format (binary64 or binary32) enters only through f, e and lower_closer:
 * lower_closer is set at a power of two above the smallest normal, where the gap below the
 * value is half the gap above. Round-to-nearest-even reads an end of the interval back to the
 * value only when f is even. */
static int blink_ft_shortest_fe(uint64_t f, int e, int lower_closer, char* digits, int* exp10) {
    int sh = lower_closer ? 2 : 1;
    return blink_ft_shortest_in(f << sh, lower_closer ? 2 : 1, 1, e - sh, (f & 1) == 0, digits, exp10);
}

static int blink_ft_shortest(double v, char* digits, int* exp10) {
    uint64_t bits;
    memcpy(&bits, &v, sizeof bits);
    uint64_t frac = bits & 0xFFFFFFFFFFFFFull;
    int bexp = (int)((bits >> 52) & 0x7FF);
    if (bexp == 0) { return blink_ft_shortest_fe(frac, -1074, 0, digits, exp10); }
    return blink_ft_shortest_fe(frac | (1ull << 52), bexp - 1075, frac == 0 && bexp > 1, digits, exp10);
}

/* The digits chosen for binary32 (§3.6 rule F32): the shortest that read back to the same
 * F32, not to the same Float, so an F32 holding 0.1 gives 1 x 10^-1. */
static int blink_ft_shortest_f32(float v, char* digits, int* exp10) {
    uint32_t bits;
    memcpy(&bits, &v, sizeof bits);
    uint32_t frac = bits & 0x7FFFFFu;
    int bexp = (int)((bits >> 23) & 0xFF);
    if (bexp == 0) { return blink_ft_shortest_fe(frac, -149, 0, digits, exp10); }
    return blink_ft_shortest_fe(frac | (1u << 23), bexp - 150, frac == 0 && bexp > 1, digits, exp10);
}

/* The binary exponent of half the gap between the binary64 value M x 2^e (M > 0, the value
 * normal in binary64) and its neighbor above, or below when below is set. */
static int blink_ft_half_gap64(uint64_t m, int e, int below) {
    int bitlen = 64 - __builtin_clzll(m);
    int pow2 = (m & (m - 1)) == 0;
    return bitlen + e - 54 - (below && pow2 ? 1 : 0);
}

/* The digits of an F32 in JSON (§3.6.2 rule F32): the shortest decimal that gives back v when
 * it is rounded to binary64 and then to binary32. It differs from blink_ft_shortest_f32 only
 * when a decimal of the length in question rounds in binary64 onto the midpoint of two F32
 * values. v is finite and not zero. */
static int blink_ft_shortest_f32_twice(float v, char* digits, int* exp10) {
    uint32_t bits;
    memcpy(&bits, &v, sizeof bits);
    uint32_t frac = bits & 0x7FFFFFu;
    int bexp = (int)((bits >> 23) & 0xFF);
    uint64_t f = bexp == 0 ? frac : (frac | (1u << 23));
    int e = bexp == 0 ? -149 : bexp - 150;
    int lower_closer = frac == 0 && bexp > 1;
    /* The binary32 half gaps above and below x = f x 2^e, and the midpoints they reach. */
    int up_e = e - 1;
    int dn_e = lower_closer ? e - 2 : e - 1;
    uint64_t m_hi = 2 * f + 1;
    uint64_t m_lo = lower_closer ? 4 * f - 1 : 2 * f - 1;
    /* A value that rounds in binary64 onto a midpoint goes on to the even neighbor. A midpoint
     * has an even binary64 significand, so the ends of its own binary64 interval round onto it.
     * For an even x the accepted values thus reach out to those ends, and for an odd x they
     * stop short of them. */
    int even = (f & 1) == 0;
    int hi_e = blink_ft_half_gap64(m_hi, up_e, !even);
    int lo_e = blink_ft_half_gap64(m_lo, dn_e, even);
    int base = dn_e;
    if (hi_e < base) base = hi_e;
    if (lo_e < base) base = lo_e;
    uint64_t up = 1ull << (up_e - base), dn = 1ull << (dn_e - base);
    uint64_t hi = 1ull << (hi_e - base), lo = 1ull << (lo_e - base);
    uint64_t mp = even ? up + hi : up - hi;
    uint64_t mm = even ? dn + lo : dn - lo;
    return blink_ft_shortest_in(f << (e - base), mp, mm, base, even, digits, exp10);
}

/* Lays out the digits d1..dn x 10^k after the len bytes already in buf, by the one set of
 * rules both widths share, and returns the new length. */
static int64_t blink_ft_layout(char* buf, int len, const char* digits, int n, int k) {
    if (k >= -4 && k < 16) {
        if (k < 0) {
            buf[len++] = '0';
            buf[len++] = '.';
            for (int i = -1; i > k; i--) buf[len++] = '0';
            memcpy(buf + len, digits, (size_t)n);
            len += n;
        } else {
            for (int i = 0; i <= k; i++) buf[len++] = i < n ? digits[i] : '0';
            buf[len++] = '.';
            if (n > k + 1) {
                memcpy(buf + len, digits + k + 1, (size_t)(n - k - 1));
                len += n - k - 1;
            } else {
                buf[len++] = '0';
            }
        }
        return len;
    }
    buf[len++] = digits[0];
    buf[len++] = '.';
    if (n > 1) {
        memcpy(buf + len, digits + 1, (size_t)(n - 1));
        len += n - 1;
    } else {
        buf[len++] = '0';
    }
    buf[len++] = 'e';
    int x = k;
    if (x < 0) { buf[len++] = '-'; x = -x; }
    char rev[4];
    int m = 0;
    do { rev[m++] = (char)('0' + x % 10); x /= 10; } while (x);
    while (m) buf[len++] = rev[--m];
    return len;
}

BLINK_RT_FN int64_t blink_float_text(char* buf, double v) {
    if (v != v) { memcpy(buf, "NaN", 3); return 3; }
    int len = 0;
    if (v < 0) { buf[len++] = '-'; v = -v; }
    if (v == 0) { memcpy(buf, "0.0", 3); return 3; }
    if (v > 1.7976931348623157e308) { memcpy(buf + len, "inf", 3); return len + 3; }
    char digits[20];
    int k;
    int n = blink_ft_shortest(v, digits, &k);
    return blink_ft_layout(buf, len, digits, n, k);
}

BLINK_RT_FN int64_t blink_f32_text(char* buf, float v) {
    if (v != v) { memcpy(buf, "NaN", 3); return 3; }
    int len = 0;
    if (v < 0) { buf[len++] = '-'; v = -v; }
    if (v == 0) { memcpy(buf, "0.0", 3); return 3; }
    if (v > 3.40282347e38f) { memcpy(buf + len, "inf", 3); return len + 3; }
    char digits[20];
    int k;
    int n = blink_ft_shortest_f32(v, digits, &k);
    return blink_ft_layout(buf, len, digits, n, k);
}

static const char* blink_ft_text_str(const char* buf, int64_t len) {
    char* s = blink_str_alloc(len);
    memcpy(s, buf, (size_t)len);
    blink_str_set_cps(s, len);
    return s;
}

BLINK_RT_FN const char* blink_float_to_str(double v) {
    char buf[32];
    int64_t len = blink_float_text(buf, v);
    return blink_ft_text_str(buf, len);
}

BLINK_RT_FN const char* blink_f32_to_str(float v) {
    char buf[32];
    int64_t len = blink_f32_text(buf, v);
    return blink_ft_text_str(buf, len);
}

BLINK_RT_FN double blink_f32_json_float(float v) {
    uint32_t bits;
    memcpy(&bits, &v, sizeof bits);
    /* Zero, an infinity and NaN keep their own value. */
    if ((bits & 0x7FFFFFFFu) == 0 || (bits & 0x7F800000u) == 0x7F800000u) return (double)v;
    char text[40];
    int k;
    int n = blink_ft_shortest_f32_twice(v, text + 1, &k);
    text[0] = (bits >> 31) ? '-' : '+';
    /* d1...dn x 10^(k - n + 1), with no decimal point, so the locale does not enter. */
    snprintf(text + n + 1, sizeof text - (size_t)(n + 1), "e%d", k - n + 1);
    return strtod(text, NULL);
}

BLINK_RT_FN float blink_f32_from_float(double v) { return (float)v; }

BLINK_RT_FN int blink_f32_float_overflows(double v) {
    uint64_t vb;
    memcpy(&vb, &v, sizeof vb);
    float r = (float)v;
    uint32_t rb;
    memcpy(&rb, &r, sizeof rb);
    return (vb & 0x7FF0000000000000ull) != 0x7FF0000000000000ull && (rb & 0x7FFFFFFFu) == 0x7F800000u;
}

BLINK_RT_FN float blink_f32_from_int(int64_t n) { return (float)n; }

BLINK_RT_FN uint8_t blink_cast_int_to_u8(int64_t n) { return (uint8_t)n; }
BLINK_RT_FN uint16_t blink_cast_int_to_u16(int64_t n) { return (uint16_t)n; }
BLINK_RT_FN uint32_t blink_cast_int_to_u32(int64_t n) { return (uint32_t)n; }
#endif

BLINK_RT_FN void blink_sb_write_float(blink_sb* sb, double val);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_sb_write_float(blink_sb* sb, double val) {
    char buf[32];
    blink_sb_write_n(sb, buf, blink_float_text(buf, val));
}
#endif

BLINK_RT_FN void blink_sb_write_bool(blink_sb* sb, int val);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_sb_write_bool(blink_sb* sb, int val) {
    blink_sb_write(sb, val ? "true" : "false");
}
#endif

BLINK_RT_FN const char* blink_sb_to_str(const blink_sb* sb);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_sb_to_str(const blink_sb* sb) {
    char* s = blink_str_alloc(sb->len);
    memcpy(s, sb->data, (size_t)sb->len);
    blink_str_count_and_set_cps(s);
    return s;
}
#endif

BLINK_RT_FN int64_t blink_sb_len(const blink_sb* sb);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_sb_len(const blink_sb* sb) {
    return sb->len;
}
#endif

BLINK_RT_FN int64_t blink_sb_capacity(const blink_sb* sb);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_sb_capacity(const blink_sb* sb) {
    return sb->cap;
}
#endif

BLINK_RT_FN void blink_sb_clear(blink_sb* sb);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_sb_clear(blink_sb* sb) {
    sb->len = 0;
    sb->data[0] = '\0';
}
#endif

BLINK_RT_FN int blink_sb_is_empty(const blink_sb* sb);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_sb_is_empty(const blink_sb* sb) {
    return sb->len == 0;
}
#endif

BLINK_RT_FN void blink_sb_free(blink_sb* sb);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_sb_free(blink_sb* sb) {
    if (sb) {
        GC_FREE(sb->data);
        GC_FREE(sb);
    }
}
#endif

/* ── String operations ──────────────────────────────────────────────── */

BLINK_RT_FN void blink_str_index_oob(const char* method, int64_t index, int64_t len);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_str_index_oob(const char* method, int64_t index, int64_t len) {
    __blink_panic_dispatchf("blink: Str.%s index out of bounds: idx=%lld byte_len=%lld",
                            method, (long long)index, (long long)len);
}
#endif

/* byte_at returns a bare byte and so cannot say "absent"; the unsigned compare also
   catches a negative index. */
BLINK_RT_FN uint8_t blink_str_char_at(const char* s, int64_t i);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN uint8_t blink_str_char_at(const char* s, int64_t i) {
    int64_t len = blink_str_len(s);
    if (__builtin_expect((uint64_t)i >= (uint64_t)len, 0)) {
        blink_str_index_oob("byte_at", i, len);
    }
    return (uint8_t)s[i];
}
#endif

BLINK_RT_FN uint8_t blink_str_char_at_at(const char* s, int64_t i, const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN uint8_t blink_str_char_at_at(const char* s, int64_t i, const char* file, int64_t line) {
    int64_t len = blink_str_len(s);
    if (__builtin_expect((uint64_t)i >= (uint64_t)len, 0)) {
        __blink_panic_dispatchf_at(file, line, "Str.byte_at index out of bounds: %lld, length %lld",
                                   (long long)i, (long long)len);
    }
    return (uint8_t)s[i];
}
#endif

/* One step of a for-in over a Str: decodes the scalar value at byte *pos into *out, moves
 * *pos past it and returns 1, or returns 0 at the terminating NUL. A Str is valid UTF-8 by
 * the spec, but FFI and Bytes.to_str can still hand in overlong forms, surrogates or cut
 * sequences, and a Char must be a scalar value, so each maximal ill-formed subpart reads as
 * one U+FFFD. The decoder never reads a byte past the NUL. */
BLINK_RT_FN int blink_str_next_char(const char* s, int64_t* pos, int32_t* out);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_str_next_char(const char* s, int64_t* pos, int32_t* out) {
    const unsigned char* p = (const unsigned char*)s + *pos;
    unsigned char c = p[0];
    if (c == 0) { return 0; }
    if (c < 0x80) { *out = (int32_t)c; *pos += 1; return 1; }
    int32_t need;
    int32_t cp;
    unsigned char lo = 0x80, hi = 0xBF;
    if (c >= 0xC2 && c <= 0xDF) { need = 1; cp = c & 0x1F; }
    else if (c >= 0xE0 && c <= 0xEF) {
        need = 2; cp = c & 0x0F;
        if (c == 0xE0) { lo = 0xA0; }
        if (c == 0xED) { hi = 0x9F; }
    }
    else if (c >= 0xF0 && c <= 0xF4) {
        need = 3; cp = c & 0x07;
        if (c == 0xF0) { lo = 0x90; }
        if (c == 0xF4) { hi = 0x8F; }
    }
    else { *out = 0xFFFD; *pos += 1; return 1; }
    int32_t i = 1;
    while (i <= need) {
        unsigned char b = p[i];
        if (b < lo || b > hi) { *out = 0xFFFD; *pos += i; return 1; }
        cp = (cp << 6) | (b & 0x3F);
        lo = 0x80; hi = 0xBF;
        i++;
    }
    *out = cp;
    *pos += need + 1;
    return 1;
}
#endif

/* One pull of Str.into_iter's cursor, as one value an @ffi fn can return: -1 at the
 * terminating NUL, else the byte position past the Char at byte `pos`, shifted left 21,
 * with the Char's scalar value in the low 21 bits. */
BLINK_RT_FN int64_t blink_str_char_step(const char* s, int64_t pos);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_str_char_step(const char* s, int64_t pos) {
    int32_t cp = 0;
    if (!blink_str_next_char(s, &pos, &cp)) { return -1; }
    return (pos << 21) | (int64_t)cp;
}
#endif

/* The Char a blink_str_char_step answer holds. The decoder made it, so it is already a
 * scalar value and needs no check. */
BLINK_RT_FN int32_t blink_str_step_char(int64_t step);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int32_t blink_str_step_char(int64_t step) {
    return (int32_t)(step & 0x1FFFFF);
}
#endif

BLINK_RT_FN const char* blink_str_substr(const char* s, int64_t start, int64_t len);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_substr(const char* s, int64_t start, int64_t len) {
    /* A start or a count past the end keeps only what s has, as blink_str_byte_slice
       does, so the copy stays inside s and the header counts the bytes copied. */
    int64_t slen = blink_str_len(s);
    if (start < 0) start = 0;
    if (start >= slen || len <= 0) return BLINK_STR_EMPTY;
    if (len > slen - start) len = slen - start;
    char* buf = blink_str_alloc(len);
    memcpy(buf, s + start, (size_t)len);
    blink_str_count_and_set_cps(buf);
    return buf;
}
#endif

BLINK_RT_FN const char* blink_str_from_char_code(int64_t code);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_from_char_code(int64_t code) {
    char* buf;
    if (code < 0x80) {
        buf = blink_str_alloc(1);
        buf[0] = (char)code;
    } else if (code < 0x800) {
        buf = blink_str_alloc(2);
        buf[0] = (char)(0xC0 | (code >> 6));
        buf[1] = (char)(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        buf = blink_str_alloc(3);
        buf[0] = (char)(0xE0 | (code >> 12));
        buf[1] = (char)(0x80 | ((code >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (code & 0x3F));
    } else if (code <= 0x10FFFF) {
        buf = blink_str_alloc(4);
        buf[0] = (char)(0xF0 | (code >> 18));
        buf[1] = (char)(0x80 | ((code >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((code >> 6) & 0x3F));
        buf[3] = (char)(0x80 | (code & 0x3F));
    } else {
        buf = blink_str_alloc(1);
        buf[0] = '?';
    }
    blink_str_set_cps(buf, 1);
    return buf;
}
#endif

BLINK_RT_FN int64_t blink_char_validate_code_point(int64_t code);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_char_validate_code_point(int64_t code) {
    if (code < 0 || code > 0x10FFFF) return -1;
    if (code >= 0xD800 && code <= 0xDFFF) return -1;
    return code;
}
#endif

BLINK_RT_FN const char* blink_char_to_str(int64_t code);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_char_to_str(int64_t code) {
    return blink_str_from_char_code(code);
}
#endif

/* Debug-form of a Str: the bytes in double quotes, escaping exactly the ratified
 * string-literal escape set (sections/02_syntax.md): \n \r \t \\ \" \{ \}.
 * The braces are in the set because a bare { opens an interpolation, so a debug
 * form that left them raw would not re-read as the same Str. \b, \f and \0 are
 * NOT in it: they are Char-literal escapes only, and a Str cannot hold a NUL
 * anyway. Every other byte -- printable ASCII, a control byte with no named
 * escape, and every byte of a multi-byte UTF-8 character alike -- is copied raw,
 * the same v1 gap blink_char_debug has for a non-printable scalar.
 * Sole owner of Str quote/escape logic across every @derive(Debug) site, the
 * counterpart of blink_char_debug below. */
BLINK_RT_FN const char* blink_str_debug(const char* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_STR_STATIC(blink_str_debug_empty_lit, "\"\"");
BLINK_RT_FN const char* blink_str_debug(const char* s) {
    if (!s) return blink_str_debug_empty_lit.d;
    int64_t n = blink_str_len(s);
    /* Two bytes is the widest escape, so twice the input plus the quotes can
     * never be exceeded; the length is cut to what was written. */
    char* buf = blink_str_alloc(n * 2 + 2);
    int64_t w = 0;
    buf[w++] = '"';
    for (int64_t i = 0; i < n; i++) {
        char esc = 0;
        switch (s[i]) {
            case '\n': esc = 'n'; break;
            case '\r': esc = 'r'; break;
            case '\t': esc = 't'; break;
            case '\\': esc = '\\'; break;
            case '"': esc = '"'; break;
            case '{': esc = '{'; break;
            case '}': esc = '}'; break;
            default: break;
        }
        if (esc) {
            buf[w++] = '\\';
            buf[w++] = esc;
        } else {
            buf[w++] = s[i];
        }
    }
    buf[w++] = '"';
    blink_str_shrink(buf, w);
    blink_str_count_and_set_cps(buf);
    return buf;
}
#endif

/* Debug-form of a Char: the character in single quotes, escaping exactly the
 * ratified Char-literal escape set (\n \r \t \\ \b \f \0 \'); every other scalar
 * (printable ASCII + all non-ASCII) is emitted as its literal UTF-8 char between
 * the quotes. Sole owner of Char quote/escape logic across every @derive(Debug)
 * site. See decisions/char-debug-form.md. A '\u{N}' form for non-printable
 * scalars with no named escape is not yet implemented; until then such a
 * scalar is emitted as its raw byte(s). */
BLINK_RT_FN const char* blink_char_debug(int64_t code);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_char_debug(int64_t code) {
    const char* esc = 0;
    switch (code) {
        case '\n': esc = "\\n"; break;
        case '\r': esc = "\\r"; break;
        case '\t': esc = "\\t"; break;
        case '\\': esc = "\\\\"; break;
        case '\b': esc = "\\b"; break;
        case '\f': esc = "\\f"; break;
        case '\0': esc = "\\0"; break;
        case '\'': esc = "\\'"; break;
        default: break;
    }
    if (esc) {
        char* buf = blink_str_alloc(4);
        buf[0] = '\'';
        buf[1] = esc[0];
        buf[2] = esc[1];
        buf[3] = '\'';
        blink_str_set_cps(buf, 4);
        return buf;
    }
    const char* body = blink_str_from_char_code(code);
    int64_t n = blink_str_len(body);
    char* buf = blink_str_alloc(n + 2);
    buf[0] = '\'';
    for (int64_t i = 0; i < n; i++) buf[i + 1] = body[i];
    buf[n + 1] = '\'';
    blink_str_set_cps(buf, 3);
    return buf;
}
#endif

BLINK_RT_FN int64_t blink_char_at_opt_raw(const char* s, int64_t i);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_char_at_opt_raw(const char* s, int64_t i) {
    int64_t slen = blink_str_len(s);
    if (i < 0 || i >= slen) return -1;
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) return (int64_t)c;
    if ((c & 0xE0) == 0xC0 && i + 1 < slen) {
        int64_t cp = ((int64_t)(c & 0x1F) << 6) | (s[i+1] & 0x3F);
        return cp;
    }
    if ((c & 0xF0) == 0xE0 && i + 2 < slen) {
        int64_t cp = ((int64_t)(c & 0x0F) << 12) | ((int64_t)(s[i+1] & 0x3F) << 6) | (s[i+2] & 0x3F);
        return cp;
    }
    if ((c & 0xF8) == 0xF0 && i + 3 < slen) {
        int64_t cp = ((int64_t)(c & 0x07) << 18) | ((int64_t)(s[i+1] & 0x3F) << 12) | ((int64_t)(s[i+2] & 0x3F) << 6) | (s[i+3] & 0x3F);
        return cp;
    }
    return -1;
}
#endif

BLINK_RT_FN int64_t blink_char_hash(int64_t code);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_char_hash(int64_t code) {
    return code * (int64_t)2654435761LL;
}
#endif

BLINK_RT_FN const char* blink_str_concat(const char* a, const char* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_concat(const char* a, const char* b) {
    int64_t la = blink_str_len(a);
    int64_t lb = blink_str_len(b);
    char* buf = blink_str_alloc(la + lb);
    memcpy(buf, a, (size_t)la);
    memcpy(buf + la, b, (size_t)lb);
    blink_str_set_cps(buf, blink_str_cp_len(a) + blink_str_cp_len(b));
    return buf;
}
#endif

/* The debug text of a Set (spec 3.6.1 "Set and Map order"): the element debug strings
 * sorted by their UTF-8 bytes, joined by ", " inside braces. Equal sets give equal text
 * whatever their iteration order. */
BLINK_RT_FN const char* blink_set_debug_join(const blink_list* items);
#ifndef BLINK_RUNTIME_DECLS_ONLY
static int blink_set_debug_cmp(const void* pa, const void* pb) {
    const char* a = *(const char* const*)pa;
    const char* b = *(const char* const*)pb;
    int64_t la = blink_str_len(a);
    int64_t lb = blink_str_len(b);
    int c = memcmp(a, b, (size_t)(la < lb ? la : lb));
    if (c != 0) return c;
    return (la > lb) - (la < lb);
}
BLINK_RT_FN const char* blink_set_debug_join(const blink_list* items) {
    int64_t n = blink_list_len(items);
    const char** v = (const char**)blink_alloc(n > 0 ? n * (int64_t)sizeof(const char*) : 1);
    int64_t total = 2 + (n > 1 ? 2 * (n - 1) : 0);
    for (int64_t i = 0; i < n; i++) {
        v[i] = (const char*)blink_list_get(items, i);
        total += blink_str_len(v[i]);
    }
    if (n > 1) qsort((void*)v, (size_t)n, sizeof(const char*), blink_set_debug_cmp);
    char* buf = blink_str_alloc(total);
    int64_t w = 0;
    buf[w++] = '{';
    for (int64_t i = 0; i < n; i++) {
        if (i > 0) { buf[w++] = ','; buf[w++] = ' '; }
        int64_t len = blink_str_len(v[i]);
        memcpy(buf + w, v[i], (size_t)len);
        w += len;
    }
    buf[w++] = '}';
    blink_str_count_and_set_cps(buf);
    return buf;
}
#endif

BLINK_RT_FN const char* blink_str_format(const char* fmt, ...);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_format(const char* fmt, ...) {
    /* Most results fit the stack buffer, so they take one formatting pass and
       a copy. Only a longer result formats a second time, from ap2. */
    char small[256];
    va_list ap; va_start(ap, fmt);
    va_list ap2; va_copy(ap2, ap);
    int needed = vsnprintf(small, sizeof small, fmt, ap);
    va_end(ap);
    if (needed < 0) { va_end(ap2); return BLINK_STR_EMPTY; }
    /* A %c of a NUL or a %s of a non-Str could put a NUL inside; a Str ends
       at its first one. */
    if ((size_t)needed < sizeof small) {
        va_end(ap2);
        const char* nul = (const char*)memchr(small, '\0', (size_t)needed);
        int64_t real = nul ? (int64_t)(nul - small) : (int64_t)needed;
        char* buf = blink_str_alloc(real);
        memcpy(buf, small, (size_t)real);
        blink_str_count_and_set_cps(buf);
        return buf;
    }
    char* buf = blink_str_alloc((int64_t)needed);
    vsnprintf(buf, (size_t)needed + 1, fmt, ap2);
    va_end(ap2);
    const char* nul = (const char*)memchr(buf, '\0', (size_t)needed);
    if (nul) blink_str_shrink(buf, (int64_t)(nul - buf));
    blink_str_count_and_set_cps(buf);
    return buf;
}
#endif

/* The panic hook of the program (spec §2.20). `with on_panic(f)` in main installs it for the
   body of the `with`, and a panic with a Blink site calls it there, at the panic point. The
   adapter is a C fn the compiler prints for main: it builds the PanicInfo and calls the hook
   closure. `ev_at_with` is a copy of the effect vector at the `with`, so the hook's operations
   go to the handlers in scope at the `with`, not at the panic point. The run copies those
   `ev_size` bytes onto its own stack, and `ev_run`, a fn the compiler prints because only the
   program knows the name of the vector pointer, runs the adapter with that copy as the vector of
   the thread that panics. So the hook writes no vector that is live: not main's, not a task's,
   and not main's vector that a foreign thread falls back to.
   The record is one per process: main holds the only hook, and a panic on any thread is a
   panic of the program. `test_run` is set by the test runner, which takes every panic itself,
   so a test that calls main installs no hook. It is per process, not per thread: the runner's
   test hook is per thread, and a task that a test spawns to run main has none. */
struct blink_closure_;
typedef void (*__blink_panic_hook_ev_run)(void* ev, struct blink_closure_* hook, const char* message, const char* file, int64_t line);
typedef struct {
    __blink_panic_hook_ev_run ev_run;
    struct blink_closure_* hook;
    const void* ev_at_with;
    size_t ev_size;
    int test_run;
} __blink_panic_hook_record;

/* A `with on_panic` holds this for its body: the record it installs and the frame below it.
   A main that calls main runs the `with` again, so several bodies can hold a frame at once,
   and on two threads (a main that runs main on a task) they can end in any order. Each leave
   unlinks its own frame, and the top frame left is the hook. */
typedef struct __blink_panic_hook_frame {
    int installed;
    __blink_panic_hook_record record;
    struct __blink_panic_hook_frame* below;
} __blink_panic_hook_frame;

/* §2.20 leaves open what a panic on a second thread does while the first runs the hook. The
   flag is per thread, so each thread falls back to the default report on its own panic in the
   hook. The record is read and written only under the lock, so a panic on one thread while
   another installs or removes the hook (a main that calls main on a task) sees the whole old
   record or the whole new one. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __blink_panic_hook_record __blink_panic_hook = {0};
    __blink_panic_hook_frame* __blink_panic_hook_top = NULL;
    __thread int __blink_in_panic_hook = 0;
    char __blink_panic_hook_lock = 0;
  #else
    extern __blink_panic_hook_record __blink_panic_hook;
    extern __blink_panic_hook_frame* __blink_panic_hook_top;
    extern __thread int __blink_in_panic_hook;
    extern char __blink_panic_hook_lock;
  #endif
#else
static __blink_panic_hook_record __blink_panic_hook = {0};
static __blink_panic_hook_frame* __blink_panic_hook_top = NULL;
static __thread int __blink_in_panic_hook = 0;
static char __blink_panic_hook_lock = 0;
#endif

/* A spin lock, not a mutex: it is held for a copy of the record and of the vector at its
   `with`, and nothing else. */
static inline void __blink_panic_hook_lock_take(void) {
    while (__atomic_test_and_set(&__blink_panic_hook_lock, __ATOMIC_ACQUIRE)) {}
}
static inline void __blink_panic_hook_lock_give(void) {
    __atomic_clear(&__blink_panic_hook_lock, __ATOMIC_RELEASE);
}

/* Make the top frame's record the hook, under the lock. */
static inline void __blink_panic_hook_publish(void) {
    int test_run = __blink_panic_hook.test_run;
    if (__blink_panic_hook_top != NULL) {
        __blink_panic_hook = __blink_panic_hook_top->record;
    } else {
        __blink_panic_hook_record none = {0};
        __blink_panic_hook = none;
    }
    __blink_panic_hook.test_run = test_run;
}

/* Install `record` for the body of a `with`. The cleanup of the `with` hands the frame to
   __blink_panic_hook_leave. */
static inline void __blink_panic_hook_install(__blink_panic_hook_frame* frame, __blink_panic_hook_record record) {
    frame->installed = 0;
    frame->below = NULL;
    __blink_panic_hook_lock_take();
    if (!__blink_panic_hook.test_run && __blink_panic_test_hook == NULL) {
        frame->record = record;
        frame->below = __blink_panic_hook_top;
        frame->installed = 1;
        __blink_panic_hook_top = frame;
        __blink_panic_hook_publish();
    }
    __blink_panic_hook_lock_give();
}

BLINK_RT_FN void __blink_panic_hook_enter_ev(__blink_panic_hook_frame* frame, __blink_panic_hook_ev_run ev_run, struct blink_closure_* hook, const void* ev_at_with, size_t ev_size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_panic_hook_enter_ev(__blink_panic_hook_frame* frame, __blink_panic_hook_ev_run ev_run, struct blink_closure_* hook, const void* ev_at_with, size_t ev_size) {
    __blink_panic_hook_record record = {
        .ev_run = ev_run, .hook = hook, .ev_at_with = ev_at_with, .ev_size = ev_size,
    };
    __blink_panic_hook_install(frame, record);
}
#endif

BLINK_RT_FN void __blink_panic_hook_leave_run(void* frame, int ok);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_panic_hook_leave_run(void* frame, int ok) {
    (void)ok;
    __blink_panic_hook_frame* f = (__blink_panic_hook_frame*)frame;
    if (!f->installed) return;
    f->installed = 0;
    __blink_panic_hook_lock_take();
    for (__blink_panic_hook_frame** at = &__blink_panic_hook_top; *at != NULL; at = &(*at)->below) {
        if (*at == f) {
            *at = f->below;
            break;
        }
    }
    __blink_panic_hook_publish();
    __blink_panic_hook_lock_give();
}
#endif

/* Every exit from the body of the `with` runs this, so a panic after it gets the default
   report. The cleanup stack holds the hook too, for a longjmp past the body, and the
   attribute cleanup pops it on every other way out, as a resource guard does. */
BLINK_RT_FN void __blink_panic_hook_leave(__blink_panic_hook_frame* frame);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_panic_hook_leave(__blink_panic_hook_frame* frame) {
    __blink_cleanup_pop((void*)frame);
    __blink_panic_hook_leave_run((void*)frame, 1);
}
#endif

BLINK_RT_FN void __blink_panic_hook_mark_test_run(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_panic_hook_mark_test_run(void) {
    __blink_panic_hook_lock_take();
    __blink_panic_hook.test_run = 1;
    __blink_panic_hook_lock_give();
}
#endif

/* Run the hook for a panic that nothing else takes: a draining cleanup, an armed
   assert_panics and the test runner each take theirs first, as __blink_panic_dispatch does.
   A panic inside the hook does not call it again. The hook is Never and its adapter ends in
   __builtin_unreachable, so a call to the adapter does not come back here. */
BLINK_RT_FN void __blink_panic_hook_run(const char* what, const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_panic_hook_run(const char* what, const char* file, int64_t line) {
    if (__blink_in_cleanup_drain || __blink_panic_armed || __blink_panic_test_hook != NULL) return;
    if (__blink_in_panic_hook) return;
    __blink_panic_hook_lock_take();
    __blink_panic_hook_record r = __blink_panic_hook;
    /* `ev_at_with` is on the stack of the `with`. Leave takes the lock before the body
       ends, so under the lock the copy reads a live frame. The copy is on this stack, which
       the collector scans for the whole hook; a pointer in TLS alone does not keep it. */
    max_align_t ev[r.ev_size / sizeof(max_align_t) + 1];
    if (r.hook != NULL) memcpy(ev, r.ev_at_with, r.ev_size);
    __blink_panic_hook_lock_give();
    if (r.hook == NULL) return;
    __blink_in_panic_hook = 1;
    r.ev_run(ev, r.hook, blink_str_format("%s", what ? what : ""), blink_str_format("%s", file ? file : ""), line);
}
#endif

/* The panic the compiler raises: its message, its file and its line, kept apart up to here so
   the runtime is what joins them. No source line is 0 or less, so such a line names a node the
   compiler built. The joined sentence is sized to fit, so the uncaught report prints a long
   message whole; an armed assert_panics and the test runner keep only what fits their buffers. */
BLINK_RT_FN void __blink_panic_dispatch_at(const char* what, const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_panic_dispatch_at(const char* what, const char* file, int64_t line) {
    __blink_current_arena = NULL;
    __blink_panic_hook_run(what, file, line);
    const char* place = line <= 0 ? blink_str_format("%s:<synthesized>", file)
                                  : blink_str_format("%s:%lld", file, (long long)line);
    const char* text = blink_str_format("panic: %s at %s", what, place);
    blink_request_note_panic(text, what, place);
    __blink_panic_dispatch(text);
}
#endif

BLINK_RT_FN int blink_str_eq(const char* a, const char* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_str_eq(const char* a, const char* b) {
    /* Most unequal pairs differ in length, which the header answers without
       reading the bytes. blink_str_len checks both headers, so a C string that
       reached Blink without a copy stops here as it would at .len(). */
    if (a == b) return 1;
    int64_t n = blink_str_len(a);
    if (n != blink_str_len(b)) return 0;
    return memcmp(a, b, (size_t)n) == 0;
}
#endif

BLINK_RT_FN int blink_str_cmp(const char* a, const char* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_str_cmp(const char* a, const char* b) {
    return strcmp(a, b);
}
#endif

/* Float equality and order as sections/03_types.md "Float Total Ordering" defines them:
   NaN equals NaN, NaN sorts greater than every other value, and -0.0 equals 0.0. IEEE 754
   answers the first two differently, so every Float comparison the compiler emits (the
   operators, a derived Eq or Ord, assert_eq, List.contains) calls these rather than C's
   own operators. The two agree: blink_float_cmp answers 0 for exactly the pairs
   blink_float_eq answers 1 for. Only `ieee_eq`, the IEEE 754 escape, is C's own `==`.
   `x != x` is the NaN test, which needs no math.h. It holds only while the compiler emits
   C without -ffast-math, which makes that test false and gives both helpers the IEEE
   answers again. */
BLINK_RT_FN int blink_float_eq(double a, double b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_float_eq(double a, double b) {
    if (a != a) { return b != b; }
    if (b != b) { return 0; }
    return a == b;
}
#endif

BLINK_RT_FN int blink_float_cmp(double a, double b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_float_cmp(double a, double b) {
    int a_nan = (a != a);
    int b_nan = (b != b);
    if (a_nan || b_nan) { return a_nan - b_nan; }
    if (a < b) { return -1; }
    if (a > b) { return 1; }
    return 0;
}
#endif

/* A Float's IEEE 754 binary64 bit pattern, sections/03_types.md "Float Bits". memcpy moves
   the bytes with no float load or arithmetic, either of which may quiet a signaling NaN, and
   the compiler folds it to one register move. static inline in every mode so an archive
   build makes no call either. */
static inline uint64_t blink_float_to_bits(double v) {
    uint64_t u;
    memcpy(&u, &v, sizeof u);
    return u;
}

static inline double blink_float_from_bits(uint64_t u) {
    double v;
    memcpy(&v, &u, sizeof v);
    return v;
}

static inline int blink_float_is_sign_negative(double v) {
    return (int)(blink_float_to_bits(v) >> 63);
}

/* A signed integer from the unsigned value of its width, bit for bit, sections/03_types.md
   3.2.3 "Bit patterns". The conversion is modular in every compiler the runtime builds with. */
static inline int64_t blink_int_from_bits(uint64_t u) { return (int64_t)u; }
static inline int32_t blink_i32_from_bits(uint32_t u) { return (int32_t)u; }
static inline int16_t blink_i16_from_bits(uint16_t u) { return (int16_t)u; }
static inline int8_t blink_i8_from_bits(uint8_t u) { return (int8_t)u; }

/* The F32 forms at binary32. A float is never widened to double on the way, since the
   conversion quiets a signaling NaN. */
static inline uint32_t blink_f32_to_bits(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof u);
    return u;
}

static inline float blink_f32_from_bits(uint32_t u) {
    float v;
    memcpy(&v, &u, sizeof v);
    return v;
}

static inline int blink_f32_is_sign_negative(float v) {
    return (int)(blink_f32_to_bits(v) >> 31);
}

/* The total order blink_float_eq and blink_float_cmp give a Float, at binary32. A double
   parameter would make each call widen its float. */
static inline int blink_f32_eq(float a, float b) {
    if (a != a) { return b != b; }
    if (b != b) { return 0; }
    return a == b;
}

static inline int blink_f32_cmp(float a, float b) {
    int a_nan = (a != a);
    int b_nan = (b != b);
    if (a_nan || b_nan) { return a_nan - b_nan; }
    if (a < b) { return -1; }
    if (a > b) { return 1; }
    return 0;
}

static inline int blink_f32_is_nan(float v) {
    return v != v;
}

BLINK_RT_FN int blink_str_contains(const char* s, const char* needle);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_str_contains(const char* s, const char* needle) {
    return strstr(s, needle) != NULL;
}
#endif

BLINK_RT_FN int blink_str_starts_with(const char* s, const char* prefix);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_str_starts_with(const char* s, const char* prefix) {
    size_t plen = strlen(prefix);
    return strncmp(s, prefix, plen) == 0;
}
#endif

BLINK_RT_FN int blink_str_ends_with(const char* s, const char* suffix);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_str_ends_with(const char* s, const char* suffix) {
    size_t slen = (size_t)blink_str_len(s);
    size_t sufflen = (size_t)blink_str_len(suffix);
    if (sufflen > slen) return 0;
    return memcmp(s + slen - sufflen, suffix, sufflen) == 0;
}
#endif

BLINK_RT_FN int64_t blink_str_index_of(const char* s, const char* needle);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_str_index_of(const char* s, const char* needle) {
    if (!s || !needle) return -1;
    const char* found = strstr(s, needle);
    if (!found) return -1;
    return (int64_t)(found - s);
}
#endif

/* The byte index in `s` of the first `needle` at or after byte `from`, or -1. The caller
   must know that from <= strlen(s). Checking it here would scan the first `from` bytes,
   and that scan is the cost a search from an offset is for avoiding. */
BLINK_RT_FN int64_t blink_str_index_of_from(const char* s, const char* needle, int64_t from);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_str_index_of_from(const char* s, const char* needle, int64_t from) {
    if (!s || !needle) return -1;
    if (from < 0) from = 0;
    const char* found = strstr(s + from, needle);
    if (!found) return -1;
    return (int64_t)(found - s);
}
#endif

#define BLINK_UTF8_IS_CONT(b) ((((unsigned char)(b)) & 0xC0) == 0x80)

/* Panics for a byte offset `off` that falls inside a codepoint. The message names the
   codepoint the offset cuts and the bytes it spans, so the caller can see which unit
   it mixed up. A NULL file is a caller with no Blink site to name, so the fault is fatal. */
BLINK_RT_FN void blink_str_cut_panic_at(const char* method, const char* bound, const char* s, int64_t off, int64_t len,
                                        const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_str_cut_panic_at(const char* method, const char* bound, const char* s, int64_t off, int64_t len,
                                        const char* file, int64_t line) {
    int64_t lead = off;
    while (lead > 0 && off - lead < 3 && BLINK_UTF8_IS_CONT(s[lead])) lead--;
    int64_t next = lead;
    int32_t cp = 0xFFFD;
    if (!blink_str_next_char(s, &next, &cp)) next = lead + 1;
    if (file) {
        __blink_panic_dispatchf_at(file, line, "Str.%s %s=%lld is inside a codepoint: cuts U+%04X at bytes %lld..%lld, length %lld",
                                   method, bound, (long long)off, (unsigned)cp, (long long)lead, (long long)next, (long long)len);
    }
    char msg[160];
    snprintf(msg, sizeof msg, "blink: Str.%s %s=%lld is inside a codepoint: cuts U+%04X at bytes %lld..%lld byte_len=%lld",
             method, bound, (long long)off, (unsigned)cp, (long long)lead, (long long)next, (long long)len);
    __blink_fatal(msg);
}
#endif

BLINK_RT_FN void blink_str_cut_panic(const char* method, const char* bound, const char* s, int64_t off, int64_t len);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_str_cut_panic(const char* method, const char* bound, const char* s, int64_t off, int64_t len) {
    blink_str_cut_panic_at(method, bound, s, off, len, NULL, 0);
}
#endif

/* The out-of-range rule clamps first; a cut inside a codepoint is never clamped,
   because any result would be invalid UTF-8 or a silent move of the caller's offset. */
BLINK_RT_FN const char* blink_str_byte_slice_at(const char* s, int64_t start, int64_t end, const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_byte_slice_at(const char* s, int64_t start, int64_t end, const char* file, int64_t line) {
    int64_t slen = blink_str_len(s);
    if (start < 0) start = 0;
    if (end > slen) end = slen;
    if (start >= end) return BLINK_STR_EMPTY;
    if (BLINK_UTF8_IS_CONT(s[start])) blink_str_cut_panic_at("byte_slice", "start", s, start, slen, file, line);
    if (BLINK_UTF8_IS_CONT(s[end])) blink_str_cut_panic_at("byte_slice", "end", s, end, slen, file, line);
    int64_t rlen = end - start;
    char* buf = blink_str_alloc(rlen);
    memcpy(buf, s + start, (size_t)rlen);
    blink_str_count_and_set_cps(buf);
    return buf;
}
#endif

BLINK_RT_FN const char* blink_str_byte_slice(const char* s, int64_t start, int64_t end);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_byte_slice(const char* s, int64_t start, int64_t end) {
    return blink_str_byte_slice_at(s, start, end, NULL, 0);
}
#endif

/* -1 means not found. A `from` inside a codepoint panics rather than giving -1, so
   "not found" never also means "bad offset". */
BLINK_RT_FN int64_t blink_str_byte_index_of(const char* s, const char* needle, int64_t from);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_str_byte_index_of(const char* s, const char* needle, int64_t from) {
    int64_t slen = blink_str_len(s);
    if (from < 0) from = 0;
    if (from > slen) return -1;
    if (BLINK_UTF8_IS_CONT(s[from])) blink_str_cut_panic("byte_index_of", "from", s, from, slen);
    return blink_str_index_of_from(s, needle, from);
}
#endif

/* ── Codepoint indexing ─────────────────────────────────────────────────
   len, char_at, substring and index_of count in codepoints. When the
   recorded count equals the byte length the text is ASCII, so a codepoint
   index is a byte offset and no walk is needed. */

/* The byte offset of codepoint `cp` in s, walking from byte `from` which
   is at codepoint `from_cp`. cp past the end gives the byte length. */
static inline int64_t blink_str_cp_offset(const char* s, int64_t n, int64_t from, int64_t from_cp, int64_t cp) {
    int64_t i = from;
    int64_t k = from_cp;
    while (i < n) {
        if (!BLINK_UTF8_IS_CONT(s[i])) {
            if (k == cp) return i;
            k++;
        }
        i++;
    }
    return n;
}

BLINK_RT_FN const char* blink_str_cp_substring(const char* s, int64_t start, int64_t end);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_str_cp_substring(const char* s, int64_t start, int64_t end) {
    int64_t n = blink_str_len(s);
    int64_t cps = blink_str_cp_len(s);
    if (start < 0) start = 0;
    if (end > cps) end = cps;
    if (start >= end) return BLINK_STR_EMPTY;
    int64_t bs = start;
    int64_t be = end;
    if (cps != n) {
        bs = blink_str_cp_offset(s, n, 0, 0, start);
        be = blink_str_cp_offset(s, n, bs, start, end);
    }
    char* buf = blink_str_alloc(be - bs);
    memcpy(buf, s + bs, (size_t)(be - bs));
    blink_str_set_cps(buf, end - start);
    return buf;
}
#endif

/* The codepoint at codepoint index i, or -1 out of bounds. */
BLINK_RT_FN int64_t blink_str_cp_char_at(const char* s, int64_t i);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_str_cp_char_at(const char* s, int64_t i) {
    int64_t n = blink_str_len(s);
    int64_t cps = blink_str_cp_len(s);
    if (i < 0 || i >= cps) return -1;
    if (cps == n) return (int64_t)(unsigned char)s[i];
    int64_t at = blink_str_cp_offset(s, n, 0, 0, i);
    int32_t cp = 0xFFFD;
    if (!blink_str_next_char(s, &at, &cp)) return 0xFFFD;
    return (int64_t)cp;
}
#endif

/* The codepoint index of the first needle, or -1. */
BLINK_RT_FN int64_t blink_str_cp_index_of(const char* s, const char* needle);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_str_cp_index_of(const char* s, const char* needle) {
    int64_t at = blink_str_index_of(s, needle);
    if (at <= 0) return at;
    if (blink_str_cp_len(s) == blink_str_len(s)) return at;
    return blink_str_count_cps(s, at);
}
#endif

/* ── File I/O ───────────────────────────────────────────────────────── */

/* The raw fs calls std.fs_ops binds. Each returns errno (0 on success) and hands a value
   back through an `out` the caller owns, so a Blink Result[T, FsError] wrapper can turn a
   failure into Err with no C state left between calls. */
BLINK_RT_FN int64_t blink_read_file(const char* path, blink_list* out);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_read_file(const char* path, blink_list* out) {
    int w = blink_foreign_wait_enter();
    int fd;
    do { fd = open(path, O_RDONLY | O_CLOEXEC); } while (fd < 0 && errno == EINTR);
    if (fd < 0) { int e = errno; blink_foreign_wait_exit(w); return (int64_t)e; }
    struct stat st;
    if (fstat(fd, &st) != 0) {
        int e = errno;
        close(fd);
        blink_foreign_wait_exit(w);
        return (int64_t)e;
    }
    if (S_ISDIR(st.st_mode)) {
        close(fd);
        blink_foreign_wait_exit(w);
        return (int64_t)EISDIR;
    }
    /* st_size is a size hint only: a pipe, a /proc file or a file that changes reports a wrong
       one, so the read runs to end of file. The extra byte lets a read see end of file with no
       regrow. */
    int64_t cap = 4096;
    if (S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size < ((int64_t)1 << 30)) cap = (int64_t)st.st_size + 1;
    char* buf = blink_str_alloc(cap);
    int64_t got = 0;
    for (;;) {
        if (got == cap) {
            int64_t ncap = cap * 2;
            char* nbuf = blink_str_alloc(ncap);
            memcpy(nbuf, buf, (size_t)got);
            buf = nbuf;
            cap = ncap;
        }
        ssize_t n = read(fd, buf + got, (size_t)(cap - got));
        if (n < 0) {
            if (errno == EINTR) continue;
            int e = errno;
            close(fd);
            blink_foreign_wait_exit(w);
            return (int64_t)e;
        }
        if (n == 0) break;
        got += n;
    }
    close(fd);
    blink_foreign_wait_exit(w);
    /* A NUL byte ends a Str. */
    const char* nul = got > 0 ? (const char*)memchr(buf, 0, (size_t)got) : NULL;
    blink_str_shrink(buf, nul ? (int64_t)(nul - buf) : got);
    blink_str_count_and_set_cps(buf);
    blink_list_push(out, (void*)buf);
    return 0;
}
#endif

BLINK_RT_FN int64_t blink_write_file(const char* path, const char* content);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_UNUSED static int64_t blink_write_file_blocking(const char* path, const char* content) {
    FILE* f = fopen(path, "wb");
    if (!f) return (int64_t)errno;
    size_t len = strlen(content);
    size_t wrote = fwrite(content, 1, len, f);
    if (wrote != len) {
        int e = errno;
        fclose(f);
        return (int64_t)(e != 0 ? e : EIO);
    }
    if (fclose(f) != 0) return (int64_t)errno;
    return 0;
}

BLINK_RT_FN int64_t blink_write_file(const char* path, const char* content) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_write_file_blocking(path, content);
    blink_foreign_wait_exit(w);
    return r;
}
#endif

#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    int blink_g_argc = 0;
    const char** blink_g_argv = NULL;
  #else
    extern int blink_g_argc;
    extern const char** blink_g_argv;
  #endif
#else
BLINK_UNUSED static int blink_g_argc = 0;
BLINK_UNUSED static const char** blink_g_argv = NULL;
#endif

BLINK_RT_FN blink_list* blink_env_args(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_env_args(void) {
    blink_list* args = blink_list_new();
    for (int i = 0; i < blink_g_argc; i++) {
        blink_list_push(args, (void*)blink_str_from_cstr_gc(blink_g_argv[i]));
    }
    return args;
}
#endif

BLINK_RT_FN int64_t blink_list_dir(const char* path, blink_list* out);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_UNUSED static int64_t blink_list_dir_blocking(const char* path, blink_list* out) {
    DIR* d = opendir(path);
    if (!d) return (int64_t)errno;
    struct dirent* entry;
    while ((entry = readdir(d)) != NULL) {
        if (entry->d_name[0] == '.' && (entry->d_name[1] == '\0' ||
            (entry->d_name[1] == '.' && entry->d_name[2] == '\0'))) continue;
        blink_list_push(out, (void*)blink_str_from_cstr_gc(entry->d_name));
    }
    closedir(d);
    return 0;
}

BLINK_RT_FN int64_t blink_list_dir(const char* path, blink_list* out) {
    int w = blink_foreign_wait_enter();
    int64_t r = blink_list_dir_blocking(path, out);
    blink_foreign_wait_exit(w);
    return r;
}
#endif

/* fs.stat: one stat(2). On success it appends kind, size and mtime_ns to `out` as three
   little-endian int64 values, so the caller owns the fields and no C state outlives the call.
   kind is 0 File, 1 Dir, 2 Other: the FileKind variant order. Returns errno, 0 on success. */
BLINK_RT_FN int64_t blink_fs_stat(const char* path, blink_bytes* out);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_fs_stat(const char* path, blink_bytes* out) {
    struct stat st;
    int w = blink_foreign_wait_enter();
    int err = stat(path, &st) != 0 ? errno : 0;
    blink_foreign_wait_exit(w);
    if (err != 0) return (int64_t)err;
    int64_t kind = S_ISREG(st.st_mode) ? 0 : (S_ISDIR(st.st_mode) ? 1 : 2);
#ifdef __APPLE__
    int64_t mtime_ns = (int64_t)st.st_mtimespec.tv_sec * 1000000000 + (int64_t)st.st_mtimespec.tv_nsec;
#else
    int64_t mtime_ns = (int64_t)st.st_mtim.tv_sec * 1000000000 + (int64_t)st.st_mtim.tv_nsec;
#endif
    blink_bytes_write_i64_le(out, kind);
    blink_bytes_write_i64_le(out, (int64_t)st.st_size);
    blink_bytes_write_i64_le(out, mtime_ns);
    return 0;
}
#endif

/* ── Process info ───────────────────────────────────────────────────── */

/* The running executable, absolute, with every symlink resolved; "" when the host does not
   say. Asked of the OS in process: argv[0] can name anything, and `readlink -f` is missing
   on macOS before 12.3. */
BLINK_RT_FN const char* blink_exe_path(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_exe_path(void) {
#if defined(__APPLE__)
    uint32_t n = 0;
    _NSGetExecutablePath(NULL, &n);
    char* raw = (char*)malloc(n);
    if (!raw) return BLINK_STR_EMPTY;
    if (_NSGetExecutablePath(raw, &n) != 0) {
        free(raw);
        return BLINK_STR_EMPTY;
    }
    char* real = realpath(raw, NULL);
    free(raw);
    if (!real) return BLINK_STR_EMPTY;
    const char* s = blink_str_from_cstr_gc(real);
    free(real);
    return s;
#elif defined(__linux__)
    /* The kernel resolves this link itself, so it needs no realpath. */
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf);
    if (n <= 0 || n >= (ssize_t)sizeof buf) return BLINK_STR_EMPTY;
    buf[n] = '\0';
    return blink_str_from_cstr_gc(buf);
#else
    return BLINK_STR_EMPTY;
#endif
}
#endif

BLINK_RT_FN void blink_exit(int64_t code);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_exit(int64_t code) { exit((int)code); }
#endif

/* ── Type helpers ───────────────────────────────────────────────────── */

typedef struct {
    const char* message;
    const char* source_type;
    const char* target_type;
} blink_ConversionError;

struct blink_closure_;
typedef struct blink_closure_ blink_closure;
struct blink_promote_ctx;
typedef blink_closure* (*blink_closure_promoter_fn)(struct blink_promote_ctx*, blink_closure*);

/* How arena promotion moves one capture word. cell_size > 0: the word is the
   address of a `let mut` cell of that size, and fill (or a byte copy when
   NULL) writes its promoted contents. cell_size == 0: the word is the value
   or its box, and walk answers the promoted word (the word itself when NULL,
   for a kind that holds no arena memory). BLINK_CAPTURE_REFUSED: no walker
   exists for the capture's type, and promoting it is a panic that names it. */
#define BLINK_CAPTURE_REFUSED ((int64_t)-1)
typedef struct {
    const char* name;
    int64_t cell_size;
    void* (*walk)(void* word, struct blink_promote_ctx* ctx);
    void (*fill)(void* dst, const void* src, struct blink_promote_ctx* ctx);
} blink_capture_desc;

struct blink_closure_ {
    void* fn_ptr;
    void** captures;
    int64_t capture_count;
    const blink_capture_desc* capture_descs;
    blink_closure_promoter_fn promoter;
};

BLINK_RT_FN blink_closure* blink_closure_new_typed(void* fn_ptr, void** captures, const blink_capture_desc* capture_descs, int64_t capture_count, blink_closure_promoter_fn promoter);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_closure* blink_closure_new_typed(void* fn_ptr, void** captures, const blink_capture_desc* capture_descs, int64_t capture_count, blink_closure_promoter_fn promoter) {
    blink_closure* c = (blink_closure*)blink_alloc(sizeof(blink_closure));
    c->fn_ptr = fn_ptr;
    c->captures = captures;
    c->capture_count = capture_count;
    c->capture_descs = capture_descs;
    c->promoter = promoter;
    return c;
}
#endif

BLINK_RT_FN void* blink_closure_get_fn(const blink_closure* c);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_closure_get_fn(const blink_closure* c) {
    return c->fn_ptr;
}
#endif

BLINK_RT_FN void* blink_closure_get_capture(const blink_closure* c, int64_t index);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_closure_get_capture(const blink_closure* c, int64_t index) {
    if (index < 0 || index >= c->capture_count) {
        fprintf(stderr, "blink: closure capture index out of bounds: %lld\n", (long long)index);
        exit(1);
    }
    return c->captures[index];
}
#endif

/* ── Arena promotion (§5.2.1) ────────────────────────────────────────
 *
 * A generated walker blink_promote_<Type>(value, ctx) copies a value out
 * of a dying arena. Every allocation it makes names ctx->target: the outer
 * arena, or the GC heap when the target is NULL. It never touches
 * __blink_current_arena, so a walk that panics leaves no state behind.
 * Shell copies keep cap, slot order and kops, so a map or set needs no rehash.
 */

BLINK_RT_FN blink_list* blink_list_copy_shell(blink_promote_ctx* ctx, const blink_list* l);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_list_copy_shell(blink_promote_ctx* ctx, const blink_list* l) {
    if (!l) return NULL;
    blink_list* out = (blink_list*)blink_promote_ctx_alloc(ctx, sizeof(blink_list));
    out->owner = ctx->target;
    out->len = l->len;
    out->cap = l->cap;
    out->items = (void**)blink_promote_ctx_alloc(ctx, (int64_t)(sizeof(void*) * (size_t)(l->cap > 0 ? l->cap : 1)));
    if (l->len > 0) memcpy(out->items, l->items, sizeof(void*) * (size_t)l->len);
    return out;
}
#endif

/* The shell copy of a list built by blink_list_new_atomic: its slots hold no
   pointer, so the copy's storage stays unscanned too. */
BLINK_RT_FN blink_list* blink_list_copy_shell_atomic(blink_promote_ctx* ctx, const blink_list* l);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_list_copy_shell_atomic(blink_promote_ctx* ctx, const blink_list* l) {
    if (!l) return NULL;
    blink_list* out = (blink_list*)blink_promote_ctx_alloc(ctx, sizeof(blink_list));
    out->owner = ctx->target;
    out->len = l->len;
    out->cap = l->cap;
    out->items = (void**)blink_promote_ctx_alloc_atomic(ctx, (int64_t)(sizeof(void*) * (size_t)(l->cap > 0 ? l->cap : 1)));
    if (l->len > 0) memcpy(out->items, l->items, sizeof(void*) * (size_t)l->len);
    return out;
}
#endif

BLINK_RT_FN blink_map* blink_map_copy_shell(blink_promote_ctx* ctx, const blink_map* m);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_map* blink_map_copy_shell(blink_promote_ctx* ctx, const blink_map* m) {
    if (!m) return NULL;
    blink_map* out = (blink_map*)blink_promote_ctx_alloc(ctx, sizeof(blink_map));
    out->owner = ctx->target;
    size_t stride = blink_kops_stride(m->kops);
    out->len = m->len;
    out->used = m->used;
    out->cap = m->cap;
    out->kops = m->kops;
    out->keys = blink_promote_ctx_alloc(ctx, (int64_t)(stride * (size_t)m->cap));
    out->values = (void**)blink_promote_ctx_alloc(ctx, (int64_t)(sizeof(void*) * (size_t)m->cap));
    out->states = (uint8_t*)blink_promote_ctx_alloc_atomic(ctx, (int64_t)(sizeof(uint8_t) * (size_t)m->cap));
    memcpy(out->keys, m->keys, stride * (size_t)m->cap);
    memcpy(out->values, m->values, sizeof(void*) * (size_t)m->cap);
    memcpy(out->states, m->states, (size_t)m->cap);
    return out;
}
#endif

BLINK_RT_FN int64_t blink_map_slot_count(const blink_map* m);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_map_slot_count(const blink_map* m) {
    return m ? m->cap : 0;
}
#endif

BLINK_RT_FN int64_t blink_map_slot_live(const blink_map* m, int64_t i);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_map_slot_live(const blink_map* m, int64_t i) {
    return m->states[i] == 1;
}
#endif

BLINK_RT_FN void* blink_map_slot_value(const blink_map* m, int64_t i);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_map_slot_value(const blink_map* m, int64_t i) {
    return m->values[i];
}
#endif

BLINK_RT_FN void blink_map_slot_set_value(blink_map* m, int64_t i, void* v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_map_slot_set_value(blink_map* m, int64_t i, void* v) {
    m->values[i] = v;
}
#endif

/* A pointer-slot key: the word stored in the slot (a Str, or a boxed K). */
BLINK_RT_FN void* blink_map_slot_key_word(const blink_map* m, int64_t i);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_map_slot_key_word(const blink_map* m, int64_t i) {
    return ((void**)m->keys)[i];
}
#endif

BLINK_RT_FN void blink_map_slot_set_key_word(blink_map* m, int64_t i, void* w);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_map_slot_set_key_word(blink_map* m, int64_t i, void* w) {
    ((void**)m->keys)[i] = w;
}
#endif

/* An inline key: the address of the key bytes in the slot. */
BLINK_RT_FN void* blink_map_slot_key_addr(blink_map* m, int64_t i);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_map_slot_key_addr(blink_map* m, int64_t i) {
    return (void*)((char*)m->keys + (size_t)i * m->kops->key_size);
}
#endif

BLINK_RT_FN blink_set* blink_set_copy_shell(blink_promote_ctx* ctx, const blink_set* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_set* blink_set_copy_shell(blink_promote_ctx* ctx, const blink_set* s) {
    if (!s) return NULL;
    blink_set* out = (blink_set*)blink_promote_ctx_alloc(ctx, sizeof(blink_set));
    out->owner = ctx->target;
    size_t stride = blink_kops_stride(s->kops);
    out->len = s->len;
    out->used = s->used;
    out->cap = s->cap;
    out->kops = s->kops;
    out->items = blink_promote_ctx_alloc(ctx, (int64_t)(stride * (size_t)s->cap));
    out->states = (uint8_t*)blink_promote_ctx_alloc_atomic(ctx, (int64_t)(sizeof(uint8_t) * (size_t)s->cap));
    memcpy(out->items, s->items, stride * (size_t)s->cap);
    memcpy(out->states, s->states, (size_t)s->cap);
    return out;
}
#endif

BLINK_RT_FN int64_t blink_set_slot_count(const blink_set* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_set_slot_count(const blink_set* s) {
    return s ? s->cap : 0;
}
#endif

BLINK_RT_FN int64_t blink_set_slot_live(const blink_set* s, int64_t i);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_set_slot_live(const blink_set* s, int64_t i) {
    return s->states[i] == 1;
}
#endif

BLINK_RT_FN void* blink_set_slot_item_word(const blink_set* s, int64_t i);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_set_slot_item_word(const blink_set* s, int64_t i) {
    return ((void**)s->items)[i];
}
#endif

BLINK_RT_FN void blink_set_slot_set_item_word(blink_set* s, int64_t i, void* w);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_set_slot_set_item_word(blink_set* s, int64_t i, void* w) {
    ((void**)s->items)[i] = w;
}
#endif

BLINK_RT_FN void* blink_set_slot_item_addr(blink_set* s, int64_t i);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_set_slot_item_addr(blink_set* s, int64_t i) {
    return (void*)((char*)s->items + (size_t)i * s->kops->key_size);
}
#endif

BLINK_RT_FN blink_bytes* blink_bytes_copy_shell(blink_promote_ctx* ctx, const blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_bytes_copy_shell(blink_promote_ctx* ctx, const blink_bytes* b) {
    if (!b) return NULL;
    blink_bytes* out = (blink_bytes*)blink_promote_ctx_alloc(ctx, sizeof(blink_bytes));
    out->owner = ctx->target;
    /* The names that shared the source share the promoted header. A caller that lent the
       source gives back that one, so the copy must not count on it. */
    out->shared = b->shared || b->lent > 0;
    out->pins = 0;
    out->lent = 0;
    out->len = b->len;
    out->cap = b->cap;
    out->data = (uint8_t*)blink_promote_ctx_alloc_atomic(ctx, (int64_t)(b->cap > 0 ? b->cap : 1));
    if (b->len > 0) memcpy(out->data, b->data, (size_t)b->len);
    return out;
}
#endif

BLINK_RT_FN blink_sb* blink_sb_copy_shell(blink_promote_ctx* ctx, const blink_sb* sb);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_sb* blink_sb_copy_shell(blink_promote_ctx* ctx, const blink_sb* sb) {
    if (!sb) return NULL;
    blink_sb* out = (blink_sb*)blink_promote_ctx_alloc(ctx, sizeof(blink_sb));
    out->owner = ctx->target;
    out->len = sb->len;
    out->cap = sb->cap;
    out->data = (char*)blink_promote_ctx_alloc_atomic(ctx, (int64_t)(sb->cap > 0 ? sb->cap : 1));
    memcpy(out->data, sb->data, (size_t)sb->len + 1);
    return out;
}
#endif

/* TemplateValue as lib/std/traits.bl declares it. It is runtime-owned (src/layout.bl), so
 * codegen spells it as this name and skips its own typedef; the shape, tag values and
 * member names here must match what it would emit. The tags are the BLINK_TPL_* values. */
#ifndef BLINK_TD_blink_TemplateValue
#define BLINK_TD_blink_TemplateValue
typedef struct blink_TemplateValue {
    int32_t tag;
    union {
        struct { int64_t _0; } Int;
        struct { double _0; } Float;
        struct { int _0; } Bool;
        struct { const char* _0; } Str;
        struct { blink_bytes* _0; } Bytes;
    } data;
} blink_TemplateValue;
#endif
#ifndef blink_TemplateValue_Int_TAG
#define blink_TemplateValue_Int_TAG BLINK_TPL_INT
#endif
#ifndef blink_TemplateValue_Float_TAG
#define blink_TemplateValue_Float_TAG BLINK_TPL_FLOAT
#endif
#ifndef blink_TemplateValue_Bool_TAG
#define blink_TemplateValue_Bool_TAG BLINK_TPL_BOOL
#endif
#ifndef blink_TemplateValue_Str_TAG
#define blink_TemplateValue_Str_TAG BLINK_TPL_STR
#endif
#ifndef blink_TemplateValue_Bytes_TAG
#define blink_TemplateValue_Bytes_TAG BLINK_TPL_BYTES
#endif
#ifndef blink_TemplateValue_Null_TAG
#define blink_TemplateValue_Null_TAG BLINK_TPL_NULL
#endif

/* A template holds its Bytes as a second name: a later write through the source name, or
 * through the Bytes a handler read, copies first and cannot change what the template holds. */
BLINK_RT_FN blink_template* blink_template_push_bytes(blink_template* t, blink_bytes* v);
BLINK_RT_FN blink_template* blink_template_push_null(blink_template* t);
BLINK_RT_FN blink_list* blink_template_values(const blink_template* t);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_template* blink_template_push_bytes(blink_template* t, blink_bytes* v) {
    blink_template_push_value(t, (void*)blink_bytes_share(v), BLINK_TPL_BYTES);
    return t;
}
BLINK_RT_FN blink_template* blink_template_push_null(blink_template* t) {
    blink_template_push_value(t, NULL, BLINK_TPL_NULL);
    return t;
}
BLINK_RT_FN blink_list* blink_template_values(const blink_template* t) {
    blink_list* out = blink_list_new();
    for (int64_t i = 0; t->values && i < t->values->len; i++) {
        void* word = t->values->items[i];
        blink_TemplateValue* v = (blink_TemplateValue*)blink_alloc(sizeof(blink_TemplateValue));
        v->tag = (int32_t)(intptr_t)t->types->items[i];
        switch (v->tag) {
        case BLINK_TPL_INT: v->data.Int._0 = (int64_t)(intptr_t)word; break;
        case BLINK_TPL_FLOAT: memcpy(&v->data.Float._0, &word, sizeof(double)); break;
        case BLINK_TPL_BOOL: v->data.Bool._0 = (int)(intptr_t)word; break;
        case BLINK_TPL_STR: v->data.Str._0 = (const char*)word; break;
        case BLINK_TPL_BYTES: v->data.Bytes._0 = blink_bytes_share((blink_bytes*)word); break;
        default: break;
        }
        blink_list_push(out, v);
    }
    return out;
}
#endif

/* A template's parts and its Str values are strings that may have been built in
   the dying arena: Raw() folds a runtime Str into a part. The tag list says which
   value words are strings; the others are the value itself. */
BLINK_RT_FN blink_template* blink_template_promote(blink_promote_ctx* ctx, const blink_template* t);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_template* blink_template_promote(blink_promote_ctx* ctx, const blink_template* t) {
    if (!t) return NULL;
    blink_template* out = (blink_template*)blink_promote_ctx_alloc(ctx, sizeof(blink_template));
    out->count = t->count;
    out->parts = blink_list_copy_shell(ctx, t->parts);
    for (int64_t i = 0; out->parts && i < out->parts->len; i++) {
        out->parts->items[i] = (void*)blink_promote_str(ctx, (const char*)out->parts->items[i]);
    }
    out->values = blink_list_copy_shell(ctx, t->values);
    out->types = blink_list_copy_shell(ctx, t->types);
    for (int64_t i = 0; out->values && i < out->values->len; i++) {
        int64_t tag = (int64_t)(intptr_t)out->types->items[i];
        if (tag == BLINK_TPL_STR) {
            out->values->items[i] = (void*)blink_promote_str(ctx, (const char*)out->values->items[i]);
        } else if (tag == BLINK_TPL_BYTES) {
            out->values->items[i] = (void*)blink_bytes_copy_shell(ctx, (const blink_bytes*)out->values->items[i]);
        }
    }
    return out;
}
#endif

/* A closure record made outside the closing arenas is kept, with whatever it
   captured: those captures were made where it was. One made inside is copied
   once, with its capture array, and each capture moves as its descriptor
   says. The record is registered before its captures are walked, so a closure
   that reaches itself through a cell gets its own copy back. */
BLINK_RT_FN void blink_trace_arena_capture(const char* op, int64_t slot, const char* name);
BLINK_RT_FN blink_closure* blink_closure_promote(blink_promote_ctx* ctx, blink_closure* c);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_closure* blink_closure_promote(blink_promote_ctx* ctx, blink_closure* c) {
    if (c == NULL || !blink_promote_is_dying(ctx, c)) return c;
    blink_closure* done = (blink_closure*)blink_promote_fwd_find(ctx, c);
    if (done != NULL) return done;
    blink_closure* out = (blink_closure*)blink_promote_ctx_alloc(ctx, sizeof(blink_closure));
    *out = *c;
    blink_promote_fwd_add(ctx, c, out);
    if (c->capture_count == 0) return out;
    if (c->capture_descs == NULL) {
        __blink_panic_dispatch("internal error: arena promotion reached a capturing closure with no capture descriptors");
    }
    out->captures = (void**)blink_promote_ctx_alloc(ctx, (int64_t)(sizeof(void*) * (size_t)c->capture_count));
    for (int64_t i = 0; i < c->capture_count; i++) {
        const blink_capture_desc* d = &c->capture_descs[i];
        void* w = c->captures[i];
        if (d->cell_size == BLINK_CAPTURE_REFUSED) {
            blink_trace_arena_capture("refused", i, d->name);
            __blink_panic_dispatchf("arena promotion cannot copy capture `%s` of a closure leaving `with arena`: no promotion exists for its type", d->name);
        }
        blink_trace_arena_capture(d->cell_size > 0 ? "cell" : d->walk != NULL ? "walk" : "word", i, d->name);
        if (d->cell_size > 0) out->captures[i] = blink_promote_cell(ctx, w, d->cell_size, d->fill);
        else out->captures[i] = d->walk != NULL ? d->walk(w, ctx) : w;
    }
    return out;
}
#endif

/* A forward goes to the handler in force where a handler value is installed, not where it
   was built (§4.7.1). So a handler value leaves NULL each slot it does not write, and word 0
   of each operation's closure, the handler that operation forwards to. Each install fills a
   copy from `outer`, the handler in force at the install: an unwritten slot takes the outer
   slot and its userdata word, and each closure is copied with word 0 set to `outer`. The
   value itself stays as built, so one value installed in two places forwards to two
   handlers. A vtable is n slot pointers and then their n userdata words; a slot with no
   userdata word is the effect's own default body, which forwards nowhere. A value with
   nothing to fill, such as a default vtable, is installed as it is. */
BLINK_RT_FN void* blink_handler_fill(void* h, void* outer, int64_t size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_handler_fill(void* h, void* outer, int64_t size) {
    void** in = (void**)h;
    void** up = (void**)outer;
    int64_t n = size / (int64_t)(2 * sizeof(void*));
    int64_t i = 0;
    while (i < n && in[i] != NULL && in[n + i] == NULL) i++;
    if (i == n) return h;
    void** out = (void**)blink_alloc(size);
    memcpy(out, in, (size_t)size);
    for (i = 0; i < n; i++) {
        if (out[i] == NULL) {
            out[i] = up != NULL ? up[i] : NULL;
            out[n + i] = up != NULL ? up[n + i] : NULL;
        } else if (out[n + i] != NULL) {
            blink_closure* c = (blink_closure*)out[n + i];
            blink_closure* cc = (blink_closure*)blink_alloc(sizeof(blink_closure));
            *cc = *c;
            cc->captures = (void**)blink_alloc((int64_t)(sizeof(void*) * (size_t)c->capture_count));
            memcpy(cc->captures, c->captures, sizeof(void*) * (size_t)c->capture_count);
            cc->captures[0] = outer;
            out[n + i] = cc;
        }
    }
    return out;
}
#endif

/* ── Effect handler vtables ──────────────────────────────────────────
 *
 * Each built-in effect (IO, FS, Net, DB, Crypto, Rand, Time, Env,
 * Process) gets a vtable struct whose slots correspond to the effect's
 * operations as defined in sections/04_effects.md §4.3.
 *
 * Dispatch is via evidence passing: effectful functions receive
 * blink_ev* as a hidden first parameter so handlers can swap
 * implementations (testing, sandboxing, DI). Codegen resolves each
 * operation call through that evidence struct's vtable pointers.
 */

/* ── IO ─────────────────────────────────────────────────────────────── */
/* read_line answers Option[Str]; the guard is the one the compiler emits for that type, so
 * the program's own typedef of it is skipped. */
#ifndef BLINK_TD_blink_Option_str
#define BLINK_TD_blink_Option_str
typedef struct { int tag; const char* value; } blink_Option_str;
#endif

typedef struct {
    void  (*print)(void* __self, const char* msg);
    void  (*print_no_nl)(void* __self, const char* msg);
    void  (*log)(void* __self, const char* msg);
    void  (*eprint)(void* __self, const char* msg);
    void  (*eprint_no_nl)(void* __self, const char* msg);
    blink_bytes*     (*read_bytes)(void* __self, int64_t n);
    blink_Option_str (*read_line)(void* __self);
    const char*      (*read_all)(void* __self);
    void  (*print_raw)(void* __self, const char* s);
    void  (*print_raw_bytes)(void* __self, blink_bytes* b);
    void  (*eprint_raw)(void* __self, const char* s);
    /* One userdata word per op, passed back as the op's first argument. A
     * handler expression stores in it the closure object of each op it
     * defines: the handler it forwards to, filled in at install by
     * blink_handler_fill, then the op's captures. Per op so that an op a
     * partial handler omits, which the install fills from the outer
     * handler, keeps reading the outer handler's word. The words are LAST
     * so the positional `_default` initializers below stay aligned and
     * leave them NULL, which the default bodies never read. User-effect
     * vtables carry the same words. */
    void* __userdata_print;
    void* __userdata_print_no_nl;
    void* __userdata_log;
    void* __userdata_eprint;
    void* __userdata_eprint_no_nl;
    void* __userdata_read_bytes;
    void* __userdata_read_line;
    void* __userdata_read_all;
    void* __userdata_print_raw;
    void* __userdata_print_raw_bytes;
    void* __userdata_eprint_raw;
} blink_io_vtable;

/* A handler value is a heap vtable, and so is each copy an install fills, so a closure tail of
   `with arena` that captures one carries it out. The struct is copied once
   and each operation's closure is promoted in place. A vtable outside the
   closing arenas comes back as itself, and may be a static default other
   threads read, so it is left unwritten. A new op added to one of these
   structs must be added to its promoter too, or its captures stay behind. */
BLINK_RT_FN blink_io_vtable* blink_io_vtable_promote(blink_promote_ctx* ctx, blink_io_vtable* v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_io_vtable* blink_io_vtable_promote(blink_promote_ctx* ctx, blink_io_vtable* v) {
    blink_io_vtable* out = (blink_io_vtable*)blink_promote_cell(ctx, v, sizeof(*v), NULL);
    if (out == v) return out;
    out->__userdata_print = blink_closure_promote(ctx, (blink_closure*)out->__userdata_print);
    out->__userdata_print_no_nl = blink_closure_promote(ctx, (blink_closure*)out->__userdata_print_no_nl);
    out->__userdata_log = blink_closure_promote(ctx, (blink_closure*)out->__userdata_log);
    out->__userdata_eprint = blink_closure_promote(ctx, (blink_closure*)out->__userdata_eprint);
    out->__userdata_eprint_no_nl = blink_closure_promote(ctx, (blink_closure*)out->__userdata_eprint_no_nl);
    out->__userdata_read_bytes = blink_closure_promote(ctx, (blink_closure*)out->__userdata_read_bytes);
    out->__userdata_read_line = blink_closure_promote(ctx, (blink_closure*)out->__userdata_read_line);
    out->__userdata_read_all = blink_closure_promote(ctx, (blink_closure*)out->__userdata_read_all);
    out->__userdata_print_raw = blink_closure_promote(ctx, (blink_closure*)out->__userdata_print_raw);
    out->__userdata_print_raw_bytes = blink_closure_promote(ctx, (blink_closure*)out->__userdata_print_raw_bytes);
    out->__userdata_eprint_raw = blink_closure_promote(ctx, (blink_closure*)out->__userdata_eprint_raw);
    return out;
}
#endif

BLINK_RT_FN void blink_io_default_print(void* __self, const char* msg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_io_default_print(void* __self, const char* msg) {
    int w = blink_foreign_wait_enter();
    printf("%s\n", msg);
    blink_foreign_wait_exit(w);
}
#endif

BLINK_RT_FN void blink_io_default_print_no_nl(void* __self, const char* msg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_io_default_print_no_nl(void* __self, const char* msg) {
    int w = blink_foreign_wait_enter();
    printf("%s", msg);
    blink_foreign_wait_exit(w);
}
#endif

BLINK_RT_FN void blink_io_default_log(void* __self, const char* msg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_io_default_log(void* __self, const char* msg) {
    int w = blink_foreign_wait_enter();
    fprintf(stderr, "[LOG] %s\n", msg);
    blink_foreign_wait_exit(w);
}
#endif

BLINK_RT_FN void blink_io_default_eprint(void* __self, const char* msg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_io_default_eprint(void* __self, const char* msg) {
    int w = blink_foreign_wait_enter();
    fprintf(stderr, "%s\n", msg);
    blink_foreign_wait_exit(w);
}
#endif

BLINK_RT_FN void blink_io_default_eprint_no_nl(void* __self, const char* msg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_io_default_eprint_no_nl(void* __self, const char* msg) {
    int w = blink_foreign_wait_enter();
    fprintf(stderr, "%s", msg);
    blink_foreign_wait_exit(w);
}
#endif

/* The byte contract of the _raw operations (sections/04_effects.md §4.4): every byte goes
 * out, then the stream is flushed before the operation returns. The bytes go through the
 * same FILE buffer as the print defaults, so the output keeps call order. */
BLINK_RT_FN void blink_io_write_all(FILE* out, const uint8_t* data, int64_t len);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_io_write_all(FILE* out, const uint8_t* data, int64_t len) {
    int w = blink_foreign_wait_enter();
    int64_t done = 0;
    while (done < len) {
        size_t n = fwrite(data + done, 1, (size_t)(len - done), out);
        if (n == 0) break;
        done += (int64_t)n;
    }
    fflush(out);
    blink_foreign_wait_exit(w);
}
#endif

BLINK_RT_FN void blink_io_default_print_raw(void* __self, const char* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_io_default_print_raw(void* __self, const char* s) {
    blink_io_write_all(stdout, (const uint8_t*)s, (int64_t)strlen(s));
}
#endif

BLINK_RT_FN void blink_io_default_print_raw_bytes(void* __self, blink_bytes* b);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_io_default_print_raw_bytes(void* __self, blink_bytes* b) {
    blink_io_write_all(stdout, b->data, b->len);
}
#endif

BLINK_RT_FN void blink_io_default_eprint_raw(void* __self, const char* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_io_default_eprint_raw(void* __self, const char* s) {
    blink_io_write_all(stderr, (const uint8_t*)s, (int64_t)strlen(s));
}
#endif

/* The standard input reader lives in runtime_stdio.h, which comes later. */
BLINK_RT_FN blink_bytes* blink_stdin_read_bytes(int64_t n);
BLINK_RT_FN const char* blink_stdin_read_line(void);
BLINK_RT_FN const char* blink_stdin_read_all(void);

/* io.read_bytes(n) checks n before any handler runs, so a handler never sees n < 1. */
BLINK_RT_FN int64_t blink_io_read_bytes_count(int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_io_read_bytes_count(int64_t n) {
    if (n <= 0) {
        char msg[64];
        snprintf(msg, sizeof msg, "io.read_bytes: n must be at least 1, got %lld", (long long)n);
        __blink_fatal(msg);
    }
    return n;
}
#endif

/* A vtable slot has no room for a site, so a read leaves the site of its Blink call here just
 * before it calls the slot. The defaults take it on entry. The thread is the one that performs:
 * nothing runs between this write and the default but a handler clause, and a clause's own
 * read writes again. */
BLINK_RT_FN void blink_io_read_site(const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_io_read_site(const char* file, int64_t line) {
    __blink_io_read_site_file = file;
    __blink_io_read_site_line = line;
}
#endif

/* The form lowering calls: the count check names the Blink call that gave the count. */
BLINK_RT_FN int64_t blink_io_read_bytes_count_at(int64_t n, const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_io_read_bytes_count_at(int64_t n, const char* file, int64_t line) {
    if (n <= 0) {
        __blink_panic_dispatchf_at(file, line, "io.read_bytes: n must be at least 1, got %lld", (long long)n);
    }
    blink_io_read_site(file, line);
    return n;
}
#endif

/* The defaults read the one standard input buffer. Its read_line and read_all give what the
 * derived bodies of §4.4.9 give over its read_bytes. */
BLINK_RT_FN blink_bytes* blink_io_default_read_bytes(void* __self, int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_io_default_read_bytes(void* __self, int64_t n) {
    return blink_stdin_read_bytes(n);
}
#endif

BLINK_RT_FN blink_Option_str blink_io_default_read_line(void* __self);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_Option_str blink_io_default_read_line(void* __self) {
    const char* line = blink_stdin_read_line();
    if (line == NULL) return (blink_Option_str){.tag = 0};
    return (blink_Option_str){.tag = 1, .value = line};
}
#endif

BLINK_RT_FN const char* blink_io_default_read_all(void* __self);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_io_default_read_all(void* __self) {
    return blink_stdin_read_all();
}
#endif

/* Vtables stay per-TU (not externalized like other globals). They are
 * read-only tables of pointers to externalized runtime helpers, so each
 * TU's copy resolves to the same archive-side functions. User-TU main()
 * takes the address of its own copy when wiring up `__blink_ev`; archive
 * functions never need to share vtable identity. */
BLINK_UNUSED static blink_io_vtable blink_io_vtable_default = {
    blink_io_default_print,
    blink_io_default_print_no_nl,
    blink_io_default_log,
    blink_io_default_eprint,
    blink_io_default_eprint_no_nl,
    blink_io_default_read_bytes,
    blink_io_default_read_line,
    blink_io_default_read_all,
    blink_io_default_print_raw,
    blink_io_default_print_raw_bytes,
    blink_io_default_eprint_raw
};

/* ── FS ─────────────────────────────────────────────────────────────── */
typedef struct {
    const char* (*read)(void* __self, const char* path);
    int         (*write)(void* __self, const char* path, const char* content);
    int         (*delete_file)(void* __self, const char* path);
    int         (*watch)(void* __self, const char* path, void (*callback)(const char*));
    /* per-op handler captures — see blink_io_vtable */
    void* __userdata_read;
    void* __userdata_write;
    void* __userdata_delete_file;
    void* __userdata_watch;
} blink_fs_vtable;

BLINK_RT_FN blink_fs_vtable* blink_fs_vtable_promote(blink_promote_ctx* ctx, blink_fs_vtable* v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_fs_vtable* blink_fs_vtable_promote(blink_promote_ctx* ctx, blink_fs_vtable* v) {
    blink_fs_vtable* out = (blink_fs_vtable*)blink_promote_cell(ctx, v, sizeof(*v), NULL);
    if (out == v) return out;
    out->__userdata_read = blink_closure_promote(ctx, (blink_closure*)out->__userdata_read);
    out->__userdata_write = blink_closure_promote(ctx, (blink_closure*)out->__userdata_write);
    out->__userdata_delete_file = blink_closure_promote(ctx, (blink_closure*)out->__userdata_delete_file);
    out->__userdata_watch = blink_closure_promote(ctx, (blink_closure*)out->__userdata_watch);
    return out;
}
#endif

BLINK_RT_FN const char* blink_fs_default_read(void* __self, const char* path);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_fs_default_read(void* __self, const char* path) {
    blink_list* out = blink_list_new();
    if (blink_read_file(path, out) != 0) return BLINK_STR_EMPTY;
    return (const char*)blink_list_get(out, 0);
}
#endif

BLINK_RT_FN int blink_fs_default_write(void* __self, const char* path, const char* content);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_fs_default_write(void* __self, const char* path, const char* content) {
    return blink_write_file(path, content) == 0 ? 0 : -1;
}
#endif

BLINK_RT_FN int blink_fs_default_delete(void* __self, const char* path);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_fs_default_delete(void* __self, const char* path) {
    int w = blink_foreign_wait_enter();
    int r = remove(path);
    blink_foreign_wait_exit(w);
    return r;
}
#endif

BLINK_RT_FN int64_t blink_fs_remove(const char* path);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_fs_remove(const char* path) {
    int w = blink_foreign_wait_enter();
    int64_t err = unlink(path) != 0 ? (int64_t)errno : 0;
    blink_foreign_wait_exit(w);
    return err;
}
#endif

BLINK_RT_FN int blink_fs_default_watch(void* __self, const char* path, void (*callback)(const char*));
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_fs_default_watch(void* __self, const char* path, void (*callback)(const char*)) {
    (void)path; (void)callback;
    fprintf(stderr, "blink: fs.watch not implemented\n");
    return -1;
}
#endif

BLINK_UNUSED static blink_fs_vtable blink_fs_vtable_default = {
    blink_fs_default_read,
    blink_fs_default_write,
    blink_fs_default_delete,
    blink_fs_default_watch
};

/* ── Net ────────────────────────────────────────────────────────────── */
typedef struct {
    int (*connect)(void* __self, const char* url);
    int (*listen)(void* __self, const char* addr, int port);
    const char* (*dns)(void* __self, const char* hostname);
    /* per-op handler captures — see blink_io_vtable */
    void* __userdata_connect;
    void* __userdata_listen;
    void* __userdata_dns;
} blink_net_vtable;

BLINK_RT_FN blink_net_vtable* blink_net_vtable_promote(blink_promote_ctx* ctx, blink_net_vtable* v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_net_vtable* blink_net_vtable_promote(blink_promote_ctx* ctx, blink_net_vtable* v) {
    blink_net_vtable* out = (blink_net_vtable*)blink_promote_cell(ctx, v, sizeof(*v), NULL);
    if (out == v) return out;
    out->__userdata_connect = blink_closure_promote(ctx, (blink_closure*)out->__userdata_connect);
    out->__userdata_listen = blink_closure_promote(ctx, (blink_closure*)out->__userdata_listen);
    out->__userdata_dns = blink_closure_promote(ctx, (blink_closure*)out->__userdata_dns);
    return out;
}
#endif

BLINK_RT_FN int blink_net_default_connect(void* __self, const char* url);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_net_default_connect(void* __self, const char* url) {
    (void)url;
    fprintf(stderr, "blink: net.connect not implemented\n");
    return -1;
}
#endif

BLINK_RT_FN int blink_net_default_listen(void* __self, const char* addr, int port);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_net_default_listen(void* __self, const char* addr, int port) {
    (void)addr; (void)port;
    fprintf(stderr, "blink: net.listen not implemented\n");
    return -1;
}
#endif

/* A Str slot never holds NULL: reading its length panics. The empty Str is the
   no-result value, as in blink_fs_default_read. */
BLINK_RT_FN const char* blink_net_default_dns(void* __self, const char* hostname);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_net_default_dns(void* __self, const char* hostname) {
    (void)hostname;
    fprintf(stderr, "blink: net.dns not implemented\n");
    return BLINK_STR_EMPTY;
}
#endif

BLINK_UNUSED static blink_net_vtable blink_net_vtable_default = {
    blink_net_default_connect,
    blink_net_default_listen,
    blink_net_default_dns
};

/* ── Crypto ─────────────────────────────────────────────────────────── */
/* Crypto.Random has only the root handler (sections/04_effects.md §4.4.12), so no clause
 * fills the slot and `crypto.random_bytes` calls blink_crypto_random_bytes directly. The
 * vtable keeps the slot of the Crypto field of the evidence vector. */
typedef struct {
    blink_bytes* (*random_bytes)(void* __self, int64_t n);
    void* __userdata_random_bytes;
} blink_crypto_vtable;

BLINK_RT_FN blink_crypto_vtable* blink_crypto_vtable_promote(blink_promote_ctx* ctx, blink_crypto_vtable* v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_crypto_vtable* blink_crypto_vtable_promote(blink_promote_ctx* ctx, blink_crypto_vtable* v) {
    blink_crypto_vtable* out = (blink_crypto_vtable*)blink_promote_cell(ctx, v, sizeof(*v), NULL);
    if (out == v) return out;
    out->__userdata_random_bytes = blink_closure_promote(ctx, (blink_closure*)out->__userdata_random_bytes);
    return out;
}
#endif

BLINK_RT_FN blink_bytes* blink_crypto_random_bytes(int64_t n);
BLINK_RT_FN blink_bytes* blink_crypto_default_random_bytes(void* __self, int64_t n);
BLINK_UNUSED static blink_crypto_vtable blink_crypto_vtable_default = {
    blink_crypto_default_random_bytes,
    NULL
};

/* ── Rand ───────────────────────────────────────────────────────────── */
typedef struct {
    int64_t (*rand_int)(void* __self, int64_t min, int64_t max);
    double  (*rand_float)(void* __self);
    void    (*rand_bytes)(void* __self, void* buf, int64_t len);
    /* per-op handler captures — see blink_io_vtable */
    void* __userdata_rand_int;
    void* __userdata_rand_float;
    void* __userdata_rand_bytes;
} blink_rand_vtable;

BLINK_RT_FN blink_rand_vtable* blink_rand_vtable_promote(blink_promote_ctx* ctx, blink_rand_vtable* v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_rand_vtable* blink_rand_vtable_promote(blink_promote_ctx* ctx, blink_rand_vtable* v) {
    blink_rand_vtable* out = (blink_rand_vtable*)blink_promote_cell(ctx, v, sizeof(*v), NULL);
    if (out == v) return out;
    out->__userdata_rand_int = blink_closure_promote(ctx, (blink_closure*)out->__userdata_rand_int);
    out->__userdata_rand_float = blink_closure_promote(ctx, (blink_closure*)out->__userdata_rand_float);
    out->__userdata_rand_bytes = blink_closure_promote(ctx, (blink_closure*)out->__userdata_rand_bytes);
    return out;
}
#endif

/* The default Rand handler: a ChaCha20 keystream per thread, keyed from OS entropy, with
 * fast key erasure (each 512-byte refill makes the next key from its first 32 bytes, and
 * every byte is zeroed once served), so earlier output cannot be rebuilt from the state.
 * A fork child reseeds before its next draw: the pthread_atfork child handler moves the
 * fork generation on, and a state seeded under an older generation is stale. A raw
 * syscall(SYS_fork) skips that handler; no Blink surface makes one. */
#include <pthread.h>
#if defined(__APPLE__)
/* arc4random_buf comes from <stdlib.h>, never fails and has no length cap. */
#elif defined(__linux__)
/* Declared here, not through <sys/random.h>: that header also declares getentropy, and a
 * std @ffi binding of getentropy spells its own prototype with other parameter types. */
ssize_t getrandom(void* buf, size_t buflen, unsigned int flags);
#else
#error "blink: the default Rand handler has no OS entropy source for this target"
#endif

typedef struct {
    uint32_t key[8];
    uint8_t buf[512];
    uint32_t pos;
    /* blink_rand_fork_gen when this state was seeded; 0 means never seeded. */
    uint64_t gen;
} blink_rand_state;

#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread blink_rand_state blink_rand_tls;
    uint64_t blink_rand_fork_gen = 1;
    pthread_once_t blink_rand_atfork_once = PTHREAD_ONCE_INIT;
  #else
    extern __thread blink_rand_state blink_rand_tls;
    extern uint64_t blink_rand_fork_gen;
    extern pthread_once_t blink_rand_atfork_once;
  #endif
#else
BLINK_UNUSED static __thread blink_rand_state blink_rand_tls;
BLINK_UNUSED static uint64_t blink_rand_fork_gen = 1;
BLINK_UNUSED static pthread_once_t blink_rand_atfork_once = PTHREAD_ONCE_INIT;
#endif

#define BLINK_ROTL32(v, n) (((v) << (n)) | ((v) >> (32 - (n))))
#define BLINK_CHACHA_QR(a, b, c, d) \
    a += b; d ^= a; d = BLINK_ROTL32(d, 16); \
    c += d; b ^= c; b = BLINK_ROTL32(b, 12); \
    a += b; d ^= a; d = BLINK_ROTL32(d, 8);  \
    c += d; b ^= c; b = BLINK_ROTL32(b, 7)

BLINK_RT_FN void blink_chacha20_block(const uint32_t key[8], uint32_t counter, uint8_t out[64]);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_chacha20_block(const uint32_t key[8], uint32_t counter, uint8_t out[64]) {
    uint32_t in[16] = {0x61707865u, 0x3320646eu, 0x79622d32u, 0x6b206574u,
                       key[0], key[1], key[2], key[3], key[4], key[5], key[6], key[7],
                       counter, 0, 0, 0};
    uint32_t x[16];
    memcpy(x, in, sizeof(x));
    for (int i = 0; i < 10; i++) {
        BLINK_CHACHA_QR(x[0], x[4], x[8],  x[12]);
        BLINK_CHACHA_QR(x[1], x[5], x[9],  x[13]);
        BLINK_CHACHA_QR(x[2], x[6], x[10], x[14]);
        BLINK_CHACHA_QR(x[3], x[7], x[11], x[15]);
        BLINK_CHACHA_QR(x[0], x[5], x[10], x[15]);
        BLINK_CHACHA_QR(x[1], x[6], x[11], x[12]);
        BLINK_CHACHA_QR(x[2], x[7], x[8],  x[13]);
        BLINK_CHACHA_QR(x[3], x[4], x[9],  x[14]);
    }
    for (int i = 0; i < 16; i++) {
        uint32_t v = x[i] + in[i];
        out[4 * i]     = (uint8_t)v;
        out[4 * i + 1] = (uint8_t)(v >> 8);
        out[4 * i + 2] = (uint8_t)(v >> 16);
        out[4 * i + 3] = (uint8_t)(v >> 24);
    }
}
#endif

/* The one read of the OS entropy source: Rand seeds from it and crypto.random_bytes reads it
 * on each call. Returns 0, or the errno of a source that failed. */
BLINK_RT_FN int blink_os_entropy_fill(uint8_t* out, size_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_os_entropy_fill(uint8_t* out, size_t n) {
#if defined(__APPLE__)
    arc4random_buf(out, n);
    return 0;
#else
    size_t got = 0;
    while (got < n) {
        ssize_t r = getrandom(out + got, n - got, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return errno;
        }
        got += (size_t)r;
    }
    return 0;
#endif
}
#endif

BLINK_RT_FN void blink_rand_os_entropy(uint8_t* out, size_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_rand_os_entropy(uint8_t* out, size_t n) {
    /* No stop point: only the first draw of a thread comes here, so a stop would depend on which
       thread runs the task. */
    int w = blink_foreign_wait_enter_held();
    int err = blink_os_entropy_fill(out, n);
    blink_foreign_wait_exit(w);
    if (err != 0) {
        /* A program must not go on with a weak stream, and a panic can be caught. */
        fprintf(stderr, "blink: fatal: the default Rand handler cannot read OS entropy (getrandom: %s)\n",
                strerror(err));
        exit(1);
    }
}
#endif

BLINK_RT_FN void blink_rand_atfork_child(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_rand_atfork_child(void) { blink_rand_fork_gen++; }
#endif

BLINK_RT_FN void blink_rand_register_atfork(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_rand_register_atfork(void) {
    if (pthread_atfork(NULL, NULL, blink_rand_atfork_child) != 0) {
        fprintf(stderr, "blink: fatal: the default Rand handler cannot register its fork handler\n");
        exit(1);
    }
}
#endif

BLINK_RT_FN void blink_rand_refill(blink_rand_state* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_rand_refill(blink_rand_state* s) {
    for (uint32_t i = 0; i < 8; i++) blink_chacha20_block(s->key, i, s->buf + 64 * i);
    for (int k = 0; k < 8; k++) {
        const uint8_t* p = s->buf + 4 * k;
        s->key[k] = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    }
    memset(s->buf, 0, 32);
    s->pos = 32;
}
#endif

BLINK_RT_FN blink_rand_state* blink_rand_ready(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_rand_state* blink_rand_ready(void) {
    blink_rand_state* s = &blink_rand_tls;
    if (s->gen != blink_rand_fork_gen) {
        /* Registered before the first seed, so no seeded state can miss a fork. */
        pthread_once(&blink_rand_atfork_once, blink_rand_register_atfork);
        uint8_t seed[32];
        blink_rand_os_entropy(seed, sizeof(seed));
        for (int k = 0; k < 8; k++) {
            const uint8_t* p = seed + 4 * k;
            s->key[k] = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        }
        memset(seed, 0, sizeof(seed));
        memset(s->buf, 0, sizeof(s->buf));
        s->pos = sizeof(s->buf);
        s->gen = blink_rand_fork_gen;
    }
    return s;
}
#endif

BLINK_RT_FN void blink_rand_fill(uint8_t* out, size_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_rand_fill(uint8_t* out, size_t n) {
    blink_rand_state* s = blink_rand_ready();
    while (n > 0) {
        if (s->pos == sizeof(s->buf)) blink_rand_refill(s);
        size_t take = sizeof(s->buf) - s->pos;
        if (take > n) take = n;
        memcpy(out, s->buf + s->pos, take);
        memset(s->buf + s->pos, 0, take);
        s->pos += (uint32_t)take;
        out += take;
        n -= take;
    }
}
#endif

BLINK_RT_FN uint64_t blink_rand_u64(void* ctx);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN uint64_t blink_rand_u64(void* ctx) {
    (void)ctx;
    uint64_t w;
    blink_rand_fill((uint8_t*)&w, sizeof(w));
    return w;
}
#endif

/* A uniform value in [0, span) for span > 0, with no modulo bias: Lemire's multiply, which
 * redraws a word whose product lands in the 2^64 mod span low values that would favour
 * some results. The word source is a parameter so a test can script the words. */
BLINK_RT_FN uint64_t blink_rand_bounded(uint64_t (*next)(void*), void* ctx, uint64_t span);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN uint64_t blink_rand_bounded(uint64_t (*next)(void*), void* ctx, uint64_t span) {
    unsigned __int128 m = (unsigned __int128)next(ctx) * span;
    uint64_t low = (uint64_t)m;
    if (low < span) {
        uint64_t threshold = (0 - span) % span;
        while (low < threshold) {
            m = (unsigned __int128)next(ctx) * span;
            low = (uint64_t)m;
        }
    }
    return (uint64_t)(m >> 64);
}
#endif

/* The default int(lo, hi) op: inclusive on both ends. */
BLINK_RT_FN int64_t blink_rand_int(int64_t lo, int64_t hi);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_rand_int(int64_t lo, int64_t hi) {
    if (lo > hi) {
        __blink_panic_dispatchf("Rand default handler: int(%lld, %lld) has lo above hi",
                                (long long)lo, (long long)hi);
    }
    uint64_t span = (uint64_t)hi - (uint64_t)lo + 1u;
    /* Only MIN..=MAX wraps to 0, and then every word is a valid result. */
    if (span == 0) return (int64_t)blink_rand_u64(NULL);
    return (int64_t)((uint64_t)lo + blink_rand_bounded(blink_rand_u64, NULL, span));
}
#endif

BLINK_RT_FN double blink_rand_float(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN double blink_rand_float(void) {
    return (double)(blink_rand_u64(NULL) >> 11) * 0x1.0p-53;
}
#endif

BLINK_RT_FN blink_bytes* blink_rand_bytes(int64_t n);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_bytes* blink_rand_bytes(int64_t n) {
    if (n < 0) __blink_panic_dispatchf("Rand default handler: bytes(%lld) has a negative count", (long long)n);
    blink_bytes* b = blink_bytes_zeroed(n);
    blink_rand_fill(b->data, (size_t)n);
    return b;
}
#endif

BLINK_RT_FN int64_t blink_rand_default_int(void* __self, int64_t min, int64_t max);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_rand_default_int(void* __self, int64_t min, int64_t max) {
    (void)__self;
    return blink_rand_int(min, max);
}
#endif

BLINK_RT_FN double blink_rand_default_float(void* __self);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN double blink_rand_default_float(void* __self) {
    (void)__self;
    return blink_rand_float();
}
#endif

BLINK_RT_FN void blink_rand_default_bytes(void* __self, void* buf, int64_t len);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_rand_default_bytes(void* __self, void* buf, int64_t len) {
    (void)__self;
    if (len > 0) blink_rand_fill((uint8_t*)buf, (size_t)len);
}
#endif

BLINK_UNUSED static blink_rand_vtable blink_rand_vtable_default = {
    blink_rand_default_int,
    blink_rand_default_float,
    blink_rand_default_bytes
};

#ifndef BLINK_RUNTIME_DECLS_ONLY
/* Reads the OS entropy source on every call: no buffer, no seed, no stream shared with Rand.
 * A failed source panics, and no other source stands in for it. */
BLINK_RT_FN blink_bytes* blink_crypto_random_bytes(int64_t n) {
    if (n < 0) __blink_panic_dispatchf("crypto.random_bytes: negative length %lld", (long long)n);
    blink_bytes* b = blink_bytes_zeroed(n);
    int w = blink_foreign_wait_enter();
    int err = blink_os_entropy_fill(b->data, (size_t)n);
    blink_foreign_wait_exit(w);
    if (err != 0) __blink_panic_dispatchf("crypto.random_bytes: the OS entropy source failed: %s", strerror(err));
    return b;
}

BLINK_RT_FN blink_bytes* blink_crypto_default_random_bytes(void* __self, int64_t n) {
    (void)__self;
    return blink_crypto_random_bytes(n);
}
#endif

/* ── Duration / Instant runtime helpers ─────────────────────────────── */
/* blink_Duration / blink_Instant / blink_Monotonic are declared by Blink (lib/std/time.bl) as
   runtime-owned types (LO_FACT_RUNTIME_OWNED in src/layout.bl): codegen skips
   emitting its own typedef for them and relies on the ones below. */

typedef struct { int64_t nanos; } blink_Duration;
typedef struct { int64_t nanos; } blink_Instant;
typedef struct { int64_t nanos; } blink_Monotonic;

/* ── Time ───────────────────────────────────────────────────────────── */
typedef struct {
    blink_Instant (*read)(void* __self);
    void                (*sleep)(void* __self, blink_Duration d);
    blink_Monotonic     (*monotonic)(void* __self);
    /* per-op handler captures — see blink_io_vtable */
    void* __userdata_read;
    void* __userdata_sleep;
    void* __userdata_monotonic;
} blink_time_vtable;

BLINK_RT_FN blink_time_vtable* blink_time_vtable_promote(blink_promote_ctx* ctx, blink_time_vtable* v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_time_vtable* blink_time_vtable_promote(blink_promote_ctx* ctx, blink_time_vtable* v) {
    blink_time_vtable* out = (blink_time_vtable*)blink_promote_cell(ctx, v, sizeof(*v), NULL);
    if (out == v) return out;
    out->__userdata_read = blink_closure_promote(ctx, (blink_closure*)out->__userdata_read);
    out->__userdata_sleep = blink_closure_promote(ctx, (blink_closure*)out->__userdata_sleep);
    out->__userdata_monotonic = blink_closure_promote(ctx, (blink_closure*)out->__userdata_monotonic);
    return out;
}
#endif

BLINK_RT_FN blink_Instant blink_time_default_read(void* __self);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_Instant blink_time_default_read(void* __self) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (blink_Instant){.nanos = (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec};
}
#endif

BLINK_RT_FN void blink_time_default_sleep(void* __self, blink_Duration d);
/* Sleeps inside an async.scope, where a stop of the scope ends the sleep early (runtime_thread.h).
   Answers 0, having done nothing, for a thread with no scope. */
BLINK_RT_FN int blink_sleep_scoped(int64_t ns);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_time_default_sleep(void* __self, blink_Duration d) {
    int64_t ns = d.nanos;
    if (blink_sleep_scoped(ns)) return;
    struct timespec ts;
    ts.tv_sec  = (time_t)(ns / 1000000000LL);
    ts.tv_nsec = (long)(ns % 1000000000LL);
    int w = blink_foreign_wait_enter();
    /* A signal that a handler took ends a nanosleep early, also with SA_RESTART. */
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
    blink_foreign_wait_exit(w);
}
#endif

BLINK_RT_FN blink_Monotonic blink_time_default_monotonic(void* __self);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_Monotonic blink_time_default_monotonic(void* __self) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (blink_Monotonic){.nanos = (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec};
}
#endif

BLINK_UNUSED static blink_time_vtable blink_time_vtable_default = {
    blink_time_default_read,
    blink_time_default_sleep,
    blink_time_default_monotonic
};

/* ── Env ────────────────────────────────────────────────────────────── */
/* One slot per operation of §4.4.3, each typed as the C of a handler clause for it, so a
   `handler Env` clause fills its slot with no adapter, and each slot is named as its
   operation. */
typedef struct {
    blink_list*      (*args)(void* __self);
    blink_Option_str (*var)(void* __self, const char* name);
    blink_map*       (*vars)(void* __self);
    const char*      (*cwd)(void* __self);
    int64_t          (*pid)(void* __self);
    void             (*set_var)(void* __self, const char* name, const char* value);
    void             (*remove_var)(void* __self, const char* name);
    void             (*exit)(void* __self, int64_t code);
    /* per-op handler captures — see blink_io_vtable */
    void* __userdata_args;
    void* __userdata_var;
    void* __userdata_vars;
    void* __userdata_cwd;
    void* __userdata_pid;
    void* __userdata_set_var;
    void* __userdata_remove_var;
    void* __userdata_exit;
} blink_env_vtable;

BLINK_RT_FN blink_env_vtable* blink_env_vtable_promote(blink_promote_ctx* ctx, blink_env_vtable* v);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_env_vtable* blink_env_vtable_promote(blink_promote_ctx* ctx, blink_env_vtable* v) {
    blink_env_vtable* out = (blink_env_vtable*)blink_promote_cell(ctx, v, sizeof(*v), NULL);
    if (out == v) return out;
    out->__userdata_args = blink_closure_promote(ctx, (blink_closure*)out->__userdata_args);
    out->__userdata_var = blink_closure_promote(ctx, (blink_closure*)out->__userdata_var);
    out->__userdata_vars = blink_closure_promote(ctx, (blink_closure*)out->__userdata_vars);
    out->__userdata_cwd = blink_closure_promote(ctx, (blink_closure*)out->__userdata_cwd);
    out->__userdata_pid = blink_closure_promote(ctx, (blink_closure*)out->__userdata_pid);
    out->__userdata_set_var = blink_closure_promote(ctx, (blink_closure*)out->__userdata_set_var);
    out->__userdata_remove_var = blink_closure_promote(ctx, (blink_closure*)out->__userdata_remove_var);
    out->__userdata_exit = blink_closure_promote(ctx, (blink_closure*)out->__userdata_exit);
    return out;
}
#endif

BLINK_RT_FN blink_list* blink_env_default_args(void* __self);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_env_default_args(void* __self) {
    return blink_env_args();
}
#endif

BLINK_RT_FN blink_Option_str blink_env_default_var(void* __self, const char* name);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_Option_str blink_env_default_var(void* __self, const char* name) {
    const char* v = getenv(name);
    if (v == NULL) return (blink_Option_str){.tag = 0};
    return (blink_Option_str){.tag = 1, .value = blink_str_from_cstr_gc(v)};
}
#endif

/* macOS keeps environ out of reach of a library; _NSGetEnviron is its portable access. */
#if defined(__APPLE__)
#include <crt_externs.h>
#define blink_env_environ (*_NSGetEnviron())
#else
extern char** environ;
#define blink_env_environ environ
#endif

/* A snapshot: later set_var and remove_var calls do not change the map it answers. An
   entry with no `=` or with an empty name is not a variable, so it is left out. When a name
   occurs twice, the first entry wins, so the map agrees with getenv and with `var`. */
BLINK_RT_FN blink_map* blink_env_default_vars(void* __self);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_map* blink_env_default_vars(void* __self) {
    blink_map* m = blink_map_new(&blink_kops_str);
    for (char** e = blink_env_environ; e != NULL && *e != NULL; e++) {
        const char* eq = strchr(*e, '=');
        if (eq == NULL || eq == *e) continue;
        const char* key = blink_str_from_bytes_gc(*e, (int64_t)(eq - *e));
        if (blink_map_has(m, key)) continue;
        blink_map_set(m, key, (void*)blink_str_from_cstr_gc(eq + 1));
    }
    return m;
}
#endif

BLINK_RT_FN const char* blink_env_default_cwd(void* __self);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_env_default_cwd(void* __self) {
    char buf[4096];
    char* r = getcwd(buf, sizeof(buf));
    if (!r) { fprintf(stderr, "blink: getcwd failed, falling back to \".\"\n"); }
    return blink_str_from_cstr_gc(r ? r : ".");
}
#endif

BLINK_RT_FN int64_t blink_env_default_pid(void* __self);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int64_t blink_env_default_pid(void* __self) {
    return (int64_t)getpid();
}
#endif

BLINK_RT_FN void blink_env_default_set_var(void* __self, const char* name, const char* value);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_env_default_set_var(void* __self, const char* name, const char* value) {
    setenv(name, value, 1);
}
#endif

BLINK_RT_FN void blink_env_default_remove_var(void* __self, const char* name);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_env_default_remove_var(void* __self, const char* name) {
    unsetenv(name);
}
#endif

BLINK_RT_FN void blink_env_default_exit(void* __self, int64_t code);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_env_default_exit(void* __self, int64_t code) {
    exit((int)code);
}
#endif

BLINK_UNUSED static blink_env_vtable blink_env_vtable_default = {
    blink_env_default_args,
    blink_env_default_var,
    blink_env_default_vars,
    blink_env_default_cwd,
    blink_env_default_pid,
    blink_env_default_set_var,
    blink_env_default_remove_var,
    blink_env_default_exit
};

/* ── Debug assert ───────────────────────────────────────────────────── */

BLINK_RT_FN void __blink_debug_assert_fail(const char* file, int line, const char* fn, const char* cond, const char* msg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_debug_assert_fail(const char* file, int line, const char* fn, const char* cond, const char* msg) {
    fprintf(stderr, "DEBUG ASSERT FAILED: %s\n", msg);
    fprintf(stderr, "  condition: %s\n", cond);
    fprintf(stderr, "  location: %s:%d in %s\n", file, line, fn);
    exit(1);
}
#endif

/* ── FFI scope helpers ─────────────────────────────────────────────── */

BLINK_RT_FN blink_list* blink_ffi_scope_new(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_ffi_scope_new(void) {
    return blink_list_new();
}
#endif

BLINK_RT_FN void* blink_ffi_scope_track(blink_list* scope, void* ptr);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_ffi_scope_track(blink_list* scope, void* ptr) {
    blink_list_push(scope, ptr);
    return ptr;
}
#endif

/* Scoped C-string copy. Scope-tracked memory is handed to C and must be
   libc-allocated so blink_ffi_scope_cleanup can free() it (a GC copy via
   blink_strdup could not be freed with libc free(), and freeing libc
   memory with GC_FREE is UB). */
BLINK_RT_FN void* blink_ffi_scope_cstr(blink_list* scope, const char* s);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_ffi_scope_cstr(blink_list* scope, const char* s) {
    if (!s) { return blink_ffi_scope_track(scope, NULL); }
    size_t len = strlen(s) + 1;
    char* p = (char*)malloc(len);
    if (!p) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    memcpy(p, s, len);
    return blink_ffi_scope_track(scope, p);
}
#endif

BLINK_RT_FN void* blink_ffi_scope_take(blink_list* scope, void* ptr);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_ffi_scope_take(blink_list* scope, void* ptr) {
    for (int64_t i = 0; i < scope->len; i++) {
        if (scope->items[i] == ptr) {
            for (int64_t j = i; j < scope->len - 1; j++) {
                scope->items[j] = scope->items[j + 1];
            }
            scope->len--;
            return ptr;
        }
    }
    return ptr;
}
#endif

BLINK_RT_FN void blink_ffi_scope_cleanup(blink_list* scope);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_ffi_scope_cleanup(blink_list* scope) {
    __blink_test_skip_passed(__blink_panic_cleanup_top);
    /* Tracked items are libc-allocated FFI memory (calloc via scope.alloc/
       alloc_n, malloc via blink_ffi_scope_cstr) — free them with libc free().
       GC_FREE here would be UB on non-GC pointers and segfaults. The list
       backing store and the list struct are GC memory; let the collector
       reclaim them (GC_FREE is a no-op hint at best and risks double-handling
       if the list is still reachable). */
    for (int64_t i = 0; i < scope->len; i++) {
        free(scope->items[i]);
    }
    scope->len = 0;
}
#endif

/* Attribute-cleanup state for `with ffi.scope() as scope { ... }`. Cleanup
   must fire on EVERY exit path — fall-through, return, ? early return, and a
   caught panic (longjmp). __attribute__((cleanup)) covers the C control-flow
   exits; the longjmp dispatch (§2.20 cleanup-stack) covers the panic path,
   mirroring the Closeable with-resource machinery. */
typedef struct { blink_list* scope; int done; } __blink_ffi_scope_state;

BLINK_RT_FN void __blink_ffi_scope_run(void* p, int ok);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_ffi_scope_run(void* p, int ok) {
    (void)ok;
    __blink_ffi_scope_state* st = (__blink_ffi_scope_state*)p;
    if (st->done) { return; }
    st->done = 1;
    blink_ffi_scope_cleanup(st->scope);
}
#endif

BLINK_RT_FN void __blink_ffi_scope_attr_cleanup(__blink_ffi_scope_state* st);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void __blink_ffi_scope_attr_cleanup(__blink_ffi_scope_state* st) {
    __blink_cleanup_pop((void*)st);
    __blink_ffi_scope_run((void*)st, 0);
}
#endif

#endif
