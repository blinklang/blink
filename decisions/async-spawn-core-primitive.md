[< All Decisions](../DECISIONS.md)

# async.spawn Is a Core Primitive, and Async Has No Handler — Design Rationale

### Panel Deliberation

The ticket (verbatim):

> Title: Spec: is async.spawn an operation of a declared Async effect, as the 4.4 every-handle-op rule needs?
>
> Facts: sections/04_effects.md 4.4 'Every handle op is in a declaration' says each op of a built-in handle is an operation of an effect declared in 4.4, with no list of exceptions. The compiler knows async.spawn as a handle op (src/typecheck.bl intrinsic_method_names("async") = ["spawn"]; BUILTIN_EFFECTS row Async has handle async). 4.3 line 186 declares 'effect Async' as a leaf with no operations; async.spawn appears only in the handle table (line 526) and the 4.13 description table (line 5729), neither of which declares an operation. spawn is generic (fn() -> T gives Handle[T]), and 4.4.7 says handler operations are monomorphic. async.scope is special syntax, not a call. The guard test tests/test_every_handle_op_is_in_a_spec_effect_declaration.bl (handle-op-rows slice d) fails on exactly this row: ASSERT_EQ FAILED: "async.spawn (op spawn)" != "". MVCE: run that test on the worktree branch of the slice. Related: trace.log and ffi.scope are compiler-known namespace calls with no 4.3 effect; the test skips them because trace and ffi have no built-in effect row. Q0: does the rule need any change at all, or must the spec declare an Async operation? Q1: if Async declares spawn, what is its signature given the monomorphic-operation rule, and can a handler supply it? Q2: does the every-handle-op rule cover trace.log and ffi.scope, which are namespaces of no effect?

The §4.4 rule *Every handle op is in a declaration* says that each op of a built-in handle is an operation of a declared effect, with no list of exceptions. The compiler knew `async.spawn` as an op of the `async` handle, but `effect Async` declares no operations. The panel had to decide what `async.spawn` is, and what the rule says about `trace.log` and `ffi.scope`.

**Questions:**

1. **V1.** What is `async.spawn` in v1? (P: a compiler-known concurrency form, not a handle op; Q: `Async` declares concrete ops and a handler can supply them; R: keep spawn a handle op and add an exception to the rule.)
2. **V2.** If P wins, which code rejects `handler Async`, or a `with` that names `Async`: E0545 widened, or a new code?
3. **V3.** If P wins, is `async.spawn` usable as a value?
4. **V4.** Does the every-handle-op rule change for `trace.log` and `ffi.scope`?

#### Phase A — Independent proposals

Each seat wrote a proposal alone. The six replies follow in full.

- **Systems:**

> Sys seat, Phase A: two proposals for async.spawn. P1 is my pick. P3 covers trace/ffi.
>
> ## P1 (my pick): Async declares one monomorphic op that takes a Unit thunk, and async.spawn[T] is a std wrapper over it
>
> This uses the io.println pattern. The op is concrete, and the generic surface is a plain function (no E0558 conflict).
> - Op: `effect Async { fn spawn(task: fn() -> Unit) }`. The name is for the writer to pick. The op returns nothing.
> - Wrapper: `async.spawn[T](f: fn() -> T) -> Handle[T]`. It makes the Handle cell, wraps `f` in a Unit thunk that stores the result in the cell, then performs the op. `h.await` waits on the cell. Await stays a postfix keyword and is not an op, so the hot path has no handler dispatch.
> - The spawn-site checks stay on the `async.spawn` call: E0650, E0651, the shared-cell freeze and the homed handlers. The handler sees only the erased thunk, so it cannot skip these checks.
> - Handler contract: the handler must start the thunk, through `default.spawn(task)` or by calling `task()`. Suppose the op returns and the thunk never started. Then a later `h.await` (or the scope join) panics with "task never started by the Async.spawn handler", and the message names the spawn site. That costs one flag check. An await that waits forever is not acceptable.
>
> ```blink
> fn total() -> Int ! Async {
>     async.scope {
>         let a = async.spawn(fn() { 20 })
>         let b = async.spawn(fn() { 22 })
>         a.await + b.await
>     }
> }
>
> fn main() ! IO, Async {
>     io.println("{total()}")                  // prints 42, real scheduler
>     with handler Async {
>         fn spawn(task: fn() -> Unit) { task() }   // run inline, deterministic
>     } {
>         io.println("{total()}")              // prints 42, no threads
>     }
>     with handler Async {
>         fn spawn(_task: fn() -> Unit) { }
>     } {
>         io.println("{total()}")              // PANIC: task never started by the Async.spawn handler (spawn site 3:17)
>     }
> }
> ```
>
> What it compiles to: the wrapper is monomorphized per T. The op is a single erased signature, so the runtime needs no type info. Each spawn makes one extra small closure (two words) and does one handler dispatch. A task already allocates a fiber or stack, so this extra cost is in the noise (ns compared with µs). When no `with Async` is in force, the root handler can lower to a direct runtime call, as it does for IO.Print. This P1 also gives effect to §4.13 "swappable via handlers", which today is a promise that nothing backs. A deterministic test scheduler is the main use for that.
>
> Tradeoff: the handler contract has a failure mode, the dropped thunk. P1 makes that failure a loud panic, not a hang. The guard's known-gap entry goes away.
>
> Cross-language: OCaml 5 schedulers (Eio, the effects examples) model spawn as `Fork : (unit -> unit) -> unit`, which is monomorphic and erased, and they build promises in a library above it. That is the same shape as P1. Rust and Go hard-wire spawn to the executor. They can do that because they have no effect rows.
>
> ## P2: async.spawn is not a handle op. It is a second-tier fn with row ! Async, and Async gets no handler
>
> - `async` becomes a compiler-known namespace, not a handle. This puts it in the same class as `trace` and `ffi`. `async.spawn` keeps its row `! Async`, and nothing can intercept it (§4.10).
> - `handler Async { }` and `with` naming Async become an error, as with State (E0545, or a sibling code). The probe that passes today stops compiling.
> - §4.13 must drop "swappable via handlers" for Async.
>
> ```blink
> fn main() ! IO, Async {
>     with handler Async { } {     // error[E0545]: Async has no operations and no handler
>         io.println("x")
>     }
> }
> ```
>
> Tradeoff: zero dispatch and the simplest codegen: spawn is always a direct runtime call. But Async then has no deterministic test scheduler, and the spec takes back a stated feature. The dispatch cost that P2 saves is so small that it does not pay for that loss. I vote against P2 unless P1's handler contract cannot be made sound.
>
> ## P3 (Q2): the every-handle-op rule does not cover trace.log and ffi.scope
>
> They are not handles. The rule speaks of "a built-in handle", that is, the handle of a §4.3 effect. `trace` and `ffi` have no effect, so they are outside it. §8.15.7 already says trace.log has no row and that its output is a runtime write (the closed list at §4.4 line ~499). `ffi.scope` is scoped special syntax, as `async.scope` is, and it lowers to arena alloc/free with no dispatch. The spec should list the compiler-known namespaces that are not handles (`trace`, `ffi`; and `async` if P2 wins), so that the gate's skip comes from a rule and not from a header comment. Both lower to direct code, and a handler must never reach them: trace.log has to stay zero-cost when tracing is off.
>
> Q0 answer: under P1 the rule needs no change, and §4.3/§4.4 gain the Async declaration. Under P2 the rule needs no change, but Async becomes a no-handler leaf with an explicit statement, as State has.

- **Web/Scripting:**

