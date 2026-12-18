[< All Decisions](../DECISIONS.md)

# A Task That Waits Does Not Stop Other Tasks — Design Rationale

The question: should Blink promise that a task that waits does not stop other tasks? The
runtime ran tasks on a fixed pool of 4 OS threads, and a waiting task held its thread. So 8 calls
of `process.run("sleep", ["0.5"])` in 8 tasks took 1.0 s, and a program with nested `h.await` in
more than 4 tasks hung with no output. The ticket asked: say anything at all (Q0); what to promise
(Q1); which foreign calls count as waiting (Q2); what happens when waits pass the limit of the
runtime (Q3); and who may set that limit (Q4). The panel added a question on deadlock (Q6).

Already decided: green threads with structured concurrency and `Async` as an effect (5-0, see the
Concurrency model row); `Async` has no handler in v1 (E0545); the row `! ()` on an `@ffi` decl
claims that the result depends only on the arguments (6-0,
[ffi-hidden-state-rows.md](ffi-hidden-state-rows.md)).

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds.

#### Phase A — Independent proposals

All six said yes to Q0. Excerpts, verbatim:

- **Systems:**

> **Q0: yes, say something.** A program that ends and a program that hangs forever are different results the user can see. The spec already says "green threads (M:N)" and calls `handle.await` "a suspension point". With 4 threads, the nested-await MVCE hangs, and that already breaks the ratified model. The spec must state the progress rule. The thread count, slot handoff and monitor thread stay in docs/build/.
>
> ## Proposal S1 (my pick): two classes of wait, two promises
>
> **Class 1, Blink waits:** `handle.await`, the join at `async.scope` exit, `ch.send` and `ch.recv`. A task in a Blink wait **holds no run slot and has no count limit** other than memory. If one task is ready to run, it runs. In a green-thread model this is what "suspend" means.
>
> **Class 2, foreign waits:** each stdlib operation with a world effect (`Process`, `Net`, `FS`, `Time`, stdin), and each `@ffi` call whose row is not `! ()`. A foreign wait does not stop other tasks from running. At least **64** foreign waits run at the same time on every target (a portable floor, like POSIX `_POSIX_OPEN_MAX`). The implementation may allow more.
>
> **`@ffi ... ! ()` is not a wait.** The 6-0 vote already makes `! ()` mean "the result depends only on the arguments". The runtime gives no handoff to that call, so it costs nothing. We need no new annotation, because the row already holds this information.
>
> **Q3, past the limit:** Class 1 has no limit. A foreign wait over the implementation cap waits in FIFO order for a free foreign slot, and the runtime writes one warning to stderr per process. That is a slowdown, not a hang. It can deadlock only when a foreign call waits for a task that is queued behind it, and the program then has more than 64 blocked C calls in flight, which is outside the floor.
>
> **Q4:** two runtime env vars, read once at start (precedent §8.15.7): `BLINK_MAX_PROCS` sets the run slots (default: the CPU count the process may use, cgroup quota included), and `BLINK_MAX_BLOCKING` sets the foreign-wait cap (it cannot go below 64). Put neither in the manifest. A library manifest does not know the machine it will deploy on, and no OS thread is exposed, as ratified.

- **Web/Scripting:**

> ## Proposal W1 (main): "waiting never stops other tasks", with no knobs
>
> **Q0/Q1.** Add one paragraph to §4.13, under *Structured concurrency guarantees*, titled *Waiting does not stop other tasks*. Promise: while a task waits, every other task that can run makes progress. No pool size, thread count or core count appears in the spec. The number of tasks that wait at the same time does not change whether a program ends. It can change only how long the program takes.
>
> **Q2. Every wait counts. The user marks nothing.**
> - Blink waits: `handle.await`, `ch.send` on a full buffer, `ch.recv`, scope exit.
> - World waits: each stdlib operation with a world effect (`Process`, `Net`, `FS`, `Time`, stdin).
> - Every `@ffi` call. No `@blocking` annotation. The author of a `pq` or `curl` binding will forget it, and the bug report goes to Blink. Go's cgo rule is the right default for the 90% case; a cost on each short C call is a performance chore, not a spec question.
>
> **Q3. Above the runtime's limit:**
> - Blink waits never count toward a limit. 10 000 tasks in `handle.await` still end. (How: the waiting thread runs queued tasks, or the task parks. That is docs/build/, not spec.)
> - World waits above the limit may queue: a task waits to start its syscall. That is slow but always live, because a `sleep` or a socket read ends on its own and does not wait for another Blink task.
> - The first time a world wait queues, the runtime writes one line to stderr that names the limit. Silent slowness is the worst Stack Overflow question there is.
>
> **Q4. No manifest key and no in-program API.** A program that must tune a thread count has left the 90% case. The runtime may read one env var (precedent: `BLINK_TRACE_CHANNELS`, §8.15.7), listed in the runtime chapter, not in §4.13. The spec does not promise a default.

- **PLT:**

> ## Q0: yes, the spec must say this
>
> Today a program's meaning depends on how many tasks wait at the same time. A function `f ! Async`
> that ends when called once hangs when 4 callers run it at the same time. So you cannot reason
> about `f` on its own: the meaning of `async.scope` does not compose. A rule that only holds "in
> practice" for small programs is not a rule. The ratified model is M:N green threads, and the
> main promise of green threads is that a wait suspends the task, not the machine. The spec must
> state that promise as a liveness rule. The pool size, threads and handoff stay in docs/build/.
>

> ## Proposal P2: the wait limit (Q3)
>
> A real machine has a finite number of threads, so P1 needs one stated exception. The rule must
> never be a silent hang, because a hang that the unbounded model does not have is a wrong answer
> with no diagnostic.
>
> - The runtime has a wait limit: the number of tasks that may wait at the same time while a ready
>   task needs to run. The spec gives a minimum (I propose 1024), not a fixed value.
> - A task that starts a wait when the limit is full and a ready task has nowhere to run panics at
>   that wait with a runtime message that names the limit and how to raise it. The panic goes
>   through the normal structured path: it reaches the scope and cancels the siblings.
> - Waits with no ready task behind them never panic, so a server with many idle connections and
>   no queued work is not killed by the limit alone.
>
> The limit is a resource bound of the same kind as stack depth or memory: it is not part of the
> meaning of a program, only of whether the machine can run it.
>
> ## Proposal P3: who sets the limit (Q4)
>
> The environment sets it, not source code. `BLINK_MAX_WAITING=<n>`, read once at start (precedent
> §8.15.7). The `[package]` manifest of the root binary may set a default; a library manifest
> cannot (two libraries with different limits do not compose). No API in the language: a global
> setting in code would let a library change the meaning of its caller.

- **DevOps:**

> **Q0: yes.** The spec must say this. A user cannot see the pool size, but they can see "the
> program ends" or "the program hangs", so this is observable behavior, not an internal.
>
> **Q1: the promise (new paragraph in 4.13, after the structured concurrency guarantees).** A task
> that waits (`handle.await`, scope exit, `ch.send`, `ch.recv`, a stdlib operation with a world
> effect, an `@ffi` call) never stops a task that is ready to run. The spec sets no pool size and
> no thread count. CPU-bound tasks may share cores; that is allowed to be slow, never to hang.
>
> **Q2: every `@ffi` call counts as waiting.** No annotation. An annotation is a thing a binding
> author forgets, and the result is starvation that no tool can point at. Go made the same choice
> for cgo. The per-call cost is a runtime matter (docs/build/), not spec.
>
> **Q3: two cases, two outcomes, never silence.**
>
> (a) **True deadlock.** Every task waits on another Blink task (await, scope exit, channel) and no
> task is in a syscall or `@ffi` call. No event can ever wake one. The runtime panics in the root

- **AI/ML:**

