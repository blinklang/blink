#ifndef BLINK_RUNTIME_TEST_H
#define BLINK_RUNTIME_TEST_H

#include <setjmp.h>
#include <time.h>
#include <signal.h>

typedef struct {
    const char* name;
    void (*fn)(void);
    const char* file;
    int line;
    int skip;
    const char** tags;
    int tag_count;
    int expected_fail;
    const char* xfail_reason;
} blink_test_entry;

/* Per-test state. The runner sets the per-test frame, but an assert, a skip or a
 * for_each case can run in any unit linked into the binary: the stdlib archive, a
 * compiler archive, another module's unit. So the state is one set per binary,
 * defined by the unit that defines the runtime storage. It is also one set per
 * thread, as the panic catch state is: an assert on a spawned task must never
 * write the runner's record or jump into its frame on another thread's stack. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    #define BLINK_TEST_STORAGE __thread
  #else
    #define BLINK_TEST_STORAGE extern __thread
  #endif
#else
  #define BLINK_TEST_STORAGE BLINK_UNUSED static __thread
#endif

BLINK_TEST_STORAGE jmp_buf __blink_test_jmp;
BLINK_TEST_STORAGE int __blink_test_failed;
BLINK_TEST_STORAGE char __blink_test_fail_msg[512];
BLINK_TEST_STORAGE int __blink_test_fail_line;
/* assert_eq separate expected/actual rendering (spec §8.10): expected = the
 * RHS argument, actual = the LHS argument. Non-empty only when the failure
 * came through __blink_assert_fail_eq; plain assert(...) leaves them empty. */
BLINK_TEST_STORAGE char __blink_test_fail_expected[256];
BLINK_TEST_STORAGE char __blink_test_fail_actual[256];
/* Power-assert introspection. When non-empty, these supplement the legacy
 * fail_msg with structured assertion text, sub-expression values, and a
 * span. The runner uses them for human and JSON output. */
BLINK_TEST_STORAGE char __blink_test_fail_assertion[256];
#define BLINK_PA_INTRO_BUF_SIZE 1024
BLINK_TEST_STORAGE char __blink_test_fail_intro[BLINK_PA_INTRO_BUF_SIZE];
BLINK_TEST_STORAGE char __blink_test_fail_file[256];
BLINK_TEST_STORAGE int __blink_test_fail_col;
/* The message an assertion was given, whole: a cut at any size can split a UTF-8 sequence.
 * A malloc'd copy, not the Blink string, since the GC does not scan thread-local storage.
 * NULL when there is none. */
BLINK_TEST_STORAGE char* __blink_test_fail_user_msg;
/* Cause discriminator for NDJSON output: "assertion", or "propagated_error"
 * from __blink_test_set_propagate for spec §2.20 test-body `?` propagation.
 * Each path that fails a test sets it, so it never names an earlier failure. */
BLINK_TEST_STORAGE const char* __blink_test_fail_cause;
#define BLINK_TEST_CAUSE_ASSERTION "assertion"
/* The cause a panic records. It is never printed: a panic is the status
 * `panicked`, which has no cause (spec §8.10, Panicked records). */
#define BLINK_TEST_CAUSE_PANIC "panic"
BLINK_TEST_STORAGE char __blink_test_fail_error_type[128];
BLINK_TEST_STORAGE char __blink_test_fail_error_message[512];
/* Label of the for_each case that is running. After the loop it holds the
 * label of the case whose failure the test reports, so the runner can emit it
 * in the JSON "case" field, and is empty when no case failed. */
BLINK_TEST_STORAGE char __blink_test_case_label[256];
/* Cleanup depth at the frame __blink_test_jmp points to. An assertion failure
 * runs the armed `with` cleanups above it before the longjmp, while their
 * guards are still on the stack. */
BLINK_TEST_STORAGE size_t __blink_test_jmp_mark;
/* The innermost scope open where the running for_each case began. The scopes up to it are not the
 * case's, so an outcome of the case leaves them open. NULL outside a case. */
BLINK_TEST_STORAGE void* __blink_test_case_scopes;

/* One record per for_each case that ran, written by blink_test_run_case.
 * Accumulate-then-emit, mirroring __blink_cleanup_warnings.
 * The records sit behind a pointer the runner allocates on its own thread, so
 * every other thread pays one pointer of thread-local storage and records
 * nothing. The array starts at BLINK_TEST_CASE_INITIAL entries and doubles
 * each time the count reaches a power of two past that, so every case that
 * ran keeps its record and no separate capacity is stored. Reset per test. */
#define BLINK_TEST_CASE_INITIAL 16
#define BLINK_TEST_CASE_PASSED 0
#define BLINK_TEST_CASE_FAILED 1
#define BLINK_TEST_CASE_SKIPPED 2
#define BLINK_TEST_CASE_PANICKED 3
typedef struct {
    char label[256];
    int status; /* one of BLINK_TEST_CASE_* */
    char* message; /* the panic message of a panicked case, else NULL */
} blink_test_case_record;
BLINK_TEST_STORAGE blink_test_case_record* __blink_test_case_records;
BLINK_TEST_STORAGE int __blink_test_case_record_count;
/* for_each cases that skipped: the test is skipped only when every case it
 * ran skipped. Reset per test. */
BLINK_TEST_STORAGE int __blink_test_case_skip_count;
/* Set when a stop left a case, which then has no record but did not skip. */
BLINK_TEST_STORAGE int __blink_test_case_was_stopped;

/* Skip state. Propagated via Result-sentinel (set globals + plain `return`)
 * so __attribute__((cleanup)) destructors fire for in-scope `with` blocks. */
BLINK_TEST_STORAGE int __blink_test_skipped;
/* The height of the cleanup stack that the skip() has reached: it leaves the blocks below it. A
 * block that opens later is not one of them, as after a skip() that ended only a closure. */
BLINK_TEST_STORAGE size_t __blink_test_skip_mark;
/* Set when a for_each case failed in a cleanup of the skip(). The skip() still leaves the blocks
 * around it, but the failure is the result. */
BLINK_TEST_STORAGE int __blink_test_skip_lost;
/* Whether the `with` exit that starts now can be a cleanup of a skip(). Emitted code asks at each
 * exit, so it is one read and no call; __blink_cleanup_leave_skip decides. */
static inline int __blink_cleanup_of_skip(void) {
    return __builtin_expect(__blink_test_skipped == BLINK_SKIP_LEAVES, 0);
}
BLINK_TEST_STORAGE char __blink_test_skip_reason[256];
/* The failed assertion of a task that is on its way to the end of the task, for the scope
 * that opened it. Set just before the jump and taken at the landing, so it is never stale. */
BLINK_TEST_STORAGE void* __blink_test_task_pending;
/* The first failed assertion of a cleanup that a stop runs on a task thread. */
BLINK_TEST_STORAGE void* __blink_test_task_drain_failure;
/* When the failure that now unwinds the test began; 0 when none unwinds. */
BLINK_TEST_STORAGE int64_t __blink_test_fail_ns;
/* The time a re-raised task failure began, for the failure time of the next dispatch; 0 when none. */
BLINK_TEST_STORAGE int64_t __blink_test_fail_hint_ns;

/* Units read only these declarations, and one unit holds the bodies, so an -O0 unit does
 * not compile a copy of each one. */
BLINK_RT_FN void __blink_assert_fail(const char* msg, int line);
BLINK_RT_FN void __blink_assert_fail_eq(const char* msg, const char* expected, const char* actual, int line);
/* The pinned gen0 compiler emits calls to these two, and the code it builds links against this
 * runtime, so they stay until a gen0 pin emits the _user_msg_at forms. */
BLINK_RT_FN void __blink_assert_fail_at(const char* msg, const char* file, int line);
BLINK_RT_FN void __blink_assert_fail_eq_at(const char* msg, const char* expected, const char* actual, const char* file, int line);
BLINK_RT_FN void __blink_assert_fail_user_msg_at(const char* msg, const char* file, int line, const char* user_msg);
BLINK_RT_FN void __blink_assert_fail_eq_user_msg_at(const char* msg, const char* expected, const char* actual, const char* file, int line, const char* user_msg);
BLINK_RT_FN void __blink_assert_fail_intro(const char* assertion, const char* intro, const char* file, int line, int col, const char* user_msg);
BLINK_RT_FN void __blink_test_set_propagate(const char* message, const char* error_type, const char* file, int line, int col);
BLINK_RT_FN void __blink_test_set_skipped(const char* reason);
BLINK_RT_FN void __blink_assert_panics_returned(const char* file, int line, int col);
BLINK_RT_FN void __blink_assert_panics_caught(void);
BLINK_RT_FN void __blink_assert_panics_mismatch(const char* expected, const char* actual, const char* file, int line, int col);
BLINK_RT_FN void blink_test_run_case(const char* label, const char* duplicate, blink_closure* body);
BLINK_RT_FN void blink_test_run(const blink_test_entry* tests, int count, int argc, const char** argv);

/* That unit is the one that defines the runtime storage, except in the stdlib archive: it
 * compiles them in a member of their own, in parallel with its monolith. */
#ifndef BLINK_RUNTIME_DECLS_ONLY
#ifndef BLINK_RUNTIME_TEST_BODIES_APART
#define BLINK_RUNTIME_TEST_BODIES 1
#endif
#endif
#ifdef BLINK_RUNTIME_TEST_BODIES_UNIT
#define BLINK_RUNTIME_TEST_BODIES 1
#endif

#ifdef BLINK_RUNTIME_TEST_BODIES

/* malloc, not blink_strdup, for text kept where the GC does not look: thread-local storage
 * or a malloc'd array. A GC string held only there could be collected. */
BLINK_UNUSED static char* __blink_test_malloc_copy(const char* text) {
    size_t len = strlen(text) + 1;
    char* copy = (char*)malloc(len);
    if (copy == NULL) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    memcpy(copy, text, len);
    return copy;
}

BLINK_UNUSED static void __blink_test_set_user_msg(const char* text) {
    free(__blink_test_fail_user_msg);
    __blink_test_fail_user_msg = NULL;
    if (text == NULL || text[0] == '\0') return;
    __blink_test_fail_user_msg = __blink_test_malloc_copy(text);
}

BLINK_UNUSED static void __blink_test_task_assertion_unwind(const char* text);

