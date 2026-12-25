/* The count of open arenas goes up once when an arena opens and down once when it ends. A
   second end would make the count too low, and a store would keep a box that ends before its
   container. Generated code ends each arena once, so no Blink program can cause that, and
   this test does it in C. A --debug build must stop with exit code 101. It also asks which
   boxes a store finds in its home, at addresses a Blink program cannot choose. */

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
    blink_arena_t* a = __blink_current_arena;
    __blink_current_arena = a->parent;
    if (destroy) blink_arena_destroy(a);
    blink_arena_ended();
}

int main(void) {
    GC_INIT();
    expect("a store on the heap with no arena open keeps", blink_rehome_keeps(NULL), 1);
    __blink_current_arena = blink_arena_create(0);
    expect("one open", blink_arena_open_count(), 1);
    blink_arena_t* outer = __blink_current_arena;
    __blink_current_arena = blink_arena_create(0);
    expect("two open", blink_arena_open_count(), 2);
    expect("a store in the innermost arena keeps", blink_rehome_keeps(__blink_current_arena), 1);
    expect("a store in the outer arena copies", blink_rehome_keeps(outer), 0);

    /* What a task sees that runs inline on this thread. */
    blink_arena_t* waiter = __blink_current_arena;
    __blink_current_arena = NULL;
    expect("an inline task's store on the heap copies", blink_rehome_keeps(NULL), 0);
    __blink_current_arena = blink_arena_create(0);
    expect("an inline task's store in its own arena copies", blink_rehome_keeps(__blink_current_arena), 0);
    end_innermost(1);
    __blink_current_arena = waiter;

    end_innermost(0);
    expect("one open after a panic left the inner one", blink_arena_open_count(), 1);
    expect("a store in the arena that is left keeps", blink_rehome_keeps(outer), 1);
    end_innermost(1);
    expect("none open", blink_arena_open_count(), 0);

    /* A box is kept only in the used part of the newest chunk of the home. */
    blink_arena_t* home = __blink_current_arena = blink_arena_create(0);
    char* box = (char*)blink_arena_alloc(home, 32);
    blink_arena_chunk* first = home->head;
    expect("a box in the newest chunk is kept", blink_rehome_home_has(home, box), 1);
    expect("the last used byte is inside", blink_rehome_home_has(home, first->data + first->used - 1), 1);
    expect("the end of the used part is outside", blink_rehome_home_has(home, first->data + first->used), 0);
    expect("the byte before the chunk is outside", blink_rehome_home_has(home, first->data - 1), 0);
    expect("NULL is outside", blink_rehome_home_has(home, NULL), 0);
    while (home->head == first) blink_arena_alloc(home, 32);
    expect("the end of a full chunk is outside", blink_rehome_home_has(home, first->data + first->capacity), 0);
    expect("a box in an older chunk is copied", blink_rehome_home_has(home, box), 0);
    blink_arena_t* other = blink_arena_create(0);
    expect("a box in another arena is copied", blink_rehome_home_has(home, blink_arena_alloc(other, 32)), 0);
    blink_arena_destroy(other);
    blink_arena_ended();
    expect("a store on the heap copies", blink_rehome_home_has(NULL, box), 0);

    /* `home` is the innermost arena and the only open one, so the count alone keeps a box. */
    expect("a box in an older chunk stays", blink_rehome_stays(home, box), 1);
    blink_arena_t* later = __blink_current_arena = blink_arena_create(0);
    expect("a box in the newest chunk of an outer home stays", blink_rehome_stays(home, blink_arena_alloc(home, 32)), 1);
    expect("a box in an older chunk of an outer home is copied", blink_rehome_stays(home, box), 0);
    expect("a box of the inner arena is copied", blink_rehome_stays(home, blink_arena_alloc(later, 32)), 0);
    expect("a store on the heap from an arena copies", blink_rehome_stays(NULL, box), 0);
    end_innermost(1);
    end_innermost(1);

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