> ## Proposal A (my pick): a progress promise, no markers, a loud limit
>
> **Behavior.**
>
> 1. **Q1, the promise (new paragraph in 4.13, after *Structured concurrency guarantees*).** A task
>    that waits does not stop another task from running. "Waits" means `handle.await`, scope exit,
>    `ch.send` on a full channel, `ch.recv` on an empty one, and every call whose row has a world
>    effect (`Process`, `Net`, `FS`, `Time`, ...). The spec sets no pool size and does not say how
>    many tasks run at the same time; that is runtime detail.
> 2. **Q2: every `@ffi` call counts as waiting.** No annotation, no `spawn_blocking`. The author
>    writes nothing and cannot get it wrong. Tokio's split is the top fault in AI-written async Rust
>    (a blocking call on a worker thread). Blink's effect rows already name the blocking calls, so
>    one more decision point for the author buys nothing. `@ffi ! ()` (pure) may count as not
>    waiting; that is an optimization the runtime may take, not a rule the user sees.
> 3. **Q3: at the limit the program panics, it never hangs.** When the runtime cannot start a
>    thread for a new wait, it panics at that wait with a message that names the limit, the count
>    of waiting tasks, and the env var. A panic gives a site and a fix; a hang gives neither.
> 4. **Added Q5: a full deadlock panics too.** When every task waits on a channel or a handle and

- **Minimalism:**

