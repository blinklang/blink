#ifndef BLINK_RUNTIME_REQUEST_H
#define BLINK_RUNTIME_REQUEST_H

/* The catch frame that the HTTP server puts around each request (spec §4.4.2 *A panic in a
   request*). Only std.http_dispatch binds it, so no user code can make one. */

#define BLINK_REQUEST_CAUSE 0
#define BLINK_REQUEST_LATER 1
#define BLINK_REQUEST_CLEANUP 2

/* Runs `body` in the frame. The list is empty when it returned, and else holds the cause first,
   then each other task panic of the request, then each panic of a cleanup. A stop of a scope
   around the frame is not a panic, and goes on outward. When panics of the request came before
   the stop, the list holds them with no cause, and the caller goes on with the stop after it
   reports them (blink_stop_point). */
BLINK_RT_FN blink_list* blink_request_frame_run(blink_closure* body);
#ifndef BLINK_RUNTIME_DECLS_ONLY
/* What the frame puts back. It is a cleanup entry too: a failed assertion on the thread of a test
   leaves for the frame of the test and never comes back here. */
typedef struct {
    struct blink_scope* own;
    jmp_buf* task_stop;
    size_t task_stop_mark;
    blink_request* request;
    int others;
    int warnings;
    int64_t trace_top;
    int64_t trace_mute;
} blink_request_outer;

static void blink_request_outer_restore(void* p, int ok) {
    (void)ok;
    blink_request_outer* o = (blink_request_outer*)p;
    __blink_scope_own = o->own;
    __blink_task_stop = o->task_stop;
    __blink_task_stop_mark = o->task_stop_mark;
    __blink_request_cur = o->request;
}

/* The record of a text that is whole, or cut as a panic buffer or a cleanup warning cuts it. */
static const blink_panic_parts* blink_request_parts(const blink_request* r, const char* text) {
    size_t n = strlen(text);
    for (int64_t i = blink_list_len(r->panic_parts) - 1; i >= 0; i--) {
        const blink_panic_parts* p = (const blink_panic_parts*)blink_list_get(r->panic_parts, i);
        if (strcmp(p->text, text) == 0) return p;
        if (strlen(p->text) < BLINK_PANIC_MSG_SIZE) continue;
        char cut[BLINK_PANIC_MSG_SIZE];
        blink_panic_text_copy(cut, p->text);
        if (strcmp(cut, text) == 0) return p;
        if (n == BLINK_CLEANUP_WARN_MSG_SIZE - 1 && strncmp(p->text, text, n) == 0) return p;
    }
    return NULL;
}

static void blink_request_push_str(blink_list* out, const char* s) {
    blink_list_push(out, (void*)blink_str_from_bytes_gc(s, (int64_t)strlen(s)));
}

/* One caught panic is four strings: its kind as a digit, its message, its place as `file:line`,
   empty when it has none, and the async.spawn site of its task, empty when it is not of a task. */
static void blink_request_push(blink_list* out, const blink_request* r, int kind, const char* text, const char* site_file, int64_t site_line) {
    char digit[2] = { (char)('0' + kind), '\0' };
    const blink_panic_parts* p = blink_request_parts(r, text);
    blink_request_push_str(out, digit);
    blink_request_push_str(out, p ? p->message : strncmp(text, "panic: ", 7) == 0 ? text + 7 : text);
    blink_request_push_str(out, p ? p->place : "");
    blink_list_push(out, site_file ? (void*)blink_str_format("%s:%lld", site_file, (long long)site_line) : (void*)BLINK_STR_EMPTY);
}