/* Spec §2.20: an assertion failure panics. Outside a test run there is no
 * per-test frame to longjmp to, so the failure is an uncaught panic. The
 * runner's panic hook is the marker for a test run. A program's on_panic hook
 * gets the failure at its call, with the message and none of the report's
 * operand lines. Renders the recorded failure the way the runner's human
 * output does. site_file is the file of a call that records no file of its own, for the
 * hook only. */
BLINK_UNUSED static void __blink_assert_fail_uncaught(const char* site_file) {
    /* The fixed part bounds the other fields, which keep their own caps; the user message
     * comes on top so it prints whole. Not malloc, since dispatch may longjmp past a free. */
    size_t cap = BLINK_PA_INTRO_BUF_SIZE + 2048
               + (__blink_test_fail_user_msg ? strlen(__blink_test_fail_user_msg) : 0);
    char* buf = (char*)blink_alloc_atomic((int64_t)cap);
    size_t n = 0;
    if (__blink_test_fail_assertion[0]) {
        if (__blink_test_fail_user_msg) {
            snprintf(buf, cap, "assertion failed: %s: %s", __blink_test_fail_assertion,
                     __blink_test_fail_user_msg);
        } else {
            snprintf(buf, cap, "assertion failed: %s", __blink_test_fail_assertion);
        }
    } else if (__blink_test_fail_user_msg) {
        snprintf(buf, cap, "%s: %s", __blink_test_fail_msg, __blink_test_fail_user_msg);
    } else {
        snprintf(buf, cap, "%s", __blink_test_fail_msg);
    }
    const char* hook_file = __blink_test_fail_file[0] || site_file == NULL ? __blink_test_fail_file : site_file;
    __blink_panic_hook_run(buf, hook_file, __blink_test_fail_line);
    if (__blink_in_request()) {
        /* The server writes one line for a caught panic, so the text has the form of panic(). */
        const char* place = blink_str_format("%s:%d", hook_file, __blink_test_fail_line);
        const char* text = blink_str_format("panic: %s at %s", buf, place);
        blink_request_note_panic(text, buf, place);
        snprintf(buf, cap, "%s", text);
    } else if (__blink_test_fail_assertion[0]) {
        n += snprintf(buf + n, cap - n, "assertion failed: %s", __blink_test_fail_assertion);
        if (__blink_test_fail_user_msg && n < cap) {
            n += snprintf(buf + n, cap - n, "\n    message: %s", __blink_test_fail_user_msg);
        }
        if (__blink_test_fail_intro[0] && n < cap) {
            n += snprintf(buf + n, cap - n, "\n%s", __blink_test_fail_intro);
        }
        if (n < cap) {
            if (__blink_test_fail_file[0]) {
                snprintf(buf + n, cap - n, "\n  --> %s:%d:%d", __blink_test_fail_file,
                         __blink_test_fail_line, __blink_test_fail_col);
            } else {
                snprintf(buf + n, cap - n, "\n  (line %d)", __blink_test_fail_line);
            }
        }
    } else {
        n += snprintf(buf, cap, "%s (line %d)", __blink_test_fail_msg, __blink_test_fail_line);
        if (__blink_test_fail_user_msg && n < cap) {
            snprintf(buf + n, cap - n, "\n    message: %s", __blink_test_fail_user_msg);
        }
    }
    __blink_test_task_assertion_unwind(buf);
    __blink_panic_dispatch(buf);
}

/* Unwind an assertion failure to the frame __blink_test_jmp points to: the
 * per-test frame or a for_each case frame. */
/* When the failure that is now unwinding the test began: a task failure that is older is the
 * result of the test, and this one goes to the other panics. 0 when nothing is unwinding. */

BLINK_RT_FN void __blink_test_hint_fail_time(int64_t ns) { __blink_test_fail_hint_ns = ns; }

BLINK_RT_FN void __blink_test_note_fail_time(void) {
    int64_t hint = __blink_test_fail_hint_ns;
    __blink_test_fail_hint_ns = 0;
    if (__blink_panic_test_hook == NULL || __blink_unwinding || __blink_in_cleanup_drain) return;
    __blink_test_fail_ns = hint ? hint : __blink_now_ns();
}

BLINK_RT_FN int64_t __blink_test_fail_time_ns(void) { return __blink_test_fail_ns; }

BLINK_UNUSED static void __blink_test_unwind(void) {
    /* The frame this goes to is around each cleanup that runs now. */
    __blink_in_cleanup_drain = 0;
    __blink_test_note_fail_time();
    __blink_cleanup_run_to(__blink_test_jmp_mark);
    longjmp(__blink_test_jmp, 1);
}

/* 1 when the cleanup that runs now follows a failure. The cleanup of a skip() does from the time a
 * for_each case failed in it. */
BLINK_UNUSED static int __blink_test_drains_failure(void) {
    return __blink_in_cleanup_drain == BLINK_DRAIN_UNWIND
        || (__blink_in_cleanup_drain == BLINK_DRAIN_SKIP && __blink_test_skip_lost);
}

/* A test reports its first failure. An assertion that fails in a `with`
 * cleanup while an earlier failure or a panic unwinds is a secondary, kept as
 * a cleanup warning the way a panic there is (E0824); any later failure only
 * unwinds. Returns when this failure is the first, so the caller records it. */
BLINK_UNUSED static void __blink_test_fail_unless_first(const char* msg) {
    if (__blink_panic_test_hook == NULL) return;
    if (__blink_test_drains_failure()) __blink_panic_dispatch(msg ? msg : "assertion failed");
    if (__blink_test_failed) __blink_test_unwind();
    /* A skip() in a closure or a block ends only that one. What the test does after it is no
       failure of a cleanup and does not replace the skip. */
    if (__blink_test_skipped == BLINK_SKIP_IN_CLEANUP) __blink_test_skip_clear();
}

/* The file goes to the hook and not to the record: the record of an assert_eq or assert_ne
 * names a line only, and the runner's output keeps that form. */
BLINK_RT_FN void __blink_assert_fail_user_msg_at(const char* msg, const char* file, int line,
                                                 const char* user_msg) {
    __blink_test_fail_unless_first(msg);
    __blink_test_failed = 1;
    __blink_test_fail_cause = BLINK_TEST_CAUSE_ASSERTION;
    if (msg) {
        strncpy(__blink_test_fail_msg, msg, sizeof(__blink_test_fail_msg) - 1);
        __blink_test_fail_msg[sizeof(__blink_test_fail_msg) - 1] = '\0';
    } else {
        __blink_test_fail_msg[0] = '\0';
    }
    __blink_test_fail_line = line;
    __blink_test_fail_assertion[0] = '\0';
    __blink_test_fail_intro[0] = '\0';
    __blink_test_fail_file[0] = '\0';
    __blink_test_fail_col = 0;
    __blink_test_set_user_msg(user_msg);
    __blink_test_fail_expected[0] = '\0';
    __blink_test_fail_actual[0] = '\0';
    if (__blink_panic_test_hook == NULL) __blink_assert_fail_uncaught(file);
    __blink_test_unwind();
}

BLINK_RT_FN void __blink_assert_fail_at(const char* msg, const char* file, int line) {
    __blink_assert_fail_user_msg_at(msg, file, line, NULL);
}

BLINK_RT_FN void __blink_assert_fail(const char* msg, int line) {
    __blink_assert_fail_user_msg_at(msg, NULL, line, NULL);
}

#define BLINK_COPY_OR_EMPTY(dst, src) do { \
    if (src) { \
        strncpy((dst), (src), sizeof(dst) - 1); \
        (dst)[sizeof(dst) - 1] = '\0'; \
    } else { \
        (dst)[0] = '\0'; \
    } \
} while (0)

/* Append a finished for_each case record. status: one of BLINK_TEST_CASE_*.
 * message is the panic message of a panicked case, else NULL. */
BLINK_UNUSED static void blink_record_case(const char* label, int status, const char* message) {
    if (__blink_test_case_records == NULL) return;
    int n = __blink_test_case_record_count;
    if (n >= BLINK_TEST_CASE_INITIAL && (n & (n - 1)) == 0) {
        blink_test_case_record* grown = (blink_test_case_record*)realloc(
            __blink_test_case_records, (size_t)n * 2 * sizeof(blink_test_case_record));
        if (grown == NULL) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
        __blink_test_case_records = grown;
    }
    if (status == BLINK_TEST_CASE_SKIPPED) __blink_test_case_skip_count++;
    blink_test_case_record* r = &__blink_test_case_records[n];
    BLINK_COPY_OR_EMPTY(r->label, label);
    r->status = status;
    r->message = message ? __blink_test_malloc_copy(message) : NULL;
    __blink_test_case_record_count = n + 1;
}

BLINK_UNUSED static void __blink_test_case_records_reset(void) {
    for (int w = 0; w < __blink_test_case_record_count; w++) {
        free(__blink_test_case_records[w].message);
    }
    __blink_test_case_record_count = 0;
    __blink_test_case_skip_count = 0;
    __blink_test_case_was_stopped = 0;
}

/* assert_eq failure: like __blink_assert_fail but also records the separately
 * rendered expected (RHS) and actual (LHS) operands for spec §8.10 JSON. */
BLINK_RT_FN void __blink_assert_fail_eq_user_msg_at(const char* msg,
                                                    const char* expected,
                                                    const char* actual,
                                                    const char* file,
                                                    int line,
                                                    const char* user_msg) {
    __blink_test_fail_unless_first(msg);
    __blink_test_failed = 1;
    __blink_test_fail_cause = BLINK_TEST_CAUSE_ASSERTION;
    BLINK_COPY_OR_EMPTY(__blink_test_fail_msg, msg);
    __blink_test_fail_line = line;
    __blink_test_fail_assertion[0] = '\0';
    __blink_test_fail_intro[0] = '\0';
    __blink_test_fail_file[0] = '\0';
    __blink_test_fail_col = 0;
    __blink_test_set_user_msg(user_msg);
    BLINK_COPY_OR_EMPTY(__blink_test_fail_expected, expected);
    BLINK_COPY_OR_EMPTY(__blink_test_fail_actual, actual);
    if (__blink_panic_test_hook == NULL) __blink_assert_fail_uncaught(file);
    __blink_test_unwind();
}

BLINK_RT_FN void __blink_assert_fail_eq_at(const char* msg,
                                           const char* expected,
                                           const char* actual,
                                           const char* file,
                                           int line) {
    __blink_assert_fail_eq_user_msg_at(msg, expected, actual, file, line, NULL);
}

BLINK_RT_FN void __blink_assert_fail_eq(const char* msg,
                                        const char* expected,
                                        const char* actual,
                                        int line) {
    __blink_assert_fail_eq_user_msg_at(msg, expected, actual, NULL, line, NULL);
}

