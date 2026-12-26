#ifndef BLINK_RUNTIME_SIGNAL_H
#define BLINK_RUNTIME_SIGNAL_H

/* Signals that a program takes from their default action (spec §4.4.8 *Trapping signals*). The
   handler only notes the number and wakes one thread. That thread puts the number in the channel,
   because a signal handler can take no lock. */

#include <signal.h>

#ifndef NSIG
#define NSIG 65
#endif

/* A signal that found its channel full goes in after a read makes a place. */
#define BLINK_SIGNAL_RETRY_MS 20

/* What process.trap gives. A mock has a channel and no signals. */
typedef struct blink_signal_trap {
    blink_channel* ch;
    int64_t held;
    int err;
    int64_t bad;
} blink_signal_trap;

/* A net.serve that runs. `signalled` tells it that a signal came, and gives 1 when one came before. */
typedef struct blink_signal_server {
    struct blink_signal_server* next;
    int (*signalled)(void* server, int sig);
    void* server;
    /* The signal that it took, or 0. */
    int took;
} blink_signal_server;

typedef struct blink_signal_slot {
    int held;
    /* The channel of the trap that holds the signal, or NULL when the servers hold it. */
    blink_channel* ch;
    struct sigaction before;
} blink_signal_slot;

typedef struct blink_signal_state {
    pthread_mutex_t mu;
    int started;
    volatile int wake_rd;
    volatile int wake_wr;
    int noted[NSIG];
    blink_signal_slot slots[NSIG];
    blink_signal_server* servers;
    /* Of the last signal that servers took: how many of them still run, and if one of those that
       ended had an open port. */
    int takers;
    int answered;
} blink_signal_state;

#define BLINK_SIGNAL_STATE_INIT { .mu = PTHREAD_MUTEX_INITIALIZER, .wake_rd = -1, .wake_wr = -1 }

#ifdef BLINK_USE_EXTERN_RUNTIME_STORAGE
  #ifdef BLINK_RUNTIME_STORAGE_DEFINE
    blink_signal_state blink_signals = BLINK_SIGNAL_STATE_INIT;
  #else
    extern blink_signal_state blink_signals;
  #endif
#else
BLINK_UNUSED static blink_signal_state blink_signals = BLINK_SIGNAL_STATE_INIT;
#endif

BLINK_RT_FN void blink_gc_signals_init(void);
BLINK_RT_FN blink_signal_trap* blink_signal_trap_open(const blink_list* sigs);
BLINK_RT_FN blink_signal_trap* blink_signal_trap_mock(blink_channel* ch);
BLINK_RT_FN blink_channel* blink_signal_trap_channel(blink_signal_trap* t);
BLINK_RT_FN int64_t blink_signal_trap_err(blink_signal_trap* t);
BLINK_RT_FN int64_t blink_signal_trap_bad(blink_signal_trap* t);
BLINK_RT_FN void blink_signal_trap_close(blink_signal_trap* t);

#ifndef BLINK_RUNTIME_DECLS_ONLY

/* The collector starts its stopped threads again with SIGXCPU unless told otherwise, and a program
   can want that one (std.process.SIGXCPU). No real-time signal: the kernel refuses to queue one at
   RLIMIT_SIGPENDING, and the collector then ends the program. */
BLINK_RT_FN void blink_gc_signals_init(void) {
#if defined(__linux__) && defined(SIGSTKFLT)
    GC_set_thr_restart_signal(SIGSTKFLT);
#endif
}

/* Async-signal-safe. */
static void blink_signal_note(int sig) {
    int e = errno;
    __atomic_store_n(&blink_signals.noted[sig], 1, __ATOMIC_SEQ_CST);
    ssize_t r = write(blink_signals.wake_wr, "", 1);
    (void)r;
    errno = e;
}

/* A fault of the program itself. A return from the handler would run the same instruction again. */
static int blink_signal_is_fault(int sig, const siginfo_t* info) {
    if (sig != SIGSEGV && sig != SIGBUS && sig != SIGFPE && sig != SIGILL && sig != SIGTRAP) return 0;
    /* macOS numbers the codes of kill and sigqueue from 0x10001. */
    return info != NULL && info->si_code > 0 && info->si_code < 0x10000;
}

