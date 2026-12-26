/* The count of open arenas goes up once when an arena opens and down once when it ends. A
   second end would make the count too low. Generated code ends each arena once, so no Blink
   program can cause that, and this test does it in C. A --debug build must stop with exit
   code 101. */

#include "runtime.h"
#include <sys/wait.h>
#include <unistd.h>

static int bad = 0;

static void expect(const char* what, int64_t got, int64_t want) {
    if (got == want) return;
    fprintf(stderr, "FAIL %s: want %lld, got %lld\n", what, (long long)want, (long long)got);
    bad = 1;
}

static void end_innermost(int destroy) {
    blink_arena_t* a = __blink_open_arena;
    __blink_open_arena = a->parent;
    if (destroy) blink_arena_destroy(a);
    blink_arena_ended();
}

int main(void) {
    GC_INIT();
    __blink_open_arena = blink_arena_create(0);
    expect("one open", blink_arena_open_count(), 1);
    __blink_open_arena = blink_arena_create(0);
    expect("two open", blink_arena_open_count(), 2);

    /* A task that runs inline on this thread opens and ends its own arena. */
    blink_arena_t* waiter = __blink_open_arena;
    __blink_open_arena = NULL;
    __blink_open_arena = blink_arena_create(0);
    expect("three open in an inline task", blink_arena_open_count(), 3);
    end_innermost(1);
    __blink_open_arena = waiter;
    expect("two open after an inline task", blink_arena_open_count(), 2);

    end_innermost(0);
    expect("one open after a panic left the inner one", blink_arena_open_count(), 1);
    end_innermost(1);
    expect("none open", blink_arena_open_count(), 0);

    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return 2; }
    if (pid == 0) {
        blink_arena_ended();
        _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    expect("a second end exits", WIFEXITED(status) ? WEXITSTATUS(status) : -1, 101);
    return bad;
}
