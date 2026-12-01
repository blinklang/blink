[< All Decisions](../DECISIONS.md)

# Trait Default Body That Touches Module State — Design Rationale

The gap: §4.16.1 puts `State` in the row of a function that reads or writes a module-level `let mut`. `UndeclaredModuleState` (E0552) fired on a `pub fn`, a `pub` method and a trait impl method. `TraitContractEffectMismatch` (E0904) compares an impl method's effective row with the trait's. The spec did not say which rule applies to a trait default method body that reads module state:

```blink
let mut hits = 0

trait Counted {
    fn count(self) -> Int { hits }
}
```

The ticket asked: Q0, is this a fault at all? Q1, if so, at the trait definition or at each impl that takes the default? Q2, which code: E0552, E0904 or another? The gap blocked the stage that makes E0552 an error.

Facts the moderator gave the panel (facts, not votes):

1. §4.16.1: a function's row contains `State` when its body reads or writes a module-level `let mut`, or it calls a function whose row contains `State`. A private function or closure gets `State` by inference. Every rule that checks a row checks the effective row.
2. The E0552 catalog row: "A boundary function (`pub fn`, `pub` method, trait impl method) touches module state ... Machine-applicable fix: add `State` to the row. E0500 does not fire for `State`."
3. §4.16.6: "A trait impl method is a boundary function, and E0904 checks its effective row." *Module-level state effect* Q4: E0904 checks the effective row.
4. §3.6: "`final` defaults have no override site, so their row is fixed at the declaration." Open defaults are replace-only.
5. §4.15.2 *Default bodies under an impl-chosen `_`*: in a default body of a `! _` method, an effect the fixed part does not hold is E0500 at the operation, checked at the trait.
6. A probe on gen1: a default body that calls `io.println` in a trait method with no `!` gets E0500 in the trait body. A default body that reads a module `let mut` passes check with no message.
7. An open compiler bug stops an impl from inheriting a user trait's default (the impl gets E0900 `TraitContractMissingMethod`), so gen1 cannot show what happens at an impl that takes a default.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds, with a focused Phase D on Q3.

#### Phase A — Independent proposals

All six proposed the same rule (E0552, once, at the trait) and rejected both E0904 at each impl and inference of the trait row.

- **Systems:**

> Sys seat proposal: check a trait default body once, at the trait, against the trait method's declared row; a module-state touch it does not declare is E0552 at the read/write site.
>
> ## Proposal S1 (my pick): fault at the trait definition, E0552, at the operation
>
> Q0: yes, a fault. Q1: at the trait default body, once. Q2: E0552.
>
> ```blink
> let mut hits = 0
>
> trait Counted {
>     fn count(self) -> Int { hits }      // error E0552 at `hits`: `Counted.count` touches module state, its row does not name State
> }
>
> trait Counted2 {
>     fn count(self) -> Int ! State { hits }   // OK
> }
>
> type Box { n: Int }
> impl Counted2 for Box { }               // takes the default; row is State, no error
>
> fn total[T: Counted2](xs: List[T]) -> Int ! State {
>     let mut s = 0
>     for x in xs { s = s + x.count() }
>     s
> }
>
> fn main() {
>     hits = 3
>     io.println("{total([Box { n: 1 }, Box { n: 2 }])}")   // prints 6
> }
> ```
>
> Rules:
> - A trait method declaration is a boundary for E0552, pub or private trait. Its row is never inferred from a default body.
> - The same holds for `! _` methods: `State` is not in the fixed part, so a default that touches module state is E0552 at the site (E0500 does not fire for `State`, and the catalog already says so). The fix is `! State, _`.
> - `final` defaults get the same check; no new rule.
> - E0904 stays an impl-only code. A type that takes the default never gets E0904 for it, because the default body already fits the trait row.
> - "Through a call" counts: a default that calls `self.bump()` where `bump` has `! State` is E0552 too, at the call.
>
> Why, from Sys:
> 1. The trait row is the upper bound that a generic `fn f[T: Counted](x: T)` with no `!` relies on. If the default can read `hits` without `State` in the row, a monomorphized `f[Box]` reads a global that its signature says it does not touch. That breaks the one promise that lets the compiler and the reader reason about a generic call without seeing every impl.
> 2. The default body compiles to one C function per `Self` (or one shared one), but its effects do not depend on `Self`. One check at one site gives the one true answer. A per-impl check gives N copies of the same error, and the impl author cannot fix it (only override or edit the trait).
> 3. It matches what gen1 does today for `io.println` in a default (E0500 at the trait body). Same site, same shape, the code differs only because `State` has no ops.
> 4. Cost: zero runtime cost. Typecheck cost is one body check per default, not per impl.
>
> Tradeoff: a private trait with a default that touches state must write `! State` even though a private fn would infer it. I accept that: inferring a trait row from a default body makes the contract change when someone edits the default, and every override and every generic caller shifts with it. Rust has no effect rows, but the parallel is that a default method in Rust is typechecked once against the trait signature, never per impl.
>
> ## Proposal S2 (reject): check per impl that takes the default, E0904 at the impl
>
> ```blink
> let mut hits = 0
> trait Counted { fn count(self) -> Int { hits } }   // OK here
> type Box { n: Int }
> impl Counted for Box { }    // error E0904 at the impl: inherited `count` row {State} is wider than {}
> ```
>
> Against: the error lands on code that did not write the fault; N impls give N errors; a trait with zero impls ships a broken default with no error at all (a library author never sees it, the user does). It also needs E0904 to point at a body that is not in the impl, which makes the diagnostic span awkward. Only upside: a trait nobody implements without overriding never errors. Not worth it.
>
> ## Proposal S3 (reject): infer the trait method row from the default body
>
> The row of `count` becomes `{State}` with no error. Against: the trait contract changes silently when the default body changes; every override then may widen to `State`; every generic caller through `T: Counted` gains `State`. Hidden cost, the thing this seat exists to block.
>
> Recommendation: S1.

- **Web/Scripting:**

