/* The move of this program into D/blink.self before its first memory or processes limit.
   The kernel can refuse the controller write with EBUSY for a short time after a child of
   this program was reaped, and no test can make that window open on demand. So this test
   replaces the kernel: BLINK_CG_MOVE_WRITE takes the two writes of the move, and D is a
   plain directory whose cgroup.procs the replacement keeps as the kernel would. As the
   kernel does, it refuses the controller write while D lists a process.

   The test shortens the try time to 0.5 s, as the gate runs it on each change; the rows
   scale with it.

   Rows:
     busy-then-free   EBUSY for 0.3 of the try time, then the write takes: the move succeeds.
     always-busy      EBUSY every time: the move gives EBUSY after a bounded time.
     busy-not-kept    a move that gave EBUSY is tried again by the next limit; the
                      processes it moved stay in the leaf and are not moved twice.
     other-kept       an errno other than EBUSY comes back at once and is kept.
     gone-pid-waits   a pid that is gone (ESRCH) but still listed in D for 0.3 of the try
                      time: the move waits in steps for it to leave, and does not spin. */

/* runtime.h sets the feature macros, so it comes before any libc header. */
static int stand_in_write(const char* path, const char* text);
#define BLINK_CG_MOVE_WRITE stand_in_write
#define BLINK_CG_MOVE_TRY_NS 500000000LL
#include "runtime.h"

#define TRY_S ((double)BLINK_CG_MOVE_TRY_NS / 1e9)

enum policy { FREE, BUSY_UNTIL, BUSY, DENY, GONE_UNTIL };
static enum policy policy;
static double busy_until;
static int subtree_calls, leaf_calls;
static char enable_text[64];
static char d_dir[512];

static double now_s(void) {
    return (double)blink_limits_now() / 1e9;
}

static int ends_with(const char* s, const char* tail) {
    size_t n = strlen(s), m = strlen(tail);
    return n >= m && strcmp(s + n - m, tail) == 0;
}

static void write_text(const char* path, const char* text, const char* mode) {
    FILE* f = fopen(path, mode);
    if (f == NULL) { perror(path); exit(2); }
    fputs(text, f);
    fclose(f);
}

static int d_lists_a_process(void) {
    char d_procs[600];
    snprintf(d_procs, sizeof(d_procs), "%s/cgroup.procs", d_dir);
    char* text = blink_cg_slurp(d_procs);
    int listed = text != NULL && text[0] != 0;
    free(text);
    return listed;
}

static int stand_in_write(const char* path, const char* text) {
    if (ends_with(path, "/blink.self/cgroup.procs")) {
        leaf_calls++;
        if (policy == GONE_UNTIL) return ESRCH;
        /* The kernel takes the pid out of D as it puts it in the leaf. */
        char d_procs[600], line[64];
        snprintf(d_procs, sizeof(d_procs), "%s/cgroup.procs", d_dir);
        write_text(d_procs, "", "w");
        snprintf(line, sizeof(line), "%s\n", text);
        write_text(path, line, "a");
        return 0;
    }
    if (ends_with(path, "/cgroup.subtree_control")) {
        subtree_calls++;
        snprintf(enable_text, sizeof(enable_text), "%s", text);
        if (policy == GONE_UNTIL && now_s() >= busy_until) {
            char d_procs[600];
            snprintf(d_procs, sizeof(d_procs), "%s/cgroup.procs", d_dir);
            write_text(d_procs, "", "w");
        }
        if (d_lists_a_process()) return EBUSY;
        if (policy == BUSY || (policy == BUSY_UNTIL && now_s() < busy_until)) return EBUSY;
        if (policy == DENY) return EACCES;
        return 0;
    }
    return EINVAL;
}

static int failed = 0;

#define CHECK(row, cond, ...) do { \
        if (!(cond)) { failed = 1; printf("FAIL %s: ", row); printf(__VA_ARGS__); printf("\n"); } \
    } while (0)

static void remove_d(void) {
    if (d_dir[0] == 0) return;
    const char* files[] = { "blink.self/cgroup.procs", "cgroup.procs", "cgroup.subtree_control" };
    char path[600];
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", d_dir, files[i]);
        unlink(path);
    }
    snprintf(path, sizeof(path), "%s/blink.self", d_dir);
    rmdir(path);
    rmdir(d_dir);
    d_dir[0] = 0;
}

/* Each row starts from a D that lists only this program, as the kernel shows it before the
   first limit, so no row sees what an earlier row left. */
