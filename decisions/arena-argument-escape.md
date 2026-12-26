[< All Decisions](../DECISIONS.md)

# Arena Arguments — Design Rationale

Is a read-only argument to a parameter without `! Arena` an escape? The answer is no, and no other use of an arena value is an escape either. `with arena` and `! Arena` say only where memory may come from. They never refuse a program and never change a result. A block frees each value that it covers at its `}`, except the value of the block. If the compiler cannot show that nothing else keeps a value, it warns, and the garbage collector frees that value later.

The panel worked in two parts. The first part made an escape rule that judged each call by its signature. A reader who sat on no seat then found programs that this rule accepted and that read freed memory, and correct programs that it refused. The second part replaced the rule. The votes of the first part are kept below as history; *Last round* has the votes that hold.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds.

### First part: an escape rule by signature (replaced)

The panel got these facts: `n_of("x_{1}")` with a callee that only reads was E0700, while ten other programs that keep an arena value passed the check and read freed memory. The compiler has no fact that says that a callee keeps a parameter. `State` in a row and `mut` on a parameter are visible in the signature. The exempt list for `io.println` and `assert` was not in the spec.

#### Phase A — Independent proposals

- **Systems:** "§3.6 gives the basis: only a shared cell or a synchronized object can change through a second name. So a callee can keep an argument only in a place that it can reach. The caller can list those places from the call and the callee's row. No body is read."
- **Web/Scripting:** "One sentence for a JS developer: **a string crosses the edge of an arena as a copy; a list, map or set may cross only when nothing outside can keep it.**" … "A silent copy of a `List` would be observable (a later `push` would show in one copy only), so here we need an error."
- **PLT:** "**Principle.** A callee can keep an argument only in something that outlives the call and that it can reach. There are four such places: module state, a cell reached from another argument, a handler or channel, and the result. The caller sees each one in the signature or in the argument expressions. No callee body is read, so D2 stands: no region variables, no interprocedural flow."
- **DevOps:** "The present error fires on correct code, and its help is wrong there (`n_of("x_{1}")` is told to "remove `! Arena`", which is not in the program). An error that a user learns to route around protects nobody." … "No callee body is read. A private callee's inferred `State` does come from its body, but the compiler already infers that row, hover shows it, and it cannot cross a module: `pub` writes `State` (E0552). So a body edit can break callers only in its own module."
- **AI/ML:** "- **Q1: no.** A read is not an escape. An argument escapes only when the callee can reach a place that outlives the block. - **Q2:** the caller reads the argument types and the effective row. It never reads a body." … "**A4. `! Arena` is a checked promise.** In an `! Arena` body, the parameters count as arena values."
- **Minimalism:** "It needs a private exemption list to be usable, and that list is unsound too." … "**M3. `! Arena` means "my body is checked".** Inside an `! Arena` fn, each parameter counts as an arena value from outside, and so do the fn's own allocations. Storing either in module state, or in a cell of a non-`mut` parameter, is E0700 in that body."

#### Phase B — Debate highlights

- **Systems** (changed to a copy for plain values): "P1: `! Arena` on a reader removes the copy. That answers my cost objection."
- **Web/Scripting** (changed on the struct): "**R1: legal. I change.** `mix(Pair { items: keep, name: x })` is `f(keep, x)` with a wrapper, and `f(keep, x)` is legal under 1b."
- **PLT** (changed on the struct): "**R1: legal.** I change. Only a cell has identity, so only a cell *made in the block* can escape. `name` is copied and `keep` stays shared."
- **DevOps** (changed on which cell counts): "**R2. 2b.** Under 2a the error on `tally` says that `names: List[Str]` can keep `buckets: List[Int]`. That is false."
- **AI/ML** (dropped the copy for each handler): "I drop 5a. min's run shows that the copy changes a result, and my own rule refuses a copy that a program can see."
- **Minimalism** (changed on `! Arena`): "**R4. 4a pays. I change.** `overlap(words, stop)`, with `words` made in the block and `stop` older, is the normal arena program, and "build `words` before the block" removes the reason for the arena."

#### Phase C — Final vote

- **Q0: Change the rule at all?** (yes 6-0)
  - **Systems:** yes — The present rule refuses a read of a `Str` and accepts `! Arena, State` storage that reads freed memory. A check that fails in both directions gives cost and no safety.
  - **Web/Scripting:** yes — Today `n_of("x_{1}")` is an error, and that is the first line a JS or Python developer writes in a `with arena` block. The same rule accepts ten programs that print junk. A rule that is wrong in both directions teaches users to avoid the feature.
  - **PLT:** yes — The rule today is neither sound nor complete: it accepts `! Arena, State` storage and refuses `n_of("x_{1}")`. A marker effect says where a callee allocates, not what it does with a parameter.
  - **DevOps:** yes — The rule refuses `n_of("x_{1}")`, which is correct code, and accepts `! Arena, State`, which prints freed memory. Its help names a fix (remove `! Arena`) that does not apply to most programs that get the error.
  - **AI/ML:** yes — The rule refuses the first program that a model writes (`n_of("x_{1}")`) and accepts programs that print junk. An error on correct code teaches a model to work around the check.
  - **Minimalism:** yes — The present rule refuses pure reads and still passes programs that print freed memory. It costs on both sides, so "do nothing" is not justified.
- **Q1: The core: a call is E0700 only when an argument made in the block can go to an older place that the callee can reach. The caller reads the row, the arguments and the types, and never a body** (yes 6-0)
  - **Systems:** yes — A callee can store only in a place that it can reach, and the caller sees each such place in the row, the types and the arguments. The check is one pass per function and works with separate compilation. All arguments must be read together, or `mix` passes.
  - **Web/Scripting:** yes — The user can answer "can this call keep my list?" from the call and the row, with no look into a body. It uses three things that Blink already teaches: `State`, shared cells and fn values. One rule for std and user fns leaves no list of names to learn.
  - **PLT:** yes — A callee can store only in a place that it can reach, and the row, the arguments and the result type show each such place. This is a modular rule: it reads no body and needs no region variable, so D2 holds. Reading all arguments together closes the `mix` case.
  - **DevOps:** yes — Each fact is in a signature, a row or the call itself, so the error can name one place and no call chain. The incremental check needs no new dependency: a caller already depends on the callee's types and row. A body edit can break callers only through an inferred `State`, and only in the same module.
  - **AI/ML:** yes — Everything the caller needs is in the call, the types and the row, so a model can decide without reading a body. There is no exempt list to memorize. Reading all arguments together closes the one-struct case.
  - **Minimalism:** yes — It uses facts that a signature already shows: the row, the types and `mut`. It adds no annotation and no error code, and it deletes the private exemption list.