static void blink_signal_on_signal(int sig, siginfo_t* info, void* context) {
    (void)context;
    if (blink_signal_is_fault(sig, info)) {
        signal(sig, SIG_DFL);
        raise(sig);
        return;
    }
    blink_signal_note(sig);
}

/* Called by the handler that takes SIGINT while a process.run waits. 1 when a trap or a server
   holds it. */
static int blink_signal_note_if_held(int sig) {
    if (!__atomic_load_n(&blink_signals.slots[sig].held, __ATOMIC_SEQ_CST)) return 0;
    blink_signal_note(sig);
    return 1;
}

/* 0 when the channel is full. A signal that the program has not read yet takes a second one of
   its kind, as POSIX merges two pending ones. */
static int blink_signal_put(blink_channel* ch, int64_t sig) {
    int done = 1;
    pthread_mutex_lock(&ch->mutex);
    if (!ch->closed) {
        int merged = 0;
        for (int64_t i = 0; i < ch->count && !merged; i++) {
            int64_t at;
            memcpy(&at, ch->slots + ((ch->head + i) % ch->capacity) * ch->elem_size, sizeof at);
            merged = at == sig;
        }
        if (!merged && ch->count >= ch->capacity) {
            done = 0;
        } else if (!merged) {
            memcpy(ch->slots + ch->tail * ch->elem_size, &sig, sizeof sig);
            ch->tail = (ch->tail + 1) % ch->capacity;
            ch->count++;
            blink_waitq_wake_all(&ch->recv_waiters);
            pthread_cond_broadcast(&ch->recv_cond);
        }
    }
    pthread_mutex_unlock(&ch->mutex);
    return done;
}

/* The exit code is the one of the signal. No exit() or close() of the program runs, but no limited
   child outlives it. */
static void blink_signal_end_program(int sig) {
    if (blink_limits.started) {
        pthread_mutex_lock(&blink_limits.mu);
        blink_limits_end_locked();
    }
    _exit(128 + sig);
}

/* Caller holds blink_signals.mu. One signal stops each server; the second one ends the program. */
static void blink_signal_servers_locked(int sig) {
    int again = 0;
    for (blink_signal_server* v = blink_signals.servers; v != NULL; v = v->next) again |= v->signalled(v->server, sig);
    if (again) blink_signal_end_program(sig);
    blink_signals.takers = 0;
    blink_signals.answered = 0;
    for (blink_signal_server* v = blink_signals.servers; v != NULL; v = v->next) {
        v->took = sig;
        blink_signals.takers++;
    }
}

/* Sends the process a signal that it has already had once. When the child of the run that waits got
   it the first time, the handler of that run would send it to the child again. */
static void blink_signal_again(int sig) {
    int child_has_it = 0;
    if (sig == SIGINT) {
        pthread_mutex_lock(&blink_sigint_mu);
        child_has_it = blink_sigint_users > 0 && blink_child_pid > 0 && blink_sigint_sent == blink_child_pid;
        if (child_has_it && !blink_signal_note_if_held(sig)) blink_got_sigint = 1;
        pthread_mutex_unlock(&blink_sigint_mu);
    }
    if (!child_has_it) kill(getpid(), sig);
}

/* Caller holds blink_signals.mu. 1 when a signal still waits for a place in its channel. */
static int blink_signal_deliver_locked(int sig) {
    if (!__atomic_exchange_n(&blink_signals.noted[sig], 0, __ATOMIC_SEQ_CST)) return 0;
    blink_channel* ch = blink_signals.slots[sig].ch;
    if (blink_signals.slots[sig].held && ch == NULL) {
        blink_signal_servers_locked(sig);
        return 0;
    }
    if (ch == NULL) {
        /* The handler ran while the holder let go: the signal belongs to the action from before. */
        blink_signal_again(sig);
        return 0;
    }
    if (blink_signal_put(ch, sig)) return 0;
    __atomic_store_n(&blink_signals.noted[sig], 1, __ATOMIC_SEQ_CST);
    return 1;
}