BLINK_RT_FN blink_list* blink_request_frame_run(blink_closure* body) {
    blink_request* request = (blink_request*)blink_alloc_shared(sizeof(blink_request));
    pthread_mutex_init(&request->mu, NULL);
    blink_arena_t* arena = __blink_current_arena;
    __blink_current_arena = NULL;
    request->task_panics = blink_list_new();
    request->panic_parts = blink_list_new();
    blink_list* out = blink_list_new();
    __blink_current_arena = arena;

    blink_request_outer outer = {
        __blink_scope_own, __blink_task_stop, __blink_task_stop_mark, __blink_request_cur,
        __blink_other_panic_count, __blink_cleanup_warning_count,
        __blink_trace_frame_top, __blink_trace_mute_count,
    };
    const int outer_armed = __blink_panic_armed;
    const size_t outer_top = __blink_panic_cleanup_top;
    __blink_cleanup_push(&outer, blink_request_outer_restore, NULL);
    __blink_panic_frame frame;
    __blink_panic_frame_enter(&frame);
    jmp_buf stop;
    __blink_scope_own = NULL;
    __blink_task_stop = &stop;
    __blink_task_stop_mark = __blink_panic_cleanup_top;
    __blink_request_cur = request;

    volatile int how = 0;
    volatile int reraised = 0;
    volatile int64_t began = 0;
    void* volatile outcome = NULL;
    char text[BLINK_PANIC_MSG_SIZE];
    if (setjmp(__blink_panic_jmp) == 0) {
        switch (setjmp(stop)) {
        case 0:
            ((void (*)(const blink_closure*))body->fn_ptr)(body);
            break;
        case 2:
            outcome = __blink_test_task_take_outcome();
            snprintf(text, sizeof(text), "%s", __blink_test_task_outcome_text(outcome));
            reraised = __blink_test_task_outcome_raised(outcome);
            began = __blink_test_task_outcome_ns(outcome);
            how = __blink_test_task_outcome_kind(outcome) == BLINK_TASK_OUTCOME_SKIP ? 3 : 1;
            break;
        default:
            how = 2;
            break;
        }
    } else {
        reraised = __blink_panic_reraised;
        began = __blink_panic_ns;
        memcpy(text, __blink_panic_msg, BLINK_PANIC_MSG_SIZE);
        how = 1;
    }
    __blink_panic_frame_leave(&frame);
    __blink_panic_armed = outer_armed;
    __blink_panic_cleanup_top = outer_top;
    __blink_test_skip_passed(outer_top);
    blink_request_outer_restore(&outer, 0);
    if (how == 0) return out;

    __blink_current_arena = arena;
    __blink_trace_frame_top = outer.trace_top;
    __blink_trace_mute_count = outer.trace_mute;
    if (how == 3) {
        __blink_test_task_outcome_raise(outcome, text);
        __blink_panic_dispatch(text);
    }
    if (outcome) __blink_test_task_outcome_free(outcome);
    /* The panics of this request are in `out`, so the thread keeps none of them. */
    int warned = __blink_cleanup_warning_count < BLINK_CLEANUP_WARN_MAX ? __blink_cleanup_warning_count : BLINK_CLEANUP_WARN_MAX;
    __blink_other_panic_count = outer.others;
    __blink_cleanup_warning_count = outer.warnings;

    __blink_current_arena = NULL;
    pthread_mutex_lock(&request->mu);
    int64_t n = blink_list_len(request->task_panics);
    blink_task_panic* cause = NULL;
    for (int64_t i = 0; how == 1 && i < n; i++) {
        blink_task_panic* p = (blink_task_panic*)blink_list_get(request->task_panics, i);
        int earlier = reraised ? !cause && strcmp(p->text, text) == 0 : p->ns < (cause ? cause->ns : began);
        if (earlier) cause = p;
    }
    if (how == 1) blink_request_push(out, request, BLINK_REQUEST_CAUSE, cause ? cause->text : text, cause ? cause->site_file : NULL, cause ? cause->site_line : 0);
    /* The first panic is the cause (spec §4.13), so a later one of the handler itself is not. */
    if (cause && !reraised) blink_request_push(out, request, BLINK_REQUEST_LATER, text, NULL, 0);
    for (int64_t i = 0; i < n; i++) {
        blink_task_panic* p = (blink_task_panic*)blink_list_get(request->task_panics, i);
        if (p != cause) blink_request_push(out, request, BLINK_REQUEST_LATER, p->text, p->site_file, p->site_line);
    }
    for (int i = outer.warnings; i < warned; i++) {
        blink_request_push(out, request, BLINK_REQUEST_CLEANUP, __blink_cleanup_warnings[i], NULL, 0);
    }
    pthread_mutex_unlock(&request->mu);
    __blink_current_arena = arena;
    if (how == 2 && blink_list_len(out) == 0) {
        blink_stop_unwind();
        __blink_panic_dispatch(blink_scope_chain_cause(__blink_scope_cur));
    }
    return out;
}
#endif

/* One line of the server on stderr, in one write. It goes past the IO handler of the program: the
   line is of the server, not of a handler. Under --trace each stderr line must be JSON, and no
   filter may drop the line. */
BLINK_RT_FN void blink_server_note(const char* line);
#ifndef BLINK_RUNTIME_DECLS_ONLY
BLINK_RT_FN void blink_server_note(const char* line) {
    if (__blink_trace.active) {
        blink_trace_write_guard g;
        if (!blink_trace_write_begin(&g)) return;
        blink_trace_put_head("note", "std.http_server.serve", "std.http_server", 0);
        fputs(",\"channel\":\"blink.http\",\"msg\":\"", stderr);
        blink_trace_put_json(stderr, line, -1);
        fputs("\"", stderr);
        blink_trace_put_tail(0);
        blink_trace_write_end(&g);
        return;
    }
    const char* whole = blink_str_format("blink: %s\n", line);
    fwrite(whole, 1, strlen(whole), stderr);
}
#endif

#endif /* BLINK_RUNTIME_REQUEST_H */