> ## Position in one line
>
> Add one progress rule to §4.13 and nothing else: no pool size, no new syntax, no annotation, no
> manifest key, no spec env var. The hang is a bug the spec already forbids in spirit; the spec only
> needs to say so in words.
>
> ## Q0: say something? Yes, one rule
>
> The spec already calls `handle.await` "a suspension point: the current task suspends", and it shows
> a channel used as a semaphore (`sem.recv().unwrap()`). A program that is correct by §4.13 text
> hangs today. That is a behavior a user can see, so per owner policy it belongs in sections/. But
> the rule must be about *progress*, not about *threads*. Threads are runtime internals.
>
> ## Q1: the promise (end of §4.13, next to "The runtime schedules tasks implicitly")
>
> **Proposal M1 — progress rule.** A task that waits does not stop any other task from running. If a
> task is ready to run, it starts or goes on in finite time, whatever number of other tasks wait.
> A program hangs only if its own tasks wait on each other in a cycle (or on something outside the

> ## Q2: which foreign calls count as waiting? All of them, with no marker
>
> Every `@ffi` call counts. The alternative, a `@blocking` annotation, is new surface that the
> binding author must remember, and a wrong guess brings the hang back silently. The cost of "all"
> is a runtime cost (handoff on each C call), and that is a docs/build/ problem the implementation
> can solve (lazy handoff, as Go does) without the spec. If a measured case later shows the cost
> matters, the fix is an opt-out such as `@ffi(nonblocking)` — added then, not now (YAGNI).
>
> ## Q3: more waiting tasks than the runtime can give threads
>
> **Proposal M3 — fail loud, never hang.** Running out of OS threads is like running out of memory:
> a resource limit of the machine, not of the language. The spec says: if the runtime cannot keep
> the M1 rule because a system resource ran out, the program stops with a runtime error that says
> so (on stderr, non-zero exit). It must not hang silently. No new compile-time error code; the
> runtime message names the limit. "Queue and warn" is rejected: a queued wait is the hang again,
> with a log line.
>
> The implementation may avoid the limit for `await` and scope join (a waiting thread runs queued
> tasks itself), but that is a docs/build/ choice, not spec.
>
> ## Q4: may a program or manifest set the limit? No (not in the spec)
>
> No `blink.toml` key and no spec env var. A cap is a tuning knob for one runtime design (threads
> per wait); a later runtime with fibers has no such cap, and a spec knob would then be dead
> surface we must keep. The implementation may read an env var documented in docs/build/ for ops
> use; the spec does not name it. Compare the trace precedent (§8.15.7): that is a debug output
> channel, user-visible by nature. A pool cap is not.
>

#### Phase B — Debate highlights

One round. All six said STABLE after it. The main shifts: all six took two classes of wait (Blink
waits have no limit; only foreign waits count toward a limit), all six asked the spec to state
that there is no preemption, and devops, aiml and min moved to F2 on Q2. Excerpts, verbatim:

- **Systems:**

> **Q1c:** Keep two classes. Against one limit for all waits (plt, aiml): await is the wait that causes the hang. A parallel divide-and-conquer with fan-out 2 and depth 12 has about 4 000 tasks in `h.await` at once. Under one limit, a correct recursive program panics or hangs depending on the env var of the machine. Blink waits need no OS thread in the M:N model, so they must not count toward a limit.
>
> **Q2:** F2, and I keep it. Against F1: a hook on every call costs a store and an atomic per call. On `cos` in a hot loop that is a 2-3× slowdown, paid for no gain. The aiml variant ("the runtime may skip `! ()`") does not work: either the runtime hooks the call, or a blocking `! ()` call holds its slot. The runtime cannot know which calls block, so "may skip" is F2 with no promise. And a blocking `! ()` binding is already broken under the 6-0 rule (it has hidden state, and the compiler may treat it as pure). F2 adds no new failure.
>
> **Q3:** L1 for foreign waits. Blink waits have no limit. Shift: floor **256** foreign waits (with devops), not 64; OS threads at that count are cheap. Against L2: aiml's panic makes a correct program fail because of the deploy env. plt's condition ("a ready task has nowhere to run") cannot be detected, because the runtime cannot know whether a C call will return. Against L3: a queued foreign wait is a hang only when that C call waits on a task queued behind it. In every other case it is a slowdown, and the program ends.

- **Web/Scripting:**

> **Q1c.** Two classes, as sys says. Blink waits have no limit other than memory. If await counts toward a cap, the nested-await hang comes back at N=256, and nobody can guess that N.
>
> **Q2. F1, firm.** I oppose F2. The spec's own §7 `readlink ... ! ()` example is a mislabeled binding that reads the file system. If the spec authors get `! ()` wrong, binding authors will too, and under F2 that error brings back the 4-task stall with no message. The cost of F1 on short calls is a runtime question (lazy handoff, as Go does). I accept aiml's variation only as an unseen optimization for calls the runtime can prove short. A `! ()` claim does not prove that.
>
> **Q3. L1.** I oppose L2 and L3 for the 90% case: a script that fans out 1 000 `process.run` jobs. Under L1 it runs in batches and ends. Under L2/L3 it crashes, and the fix is "learn our env var". min says a queued wait is the same hang with a log line. That is true only when a queued wait waits for a world event that never comes (1 000 idle keep-alive sockets). A crash there is no better for the server, and it is worse for every script. I accept sys's interim panic for Blink waits as a runtime fact until parking exists, not as spec text.

- **PLT:**

> **Q1c: shift to sys's two classes.** Blink waits (await, scope exit, send, recv) have no count
> limit other than memory. My Phase A put them under the limit, and that was wrong: it lets a
> program with no foreign call panic or hang because of how deep its awaits nest. The behavior of
> pure Blink code must not depend on a runtime figure. The present runtime does not meet this, but
> the spec may lead the compiler. sys's interim panic at the thread cap is a known runtime gap
> until real parking exists. It is not a rule of the language.
>
> **Q2: F2.** A correct `! ()` binding cannot wait for another task: by the 6-0 rule its result
> depends only on its arguments. So F1 and F2 differ only for a false `! ()` claim, and a false
> claim already lets the compiler reorder or reuse the call. aiml's form, "the runtime may treat
> `! ()` as not waiting", is F2 in effect. I accept either text, but F1 as a promise ("every call
> waits") adds a cost to every short C call to protect a program that lies in its row.
>
> **Q3: L2 for foreign waits only.** Blink waits are now unlimited, so the limit is only on foreign
> waits. At the limit, the foreign wait that cannot get a thread panics. The message names the
> limit and the env var, and the panic follows the normal path through the scope. Against L1:
> queue-and-warn is the same hang when the queued call is the one that would wake a running foreign
> wait (257 tasks in `accept`, and the connecting task is queued). The warning does not make that
> correct, as min says. L3 and L2 give the same behavior: L2 is the structured form of L3. Floor:
> 256 foreign waits.

- **DevOps:**

> **Q1c: two classes (sys).** Blink waits use no thread and have no limit other than memory. Only foreign waits count toward a limit. One shared limit (plt, aiml) brings back the [nested-await] hang at depth N+1. A limit on await is a limit that users hit in plain, correct code.
>
> **Q2: I shift from F1 to F2.** `! ()` already claims "depends only on its arguments" (6-0). A C call that blocks on I/O breaks that claim, so F2 adds no new way to be wrong. A long, pure C computation (a hash, a matrix multiply) is CPU work and should hold its slot, the same as Blink code. F1 adds a handoff to every hot math call for no benefit. aiml's "the runtime may skip it" is F2 left unstated. Make it a rule.
>
> **Q3: L1, and I keep it. The floor is 64 (sys).** Against L2 and L3: a production server under a load spike that passes the limit gets slower under L1. Under L2 or L3 it crashes, and every in-flight request fails. That turns latency into an outage. min says "a queued wait is a hang with a log line". That is true only when a queued task is the thing a foreign waiter waits for, such as an in-process client and server pair above the limit. That case is rare, the warning names the knob, and the fix is one env var. plt's condition ("a ready task has nowhere to run") is true for every healthy server at its limit, so it panics exactly the programs that would recover.

- **AI/ML:**

> **Q1c: shift to sys's two classes.** Blink waits (await, scope exit, send, recv) have no count
> limit other than memory. My Phase A put every wait under one limit, so the nested-await hang came
> back at 257 tasks. Fan-out with nested awaits is the pattern AI code writes most. It must never
> depend on N.
>
> **Q2: shift to F2 (`! ()` is not a wait).** The `! ()` row already claims "no world access" (6-0).
> A binding that blocks and says `! ()` is already a false row, so F2 adds no new decision for the
> author. F2 also keeps tight calls such as `c_abs` free of a hook. I reject any user marker
> (`spawn_blocking`, `@blocking`). That is the top fault in AI-written Tokio.
>
> **Q3: shift to L1 for foreign waits.** Once Q1c holds, the only waits that pass the cap are
> foreign waits. Each run slot stays free for ready tasks, so a queued foreign wait slows the
> program but does not stop it. A panic would kill a server under a burst of 300 DB calls, and that
> is worse than slow. min's point ("a queued wait is the same hang with a log line") is true only
> when one foreign wait needs another queued one to finish. That case is rare, and the warning plus
> Q6 name it. Floor: I accept sys's 64. A stated number matters more than its value.

- **Minimalism:**

> **Q1c (two classes): shift, I accept it.** Blink waits (await, scope exit, send, recv) hold no run
> slot and have no limit except memory. This makes M1 true with no cap at all for the cases that
> hang today, and it shrinks Q3 to foreign waits only.
>
> **Q2: shift from F1 to F2.** `! ()` already exists (6-0) and already makes a claim about the call.
> F2 uses that claim and adds no surface. It also removes the handoff cost from the short pure calls,
> which is the only reason I kept a later `@ffi(nonblocking)` opt-out. F2 removes that future
> feature, so F2 is the smaller spec. A `! ()` binding that blocks is the author's false claim, the
> same as the hidden-state case. I accept F1 as a second choice. I oppose aiml's "the runtime may
> skip pure calls": a "may" puts behavior a user can see into a choice the runtime makes.
>
> **Q3: shift from L3 to L1, with no floor.** My objection was "a queued wait is the hang again". Q1c
> removes that objection: with Blink waits unlimited, a queued foreign wait only waits for another
> foreign wait to end, and that does not need Blink code to run. So queuing delays and does not hang,
> and the program keeps its exit code. I oppose L2. It panics a server under load because one
> operator setting was too low, and it turns a slowdown into an outage. I oppose a spec floor (64,
> 256, 1024), for the Q1a reason. The one stderr warning: the runtime "may" write it, with no text
> promised.

#### Phase C — Final vote

Results: Q1 A 6-0; Q2 F2 5-1 (Web/Scripting dissent); Q3 L1a 4, L1b 1, L2 1; Q4 N64 3, N256 2,
N0 1; Q5 E1 4, E1+ 1, E3 1; Q5b `BLINK_MAX_WAITING` 3, `BLINK_MAX_BLOCKING` 2 (Minimalism voted E3 on Q5, so no name); Q6 K1 6-0. Q3, Q4,
Q5 and Q5b went to Phase D. Each ballot, verbatim:

##### Systems

>
> ## Q1
> 1. **Vote**: A
> 2. **Reasoning**: In M:N scheduling, a Blink wait parks the task and needs no OS thread. So "no count limit other than memory" is what the ratified model already costs, and it adds nothing. "No preemption" keeps safepoints out of every hot loop. B makes today's hang on nested await conform, and that breaks fork-join, the main pattern of §4.13.
> 3. **Concern**: The interim runtime (one OS thread for each parked waiter, until fibers exist) cannot meet "no limit". It must panic with a clear message at its thread cap and never hang without a message, or the rule becomes a lie in practice.
>
> ## Q2
> 1. **Vote**: F2
> 2. **Reasoning**: A hook on every `@ffi` call adds a store and an atomic to `cos`, `memcpy` and `abs` in hot loops, and that is a 2-3× slowdown on short calls. The `! ()` row already says the call has no hidden state (6-0), so a blocking `! ()` binding is already a false claim, and F2 adds no new failure. With F2, the row that the compiler already checks decides the cost of each call.
> 3. **Concern**: Authors may copy the stale §7 `readlink ... ! ()` example and mislabel blocking calls, so that chore must land with this rule.
>
> ## Q3
> 1. **Vote**: L1a
> 2. **Reasoning**: A queued foreign wait slows the program but does not stop it, except for the rare case of a C call that waits on a task queued behind it. The runtime cannot detect that case, so a panic (L2) would fire on correct programs because of the deploy env. A required warning line costs one atomic flag, and it tells the operator to raise the cap.
> 3. **Concern**: A server that is above the cap for a long time logs the warning only once, so an operator who misses that line sees only slow responses.
>
> ## Q4
> 1. **Vote**: N256
> 2. **Reasoning**: Without a floor, a runtime with one foreign thread conforms, and a user cannot write a server that stays up with idle clients. 256 parked OS threads cost a few MiB of committed stack, which is cheap on every target we ship. 256 matches the devops figure and is half of Tokio's default.
> 3. **Concern**: On a small embedded or WASI target, 256 threads may be too many, and a later target port may need a per-target floor.
>
> ## Q5
> 1. **Vote**: E1
> 2. **Reasoning**: Operators need a portable way to raise the foreign-wait cap, and the env-var precedent (§8.15.7) fits. Only time shows the effect of the run-slot count, and the default (usable CPUs, cgroup quota included) is right for containers, so that knob belongs in docs/build/. A manifest key would bake the machine of one deploy into the binary.
> 3. **Concern**: Operators from Go will look for a `GOMAXPROCS` equivalent in the spec, and docs/build/ must make that knob easy to find.
>
> ## Q5b
> 1. **Vote**: `BLINK_MAX_BLOCKING`
> 2. **Reasoning**: The cap limits only foreign waits (calls that block an OS thread), and Blink waits have no limit. `BLINK_MAX_WAITING` makes the reader think that `await` and `recv` count toward the cap, which is the reverse of the Q1 rule. `BLINK_POOL_MAX` names an implementation part that the spec does not define.
> 3. **Concern**: If `BLINK_MAX_WAITING` wins, users will think that tasks in `await` count toward the cap.
>
> ## Q6
> 1. **Vote**: K1
> 2. **Reasoning**: The check is one counter test on each park: running tasks plus tasks in a foreign wait equal 0, and at least one Blink waiter exists. Sleep and accept are foreign waits, so a timer never gives a false positive. Go has the same check, and a hang with no output is the most costly fault to debug.
> 3. **Concern**: A task in a long foreign wait (an `accept` that never gets a client) hides a real deadlock of all the other tasks. The rule covers only the whole-program case, and users may expect more.

##### Web/Scripting

>
> ## Q1
> 1. **Vote**: A
> 2. **Reasoning**: A JS or Python dev takes "a task that waits lets others run" as the meaning of async. Without the rule, a correct-looking nested await or a server with 4 idle clients hangs, and the user cannot see why in the code. To say outright that there is no preemption is honest and matches what every event-loop user already knows.
> 3. **Concern**: Users may read "never whether it ends" as covering foreign waits too, so the Q3 exception must be easy to see.
>
> ## Q2
> 1. **Vote**: F1
> 2. **Reasoning**: The spec's own §7 `readlink ... ! ()` example is mislabeled. If spec authors get `! ()` wrong, binding authors will too, and under F2 that brings back the silent stall. The handoff cost is a runtime matter (Go's lazy handoff), not a reason to make users' purity claims carry scheduling weight.
> 3. **Concern**: A naive eager handoff on every short C call could make tight `@ffi` loops visibly slower and push authors to work around it.
>
> ## Q3
> 1. **Vote**: L1a
> 2. **Reasoning**: The 90% case is a script that fans out many `process.run` or HTTP jobs. Under queueing, it runs in batches and ends; under L2, it crashes and the fix is "learn an env var". The warning must be promised, because silent slowness makes the worst support questions.
> 3. **Concern**: A server whose queued waits are idle keep-alive sockets stops answering new clients, and the only sign is one stderr line that an operator may not read.
>
> ## Q4
> 1. **Vote**: N64
> 2. **Reasoning**: A floor makes the timing promise true on every target, and a test can rely on it. 64 is low enough for small targets; the default can be much higher.
> 3. **Concern**: Runtimes may treat 64 as the default, not the minimum, and fan-out scripts stay slower than they need to be.
>
> ## Q5
> 1. **Vote**: E1
> 2. **Reasoning**: One knob, named where operators look, read at start the way `BLINK_TRACE_CHANNELS` is. No manifest key: a deploy limit is an operator choice, and a key that libraries cannot set confuses everyone. A run-slot knob is YAGNI while the default honors the cgroup quota.
> 3. **Concern**: The warning text must name the var, or users will not find the knob.
>
> ## Q5b
> 1. **Vote**: `BLINK_MAX_WAITING`
> 2. **Reasoning**: It uses the spec's own word ("wait"), so the warning, the spec and the var line up. "Blocking" and "pool" are runtime terms that a scripting user does not have in their head.
> 3. **Concern**: Users may think it caps Blink waits as well, so the spec line must say that it counts foreign waits only.
>
> ## Q6
> 1. **Vote**: K1
> 2. **Reasoning**: A hang with no output is the worst developer experience a concurrency model can have. Go's "all goroutines are asleep" line saves hours, and the whole-program check never gives a false report. Exit 101 with the wait sites gives a newcomer the answer at once.
> 3. **Concern**: Users may expect it to catch partial deadlocks too, and file bugs when a server with one stuck pair of tasks hangs silently.