static void* blink_signal_main(void* arg) {
    (void)arg;
    int retry = 0;
    for (;;) {
        struct pollfd p = { .fd = blink_signals.wake_rd, .events = POLLIN, .revents = 0 };
        poll(&p, 1, retry ? BLINK_SIGNAL_RETRY_MS : -1);
        char drain[64];
        while (read(blink_signals.wake_rd, drain, sizeof drain) > 0) {}
        retry = 0;
        pthread_mutex_lock(&blink_signals.mu);
        for (int sig = 1; sig < NSIG; sig++) retry |= blink_signal_deliver_locked(sig);
        pthread_mutex_unlock(&blink_signals.mu);
    }
    return NULL;
}

static int blink_signal_is_collectors(int sig) {
    return sig == GC_get_suspend_signal() || sig == GC_get_thr_restart_signal();
}

/* Caller holds blink_signals.mu. 0 once the thread runs, else an errno. */
static int blink_signal_start_locked(void) {
    if (blink_signals.started) return 0;
    int wake[2] = {-1, -1};
    if (blink_child_pipe(wake) < 0) return errno;
    for (int i = 0; i < 2; i++) {
        int fl = fcntl(wake[i], F_GETFL);
        if (fl >= 0) fcntl(wake[i], F_SETFL, fl | O_NONBLOCK);
    }
    blink_signals.wake_rd = wake[0];
    blink_signals.wake_wr = wake[1];
    sigset_t block, old;
    sigfillset(&block);
    for (int sig = 1; sig < NSIG; sig++) {
        if (blink_signal_is_collectors(sig)) sigdelset(&block, sig);
    }
    pthread_sigmask(SIG_BLOCK, &block, &old);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    int e = pthread_create(&t, &attr, blink_signal_main, NULL);
    pthread_attr_destroy(&attr);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (e != 0) {
        blink_signals.wake_rd = -1;
        blink_signals.wake_wr = -1;
        blink_child_close_pair(wake);
        return e;
    }
    blink_signals.started = 1;
    return 0;
}

/* Caller holds blink_signals.mu. The mutex of the SIGINT action covers each change here too: a
   process.run that waits has its own SIGINT action set, and the one to change is the saved one. */
static int blink_signal_take_locked(int sig, blink_channel* ch) {
    blink_signal_slot* slot = &blink_signals.slots[sig];
    if (slot->held || blink_signal_is_collectors(sig)) return EBUSY;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = blink_signal_on_signal;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    int e = 0;
    pthread_mutex_lock(&blink_sigint_mu);
    slot->ch = ch;
    __atomic_store_n(&slot->held, 1, __ATOMIC_SEQ_CST);
    if (sig == SIGINT && blink_sigint_users > 0) {
        slot->before = blink_sigint_saved;
        blink_sigint_saved = sa;
    } else if (sigaction(sig, &sa, &slot->before) != 0) {
        e = errno;
        slot->ch = NULL;
        __atomic_store_n(&slot->held, 0, __ATOMIC_SEQ_CST);
    }
    pthread_mutex_unlock(&blink_sigint_mu);
    return e;
}

/* Caller holds blink_sigint_mu. The action that a program started by this one gets for sig, where
   it is not the current one: a trap, a server or a run that waits set the current one. */
static int blink_signal_childs_action(int sig, struct sigaction* out) {
    if (blink_signals.slots[sig].held) *out = blink_signals.slots[sig].before;
    else if (sig == SIGINT && blink_sigint_users > 0) *out = blink_sigint_saved;
    else return 0;
    return 1;
}

static int blink_signal_is_ignored(const struct sigaction* sa) {
    return !(sa->sa_flags & SA_SIGINFO) && sa->sa_handler == SIG_IGN;
}

/* Runs in a forked child with each signal blocked. It sets what the exec will leave: an ignored
   signal stays ignored, and each other one has its default action. */
