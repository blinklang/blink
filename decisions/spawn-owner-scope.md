[< All Decisions](../DECISIONS.md)

# The Scope That Owns a Spawn — Design Rationale

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds. The debate had one round.

The gap: §4.13 said "No spawn without a scope" and "within the current scope", and gave no error
code, no panic, and no meaning of "current scope" across a function call or in a closure. The
compiler accepted a spawn with no scope, and a scope did not wait for a task that a helper spawned.

Quotes are the panelists' own words. "[…]" marks a cut. In the quotes, "fact 1" is a spawn in `main`
with no scope, "fact 2" is a helper `start()` that spawns and is called in a scope, and "fact 3" is
a helper that returns the `Handle`.

#### Phase A — Independent proposals

- **Systems:** "An `async.spawn` with no `async.scope` around it, in the same function body, is a compile error […] The owner is the innermost `async.scope` that encloses the spawn **in the source**, wherever the closure is called. […] A closure can carry its spawn away from its scope. If the owner scope is not open in the running task at the call, the spawn panics. No task starts. […] With "innermost open scope of the running task", the scope in `each` owns the readers. It waits for them, they wait for `ch.close()`, and `main` cannot get there: deadlock panic. So whether `each` has a scope inside would be part of its contract, and no signature shows it."
- **Web/Scripting:** "**look up from the `async.spawn`. The first `async.scope {` whose braces hold it, in the same function, owns the task. If there is none, the program does not compile.** Who calls the function does not matter. […] **A scope stays in the task that opened it**, as a `Handle` does. The body of a task that wants to spawn opens its own scope. […] a task that adds to its parent's scope can end before the task it added. If that task then calls an op of a homed handler whose home task has ended, no task can run the op."
- **PLT:** "`async.spawn(f)` charges one more built-in effect. I call it `Fork` here […] `async.scope` is the only thing that discharges `Fork`. […] **Current scope** = the innermost `async.scope` open at the time of the spawn, in the running task. […] This is dynamic, as handlers are, and the row proves that one is open. […] PLT-2 (fallback): lexical scopes only […] it bans useful helpers (facts 2 and 3) and does not compose"
- **DevOps:** "An `async.spawn` must be in the text of an `async.scope` body of the same `fn`, `test` or closure nest. […] A spawn in a closure goes to the scope around the closure literal, not to the scope around the call. […] With a dynamic owner, a library that adds an internal `async.scope` changes when its caller's tasks are joined, and no signature shows it. […] Proposal D2 (fallback, I rank it second): the innermost scope open in the running task"
- **AI/ML:** "The owner of an `async.spawn` is the innermost `async.scope { }` whose braces hold the call in the source text of the same named function, `main` or test block. Closures and handler clauses between the two do not change the answer. […] Models know Go `go f()` and Python `asyncio.create_task(f())`, so fact 1 and fact 2 are what they will write. An error at the exact token, with the repair in the help, fits an edit-check loop."
- **Minimalism:** "there is always a current scope […] **Each task body is a scope.** This holds for `main`, a test block and a spawned task. […] **The current scope is the innermost scope open in the running task when `async.spawn` runs.** Text position does not matter. […] **`async.scope { }` makes the join come earlier.** That is its only job. It does not make a spawn legal. […] **A forgotten `async.scope` is silent.** The task joins at the end of the task body, later than the author may want. The result is late, never lost."

The dedupe gave four options: **L** (the scope in the text), **F** (`Fork` in the row), **M1** (each
task body is a scope) and **D** (the innermost open scope, and a panic with none). It also gave three
variations: a spawn in a task body (own scope or the outer one), a spawn in a handler clause, and,
under D, a check for the direct case.

#### Phase B — Debate highlights

All six ended on L with "own" and "boundary".