- **Q2: A plain value that goes to an older place (`kept.push("name_{i}")`). A: E0700. B: legal, and the older place holds a good copy** (B 6-0)
  - **Systems:** B — I began at A because of the hidden copy. The copy happens only where a store is possible, the same program without an arena makes that allocation too, and no program can observe it. `! Arena` on a reader removes it.
  - **Web/Scripting:** B — `kept.push("name_{i}")` is the most common line in an arena loop, and it has one possible meaning. §3.6 says that no program can see the copy of a plain value, so an error here only asks the user to write the copy by hand. The three forms must agree, and Q10 A already keeps `value-7` good. "Text crosses as a copy" takes one sentence to teach.
  - **PLT:** B — A plain value has no identity (§3.6), so no program can tell the copy from the original. A refusal would reject a program that has only one possible meaning. Direct stores must agree with calls, or moving a line into a fn changes the verdict.
  - **DevOps:** B — The repair that E0700 would print is to make the value the block's result and store it after the block. That is the same copy, written by hand. No program can observe the copy (§3.6), so the error is noise. One rule covers the call and both direct stores.
  - **AI/ML:** B — `out.push("name_{i}")` is the most common line in such a block, and it has one possible meaning. No program can observe the copy (§3.6), so an error here protects nothing that a user can see. One sentence teaches it: text crosses as a copy, collections need a check.
  - **Minimalism:** B — §3.6 says that no program can see the copy of a plain value, so an error here refuses a program with one possible meaning. B also removes the need for a special case at most reads of older collections. Calls and direct stores agree.
- **Q3: `mix(Pair { items: older_items, name: x })`, a struct with an older list and text of the block. A: legal, `name` is copied. B: E0700** (A 5-1, Systems dissent)
  - **Systems:** *(dissent)* B — `Pair` holds a cell, so it is not plain, and one test on the type decides. A needs a copy of one field and not of the next, tracked through each `let`. The writer can pass the two parts as two arguments.
  - **Web/Scripting:** A — `mix(Pair { items: older_items, name: x })` is `f(older_items, x)` with a wrapper, and that call is legal under Q2 B. To group two arguments in a struct is a normal refactor and must not make an error. A struct is a value, so nobody can see that `name` was copied.
  - **PLT:** A — Only a cell made in the block has an identity to lose, and `Pair` holds none. Its `name` can be copied and `items` stays the same shared list. Refusing it would contradict Q2 B for the same `Str`.
  - **DevOps:** A — `mix2(older_items, "x_{1}")` with two arguments is legal under Q2 B. Grouping them in a struct must not change the verdict, or a normal refactor breaks a program.
  - **AI/ML:** A — `mix2(older_items, "x_{1}")` is legal under Q2 B, so the same two values in one struct must be legal too. Grouping parameters in a struct is a routine edit and must not change the verdict. `olds.push(Pair { items: older_items, name: "x_{i}" })` is common code with the same shape.
  - **Minimalism:** A — The reason for Q2 B holds for a plain part too: nobody can see the copy. B needs an extra clause for a plain value that travels beside a cell.
- **Q4: Which older cell counts. A: each cell whose element type can hold memory. B: each cell whose element type can hold the argument or a part of it, at any depth** (B 4-2, Systems and PLT dissent; Phase D: B 6-0)
  - **Systems:** *(dissent)* A — A asks one question of the cell alone, which is cheap and predictable. B needs a search through two types, and it is safe only if no conversion between types shares memory.
  - **Web/Scripting:** B — Under A the message for `tally` must say that a list of names can keep a list of numbers, and a user knows that is false. An error that is plainly false costs trust in the true ones. B at any depth still refuses `add(older_people, xs)`.
  - **PLT:** *(dissent)* A — A callee can wrap or convert what it gets, so the sound question is whether the cell can hold memory at all. B is sound only while its list of types that hide a cell is complete, and `Iterator[Int]` shows how easy one is to miss. A fails on the safe side.
  - **DevOps:** B — Under A the message on `tally` would say that a `List[Str]` can keep a `List[Int]`, which is false. Under B the message can name the part that fits.
  - **AI/ML:** B — `tally(older_names, buckets)` with a number buffer is a normal arena program, and no element of `List[Str]` can hold any part of `buckets`. An error there names a danger that cannot happen, and a model cannot repair code from a false reason. A is sound too, and I can live with it.
  - **Minimalism:** B — After Q2 B the question is only which collection can keep a collection, and "can hold it or a part of it" is what the reader asks. A refuses `tally`, which is safe and normal in an arena.
- **Q5: Built-in methods without `mut self`, `==` and `assert_eq` on an older collection. A: legal, except where a user impl can reach an older cell. B: the core rule applies** (A 6-0)
  - **Systems:** A — Built-in methods have no Blink body that could alias, so their `mut self` is exact. A lookup in an older table is the common hot-path call, and it must not need a wrapper. The limit for a user `Eq` closes the one way that user code runs inside.
  - **Web/Scripting:** A — `xs == older_words` and `assert_eq(xs, older_words)` are plain reads that every test writes. The method tables already show `mut self`, so the user has the fact at hand. An error on `==` fails the 5-minute test.
  - **PLT:** A — A built-in method has no Blink body that could alias, so its `mut self` marker is exact, unlike `mut` on a user fn. The limit on the element type covers the one place where user code runs inside it. Without A, `xs == older_words` is an error on a pure read.
  - **DevOps:** A — The method tables show `mut self`, and a built-in method has no Blink body that could make an alias. `xs == older_words` and `assert_eq(xs, older_words)` are reads, and an error there would have no useful message.
  - **AI/ML:** A — `older_lists.contains(xs)` and `xs == older_words` are plain reads, and models write them without thought. The `mut self` marker in the method tables already gives the answer. The limit for a user `Eq` is needed for soundness.
  - **Minimalism:** A — I change from "no rule". The ballot's `xs == older_words` and `assert_eq(xs, older_words)` show the cost: the core rule would refuse plain comparison. The fact is already published in the method tables, so A reuses it.
