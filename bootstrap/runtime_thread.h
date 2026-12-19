#ifndef BLINK_RUNTIME_THREAD_H
#define BLINK_RUNTIME_THREAD_H

#include <pthread.h>
#ifdef __linux__
#include <sched.h>
#endif

/* ── Task queue for thread pool ─────────────────────────────────────── */

typedef struct blink_task {
    void (*fn)(void*);
    void* arg;
    struct blink_task* next;
    struct blink_handle* handle;
} blink_task;

/* Run slots bound how many threads run Blink code at once: one per online CPU, held by a task
   while it runs and given back while it waits for another task (a Blink wait). Workers are
   detached so one that idles out leaves no handle behind; shutdown waits on `workers` reaching
   zero. Every field below is guarded by `mutex`. */
typedef struct {
    int base;
    int workers;
    int idle;
    int queued;
    int slots_free;
    int slot_waiters;
    /* Counters for the deadlock check, each kept under `mutex`. The tasks that run Blink code
       are the slots in use (`base - slots_free`). `blink_waiting` counts tasks in a Blink wait.
       `foreign_waiting` counts tasks in a foreign wait: those that hold a place (`foreign_held`,
       at most the limit) and those that wait for one. Places go out in ticket order. */
    int blink_waiting;
    int foreign_waiting;
    int foreign_held;
    unsigned long ticket_next;
    unsigned long ticket_serve;
    blink_task* queue_head;
    blink_task* queue_tail;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    pthread_cond_t slot_cond;
    pthread_cond_t foreign_cond;
    pthread_cond_t exited_cond;
    int shutdown;
} blink_threadpool;

#define BLINK_POOL_KEEPALIVE_SEC 10

/* ── Handle[T]: async result ────────────────────────────────────────── */

#define BLINK_HANDLE_RUNNING  0
#define BLINK_HANDLE_DONE     1

typedef struct blink_handle {
    pthread_t thread;
    blink_task* task;
    void* result;
    int status;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
} blink_handle;

/* ── Channel[T]: bounded ring buffer for send/recv ──────────────────── */

typedef struct {
    void** buffer;
    /* The sized entry points keep each element inline here, elem_size bytes a slot, so
       "closed and empty" travels in recv's return value and no bit pattern of an element
       can be read as it. */
    char* slots;
    int64_t elem_size;
    int64_t capacity;
    int64_t head;
    int64_t tail;
    int64_t count;
    int closed;
    pthread_mutex_t mutex;
    pthread_cond_t send_cond;
    pthread_cond_t recv_cond;
} blink_channel;

/* 1 while this thread holds a run slot. The main thread takes one in init; a worker takes one
   for each task it runs. A thread outside the pool holds none, so a wait on it gives nothing back. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread int __blink_holds_slot = 0;
  #else
    extern __thread int __blink_holds_slot;
  #endif
#else
static __thread int __blink_holds_slot = 0;
#endif

/* 1 while this thread is inside a foreign wait, so a runtime call made under a wrapped @ffi
   call, or one world operation made of several, is one wait and not two. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread int __blink_in_foreign = 0;
  #else
    extern __thread int __blink_in_foreign;
  #endif
#else
static __thread int __blink_in_foreign = 0;
#endif

/* The most tasks that may be inside a foreign call at once (sections/04_effects.md §4.13) and
   whether the warning for a call that had to queue has been written. The limit is read from
   BLINK_MAX_FOREIGN_WAITS once, before main, by blink_foreign_limit_init. */
#define BLINK_FOREIGN_WAITS_DEFAULT 256
#define BLINK_FOREIGN_WAITS_FLOOR 64
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    int __blink_max_foreign_waits = BLINK_FOREIGN_WAITS_DEFAULT;
    int __blink_foreign_warned = 0;
  #else
    extern int __blink_max_foreign_waits;
    extern int __blink_foreign_warned;
  #endif
#else
static int __blink_max_foreign_waits = BLINK_FOREIGN_WAITS_DEFAULT;
static int __blink_foreign_warned = 0;
#endif

/* Reads BLINK_MAX_FOREIGN_WAITS: ASCII digits only, 64 or more, and no larger than an int
   holds. Anything else is a usage error that stops the program before main with exit code 2,
   as a bad BLINK_TRACE does. Every program calls this, one with no async too. */
