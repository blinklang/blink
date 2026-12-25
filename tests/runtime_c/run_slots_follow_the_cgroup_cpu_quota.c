/* The pool has one run slot per CPU the process may use, and a cgroup v2 CPU quota lowers that
   count. The tests give the reader a directory of their own in place of /sys/fs/cgroup, since a
   test cannot set a quota on a host with no delegated cpu controller. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures = 0;
static char dir[] = "/tmp/blink-cpu-quota-XXXXXX";

/* The pool reads the fixed system paths. This sends those reads to the test's directory, so a
   pool that stops asking for the quota fails here. */
static FILE* fopen_in_dir(const char* path, const char* mode) {
    static const char fs[] = "/sys/fs/cgroup";
    char mine[8192];
    if (strcmp(path, "/proc/self/cgroup") == 0) snprintf(mine, sizeof mine, "%s/self", dir);
    else if (strncmp(path, fs, sizeof fs - 1) == 0) snprintf(mine, sizeof mine, "%s/fs%s", dir, path + sizeof fs - 1);
    else return fopen(path, mode);
    return fopen(mine, mode);
}
#define fopen fopen_in_dir
#include "runtime.h"

#define CHECK_EQ(got, want, what) do { \
    long g_ = (long)(got), w_ = (long)(want); \
    if (g_ != w_) { fprintf(stderr, "%s: got %ld, want %ld\n", what, g_, w_); failures++; } \
} while (0)

static void put(const char* rel, const char* text) {
    char path[600];
    snprintf(path, sizeof path, "%s/%s", dir, rel);
    FILE* f = fopen(path, "w");
    if (!f) { perror(path); exit(2); }
    fputs(text, f);
    fclose(f);
}

static void drop(const char* rel) {
    char path[600];
    snprintf(path, sizeof path, "%s/%s", dir, rel);
    remove(path);
}

static void make_dir(const char* rel) {
    char path[600];
    snprintf(path, sizeof path, "%s/%s", dir, rel);
    if (mkdir(path, 0700) != 0) { perror(path); exit(2); }
}

static long quota(void) {
    char root[600], self[600];
    snprintf(root, sizeof root, "%s/fs", dir);
    snprintf(self, sizeof self, "%s/self", dir);
    return blink_cgroup_cpu_quota(root, self);
}

int main(void) {
#ifdef __linux__
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }
    make_dir("fs");
    make_dir("fs/a");
    make_dir("fs/a/b");

    CHECK_EQ(quota(), 0, "no /proc/self/cgroup");
    put("self", "0::/a/b\n");
    CHECK_EQ(quota(), 0, "no cpu.max at any level");

    put("fs/a/b/cpu.max", "max 100000\n");
    CHECK_EQ(quota(), 0, "max is no quota");
    put("fs/a/b/cpu.max", "100000 100000\n");
    CHECK_EQ(quota(), 1, "one CPU");
    put("fs/a/b/cpu.max", "50000 100000\n");
    CHECK_EQ(quota(), 1, "half a CPU keeps one slot");
    put("fs/a/b/cpu.max", "250000 100000\n");
    CHECK_EQ(quota(), 3, "2.5 CPUs round up");
    put("fs/a/b/cpu.max", "80000 20000\n");
    CHECK_EQ(quota(), 4, "a period other than 100 ms");

    put("fs/a/cpu.max", "200000 100000\n");
    CHECK_EQ(quota(), 2, "a smaller quota of the parent");
    put("fs/a/b/cpu.max", "max 100000\n");
    CHECK_EQ(quota(), 2, "the parent's quota when the leaf has none");
    put("fs/a/cpu.max", "800000 100000\n");
    put("fs/a/b/cpu.max", "300000 100000\n");
    CHECK_EQ(quota(), 3, "a smaller quota of the leaf");

    /* A container with a cgroup namespace: the path is / and the root holds its own quota. */
    put("self", "0::/\n");
    put("fs/cpu.max", "150000 100000\n");
    CHECK_EQ(quota(), 2, "the quota at the root of the namespace");
    drop("fs/cpu.max");
    CHECK_EQ(quota(), 0, "the root of the host has no cpu.max");

    /* A host that also mounts v1 hierarchies: only the 0:: line is v2. */
    put("self", "5:cpu,cpuacct:/x\n1:name=systemd:/y\n0::/a/b\n");
    CHECK_EQ(quota(), 3, "the 0:: line after v1 lines");
    put("self", "5:cpu,cpuacct:/a/b\n");
    CHECK_EQ(quota(), 0, "no v2 line");

    put("self", "0::/a/b\n");
    drop("fs/a/cpu.max");
    put("fs/a/b/cpu.max", "junk\n");
    CHECK_EQ(quota(), 0, "text that is no quota");
    put("fs/a/b/cpu.max", "0 0\n");
    CHECK_EQ(quota(), 0, "a period of zero");
    put("fs/a/b/cpu.max", "");
    CHECK_EQ(quota(), 0, "an empty file");

    cpu_set_t set;
    if (sched_getaffinity(0, sizeof set, &set) != 0) { perror("sched_getaffinity"); return 2; }
    int cpus = CPU_COUNT(&set);
    CHECK_EQ(blink_threadpool_init(0)->base, cpus, "slots of a pool with no quota");
    put("fs/a/b/cpu.max", "100000 100000\n");
    CHECK_EQ(blink_threadpool_init(0)->base, 1, "slots of a pool with a quota of one CPU");
    put("fs/a/b/cpu.max", "9000000000 100000\n");
    CHECK_EQ(blink_threadpool_init(0)->base, cpus, "slots of a pool with a quota above its CPUs");

    drop("fs/a/b/cpu.max");
    drop("fs/a/b");
    drop("fs/a");
    drop("fs");
    drop("self");
    rmdir(dir);
#endif
    if (failures) return 1;
    printf("ok\n");
    return 0;
}