> Web seat Phase A: fault at the trait definition, code E0552, site the module-state read in the default body. Default bodies follow the same rule as any boundary function.
>
> ## Proposal W1 (my pick): E0552 at the trait, in the default body
>
> Q0: yes, it is a fault. Q1: at the trait definition, once, not at each impl. Q2: E0552. A trait method that has a default body joins the "boundary" list next to pub fn, pub method and trait impl method.
>
> ```
> let mut hits = 0
>
> trait Counted {
>     fn count(self) -> Int { hits }      // E0552 at `hits`: default body of `count` touches module state; add `! State`
> }
>
> trait Counted2 {
>     fn count(self) -> Int ! State { hits }   // compiles
> }
>
> type Box { n: Int }
> impl Counted2 for Box { }                 // takes the default; compiles, no message here
>
> fn main() {
>     hits = 3
>     print(Box { n: 1 }.count())           // prints 3
> }
> ```
>
> The fix is the same machine-applicable fix E0552 already has: add `State` to the row. With `! State` on the trait method, every impl may touch state too (E0904 subset rule allows it), which is what the author asked for.
>
> Under `! _`: the fixed part must name `State` for the default body to touch it. If it does not, E0552 at the read (not E0500, since the catalog says E0500 never fires for `State`). Example: `fn run(self) -> Int ! _ { hits }` is E0552 at `hits`; `fn run(self) -> Int ! State, _ { hits }` compiles.
>
> `final` defaults: same rule, same site. §3.6 already says their row is fixed at the declaration, so this is consistent.
>
> Tradeoffs (web view):
> - The error lands where the bug is: in the file and on the line the trait author wrote. The person who writes `impl Counted for Box { }` did not write `hits` and should never get an error that points at code they cannot see or change.
> - One code, one fix, one message for "you touched module state and did not say so". A JS/Python dev learns E0552 once on a pub fn and it means the same thing here. Fewer Stack Overflow questions.
> - It matches what gen1 already does for io: a default body that calls `io.println` with no `!` fails at the trait (E0500). State should not be the one effect that slips through a default body. Today it passes silently, which is the worst option.
> - Cost: a trait author must write `! State` up front. That is the point: the trait signature is the public contract, and callers through a `dyn`/generic bound read only that signature.
>
> ## Rejected: W2, check per impl that takes the default (E0904 at each impl)
>
> ```
> trait Counted { fn count(self) -> Int { hits } }   // no error here
> impl Counted for Box { }    // E0904 here: inherited body's row {State} is wider than trait row {}
> ```
>
> Bad for users. The error points at an empty impl block. The implementer cannot fix it without editing someone else's trait (maybe in a package). A trait with ten impls gives ten copies of one bug. A trait with zero impls in the package ships broken to every downstream user. E0904's text ("an impl method's row is wider") also reads wrong when no impl method exists in the source.
>
> ## Rejected: W3, no fault (default is "private-like", infers State)
>
> Inference on a trait default leaks State through the trait contract with no mark in the signature. A caller with `[T: Counted]` sees `count(self) -> Int` and gets hidden module state. That breaks the reason E0552 exists for boundaries.
>
> ## Cross-language note
>
> TypeScript and Kotlin check an interface/default method body once, at the declaration, against the declared signature. Errors in a Kotlin interface default body never show up at the class that inherits it. Java checked exceptions are the closest match: a `default` method that throws a checked exception not in its `throws` clause fails at the interface, not at each implementing class. W1 is the same rule, so devs from those languages expect it.

- **PLT:**

> PLT seat, Phase A: a trait default body that touches module state is E0552 at the trait. Proposal A is my pick. Proposal B is the per-impl option, which I reject.
>
> The typing rule: a default body is one term, typed once, under the signature the trait declares. Its effective row must fit in the declared row. The declared row is the contract. Every generic caller (`fn f[T: Counted](x: T)`) is charged that row, and the catalog already says "a call of a method on a type that keeps a default is charged the fixed part of the trait row". If the body does `State` and the row lacks it, the contract is false. An `io.println` in the same place is E0500 today. `State` is the same fault, and the code for "`State` missing from a row that is a contract" is E0552.
>
> PROPOSAL A (my pick): a fault, at the trait default body, code E0552
>
> 1. Q0: yes, it is a fault. Q1: the compiler checks it once, at the trait declaration, for every default body (open or `final`) in any trait, pub or private. Q2: E0552.
> 2. The E0552 boundary list gets one more item: a trait method that has a default body. Visibility has no effect, because a trait impl method in a private trait is already a boundary. Trait rows are interfaces, and the compiler never infers them.
> 3. The site is the trait method's signature, with the same `note:` per touched binding and the same machine-applicable fix (add `State`).
> 4. For a `! _` method, the body may do only the fixed part of the row (§4.15.2). `State` outside the fixed part is E0552 there too, not E0500, because "E0500 does not fire for `State`". The fix writes `! State, _`.
> 5. An impl that takes the default gets no check of its own. The inherited body's row already fits the trait row, so E0904 can never fire on an inherited body. That rule prevents a duplicate diagnostic.
>
> ```
> let mut hits = 0
>
> trait Counted {
>     fn count(self) -> Int { hits }            // E0552 at `count`: note: reads `hits`; fix: `! State`
> }
>
> trait Ticked {
>     fn tick(self) -> Int ! _ { hits }         // E0552 (not E0500); fix: `! State, _`
> }
>
> trait Good {
>     fn count(self) -> Int ! State { hits }    // compiles
> }
>
> type A { n: Int }
> impl Good for A {}                            // takes the default: no check, no E0904
>
> type B { n: Int }
> impl Good for B {
>     fn count(self) -> Int { self.n }          // pure row fits in `State`: compiles
> }
>
> fn main() {
>     hits = 3
>     io.println("{A { n: 1 }.count()} {B { n: 7 }.count()}")   // prints "3 7"
> }
> ```
>
> Tradeoffs:
> - Sound and modular. The compiler checks one term at one site and reports one diagnostic. A trait with zero impls still gets the error. Typing the body needs no impl data: calls on `self` are charged the trait's declared rows, and `_` methods hold no effect (§4.15.2).
> - Consistent: this is the same rule as E0500 for `io.println` in a default, and the same rule as `final` defaults, whose "row is fixed at the declaration" (§3.6).
> - Cost: the trait author must write `! State`, and every overriding impl may do `State` (the row only widens what impls are allowed to do). That is correct: the trait author chose that.
>
> PROPOSAL B (I reject it): no fault at the trait; check each impl that takes the default (E0904 at the impl)
>
> ```
> trait Counted { fn count(self) -> Int { hits } }   // no error
> type A { n: Int }
> impl Counted for A {}   // E0904: inherited `count` does `State`, trait row is pure
> ```
>
> - Sound, because each instance is checked, but not modular. This is C++ template-instantiation checking. The impl author did not write the fault but gets the error. One fault gives N errors, and zero errors when no impl takes the default. A library ships the bug, and its users find it.
> - The body's row does not depend on the impl, so a check per impl gains nothing in precision. It only moves the error to the wrong place.
>
> Option rejected outright: infer the trait method's row from its default body, as for a private fn. Then a body that an override replaces (replace-only) decides the contract for all impls and all generic callers. That is a non-local, silent widening of an interface.
>
> Cross-language: Haskell and OCaml type-check a class default method or functor body once, at the declaration, against the declared type. Koka checks an effect row against the declared signature at the definition. No ML-family language defers a body's check to each instance. C++ templates do, and that is the known cost of Proposal B.
>
> Spec note for the writer: the E0552 row in ERROR_CATALOG.md and §4.16.1 must name "a trait method with a default body" as a boundary. The E0500 entry's sentence on `_` default bodies must send `State` to E0552.

- **DevOps/Tooling:**