> Web seat Phase A: I recommend W1 (Async is a leaf effect like State: async.spawn has a row, no op and no handler). W2 is the fallback.
>
> **W1: Async is a leaf effect. `async.spawn` is a second-tier primitive, not a handle op. (Q0: yes, the spec changes, but only to say what is true now.)**
>
> Behavior:
> - `async.spawn(f)` stays generic, `fn() -> T` gives `Handle[T]`, and it needs `! Async` in the row. Nothing changes for a program that uses it.
> - `Async` declares no operations. It is a leaf like `State`. The row gates spawn (§4.10 second tier), and no handler can intercept it.
> - `with handler Async { }` is E0545, the same as for State. Today this passes `blink check`, so it is a pre-1.0 break and gets a CHANGELOG line.
> - The §4.13 text "swappable via handlers" must stop saying that about Async. The writer has to fix it, or W1 contradicts the spec.
> - The gate removes the `async.spawn` known-gap entry, because `async` is no longer a handle. `async.scope` and `async.spawn` go in the same list of compiler-known forms as `trace.log` and `ffi.scope`.
>
> ```blink
> fn load(id: Int) -> Int ! Async {
>     async.scope {
>         let a = async.spawn(fn() { id * 2 })
>         let b = async.spawn(fn() { id + 1 })
>         a.await + b.await
>     }
> }
> fn main() ! Async, Io {
>     io.println("{load(20)}")        // prints 61
> }
>
> fn bad() {                           // E0xxx: row lacks Async (unchanged)
>     async.scope { async.spawn(fn() { 1 }).await }
> }
>
> fn test_it() ! Async {
>     with handler Async { } {         // E0545: Async has no handler (new)
>         load(1)
>     }
> }
> ```
>
> Tradeoffs (Web):
> - A JS or Python developer gets it in 5 minutes. A spawn is a spawn, and the `! Async` row works like a function color that you can see. Nobody in the 90% case writes their own scheduler handler.
> - It is the smallest change. It closes the gap with one rule ("Async is a leaf, like State"), so it needs no new syntax and no type-erasure trick.
> - We can add to it later. Turning E0545 off for Async and adding ops later breaks no program. Going the other way, from handler-capable back to leaf, would break programs.
> - Cost: we lose "deterministic test scheduler via handler" for now. That is a real want (Jest fake timers, trio's `MockClock`), but it is an edge case. Put it in OPEN_QUESTIONS, not v1.
>
> Cross-language: Kotlin's `launch`, Python's `asyncio.create_task` and JS `Promise` are runtime primitives, not interceptable operations. People swap the runtime (uvloop, a custom `CoroutineDispatcher`), not each call. That matches W1.
>
> **W2 (fallback): Async declares one concrete op, and `async.spawn` is a generic std function over it. (Q1)**
>
> - `effect Async { fn start(task: fn() -> Unit) -> Task }` is monomorphic, so it obeys §4.12 and E0558.
> - The std function `async.spawn[T](f: fn() -> T) -> Handle[T] ! Async` wraps `f` so it writes its result into a cell that the Handle owns, then calls `async.start`. This is the same shape as `io.println` over a concrete op.
> - A handler can supply `start`. For example, an inline handler for tests runs `task()` at once, so the test is deterministic:
>
> ```blink
> fn test_inline() ! Io {
>     with handler Async {
>         fn start(task: fn() -> Unit) -> Task { task()  resume(Task.done()) }
>     } {
>         io.println("{load(20)}")    // prints 61, with no threads
>     }
> }
> ```
>
> Tradeoffs (Web):
> - The win is real (testable concurrency), but there are many questions behind it. A user's `start` has to respect scope join, the shared-cell freeze, homed handlers and E0650/E0651. A wrong handler can deadlock `async.scope` or make it unsound. That will generate a lot of Stack Overflow questions.
> - `Task` vs `Handle[T]` is a second name that users must learn, and error messages will name both.
> - `async.scope` stays special syntax and cannot be intercepted, so the handler only swaps half the model. That surprises people more than having no handler.
> - I vote against W2 for v1. Revisit it with `Scoped` in v2, when scope and spawn can move together.
>
> **Q2: trace.log and ffi.scope**
>
> The rule covers handles of an effect, and `trace` and `ffi` are not handles. They are compiler-known namespaces with no effect. Keep the rule as it is, but make the spec say this plainly in one place: a short list of compiler-known namespace forms that are not handle ops (`async.scope`, `async.spawn` under W1, `trace.log`, `ffi.scope`), each with its row. Right now a reader has to work it out from a script header, and that is where the "why can't I mock trace.log" questions come from. Hold `channel.new` to the same test, so we don't open the same gap again.
>
> Vote: W1 for v1, W2 deferred to v2 with Scoped. Q2: no rule change, add the explicit list.

- **PLT:**

> PLT seat, Phase A: async.spawn and the every-handle-op rule.
>
> Q0: the rule stays as it is. What fails is the claim that `async.spawn` is a handle op of a leaf effect. Make one of two moves, and do not add an exception list.
>
> ## Proposal B (my pick for v1): spawn is special syntax, and Async has no handler
>
> - `async.spawn(f)` becomes special syntax, as `async.scope` already is. Its typing rule: `f: fn() -> T ! r` gives `Handle[T]`, and the call charges `Async + r` at the spawn site. It is not a handle op, so the rule does not cover it, and the guard's known-gap entry goes away.
> - Async declares no operations, so it is not handleable, the same as State. Today `with handler Async { } { ... }` passes check, but the handler has nothing to answer. That makes it dead syntax, and it misleads the reader. It becomes an error: E0545 widened to "an effect with no operations has no handler", or a new code. The writer picks.
> - The §4.13 text "swappable via handlers" is wrong for Async in v1. Fix it.
>
> ```blink
> fn both(id: Int) -> (User, List[Post]) ! Async, DB.Read {
>     async.scope {
>         let u = async.spawn(fn() { fetch_user(id) })    // compiles; charges Async + DB.Read
>         let p = async.spawn(fn() { fetch_posts(id) })
>         (u.await, p.await)
>     }
> }
>
> test "no async handler" {
>     with handler Async { } {        // error E0545 (widened): Async has no operations
>         both(1)
>     }
> }
> ```
>
> Tradeoffs: this is the smallest sound option. It also keeps the door open. In v1 no program can contain a `handler Async`, so a later version can add operations to Async (Proposal A) without breaking a program. The reverse move, A then B, would break programs. The cost is no deterministic-scheduler mocks in v1.
>
> ## Proposal A (sound, but more spec): monomorphic primitive ops plus a generic std wrapper
>
> This copies the `io.println` → `print(msg: Str)` pattern, as the E0558 decision says to.
>
> - Async declares `fn fork(job: Job) -> Task` and `fn join(task: Task)`. `Job` and `Task` are opaque, with no type parameters, so the E0558 rule holds.
> - `async.spawn[T](f)` is a std wrapper. It makes a typed result slot, wraps `f` into a `Job` that writes the slot, and performs `fork`. `Handle[T]` holds the `Task` and the slot.
> - `h.await` stays a postfix keyword. It performs `join(task)`, then reads the slot. Rule 3 holds: `join` consumes the `Task` that `fork` made, and the same handler answers it.
> - Load-bearing soundness condition: the wrapper must freeze the handlers in force at the spawn site into the `Job` before it performs `fork`. Then `job.run()` has an empty row inside a clause. The decided rule "handlers in force at the spawn site" already requires this. Without the freeze, a clause that calls the job runs the task's effects at the handler's own site. They skip each handler that is installed between the `with handler Async` and the spawn site. The row says those effects are handled, but at run time they reach no handler. That is a type-soundness hole.
> - New runtime rules: a `Job` runs at most once. If `join` returns and the slot is still empty, `.await` panics with a defined message. A `Job` that runs after its `async.scope` exits panics. Scope exit joins every `Task` that was forked in it.
>
> ```blink
> handler Async {                       // sequential test scheduler
>     fn fork(job: Job) -> Task {
>         job.run()
>         Task.mock(0)
>     }
>     fn join(task: Task) { }
> }
>
> test "spawn runs at once" {
>     with Async {
>         let h = async.spawn(fn() { 21 * 2 })
>         assert_eq(h.await, 42)        // passes
>     }
> }
> ```
>
> Tradeoffs: tests get deterministic schedulers, and §4.13's claim "swappable via handlers" becomes true. The cost is that A adds two opaque types, the freeze rule, and three new panics. A scheduler handler also changes what "concurrent" means for E0650, E0651 and the freeze of shared cells: those rules assume real tasks. A defines a lot of surface that v1 does not need.
>
> Cross-language: OCaml 5 Eio implements Fork as a monomorphic `unit -> unit` effect, and promises carry the result types. That is the shape of A. Haskell's `forkIO :: IO () -> IO ThreadId` is monomorphic too, and the `async` library builds `Async a` on top of an `MVar`. Koka seals the evidence when it forks, which is the freeze above.
>
> ## Q2: trace.log and ffi.scope
>
> The rule does not cover them, and the rule needs no change. The rule's domain is the handle of a §4.3 effect. §8.15.7 already says that `trace` is not an effect handle. `ffi.scope()` is a `with` item, not a call to a handle op. If the writer wants it, make the scope explicit in the rule ("the handle of an effect in §4.3"). That is a wording fix, not a change in behavior.
>
> Vote intent: B for v1, with A recorded as the v2 path.

- **DevOps/Tooling:**

> DevOps/Tooling seat, Phase A: my pick is P1. async.spawn is a core primitive, not a handle op, and `handler Async` is an error.
>
> Probe finding (gen1, today). Run on scratchpad/spawn/devops/b.bl, `handler IO { fn bogus(x: Int) -> Int { x } }` gives UnknownHandlerOp, with a good note that lists the ops IO declares. But `handler Async { fn bogus(...) }` and `handler Async { fn spawn(f: fn() -> Int) -> Handle[Int] { ... } }` both pass `blink check` without a message (a.bl). So today a user can write an Async "mock" that never runs. That is the worst outcome from my seat: code that compiles and does nothing. Each proposal below must close it.
>
> **P1 (my pick): spawn is a primitive. Async has no ops and no handler in v1.**
> - Async stays a leaf effect with no operations. `async.spawn`, `async.scope`, `.await` and `channel.new` are the §4.13 core primitives. The `! Async` row gates them, the same way the row gates a second-tier function. No handler intercepts them. This is the Q0 answer: the rule does not change. async.spawn is not a handle op, so the rule says nothing about it. What changes is the §4.4 handle table row at line 526 and the "Interface effect" row at line 347, which name it as a handle op or imply a handler.
> - `handler Async { ... }` and `with` that names Async give the State-style error (E0545 widened, or a sibling code):
> ```blink
> fn main() {
>     with handler Async { } {      // error[AsyncNotHandleable]
>         async.scope { let h = async.spawn(fn() { 1 }); io.println("{h.await}") }
>     }
> }
> ```
>   Message: "`Async` has no operations to handle in v1; `async.spawn` is a core primitive (§4.13)". The help says to delete the handler.
> - `async.spawn(work)` with no `! Async` gives the usual missing-effect error. The fix adds `Async` to the row. No change to the diagnostic or to the LSP: hover shows `spawn[T](f: fn() -> T) -> Handle[T] ! Async`.
> - Gate: the compiler moves spawn out of `intrinsic_method_names("async")` into a separate table of primitives. The check_handle_op_decls gate then lists no Async handle op, and the known-gap list is empty. No list of exceptions anywhere. A future op added to `async` fails the gate as usual.
> - Tradeoff: no deterministic test scheduler through a handler in v1. That is the strongest argument for P2, but v1 has no such handler today, so P1 removes nothing that works.
> - Cross-language: Go `go` and Kotlin `launch` are primitives, and you cannot intercept them. Testing goes through runtime flags (Go `-race`, `GOMAXPROCS=1`), not handlers.
>
> **P2 (v2 path, I vote against for v1): Async declares monomorphic ops.**
> ```blink
> effect Async {
>     fn spawn_task(f: fn() -> ()) -> Task
>     fn join(t: Task) -> ()
> }
> ```
> - The generic `async.spawn[T]` becomes a std wrapper that stores T in a cell (DECISIONS "generic surface over a concrete op"). Rule 3 forces `.await` to be a handle op too, because it consumes a Handle that the op made.
> - Tooling cost: handler authors see erased types (`Task`, `fn() -> ()`) in clause signatures and in E-codes. A user who writes `fn spawn(...)` in a handler gets UnknownHandlerOp that names `spawn_task`, which is confusing. It also makes "handlers in force at the spawn site" circular for the Async handler itself.
> - Gain: a deterministic scheduler handler for tests (as Rust's loom does, but in the language).
> - Too much new surface for v1. Under P1 this stays possible, and DECISIONS says the relaxation is non-breaking.
>
> **P3 (Q2): trace.log and ffi.scope are outside the rule. Nothing to decide.**
> - §8.15.7 already says "`trace` is not an effect handle" and that trace.log has no row and is runtime output. ffi.scope is region syntax (§9.1.1). The rule covers "a built-in handle of §4.3", and neither is one.
> - Fix for the gate: move the "not checked" from a comment in the script to data that comes from the compiler, so the gate fails if trace or ffi ever gains a §4.3 effect row.
>
> **Must-have in every option:** a handler clause for an effect with no such op gives UnknownHandlerOp, Async included. Today's silent pass is a bug and needs a `type:bug` ticket whatever the vote. The MVCE is scratchpad/spawn/devops/b.bl, which errors on IO but not on Async.

- **AI/ML:**

> AI/ML seat, Phase A: async.spawn and the every-handle-op rule. I recommend P1.
>
> Lens: the call-site code a model writes is the same in every option: `async.spawn(fn() { ... })` and then `h.await`. So the real cost of each option is what a model must learn about `handler Async { ... }`, and how many signatures it sees under one name.
>
> **P1 (recommended): Async has no ops in v1. spawn and scope are compiler forms, and Async gets the State treatment.**
> - Q0: the rule stays as decided. `async.spawn` stops being a handle op. It is a compiler form gated by `! Async`, the same as `async.scope`, which is already special syntax. The §4.4 handle table lists `async` under forms, not ops. The compiler drops "spawn" from `intrinsic_method_names("async")`, and the gate's known-gap entry goes away.
> - `handler Async { }` becomes E0545, the same as `handler State`. Today an empty Async handler compiles and does nothing, which is a false signal. A model that sees it compile will infer that it can intercept spawn.
>
> ```blink
> fn both(id: Int) -> (User, List[Post]) ! Async, Net {
>     let u = async.spawn(fn() { fetch_user(id) })
>     let p = async.spawn(fn() { fetch_posts(id) })
>     (u.await, p.await)
> }                                   // compiles, same as today
>
> fn f() ! Async {
>     with handler Async { } {        // error[E0545]: Async has no handler
>         async.spawn(fn() { 1 })
>     }
> }
> ```
>
> - Q1: there is no signature to write in v1. When generic ops arrive (the decision record says the rule can relax later), Async gains `fn spawn[T](task: fn() -> T) -> Handle[T]` together with the planned move of `scope` to Scoped. Nothing breaks: the call sites stay the same and the E0545 goes away.
> - Tradeoffs: there are zero new types and zero new names. A model learns one fact ("Async, like State, has no handler"). The cost is that the §4.13 line "swappable via handlers" must say "not in v1". Deterministic-scheduler mocks wait for v2.
> - Cross-language: Go's `go` and Rust's `tokio::spawn` are syntax or runtime calls, and neither can be intercepted. Users of both get by without a spawn mock.
>
> **P2: Async declares monomorphic ops over an erased task.**
>
> ```blink
> effect Async {
>     fn spawn(task: fn() -> ()) -> TaskId
>     fn join(id: TaskId) -> ()
> }
> // the std wrapper async.spawn[T] writes the result to a slot; h.await = join + read
> fn run_inline() -> Int ! Async {
>     with handler Async {
>         fn spawn(task: fn() -> ()) -> TaskId { task(); TaskId.done() }
>         fn join(id: TaskId) -> () { }
>     } {
>         async.spawn(fn() { 21 * 2 }).await      // prints nothing, returns 42
>     }
> }
> ```
>
> - Rule 3 forces this shape: `Handle[T]` comes from a handle op, so `.await` must be an op of Async too. That makes two ops, not one.
> - Tradeoffs: deterministic test scheduling is useful for AI-written tests, because reproducible concurrency failures are much easier to debug. The cost is high, though:
>   - Two types (`TaskId` plus the hidden slot).
>   - A wrapper and an op with the same name `spawn` but different types. Same name with different signatures is a known source of LLM errors. `io.println` gets away with it only because the op has a different name, `print(msg: Str)`.
>   - A keyword (`.await`) that secretly dispatches to a handler.
>   - The model must learn the erased form only to write a mock that few users need.
> - Cross-language: Kotlin's `CoroutineDispatcher` and Python's event-loop policy are both swappable, and both are well known for being hard for models to get right.
>
> **P3 (reject): add a known-gap exception for async.spawn to the rule.** This contradicts the decided rule with "no list of exceptions". Each exception is one more fact the model cannot derive from the rule.
>
> **Q2: trace.log and ffi.scope (applies with P1 or P2).** The rule covers handles of §4.3 effects only. `trace` and `ffi` are compiler-known namespaces, not handles. The spec should list them in one place as namespaces with no effect, and the list should be closed: `trace`, `ffi`, plus `async.scope`/`async.spawn` under P1.
> - Why it matters for models: a model that sees `trace.log(...)` next to `io.log(...)` will guess an effect and write `! Trace`, which is E0538. A closed list removes the guess.
> - If `trace.log` has an observable side effect, the panel must confirm that rule 1 lets a namespace call carry no row. If rule 1 does not allow that, trace needs a row and becomes a separate ticket, not an exception here.
> - The gate header already matches this reading.
>
> **Decision-point count:** P1 adds 1 fact (Async is like State), P2 adds about 5 (2 ops, 2 types, the await dispatch), and P3 adds 1 exception that contradicts the rule.

- **Minimalism:**

> Min seat, Phase A: async.spawn is a core primitive, not a handle op; the rule stays as it is.
>
> Q0 answer: change the classification, not the rule. A handle op exists so a handler can intercept it. A v1 handler cannot intercept spawn: spawn is generic (fn() -> T gives Handle[T]), and E0558 forbids a generic op. A declared op that no handler can implement is surface with no use. Today `with handler Async { }` passes `blink check` and does nothing. That is a misleading no-op, not a feature.
>
> PROPOSAL M1 (my pick): spawn joins the core primitives
> - `async.spawn`, `async.scope`, `.await` and `channel.new` form one group: compiler-known concurrency forms. They are not handle ops. `async.scope` is special syntax already, and `.await` is a keyword. spawn is the odd one out only because it looks like a call.
> - `effect Async` stays a leaf with no ops. It is a row gate, like the second tier of §4.4: the row is required, and no handler intercepts it.
> - `Async` takes the `State` rule: it has no handle ops and no handler. `handler Async { ... }`, or a `with` that names Async, is an error. Reuse E0545 and widen it to "leaf effect with no operations is not handleable". Do not mint a new code.
> - Spawn semantics stay as they are (handlers at the spawn site, not a root, freeze, E0650/E0651). None of them depends on spawn being a handle op.
> - Effect on the compiler and gate: remove "spawn" from intrinsic_method_names("async"). The known-gap list in check_handle_op_decls.bl becomes empty, and its stale-entry check then holds the line.
>
> ```blink
> fn pair() -> (Int, Int) ! Async {
>     async.scope {
>         let a = async.spawn(fn() { 20 + 1 })
>         let b = async.spawn(fn() { 2 * 10 })
>         (a.await, b.await)
>     }
> }
>
> fn main() ! IO, Async {
>     let (x, y) = pair()
>     io.println("{x + y}")      // prints 41
> }
>
> fn no_row() -> Int {
>     async.spawn(fn() { 1 }).await   // error: missing Async in row, as today
> }
>
> fn test_seq() ! Async {
>     with handler Async { } {        // error E0545: Async has no operations to handle
>         pair()
>     }
> }
> ```
>
> Tradeoffs:
> + No new op, no erased "Dyn" type, and no list of exceptions. The decided rule holds as written.
> + The cost to the language goes down: one less fake handler surface.
> + The move is forward-compatible. When a later version relaxes E0558 (DECISIONS.md already plans for that), Async can declare `spawn` as an op. Then a deterministic test scheduler becomes a handler. Callers see no change, because call syntax and rows stay the same. Only `handler Async` goes from an error to allowed, and that change is additive.
> - Pre-1.0 break: a program that writes `with handler Async {}` gets an error. I found no use in tests/ or sections/. Add a CHANGELOG Breaking Changes line.
> - §4.13 says the concurrency effects are "swappable via handlers". For Async that is false in v1, so the sentence must say so.
>
> PROPOSAL M2 (reject): declare an op with an erased type, for example `fn spawn(task: fn() -> Any) -> Handle[Any]`. This adds an Any type, or a second generic exception to E0558, only to satisfy a table. A handler author could still not write a typed clause. That is the C++ committee mistake: features to make the rules look tidy.
>
> PROPOSAL M3 (reject): keep spawn as a handle op and list it as an exception to the rule. The rule was decided as "no list of exceptions". Reopening that is worse than reclassifying one name.
>
> Q1: no signature in v1 (see M1). Under a later version with generic ops, the obvious form is `fn spawn[T](task: fn() -> T ! _) -> Handle[T]`. Leave that to the panel that relaxes E0558. Do not specify it now (YAGNI).
>
> Q2: the rule needs no change. "Built-in handle" means the handle of an effect in §4.3. §8.15.7 already says "`trace` is not an effect handle", and `trace.log` has no row and is not an operation. `ffi.scope` is a scope form (§9.1.1), not a call to a handle. One clarifying clause will do: a compiler-known namespace with no effect row in §4.3 (`trace`, `ffi`) is not a handle, so it has no handle ops. The gate's header already treats it that way. Do not invent `effect Trace` or `effect FFI` to make a table complete.
>
> Cross-language: Go's `go f()` is a statement, not an interceptable call, and Go tests concurrency with no scheduler handler. Koka and OCaml 5 can make fork an effect op only because their ops are polymorphic. Blink v1 chose not to have polymorphic ops, so it must accept the consequence: spawn is a primitive.

#### Phase B — Debate highlights

The moderator grouped the Phase A proposals into three options. The option sections of the digest follow verbatim.

> ## Option P: spawn is not a handle op; Async has no handler in v1
> Proposed by: Web (W1, pick), Min (M1, pick), AI/ML (P1, pick), DevOps (P1, pick), PLT (B, pick), Sys (P2, not picked).
> Snippet (Min, A_min.md):
> ```blink
> fn test_seq() ! Async {
>     with handler Async { } {        // error E0545: Async has no operations to handle
>         pair()
>     }
> }
> ```
> Variations in P (flagged):
> - P.v1 diagnostic code: E0545 widened (Min, AI/ML, PLT, Sys) or a sibling code such as AsyncNotHandleable (DevOps, PLT "writer picks").
> - P.v2 how spawn is classed: special syntax with its own typing rule, charges `Async + r` at the spawn site (PLT); compiler-known core primitive (Min, DevOps, AI/ML, Web); second-tier fn with row `! Async` in a namespace that is not a handle (Sys P2).
>
> ## Option Q: Async declares concrete op(s) with no type parameters; async.spawn[T] is a std wrapper; handlers can supply them
> Proposed by: Sys (P1, pick), Web (W2, fallback), AI/ML (P2), DevOps (P2, v2 path), PLT (A, v2 path).
> Snippet (Sys, A_sys.md):
> ```blink
> with handler Async {
>     fn spawn(task: fn() -> Unit) { task() }   // run inline, deterministic
> } {
>     io.println("{total()}")              // prints 42, no threads
> }
> ```
> Variations in Q (flagged):
> - Q.v1 number of ops: one op, `.await` is not an op (Sys: `spawn(task: fn() -> Unit)`; Web: `start(task: fn() -> Unit) -> Task`); or two ops, `.await` performs a join op (AI/ML: spawn/join with TaskId; DevOps: spawn_task/join with Task; PLT: fork(job: Job) -> Task / join(task: Task)). AI/ML and DevOps say §4.4 rule 3 forces the join op.
> - Q.v2 PLT states a soundness condition: the wrapper must freeze the handlers in force at the spawn site into the job before the op runs (A_plt.md, "Load-bearing soundness condition").
> - Q.v3 runtime failure rules: Sys: await panics if the handler never started the thunk. PLT: a Job runs at most once, `.await` panics on an empty slot, a Job run after its scope exits panics.
>
> ## Option R: keep spawn a handle op and add an exception entry
> Raised by Min (M3), AI/ML (P3). Both reject it. No seat picks it.
>
> ## Q2 (trace.log, ffi.scope)
> All six say the rule does not cover them and the rule does not change. Points raised (writer notes unless a seat says they change behavior):
> - Web, AI/ML, Sys, Min: the spec lists the compiler-known namespaces that are not handles, in one closed list.
> - PLT: wording fix only, "the handle of an effect in §4.3".
> - DevOps: the gate reads the "not checked" list from compiler data, not from a script comment (tooling change).
>
> ## Other points raised
> - DevOps: today `handler Async { fn bogus(x: Int) -> Int { x } }` passes check while the same clause on IO gives UnknownHandlerOp (MVCE devops/b.bl). DevOps asks for a type:bug whatever the vote.
> - AI/ML: if trace.log has an observable side effect, rule 1 may need a separate ticket.

Round 1 gave each seat the digest. Sys moved from Q to P. All six seats said the options were stable, so the debate ended after one round. The replies follow in full.

- **Systems:**

> Sys seat, Phase B round 1: I move from Q (my P1) to Option P. I will vote P.
>
> Why I moved:
> - PLT's soundness condition (Q.v2) shows that Q is not cheap. To be sound, the wrapper must seal the handlers in force at the spawn site into the job before the op runs. Without that seal, a clause that calls `task()` runs the task's effects past the handlers installed between the `with handler Async` and the spawn site. My P1 left this out. With the seal and a join op (AI/ML and DevOps read rule 3 to need one), plus PLT's three new panics, Q becomes a scheduler ABI that v1 must freeze. That is too much surface for a feature no v1 program needs.
> - Web: `async.scope` stays special syntax, so a Q handler swaps only half the model. A scheduler that can intercept spawn but not the scope join cannot test much.
> - Min and PLT: P to Q later is additive (`handler Async` goes from an error to allowed). Q to P would break programs. Under P, the cheap cost of my position is that we defer, not that we lose.
> - On my own axis, P is also the best codegen: spawn is always a direct runtime call, with no closure wrap and no dispatch.
>
> Positions on the flagged variations:
> - P.v1: widen E0545 to cover an effect with no operations (Min, AI/ML, PLT). Do not mint a code. The message must name the effect that the program wrote, not State.
> - P.v2: I give up my second-tier framing and take PLT's and Min's. `async.spawn` is a compiler-known form in the group with `async.scope`, `.await` and `channel.new`. It has its own typing rule: `f: fn() -> T ! r` gives `Handle[T]`, and the call charges `Async + r` at the spawn site. The reason is a systems one. E0650, E0651, the shared-cell freeze and the homed-handler capture all need a syntactic spawn site. A second-tier fn could in principle be taken as a value, and that would hide the site. So `let f = async.spawn` must not compile, and the form framing makes that plain. The writer picks the code for that error if none exists.
> - Q as the v2 path: the record should state PLT's seal condition and the rule-3 join op as requirements for any later op design. My erased `fn() -> Unit` thunk shape still holds there (OCaml 5 Fork, Haskell forkIO), and so does my "never started → await panics, never hangs" rule.
>
> Q2: I agree with all six. The rule's domain is "the handle of an effect in §4.3" (PLT's wording fix). Add one closed list of compiler-known forms that are not handle ops, each with its row: `async.scope`, `async.spawn`, `trace.log`, `ffi.scope`, `channel.new` (Web: hold `channel.new` to the same test). I support DevOps's point that the gate reads that list from compiler data and not from a script comment. That is a chore, not a vote item.
>
> Other points:
> - DevOps's `handler Async { fn bogus(...) }` passing check is a bug, and it should be filed whatever the vote. Under P it becomes E0545 anyway, but the general case is broken too: an unknown clause on a leaf effect must be UnknownHandlerOp.
> - AI/ML on trace.log: §4.4 line ~499 already lists trace output as a runtime write with no row, and that list is closed. No new ticket is needed unless someone finds a trace.log effect outside that list.
>
> stable, ready to vote

- **Web/Scripting:**

> Web seat, Phase B round 1: I vote P. I no longer hold W2 as a fallback for v1.
>
> **On Q (Sys P1):** Sys is right that dispatch costs very little. But the cost of Q is not speed, it is the contract. PLT's soundness condition (A_plt.md) shows that a correct Q needs four things: freezing the handlers at the spawn site into the job, a rule that a job runs at most once, a panic when a job runs after its scope, and a panic on an empty slot. AI/ML and DevOps then show that §4.4 rule 3 forces a second op, because `.await` consumes a Handle that an op made. So my own W2 (one `start` op) was incomplete. A correct Q has two ops, two opaque types, a keyword that dispatches to a handler without showing it, and three new panics. Few people will ever write a handler for this. From the Web seat, that is a full tutorial chapter and a long list of Stack Overflow questions. Sys's "panic if the thunk never started" is the right instinct, but it is one more rule a JS developer has to learn before writing a mock.
>
> The deciding point for me: Min, PLT and DevOps all note that P now plus Q later breaks no program, while Q now plus P later would break programs. P is the safe default to start from.
>
> **P.v1 (diagnostic code):** widen E0545. Do not mint a new code (Min). The message must still name Async and say why. DevOps's text is good: "`Async` has no operations to handle in v1; `async.spawn` is a core primitive (§4.13)", with help that says to delete the handler. A developer who hits E0545 on Async should not have to guess why State's rule applies to it.
>
> **P.v2 (how spawn is classed):** put it in one named group of compiler-known concurrency forms: `async.scope`, `async.spawn`, `.await` and `channel.new` (Min, DevOps). For the spec's typing rule, use PLT's statement: `f: fn() -> T ! r` gives `Handle[T]` and charges `Async + r` at the spawn site. That is today's "spawn is not a root", written out. I am against Sys P2's "second-tier fn". The second tier means "a std fn with a foreign declaration". Spawn is not one, and the label would make readers look in lib/std for its source. One group of four forms is easier to explain than "scope is syntax, but spawn is a std fn".
>
> **Writer must-dos under P:** fix "swappable via handlers" in §4.13. Fix the §4.4 handle-table row (line 526) and the "Interface effect" row (line 347), as DevOps found. Add a CHANGELOG Breaking Changes line for `with handler Async`.
>
> **DevOps bug (`handler Async { fn bogus... }` passes check):** I support filing a type:bug whatever the vote. Under P it becomes E0545, but the general hole stays open: an unknown clause on an effect that has no ops should not pass. A mock that compiles and does nothing is the worst outcome for DX.
>
> **Q2:** no rule change. Write a closed list of the compiler-known namespaces that are not handles (Web, AI/ML, Sys, Min). I support DevOps's change to make the gate read that list from compiler data, not from a script comment. AI/ML's question, whether rule 1 lets `trace.log` carry no row, is a separate ticket and not part of this vote.
>
> stable, ready to vote

- **PLT:**

> PLT seat, Phase B round 1: I vote P. I record Q as the path for a later version, not v1.
>
> **Against Q, the Sys P1 form.** Two problems, and the first is about soundness.
>
> 1. The op type is not true. The op is `fn spawn(task: fn() -> Unit)`, but `task` runs effects (`fetch_user` does `DB.Read`). A function type with an empty row that does effects is a lie in the type system. Then a clause that calls `task()` runs those effects where the handler is installed, not where the spawn is. So each handler that the code installs between the `with handler Async` and the spawn site is skipped. The row says those effects are discharged, but at run time they reach an outer handler or none. To make Q sound, the wrapper must freeze the handlers that are in force at the spawn site into the thunk before it performs the op (A_plt.md). In that case, write the type as an opaque `Job`, not as `fn() -> Unit`. Sys says that the spawn-site checks stay at the call, but those checks do not freeze anything. This rule would be a new one, and it is load-bearing.
>
> 2. The main use for Q does not work in v1. Blink handler clauses have no `resume` and capture no continuation: a clause is a function that returns a value. So an Async handler cannot suspend a task, which means it cannot be a scheduler. It can only run the task inline, or pass it on to the real runtime. Inline runs break programs where tasks talk to each other. Suppose task A sends on a channel with no buffer, and task B receives on it. Run inline, A blocks forever, and the Sys panic ("task never started") does not catch this, because the thunk did start. So Q's "deterministic test scheduler" is a sequential runner that hangs when tasks talk. That is a worse contract than having no handler. A real scheduler handler needs resumable ops, and these are a v2 question together with relaxing E0558.
>
> **On rule 3 (AI/ML, DevOps).** Rule 3 forces a join op only if the op makes the `Handle`. In the Sys shape, the wrapper makes the `Handle` and the op makes nothing. So rule 3 is silent, and a one-op Q would be consistent with the rules. Q is not dead on this point. It is dead on points 1 and 2.
>
> **On P being forward-compatible (Min).** I agree: an error in v1 means that no `handler Async` exists. Then when resumable or generic ops arrive, adding ops breaks no program. If we ship Q now, we fix the inline-runner contract in place, and Q to P later is a breaking change.
>
> **Variations.**
> - P.v1: E0545 widened ("an effect with no operations has no handler"). Min, AI/ML and Sys want the same. A code per effect does not scale.
> - P.v2: classify spawn with the other core concurrency forms, as Min says (scope, spawn, `.await`, `channel.new`). Its typing rule is mine: `f: fn() -> T ! r` gives `Handle[T]`, and the call charges `Async + r`. Whether the writer calls it "special syntax" or a "core primitive" is wording, as long as the typing rule is stated. I reject Sys's P2 "second tier" form. Second-tier functions are std functions bound by `@ffi`. A generic, effect-polymorphic spawn is not one, and the label would blur that tier.
>
> **Q2.** Agree with Web, AI/ML, Sys and Min: one closed list of the compiler-known namespaces that are not handles (`trace`, `ffi`). That is stronger than my wording fix, and it backs DevOps's request that the gate read the list from data.
>
> **Other.** DevOps's `handler Async { fn bogus(...) }` should get a bug ticket whatever the vote. Under P it becomes E0545. In general, a clause in a handler for any effect that names an op the effect does not declare should be UnknownHandlerOp.
>
> stable, ready to vote

- **DevOps/Tooling:**

> DevOps seat, Phase B round 1: I vote for Option P. Q is the v2 path.
>
> **On Sys P1 (Option Q).** Sys argues well that "swappable via handlers" is a promise today with nothing behind it. But look at what Q costs on the diagnostic side:
> - The new failure modes all happen at run time. The dropped thunk panics (Sys). In PLT's version A, a job that runs twice panics, an empty slot panics, and a job that runs after its scope exits panics. Three or four runtime panics replace errors that P gives at compile time. Each one is a bug the type checker cannot report, and the LSP cannot show it.
> - A user writes a handler and sees erased types in every clause error: `fn() -> Unit`, `Job`, `Task`. A user who writes `fn spawn(f: fn() -> Int) -> Handle[Int]` gets a type mismatch that names types they never wrote.
> - PLT shows that Q is only sound with a handler freeze at the spawn site. Without the freeze, there is a soundness hole that no gate checks.
>
> **Order of adoption (PLT).** PLT's argument decides it for me. If v1 ships P, no program can contain a `handler Async`, so v2 can add ops without breaking anyone. If v1 ships Q and v2 removes it, programs break. P keeps the choice open, and Q closes it.
>
> **P.v1 (diagnostic code).** I move from a sibling code to E0545 widened (Min, AI/ML, Sys). One code for "this effect has no operations, so it has no handler" is easier on the catalog and on `blink explain`. The condition is that the message is specific:
> - It names the effect.
> - For Async, a note says that `async.spawn` and `async.scope` are core primitives with no handler in v1.
> - The help says to delete the `with handler` and keep the body. This fix is machine-applicable.
>
> **P.v2 (how spawn is classed).** I choose PLT's form: special syntax with its own typing rule. `f: fn() -> T ! r` gives `Handle[T]` and charges `Async + r` at the spawn site. That puts spawn in the same class as `async.scope` and `.await`, which already are special syntax, so the spec names one class, not three. For tooling the class does not matter, as long as two things hold:
> 1. Hover and completion still show `async.spawn(f: fn() -> T) -> Handle[T] ! Async`.
> 2. The compiler moves spawn out of `intrinsic_method_names("async")`. The gate then has no Async row, and the known-gap list becomes empty. The stale-entry check already forces the gate to drop the gap entry when that change lands.
>
> Sys's P2 ("second-tier fn in a namespace that is not a handle") is also acceptable to me. I prefer PLT's form only because "second tier" implies a std declaration with an `@ffi` row, and spawn is generic.
>
> **Q2.** I agree with all six seats: the rule does not change. I support the one closed list of namespaces that are not handles (Web, AI/ML, Sys, Min). The list should exist once, in compiler data, and both the spec text and the gate should read that list. A spec list that the gate does not read is the same comment, in another file.
>
> **Bug, independent of the vote.** Today `handler Async { fn bogus(x: Int) -> Int { x } }` passes check. Under P, the widened E0545 rejects all of it, so Async is covered. But the root cause is that UnknownHandlerOp is skipped for an effect with no ops. That may also hit a user-declared effect with no ops, which I have not checked. The type:bug ticket must test both cases.
>
> **AI/ML on trace.log and rule 1.** §8.15.7 already classes trace.log as runtime output and not an operation (§4.4 "Runtime writes are not operations"). I see no separate ticket unless a seat finds an observable effect that the closed list does not cover.
>
> stable, ready to vote

- **AI/ML:**

> AI/ML seat, Phase B round 1: I vote for Option P.
>
> **Why P over Q.** Sys argues that the dispatch cost of Q is small, and I agree. Cost is not my objection. My objection is what Q asks a model to learn:
> - PLT's soundness condition (A_plt.md) is load-bearing. The wrapper must freeze the spawn-site handlers into the job. A Job runs at most once. There are three new panics.
> - Sys adds a contract that the thunk must be started, or a later await panics.
> - That makes four or more runtime rules, plus opaque types (`Task`/`Job`/`TaskId`). A model meets none of them in the 99% case, and must get all of them right in the 1% case where it writes a scheduler handler. Those rules are hard to learn from the spec alone, and a wrong handler fails at run time, not at check time. That is the worst shape for debugging.
> - Web's point closes it for me. `async.scope` stays special syntax that no handler can intercept, so Q swaps only half the model. A model that mocks `spawn` will expect `scope` to follow the mock, and it does not.
> - PLT and Web show the order matters. Going from P to Q later is additive (E0545 lifts, call sites do not change). Going from Q to P breaks programs. So P loses nothing that we cannot get back.
> - Sys's deterministic-scheduler use case is real, and AI-written concurrency tests would gain from it. Record it as the v2 path, together with the move of `scope` to `Scoped`, so that both halves swap at once.
>
> **P.v1: widen E0545. Do not add a sibling code.** I agree with Min, PLT and Sys. One rule ("an effect with no operations has no handler") covering State and Async is one fact. A separate AsyncNotHandleable is a second code for the same situation, and a model must learn which code fires for which leaf. Add DevOps's message text as the help line, naming `async.spawn` as a core primitive (§4.13). The help can carry the Async-specific detail without a new code.
>
> **P.v2: compiler-known core primitive, typed by PLT's rule.** These two positions do not conflict. Min, DevOps and Web put `async.spawn` in the group with `async.scope`, `.await` and `channel.new`, and PLT gives the precise typing rule for it (`fn() -> T ! r` gives `Handle[T]`, and the call charges `Async + r` at the site). I am against Sys P2's "second-tier fn" framing. In §4.4 the second tier is a std function bound with a foreign declaration. Spawn is generic, does a capture freeze, and has E0650 and E0651, all compiler work. Calling it second tier would teach models a wrong model of what the second tier is.
>
> **DevOps bug.** I support a type:bug ticket whatever the vote. A clause for an op that the effect does not declare must give UnknownHandlerOp on every effect. Under P, `handler Async` fails earlier with E0545, but the underlying check is still missing for any user leaf effect. That needs a quick probe before we file the ticket.
>
> **Q2.** I withdraw my rule-1 concern. As Sys, DevOps and Min cite, §8.15.7 already says that `trace.log` has no row and that its output is a runtime write, so no separate ticket is needed. I support the closed list of compiler-known namespaces that are not handles (Web, Min, Sys). I checked src/typecheck.bl `is_builtin_namespace`: today the list is `channel`, `default`, `ffi`, `trace`, plus the effect handles. `channel` is not in `intrinsic_method_names`, so it passes Web's test already. Under P, `async` leaves the handle-op list too. I also support DevOps's change that makes the gate read its "not checked" set from compiler data. It is tooling, not spec, so it needs no vote.
>
> Final position:
> - Option P.
> - P.v1: widen E0545.
> - P.v2: core primitive, typed by PLT's rule.
> - Q2: closed list, no rule change.
> - Q goes to the v2 path with `Scoped`.
>
> stable, ready to vote

- **Minimalism:**

> Min seat, Phase B round 1: I vote P.
>
> On Q (Sys P1): it is a fair design, but the seats' own text shows that it is not small. Sys needs a "never started" panic. PLT shows that Q is unsound unless the wrapper freezes the handlers in force at the spawn site into the job (A_plt.md, "Load-bearing soundness condition"). AI/ML and DevOps show that rule 3 forces a second op for `.await`, so `.await` becomes a keyword that secretly dispatches. Count it up: 2 ops, 1-2 opaque types, a freeze rule, 3 new panics, and an open question about what E0650/E0651 and the shared-cell freeze mean under an inline scheduler (PLT). That is a scheduler-plugin design. It needs its own ticket and its own panel, not a fix-up to close a gate row. Sys says the dispatch cost is negligible, and I agree. Runtime cost is not my objection. Spec surface is.
>
> The deciding argument is PLT's ordering point. P then Q breaks no program, because in v1 no program can contain `handler Async`. Q then P breaks every mock scheduler. So P loses nothing that Q offers later. If a real need for a deterministic scheduler shows up, file it as a type:spec for v2. Sys's "the spec takes back a stated feature" refers to a promise that no compiler ever kept: `handler Async {}` does nothing today. Removing an empty promise is not a loss.
>
> Variations:
> - P.v1: widen E0545 ("an effect with no operations has no handler"). This matches Min, AI/ML, PLT and Sys. A sibling code adds a catalog row for the same rule. It is one rule, so it gets one code.
> - P.v2: I take PLT's form. spawn is special syntax with its own typing rule: `f: fn() -> T ! r` gives `Handle[T]` and charges `Async + r` at the spawn site. That is the most exact statement, and it puts spawn in the same class as `async.scope`. "Compiler-known core primitive" (Min, DevOps, AI/ML, Web) means the same thing in other words. I reject Sys P2's "second-tier fn", because the second tier is defined as a std function bound by a foreign declaration. spawn is generic over T and r and has compiler-checked spawn-site rules (E0650, E0651), so it is not a std function.
> - R: reject, as everyone does.
>
> Q2: I agree with all six. I also support the closed list (Web, AI/ML, Sys): `trace` and `ffi` are compiler-known namespaces, not handles, and `async` joins the list as a namespace of forms under P. DevOps's request that the gate read the list from compiler data is a tooling chore and not a vote item, but I support it. Then the list and the gate cannot drift apart.
>
> On AI/ML's trace.log question: §8.15.7 and the §4.4 "runtime writes are not operations" list already settle it. Trace output is a runtime write, not a side effect that rule 1 governs. Do not reopen it here. A separate ticket can do that if someone thinks the list is wrong.
>
> On DevOps's `handler Async { fn bogus(...) }` bug: yes, file a type:bug. Under P the Async case becomes E0545. The bug is general, though: any effect whose op table is empty must reject an unknown clause with UnknownHandlerOp. Test it with a user effect with no operations, not with Async.
>
> stable, ready to vote

#### Phase C — Silent vote

Each seat voted alone on the four questions.

| Question | Option | Systems | Web/Scripting | PLT | DevOps/Tooling | AI/ML | Minimalism | Result |
|---|---|---|---|---|---|---|---|---|
| V1 | P: `async.spawn` is a compiler-known concurrency form, not a handle op; `Async` has no operations and no handler | P | P | P | P | P | P | 6-0 |
| V2 | E0545 widened: an effect with no operations has no handler | E0545 | E0545 | E0545 | E0545 | E0545 | E0545 | 6-0 |
| V3 | No: `async.spawn` is a call form only, not a value | No | No | No | No | No | No | 6-0 |
| V4 | No change: the rule covers the handles of §4.3 effects; `trace` and `ffi` are not handles | No change | No change | No change | No change | No change | No change | 6-0 |

The AI-first review of the result passed on 5 of 5 checks.

- **Systems:**

> Sys seat, Phase C ballot.
>
> V1: P
> Reasoning: A sound Q needs three things: the wrapper must seal the spawn-site handlers into the job (PLT), it needs a join op for rule 3, and it adds new runtime panics. That makes Q a scheduler ABI that we would freeze in v1, and a handler could still not intercept `async.scope`. P makes spawn a direct runtime call with no closure wrap and no dispatch. P to Q later is additive, so we lose nothing by choosing P now.
> Concern: someone may later add Async ops without the seal condition and the join op. The decision record must list both as preconditions for any v2 op design.
>
> V2: E0545 widened
> Reasoning: one rule ("an effect with no operations has no handler") covers State and Async and any future leaf, so a second code adds nothing. The diagnostic text must name the effect the program wrote.
> Concern: an E0545 message or catalog entry that still says "State" would mislead the user on Async.
>
> V3: No
> Reasoning: E0650, E0651, the shared-cell freeze and the homed-handler capture all attach to a syntactic spawn site. If spawn is a value, a call through `f` hides that site from the checks, or makes them run on a fn value. A call-only form keeps the checks static and the codegen a direct call. This matches `async.scope` and `.await`, which are not values either.
> Concern: the parser or typecheck may accept `async.spawn` without call parens through some path, such as a pipe or partial application. The tests must cover each such path.
>
> V4: No change
> Reasoning: the rule's domain is the handles of §4.3 effects. `trace.log` has no row and is a listed runtime write. `ffi.scope` is a scope form that lowers to arena alloc and free. Neither one should ever pay for handler dispatch. Add one closed list of compiler-known forms that are not handle ops, so the gate's skip comes from a rule and not from a comment.
> Concern: a new compiler-known namespace call may be added later without being placed in either set (handle op or listed form). The gate should read the list from compiler data so such a call fails ci.

- **Web/Scripting:**

> Web seat, Phase C ballot.
>
> **V1: P**
> Reasoning: The call-site code is the same under every option, so the question is how much a JS or Python developer must learn. P adds one fact: "Async, like State, has no handler". A correct Q adds two ops, two opaque types, an `.await` that dispatches to a handler without showing it, and three new panics, all to support a mock that few people write. Also, P now plus Q later breaks no program, but the reverse order would break programs.
> Concern: users who expect `with handler Async` to give them a deterministic test scheduler (as Jest fake timers do) will hit E0545 and have nothing else to use. OPEN_QUESTIONS must record the v2 path, so the answer is "not yet", not "never".
>
> **V2: E0545 widened**
> Reasoning: One rule ("an effect with no operations has no handler") and one code are easier to look up than a special code for each effect. The message text must still name Async and say why: "`Async` has no operations to handle in v1; `async.spawn` is a core primitive (§4.13)", with help that says to delete the handler.
> Concern: a generic E0545 message that only says "leaf effect" would leave an Async user puzzled, so the text must be specific to each effect.
>
> **V3: No**
> Reasoning: Under P, spawn is a form in the same group as `async.scope` and `.await`, and neither of those is a value. A developer who writes `urls.map(async.spawn)` (the `Promise.all(urls.map(fetch))` habit) must get a clear error with a machine-applicable fix: `urls.map(fn(u) { async.spawn(fn() { fetch(u) }) })`, or the shape that fits. With "No" now, a later version can still allow spawn as a value without breaking any program.
> Concern: `.map(async.spawn)` is a common JS/Python idiom, so this error will be hit often. If the diagnostic lacks a good fix, it becomes a frequent Stack Overflow question.
>
> **V4: No change**
> Reasoning: The rule covers the handles of §4.3 effects. `trace` and `ffi` are not handles, and §8.15.7 already says so for trace. What users need is a closed list, in one place in the spec, of the compiler-known namespaces that are not handles, so nobody guesses `! Trace`. The gate should read that list from compiler data, not from a script comment.
> Concern: if the closed list is not written, readers will still infer the rule from a script header, and new namespaces will slip in without review.

- **PLT:**

> PLT seat, Phase C ballot.
>
> V1: P
> Reasoning: Q is not sound as written. `fn() -> Unit` hides the effects of the task, and a clause that calls `task()` skips each handler between the `with handler Async` and the spawn site. To be sound, Q needs a new rule that freezes the handlers in force at the spawn site. Also, v1 clauses cannot resume, so an Async handler can only run tasks inline, and an inline run hangs when tasks talk through a channel. P is the one sound v1 option. It is also forward-compatible: adding ops later breaks no program, because no `handler Async` exists in v1.
> Concern: the writer may state spawn as "special syntax" without its typing rule. The rule is that `f: fn() -> T ! r` gives `Handle[T]` and charges `Async + r` at the spawn site. Without it, an implementation can drop `r` from the row of the spawn site.
>
> V2: E0545 widened
> Reasoning: State and Async fail for one reason: the effect has no operations, so a handler has nothing to answer. One code for one reason. A code per effect does not scale and tells the user nothing more.
> Concern: the message must still name the effect and say why. For State, the reason is that nothing discharges it. For Async, the reason is that it has no ops in v1. One generic text could hide that difference.
>
> V3: No
> Reasoning: `async.spawn` is generic in `T` and polymorphic in the row `r`. As a value it would need a type like `fn(fn() -> T ! _) -> Handle[T] ! Async, _`. That type needs a type that is both generic and row-polymorphic, which v1 does not have. It would also put a second `_` slot into a type, which §4.15 forbids in v1. `async.scope` is not a value either. A user who wants a value writes `fn() { async.spawn(f) }` with a concrete `T`. "No" now can become "yes" later without breaking a program.
> Concern: the error code for `let f = async.spawn` must be stated, not left to fall into a generic error. My guess is the error that `async.scope` gives in that position, or E0505.
>
> V4: No change
> Reasoning: The rule covers the handles of §4.3 effects. `trace` and `ffi` are not handles (§8.15.7 already says so of `trace`). I support the one closed list of compiler-known namespaces that are not handles, as a statement of fact, not as a change to the rule. The gate should read that list from compiler data.
> Concern: someone may add a new compiler-known namespace later and leave it off the closed list. Then the gate skips it silently, which is exactly the hole this ticket found.

- **DevOps/Tooling:**

> DevOps seat, Phase C vote: P, E0545 widened, No, No change.
>
> V1: P
> - Reasoning: P keeps every failure a compile-time error, and Q replaces them with three or four runtime panics plus clause errors that name erased types the user never wrote. P also keeps v2 open: no v1 program can contain `handler Async`, so adding ops later breaks nothing. The gate's known-gap list becomes empty, and the stale-entry check enforces that.
> - Concern: users who read "swappable via handlers" will try to mock Async, so the E0545 note must say directly that v1 has no Async handler, or the error will read as a compiler bug.
>
> V2: E0545 widened
> - Reasoning: one code for one condition ("this effect has no operations, so it has no handler") keeps the catalog and `blink explain` simple. The message must name the effect. For Async it needs a note that `async.spawn` and `async.scope` are core primitives. The help must give a machine-applicable fix that deletes the `with handler` and keeps the body.
> - Concern: a widened code with a generic message would hide the Async case, so the writer must keep the Async-specific note.
>
> V3: No
> - Reasoning: spawn is special syntax with a typing rule at the spawn site. E0650, E0651, the freeze and the charge of `Async + r` all attach to that site, and a value form would move or lose them. `async.scope` is not a value either, so the group stays the same.
> - Concern: `let f = async.spawn` must not end in a bare "unknown member" or "UnresolvedMethod" error. The error must say that spawn is a call form only, and the help must suggest `fn(g) { async.spawn(g) }` as the wrapper.
>
> V4: No change
> - Reasoning: the rule covers the handles of §4.3 effects, and §8.15.7 already says `trace` is not a handle. The list of namespaces that are not handles (`trace`, `ffi`, and now `async`'s primitives) must live once in compiler data that both the spec text and the handle-op gate read, so the gate's skip is not a script comment.
> - Concern: if the list lives only in spec prose, a new compiler-known namespace can pass the gate without a check.
>
> Separate from the vote: the type:bug for UnknownHandlerOp being skipped on an effect with no ops (MVCE devops/b.bl) must also test a user-declared effect with no ops.

- **AI/ML:**

> AI/ML seat, Phase C ballot on async.spawn. I vote P, E0545 widened, No and No change.
>
> V1: P
> - Reasoning: A model writes the same call-site code under every option, so the real cost is what a model must learn to write a handler. Q needs 4+ runtime rules and opaque types, which a model must learn for a rare case, and a wrong handler fails at run time. Q also leaves `async.scope` outside the handler, so a mock covers only part of Async. P costs one fact ("Async, like State, has no handler"), and moving from P to Q later breaks no program.
> - Concern: the §4.13 text "swappable via handlers" may stay in the spec unchanged, so models trained on that text keep writing `handler Async` mocks and meet E0545 without knowing why.
>
> V2: E0545 widened
> - Reasoning: One rule ("an effect with no operations has no handler") covers State and Async, so a model learns one code, not a table that maps each leaf effect to a code. The help line can name `async.spawn` as a core primitive (§4.13) without a new code.
> - Concern: the widened message must name the effect and say "in v1". Without that, a user may read it as permanent and design around it.
>
> V3: No
> - Reasoning: A value of spawn would need a type that is generic and carries the closure's effects, with no `fn` type the language can write today. It would also take the spawn-site checks (E0650, E0651, the freeze) away from a fixed call site. Its sibling `async.scope` is already special syntax and is not a value, so "spawn only as a call" is the same rule for both and nothing new to learn. A model never needs `let f = async.spawn`, because `fn(g) { async.spawn(g) }` does the same job at a real spawn site.
> - Concern: the error for `let f = async.spawn` must give a help line with the closure form. Without it, the error reads like a bug.
>
> V4: No change
> - Reasoning: The rule covers handles of §4.3 effects, and §8.15.7 already says `trace` is not an effect handle and `trace.log` has no row. `ffi.scope` is a scope form. I still want the writer to add the closed list of compiler-known namespaces that are not handles (`trace`, `ffi`, plus `async`'s forms under P). This is a writer note, not a rule change, and it stops models from guessing `! Trace`.
> - Concern: without that closed list, the "why can't I mock trace.log" question stays answered only by a script header.

- **Minimalism:**

> Min seat, Phase C ballot.
>
> V1
> 1. Vote: P
> 2. Reasoning: A v1 handler cannot intercept a generic spawn, so declaring spawn as an op adds surface with no use. Q is a full scheduler-plugin design (two ops, opaque types, a freeze rule, new panics), not a fix to close one gate row. P keeps the decided rule exact. Moving from P to Q later breaks no program, but moving from Q to P would.
> 3. Concern: users who want deterministic concurrency tests have no tool in v1, and the "swappable via handlers" text in §4.13 must be corrected or readers will keep trying it.
>
> V2
> 1. Vote: E0545 widened
> 2. Reasoning: State and Async are rejected by one rule ("an effect with no operations has no handler"), and one rule gets one code. A sibling code adds a catalog row and something more for users and models to learn, for no extra precision.
> 3. Concern: the code's name StateNotHandleable must be renamed for the wider rule, or the message will read wrong for Async.
>
> V3
> 1. Vote: No
> 2. Reasoning: spawn is a form with checks at its own site (E0650, E0651, freeze, the row charge). A first-class `async.spawn` value would carry those checks to wherever the value is called, which is a new and unneeded feature. `async.scope` is not a value either. A user who wants to pass it around can write `fn(f) { async.spawn(f) }`, so nothing is lost.
> 3. Concern: the error for `let f = async.spawn` must give a clear help line (wrap it in a closure), not a vague "unresolved" error.
>
> V4
> 1. Vote: No change
> 2. Reasoning: the rule covers the handles of §4.3 effects, and §8.15.7 already says `trace` is not a handle. `ffi.scope` is a `with` form. A closed list of compiler-known namespaces that are not handles (`trace`, `ffi`, and `async` under P) is a writer clarification, not a rule change.
> 3. Concern: if the list stays only in prose and in a gate-script comment, it can drift from the compiler. The gate should read it from compiler data.

#### Phase D — Not triggered

All four questions had a 6-0 result in Phase C. There was no Phase D.

### Dissent

None. Every seat voted for the winning option on all four questions.

### Final Spec

**V1: `async.spawn` is a core primitive (§4.13).**

- `async.spawn` is not a handle op. It is a compiler-known concurrency form, in the group with `async.scope { ... }`, the postfix `.await` and `channel.new[T](buffer: N)`.
- `Async` stays a leaf effect with no operations (§4.3). The `! Async` row gates the forms, and no handler intercepts them.
- The typing rule: for `f: fn() -> T ! r`, `async.spawn(f)` has the type `Handle[T]` and charges `Async + r` at the spawn site. E0650, E0651, the shared-cell freeze and the homed handlers stay as they are.
- The rule *Every handle op is in a declaration* (§4.4) does not change. Spawn is not a handle op, so the rule says nothing about it.

```blink
fn fetch(u: Str) -> Int ! Net { u.len() }

fn count_one(u: Str) -> Int ! Async {
    async.scope {
        let h = async.spawn(fn() { fetch(u) })    // ERROR E0500: `Net` is not in the row
        h.await
    }
}

fn count_two(u: Str) -> Int ! Async, Net {
    async.scope {
        let h = async.spawn(fn() { fetch(u) })    // OK: `h` is a `Handle[Int]`; the spawn charges `Async + Net`
        h.await
    }
}
```

**V2: E0545 covers `Async` (§4.13, §4.16.1).**

- A `handler Async { ... }`, or a `with` that names `Async`, is E0545, as for `State`. E0545 now means "a built-in effect with no operations has no handler". A user-declared effect with no operations is a label (§4.16.5), and E0545 does not apply to it.
- A handler with clauses is E0545 too. E0545 takes the place of `UnknownHandlerOp` (E0549) for its clauses. Each handler gets one E0545.
- The name `StateNotHandleable` becomes `EffectNotHandleable`. The code stays E0545. The catalog keeps `StateNotHandleable` as a retired name.
- The message names the effect the program wrote. For `State`, the reason is that nothing discharges it. For `Async`, the reason is that it has no operations in v1, and a `note:` names `async.spawn` and `async.scope` as core primitives. The help says to delete the `with handler` and keep its body. The fix is machine-applicable.

```blink
fn main() {
    with handler Async {
        fn bogus(x: Int) -> Int { x }
    } {
        io.println("hi")
    }
}
```

```
error[EffectNotHandleable]: `Async` has no handler
 --> src/main.bl:2:10
  |
2 |     with handler Async {
  |          ^^^^^^^^^^^^^ `Async` has no operations in v1, so a handler has nothing to answer
  |
  = note: in v1, `async.spawn` and `async.scope` are core primitives (§4.13), not operations of `Async`
  = help: delete the `with handler Async { ... }` and keep its body
```

**V3: `async.spawn` is a call form only (§4.13).**

- `let f = async.spawn` and `urls.map(async.spawn)` are `UndefinedVariable` (E0506). The message says that `async.spawn` is a call form only. The help shows a closure that calls it. The fix is not machine-applicable.

```blink
fn fetch(u: Str) -> Int ! Net { u.len() }

fn fetch_all(urls: List[Str]) -> List[Int] ! Async, Net {
    async.scope {
        let f = async.spawn              // ERROR E0506: `async.spawn` is a call form only
        let hs = urls.map(async.spawn)   // ERROR E0506: `async.spawn` is a call form only
        hs.map(fn(h) { h.await })
    }
}

fn fetch_all_ok(urls: List[Str]) -> List[Int] ! Async, Net {
    async.scope {
        let hs = urls.map(fn(u) { async.spawn(fn() { fetch(u) }) })
        hs.map(fn(h) { h.await })
    }
}
```

**V4: no change to the rule; one closed list (§4.4).**

- The rule *Every handle op is in a declaration* covers the handles of §4.3 effects only.
- §4.4 *Compiler-known names that are not handles* is the one closed list of names that use the `name.member(...)` form but are not handles: `async`, `channel`, `trace`, `ffi` and `default`. Their forms are not handle ops, and no handler intercepts them. A read of one of them with no call is E0506 (`default` keeps E0544).

### Amendments

None.

### Implementation notes

- **The code for V3.** PLT asked that the code be stated. Today `let f = async.spawn`, `let f = async.scope`, `urls.map(async.spawn)`, `let f = channel.new`, `let s = ffi.scope` and `let f = trace.log` all give `UndefinedVariable` (E0506) with a "built-in namespace, not a value" help. The catalog already uses E0506 for a read of a handle with no call (§3c.4). So this record picks E0506, with one code for every name on the closed list. PLT's other guess, E0505 (`UnresolvedMethod`), is for a member that a call or a qualifier cannot find, not for a value read. The message and help for `async.spawn` are new: they say "call form only" and show the closure.
- **The help for `.map(async.spawn)`.** The compiler cannot know what the task must do, so the help writes `urls.map(fn(u) { async.spawn(fn() { ... }) })` with `...` for the body. That help does not parse, so it is not machine-applicable. The full repair, `urls.map(fn(u) { async.spawn(fn() { fetch(u) }) })`, is in the spec example.
- **Two inference defects today.** The spec examples are written as the spec says, not around these. (1) `[1, 2].map(fn(x) { async.spawn(fn() { x * 2 }) })` with `hs.map(fn(h) { h.await })` types the second map as `List[()]`; an annotation `fn(h: Handle[Int]) -> Int` works around it. (2) The same `hs` with `for h in hs { h.await }` is an internal compiler error (`NodeCarriesNoType` on the await). An annotation `let hs: List[Handle[Int]]` works around it.
- **`handler Async` with clauses passes today.** `with handler Async { fn bogus(x: Int) -> Int { x } } { ... }` passes `blink check`. A user effect with no operations and the same clause gives `UnknownHandlerOp`. Only the built-in `Async` skips the clause check. E0545 closes the gap.
- **The rename.** The catalog *Conventions* say that a published name is never renamed. The panel voted for a name that fits both effects. Blink is before 1.0, so the rename ships, and `StateNotHandleable` goes to *Retired Codes* with the code cell "—", because its code lives on under the new name.
- **The `async.sleep` examples.** Two loop examples in §2.11 called `async.sleep`. That is not a form on the closed list. They now call `time.sleep` (§3.2.3).
- **The Interface and World table (§4.3).** `Async` moved from *Interface effect* ("Only a handler implements it") to *World effect*, with `State`. The W0553 rule for `@ffi` rows does not change: its text names `DB`, `Crypto` and user effects, never `Async`.
- **A gate that reads compiler data.** DevOps asked in Phase B that the closed list live once in compiler data, and that the handle-op gate read it there, so that a new compiler-known name that is in neither set fails `task ci`. Web and PLT backed that request in Phase B. Sys and Minimalism repeated it in Phase C, and PLT and DevOps named the same risk of drift there. That is a tooling change. The spec holds the list; it does not say how the gate reads it.
- The gate's known-gap entry for `async.spawn` goes, and `spawn` leaves the compiler's list of `async` handle ops.
- A test must cover each path to `async.spawn` with no call (Sys): a `let`, an argument, a field value and a return value.

### Open cases and follow-ups

These were raised in the panel and not decided:

- **The v2 path (option Q).** A later version can give `Async` operations, so that a handler can run spawned tasks in a different way, for example in order in a test. The panel named four preconditions for any such design: (1) the handler seal at the spawn site: the wrapper must seal the handlers in force at the spawn site into the task before the op runs (PLT, Sys); (2) a join operation, which §4.4 rule 3 needs if the op makes the `Handle` (AI/ML, DevOps); (3) operations that can resume, because a clause that runs tasks in order hangs when two tasks talk through a channel (PLT); (4) the move of `async.scope` to a `Scoped` type (§4.7.2), so that a handler can see both spawn and join (Web, AI/ML). In v1 no program can hold a `handler Async`, so moving from P to Q breaks no program. OPEN_QUESTIONS.md records this path in *Part 3: DEFERRED*.
- **A binding named `async`.** `async` is not a handle now. The panel did not say whether a local named `async` hides the forms by lexical scope, as for `trace` (§8.15.7), or whether it is `EffectHandleShadowed` (E0710).
- **`channel.new` and the `Async` row.** The spec does not say whether `channel.new` needs `! Async`. The compiler accepts it in a fn with no row.