BLINK_RT_FN void __blink_assert_fail_intro(const char* assertion,
                                           const char* intro,
                                           const char* file,
                                           int line, int col,
                                           const char* user_msg) {
    char msg[sizeof(__blink_test_fail_msg)];
    if (assertion && assertion[0]) {
        snprintf(msg, sizeof(msg), "assertion failed: %s", assertion);
    } else {
        snprintf(msg, sizeof(msg), "assertion failed");
    }
    __blink_test_fail_unless_first(msg);
    __blink_test_failed = 1;
    __blink_test_fail_cause = BLINK_TEST_CAUSE_ASSERTION;
    memcpy(__blink_test_fail_msg, msg, sizeof(msg));
    __blink_test_fail_line = line;
    __blink_test_fail_col = col;
    BLINK_COPY_OR_EMPTY(__blink_test_fail_assertion, assertion);
    BLINK_COPY_OR_EMPTY(__blink_test_fail_intro, intro);
    BLINK_COPY_OR_EMPTY(__blink_test_fail_file, file);
    __blink_test_set_user_msg(user_msg);
    __blink_test_fail_expected[0] = '\0';
    __blink_test_fail_actual[0] = '\0';
    if (__blink_panic_test_hook == NULL) __blink_assert_fail_uncaught(NULL);
    __blink_test_unwind();
}

/* Spec §2.20: ?-in-test propagation. No longjmp — caller emits `return;`
 * so cleanup destructors run for in-scope `with` bindings. */
BLINK_RT_FN void __blink_test_set_propagate(const char* message,
                                            const char* error_type,
                                            const char* file,
                                            int line, int col) {
    if (__blink_test_failed) return;
    __blink_test_failed = 1;
    __blink_test_fail_cause = "propagated_error";
    BLINK_COPY_OR_EMPTY(__blink_test_fail_error_message, message);
    BLINK_COPY_OR_EMPTY(__blink_test_fail_error_type, error_type);
    snprintf(__blink_test_fail_msg, sizeof(__blink_test_fail_msg),
             "propagated %s: %s",
             (error_type && error_type[0]) ? error_type : "error",
             (message && message[0]) ? message : "");
    __blink_test_fail_line = line;
    __blink_test_fail_col = col;
    BLINK_COPY_OR_EMPTY(__blink_test_fail_file, file);
    __blink_test_fail_assertion[0] = '\0';
    __blink_test_fail_intro[0] = '\0';
    __blink_test_set_user_msg(NULL);
    __blink_test_fail_expected[0] = '\0';
    __blink_test_fail_actual[0] = '\0';
}

/* No longjmp — caller emits `return;` so cleanup destructors run. A skip
 * after the test already failed ends the test but keeps the failure. */
BLINK_RT_FN void __blink_test_set_skipped(const char* reason) {
    if (__blink_test_failed) return;
    /* A skip() after one that ended only a closure leaves the blocks that are open now. */
    if (__blink_test_skipped != BLINK_SKIP_IN_CLEANUP) __blink_test_skip_mark = __blink_panic_cleanup_top;
    /* The first skip gives the reason: a cleanup of it can call skip() too. */
    if (__blink_test_skipped) return;
    __blink_test_skipped = BLINK_SKIP_LEAVES;
    BLINK_COPY_OR_EMPTY(__blink_test_skip_reason, reason);
}

/* The cleanup stack is down to `top`. */
BLINK_RT_FN void __blink_test_skip_passed(size_t top) {
    if (top < __blink_test_skip_mark) __blink_test_skip_mark = top;
}

/* Run the exit of a `with` while a skip() is set. A block that ended (ok) or that opened after the
 * skip() is not left by it, and its exit is as any other. In the exit of a block that the skip()
 * leaves, a panic is a cleanup panic (E0824): the skip stays the result and the next exit runs. A
 * failed assertion there is the first failure and goes to the frame of the test, the case or the
 * task, which puts the thunk state back. */
BLINK_RT_FN void __blink_cleanup_leave_skip(void* state, void (*run)(void*, int), int ok) {
    /* With no frame to jump to, no block is on the stack. */
    int on_stack = __blink_panic_armed || __blink_panic_test_hook != NULL;
    int left = !ok && (!on_stack || __blink_panic_cleanup_top < __blink_test_skip_mark);
    __blink_test_skip_passed(__blink_panic_cleanup_top);
    if (!left) { run(state, ok); return; }
    int prev_drain = __blink_in_cleanup_drain;
    struct blink_scope* prev_floor = __blink_cleanup_floor;
    jmp_buf prev_thunk_jmp;
    memcpy(prev_thunk_jmp, __blink_cleanup_thunk_jmp, sizeof(jmp_buf));
    size_t prev_thunk_mark = __blink_cleanup_thunk_mark;
    __blink_test_skipped = BLINK_SKIP_IN_CLEANUP;
    __blink_in_cleanup_drain = BLINK_DRAIN_SKIP;
    __blink_cleanup_thunk_mark = __blink_panic_cleanup_top;
    if (setjmp(__blink_cleanup_thunk_jmp) == 0) {
        run(state, ok);
    } else {
        __blink_cleanup_floor = prev_floor;
    }
    if (__blink_test_skipped) __blink_test_skipped = BLINK_SKIP_LEAVES;
    __blink_in_cleanup_drain = prev_drain;
    __blink_cleanup_thunk_mark = prev_thunk_mark;
    memcpy(__blink_cleanup_thunk_jmp, prev_thunk_jmp, sizeof(jmp_buf));
}

/* Spec §2.20 — assert_panics failures. Both reuse __blink_assert_fail_intro,
 * so they land in the existing __blink_test_fail_* record + JSON/human render
 * with zero new runner code, and longjmp to the per-test runner frame. */

/* E0831 — the block returned normally instead of panicking. */
/* The block caught a panic. A failure that began before it and is the result of the test ends
 * the test now. */
BLINK_RT_FN void __blink_assert_panics_caught(void) {
    if (__blink_panic_test_hook == NULL || !__blink_test_failed) return;
    __blink_test_hint_fail_time(__blink_test_fail_ns);
    __blink_test_unwind();
}

BLINK_RT_FN void __blink_assert_panics_returned(const char* file, int line, int col) {
    __blink_assert_fail_intro(
        "assert_panics: expected the block to panic, but it returned normally",
        "", file, line, col, "");
}

/* E0832 — the block panicked but the message lacked the matching substring.
 * Renders the expected substring + the FULL actual panic message + origin. */
BLINK_RT_FN void __blink_assert_panics_mismatch(const char* expected,
                                                const char* actual,
                                                const char* file,
                                                int line, int col) {
    char __intro[BLINK_PA_INTRO_BUF_SIZE];
    snprintf(__intro, sizeof(__intro),
             "  expected panic message to contain: %s\n  actual panic message: %s",
             expected ? expected : "",
             actual ? actual : "");
    __blink_assert_fail_intro(
        "assert_panics: panic message did not contain the expected substring",
        __intro, file, line, col, "");
}

BLINK_UNUSED static int __blink_test_cause_is_panic(const char* cause) {
    return cause && strcmp(cause, BLINK_TEST_CAUSE_PANIC) == 0;
}

BLINK_UNUSED static int __blink_test_is_panicked(void) {
    return __blink_test_failed && __blink_test_cause_is_panic(__blink_test_fail_cause);
}

/* Record a panic that escaped a test body or a for_each case, unless the
 * test already failed. The runtime knows only the message, not where the
 * panic fired, so the record keeps no line. */
BLINK_UNUSED static void __blink_test_note_panic(const char* msg) {
    if (__blink_test_failed) return;
    __blink_test_failed = 1;
    __blink_test_fail_cause = BLINK_TEST_CAUSE_PANIC;
    BLINK_COPY_OR_EMPTY(__blink_test_fail_msg, msg);
    __blink_test_fail_error_message[0] = '\0';
    __blink_test_fail_error_type[0] = '\0';
    __blink_test_fail_line = 0;
    __blink_test_fail_assertion[0] = '\0';
    __blink_test_fail_intro[0] = '\0';
    __blink_test_fail_file[0] = '\0';
    __blink_test_fail_col = 0;
    __blink_test_set_user_msg(NULL);
    __blink_test_fail_expected[0] = '\0';
    __blink_test_fail_actual[0] = '\0';
}

/* Installed as __blink_panic_test_hook by blink_test_run. An uncaught panic in
 * a test body lands here instead of terminating the binary: record it and
 * longjmp to the per-test frame so the runner reports PANIC and continues with
 * the next test. */
BLINK_UNUSED static void __blink_test_panic_handler(const char* msg) {
    __blink_test_note_panic(msg);
    __blink_cleanup_restore_to(__blink_test_jmp_mark);
    longjmp(__blink_test_jmp, 1);
}

/* The failure record of a test, saved while a for_each case runs, so the test
 * reports the first case that failed. */
typedef struct {
    const char* cause;
    int line;
    int col;
    char msg[sizeof(__blink_test_fail_msg)];
    char expected[sizeof(__blink_test_fail_expected)];
    char actual[sizeof(__blink_test_fail_actual)];
    char assertion[sizeof(__blink_test_fail_assertion)];
    char intro[sizeof(__blink_test_fail_intro)];
    char file[sizeof(__blink_test_fail_file)];
    char* user_msg;
    char error_type[sizeof(__blink_test_fail_error_type)];
    char error_message[sizeof(__blink_test_fail_error_message)];
    char case_label[sizeof(__blink_test_case_label)];
} blink_test_fail_record;

BLINK_UNUSED static void __blink_test_fail_record_save(blink_test_fail_record* r) {
    r->cause = __blink_test_fail_cause;
    r->line = __blink_test_fail_line;
    r->col = __blink_test_fail_col;
    memcpy(r->msg, __blink_test_fail_msg, sizeof(r->msg));
    memcpy(r->expected, __blink_test_fail_expected, sizeof(r->expected));
    memcpy(r->actual, __blink_test_fail_actual, sizeof(r->actual));
    memcpy(r->assertion, __blink_test_fail_assertion, sizeof(r->assertion));
    memcpy(r->intro, __blink_test_fail_intro, sizeof(r->intro));
    memcpy(r->file, __blink_test_fail_file, sizeof(r->file));
    r->user_msg = __blink_test_fail_user_msg;
    __blink_test_fail_user_msg = NULL;
    memcpy(r->error_type, __blink_test_fail_error_type, sizeof(r->error_type));
    memcpy(r->error_message, __blink_test_fail_error_message, sizeof(r->error_message));
    memcpy(r->case_label, __blink_test_case_label, sizeof(r->case_label));
}