- **Q6: `! Arena` on the callee. A: the body is checked, and the caller counts only `mut` parameters. B: the body is checked, and a store of a list in a `mut` parameter is E0700 there. C: no exemption at the call** (A 3, B 2, C 1; Phase D: A 5-1)
  - **Systems:** A — The marker becomes a promise that the compiler checks once, in the callee. Helpers that build lists of lists in the arena need `add_row`, and B refuses it. C gives a read-only helper of two lists no way out.
  - **Web/Scripting:** *(dissent)* C — After Q2 B and Q5 A, the exemption serves few calls, such as `overlap(xs, older_words)`. The user can write `xs.filter(fn(x) { older_words.contains(x) })` in the block. A and B give `! Arena` a second meaning, add a limit on direct calls, and spread the mark to callers outside a block. The exemption can come later and only accepts more programs.
  - **PLT:** A — This is assume-guarantee: the body is checked under the assumption that the caller uses. A `mut` parameter is the visible part of the contract, so the caller can judge it with no body. B forbids an arena helper that appends rows to a list of the block, which is a main use of an arena.
  - **DevOps:** A — It gives E0700 a repair in the callee, and a body that breaks the promise gets the error on its own line. B refuses `add_row` in its body, although that is a natural arena helper. C leaves moving `xs` out of the arena as the only repair.
  - **AI/ML:** *(dissent)* B — `! Arena` gets one meaning: the body is checked and the call is free. The error lands on the line that stores, and the caller has no second rule to learn. A helper such as `add_row` drops the marker, and the core rule then judges its calls. A is a close second.
  - **Minimalism:** *(dissent)* B — `overlap(words, older_stop)` is a normal arena program and needs a way out. B gives it with one check, in the body, and nothing more at the call. A adds a second rule at the call to gain only a store of a collection in a collection, because Q2 B already makes a plain store legal.
- **Q7: An effect operation with a handler outside the block. A: a copy of every argument. B: a plain argument is copied, a list is E0700 for a user effect, a built-in effect gives a copy. C: each operation of a user effect is E0700** (B 6-0)
  - **Systems:** B — A copy of a plain value cannot be observed. A copy of a list can: under A, adding `with arena` changes what the handler and the block see. C refuses `sink.put("x_{1}")` for no gain in safety.
  - **Web/Scripting:** B — To add `with arena` around working code must not change its answer, and A does that when a handler changes or keeps the list. B copies only where no program can see it, plus built-in operations, where only a user handler could see it. C refuses a user `log.write("x_{1}")`, a very common effect.
  - **PLT:** B — A copy of a plain value cannot be observed; a copy of a cell can, so A lets `with arena` change a result. C refuses the case that is always safe. The copy for built-in effects is an exception that I accept, because `process.run` needs it.
  - **DevOps:** B — Under A, `with arena` around working code changes what a handler sees later, with no message. An error at `collect.add(xs)` is something a tool can show. C refuses `sink.put("x_{1}")`, where the copy cannot be observed.
  - **AI/ML:** B — Adding `with arena` must not change what a program prints, and the measured handler that keeps `xs` shows that A does change it. Plain values and built-in operations stay legal, so `io.println` and `process.run` work with no exempt list. C refuses a copy that no one can observe.
  - **Minimalism:** B — I ran a handler that keeps `xs` before the caller pushes to it: it sees 2 elements, and under A it would see 1 inside an arena. An arena must not change a result. C refuses `sink.put("x_{1}")`, where the copy cannot be seen.
- **Q8: A fn literal written in the block. A: its body is checked where it stands. B: it counts by its captures** (A 6-0)
  - **Systems:** A — The body of the literal is in the function under check, so the check stays local and the error is on the line that stores. B refuses each callback that reads an older table.
  - **Web/Scripting:** A — `xs.map(fn(x) { labels.get(x) })` with an older `labels` is daily code in JS and Python, and B refuses it. The literal is text of the block, so the reader and the compiler see the same body. The error for a store lands on the line that the user must change.
  - **PLT:** A — The literal is text of the block, so checking its body is local and keeps D2. The clauses on its result and its parameters close the ways that an older cell can leave with no store of an arena value. B refuses `xs.map(fn(x) { x.len() + older.len() })`, a plain read.
  - **DevOps:** A — The error lands on the store that the user can change, and a literal that only reads an older list stays legal. B refuses `inner.map(...)` with an older lookup table, which is daily code. The clauses for the result and for a store into a parameter close r1 and r3.
  - **AI/ML:** A — The literal is text of the block, so the error can point at the line to change. A closure that only reads an older list is daily code, and B refuses it. A also covers both ways that an older cell can leave the literal.
  - **Minimalism:** A — The literal is text of the block, so to check it reads no callee body. B refuses a literal that only reads an older list, which is daily code. A covers the three holes that I ran: the result, the parameter, and a store through a parameter.
- **Q9: An older cell that arrives as a result. A: a store through it is E0700. B: not in this rule** (A 6-0)
  - **Systems:** A — Without it, `let mut g = all()` followed by `g.push(xs)` stores freed memory in module state with a clean check. The rule reads only the row, the types and the arguments.
  - **Web/Scripting:** A — `let mut g = all()` then `g.push(xs)` is an ordinary way to reach module state, and it prints junk without this rule. The error is at the store, where the user can see both names. With Q2 B, `push` of a string to such a list stays legal, so the common case has no error.
  - **PLT:** A — Without it, `all()` launders the origin of the cell and the core rule is unsound. The result rule reads only the callee's row, the arguments and the result type, like the rest.
  - **DevOps:** A — Without it the program stores in `groups` through `g` and the check stays clean. The error can show two places: the store, and the call that gave the older cell.
  - **AI/ML:** A — Without it, a getter call before the `push` gets past every other rule. The program looks harmless, so a model would write it and a clean check would confirm it.
  - **Minimalism:** A — Without it, one call that returns the older list goes around Q1. It is the same definition of "reaches an older cell", applied to results, not a new idea.