BLINK_RT_FN void blink_foreign_limit_init(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_foreign_limit_init(void) {
    const char* env = getenv("BLINK_MAX_FOREIGN_WAITS");
    if (!env) return;
    long long v = 0;
    int ok = env[0] != '\0';
    for (const char* p = env; ok && *p; p++) {
        if (*p < '0' || *p > '9') { ok = 0; break; }
        v = v * 10 + (*p - '0');
        if (v > 2147483647LL) { ok = 0; break; }
    }
    if (ok && v < BLINK_FOREIGN_WAITS_FLOOR) ok = 0;
    if (!ok) {
        fprintf(stderr, "error: BLINK_MAX_FOREIGN_WAITS=\"%s\" is not a count of %d or more\n", env, BLINK_FOREIGN_WAITS_FLOOR);
        exit(2);
    }
    __blink_max_foreign_waits = (int)v;
}
#endif

BLINK_RT_FN void* blink_threadpool_worker(void* arg);
BLINK_RT_FN int blink_threadpool_spawn_worker_locked(blink_threadpool* pool);
BLINK_RT_FN int blink_threadpool_grow_locked(blink_threadpool* pool);
#ifndef BLINK_RUNTIME_DECLS_ONLY
/* Caller holds pool->mutex. A new worker counts as idle at once, so one task is not met by two
   threads. */
BLINK_RT_FN int blink_threadpool_spawn_worker_locked(blink_threadpool* pool) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    int rc = pthread_create(&t, &attr, blink_threadpool_worker, pool);
    pthread_attr_destroy(&attr);
    if (rc != 0) return 0;
    pool->workers++;
    pool->idle++;
    return 1;
}

/* Caller holds pool->mutex. Starts threads until each task that could run now has one; a
   task with no free slot starts none, so CPU-bound work never grows the pool. Returns 0 only
   when a thread was needed, none was idle, and the start failed: the work would wait for
   ever, so the caller panics once it has let go of the lock. */
BLINK_RT_FN int blink_threadpool_grow_locked(blink_threadpool* pool) {
    while (1) {
        int free_now = pool->slots_free - pool->slot_waiters;
        if (free_now < 0) free_now = 0;
        int runnable = pool->queued < free_now ? pool->queued : free_now;
        if (pool->idle >= runnable) break;
        if (!blink_threadpool_spawn_worker_locked(pool)) return pool->idle > 0;
    }
    return 1;
}

BLINK_RT_FN void blink_threadpool_grow_failed(int workers);
BLINK_RT_FN void blink_threadpool_grow_failed(int workers) {
    char msg[160];
    snprintf(msg, sizeof msg, "cannot start a thread for queued tasks (the pool has %d threads)", workers);
    __blink_panic_dispatch(msg);
}

BLINK_RT_FN void* blink_threadpool_worker(void* arg) {
    blink_threadpool* pool = (blink_threadpool*)arg;
    pthread_mutex_lock(&pool->mutex);
    while (1) {
        /* A slot goes to a task that waits for one before it goes to queued work. */
        while (!(pool->queued > 0 && pool->slots_free > pool->slot_waiters)) {
            if (pool->shutdown && pool->queued == 0) goto exit_worker;
            if (pool->workers > pool->base) {
                struct timespec deadline;
                /* A default condvar times against the wall clock; macOS has no way to change that.
                   A clock jump only moves when an idle worker leaves. */
                clock_gettime(CLOCK_REALTIME, &deadline);
                deadline.tv_sec += BLINK_POOL_KEEPALIVE_SEC;
                int rc = pthread_cond_timedwait(&pool->cond, &pool->mutex, &deadline);
                if (rc == ETIMEDOUT && !(pool->queued > 0 && pool->slots_free > pool->slot_waiters) && pool->workers > pool->base) {
                    goto exit_worker;
                }
            } else {
                pthread_cond_wait(&pool->cond, &pool->mutex);
            }
        }
        blink_task* task = pool->queue_head;
        pool->queue_head = task->next;
        if (!pool->queue_head) pool->queue_tail = NULL;
        if (task->handle) task->handle->task = NULL;
        pool->queued--;
        pool->idle--;
        pool->slots_free--;
        __blink_holds_slot = 1;
        int grown = blink_threadpool_grow_locked(pool);
        int n = pool->workers;
        pthread_mutex_unlock(&pool->mutex);
        if (!grown) blink_threadpool_grow_failed(n);
        task->fn(task->arg);
        GC_FREE(task);
        pthread_mutex_lock(&pool->mutex);
        if (__blink_holds_slot) {
            __blink_holds_slot = 0;
            pool->slots_free++;
        }
        pool->idle++;
        if (pool->slot_waiters > 0) pthread_cond_signal(&pool->slot_cond);
        if (pool->queued > 1) pthread_cond_signal(&pool->cond);
    }
exit_worker:
    pool->workers--;
    pool->idle--;
    if (pool->workers == 0) pthread_cond_signal(&pool->exited_cond);
    pthread_mutex_unlock(&pool->mutex);
    return NULL;
}
#endif

