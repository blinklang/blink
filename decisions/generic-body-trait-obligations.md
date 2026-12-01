[< All Decisions](../DECISIONS.md)

# Trait Obligations in a Generic Body — Design Rationale

**Gap:** `fn f[T](a: T) -> Int { Int.from(a) }` passed `blink check` with no caller. With the callers `f(3)` and `f("x")`, the compiler stopped at the instance `f[Str]` with `error[NoConversionImpl]: Str does not convert to Int in f[Str]`, at the body line and not at the call. The spec says that a type parameter has only the bounds it declares (§3.6 *Trait Bounds*, §6.7.5). But the next sentence said "A rule that depends on the type that `T` stands for, such as the pointee of `Ptr[T]` (§9.1), is judged on each instance", and a reader could take that to cover an impl lookup. `Int.try_from(a)` had the same gap. `a.into()` with no bound was already E0505 in the body, and `fn f[T: Into[Int]](a: T) -> Int { Int.from(a) }` already ran (`f(3)` printed 3). A fn has no `where` clause, so `where Int: From[T]` on a fn was a parse error.

**Questions:** Q0, should anything change? Q1, is `Int.from(a)` with no bound on `T` an error in the body at check time? Q2, if so, how does a user write the bound: `where Int: From[T]`, `T: Into[Int]`, or something else? Q3, which rules does the "judged on each instance" sentence cover, so that it does not hide other gaps? All six panelists agreed in Phase A on Q0 (change it), on Q1 (E0306 in the body, at check time, with or without callers) and on Q2 (`[T: Into[Int]]` on the binder). Phase B split the rest into variations, and the Phase C ballot asked eight questions: Q1 and Q2 as above, Q3 `Int.try_from(a)`, Q4 the scope of the rule, Q5 the help for `T.from(a)` with `a: T`, Q6 where a per-instance error points, Q7 what the per-instance sentence covers, and Q8 the help in an impl body.

**Already decided (not on the ballot):** A type parameter has only the bounds it declares, and the body is typed once, at its definition (§3.6 *Trait Bounds*, §6.7.5). Parametricity is normative: a generic body may rely on the bounds of `T` and on nothing else (§3.6 *Polymorphic Trait Implementations*). A function has no `where` clause; an `impl` has one, and its left side need not be a binder. `From[T]` is the one conversion trait users implement, `Into` is auto-derived from it and never user-implemented, and every type has a reflexive `From[T] for T` (§3c.2). Two impls that overlap are `error[OverlappingImpls]` (E0526), and Blink has no specialization (§3.6 *No Impl Overlap*). Where a panelist below writes "E0301" for the overlap rule, it means this rule; E0301 is CannotInferType. Pre-1.0 changes ship at once.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal, debate and vote rounds. Phase B ran one round, because all six were stable after it. Phase C was a silent vote. No Phase D ran, because every question was 6-0. The result was 6-0 on every question; unanimous fast path (no owner sign-off needed).

#### Phase A — Independent proposals

All six made `Int.from(a)` on an unbounded `T` E0306 in the body, at check time, and all six wrote the bound as `[T: Into[Int]]` on the binder. They split on `Int.try_from(a)` (decide `TryInto` here, or leave it to a later question), on the scope of the rule (static conversion calls only, or every trait obligation), on where a per-instance error points, and on the help in an impl body (the binder form or `where T: Into[Int]`). PLT also claimed that `T.from(3)` and `T.default()` passed check with no caller. The moderator probe showed that both are E0505 today. The proposals follow, word for word.

- **Systems:**

> Sys Phase A: Int.from(a) on an unbounded T is an E0306 error in the body at check time; the bound is [T: Into[Int]].
>
> Probes (gen1, today): `fn g[T](a: Int) -> T { T.from(a) }` is already E0505 at check ("T has no bound, so it has no member from"). `Str.from(a)` on unbounded T has the same gap as `Int.from(a)`: check passes, then mono gives NoConversionImpl in h[Int]. So the gap is "static call through a CONCRETE type head with a T argument". The T-head form is already closed.
>
> ## Proposal S1 (my pick)
>
> Q0: Yes, change it. Today a library author ships a body that `blink check` passes, and a user's `f("x")` then fails inside the library body, at a line the user did not write. That is C++ template behaviour. It breaks the bounds-are-proofs goal and the "typed once" rule.
>
> Q1: Yes. The compiler resolves `Int.from(a)` with T rigid: it looks for an impl `From[X] for Int` that matches for every T. Either a bound of T proves one, or a blanket impl covers all T. If neither does, it is E0306 at `Int.from(a)`, with or without callers:
>
> ```blink
> fn f[T](a: T) -> Int { Int.from(a) }
> // error[TraitBoundNotSatisfied] (E0306) at `Int.from(a)`: no bound of `T` gives `impl From[T] for Int`
> //   help: write `[T: Into[Int]]`
> ```
>
> This happens with no caller, and also with callers f(3) and f("x"): the error stays the same and stays in the body. No mono error.
>
> Q2: Use the bound that works today. No new syntax:
>
> ```blink
> fn f[T: Into[Int]](a: T) -> Int { Int.from(a) }   // body ok; a.into() also ok
> fn main() {
>     io.println("{f(3)}")    // 3, from the reflexive From[Int] for Int
>     io.println("{f("x")}")  // E0306 at `f("x")`: Str does not satisfy Into[Int]
> }
> ```
>
> `T: Into[Int]` is by definition the same fact as `Int: From[T]`, because Into is auto-derived from From. So we need no `where` on functions, and no second spelling. In an impl header, `where T: Into[Int]` and `where Int: From[T]` are both valid already. The help gives the Into form in both places so there is one spelling to learn.
>
> Other cases:
> - `Str.from(a)`, `Float.from(a)`, any `Concrete.from(t)`: the same rule and the same help (`[T: Into[Str]]`).
> - `Str.from(xs)` with `xs: List[T]`: accept only if an impl matches for all T (`impl[U] From[List[U]] for Str`). Otherwise E0306, and the help cannot name a bound on T alone. Gives "no impl covers List[T]".
> - `Int.try_from(a)`: the same E0306. But no bound spelling exists today, because Blink has no TryInto and a function has no where. I propose an auto-derived `TryInto[U]`, the same as Into (users never implement it), so the help is `[T: TryInto[Int]]`. Without it, generic fallible conversion cannot be written at all. That is a real hole, not cosmetic.
> - `T.from(x)` with `x: T`: the reflexive impl covers every T, so the same rule would accept it. I lean "accept, one rule", but I will not fight E0505 here. It is useless code.
> - Impl body: `impl[T] Show for Box[T] { fn n(self) -> Int { Int.from(self.v) } }` is E0306, with the help `where T: Into[Int]`.
>
> Q3: The per-instance sentence covers only facts that NO trait bound can state. These are representation facts:
> - Ptr[T] pointee: is it C-representable or FFI-safe (§9.1)?
> - Layout facts that depend on the concrete T, if we ever have any (for example a size check in an @ffi signature).
>
> It must NOT cover "does an impl exist" for T in any form. That includes method impls, conversion impls (From/TryFrom), and operator traits (`a + b` on T needs an Add bound). Any rule a bound can express is judged once, in the body, at definition. The sentence should say this exclusion outright, so the next "check passes, mono fails" gap reads as an ICE, not as "per-instance rule". Test: if you can write the fix as a bound on T, it is not per-instance.
>
> ## Tradeoffs (Systems)
> - Codegen: none changes. `[T: Into[Int]]` monomorphizes to a direct call to the one From impl per instance, as today. There is no dictionary and no run-time cost.
> - Predictable builds: a library body that checks clean cannot fail at the user's mono. That matters for the prebuilt archive and the obj cache: the body's verdict does not depend on the instances.
> - Cost: a few generic bodies that "just worked" for the types they were called with must add a bound. Pre-1.0, fine.
> - Risk: the rigid-T impl search must agree with the impl overlap rules (E0301). A blanket `impl[U] From[U] for Int` would be rejected anyway, because it overlaps the reflexive impl.
>
> ## Cross-language
> - Rust: `Int::from(a)` needs `where i64: From<T>`, or `T: Into<i64>`. Rust allows both because it has function where clauses. We keep one.
> - C++ templates: today's behaviour, with errors inside the library at instantiation. Concepts (C++20) exist to fix exactly this.
> - Zig comptime: per-instance by design. That is a choice Blink has already rejected through normative parametricity.
>
> ## S2 (fallback, if the panel wants a second spelling)
> Allow `where Int: From[T]` on functions. I vote against it: it re-opens "a function has no where" for zero extra expressive power. Into already says it.

- **Web/Scripting:**