BLINK_UNUSED static void __blink_test_fail_record_restore(blink_test_fail_record* r) {
    __blink_test_fail_cause = r->cause;
    __blink_test_fail_line = r->line;
    __blink_test_fail_col = r->col;
    memcpy(__blink_test_fail_msg, r->msg, sizeof(r->msg));
    memcpy(__blink_test_fail_expected, r->expected, sizeof(r->expected));
    memcpy(__blink_test_fail_actual, r->actual, sizeof(r->actual));
    memcpy(__blink_test_fail_assertion, r->assertion, sizeof(r->assertion));
    memcpy(__blink_test_fail_intro, r->intro, sizeof(r->intro));
    memcpy(__blink_test_fail_file, r->file, sizeof(r->file));
    free(__blink_test_fail_user_msg);
    __blink_test_fail_user_msg = r->user_msg;
    r->user_msg = NULL;
    memcpy(__blink_test_fail_error_type, r->error_type, sizeof(r->error_type));
    memcpy(__blink_test_fail_error_message, r->error_message, sizeof(r->error_message));
    memcpy(__blink_test_case_label, r->case_label, sizeof(r->case_label));
}

/* What a task that ends in a failed assertion or a skip() hands to its scope (spec §4.13: a
 * failed assertion or a skip() that leaves a scope stops the tasks, and the test that opened
 * the scope takes the outcome, not a panic). */
typedef struct {
    int kind;
    /* Set when a scope raises the outcome of one of its tasks, so it is not a new failure. */
    int raised;
    /* When it happened: the cleanups run after it and can take long. */
    int64_t ns;
    char text[BLINK_PANIC_MSG_SIZE];
    char reason[sizeof(__blink_test_skip_reason)];
    blink_test_fail_record rec;
} blink_task_outcome;

BLINK_UNUSED static void __blink_test_task_outcome_release(blink_task_outcome* o) {
    if (o == NULL) return;
    free(o->rec.user_msg);
    free(o);
}

BLINK_UNUSED static blink_task_outcome* __blink_test_task_outcome_new(int kind, const char* text) {
    blink_task_outcome* o = (blink_task_outcome*)calloc(1, sizeof(blink_task_outcome));
    if (o == NULL) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    o->kind = kind;
    o->ns = __blink_now_ns();
    BLINK_COPY_OR_EMPTY(o->text, text);
    return o;
}

/* An assertion that fails on a task thread, which has no test frame of its own, leaves the task
 * at once, as a stop does, and does not enter panic dispatch: an assert_panics block in the task
 * would take it there. Outside a task body there is no frame to leave and the caller panics. */
BLINK_UNUSED static void __blink_test_task_assertion_unwind(const char* text) {
    /* In a cleanup that runs during an unwind the failure is a secondary one: the caller goes to
       panic dispatch, which keeps it as a cleanup warning. */
    if (__blink_task_stop == NULL) return;
    blink_task_outcome* o = __blink_test_task_outcome_new(BLINK_TASK_OUTCOME_ASSERT, text);
    __blink_test_fail_record_save(&o->rec);
    __blink_test_failed = 0;
    if (__blink_in_cleanup_drain == BLINK_DRAIN_UNWIND) {
        /* Kept for the task body: it is the outcome only if a skip() alone stopped the scope. A
           cleanup of a skip that panicked is unwinding here: its panic came first. */
        if (__blink_test_task_drain_failure == NULL && __blink_test_skipped != BLINK_SKIP_IN_CLEANUP) __blink_test_task_drain_failure = o;
        else __blink_test_task_outcome_release(o);
        return;
    }
    __blink_test_task_outcome_release((blink_task_outcome*)__blink_test_task_pending);
    __blink_test_task_pending = o;
    __blink_test_skip_clear();
    __blink_in_cleanup_drain = 0;
    __blink_cleanup_run_to(__blink_task_stop_mark);
    longjmp(*__blink_task_stop, 2);
}

/* The skip state of a pool thread belongs to one task: a skip that a panic or a stop cut short
 * must not skip the next task of the thread. A thread that runs a test keeps its own state, so an
 * inline run on an awaiter changes nothing. */
BLINK_RT_FN void __blink_test_task_state_reset(void) {
    if (__blink_panic_test_hook != NULL) return;
    __blink_test_skip_clear();
}

/* A task that runs inline on a thread keeps the skip of the code it interrupted: that skip is
 * on its way out of the cleanup that waits for the task. */
BLINK_RT_FN void __blink_test_skip_save(blink_skip_state* st) {
    st->skipped = __blink_test_skipped;
    st->mark = __blink_test_skip_mark;
    st->lost = __blink_test_skip_lost;
    memcpy(st->reason, __blink_test_skip_reason, sizeof(st->reason));
}

BLINK_RT_FN void __blink_test_skip_restore(const blink_skip_state* st) {
    if (__blink_panic_test_hook != NULL) return;
    __blink_test_skipped = st->skipped;
    __blink_test_skip_mark = st->mark;
    __blink_test_skip_lost = st->lost;
    memcpy(__blink_test_skip_reason, st->reason, sizeof(st->reason));
}

/* A task that runs inline under a cleanup of a failed test starts with no failure, as on its own
 * thread: its own failed assertion clears the flag and writes over the record. NULL when the
 * thread has no failure. */
BLINK_RT_FN void* __blink_test_failure_set_aside(void) {
    if (!__blink_test_failed) return NULL;
    blink_test_fail_record* r = (blink_test_fail_record*)malloc(sizeof(blink_test_fail_record));
    if (r == NULL) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    __blink_test_fail_record_save(r);
    __blink_test_failed = 0;
    return r;
}

BLINK_RT_FN void __blink_test_failure_put_back(void* failure) {
    if (failure == NULL) return;
    __blink_test_fail_record_restore((blink_test_fail_record*)failure);
    __blink_test_failed = 1;
    free(failure);
}

/* The outcome of a skip() of this thread that is on its way out of the enclosing function, with
 * the skip left in place; NULL when there is none. */
BLINK_RT_FN void* __blink_test_skip_pending_outcome(void) {
    if (!__blink_test_skipped) return NULL;
    char text[BLINK_PANIC_MSG_SIZE];
    snprintf(text, sizeof(text), "skip: %s", __blink_test_skip_reason);
    blink_task_outcome* o = __blink_test_task_outcome_new(BLINK_TASK_OUTCOME_SKIP, text);
    BLINK_COPY_OR_EMPTY(o->reason, __blink_test_skip_reason);
    return o;
}

/* The state of a skip() of this thread: 0, BLINK_SKIP_LEAVES or BLINK_SKIP_IN_CLEANUP. */
BLINK_RT_FN int __blink_test_skip_state(void) {
    return __blink_test_skipped;
}

/* A failure that replaces the skip of this thread: the runner must report the failure. */
BLINK_RT_FN void __blink_test_skip_clear(void) {
    __blink_test_skipped = 0;
    __blink_test_skip_lost = 0;
    __blink_test_skip_reason[0] = '\0';
}

BLINK_RT_FN void* __blink_test_task_take_drain_failure(void) {
    void* o = __blink_test_task_drain_failure;
    __blink_test_task_drain_failure = NULL;
    return o;
}

BLINK_RT_FN void* __blink_test_task_take_outcome(void) {
    void* o = __blink_test_task_pending;
    __blink_test_task_pending = NULL;
    return o;
}

/* A task that returned after skip(): the flag is thread state of the task thread, and is read and
 * cleared here whatever the outcome of the task was. */
BLINK_RT_FN void* __blink_test_task_skip_outcome(void) {
    int skipped = __blink_test_skipped;
    __blink_test_skipped = 0;
    if (!skipped || __blink_panic_test_hook != NULL) return NULL;
    char text[BLINK_PANIC_MSG_SIZE];
    snprintf(text, sizeof(text), "skip: %s", __blink_test_skip_reason);
    blink_task_outcome* o = __blink_test_task_outcome_new(BLINK_TASK_OUTCOME_SKIP, text);
    BLINK_COPY_OR_EMPTY(o->reason, __blink_test_skip_reason);
    __blink_test_skip_reason[0] = '\0';
    return o;
}

BLINK_RT_FN int __blink_test_task_outcome_kind(void* o) { return ((blink_task_outcome*)o)->kind; }
BLINK_RT_FN int __blink_test_task_outcome_raised(void* o) { return ((blink_task_outcome*)o)->raised; }
BLINK_RT_FN int64_t __blink_test_task_outcome_ns(void* o) { return ((blink_task_outcome*)o)->ns; }
BLINK_RT_FN const char* __blink_test_task_outcome_text(void* o) { return ((blink_task_outcome*)o)->text; }
BLINK_RT_FN void __blink_test_task_outcome_free(void* o) { __blink_test_task_outcome_release((blink_task_outcome*)o); }

/* The scope of a stopped task ends, and its opener raises the outcome. On the thread of the test
 * the outcome is the result of the test, and an assert_panics block around the scope does not
 * see it. On a task thread it goes on to the scope of that task. Returns only where the caller
 * must raise a panic instead. */
