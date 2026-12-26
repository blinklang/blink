#ifndef BLINK_RUNTIME_THREAD_H
#define BLINK_RUNTIME_THREAD_H

#include <pthread.h>
#include <limits.h>
#include <poll.h>
#ifdef __linux__
#include <sched.h>
#endif

/* ── Task queue for thread pool ─────────────────────────────────────── */

typedef struct blink_task {
    void (*fn)(void*);
    void* arg;
    struct blink_task* next;
    struct blink_handle* handle;
    /* The spawn number the deadlock report names the task by; main is 0. */
    int64_t id;
    /* Set when the task was spawned with a catch frame around it (the spawner's own frame, a
       test run, or the frame of a task that has one). A panic in such a task unwinds the
       task and goes to its handle; with no frame it ends the process where it was raised. */
    int framed;
    /* The async.scope that spawned the task, or NULL: a stop of that scope stops the task. */
    struct blink_scope* scope;
    /* The async.spawn site, for the report of a panic: NULL file when the spawn names none. */
    const char* site_file;
    int64_t site_line;
    int64_t site_col;
} blink_task;
BLINK_RT_FN void blink_task_body(struct blink_task* task);

/* Where a task waits, for the deadlock report. A wait entered through an entry point a
   compiler built before sites existed has no file. */
struct blink_deadlock;
typedef struct blink_wait_rec {
    struct blink_wait_rec* prev;
    struct blink_wait_rec* next;
    int64_t task;
    const char* op;
    const char* file;
    int64_t line;
    int64_t col;
    /* A task that sleeps on an object has its mutex and condition here, so the task that finds a
       deadlock can wake the one that raises it. `doomed` and `report` are written under the
       pool's mutex; a rec that only names an inline run has no mutex and is never chosen. */
    pthread_mutex_t* mutex;
    pthread_cond_t* cond;
    int is_main;
    int doomed;
    /* 1 for a wait that ends with no help from a task (blink_wait_enter_timed). */
    int timed;
    struct blink_deadlock* report;
    struct blink_wait_rec* inline_below;
    /* The scope the waiting thread runs in, so a stop of it can wake the wait. */
    struct blink_scope* scope;
    /* What tells a wait in a cleanup of a task that unwinds or is stopped: the check reads the
       stop itself, because it can come after the wait began. */
    int unwinding;
    struct blink_scope* floor;
    /* The blink_waitq the wait counts in; a stop of the scope moves it from waiting to pending. */
    void* queue;
} blink_wait_rec;

/* What the deadlock check found: the report text and the place of the first wait it lists,
   which the panic hook gets as the panic's place. */
typedef struct blink_deadlock {
    char* text;
    const char* file;
    int64_t line;
    blink_wait_rec* victim;
    pthread_mutex_t* victim_mutex;
    pthread_cond_t* victim_cond;
} blink_deadlock;

/* The tasks that wait on one object (a channel's send side, its recv side, a handle), counted
   under the object's own mutex. `wait` tasks have not been signalled. `wake` tasks have: the
   signaller moved them from the pool's waiting count to its pending count under the same lock
   that changed the object, so a task that is signalled counts as runnable before its thread
   wakes. The tasks of one queue are interchangeable, so counts are enough. */
typedef struct {
    int wait;
    int wake;
} blink_waitq;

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
       at most the limit, and the panic hook) and those that wait for one. Places go out in
       ticket order. */
    int blink_waiting;
    /* Tasks in a Blink wait that has a time limit; such a task wakes with no help, so while
       one exists no deadlock is reported. */
    int timed_waiting;
    /* Tasks signalled out of a Blink wait or leaving one, that have not yet taken a slot. */
    int pending;
    int64_t spawned;
    /* Tasks that wait in a spawn until the queue is shorter; each counts as pending. */
    int queue_waiters;
    blink_wait_rec* waits;
    int deadlocked;
    pthread_t main_thread;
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
    pthread_cond_t queue_cond;
    pthread_cond_t exited_cond;
    int shutdown;
} blink_threadpool;

#define BLINK_POOL_KEEPALIVE_SEC 10

/* ── Handle[T]: async result ────────────────────────────────────────── */

#define BLINK_HANDLE_RUNNING  0
#define BLINK_HANDLE_DONE     1
#define BLINK_HANDLE_PANICKED 2
/* The task never ran to its end: its scope stopped it. `panic` holds the cause of the stop. */
#define BLINK_HANDLE_STOPPED  3