> Web seat, Phase A: make `Int.from(a)` on an unbounded T an E0306 in the body, and write the bound as `T: Into[Int]`. No new syntax.
>
> Q0: Yes, change it. Today `a.into()` on an unbounded T fails in the body, but `Int.from(a)` passes check and only fails at mono, with an error that points into the body, not at the bad call. These are the same conversion, so they must get the same verdict. A JS or Python developer who sees one form checked and the other not will ask about it on Stack Overflow.
>
> Q1: Yes. It is an error at check time, in the body, whether or not the function has a caller.
>
> ```blink
> fn f[T](a: T) -> Int { Int.from(a) }   // no caller
> ```
> -> E0306 at `Int.from(a)`: "`Int.from` needs `From[T] for Int`; T has no bound that gives it." help: `fn f[T: Into[Int]](a: T) -> Int`. Callers `f(3)` and `f("x")` change nothing: the body error comes first and stays the only error. NoConversionImpl at mono becomes an ICE, which matches the project goal.
>
> Q2: The bound is `T: Into[Int]` on the binder. Do not add `where Int: From[T]`.
>
> ```blink
> fn f[T: Into[Int]](a: T) -> Int { Int.from(a) }
> fn main() {
>     io.println(f(3).to_str())   // 3
>     io.println(f("x").to_str()) // E0306 at f("x"): Str does not satisfy Into[Int]: there is no impl From[Str] for Int
> }
> ```
> Both `Int.from(a)` and `a.into()` are valid under this bound. This is today's behavior; it only becomes required.
>
> Why `Into` and not a `where` clause:
> - The spec already says "a function has no `where` clause". A non-binder left side would add a second bound syntax that users must learn, for one case.
> - Every other bound in Blink reads "T can do X". `T: Into[Int]` reads the same way. `Int: From[T]` turns that around.
> - The help text has one fix to give, on the binder, the same place as every other E0306 help.
> - Rust users write `T: Into[U]` by habit. Kotlin and TS users have no equivalent and will copy whatever the help says. Rust also lets you write `where U: From<T>`, and Rust users ask on Stack Overflow which form to use. Do not bring that choice into Blink.
>
> Other cases this changes (all use the same rule):
> - `Str.from(a)` with an unbounded T: today `blink check` passes it (I ran this on gen1). It becomes E0306; the help adds `T: Into[Str]`.
> - `Int.try_from(a)`: the same rule; the help adds `T: TryInto[Int]`, if TryInto is auto-derived the same way as Into. If it is not, that gap needs its own ticket.
> - `T.from(c)` with `T: From[Char]`: already correct (03c example). Unbounded `T.from(c)` is E0505 (T has no method from).
> - An impl body has the same rule. In an impl, the user may also write `where Int: From[T]`, because an impl already has a `where` clause. Both forms are valid there.
> - General rule: a call `Head.method(..., a, ...)` with a T argument resolves through a trait impl. If that impl depends on T, the body needs a bound on T that proves the impl exists. Otherwise it is E0306.
>
> Q3: Limit the per-instance sentence to rules about the layout or C shape of a concrete type, which no trait bound can express. The pointee of `Ptr[T]` is one example: does it have a C layout, is it FFI-safe. Add a list of these rules, and state that the sentence never covers impl lookup or method resolution. Example of a rule it must not cover:
>
> ```blink
> fn g[T](a: T) -> Str { Str.from(a) }   // impl lookup: judged once, in the body (E0306), never per instance
> ```
> Example of a rule it does cover:
>
> ```blink
> fn p[T](x: Ptr[T]) -> Int { ... }   // "T is FFI-safe" is judged on each instance; no instance, no judgment
> ```
> If the list is empty apart from Ptr, write it as Ptr only. A vague "such as" is what let this gap through.
>
> Tradeoffs from my seat:
> - Pro: one rule, one error, and one fix on the binder. The error points at the code the user wrote, not at a mono instance name such as `f[Str]`. LLM-written code gets a fix it can apply mechanically.
> - Con: users must learn that `Int.from(a)` needs a bound named `Into`. The help text must spell out that pair (`Int.from` -> `T: Into[Int]`), or that link will confuse people.
> - Con: code that has no callers today and passes check will break. Pre-1.0, so we accept it.

- **PLT:**

> PLT Phase A: `Int.from(a)` on an unbounded T. Answers: Q0 yes. Q1 yes, E0306 at check time. Q2 `[T: Into[Int]]`, no new syntax. Q3 the per-instance sentence covers non-trait facts only.
>
> **Typing rule.** `Int.from(a)` with `a: T` raises the obligation `From[T] for Int`. Inside the body, T is rigid (skolem). The compiler can discharge the obligation in two ways only:
> (a) one impl matches for every T. The reflexive `From[X] for X` needs T = Int, and the body cannot assume that.
> (b) a bound in scope gives it.
> The decided rule ("may rely only on its bounds") already says that if neither works, the body is ill-typed. Today the compiler sends the obligation to mono. That breaks two decided facts: check and build give different verdicts, and a mono failure is reachable. The decided text already covers this. No new principle is needed.
>
> **Proposal P1 (my pick).** Every trait obligation in a generic body is solved at the definition. That covers a method on T, a static call through a concrete head with T in a trait argument (`Int.from(a)`, `W.from(a)`, `Int.try_from(a)`), a static call through T (`T.from(3)`, `T.default()`), operators, and interpolation. If an obligation is not solved, the result is E0306 at that expression, whether or not any code calls the function.
>
> ```blink
> fn f[T](a: T) -> Int { Int.from(a) }
> // no caller: error[TraitBoundNotSatisfied] (E0306) at `Int.from(a)`: no impl `From[T] for Int` for an arbitrary `T`
> //   help: write `[T: Into[Int]]`
> // callers f(3), f("x"): the same single error in the body. No NoConversionImpl error per instance.
>
> fn f[T: Into[Int]](a: T) -> Int { Int.from(a) }   // ok: f(3) prints 3
> fn main() { io.println("{f("x")}") }              // E0306 at `f("x")`: Str does not satisfy Into[Int] (no impl From[Str] for Int)
> ```
>
> The bound is `T: Into[Int]`, written on the binder. This is sound because Into is auto-derived and users never implement it: `T: Into[U]` holds if and only if `From[T] for U` holds. So the binder bound proves the `From[T] for Int` obligation exactly. The help names `Into[Int]` for both the `Int.from(a)` form and the `a.into()` form. gen1 already accepts this body and puts the error at the call. So P1 only moves the unbounded case from mono to check.
>
> In an impl, the same help gives the binder form `impl[T: Into[Int]]`. `where Int: From[T]` is also valid there, because an impl has a where clause. Both mean the same obligation.
>
> **A gap P1 exposes: TryFrom.** `fn f[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }` passes check today. Under P1 it is E0306. But a function has no where clause, and TryFrom has no mirror trait, so the user cannot write the bound. The only escape is to pass a `fn(T) -> Result[Int, ConversionError]` as an argument. I do not decide the fix here. I flag it as a follow-up spec question: auto-derive `TryInto` the same way Into is derived, or allow a where clause on functions. Until then, P1 is still correct: the error is true, and the workaround is to pass the converter in. The general point is that a binder-only bound can express an obligation `Trait[T] for C` (C concrete) only when there is a mirror trait. A writer must not claim more than that.
>
> **Measured today (gen1 at 2dfd94bd), more gaps of the same kind:**
> - `fn f[T](_a: T) -> T { T.from(3) }` and `{ T.default() }`: `check` gives ok with no caller. With a caller, run gives UnresolvedMethod. So E0505 on a static call through T also depends on an instance, which breaks "same verdict whether or not an instance exists". P1 covers it: E0505 with no caller too. The help there says `[T: From]` with no trait argument. It should say `[T: From[Int]]`.
> - `Int.try_from(a)` unbounded: check ok. Same class.
> - `==` (TypeError) and `"{a}"` (E0523) are already correct without a caller. Note: under §3.6, `==` should probably be E0306 or E0505, not a bare TypeError. That is a minor issue for the writer.
>
> **Q3. What the per-instance sentence covers.** It covers only judgments that are NOT trait obligations: facts about a type's representation that no bound can express. Examples:
> - The pointee of `Ptr[T]` must be C-representable (§9.1). Judge it on each instance.
> - Other FFI layout facts, such as `@repr` or size facts about T in an `@ffi` signature, if the spec has any.
>
> It must NOT cover any trait or impl resolution: methods, static calls through a type head or through T, conversions, operators, Display, Hash for Map keys. All of these are judged once, at the definition. I recommend that the sentence say this exclusion out loud and name Ptr as the only member today. A list that ends with "such as" is the loophole this ticket found.
>
> **Tradeoffs (PLT).**
> - Pro: P1 gives principal, modular typing. The body is checked once, and an error is a property of the definition, not of the program around it. This is what makes "bounds are proofs" true, and it keeps mono total (any failure there is an ICE).
> - Con: P1 rejects bodies that would run for every instance a program actually uses. That is intended: parametricity is normative. Another con: the TryFrom gap becomes visible as a real limit on what users can express.
> - Coherence: with no overlap and no specialization, the impl that the bound proves and the impl that mono selects are the same impl. So solving at the definition never changes run-time behavior.
>
> **Cross-language.**
> - Rust: `Int::from(a)` with an unbounded T is E0277 at definition. The fix is `where i64: From<T>` or `T: Into<i64>`.
> - Haskell: there is no instance-delayed checking. A missing constraint is an error at definition, fixed by adding `(Convert t Int) =>`.
> - C++ templates are the counterexample: they check only at instantiation, and that is exactly the class of late errors this ticket removes.

- **DevOps:**

> DevOps seat Phase A: make `Int.from(a)` on an unbounded T an error in the body at check time; the bound is `[T: Into[Int]]`.
>
> Probes at gen1 2dfd94bd (files in scratchpad/bound/d1-d6.bl):
> - d1 `fn f[T](a: T) -> Int { Int.from(a) }` with callers f(3) and f("x"): one NoConversionImpl that points at the body and names `f[Str]`, not the call. With no caller, `blink check` is clean. So check and build give different verdicts, which the "already decided" rule forbids. The LSP shows a green body that later breaks at a call site the user cannot see.
> - d2: the E0306 path already works and reads well: `TraitBoundNotSatisfied ... help: write the bound on the binder: [T: Into[Int]]`. That is the model to copy.
> - d4 `T.from(a)` on an unbounded T: E0505 is correct, but the help says `[T: From]` with no type argument. That is a diagnostic bug: it should say `[T: From[Int]]`.
> - d5 `Int.try_from(a)` on an unbounded T passes check. Same gap as Q1.
> - d6 `TryInto` does not exist, and a fn has no `where` clause. So a user has NO way to write a bound for a generic TryFrom call. Q2 has to fix this or Q1 leaves TryFrom unwritable.
>
> PROPOSAL A (recommended)
>
> Q0: Yes, change it.
>
> Q1: Yes. A static conversion call through a type head, `U.from(x)` or `U.try_from(x)`, where x has type T, needs `From[T] for U` (or `TryFrom[T] for U`). If neither a bound on T nor a concrete impl proves it, the call is E0306 at the call, at check time, with or without an instance.
> ```blink
> fn f[T](a: T) -> Int { Int.from(a) }
> ```
> ```
> error[E0306]: `Int.from(a)` needs `impl From[T] for Int`, and `T` has no `Into[Int]` bound
>   --> f.bl:1:24
>   help: write the bound on the binder: `[T: Into[Int]]`
> ```
> This is the same error with or without callers. f(3) and f("x") then give no extra error, because the body is already red.
>
> Q2: `[T: Into[Int]]`. This is the one canonical spelling, and the help offers one machine-applicable edit, so the LSP quick-fix is a single insert at the binder.
> ```blink
> fn f[T: Into[Int]](a: T) -> Int { Int.from(a) }
> fn main() {
>   io.println("{f(3)}")     // prints 3
>   io.println("{f("x")}")   // E0306 at f("x"): Str does not satisfy Into[Int] on T of f; no impl From[Str] for Int
> }
> ```
> Both `Int.from(a)` and `a.into()` are valid in the body under this bound. For TryFrom, auto-derive `TryInto[U] for T` from `TryFrom[T] for U`, the same as Into. Users never implement it. Then the bound is `[T: TryInto[Int]]` and the help reads the same way. Without TryInto, the d5 shape has no fix that a user can write, and a diagnostic with no valid help is the worst case for tooling.
> - `T.from(x)`: unchanged (E0505), but fix the help to `[T: From[Int]]`.
> - Impl bodies: same rule. The help offers the binder form `impl[T: Into[Int]]`. `where Int: From[T]` in an impl header stays valid, but the help does not suggest it, so there is one spelling to learn and one quick-fix.
> - No new error code. The concept is "a call needs a bound that T lacks", and that is E0306.
>
> Q3: The per-instance sentence covers only rules that no trait bound can state: facts about the representation of the instance type. The Ptr[T] pointee is FFI-safe; C-layout and size limits are other examples. It must NOT cover impl existence, method lookup, or conversion. Anything a bound can express is judged once, in the body. Also, when a per-instance error fires, it must point at the call that made the instance and add a note at the body line:
> ```
> error[...]: Ptr[Str] pointee is not FFI-safe
>   --> main.bl:7:3   (the call f(s), which makes f[Str])
>   note: required by `Ptr[T]` in f at lib.bl:2
> ```
> Today's d1 points only at the body. A user with f in a library cannot act on that.
>
> Tradeoffs (tooling view):
> + check, build and LSP agree. The error is local to the code the user is editing, and there is a one-click fix.
> + It reuses E0306 wording that already exists. Mono errors return to "real ICE" status, which serves bounds-are-proofs.
> - Adds TryInto, one more derived trait name in the docs. Minimal cost: same shape as Into.
> - Users who reach for `where Int: From[T]` on a fn get a parse error. The parser should recognize a trailing `where` on a fn and give a targeted help: "a function has no where clause; write `[T: Into[Int]]`". Today it says "fn f has no body", which is a poor message. I want that fixed whatever the vote.
>
> Cross-language: Rust takes `where i64: From[T]` or `T: Into<i64>` and errors in the body at definition (E0277), with a suggested bound. rust-analyzer offers the quick-fix. Go generics also reject at definition. C++ templates are the d1 behavior today: errors only at instantiation, deep in the body, and widely hated for that reason.
>
> PROPOSAL B (fallback): the same as A, but without TryInto: allow a `where` clause on a fn only for the conversion form. I oppose it, because it reopens a decided rule and gives two spellings.