static void blink_signal_child_reset(void) {
    struct sigaction sa;
    for (int sig = 1; sig < NSIG; sig++) {
        if (!blink_signal_childs_action(sig, &sa) && sigaction(sig, NULL, &sa) != 0) continue;
        void (*action)(int) = blink_signal_is_ignored(&sa) ? SIG_IGN : SIG_DFL;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = action;
        sigaction(sig, &sa, NULL);
    }
}

/* The exec itself turns each handler into the default action, but an ignored signal has to be
   ignored before it. */
static int blink_signal_exec(const char* cmd, char** argv) {
    struct sigaction now[NSIG];
    int changed[NSIG] = {0};
    pthread_mutex_lock(&blink_sigint_mu);
    for (int sig = 1; sig < NSIG; sig++) {
        struct sigaction sa;
        if (!blink_signal_childs_action(sig, &sa)) continue;
        if (!blink_signal_is_ignored(&sa)) continue;
        changed[sig] = sigaction(sig, &sa, &now[sig]) == 0;
    }
    execvp(cmd, argv);
    int e = errno;
    for (int sig = 1; sig < NSIG; sig++) {
        if (changed[sig]) sigaction(sig, &now[sig], NULL);
    }
    pthread_mutex_unlock(&blink_sigint_mu);
    return e;
}

/* Caller holds blink_signals.mu. */
static void blink_signal_give_locked(int sig) {
    blink_signal_slot* slot = &blink_signals.slots[sig];
    struct sigaction back = slot->before;
    pthread_mutex_lock(&blink_sigint_mu);
    /* The limits thread may have started while the trap was open. Its handler ends the limited
       children and then the program, which is the default action of a program that has them. */
    if ((sig == SIGINT || sig == SIGTERM) && blink_limits.started && blink_sigaction_is_default(&back)) {
        memset(&back, 0, sizeof(back));
        back.sa_handler = blink_limits_on_signal;
        back.sa_flags = SA_RESTART;
    }
    if (sig == SIGINT && blink_sigint_users > 0) blink_sigint_saved = back;
    else sigaction(sig, &back, NULL);
    slot->ch = NULL;
    __atomic_store_n(&slot->held, 0, __ATOMIC_SEQ_CST);
    pthread_mutex_unlock(&blink_sigint_mu);
}

static blink_signal_trap* blink_signal_trap_new(blink_channel* ch) {
    blink_signal_trap* t = (blink_signal_trap*)blink_alloc_shared(sizeof(blink_signal_trap));
    t->ch = ch;
    t->held = 0;
    t->err = 0;
    t->bad = 0;
    return t;
}

/* Takes each signal or none. A failure is the errno and the signal in the trap. */
BLINK_RT_FN blink_signal_trap* blink_signal_trap_open(const blink_list* sigs) {
    int64_t n = blink_list_len(sigs);
    blink_channel* ch = blink_channel_new_sized(n < 16 ? 16 : n, (int64_t)sizeof(int64_t));
    blink_signal_trap* t = blink_signal_trap_new(ch);
    pthread_mutex_lock(&blink_signals.mu);
    for (int64_t i = 0; i < n && t->err == 0; i++) {
        int64_t sig = (int64_t)(intptr_t)blink_list_get(sigs, i);
        if (sig < 1 || sig >= NSIG || sig == SIGKILL || sig == SIGSTOP) {
            t->err = EINVAL;
        } else if (blink_signals.slots[sig].ch != ch) {
            t->err = blink_signal_start_locked();
            if (t->err == 0) t->err = blink_signal_take_locked((int)sig, ch);
            if (t->err == 0) t->held++;
        }
        if (t->err != 0) t->bad = sig;
    }
    if (t->err != 0) {
        /* A signal that came meanwhile goes on to the action from before. */
        for (int sig = 1; sig < NSIG; sig++) {
            if (blink_signals.slots[sig].ch == ch) blink_signal_give_locked(sig);
        }
        t->held = 0;
        if (blink_signals.started) {
            ssize_t r = write(blink_signals.wake_wr, "", 1);
            (void)r;
        }
    }
    ch->from_signals = t->held > 0;
    pthread_mutex_unlock(&blink_signals.mu);
    return t;
}

