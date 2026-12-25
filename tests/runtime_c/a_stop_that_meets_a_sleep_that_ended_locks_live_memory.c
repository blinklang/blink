/* The stop of a scope copies the mutex, the condition and the queue of each wait, lets go of the
   pool's mutex and locks each one. A sleep can end between the two steps. No Blink program can
   hold that moment open, so a task here takes the copy and uses it after the sleep. */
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
    pthread_mutex_t* mutex;
    pthread_cond_t* cond;
    blink_waitq* queue;
    int found;
} copied_wait;

static void copy_the_sleep_of_main(void* arg) {
    copied_wait* c = (copied_wait*)arg;
    int64_t limit = blink_chan_now_ns() + 10LL * 1000000000LL;
    while (!c->found && blink_chan_now_ns() < limit) {
        pthread_mutex_lock(&__blink_pool->mutex);
        for (blink_wait_rec* r = __blink_pool->waits; r; r = r->next) {
            if (!r->is_main || !r->timed) continue;
            c->mutex = r->mutex;
            c->cond = r->cond;
            c->queue = (blink_waitq*)r->queue;
            c->found = 1;
        }
        pthread_mutex_unlock(&__blink_pool->mutex);
        sched_yield();
    }
}

int main(void) {
    GC_INIT();
    GC_allow_register_threads();
    __blink_pool = blink_threadpool_init(2);
    copied_wait* c = (copied_wait*)blink_alloc_shared(sizeof(copied_wait));
    blink_handle* h = blink_handle_new();
    blink_threadpool_submit_task(__blink_pool, copy_the_sleep_of_main, c, h);
    blink_scope around;
    memset(&around, 0, sizeof around);
    __blink_scope_cur = &around;
    while (!__atomic_load_n(&c->found, __ATOMIC_ACQUIRE)) blink_sleep_scoped(20LL * 1000000LL);
    __blink_scope_cur = NULL;

    CHECK(GC_base(c->mutex) != NULL, "the mutex of a sleep is not in GC memory");
    CHECK(GC_base(c->cond) != NULL, "the condition of a sleep is not in GC memory");
    CHECK(GC_base(c->queue) != NULL, "the queue of a sleep is not in GC memory");
    if (failures == 0) {
        GC_gcollect();
        pthread_mutex_lock(c->mutex);
        blink_waitq_wake_all(c->queue);
        pthread_cond_broadcast(c->cond);
        pthread_mutex_unlock(c->mutex);
        CHECK(__blink_pool->blink_waiting == 0 && c->queue->wake == 0, "a late stop counted a wait that has ended");
        printf("ok\n");
    }
    fflush(NULL);
    _exit(failures != 0);
}