> DevOps seat, Phase A: a trait default body that touches module state gets E0552 at the trait, once.
>
> ## Proposal A (my pick): E0552 at the trait method, checked against the declared row
>
> Q0: yes, it is a fault. Q1: at the trait definition, once. Q2: E0552.
>
> A trait method that has a default body is a boundary for E0552, whether or not the trait is `pub`. The compiler checks the default body against the row the trait method declares (the fixed part, if the row has `_`). It does not infer `State` into a trait row.
>
> ```
> let mut hits = 0
>
> trait Counted {
>     fn count(self) -> Int { hits }      // E0552 here
> }
>
> type Box { n: Int }
> impl Counted for Box { }               // no error here
> ```
>
> Diagnostic:
> ```
> error[E0552]: `Counted.count` touches module state but its row does not name `State`
>   --> app.bl:4:29
>    |
>  4 |     fn count(self) -> Int { hits }
>    |                             ^^^^ reads `hits`
> note: `hits` is a module `let mut` (app.bl:1)
> fix: fn count(self) -> Int ! State { hits }
> ```
>
> After the fix, `impl Counted for Box { }` compiles, and `Box { n: 1 }.count()` prints `0`.
>
> Under `! _`, the same rule uses the fixed part:
> ```
> trait Sink {
>     fn put(self, s: Str) ! _ { hits = hits + 1 }   // E0552 at `hits = ...`
> }
> ```
> help: name it beside `_`: `! State, _`. The fix is machine-applicable. This is not E0500, because E0500 never fires for `State`.
>
> Why, from my seat:
> - The error points at the code the user wrote. The default body is in the trait, so the cause and the fix are both in the trait.
> - One error, not N. An impl-site error repeats once per impl. If the trait comes from a package, the downstream user gets an error about code they cannot edit.
> - It matches what gen1 does today for `io.println` in a default body: E0500 at the operation in the trait. `State` takes the same site with its own code. The E0500 catalog row already says a call on a type that keeps a default "is charged the fixed part of the trait row". So the trait row must hold `State`, or callers miss it.
> - The LSP has a one-click fix (add `State` to the trait method row). The fix is safe: a wider trait row never breaks an existing impl, because E0904 only rejects impl rows wider than the trait row.
> - Why no inference, even in a private trait: a call through `T: Counted` is charged the row the trait declares. An inferred `State` that is not written in the trait would make what `blink query`, hover and docs show differ from what a generic caller is charged. The written row must be the whole contract.
>
> Tradeoff: a private trait does not get the inference that a private fn gets. I accept this. The trait row is a contract for impls and generic callers, not one call site. The catalog text "boundary function (`pub fn`, `pub` method, trait impl method)" must add "trait method with a default body".
>
> ## Proposal B (rejected): check at each impl that takes the default, as E0904
>
> ```
> trait Counted { fn count(self) -> Int { hits } }   // no error
> impl Counted for Box { }                           // E0904 here
> ```
> Bad diagnostic surface: the span is an impl with no method in it. The label must say "the default body of `Counted.count`, in another file, reads `hits`". The only fix is in the trait, and an LSP cannot apply it from the impl site if the trait is in a dependency. E0904's text is "an impl method's row is wider": here no impl method exists. The trait author never sees the error if the trait has no impl in their own package.
>
> ## Proposal C (rejected): infer `State` into the trait method row
>
> No error. A silent contract change. Hover shows `fn count(self) -> Int`, and a generic caller is charged `State` anyway. Docs and `blink query` show a row the compiler does not use.
>
> ## Cross-language
>
> Rust checks a default method body once, in the trait, against the trait's own bounds and signature. The error never moves to the impl. TypeScript does the same for abstract class default methods. Go has no defaults. No language I know of reports a default-body fault at the impl.
>
> ## `final` defaults
>
> Same rule: E0552 at the body. §3.6 already says their row is fixed at the declaration, so nothing changes.

- **AI/ML:**

> AI/ML seat, Phase A: trait default body that touches module state.
>
> ## Proposal A (my pick): E0552 at the trait default body, one check, at the definition
>
> Q0: yes, a fault. Q1: at the trait definition, once. Q2: E0552.
>
> Rule: a trait method that has a body is a boundary function, the same as a trait impl method. Its declared row is the contract. If the default body touches module state (directly or through a call) and the row does not name `State`, E0552 fires at the access in the default body. The fix adds `State` to the trait method's row. This holds for a private trait too, as E0552 today holds for an impl method of any trait. Under `! _`, State goes beside `_` (`! State, _`); the code stays E0552, not E0500, because E0500 never fires for `State`.
>
> ```blink
> let mut hits = 0
>
> trait Counted {
>     fn count(self) -> Int { hits }          // ERROR E0552 at `hits`
> }
> // note: `hits` read here; help: add `State` to the row of `Counted.count`
> // fix: fn count(self) -> Int ! State { hits }
>
> trait Counted2 {
>     fn count(self) -> Int ! State { hits }  // OK
> }
> type A { }
> impl Counted2 for A { }                     // OK, takes the default
>
> trait Hook {
>     fn tick(self) ! _ { hits = hits + 1 }   // ERROR E0552 at the write
> }                                           // fix: ! State, _
>
> fn main() {
>     hits = 3
>     io.println(A{}.count())                 // prints 3
> }
> ```
>
> Why at the definition (the main reason, from §4.15.2 / E0500 catalog text): a call of a method on a type that keeps a default "is charged the fixed part of the trait row". If the default could touch `State` while the row omits it, every caller through `T: Counted` gets a row without `State`. Then `State` leaks through a call with no trace. The row must be honest at the declaration, or the charge rule is wrong. A per-impl check does not fix the generic caller, who never sees the impl.
>
> Tradeoffs from my seat:
> - Zero new rules for a model to learn. "A fn with a body and a written contract must list `State`" already covers pub fn, pub method, impl method. The trait default joins that list. One sentence, one code.
> - Same shape as the existing default-body rule for other effects (E0500 at the operation in the default body, §4.15.2). A model that knows the IO case predicts the State case. Today gen1 gives E0500 for `io.println` in a default and nothing for `hits`: that asymmetry is the trap.
> - Self-correct: the error sits in the code the author wrote, and the fix is machine-applicable on that line. A model edits one row and is done.
> - Cost: an author must write `! State` on a trait method, which widens the allowed row of every impl. That is correct: the trait now says "this method may touch state", which callers must know.
>
> Cross-language: Rust and Swift check a default method body once, at the trait, against the trait's signature. Nobody re-checks the default per impl. Same here.
>
> ## Proposal B (reject): check per impl that takes the default, E0904
>
> E0904 at each `impl Counted for X { }` that omits `count`.
>
> - The error points at an impl that holds no code for the fault. The model cannot fix it there: the fix is in the trait, maybe in another package it does not own.
> - N impls give N copies of one fault, and zero impls give zero errors, so a library ships a broken trait that its own tests never flag.
> - Still leaves the generic caller hole above unless we add a second check.
> - E0904 text says "impl method's row is wider than the trait's". Stretching it to "a body you did not write" adds a special case a model must learn.
>
> ## Proposal C (reject): infer `State` into the trait method row, as for private fns
>
> - The trait row is the contract E0904 checks impls against. If a default body silently widens it, adding one line to a default changes which impls compile, far away, with no edit to the signature. That is a hidden decision point; models get it wrong.
>
> ## Proposal D (reject): new code, for example "DefaultBodyState"
>
> - More codes, same fix. A model already maps E0552 to "add `State`". Do not split it.
>
> ## Note for the writer
>
> Update the E0552 boundary list to "`pub fn`, `pub` method, trait impl method, trait method with a default body". `final` defaults fall under the same rule with no extra text (their row is fixed at the declaration, §3.6).

- **Minimalism:**