- **Q10: Memory that the callee makes itself. A: it stays valid while anything outside the block can reach it. B: no rule here** (A 6-0)
  - **Systems:** A — No argument rule can catch `keep(7)`, because no arena value is passed. A guarantee states the behavior and leaves a pure callee free to use the arena. With B, a clean check still permits a read of freed memory.
  - **Web/Scripting:** A — `keep(7)` passes no arena value, so the user has nothing to see and nothing to repair. Without this rule a clean `blink check` still allows junk, and §5.2 says that the compiler enforces the escape rule. The guarantee is one sentence and asks nothing of the user.
  - **PLT:** A — `keep(7)` has no arena argument, so no argument rule can stop it. A clean check that still permits a freed read would make the other nine answers worthless as a guarantee. The wording as a lifetime guarantee leaves the choice of memory to the compiler.
  - **DevOps:** A — With B, a program that passes every other rule here still prints junk, so a clean check would claim too much. The rule is a guarantee about behavior and needs no diagnostic.
  - **AI/ML:** A — The program passes no arena value, so no argument rule can stop the junk. The guarantee is one sentence and needs no edit in user code. A separate ticket leaves this rule promising a safety that it does not give.
  - **Minimalism:** A — `keep(7)` passes no arena value, so no argument rule can stop it, and Q1 without this leaves a green check on a program that prints junk. It is one sentence of behavior.

#### Phase D — Round 2

- **Q4: which older cell counts** (B 6-0)
  - **Systems:** B — Q10 A removes my soundness objection, and B accepts a normal arena program. The search is over two types, so it stays local and cheap.
  - **Web/Scripting:** B — `tally` is a normal arena program, and A must defend its error with a false reason. The way out through `! Arena` asks the user to change a signature to repair a call that was never wrong. Condition: `add(older_people, xs)` is E0700, and the spec shows it.
  - **PLT:** B — At any depth, and with the types that hide their contents counted as able to hold anything, B is as sound as A and refuses fewer safe programs. Condition: a new type whose type arguments do not show what it holds joins that list. `stash(older_its, buckets)` with `older_its: List[Iterator[Int]]` and `buckets: List[Int]` is E0700.
  - **DevOps:** B — An error that says a `List[Str]` can keep a `List[Int]` is false, and a user who sees one false reason stops reading the true ones. With the default above, B fails on the safe side too.
  - **AI/ML:** B — `tally(older_names, buckets)` is a normal arena program, and "a `List[Str]` can keep a `List[Int]`" is false. A model cannot repair code from a false reason.
  - **Minimalism:** B — "Can this collection keep that one" is the question the error must answer. A answers it falsely for `tally`, and then needs `! Arena` on a harmless callee.
- **Q6: `! Arena` on the callee** (A 5-1, Web/Scripting dissent)
  - **Systems:** A, then B, then C — The check is in the body, once, and `mut` shows the caller the only places left to judge. Appending rows to a list of the block is a main use of an arena.
  - **Web/Scripting:** *(dissent)* B, then A, then C — Under B, `! Arena` has one meaning at a call: the body was checked, so the call is free. A user who reads A sees a marked helper pass at one call and fail at the next. `add_row` keeps a simple path: without the mark, the core rule accepts `add_row(rows_of_block, 7)`. `fill` is legal under both.
  - **PLT:** A, then B, then C — A composes: a helper can use another `! Arena` helper and still store in a `mut` list of the block. B is sound but does not compose in this way. C gives a read-only helper of two lists no repair.
  - **DevOps:** A, then B, then C — A keeps both `overlap` and `add_row`, and each error is at the line or argument that causes it. B is close: it loses only a store of a collection in a collection. C leaves `overlap` with no repair in the helper.
  - **AI/ML:** A, then B, then C — A keeps both programs that a model will write: the read-only helper of two lists and the helper that fills a list of the block. C leaves the first with no repair in the helper.
  - **Minimalism:** A, then B, then C — I change from B. A costs one clause at the call, and that clause keeps nested building in the arena. B is smaller but refuses a safe, central program; C leaves a helper with two lists no repair.

Each seat made one condition for Q4 B: a type that does not show what it holds can hold anything.

#### Draft check

The six seats read the draft three times and looked for programs that it accepts and that read freed memory. Each hole that they found is closed in the rule, with the repair that a seat wrote. These points were voted yes or no:

- **A collection reaches each older cell that goes into it, also in a callee** (6-0). Systems: "Without it, `first.push(xs)` leaves freed memory in `older`."
- **A spawn in the block is E0700 when the `async.scope` that owns the task is outside** (6-0). Systems: "The task can outlive the block, so its captures can too."
- **A `mut` parameter of an `! Arena` fn counts only when the element type of the cell is not plain** (6-0). Systems: "A plain element is copied; "gets an older cell" must read "gets an argument that reaches an older cell"."
- **A clause of a handler written in the block is checked where it stands** (6-0). Web/Scripting: "The clause is block code."
- **One argument that holds an older list and a new one is E0700 at the call, also for an `! Arena` fn and for a fn literal** (6-0). Minimalism: "The body cannot see that two parts of one parameter have different ages."
- **A built-in operation that a user handler answers: a copy of its result (B), or E0700 at the call (A)** (B 6-0). AI/ML: "Under A, each helper that takes a new `List[Str]` and reads files is E0700 because of a mock that the program may not have."
- **What a literal or a clause in the block can return to the callee counts as an argument** (6-0). Minimalism: "None refuses a program that the panel decided is legal: `older_names.map(fn(x) { "{x}_{n}" })` stays legal under R1, because `map` does not declare `mut self`."
- **The `mut` case of `! Arena` ends when another older place reaches the cell** (6-0). DevOps: "It closes my program with `reg.get()`, and the error is at the store in the body."
- **An operation that a clause in the block answers gets the check of one mixed argument** (6-0). DevOps: "It closes my program with `collect.add([xs, older])`."
- **A literal that stores its parameter: the collection reaches the older cell** (6-0). DevOps: "The collection and the older cell are then the same case as in rule 6." Systems and PLT added the assignment to a binding, in the same words, in this last vote.
- **A `Handle` reaches each older cell of its result** (6-0). DevOps: "`.await` gives the same value each time, so a store through it is a store in the older cell."
- **A handler result that cannot be copied counts as an older place** (6-0). DevOps: "Where no copy exists, the error is the only safe answer."