static void fresh(void) {
    remove_d();
    snprintf(d_dir, sizeof(d_dir), "%s/blink-cg-move-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (mkdtemp(d_dir) == NULL) { perror("mkdtemp"); exit(2); }
    char path[600], pid[32];
    snprintf(path, sizeof(path), "%s/cgroup.procs", d_dir);
    snprintf(pid, sizeof(pid), "%d\n", (int)getpid());
    write_text(path, pid, "w");
    snprintf(path, sizeof(path), "%s/cgroup.subtree_control", d_dir);
    write_text(path, "", "w");
    memcpy(blink_cg.dir, d_dir, strlen(d_dir) + 1);
    blink_cg.memory_ok = 1;
    blink_cg.pids_ok = 1;
    blink_cg.move = 0;
    subtree_calls = 0;
    leaf_calls = 0;
    enable_text[0] = 0;
}

static int leaf_holds_self_once(void) {
    char path[600];
    snprintf(path, sizeof(path), "%s/blink.self/cgroup.procs", d_dir);
    char* text = blink_cg_slurp(path);
    if (text == NULL) return 0;
    char want[32];
    snprintf(want, sizeof(want), "%d\n", (int)getpid());
    int ok = strcmp(text, want) == 0;
    free(text);
    return ok;
}

int main(void) {
    double t0;
    int e;

    fresh();
    policy = BUSY_UNTIL;
    busy_until = now_s() + 0.3 * TRY_S;
    t0 = now_s();
    e = blink_cg_move_locked();
    CHECK("busy-then-free", e == 0, "move gave errno %d (%s) after %.3f s and %d controller writes",
          e, strerror(e), now_s() - t0, subtree_calls);
    CHECK("busy-then-free", strcmp(enable_text, "+memory +pids") == 0, "controller write was \"%s\"", enable_text);
    CHECK("busy-then-free", leaf_holds_self_once(), "the leaf does not hold this program once");

    fresh();
    policy = BUSY;
    t0 = now_s();
    e = blink_cg_move_now();
    double took = now_s() - t0;
    CHECK("always-busy", e == EBUSY, "move gave errno %d (%s), want EBUSY", e, strerror(e));
    /* The upper bound leaves room for a loaded gate host. */
    CHECK("always-busy", took >= TRY_S && took <= TRY_S + 2.0, "move gave up after %.3f s, want %.1f to %.1f s",
          took, TRY_S, TRY_S + 2.0);

    fresh();
    policy = BUSY;
    e = blink_cg_move_locked();
    CHECK("busy-not-kept", e == EBUSY, "first move gave errno %d (%s), want EBUSY", e, strerror(e));
    CHECK("busy-not-kept", leaf_calls == 1, "first move wrote the leaf %d times, want 1", leaf_calls);
    policy = FREE;
    int before = subtree_calls;
    leaf_calls = 0;
    e = blink_cg_move_locked();
    CHECK("busy-not-kept", e == 0, "next move gave errno %d (%s), want 0", e, strerror(e));
    CHECK("busy-not-kept", subtree_calls > before, "next move kept the old EBUSY and did not try again");
    CHECK("busy-not-kept", leaf_calls == 0, "next move wrote the leaf %d times, want 0", leaf_calls);
    CHECK("busy-not-kept", leaf_holds_self_once(), "the leaf does not hold this program once");
    e = blink_cg_move_locked();
    CHECK("busy-not-kept", e == 0, "a move after the move gave errno %d (%s), want 0", e, strerror(e));

    fresh();
    policy = DENY;
    t0 = now_s();
    e = blink_cg_move_locked();
    took = now_s() - t0;
    CHECK("other-kept", e == EACCES, "move gave errno %d (%s), want EACCES", e, strerror(e));
    CHECK("other-kept", subtree_calls == 1, "move wrote the controllers %d times, want 1", subtree_calls);
    CHECK("other-kept", took < 0.5, "move took %.3f s, want no wait", took);
    policy = FREE;
    before = subtree_calls;
    e = blink_cg_move_locked();
    CHECK("other-kept", e == EACCES, "next move gave errno %d (%s), want the kept EACCES", e, strerror(e));
    CHECK("other-kept", subtree_calls == before, "next move tried the controller write again");

    fresh();
    policy = GONE_UNTIL;
    busy_until = now_s() + 0.3 * TRY_S;
    e = blink_cg_move_now();
    CHECK("gone-pid-waits", e == 0, "move gave errno %d (%s), want 0", e, strerror(e));
    /* 50 ms steps give a few rounds; a spin makes thousands. */
    CHECK("gone-pid-waits", leaf_calls <= 20, "move wrote the leaf %d times, want a few", leaf_calls);

    remove_d();
    if (!failed) printf("ok\n");
    return failed;
}