typedef struct blink_handle {
    pthread_t thread;
    blink_task* task;
    /* The spawn site again: `task` is cleared once the task starts, and an await of a stopped
       task names the site. */
    const char* site_file;
    int64_t site_line;
    int64_t site_col;
    void* result;
    int status;
    /* The panic of a task that was caught: its text, kept by the handle so it outlives the
       task's thread. `observed` is set once an await raised it. */
    const char* panic;
    int observed;
    blink_waitq waiters;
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
    /* 1 for the channel of an open process.trap: a signal, not a task, ends a recv on it. */
    int from_signals;
    blink_waitq send_waiters;
    blink_waitq recv_waiters;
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

/* The spawn number of the task this thread runs; 0 for the main task. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread int64_t __blink_task_id = 0;
  #else
    extern __thread int64_t __blink_task_id;
  #endif
#else
static __thread int64_t __blink_task_id = 0;
#endif

/* Set while this thread runs a task that has a catch frame around it, so a task it spawns has one too. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread int __blink_task_framed = 0;
  #else
    extern __thread int __blink_task_framed;
  #endif
#else
static __thread int __blink_task_framed = 0;
#endif

/* The handle of the framed task this thread runs. Its result waits for the end of the task body. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread void* __blink_task_own_handle = NULL;
  #else
    extern __thread void* __blink_task_own_handle;
  #endif
#else
static __thread void* __blink_task_own_handle = NULL;
#endif

/* The innermost wait rec this thread holds for a task it runs inline (see blink_handle_join_op). */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread struct blink_wait_rec* __blink_inline_waits = NULL;
  #else
    extern __thread struct blink_wait_rec* __blink_inline_waits;
  #endif
#else
static __thread struct blink_wait_rec* __blink_inline_waits = NULL;
#endif

/* The frame of the innermost task on this thread, its place on the cleanup stack, and the count of
   unwinds that were under way when it began. A deadlock
   leaves a task that runs inline through it, because the panic belongs to the thread that waits. */
#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread jmp_buf* __blink_task_leave = NULL;
    __thread size_t __blink_task_leave_mark = 0;
    __thread int __blink_task_leave_unwinding = 0;
  #else
    extern __thread jmp_buf* __blink_task_leave;
    extern __thread size_t __blink_task_leave_mark;
    extern __thread int __blink_task_leave_unwinding;
  #endif
#else
static __thread jmp_buf* __blink_task_leave = NULL;
static __thread size_t __blink_task_leave_mark = 0;
static __thread int __blink_task_leave_unwinding = 0;
#endif

/* ── Scope stop (sections/04_effects.md §4.13) ──────────────────────── */

/* An async.scope opened by the framed entry point. A task panic, or an unwind of the scope's
   own body, stops the scope: every task and nested scope under it ends at its next stop point. */
typedef struct blink_scope {
    struct blink_scope* parent;
    struct blink_scope* own_prev;
    const char* file;
    int64_t line;
    int64_t col;
    int stop;
    int drained;
    int ended;
    int64_t owner_task;
    int framed;
    int unwind_at_open;
    int skip_at_open;
    const char* cause;
    int64_t cause_ns;
    blink_list* others;
    blink_list* warnings;
    pthread_mutex_t mu;
    size_t mark;
    /* The HTTP request the scope runs for, or NULL. */
    struct blink_request* request;
    blink_list* tasks;
    /* The length of `tasks` at which the next adopt drops the handles of tasks that ended. */
    int64_t next_sweep;
    void* outcome;
    int outcome_kind;
    int saved_armed;
    size_t saved_mark;
    int saved_drain;
    /* The cleanup floor at the open. It is `parent` when a cleanup opened this scope. */
    struct blink_scope* saved_floor;
    struct blink_scope* saved_frame_floor;
    jmp_buf saved_jmp;
    jmp_buf stop_jmp;
} blink_scope;

#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    __thread jmp_buf* __blink_task_stop = NULL;
    __thread size_t __blink_task_stop_mark = 0;
    __thread void** __blink_task_ev_slot = NULL;
    __thread void* __blink_task_ev_saved = NULL;
    __thread struct blink_request* __blink_request_cur = NULL;
  #else
    extern __thread jmp_buf* __blink_task_stop;
    extern __thread size_t __blink_task_stop_mark;
    extern __thread void** __blink_task_ev_slot;
    extern __thread void* __blink_task_ev_saved;
    extern __thread struct blink_request* __blink_request_cur;
  #endif
#else
/* The stop frame of the task this thread runs, when it has one. */
static __thread jmp_buf* __blink_task_stop = NULL;
static __thread size_t __blink_task_stop_mark = 0;
/* The thread's effect-vector pointer (a slot of the emitted program) and the value it had before
   the task wrapper pointed it at the task's copy. A task that leaves by longjmp skips the
   wrapper's own restore, so the runtime puts the value back. */
static __thread void** __blink_task_ev_slot = NULL;
static __thread void* __blink_task_ev_saved = NULL;
/* The request whose frame this thread is in (runtime_request.h). A task of the request finds it
   through its scope. */
static __thread struct blink_request* __blink_request_cur = NULL;
#endif

/* The panics of the tasks of one request, in the order they ended. `blink_scope` keeps the text
   of a panic and not the async.spawn site of its task, which the report of the request names. */
typedef struct blink_task_panic {
    const char* text;
    const char* site_file;
    int64_t site_line;
    int64_t ns;
} blink_task_panic;
/* A panic travels as one text, cut to the buffer that holds it. A message and a path can each
   hold " at ", so the text does not say where the message ends. */
typedef struct blink_panic_parts {
    const char* text;
    const char* message;
    const char* place;
} blink_panic_parts;
typedef struct blink_request {
    pthread_mutex_t mu;
    blink_list* task_panics;
    blink_list* panic_parts;
} blink_request;

/* The code runs under the catch frame of a request, on its thread or in one of its tasks. */
static inline int __blink_in_request(void) {
    return __blink_request_cur != NULL || (__blink_scope_cur != NULL && __blink_scope_cur->request != NULL);
}

/* The scope whose stop also stops `s`: a scope that a cleanup opened has none. */
static inline struct blink_scope* blink_scope_up(struct blink_scope* s) {
    return s->saved_floor == s->parent ? NULL : s->parent;
}

static inline int blink_scope_chain_stopped(struct blink_scope* s) {
    for (; s; s = blink_scope_up(s)) {
        if (__atomic_load_n(&s->stop, __ATOMIC_ACQUIRE)) return 1;
    }
    return 0;
}

/* 1 when `target` is `s` or one of its parents. */
static inline int blink_scope_chain_has(struct blink_scope* s, struct blink_scope* target) {
    for (; s; s = s->parent) {
        if (s == target) return 1;
    }
    return 0;
}

/* The text of the first stop cause on the chain, or NULL. */
static inline const char* blink_scope_chain_cause(struct blink_scope* s) {
    for (; s; s = blink_scope_up(s)) {
        if (__atomic_load_n(&s->stop, __ATOMIC_ACQUIRE) && s->cause) return s->cause;
    }
    return NULL;
}

/* 1 when a stop point reached now must end this task: a scope on the chain stopped, not
   counting the scopes around a cleanup that this thread runs. */
static inline int blink_stop_now(void) {
    if (__blink_scope_cur == __blink_cleanup_floor) return 0;
    return blink_scope_chain_stopped(__blink_scope_cur);
}

/* The floor of a cleanup of task `task` that the stop of a scope reached, or NULL. `floor` is the
   floor of the innermost cleanup; a scope that a cleanup opened leads to the floor of that one. */
static inline struct blink_scope* blink_stopped_floor(struct blink_scope* floor, int64_t task) {
    while (floor) {
        if (blink_scope_chain_stopped(floor)) return floor;
        struct blink_scope* s = floor;
        while (s && s->owner_task == task && !s->saved_floor) s = s->parent;
        floor = s && s->owner_task == task ? s->saved_floor : NULL;
    }
    return NULL;
}

/* Leaves the code that reached a stop point: to the innermost scope this thread opened, which
   joins its tasks and goes on, or to the frame of the task. The cleanups in between run first,
   at ok=false. Returns only where nothing could be stopped. */
BLINK_RT_FN void blink_stop_unwind(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
static void blink_stop_unwind_to(struct blink_scope* s) {
    if (s) {
        __blink_cleanup_run_to(s->mark);
        longjmp(s->stop_jmp, 1);
    }
    if (__blink_task_stop) {
        __blink_cleanup_run_to(__blink_task_stop_mark);
        longjmp(*__blink_task_stop, 1);
    }
}
BLINK_RT_FN void blink_stop_unwind(void) { blink_stop_unwind_to(__blink_scope_own); }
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
BLINK_RT_FN blink_deadlock* blink_deadlock_check_locked(blink_threadpool* pool);
BLINK_RT_FN void blink_deadlock_panic(blink_deadlock* d);
BLINK_RT_FN void blink_deadlock_wake_victim(blink_deadlock* d, pthread_mutex_t* held);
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

/* A spawn is no wait, so a loop of spawns that holds the only slot would keep every task from
   running while the queue grows. A spawn that finds this many tasks queued gives its slot to the
   oldest of them, also when a slot is free: a loop can spawn faster than the workers wake. It goes
   on when half are left. A much smaller number costs a thread switch for each spawn. */
#define BLINK_SPAWN_QUEUE_MAX 1024
/* A task that gave its slot at a spawn keeps its thread. Each time this many of them wait, the
   number of queued tasks that the next spawn accepts doubles. Without that, a thousand tasks that
   spawn would need a thousand threads. */
#define BLINK_SPAWN_WAITERS_STEP 8

static int64_t blink_spawn_queue_limit(const blink_threadpool* pool) {
    int doublings = pool->queue_waiters / BLINK_SPAWN_WAITERS_STEP;
    return (int64_t)BLINK_SPAWN_QUEUE_MAX << (doublings < 32 ? doublings : 32);
}

/* Caller holds pool->mutex and has taken a task out of the queue. */
static void blink_queue_shrunk_locked(blink_threadpool* pool) {
    if (pool->queue_waiters > 0 && pool->queued < BLINK_SPAWN_QUEUE_MAX / 2) pthread_cond_broadcast(&pool->queue_cond);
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
        blink_queue_shrunk_locked(pool);
        pool->idle--;
        pool->slots_free--;
        __blink_holds_slot = 1;
        int grown = blink_threadpool_grow_locked(pool);
        int n = pool->workers;
        pthread_mutex_unlock(&pool->mutex);
        if (!grown) blink_threadpool_grow_failed(n);
        __blink_task_id = task->id;
        blink_task_body(task);
        GC_FREE(task);
        pthread_mutex_lock(&pool->mutex);
        if (__blink_holds_slot) {
            __blink_holds_slot = 0;
            pool->slots_free++;
        }
        pool->idle++;
        if (pool->slot_waiters > 0) pthread_cond_signal(&pool->slot_cond);
        if (pool->queued > 1 && pool->slots_free > pool->slot_waiters + 1) pthread_cond_signal(&pool->cond);
        blink_deadlock* deadlock = blink_deadlock_check_locked(pool);
        if (deadlock) {
            pthread_mutex_unlock(&pool->mutex);
            blink_deadlock_wake_victim(deadlock, NULL);
            pthread_mutex_lock(&pool->mutex);
        }
    }
exit_worker:
    pool->workers--;
    pool->idle--;
    if (pool->workers == 0) pthread_cond_signal(&pool->exited_cond);
    pthread_mutex_unlock(&pool->mutex);
    return NULL;
}
#endif

#ifndef BLINK_RUNTIME_DECLS_ONLY
#ifdef __linux__
/* The CPUs that a cgroup v2 quota lets this process use, rounded up, or 0 with no quota. A quota
   does not change the affinity mask, so a container with 2 CPUs of a 64-CPU host would get 64
   slots, and the kernel would stop all of them for the rest of each period. The quota of every
   level above the process binds it, so the smallest one counts. In a container the path is
   often / and the mount root is the container's own cgroup, so the root level counts too. */
BLINK_UNUSED static long blink_cgroup_cpu_quota(const char* mount_root, const char* self_cgroup) {
    char line[4096];
    char path[4096 + 256];
    FILE* f = fopen(self_cgroup, "re");
    if (!f) return 0;
    int found = 0;
    while (!found && fgets(line, sizeof line, f)) found = strncmp(line, "0::/", 4) == 0;
    fclose(f);
    if (!found) return 0;
    char* rel = line + 3;
    rel[strcspn(rel, "\n")] = '\0';
    long least = 0;
    for (;;) {
        size_t len = strlen(rel);
        while (len > 0 && rel[len - 1] == '/') rel[--len] = '\0';
        int n = snprintf(path, sizeof path, "%s%s/cpu.max", mount_root, rel);
        f = n > 0 && (size_t)n < sizeof path ? fopen(path, "re") : NULL;
        if (f) {
            long long quota = 0, period = 0;
            if (fscanf(f, "%lld %lld", &quota, &period) == 2 && quota > 0 && period > 0) {
                long long cpus = quota / period + (quota % period != 0);
                if (cpus <= INT_MAX && (least == 0 || cpus < least)) least = (long)cpus;
            }
            fclose(f);
        }
        if (len == 0) return least;
        *strrchr(rel, '/') = '\0';
    }
}
#endif
#endif

/* thread_count is the number of run slots; 0 or less picks the count of CPUs this process may
   use. The calling thread is the main task and holds one slot. */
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
#ifdef __linux__
        long quota = blink_cgroup_cpu_quota("/sys/fs/cgroup", "/proc/self/cgroup");
        if (quota > 0 && quota < n) n = quota;
#endif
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
    pool->timed_waiting = 0;
    pool->pending = 0;
    pool->spawned = 0;
    pool->queue_waiters = 0;
    pool->waits = NULL;
    pool->deadlocked = 0;
    pool->main_thread = pthread_self();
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
    pthread_cond_init(&pool->queue_cond, NULL);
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

BLINK_RT_FN void blink_threadpool_submit_task_sited(blink_threadpool* pool, void (*fn)(void*), void* arg, blink_handle* handle,
                                                    const char* file, int64_t line, int64_t col);
BLINK_RT_FN void blink_threadpool_submit_task(blink_threadpool* pool, void (*fn)(void*), void* arg, blink_handle* handle);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_slot_give_locked(blink_threadpool* pool);
BLINK_RT_FN void blink_slot_take_locked(blink_threadpool* pool);
/* Caller holds pool->mutex. Returns 1 when the caller gave its slot back and took one again. It
   counts as pending in between, so the deadlock check stays quiet. A thread that holds no slot and
   the panic hook do not wait: the hook must end while other tasks hold every slot. */
static int blink_spawn_make_room_locked(blink_threadpool* pool) {
    if (!__blink_holds_slot || __blink_in_panic_hook) return 0;
    blink_slot_give_locked(pool);
    pool->pending++;
    pool->queue_waiters++;
    int grown = blink_threadpool_grow_locked(pool);
    int n = pool->workers;
    if (pool->slot_waiters > 0) pthread_cond_signal(&pool->slot_cond);
    pthread_cond_signal(&pool->cond);
    while (grown && pool->queued >= BLINK_SPAWN_QUEUE_MAX / 2 && !blink_stop_now()) {
        pthread_cond_wait(&pool->queue_cond, &pool->mutex);
    }
    pool->queue_waiters--;
    pool->pending--;
    blink_slot_take_locked(pool);
    if (!grown) {
        pthread_mutex_unlock(&pool->mutex);
        blink_threadpool_grow_failed(n);
    }
    return 1;
}

BLINK_RT_FN void blink_threadpool_submit_task_sited(blink_threadpool* pool, void (*fn)(void*), void* arg, blink_handle* handle,
                                                    const char* file, int64_t line, int64_t col) {
    if (blink_stop_now()) blink_stop_unwind();
    blink_task* task = (blink_task*)blink_alloc_shared(sizeof(blink_task));
    task->fn = fn;
    task->arg = arg;
    task->next = NULL;
    task->handle = handle;
    task->scope = __blink_scope_cur;
    task->site_file = file;
    task->site_line = line;
    task->site_col = col;
    if (handle) {
        handle->site_file = file;
        handle->site_line = line;
        handle->site_col = col;
    }
    task->framed = __blink_scope_cur ? __blink_scope_cur->framed
                                     : (__blink_panic_armed > 0 || __blink_panic_test_hook != NULL || __blink_task_framed);
    pthread_mutex_lock(&pool->mutex);
    if (pool->queued >= blink_spawn_queue_limit(pool) && blink_spawn_make_room_locked(pool) && blink_stop_now()) {
        pthread_mutex_unlock(&pool->mutex);
        blink_stop_unwind();
    }
    task->id = ++pool->spawned;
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
    /* Each site that frees a slot wakes a worker for a queued task, so none is woken here to find no slot. */
    if (pool->slots_free > pool->slot_waiters) pthread_cond_signal(&pool->cond);
    pthread_mutex_unlock(&pool->mutex);
    if (!grown) blink_threadpool_grow_failed(n);
}

/* The entry a compiler built before spawn sites emits: the report names no site for it. */
BLINK_RT_FN void blink_threadpool_submit_task(blink_threadpool* pool, void (*fn)(void*), void* arg, blink_handle* handle) {
    blink_threadpool_submit_task_sited(pool, fn, arg, handle, NULL, 0, 0);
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
    blink_deadlock* deadlock = grown ? blink_deadlock_check_locked(pool) : NULL;
    if (deadlock) {
        pthread_mutex_unlock(&pool->mutex);
        blink_deadlock_wake_victim(deadlock, NULL);
        pthread_mutex_lock(&pool->mutex);
    }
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
    pthread_cond_destroy(&pool->queue_cond);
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
BLINK_RT_FN int blink_wait_enter(pthread_mutex_t* held, pthread_cond_t* cond, blink_waitq* q, blink_wait_rec* rec,
                                 const char* op, const char* file, int64_t line, int64_t col);
BLINK_RT_FN int blink_wait_enter_timed(pthread_mutex_t* held, pthread_cond_t* cond, blink_waitq* q, blink_wait_rec* rec,
                                       const char* op, const char* file, int64_t line, int64_t col);
BLINK_RT_FN void blink_wait_leave(blink_waitq* q, blink_wait_rec* rec);
BLINK_RT_FN void blink_wait_requeue(pthread_mutex_t* held, blink_waitq* q, blink_wait_rec* rec);
BLINK_RT_FN void blink_wait_exit(int entered);
BLINK_RT_FN void blink_waitq_wake_all(blink_waitq* q);
#ifndef BLINK_RUNTIME_DECLS_ONLY
/* Caller holds pool->mutex and the thread holds a slot. */
BLINK_RT_FN void blink_slot_give_locked(blink_threadpool* pool) {
    __blink_holds_slot = 0;
    pool->slots_free++;
}

/* Caller holds pool->mutex. A task that waits for a slot goes before queued work. The panic hook
   ends the process, and a task that loops never gives its slot back, so the hook takes a slot
   past the count: `slots_free` is then below zero, and the hook still counts as a running task. */
BLINK_RT_FN void blink_slot_take_locked(blink_threadpool* pool) {
    pool->slot_waiters++;
    while (pool->slots_free <= 0 && !__blink_in_panic_hook) {
        pthread_cond_wait(&pool->slot_cond, &pool->mutex);
    }
    pool->slot_waiters--;
    pool->slots_free--;
    __blink_holds_slot = 1;
}

/* 1 while an unwind or a skip() of the task this thread runs is on its way out: only cleanups run
   then. A frame that a cleanup opens clears the drain flag, but the unwind around it goes on. */
static int blink_task_unwinds(void) {
    return __blink_in_cleanup_drain || __blink_unwinding + (__blink_test_skip_state() != 0) > __blink_task_leave_unwinding;
}

/* The floor of the innermost cleanup around the wait of this thread, or NULL. */
static blink_scope* blink_wait_floor(void) {
    blink_scope* s = __blink_scope_cur;
    /* The join at the exit of a scope sets the floor to the scope, and is no cleanup by itself. */
    int joins = s && s == __blink_cleanup_floor && s->owner_task == __blink_task_id
        && __atomic_load_n(&s->ended, __ATOMIC_ACQUIRE);
    return joins ? s->saved_floor : __blink_cleanup_floor;
}

static void blink_wait_note_cleanup(blink_wait_rec* rec) {
    rec->floor = blink_wait_floor();
    rec->unwinding = blink_task_unwinds();
    rec->inline_below = __blink_inline_waits;
}

/* Deadlock (sections/04_effects.md §4.13): no task runs, none is in a foreign wait, nothing is
   queued, no thread waits for a slot, no task is signalled or on its way out of a wait, and one
   or more tasks wait. Caller holds pool->mutex. Every step that can make this true calls it
   after the step: a task that enters a wait, one that goes back to waiting after a wake that
   found nothing, a task that ends, and main when it ends. Returns the report, or NULL. */
BLINK_RT_FN blink_deadlock* blink_deadlock_check_locked(blink_threadpool* pool) {
    if (pool->blink_waiting == 0 || pool->pending != 0 || pool->deadlocked) return NULL;
    if (pool->timed_waiting != 0) return NULL;
    if (pool->base - pool->slots_free != 0 || pool->foreign_waiting != 0) return NULL;
    if (pool->queued != 0 || pool->slot_waiters != 0) return NULL;
    int n = 0;
    for (blink_wait_rec* r = pool->waits; r; r = r->next) n++;
    blink_wait_rec** order = (blink_wait_rec**)malloc(sizeof(blink_wait_rec*) * (size_t)n);
    int i = 0;
    for (blink_wait_rec* r = pool->waits; r; r = r->next) order[i++] = r;
    /* Spawn order, main last. */
    for (int a = 1; a < n; a++) {
        blink_wait_rec* x = order[a];
        int b = a - 1;
        while (b >= 0 && ((order[b]->task == 0) || (x->task != 0 && order[b]->task > x->task))) {
            order[b + 1] = order[b];
            b--;
        }
        order[b + 1] = x;
    }
    size_t cap = 96;
    for (int a = 0; a < n; a++) cap += 160 + (order[a]->file ? strlen(order[a]->file) : 0);
    char* text = (char*)malloc(cap);
    size_t used = (size_t)snprintf(text, cap, n == 1 ? "deadlock: 1 task waits and no task can wake it"
                                                      : "deadlock: %d tasks wait and no task can wake them", n);
    for (int a = 0; a < n; a++) {
        blink_wait_rec* r = order[a];
        char who[48];
        if (r->task == 0) snprintf(who, sizeof who, "main");
        else snprintf(who, sizeof who, "task %lld", (long long)r->task);
        if (r->file && r->line > 0) {
            used += (size_t)snprintf(text + used, cap - used, "\n  %s waits in %s at %s:%lld:%lld", who, r->op, r->file,
                                     (long long)r->line, (long long)r->col);
        } else {
            used += (size_t)snprintf(text + used, cap - used, "\n  %s waits in %s", who, r->op);
        }
    }
    blink_deadlock* d = (blink_deadlock*)malloc(sizeof(blink_deadlock));
    d->text = text;
    d->file = order[0]->file;
    d->line = order[0]->line;
    /* The task that raises the panic is chosen here, not by whoever finds the deadlock: the newest
       task that waits in a cleanup while it unwinds or is stopped, else main if it sleeps on an
       object, else the lowest task number. It raises on its own thread, so the panic reaches
       that thread's own test and assert_panics state. A task is newer than the one that joins it,
       so the join of an unwind raises nothing while a task under it can. */
    blink_wait_rec* victim = NULL;
    int64_t newest = -1;
    for (int a = 0; a < n; a++) {
        if (!order[a]->mutex) continue;
        for (blink_wait_rec* r = order[a]; r; r = r->inline_below) {
            if (r->task > newest && (r->unwinding || blink_stopped_floor(r->floor, r->task))) {
                victim = order[a];
                newest = r->task;
            }
        }
    }
    for (int a = 0; a < n && newest < 0; a++) {
        blink_wait_rec* r = order[a];
        if (!r->mutex) continue;
        if (r->is_main) { victim = r; break; }
        if (!victim) victim = r;
    }
    d->victim = victim;
    d->victim_mutex = victim->mutex;
    d->victim_cond = victim->cond;
    victim->report = d;
    __atomic_store_n(&victim->doomed, 1, __ATOMIC_RELEASE);
    pool->deadlocked = 1;
    free(order);
    return d;
}

/* Wakes the task the check chose, which finds `doomed` and raises the panic itself. The victim
   sleeps in cond_wait and cannot leave, so taking its mutex first leaves no wake lost. `held` is
   the object mutex the caller holds, if any. Called with no pool lock. */
BLINK_RT_FN void blink_deadlock_wake_victim(blink_deadlock* d, pthread_mutex_t* held) {
    if (d->victim_mutex != held) pthread_mutex_lock(d->victim_mutex);
    pthread_cond_broadcast(d->victim_cond);
    if (d->victim_mutex != held) pthread_mutex_unlock(d->victim_mutex);
}

/* A panic as §2.20 has it: main's hook runs on this thread, and with no hook the process
   ends with the report on stderr and exit code 101. Called with no lock held. */
BLINK_RT_FN void blink_deadlock_panic(blink_deadlock* d) {
    const char* msg = blink_str_format("panic: %s", d->text);
    int in_unwind = blink_task_unwinds();
    blink_scope* floor = __blink_in_cleanup_drain ? NULL : blink_stopped_floor(blink_wait_floor(), __blink_task_id);
    if (floor) {
        /* A frame inside this cleanup catches the deadlock; one around it does not. */
        if (!__blink_panic_armed || blink_stopped_floor(__blink_panic_frame_floor, __blink_task_id) != floor) {
            /* The cleanup began at a normal block end, and a stop reached the task after that: the
               deadlock is a cleanup panic, and the task goes on with its stop. */
            __blink_cleanup_warn_push(msg);
            blink_scope* s = __blink_scope_own;
            while (s && s != floor) s = s->own_prev;
            blink_stop_unwind_to(s);
        }
        __blink_panic_dispatch(msg);
    }
    if (__blink_inline_waits && !in_unwind) {
        /* The waiter raises it in blink_handle_join_op, one inline task at a time. A cleanup that
           an unwind runs keeps its own deadlock (sections/04_effects.md §4.13). */
        __blink_cleanup_run_to(__blink_task_leave_mark);
        __blink_inline_waits->report = d;
        longjmp(*__blink_task_leave, 1);
    }
    __blink_panic_hook_run(d->text, d->file, d->line);
    __blink_panic_dispatch(msg);
}

/* Moves every task that waits on q to "signalled". The caller holds the object's mutex and is
   about to wake the object's condition variable; the move is under the pool's mutex, so the
   deadlock check never sees these tasks as stuck. */
BLINK_RT_FN void blink_waitq_wake_all(blink_waitq* q) {
    if (q->wait == 0) return;
    blink_threadpool* pool = __blink_pool;
    pthread_mutex_lock(&pool->mutex);
    pool->blink_waiting -= q->wait;
    pool->pending += q->wait;
    q->wake += q->wait;
    q->wait = 0;
    pthread_mutex_unlock(&pool->mutex);
}

/* Called with the object's mutex held, before the first sleep of a wait. Gives the slot back and
   lists the task as waiting. Returns 0 at once in a thread that holds no slot. `held` is the
   caller's mutex: it is let go before a panic, so a caught panic leaves it free. */
static int blink_wait_enter_kind(pthread_mutex_t* held, pthread_cond_t* cond, blink_waitq* q, blink_wait_rec* rec,
                                 const char* op, const char* file, int64_t line, int64_t col, int timed) {
    blink_threadpool* pool = __blink_pool;
    if (!pool && !timed) {
        /* No task was ever spawned, so no other thread can wake this wait. */
        size_t cap = 256 + (file ? strlen(file) : 0);
        char* text = (char*)malloc(cap);
        if (file && line > 0) {
            snprintf(text, cap, "deadlock: 1 task waits and no task can wake it\n  main waits in %s at %s:%lld:%lld",
                     op, file, (long long)line, (long long)col);
        } else {
            snprintf(text, cap, "deadlock: 1 task waits and no task can wake it\n  main waits in %s", op);
        }
        blink_deadlock d;
        memset(&d, 0, sizeof d);
        d.text = text;
        d.file = file;
        d.line = line;
        pthread_mutex_unlock(held);
        blink_deadlock_panic(&d);
    }
    if (!pool || !__blink_holds_slot) return 0;
    rec->task = __blink_task_id;
    rec->op = op;
    rec->file = file;
    rec->line = line;
    rec->col = col;
    rec->mutex = held;
    rec->cond = cond;
    rec->is_main = pthread_equal(pthread_self(), pool->main_thread);
    rec->doomed = 0;
    rec->timed = timed;
    rec->report = NULL;
    rec->scope = __blink_scope_cur;
    blink_wait_note_cleanup(rec);
    rec->queue = q;
    pthread_mutex_lock(&pool->mutex);
    blink_slot_give_locked(pool);
    pool->blink_waiting++;
    if (timed) pool->timed_waiting++;
    q->wait++;
    rec->prev = NULL;
    rec->next = pool->waits;
    if (pool->waits) pool->waits->prev = rec;
    pool->waits = rec;
    int grown = blink_threadpool_grow_locked(pool);
    int n = pool->workers;
    if (pool->slot_waiters > 0) pthread_cond_signal(&pool->slot_cond);
    if (pool->queued > 0) pthread_cond_signal(&pool->cond);
    blink_deadlock* deadlock = grown ? blink_deadlock_check_locked(pool) : NULL;
    pthread_mutex_unlock(&pool->mutex);
    if (!grown || (deadlock && deadlock->victim == rec)) {
        blink_wait_leave(q, rec);
        pthread_mutex_unlock(held);
        blink_wait_exit(1);
        if (grown) blink_deadlock_panic(deadlock);
        blink_threadpool_grow_failed(n);
    }
    if (deadlock) blink_deadlock_wake_victim(deadlock, held);
    return 1;
}

BLINK_RT_FN int blink_wait_enter(pthread_mutex_t* held, pthread_cond_t* cond, blink_waitq* q, blink_wait_rec* rec,
                                 const char* op, const char* file, int64_t line, int64_t col) {
    return blink_wait_enter_kind(held, cond, q, rec, op, file, line, col, 0);
}

/* A wait that ends at a time limit or when a signal comes: the task wakes with no help from
   another task, so the deadlock check reports nothing while it waits. */
BLINK_RT_FN int blink_wait_enter_timed(pthread_mutex_t* held, pthread_cond_t* cond, blink_waitq* q, blink_wait_rec* rec,
                                       const char* op, const char* file, int64_t line, int64_t col) {
    return blink_wait_enter_kind(held, cond, q, rec, op, file, line, col, 1);
}

/* Called with the object's mutex held when the wait is over. The task counts as pending from
   here to blink_wait_exit, so there is no moment in which it counts nowhere. */
BLINK_RT_FN void blink_wait_leave(blink_waitq* q, blink_wait_rec* rec) {
    blink_threadpool* pool = __blink_pool;
    pthread_mutex_lock(&pool->mutex);
    if (rec->prev) rec->prev->next = rec->next; else pool->waits = rec->next;
    if (rec->next) rec->next->prev = rec->prev;
    if (rec->doomed) pool->deadlocked = 0;
    if (rec->timed) pool->timed_waiting--;
    if (q->wake > 0) {
        q->wake--;
    } else {
        q->wait--;
        pool->blink_waiting--;
        pool->pending++;
    }
    pthread_mutex_unlock(&pool->mutex);
}

/* Called with the object's mutex held after a wake that found the condition still false (another
   task took the element first). The task is waiting again, so the deadlock check runs. A wake
   that nobody sent (a spurious one) changes nothing. */
BLINK_RT_FN void blink_wait_requeue(pthread_mutex_t* held, blink_waitq* q, blink_wait_rec* rec) {
    if (__atomic_load_n(&rec->doomed, __ATOMIC_ACQUIRE)) {
        blink_deadlock* mine = rec->report;
        blink_wait_leave(q, rec);
        pthread_mutex_unlock(held);
        blink_wait_exit(1);
        blink_deadlock_panic(mine);
    }
    if (q->wake == 0) return;
    blink_threadpool* pool = __blink_pool;
    pthread_mutex_lock(&pool->mutex);
    q->wake--;
    q->wait++;
    pool->pending--;
    pool->blink_waiting++;
    blink_deadlock* deadlock = blink_deadlock_check_locked(pool);
    pthread_mutex_unlock(&pool->mutex);
    if (deadlock && deadlock->victim == rec) {
        blink_wait_leave(q, rec);
        pthread_mutex_unlock(held);
        blink_wait_exit(1);
        blink_deadlock_panic(deadlock);
    }
    if (deadlock) blink_deadlock_wake_victim(deadlock, held);
}

/* Called with no object mutex held, after blink_wait_leave. The task stops counting as pending
   in the same critical section in which it starts waiting for its slot, so a slot waiter keeps
   the deadlock check quiet. */
BLINK_RT_FN void blink_wait_exit(int entered) {
    if (!entered) return;
    blink_threadpool* pool = __blink_pool;
    pthread_mutex_lock(&pool->mutex);
    pool->pending--;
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
BLINK_RT_FN void blink_stop_point(void) {
    if (!__blink_in_foreign && blink_stop_now()) blink_stop_unwind();
}

/* The enter of a call that holds a resource its caller frees: no stop here, so the unwind cannot
   skip the free. The call makes its own stop point before it takes the resource. */
BLINK_RT_FN int blink_foreign_wait_enter_held(void) {
    blink_threadpool* pool = __blink_pool;
    if (__blink_in_foreign) return 0;
    if (!pool || !__blink_holds_slot) return 0;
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
    if (__blink_in_panic_hook) {
        /* The program ends here, so the hook does not wait for the calls of other tasks. */
        pool->foreign_held++;
        pthread_mutex_unlock(&pool->mutex);
        __blink_in_foreign = 1;
        return 1;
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

BLINK_RT_FN int blink_foreign_wait_enter(void) {
    /* No resource is held at this point, so a stop here loses nothing. */
    if (!__blink_in_foreign && blink_stop_now()) blink_stop_unwind();
    return blink_foreign_wait_enter_held();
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

/* A wait on a socket ends early on a stop only while nothing has arrived: the poll reports
   a ready fd first, and the stop is read only after a slice with nothing ready. The caller
   takes the connection or the bytes after a ready answer and never checks the stop then. */
BLINK_RT_FN int blink_scope_active(void) {
    return __blink_scope_cur != __blink_cleanup_floor;
}

/* poll(2) that answers -2 when the scope of this thread stopped and no fd is ready. */
BLINK_RT_FN int blink_stoppable_poll(struct pollfd* fds, unsigned long n, int timeout_ms) {
    /* One deadline for the call: a signal (the GC stops threads with one) ends a poll early, and
       the time it took is counted from the clock, not from the slice that was asked for. */
    int active = blink_scope_active();
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        int64_t left = -1;
        if (timeout_ms >= 0) {
            struct timespec t1;
            clock_gettime(CLOCK_MONOTONIC, &t1);
            int64_t spent = blink_elapsed_ms(&t0, &t1);
            left = timeout_ms - spent;
            if (left < 0) left = 0;
        }
        int slice = (int)left;
        if (active && (left < 0 || left > BLINK_STOP_SLICE_MS)) slice = BLINK_STOP_SLICE_MS;
        int rc = poll(fds, (nfds_t)n, slice);
        if (rc > 0) return rc;
        if (rc < 0 && errno != EINTR) return -1;
        if (active && blink_stop_now()) return -2;
        if (timeout_ms >= 0 && rc == 0 && slice == left) return 0;
    }
}
#endif

/* Runs a queued task on the calling thread as a pool thread would. Defined in
   runtime_trace.h, after the thread-local state it has to set aside. */
BLINK_RT_FN void blink_task_run_inline(blink_task* task);

/* ── Handle operations ──────────────────────────────────────────────── */

BLINK_RT_FN blink_handle* blink_handle_new(void);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_handle* blink_handle_new(void) {
    blink_handle* h = (blink_handle*)blink_alloc_shared(sizeof(blink_handle));
    memset(&h->thread, 0, sizeof(pthread_t));
    h->task = NULL;
    h->site_file = NULL;
    h->site_line = 0;
    h->site_col = 0;
    h->result = NULL;
    h->status = BLINK_HANDLE_RUNNING;
    h->panic = NULL;
    h->observed = 0;
    pthread_mutex_init(&h->mutex, NULL);
    pthread_cond_init(&h->cond, NULL);
    return h;
}
#endif

BLINK_RT_FN void blink_task_ev_note(void** slot, void* saved);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_task_ev_note(void** slot, void* saved) {
    __blink_task_ev_slot = slot;
    __blink_task_ev_saved = saved;
}
#endif

BLINK_RT_FN void blink_handle_set_result(blink_handle* h, void* result);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_handle_set_result(blink_handle* h, void* result) {
    if (h == __blink_task_own_handle) {
        /* A task puts its outcome on the scope before anything shows its handle as done: a scope
           exit reads the outcome once each handle is done. The wrapper calls this before the body
           reads a skip(), so only the value is kept here. */
        pthread_mutex_lock(&h->mutex);
        h->result = result;
        pthread_mutex_unlock(&h->mutex);
        return;
    }
    pthread_mutex_lock(&h->mutex);
    h->result = result;
    __atomic_store_n(&h->status, BLINK_HANDLE_DONE, __ATOMIC_RELEASE);
    blink_waitq_wake_all(&h->waiters);
    pthread_cond_broadcast(&h->cond);
    pthread_mutex_unlock(&h->mutex);
}
#endif

/* A task that panicked under a catch frame ends here: the handle keeps the text, and every
   waiter wakes. The text is copied, so it outlives the thread's message buffer. */
BLINK_RT_FN void blink_handle_set_panic(blink_handle* h, const char* msg);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_handle_set_panic(blink_handle* h, const char* msg) {
    size_t n = strlen(msg ? msg : "") + 1;
    char* copy = (char*)blink_alloc_atomic((int64_t)n);
    memcpy(copy, msg ? msg : "", n);
    pthread_mutex_lock(&h->mutex);
    h->panic = copy;
    __atomic_store_n(&h->status, BLINK_HANDLE_PANICKED, __ATOMIC_RELEASE);
    blink_waitq_wake_all(&h->waiters);
    pthread_cond_broadcast(&h->cond);
    pthread_mutex_unlock(&h->mutex);
}

/* A task the scope stopped ends here with no value; `cause` is the text of the stop. */
BLINK_RT_FN void blink_handle_set_stopped(blink_handle* h, const char* cause);
BLINK_RT_FN void blink_handle_set_stopped(blink_handle* h, const char* cause) {
    pthread_mutex_lock(&h->mutex);
    h->panic = cause;
    __atomic_store_n(&h->status, BLINK_HANDLE_STOPPED, __ATOMIC_RELEASE);
    blink_waitq_wake_all(&h->waiters);
    pthread_cond_broadcast(&h->cond);
    pthread_mutex_unlock(&h->mutex);
}

/* Stops the scope: the first cause given is the one the opener raises. Every wait that holds a
   thread under the scope ends. The flag is set before the wake and each waiter tests it under the
   mutex of its object before it sleeps, so no wake is lost. */
static int64_t blink_mono_ns(void) { return __blink_now_ns(); }

/* A panic of a scope that is not its first outcome, with the time it began. */
typedef struct blink_other { int64_t ns; const char* text; } blink_other;

static void blink_scope_push_other(blink_scope* s, const char* text, int64_t ns) {
    blink_other* o = (blink_other*)blink_alloc((int64_t)sizeof(blink_other));
    o->ns = ns;
    o->text = text;
    if (!s->others) s->others = blink_list_new();
    blink_list_push(s->others, o);
}

/* `ns` is when the failure began (0 is now). The failure that began first is the cause the
   opener raises; a later one is another panic of the scope. */
static void blink_scope_stop_outcome_at(blink_scope* s, const char* msg, void* outcome, int64_t ns) {
    pthread_mutex_lock(&s->mu);
    int kind = outcome ? __blink_test_task_outcome_kind(outcome) : BLINK_TASK_OUTCOME_ASSERT;
    if (msg) {
        size_t n = strlen(msg) + 1;
        char* copy = (char*)blink_alloc_atomic((int64_t)n);
        memcpy(copy, msg, n);
        if (ns == 0) ns = blink_mono_ns();
        int replaces = !s->cause
            || (s->outcome_kind == BLINK_TASK_OUTCOME_SKIP && kind == BLINK_TASK_OUTCOME_ASSERT)
            || (s->outcome_kind != BLINK_TASK_OUTCOME_SKIP && kind != BLINK_TASK_OUTCOME_SKIP && ns < s->cause_ns);
        if (replaces) {
            /* A failure wins over a skip(), and the reason of the skip is dropped with it. */
            if (s->cause && s->outcome_kind != BLINK_TASK_OUTCOME_SKIP) blink_scope_push_other(s, s->cause, s->cause_ns);
            if (s->outcome) __blink_test_task_outcome_free(s->outcome);
            s->cause = copy;
            s->cause_ns = ns;
            s->outcome = outcome;
            s->outcome_kind = kind;
            outcome = NULL;
        } else if (kind == BLINK_TASK_OUTCOME_SKIP) {
            /* A skip() has no record and no entry in the other panics. */
        } else {
            blink_scope_push_other(s, copy, ns);
        }
    }
    if (outcome) __blink_test_task_outcome_free(outcome);
    __atomic_store_n(&s->stop, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&s->mu);
    blink_threadpool* pool = __blink_pool;
    if (!pool) return;
    pthread_mutex_lock(&pool->mutex);
    if (pool->queue_waiters > 0) pthread_cond_broadcast(&pool->queue_cond);
    int64_t n = 0;
    for (blink_wait_rec* r = pool->waits; r; r = r->next) {
        if (r->mutex && r->cond && blink_scope_chain_has(r->scope, s)) n++;
    }
    pthread_mutex_t** ms = (pthread_mutex_t**)blink_alloc_shared(sizeof(void*) * (size_t)(n + 1));
    pthread_cond_t** cs = (pthread_cond_t**)blink_alloc_shared(sizeof(void*) * (size_t)(n + 1));
    blink_waitq** qs = (blink_waitq**)blink_alloc_shared(sizeof(void*) * (size_t)(n + 1));
    int64_t i = 0;
    for (blink_wait_rec* r = pool->waits; r && i < n; r = r->next) {
        if (r->mutex && r->cond && blink_scope_chain_has(r->scope, s)) {
            ms[i] = r->mutex;
            cs[i] = r->cond;
            qs[i] = (blink_waitq*)r->queue;
            i++;
        }
    }
    pthread_mutex_unlock(&pool->mutex);
    for (int64_t k = 0; k < i; k++) {
        pthread_mutex_lock(ms[k]);
        if (qs[k]) blink_waitq_wake_all(qs[k]);
        pthread_cond_broadcast(cs[k]);
        pthread_mutex_unlock(ms[k]);
    }
}

static void blink_scope_stop_outcome(blink_scope* s, const char* msg, void* outcome) {
    blink_scope_stop_outcome_at(s, msg, outcome, 0);
}

static void blink_scope_stop(blink_scope* s, const char* msg) {
    blink_scope_stop_outcome(s, msg, NULL);
}

/* A task that a stop ended failed in a cleanup. When only a skip() stopped the scope so far, the
   failure is the outcome instead (a failure in a cleanup wins over a skip); after a failure it
   stays a cleanup warning of the task. */
static void blink_scope_cleanup_failure(blink_scope* s, const char* msg, void* outcome) {
    pthread_mutex_lock(&s->mu);
    int over_skip = s->cause != NULL && s->outcome_kind == BLINK_TASK_OUTCOME_SKIP;
    pthread_mutex_unlock(&s->mu);
    if (over_skip) blink_scope_stop_outcome(s, msg, outcome);
    else if (outcome) __blink_test_task_outcome_free(outcome);
}

/* A panic that is not the first outcome of the scope: kept for the thread that raises the first. */
static void blink_scope_add_other(blink_scope* s, const char* msg, int64_t ns) {
    size_t n = strlen(msg) + 1;
    char* copy = (char*)blink_alloc_atomic((int64_t)n);
    memcpy(copy, msg, n);
    pthread_mutex_lock(&s->mu);
    blink_scope_push_other(s, copy, ns);
    pthread_mutex_unlock(&s->mu);
}

/* Cleanup panics of a task thread belong to the test that opened the scope: the thread keeps
   no record of them, and the scope hands them to the thread that closes it. */
static void blink_scope_add_warning(blink_scope* s, const char* msg) {
    size_t n = strlen(msg) + 1;
    char* copy = (char*)blink_alloc_atomic((int64_t)n);
    memcpy(copy, msg, n);
    pthread_mutex_lock(&s->mu);
    if (!s->warnings) s->warnings = blink_list_new();
    blink_list_push(s->warnings, copy);
    pthread_mutex_unlock(&s->mu);
}

/* What a cleanup assertion of a stopped task failed becomes the outcome of the scope when only a skip() has
   stopped it so far. A cleanup panic stays a warning of the task and the skip stays. Runs before the handle of the task ends, so no joiner sees the scope first. */
static void blink_task_cleanup_failure(blink_scope* scope, int how, int warnings_before) {
    void* drain_failure = __blink_test_task_take_drain_failure();
    if (scope && __blink_cleanup_warning_count > warnings_before) {
        int shown = __blink_cleanup_warning_count < BLINK_CLEANUP_WARN_MAX ? __blink_cleanup_warning_count : BLINK_CLEANUP_WARN_MAX;
        for (int i = warnings_before; i < shown; i++) blink_scope_add_warning(scope, __blink_cleanup_warnings[i]);
        __blink_cleanup_warning_count = warnings_before;
    }
    int stopped = how == 2 || how == 3;
    if (scope && stopped && drain_failure) {
        blink_scope_cleanup_failure(scope, __blink_test_task_outcome_text(drain_failure), drain_failure);
    } else if (drain_failure) {
        __blink_test_task_outcome_free(drain_failure);
    }
}

static const char* blink_request_copy(const char* text) {
    size_t n = strlen(text) + 1;
    char* copy = (char*)blink_alloc_shared((int64_t)n);
    memcpy(copy, text, n);
    return copy;
}

/* Keeps the message and the place of a panic that starts in a request, for its frame to find by
   the text. */
BLINK_RT_FN void blink_request_note_panic(const char* text, const char* message, const char* place) {
    if (!__blink_in_request()) return;
    blink_request* r = __blink_request_cur ? __blink_request_cur : __blink_scope_cur->request;
    blink_panic_parts* p = (blink_panic_parts*)blink_alloc_shared(sizeof(blink_panic_parts));
    p->text = blink_request_copy(text);
    p->message = blink_request_copy(message ? message : "");
    p->place = blink_request_copy(place);
    pthread_mutex_lock(&r->mu);
    blink_list_push(r->panic_parts, p);
    pthread_mutex_unlock(&r->mu);
}

static void blink_request_add_task_panic(blink_request* r, const blink_task* task, const char* text, int64_t ns) {
    blink_task_panic* p = (blink_task_panic*)blink_alloc_shared(sizeof(blink_task_panic));
    p->text = blink_request_copy(text);
    p->site_file = task->site_file;
    p->site_line = task->site_line;
    p->ns = ns;
    pthread_mutex_lock(&r->mu);
    blink_list_push(r->task_panics, p);
    pthread_mutex_unlock(&r->mu);
}

/* Ends the handle of a task that left before it returned. Its cause is the stop of its scope, or
   the deadlock that its waiter raises. */
static void blink_task_end_stopped(blink_task* task) {
    if (!task->handle) return;
    const char* cause = blink_scope_chain_cause(task->scope);
    if (!cause && __blink_inline_waits && __blink_inline_waits->report) {
        cause = blink_str_format("panic: %s", __blink_inline_waits->report->text);
    }
    blink_handle_set_stopped(task->handle, cause);
}

static void blink_task_call_unframed(blink_task* task) {
    jmp_buf leave;
    __blink_task_leave = &leave;
    __blink_task_leave_mark = __blink_panic_cleanup_top;
    blink_scope* cur = __blink_scope_cur;
    blink_scope* own = __blink_scope_own;
    if (setjmp(leave) == 0) {
        task->fn(task->arg);
    } else {
        __blink_scope_cur = cur;
        __blink_scope_own = own;
        blink_task_end_stopped(task);
    }
}

/* Runs a queued task under a catch frame when it has one, as a pool thread does. The frame
   is this thread's own: the task's cleanups run at ok=false before the panic lands here. A
   task of a scope has a stop frame too, and never starts once its scope has stopped. */
static void blink_task_body_run(blink_task* task) {
    blink_scope* scope = task->scope;
    if (!task->framed && !scope) {
        blink_task_call_unframed(task);
        return;
    }
    if (scope && blink_scope_chain_stopped(scope)) {
        if (task->handle) blink_handle_set_stopped(task->handle, blink_scope_chain_cause(scope));
        return;
    }
    blink_scope* outer_cur = __blink_scope_cur;
    blink_scope* outer_own = __blink_scope_own;
    jmp_buf* outer_stop = __blink_task_stop;
    size_t outer_stop_mark = __blink_task_stop_mark;
    __blink_scope_cur = scope;
    __blink_scope_own = NULL;
    __blink_task_stop = NULL;
    if (!task->framed) {
        blink_task_call_unframed(task);
        __blink_scope_cur = outer_cur;
        __blink_scope_own = outer_own;
        __blink_task_stop = outer_stop;
        __blink_task_stop_mark = outer_stop_mark;
        return;
    }
    int outer_framed = __blink_task_framed;
    __blink_task_framed = 1;
    void* outer_own_handle = __blink_task_own_handle;
    __blink_task_own_handle = task->handle;
    __blink_panic_frame frame;
    __blink_panic_frame_enter(&frame);
    jmp_buf stop;
    volatile int how = 0;
    void* volatile outcome = NULL;
    volatile int reraised = 0;
    __blink_task_stop = &stop;
    __blink_task_stop_mark = __blink_panic_cleanup_top;
    __blink_task_leave = &stop;
    __blink_task_leave_mark = __blink_panic_cleanup_top;
    char panic_text[BLINK_PANIC_MSG_SIZE];
    /* A task that runs inline shares the joiner's thread; the joiner's other panics wait here. */
    const int joiner_other_count = __blink_other_panic_count;
    char (*joiner_others)[BLINK_OTHER_PANIC_MSG_SIZE] = NULL;
    int64_t* joiner_other_ns = NULL;
    if (joiner_other_count > 0) {
        int kept = joiner_other_count < BLINK_OTHER_PANIC_MAX ? joiner_other_count : BLINK_OTHER_PANIC_MAX;
        joiner_others = malloc(sizeof(__blink_other_panics[0]) * (size_t)kept);
        joiner_other_ns = malloc(sizeof(int64_t) * (size_t)kept);
        memcpy(joiner_others, __blink_other_panics, sizeof(__blink_other_panics[0]) * (size_t)kept);
        memcpy(joiner_other_ns, __blink_other_panic_ns, sizeof(int64_t) * (size_t)kept);
    }
    __blink_other_panic_count = 0;
    const int warnings_before = __blink_cleanup_warning_count;
    __blink_test_task_outcome_free(__blink_test_task_take_drain_failure());
    if (setjmp(__blink_panic_jmp) == 0) {
        switch (setjmp(stop)) {
        case 0:
            task->fn(task->arg);
            outcome = __blink_test_task_skip_outcome();
            break;
        case 2:
            /* A failed assertion, or an outcome that a scope of this task raised. */
            outcome = __blink_test_task_take_outcome();
            snprintf(panic_text, sizeof(panic_text), "%s", __blink_test_task_outcome_text(outcome));
            how = __blink_test_task_outcome_kind(outcome) == BLINK_TASK_OUTCOME_SKIP ? 3 : 1;
            reraised = __blink_test_task_outcome_raised(outcome);
            break;
        default:
            how = 2;
            break;
        }
    } else {
        how = 1;
        reraised = __blink_panic_reraised;
        memcpy(panic_text, __blink_panic_msg, BLINK_PANIC_MSG_SIZE);
        /* After skip() only cleanups run, so a panic now is a cleanup fault: the skip stays the
           result and the panic is a warning. */
        outcome = __blink_test_task_skip_outcome();
        if (outcome) {
            __blink_cleanup_warn_push(panic_text);
            how = 3;
            snprintf(panic_text, sizeof(panic_text), "%s", __blink_test_task_outcome_text(outcome));
        }
    }
    __blink_panic_frame_leave(&frame);
    __blink_task_framed = outer_framed;
    __blink_task_own_handle = outer_own_handle;
    __blink_scope_cur = outer_cur;
    __blink_scope_own = outer_own;
    __blink_task_stop = outer_stop;
    __blink_task_stop_mark = outer_stop_mark;
    if (scope && __blink_other_panic_count > 0) {
        int shown = __blink_other_panic_count < BLINK_OTHER_PANIC_MAX ? __blink_other_panic_count : BLINK_OTHER_PANIC_MAX;
        for (int i = 0; i < shown; i++) blink_scope_add_other(scope, __blink_other_panics[i], __blink_other_panic_ns[i]);
    }
    __blink_other_panic_count = 0;
    if (joiner_others) {
        int kept = joiner_other_count < BLINK_OTHER_PANIC_MAX ? joiner_other_count : BLINK_OTHER_PANIC_MAX;
        memcpy(__blink_other_panics, joiner_others, sizeof(__blink_other_panics[0]) * (size_t)kept);
        memcpy(__blink_other_panic_ns, joiner_other_ns, sizeof(int64_t) * (size_t)kept);
        __blink_other_panic_count = joiner_other_count;
        free(joiner_others);
        free(joiner_other_ns);
    }
    if (how == 0 && outcome != NULL) how = 3;
    if (how == 3) {
        if (scope) {
            blink_scope_stop_outcome(scope, __blink_test_task_outcome_text(outcome), outcome);
            blink_task_cleanup_failure(scope, how, warnings_before);
            if (task->handle) blink_handle_set_stopped(task->handle, blink_scope_chain_cause(scope));
        } else {
            /* No scope takes the skip. The task has no value, and an await on it wakes. */
            if (task->handle) {
                const char* text = __blink_test_task_outcome_text(outcome);
                size_t n = strlen(text) + 1;
                char* copy = (char*)blink_alloc_atomic((int64_t)n);
                memcpy(copy, text, n);
                blink_handle_set_stopped(task->handle, copy);
            }
            __blink_test_task_outcome_free(outcome);
            blink_task_cleanup_failure(NULL, how, warnings_before);
        }
    } else if (how == 1) {
        blink_task_cleanup_failure(scope, how, warnings_before);
        if (scope && scope->request && !reraised) blink_request_add_task_panic(scope->request, task, panic_text, outcome ? __blink_test_task_outcome_ns(outcome) : __blink_panic_ns);
        if (scope) blink_scope_stop_outcome(scope, panic_text, outcome);
        else if (outcome) __blink_test_task_outcome_free(outcome);
        if (task->handle) blink_handle_set_panic(task->handle, panic_text);
    } else if (how == 2) {
        blink_task_cleanup_failure(scope, how, warnings_before);
        blink_task_end_stopped(task);
    } else if (task->handle) {
        blink_handle_set_result(task->handle, task->handle->result);
    }
}

/* The site is thread state, so the default report of a panic that ends the process can name it. An
   inline run on an awaiter puts the awaiter's own site back when the task ends. */
BLINK_RT_FN void blink_task_body(blink_task* task);
BLINK_RT_FN void blink_task_body(blink_task* task) {
    const char* outer_file = __blink_task_site_file;
    int64_t outer_line = __blink_task_site_line;
    int64_t outer_col = __blink_task_site_col;
    __blink_task_site_file = task->site_file;
    __blink_task_site_line = task->site_line;
    __blink_task_site_col = task->site_col;
    /* A task body is no cleanup: a task that runs inline under the join of a scope exit starts
       with its own stop state, and the joiner's comes back on every way out. */
    struct blink_request* outer_request = __blink_request_cur;
    __blink_request_cur = NULL;
    blink_scope* outer_floor = __blink_cleanup_floor;
    __blink_cleanup_floor = NULL;
    blink_skip_state outer_skip;
    __blink_test_skip_save(&outer_skip);
    void* outer_failure = __blink_test_failure_set_aside();
    __blink_test_task_state_reset();
    void** outer_ev_slot = __blink_task_ev_slot;
    void* outer_ev_saved = __blink_task_ev_saved;
    __blink_task_ev_slot = NULL;
    jmp_buf* outer_leave = __blink_task_leave;
    size_t outer_leave_mark = __blink_task_leave_mark;
    int outer_leave_unwinding = __blink_task_leave_unwinding;
    int outer_unwinding = __blink_unwinding;
    __blink_task_leave_unwinding = outer_unwinding;
    blink_task_body_run(task);
    /* A stop or a failed assertion can leave the task from inside its own unwind. */
    __blink_unwinding = outer_unwinding;
    __blink_task_leave_unwinding = outer_leave_unwinding;
    __blink_task_leave = outer_leave;
    __blink_task_leave_mark = outer_leave_mark;
    if (__blink_task_ev_slot) *__blink_task_ev_slot = __blink_task_ev_saved;
    __blink_task_ev_slot = outer_ev_slot;
    __blink_task_ev_saved = outer_ev_saved;
    __blink_test_task_state_reset();
    __blink_test_skip_restore(&outer_skip);
    __blink_test_failure_put_back(outer_failure);
    __blink_request_cur = outer_request;
    __blink_cleanup_floor = outer_floor;
    __blink_task_site_file = outer_file;
    __blink_task_site_line = outer_line;
    __blink_task_site_col = outer_col;
}
#endif

BLINK_RT_FN void* blink_handle_join_op(blink_handle* h, const char* op, const char* file, int64_t line, int64_t col);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_handle_join_op(blink_handle* h, const char* op, const char* file, int64_t line, int64_t col) {
    /* A task nobody has started is the one task this waiter needs, so it runs here on the
       waiter's own slot. No other queued task runs inline: one run inside a wait can need the
       waiter to go on. */
    blink_threadpool* pool = __blink_pool;
    if (pool) {
        pthread_mutex_lock(&pool->mutex);
        blink_task* task = h->task;
        blink_wait_rec outer;
        if (task) {
            /* While the task runs on this thread, this thread still waits for it, and the
               report names both waits. The thread runs, so it counts as no waiting task. */
            outer.task = __blink_task_id;
            outer.op = op;
            outer.file = file;
            outer.line = line;
            outer.col = col;
            outer.mutex = NULL;
            outer.cond = NULL;
            outer.is_main = 0;
            outer.doomed = 0;
            outer.report = NULL;
            outer.scope = NULL;
            outer.queue = NULL;
            blink_wait_note_cleanup(&outer);
            __blink_inline_waits = &outer;
            outer.prev = NULL;
            outer.next = pool->waits;
            if (pool->waits) pool->waits->prev = &outer;
            pool->waits = &outer;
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
            blink_queue_shrunk_locked(pool);
        }
        pthread_mutex_unlock(&pool->mutex);
        if (task) {
            int64_t outer_task = __blink_task_id;
            __blink_task_id = task->id;
            blink_task_run_inline(task);
            __blink_task_id = outer_task;
            __blink_inline_waits = outer.inline_below;
            pthread_mutex_lock(&pool->mutex);
            if (outer.prev) outer.prev->next = outer.next; else pool->waits = outer.next;
            if (outer.next) outer.next->prev = outer.prev;
            pthread_mutex_unlock(&pool->mutex);
            GC_FREE(task);
            if (outer.report) blink_deadlock_panic(outer.report);
        }
    }
    pthread_mutex_lock(&h->mutex);
    int entered = 0;
    blink_wait_rec rec;
    while (h->status == BLINK_HANDLE_RUNNING && !blink_stop_now()) {
        if (!entered) entered = blink_wait_enter(&h->mutex, &h->cond, &h->waiters, &rec, op, file, line, col);
        else blink_wait_requeue(&h->mutex, &h->waiters, &rec);
        if (blink_stop_now()) break;
        pthread_cond_wait(&h->cond, &h->mutex);
    }
    void* result = h->result;
    if (entered) blink_wait_leave(&h->waiters, &rec);
    pthread_mutex_unlock(&h->mutex);
    blink_wait_exit(entered);
    return result;
}

/* An await of a task its scope stopped: the task has no value and its scope ended by a panic. */
static void blink_await_stopped_panic(blink_handle* h) {
    const char* cause = h->panic ? h->panic : "a panic";
    const char* kind = "panic";
    if (strncmp(cause, "panic: ", 7) == 0) cause += 7;
    else if (strncmp(cause, "skip: ", 6) == 0) { kind = "skip"; cause += 6; }
    const char* file = h->site_file;
    size_t n = strlen(cause) + (file ? strlen(file) : 0) + 128;
    char* text = (char*)blink_alloc_atomic((int64_t)n);
    if (file) {
        snprintf(text, n, "await on a stopped task (spawned at %s:%lld:%lld); its scope ended by a %s: %s", file,
                 (long long)h->site_line, (long long)h->site_col, kind, cause);
    } else {
        snprintf(text, n, "await on a stopped task; its scope ended by a %s: %s", kind, cause);
    }
    __blink_panic_dispatch(text);
}
#endif


/* The wait of an await: the task's value, or its panic raised here. */
BLINK_RT_FN void* blink_handle_await_op(blink_handle* h, const char* op, const char* file, int64_t line, int64_t col);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_handle_await_op(blink_handle* h, const char* op, const char* file, int64_t line, int64_t col) {
    if (blink_stop_now()) blink_stop_unwind();
    void* result = blink_handle_join_op(h, op, file, line, col);
    if (blink_stop_now()) blink_stop_unwind();
    if (h->status == BLINK_HANDLE_PANICKED) {
        h->observed = 1;
        __blink_panic_reraise_next = 1;
        __blink_panic_dispatch(h->panic);
    }
    if (h->status == BLINK_HANDLE_STOPPED) {
        h->observed = 1;
        blink_await_stopped_panic(h);
    }
    return result;
}
#endif

/* The entry a compiler built before wait sites emits: the report names no place for it. */
BLINK_RT_FN void* blink_handle_await(blink_handle* h);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_handle_await(blink_handle* h) {
    return blink_handle_await_op(h, "await", NULL, 0, 0);
}
#endif

BLINK_RT_FN void* blink_handle_await_sited(blink_handle* h, const char* file, int64_t line, int64_t col);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_handle_await_sited(blink_handle* h, const char* file, int64_t line, int64_t col) {
    return blink_handle_await_op(h, "await", file, line, col);
}
#endif

/* ── async.scope exit ───────────────────────────────────────────────── */

/* An async.scope's own handle list, awaited and freed at scope exit: every handle still
 * BLINK_HANDLE_RUNNING is joined, so no spawned task outlives its scope. Handles already
 * done are read straight through by their own .await; awaiting them again is harmless. */
/* The first panic of a joined scope that no await has raised yet, in spawn order. */
BLINK_RT_FN const char* blink_scope_first_panic(blink_list* handles, int64_t from);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN const char* blink_scope_first_panic(blink_list* handles, int64_t from) {
    int64_t n = blink_list_len(handles);
    for (int64_t i = from; i < n; i++) {
        blink_handle* h = (blink_handle*)blink_list_get(handles, i);
        if (h->status == BLINK_HANDLE_PANICKED && !h->observed) {
            h->observed = 1;
            return h->panic;
        }
    }
    return NULL;
}
#endif

BLINK_RT_FN void blink_async_scope_drain(blink_list* handles);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_async_scope_drain(blink_list* handles) {
    int64_t n = blink_list_len(handles);
    for (int64_t i = 0; i < n; i++) {
        blink_handle* h = (blink_handle*)blink_list_get(handles, i);
        if (h->status == BLINK_HANDLE_RUNNING) {
            blink_handle_join_op(h, "scope exit", NULL, 0, 0);
        }
    }
    const char* raised = blink_scope_first_panic(handles, 0);
    blink_list_free(handles);
    if (raised) __blink_panic_dispatch(raised);
}
#endif

/* A scope that knows where it was written: element 0 of the list is the place, and the handles
   follow. The drain that goes with it names that place for the scope's wait. */
BLINK_RT_FN blink_list* blink_async_scope_open(const char* file, int64_t line, int64_t col);
BLINK_RT_FN void blink_async_scope_drain_sited(blink_list* handles);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_async_scope_open(const char* file, int64_t line, int64_t col) {
    blink_list* l = blink_list_new();
    blink_wait_rec* site = (blink_wait_rec*)blink_alloc_shared(sizeof(blink_wait_rec));
    site->file = file;
    site->line = line;
    site->col = col;
    blink_list_push(l, site);
    return l;
}

BLINK_RT_FN void blink_async_scope_drain_sited(blink_list* handles) {
    blink_wait_rec* site = (blink_wait_rec*)blink_list_get(handles, 0);
    int64_t n = blink_list_len(handles);
    for (int64_t i = 1; i < n; i++) {
        blink_handle* h = (blink_handle*)blink_list_get(handles, i);
        if (h->status == BLINK_HANDLE_RUNNING) {
            blink_handle_join_op(h, "scope exit", site->file, site->line, site->col);
        }
    }
    const char* raised = blink_scope_first_panic(handles, 1);
    blink_list_free(handles);
    if (raised) __blink_panic_dispatch(raised);
}
#endif

/* The scope entry points of a compiler that lowers a scope with a stop frame. Element 0 of the
   list is the scope; the handles follow. */
BLINK_RT_FN blink_list* blink_async_scope_open_framed(const char* file, int64_t line, int64_t col);
BLINK_RT_FN void* blink_async_scope_frame(blink_list* l);
BLINK_RT_FN void blink_async_scope_stop_landing(blink_list* l);
BLINK_RT_FN void blink_async_scope_exit_framed(blink_list* l);
BLINK_RT_FN void blink_async_spawn_check(blink_list* l, const char* file, int64_t line, int64_t col);
BLINK_RT_FN void blink_async_scope_adopt(blink_list* l, blink_handle* h);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN blink_list* blink_async_scope_open_framed(const char* file, int64_t line, int64_t col) {
    blink_scope* s = (blink_scope*)blink_alloc_shared(sizeof(blink_scope));
    memset(s, 0, sizeof(blink_scope));
    s->parent = __blink_scope_cur;
    s->request = __blink_request_cur ? __blink_request_cur : s->parent ? s->parent->request : NULL;
    s->saved_floor = __blink_cleanup_floor;
    s->own_prev = __blink_scope_own;
    s->file = file;
    s->line = line;
    s->col = col;
    s->owner_task = __blink_task_id;
    s->framed = __blink_panic_armed > 0 || __blink_panic_test_hook != NULL || __blink_task_framed;
    s->unwind_at_open = __blink_unwinding;
    s->skip_at_open = __blink_test_skip_state() != 0;
    pthread_mutex_init(&s->mu, NULL);
    __blink_scope_cur = s;
    __blink_scope_own = s;
    /* A closure may hold this list after an enclosing arena ended, so the list lives on the
       GC heap whatever arena is active here. */
    blink_arena_t* saved_arena = __blink_current_arena;
    __blink_current_arena = NULL;
    blink_list* l = blink_list_new();
    blink_list_push(l, s);
    __blink_current_arena = saved_arena;
    s->tasks = l;
    return l;
}

/* Called once the scope's guard is on the cleanup stack: records the catch state the body began
   with and the cleanup mark a stop unwinds to. The result is the jump buffer of the stop. */
BLINK_RT_FN void* blink_async_scope_frame(blink_list* l) {
    blink_scope* s = (blink_scope*)blink_list_get(l, 0);
    s->mark = __blink_panic_cleanup_top;
    s->saved_armed = __blink_panic_armed;
    s->saved_mark = __blink_panic_cleanup_mark;
    s->saved_frame_floor = __blink_panic_frame_floor;
    s->saved_drain = __blink_in_cleanup_drain;
    memcpy(s->saved_jmp, __blink_panic_jmp, sizeof(jmp_buf));
    return &s->stop_jmp;
}

/* The panics that came after the first one go to the thread that raises the first. */
static void blink_scope_hand_over_warnings(blink_scope* s) {
    if (!s->warnings) return;
    int64_t w = blink_list_len(s->warnings);
    for (int64_t i = 0; i < w; i++) __blink_cleanup_warn_push((const char*)blink_list_get(s->warnings, i));
    s->warnings = NULL;
}

static void blink_scope_hand_over_others(blink_scope* s) {
    blink_scope_hand_over_warnings(s);
    if (!s->others) return;
    int64_t n = blink_list_len(s->others);
    for (int64_t i = 0; i < n; i++) {
        blink_other* o = (blink_other*)blink_list_get(s->others, i);
        __blink_other_panic_push_at(o->text, o->ns);
    }
    s->others = NULL;
}

/* The scope that holds the stop the chain above `s` sees: the nearest one that stopped. */
static blink_scope* blink_scope_stopped_above(blink_scope* s) {
    for (s = blink_scope_up(s); s; s = blink_scope_up(s)) {
        if (__atomic_load_n(&s->stop, __ATOMIC_ACQUIRE)) return s;
    }
    return NULL;
}

/* A scope that cannot raise its failure gives it, with the time it began and its record, to the
   stopped scope above, which keeps the one that began first. Another failure of `s` goes to the
   other panics of this thread. A panic of a request is not a failure of a scope outside it: the
   frame of the request reports it. */
static void blink_scope_forward_cause(blink_scope* s, blink_scope* to) {
    int stays = s->request && to->request != s->request && s->outcome_kind != BLINK_TASK_OUTCOME_SKIP;
    const char* cause = s->cause;
    void* outcome = s->outcome;
    s->outcome = NULL;
    s->cause = NULL;
    if (cause && !stays) blink_scope_stop_outcome_at(to, cause, outcome, s->cause_ns);
    else if (outcome) __blink_test_task_outcome_free(outcome);
    blink_scope_hand_over_others(s);
}

/* The list is read again at each step under the lock, so a handle adopted while the join runs
   is joined too. */
static void blink_scope_join_all(blink_list* l) {
    blink_scope* s = (blink_scope*)blink_list_get(l, 0);
    /* Set before the first join: a join can panic and never return, and the scope is over then
       too. Only the opening task adopts, and it waits in this loop. */
    __atomic_store_n(&s->ended, 1, __ATOMIC_RELEASE);
    blink_scope* outer_floor = __blink_cleanup_floor;
    __blink_cleanup_floor = __blink_scope_cur;
    for (int64_t i = 1;; i++) {
        pthread_mutex_lock(&s->mu);
        blink_handle* h = i < blink_list_len(l) ? (blink_handle*)blink_list_get(l, i) : NULL;
        pthread_mutex_unlock(&s->mu);
        if (!h) break;
        if (__atomic_load_n(&h->status, __ATOMIC_ACQUIRE) == BLINK_HANDLE_RUNNING) {
            blink_handle_join_op(h, "scope exit", s->file, s->line, s->col);
        }
    }
    __blink_cleanup_floor = outer_floor;
}

/* A spawn belongs to the scope written around it. A closure holds that scope's list, so the
   spawn checks the scope is still open and is open in this task: no task starts otherwise, and
   no other scope takes it. */
BLINK_RT_FN void blink_async_spawn_check(blink_list* l, const char* file, int64_t line, int64_t col) {
    blink_scope* s = (blink_scope*)blink_list_get(l, 0);
    const char* why = NULL;
    if (s->owner_task != __blink_task_id) why = "was opened by another task";
    else if (__atomic_load_n(&s->ended, __ATOMIC_ACQUIRE)) why = "has ended";
    if (!why) return;
    __blink_panic_dispatch(blink_str_format("panic: `async.spawn` at %s:%lld:%lld: its `async.scope` at %s:%lld:%lld %s",
        file, (long long)line, (long long)col, s->file, (long long)s->line, (long long)s->col, why));
}

#define BLINK_SCOPE_SWEEP_MIN 64

/* Drops the handles of tasks that ended, so a scope that spawns for the life of a program does
   not keep one for each. A panic or a stop is on the scope before the handle changes, and the
   exit joins only handles that still run. The program may keep a handle and await it later: the handle is its own memory. The freed slots
   are cleared because the collector reads the whole list storage. The next sweep runs at twice
   the length that stays, so a spawn costs constant time. Element 0 is the scope: it stays. */
static void blink_scope_sweep_locked(blink_scope* s, blink_list* l) {
    int64_t keep = 1;
    for (int64_t i = 1; i < l->len; i++) {
        blink_handle* h = (blink_handle*)l->items[i];
        if (__atomic_load_n(&h->status, __ATOMIC_ACQUIRE) == BLINK_HANDLE_RUNNING) l->items[keep++] = h;
    }
    for (int64_t i = keep; i < l->len; i++) l->items[i] = NULL;
    l->len = keep;
    int64_t next = 2 * keep;
    s->next_sweep = next > BLINK_SCOPE_SWEEP_MIN ? next : BLINK_SCOPE_SWEEP_MIN;
}

BLINK_RT_FN void blink_async_scope_adopt(blink_list* l, blink_handle* h) {
    blink_scope* s = (blink_scope*)blink_list_get(l, 0);
    pthread_mutex_lock(&s->mu);
    if (s->next_sweep == 0) s->next_sweep = BLINK_SCOPE_SWEEP_MIN;
    if (l->len >= s->next_sweep) blink_scope_sweep_locked(s, l);
    blink_list_push(l, h);
    pthread_mutex_unlock(&s->mu);
}

/* The opener of a scope raises what stopped it. A failed assertion or a skip() of a task is the
   outcome of the test that opened the scope, not a panic. */
static void blink_scope_raise(blink_scope* s, const char* cause) {
    void* o = s->outcome;
    s->outcome = NULL;
    /* The failure keeps the time it began: an older failure of another scope may still win. */
    if (cause == s->cause) __blink_test_hint_fail_time(s->cause_ns);
    if (o != NULL && cause == s->cause) __blink_test_task_outcome_raise(o, cause);
    else if (o != NULL) __blink_test_task_outcome_free(o);
    __blink_panic_reraise_next = 1;
    __blink_panic_dispatch(cause);
}

/* A stop reached the body of the scope: the cleanups of the body have run. The catch state of
   the opener comes back, the scope joins its tasks, and then the scope raises its own cause or
   hands the stop to the scope around it. The body never resumes. */
BLINK_RT_FN void blink_async_scope_stop_landing(blink_list* l) {
    blink_scope* s = (blink_scope*)blink_list_get(l, 0);
    __blink_panic_armed = s->saved_armed;
    __blink_panic_cleanup_mark = s->saved_mark;
    __blink_panic_frame_floor = s->saved_frame_floor;
    __blink_in_cleanup_drain = s->saved_drain;
    __blink_cleanup_floor = s->saved_floor;
    memcpy(__blink_panic_jmp, s->saved_jmp, sizeof(jmp_buf));
    __blink_scope_cur = s;
    s->drained = 1;
    blink_scope_join_all(l);
    __blink_scope_cur = s->parent;
    __blink_scope_own = s->own_prev;
    if (!blink_stop_now() && s->cause) {
        const char* cause = s->cause;
        int64_t n = blink_list_len(l);
        for (int64_t i = 1; i < n; i++) ((blink_handle*)blink_list_get(l, i))->observed = 1;
        blink_scope_hand_over_others(s);
        blink_scope_raise(s, cause);
    }
    const char* held = s->cause;
    blink_scope* to = (__blink_scope_own || __blink_task_stop) ? blink_scope_stopped_above(s) : NULL;
    if (to) {
        /* The scope above raises what began first. */
        blink_scope_forward_cause(s, to);
        blink_stop_unwind();
    }
    if (s->outcome) { __blink_test_task_outcome_free(s->outcome); s->outcome = NULL; }
    blink_scope_hand_over_others(s);
    blink_stop_unwind();
    __blink_panic_dispatch(held ? held : "a scope was stopped with no frame to take the stop");
}

/* A panic in a thread that has the test boundary and no armed frame jumps out of the scopes
   it owns without running their exits. The scopes stop and join their tasks first, so no task
   runs on into the next test. The cleanups of the body itself stay bypassed, as for any panic
   that no frame takes. */
BLINK_RT_FN void blink_scopes_abandon(const char* msg, void* limit);
static void blink_scopes_abandon_to(const char* msg, void* limit, blink_scope* keep) {
    while (__blink_scope_own && (void*)__blink_scope_own != limit) {
        blink_scope* s = __blink_scope_own;
        if (!s->drained) {
            pthread_mutex_lock(&s->mu);
            int had_failure = s->cause != NULL && s->outcome_kind != BLINK_TASK_OUTCOME_SKIP;
            pthread_mutex_unlock(&s->mu);
            /* A stop with `msg` makes it the cause of a scope that had no failure: the caller
               reports that text itself. */
            int msg_is_cause = msg != NULL && !had_failure;
            blink_scope_stop(s, msg);
            __blink_scope_cur = s;
            /* Marked before the join: a deadlock panic raised by the join must not bring the
               same scope back here. */
            s->drained = 1;
            blink_scope_join_all(s->tasks);
            if (s != keep) {
                pthread_mutex_lock(&s->mu);
                const char* c = s->cause;
                void* o = s->outcome;
                int skip = s->outcome_kind == BLINK_TASK_OUTCOME_SKIP;
                s->outcome = NULL;
                pthread_mutex_unlock(&s->mu);
                if (c && !skip && !msg_is_cause) __blink_other_panic_push_at(c, s->cause_ns);
                if (o) __blink_test_task_outcome_free(o);
            }
            blink_scope_hand_over_others(s);
        }
        __blink_scope_cur = s->parent;
        __blink_scope_own = s->own_prev;
    }
}
BLINK_RT_FN void blink_scopes_abandon(const char* msg, void* limit) { blink_scopes_abandon_to(msg, limit, NULL); }

/* The innermost scope this thread has open, to bound a later abandon. */
BLINK_RT_FN void* blink_scopes_mark(void);
BLINK_RT_FN void* blink_scopes_mark(void) { return __blink_scope_own; }

/* As blink_scopes_abandon, for a body that ends with a failure of its own (`msg`, may be NULL).
   Returns the text of a failure that a task handed to a scope before, with its outcome when it
   was a failed assertion: that earlier failure is the result and `msg` goes to the other panics
   (spec 4.13, more than one outcome). Returns NULL when no task failed before. */
BLINK_RT_FN const char* blink_scopes_abandon_first(const char* msg, void** outcome, int64_t* first_ns, void* limit);
BLINK_RT_FN const char* blink_scopes_abandon_first(const char* msg, void** outcome, int64_t* first_ns, void* limit) {
    blink_scope* best = NULL;
    int64_t best_ns = 0;
    *outcome = NULL;
    *first_ns = 0;
    /* The earliest failure in time wins, not the innermost scope's. */
    for (blink_scope* s = __blink_scope_own; s && (void*)s != limit; s = s->own_prev) {
        if (s->drained) continue;
        pthread_mutex_lock(&s->mu);
        int has = s->cause && s->outcome_kind != BLINK_TASK_OUTCOME_SKIP;
        int64_t ns = s->cause_ns;
        pthread_mutex_unlock(&s->mu);
        int64_t fail_ns = __blink_test_fail_time_ns();
        if (has && fail_ns != 0 && ns < fail_ns && (!best || ns < best_ns)) { best = s; best_ns = ns; }
    }
    const char* first = NULL;
    if (best) {
        pthread_mutex_lock(&best->mu);
        first = best->cause;
        *outcome = best->outcome;
        best->outcome = NULL;
        *first_ns = best->cause_ns;
        pthread_mutex_unlock(&best->mu);
    }
    blink_scopes_abandon_to(first ? NULL : msg, limit, best);
    if (first && msg) __blink_other_panic_push_at(msg, __blink_test_fail_time_ns());
    return first;
}

/* The exit of a scope. After a normal body it joins every task, then raises the first panic of
   a task here, or goes on with the stop of a scope around it. An exit that an unwind runs stops
   the tasks first, and raises nothing: the unwind carries its own cause. */
BLINK_RT_FN void blink_async_scope_exit_framed(blink_list* l) {
    blink_scope* s = (blink_scope*)blink_list_get(l, 0);
    if (s->drained) {
        if (__blink_scope_own == s) {
            __blink_scope_cur = s->parent;
            __blink_scope_own = s->own_prev;
        }
        return;
    }
    __blink_test_skip_passed(__blink_panic_cleanup_top);
    int unwinding = __blink_unwinding > s->unwind_at_open;
    /* A skip() that leaves the scope stops its tasks as an unwind does. A scope that a cleanup
       opens after a skip() is not left by that skip: a stop does not stop a cleanup. The skip is the cause
       until a task fails while it stops: that failure replaces it and the exit raises it. */
    void* skip_outcome = (unwinding || s->skip_at_open) ? NULL : __blink_test_skip_pending_outcome();
    if (unwinding) blink_scope_stop(s, NULL);
    else if (skip_outcome) blink_scope_stop_outcome(s, __blink_test_task_outcome_text(skip_outcome), skip_outcome);
    s->drained = 1;
    blink_scope_join_all(l);
    __blink_scope_cur = s->parent;
    __blink_scope_own = s->own_prev;
    if (skip_outcome && s->outcome_kind == BLINK_TASK_OUTCOME_SKIP) {
        /* The skip of this body is still on its way out, so a skip as the cause raises nothing. */
        if (s->outcome) { __blink_test_task_outcome_free(s->outcome); s->outcome = NULL; }
        s->cause = NULL;
    }
    const char* cause = s->cause;
    /* A failure of a task that came before this skip, or while it stopped the tasks, wins. */
    if (skip_outcome && cause) __blink_test_skip_clear();
    blink_scope* stopped_scope = blink_scope_stopped_above(s);
    int stopped_above = stopped_scope != NULL;
    /* Before a stop above unwinds this thread: the cleanup entries of the tasks must reach it. */
    blink_scope_hand_over_warnings(s);
    if (unwinding) {
        void* eo = s->outcome;
        s->outcome = NULL;
        int64_t fail_ns = __blink_test_fail_time_ns();
        int swapped = 0;
        if (cause && s->outcome_kind != BLINK_TASK_OUTCOME_SKIP) {
            /* The frame of a request puts its panics in order itself. */
            if (!s->request && fail_ns != 0 && s->cause_ns < fail_ns) swapped = __blink_test_swap_inflight(cause, eo, s->cause_ns);
            if (swapped) eo = NULL;
            else __blink_other_panic_push_at(cause, s->cause_ns);
        }
        if (eo) __blink_test_task_outcome_free(eo);
        blink_scope_hand_over_others(s);
        return;
    }
    if (stopped_above && (__blink_scope_own || __blink_task_stop)) {
        /* The stop takes over from the skip() that left this scope. What the scope above raises is
           the result: a failure, or the skip that came first. */
        if (skip_outcome) __blink_test_skip_clear();
        /* The scope above raises what began first. */
        blink_scope_forward_cause(s, stopped_scope);
        blink_stop_unwind();
    }
    blink_scope_hand_over_others(s);
    if (cause) blink_scope_raise(s, cause);
}
#endif

/* ── Channel operations ─────────────────────────────────────────────── */

/* The clock of a receive with a time limit: the real monotonic clock, in nanoseconds. */
static inline int64_t blink_chan_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + (int64_t)ts.tv_nsec;
}

/* A condition variable that times against the monotonic clock, so a change of the wall clock
   neither ends a timed wait early nor makes it longer. Where the platform cannot set the clock of
   a condition variable, the timed wait times against the wall clock and its caller checks the
   monotonic clock again after each wake. */
#if defined(__linux__)
#define BLINK_COND_CLOCK CLOCK_MONOTONIC
static inline void blink_cond_init_monotonic(pthread_cond_t* cond) {
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(cond, &attr);
    pthread_condattr_destroy(&attr);
}
#else
#define BLINK_COND_CLOCK CLOCK_REALTIME
static inline void blink_cond_init_monotonic(pthread_cond_t* cond) { pthread_cond_init(cond, NULL); }
#endif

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
    ch->from_signals = 0;
    pthread_mutex_init(&ch->mutex, NULL);
    pthread_cond_init(&ch->send_cond, NULL);
    blink_cond_init_monotonic(&ch->recv_cond);
    return ch;
}
#endif

BLINK_RT_FN int blink_channel_send(blink_channel* ch, void* value);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_channel_send(blink_channel* ch, void* value) {
    if (blink_stop_now()) blink_stop_unwind();
    pthread_mutex_lock(&ch->mutex);
    int entered = 0;
    blink_wait_rec rec;
    while (ch->count >= ch->capacity && !ch->closed && !blink_stop_now()) {
        if (!entered) entered = blink_wait_enter(&ch->mutex, &ch->send_cond, &ch->send_waiters, &rec, "send", NULL, 0, 0);
        else blink_wait_requeue(&ch->mutex, &ch->send_waiters, &rec);
        if (blink_stop_now()) break;
        pthread_cond_wait(&ch->send_cond, &ch->mutex);
    }
    if (entered) blink_wait_leave(&ch->send_waiters, &rec);
    if (blink_stop_now()) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        blink_stop_unwind();
    }
    if (ch->closed) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        return -1;
    }
    ch->buffer[ch->tail] = value;
    ch->tail = (ch->tail + 1) % ch->capacity;
    ch->count++;
    blink_waitq_wake_all(&ch->recv_waiters);
    pthread_cond_broadcast(&ch->recv_cond);
    pthread_mutex_unlock(&ch->mutex);
    blink_wait_exit(entered);
    return 0;
}
#endif

BLINK_RT_FN void* blink_channel_recv(blink_channel* ch);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void* blink_channel_recv(blink_channel* ch) {
    if (blink_stop_now()) blink_stop_unwind();
    pthread_mutex_lock(&ch->mutex);
    int entered = 0;
    blink_wait_rec rec;
    while (ch->count == 0 && !ch->closed && !blink_stop_now()) {
        if (!entered) entered = blink_wait_enter(&ch->mutex, &ch->recv_cond, &ch->recv_waiters, &rec, "recv", NULL, 0, 0);
        else blink_wait_requeue(&ch->mutex, &ch->recv_waiters, &rec);
        if (blink_stop_now()) break;
        pthread_cond_wait(&ch->recv_cond, &ch->mutex);
    }
    if (entered) blink_wait_leave(&ch->recv_waiters, &rec);
    if (blink_stop_now()) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        blink_stop_unwind();
    }
    if (ch->count == 0 && ch->closed) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        return NULL;
    }
    void* value = ch->buffer[ch->head];
    ch->head = (ch->head + 1) % ch->capacity;
    ch->count--;
    blink_waitq_wake_all(&ch->send_waiters);
    pthread_cond_broadcast(&ch->send_cond);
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
BLINK_RT_FN int blink_channel_send_open_op(blink_channel* ch, const void* value, const char* file, int64_t line, int64_t col);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_channel_send_open_op(blink_channel* ch, const void* value, const char* file, int64_t line, int64_t col) {
    if (blink_stop_now()) blink_stop_unwind();
    pthread_mutex_lock(&ch->mutex);
    int entered = 0;
    blink_wait_rec rec;
    while (ch->count >= ch->capacity && !ch->closed && !blink_stop_now()) {
        if (!entered) entered = blink_wait_enter(&ch->mutex, &ch->send_cond, &ch->send_waiters, &rec, "send", file, line, col);
        else blink_wait_requeue(&ch->mutex, &ch->send_waiters, &rec);
        if (blink_stop_now()) break;
        pthread_cond_wait(&ch->send_cond, &ch->mutex);
    }
    if (entered) blink_wait_leave(&ch->send_waiters, &rec);
    if (blink_stop_now()) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        blink_stop_unwind();
    }
    if (ch->closed) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        return 0;
    }
    if (ch->elem_size > 0) memcpy(ch->slots + ch->tail * ch->elem_size, value, (size_t)ch->elem_size);
    ch->tail = (ch->tail + 1) % ch->capacity;
    ch->count++;
    blink_waitq_wake_all(&ch->recv_waiters);
    pthread_cond_broadcast(&ch->recv_cond);
    pthread_mutex_unlock(&ch->mutex);
    blink_wait_exit(entered);
    return 1;
}
#endif