- **PLT** (drops F): "Sys's `each` example changed my mind. […] under F, the runtime gives the readers to the scope inside `each`, and `main` deadlocks. […] the callee takes an effect that belongs to its caller, so F does not compose there. M1 and D have the same fault. […] a closure captures one **run** of the scope, not its place in the source."
- **Minimalism** (withdraws M1): "under M1, D and F, adding or removing a private `async.scope` in a library changes the callers' behavior. I called M1 "no new surface". That was wrong: it makes each internal scope part of a contract that nobody can see. […] I keep one condition: **L ships with nothing else.** No scope value, no `Fork`, no implicit scope in `main` or `test`, no lint for a finished handle."
- **DevOps** (withdraws D2, and moves from the outer scope to "own"): "I withdraw D2. […] With sibling, the outer task can end before the task it added, and then nobody runs that task's ops. With own, the home task joins first. […] With sibling, the panic goes to the scope around the server, outside the request frame, and the server ends. With own, the route runs in another task, so the spawn itself panics, inside the frame: one 500, and the server goes on."
- **AI/ML** (moves to "own" and "boundary"): "web's point changed my mind. With sibling, this task ends while a task that needs it still runs […] A `Handle` already stays in its task, so "a scope stays in its task" is a rule that a model can carry over. […] A clause can run in its caller's task, so with V1-own a transparent clause would work for one caller and panic for another."
- **Web/Scripting** (withdraws an implicit scope for `main`): "I also withdraw the implicit scope for `main` as an acceptable relaxation: aiml is right that people would copy the exception. […] M1 moves the surprise to common code: forget the scope, and nothing tells you."
- **Systems** (keeps L): "**min: "L needs two rules."** True. The second covers only a closure that left its scope. M1 has one rule because it also accepts the forgotten scope. I prefer the error. […] no annotation repairs an extracted spawn. The repair is a parameter […] The type is ugly but honest. Usually the helper should be the work, and the caller should spawn it."

What would change a mind, as recorded:

- **Systems:** "real Blink code where a helper must add tasks to its caller's scope and neither repair is acceptable."
- **PLT:** "a common program where the panic fires and the author could not see why from the closure's text."
- **Minimalism:** "a real helper in `lib/` or `src/` that none of the three forms can express."

#### Phase C — Final vote