BLINK_RT_FN void __blink_test_task_outcome_raise(void* p, const char* cause) {
    blink_task_outcome* o = (blink_task_outcome*)p;
    if (__blink_in_cleanup_drain == BLINK_DRAIN_SKIP && !__blink_test_drains_failure()) {
        if (o->kind == BLINK_TASK_OUTCOME_SKIP) {
            /* A second skip ends only this cleanup, with no entry: the first one is the result. */
            __blink_test_task_outcome_release(o);
            __blink_test_hint_fail_time(0);
            __blink_cleanup_run_to(__blink_cleanup_thunk_mark);
            longjmp(__blink_cleanup_thunk_jmp, 1);
        }
        __blink_in_cleanup_drain = 0;
        __blink_test_skip_clear();
    }
    if (__blink_panic_test_hook == NULL) {
        if (__blink_task_stop == NULL || __blink_in_cleanup_drain) { __blink_test_task_outcome_release(o); return; }
        __blink_test_task_outcome_release((blink_task_outcome*)__blink_test_task_pending);
        o->raised = 1;
        __blink_test_task_pending = o;
        __blink_test_hint_fail_time(0);
        __blink_cleanup_run_to(__blink_task_stop_mark);
        longjmp(*__blink_task_stop, 2);
    }
    if (__blink_in_cleanup_drain) { __blink_test_task_outcome_release(o); return; }
    if (o->kind == BLINK_TASK_OUTCOME_SKIP) {
        if (!__blink_test_failed) {
            __blink_test_skipped = BLINK_SKIP_LEAVES;
            /* The unwind below runs the cleanups; no block is left by a return. */
            __blink_test_skip_mark = 0;
            BLINK_COPY_OR_EMPTY(__blink_test_skip_reason, o->reason);
        }
    } else if (!__blink_test_failed) {
        __blink_test_fail_record_restore(&o->rec);
        __blink_test_failed = 1;
        /* A failure wins over a skip() that is already on its way out; the reason is dropped. */
        __blink_test_skipped = 0;
        __blink_test_skip_reason[0] = '\0';
    }
    __blink_test_task_outcome_release(o);
    /* The cleanups end the open scopes and the `with` blocks from the inside out, so no scope is
       ended before them. */
    __blink_test_note_fail_time();
    __blink_cleanup_run_to(__blink_test_jmp_mark);
    blink_scopes_abandon(cause, __blink_test_case_scopes);
    longjmp(__blink_test_jmp, 1);
}

/* The text of the failure the test holds now, as it reads in the other panics; NULL when none. */
static char* __blink_test_inflight_text(void) {
    if (!__blink_test_failed) return NULL;
    size_t cap = 256 + strlen(__blink_test_fail_msg) + strlen(__blink_test_fail_assertion)
               + (__blink_test_fail_user_msg ? strlen(__blink_test_fail_user_msg) : 0);
    char* text = (char*)blink_alloc_atomic((int64_t)cap);
    if (__blink_test_fail_assertion[0] && __blink_test_fail_user_msg)
        snprintf(text, cap, "assertion failed: %s: %s", __blink_test_fail_assertion, __blink_test_fail_user_msg);
    else if (__blink_test_fail_assertion[0])
        snprintf(text, cap, "assertion failed: %s", __blink_test_fail_assertion);
    else if (__blink_test_fail_user_msg)
        snprintf(text, cap, "%s: %s", __blink_test_fail_msg, __blink_test_fail_user_msg);
    else
        snprintf(text, cap, "%s", __blink_test_fail_msg);
    return text;
}

/* The earlier failure `first` (began at `first_ns`) becomes the failure the test holds, with its
 * record `outcome` when it was a failed assertion. */
static void __blink_test_take_earlier(const char* first, void* outcome, int64_t first_ns) {
    __blink_test_skip_clear();
    if (outcome) {
        blink_task_outcome* o = (blink_task_outcome*)outcome;
        __blink_test_fail_record_restore(&o->rec);
        __blink_test_failed = 1;
        __blink_test_task_outcome_release(o);
    } else {
        __blink_test_failed = 0;
        __blink_test_note_panic(first);
    }
    __blink_test_fail_ns = first_ns;
}

/* A scope that an unwind leaves holds a task failure that began before the failure that
 * unwinds. That earlier failure becomes the in-flight one and the later one goes to the other
 * panics. Returns 1 when it did, with `outcome` consumed. */
BLINK_RT_FN int __blink_test_swap_inflight(const char* first, void* outcome, int64_t first_ns) {
    if (__blink_panic_test_hook == NULL) return 0;
    if (__blink_test_failed) {
        if (__blink_test_is_panicked() && outcome != NULL) return 0;
        __blink_other_panic_push_at(__blink_test_inflight_text(), __blink_test_fail_ns);
        __blink_test_take_earlier(first, outcome, first_ns);
        return 1;
    }
    if (!__blink_panic_armed) return 0;
    if (outcome != NULL) {
        /* A task assertion that began before the caught panic: the block takes the panic, the
           assertion is the result of the test, and the block's landing ends the test. */
        __blink_other_panic_push_at(__blink_panic_msg, __blink_test_fail_ns);
        __blink_test_take_earlier(first, outcome, first_ns);
        return 1;
    }
    __blink_other_panic_push_at(__blink_panic_msg, __blink_test_fail_ns);
    snprintf(__blink_panic_msg, BLINK_PANIC_MSG_SIZE, "%s", first);
    __blink_test_fail_ns = first_ns;
    return 1;
}

/* A test body that a failed assertion left, with scopes still open: they are stopped and joined
 * before the next test, and a task failure that came before the assertion is the result of the
 * test (spec 4.13, more than one outcome). The assertion goes to the other panics. */
BLINK_UNUSED static void __blink_test_settle_scopes(void* limit) {
    void* earlier = NULL;
    int64_t first_ns = 0;
    const char* first = blink_scopes_abandon_first(__blink_test_inflight_text(), &earlier, &first_ns, limit);
    if (!first || !__blink_test_failed) {
        if (earlier) __blink_test_task_outcome_free(earlier);
        return;
    }
    __blink_test_take_earlier(first, earlier, first_ns);
}

/* The state of the test around a for_each case. */
typedef struct {
    const char* label;
    jmp_buf jmp;
    size_t jmp_mark;
    void* scopes;
    int failed;
    blink_test_fail_record record;
    int skipped;
    size_t skip_mark;
    int skip_lost;
    char skip_reason[sizeof(__blink_test_skip_reason)];
} blink_test_case_outer;

BLINK_UNUSED static void __blink_test_case_outer_save(blink_test_case_outer* o) {
    memcpy(o->jmp, __blink_test_jmp, sizeof(jmp_buf));
    o->jmp_mark = __blink_test_jmp_mark;
    o->scopes = __blink_test_case_scopes;
    o->failed = __blink_test_failed;
    __blink_test_fail_record_save(&o->record);
    o->skipped = __blink_test_skipped;
    o->skip_mark = __blink_test_skip_mark;
    o->skip_lost = __blink_test_skip_lost;
    memcpy(o->skip_reason, __blink_test_skip_reason, sizeof(o->skip_reason));
}

/* No outcome of its own: a stop left the case. */
#define BLINK_TEST_CASE_STOPPED (-1)

/* Records the case and gives the test its state back. */
BLINK_UNUSED static void __blink_test_case_end(blink_test_case_outer* o, int status) {
    memcpy(__blink_test_jmp, o->jmp, sizeof(jmp_buf));
    __blink_test_jmp_mark = o->jmp_mark;
    __blink_test_case_scopes = o->scopes;

    /* The parent takes the most severe case (spec §8.10.2); a case of the same
     * severity as the parent's record does not replace it, so the first wins. */
    int case_severity = status == BLINK_TEST_CASE_PANICKED ? 2 : status == BLINK_TEST_CASE_FAILED ? 1 : 0;
    int prev_severity = !o->failed ? 0 : __blink_test_cause_is_panic(o->record.cause) ? 2 : 1;
    const char* panic_message = status == BLINK_TEST_CASE_PANICKED ? __blink_test_fail_msg : NULL;
    if (status == BLINK_TEST_CASE_STOPPED) __blink_test_case_was_stopped = 1;
    else blink_record_case(o->label, status, panic_message);
    if (case_severity > prev_severity) {
        __blink_test_failed = 1;
    } else {
        __blink_test_failed = o->failed;
        __blink_test_fail_record_restore(&o->record);
    }
    free(o->record.user_msg);
    /* The cases ran in a cleanup of a skip: their failure is the first of the test. */
    if (case_severity > 0 && o->skipped == BLINK_SKIP_IN_CLEANUP) o->skip_lost = 1;
    __blink_test_skipped = o->skipped;
    __blink_test_skip_mark = o->skip_mark;
    __blink_test_skip_lost = o->skip_lost;
    if (status != BLINK_TEST_CASE_SKIPPED || o->skip_reason[0]) {
        memcpy(__blink_test_skip_reason, o->skip_reason, sizeof(o->skip_reason));
    }
}

/* A stop of a scope around the for_each jumps past the end of the case. The scope raises its
 * failure into the frame of the test, so that frame must be back by then. A failure that the
 * case had before the stop still counts. */
BLINK_UNUSED static void __blink_test_case_stopped_run(void* state, int ok) {
    (void)ok;
    __blink_test_case_end((blink_test_case_outer*)state,
        !__blink_test_failed ? BLINK_TEST_CASE_STOPPED
        : __blink_test_is_panicked() ? BLINK_TEST_CASE_PANICKED : BLINK_TEST_CASE_FAILED);
}

/* Run one for_each case in its own catch frame and record it (spec §8.10.2).
 * The frame is the one assert_panics opens, so `with` cleanups push while the
 * case runs and a panic drains them to the case's mark. A second frame on
 * __blink_test_jmp catches assertion failures, which unwind there and never
 * reach panic dispatch. A non-empty `duplicate` is the message of a repeated
 * label: the case panics with it before its body runs. The test takes the
 * failure record of its most severe case, panicked over failed, and the first
 * such case when two tie; it keeps its own skip state, and the runner decides
 * whether every case skipped. Outside a test run there is no
 * test to record into, so the case runs as plain code and a failure ends the
 * program. */
