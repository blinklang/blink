/* A spawn that finds a full queue waits until the queue is shorter. A stop of its scope must end
   that wait. In a Blink program the queue gets shorter at the same time, so the effect of the stop
   alone cannot be seen there. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "runtime.h"
#include <stdio.h>

static int go = 0;
static int stopped_the_wait = 0;
static blink_scope around;

static void hold_the_slot(void* arg) {
    (void)arg;
    while (!__atomic_load_n(&go, __ATOMIC_ACQUIRE)) sched_yield();
}

static int spawns_that_wait(void) {
    pthread_mutex_lock(&__blink_pool->mutex);
    int n = __blink_pool->queue_waiters;
    pthread_mutex_unlock(&__blink_pool->mutex);
    return n;
}

static int wait_for_count(int want) {
    int64_t limit = blink_chan_now_ns() + 10LL * 1000000000LL;
    while (spawns_that_wait() != want) {
        if (blink_chan_now_ns() > limit) return 0;
        sched_yield();
    }
    return 1;
}

/* A thread outside the pool holds no slot, so its spawns do not wait for a shorter queue. */
static void* fill(void* arg) {
    (void)arg;
    for (int i = 0; i < 2 * BLINK_SPAWN_QUEUE_MAX; i++) {
        blink_threadpool_submit_task(__blink_pool, hold_the_slot, NULL, blink_handle_new());
    }
    return NULL;
}

static void* stop_the_scope(void* arg) {
    (void)arg;
    if (wait_for_count(1)) {
        blink_scope_stop(&around, "stop it");
        stopped_the_wait = wait_for_count(0);
    }
    __atomic_store_n(&go, 1, __ATOMIC_RELEASE);
    return NULL;
}

int main(void) {
    GC_INIT();
    GC_allow_register_threads();
    __blink_pool = blink_threadpool_init(1);
    memset(&around, 0, sizeof around);
    pthread_mutex_init(&around.mu, NULL);

    pthread_t t;
    pthread_create(&t, NULL, fill, NULL);
    pthread_join(t, NULL);
    pthread_create(&t, NULL, stop_the_scope, NULL);
    __blink_scope_cur = &around;
    pthread_mutex_lock(&__blink_pool->mutex);
    int gave_the_slot = blink_spawn_make_room_locked(__blink_pool);
    pthread_mutex_unlock(&__blink_pool->mutex);
    __blink_scope_cur = NULL;
    pthread_join(t, NULL);

    if (!gave_the_slot) fprintf(stderr, "the spawn did not wait\n");
    if (!stopped_the_wait) fprintf(stderr, "the stop did not end the wait of the spawn\n");
    return gave_the_slot && stopped_the_wait ? 0 : 1;
}