- **AI/ML:**

> AI/ML seat, Phase A proposal: make `Int.from(a)` on an unbounded T an error in the body, fixed with `T: Into[Int]`.
>
> ## Probes (gen1, main 2dfd94bd, files in scratchpad/bound/ai/)
> - `fn r[T](a: T) -> T { T.from(a) }` gives E0505 in the body, with the help `such as [T: From]`. That help is wrong: `From` needs a type argument.
> - `fn g[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }` with no caller: check ok. This is the same gap as the ticket, for TryFrom.
> - User trait `Make[X]` with `impl Make[Int] for Foo`, then `fn m[T](a: T) -> Foo { Foo.make(a) }`: TypeError in the body ("expects Int, got T"). A user trait static call is judged in the body today. Only the built-in From/TryFrom path is deferred to mono.
> - The NoConversionImpl help says `.to_string()`. Per §3c that method does not exist (text goes through Display). This is a separate stale-help chore.
>
> So the language already has the right rule. `From` and `TryFrom` are a special path that breaks it.
>
> ## Proposal A (my pick): one rule, no new syntax, plus TryInto
>
> **Q0:** Yes, change it. An AI that learned "T has only its declared bounds" will predict an error here. Today it gets none until a caller shows up, and then the error points into the body, not at the call. Code a model writes passes `blink check` and breaks later in some other file. That is the worst shape of feedback for a generate-check-fix loop.
>
> **Q1:** Yes. Any call in the body that needs `From[T] for X` or `TryFrom[T] for X`, with T a binder, is E0306 at that call at check time, with or without callers.
>
> ```blink
> fn f[T](a: T) -> Int { Int.from(a) }
> // error[TraitBoundNotSatisfied] (E0306) at `Int.from(a)`: no bound on `T` gives `From[T] for Int`
> //   help: write `[T: Into[Int]]`
> ```
> The verdict is the same with no caller, with `f(3)`, and with `f("x")`: one error, in the body.
>
> **Q2:** Write `T: Into[Int]` on the binder. Both body forms are then valid:
>
> ```blink
> fn f[T: Into[Int]](a: T) -> Int { Int.from(a) }   // ok
> fn main() {
>     io.println(f(3))      // prints 3
>     io.println(f("x"))    // E0306 at `f("x")`: Str does not satisfy Into[Int] ...
> }
> ```
> This already works today, so the fix is the diagnostic, not new syntax. Don't add `where Int: From[T]` to functions. It undoes the decided "a function has no where clause", and it adds a second spelling for one fact. Two spellings for one fact is a decision point that models get wrong at random. `Into[X]` is already the documented "T converts to X" bound.
>
> **TryFrom:** the same rule needs a bound to name. Add `TryInto[U]`, auto-derived from `TryFrom` exactly as `Into` is from `From`. Users never implement it.
>
> ```blink
> fn g[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }   // ok
> fn g2[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }  // E0306, help: write `[T: TryInto[Int]]`
> ```
> A model learns this from the From/Into pair alone: one more trait name and no new rule.
>
> **`T.from(c)`:** no change. `[T: From[Char]]` stays as in 03c ~668. Fix the help so it prints the full bound, `[T: From[Char]]`, built from the argument type, not `[T: From]`. Models copy help text word for word, so a help that won't compile teaches the wrong syntax.
>
> **Reflexive case:** `T.from(a)` with `a: T` stays E0505. The reflexive impl would prove it, but the rule "only declared bounds" has no exception list, and the call does nothing.
>
> **Impl bodies:** the same rule applies. An impl has `where`, but the fix is still `T: Into[Int]` on the impl's binder. Show only one spelling in the help.
>
> **Q3:** The per-instance sentence covers only rules that are not trait obligations and that depend on the concrete layout or ABI of T. Examples: the `Ptr[T]` pointee rule (§9.1), and the FFI-safe or C-representable checks on T at an `@ffi` boundary. It must not cover any of these:
> - trait or impl lookup (`From`, `TryFrom`, user trait static calls, operators)
> - `Display` in `"{x}"`
> - method resolution
>
> Each of these is judged once in the body. Write the covered kinds as a closed list. An open "such as" invites both readers and models to stretch the sentence to cover the next gap, which is how this ticket happened.
>
> ## Proposal B (fallback): keep the mono error but move it to the call
> Keep the body accepted. Report `f("x")` at the call, the way E0306 does. This is cheaper to build, but it keeps "check passes with no caller" and breaks the decided rule that check and build agree whether or not an instance exists. I vote against B.
>
> ## Tradeoffs (AI/ML)
> - A: zero new syntax, one new derived trait (TryInto) learnable by analogy, and one rule with no exceptions. The cost of a common pattern is the same as today (`[T: Into[Int]]`, about 5 tokens). Errors land where the model wrote the code.
> - A breaks code that compiled only because no bad instance existed. That is fine pre-1.0.
> - Cross-language: Rust rejects `i64::from(a)` with an unbounded T in the body. Its fix is `where i64: From<T>` or `T: Into<i64>`, and models often pick the wrong one of the two. Blink should keep only the second. Rust also has `TryInto` blanket-derived from `TryFrom`, so models already expect that pair. C++ templates check per instance, which is the error-in-someone-else's-code pattern this ticket should end.

- **Minimalism:**

> Min Phase A proposal: make Int.from(a) on an unbounded T an E0306 at check time, fix it with the bound that already works (T: Into[Int]), add no new syntax, and keep the per-instance sentence to rules that no bound can state.
>
> Q0: YES, change. This is the smallest change that makes the decided rules true. Today the body passes check and fails in mono, so check and build disagree. That breaks two decided rules ("same verdict with or without an instance" and "a mono failure is an ICE"). Leaving it means keeping an exception the spec does not allow. Doing nothing is not a valid choice here.
>
> Q1: YES. A static conversion call through a type head whose argument or target is T is checked against T's declared bounds, the same way a.into() is checked today.
>
> ```blink
> fn f[T](a: T) -> Int { Int.from(a) }
> ```
> - No caller: `blink check` gives E0306 at `Int.from(a)`: "From[T] for Int is not proven: T has no bound that gives it". Help: "add the bound to T: `[T: Into[Int]]`".
> - With callers f(3) and f("x"): the same single error in the body. There are no per-instance errors and no NoConversionImpl. Mono never sees this body.
>
> Q2: Use `T: Into[Int]` on the binder. Add NO new form: no fn `where`, no `Int: From[T]` with a non-binder left side on fns.
> ```blink
> fn f[T: Into[Int]](a: T) -> Int { Int.from(a) }
> fn main() {
>     io.println("{f(3)}")   // 3
>     io.println("{f("x")}") // E0306 at the call: Str does not satisfy Into[Int] on T
> }
> ```
> Both the `Int.from(a)` and `a.into()` bodies work and run today (I measured: f(3) prints 3). So the "how" already exists. Into is auto-derived from From, so `T: Into[Int]` proves exactly `From[T] for Int` and says nothing more. One fact gives one bound spelling. A second spelling (`where Int: From[T]`) would add a grammar form, a second way to say the same thing, and a lint question about which one is canonical. YAGNI. If a real case shows up that a binder bound cannot state, open a new ticket for it.
>
> Other cases (measured on gen1 today):
> - `fn g[T](a: Int) -> T { T.from(a) }` already gives E0505 in the body. Keep that, but fix the help: it says `[T: From]`, and it must say `[T: From[Int]]`. This is the spec's own `to_number` pattern, so it stays.
> - `fn h[T](a: T) -> Str { Str.from(a) }` passes check today. It must be E0306 with help `[T: Into[Str]]`. A Display/to_str route is a separate method, not a conversion.
> - `Int.try_from(a)` on unbounded T passes check today. It must be E0306 with help `[T: TryInto[Int]]`. That needs TryInto to be auto-derived from TryFrom like Into; if it is not, that is the only extra piece to add, and only to mirror From/Into, not as new surface.
> - Reflexive impl: `fn id[T](a: T) -> T { T.from(a) }` is still an error without a bound. The reflexive impl exists for every T, but parametricity says the body relies only on declared bounds. One rule, no special case. (Users write `a`.)
> - Impl bodies: same rule. `impl[T] Show for Box[T] { ... Int.from(self.v) ... }` needs `T: Into[Int]` on the impl binder. An impl may also use `where Int: From[T]`, because impls have a where clause, but I would not advertise it. The help must offer the binder form first and only.
> - General rule, not a From special case: any static call `Head.method(..)` whose impl selection depends on T is checked against T's bounds. Conversions are just the cases we found.
>
> Q3: The per-instance sentence covers ONLY properties that the trait system cannot express as a bound:
> - Ptr[T] pointee FFI-safety (the named example).
> - Other FFI layout/C-repr checks on T inside @ffi or Ptr use (if the spec has them).
> It must NOT cover anything that a trait bound can state: method existence, conversion impls, operator traits, Eq/Hash for Map keys. For those the body check is the only verdict. I propose a closed list: Ptr pointee and FFI layout. Any new entry needs a panel vote. Otherwise "judged on each instance" grows into C++ templates again, which is what this ticket found.
>
> Tradeoffs (Min view): this adds zero syntax and zero traits (maybe TryInto, by mirroring). It removes a class of mono errors and narrows the per-instance escape hatch. The cost is an extra bound on some generic code. That cost is the point: the signature says what the body needs.
>
> Cross-language: Rust forces the same (`T: Into<i64>` or `where i64: From<T>`). Rust has both spellings, and the where form exists because Rust has fn where clauses. We don't, so we skip it. Go generics do the same through constraints. C++ templates are the per-instance model we are leaving.