#### Fresh reader

A reader who had seen nothing of the panel read the draft. It gave 7 programs that the draft accepts and that read freed memory, and 6 correct programs that the draft refuses. Two of them:

```blink
let mut calls = 0

fn total(xs: List[Str]) -> Int {
    calls = calls + 1
    xs.len()
}
// in the block: total(["a_{n}"]) was E0700, because `total` has `State`
```

```blink
fn keep(n: Int) {
    let xs = with arena { ["v-{n}"] }
    groups.push(xs)
}
// in the block of a caller: keep(7) was accepted, and `groups` read freed memory
```

So the panel met for one more round.

### Last round: the arena never changes a program

#### Proposals

- **Systems** (for the check by signature): "A list of ways out fails open: a missed item reads freed memory. Keep the judgment by signature, but count all that a callee can **get**"
- **Web/Scripting** (for no error): "Turn it around: safety must not depend on the verdict."
- **PLT** (for the check by signature): "The draft keeps two lists, and a hole is an entry in one only. Use **one set for each call**"
- **DevOps** (for the check by signature): "A list of the ways out cannot be sound: each missing item is an accepted program. Keep the signature check, but list the safe cases."
- **AI/ML** (for no error): "`with arena` and `! Arena` say where memory may come from. They never change which programs are legal or what a program prints. Memory that anything outside the block can still reach stays valid."
- **Minimalism** (for no error): "No list of the ways out will be complete. Each new feature adds a way, and one missing item reads freed memory."

#### Debate highlights

The debate had one measurement: 20000 blocks, each with 200 short lists, that keep nothing. Each number is one of three runs of the same C file, on a machine with other work on it.

| Other live data | freed at `}` | left to the collector | no arena |
|---|---|---|---|
| 20000 small lists | 0.80, 0.65, 0.59 s | 1.03, 0.94, 0.89 s | 1.05, 0.98, 0.94 s |
| 1000000 small lists | 1.34, 0.92, 0.89 s | 1.60, 1.66, 1.56 s | 1.79, 1.59, 1.54 s |

So the gain comes from the free at `}`, and that needs a proof that nothing got out.

- **PLT** (changed to no error, because of the `serve` program in §5.2.1): "`serve` changed it: R's judgment is worth the same as a proof for the early free, and as an error it refuses sound programs."
- **DevOps** (changed to no error): "So the fix for one call in a block breaks each plain caller of `log_all` or `total`. A tool cannot apply it."
- **Systems** (against no error): "So N does not remove the check; it changes a failed check from an error to a slower program, and a hole in the check still reads freed memory."
- **AI/ML** (in answer): "It moves it out of the language: a hole is then a compiler bug, and the fix changes no program's verdict."
- **Minimalism** (in answer): "But the compiler can say "not shown" for each doubtful case, and no correct program stops compiling."

#### Final vote

- **H0: What does the language do when a value made in the block can get out through a call, a store or a capture? N: legal, with no escape error. R: E0700 when the callee can get a new value and an older place for it; what is not known counts as both. M: the rule of before, with a repair for each hole. D: the draft, with a repair for each hole** (N 6-0; each seat ranked N, R, M, D)
  - **Systems:** N — "`serve` (plt) changed my vote: an arena for each request is a main use of arenas, R refuses it when the handler is a parameter, and no mark repairs it."
  - **Web/Scripting:** N — "`total(["a_{n}"])` is ordinary code, and a speed feature must not refuse it. "The arena never changes what a program prints" is a rule that a JS or Python developer learns in one sentence."
  - **PLT:** N — "Under N, safety follows from reachability and needs no list."
  - **DevOps:** N — "Under N a hole in the check is a compiler bug, and its repair changes no verdict in a user's CI."
  - **AI/ML:** N — "With N a model needs one sentence: the arena changes no verdict and frees nothing that something can still reach."
  - **Minimalism:** N — "N is one sentence of rule, and it needs no list of ways out. When the compiler cannot show that nothing got out, the program is slower and still right."
- **N1: Where is there a warning? A: at each call or store where a value can get out. B: one for each block, at the first such line. C: only at a store that is written in the block** (A 6-0, after A 4-2 with Systems and Minimalism for B)
  - **Systems:** A — "One run lists all lines to repair. As before, no warning means that the block frees at `}`."
  - **Web/Scripting:** A — "One run shows all that must change. No warning still means that the block frees at `}`."
  - **PLT:** A — "Each cause must go before the block is freed, so each cause is part of the answer."
  - **DevOps:** A — "One run gives all causes. A new cause in a block that already has one shows in a CI diff."
  - **AI/ML:** A — "One run gives all the lines to repair. A block with no warning still frees at `}`, so A also gives the answer that B gives."
  - **Minimalism:** A — "Each cause gets one warning at its line, and one run shows all of them."
- **N2: Does the spec fix the lines that get the warning? A: yes. B: no, the compiler warns when it cannot show that the block frees at `}`** (B 6-0)
  - **Systems:** B — "The promise that a systems programmer needs is one line: *no warning means that the block frees at `}`*. B can keep that promise."
  - **Web/Scripting:** B — "A warning at `total(xs)`, where only an `Int` changes, is noise, and noise teaches people to turn warnings off."
  - **PLT:** B — "The warning reports a failed proof, not a type error."
  - **DevOps:** B — "With B, a better check removes warnings, and a removed warning does not break a strict build. `check` and `build` must give the same warnings."
  - **AI/ML:** B — "The spec needs one duty: if the compiler cannot show that the block frees at `}`, it warns, and the warning names the line."
  - **Minimalism:** B — "Under A, the spec must keep the full signature check, only to place a warning. That is most of the text that N removes."