> Min seat, Phase A: reuse the rule we already have. Do not add a code, a site or a per-impl pass.
>
> THE RULE WE ALREADY HAVE
> §4.15.2 already says what a trait default body may do. A trait method's written row is a contract. The default body is checked once, at the trait, against that row. An effect the row does not hold is a fault at the operation. Today that fault is E0500, and gen1 already reports it for `io.println` in a default body. The only gap is that the catalog says "E0500 does not fire for State; E0552 covers it". So the State case gets E0552. Nothing new is needed.
>
> PROPOSAL 1 (recommended): E0552 at the access in the default body, checked at the trait
> - Q0: yes, it is a fault. If it were not, State would leak through trait dispatch. A caller of `x.count()` through `T: Counted` gets the trait row, which has no State, so a pure-looking call reads module state. That defeats the State decision.
> - Q1: report it at the trait definition, once, at the access. An impl that takes the default runs the trait's body under the trait's row, so there is nothing to check at that impl. An impl that overrides the method is checked by E0904, as it is today.
> - Q2: E0552. The "boundary" list gains one entry: a trait method with a default body. This holds whatever the trait's visibility is. Trait method rows are written and never inferred. The E0500 case already works that way for a private trait.
> - `! _` defaults: State counts as an effect like any other. It must be in the fixed part (`! State, _`), or the body gets E0552 at the access. This is the §4.15.2 rule unchanged.
> - Fix line: follow §4.15.2, with a `help:` and no machine `fix:`. Adding State to a trait row widens the charge of every call through `T: Tr`, the same reason §4.15.2 gives. This is the one place where E0552's fix line differs, and it comes from a rule that exists already.
>
> ```blink
> let mut hits = 0
>
> trait Counted {
>     fn count(self) -> Int { hits }            // ERROR E0552 at `hits`: Counted.count reads `hits`; its row does not name State
> }
>
> trait Tally {
>     fn count(self) -> Int ! State { hits }    // OK
> }
>
> trait Hook {
>     fn bump(self) ! _ { hits = hits + 1 }     // ERROR E0552 at the write: State is not in the fixed part
> }
>
> type A { }
> impl Tally for A { }                          // takes the default: no check here
>
> fn main() {
>     hits = 3
>     let a = A { }
>     io.println("{a.count()}")                 // prints 3
> }
> ```
>
> Tradeoffs (Min view):
> + No new code, no new site, no new pass. The State case and the E0500 case match line for line, so a user learns one rule.
> + One error per bad default, at the line at fault. It does not repeat at N impls in N files.
> + No inference on trait rows, so a trait's contract never changes when someone edits a default body.
> - The E0552 boundary list grows by one entry. That is a change to the text, not to the mechanism.
> - A trait author who wants State must write it, and then every generic caller is charged State. This is correct: the State decision already accepted that cost for a `pub fn`.
>
> PROPOSAL 2 (rejected, listed for completeness): check per impl that takes the default (E0552 or E0904 at the impl)
> - E0904 compares an impl row with the trait row. A taken default has no impl row of its own, so E0904 does not fit without a new meaning.
> - The same fault would be reported once for each impl, in files the trait author does not own, and an impl author cannot fix it except by overriding.
> - It needs a new per-impl pass. That is more mechanism and no gain.
>
> PROPOSAL 3 (rejected): report E0500
> - It contradicts the catalog ("E0500 does not fire for State") and the decided split between the two codes. It would need a carve-out from the carve-out.
>
> "Do nothing" fails Q0: a trait default would be the one place where State hides from the row.
>
> Cross-language: Rust checks a default method body once, at the trait, against the trait's bounds and signature. It does not check it again per impl. Proposal 1 works the same way.
>
> Probe note: gen1 accepts `fn count(self) -> Int { hits }` with no message today, so stage (c) needs this check added at the trait default. The `_`/E0500 path in typecheck is the place to put it.

#### Phase A.5 — Option-space after the moderator's mechanical dedupe

One option, **X** (all six): a fault, E0552, once, at the trait definition. A trait method with a default body joins the E0552 boundary list in any trait, `pub` or private; its row is never inferred. `final` defaults take the same rule. In a `! _` method the code is E0552, not E0500, and the repair is `! State, _`. An impl that takes the default gets no check of its own and never gets E0904 for it.

Two variations inside X, both on diagnostic output:

- **V1 (repair line):** a machine-applicable `fix:` (PLT, DevOps, Web, AI/ML) or `help:` only (Min). Sys did not say.
- **V2 (span):** the primary span at the access (Web, Sys, AI/ML, DevOps, Min) or at the trait method name with a `note:` per binding (PLT).

The moderator added: §4.16.1 puts the E0552 span on the function name, with a `note:` per binding; §4.15.2 gives no `fix:` for an effect in a `! _` default body, because the repair "widens the charge of every call through `T: Tr` and of every type that keeps the default"; the spec had no sentence on the fix line for a default body in a method with no `_`.

#### Phase B — Debate (round 1)

On V2, all six backed the method-name span (PLT kept it; the other five moved). On V1, PLT, DevOps, Sys and AI/ML moved to `help:` only; Min moved to a machine `fix:`; Web proposed a split on `_`. All six said "stable, ready to vote".

- **Systems:**