#### Phase B — Round 1

The moderator put the option space to the panel, as sent below. The labels V1 to V5 come from it.

> Phase B round 1 digest: bound for a conversion on an unbounded T. All six Phase A proposals are in. This is the mechanical dedupe, then the variations open for debate.
>
> ## Shared core (proposed by all six: Sys, Web, PLT, DevOps, AI/ML, Min)
>
> - Q0: change it.
> - Q1: `Int.from(a)` with `a: T` and no bound on T is E0306 at `Int.from(a)`, at check time, with or without callers. With callers `f(3)` and `f("x")`, the same single error stays in the body; no NoConversionImpl per instance.
> - Q2: the bound is `[T: Into[Int]]` on the binder. No `where` on a fn. The help offers the binder form. In an impl, `where Int: From[T]` stays valid because an impl has a where clause.
> - The same rule covers `Str.from(a)` and any `Concrete.from(t)` (help `[T: Into[Str]]` and so on).
> - Q3: the per-instance sentence covers only facts no bound can state (Ptr[T] pointee, FFI layout facts); it never covers impl lookup, conversions, method lookup or operators.
> - Fix the `T.from(a)` help: `[T: From]` must print the type argument, for example `[T: From[Int]]`.
>
> ```blink
> fn f[T](a: T) -> Int { Int.from(a) }              // E0306 at Int.from(a), help: [T: Into[Int]]
> fn g[T: Into[Int]](a: T) -> Int { Int.from(a) }   // ok; g(3) prints 3; g("x") is E0306 at the call
> ```
>
> ## Fact from the moderator (measured, gen1 at 2dfd94bd, no caller in each file)
>
> PLT wrote that `T.from(3)` and `T.default()` pass check with no caller. Moderator probe, `blink check` on a file with `fn main() { io.println("x") }` and no caller of f:
> - `fn g[T](a: Int) -> T { T.from(a) }` -> error[UnresolvedMethod] "type parameter `T` has no bound, so it has no member `from`"
> - `fn f[T](_a: T) -> T { T.from(3) }` -> same error
> - `fn f[T](_a: T) -> T { T.default() }` -> error[UnresolvedMethod] "... no member `default`"
> (Files: scratchpad/bound/mod/m1.bl, m2.bl, m3.bl.) PLT, your setup may differ; say so if it does.
>
> ## Variations open for debate
>
> V1. TryFrom: `fn g[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }` passes check today.
> - Sys, DevOps, AI/ML: decide it here. Auto-derive `TryInto[U]` from `TryFrom` the same way Into is from From; users never implement it.
>   AI/ML: "fn g[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }   // ok"
>   DevOps: "Without TryInto, the d5 shape has no fix that a user can write, and a diagnostic with no valid help is the worst case for tooling."
> - Min: "It must be E0306 with help `[T: TryInto[Int]]`. That needs TryInto to be auto-derived from TryFrom like Into; if it is not, that is the only extra piece to add, and only to mirror From/Into, not as new surface."
> - Web: "the help adds `T: TryInto[Int]`, if TryInto is auto-derived the same way as Into. If it is not, that gap needs its own ticket."
> - PLT: "I do not decide the fix here. I flag it as a follow-up spec question: auto-derive `TryInto` the same way Into is derived, or allow a where clause on functions. Until then, P1 is still correct: the error is true, and the workaround is to pass the converter in."
>
> V2. Reflexive `T.from(a)` with `a: T` and no bound.
> - Min: "is still an error without a bound. The reflexive impl exists for every T, but parametricity says the body relies only on declared bounds. One rule, no special case."
> - AI/ML: "stays E0505. The reflexive impl would prove it, but the rule 'only declared bounds' has no exception list, and the call does nothing."
> - Sys: "the reflexive impl covers every T, so the same rule would accept it. I lean 'accept, one rule', but I will not fight E0505 here."
> - PLT (on `Int.from(a)`): "(a) one impl matches for every T. The reflexive `From[X] for X` needs T = Int, and the body cannot assume that."
>
> V3. Where a per-instance error (a Q3 rule, such as the Ptr pointee) points.
> - DevOps: "when a per-instance error fires, it must point at the call that made the instance and add a note at the body line"
>   ```
>   error[...]: Ptr[Str] pointee is not FFI-safe
>     --> main.bl:7:3   (the call f(s), which makes f[Str])
>     note: required by `Ptr[T]` in f at lib.bl:2
>   ```
> - No other seat addressed it.
>
> V4. Scope of the rule: static conversion calls only, or every trait obligation in the body.
> - PLT: "Every trait obligation in a generic body is solved at the definition. That covers a method on T, a static call through a concrete head with T in a trait argument ..., a static call through T ..., operators, and interpolation." Also: "`==` (TypeError) ... under §3.6, `==` should probably be E0306 or E0505, not a bare TypeError."
> - Web: "General rule: a call `Head.method(..., a, ...)` with a T argument resolves through a trait impl. If that impl depends on T, the body needs a bound on T that proves the impl exists."
> - Min: "General rule, not a From special case: any static call `Head.method(..)` whose impl selection depends on T is checked against T's bounds."
> - DevOps: "A static conversion call through a type head, `U.from(x)` or `U.try_from(x)` ..."
> - AI/ML: "Any call in the body that needs `From[T] for X` or `TryFrom[T] for X`, with T a binder, is E0306"
> - Sys: "`Str.from(xs)` with `xs: List[T]`: accept only if an impl matches for all T (`impl[U] From[List[U]] for Str`). Otherwise E0306 ... Gives 'no impl covers List[T]'."
>
> V5. The help in an impl body.
> - Sys: "`impl[T] Show for Box[T] { fn n(self) -> Int { Int.from(self.v) } }` is E0306, with the help `where T: Into[Int]`."
> - DevOps: "The help offers the binder form `impl[T: Into[Int]]`."
> - PLT: "the same help gives the binder form `impl[T: Into[Int]]`."
> - Min: "The help must offer the binder form first and only."
>
> ## Writer notes (wording, not on the ballot)
> - Q3 text names its members as a closed list and states the exclusion; no "such as" (Web, PLT, AI/ML, Min, Sys).
> - Min: any new entry on that list needs a panel vote.
> - The help must spell out the pair `Int.from` -> `T: Into[Int]` (Web).
> - Stale help in NoConversionImpl suggests `.to_string()` (AI/ML); a fn `where` gives "fn f has no body" (DevOps). Both are diagnostic chores.
>
> ## Your task
> Reply to team-lead with your position on V1-V5 (any you care about), with a Blink snippet for any change of position. End your reply with "stable, ready to vote" if you are.

All six were stable after round 1. PLT withdrew its Phase A claim: "My Phase A claim was wrong: `T.from(3)` and `T.default()` with no caller are errors, as you measured." PLT and Web moved to "decide TryInto here": PLT said "I change position: decide it here, auto-derive `TryInto`", and Web said "I change my position from "own ticket" to the Sys/DevOps/AI/ML/Min view." Systems moved to the binder form for the impl help: "I change my position to the binder form `impl[T: Into[Int]]`." Systems, DevOps and AI/ML moved to the general rule on V4 that PLT, Web and Minimalism held. PLT and AI/ML stated the two lookups that reconcile V2 and V4: a member looked up on `T` reads the bounds only, and an obligation through a concrete head is proved by a bound or by an impl that holds for every `T`. The replies follow, word for word.

- **Systems:**

> Sys Phase B1 positions on V1-V5.
>
> V1 (TryFrom): decide it in this ticket. Auto-derive `TryInto[U]` from `TryFrom` the same way Into comes from From. Users never implement it. If we split it into a new ticket, we ship an E0306 that has no bound a user can write, and the only way out is to pass the converter in (a closure: an indirect call, and no inlining unless mono flattens it). PLT's other option, a fn `where`, re-opens a settled rule, and it gives nothing that TryInto does not already give.
> ```blink
> fn g[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }   // ok
> fn h[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }                 // E0306, help: [T: TryInto[Int]]
> ```
>
> V2 (reflexive `T.from(a)`): I change my position. It stays E0505 with no bound. Min is right: "only declared bounds" with no list of exceptions is the simpler rule to implement and to explain, and the call does nothing. The help prints `[T: From[T]]`. The code is useless anyway.
>
> V3 (where a per-instance error points): I agree with DevOps. The primary span goes at the call that creates the instance. A note goes at the body line. From the build side: for one generic body, two callers in two modules give two errors, one at each call. That is correct.
>
> V4 (scope): I take the general rule (PLT/Web/Min): every trait obligation in a generic body is solved at the definition. That includes methods, static calls through any head, operators, `==`, and interpolation. My Phase A `List[T]` case is one instance of it: `Str.from(xs)` with `xs: List[T]` is accepted only if an impl matches for every T. A conversion-only rule would leave the next "check passes, mono fails" gap open for operators. `==` on unbounded T should be E0306/E0505 and not a bare TypeError. That part can be a diagnostic chore.
>
> V5 (impl help): I change my position to the binder form `impl[T: Into[Int]]`. One spelling everywhere. `where Int: From[T]` stays valid in an impl, but the help does not offer it.
>
> stable, ready to vote

