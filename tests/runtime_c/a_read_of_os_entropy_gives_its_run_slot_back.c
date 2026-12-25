/* Rand seeds from the OS entropy source, and early in the boot that read can wait. A Blink
   program cannot make it wait, so the source is replaced here by one that reads the pool. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdio.h>

#if defined(__linux__)
static int failures = 0;
static long reads = 0;
static long slot_held = 0;

#define getrandom getrandom_that_looks_at_the_slot
#include "runtime.h"

ssize_t getrandom_that_looks_at_the_slot(void* buf, size_t n, unsigned int flags) {
    (void)flags;
    reads++;
    slot_held += __blink_holds_slot;
    memset(buf, 7, n);
    return (ssize_t)n;
}

#define CHECK_EQ(got, want, what) do { \
    long g_ = (long)(got), w_ = (long)(want); \
    if (g_ != w_) { fprintf(stderr, "%s: got %ld, want %ld\n", what, g_, w_); failures++; } \
} while (0)

int main(void) {
    GC_INIT();
    __blink_pool = blink_threadpool_init(1);
    CHECK_EQ(__blink_holds_slot, 1, "main holds the slot");

    blink_rand_default_int(NULL, 0, 9);
    CHECK_EQ(reads, 1, "the first draw reads the source");
    CHECK_EQ(slot_held, 0, "Rand holds the slot during the read");
    CHECK_EQ(__blink_holds_slot, 1, "main holds the slot after the draw");

    blink_crypto_random_bytes(8);
    CHECK_EQ(reads, 2, "crypto.random_bytes reads the source");
    CHECK_EQ(slot_held, 0, "crypto.random_bytes holds the slot during the read");
    CHECK_EQ(__blink_holds_slot, 1, "main holds the slot after the bytes");
    return failures == 0 ? 0 : 1;
}
#else
int main(void) { return 0; }
#endif
