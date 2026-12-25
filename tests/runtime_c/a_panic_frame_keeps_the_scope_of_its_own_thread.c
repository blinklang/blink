/* A panic frame gives back the scope that was current when it opened. Blink code cannot nest
   assert_panics, so the nested and the two-thread cases set the scopes here. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "runtime.h"
#include <stdio.h>

static int failures = 0;
#define CHECK(cond, what) do { \
    if (!(cond)) { fprintf(stderr, "%s\n", what); failures++; } \
} while (0)

static blink_scope outer, middle, inner, other;

static void set_scope(blink_scope* cur, blink_scope* own) {
    __blink_scope_cur = cur;
    __blink_scope_own = own;
}

static void* on_another_thread(void* arg) {
    (void)arg;
    CHECK(__blink_scope_cur == NULL && __blink_scope_own == NULL, "a new thread starts with a scope");
    set_scope(&other, &other);
    __blink_panic_frame f;
    __blink_panic_frame_enter(&f);
    if (setjmp(__blink_panic_jmp) == 0) {
        set_scope(&inner, NULL);
        __blink_panic_dispatch("on a thread");
    }
    __blink_panic_frame_leave(&f);
    CHECK(__blink_scope_cur == &other && __blink_scope_own == &other, "the thread lost its own scope");
    return NULL;
}

int main(void) {
    GC_INIT();
    set_scope(&outer, NULL);
    __blink_panic_frame a;
    __blink_panic_frame_enter(&a);
    if (setjmp(__blink_panic_jmp) == 0) {
        set_scope(&middle, &middle);
        __blink_panic_frame b;
        __blink_panic_frame_enter(&b);
        if (setjmp(__blink_panic_jmp) == 0) {
            set_scope(&inner, &inner);
            __blink_panic_dispatch("inner");
        }
        __blink_panic_frame_leave(&b);
        CHECK(__blink_scope_cur == &middle && __blink_scope_own == &middle, "the inner catch gave back another scope");

        pthread_t t;
        if (pthread_create(&t, NULL, on_another_thread, NULL) != 0) return 2;
        pthread_join(t, NULL);
        CHECK(__blink_scope_cur == &middle && __blink_scope_own == &middle, "a catch on another thread changed this scope");
        __blink_panic_dispatch("outer");
    }
    __blink_panic_frame_leave(&a);
    CHECK(__blink_scope_cur == &outer && __blink_scope_own == NULL, "the outer catch gave back another scope");
    if (failures == 0) printf("ok\n");
    return failures != 0;
}