/* thread_count is the number of run slots; 0 or less picks the online CPU count. The calling
   thread is the main task and holds one slot. */
BLINK_RT_FN blink_threadpool* blink_threadpool_init(int thread_count);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_threadpool* blink_threadpool_init(int thread_count) {
    if (thread_count <= 0) {
        long n = 0;
#ifdef __linux__
        /* The CPUs this process may run on: taskset and cgroup cpusets lower it. */
        cpu_set_t set;
        if (sched_getaffinity(0, sizeof set, &set) == 0) n = CPU_COUNT(&set);
#endif
        if (n < 1) n = sysconf(_SC_NPROCESSORS_ONLN);
        thread_count = n >= 1 ? (int)n : 1;
    }
    blink_threadpool* pool = (blink_threadpool*)blink_alloc_shared(sizeof(blink_threadpool));
    pool->base = thread_count;
    pool->workers = 0;
    pool->idle = 0;
    pool->queued = 0;
    pool->slots_free = thread_count - 1;
    pool->slot_waiters = 0;
    pool->blink_waiting = 0;
    pool->foreign_waiting = 0;
    pool->foreign_held = 0;
    pool->ticket_next = 0;
    pool->ticket_serve = 0;
    pool->queue_head = NULL;
    pool->queue_tail = NULL;
    pool->shutdown = 0;
    pthread_mutex_init(&pool->mutex, NULL);
    pthread_cond_init(&pool->cond, NULL);
    pthread_cond_init(&pool->slot_cond, NULL);
    pthread_cond_init(&pool->foreign_cond, NULL);
    pthread_cond_init(&pool->exited_cond, NULL);
    __blink_holds_slot = 1;
    pthread_mutex_lock(&pool->mutex);
    for (int i = 0; i < thread_count; i++) {
        if (!blink_threadpool_spawn_worker_locked(pool)) break;
    }
    int n = pool->workers;
    pthread_mutex_unlock(&pool->mutex);
    if (n == 0) blink_threadpool_grow_failed(0);
    return pool;
}
#endif

BLINK_RT_FN void blink_threadpool_submit_task(blink_threadpool* pool, void (*fn)(void*), void* arg, blink_handle* handle);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_threadpool_submit_task(blink_threadpool* pool, void (*fn)(void*), void* arg, blink_handle* handle) {
    blink_task* task = (blink_task*)blink_alloc_shared(sizeof(blink_task));
    task->fn = fn;
    task->arg = arg;
    task->next = NULL;
    task->handle = handle;
    pthread_mutex_lock(&pool->mutex);
    if (pool->queue_tail) {
        pool->queue_tail->next = task;
    } else {
        pool->queue_head = task;
    }
    pool->queue_tail = task;
    if (handle) handle->task = task;
    pool->queued++;
    int grown = blink_threadpool_grow_locked(pool);
    int n = pool->workers;
    pthread_cond_signal(&pool->cond);
    pthread_mutex_unlock(&pool->mutex);
    if (!grown) blink_threadpool_grow_failed(n);
}
#endif

/* The entry a compiler built before submit_task emits: a task with no handle, so an await of
   it waits for a thread to run it. */
