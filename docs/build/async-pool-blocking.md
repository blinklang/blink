# Async pool: tasks that block

Status: design for the interim runtime (OS threads, no fibers), 2026-12-18. The rules come from
sections/04_effects.md §4.13 *A task that waits does not stop other tasks* and
decisions/waiting-tasks-progress.md. This file says how the runtime meets them.

## The problem

`async.spawn` puts a task on one pool of OS threads. A task runs to its end on one thread: the
runtime has no fibers, no stack switch and no I/O poller. When a task waits, its thread waits too.

The pool has a fixed 4 threads (`src/cg_emit.bl` emits `blink_threadpool_init(4)`). This gives two
faults:

1. Slow: 8 tasks that each block 0.5 s in `process.run` take 1 s, in two rounds of 4. An HTTP
   server under `net.serve` stops answering when 4 clients sit idle.
2. Hang: 4 tasks that each spawn a child task and await it hang for good. Each outer task holds a
   thread in `h.await`, and the children wait in the queue with no thread to run them (MVCE in the
   bug ticket). A channel recv in a task can hang the same way.

More threads by CPU count only move the limit: 24 waiting tasks hang a 24-core machine.

## What other runtimes do

The figures in this table are from memory, not checked against current docs.

| Runtime | Model | When a task blocks |
|---|---|---|
| Go | Goroutines on M threads, GOMAXPROCS "P" slots (one per core) | Channel, lock and await waits park the goroutine, not the thread. Sockets go through a poller, so no thread waits. A real syscall marks the thread "in syscall"; a monitor thread (sysmon) takes the P away after about 20 µs and gives it to another thread, starting one if needed. Thread cap 10 000 (the program crashes past it). |
| Tokio (Rust) | Fixed worker per core + a separate blocking pool | The user must call `spawn_blocking` (or `block_in_place`). The blocking pool grows to 512 threads and keeps idle ones 10 s. A blocking call on a worker without it starves the runtime. |
| Java ForkJoinPool / virtual threads | Fixed carriers per core | `ManagedBlocker` (and the JDK around file I/O) tells the pool a carrier will block, and the pool adds a compensating thread for that time. |
| Erlang | Schedulers per core | Native code that blocks must run on "dirty" schedulers, chosen by the author. |

Two ways appear: the runtime finds the blocking itself (Go, Java), or the user marks it (Tokio,
Erlang). Blink's effects already name every blocking operation (`Process`, `Net`, `FS`, `Time`,
channels, `await`), and all of them reach a runtime C function. So the runtime can find most
blocking itself, as Go does, and the user writes nothing.

The exception is user `@ffi` calls. A binding to `pq`, `sqlite3` or `curl` blocks in C that the
runtime never sees. Go treats every cgo call as a syscall; the Blink equivalent is an enter/exit
pair that the compiler emits around each `@ffi` call. Most `@ffi` calls are short, which makes
the cost of each handoff matter (question 1).

## Design: Go's slot handoff, without goroutines