BLINK_RT_FN void blink_test_run_case(const char* label, const char* duplicate, blink_closure* body) {
    if (__blink_panic_test_hook == NULL) {
        if (duplicate && duplicate[0]) { __blink_panic_dispatch(duplicate); }
        ((void (*)(const blink_closure*))body->fn_ptr)(body);
        return;
    }
    blink_test_case_outer outer;
    outer.label = label;
    __blink_test_case_outer_save(&outer);
    int prev_armed = __blink_panic_armed;
    size_t prev_top = __blink_panic_cleanup_top;
    /* Below the marks of the case: a failure of the case itself does not run it. */
    __blink_cleanup_push_restore(&outer, __blink_test_case_stopped_run);

    __blink_panic_frame frame;
    __blink_panic_frame_enter(&frame);
    __blink_test_jmp_mark = __blink_panic_cleanup_top;
    __blink_test_failed = 0;
    __blink_test_skip_lost = 0;
    __blink_test_skipped = 0;
    BLINK_COPY_OR_EMPTY(__blink_test_case_label, label);
    int status;
    void* scopes_at_case = blink_scopes_mark();
    __blink_test_case_scopes = scopes_at_case;
    __blink_test_fail_ns = 0;
    if (setjmp(__blink_panic_jmp) != 0) {
        __blink_test_note_panic(__blink_panic_msg);
        status = __blink_test_is_panicked() ? BLINK_TEST_CASE_PANICKED : BLINK_TEST_CASE_FAILED;
    } else if (setjmp(__blink_test_jmp) != 0) {
        /* A skip() in a task of the case unwinds here too. */
        status = __blink_test_is_panicked() ? BLINK_TEST_CASE_PANICKED
               : !__blink_test_failed && __blink_test_skipped ? BLINK_TEST_CASE_SKIPPED
               : BLINK_TEST_CASE_FAILED;
    } else {
        if (duplicate && duplicate[0]) { __blink_panic_dispatch(duplicate); }
        ((void (*)(const blink_closure*))body->fn_ptr)(body);
        status = __blink_test_is_panicked() ? BLINK_TEST_CASE_PANICKED
               : __blink_test_failed ? BLINK_TEST_CASE_FAILED
               : __blink_test_skipped ? BLINK_TEST_CASE_SKIPPED
               : BLINK_TEST_CASE_PASSED;
    }

    if (status == BLINK_TEST_CASE_FAILED || status == BLINK_TEST_CASE_PANICKED) {
        __blink_test_settle_scopes(scopes_at_case);
        status = __blink_test_is_panicked() ? BLINK_TEST_CASE_PANICKED : BLINK_TEST_CASE_FAILED;
    }

    /* An assertion that fails inside a nested assert_panics unwinds past that
     * frame's leave, so the catch state is put back by value, not by count. */
    __blink_panic_frame_leave(&frame);
    __blink_panic_armed = prev_armed;
    __blink_panic_cleanup_top = prev_top;
    __blink_test_case_end(&outer, status);
}

/* One test record as JSON text. The runner builds each record here once, then writes
 * it to the --test-json document on stdout and as a line of the --test-report file, so
 * the two never differ. It grows as needed, so it never cuts a record. */
BLINK_UNUSED static char* __blink_test_rec = NULL;
BLINK_UNUSED static size_t __blink_test_rec_len = 0;
BLINK_UNUSED static size_t __blink_test_rec_cap = 0;

BLINK_UNUSED static void __blink_test_rec_reserve(size_t more) {
    if (__blink_test_rec_len + more + 1 <= __blink_test_rec_cap) return;
    size_t cap = __blink_test_rec_cap ? __blink_test_rec_cap : 1024;
    while (cap < __blink_test_rec_len + more + 1) cap *= 2;
    char* grown = (char*)realloc(__blink_test_rec, cap);
    if (grown == NULL) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    __blink_test_rec = grown;
    __blink_test_rec_cap = cap;
}

BLINK_UNUSED static void __blink_test_rec_reset(void) {
    __blink_test_rec_reserve(0);
    __blink_test_rec_len = 0;
    __blink_test_rec[0] = '\0';
}

BLINK_UNUSED static void __blink_test_rec_putc(char c) {
    __blink_test_rec_reserve(1);
    __blink_test_rec[__blink_test_rec_len++] = c;
    __blink_test_rec[__blink_test_rec_len] = '\0';
}

BLINK_UNUSED static void __blink_test_rec_puts(const char* s) {
    size_t n = strlen(s);
    __blink_test_rec_reserve(n);
    memcpy(__blink_test_rec + __blink_test_rec_len, s, n + 1);
    __blink_test_rec_len += n;
}

BLINK_UNUSED static void __blink_test_rec_printf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    __blink_test_rec_reserve((size_t)n);
    va_start(ap, fmt);
    vsnprintf(__blink_test_rec + __blink_test_rec_len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    __blink_test_rec_len += (size_t)n;
}

/* A duration as JSON number text, in the Float text form (sections/03_types.md §3.6
 * *One form everywhere*). A duration is finite, so the text is always a JSON number. */
typedef struct { char s[33]; } __blink_test_ms_text;
BLINK_UNUSED static __blink_test_ms_text __blink_test_ms(double ms) {
    __blink_test_ms_text t;
    int64_t n = blink_float_text(t.s, ms);
    t.s[n] = 0;
    return t;
}

BLINK_UNUSED static void __blink_test_rec_duration(double ms) {
    __blink_test_rec_puts(",\"duration_ms\":");
    __blink_test_rec_puts(__blink_test_ms(ms).s);
}

/* Write `s` to the record as one JSON string, quotes included. Every string a user wrote
 * (a test name, a tag, a message, a path) reaches the report through this: one quote,
 * backslash or byte below 0x20 written raw makes the whole document unparseable. It
 * never cuts a string; a string copied into a fixed-size record buffer before it
 * reaches here can still be cut, even inside a multi-byte char. A reader refuses a line
 * that is not strict UTF-8, so a byte that does not start a whole, valid UTF-8 char
 * goes out as U+FFFD. */
BLINK_UNUSED static size_t __blink_test_utf8_char_len(const unsigned char* p) {
    unsigned char c = p[0];
    size_t n;
    unsigned char lo = 0x80, hi = 0xBF;
    if (c >= 0xC2 && c <= 0xDF) n = 2;
    else if (c >= 0xE0 && c <= 0xEF) {
        n = 3;
        if (c == 0xE0) lo = 0xA0;
        if (c == 0xED) hi = 0x9F;
    } else if (c >= 0xF0 && c <= 0xF4) {
        n = 4;
        if (c == 0xF0) lo = 0x90;
        if (c == 0xF4) hi = 0x8F;
    } else return 0;
    if (p[1] < lo || p[1] > hi) return 0;
    for (size_t i = 2; i < n; i++) {
        if (p[i] < 0x80 || p[i] > 0xBF) return 0;
    }
    return n;
}

BLINK_UNUSED static void __blink_test_print_json_str(const char* s) {
    __blink_test_rec_putc('"');
    for (const unsigned char* p = (const unsigned char*)(s ? s : ""); *p; p++) {
        unsigned char c = *p;
        if (c >= 0x80) {
            size_t n = __blink_test_utf8_char_len(p);
            if (n == 0) {
                __blink_test_rec_puts("\\ufffd");
                continue;
            }
            for (size_t i = 0; i < n; i++) __blink_test_rec_putc((char)p[i]);
            p += n - 1;
            continue;
        }
        if (c == '"' || c == '\\') { __blink_test_rec_putc('\\'); __blink_test_rec_putc((char)c); }
        else if (c == '\n') __blink_test_rec_puts("\\n");
        else if (c == '\r') __blink_test_rec_puts("\\r");
        else if (c == '\t') __blink_test_rec_puts("\\t");
        else if (c < 0x20) __blink_test_rec_printf("\\u%04x", c);
        else __blink_test_rec_putc((char)c);
    }
    __blink_test_rec_putc('"');
}

/* The --test-report file: blink test reads it while the binary runs and after it ends.
 * Each line goes out in one write(2), so a reader sees whole lines once it sees the
 * newline. Lines: `start` as a test begins, `test` (the record) as it ends, and `end`
 * with the summary once every test ran. A file with no `end` line is a run the binary
 * did not finish. O_CLOEXEC keeps a program that a test starts from writing to it. */
BLINK_UNUSED static int __blink_test_report_fd = -1;

BLINK_UNUSED static void __blink_test_report_write(const char* data, size_t len) {
    if (__blink_test_report_fd < 0) return;
    while (len > 0) {
        ssize_t w = write(__blink_test_report_fd, data, len);
        if (w < 0) {
            if (errno == EINTR) continue;
            return;
        }
        data += w;
        len -= (size_t)w;
    }
}

/* Writes the record buffer, which holds `{...}`, as a report line of kind `kind`. */
BLINK_UNUSED static void __blink_test_report_record(const char* kind) {
    if (__blink_test_report_fd < 0) return;
    size_t klen = strlen(kind);
    size_t body = __blink_test_rec_len > 0 ? __blink_test_rec_len - 1 : 0;
    char* line = (char*)malloc(klen + body + 16);
    if (line == NULL) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    size_t n = 0;
    memcpy(line + n, "{\"record\":\"", 11); n += 11;
    memcpy(line + n, kind, klen); n += klen;
    line[n++] = '"';
    if (body > 1) line[n++] = ',';
    if (body > 1) { memcpy(line + n, __blink_test_rec + 1, body - 1); n += body - 1; }
    line[n++] = '}';
    line[n++] = '\n';
    __blink_test_report_write(line, n);
    free(line);
}

/* A test record goes to the --test-json document and to the report. `index` counts the
 * records written so far, for the comma between the document's records. */
BLINK_UNUSED static void __blink_test_emit_record(int json_output, int index) {
    if (json_output) {
        if (index > 1) putchar(',');
        fputs(__blink_test_rec, stdout);
    }
    __blink_test_report_record("test");
}

BLINK_UNUSED static int __blink_test_has_tag(const blink_test_entry* test, const char* tag) {
    for (int t = 0; t < test->tag_count; t++) {
        if (strcmp(test->tags[t], tag) == 0) return 1;
    }
    return 0;
}

BLINK_UNUSED static void __blink_test_print_tags_json(const blink_test_entry* test) {
    __blink_test_rec_printf(",\"tags\":[");
    for (int t = 0; t < test->tag_count; t++) {
        if (t > 0) __blink_test_rec_printf(",");
        __blink_test_print_json_str(test->tags[t]);
    }
    __blink_test_rec_printf("]");
}

/* E0824: emit the secondary cleanup-panic warnings captured during
 * this test's armed unwind as a `cleanup_warnings[]` array. Additive — a
 * cleanup panic does not by itself change pass/fail (the original panic already
 * set the status), so this rides whatever record branch is active. Buffered
 * messages past the cap were dropped at capture time; the count still reflects
 * the true total, so emit a synthetic overflow marker for the lost remainder. */
BLINK_UNUSED static void __blink_test_print_cleanup_warnings_json(void) {
    if (__blink_cleanup_warning_count <= 0) { return; }
    int n = __blink_cleanup_warning_count;
    int shown = n < BLINK_CLEANUP_WARN_MAX ? n : BLINK_CLEANUP_WARN_MAX;
    __blink_test_rec_printf(",\"cleanup_warnings\":[");
    for (int w = 0; w < shown; w++) {
        if (w > 0) __blink_test_rec_printf(",");
        __blink_test_rec_printf("{\"code\":\"E0824\",\"message\":");
        __blink_test_print_json_str(__blink_cleanup_warnings[w]);
        __blink_test_rec_printf("}");
    }
    if (n > BLINK_CLEANUP_WARN_MAX) {
        __blink_test_rec_printf(",{\"code\":\"E0824\",\"message\":\"... %d more cleanup panic(s) dropped (buffer cap %d)\"}",
               n - BLINK_CLEANUP_WARN_MAX, BLINK_CLEANUP_WARN_MAX);
    }
    __blink_test_rec_printf("]");
}