BLINK_RT_FN int blink_channel_send_open(blink_channel* ch, const void* value);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_channel_send_open(blink_channel* ch, const void* value) {
    return blink_channel_send_open_op(ch, value, NULL, 0, 0);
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

/* The same with the column of the send, which the deadlock report names. */
BLINK_RT_FN void blink_channel_send_value_parts_sited(blink_channel* ch, const void* value, const char* what,
                                                      const char* file, int64_t line, int64_t col);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_channel_send_value_parts_sited(blink_channel* ch, const void* value, const char* what,
                                                      const char* file, int64_t line, int64_t col) {
    if (!blink_channel_send_open_op(ch, value, file, line, col)) __blink_panic_dispatch_at(what, file, line);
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
BLINK_RT_FN int blink_channel_recv_value_op(blink_channel* ch, void* out, const char* file, int64_t line, int64_t col);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_channel_recv_value_op(blink_channel* ch, void* out, const char* file, int64_t line, int64_t col) {
    if (blink_stop_now()) blink_stop_unwind();
    pthread_mutex_lock(&ch->mutex);
    int entered = 0;
    blink_wait_rec rec;
    while (ch->count == 0 && !ch->closed && !blink_stop_now()) {
        if (!entered) entered = blink_wait_enter_kind(&ch->mutex, &ch->recv_cond, &ch->recv_waiters, &rec, "recv", file, line, col, ch->from_signals);
        else blink_wait_requeue(&ch->mutex, &ch->recv_waiters, &rec);
        if (blink_stop_now()) break;
        pthread_cond_wait(&ch->recv_cond, &ch->mutex);
    }
    if (entered) blink_wait_leave(&ch->recv_waiters, &rec);
    if (blink_stop_now()) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        blink_stop_unwind();
    }
    if (ch->count == 0) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        return 0;
    }
    if (ch->elem_size > 0) memcpy(out, ch->slots + ch->head * ch->elem_size, (size_t)ch->elem_size);
    ch->head = (ch->head + 1) % ch->capacity;
    ch->count--;
    blink_waitq_wake_all(&ch->send_waiters);
    pthread_cond_broadcast(&ch->send_cond);
    pthread_mutex_unlock(&ch->mutex);
    blink_wait_exit(entered);
    return 1;
}
#endif