BLINK_RT_FN void blink_threadpool_submit(blink_threadpool* pool, void (*fn)(void*), void* arg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_threadpool_submit(blink_threadpool* pool, void (*fn)(void*), void* arg) {
    blink_threadpool_submit_task(pool, fn, arg, NULL);
}
#endif

BLINK_RT_FN void blink_threadpool_shutdown(blink_threadpool* pool);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_threadpool_shutdown(blink_threadpool* pool) {
    pthread_mutex_lock(&pool->mutex);
    pool->shutdown = 1;
    int grown = 1;
    if (__blink_holds_slot) {
        __blink_holds_slot = 0;
        pool->slots_free++;
        if (pool->slot_waiters > 0) pthread_cond_signal(&pool->slot_cond);
        grown = blink_threadpool_grow_locked(pool);
    }
    pthread_cond_broadcast(&pool->cond);
    if (!grown) {
        int n = pool->workers;
        pthread_mutex_unlock(&pool->mutex);
        blink_threadpool_grow_failed(n);
    }
    while (pool->workers > 0) {
        pthread_cond_wait(&pool->exited_cond, &pool->mutex);
    }
    pthread_mutex_unlock(&pool->mutex);
    pthread_mutex_destroy(&pool->mutex);
    pthread_cond_destroy(&pool->cond);
    pthread_cond_destroy(&pool->slot_cond);
    pthread_cond_destroy(&pool->foreign_cond);
    pthread_cond_destroy(&pool->exited_cond);
    GC_FREE(pool);
}
#endif

/* ── Program's one thread pool ──────────────────────────────────────────
   The pool async.spawn submits through. One instance per process: the main
   shim starts it before the program runs and shuts it down after, and
   every spawn site and task wrapper reads this same symbol. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    blink_threadpool* __blink_pool = NULL;
  #else
    extern blink_threadpool* __blink_pool;
  #endif
#else
BLINK_UNUSED static blink_threadpool* __blink_pool = NULL;
#endif

/* ── Waits: give the run slot back ─────────────────────────────────────
   Every Blink wait (handle await, scope join, send on a full buffer, recv on an empty one) calls
   enter before it sleeps and exit after it has let go of its own mutex, so a task that waits holds
   no slot another task needs. A foreign wait (a call that can wait for the world) gives the slot
   back the same way and then takes one of the limited places for foreign calls. Homed handlers
   (sections/04_effects.md §4.15.4) are serviced at enter. `held` is the caller's mutex: enter
   lets go of it before it panics, so a caught panic leaves it free. */
BLINK_RT_FN void blink_slot_give_locked(blink_threadpool* pool);
BLINK_RT_FN void blink_slot_take_locked(blink_threadpool* pool);
BLINK_RT_FN int blink_wait_enter(pthread_mutex_t* held);
BLINK_RT_FN void blink_wait_exit(int entered);
#ifndef BLINK_RUNTIME_DECLS_ONLY
/* Caller holds pool->mutex and the thread holds a slot. */
BLINK_RT_FN void blink_slot_give_locked(blink_threadpool* pool) {
    __blink_holds_slot = 0;
    pool->slots_free++;
}

/* Caller holds pool->mutex. A task that waits for a slot goes before queued work. */
BLINK_RT_FN void blink_slot_take_locked(blink_threadpool* pool) {
    pool->slot_waiters++;
    while (pool->slots_free == 0) {
        pthread_cond_wait(&pool->slot_cond, &pool->mutex);
    }
    pool->slot_waiters--;
    pool->slots_free--;
    __blink_holds_slot = 1;
}

BLINK_RT_FN int blink_wait_enter(pthread_mutex_t* held) {
    blink_threadpool* pool = __blink_pool;
    if (!pool || !__blink_holds_slot) return 0;
    pthread_mutex_lock(&pool->mutex);
    blink_slot_give_locked(pool);
    pool->blink_waiting++;
    int grown = blink_threadpool_grow_locked(pool);
    int n = pool->workers;
    if (pool->slot_waiters > 0) pthread_cond_signal(&pool->slot_cond);
    if (pool->queued > 0) pthread_cond_signal(&pool->cond);
    pthread_mutex_unlock(&pool->mutex);
    if (!grown) {
        pthread_mutex_unlock(held);
        blink_wait_exit(1);
        blink_threadpool_grow_failed(n);
    }
    return 1;
}

BLINK_RT_FN void blink_wait_exit(int entered) {
    if (!entered) return;
    blink_threadpool* pool = __blink_pool;
    pthread_mutex_lock(&pool->mutex);
    pool->blink_waiting--;
    blink_slot_take_locked(pool);
    pthread_mutex_unlock(&pool->mutex);
}
#endif

/* A foreign wait: the call about to run can wait for the world. Enter gives the slot back,
   then takes a place under BLINK_MAX_FOREIGN_WAITS. Past the limit the task waits for a place
   in ticket order, holding no slot, and the first call that queues writes one warning line.
   Exit gives the place back and takes a slot as a Blink wait does. Both return at once in a
   thread that holds no slot (a program with no async, a thread outside the pool) and in a
   call made under another foreign wait of the same thread. */
BLINK_RT_FN int blink_foreign_wait_enter(void);
BLINK_RT_FN void blink_foreign_wait_exit(int entered);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_foreign_wait_enter(void) {
    blink_threadpool* pool = __blink_pool;
    if (!pool || !__blink_holds_slot || __blink_in_foreign) return 0;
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
    unsigned long ticket = pool->ticket_next++;
    int queued = 0;
    while (ticket != pool->ticket_serve || pool->foreign_held >= __blink_max_foreign_waits) {
        if (!queued) {
            queued = 1;
            if (!__blink_foreign_warned) {
                __blink_foreign_warned = 1;
                char msg[200];
                snprintf(msg, sizeof msg,
                    "warning: %d tasks wait in foreign calls (BLINK_MAX_FOREIGN_WAITS=%d); other foreign calls wait for a free place\n",
                    __blink_max_foreign_waits, __blink_max_foreign_waits);
                /* The pool never writes out under its lock. */
                pthread_mutex_unlock(&pool->mutex);
                fputs(msg, stderr);
                pthread_mutex_lock(&pool->mutex);
                continue;
            }
        }
        pthread_cond_wait(&pool->foreign_cond, &pool->mutex);
    }
    pool->ticket_serve++;
    pool->foreign_held++;
    pthread_cond_broadcast(&pool->foreign_cond);
    pthread_mutex_unlock(&pool->mutex);
    __blink_in_foreign = 1;
    return 1;
}

BLINK_RT_FN void blink_foreign_wait_exit(int entered) {
    if (!entered) return;
    blink_threadpool* pool = __blink_pool;
    __blink_in_foreign = 0;
    pthread_mutex_lock(&pool->mutex);
    pool->foreign_held--;
    pool->foreign_waiting--;
    pthread_cond_broadcast(&pool->foreign_cond);
    blink_slot_take_locked(pool);
    pthread_mutex_unlock(&pool->mutex);
}
#endif

/* Runs a queued task on the calling thread as a pool thread would. Defined in
   runtime_trace.h, after the thread-local state it has to set aside. */
BLINK_RT_FN void blink_task_run_inline(void (*fn)(void*), void* arg);

/* ── Handle operations ──────────────────────────────────────────────── */

BLINK_RT_FN blink_handle* blink_handle_new(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_handle* blink_handle_new(void) {
    blink_handle* h = (blink_handle*)blink_alloc_shared(sizeof(blink_handle));
    memset(&h->thread, 0, sizeof(pthread_t));
    h->task = NULL;
    h->result = NULL;
    h->status = BLINK_HANDLE_RUNNING;
    pthread_mutex_init(&h->mutex, NULL);
    pthread_cond_init(&h->cond, NULL);
    return h;
}
#endif

BLINK_RT_FN void blink_handle_set_result(blink_handle* h, void* result);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_handle_set_result(blink_handle* h, void* result) {
    pthread_mutex_lock(&h->mutex);
    h->result = result;
    h->status = BLINK_HANDLE_DONE;
    pthread_cond_broadcast(&h->cond);
    pthread_mutex_unlock(&h->mutex);
}
#endif

BLINK_RT_FN void* blink_handle_await(blink_handle* h);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_handle_await(blink_handle* h) {
    /* A task nobody has started is the one task this waiter needs, so it runs here on the
       waiter's own slot. No other queued task runs inline: one run inside a wait can need the
       waiter to go on. */
    blink_threadpool* pool = __blink_pool;
    if (pool) {
        pthread_mutex_lock(&pool->mutex);
        blink_task* task = h->task;
        if (task) {
            blink_task** link = &pool->queue_head;
            blink_task* prev = NULL;
            while (*link != task) {
                prev = *link;
                link = &prev->next;
            }
            *link = task->next;
            if (pool->queue_tail == task) pool->queue_tail = prev;
            h->task = NULL;
            pool->queued--;
        }
        pthread_mutex_unlock(&pool->mutex);
        if (task) {
            blink_task_run_inline(task->fn, task->arg);
            GC_FREE(task);
        }
    }
    pthread_mutex_lock(&h->mutex);
    int entered = 0;
    while (h->status == BLINK_HANDLE_RUNNING) {
        if (!entered) entered = blink_wait_enter(&h->mutex);
        pthread_cond_wait(&h->cond, &h->mutex);
    }
    void* result = h->result;
    pthread_mutex_unlock(&h->mutex);
    blink_wait_exit(entered);
    return result;
}
#endif

/* ── async.scope exit ───────────────────────────────────────────────── */

/* An async.scope's own handle list, awaited and freed at scope exit: every handle still
 * BLINK_HANDLE_RUNNING is joined, so no spawned task outlives its scope. Handles already
 * done are read straight through by their own .await; awaiting them again is harmless. */
BLINK_RT_FN void blink_async_scope_drain(blink_list* handles);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_async_scope_drain(blink_list* handles) {
    int64_t n = blink_list_len(handles);
    for (int64_t i = 0; i < n; i++) {
        blink_handle* h = (blink_handle*)blink_list_get(handles, i);
        if (h->status == BLINK_HANDLE_RUNNING) {
            blink_handle_await(h);
        }
    }
    blink_list_free(handles);
}
#endif

/* ── Channel operations ─────────────────────────────────────────────── */

BLINK_RT_FN blink_channel* blink_channel_new(int64_t capacity);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_channel* blink_channel_new(int64_t capacity) {
    if (capacity <= 0) capacity = 16;
    blink_channel* ch = (blink_channel*)blink_alloc_shared(sizeof(blink_channel));
    ch->buffer = (void**)blink_alloc_shared(sizeof(void*) * (size_t)capacity);
    ch->capacity = capacity;
    ch->head = 0;
    ch->tail = 0;
    ch->count = 0;
    ch->closed = 0;
    pthread_mutex_init(&ch->mutex, NULL);
    pthread_cond_init(&ch->send_cond, NULL);
    pthread_cond_init(&ch->recv_cond, NULL);
    return ch;
}
#endif

BLINK_RT_FN int blink_channel_send(blink_channel* ch, void* value);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_channel_send(blink_channel* ch, void* value) {
    pthread_mutex_lock(&ch->mutex);
    int entered = 0;
    while (ch->count >= ch->capacity && !ch->closed) {
        if (!entered) entered = blink_wait_enter(&ch->mutex);
        pthread_cond_wait(&ch->send_cond, &ch->mutex);
    }
    if (ch->closed) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        return -1;
    }
    ch->buffer[ch->tail] = value;
    ch->tail = (ch->tail + 1) % ch->capacity;
    ch->count++;
    pthread_cond_signal(&ch->recv_cond);
    pthread_mutex_unlock(&ch->mutex);
    blink_wait_exit(entered);
    return 0;
}
#endif

BLINK_RT_FN void* blink_channel_recv(blink_channel* ch);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_channel_recv(blink_channel* ch) {
    pthread_mutex_lock(&ch->mutex);
    int entered = 0;
    while (ch->count == 0 && !ch->closed) {
        if (!entered) entered = blink_wait_enter(&ch->mutex);
        pthread_cond_wait(&ch->recv_cond, &ch->mutex);
    }
    if (ch->count == 0 && ch->closed) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        return NULL;
    }
    void* value = ch->buffer[ch->head];
    ch->head = (ch->head + 1) % ch->capacity;
    ch->count--;
    pthread_cond_signal(&ch->send_cond);
    pthread_mutex_unlock(&ch->mutex);
    blink_wait_exit(entered);
    return value;
}
#endif