- **Web/Scripting:**

> Web seat, Phase B round 1: my positions on V1-V5.
>
> V1 (TryFrom): Decide it in this ticket. I change my position from "own ticket" to the Sys/DevOps/AI/ML/Min view. Auto-derive `TryInto[U]` from `TryFrom` the same way `Into` comes from `From`; users never implement it. If we make `Int.try_from(a)` an error and give no bound that fixes it, users get an error with no fix. To a user, `from` and `try_from` are one feature, so they must work the same way.
> ```blink
> fn g[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }                // E0306, help: [T: TryInto[Int]]
> fn h[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }  // ok
> ```
>
> V2 (reflexive `T.from(a)` with no bound): Keep it an error (E0505), the same as Min and AI/ML. "Only declared bounds" with no exceptions is easy to teach. An exception for the reflexive case would get Stack Overflow questions such as "why does `T.from(a)` compile but `T.from(3)` doesn't?" The call does nothing, so nobody loses anything.
>
> V3 (where a per-instance error points): Agree with DevOps. Point at the call that creates the instance, and add a note at the line in the body. JS and Python developers fix their own call, not the library body. TypeScript and Rust point at the call site for the same reason.
>
> V4 (scope): Every trait obligation in a generic body is solved at the definition, as PLT says: method calls, static calls, operators, interpolation. My "Head.method" rule is one case of it. One rule is easier to learn than a list of cases. I agree that `==` on an unbounded T should give E0306 or E0505, not a bare TypeError. Sys's `List[T]` case also fits: accept the call only when one impl covers all T.
>
> V5 (help in an impl body): Offer only the binder form, `impl[T: Into[Int]]`, as DevOps, PLT and Min do. Fns and impls then have the same fix in the same place. `where Int: From[T]` stays valid in an impl, but the help does not suggest it.
>
> stable, ready to vote

- **PLT:**

> PLT, Phase B round 1.
>
> **Correction first.** My Phase A claim was wrong: `T.from(3)` and `T.default()` with no caller are errors, as you measured. I piped the check output through `head -6`, which cut off the error after the warning. The probe is plt/b.bl; I re-ran it and get the same UnresolvedMethod you got. I withdraw that gap. The other two stand: `Int.try_from(a)` and `Int.from(a)` with no bound pass check. My Phase A help-text point was also wrong: the core says the help prints `[T: From]`, but that bare form only appears on the error for `T.from`.
>
> **V1 TryFrom. I change position: decide it here, auto-derive `TryInto`.**
> It is sound for the same reason as Into. Users never implement TryInto, so `T: TryInto[U]` holds exactly when `TryFrom[T] for U` holds, and the bound on the binder proves the obligation. If we do not add it, a fn has no `where`, so the E0306 would have no help a user can apply. That breaks "a bound is a proof" for a whole class of call. This is the least new surface that closes the gap.
> ```blink
> fn g[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }            // E0306 at Int.try_from(a), help: [T: TryInto[Int]]
> fn h[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) } // ok; h(3) gives Ok(3)
> ```
> A note for the writer: a binder-only bound can state an obligation `Trait[T] for Concrete` only when a mirror trait exists. Into and TryInto are the only mirrors. For a user trait, the user restructures it so the bound sits on T. The spec should state this limit, not hide it.
>
> **V2 `T.from(a)` with `a: T` and no bound: E0505, not accepted.**
> The case is decided by member lookup, not by impl search. The decided rule says T has "the methods of its declared bounds and no other". A call through the head T is a lookup on T, so the reflexive impl never enters. A concrete head is different. `Str.from(xs)` with `xs: List[T]` raises the obligation `From[List[T]] for Str`, and the full solver decides it. An impl that holds for every U (`impl[U] From[List[U]] for Str`) discharges it with no bound, so I agree with Sys there. The two rules are lookup on T reads bounds only, and an obligation through a concrete head is solved by bounds plus impls that hold for every T. Neither is an exception to the other. Both are parametric, because neither uses which type T is.
> ```blink
> fn r[T](a: T) -> T { T.from(a) }                    // E0505: T has no bound with `from`
> fn s[T](xs: List[T]) -> Str { Str.from(xs) }        // ok only if an impl From[List[U]] for Str holds for every U; else E0306
> ```
>
> **V3 where a per-instance error points. I agree with DevOps.**
> The primary location is the call that made the instance from concrete types. A note points at the body line that holds the rule. If generic calls nest, there is one note per frame of the instance chain, like a "required by" chain, capped and ordered from the inner frame out. The primary is the first call whose type arguments contain no binder. That call is the only place a user can change T.
>
> **V4 scope: every trait obligation. I keep my position.**
> Web, Min and Sys state the same rule for static calls. I ask the ballot to word it as "every trait obligation in the body", so it also covers operators, interpolation and conversions through `into()`. A list of call forms will leak again.
> The `==` diagnostic is a bare TypeError today, where E0306/E0505 is the right code. That is a diagnostic chore, not a ballot item.
>
> **V5 the help in an impl: the binder form `impl[T: Into[Int]]`, first and only.**
> This is the same as a fn, so one help shape serves both. `where Int: From[T]` stays legal in an impl but is not offered. Sys's `where T: Into[Int]` is also valid in an impl, and I would accept it as a second item, but I do not need it.
>
> stable, ready to vote

- **DevOps:**

> DevOps seat, Phase B round 1. I changed my position on V4 only.
>
> V1 (TryFrom): Decide it here, and auto-derive `TryInto[U]` from `TryFrom[T] for U`. Users never implement it. If we defer it, as PLT proposes, the rule ships an E0306 whose help names a bound that no user can write. A follow-up ticket does not fix that diagnostic in the meantime.
> ```blink
> fn g[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }        // E0306, help: [T: TryInto[Int]]
> fn h[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }   // ok
> ```
>
> V2 (reflexive `T.from(a)`, `a: T`): Error, E0505, as it is today (moderator m1/m2). I side with Min and AI/ML. If the checker accepts it through the reflexive impl, `T.from(a)` is accepted but `Int.from(a)` is not. The user sees two calls with the same shape and two verdicts, and the hover cannot explain why. The help must not be `[T: From[T]]`, because that bound is nonsense. It should say: "`a` already has type `T`; remove the call."
> ```blink
> fn f[T](a: T) -> T { T.from(a) }   // E0505 at T.from, help: `a` already has type `T`; use `a`
> ```
>
> V3: Keep it. A per-instance error points at the call that made the instance, with a note at the body line that holds the rule. No other seat objected. If the error points only into a library body, the user cannot act on it.
>
> V4: CHANGED. I now back the general rule (PLT, Web, Min): every trait obligation in a generic body is solved at the definition. For tooling, one rule means one error family (E0505/E0306) with the same help shape everywhere. A rule that covers conversions only leaves operators and interpolation on the old bad path. That includes PLT's point: `==` on an unbounded T must be E0505 with a bound help, not a bare TypeError.
> ```blink
> fn eq[T](a: T, b: T) -> Bool { a == b }        // E0505 at ==, help: [T: Eq]
> fn show[T](a: T) -> Str { "{a}" }              // E0505 at {a}, help: [T: Display]
> fn s[T](xs: List[T]) -> Str { Str.from(xs) }   // E0306 unless an impl covers List[T] for every T (Sys)
> ```
> Each help is one edit at the binder, so the LSP can offer it as a quick-fix.
>
> V5: Binder form only: `impl[T: Into[Int]]`. Sys's `where T: Into[Int]` is valid in an impl header, but showing two spellings for the same fix splits the corpus and the quick-fix. The help offers the binder form, and the `where` form stays legal without a mention.
>
> Writer notes: I agree with all of them. Also file the two diagnostic chores: the fn `where` gives "fn f has no body", and the d4 help prints `[T: From]` with no type argument.
>
> stable, ready to vote

- **AI/ML:**