/* The panics of spawned tasks that came after the first outcome. Absent when there are none. */
BLINK_UNUSED static void __blink_test_print_other_panics_json(void) {
    if (__blink_other_panic_count <= 0) { return; }
    int n = __blink_other_panic_count;
    int shown = n < BLINK_OTHER_PANIC_MAX ? n : BLINK_OTHER_PANIC_MAX;
    __blink_test_rec_printf(",\"other_panics\":[");
    for (int w = 0; w < shown; w++) {
        if (w > 0) __blink_test_rec_printf(",");
        __blink_test_rec_printf("{\"message\":");
        __blink_test_print_json_str(__blink_other_panics[w]);
        __blink_test_rec_printf("}");
    }
    if (n > BLINK_OTHER_PANIC_MAX) {
        __blink_test_rec_printf(",{\"message\":\"... %d more panic(s) dropped (buffer cap %d)\"}",
               n - BLINK_OTHER_PANIC_MAX, BLINK_OTHER_PANIC_MAX);
    }
    __blink_test_rec_printf("]");
}

BLINK_UNUSED static void __blink_test_print_other_panics_human(void) {
    if (__blink_other_panic_count <= 0) { return; }
    int n = __blink_other_panic_count;
    int shown = n < BLINK_OTHER_PANIC_MAX ? n : BLINK_OTHER_PANIC_MAX;
    for (int w = 0; w < shown; w++) {
        fprintf(stderr, "  also panicked: %s\n", __blink_other_panics[w]);
    }
    if (n > BLINK_OTHER_PANIC_MAX) {
        fprintf(stderr, "  also panicked: ... %d more panic(s) dropped (buffer cap %d)\n",
                n - BLINK_OTHER_PANIC_MAX, BLINK_OTHER_PANIC_MAX);
    }
}

/* Human-readable counterpart: one `warning: E0824 ...` line per captured
 * cleanup panic, printed under the test's result line. */
BLINK_UNUSED static void __blink_test_print_cleanup_warnings_human(void) {
    if (__blink_cleanup_warning_count <= 0) { return; }
    int n = __blink_cleanup_warning_count;
    int shown = n < BLINK_CLEANUP_WARN_MAX ? n : BLINK_CLEANUP_WARN_MAX;
    for (int w = 0; w < shown; w++) {
        fprintf(stderr, "  warning: E0824 cleanup panicked during unwind: %s\n",
                __blink_cleanup_warnings[w]);
    }
    if (n > BLINK_CLEANUP_WARN_MAX) {
        fprintf(stderr, "  warning: E0824 ... %d more cleanup panic(s) dropped (buffer cap %d)\n",
                n - BLINK_CLEANUP_WARN_MAX, BLINK_CLEANUP_WARN_MAX);
    }
}

/* Emit the accumulated for_each case records as a `cases[]` array.
 * Comma-prefixed per the field convention so it rides whatever record branch is
 * active. Early-return when no cases ran (plain tests emit no field). */
BLINK_UNUSED static void __blink_test_print_case_records_json(void) {
    if (__blink_test_case_record_count <= 0) { return; }
    __blink_test_rec_printf(",\"cases\":[");
    for (int w = 0; w < __blink_test_case_record_count; w++) {
        const blink_test_case_record* r = &__blink_test_case_records[w];
        if (w > 0) __blink_test_rec_printf(",");
        const char* st = r->status == BLINK_TEST_CASE_FAILED ? "failed"
                       : r->status == BLINK_TEST_CASE_SKIPPED ? "skipped"
                       : r->status == BLINK_TEST_CASE_PANICKED ? "panicked"
                       : "passed";
        __blink_test_rec_printf("{\"label\":"); __blink_test_print_json_str(r->label);
        __blink_test_rec_printf(",\"status\":\"%s\"", st);
        if (r->message) { __blink_test_rec_printf(",\"message\":"); __blink_test_print_json_str(r->message); }
        __blink_test_rec_printf("}");
    }
    __blink_test_rec_printf("]");
}

/* The test.failing fields of a record of any status (spec §8.10.6). */
BLINK_UNUSED static void __blink_test_print_xfail_json(const blink_test_entry* t) {
    if (!t->expected_fail) return;
    __blink_test_rec_printf(",\"expected_fail\":true");
    if (t->xfail_reason) {
        __blink_test_rec_printf(",\"xfail_reason\":"); __blink_test_print_json_str(t->xfail_reason);
    }
}