BLINK_RT_FN blink_signal_trap* blink_signal_trap_mock(blink_channel* ch) {
    return blink_signal_trap_new(ch);
}

BLINK_RT_FN blink_channel* blink_signal_trap_channel(blink_signal_trap* t) { return t->ch; }
BLINK_RT_FN int64_t blink_signal_trap_err(blink_signal_trap* t) { return t->err; }
BLINK_RT_FN int64_t blink_signal_trap_bad(blink_signal_trap* t) { return t->bad; }

/* A second close does nothing: the slots of the trap are free, and another trap may hold them. */
BLINK_RT_FN void blink_signal_trap_close(blink_signal_trap* t) {
    pthread_mutex_lock(&blink_signals.mu);
    if (t->held > 0) {
        for (int sig = 1; sig < NSIG; sig++) {
            if (blink_signals.slots[sig].ch != t->ch) continue;
            /* A signal from before the close is one that the trap took. With no place left in the
               channel it is lost, as its action from before must not run for it. */
            if (blink_signal_deliver_locked(sig)) __atomic_store_n(&blink_signals.noted[sig], 0, __ATOMIC_SEQ_CST);
            blink_signal_give_locked(sig);
        }
        t->held = 0;
    }
    pthread_mutex_unlock(&blink_signals.mu);
    blink_channel_close(t->ch);
}

static const int blink_signal_server_sigs[2] = { SIGTERM, SIGINT };

static int blink_signal_is_servers(int sig) {
    pthread_mutex_lock(&blink_signals.mu);
    int yes = blink_signals.slots[sig].held && blink_signals.slots[sig].ch == NULL;
    pthread_mutex_unlock(&blink_signals.mu);
    return yes;
}

/* Holds SIGTERM and SIGINT for a server until blink_signal_serve_end. A signal that a trap holds
   stays with the trap, also when the trap closes first. Returns 0, or an errno. */
static int blink_signal_serve_begin(blink_signal_server* v) {
    int e = 0;
    pthread_mutex_lock(&blink_signals.mu);
    e = blink_signal_start_locked();
    v->next = blink_signals.servers;
    blink_signals.servers = v;
    for (int i = 0; i < 2 && e == 0; i++) {
        int sig = blink_signal_server_sigs[i];
        if (!blink_signals.slots[sig].held) e = blink_signal_take_locked(sig, NULL);
    }
    pthread_mutex_unlock(&blink_signals.mu);
    return e;
}

/* `served` is 0 for a server that never had an open port. When no server that took a signal had
   one, the signal has stopped nothing, so it goes to the action that holds now. */
static void blink_signal_serve_end(blink_signal_server* v, int served) {
    int unanswered = 0;
    pthread_mutex_lock(&blink_signals.mu);
    blink_signal_server** at = &blink_signals.servers;
    while (*at != NULL && *at != v) at = &(*at)->next;
    if (*at == v) {
        /* A signal that came while this server ran is its signal. */
        for (int i = 0; i < 2; i++) {
            int sig = blink_signal_server_sigs[i];
            if (blink_signals.slots[sig].held && blink_signals.slots[sig].ch == NULL) blink_signal_deliver_locked(sig);
        }
        *at = v->next;
        if (v->took) {
            blink_signals.answered |= served;
            if (--blink_signals.takers == 0 && !blink_signals.answered) unanswered = v->took;
        }
        for (int i = 0; i < 2 && blink_signals.servers == NULL; i++) {
            int sig = blink_signal_server_sigs[i];
            if (blink_signals.slots[sig].held && blink_signals.slots[sig].ch == NULL) blink_signal_give_locked(sig);
        }
        if (blink_signals.started) {
            ssize_t r = write(blink_signals.wake_wr, "", 1);
            (void)r;
        }
    }
    pthread_mutex_unlock(&blink_signals.mu);
    if (unanswered) blink_signal_again(unanswered);
}

#endif
#endif
