/* A task that calls skip() returns, and its wrapper sets the result of the handle. A joiner that
   sees the handle end closes the scope, so the scope must have the skip by then. No Blink program
   can hold the moment between the two steps open, so the task fn here waits in it. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "runtime.h"
#include <stdio.h>

static int failures = 0;
#define CHECK(cond, what) do { \
    if (!(cond)) { fprintf(stderr, "%s\n", what); failures++; } \
} while (0)

typedef struct {
    blink_handle* handle;
    int skips;
} job;

static void run_job(void* arg) {
    job* j = (job*)arg;
    if (j->skips) __blink_test_set_skipped("no database");
    blink_handle_set_result(j->handle, (void*)j);
    struct timespec hold = { 0, 200L * 1000000L };
    nanosleep(&hold, NULL);
}

/* The status the handle ends with; the scope is read right after, as a scope exit reads it. */
static int end_of(int skips, const char** cause) {
    blink_scope* s = (blink_scope*)blink_alloc_shared(sizeof(blink_scope));
    job* j = (job*)blink_alloc_shared(sizeof(job));
    j->handle = blink_handle_new();
    j->skips = skips;
    memset(s, 0, sizeof *s);
    pthread_mutex_init(&s->mu, NULL);
    s->framed = 1;
    __blink_scope_cur = s;
    blink_threadpool_submit_task(__blink_pool, run_job, j, j->handle);
    __blink_scope_cur = NULL;
    int status;
    while ((status = __atomic_load_n(&j->handle->status, __ATOMIC_ACQUIRE)) == BLINK_HANDLE_RUNNING) sched_yield();
    pthread_mutex_lock(&s->mu);
    *cause = s->cause;
    pthread_mutex_unlock(&s->mu);
    if (status == BLINK_HANDLE_DONE) CHECK(j->handle->result == (void*)j, "a task that ended lost its value");
    return status;
}

static jmp_buf waiter;

/* The way a deadlock panic goes from a task that runs inline to the catch point of its waiter. */
static void leave_for_waiter(void* arg) {
    (void)arg;
    blink_task_inline_unwind();
    longjmp(waiter, 1);
}

/* The status of a handle that gets its result after its inline task was left that way. */
static int end_after_unwind(void) {
    blink_task* t = (blink_task*)blink_alloc_shared(sizeof(blink_task));
    memset(t, 0, sizeof *t);
    t->fn = leave_for_waiter;
    t->framed = 1;
    t->handle = blink_handle_new();
    if (setjmp(waiter) == 0) blink_task_run_inline(t);
    blink_handle_set_result(t->handle, NULL);
    return __atomic_load_n(&t->handle->status, __ATOMIC_ACQUIRE);
}

int main(void) {
    GC_INIT();
    GC_allow_register_threads();
    __blink_pool = blink_threadpool_init(2);
    const char* cause = NULL;

    int status = end_of(1, &cause);
    CHECK(cause != NULL && strcmp(cause, "skip: no database") == 0, "the handle ended before the scope had the skip");
    CHECK(status == BLINK_HANDLE_STOPPED, "a task that skipped has a value");

    status = end_of(0, &cause);
    CHECK(cause == NULL, "a task that returned stopped its scope");
    CHECK(status == BLINK_HANDLE_DONE, "a task that returned has no value");

    CHECK(end_after_unwind() == BLINK_HANDLE_DONE, "the waiter's thread still holds the handle of the task it left");

    if (failures == 0) printf("ok\n");
    fflush(NULL);
    _exit(failures != 0);
}