BLINK_RT_FN void blink_test_run(const blink_test_entry* tests, int count, int argc, const char** argv) {
    const char* filter = NULL;
    const char* tags_filter = NULL;
    int json_output = 0;
    /* --test-quiet: the runner prints nothing of its own, so what the binary writes is what
     * its tests print. blink test --json reads the results from the report and passes the
     * rest on. */
    int quiet = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--test-filter") == 0 && i + 1 < argc) {
            filter = argv[++i];
        } else if (strcmp(argv[i], "--test-tags") == 0 && i + 1 < argc) {
            tags_filter = argv[++i];
        } else if (strcmp(argv[i], "--test-json") == 0) {
            json_output = 1;
        } else if (strcmp(argv[i], "--test-quiet") == 0) {
            quiet = 1;
        } else if (strcmp(argv[i], "--test-report") == 0 && i + 1 < argc) {
            const char* report_path = argv[++i];
            __blink_test_report_fd = open(report_path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0600);
            if (__blink_test_report_fd < 0) {
                fprintf(stderr, "error: cannot open test report '%s': %s\n", report_path, strerror(errno));
                exit(2);
            }
        }
    }

    /* Line-buffer stdout so each per-test line flushes on its trailing
     * newline and survives a later C-level crash (SIGSEGV / _exit / forwarded
     * SIGTERM) that bypasses the atexit flush. Must precede every printf here. */
    setvbuf(stdout, NULL, _IOLBF, 0);
    int human = !json_output && !quiet;

    __blink_panic_test_hook = __blink_test_panic_handler;
    __blink_panic_hook_mark_test_run();
    if (__blink_test_case_records == NULL) {
        __blink_test_case_records = (blink_test_case_record*)calloc(BLINK_TEST_CASE_INITIAL, sizeof(blink_test_case_record));
        if (__blink_test_case_records == NULL) { fprintf(stderr, "blink: out of memory\n"); exit(1); }
    }

    int pass = 0, fail = 0, panicked = 0, skip = 0, total = 0;
    double total_ms = 0.0;

    if (json_output) printf("{\"results\":[");

    for (int i = 0; i < count; i++) {
        if (filter && !strstr(tests[i].name, filter)) continue;
        if (tags_filter && !__blink_test_has_tag(&tests[i], tags_filter)) continue;
        if (tests[i].skip) { skip++; total++;
            {
                __blink_test_rec_reset();
                __blink_test_rec_printf("{\"name\":"); __blink_test_print_json_str(tests[i].name);
                __blink_test_rec_printf(",\"status\":\"skipped\"");
                __blink_test_rec_duration(0.0);
                __blink_test_print_tags_json(&tests[i]);
                __blink_test_print_xfail_json(&tests[i]);
                __blink_test_rec_printf("}");
                __blink_test_emit_record(json_output, total);
            }
            if (human) {
                printf("test %s ... \033[33mskipped\033[0m\n", tests[i].name);
            }
            continue;
        }
        total++;
        __blink_test_failed = 0;
        __blink_test_fail_msg[0] = '\0';
        __blink_test_fail_line = 0;
        __blink_test_fail_assertion[0] = '\0';
        __blink_test_fail_intro[0] = '\0';
        __blink_test_fail_file[0] = '\0';
        __blink_test_fail_col = 0;
        __blink_test_set_user_msg(NULL);
        __blink_test_fail_expected[0] = '\0';
        __blink_test_fail_actual[0] = '\0';
        __blink_test_case_label[0] = '\0';
        __blink_test_jmp_mark = 0;
        __blink_test_case_scopes = NULL;
        __blink_test_case_records_reset();
        __blink_test_fail_cause = BLINK_TEST_CAUSE_ASSERTION;
        __blink_test_fail_error_type[0] = '\0';
        __blink_test_fail_error_message[0] = '\0';
        __blink_test_skip_clear();
        /* Reset of the assert_panics catch state (spec §2.20): an E0832 message
         * mismatch fails the test from inside its frame and unwinds straight to
         * the per-test frame, skipping the frame's leave, so the armed count and
         * cleanup mark it set are cleared here before the next test runs. */
        __blink_panic_armed = 0;
        __blink_panic_cleanup_top = 0;
        __blink_panic_cleanup_mark = 0;
        /* Reset the E0824 cleanup-panic capture per test: secondary
         * warnings ride a single record and must not leak into the next. */
        __blink_in_cleanup_drain = 0;
        __blink_cleanup_floor = NULL;
        __blink_panic_frame_floor = NULL;
        __blink_unwinding = 0;
        __blink_cleanup_warning_count = 0;
        __blink_other_panic_count = 0;
        __blink_test_fail_ns = 0;
        __blink_test_fail_hint_ns = 0;
        struct timespec __t0, __t1;
        clock_gettime(CLOCK_MONOTONIC, &__t0);
        __blink_test_rec_reset();
        __blink_test_rec_printf("{\"name\":"); __blink_test_print_json_str(tests[i].name);
        __blink_test_rec_printf("}");
        __blink_test_report_record("start");
        if (setjmp(__blink_test_jmp) == 0) {
            tests[i].fn();
        }
        __blink_test_settle_scopes(NULL);
        if (__blink_test_skip_lost) __blink_test_skip_clear();
        /* A test whose for_each cases all skipped, and that did not fail
         * itself, is skipped with the reason of the first case that skipped. */
        if (!__blink_test_failed && !__blink_test_case_was_stopped && __blink_test_case_record_count > 0
            && __blink_test_case_skip_count == __blink_test_case_record_count) {
            __blink_test_skipped = 1;
        }
        clock_gettime(CLOCK_MONOTONIC, &__t1);
        double dur_ms = (double)(__t1.tv_sec - __t0.tv_sec) * 1000.0
                      + (double)(__t1.tv_nsec - __t0.tv_nsec) / 1000000.0;
        total_ms += dur_ms;
        /* test.failing (§8.10.6): invert observed outcome exactly once
         * for xfail tests. An unexpected pass is synthesized as an assertion
         * failure so it still counts against the suite. An expected red
         * keeps the status it observed for `xfail_observed`. */
        int __blink_test_observed_failed = __blink_test_failed;
        const char* xfail_observed = NULL;
        if (tests[i].expected_fail && !__blink_test_skipped) {
            if (!__blink_test_observed_failed) {
                __blink_test_failed = 1;
                __blink_test_fail_cause = BLINK_TEST_CAUSE_ASSERTION;
                __blink_test_fail_msg[0] = '\0';
                __blink_test_fail_assertion[0] = '\0';
                __blink_test_fail_expected[0] = '\0';
                __blink_test_fail_actual[0] = '\0';
                __blink_test_fail_intro[0] = '\0';
                __blink_test_set_user_msg(NULL);
                snprintf(__blink_test_fail_assertion, sizeof(__blink_test_fail_assertion),
                         "expected failure, got pass");
            } else {
                xfail_observed = __blink_test_is_panicked() ? "panicked" : "failed";
                __blink_test_failed = 0;
            }
        }
        if (__blink_test_skipped) {
            skip++;
            {
                __blink_test_rec_reset();
                __blink_test_rec_printf("{\"name\":"); __blink_test_print_json_str(tests[i].name);
                __blink_test_rec_printf(",\"status\":\"skipped\"");
                if (__blink_test_skip_reason[0]) {
                    __blink_test_rec_printf(",\"reason\":"); __blink_test_print_json_str(__blink_test_skip_reason);
                }
                __blink_test_rec_duration(dur_ms);
                __blink_test_print_tags_json(&tests[i]);
                __blink_test_print_cleanup_warnings_json();
                __blink_test_print_other_panics_json();
                __blink_test_print_case_records_json();
                __blink_test_print_xfail_json(&tests[i]);
                __blink_test_rec_printf("}");
                __blink_test_emit_record(json_output, total);
            }
            if (human) {
                if (__blink_test_skip_reason[0]) {
                    printf("test %s ... \033[33mskipped\033[0m (%s)\n", tests[i].name, __blink_test_skip_reason);
                } else {
                    printf("test %s ... \033[33mskipped\033[0m\n", tests[i].name);
                }
                __blink_test_print_cleanup_warnings_human();
                __blink_test_print_other_panics_human();
            }
            continue;
        }
        if (__blink_test_is_panicked()) {
            panicked++;
            {
                __blink_test_rec_reset();
                __blink_test_rec_printf("{\"name\":"); __blink_test_print_json_str(tests[i].name);
                __blink_test_rec_printf(",\"status\":\"panicked\"");
                if (__blink_test_case_label[0]) {
                    __blink_test_rec_printf(",\"case\":"); __blink_test_print_json_str(__blink_test_case_label);
                }
                __blink_test_rec_printf(",\"message\":"); __blink_test_print_json_str(__blink_test_fail_msg);
                __blink_test_rec_duration(dur_ms);
                __blink_test_print_tags_json(&tests[i]);
                __blink_test_print_cleanup_warnings_json();
                __blink_test_print_other_panics_json();
                __blink_test_print_case_records_json();
                __blink_test_rec_printf("}");
                __blink_test_emit_record(json_output, total);
            }
            if (human) {
                if (__blink_test_case_label[0]) {
                    printf("test %s::case[%s] ... \033[31mPANIC\033[0m\n", tests[i].name, __blink_test_case_label);
                } else {
                    printf("test %s ... \033[31mPANIC\033[0m\n", tests[i].name);
                }
                fprintf(stderr, "  %s\n", __blink_test_fail_msg);
                __blink_test_print_cleanup_warnings_human();
                __blink_test_print_other_panics_human();
            }
        } else if (__blink_test_failed) {
            fail++;
            {
                __blink_test_rec_reset();
                __blink_test_rec_printf("{\"name\":"); __blink_test_print_json_str(tests[i].name);
                __blink_test_rec_printf(",\"status\":\"failed\",\"line\":%d", __blink_test_fail_line);
                __blink_test_rec_printf(",\"cause\":\"%s\"", __blink_test_fail_cause);
                if (__blink_test_case_label[0]) {
                    __blink_test_rec_printf(",\"case\":"); __blink_test_print_json_str(__blink_test_case_label);
                }
                __blink_test_rec_printf(",\"message\":"); __blink_test_print_json_str(__blink_test_fail_msg);
                if (__blink_test_fail_assertion[0]) {
                    __blink_test_rec_printf(",\"assertion\":"); __blink_test_print_json_str(__blink_test_fail_assertion);
                }
                if (__blink_test_fail_expected[0]) {
                    __blink_test_rec_printf(",\"expected\":"); __blink_test_print_json_str(__blink_test_fail_expected);
                }
                if (__blink_test_fail_actual[0]) {
                    __blink_test_rec_printf(",\"actual\":"); __blink_test_print_json_str(__blink_test_fail_actual);
                }
                if (__blink_test_fail_intro[0]) {
                    __blink_test_rec_printf(",\"introspection\":"); __blink_test_print_json_str(__blink_test_fail_intro);
                }
                if (__blink_test_fail_user_msg) {
                    __blink_test_rec_printf(",\"user_message\":"); __blink_test_print_json_str(__blink_test_fail_user_msg);
                }
                if (__blink_test_fail_error_type[0] || __blink_test_fail_error_message[0]) {
                    __blink_test_rec_printf(",\"error\":{\"message\":");
                    __blink_test_print_json_str(__blink_test_fail_error_message);
                    __blink_test_rec_printf(",\"error_type\":");
                    __blink_test_print_json_str(__blink_test_fail_error_type);
                    __blink_test_rec_printf("}");
                }
                if (__blink_test_fail_file[0]) {
                    __blink_test_rec_printf(",\"span\":{\"file\":");
                    __blink_test_print_json_str(__blink_test_fail_file);
                    __blink_test_rec_printf(",\"line\":%d,\"col\":%d}", __blink_test_fail_line, __blink_test_fail_col);
                }
                __blink_test_rec_duration(dur_ms);
                __blink_test_print_tags_json(&tests[i]);
                __blink_test_print_cleanup_warnings_json();
                __blink_test_print_other_panics_json();
                __blink_test_print_case_records_json();
                __blink_test_print_xfail_json(&tests[i]);
                __blink_test_rec_printf("}");
                __blink_test_emit_record(json_output, total);
            }
            if (human) {
                if (__blink_test_case_label[0]) {
                    printf("test %s::case[%s] ... \033[31mFAIL\033[0m\n", tests[i].name, __blink_test_case_label);
                } else {
                    printf("test %s ... \033[31mFAIL\033[0m\n", tests[i].name);
                }
                if (__blink_test_fail_assertion[0]) {
                    fprintf(stderr, "  assertion failed: %s\n", __blink_test_fail_assertion);
                    if (__blink_test_fail_user_msg) {
                        fprintf(stderr, "    message: %s\n", __blink_test_fail_user_msg);
                    }
                    if (__blink_test_fail_intro[0]) {
                        fprintf(stderr, "%s\n", __blink_test_fail_intro);
                    }
                    if (__blink_test_fail_file[0]) {
                        fprintf(stderr, "  --> %s:%d:%d\n",
                                __blink_test_fail_file,
                                __blink_test_fail_line,
                                __blink_test_fail_col);
                    } else {
                        fprintf(stderr, "  (line %d)\n", __blink_test_fail_line);
                    }
                } else if (__blink_test_fail_msg[0]) {
                    if (__blink_test_fail_line) {
                        fprintf(stderr, "  %s (line %d)\n", __blink_test_fail_msg, __blink_test_fail_line);
                    } else {
                        fprintf(stderr, "  %s\n", __blink_test_fail_msg);
                    }
                    if (__blink_test_fail_user_msg) {
                        fprintf(stderr, "    message: %s\n", __blink_test_fail_user_msg);
                    }
                }
                __blink_test_print_cleanup_warnings_human();
                __blink_test_print_other_panics_human();
            }
        } else {
            pass++;
            {
                __blink_test_rec_reset();
                __blink_test_rec_printf("{\"name\":"); __blink_test_print_json_str(tests[i].name);
                __blink_test_rec_printf(",\"status\":\"passed\"");
                __blink_test_rec_duration(dur_ms);
                __blink_test_print_tags_json(&tests[i]);
                __blink_test_print_cleanup_warnings_json();
                __blink_test_print_other_panics_json();
                __blink_test_print_case_records_json();
                __blink_test_print_xfail_json(&tests[i]);
                if (xfail_observed) {
                    __blink_test_rec_printf(",\"xfail_observed\":\"%s\"", xfail_observed);
                    if (strcmp(xfail_observed, "panicked") == 0) {
                        __blink_test_rec_printf(",\"message\":"); __blink_test_print_json_str(__blink_test_fail_msg);
                    }
                }
                __blink_test_rec_printf("}");
                __blink_test_emit_record(json_output, total);
            }
            if (human) {
                printf("test %s ... \033[32mok\033[0m\n", tests[i].name);
                __blink_test_print_cleanup_warnings_human();
                __blink_test_print_other_panics_human();
            }
        }
    }

    if (json_output) {
        printf("],\"summary\":{\"total\":%d,\"passed\":%d,\"failed\":%d,\"panicked\":%d,\"skipped\":%d,\"duration_ms\":%s}}\n",
               total, pass, fail, panicked, skip, __blink_test_ms(total_ms).s);
    } else if (human) {
        printf("\n%d passed, %d failed", pass, fail);
        if (panicked > 0) printf(", %d panicked", panicked);
        if (skip > 0) printf(", %d skipped", skip);
        printf(" (of %d)\n", total);
    }
    __blink_test_rec_reset();
    __blink_test_rec_printf("{\"summary\":{\"total\":%d,\"passed\":%d,\"failed\":%d,\"panicked\":%d,\"skipped\":%d,\"duration_ms\":%s}}",
                            total, pass, fail, panicked, skip, __blink_test_ms(total_ms).s);
    __blink_test_report_record("end");
    /* Dev knob: a signal after the end line, so a test can prove that blink test calls a
     * binary that ends by a signal aborted even when its report is whole. */
    const char* raise_after = getenv("BLINK_DEV_TEST_RAISE_AFTER_REPORT");
    if (raise_after != NULL && raise_after[0] != '\0') {
        fflush(stdout);
        raise(atoi(raise_after));
    }
    if (fail + panicked > 0) exit(1);
}

#endif /* BLINK_RUNTIME_TEST_BODIES */

#endif