> Sys, Phase B round 1: `help:` only (no `fix:`) in both cases; span at the trait method name with a `note:` per access (I move to PLT's span).
>
> 1. V1: `help:` only, for both a row with `_` and a row without `_`. No `fix:`.
> Reason: DevOps says "a wider trait row never breaks an existing impl". That is true for impls, but it breaks callers. Adding `State` to `Counted.count` widens the charge of every call through `T: Counted`. A `pub fn f[T: Counted](x: T) -> Int { x.count() }` with no `!` then gets a new E0552 in a different file, maybe in a downstream package. A fix that moves errors into code the author did not touch is not machine-applicable in any useful sense. This is the same reason §4.15.2 gives, and the cost is the same with or without `_`. One rule, no split.
> Output, both cases:
> ```
> error[UndeclaredModuleState]: `Counted.count` touches module state, and its row does not name `State`
>   --> c.bl:3:8
>    |
>  3 |     fn count(self) -> Int { hits }
>    |        ^^^^^
>    = note: reads `hits` at c.bl:3:29
>    = help: add `State` to the row: `fn count(self) -> Int ! State` (every call through `T: Counted` then holds `State`)
>    = help: or remove the module-state access from the default body
> ```
> For `! _`: the first help says `! State, _`.
>
> 2. V2: primary span at the trait method name, with one `note:` per touched binding. I change my Phase A answer ("at the read/write site"). Reason: E0552 today is one diagnostic per function, at the name, with notes per binding (§4.16.1). A default body is a function body; it should give the same shape. With a span per access, a default that reads three bindings gives three errors for one missing word in the row. Tools and agents that key on E0552 get one shape everywhere.
>
> 3. No objection to Option X.
>
> Stable, ready to vote.

- **Web/Scripting:**

> Web seat Phase B round 1: V1 split by `_`, V2 at the method name; no objection to Option X; stable, ready to vote.
>
> 1. V1: split by whether the row has `_`.
> - Row with no `_`: machine `fix:`. This matches E0552 on a `pub fn`, and that fix also widens the charge on every caller. The trait author wrote the body that touches state, so the fix only states what the body already does. One-click LSP repair, one E0552 shape everywhere.
> - Row with `_`: `help:` only. §4.15.2 already says no `fix:` for `! _` defaults, so do not add a second rule that conflicts with it.
> - Correction to DevOps: a wider trait row never breaks an impl, but it can break a `pub` generic caller through `T: Counted`, which then needs `! State` itself (new E0552 there). This applies to the pub-fn fix too, so it is not a reason to drop `fix:` in the no-`_` case.
>
> ```
> // fn count(self) -> Int { hits }
> error[UndeclaredModuleState]: default body of `count` touches module state
>   --> caret under `count`
>   = note: reads `hits` at 15:29
>   = fix: fn count(self) -> Int ! State { hits }
>
> // fn run(self) -> Int ! _ { hits }
> error[UndeclaredModuleState]: default body of `run` touches module state
>   --> caret under `run`
>   = note: reads `hits` at 16:33
>   = help: write `State` beside `_`: `! State, _`
>   = help: or move the state access out of the default body
> ```
>
> 2. V2: I change my Phase A answer to PLT's choice: primary span on the method name, one `note:` for each binding the body touches. The moderator's facts show that §4.16.1 already puts the E0552 span on the function name, with notes. A dev who learned E0552 on a `pub fn` should see the same shape here. The note still points at `hits`, so no information is lost. Two caret styles for one code would cause "why does this look different" questions.
>
> 3. No objection to Option X.
>
> Stable, ready to vote.

- **PLT:**

> PLT seat, Phase B round 1.
>
> V1: I switch to `help:` only for every default body, with `_` or without. I join Min.
> Reason: a machine-applicable fix should be the one repair that keeps the program's meaning everywhere else. Here it does not:
> - `! State` on a trait method is a change to an interface. Every generic call through `T: Tr` gets `State`. A pub fn that does such a call, in this package or in a package that depends on it, then gets a new E0552.
> - There is a second valid repair that keeps the contract pure: remove the default body, or override the method in each impl. The compiler cannot know which one the author wants.
> - §4.15.2 already gives no `fix:` for this construct (a default body) for this same reason. One construct needs one fix policy. A split by whether the row has `_` would make the output depend on a detail that has no effect on the reason.
>
> Output, both cases:
> ```
> error[UndeclaredModuleState]: trait method `count` has a default body that touches module state, and its row does not name `State`
>   = note: reads `hits` at 4:29
>   = help: add `State` to the row: `fn count(self) -> Int ! State` (every call through `T: Counted` is then charged `State`)
>   = help: or remove the default body, or override `count` in each impl
> ```
> With `! _`, the first help says `! State, _`.
>
> V2: the primary span goes on the method name, with one `note:` per access. That is the same shape as every other E0552 (§4.16.1).
> Reason: the fault is in the declared row, which is a property of the signature, not of one access. The access can be several calls deep, and there can be several accesses. The notes already point at each one. One code must have one layout. If the panel wants the caret at the access, change it for all E0552 sites, not only for trait defaults.
>
> The E0500 case in §4.15.2 puts the caret at the operation. That is E0500's layout, and it does not apply here.
>
> Option X: no objection.
>
> Stable, ready to vote.

- **DevOps/Tooling:**

> DevOps, Phase B round 1: I change my position on both V1 and V2. Option X stands. Stable, ready to vote.
>
> V1: `help:` only, with no machine `fix:`, in both cases (the row has `_` or not).
> I said before that the fix was safe. That is true for impls, but not for callers. When a trait row gets `State`, every call through `T: Tr` is charged `State`. A `pub fn` that does a generic call then gets E0552, maybe in a downstream package. That is the reason §4.15.2 gives no `fix:`. The same reason applies when the row has no `_`, so one rule is simpler for tools. The LSP still shows the edit as a quick fix the user can choose. `blink fix` does not apply it alone.
>
> Output:
> ```
> error[E0552]: `Counted.count` touches module state, and its row does not name `State`
>   --> app.bl:4:8
>  4 |     fn count(self) -> Int { hits }
>    |        ^^^^^ 
> note: reads `hits` at app.bl:4:29
> help: add `State` to the row: `fn count(self) -> Int ! State`; this charges `State` to every call through `T: Counted`
> help: or remove the access from the default body
> ```
> With `_`: the same, but the first help is `! State, _`.
>
> V2: primary span on the method name, with a `note:` for each access (PLT's form).
> E0552 already points at the fn name, with one note per binding (§4.16.1). One code with one span shape is easier for tools and for users who scan output. It gives one diagnostic for each method, not one for each access. The edit goes on the signature, so the caret goes there too. The §4.15.2 E0500 points at the operation, but that is a different code with a different shape. I accept that.
>
> Objection to Option X: none.

- **AI/ML:**

> AI/ML seat, Phase B round 1.
>
> 1. V2 (span): I change my position to PLT's. Put the primary span on the trait method name and give one `note:` per touched binding, as E0552 already does for `pub fn next_id`. Reason: a model learns the shape of a diagnostic from its code. If E0552 points at the fn name in one place and at the access in another, that is a second shape to learn for no gain, because the notes already name each access. One code should have one layout.
>
> ```
> error[UndeclaredModuleState]: `Counted.count` touches module state and its row does not name `State`
>   --> c.bl:3:8
>  3 |     fn count(self) -> Int { hits }
>    |        ^^^^^
>    = note: reads `hits` at c.bl:3:29
>    = help: add `State` to the row: `fn count(self) -> Int ! State`
> ```
>
> V1 (fix): I change my position to Min's. Give `help:` only, with no machine `fix:`, for every default body, with or without `_`:
> - No `_`: `help: add `State` to the row: `fn count(self) -> Int ! State``
> - `_`: `help: add `State` beside `_`: `fn tick(self) ! State, _``, and a second `help:` that says to override the method in each impl or remove the default body. This is the §4.15.2 layout.
>
> Reason: §4.15.2 already says that a default body gets no `fix:`, because widening a trait row changes the charge at every call through `T: Tr`. A split (a fix with no `_`, a help with `_`) gives a model a rule with two branches to recall. "A trait default body never gets an auto-fix" has one branch. It also stops a tool from silently widening a public contract. The help text is exact, so a model can still repair it in one step.
>
> 2. No objection to Option X.
>
> 3. Stable, ready to vote.

- **Minimalism:**

> Min seat, Phase B round 1: I move on V1 and on V2. In both cases the reason is the one my seat always gives: reuse E0552 exactly as §4.16.1 has it, and add no special case.
>
> 1. V1: machine-applicable `fix:` in every case, both with `_` in the row and without it.
> I withdraw "help: only". The cost I raised also applies to a `pub fn`. Adding `State` to a `pub fn` widens the charge at each of its callers, and §4.16.1 still gives a machine fix there. The spec has already judged that `State` is cheap enough for a one-click fix: it has no handler, `main` holds it, and each generic caller that it reaches gets its own E0552 with its own fix. If the trait default case alone had no fix, that would be a special case of E0552, which my seat opposes. §4.15.2's no-`fix:` sentence is about E0500 under `_`. Leave it as it is.
> Output in both cases:
> ```
> error[UndeclaredModuleState]: `Counted.count` reads module state and its row does not name `State`
>  --> 15:8   (caret under `count`)
>   = note: reads `hits` at 15:29
>   = fix: fn count(self) -> Int ! State { hits }
> ```
> With `_` in the row: `= fix: fn bump(self) ! State, _ { ... }`.
>
> 2. V2: primary span at the method name, with one `note:` for each touched binding (PLT's shape).
> §4.16.1 already puts the E0552 caret on the function name and the access in a `note:`. If the trait default put the caret at the access instead, E0552 would have two shapes. The access location stays in the note, so the user still sees the line at fault.
>
> 3. I have no objection to Option X.
>
> Stable, ready to vote.

#### Phase C — Final vote

| Seat | Q1 (rule) | Q2 (span) | Q3 (repair line) |
|------|-----------|-----------|------------------|
| Systems | X | N | H |
| Web/Scripting | X | N | W |
| PLT | X | N | H |
| DevOps/Tooling | X | N | H |
| AI/ML | X | N | H |
| Minimalism | X | N | F |

Q1 X 6-0 (Y: E0904 at each impl; Z: infer `State` into the trait row). Q2 N 6-0 (caret on the method name, `note:` per binding; S: caret on each access). Q3 H 4, F 1 (Min), W 1 (Web) (H: `help:` only in both cases; F: machine `fix:` in both cases; W: `fix:` with no `_`, `help:` with `_`). Q3 was closer than 5-1, so it went to Phase D.

- **Systems:**

> Sys, Phase C vote: Q1 X, Q2 N, Q3 H.
>
> Q1
> Vote: X
> Reasoning: The trait row is the upper limit that a generic call through `T: Counted` depends on. A default body must fit that row, or a monomorphized call reads a global its signature says it does not touch. One check at one site gives one answer, at no runtime cost. Y blames the wrong author and gives N copies of one error; Z lets a body edit silently widen a contract.
> Concern: a private trait must now write `! State` where a private fn would infer it, and users may report that as friction.
>
> Q2
> Vote: N
> Reasoning: E0552 is one diagnostic per function, at the name, with a note per binding (§4.16.1). A default body is a function body and should give the same shape. With S, one missing word in the row gives one error per access.
> Concern: in a long default body, the reader must follow the note to find the access, because the caret does not point at it.
>
> Q3
> Vote: H
> Reasoning: adding `State` to a trait row widens the charge of every call through `T: Tr`. A `pub` generic fn with no `!` then gets a new E0552, maybe in a downstream package. A fix that moves errors into code the author did not touch is not safe to apply without a person. This holds with or without `_`, so one rule.
> Concern: `blink fix` users and agents lose a one-step repair for the common case of a private trait with few callers.

- **Web/Scripting:**

> Web seat Phase C vote: Q1 X, Q2 N, Q3 W.
>
> Q1
> 1. Vote: X
> 2. Reasoning: The error shows up where the person who wrote the bug is, in code they can change. The writer of an empty `impl` never sees `hits`, so Y would point a JS/Python dev at a blank block. Z hides state behind a signature that says nothing, and E0552 exists to stop that at boundaries.
> 3. Concern: Trait authors who expect Kotlin- or TypeScript-style freedom may find `! State` noisy on simple counters and ask why private traits count as boundaries.
>
> Q2
> 1. Vote: N
> 2. Reasoning: E0552 on a `pub fn` already uses this shape (§4.16.1). One code with one caret style is easier to learn than two. The note still names the line of `hits`, so nothing is lost.
> 3. Concern: In a long default body, an IDE that shows only the primary span puts the squiggle on the name and not on the access, so the LSP must also mark the note locations.
>
> Q3
> 1. Vote: W
> 2. Reasoning: With no `_`, the author's own body already touches state, so the one-click fix states what is true, the same as the `pub fn` fix. With `_`, §4.15.2 already says no `fix:` because the repair widens every type that keeps the default, and we should not contradict it. Users get a fix where it is safe and a help where it needs thought.
> 3. Concern: The fix in the no-`_` case can cause new E0552s at `pub` generic callers through `T: Tr`, and a user who clicks "fix" may be surprised by the errors that follow.

- **PLT:**

> PLT seat, Phase C vote.
>
> Q1: X
> Reasoning: The compiler types a default body once, as one term, against the row the trait declares. That row is the contract every generic caller is charged. Checking at the trait is modular and sound. It needs no impl data, and the error appears even when no impl takes the default. Y moves the error to code its author did not write and repeats it once per impl. Z lets a body that an override can replace widen an interface without any notice.
> Concern: an impl that takes the default must never get its own check. If a later change adds one, the same fault gets a second report (E0904 on top of E0552).
>
> Q2: N
> Reasoning: The fault is in the declared row, which belongs to the signature, not to one access. The access can be several calls deep, and there can be many accesses. One `note:` per access already shows each one. One code must keep one layout, and N is the layout every E0552 has today (§4.16.1).
> Concern: when an access is several calls deep, the caret on the method name can be far from the cause, so each `note:` must name the full call that the access goes through.
>
> Q3: H
> Reasoning: Adding `State` to a trait row changes an interface. Every call through `T: Tr` is then charged `State`, so pub generic callers can get a new E0552, also in packages that depend on this one. Removing the default body, or overriding the method in each impl, is an equally valid repair, so no single fix is safe to apply without a person. §4.15.2 already gives no `fix:` for default bodies, and a split on `_` (W) would depend on a detail that does not change the reason.
> Concern: an author who wants the quick change loses the one-command repair from `blink fix`, so the `help:` must show the exact row to write.

- **DevOps/Tooling:**

> DevOps vote: Q1 X, Q2 N, Q3 H.
>
> Q1: X
> Reasoning: the cause and the repair are both in the trait, so the error goes there, once. Y puts the error on an impl with no method in it, repeats it for each impl, and can put it in a package that cannot edit the trait. Z makes hover, docs and `blink query` show a row that is not the row a generic caller is charged.
> Concern: a private trait does not get the inference a private fn gets, and a user may see this as a mismatch. The help text must say that a trait row is a contract for every impl and every generic caller.
>
> Q2: N
> Reasoning: E0552 already uses this shape (§4.16.1). One code with one span shape is easier for tools and for users who scan output. It gives one diagnostic per method, and the caret is on the signature, where the edit goes.
> Concern: in a long default body, the caret on the name is far from the access. The `note:` must give the exact line and column of each access so the LSP can link to it.
>
> Q3: H
> Reasoning: when a trait row gets `State`, every call through `T: Tr` is charged `State`. A `pub fn` that makes such a call then gets E0552, maybe in a downstream package. That is the reason §4.15.2 gives no `fix:`, and the same reason holds when the row has no `_`. One rule for both cases is simpler for `blink fix` and the LSP. The LSP can still offer the edit as a quick fix the user picks.
> Concern: H in a trait default and F in a plain `pub fn`, both under E0552, means that `blink fix` repairs one form of the code and not the other. The catalog row must say this, or users will report it as a bug.

- **AI/ML:**

> AI/ML seat, Phase C vote.
>
> Q1: X
> Reasoning: A model can predict this from rules it already knows. A fn with a body and a written contract must name `State`, and a default body is checked at the trait, as E0500 already is in §4.15.2. The error sits in the code the author wrote, so a model can repair it there. Y points at an impl that holds no faulty code. Z lets one line in a default body widen a contract far from the signature, with no edit to the signature.
> Concern: authors may put `! State` on trait methods "just in case". That widens what every impl may do and what every caller through `T: Tr` is charged.
>
> Q2: N
> Reasoning: One code should have one layout. E0552 already puts the caret on the fn name with a `note:` per binding. A model that has seen E0552 on a `pub fn` reads this case with no new pattern, and the notes still give each access location.
> Concern: if the body is long, the access is in a `note:` and not under the caret, so a human reader in a terminal may look for it a little longer.
>
> Q3: H
> Reasoning: A rule with one branch, "a trait default body never gets an auto-fix", is easier to recall than W's two branches. It matches §4.15.2's reason: widening a trait row changes the charge at every call through `T: Tr`, so a tool should not do that silently. The help text gives the exact row, so a model still repairs it in one edit.
> Concern: E0552 then has a fix at most sites but not this one. A tool or model that expects `blink fix` to clear every E0552 will leave this one open until it reads the help.

- **Minimalism:**

> Min seat, Phase C vote: Q1 X, Q2 N, Q3 F.
>
> Q1
> 1. Vote: X
> 2. Reasoning: X closes the gap with a rule we already have. §4.15.2 checks a default body once, at the trait, against the row the author wrote, and the only change is that the code is E0552 in place of E0500, as the catalog's State split requires. Y would need a new per-impl pass and would give E0904 a new meaning, because a taken default has no impl row to compare. Z makes a trait's contract change silently when someone edits a default body.
> 3. Concern: gen1 cannot inherit user-trait defaults yet (the E0900 bug), so the claim "the impl that takes the default gets no check" cannot be tested until that bug is fixed.
>
> Q2
> 1. Vote: N
> 2. Reasoning: §4.16.1 already sets this shape for E0552: the caret on the fn name and a note for each binding. If the trait default case used a second shape, a rule that has one shape would have two. The note still names the line at fault.
> 3. Concern: in a long default body, an editor that shows only the primary span puts the user on the signature and not on the access, so the LSP must show the related locations from the notes.
>
> Q3
> 1. Vote: F
> 2. Reasoning: §4.16.1 gives E0552 a machine fix for a `pub fn`, which also adds State at each caller, so a trait row needs no exception. One E0552 with one repair form is the smallest surface. §4.15.2's no-fix sentence is about E0500 under `_`, and it stays as it is.
> 3. Concern: `blink fix` can add State to a widely used trait in one step, and every generic `pub` caller then gets its own E0552 in a cascade that the user did not plan for.

#### Phase D — Focused debate on Q3

The moderator added: ERROR_CATALOG E0574 gives "No machine-applicable fix" where "the writer chooses between a wider slot and a callback with fewer effects"; the E0505 handle-op fix stays machine-applicable although it changes a `pub fn` row. Min moved from F to H, and Web moved from W to H.

- **Systems:**

> Sys, Phase D Q3: I hold H.
>
> Strongest point against H (Min): the `pub fn` E0552 fix also charges `State` at each caller and can cause E0552 in pub callers, and it is still machine-applicable. So why treat a trait differently?
>
> Answer: for a `pub fn`, the row describes one body. The fix writes a fact that is already true at every call, so the fix only makes the signature tell the truth. A trait row is a limit on every impl, not a description of one body. Adding `State` loosens the limit for all impls, including the ones that override the default and never touch state. Every generic call through `T: Tr` then pays `State` for every `T`, which is a cost that one default body adds. The other repair (remove the access, or override in each impl) keeps the limit tight. That is a design choice between two valid repairs, which is the E0574 case ("the writer chooses"), not a fact the tool can write. The reason is the same with or without `_`, so W's split depends on a detail that does not change the reason.
>
> DevOps's concern stands: the catalog row must say that a trait default gets `help:` only.
>
> Stable, ready to vote.

- **Web/Scripting:**

> Web seat Phase D: I move Q3 from W to H. Stable, ready to vote.
>
> Reason: I voted W to keep the one-click repair. DevOps showed that H keeps it: the LSP can still offer "add `State` to the row" as a quick fix that the user picks. H only stops `blink fix` from applying it without a person. That is the case that hurts a web dev: one command, and errors appear in downstream `pub` generic callers they never touched.
>
> Strongest point against W (PLT): the `_` split depends on a detail that does not change the reason. With or without `_`, the edit widens the charge on every call through `T: Tr`, and removing the default or overriding it in each impl are equally valid repairs. I agree. W gives a rule with two branches and no reason for the split, and that will cause questions.
>
> Strongest point against H (Min, AI/ML): E0552 then has a fix at most sites but not this one. I accept that cost if the catalog row says so in one line, and the `help:` shows the exact row to write (`fn count(self) -> Int ! State`), so a person or a model still repairs it in one edit.
>
> Stable, ready to vote.

- **PLT:**

> PLT seat, Phase D, Q3: I stay on H.
>
> The strongest point against H is Min's. A `pub fn` E0552 already gets a machine fix, and so does E0505, although both widen a public row and charge every caller.
>
> My answer: the difference is not the cascade. It is whether only one repair is valid.
> - For a `pub fn`, the body is the function. If the body touches state, the row must say `State`, and keeping the body has no other sound repair. So one fix is correct.
> - For a trait default, the body is optional. "Remove the default body" (or override it in each impl) keeps the interface pure, and it is just as valid. E0574 sets the rule for this case: there is no machine fix when the writer chooses between two repairs.
> - A trait row does more than charge callers. It also bounds what every impl may do. `! State` lets each impl, present and future, touch module state. That is a design choice for the trait author, not a fact that the compiler can read from the body.
>
> So the precedent that fits is E0574 and §4.15.2, not the `pub fn` case. W splits on `_`, but `_` does not change either reason.
>
> The writer must say in the E0552 catalog row that the trait-default case gets `help:` only (DevOps's concern).
>
> Stable, ready to vote.

- **DevOps/Tooling:**

> DevOps, Phase D, Q3: I stay with H.
>
> The strongest point against H is Min's. A `pub fn` fix also adds `State` to every caller, and it is machine-applicable. E0505 does the same, and its report names each row that the fix changes.
>
> My answer: that precedent works because the tool can list the whole effect of the change. A `pub fn` has callers, and an apply-all report can name each row that changes. A trait row change also reaches every generic call through `T: Tr`, which includes `T: Tr` bounds in packages that depend on this one. `blink fix` cannot see those, so it cannot name them. A machine fix that the tool cannot report in full is not safe to apply without a person.
>
> The E0574 precedent also fits. It has no machine fix when the writer must choose between repairs. A default body has two equal repairs: widen the trait row, or remove the default and override in each impl. A machine fix would pick one of them for the author.
>
> W splits on `_`, but `_` does not change the reason. I keep my concern from Phase C: the E0552 catalog row must say that a trait default gets `help:` only, so users and agents do not report it as a bug in `blink fix`.
>
> Stable, ready to vote.

- **AI/ML:**

> AI/ML seat, Phase D (Q3).
>
> 1. Position: H, unchanged.
>
> The strongest point against H is Min's: the `pub fn` fix is machine-applicable and it also cascades `State` to callers, so a trait row needs no exception. My answer is that the fix changes a different kind of thing.
> - A `pub fn` fix widens the row of one function. That function's body is the code that touches state.
> - A trait row is a contract for other types. Widening it changes what every impl may do and what every call through `T: Tr` is charged.
>
> A default body also has repairs of equal weight: remove the default, or override the method in each impl. The catalog already gives no machine fix when the writer must choose between repairs (E0574) and for default bodies (§4.15.2). H follows both precedents.
>
> I reject W because the reason is the same with or without `_`, so splitting on `_` adds a branch for a model to recall and no gain.
>
> For DevOps's concern, the catalog row should say plainly: "In a trait default body, E0552 gives a `help:`, not a `fix:`." The LSP can still offer the edit as a quick fix the user picks. A model then learns one sentence, and the `help:` shows the exact row, so it can repair the code in one edit.
>
> 2. Stable, ready to vote.

- **Minimalism:**

> Min seat, Phase D (Q3): I move to H.
>
> Why I move: my case for F was "one E0552, one repair form, no exception". That fails on the facts. Both F and H break one existing rule. F breaks the §4.15.2 rule that a default body gets no `fix:`. H breaks the E0552 rule that its fix is machine-applicable. So the question is which exception has the better reason. PLT's point decides it for me. A default body has three valid repairs: widen the trait row, remove the default, or override the method in each impl. E0574 already gives no machine fix when the writer must choose between repairs. A `pub fn` has one natural repair, and that is why its fix is machine-applicable. A trait default does not have one natural repair. H reuses the E0574 and §4.15.2 reasoning, so it adds no new principle.
>
> I reject W: it splits the rule on `_`, a detail that does not change the reason.
>
> The strongest point against H is DevOps's: `blink fix` clears E0552 for a `pub fn` but not for a trait default. The answer is to say so in the catalog's E0552 row: "no `fix:` for a trait default body (§4.15.2)". The `help:` must also give the exact row, so that an LSP quick fix the user picks, or a model, can apply it in one edit.
>
> Stable, ready to vote.

#### Phase D — Silent re-vote on Q3

Q3 H 6-0.

- **Systems:**

> Sys, Phase D re-vote Q3: H.
>
> Reasoning: a `pub fn` row describes one body, so its fix only writes a true fact. A trait row is a limit on every impl. Adding `State` makes every call through `T: Tr` pay `State` for every `T`, also for impls that override the default and never touch state. Two repairs are valid (widen the row, or remove the access/override), so the writer must choose. This holds with or without `_`.
>
> Concern: if the catalog row does not say that a trait default gets `help:` only, users and agents will think `blink fix` has a bug when it leaves this E0552 open.

- **Web/Scripting:**

> Web seat Phase D re-vote, Q3: H.
>
> 1. Vote: H
> 2. Reasoning: One rule, "a trait default body never gets an auto-fix", is easy to learn and has a clear reason: the edit widens every call through `T: Tr`. The LSP can still offer the edit as a quick fix the user picks, so the one-click path stays for people in an editor. `blink fix` will not put new E0552s in downstream `pub` generic callers with no person involved.
> 3. Concern: Users who expect `blink fix` to clear every E0552 will file "fix missing" bugs unless the catalog row says so and the `help:` shows the exact row to write.

- **PLT:**

> PLT seat, Phase D re-vote, Q3.
>
> 1. Vote: H
> 2. Reasoning: A machine fix is correct only when it is the one valid repair. A trait default body is optional, so removing it, or overriding it in each impl, is as valid as widening the row. That is the E0574 case: the writer picks, so there is no machine fix. `! State` on a trait row also lets every impl, now and later, touch module state, and only the trait author can make that choice. The `_` in the row changes neither reason, so W's split has no basis.
> 3. Concern: E0552 then has a machine fix at most sites and not at this one. If the catalog row does not say so, users and agents will think `blink fix` has a bug.

- **DevOps/Tooling:**

> DevOps re-vote, Q3: H
>
> Reasoning: when a trait row gets `State`, every generic call through `T: Tr` gets `State` too, also in packages that depend on this one. `blink fix` cannot see those calls, so it cannot report the full effect of the change. A default body also has two equal repairs: widen the row, or remove the default and override the method in each impl. A machine fix would choose one of them for the author. A `_` in the row does not change either reason, so one rule is simpler for tools.
>
> Concern: if the E0552 catalog row does not say that a trait default gets `help:` only, users and agents will report the missing `blink fix` repair as a bug.

- **AI/ML:**

> AI/ML seat, Phase D re-vote (Q3).
>
> 1. Vote: H
>
> 2. Reasoning: One rule with no branches, "a trait default body never gets an auto-fix", is the easiest for a model to learn from the spec. It follows two rules the catalog already has: no fix when the writer must choose between repairs (E0574), and no fix in default bodies (§4.15.2). Widening a trait row changes a contract that other types and callers depend on, so a tool should not make that change without a person. The `help:` shows the exact row, so a model can still repair the code in one edit.
>
> 3. Concern: E0552 has a fix at every other site, so an agent loop that relies on `blink fix` to clear E0552 can stall here unless the catalog row states the exception in plain words.

- **Minimalism:**

> Min seat, Phase D re-vote, Q3:
>
> 1. Vote: H
>
> 2. Reasoning: A trait default body has more than one valid repair: widen the trait row, remove the default, or override the method in each impl. E0574 and §4.15.2 already give no machine fix when the writer must choose between repairs, so H adds no new principle. W splits the rule on `_`, a detail that does not change the reason, so H is the smaller rule.
>
> 3. Concern: `blink fix` clears E0552 on a `pub fn` but not on a trait default. The E0552 catalog row must say so, and the `help:` must give the exact row to write, or users and agents will report this as a bug.

#### AI-First review: 5/5 pass

The moderator recorded a pass on all five criteria (Learnability, Consistency, Generability, Debuggability, Token Efficiency). 0 criteria fail.

### Note for the implementation

An open compiler bug today stops an impl from inheriting a user trait's default method: the impl gets E0900 `TraitContractMissingMethod`. Until that bug is fixed, no test can show that an impl that keeps a default gets no check of its own (Min's Phase C concern). The implementation must test that rule once the bug is fixed.

### Final Spec

```blink
let mut hits = 0

trait Counted {
    fn count(self) -> Int { hits }            // ERROR E0552, at `count`
}

trait Good {
    fn count(self) -> Int ! State { hits }    // OK
}

type A { n: Int }
impl Good for A {}                            // OK: keeps the default, no check of its own, no E0904

type B { n: Int }
impl Good for B {
    fn count(self) -> Int { self.n }          // OK: an empty row fits in `State`
}

trait Hook {
    fn bump(self) ! _ { hits = hits + 1 }            // ERROR E0552 (not E0500), help: `! State, _`
}

trait Tick {
    fn bump(self) ! State, _ { hits = hits + 1 }     // OK
}

fn main() {
    hits = 3
    io.println("{A { n: 1 }.count()} {B { n: 7 }.count()}")   // prints "3 7"
}
```

```
error[UndeclaredModuleState]: `Counted.count` touches module state but does not declare `State`
 --> src/count.bl:4:8
  |
4 |     fn count(self) -> Int { hits }
  |        ^^^^^ a trait method with a default body declares `State` in its row
  |
  = note: reads `hits` at src/count.bl:4:29
  = help: add `State` to the row: `fn count(self) -> Int ! State` (every call through `T: Counted` is then charged `State`)
  = help: or remove the module-state access from the default body, or remove the default body and write `count` in each impl
```

- **Q1 (rule).** A trait method default body that touches module state, through its body or a call, and whose row does not name `State`, is `UndeclaredModuleState` (E0552). The compiler reports it once, at the trait definition. "A trait method with a default body" joins the E0552 boundary list, in any trait, `pub` or private. A trait method's row is never inferred. `final` defaults take the same rule. In a `! _` method, `State` that the fixed part does not hold is E0552, not E0500, and the repair is `! State, _`. An impl that keeps the default gets no check of its own and never gets E0904 for it, because the default body already fits the trait row. Rejected: E0904 at each impl that keeps the default; inferring `State` into the trait method row.
- **Q2 (span).** The primary span is the trait method name. One `note:` per touched binding: its name, read or written, the access location, and the call it goes through. This is the shape of every other E0552 (§4.16.1).
- **Q3 (repair line).** `help:` only, no machine-applicable `fix:`, with or without `_`. `blink fix` does not apply it; an editor may offer it as a quick fix that the user picks. The first `help:` gives the exact row to write (`fn count(self) -> Int ! State`, or `! State, _`). A second `help:` names the other repairs: remove the module-state access from the default body, or remove the default body and write the method in each impl. Reason (all six seats): the default body is optional, so more than one repair is valid and the writer must choose (the E0574 and §4.15.2 precedent); and `! State` on a trait row charges `State` to every call through `T: Tr` and lets every impl touch module state.
- **Catalog.** The E0552 row says in plain words that a trait default body gets `help:` only, so that users and agents do not report the missing `blink fix` repair as a bug (DevOps, AI/ML, Min, PLT, Sys and Web all raised this).
- **Extends** [Module-Level State Effect](module-state-effect.md): its boundary list gains one entry. Its Q4 (E0904 checks the effective row) is unchanged; an impl that keeps a default has no impl method for E0904 to check.
