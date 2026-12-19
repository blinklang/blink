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
   server under `server_serve_async` stops answering when 4 clients sit idle.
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

**Slots.** The pool keeps one run slot per CPU the process may run on (Go's P; `sched_getaffinity`, so `taskset` and cgroup cpusets lower it; `sysconf` is the fallback). A test that needs one slot runs its probe under `taskset -c 0`. A thread must hold a slot to run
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
  and the runtime operations that reach the world: process run and wait, sleep, socket and
  file and stdin I/O) count toward the foreign limit. Past the limit the call waits in FIFO order
  for a free place, and the first such wait per process writes one stderr line that names
  `BLINK_MAX_FOREIGN_WAITS`. A `! ()` call is not a wait and holds its slot.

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
