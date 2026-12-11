[< All Decisions](../DECISIONS.md)

# E0701 for a Generic Value That Crosses an Arena — Design Rationale

### The gap

`E0701 ArenaTypeContainsCycle` refuses a value whose type holds itself when the value crosses a `with arena { }` boundary. For a value of an unbounded type parameter, the compiler judged the rule only in codegen, once for each instance. `blink check` did not run that judgment, so check passed and build failed with a user error and an internal error (exit 101). This broke §6.7 (check and build give the same verdict).

```blink
type Node { v: Int, next: Option[Node] }
fn keep[T](mk: fn() -> T) -> T {
    with arena { mk() }
}
fn main() {
    let n = keep(fn() { Node { v: 1, next: None } })
    io.println("{n.v}")
}
// before: blink check exit 0; blink build: E0701 at 3:18, then ice[UnverifiedIrAtPrint], exit 101
```

Questions: Is the rule judged in the generic body or on each instance? If in the body, what decides it? If on each instance, does E0701 join the §3.6 closed list beside E0810, and must `blink check` run it? Does the answer cover the other arena rules that look at a crossing value's type?

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds.

#### Phase A — Independent proposals

All six seats picked the same option (A: judged on each instance, in mono, which `blink check` runs; entry 2 on the §3.6 closed list). Two other options were listed only to be rejected by their authors: B, a compiler-known marker bound such as `T: Acyclic`, and C, refusing in the body any `T` that crosses an arena. Each proposal follows in full.

##### Systems

Phase A proposal from the systems seat (sys) follows.

**Probe evidence (gen1, today).** The capture path has the same gap. In `/tmp/claude-1000/s/261427676969/scratchpad/sys/cap.bl`, a generic body returns a closure from `with arena { fn() { x } }` with `x: T`, and main calls it with `T := Node`. `blink check` exits 0. `blink build` prints E0701 at 3:18, inside the generic body. So Q3 is a real case, not a guess.

**What the hardware sees**

E0701 is a codegen limit, not a type-system fact. At each arena exit, `cg_promote` builds one deep-copy walker per concrete type. Today a walker that meets its own type below itself is an invariant failure, so the compiler refuses the type graph first (`tc_tid_reaches_itself`). The fact "this type reaches itself" exists only once T is known. No bound on an unbounded T can carry it, short of a new auto-trait. So the rule cannot be decided once, in the body. The real choice is where the per-instance decision runs: in mono, which `blink check` runs, or in codegen, which only `build` runs. Today it runs only in codegen. That is the bug.

**Proposal A (my pick): E0701 is a per-instance rule, judged in mono, and codegen asserts it**

- **Q0:** per instance. **Q2:** yes. E0701 joins the §3.6 closed list as entry 2, beside E0810. It follows the same location shape: the error points at the first call that has no type parameter, with one note for each generic call on the path and one note at the body's arena line.
- The escape pass already sees each generic body once. Where a crossing value's type mentions a type parameter, it records one row: the arena-exit site and the crossing type, in terms of the type parameters. Mono substitutes each instance into these rows and runs the existing `tc_tid_reaches_itself`. `blink check` runs mono already (that is how E0810 reaches check, mono.bl:1668), so check and build give the same verdict again (§6.7.1).
- `ea_refuse_recursive_crossing` in `cg_promote` becomes a check that the compiler kept its own rule: if it fires, that is an ICE. This matches the bounds-are-proofs goal: a failure that first shows up in lowering is a compiler bug.
- **Q3:** the same rule and the same row table cover promoted-closure captures (cg_promote.bl:881). Each crossing value's type goes through one judgment, whether it is a returned value or a captured value. E0702d stays dormant; nothing changes for it.

```
type Node { v: Int, next: Option[Node] }
type Pair { a: Int, b: Int }

fn keep[T](mk: fn() -> T) -> T {
    with arena { mk() }            // note: `T` leaves the arena here, in `keep`
}

fn main() {
    let p = keep(fn() { Pair { a: 1, b: 2 } })      // ok
    let n = keep(fn() { Node { v: 1, next: None } }) // error[E0701] here, in check and build
    io.println("{p.a} {n.v}")
}
```

Non-generic code does not change: `with arena { Node { v: 1, next: None } }` is still E0701 at the block, from the body pass.

**Cost:**
- Compile time: one reachability query per (instance, crossing site). The query depends only on the tid, so cache it per tid. In practice it costs nothing, and check already pays for mono.
- Runtime: none. The emitted code does not change.
- Codegen: easier to predict. The per-type walker code has one fewer way to fail, and that failure becomes an assertion.

**Tradeoff:** the closed list grows from 1 entry to 2. That is honest. The list exists for facts a bound cannot state, and "this type reaches itself" is the clearest such fact we have.

**Rejected: decide it in the body**