##### PLT

>
> ## Q1
> 1. **Vote**: A
> 2. **Reasoning**: Without the rule, an `! Async` function that ends when called once can hang
>    when several callers run it at the same time, so `async.scope` does not compose. Spawn freezes
>    captures and channels copy, so tasks interact only through waits. A scheduler that gives back
>    the slot at each wait therefore ends exactly when the unbounded model ends. Since the rule
>    names tasks, not threads, a later `handler Async` stays possible.
> 3. **Concern**: The present runtime has no parking. Interim runtimes may then claim to conform
>    while they still hang on deep nested awaits, unless a test pins the 4060 example.
>
> ## Q2
> 1. **Vote**: F2
> 2. **Reasoning**: The effect row is the source of truth. A correct `! ()` binding depends only
>    on its arguments (6-0), so it cannot wait for another task. F1 differs only for a false `! ()`
>    claim, which already lets the compiler reorder or reuse the call. F1 makes every short C call
>    pay a cost to protect a lie.
> 3. **Concern**: A binding author can write `! ()` on a C call that reads hidden state
>    (the stale §7 `readlink` example), and the program then stalls with no sign that the row is
>    the cause.
>
> ## Q3
> 1. **Vote**: L2
> 2. **Reasoning**: The rule promises the result of the unbounded model, and a queued foreign wait
>    can break it. Example: 256 tasks wait in `accept` and the task that would connect is queued.
>    That is a hang the unbounded model does not have, and a warning line does not make it correct.
>    A panic through the scope is the loud, structured failure, the same kind as running out of
>    memory.
> 3. **Concern**: Under L1a, a server under a burst can hang through a cycle over the world, and
>    the only sign is one stderr line printed long before the hang.
>
> ## Q4
> 1. **Vote**: N256
> 2. **Reasoning**: A floor makes the limit a resource figure a program can rely on, as with stack
>    depth. 64 is low for a server that blocks on database calls. 256 is low enough that every
>    target can give it.
> 3. **Concern**: Small targets (WASI, embedded) may not get 256 threads, and that forces a spec
>    exception later.
>
> ## Q5
> 1. **Vote**: E1
> 2. **Reasoning**: The panic or warning message must name the knob, so the spec names it. One var
>    in one place composes; a manifest key or a language API would let a library change what its
>    caller does. The run-slot count changes only speed, never the result, so it belongs in
>    docs/build/, not in the spec.
> 3. **Concern**: The bad-value exit 2 before `main` must not run in a program that never spawns,
>    or a stray env var breaks a plain script.
>
> ## Q5b
> 1. **Vote**: `BLINK_MAX_WAITING`
> 2. **Reasoning**: It names the behavior the spec defines (tasks that wait). `BLOCKING` and `POOL`
>    name a mechanism that the spec does not have.
> 3. **Concern**: Users may read it as a cap on all waits, Blink waits too, unless the text says it
>    counts foreign waits only.
>
> ## Q6
> 1. **Vote**: K1
> 2. **Reasoning**: When every task is in a Blink wait and none runs or is in a foreign wait, no
>    event can wake any of them. The detection is exact, not a guess. Turning a hang that is
>    certain to last forever into a panic changes no program that ends, and Go does the same.
> 3. **Concern**: A timer, signal or foreign-wait path that the runtime misses could make the
>    detector fire on a program that would have woken. The count of foreign waits must be exact.

##### DevOps