BLINK_RT_FN int blink_channel_recv_value(blink_channel* ch, void* out);
BLINK_RT_FN int blink_channel_recv_value_sited(blink_channel* ch, void* out, const char* file, int64_t line, int64_t col);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_channel_recv_value(blink_channel* ch, void* out) {
    return blink_channel_recv_value_op(ch, out, NULL, 0, 0);
}

BLINK_RT_FN int blink_channel_recv_value_sited(blink_channel* ch, void* out, const char* file, int64_t line, int64_t col) {
    return blink_channel_recv_value_op(ch, out, file, line, col);
}
#endif

/* A receive with a time limit (sections/04_effects.md §4.13). Answers 1 with the next element
   copied to out, 0 when the channel is closed and drained, or 2 when `wait` has passed with
   neither. A value comes before `Closed`, and `Closed` before the limit; a wait of zero or less
   checks once. A timeout takes no element. */
BLINK_RT_FN int blink_channel_recv_timeout_value_op(blink_channel* ch, void* out, blink_Duration wait,
                                                    const char* file, int64_t line, int64_t col);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN int blink_channel_recv_timeout_value_op(blink_channel* ch, void* out, blink_Duration wait,
                                                    const char* file, int64_t line, int64_t col) {
    if (blink_stop_now()) blink_stop_unwind();
    pthread_mutex_lock(&ch->mutex);
    int entered = 0;
    blink_wait_rec rec;
    if (ch->count == 0 && !ch->closed && wait.nanos > 0) {
        int64_t start = blink_chan_now_ns();
        int64_t end = wait.nanos > INT64_MAX - start ? INT64_MAX : start + wait.nanos;
        while (ch->count == 0 && !ch->closed && !blink_stop_now()) {
            int64_t left = end - blink_chan_now_ns();
            if (left <= 0) break;
            if (!entered) entered = blink_wait_enter_timed(&ch->mutex, &ch->recv_cond, &ch->recv_waiters, &rec, "recv_timeout", file, line, col);
            else blink_wait_requeue(&ch->mutex, &ch->recv_waiters, &rec);
            if (blink_stop_now()) break;
            /* One slice is at most a day, so the deadline always fits a time_t. */
            if (left > 86400LL * 1000000000LL) left = 86400LL * 1000000000LL;
            struct timespec deadline;
            clock_gettime(BLINK_COND_CLOCK, &deadline);
            deadline.tv_sec += (time_t)(left / 1000000000LL);
            deadline.tv_nsec += (long)(left % 1000000000LL);
            if (deadline.tv_nsec >= 1000000000L) {
                deadline.tv_sec++;
                deadline.tv_nsec -= 1000000000L;
            }
            pthread_cond_timedwait(&ch->recv_cond, &ch->mutex, &deadline);
        }
        if (entered) blink_wait_leave(&ch->recv_waiters, &rec);
    }
    if (blink_stop_now()) {
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        blink_stop_unwind();
    }
    if (ch->count == 0) {
        int closed = ch->closed;
        pthread_mutex_unlock(&ch->mutex);
        blink_wait_exit(entered);
        return closed ? 0 : 2;
    }
    if (ch->elem_size > 0) memcpy(out, ch->slots + ch->head * ch->elem_size, (size_t)ch->elem_size);
    ch->head = (ch->head + 1) % ch->capacity;
    ch->count--;
    blink_waitq_wake_all(&ch->send_waiters);
    pthread_cond_broadcast(&ch->send_cond);
    pthread_mutex_unlock(&ch->mutex);
    blink_wait_exit(entered);
    return 1;
}
#endif