/* The word entry points above are what a compiler built before the sized ones emits;
   they stay until gen0 emits only the sized ones. */

BLINK_RT_FN blink_channel* blink_channel_new_sized(int64_t capacity, int64_t elem_size);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_channel* blink_channel_new_sized(int64_t capacity, int64_t elem_size) {
    blink_channel* ch = blink_channel_new(capacity);
    ch->elem_size = elem_size;
    /* A zero-sized element still needs a nonzero allocation to stay a valid ring. */
    int64_t slot = elem_size > 0 ? elem_size : 1;
    ch->slots = (char*)blink_alloc_shared(slot * ch->capacity);
    return ch;
}
#endif

/* 1 once value is in the channel, 0 when the channel is closed and nothing was sent. */
BLINK_RT_FN int blink_channel_send_open(blink_channel* ch, const void* value);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_channel_send_open(blink_channel* ch, const void* value) {
    pthread_mutex_lock(&ch->mutex);
    int entered = 0;
    while (ch->count >= ch->capacity && !ch->closed) {
        if (!entered) entered = blink_wait_enter(&ch->mutex);
        pthread_cond_wait(&ch->send_cond, &ch->mutex);
    }
    if (ch->closed) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        return 0;
    }
    if (ch->elem_size > 0) memcpy(ch->slots + ch->tail * ch->elem_size, value, (size_t)ch->elem_size);
    ch->tail = (ch->tail + 1) % ch->capacity;
    ch->count++;
    pthread_cond_signal(&ch->recv_cond);
    pthread_mutex_unlock(&ch->mutex);
    blink_wait_exit(entered);
    return 1;
}
#endif