- **N3: Is the value of the block a copy that a program can see? A: yes, as before. B: no, it is the same value as with no arena, and E0701 and E0702 for it go** (B 6-0, after B 4-2 with Systems and DevOps for A)
  - **Systems:** B — "It needs no new proof, H0 has no exception, and E0701 and E0702 for the result go."
  - **Web/Scripting:** B — "`[a, a]` that gives `2 1` with the arena and `2 2` without is a silent wrong answer that a JS or Python developer cannot explain."
  - **PLT:** B — "The main sentence of N then has no exception. A gives a wrong answer with no message in all three programs, and E0701 and E0702 exist only for its copy."
  - **DevOps:** B — "An editor action that adds or removes `with arena` is then safe, and E0701 and E0702 for the result go."
  - **AI/ML:** B — "A model can predict the output from the block alone, with no exception to learn."
  - **Minimalism:** B — "`with arena` then never changes what a program prints, and the rule has no exception."
- **N4: When does the spec text land? A: now. B: when the speed of the release collector is known** (A 6-0)
  - **Systems:** A — "When values that can get out are in the GC heap, no pointer into a chunk stays, so the collector setting does not block the text."
  - **Web/Scripting:** A — "The spec may lead the compiler, and the open work goes on the implement ticket."
  - **PLT:** A — "The meaning of the text does not depend on a speed number."
  - **DevOps:** A — "The number then blocks only the form that leaves chunks to the collector."
  - **AI/ML:** A — "The speed number and the true row block the free at `}`, not the verdicts."
  - **Minimalism:** A — "The speed number belongs to the implement ticket."

Two more questions had an object only if R won. A log helper with a user effect: E0700 (Systems, PLT, AI/ML) or legal (Web/Scripting, DevOps, Minimalism), 3-3. Which use of a module-level `let` adds `State`: a use that lets a shared cell out, 5-1 (AI/ML for each read). The second one is an input for the separate work on §4.16.3.

#### Last points: what the block covers

A reader who sat on no seat then found two questions that the text did not answer: does the promise "no warning" cover a function that the block calls, and does it cover a function literal that is written in the block? The seats answered them after a measurement of the form that keeps a value with a warning in the garbage-collected heap. No seat changed a vote of H0 or N1 to N4 because of the measurement (6-0).

- **What does the promise cover?** What the text of the block makes, and what an `! Arena` function called in that text makes. A function without `! Arena` is outside it and gives no warning (6-0).
- **K1: Is the body of a function literal covered, when it runs during the block? A: yes, in the innermost block around the literal. B: no** (A 6-0, after A 4-2 with DevOps and Minimalism for B)
  - **Systems:** A — ""what the text of the block makes" is a rule that a reader can check by eye."
  - **Web/Scripting:** A — "One rule is easy to learn: the text between the braces is the block."
  - **PLT:** A — "With B, "no warning" is false for the most common way to make many values in a block."
  - **DevOps:** A — "That is a limit of one compiler, not a rule that a user can see in the source."
  - **AI/ML:** A — "With B, a `for` loop is covered and the same work in `map` is not, and a model must learn that difference."
  - **Minimalism:** A — "The place of the text decides, and a user can see it."
- **K2: The same, when the body can run after the `}`. A: a warning is due. B: none** (A 6-0, after 3-3 with PLT, DevOps and Minimalism for B)
  - **Systems:** A — "But "can run after the `}`" is a result of analysis, not something that the source shows."
  - **Web/Scripting:** A — "the user wrote `build(7)` in the block, and no arena will free its list. Silence tells the user the opposite."
  - **PLT:** A — "the compiler must be silent exactly where it knows that the memory stays."
  - **DevOps:** A — "If K1 is A, an exception for bodies that can run later makes silence mean two things."
  - **AI/ML:** A — "Its list is not freed at the `}`, so silence is false."
  - **Minimalism:** A — "It is silent in the one case where the memory certainly stays after the `}`."
- **K3: `main` or a test block calls an `! Arena` function with no block. A: E0500. B: accepted** (B 5-1, Systems dissent; before it, B 4-2 with Systems and Web/Scripting for A)
  - **Systems:** *(dissent)* A — "`Arena` has nothing there: no arena, and no `}` that frees one. If the call in `main` needs no error because the result is the same, then `helper` needs none for the same reason, and `! Arena` means nothing."
  - **Web/Scripting:** B — ""`main` and tests can call anything" is one rule with no new exception, and the forgotten arena costs only speed."
  - **PLT:** B — "E0500 at a root would be a special case in the row rule that protects no result."
  - **DevOps:** B — "a forgotten one is not a fault in the program."
  - **AI/ML:** B — "`main` and a test block hold each built-in effect. A model learns that once, and A needs an exception for one effect."
  - **Minimalism:** B — "with no block there is no `}`, no early free and no wrong result."

All six seats have one concern about K1: `items.map(fn(i) { "{i}_x" })` is ordinary code, and `--strict` makes its warning an error. Systems: "It must handle closures that built-in methods call before the arena ships."

#### Second reading: six more programs

The same reader checked the changed text and found six programs where two compilers could both follow it and differ in an error or in a warning that is due. No answer changes the output or the memory safety of a program. Four answers were 6-0 at once:

- A value that the block stores and that is also the value of the block gives no warning at that block. With a block around it, the outer block owes the warning (6-0).
- A `mut` parameter gives no warning in the body for the arena of the caller. In a `with arena` block of the function itself, the warning is in the body (6-0).
- After an `! Arena` function returned, a closure that it made is judged by its own row. A closure that `main` made before the block is judged by its own row too (6-0).
- The result of `collect()`, `Bytes.new(n)` and `Map()` is covered. The result of an effect operation is not. A list, map or set that a program sends on a channel gives no warning, because the channel gets a copy (6-0).

The others needed a vote with a dissent or a second round:

- **A literal in a block calls an `! Arena` function. Does the block take `Arena` out of the row of the literal? A: yes. B: no, a closure is charged at its call** (B 5-1, AI/ML dissent)
  - **Systems:** B — "The block ends the need for the calls that run in it, not for the row of a value."
  - **Web/Scripting:** B — "`with arena` should not be the one block that edits the row of a literal."
  - **PLT:** B — "Writing it in the block calls nothing, so the block has nothing to end"
  - **DevOps:** B — "The block refuses nothing new: with no block, the same literal is an error too."
  - **AI/ML:** *(dissent)* A — "B makes an arena refuse a program for a marker that selects no handler."
  - **Minimalism:** B — "Legal would need a special rule for `Arena`."
- **A task that makes only a `Str` after the `}`. A: a warning is due. B: none** (A 5-1, DevOps dissent)
  - **Systems:** A — "an exception for `Str` would hide a task that makes a million strings."
  - **Web/Scripting:** A — "The arena gives such a task nothing, and the warning says so."
  - **PLT:** A — "If the panel wants B here, it must open K2 again, because one rule cannot give both."
  - **DevOps:** *(dissent)* B — "With A, almost each `async.spawn` in a block fails under `--strict`, and the user has nothing useful to repair."
  - **AI/ML:** A — "That is K2 with a `Str` in place of a list."
  - **Minimalism:** A — "A rule that excuses the `Str` needs a second line between temporary values, by type."
- **Is a channel that the block makes covered? X: yes. Y: no** (Y 6-0, after 3-3 with Web/Scripting, PLT and AI/ML for X)
  - **Systems:** Y — "A channel is a lock, two condition variables and a buffer that tasks share."
  - **Web/Scripting:** Y — "An arena is for the data that a block makes in bulk: strings, lists, maps."
  - **PLT:** Y — "A channel exists so that other tasks can reach it, so its life does not follow the braces."
  - **DevOps:** Y — "a warning at each capture by a longer task gives the user nothing useful to repair."
  - **AI/ML:** Y — "§4.13 copies the list at `send`, so that reason is false."
  - **Minimalism:** Y — "X mostly warns where the program does what a channel is for, and the user has nothing to repair."
- **A literal in the body of an `! Arena` function, called while that function runs. A: covered. B: its own row decides** (A 6-0)
  - **Systems:** A — "The body of `run` is covered text while `run` runs, and a literal in it is part of that text."
  - **Web/Scripting:** A — "A user who moves the text of a block into an `! Arena` function must get the same promise"
  - **PLT:** A — "`run` declares `! Arena` for what its body makes while it runs, and the body includes its literals."
  - **DevOps:** A — "The line `items.map(fn(i) { "{i}_x" })` must mean the same in a block and in an `! Arena` function"
  - **AI/ML:** A — "moving work to such a helper is what the section teaches."
  - **Minimalism:** A — "B would change the answer when a user moves `items.map(fn(i) { "{i}_x" })` from a block to an `! Arena` function."

#### One rule for the warning

After three readings, each finding came from two sentences on one subject. The seats then voted on how much of the warning the text fixes:

- **Does the text state the warning once, and drop each sentence that promises or excludes a warning for one form?** (Yes 5-1, DevOps dissent)
  - **Systems:** Yes — "One general rule decides each form, so a sentence for one form can only repeat the rule or contradict it."
  - **Web/Scripting:** Yes — "A developer needs one rule and a few examples, not a list of cases."
  - **PLT:** Yes — "Two sentences on one subject can disagree, and the three readers found exactly that."
  - **DevOps:** *(dissent)* No, with one form — "it is the repair that W0711 tells the user to make. If a compiler may warn there too, a user with `--strict` can follow the help and still have an error"
  - **AI/ML:** Yes — "Each sentence about one form costs tokens and can disagree with the general one, as the three readers found."
  - **Minimalism:** Yes — "Each of those sentences answers a question about a hint, not about what a program does."
- **Does "no warning means that each covered value is freed at the `}`" stay as a promise?** (Stay 5-1, Minimalism dissent)
  - **Systems:** Stay — "If silence proves nothing, the block can fail to free with no message, and the user finds it only with a memory profile."
  - **Web/Scripting:** Stay — "If silence promises nothing, a user must measure memory to know"
  - **PLT:** Stay — "With Go, a compiler that never frees and never warns follows the spec, and then `with arena` promises nothing."
  - **DevOps:** Stay — "The compiler may warn too often, but it may not be silent when a covered value is kept."
  - **AI/ML:** Stay — "The promise gives a meaning to silence."
  - **Minimalism:** *(dissent)* Go — "To keep the promise, the text must define "covered" for each form, and that definition is where the findings came from."

DevOps added: "If the panel reads the sentence above as part of the one general statement, count my vote as Yes." The sentence is "the value of the block gives no warning", and it is part of the general statement. The text now has one definition of "covered" and one promise. The results above on single forms follow from these two.

A last reading found three programs that the definition did not decide. No answer changes the output or the memory safety of a program:

- **Is a closure a covered value? A: only when it captures something. B: each one** (A 6-0)
  - **Systems:** A — "A literal that captures nothing needs no memory: it can be a constant pointer to code, so there is nothing to free and nothing to warn about."
  - **Web/Scripting:** A — "`fn() { 1 }` holds nothing that the block made, so a warning would name nothing that the user can fix."
  - **PLT:** A — "A literal that captures nothing is a constant, as `"done"` is"
  - **DevOps:** A — "A read of module state is not a capture; the text must say so."
  - **AI/ML:** A — "With B, `hooks.push(fn() { 1 })` gets a warning (an error under `--strict`) and a model has nothing useful to repair."
  - **Minimalism:** A — "A literal that captures nothing holds nothing to free, the same as `"done"`."
- **Is the result of an operation covered when its handler is written in the block? A: no, as for each handler. B: yes** (A 6-0)
  - **Systems:** A — "With B, one call would be judged by where its handler is written, which the caller cannot see in general."
  - **Web/Scripting:** A — "The user calls `src.rows()`, and that line looks the same for a handler written here or in another file."
  - **PLT:** A — "One rule for each handler is better than a second one for a handler that is near."
  - **DevOps:** A — "With B, a move of the handler out of the block changes the coverage of line 5."
  - **AI/ML:** A — "One rule for each operation, wherever its handler is written, is shorter than a rule that depends on the place of the handler."
  - **Minimalism:** A — "With B the answer at `src.rows()` would depend on where the handler is written."