- **A marker bound** (`T: Acyclic`, an auto-trait like Rust's `Send`/`Sized`). It would spread to every generic helper that touches an arena, and it would add an auto-trait system just to describe a walker limit. Rust pays this cost for `Send` because of thread safety. We would pay it for one codegen gap that may go away (Proposal B). Not zero-cost in language surface.
- **Refuse any T that crosses an arena** in a body. That kills generic arena helpers, which are the main way to make arenas reusable. Too much cost to correct code.
- **Accept T in the body and copy shallowly.** That reads freed memory. Never.

**Proposal B (follow-on, not required here): remove the cause**

E0701 exists because the per-type walker cannot handle recursion. With no cell on the loop, the value graph is a tree (decisions/clone-boxed-field-copy-on-bind.md), so a walker that recurses terminates. For a recursive type, emit the walker as a C function that loops along the tail field and recurses on the other fields. Then stack depth for `Option[Node]` chains stays constant, and the copy is O(n) with one allocation per node. That is the same cost as a hand-written list copy in C, and the same as Zig's arena-to-heap clone helpers. E0701 would then shrink to types where a cycle can really form through a cell. That is the recursive-type question, and it should stay a separate question. Proposal A is still correct after B: the closed-list entry stays, and fewer types trigger it.

**Cross-language note**

- **Rust:** a generic `fn keep<T>` that must deep-copy across a lifetime boundary needs `T: Clone`. That is a bound, because Rust users write `Clone` themselves. Blink makes the walker itself, so the compiler, not the user, holds the fact.
- **C++ templates:** judge everything per instance. Their weakness is error location, and §3.6's "first call with no type parameter, plus notes" shape already fixes that for us.
- **Go:** escape analysis plus GC, so this question never comes up.

**Votes I would take**

- **Q0:** per instance.
- **Q1:** not applicable.
- **Q2:** yes to both. E0701 joins the closed list, and check runs the judgment in mono. Codegen's copy of the check becomes an ICE assertion.
- **Q3:** yes. The same judgment and the same table cover every crossing value's type, including closure captures. I tested captures, and they show the same check/build gap today.


##### Web/Scripting

**Web/scripting seat: Phase A proposal**

**Proposal W1 (recommended): judge E0701 per instance, put it on the §3.6 closed list, and run it in `blink check`**

**Q0:** Keep the per-instance judgment. Do not judge it in the body.
**Q1:** Nothing applies, because the rule is not judged in the body.
**Q2:** Yes to both parts. E0701 for a crossing value whose type holds a type parameter becomes entry 2 on the §3.6 list. `blink check` runs it in the mono pass it already runs, the same way it reports E0810 today (src/mono.bl:1668). Codegen keeps `ea_refuse_recursive_crossing` only as a guard: if it fires on an instance that check passed, that is an ICE.
**Q3:** Yes. The same rule and the same location shape cover a promoted closure whose capture has a type that holds `T`. It also covers any later arena rule that reads the type of a crossing value. Each such rule gets its own entry on the list, so the list stays closed and explicit.

**Behavior.** The error points at the call the user wrote with concrete types, not into the library body. This is the §3.6 "Where a per-instance error points" shape.

```blink
// lib.bl
pub fn keep[T](mk: fn() -> T) -> T {
    with arena { mk() }                       // note: `T` crosses the arena boundary here
}

// main.bl
type Node { v: Int, next: Option[Node] }
type Point { x: Int, y: Int }

fn main() {
    let p = keep(fn() { Point { x: 1, y: 2 } })        // OK
    let s = keep(fn() { "hello" })                     // OK
    let n = keep(fn() { Node { v: 1, next: None } })   // error[ArenaTypeContainsCycle] E0701, here
    io.println("{p.x} {s} {n.v}")
}
```

`blink check main.bl` exits 1 and `blink build` exits 1, with the same text:

```
error[ArenaTypeContainsCycle]: a `Node` cannot leave `with arena`: it holds itself
  --> main.bl:9:13   keep(fn() { Node { ... } })
  note: `T = Node` in `keep`; the value crosses the arena boundary at lib.bl:2:5
  note: `Node` reaches `Node` through field `next: Option[Node]`
  help: build the `Node` outside the arena, or return a type with no cycle
```

The same applies to captures:

```blink
fn defer_print[T](x: T) -> fn() -> Void {
    with arena { fn() { io.println("{x}") } }   // promoted closure captures `x: T`
}
// defer_print(Node { ... })  ->  E0701 at that call, with a note at the capture
```

**Tradeoffs from a developer-experience view.**
- This keeps the most common pattern working: a generic arena helper such as `with_scratch[T]`, `keep[T]` or `per_request[T]`. Request-scoped helpers are exactly the code a web developer writes on day one. A rule judged in the body would have to reject those helpers for every `T`, including `Int` and `Str`, or make the author add a bound. Either way the helper is dead.
- The error lands in the user's own file, on the line where they chose `Node`. A Python or TypeScript developer reads "`Node` holds itself through `next`" and sees the fix. An error inside a library body they did not write would turn into a Stack Overflow question.
- It restores §6.7. Today `check` says OK and `build` then says "compiler bug". That is the worst result on this panel's scale, because the tool lies to the user. Editors and CI run `check`, so this rule must fire there.
- Cost: the closed list grows from 1 to 2 entries (3 if closures get their own row). I accept that. The list exists for facts a bound cannot state, and "this type has no cycle" is such a fact today.
- Cost: a library author cannot see from the signature that `keep` refuses cyclic types. The fix is docs and a note in the error, not a new bound. See W2.

**Proposal W2 (rejected by me, listed for the record): an `Acyclic` marker bound on `T`**

The idea: `fn keep[T: Acyclic](...)`, checked in the body, with the compiler deriving `Acyclic` for each type that has no cycle.

I reject it. Every generic function that touches an arena would need the bound. Every generic caller of that function would then need it too, so the bound spreads up the call chain (the same problem Rust has with `Send`). A newcomer would hit "missing bound `Acyclic`" before they ever write a cyclic type. That is ceremony for the 90% case, to serve the 1% case. It also freezes a codegen limit (see W3) into the type system, where it is hard to remove later.

**Proposal W3 (follow-up, not this ticket): shrink the error**

The real pain is that the strict E0701 rejects the shape web developers use most: trees such as JSON values, DOM nodes, ASTs and linked lists through `Option[Self]`. The recursive-type question (recursion through Option or a payload is a tree, so the copy stops) would make most W1 errors go away for real programs. W1 is the correct shape regardless of how big the rule is. W3 makes it rare. I ask the panel to give the recursive-type question priority after this ticket.

**Cross-language notes**
- **C++ templates:** errors per instance, with notes deep inside the library. This is the classic bad experience. W1 avoids it by pointing the primary location at the user's concrete call, as §3.6 already requires.
- **Zig comptime:** checks per instance, the same as W1. It is accepted because errors show the call chain.
- **Rust auto traits (`Send`):** this is W2. They are correct, but bound spreading is one of the most-asked Rust questions.
- **TypeScript and Kotlin:** no equivalent rule. Their users expect generic helpers to "just work" and errors to appear where they passed the bad value. W1 matches that expectation.

**Vote intent:** W1 for Q0, Q2 and Q3. Q1 is moot. W3 as a separate follow-up.


##### PLT

**PLT seat: Phase A proposal**

**Diagnosis**

E0701 is not a trait obligation. It is a property of the shape of a type: does the type graph of the concrete type reach itself? Under parametricity, an unbounded `T` carries no information about its shape. That means the body has nothing it can judge, short of adding a new bound. E0810 is exactly the same kind of rule. `Ptr[T]` accepts only some type arguments, and no bound states which. That is why E0810 is the one entry on the closed list. E0701 belongs on the list beside it, for the same reason.

The gap is the same for the shapes around the MVCE. I ran these at gen1:
- **`List[T]`:** `fn wrap[T](x: T) -> List[T] { with arena { [x] } }` with `T := Node`. Check gives exit 0. Build gives E0701 at the body, then an ICE.
- **Closure capture:** a promoted closure that captures an `x: T`, with `T := Node`. Check gives exit 0. Build gives E0701 at the closure literal in the body.

So one fix must cover the type of the crossing value, any type that holds `T`, and the types of closure captures.

**Proposal P1 (my recommendation): a per-instance rule on the closed list, judged in mono, so check runs it**

- **Q0:** judge it per instance, but only where the type of the crossing value holds a type parameter. A crossing value with no type parameter stays as it is today: E0701 from the escape pass, in the body, from both check and build.
- **Q2:**
  - **Closed list:** E0701 becomes entry 2 on the §3.6 closed list.
  - **Where the compiler judges it:** at monomorphization, which `blink check` already runs (E0810 proves that). It is no longer judged in `cg_promote`.
  - **Location:** the §3.6 shape. The primary location is the first call with concrete types. The error adds a note for each generic call between that call and the body, and a note at the body line where the value crosses (the `with arena` tail or the closure literal).
  - **Codegen:** the call in `cg_promote` becomes an assertion. If it ever fires, that is an ICE ("passes blink check"). This matches the bounds-are-proofs goal: a lowering failure after a green check is a compiler bug.
- **Q3:** yes. The entry covers every arena rule that reads the type of a crossing value: the tail value, any part of it that holds `T` (`List[T]`, `Option[T]`, a struct field), and each capture of a promoted closure. E0702d has no producer today. If a type ever produces E0702d, that rule takes the same entry, and the panel does not need to vote again.

```blink
type Node { v: Int, next: Option[Node] }
type Pair { a: Int, b: Int }

fn keep[T](mk: fn() -> T) -> T {
    with arena { mk() }                      // note: `T` crosses the arena boundary here
}
fn twice[T](mk: fn() -> T) -> T { keep(mk) } // note: required by `keep[T]`

fn main() {
    let p = keep(fn() { Pair { a: 1, b: 2 } })        // ok
    let n = twice(fn() { Node { v: 1, next: None } })
    // error[ArenaTypeContainsCycle] (E0701) here, at the `twice` call
    // blink check: exit 1   blink build: exit 1 (same verdict, §6.7)
}

fn local() -> Node {
    with arena { Node { v: 1, next: None } }  // E0701 in the body, as today (no type parameter)
}
```

A generic function with no instance gets no judgment. That is the rule the list already states.

**Soundness and composition.**
- **The rule is decidable and finite.** The compiler judges it once per instance, on a ground type graph. It is closed under substitution: if the instance type `List[Node]` is cyclic, the body line that `List[T]` crosses is the cause. The notes then lead the user from the call to the cause.
- **Check and build agree.** Both run mono, and that one change gives back §6.7.
- **It does not weaken the 6-0 "obligations solved at definition" rule.** The list grows by one entry of the same kind as E0810 (shape, not resolution), and the closed list stays closed.
- **Cost:** a generic body that passes check can still fail for a caller. The user sees it as a "template error", and the notes make that error readable. This cost is the same one E0810 already has.

**Proposal P2 (rejected, with reasons): judge it in the body with a structural `Acyclic` bound**

- **Q1:** the body would need a bound that says `T` is not cyclic. That means a built-in auto trait the compiler derives from the type graph.
- **Why I reject it, on PLT grounds:**
  - **The solver mode is wrong for this property.** Auto traits (Rust `Send`/`Sync`) are solved coinductively, and a recursive type gets the trait by assuming it. Acyclicity is the opposite property: it needs inductive (well-founded) solving, which is a second mode in the solver. One rule would not pay for that.
  - **The bound spreads.** Every generic function that sends a `T` through an arena, and every caller of such a function, would have to write `T: Acyclic`. `with arena { compute[T]() }` is a normal pattern, and it would carry noise for a codegen limit.
  - **The bound encodes the wrong property.** E0701 today is a walker limit, not a semantic invariant. `decisions/clone-boxed-field-copy-on-bind.md` argues the value graph is a tree, and the recursive-type work may narrow E0701 to cycles through cells. A trait in the public type language would freeze today's codegen limit into user signatures. If the rule then narrows, every bound becomes stale. A closed-list entry narrows or goes away with no change to user code.

**Option to reject the crossing of any unbounded `T`:** I reject this too. It is sound but kills valid code, because most `T` are acyclic.

**Cross-language note**

- **C++:** it judges such facts per instance and points deep in the template. P1 does the same, with the §3.6 note chain to fix the pointing.
- **Rust:** it reaches for an auto trait. That works for `Send` because `Send` is coinductive, and it does not fit acyclicity.
- **Koka and OCaml:** they keep this kind of fact out of the types and do the copy with a general traversal, so the question does not come up.
- **Haskell:** `deepseq` uses a typeclass (`NFData`). That is an opt-in bound, and it shows how much bound noise P2 would cost.

**Interaction with adjacent tickets**

- **Recursive types:** P1 is forward-compatible with it. If E0701 narrows to cycles through cells, the closed-list entry narrows with it. If the deep-copy walker ever stops on recursive types (a recursive copy function per type is enough on tree-shaped values), the entry and E0701 both go away, and no user signature changes.
- **The §3.6 example:** P1 also makes the bad §3.6 example ("E0701: cannot inspect type parameter") plainly wrong. The writer should fix it in the same change.

**Vote I would cast**

P1. Per instance, entry 2 on the closed list, judged in mono so that `blink check` runs it, with §3.6 pointing. The `cg_promote` call becomes an ICE assertion. The entry covers the tail value, any type that holds `T`, and the types of closure captures.

Probes: /tmp/claude-1000/s/261427676969/scratchpad/plt/a.bl (`List[T]`) and /tmp/claude-1000/s/261427676969/scratchpad/plt/b.bl (closure capture).


##### DevOps

**Devops/tooling seat: Phase A proposal (E0701 for a value of type T)**

**What I checked (gen1, probes in /tmp/claude-1000/s/261427676969/scratchpad/devops/)**

I extended the MVCE with a generic call in the middle (`main → wrap[T] → keep[T]`):
- `blink check` exits 0.
- `blink build` reports E0701 at `a.bl:3:18`, inside `keep`. It does not name the call in `main` or the call through `wrap`, so the location does not follow §3.6 *Where a per-instance error points*.
- `build` then also reports an ICE (UnverifiedIrAtPrint) whose note says "this source passes `blink check`". So the user gets one real error, one false ICE, and a note that says the compiler has a bug.

From my seat this is the worst result: check and build disagree, the location is wrong, and there is noise after the error. Any fix must close all three.

---

**Proposal A (my vote): judge E0701 per instance, add it to the §3.6 closed list, and make check run it**

**Q0 / Q2.** E0701 stays per instance. It joins E0810 on the §3.6 closed list. `blink check` runs the same per-instance judgment as build. Check already runs mono, and E0810 already comes from mono during check (src/mono.bl), so the hook is there. One judgment, called by both check and build: codegen must not ask the question a second time.

**Behavior.**

```
type Node { v: Int, next: Option[Node] }

fn keep[T](mk: fn() -> T) -> T {
    with arena { mk() }
}

fn wrap[T](mk: fn() -> T) -> T {
    keep(mk)
}

fn main() {
    let n = wrap(fn() { Node { v: 1, next: None } })   // E0701 points here
    let k = keep(fn() { 5 })                            // accepted: Int has no cycle
    io.println("{n.v} {k}")
}
```

`blink check` and `blink build` both print the same output and exit 1:

```
error[E0701]: arena type contains a cycle: `Node` leaves an arena as `T`
  --> a.bl:12:13          (the call to wrap in main)
  note: T = Node in `wrap`, at 8:5 (keep(mk))
  note: T = Node in `keep`; the value leaves the arena here, at 4:18
  note: `Node` holds itself through field `next: Option[Node]`
  help: build this value outside the `with arena { }` block
```

- The primary span is the first call that has no type parameter, as §3.6 says for E0810.
- The message names the concrete type and the type parameter it went through.
- The last note names the field that closes the cycle. The current message says only "holds a value of its own type", which makes the user search the type graph alone.

**LSP.** The diagnostic goes on the line in `main`. The notes become `relatedInformation` entries that point into `keep` and `wrap`. Because check computes it, the editor shows it on save. Today the editor shows nothing and the user sees the error only at build time. That is the bug class this ticket exists for.

**Error hygiene, part of this proposal.** A user error from the per-instance pass stops the pipeline before lowering. No ICE may follow it. Today's UnverifiedIrAtPrint after E0701 is a cascade. It tells the user "compiler bug" for a correct error, and that teaches users to ignore real ICE reports.

**Q3: the rule covers every arena rule that looks at the type of a value that crosses the boundary.**
- A promoted closure capture whose type holds itself is the same judgment, so it gets the same per-instance treatment and the same location shape.
- E0702d belongs with it if a type ever reports it.
- E0702a and the other non-type arena rules depend on syntax. They stay judged once, in the body.

**Gate.** Add a parity row: for each corpus file that has an expected error, the set of codes from check must equal the set from build. Then a future post-check rule fails CI and no user meets it first.

**Tradeoffs**
- Plus: one verdict, one location shape that users already learned from E0810, a fix the user can act on at the call site, and LSP sees it.
- Minus: the author of a library generic cannot see the error at the definition. A caller finds it. This is the cost of a post-mono error, and Rust pays it too. With strict E0701, `with arena { mk() }` over an unbounded T is a legal body with a partial domain, and the error text must make that clear. The note chain does that.
- Minus: the closed list grows from 1 to 2. The list is still closed and short, and each entry is a codegen limit, not a typing rule. That is a consistent criterion that a writer can state.

**Cross-language.** Rust reports post-mono errors (const-eval panics, some layout errors) at the instance with "note: the above error was encountered while instantiating". `cargo check` misses some of them, and users hate that gap. Blink's check runs mono, so it can avoid that gap, and it must. Go generics avoid such errors by design, but Go has no arena copy with type-directed walkers.

---

**Proposal B (listed, I vote no): judge in the body through a bound**

The compiler would add a marker bound, for example `T: Acyclic`, that it derives for each type. The body `with arena { mk() }` over an unbounded T then gets an error at the definition ("`T` may hold a cycle; add `T: Acyclic`"). A caller with `Node` gets the call-site bound error E0306.

- Good diagnostic surface: an error at the definition and at the call, and it fits "bounds are proofs".
- Why I vote no:
  - It adds a new trait to the user surface for a codegen limit.
  - the recursive-type work may relax E0701 (recursion through Option with no shared cell). The bound would then mean something different, or it would become dead weight that every generic arena helper must carry.
  - It also breaks every existing generic that crosses an arena with T.
  - The error a user sees ("add bound `Acyclic`") explains the cause less well than Proposal A's field note.

---

**Not acceptable: "do nothing"**

The current state breaks §6.7.1 in a user-visible way. Check passes, and build then reports a user error, a false ICE and a wrong location.

**Asks to the writer (not votes)**

- Fix the §3.6 example together with this ticket: the §3.6 example that uses E0701 for "cannot inspect type parameter" would contradict Proposal A.
- Update the E0701 `explain` text with a generic example and the note chain above.


##### AI/ML

Phase A proposal from the aiml seat (AI/ML: code generation accuracy, learnability, token cost):

**Recommendation: Proposal A. E0701 joins the §3.6 per-instance list, and `blink check` runs it**

**Behavior**

- E0701 for a value whose type comes from a type parameter is judged on each instance, during monomorphization. Today it is judged in codegen.
- `blink check` already runs mono, since it reports E0810 there. It now also reports E0701 there, so check and build give the same verdict (§6.7).
- The error uses the §3.6 per-instance shape, the same as E0810:
  - It points at the first call that has no type parameter.
  - It adds one note per generic call on the path.
  - It adds a note at the body line where the value crosses the arena.
- A body whose arena tail is a `T` stays legal. Instances whose type has no cycle compile. I checked this at gen1: `keep(fn() { 5 })` and `keep(fn() { "hi" })` run and print `5 hi`.
- The `ea_refuse_recursive_crossing` check in codegen stays only as a backstop. If it fires there after check passed, that is an ICE, as the bounds-are-proofs project wants.
- A non-generic crossing, where the type is known in the body, keeps today's E0701 from the escape pass. Nothing changes for it.

```blink
type Node { v: Int, next: Option[Node] }

fn keep[T](mk: fn() -> T) -> T {
    with arena { mk() }                          // note: T = Node crosses the arena here
}

fn main() {
    let a = keep(fn() { 42 })                    // accepted
    let s = keep(fn() { "hi" })                  // accepted
    let n = keep(fn() { Node { v: 1, next: None } })
    //      ^^^^ error[E0701] ArenaTypeContainsCycle: `Node` contains a cycle
    //           (Node.next -> Option[Node] -> Node);
    //           note: required by the `with arena` tail in `keep` (line 4)
    io.println("{a} {s} {n.v}")
}
```

`blink check` and `blink build` both exit 1 with this same diagnostic. Neither exits 0 or 101.

**Q3.** Yes, the same rule applies. A promoted closure's capture whose type comes from `T` gets the same per-instance E0701 at the same location. E0702d stays as it is, because it is about the kind of capture, not a cycle in a type. The list in §3.6 grows to two entries.

**Tradeoffs (AI/ML)**

- **Nothing new to learn.** It adds no bound, no trait and no syntax. An AI writes the generic arena helper the obvious way, as it would in any language, and it is correct for every acyclic `T`.
- **It is the only fix that keeps all the code that works today.** A body-level rule (Proposal B) either rejects that code or makes every author write a bound.
- **The AI can fix its own mistake from the error.** The error points at the call the AI wrote, names the type and the cycle path, and the note shows the arena line. The fix is local: build that value outside the arena, or break the cycle. This matches E0810, so the AI learns one shape for every per-instance error and uses it again.
- **Cost.** The §3.6 list goes from one entry to two, so the rule "every other rule is judged once, in the body" gets a second exception. A model that learned "generic bodies are fully checked at the definition" must now learn two named exceptions. Both are about what a type physically is (pointer target, cyclic layout), not about traits. That is a story the spec can tell in one line ("rules about a type's physical layout are judged per instance"), and a model can learn it from one line.
- **Cross-language.** C++ templates and Zig `comptime` judge everything per instance, and their error is famous for pointing deep inside the library. Rust judges at the definition, and needs marker bounds (`Send`, `Sized`, `'static`) to do so. A short closed per-instance list whose error points at the caller's call is the good half of each.

**Proposal B (rejected): judge in the body with a new marker bound**

Add a compiler-known trait, for example `Acyclic` (name only for illustration). A `T` may cross an arena only when `T: Acyclic`. Without that bound, the body gets E0701 at the arena line: "T may contain a cycle; add `T: Acyclic`".

```blink
fn keep[T: Acyclic](mk: fn() -> T) -> T { with arena { mk() } }
// then keep(fn() { Node { ... } }) -> bound error at the call
```

**Why I vote against it (AI/ML):**
- It adds a decision point to every generic helper that uses an arena.
- No training data has this bound, so an AI must learn it from the spec alone, and today it forgets the bound and fails at the definition.
- The bound spreads: every caller that is itself generic must carry `Acyclic` up its chain. Rust users know this cost well from `Send`/`'static`.
- Worst of all, its meaning would change if the recursive-type work lands (recursion through `Option` allowed when no shared cell is on the loop). The bound would then encode a codegen limit in user-visible syntax, so it would leak an implementation detail into the type system.

The bare form, "any `T` crossing an arena is E0701", breaks the working `5 hi` program above. I reject that outright.

**Proposal C (direction, not this ticket): make the limit go away**

If the recursive-type work is taken further, the walker copies through `Option`/payload recursion. The value graph is a tree unless a cell is on the loop, and a visited-map walk could handle cells. Then E0701 would fire for few or no types, and its per-instance entry could leave the §3.6 list again. Best for learnability, because there is no rule to learn, but it is a codegen and runtime-cost decision outside this gap. Proposal A must not block it. A's per-instance entry should say it judges "the type cannot be promoted", not "the type has a cycle", so that wording outlives a narrower cycle rule.

**Answers**

- **Q0:** Per instance.
- **Q1:** Not applicable. Judging in the body needs a bound, and I reject that (Proposal B).
- **Q2:** Yes to both. E0701 joins the §3.6 closed list beside E0810, and `blink check` runs the per-instance judgment in mono, as it already does for E0810. A firing of the codegen backstop after check passed is an ICE.
- **Q3:** Yes. Closure captures whose type comes from a type parameter follow the same rule, with the same location shape. E0702d does not change.
- **Side note on the §3.6 example:** the §3.6 example that uses E0701 for "cannot inspect type parameter" must get its own code. If it keeps E0701, a model learns two meanings for one code, which hurts self-correction directly.


##### Minimalism

**Minimalism (min): Phase A proposal**

**Position in one line**
Judge E0701 on each instance, at the point where the compiler already does that kind of work. Make it entry 2 on the §3.6 closed list. Add no bound, no trait and no syntax. Word the entry so that the recursive-type work can later shrink it, or delete it, and no other text has to change.

**Proposal M1 (my vote): E0701 joins the closed list, and mono judges it**

**Behavior**
- **Q0, where it is judged.** A crossing value whose type holds a type parameter is judged on each instance. A crossing value with a concrete type stays as it is today: the escape pass judges it once, in the body, and `blink check` reports it.
- **Q2, the list and `blink check`.** §3.6 gets entry 2. It says that a value which crosses an arena boundary has a type that arena promotion can copy (E0701, §5.2.1). Mono judges this entry, in the same place that judges E0810. `blink check` already runs mono (E0810 from `check` today, src/mono.bl:1668), so this adds no new pipeline stage. The codegen check in cg_promote becomes an ICE assert: an E0701 that codegen finds is a compiler bug. That matches the "bounds-are-proofs" goal.
- **Location.** It uses the shape §3.6 already fixes. The primary location is the first call with no type parameter in its type arguments. There is one note for each generic call in between, and one note at the line of the body.
- **Q3, the other arena rules.** Yes. The same entry covers a promoted closure capture whose type comes from `T`. That capture is the other path where a value of type `T` crosses the boundary, and it uses the same walker. E0702d stays off the list because no type reports it today. It gets an entry only when it gets a real trigger.

```blink
type Node { v: Int, next: Option[Node] }

fn keep[T](mk: fn() -> T) -> T {
    with arena { mk() }              // note: the arena boundary that `T` crosses
}

fn main() {
    let a = keep(fn() { 7 })         // ok: Int has no cycle
    let n = keep(fn() { Node { v: 1, next: None } })
    //      ^^^^ error[ArenaTypeContainsCycle] (E0701), in both `blink check` and `blink build`
    //           note: `T` is `Node` in `keep`, and line 4 promotes it out of the arena
    io.println("{a} {n.v}")
}
```

Non-generic code does not change:

```blink
fn main() {
    let n = with arena { Node { v: 1, next: None } }   // E0701 here, from `blink check`, as today
}
```

**Why this is the small answer**
- No new surface: no new syntax, no new trait, no new diagnostic code, and no new pipeline stage. It adds one line to a list that is already closed, and it moves one call from cg_promote to mono.
- It is honest about what the rule is. E0701 is a fact about how a type is laid out and copied, not a fact about its trait capabilities. A bound cannot state it. `Ptr[T]` (E0810) is on the list for the same reason. The list exists for exactly this kind of rule, so a second entry of the same kind is the system working as designed.
- It restores §6.7 (check and build give the same verdict) and does not weaken it.
- It does not prejudge the recursive-type question. If that ticket narrows E0701 to "a loop through a mutable shared container", the entry text does not change. If a recursive copy function per type removes E0701 completely, which a value tree permits, we delete the entry, and the list goes back to one item. The list stays something we can subtract from.

**Options I reject**

**R1: Judge it in the body by refusing any unbounded `T` that crosses an arena.** This is too strict. `keep(fn() { 7 })` would fail, and every generic arena helper would then need a copy for each concrete type. That costs users more than the bug this fixes.

**R2: Judge it in the body with a new marker bound such as `T: Acyclic` or `T: ArenaCopy`.** Q1 has no answer without this, because nothing in an unbounded body decides it, so R2 is the only real body-side option. I vote no. The objections:
- It adds a built-in trait to encode a codegen limit, which the recursive-type work already plans to shrink. A trait that only exists because of how codegen copies values today is the kind of addition the C++ committee makes and can never take back.
- The bound spreads. Every generic function that calls a function with the bound must write it too, along the whole chain up to `main`. Rust's `Send`/`Sync` are auto traits, so users seldom write them, but they still show up in every error message for async code. Swift's `Sendable` rollout cost the ecosystem years of annotations and warnings. Both of those guard real soundness. This would guard an implementation limit.
- Auto-deriving it, as Rust does, removes the need to write it but adds a new kind of trait to the language. That cost is larger still.

**R3: Do nothing, and keep the build-only error with the "passes check, compiler bug" note.** This breaks §6.7, and the note says so itself. "Do nothing" is a valid option only when nothing is broken. Here something is.

**Cross-language note**
Go has no arenas in the language and refuses this class of feature. C++ templates judge everything per instance, and their error messages are famous for it. M1 avoids that by keeping the list closed: two entries, both about layout, and neither about behavior. Zig judges all comptime facts per instance. That works for Zig because it has no promise that check and build agree, and Blink does have that promise. M1 keeps the promise by running the per-instance check in `check`.

**What M1 must deliver (impl ticket, not spec text)**
- Move the E0701 judgment for instances from cg_promote to mono. Leave an ICE assert in cg_promote.
- Tests:
  - `keep[Int]` is accepted.
  - `keep[Node]` gives E0701 at the concrete call, from both `blink check` and `blink build`, with the notes.
  - A capture of a `T` that is `Node` in a promoted closure gives E0701 in the same way.
  - A generic chain two calls deep gives the notes in order.
- The §3.6 example fix stays separate. It fixes the wrong code in the §3.6 parametricity example, and M1 makes that fix more important, because E0701 would then appear on the §3.6 list as itself.


#### Phase B — Debate

Skipped. After dedupe, only one option was proposed as a pick, with no variation in behavior.

#### Phase C — Final vote

Ballot: Q1, where E0701 is judged for a crossing value whose type holds a type parameter (A per instance / B marker bound / C refuse in the body). Q2, whether the Q1 answer covers every way a `T`-holding type crosses (the block value, `List[T]`, `Option[T]`, a field of type `T`, each capture of a promoted closure). Q3, whether `blink build` may print an internal error after a per-instance E0701.

Result: **Q1 A 6-0. Q2 Yes 6-0. Q3 No ICE 6-0.** Each vote follows in full.

##### Systems

**Q1: A**
1. Vote: A. Judge it per instance in mono, which `blink check` runs, and list it as entry 2 on the §3.6 closed list.
2. Reasoning: "Does this type reach itself?" depends on the concrete type, and nothing in the body can know it. The walker that needs the answer is also built per concrete type, so mono is the first place the fact exists. B adds a new kind of trait to the language just to describe one walker limit, and every generic arena helper would have to carry it. C refuses correct code such as `keep(fn() { 7 })`. A changes no emitted code, and caching the check per type makes its cost close to zero.
3. Concern: If mono and codegen use different tests for "crosses an arena", check and build can disagree again. Both must read one shared table of crossing sites, made by the escape pass. The codegen assert must then turn any miss into an ICE, never a silent shallow copy.

**Q2: Yes**
1. Vote: Yes.
2. Reasoning: Codegen copies the tail value, a `T` held in a container, and a closure capture with the same per-type walkers. Any path left out of the rule is a path where check passes and build fails, which is this bug again. I reproduced the capture case on gen1: `fn() { x }` with `x: T := Node` passes check and gets E0701 from build at the closure. One judgment over each crossing value's type covers all of these paths.
3. Concern: The rows the escape pass records must include types that hold `T` only indirectly, such as a struct field of type `Option[List[T]]`, not only a bare `T`.

**Q3: No ICE**
1. Vote: No ICE.
2. Reasoning: When the per-instance judgment finds a user error, the compiler must stop before lowering. If it goes on to lower a refused instance, the following ICE is noise that sends the user to look for a compiler bug that is not there. Today's output (E0701, then UnverifiedIrAtPrint, exit 101) is the problem this ticket fixes. Under the new rule, an ICE must mean only that codegen's assert fired.
3. Concern: Stopping at the first per-instance error can hide other independent E0701 sites. Mono should collect every per-instance error first, then stop before lowering.


##### Web/Scripting

**Q1. Vote: A** (judge it per instance in mono, which `blink check` runs; entry 2 on the §3.6 list)
Reasoning: A generic arena helper such as `keep[T]` or `with_scratch[T]` is a pattern people write on day one, and A is the only option that keeps it working for `Int`, `Str` and plain structs. The error lands on the line where the user picked `Node`, in their own file, so a JS or Python developer sees the fix without reading library code. B makes a bound spread up every caller, as Rust's `Send` does, and C makes the helper impossible to write.
Concern: a long generic call chain could give a wall of notes like C++ template errors, so the spec must keep the right to fold the chain.

**Q2. Vote: Yes**
Reasoning: Users do not care whether `T` leaves the arena as the tail value, inside a `List[T]`, or as a closure capture. To them it is one rule, "this value cannot leave the arena", and it should give one error with one location shape. If the paths were judged in different places, the same mistake would give different messages, and each difference would turn into a Stack Overflow question.
Concern: the capture path could point at the call but leave out the note at the closure, and the user then cannot see which capture is at fault.

**Q3. Vote: No ICE**
Reasoning: An ICE printed after a real user error tells the user "the compiler is broken" when the fault is in their own code. That is the same lie this ticket exists to remove. The output should be the E0701 alone with exit 1, the same in `check` and `build`, so CI and editors agree.
Concern: if lowering does not reliably stop on the mono error, a later bug could bring the extra ICE back, so a test must check for the E0701 alone and exit 1.


##### PLT

**Q1: A**
1. Vote: A, per instance in mono, entry 2 on the §3.6 closed list.
2. Reasoning: E0701 judges the shape of the type graph, not how a trait resolves. That is the same kind of rule as E0810, and parametricity gives the body no facts about an unbounded `T`. Option B needs a marker that the solver proves inductively, while Rust-style auto traits are proved coinductively. It would also put today's codegen limit into user signatures and spread to every caller. Option C is sound but rejects valid code, such as `keep(fn() { 7 })`.
3. Concern: generic bodies that pass check but fail for one caller become a common kind of error. The notes at each generic call must stay readable, and folding long chains must never drop the note at the body line.

**Q2: Yes**
1. Vote: Yes.
2. Reasoning: one typing rule must hold for every way a value crosses the arena boundary, or the rule does not compose. If the tail value, a type that holds `T` (`List[T]`, `Option[T]`, a field), and a closure capture each had their own rule, substituting `T` would give different verdicts for the same type. My probes show the same gap today for `List[T]` and for a closure that captures a `T`.
3. Concern: an implementation might check only the type of the tail value and miss what a closure captures. Each path needs its own test.

**Q3: No ICE**
1. Vote: No ICE.
2. Reasoning: once a user error from the per-instance check stops the build, the compiler has no valid program left to lower. An ICE after it tells the user two different things about the same cause, and the "passes blink check" note would be false. Under bounds-are-proofs, an ICE must mean only that the compiler has a bug.
3. Concern: when one build has several per-instance errors, the compiler must still stop before lowering. It must not try to lower the instances that passed beside the ones that failed.


##### DevOps

**Q1. Where E0701 is judged**
1. Vote: **A**, per instance, judged in mono (which `blink check` runs), as entry 2 on the §3.6 closed list.
2. Reasoning: This is the only option where check and build give the same verdict, where the error points at a call the user can change, and where the LSP shows it on save. It reuses the location shape that E0810 already taught users. B adds a trait to the user surface for a codegen limit. C rejects bodies that work, such as `keep(fn() { 7 })`, and its error message would tell the user something that is false.
3. Concern: The non-generic case (judged in the body) and the generic case (judged in mono) could split into two predicates with two different messages. Both must call one function and use one message template.

**Q2. Scope**
1. Vote: **Yes**.
2. Reasoning: A user does not know which path a value takes out of the arena: the tail value, a field of type `T`, `List[T]` or a closure capture. Each path must give the same code and the same location shape. If one path stayed in codegen, the check-passes-then-build-fails bug would come back on that path alone.
3. Concern: The capture path may not get a corpus test of its own and stay judged in codegen without anyone seeing it. Each path in the Q2 snippets needs a check-vs-build parity test.

**Q3. ICE after a per-instance E0701**
1. Vote: **No ICE**.
2. Reasoning: An ICE after a correct user error tells the user "compiler bug" when the bug is in their code. That teaches users to ignore real ICE reports, and the exit code changes from 1 to 101, so CI scripts read a user error as a crash. The per-instance pass must stop before lowering when it reports a user error.
3. Concern: Other per-instance or late user errors may cascade into ICEs in the same way. The rule should be general: lowering does not run after any user error, with a gate row that checks it.


##### AI/ML

**Q1. Vote: A (per instance, judged in mono, entry 2 on the §3.6 list)**
1. Vote: A
2. Reasoning: A needs nothing new from the author. There is no bound and no syntax, so the generic arena helper an AI writes first is already correct for every acyclic `T`. The error points at a call the author wrote, names the type, and has a note at the arena line, so a model can fix its own mistake in one step. It has the same shape as E0810, so one learned pattern covers both per-instance errors. B adds a marker bound that no training data has and that spreads up every generic caller chain. C rejects `keep(fn() { 7 })`, which works today.
3. Concern: With a second exception, the rule "a generic body is fully checked at the definition" gets weaker. If the spec does not give one clear reason for the list ("rules about a type's physical layout"), later entries can join one by one with no rule, and models will stop trusting the definition-time guarantee.

**Q2. Vote: Yes**
1. Vote: Yes
2. Reasoning: One rule with one location shape for every way a value crosses the arena (tail value, a type that holds `T`, closure captures) means one fact for a model to learn and one fix to apply. Splitting the paths across different phases would recreate the gap this ticket fixes: a closure capture would pass check and then fail at build. Inconsistent paths are exactly where models produce code that looks plausible but is wrong.
3. Concern: The closure-capture path could get a different note shape from the tail path in the implementation. Then the same error code would read two ways, and a model would see a less consistent fix pattern.

**Q3. Vote: No ICE**
1. Vote: No ICE
2. Reasoning: An ICE after a user error tells the reader (person or model) that the compiler itself is broken. A model then often tries to work around the compiler instead of fixing its own code. Output of E0701 alone with exit 1 gives one clean signal, and exit 1 against exit 101 is the bit an agent loop branches on. It also fulfils §6.7: check and build print the same thing.
3. Concern: If the per-instance judgment misses a path, the codegen check, now an assert, will still print an ICE. That ICE must stay a clear "compiler bug" message and must not be confused with the user E0701 that it once was.


##### Minimalism

**Q1. Vote: A** (per instance, judged in mono, which `blink check` runs; entry 2 on the §3.6 closed list)
- Reasoning: A adds the least. It is one line on a list that is already closed, and it moves one existing call from codegen into mono, which `check` already runs. It adds no trait, no bound and no syntax. B adds a built-in marker trait only to encode a limit in how codegen copies values, and that bound must then be written on every generic caller up to `main`. C would refuse `keep(fn() { 7 })`, so users would need a copy of each generic arena helper for each concrete type.
- Concern: Once the list has two entries, it is easier to argue for a third. Each new entry must be a fact about how a type is laid out or copied that a bound cannot state. It must never be about how a type behaves.

**Q2. Vote: Yes**
- Reasoning: One rule with one location shape is smaller than one rule per path. The tail value, a type that holds `T`, and a promoted closure capture all go through the same copy walker. If we split them, we keep two judgments of the same fact, and the two can disagree.
- Concern: A closure capture that holds `T` reaches the walker by a different route in the code. The impl ticket must have a test for it, or it will drift back to a codegen-only check.

**Q3. Vote: No ICE**
- Reasoning: A user error that comes with an ICE gives two verdicts for one fault. An AI or a human then chases the wrong one. If mono stops the build before lowering, no extra stop condition is needed: the error is printed alone and the exit code is 1. If an ICE still shows up after that, it is a real compiler bug and must be reported as one.
- Concern: Some other pass that runs between mono and the arena check could keep going past the E0701 and produce the ICE anyway. A test must check the exact output and exit code 1.


#### Phase D — Round 2

Not triggered (every question 6-0).

### Final Spec

```blink
type Node { v: Int, next: Option[Node] }

fn keep[T](mk: fn() -> T) -> T {
    with arena { mk() }
}

fn wrap[T](mk: fn() -> T) -> T {
    keep(mk)
}

fn main() {
    let k = keep(fn() { 7 })                                // ok
    let n = wrap(fn() { Node { v: 1, next: None } })        // E0701 here, from blink check and blink build, exit 1
}
```

- A crossing value whose type holds no type parameter: E0701 is judged once, in the body (no change).
- A crossing value whose type holds a type parameter: E0701 is judged on each instance. It is entry 2 on the §3.6 closed list (*Rules judged on each instance*), beside E0810.
- The rule covers the value of the block, a value whose type holds `T` (`List[T]`, `Option[T]`, a field of type `T`), and each capture of a closure that leaves the block.
- The error uses the §3.6 location shape: the first call with no type parameter, a note for each generic call, a note at the arena line in the body, and a note that names the field that closes the cycle. A fold of a long chain never drops the note at the body line.
- `blink check` runs the judgment, so check and build give the same verdict (§6.7). The compiler judges every instance, then stops before it makes code. No internal error follows; the exit code is 1.
- Entries on the closed list are facts about how a type is laid out or copied, which no bound states; never facts about what a type can do.
- Writer notes met: the entry says "a type that arena promotion can copy", so a later change to what counts as a cycle (relaxing recursion through `Option`) changes only §5.2.1. E0702d stays off the list until a type produces it.
- Spec text: §3.6 *Rules judged on each instance* and *A per-instance error stops the build* (sections/03_types.md); §5.2.1 *Promotion* and *Error codes* (sections/05_memory_compile_errors.md).