**Slots.** The pool keeps one run slot per CPU the process may run on (Go's P; `sched_getaffinity`, so `taskset` and cgroup cpusets lower it; `sysconf` is the fallback). A cgroup v2 CPU quota lowers the count too: the smallest `cpu.max` from the process's cgroup up to the mount root, rounded up (`blink_cgroup_cpu_quota`). The runtime does not read a cgroup v1 quota. A test that needs one slot runs its probe under `taskset -c 0`. A thread must hold a slot to run
Blink code. Base threads = slot count. The main thread is a task and holds a slot too.

**Two kinds of wait, as §4.13 names them.** Each wait site calls `enter` before it waits and
`exit` after it. `enter` gives the slot back; if a task is queued and no idle thread exists, the
pool wakes or starts one. `exit` takes a slot back, and waits for one if none is free, so at most
"slot count" threads run Blink code at once. `exit` comes after the thread lets go of the channel
or handle mutex, or other waiters stall behind it.

- *Blink waits* (`handle.await`, scope join, `send` on a full buffer, `recv` on an empty channel)
  have no count limit. The thread waits; the pool starts another thread if work is queued.
  Await of a task that has not started yet runs that task inline on the waiting thread (no new
  thread, and it cannot deadlock: the waiter needs exactly that task). No other queued task runs
  inline, because a task run inside a `recv` or `send` frame can need the waiter to go on.
- *Foreign waits* (each call of an `@ffi` fn whose row is not `! ()`, emitted by the compiler,
  and the runtime operations that reach the world: process run and wait, sleep, socket, file and
  stdin I/O, the read of the OS entropy source, and the `io` prints) count toward the foreign limit. Past the limit the call waits in FIFO order
  for a free place, and the first such wait per process writes one stderr line that names
  `BLINK_MAX_FOREIGN_WAITS`. A print waits for a place too, so it can wait as long as the calls that
  hold all places; the warning line itself takes no place. A `! ()` call is not a wait and holds its
  slot.

**Spawns.** A spawn is not a wait, but a loop of spawns on the only slot would keep every other task
from running, and the queue would grow without limit. So a spawn that finds 1024 tasks queued
(`BLINK_SPAWN_QUEUE_MAX`) gives its slot to the oldest of them, also when another slot is free. When
fewer than 512 are left, or its scope stops, it takes a slot again and checks for a stop. It counts
as `pending` in between, so the deadlock check reports nothing. A task that gave its slot this way
keeps its thread, so the number doubles for each 8 tasks that wait like this: 2000 tasks that each
spawn 200 tasks need fewer than 50 threads, not one thread each. A loop that spawns no more and never
waits still holds its slot.

Why 1024: each hand-over costs a thread switch, so a small number makes a loop of short tasks slow.
A loop of 100,000 empty tasks on one CPU, median of 5 runs, took 0.67 s with a limit of 1, 0.09 s
with 16 or 64, 0.05 s with 256, 0.04 s with 1024, and 0.24 s with no limit. 1024 was the fastest
number tried, and a queue of 1024 tasks is still small: 12 MB at most at the peak, against 49 MB with no limit.

**Handoff is eager**: `enter` gives the slot back at once (no monitor thread). When nothing is
queued it costs one lock pair and wakes no thread, so a short C call pays little. If profiles
show the cost, add Go's lazy handoff (a monitor takes a slot only after ~20 µs) later.

**Limit.** `BLINK_MAX_FOREIGN_WAITS`, read once before `main` in every program; ASCII digits, 64
or more; a bad value prints the var and value on stderr and exits 2. Unset: 256 (Tokio uses 512,
Go 10 000; a place is a thread that exists only while its call waits).

**Thread start failure.** Blink waits have no limit other than memory. If `pthread_create` fails
when a Blink wait needs a thread for queued work, the runtime panics with a message that names
the thread count; it never queues the work in silence, because that is the old hang.

**Deadlock.** The pool counts tasks that run, tasks in a foreign wait and tasks in a Blink wait.
When the first two are zero, nothing is queued, and the third is not, the runtime panics
(§2.20, exit 101 with no hook) and lists each waiting task with its wait site. The compiler
passes the source position to each Blink wait call for this report.

**Idle threads** above the base exit after 10 s.

**Homed handlers** (§4.15.4, not built yet) service waiting ops at Blink waits and the runtime's
blocking I/O, not at `@ffi` calls: the `enter` hook of those sites is where that goes.

## Later

Go's full model (park the task, not the thread; a socket poller) needs fibers or compiler-made
continuations. It removes the thread per Blink wait. Out of scope here.

## Tests (by structure, not by time)

- The §4.13 example (64 nested awaits + 8 channel readers) prints `4060` and ends.
- The §4.13 deadlock example panics with exit 101 and names both wait sites.
- `BLINK_MAX_FOREIGN_WAITS=16` and `=abc` exit 2 before `main`; `=512` runs.
- More foreign waits than the limit: the program ends and stderr has the line once.
- 1 000 CPU-bound tasks keep the thread count at base plus a small constant.
- A `! ()` `@ffi` call emits no enter/exit; a call with a world row does.

## As built

**Hook.** `blink_foreign_wait_enter()` and `blink_foreign_wait_exit(int)` (bootstrap/runtime_thread.h). Enter, under the pool lock: give the slot back (the same helper a Blink wait uses, so a slot waiter or queued work gets it), count the task as in a foreign wait, start a worker if work is queued and none is idle, take a ticket, and wait on `foreign_cond` until the ticket is next and fewer than the limit hold a place. The loop runs without a slot, so a queued call never blocks other tasks. The ticket order is FIFO. The first call that has to queue writes the one warning line (pool lock released, once per process) and re-checks. Exit clears the thread-local flag, frees the place, wakes the queue and takes a slot as `blink_wait_exit` does. Enter returns 0 and exit does nothing when the thread holds no slot (a program with no async, a thread outside the pool) and when the thread is already in a foreign wait, so a nested call (an `@ffi` call inside a runtime op that is itself wrapped) brackets once.

**Counters** (under the pool mutex, for the deadlock check): running = `base - slots_free`; `foreign_waiting` = tasks that hold a place or queue for one; `foreign_held` = places in use; `blink_waiting` = tasks in a Blink wait.

**Limit.** `blink_foreign_limit_init()` runs in the generated `main` shim right after `GC_INIT`, in every program. It reads the variable once into `__blink_max_foreign_waits`; a later `env.set_var` has no effect.

**`@ffi` calls.** The pair sits in the per-fn C wrapper that the compiler writes for each `@ffi` fn (`foreign_call_block` and `foreign_cast_back_block` in src/cg_decl.bl), not at each call site. One site covers a direct call and a call through a fn value. The wrapper brackets only a fn whose row is not the spelled empty row `! ()`. The place is given back before the answer is returned, and before the cast-back of a pointer or string answer. An `@ffi` fn over a runtime symbol, such as `blink_mkdir`, has the wrapper too. A `@runtime` binding has none; the runtime brackets its own blocking calls instead.

**Runtime sites that bracket themselves** (each wraps its whole op, so its inner reads, polls and sleeps count once): `time` sleep; `blink_read_file`, `blink_write_file`, `blink_list_dir`, `blink_fs_stat`, `blink_fs_remove`; each `io` print, eprint and log default, with the raw forms; stdin read_bytes, read_line and read_all; `blink_read`, `blink_write`, `blink_recv`, `blink_send`, `blink_open`, `blink_waitpid`, `blink_getentropy`; `crypto.random_bytes`; the seed read of `Rand`; TCP listen, accept, connect, read, read_bytes, read_all, send_all; unix socket connect, accept (once and with a wait), wait_any, read_line, write; process run, spawn, wait and their limited variants. The seed read of `Rand` gives the slot back but is not a stop point: only the first draw of a thread reads the source, so a stop there would depend on which thread runs the task. `env.cwd`, the link of the program's own file and the process id have no bracket: the kernel answers them from memory, so they do not wait. The limits thread, the SIGCHLD helper and other runtime threads hold no slot, so the hook does nothing there.

**Locks.** The pair goes outside any runtime lock the op takes: exit takes a slot back, and a task that holds a slot may wait for that lock. The stdin reads bracket the stdin lock (enter before the lock, exit after the unlock). An `io` print takes the lock of its C stream only after enter, so a task that waits there for the stream holds no slot. `trace.log` and the `--trace` writers are different: they have no bracket, so they take the stderr lock and write while the task holds its slot. No other wrapped site holds a runtime lock across the pair: the pid table, box and limits locks are taken inside ops that are bracketed from outside, and the file, socket, errno and sleep sites take none.

**Panic hook.** The hook runs on the thread that panics, and the process ends after it. Other tasks may hold every slot for good, so a thread in the hook never waits for a slot or for a foreign place: enter gives the slot back, and exit takes one even when `slots_free` is 0, which can make the count negative for that time. The flag `__blink_in_panic_hook` is thread-local, so the waits of other tasks do not change.

**Cleanup.** A stop does not stop a cleanup, also one that starts at a normal block end. A guard exit sets the thread-local `__blink_cleanup_floor` to the scope that is current when the cleanup starts. A stop of that scope, or of a scope around it, does not count until the cleanup ends. A scope that the cleanup opens is above the floor, so a panic in one of its tasks still stops it.

**Cost.** A file read of a task now gives its slot back, so a task that reads a file can make the pool start a thread for queued work. A test that counts pool threads must not read `/proc` inside a task.

## As built: deadlock panic

**Check.** `blink_deadlock_check_locked(pool)` (pool mutex held) finds a deadlock when `blink_waiting > 0` and `pending`, running tasks, `foreign_waiting`, queued work and `slot_waiters` are all 0. `pending` counts tasks that a waker signalled, or that left a wait, and do not hold a slot yet. The check runs when a wait registers, when a woken waiter loses the race and re-queues, when a worker finishes a task, and when `main` gives its slot at shutdown. A program with no `async.spawn` has no pool, so it has no check.

**No false positive.** Each channel has a wait queue for senders and one for receivers, and each handle has one for awaiters. A queue is two counters (`wait`, `wake`) under the object's mutex. A waker (send, recv, close, handle completion) moves every waiter of the queue from `wait` to `wake` and raises `pending` under the pool mutex, then broadcasts. So a signalled task counts as runnable from the signal. A woken waiter whose predicate is still false puts itself back (`wake` to `wait`) and re-runs the check. Lock order is object, then pool. Wake paths: recv (a send signals receivers), send (a recv signals senders), close (both queues), handle completion (awaiters; a scope drain waits through await), inline run of a task that has not started (the waiter holds its slot, so a task runs), slot handoff (`slot_waiters` blocks the check; `pending` becomes a slot waiter in one step), foreign wait exit (same step), a worker that finishes (check after `slots_free` rises), shutdown.

**Report.** `deadlock: N tasks wait and no task can wake them`, then one line per wait: `task K waits in <op> at <file>:<line>:<col>`, sorted by spawn number, `main` last. K is `blink_task.id`, the spawn count under the pool mutex; the worker sets thread-local `__blink_task_id` (0 is `main`). A task that runs a not-started task inline keeps its own wait line, so the report names both. The panic runs `__blink_panic_hook_run` first (the `with on_panic` record is process-global), then `__blink_panic_dispatch`, so it exits 101 without a hook. The task that finds the deadlock does not panic unless it is the one chosen. The check chooses one waiter under the pool mutex: the newest task that waits in a cleanup while it unwinds or is stopped, else `main` if it sleeps on an object, else the lowest task number, and only a wait on an object (a rec with a mutex and condition) can be chosen. The check marks that rec `doomed`, keeps the report in it, and the finder wakes it through the object's mutex and condition, so no wake is lost. The chosen waiter sees `doomed` in `blink_wait_requeue` (its predicate is false, so it is not a real wake), leaves its wait, takes its slot back and panics on its own thread, with that thread's own `assert_panics`, test hook and cleanup state. So whether a catch sees the panic does not depend on which thread found it. One report is live at a time (`pool->deadlocked`, cleared when the chosen waiter leaves). When the chosen waiter is in a task that runs inline, the panic belongs to the thread that waits for that task. The task runs its cleanups, leaves through its own frame (`__blink_task_leave`), and its handle ends as stopped. `blink_handle_join_op` then takes the inline wait rec out of the pool's list and raises the same report, so each inline level puts its thread state back on the normal path. A cleanup of a task that unwinds or is stopped is the exception: the panic is raised at the wait in the cleanup and becomes an E0824 entry. A cleanup that began at a normal block end counts too when the stop came later (`blink_stopped_floor`); the task then goes on with its stop, unless an `assert_panics` in the cleanup catches the panic.

**ABI.** The compiler passes the source position of a wait to new entry points (`blink_handle_await_sited`, `blink_channel_recv_value_sited`, `blink_channel_send_value_parts_sited`, `blink_async_scope_open`, `blink_async_scope_drain_sited`). The old entry points stay, with no position, so code that an older compiler emitted still links; its report line has no `at`. `blink_async_scope_open` returns the handle list with the scope's position in element 0.