- **Which row decides that a call is covered? A: the row at the declaration of the function whose body runs. B: the row at the call** (B 6-0, after 3-3 with Systems, DevOps and AI/ML for A)
  - **Systems:** B — "With A, the answer at `groups.push(f())` depends on which body runs, and the types do not show it. With B, one lookup of the row at the call decides, the same row that E0500 reads."
  - **Web/Scripting:** B — "The promise is for the person who reads the block, and that person sees `f: fn() -> List[Str] ! Arena`, not the body."
  - **PLT:** B — "A row variable that stands for `Arena` in the E0500 check and not in the coverage check would need two meanings."
  - **DevOps:** B — "The row at the call is in the types, and hover can show it."
  - **AI/ML:** B — "With A the answer at `groups.push(f())` depends on a body that the types do not show, so silence there means "freed" or "never covered", and a model cannot tell which."
  - **Minimalism:** B — "with B, a reader decides from the types on the line, by the test that E0500 uses."

The first round on the row was 3-3, with Systems, DevOps and AI/ML for A. The reasons for A were:

- **Systems:** "The body that runs makes the memory, so its own declaration decides."
- **DevOps:** "The author of a body decides if it takes memory from the arena, and the row at its declaration is where he says so."
- **AI/ML:** "With B, a call of `lens` with another argument changes who owns the list that `lens` makes, though its body is the same."

All three then changed to B, each for the reason in the list above: the types at the line show the row of the call, and they do not show which body runs. Systems added: "My main reason for A was safety: a caller must not give its arena to a body that did not ask for it. B does not ask for that." Each seat wrote that it can accept the other answer. Both give the same output and the same memory safety.

The seats also said 6-0 that a row that nobody wrote counts, if A wins. With B this question falls away: the row of the call decides.

All six seats have one concern about the row at the call. Minimalism: "so a `! _` helper with an `! Arena` callback warns also when its result stays in the block." That holds until the compiler can free such a list at the `}`. The message must name the callback as the cause.

A later finding that changes only whether a warning is due does not hold this text. It goes to a follow-up spec ticket.

#### What this costs

- **Speed is not promised for each block.** A value with a warning gives no speed gain, and a block that works only through functions without `! Arena` gains nothing with no warning. A small edit can move a value from the first kind to the second. For a value with a warning, the warning makes this visible.
- **Measured cost of values with a warning.** Extra instructions against a block that frees all of its values, for many small blocks (an emulation of the chosen form, not a built compiler): 0 to 1 % when 1 of 200 values has a warning, 4 to 5 % when 10 % do, 15 % when all do. With 1000000 other live records: 2 to 4 %, 18 to 20 %, and 34 to 35 %. The last number is about the cost of no arena.
- **Breaking change.** The value of the block was a copy that a program could see. It is now the same value as with no arena, so a program that is legal today can print something else. This program prints `1 2` before the change and `2 2` after it:

```blink
fn main() {
    let n = 7
    let older = ["a"]
    let r = with arena { [older, ["t_{n}"]] }
    let mut x = r.get(0).unwrap()
    x.push("b")
    io.println("{older.len()} {r.get(0).unwrap().len()}")
}
```

#### Concerns that the seats gave

- **Systems:** "a user can write `with arena`, get the speed of plain code, and see only a warning."
- **PLT:** "a hole in the proof still reads freed memory under N, so the first compiler must prove little and free little."
- **DevOps:** "a compiler fix that makes the proof stricter adds warnings, which can break a strict build after an upgrade."
- **AI/ML:** "a block can stop freeing at `}` when a package changes, and only a warning says so."
- **Web/Scripting:** "ten calls of one helper give ten equal warnings."

#### AI-first review

All five criteria pass. Learnability and consistency: the rule is one sentence with no exception. Generability: each program that is right without the arena is right with it. Debuggability: the warning names the line and the place that keeps the value. Token efficiency: no mark on a callee is needed.

### Final Spec

```blink
let mut groups: List[List[Str]] = []

fn n_of(s: Str) -> Int { s.len() }
fn keep(xs: List[Str]) { groups.push(xs) }

fn main() {
    let n = 7
    let k = with arena {
        let xs = ["a_{n}"]
        keep(xs)             // legal; warning W0711: `groups` keeps `xs`
        n_of("x_{n}")        // legal, no warning
    }
    io.println("{k} {groups.get(0).unwrap().join(",")}")    // 3 a_7
}
```

- An arena refuses no program, and the program returns and prints the same as when the `}` frees nothing.
- A value made in the block stays valid for as long as the program can reach it.
- E0700, E0701 and E0702 for arena values end.
- The block covers what its text makes, function literals included, and what a call in that text makes while it runs, when the row of the call has `Arena`. A call without `Arena` in its row, a channel and the result of an effect operation are outside, also when the handler is written in the block. A literal that captures nothing makes no value.
- A block does not change the row of a literal. A literal that calls an `! Arena` function keeps `! Arena` in its row.
- The compiler gives `ArenaValueKept` (W0711) unless it can show that the `}` frees each covered value, except the value of the block. So no warning means that each of them is freed there.
- The spec does not fix which lines get the warning. `blink check` and `blink build` give the same ones.
- The value of the block is not a copy that a program can see.
- `! Arena` stays a marker effect, and a caller with no arena is still `UndeclaredEffect`, except `main` and a test block. *Replaced by [A Missing `Arena`](arena-row-is-optional.md): it is never an error.*
- The full text is in §5.2.

The main cost: a value can lose its speed gain, and only a warning says so.

This decision replaces parts of earlier ones: the escape rules, the visible copy (promotion) and the target of the copy in [Arena Allocation Semantics](arena-allocation-semantics.md), the promotion rules in [Arena Expression-Form Semantics](arena-expression-form-semantics.md) and [Arena Nested Closure Capture Promotion](arena-nested-closure-capture-promotion.md), and all of [E0701 for a Generic Value That Crosses an Arena](e0701-per-instance-generic-crossing.md).