/* A send on a closed channel is a bug in the program, so it panics. The compiler hands the
   panic's message, the send's file and its line apart, and the dispatcher joins them, so a
   send that succeeds builds no sentence. */
BLINK_RT_FN void blink_channel_send_value_parts(blink_channel* ch, const void* value, const char* what,
                                                const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_channel_send_value_parts(blink_channel* ch, const void* value, const char* what,
                                                const char* file, int64_t line) {
    if (!blink_channel_send_open(ch, value)) __blink_panic_dispatch_at(what, file, line);
}
#endif

/* The two entries below are for code built by a compiler from before the parts entry above:
   one takes the whole sentence, the other a format it fills with the file and line. */
BLINK_RT_FN void blink_channel_send_value(blink_channel* ch, const void* value, const char* closed_panic);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_channel_send_value(blink_channel* ch, const void* value, const char* closed_panic) {
    if (!blink_channel_send_open(ch, value)) __blink_panic_dispatch(closed_panic);
}
#endif

BLINK_RT_FN void blink_channel_send_value_at(blink_channel* ch, const void* value, const char* closed_format,
                                             const char* file, int64_t line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_channel_send_value_at(blink_channel* ch, const void* value, const char* closed_format,
                                             const char* file, int64_t line) {
    if (!blink_channel_send_open(ch, value)) __blink_panic_dispatch(blink_str_format(closed_format, file, line));
}
#endif

/* 0 only when the channel is closed and drained; otherwise 1, with the next element copied
   to out. */
BLINK_RT_FN int blink_channel_recv_value(blink_channel* ch, void* out);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_channel_recv_value(blink_channel* ch, void* out) {
    pthread_mutex_lock(&ch->mutex);
    int entered = 0;
    while (ch->count == 0 && !ch->closed) {
        if (!entered) entered = blink_wait_enter(&ch->mutex);
        pthread_cond_wait(&ch->recv_cond, &ch->mutex);
    }
    if (ch->count == 0) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        return 0;
    }
    if (ch->elem_size > 0) memcpy(out, ch->slots + ch->head * ch->elem_size, (size_t)ch->elem_size);
    ch->head = (ch->head + 1) % ch->capacity;
    ch->count--;
    pthread_cond_signal(&ch->send_cond);
    pthread_mutex_unlock(&ch->mutex);
    blink_wait_exit(entered);
    return 1;
}
#endif

/* A second close does nothing: closed is already set and every waiter already woken. */
BLINK_RT_FN void blink_channel_close(blink_channel* ch);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_channel_close(blink_channel* ch) {
    pthread_mutex_lock(&ch->mutex);
    ch->closed = 1;
    pthread_cond_broadcast(&ch->send_cond);
    pthread_cond_broadcast(&ch->recv_cond);
    pthread_mutex_unlock(&ch->mutex);
}
#endif

#endif