> AI/ML seat, Phase B round 1: my positions on V1-V5.
>
> **V1 (TryFrom): settle it in this ticket.** Auto-derive `TryInto[U] for T` whenever `TryFrom[T] for U` exists. Users never implement it. If we leave it as a follow-up, we ship an E0306 whose help names no bound a user can write. Models handle that case worst: they loop on the fix, or they invent `where`.
> ```blink
> fn g[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }                 // E0306 at Int.try_from(a), help: [T: TryInto[Int]]
> fn g2[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }  // ok; g2(3) gives Ok(3)
> ```
> Out of scope, and maybe worth its own ticket: does `From[T] for U` also imply `TryFrom[T] for U`? Rust has that blanket impl. Without it, `[T: Into[Int]]` does not allow `Int.try_from(a)`. I won't decide it here.
>
> **V2 (reflexive `T.from(a)`): E0505 stays.** This is not in conflict with Sys's V4 point. The two forms differ in where the member comes from:
> - `T.from(...)` is a member looked up on T. T has only the members its bounds give, so it is E0505 with no exceptions.
> - `Concrete.from(x)` is an impl lookup on a concrete head. An impl that holds for every T (a blanket impl) proves the obligation there.
>
> The rule then reads "members on T come from bounds; impls on concrete heads come from impls or bounds". A model can apply that without an exception list.
>
> **V3: I join DevOps.** The primary span goes on the call that makes the instance, with a note at the body line. The caller's argument is the usual thing to change, and the call is where a model is editing at that moment.
>
> **V4: I widen to the general rule** (PLT, Web, Min). Every trait obligation in a generic body is settled at the definition. This covers methods, static calls through a concrete head, operators and interpolation. An obligation passes if a bound on T proves it or if an impl that holds for every T proves it (Sys's `Str.from(xs)` case). One rule beats a From special case: a list of special cases is exactly what models fail to learn. Today the user-trait static call already fails in the body (my probe `e.bl` gives TypeError). It should be E0306, and the same goes for `==` (PLT).
> ```blink
> fn eq[T](a: T, b: T) -> Bool { a == b }    // E0306 (not a bare TypeError), help: [T: Eq]
> ```
>
> **V5: binder form only**, `impl[T: Into[Int]]`. I oppose Sys's `where T: Into[Int]` as the help text. It is valid code, but a help that shows two spellings, or switches spelling between fn and impl, is a decision point with no payoff. Keep `where` for left sides that are not a binder, such as `where Box[T]: Eq`.
>
> stable, ready to vote

- **Minimalism:**

> Min Phase B1 positions on V1-V5. No change from Phase A, except that I now back the broad rule in V4.
>
> V1 (TryFrom): Decide it in this ticket. Auto-derive `TryInto[U]` from `TryFrom` the same way `Into` comes from `From`, and users never implement `TryInto`. This is not new surface: it fills in a pair that already exists. PLT's other route, a `where` on fns, adds grammar and a second way to spell one fact, so I reject it. "Pass the converter in" is a workaround, not a fix. Without TryInto, the E0306 has no help a user can apply.
> ```blink
> fn g[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }              // E0306, help: [T: TryInto[Int]]
> fn h[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) } // ok
> ```
>
> V2 (reflexive `T.from(a)`, a: T): It stays an error (E0505 today). The only body facts are the declared bounds, and that rule has no exception list. Accepting it on the grounds that "an impl covers every T" pulls impl search into the body check. That is the start of the per-instance model we are leaving. The call also does nothing: write `a`. Sys said they would not fight it, so I see no real split.
>
> V3 (where a per-instance error points): Agree with DevOps. The primary label goes at the call that made the instance, and a note goes at the body line that needs the fact. If the call that made the instance is itself in a generic body, give one note for each hop, ending at the first call with concrete types. It is small and needs no new concept.
>
> V4 (scope): I back PLT's broad form: every trait obligation in a generic body is solved at the definition. That covers method calls, static calls through a concrete head or through T, operators, and interpolation. One rule is smaller than a list of covered call shapes, and a list would leave the next gap open. This ticket states the rule. The compiler can close the shapes one at a time as bugs. `==` giving a bare TypeError should become E0306/E0505, as a diagnostic chore. Sys's `Str.from(xs)` with `xs: List[T]` follows from the rule: it is accepted only if an impl that is generic in the element matches for all T, and otherwise it is E0306.
>
> V5 (help in an impl body): The help offers the binder form only: `impl[T: Into[Int]] Show for Box[T]`. `where T: Into[Int]` is valid, but it is a second spelling. The help must teach one form, the same form a fn uses. I disagree with Sys's `where` help.
>
> stable, ready to vote

#### Phase C — Final vote

The ballot, word for word:

> Phase C silent ballot: a conversion on an unbounded T. All six seats signalled "stable, ready to vote".
>
> Vote alone; do not read other seats' votes. For each question give:
> 1. Vote (option letter)
> 2. Reasoning (2-4 sentences, from your seat)
> 3. Concern (one sentence: what could go wrong with the option that wins)
>
> Options and snippets come from panelists' own text (seat in brackets). Option B on Q1 is today's behavior, measured on gen1.
>
> ## Q1. `Int.from(a)` with `a: T` and no bound on T
>
> A. [all six, Phase A] E0306 at `Int.from(a)` in the body, at check time, with or without callers. Callers `f(3)` and `f("x")` add no error; no NoConversionImpl per instance.
> ```blink
> fn f[T](a: T) -> Int { Int.from(a) }   // E0306 at Int.from(a), help: [T: Into[Int]]
> ```
> B. [today] `blink check` passes with no caller; with callers, mono gives `error[NoConversionImpl]: Str does not convert to Int in f[Str]` at the body line.
>
> ## Q2. How the user writes the bound
>
> A. [all six] `T: Into[Int]` on the binder; a fn has no `where`.
> ```blink
> fn f[T: Into[Int]](a: T) -> Int { Int.from(a) }   // ok; f(3) prints 3; f("x") is E0306 at the call
> ```
> B. [Sys S2 / DevOps B fallbacks; both voted against] Also allow a `where` on a fn for this form.
> ```blink
> fn f[T](a: T) -> Int where Int: From[T] { Int.from(a) }   // ok
> ```
>
> ## Q3. `Int.try_from(a)` with no bound on T
>
> A. [Sys, DevOps, AI/ML, Min, Web, PLT in round 1] E0306 now, and auto-derive `TryInto[U]` from `TryFrom` the way Into comes from From; users never implement it.
> ```blink
> fn g[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }                // E0306, help: [T: TryInto[Int]]
> fn h[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }  // ok; h(3) gives Ok(3)
> ```
> B. [PLT Phase A] E0306 now; no TryInto in this ticket. The way to write the bound (TryInto or a fn where) is a follow-up spec question; until then the workaround is to pass a converter `fn(T) -> Result[Int, ConversionError]` in.
>
> ## Q4. Which calls in a generic body the rule covers
>
> A. [PLT; Web, Sys, DevOps, Min, AI/ML in round 1] Every trait obligation in the body is solved at the definition: methods, static calls through a concrete head or through T, operators, interpolation. An obligation passes if a bound on T proves it or an impl that holds for every T proves it.
> ```blink
> fn eq[T](a: T, b: T) -> Bool { a == b }        // error at ==, help: [T: Eq]  (DevOps)
> fn s[T](xs: List[T]) -> Str { Str.from(xs) }   // ok only if an impl From[List[U]] for Str holds for every U; else E0306  (PLT)
> ```
> B. [DevOps, AI/ML Phase A] Only static conversion calls: `U.from(x)` and `U.try_from(x)` with x of type T.
> ```blink
> fn f[T](a: T) -> Int { Int.from(a) }   // E0306 (covered)
> // operators and other static calls: not changed by this ticket
> ```
>
> ## Q5. `T.from(a)` with `a: T` and no bound (all seats: stays E0505). What the help says
>
> A. [DevOps] Point at the redundant call.
> ```blink
> fn f[T](a: T) -> T { T.from(a) }   // E0505 at T.from, help: `a` already has type `T`; use `a`
> ```
> B. [Sys] Name the bound.
> ```blink
> fn f[T](a: T) -> T { T.from(a) }   // E0505 at T.from, help: [T: From[T]]
> ```
>
> ## Q6. Where a per-instance error (a rule from Q7, such as the Ptr pointee) points
>
> A. [DevOps; Web, Sys, AI/ML agree] Primary at the call that made the instance; one note at the body line that holds the rule.
> ```
> error[...]: Ptr[Str] pointee is not FFI-safe
>   --> main.bl:7:3   (the call f(s), which makes f[Str])
>   note: required by `Ptr[T]` in f at lib.bl:2
> ```
> B. [Min, PLT] As A, and when generic calls nest, one note per generic call between them; the primary is the first call whose type arguments contain no binder.
> ```
> error[...]: Ptr[Str] pointee is not FFI-safe
>   --> main.bl:9:3    (the call outer(s), which makes outer[Str])
>   note: required by inner[T] called at lib.bl:5
>   note: required by `Ptr[T]` in inner at lib.bl:2
> ```
> C. [today] The error points at the body line only and names the instance (`in f[Str]`).
>
> ## Q7. What the "judged on each instance" sentence covers
>
> A. [all six] A closed list of facts no bound can state: the Ptr[T] pointee (§9.1) and FFI layout facts on T. It never covers trait or impl resolution (methods, static calls, conversions, operators, interpolation, Hash for Map keys); those are judged once in the body.
> ```blink
> fn p[T](x: Ptr[T]) -> Int { ... }      // "T is FFI-safe" judged on each instance  (Web)
> fn g[T](a: T) -> Str { Str.from(a) }   // impl lookup: judged once, in the body (E0306)  (Web)
> ```
> B. [today] The sentence as written: "A rule that depends on the type that T stands for, such as the pointee of Ptr[T] (§9.1), is judged on each instance".
>
> ## Q8. The help for this error in an impl body
>
> A. [DevOps, PLT, Min, Web, AI/ML; Sys in round 1] The binder form only; `where Int: From[T]` stays valid in an impl but the help does not offer it.
> ```blink
> impl[T] Show for Box[T] { fn n(self) -> Int { Int.from(self.v) } }   // E0306, help: impl[T: Into[Int]]
> ```
> B. [Sys Phase A] The where form.
> ```blink
> impl[T] Show for Box[T] { fn n(self) -> Int { Int.from(self.v) } }   // E0306, help: where T: Into[Int]
> ```
>
> ## Not on the ballot (writer notes and chores)
> - Q7 text: closed list, states the exclusion, no "such as"; a new entry needs a panel vote (Min).
> - The help must spell out the pair `Int.from` -> `T: Into[Int]` (Web).
> - A binder-only bound states `Trait[T] for Concrete` only through a mirror trait (Into, TryInto); the spec says this limit (PLT).
> - Diagnostic chores: the `T.from` help prints `[T: From]` with no type argument; a fn `where` gives "fn f has no body"; NoConversionImpl help suggests `.to_string()`; `==` on unbounded T gives a bare TypeError.
> - Out of scope (AI/ML): does `From[T] for U` imply `TryFrom[T] for U`?
>
> Reply to team-lead with your eight votes.

| Question | Result |
|----------|--------|
| Q1 | A, 6-0 |
| Q2 | A, 6-0 |
| Q3 | A, 6-0 |
| Q4 | A, 6-0 |
| Q5 | A, 6-0 |
| Q6 | B, 6-0 |
| Q7 | A, 6-0 |
| Q8 | A, 6-0 |

6-0 on every question; unanimous fast path (no owner sign-off needed). Systems moved from its own option B to A on Q5. DevOps moved from its own option A to B on Q6. Every seat raised the same concern on Q6: a deep generic stack prints a long chain of notes. Minimalism raised that the Q4 clause "an impl that holds for every T" could let the reflexive `From[X] for X` prove `T.from(a)`, against Q5; the Final Spec states the two lookups to settle this. The votes follow, word for word.

- **Systems:**

> Sys Phase C votes. My summary: A on Q1, Q2, Q3, Q4, Q5, Q7 and Q8, and B on Q6.
>
> Q1: A
> Reasoning: Today a library body passes `blink check` and then fails at a user's mono, at a line the user did not write. That makes the prebuilt archive and the obj cache give a verdict that depends on instance. Solving at the definition does not change codegen: the bounded form still monomorphizes to one direct call per instance.
> Concern: The rigid-T impl search must give the same result as the E0301 overlap rules, or a body accepted at check could still pick a different impl at mono.
>
> Q2: A
> Reasoning: `T: Into[Int]` is exactly the fact `Int: From[T]`, it works today, and it lowers to the same direct call. A fn `where` would add a second spelling that can express nothing new.
> Concern: Users from Rust will type `where Int: From[T]` and get "fn f has no body". That diagnostic chore must land with this, or the rule reads as a parser bug.
>
> Q3: A
> Reasoning: Without TryInto, the new E0306 has no fix a user can write. The workaround is a converter closure: an indirect call that the panel then has to hope mono inlines. TryInto exactly mirrors Into, so it adds no new concept.
> Concern: Auto-derived TryInto must not also derive from From through TryFrom implicitly (the out-of-scope question), or two paths will give E0301 overlap.
>
> Q4: A
> Reasoning: A rule for conversions only leaves the same "check passes, mono fails" hole open for operators, `==` and interpolation. Mono or lowering should then never fail on a trait lookup. Any such failure is a true ICE, and that is the project goal.
> Concern: The scope is wide. Some current generic bodies in lib/std and src may depend on per-instance resolution, and the migration could be bigger than this ticket assumes.
>
> Q5: A
> Reasoning: I change my position from my own option. `[T: From[T]]` names a bound that the reflexive impl already gives, so it is a strange help. The true fix is to drop the no-op call, and DevOps's help says that.
> Concern: The redundant-call help must fire only when the argument already has type T. For `T.from(3)` the help must still name a bound (`[T: From[Int]]`).
>
> Q6: B
> Reasoning: Nested generics are the normal case (a std wrapper calls an inner helper that holds the Ptr[T]). Under A, the primary points at a call that gives the user no clue which inner path made the instance. One note for each generic call is a bounded chain, as long as the generic call depth.
> Concern: With deep generic stacks the notes get long. Cap or fold them past a few levels.
>
> Q7: A
> Reasoning: A closed list of representation facts is the only form a checker and a reader can audit. "such as" invites the next gap to hide behind the sentence. The test: if a bound on T could fix it, it is not per-instance.
> Concern: The list must name "FFI layout facts" exactly enough that it does not grow by drift into another open "such as".
>
> Q8: A
> Reasoning: One spelling of the bound everywhere: binder form on fn and impl. `where Int: From[T]` stays valid in an impl, so nothing breaks.
> Concern: When the impl binder already has a long bound list, inserting `Into[Int]` into it must give a well-formed `[T: A + Into[Int]]` edit, not a second `[T: ...]`.

- **Web/Scripting:**

> Web seat, Phase C votes.
>
> Q1: A
> Reasoning: `a.into()` already fails in the body, so `Int.from(a)` must fail the same way. The error points at code the user wrote, not at a mono instance name such as `f[Str]`. A check that passes until the first caller exists surprises users and creates Stack Overflow questions.
> Concern: the help must spell out `Int.from` -> `T: Into[Int]`, or users will not see why a `from` call needs an `Into` bound.
>
> Q2: A
> Reasoning: There is one place to write a bound and one fix for the help to offer. "T can be turned into Int" reads like every other bound. A fn `where` with a concrete type on the left is a second syntax for one rare case, and users would ask which form to use, the same question Rust users ask.
> Concern: some relations can only be written through a mirror trait (Into, TryInto). A user who needs a third relation will find no way to write it.
>
> Q3: A
> Reasoning: To a user, `from` and `try_from` are one feature, so they must behave the same. Option B gives an error that nothing the user writes can fix, and "pass a converter in" is not something a JS or Python developer will think of.
> Concern: users may start to write `impl TryInto` themselves. The error for that must say "implement TryFrom".
>
> Q4: A
> Reasoning: "A generic body may use only what its bounds prove" is one rule that can be taught in five minutes. A list limited to conversions would leave `==` and interpolation as the next tickets that pass check and fail later.
> Concern: more existing generic code breaks at once, including code in lib/std. The rollout must fix lib/std in the same change.
>
> Q5: A
> Reasoning: The useful fix is to delete the call. A help that tells the user to add `[T: From[T]]` makes them add a bound that is always true, which teaches the wrong thing.
> Concern: in a longer body, `a` may have been reassigned or may be a different value, so the help must name the argument exactly as written.
>
> Q6: B
> Reasoning: B is A plus the call chain for nested generics. Without the chain, "the call that made the instance" is not clear when that call is itself inside a generic body. Rust and TS users already read "required by" chains.
> Concern: deep nesting can print long chains; cap or fold them after a few notes.
>
> Q7: A
> Reasoning: The vague "such as" let this gap through. A closed list with the exclusion stated means a reader knows which errors can come per instance and which come from the body.
> Concern: a real per-instance rule we did not list (for example a future layout fact) will need a panel vote before it can be added.
>
> Q8: A
> Reasoning: The fix goes in the same place for a fn and an impl, so users learn one place. The where form stays valid for anyone who wants it, but the help offers one fix.
> Concern: an impl that already has a long where clause may get a binder bound that does not match its style. That is acceptable.

- **PLT:**

> PLT, Phase C ballot.
>
> **Q1: A**
> Reasoning: In the body, T is rigid, and the obligation `From[T] for Int` is neither proved by a bound nor by an impl that holds for every T. So the body is ill-typed at its definition. That is a property of the function, not of its callers. B leaves a reachable mono failure, and it gives different verdicts for check and build.
> Concern: A body that the program only ever uses at instances that work (for example only `f(3)`) now fails. Users will feel parametricity as friction until the help makes the fix obvious.
>
> **Q2: A**
> Reasoning: Into is auto-derived and never user-implemented, so `T: Into[Int]` holds exactly when `From[T] for Int` holds. The binder bound is a complete proof of the obligation, with no new syntax. Adding a fn `where` would reopen a decided rule to say a thing that the language can already say.
> Concern: Users from Rust will type `where Int: From[T]` and hit the parse error "fn f has no body", which is misleading until that diagnostic chore lands.
>
> **Q3: A**
> Reasoning: TryInto is sound by the same argument as Into: users never implement it, so `T: TryInto[U]` is equivalent to `TryFrom[T] for U`. Without it, E0306 has no help a user can apply, and the error is true but cannot be fixed. That is worse than either alternative. I drop my Phase A deferral.
> Concern: Refinement types get TryFrom automatically, so TryInto mirrors must also be generated for those impls. If one is missed, a bound that should hold does not.
>
> **Q4: A**
> Reasoning: The rule must be stated over obligations, not over call forms. A list of syntactic forms is how this gap appeared. The solver rule (a bound proves it, or an impl that holds for every T proves it) is the standard parametric rule (Haskell instance resolution under given constraints). It does not depend on which type T is.
> Concern: The "impl that holds for every T" branch must agree with mono's impl selection. With no overlap and no specialization they agree, but a later specialization feature would break this rule without a visible error.
>
> **Q5: A**
> Reasoning: The call through T is a lookup on T and reads bounds only, so it is E0505. B's help `[T: From[T]]` adds a bound that always holds just to make an identity call legal, which is noise. A gives the fix that is correct and removes the call.
> Concern: The help must apply only when the argument's type is exactly T. If it also fires on `T.from(b)` with `b: U`, it would give a wrong fix.
>
> **Q6: B**
> Reasoning: An instance chain through nested generics is the actual derivation of the judgment. The only place a user can change T is the first call whose type arguments contain no binder, so that is the primary. The notes give the full path, so the user can see why the inner rule fired. A drops the middle frames, and C points at code the user may not own.
> Concern: Deep generic stacks could flood the output with notes. Cap the notes and elide the middle frames past a fixed count.
>
> **Q7: A**
> Reasoning: Only facts that no bound can state belong to the per-instance judgment. Anything a trait can state must be judged once in the body, or parametricity is not normative. The list must be closed and the exclusion explicit. The "such as" phrasing is the loophole this ticket found.
> Concern: "FFI layout facts on T" must be enumerated in §9.1, not left open, or it becomes the next "such as".
>
> **Q8: A**
> Reasoning: Use one help shape for fn and impl: a bound on the binder. The `where` form is still legal in an impl, so a user who prefers it loses nothing. Offering one machine-applicable fix keeps tooling deterministic.
> Concern: For an impl whose binder already has a long bound list, the binder edit can be hard to read. That is acceptable, but someone will ask for the where form later.

- **DevOps:**

> DevOps seat, Phase C ballot.
>
> Q1: A
> Reasoning: check, build and the LSP give one verdict at the line the user edits. Today's B shows a green editor, then fails in a library body at a call the user cannot see. A error with no caller is the only behavior a language server can show honestly.
> Concern: a library that compiled under B and was never called with a bad type now fails at once, and its authors need the help text to be exact to migrate fast.
>
> Q2: A
> Reasoning: one spelling, one quick-fix edit at the binder, and no reopening of the decided "a fn has no where" rule. The Into mirror reads well in hover and autocomplete.
> Concern: users who come from Rust type `where Int: From[T]` and get "fn f has no body" until the parser chore lands.
>
> Q3: A
> Reasoning: an E0306 whose help names a bound no user can write is the worst diagnostic shape; B ships exactly that. TryInto is a mirror of Into with no new concept, and it makes the help valid on day one.
> Concern: users may try to `impl TryInto` by hand, so the derive-only rule needs its own clear error.
>
> Q4: A
> Reasoning: one rule gives one error family (E0505/E0306) and one help shape, "add [T: Trait] at the binder", everywhere: methods, operators, interpolation, static calls. B leaves `==` on the bare-TypeError path and splits the mental model.
> Concern: "an impl that holds for every T" is harder to explain in a message than "T lacks a bound", so E0306 on `Str.from(xs)` must name the missing blanket impl, not only the bound.
>
> Q5: A
> Reasoning: `[T: From[T]]` is a help that compiles but teaches nonsense, and a quick-fix would insert it on one click. The real fix is to delete the call, and the help should say so.
> Concern: the special help needs its own match on "argument type equals the head", and a slip there could send that wording to other T.from cases where it is wrong.
>
> Q6: B
> Reasoning: B is A plus the full "required by" chain, the same as rustc's instantiation notes. With nested generics, A's single note points at a body that the user also did not write, and the chain lets the LSP link each hop. B reduces to A when nothing nests.
> Concern: deep generic stacks can print long note chains, so cap or fold them past a few hops.
>
> Q7: A
> Reasoning: a closed list keeps impl resolution out of the per-instance path for good, and per-instance errors stay rare and explainable. The "such as" wording in B is how the original gap hid.
> Concern: a real new per-instance fact (for example a size limit) needs a panel vote before it can ship.
>
> Q8: A
> Reasoning: one fix form across fn and impl, so the quick-fix code and the corpus stay uniform. The where form stays legal without advertising a second spelling.
> Concern: in an impl with a long binder list, inserting at the binder can be a less local edit than a where clause, so the quick-fix must place it cleanly.

- **AI/ML:**

> AI/ML seat: Phase C votes on Q1-Q8.
>
> **Q1: A**
> Reasoning: The model has learned "T has only its declared bounds", so it expects this error. It should get it where it wrote the code, at check time, with or without callers. Today the error waits for a caller and then points at the body.
> Concern: Code that ran only because no bad instance existed now breaks. Pre-1.0 this is fine, but the CHANGELOG must say so.
>
> **Q2: A**
> Reasoning: One spelling per fact. If two forms are valid, models pick between them at random, and the decided rule "a fn has no `where`" would gain an exception. `Into[Int]` is already the documented bound for "converts to Int".
> Concern: Users from Rust will write `where Int: From[T]` anyway. That gives the "fn f has no body" parse error today, so the diagnostic chore must land with this change.
>
> **Q3: A**
> Reasoning: An E0306 whose help names no bound a user can write is the worst feedback loop: the model retries, or it invents a `where`. `TryInto` mirrors Into/From exactly, so a model learns it without a new rule.
> Concern: If `From` does not imply `TryFrom`, then `[T: Into[Int]]` does not allow `Int.try_from(a)`. That gap will surprise users and needs its own ticket.
>
> **Q4: A**
> Reasoning: One rule with no exception list is learnable from the spec alone. A From-only special case leaves `==`, interpolation and user static calls as gaps. Models would then have to learn each of those by trial.
> Concern: The "impl that holds for every T" clause needs clear examples. If it does not have them, writers and models will argue about which blanket impls count.
>
> **Q5: A**
> Reasoning: The help `[T: From[T]]` leads the model to add a bound that does nothing and then keep a call that does nothing. "Use `a`" is the correct edit and costs fewer tokens.
> Concern: The help must fire only when the argument type is exactly `T`. For any other argument it must print the full bound, such as `[T: From[Char]]`.
>
> **Q6: B**
> Reasoning: With nested generics, A points at a call whose type arguments still contain a binder, so the location gives no help for the fix. B's chain of notes gives the model each hop, and the primary lands on the call it can change.
> Concern: Deep generic stacks make long chains. Cap or collapse the notes, or the output costs too many tokens.
>
> **Q7: A**
> Reasoning: An open "such as" is how this gap was hidden in the first place. Readers and models stretch it to cover the next case. A closed list that states its exclusion cannot be stretched.
> Concern: A real per-instance fact that is not on the list will be found later, and it needs a panel vote to add. The list must be complete when it ships.
>
> **Q8: A**
> Reasoning: The help shows the same spelling in a fn and in an impl, so the model needs no context switch. `where` stays for left sides that are not a binder, such as `where Box[T]: Eq`.
> Concern: Users may read the help as saying that `where T: Into[Int]` is wrong in an impl. The spec should say that both forms are valid and that the help shows one.

- **Minimalism:**

> Min Phase C votes: Q1 A, Q2 A, Q3 A, Q4 A, Q5 A, Q6 B, Q7 A, Q8 A. My Q4 vote carries a concern about how it fits with Q5.
>
> Q1: A
> Reasoning: The decided rules already require this: one verdict whether or not an instance exists, and a mono failure is an ICE. B keeps an exception the spec does not allow, and it reports the error at a body line the caller cannot fix.
> Concern: Code that compiles today with this shape breaks. Pre-1.0 makes that acceptable, but the CHANGELOG must say so.
>
> Q2: A
> Reasoning: One fact gets one spelling. Into is auto-derived from From, so `T: Into[Int]` proves exactly `From[T] for Int`. A fn `where` adds grammar only to say the same thing a second way.
> Concern: A bound like `Trait[T] for Concrete` that has no mirror trait cannot be written on a fn. The spec must state that limit and not let it grow by habit.
>
> Q3: A
> Reasoning: TryInto only completes a pair that already exists (From/Into), so it is not new surface. Without it, the E0306 has no help a user can apply, and an error with no fix is worse than the gap. B leaves a known hole to a follow-up and tells users to write a workaround.
> Concern: Users may try to implement TryInto by hand. It must be refused the same way a hand-written Into is.
>
> Q4: A
> Reasoning: One rule ("every obligation is solved at the definition") is smaller than a list of covered call shapes, and B leaves the next gap open for the next ticket. The compiler can close each shape as a bug against one clear rule.
> Concern: The clause "or an impl that holds for every T proves it" also lets the blanket reflexive `From[X] for X` prove `T.from(a)`. That contradicts Q5's "stays E0505". The writer must make the two agree, either by stating the reflexive case outright or by accepting it.
>
> Q5: A
> Reasoning: The help should give the real fix, and the real fix is `a`. Offering `[T: From[T]]` teaches users to write a bound that is always true and does nothing.
> Concern: The help has to detect the identity case exactly (argument type == head == T), or it will tell users to "use a" in places where that is wrong.
>
> Q6: B
> Reasoning: With nested generics, A's "the call that made the instance" is a generic call that still has a binder, so it names nothing the user can act on. The first call with concrete types is the one the user wrote. The notes in between cost nothing new.
> Concern: Deep generic chains produce long note lists. A cap with "... N more" may be needed later. That is a diagnostic chore, not spec.
>
> Q7: A
> Reasoning: Today's "such as" turns the sentence into an open escape hatch to the C++ template model, and that is the gap this ticket found. A closed list with a stated exclusion, where any new entry needs a panel vote, keeps it small.
> Concern: "FFI layout facts on T" is itself vague. The writer must list them by name and not write a category.
>
> Q8: A
> Reasoning: The help teaches one form, the same form a fn uses. The `where` form stays legal in an impl, but advertising it creates two spellings and invites a style lint.
> Concern: In an impl whose bound has no mirror trait, only `where` works, so the help must fall back to `where` in exactly that case and in no other.

### Final Spec

- **Two lookups (Q4 with Q5, writer note):** a member looked up on `T` (`T.from(x)`, `T.default()`, `a.m()` with `a: T`) comes from the bounds of `T` only; no impl gives `T` a member, so the reflexive `From[T] for T` never makes `T.from(a)` legal (E0505). Each other trait obligation in a generic body (a static call through a concrete head, a call to a function with a bound, an operator, `==`, an interpolation) is proved by a bound on `T` or by an impl that holds for every `T`, or it is E0306 at the expression that needs it. Neither lookup is an exception to the other, and both are parametric. The verdict holds for each instance because impls do not overlap and Blink does not specialize (E0526, §3.6 *No Impl Overlap*).
- **Q1 (A, 6-0):** `fn f[T](a: T) -> Int { Int.from(a) }` is `error[TraitBoundNotSatisfied]` (E0306) at `Int.from(a)`, at check time, with or without callers, with the help `[T: Into[Int]]`. Callers add no error, and no instance reports one. The same holds for `Str.from(a)` and each `Concrete.from(t)`.
- **Q2 (A, 6-0):** the bound is `[T: Into[Int]]` on the binder; a fn has no `where`. `fn f[T: Into[Int]](a: T) -> Int { Int.from(a) }` is ok; `f(3)` gives 3, and `f("x")` is E0306 at the call. It is sound because users never implement `Into`, so `T: Into[U]` holds exactly when `From[T] for U` holds.
- **Q3 (A, 6-0):** `TryInto[T]` is auto-derived from `TryFrom`, with `fn try_into(self) -> Result[T, ConversionError]`, and refinement types get the mirror too. Users never implement it; a hand-written impl is a compile error whose help says to implement `TryFrom`. `Int.try_from(a)` with no bound is E0306 with the help `[T: TryInto[Int]]`; with the bound, `g2(3)` gives `Ok(3)`. Not decided: whether `From[T] for U` also gives `TryFrom[T] for U`.
- **Q4 (A, 6-0):** every trait obligation in a generic body is solved at the definition. `fn eq[T](a: T, b: T) -> Bool { a == b }` is E0306 at `==` with the help `[T: Eq]`. `Str.from(xs)` with `xs: List[T]` is ok only when an impl `From[List[U]] for Str` holds for every `U`; else E0306, and the error names the missing impl. The codes that the spec already gives stay: `Display` is E0523, a `Map` key with no `Hash` bound is E1400, and a conversion whose source type holds no type parameter is E0312.
- **Q5 (A, 6-0):** `fn r[T](a: T) -> T { T.from(a) }` is E0505 at `T.from`, with the help "`a` already has type `T`; use `a`". That help fires only when the argument has type `T` exactly; `fn k[T](x: Int) -> T { T.from(x) }` is E0505 with the help `[T: From[Int]]`.
- **Q6 (B, 6-0):** a per-instance error has its primary location at the first call whose type arguments hold no type parameter. It adds one note for each generic call in between, and one note at the body line that holds the rule. The compiler may fold a long chain; the spec fixes no cap.
- **Q7 (A, 6-0):** the per-instance sentence becomes a closed list. It has one entry: the type argument of `Ptr[T]` (`InvalidPtrTypeParam`, E0810, §9.1.1). It never covers trait or impl resolution: methods, static calls, conversions, operators, `==`, interpolation and `Hash` for a `Map` key. The list is closed; a new entry is a change to the spec.
- **Q8 (A, 6-0):** in an impl body the help writes the binder form, `impl[T: Into[Int]]`, and adds to a bound list that exists (`[T: A + Into[Int]]`). `where T: Into[Int]` and `where Int: From[T]` stay valid in an impl, and the help does not offer them. The help writes a `where` item only when no mirror trait states the obligation.
- **Limit (writer note):** a bound on a binder states `Tr[T] for Concrete` only through a mirror trait, and `Into` and `TryInto` are the only mirrors. For a user trait, the user puts the bound on `T` in another shape. In an impl, a `where` clause can state any such obligation.
- **Out of scope:** whether `From` implies `TryFrom`; the diagnostic chores that the panel named (the parse error "fn f has no body" for a fn `where`, the `[T: From]` help with no type argument, the `.to_string()` help on NoConversionImpl, and `==` on an unbounded `T` as a bare TypeError).