/* A sleep under an async.scope is a timed wait on a private condition, so the stop of the scope
   wakes it. A thread under no scope sleeps as before. The stop locks its copy of these pointers
   after the sleep may have ended, so each sleep has its own block of GC memory, never destroys it
   and never uses it again: the copy keeps it alive. */
#ifndef BLINK_RUNTIME_DECLS_ONLY
typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    blink_waitq waiters;
} blink_sleep_wait;

BLINK_RT_FN int blink_sleep_scoped(int64_t ns) {
    if (!__blink_scope_cur) return 0;
    if (blink_stop_now()) blink_stop_unwind();
    blink_sleep_wait* w = (blink_sleep_wait*)blink_alloc_shared(sizeof(blink_sleep_wait));
    pthread_mutex_init(&w->mutex, NULL);
    blink_cond_init_monotonic(&w->cond);
    blink_wait_rec rec;
    int entered = 0;
    int64_t start = blink_chan_now_ns();
    int64_t end = ns > INT64_MAX - start ? INT64_MAX : start + ns;
    pthread_mutex_lock(&w->mutex);
    while (!blink_stop_now()) {
        int64_t left = end - blink_chan_now_ns();
        if (left <= 0) break;
        if (!entered) entered = blink_wait_enter_timed(&w->mutex, &w->cond, &w->waiters, &rec, "sleep", NULL, 0, 0);
        else blink_wait_requeue(&w->mutex, &w->waiters, &rec);
        if (blink_stop_now()) break;
        if (left > 86400LL * 1000000000LL) left = 86400LL * 1000000000LL;
        struct timespec deadline;
        clock_gettime(BLINK_COND_CLOCK, &deadline);
        deadline.tv_sec += (time_t)(left / 1000000000LL);
        deadline.tv_nsec += (long)(left % 1000000000LL);
        if (deadline.tv_nsec >= 1000000000L) {
            deadline.tv_sec++;
            deadline.tv_nsec -= 1000000000L;
        }
        pthread_cond_timedwait(&w->cond, &w->mutex, &deadline);
    }
    if (entered) blink_wait_leave(&w->waiters, &rec);
    pthread_mutex_unlock(&w->mutex);
    blink_wait_exit(entered);
    if (blink_stop_now()) blink_stop_unwind();
    return 1;
}
#endif

/* A second close does nothing: closed is already set and every waiter already woken. */
BLINK_RT_FN void blink_channel_close(blink_channel* ch);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_channel_close(blink_channel* ch) {
    pthread_mutex_lock(&ch->mutex);
    ch->closed = 1;
    blink_waitq_wake_all(&ch->send_waiters);
    blink_waitq_wake_all(&ch->recv_waiters);
    pthread_cond_broadcast(&ch->send_cond);
    pthread_cond_broadcast(&ch->recv_cond);
    pthread_mutex_unlock(&ch->mutex);
}
#endif

#endif