>
> ## Q1
> 1. **Vote**: A
> 2. **Reasoning**: Today the failure is a silent hang with no output and no exit code, the worst thing an operator can be handed. A user can see whether a program ends, so the spec must promise it. Saying "no preemption" keeps the rule honest and costs nothing in Blink, because tasks can share state only through waits.
> 3. **Concern**: Without fibers, the interim runtime may meet "Blink waits hold no run slot" by starting a thread per Blink wait, and then memory, not a clear message, sets the real limit.
>
> ## Q2
> 1. **Vote**: F2
> 2. **Reasoning**: `! ()` already claims that the result depends only on the arguments (6-0), so a C call that blocks on I/O already breaks a rule. F2 adds no new way to be wrong. A long, pure C call is CPU work and should hold its slot, the same as Blink code. F1 puts a handoff on every hot math binding for no benefit.
> 3. **Concern**: A mislabeled `! ()` binding that blocks gives a slowdown with no diagnostic that points at it. A later lint or trace event should flag a `! ()` call that runs long.
>
> ## Q3
> 1. **Vote**: L1a
> 2. **Reasoning**: At the limit, a production server under a load spike gets slower under L1. Under L2 it crashes, and every request in flight fails, so latency becomes an outage. The required warning is the operator's only clue, and it names the knob. A warning that is only "may" (L1b) means some runtimes stay silent, and then we are back to a hang with no clue.
> 3. **Concern**: A program whose queued task is the thing a foreign waiter waits for still hangs after the warning line. That is rare, but the line must name the env var so the fix is one step.
>
> ## Q4
> 1. **Vote**: N64
> 2. **Reasoning**: A floor lets a program rely on a number on every target, which N0 does not give. 64 is safe on small and embedded targets (sys's point), and the env var lets an operator raise it.
> 3. **Concern**: A runtime that ships exactly 64 as the default surprises server users who come from Tokio (512). docs/build/ should state the real default.
>
> ## Q5
> 1. **Vote**: E1+
> 2. **Reasoning**: Operators tune both numbers in production with no rebuild, and a name in the spec cannot be renamed under their runbooks. The run-slot default must honor the cgroup CPU quota, because Go ignored the quota for years and containers ran too many threads. Bad values exit 2 before `main`, the same rule as `BLINK_TRACE`.
> 3. **Concern**: If only E1 wins, the run-slot count has no spec knob and no rule for its default, so container behavior can differ between runtimes.
>
> ## Q5b
> 1. **Vote**: `BLINK_MAX_WAITING`
> 2. **Reasoning**: The name says what it counts, waiting tasks, in words a user already knows from the spec. "Blocking" is runtime language, and "pool" names an internal that the spec does not define.
> 3. **Concern**: A user may read it as a cap on all waits, Blink waits included. The spec text must say "foreign waits".
>
> ## Q6
> 1. **Vote**: K1
> 2. **Reasoning**: A hung CI job costs a full timeout and shows no wait site. A panic with exit 101 fails the test at once and names each wait. Whole-program detection has no false positives by construction, because no foreign wait or running task is left to wake anyone. Go's "all goroutines are asleep" report has a long and good record.
> 3. **Concern**: A program with a background task that sleeps forever (a foreign wait) never trips the detector, so users may think detection covers more than it does. The spec text must say "whole program only".

##### AI/ML

>
> ## Q1
> 1. **Vote**: A
> 2. **Reasoning**: Fan-out with nested awaits and channel workers is the concurrency code AI writes
>    most, and today it hangs at a count no model can learn from the spec. Rule A makes "ends or
>    not" independent of N, so a model needs to hold only one fact. The no-preemption clause tells a
>    model not to busy-poll a flag, a Go habit it would bring with it.
> 3. **Concern**: A runtime may meet "no count limit other than memory" for Blink waits with OS
>    threads at first, and fail at a few thousand tasks where the spec says it cannot.
>
> ## Q2
> 1. **Vote**: F2
> 2. **Reasoning**: The `! ()` row already claims no world access (6-0), so F2 asks the author for
>    no new decision. A blocking `! ()` binding is already a false row. F2 keeps short C calls such
>    as `c_abs` free of a hook.
> 3. **Concern**: Generated bindings may put `! ()` on calls that block (for example `readlink`
>    in §7 today), so the spec examples must be fixed first or models will copy the false row.
>
> ## Q3
> 1. **Vote**: L1a
> 2. **Reasoning**: Under Q1 A only foreign waits reach the cap, and run slots stay free, so a
>    queued wait slows the program but does not stop it. A panic would kill a server under a burst
>    of DB calls. The warning must be promised: a slowdown with no line on stderr gives a debug loop
>    nothing to act on.
> 3. **Concern**: When one foreign wait needs another queued one to finish (two ends of a pipe in
>    one program), L1a hangs, with only the warning line as a clue.
>
> ## Q4
> 1. **Vote**: N64
> 2. **Reasoning**: A stated number lets a model reason ("500 idle sockets needs the env var"). 64
>    holds on small targets, and an operator can raise it.
> 3. **Concern**: A model may read the floor as the default and size its design to 64.
>
> ## Q5
> 1. **Vote**: E1
> 2. **Reasoning**: One knob, in one place, read once, the same as `BLINK_TRACE_CHANNELS`. A second
>    run-slot var adds a decision with no gain over the cgroup-aware default; that knob can go in
>    docs/build/. A bad value that exits 2 before `main` gives a clear error, not odd behavior.
> 3. **Concern**: Operators who come from Go will look for a GOMAXPROCS knob and not find it in the
>    spec.
>
> ## Q5b
> 1. **Vote**: `BLINK_MAX_BLOCKING`
> 2. **Reasoning**: The cap covers only foreign waits, and Blink waits are unlimited. "WAITING"
>    would make a model think `await` and `recv` count toward it. "BLOCKING" names the class the
>    cap covers. I drop my own `BLINK_POOL_MAX`, because "pool" names an internal part.
> 3. **Concern**: "blocking" is also a word the channel table uses for `send`/`recv`; the spec text
>    must say which waits the var counts.
>
> ## Q6
> 1. **Vote**: K1
> 2. **Reasoning**: A `recv` with no sender left and a missing `close()` are the commonest
>    concurrency bugs AI writes. K1 turns a silent hang into a report with each wait site, which a
>    model can act on at once. Go has done this for 15 years at low cost.
> 3. **Concern**: The check covers only the whole program, so a server with one live accept loop
>    still hangs silently on a deadlock among its workers.

##### Minimalism

>
> ## Q1
> 1. **Vote**: A
> 2. **Reasoning**: One paragraph fixes both observed hangs and the slow `process.run` case with no
>    syntax, no diagnostic and no thread count. It names tasks, not threads, so it binds every future
>    runtime (threads, fibers, a future `handler Async`) to the same promise and none to a design.
>    The "no preemption" line stops readers from assuming a feature we do not build.
> 3. **Concern**: "never whether it ends" can be read as covering CPU-bound tasks that never wait.
>    The preemption sentence must stay right next to it.
>
> ## Q2
> 1. **Vote**: F2
> 2. **Reasoning**: F2 reuses the `! ()` claim that the language already has (6-0), so it adds no
>    surface. It also removes the per-call cost on short pure C calls, which is the only reason
>    anyone would later ask for an `@ffi(nonblocking)` marker, so we keep that feature out for good.
>    A `! ()` binding that blocks is already a false claim under the hidden-state rule.
> 3. **Concern**: an author may write `! ()` on a C call that is pure but slow (a large hash).
>    That call then holds a run slot like CPU work, and they may report it as a bug.
>
> ## Q3
> 1. **Vote**: L1b
> 2. **Reasoning**: Blink waits have no limit, so a queued foreign wait only waits for another
>    foreign wait to end. That delays the program but cannot hang it. A mandatory warning line is
>    stderr output that every future runtime must keep, even one with a poller that never queues
>    in practice, and tests would have to match it. "May" gives operators the hint at no spec cost.
> 3. **Concern**: if L1a wins, a test suite or log scraper will match the exact warning text, and
>    that text becomes de facto spec.
>
> ## Q4
> 1. **Vote**: N0
> 2. **Reasoning**: A floor only means something for a runtime that uses one thread per wait. A
>    number in the spec is a promise every target must keep, including small embedded or WASM
>    targets later, and only a clock-based test can check it. Quality of implementation belongs in
>    tests/ and docs/build/.
> 3. **Concern**: with N0, a runtime with a cap of 4 conforms, so today's slow `process.run` case
>    is "legal". We must keep the structural test in tests/ so that the implementation does not
>    drift back.
>
> ## Q5
> 1. **Vote**: E3
> 2. **Reasoning**: The cap is a knob of one runtime design. A spec env var becomes dead surface the
>    day a poller or fiber runtime has no such cap, and pre-1.0 is the cheapest time not to add it.
>    An operator var documented in docs/build/ gives the same control without the spec promise.
> 3. **Concern**: if E1 wins, the name and the exit-2 rule lock in a threads-per-wait design that we
>    then must keep compatible after 1.0.
>
> ## Q5b
> Does not apply (I vote E3). If E1 wins, my preference is `BLINK_MAX_WAITING`: it names what the
> user sees (waits), not a runtime part (a pool) or a jargon word (blocking).
>
> ## Q6
> 1. **Vote**: K1
> 2. **Reasoning**: A silent hang is the worst behavior a user can see. The whole-program check is
>    exact (nothing can wake any task), cheap, adds no language surface, and Go has shipped it for
>    years. Limiting it to the whole program keeps the promise small and testable.
> 3. **Concern**: a wake source outside the task set (a future signal handler or an `@ffi` callback
>    into Blink) would make the check give a false panic. The rule must count those as "in a
>    foreign wait" when they arrive.

#### Phase D — Round 2 (Q3, Q4, Q5, Q5b)

In the debate, sys, web and devops proposed the name `BLINK_MAX_FOREIGN_WAITS`, and the panel split
on when a bad value of the var stops a program (Q5c). Both went on the re-vote ballot. Debate
replies, verbatim:

##### Systems

>
> **Q3: hold L1a, and I add one change for min.** plt's case (256 tasks in `accept`, and the connector is queued) is real, but L2 does not fix it. Under L2, the 257th foreign wait panics whether a hang would come or not. A server with 300 idle keep-alive clients crashes under L2. Under L1a it serves 256 of them and queues the rest. L2 turns a rare hang into a certain crash for a common load. The runtime cannot tell "this C call will return" from "this C call waits on a queued task", so a correct panic rule cannot be written. min's point is fair: the text of the line must not become spec. Change: the spec requires one stderr line per process that names the env var, and it does not fix the text. A test checks that the line exists and names the var, never the exact words.
>
> **Q4: shift to N64.** The floor is a minimum for portability, not the default. A server that blocks on database calls sets the env var or runs on a runtime whose default is higher. 64 keeps the small targets (WASI, embedded) that I named in my own concern, and a floor that a later port must break is worse than a low floor. Against N0: with no floor, a runtime with 1 foreign thread conforms, and a user cannot write a portable server.
>
> **Q5: hold E1.** I take devops's cgroup point for docs/build/, as a rule there for the run-slot default. The run-slot count changes only speed, so a spec knob would promise nothing a user can test. I add plt's condition: the bad-value check runs only in a program that uses `Async`, so a stray env var cannot break a plain script. Against E3: the warning must name a knob that every runtime accepts, or the operator cannot act on it.
>
> **Q5b: shift, and I propose a new name.** The fact changes my view. The §4.13 table says that `ch.send` and `ch.recv` "block", so `BLOCKING` has the same fault that I found in `WAITING`: each name covers Blink waits too. The class the cap limits is named "foreign wait", so I propose **`BLINK_MAX_FOREIGN_WAITS`**, which has the spec's own term and cannot be misread. If that name is not on the ballot, I vote `BLINK_MAX_WAITING`, with a spec line that says Blink waits do not count toward it.
>
> STABLE: ready to vote

##### Web/Scripting

>
> **Q3: hold L1a.** plt's `accept` case is real, but L2 does not fix it. The runtime cannot tell "256 in `accept` with the connector queued" apart from "1 000 `process.run` jobs that will each end" (sys). So L2 panics on the second case, the common one, which is a correct script. That trades a rare hang for a frequent crash. On min's point: the spec should promise that a line appears and that it names the env var, not its exact text. A runtime that never queues never writes it, so the promise costs a poller runtime nothing. Under "may" (L1b), some runtime stays silent, and the hang aiml and devops describe gives no clue at all.
>
> **Q4: hold N64.** A floor is what portable code may rely on. It is not the default. plt's database server runs on a runtime whose default is 256 or more, and the operator can raise the cap. Both N256 voters name small targets (WASI, embedded) as the risk for 256. That is the case for the lower floor. A floor that a future target must break is worse than a modest one.
>
> **Q5: hold E1.** devops is right that the run-slot default must honor the cgroup quota. That is a default the runtime must get right, and a docs/build/ rule with a test covers it. A second user-facing knob is not needed. plt's concern: I accept that a bad value is checked at start, as `BLINK_TRACE` is. A `BLINK_*` var with a bad value is a config error, not a stray. If the panel prefers the check at the first spawn, I do not object.
>
> **Q5b: shift, with a new name if the chair allows it.** The fact in the digest cuts both ways. The channel table says `send` and `recv` "block", so `BLOCKING` misleads just as `WAITING` does. The spec term for what the cap counts is "foreign wait". I propose `BLINK_MAX_FOREIGN_WAITS`: it names the class, and the warning and the spec line use the same words. If it is not on the re-vote, I stay with `BLINK_MAX_WAITING`.
>
> STABLE: ready to vote

##### PLT

>
> **Q3: I shift from L2 to L1a.** sys is right that the runtime cannot tell a world cycle from a
> slow call. So under L2, every foreign wait past the limit panics, including the many correct
> programs that would end once a slot frees. Measured against the unbounded model, L2 differs on
> every program that goes past the limit. L1a differs only on the cycle case (aiml's pipe, my
> `accept`). Fewer programs change their result, so L1a is closer to the Q1 rule. I ask for one
> condition. The spec must state this queueing as the one named exception to Q1: past the limit, a
> foreign wait may wait for a slot, and a program whose foreign waits depend on each other can hang
> there. Then the exception is part of the rule and not a silent gap. On min's concern: the spec
> requires that a warning is written once, not its exact text, so tests match "a line on stderr",
> not the words.
>
> **Q4: I shift from N256 to N64.** A floor is the figure a portable program may rely on. A floor
> that WASI or embedded targets cannot meet would need an exception later, and an exception breaks
> "conforming" as a single property. 64 is the figure every target can keep. A runtime that runs
> servers is free to default much higher.
>
> **Q5: I hold E1.** Against E1+: the run-slot count changes only speed, never output or
> termination (Q1), so it is not a behavior the spec defines. The cgroup default is a runtime
> quality question for docs/build/. Against E3: a runtime with no cap (poller or fibers) reads the
> var, checks it, and has nothing to cap. The surface stays valid; it does not go dead.
>
> **Q5b: I hold `BLINK_MAX_WAITING`.** The fact in the digest decides it: the §4.13 table already
> says `ch.send` and `ch.recv` "block", so `BLOCKING` collides with the Blink waits just as much as
> `WAITING` does. Neither word separates the two classes, so the spec text must say "foreign waits
> only". Given that, use the spec's own word. A name such as `BLINK_MAX_FOREIGN_WAITS` would
> be exact, and I would take it if the lead puts it on the ballot.
>
> STABLE: ready to vote

##### DevOps

>
> **Q3: I hold L1a, and narrow what it requires.** To plt: the runtime cannot tell your `accept` case apart from a healthy server under load. So L2 panics both, and the healthy server is the common case. The hang in your case is real, but L2 does not fix it: it makes the server crash instead, and the crash also hits every server that was only busy. To min: the warning fires only when a wait actually queues. A runtime with a poller that never queues never writes the line, so it carries no dead burden. On scraping: the spec should fix only two facts, that the line is written once and that it names the env var. The rest of the wording is free, as in the panic report rule. A log scraper that matches the var name is the use we want.
>
> **Q4: I hold N64.** sys and plt are right that 256 parked threads cost little on Linux. But both name WASI and embedded targets as the risk, and the floor binds every target. The env var lets a database-heavy server ask for 256 or 1024, and the default can be high on servers. 64 is the number every target can keep.
>
> **Q5: I shift to E1.** plt is right that under the Q1 rule the run-slot count changes only speed, never the result, so it is not part of the user's contract. The cgroup-quota default goes in docs/build/ as a runtime requirement. To plt's concern: I still want the bad-value check at start in every program. A bad value is a deploy configuration bug, and it is better to find it on the first start than at the first spawn under load. A plain script that never spawns pays one env read.
>
> **Q5b: I shift.** The fact in the digest settles it against both names on the ballot: §4.13 already says `send` and `recv` "block", and every user knows `await` "waits". So `BLOCKING` and `WAITING` both suggest the cap covers Blink waits. I propose `BLINK_MAX_FOREIGN_WAITS`, the spec's own term for the class that the cap counts. If the ballot cannot take a new name, I vote `BLINK_MAX_BLOCKING`, since the spec text will say "foreign" next to it either way.
>
> STABLE: ready to vote

##### AI/ML

>
> **Q3: I stay on L1a.** plt's `accept` case is real. But L2 does not make it correct; it changes it
> into a crash. It also crashes correct programs that would only be slow (300 tasks in
> `process.run`). Those programs are much more common in AI-written code than one program that
> holds both ends of its own socket. The unbounded model has the same `accept` program end; under
> L1a it hangs with a line on stderr, and under L2 it ends with a panic. Neither one keeps the
> promise. Only L1a keeps the common case working. To min: the spec can promise that a line is
> written, and that it names the env var, without fixing its text. A test then matches the var
> name, not the sentence. A "may" warning (L1b) means that on some runtime the slowdown is silent,
> and a debug loop has nothing to read.
>
> **Q4: I stay on N64, and I accept N256.** The floor binds every target, small ones included, so
> the lower number is safer for the spec. sys's cost figure and plt's DB-server point are about the
> default, not the floor. I ask that the writer notes say the floor is not the default, so that a
> model does not size a design to it.
>
> **Q5: I stay on E1.** devops's cgroup point is right, but the run-slot count changes only speed,
> never the result, so it belongs in docs/build/ with the cgroup rule. On plt's concern I agree: a
> bad value must not break a program that never makes a foreign wait. Check the value at start, but
> exit 2 only in a program that spawns a task (or validate at the first foreign wait). The writer
> can pick which.
>
> **Q5b: I stay on `BLINK_MAX_BLOCKING`, with one new option.** web says "wait" is the spec's word.
> That is the problem: under Q1 the spec uses "wait" for both classes, and only one class counts. A
> model that reads `BLINK_MAX_WAITING` will count `await` and `recv`. "Blocks" also shows in the
> channel table, so neither name is clean. If the spec names the class "foreign wait", then
> `BLINK_MAX_FOREIGN_WAITS` uses the spec's own term and covers only that class. I rank it first and
> `BLINK_MAX_BLOCKING` second.
>
> STABLE: ready to vote

##### Minimalism

>
> ## Q3: shift L1b → L1a
>
> plt's `accept` case breaks my round-1 claim. I said a queued foreign wait "only waits for another
> foreign wait to end", but that other wait can be the queued one: 256 tasks in `accept` and a queued
> `connect`, or the two ends of a pipe. So a queue at the cap CAN hang a correct program. That changes
> the warning's role. It is the only clue the user gets, so a "may" is not enough. I take L1a.
>
> I still reject L2, for sys's reason: the runtime cannot tell plt's case from a server spike that
> drains, so L2 crashes correct programs. A hang that a stderr line explains, and that a larger cap
> fixes, beats an outage. My test-scraper concern stays: the spec should promise a line that names the
> limit and the env var, not its exact text.
>
> ## Q4: shift N0 → N64
>
> N0 rested on "the queue cannot hang". It can, so the floor is now the promise that tells a user when
> a correct program is safe: under 64 foreign waits at once, it never queues. 64 OS threads is cheap on
> every target named, small ones included. N256 makes the promise larger for little gain, because the
> default may be higher and E1 lets an operator raise it.
>
> ## Q5: shift E3 → E1
>
> Two things changed my vote. The L1a warning must name the fix, so the knob needs a stable name. And
> because the queue can hang, a user needs a way to fix it without a new binary. That is a real need,
> not YAGNI. A fiber runtime can read the var and keep no cap, so the "dead surface" cost is one
> validated var. I oppose E1+: run slots change speed, never the result (plt). Bad value: check it at
> start in every program, as `BLINK_TRACE` does. A wrong value is a deploy bug, and one rule is
> simpler than "only if the program spawns".
>
> ## Q5b: `BLINK_MAX_WAITING`, unchanged
>
> sys's point holds, but `BLOCKING` has the same fault: the channel table says `send` and `recv`
> "block". Both words cover Blink waits, so I keep the word that matches the spec. If the writer may
> add a name, `BLINK_MAX_FOREIGN_WAITS` uses the exact class the cap covers and removes the doubt.
>
> STABLE: ready to vote

Re-vote results: Q3 L1a 6-0; Q4 N64 6-0; Q5 E1 6-0; Q5b `BLINK_MAX_FOREIGN_WAITS` 6-0; Q5c V1
(every program checks the value at start) 5-1, Systems dissent (V2: only a program that uses
`Async`). Each ballot, verbatim:

##### Systems

>
> ## Q3
> - **Vote**: L1a
> - **Reasoning**: The runtime cannot tell a foreign call that will return from one that waits on a queued task. So any panic rule (L2) fires on correct programs under normal load: a server with 300 idle keep-alive clients crashes instead of serving 64 or more of them. The required line costs one atomic flag, and it is the only signal an operator gets to raise the cap. Because the spec fixes only that the line exists and names the var, a later poller runtime is not tied to its words.
> - **Concern**: The one case L1a cannot save (a foreign wait that needs a task queued behind it) still hangs, with the warning line as its only clue.
>
> ## Q4
> - **Vote**: N64
> - **Reasoning**: The floor is a minimum for portability, not the default. 64 OS threads fit on every small target we may port to (WASI, embedded), and a desktop or server runtime can default much higher. With no floor (N0), a runtime with one foreign thread conforms, and a user cannot write a portable server.
> - **Concern**: Runtimes may ship with the floor as their default, and database-heavy servers then queue at 64 until operators find the var.
>
> ## Q5
> - **Vote**: E1
> - **Reasoning**: The warning must name a knob that every runtime accepts, so the spec names one. The run-slot count changes only speed, never a result, so its knob and its cgroup-aware default belong in docs/build/. A manifest key would bake the machine of one deploy into the binary.
> - **Concern**: Without a spec rule for the run-slot default, two runtimes can differ in container throughput, though never in result.
>
> ## Q5b
> - **Vote**: `BLINK_MAX_FOREIGN_WAITS`
> - **Reasoning**: The cap counts only foreign waits, and that is the spec's own term for the class. §4.13 already says that channel ops "block" and that `await` "waits", so `BLOCKING` and `WAITING` each suggest that Blink waits count toward the cap, which is the reverse of Q1. The longer name costs nothing at run time.
> - **Concern**: Users who do not know the term "foreign wait" must look it up once.
>
> ## Q5c
> - **Vote**: V2
> - **Reasoning**: A program that does not use `Async` links no task pool (codegen already gates the pool init on that), so it has no cap to set, and its binary need not hold the check. A bad value for a knob the program does not have is not an error in that program. The check goes in the pool init, which is the one place the value is read.
> - **Concern**: A fleet with a bad value exported can pass its plain tools and fail only on its async services, so the fault shows up late.

##### Web/Scripting

>
> ## Q3
> **Vote**: L1a
> **Reasoning**: The runtime cannot tell a stuck `accept` case from a fan-out script that will end, so L2 crashes correct scripts. Queueing keeps the common case working. A required line that names the var is the user's only clue when queueing does hang, so it cannot be optional.
> **Concern**: In a server whose foreign slots fill with idle sockets, one stderr line is easy to miss, and it stops answering new clients.
>
> ## Q4
> **Vote**: N64
> **Reasoning**: The floor is what portable code may rely on, not the default, and both N256 voters named small targets as the risk for 256. Operators who need more raise the cap.
> **Concern**: A runtime may ship 64 as its default and make database-heavy servers slow out of the box.
>
> ## Q5
> **Vote**: E1
> **Reasoning**: One knob, named in the spec so the warning can point to it, and no manifest key to confuse library authors. The run-slot default (cgroup quota) is a runtime rule with a test, not a second user knob.
> **Concern**: Container users may still ask for a run-slot knob, and the docs/build/ rule must be tested so runtimes do not differ there.
>
> ## Q5b
> **Vote**: `BLINK_MAX_FOREIGN_WAITS`
> **Reasoning**: It uses the exact spec term for what the cap counts. Both `WAITING` and `BLOCKING` suggest that `await` and `recv` count, because the channel table says those "block".
> **Concern**: It is longer to type, and users who do not know the term "foreign wait" must look it up once.
>
> ## Q5c
> **Vote**: V1
> **Reasoning**: One rule in every program is easier to learn than "it depends on whether the program spawns", and it matches `BLINK_TRACE`. A bad `BLINK_*` value is a config error, and failing fast on it in every binary shows the typo before it reaches a program that does spawn. V2 also blurs, because `main` always has implicit `Async`.
> **Concern**: A shared shell profile with a bad value breaks every Blink tool at once, so the exit-2 message must name the var and the bad value.

##### PLT

>
> ## Q3
> - **Vote**: L1a
> - **Reasoning**: The runtime cannot tell a world cycle from a slow call. So L2 panics on every
>   correct program that goes past the limit, while L1a differs from the unbounded model only in
>   the cycle case. A required line that names the var gives the operator the one fact needed to
>   fix the hang. The spec must state the queueing as the one named exception to the Q1 rule.
> - **Concern**: A program whose foreign waits depend on each other hangs past the limit, and the
>   warning may have scrolled away long before the hang.
>
> ## Q4
> - **Vote**: N64
> - **Reasoning**: The floor is the figure a portable program may rely on, so every target must be
>   able to meet it, including WASI and embedded targets. With a floor that some targets need an
>   exception from, "conforming" is no longer one property. The default stays free to be much
>   higher.
> - **Concern**: Authors may read 64 as the default and size their pools to it.
>
> ## Q5
> - **Vote**: E1
> - **Reasoning**: The warning must name the knob, so the spec names it. The run-slot count changes
>   only speed, never output or termination, so it is not a behavior the spec defines. A runtime
>   with no cap still reads and checks the var, so the surface does not go dead.
> - **Concern**: Runtimes can differ on the run-slot default in containers. That is a quality gap
>   for docs/build/ to close.
>
> ## Q5b
> - **Vote**: `BLINK_MAX_FOREIGN_WAITS`
> - **Reasoning**: The §4.13 table already says send and recv "block", so `BLOCKING` and `WAITING`
>   both seem to cover Blink waits. "Foreign waits" is the exact class the cap counts, in the
>   spec's own terms.
> - **Concern**: It is long, and users must learn what "foreign" means. The spec must define it
>   next to the var.
>
> ## Q5c
> - **Vote**: V1 (I shift.)
> - **Reasoning**: `main` has implicit `Async` (§4.13), so "a program that uses `Async`" is every
>   program. V2 then needs a new predicate, either "spawns" (dynamic) or "reaches `async.scope`"
>   (static), and the rule for a bad env var would depend on the control flow. V1 is one uniform
>   rule and matches the `BLINK_TRACE` precedent. A stray bad value is an operator error, and a
>   loud exit at start is the correct response to it.
> - **Concern**: A shared env file with a bad value stops every Blink binary on the host, including
>   ones that never spawn.

##### DevOps

>
> ## Q3
> **Vote**: L1a
> **Reasoning**: The runtime cannot tell a healthy server under load from plt's `accept` case, so L2 crashes the common, healthy case to catch the rare one. Queueing turns a load spike into latency, not an outage. A required line that names the var is the one clue the operator gets. If the line is optional (L1b), some runtimes will stay silent, and then the clue is gone.
> **Concern**: In the rare case where a queued task is what a foreign waiter needs, the program still hangs, with only one stderr line as the clue.
>
> ## Q4
> **Vote**: N64
> **Reasoning**: The floor binds every target, including the WASI and embedded targets that sys and plt themselves name as the risk for 256. A server that needs more sets the env var, and the default on server targets can be far above the floor.
> **Concern**: Users may read the floor as the default and set the var when they do not need to. The spec must say that the floor is a minimum.
>
> ## Q5
> **Vote**: E1
> **Reasoning**: I shifted in Phase D. Under the Q1 rule the run-slot count changes only speed, never the result, so it belongs in docs/build/, with the cgroup-quota default stated there. The foreign-wait cap is different: the required warning names it, so the spec must name it too.
> **Concern**: Runtimes may differ on the run-slot default in containers, because no spec text holds them to the cgroup quota.
>
> ## Q5b
> **Vote**: `BLINK_MAX_FOREIGN_WAITS`
> **Reasoning**: §4.13 already says `send` and `recv` "block", and users say `await` "waits", so both `WAITING` and `BLOCKING` suggest that the cap counts Blink waits. The spec's own term for the class removes that misreading for both humans and models.
> **Concern**: The name is long, but it is typed once in a deploy config, so that is acceptable.
>
> ## Q5c
> **Vote**: V1
> **Reasoning**: `main` has implicit `Async`, so "a program that uses `Async`" is every program unless V2 adds a new static rule about which programs spawn. That rule is one more thing for operators to reason about. A bad value is a deploy configuration bug, and V1 finds it on the first start of any binary, not at the first spawn under load. It is the same rule as a bad `BLINK_TRACE`, so the behavior is predictable.
> **Concern**: A typo in a fleet-wide base image breaks every Blink binary at once, including plain scripts. That is loud, but it is a wider blast radius than V2 would give.

##### AI/ML

>
> ## Q3
> - **Vote**: L1a
> - **Reasoning**: Queueing keeps the common slow-but-correct program (many `process.run` or DB
>   calls) running, and L2 would crash it. The promised line that names the var gives a debug loop
>   one thing to read and one fix to try. If the line is optional (L1b), the slowdown can be silent.
> - **Concern**: A program whose queued foreign wait is what another foreign wait needs still hangs,
>   and the stderr line is its only clue.
>
> ## Q4
> - **Vote**: N64
> - **Reasoning**: The floor binds every future target, small and WASI ones included, so the lower
>   number is the safe promise. A stated number still lets a model reason about scale. The default
>   can be much higher.
> - **Concern**: A model may take 64 as the default, unless the text says plainly that it is only a
>   minimum.
>
> ## Q5
> - **Vote**: E1
> - **Reasoning**: One knob in one place, the same as `BLINK_TRACE_CHANNELS`. The run-slot count
>   changes speed only, never the result, so it goes in docs/build/ with the cgroup rule.
> - **Concern**: Container users may still need a run-slot rule that the spec does not give.
>
> ## Q5b
> - **Vote**: `BLINK_MAX_FOREIGN_WAITS`
> - **Reasoning**: It uses the spec's own term for the one class the cap counts. A model will not
>   read it as a limit on `await` or `recv`, as it could with `WAITING` (or with `BLOCKING`, given
>   the channel table).
> - **Concern**: The term "foreign wait" must be defined in §4.13 itself, or the name points at
>   nothing.
>
> ## Q5c
> - **Vote**: V1
> - **Reasoning**: `main` has implicit `Async` (§4.13), so "a program that uses `Async`" is not a
>   clear line, and a model cannot predict V2. V1 is one rule with a precedent (`BLINK_TRACE`): a bad
>   value fails at once, in every program, the same way. A typo that shows up on `./hello` is found
>   early, not when the first spawn runs in production.
> - **Concern**: A stray bad value in a shell profile breaks every Blink binary that shell runs,
>   even ones that never spawn.

##### Minimalism

>
> ## Q3
> - **Vote**: L1a
> - **Reasoning**: A queue at the cap can hang a correct program (plt's `accept` case, the two ends
>   of a pipe), so the stderr line is the user's only clue and must not be optional. L2 crashes
>   correct programs under a load spike that would drain, because the runtime cannot tell the two
>   apart. A hang that one line explains and a larger cap fixes is better than an outage.
> - **Concern**: users will match the exact words of the line, so the spec must fix only that the
>   line is written once and names the var.
>
> ## Q4
> - **Vote**: N64
> - **Reasoning**: The floor tells a user when a correct program never queues. 64 OS threads cost
>   little on every target, small ones included. N256 is a larger promise for little gain, because
>   the default can be higher and the env var lets an operator raise it.
> - **Concern**: writers may read the floor as the default, so the spec must say it is a minimum.
>
> ## Q5
> - **Vote**: E1
> - **Reasoning**: Because the queue can hang, a user needs a way to fix it without a new binary, and
>   the L1a line must name that fix by a stable name. One var with no manifest key and no API is the
>   smallest knob that does this, and a later runtime with no cap can still read it and accept it.
>   E1+ adds a knob that changes only speed, never the result.
> - **Concern**: the var's name carries the one-thread-per-wait model, so a later runtime must keep
>   accepting it after 1.0 even if it has no use for it.
>
> ## Q5b
> - **Vote**: `BLINK_MAX_FOREIGN_WAITS`
> - **Reasoning**: It uses the exact class the cap covers, which the spec now names. `WAITING` and
>   `BLOCKING` both cover Blink waits too, because the channel table says `send` and `recv` "block".
>   The longer name removes that doubt for users and for models.
> - **Concern**: the spec must use the words "foreign wait" in a defined, consistent way, or the name
>   points at a term that readers cannot find.
>
> ## Q5c
> - **Vote**: V1
> - **Reasoning**: `main` has implicit `Async`, so "a program that uses `Async`" is every program, or
>   it needs a new rule about what "uses" means. V1 is one rule, matches `BLINK_TRACE`, and reports a
>   deploy mistake at once instead of on the first spawn in production.
> - **Concern**: a bad value left in a shared shell environment stops unrelated scripts, and users
>   may see that as harsh.

### Final Spec

See §4.13 *A task that waits does not stop other tasks* and §9.1 *The row decides if a call is a
wait*.

```blink
fn child(n: Int) -> Int ! Async {
    async.scope {
        let h = async.spawn(fn() { n * 2 })
        h.await
    }
}
// 64 tasks each wait in `h.await` for a task they spawn: the program ends on every machine.
```

- A task that waits does not stop other tasks. Blink waits (`handle.await`, scope exit, `send` on
  a full buffer, `recv` on an empty channel) have no count limit other than memory. The count of
  waiting tasks changes how long a program takes, not whether it ends.
- No preemption: a task that runs without a wait can keep other tasks from running.
- A foreign wait is a call of an `@ffi` fn whose row is not `! ()`, and the built-in operations
  that reach the world. A `! ()` call is not a wait.
- The runtime lets at least 64 foreign waits run at once. Past its limit a foreign wait queues,
  and the runtime writes one line to stderr per process that names the var. That queue is the one
  exception to the rule.
- `BLINK_MAX_FOREIGN_WAITS` sets the limit: read once at start, 64 or more, no manifest key. A
  bad value is a usage error with exit 2 before `main`, in every program.
- A deadlock of the whole program (no task runs, none in a foreign wait, one or more in a Blink
  wait) panics with a report of each wait site; exit 101 with no hook.