- **Q1: which rule decides the owner, and what happens with no scope?** (6-0 for L)
  - **Systems:** L, with plt's detail (a closure captures one run of the scope) — "The owner is known at compile time, so a direct spawn needs no lookup, and a closure that spawns carries one word that names the run of its scope. A scope inside a library fn never takes its caller's tasks, so the `each` deadlock cannot occur. In `walk`, the outer run is still open in the same task when the closure is called, so the task joins that outer run, as plt says." *Concern:* "A closure that left its scope passes `blink check` and panics only on the path that calls it."
  - **Web/Scripting:** L (with plt's detail: a closure captures one run of the scope) — "The owner is on the screen, so a JS or Python dev finds it without a caller search. The two mistakes that newcomers bring from `asyncio.create_task` and floating promises become an error at the exact token, with a repair. sys's `each` shows that every dynamic owner lets a library's private scope take the caller's tasks and deadlock the caller. Per-run capture is what closures already do with any local, so it is nothing new to learn." *Concern:* "A helper that must add tasks to its caller's scope needs an ugly callback type, and people will ask for a shorter form."
  - **PLT:** L (with the detail that a closure captures one **run** of the scope, as in `walk`) — "Under F, M1 and D the owner is the scope that is open at the call. A private `async.scope` in a library fn thus takes the tasks of its caller's closure, and `each` deadlocks. The `Fork` row does not repair this: it proves that a scope is open, not which one. Under L the owner is a binding: the text fixes it, and a change inside a callee cannot move it. The run detail is necessary. Without it, a closure from an outer run of a recursive fn would join the scope of an inner run, and the owner would be dynamic again." *Concern:* "L is not fully static: a closure that leaves its scope or its task passes `blink check` and panics at the spawn, and no row or type warns the caller."
  - **DevOps:** L (with plt's detail: the closure captures one run of the scope) — "The compiler reports the common faults (no scope, a helper that counts on its caller) at the `async.spawn` token, from one function body, so the editor and CI give the same answer. An LSP can show which scope owns a task; under F, M1 and D that depends on the caller. sys's `each` shows that a dynamic owner makes a private scope in a library part of its contract, and no diagnostic can point at that. In `walk`, the task must join the scope of the run that made the closure: that run is still open, and a panic or a join to another run would match nothing the author can see." *Concern:* "A closure that leaves its scope passes `blink check` and panics only when that path runs, so the message must name both sites and say whether the scope has ended or another task opened it."
  - **AI/ML:** L (with plt's detail: a closure captures one run of the scope) — "A model can decide if a spawn is legal, and which scope joins it, from the text of one function. The programs that Go and asyncio habits produce get a compile error at the exact token, not a late join (M1) or a panic that depends on the caller (D). F also reports at compile time, but it adds a row name to learn, and `each` still deadlocks with a correct row. In `walk`, joining the scope of the run that made the closure is how captures work already, so it needs no extra rule to learn." *Concern:* "A closure that leaves its scope passes `blink check` and panics only when it is called."
  - **Minimalism:** L (with plt's `walk` detail: a closure captures one run of the scope) — "One rule that the reader checks on the screen: look up to the `async.scope {` in this function. It adds one error code and one panic, and no effect, type, syntax, implicit scope or catch-frame rule. A dynamic owner looks smaller but makes each private scope in a library part of its contract, as `each` shows. The `walk` detail adds nothing: a closure captures the run of its other names in the same way." *Concern:* "A closure that spawns after it left its scope or its task passes `blink check` and panics only on the path that runs."
- **Q2: a spawn in a task body, with only the outer scope around both** (6-0 for own)
  - **Systems:** own — "The task that spawns is always the task that joins, so the freeze ends in the spawner's program order and only one task adds to a scope. The spawner also stays alive until its tasks end, so a homed handler that it opened around the scope can still run their ops. A route closure that spawns into `main`'s scope panics inside the request frame (a 500) and does not end the server." *Concern:* "A scope closure that reaches a task through a name (`async.spawn(body)`) passes check and then panics, so the message must say that another task opened the scope."
  - **Web/Scripting:** own — "The task that spawns is the task that joins, always, and `Handle[T]` already teaches "stays in its task". Sibling lets a home task end before a task that still calls its handler, and lets a panic in a route's task end the whole server. The repair is one `async.scope` in the task, and a later change to sibling would only accept more programs." *Concern:* "A user sees a scope on the screen and still gets E0652, so the message must say that the task body is another task."
  - **PLT:** own — "With own, the task that spawns is the task that joins. The freeze "until the spawner joins" then keeps a meaning, because the join is a point in the spawner's own program order. A homed handler that is open around the inner scope keeps its home task until the join. Own can change to sibling later and break no program that compiles, although some calls that panic would then run; the opposite change breaks programs." *Concern:* "A reader sees a scope around the inner spawn and still gets E0652, so the message must say that the closure is another task."
  - **DevOps:** own — "The task that spawns is the task that joins, so the home task of a homed handler is still there for the tasks it spawned inside the `with` and its scope. A route closure that spawns into the server's scope gives one 500, not the end of the server. The direct case is an error with a one-line repair: open a scope in this task. A later move to sibling only accepts more programs; the reverse breaks them." *Concern:* "The reader sees an `async.scope` around the spawn and still gets E0652, so a message that says only "no scope" would look false."
  - **AI/ML:** own — "The task that spawns is always the task that joins, so the freeze, homed handlers and the request frame keep their rules with no exception. It matches the rule that a `Handle[T]` stays in its task, which a model can carry over. The repair is one local `async.scope`, and a later move to sibling would only accept more programs." *Concern:* "An author who sees the outer scope can read E0652 as wrong, unless the help says that the closure is another task."
  - **Minimalism:** own — "The task that spawns is always the task that joins, so the freeze, homed handlers and the request frame need no new rule. With sibling, a spawn from a route closure can put its task outside the request frame, and a panic there ends the server. Own can become sibling later without breaking programs; the reverse cannot." *Concern:* "The author sees an outer `async.scope` and still gets E0652, so the message must say that the closure is another task."
- **Q3: a spawn in a handler clause, with the scope around the `with handler`** (6-0 for boundary)
  - **Systems:** boundary — "A clause runs on the home task or on the task that calls the op, depending on what the handler captures. With own, a transparent clause would spawn or panic by that hidden fact. The compiler can report it at the token, and the repair is one scope in the clause." *Concern:* "A clause cannot start a task that outlives the op, so a "job queue" handler needs a channel to a task that already runs."
  - **Web/Scripting:** boundary — "A clause is written `fn op(...)`, so it already reads as a separate function. With own, a transparent clause would work from one caller and panic from another, and its author cannot see which. A compile error is much easier to repair." *Concern:* "A handler that exists to start background jobs must join them before the op returns, or take a closure that spawns."
  - **PLT:** boundary — "A clause of a homed handler runs on the home task; a clause of any other handler runs on the task that performs the op. With own, a transparent clause would thus run or panic by what the handler captures and by who calls the op, and the clause text shows neither. Boundary makes this a compile error. It also gives one rule for all bodies with an `fn name(...)` header." *Concern:* "A clause with its own scope joins before the op returns, so a handler that starts background work must have another design (for example, it queues the work and the caller's scope spawns it)."
  - **DevOps:** boundary — "A clause that is not homed runs in the task that performs the op. With own, a transparent clause would run for one caller and panic for another, and its author could not see which. Boundary turns that into one error at the spawn, and the clause header `fn op(...)` already looks like a separate function." *Concern:* "A clause cannot start work that outlives the op, so an author of a background-job handler must send the job on a channel to a worker task instead."
  - **AI/ML:** boundary — "A clause has its own `fn name(...)` header, so one rule covers it and named functions. A clause can run in the task that performs the op, so with own a transparent clause would work from one task and panic from another. The error puts that at the spawn." *Concern:* "An op that must start work that goes on after the op returns needs a different shape, such as a channel to a worker task."
  - **Minimalism:** boundary — "A clause is written `fn op(...) { }`, so the rule for a named fn covers it and there is no exception to learn. With own, a transparent clause would work or panic depending on which task performs the op." *Concern:* "A clause cannot start a task that goes on after the op returns, so a job-queue handler must use a channel to a task that the program spawned."
- **Q4: only if D won Q1, a spawn in the text of `main` or a `test` with no scope** (6-0 for check; it has no effect, because L won)
  - **Systems:** check — "With no scope in the text of `main` or a `test`, the spawn panics on every run that reaches it. The compiler has that fact at no run-time cost." *Concern:* "Under D the check covers only the direct case, so users can think that a clean check proves the rest."
  - **Web/Scripting:** check — "If D wins, this spawn panics on every run that reaches it, and the compiler can see that. Beginners write exactly this program first, so they must get the error from `blink check`." *Concern:* "The same spawn moved into a helper passes check and then panics, so the check can give false confidence."
  - **PLT:** check — "No scope can be open at that spawn, so each run that reaches it panics. A failure that the text proves must be a compile error. This is the same split as `Handle[T]`: an error where the source shows it, a panic otherwise." *Concern:* "Under D the same spawn moved into a helper passes `blink check`, so the error can suggest that the checker covers more than it does."
  - **DevOps:** check — "A spawn in the text of `main` or a `test` with no scope can only panic when it runs. The compiler sees this without a call graph, so it must report it at check time." *Concern:* "The same spawn moved into a helper passes check and then panics, so users may trust check more than D allows."
  - **AI/ML:** check — "The spawn is certain to panic if it runs, and the compiler can see it. An edit-check loop repairs a compile error in one step, but finds a panic only if it runs that path." *Concern:* "Under D this makes the same spawn an error in `main` and legal in a helper, which is a second rule to learn."
  - **Minimalism:** check — "The spawn can only panic, and the compiler can see it. A certain failure must not wait for a run, and the check needs no analysis past one function body." *Concern:* "Under D the same code in a helper passes check, so `main` and helpers would get different answers for one mistake."

### Final Spec

```blink
import std.time.{Duration}

fn save(n: Int) ! IO, Time {
    time.sleep(Duration.ms(50))
    io.println("saved {n}")
}

fn main() {
    async.scope {
        async.spawn(fn() { save(1) })       // this scope owns the task
    }
    io.println("after scope")
}
// prints "saved 1", then "after scope"
```

- The owner of a task is the innermost `async.scope` written around its `async.spawn` in the same
  function. An ordinary closure literal does not end the search.
- A named function, a method, `main`, a `test` block, an operation of a handler, and a closure literal
  passed to `async.spawn` do end it. With no scope found, the spawn is `SpawnOutsideScope` (E0652).
- `main` and `test` have no implicit scope, and a scope of the caller does not count.
- A closure captures one run of its scope. If that scope has ended, or another task opened it, the
  spawn panics and no task starts. Another open scope does not take the task.
- The panic names the spawn, its scope, and which of the two causes applies.
- `! Async` and `Handle[T]` do not change. There is no scope value, no new effect and no lint.

The rule and its examples are in §4.13 *The owner of a task*.

### Open cases and follow-ups

- `async.scope { with handler ... { async.spawn(t) } }`: the `with` can end while `t` still uses the
  handler. This case existed before this decision, and it needs a decision of its own.
- "Own" can become "the outer scope" later and break no program that compiles. The opposite change
  would break programs.
- If real code needs helpers that add tasks to the scope of a caller, and the closure parameter is not
  enough, a scope passed as a parameter is still possible.
