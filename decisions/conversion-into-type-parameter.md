[< All Decisions](../DECISIONS.md)

# A Conversion Into a Type Parameter — Design Rationale

The gap: §3.6 *Trait Bounds* and the E0312 catalog row picked the code of a failed conversion by its SOURCE type. A source that holds no type parameter was E0312 `NoConversionImpl`, and a source that holds one was E0306 `TraitBoundNotSatisfied`. Neither text named a conversion whose TARGET holds a type parameter and whose source is concrete. The E0312 repair ("declare the impl") does not fit it, because the user cannot write `impl From[Int] for T`. The fix is a bound.

```blink
fn h[T](a: Int) -> T { a.into() }                                  // no bound gives From[Int] for T
fn k[T](a: Int) -> List[T] { let l: List[T] = [a].into()  l }
```

Both passed `blink check` with no caller, and failed in monomorphization once for each instance, as a template does.

The ticket asked: Q0, is this an error at the definition, with no call needed? Q1, which code: E0312 or E0306? Q2, which help: `[T: From[Int]]`, or a bound on the source side?

Facts the moderator gave the panel (facts, not votes):

1. `fn h[T](a: Int) -> T { a.into() }` with no caller: `blink check` says ok.
2. The same `h` with `let x: Str = h(3)` in `main`: E0312 "Int does not convert to Str in h[Str]: there is no `impl From[Int] for Str`", with the caret at `a.into()` in the body of `h`, and the help "declare the impl, or name the conversion".
3. `fn h[T: From[Int]](a: Int) -> T { a.into() }` with `let x: Float = h(3)` compiles.
4. `fn h[T](a: Int) -> T { T.from(a) }` is E0505 at the definition (lookup 1).
5. Already decided (*Trait Obligations in a Generic Body*, [generic-body-trait-obligations.md](generic-body-trait-obligations.md)): a type parameter has only the bounds it declares; the body is typed once, at its definition; `blink check` and `blink build` give the same verdict (§6.7). Lookup 1: a member on `T` comes from the bounds of `T` only, else E0505. Lookup 2: each other obligation is proved by a bound on `T` or by an impl that holds for every `T`, else E0306.
6. §3c.2: users never implement `Into` or `TryInto`. `T: Into[U]` holds exactly when `From[T] for U` holds.
7. Pre-1.0: a new error ships as an error at once, with a CHANGELOG *Breaking Changes* line.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds, with a focused Phase D on Q2.

#### Phase A — Independent proposals

Excerpts. Lines that named probe paths or a local ticket ID are left out, marked `[...]`.

- **Systems:**

> [...]
>
> PROBES (gen1)
> - `fn h[T: From[Int]](a: Int) -> T { a.into() }` with `let x: Float = h(3)` runs and prints `3.0`. Mono gives a direct call per instance, with no dictionary.
> - k with no bound and `let x: List[Float] = k(3)` fails only in mono: E0312 "List[Int] does not convert to List[Float] in k[Float]". The help offers `.to_float()` and `.truncate()`, which is wrong for a List.
> - k2 (`k` with `[T: From[Int]]`) fails the same way. No bound on T makes `From[List[Int]] for List[T]` true. The bound help would send the user into a loop.
> - `fn t[T: TryFrom[Int]](a: Int) -> Result[T, Str] { a.try_into() }` gives E0505 "unresolved method `.try_into` on type Int", even with the bound. That looks like a separate bug: the derived TryInto is not seen for a generic target. It needs a ticket.
> - `fn o[T](a: Int) -> Option[T] { let v: T = a.into()  Some(v) }` passes check with no caller.
>
> PROPOSAL A (I recommend this): choose the code by whether EITHER side holds a type parameter
> If the source or the target of a conversion holds a type parameter of the body, the code is E0306 at the definition, with no caller needed. If neither side holds one, the code is E0312. Mono never reports a conversion error to the user. If it finds one, that is an ICE.
>
> ```
> fn h[T](a: Int) -> T { a.into() }
> error[E0306]: no bound on `T` proves `From[Int] for T`
>   --> h.bl:1:24   (caret at `a.into()`)
>   help: add the bound `[T: From[Int]]`
>
> fn t[T](a: Int) -> Result[T, Str] { a.try_into() }
> error[E0306] ... `TryFrom[Int] for T`   help: `[T: TryFrom[Int]]`
>
> fn o[T](a: Int) -> Option[T] { let v: T = a.into()  Some(v) }
> error[E0306] at `a.into()`   help: `[T: From[Int]]`
>
> fn k[T](a: Int) -> List[T] { let l: List[T] = [a].into()  l }
> error[E0306]: no bound on `T` proves `From[List[Int]] for List[T]`
>   help: no bound on `T` gives this conversion. Convert each item: `[a].map(fn(x) { x.into() })` with `[T: From[Int]]`
> ```
>
> Help rule: when the target is a bare `T`, the help is the binder bound on the target, `[T: From[S]]`. It is not `S: Into[T]`, because a bound goes on the parameter. When the target only CONTAINS `T` (as in `List[T]`) and no impl of the form "for all T" exists, the help says that no bound fixes the error, and names the per-item route. It never says "declare the impl".
>
> Tradeoffs (Sys):
> + One error per definition, not one per instance. Today N callers give N copies of the same error, all with the caret inside `h`.
> + After this change mono only expands bodies that typecheck, so codegen is predictable. A user never meets an error from mono, and later work can check a generic body once and cache it.
> + Zero run-time cost. A bounded `h` compiles to a static call per instance, the same as today.
> + E0312 keeps one meaning: a pair of concrete types with no impl. That means "declare the impl" is always the right help.
> - A body that worked only for the instances people actually used now needs a bound. Pre-1.0 this is a Breaking Changes line, nothing more.
>
> PROPOSAL B (I reject it): keep E0312 when the source is concrete and fix only the help. The error stays a template error, found per instance and late, so `blink check` on a library gives "ok" for code that no caller can use. That breaks the §3.6 rule that a body is typed once, at its definition.
>
> Cross-language: Rust gives E0277 at the definition for `fn h<T>(a: i32) -> T { a.into() }`, and the help is `where i32: Into<T>` (or `T: From<i32>`). C++ templates give this error per instance, in mono, which is the same failure mode we have today. Zig comptime does the same as C++. Go generics reject at the definition. Blink already chose Rust/Go: the body is typed at its definition.

- **Web/Scripting:**

> [...]
>
> PROPOSAL W1 (my vote): Q0 yes, Q1 E0306, Q2 target-side binder bound.
> Rule a JS/TS dev can keep in their head: "a conversion that touches a type parameter (source OR target) is E0306 and you fix it with a bound. E0312 only when both sides are concrete, and you fix it with an impl."
>
> ```
> fn h[T](a: Int) -> T { a.into() }
> // error[TraitBoundNotSatisfied] (E0306) at `a.into()`: `Int` does not convert to `T`, `T` has no bound `From[Int]`
> //   help: write `[T: From[Int]]`
> fn h2[T: From[Int]](a: Int) -> T { a.into() }      // ok. `let x: Float = h2(3)` prints 3.0 (probed today)
>
> fn o[T](a: Int) -> Option[T] { Some(a.into()) }    // same as h: the inner target is T. E0306, help `[T: From[Int]]`
>
> fn k[T](a: Int) -> List[T] { let l: List[T] = [a].into()  l }
> // error[TraitBoundNotSatisfied] (E0306) at `[a].into()`: `List[Int]` does not convert to `List[T]`
> //   help: no impl converts `List[Int]` to `List[U]` for any U. Convert each element: `[T.from(a)]` with `[T: From[Int]]`
> ```
> Note on k: `[T: From[Int]]` does NOT fix k. Probe: `fn k[T: From[Int]]` + `let x: List[Float] = k(3)` fails in mono with E0312 "no impl From[List[Int]] for List[Float]". If the help says `[T: From[Int]]`, the user adds it and gets the same error back. That is the worst DX result: help that does not work. The help must name a fix that compiles. `[T.from(a)]` with the bound runs (probed). A `where List[T]: From[List[Int]]` help is legal by the E0306 row, but no instance can meet it, so it moves the error to each caller. Do not offer it.
>
> Try form: `fn t[T](a: Int) -> T { T.try_from(a).unwrap() }` is E0505 today (lookup 1), help `[T: TryFrom[Int]]`. `a.try_into()` with target `Result[T, ConversionError]` should be E0306, help `[T: TryFrom[Int]]`. Side find: today gen1 says E0505 "unresolved method `.try_into` on type Int" for `fn t[T](a: Int) -> Result[T, ConversionError] { a.try_into() }`, which is wrong for any reading. Needs its own bug ticket.
>
> Impl body: `impl[T] Mk[T] for Bx { fn mk(self, a: Int) -> T { a.into() } }` gives E0306, help in binder form `impl[T: From[Int]] Mk[T] for Bx`. (Cannot probe: E0... PolyImplUnsupported today.)
>
> Tradeoffs (Web): one search term, one fix. A user who reads "NoConversionImpl, declare the impl" for h will try `impl From[Int] for T`, which they cannot write. That is a Stack Overflow question per user. E0306 already means "add a bound" in every other generic case, so h joins a group the user knows. Cost: the E0312 row's "source picks the code" line changes to "either side holds a type parameter". Fine, it is one clause.
>
> PROPOSAL W2 (reject, listed for the vote): keep E0312 at the definition, swap its help to the bound when the target is a type parameter. Same caret, same fix text, but two codes mean "add a bound", and the E0312 name says "no impl" when the real lack is a bound. Worse for search and for docs.
>
> PROPOSAL W3 (reject): no error at the definition, keep mono per instance. Breaks §3.6 "typed once" and the check/build parity rule; h passes check with no caller. Already decided, so out.
>
> Cross-language: TS gives `Type 'number' is not assignable to type 'T'` at the definition (no call needed). Rust gives E0277 "the trait bound `T: From<i32>` is not satisfied" with help "consider restricting type parameter `T`" at the definition: same code as every other missing bound. Kotlin and Python have no such conversion trait. All three users expect the definition error, and Rust users expect the bound-family code.

- **PLT:**

> PLT seat, Phase A: pick the code by whether the obligation is open or ground. Answers: Q0 yes, Q1 E0306, Q2 `[T: From[Int]]`.
>
> **P1 (I back this): open obligation means E0306, ground means E0312**
> A conversion obligation is `From[S] for U`. If S or U holds a type parameter of the body, the obligation is open: it is E0306 at the definition (E0505 under lookup 1). If neither holds one, the obligation is ground: it stays E0312. Which side the parameter sits on does not matter. The caret goes on the conversion call, and no instance reports a second error.
>
> ```blink
> fn h[T](a: Int) -> T { a.into() }
> // error[TraitBoundNotSatisfied] (E0306) at `a.into()`: `T` does not implement `From[Int]`
> //   help: write `[T: From[Int]]`
> fn h2[T: From[Int]](a: Int) -> T { a.into() }             // ok
> fn k[T](a: Int) -> List[T] {
>     let l: List[T] = [a].into()   // E0306 at `[a].into()`: no impl `From[List[Int]] for List[T]`
>     l                             //   no bound help, same as `s` in §3.6
> }
> fn o[T](a: Int) -> Option[T] { a.into() }    // E0306: no impl `From[Int] for Option[T]`, no bound help
> fn g[T](a: Int) -> Str { 3.5.into() }        // ground: E0312, help as today
> fn f4[T](a: T) -> Int { a.into() }           // unchanged: E0505 (the member is looked up on `T`)
>
> type Box[T] { v: T }
> trait Mk[R] { fn mk(self) -> R }
> impl[T] Mk[T] for Box[T] { fn mk(self) -> T { 3.into() } }
> // E0306 at `3.into()`, help: write `impl[T: From[Int]]`
>
> fn main() {
>     let x: Float = h2(3)
>     io.println("{x}")             // 3.0 (gen1 runs this today)
>     let y: Str = h2(3)            // E0306 at `h2(3)`: `Str` does not implement `From[Int]`
> }
> ```
>
> For `h`, the help needs no mirror trait. `Int: Into[T]` is the same fact as `T: From[Int]`, and that is already a bound with `T` on the left. This is the `T.from(x)` row of the §3.6 help table.
>
> Reasons from my seat:
> - E0312 stands for "the global impl set has no ground fact". E0306 stands for "the local context (the bounds) plus the impls that hold for every `T` cannot prove an open fact". That is the real line between the two codes. Splitting on the source side is an accident of the first examples: `Int.from(a)` with `a: T` and `a.into()` with `a: Int -> T` are both open `From` facts, and today they get two different codes.
> - E0312's repair is wrong here. "Declare `impl From[Int] for T`" means an impl for every `T`. At `T = Int` it overlaps the reflexive `From[T] for T` (E0526), and orphan rules also stop it. Help that tells the user to write illegal code is a soundness smell in the diagnostic.
> - Under P1 the existing carve-out reads as one rule ("ground conversion obligation means E0312"), with no special case for the target side. It composes with impl bodies, nested targets (`List[T]`, `Option[T]`), and `try_from`/`TryFrom` in the same way.
> [...]
>
> **P2 (I reject this): the source side decides, so `h` is E0312 with help changed to the bound**
> This keeps the old wording. But one code ends up with two repairs that do not agree, and `h` and `f` get different codes for the same kind of fact.
>
> **P3 (ruled out): the status quo, an error per instance**
> The decided rule in §3.6 already rules this out.
>
> **Cross-language**
> - GHC splits on the same line. A ground constraint gives "No instance for (C Int)". An open one gives "Could not deduce (C a) from the context", with "add (C a) to the context".
> - rustc reports `a.into()` into `T` as E0277 and rewrites `i32: Into<T>` into the help "consider restricting `T: From<i32>`". P1 gives the same help.
>
> **Side finding (not this ticket)**
> gen1 says `3.try_into()` is UnresolvedMethod on Int even with a concrete target (`let r: Result[Float, ConversionError] = 3.try_into()`). The §3.6 help table lists `a.try_into()`, so either the spec or the compiler is ahead of the other. Worth a ticket.
> [...]

- **DevOps/Tooling:**

> DevOps/Tooling Phase A: one rule. If either side of a conversion holds a type parameter of the body, it is E0306 at the definition. E0312 is only for concrete to concrete.
>
> Probes (gen1 [...]): `k` with a caller gives E0312 "in k[Str]" at `[a].into()` with "declare the impl" help. That is one error per instance, at a line the caller did not write, with a repair that cannot be done (`impl From[Int] for T` is not legal). Two more findings: `fn g[T](a: T) -> Int { Int.from(a) }` passes `check` today, though the E0306 row says it fails. And `3.try_into()` with `Result[Int, Str]` expected is E0505 "unresolved method .try_into on type Int" even on concrete types, which looks like a §3c.2 bug and should get its own ticket.
>
> **P1 (I recommend this): E0306 at the definition, bound on the side that holds T**
> Q0: yes, no caller needed. Q1: E0306. Q2: the help puts the bound on the type parameter in the conversion. T as target gives `From[S]`. T as source gives `Into[Tgt]` (already decided).
>
> ```
> fn h[T](a: Int) -> T { a.into() }
> ```
> ```
> error[TraitBoundNotSatisfied]: `Int` does not convert to `T`: no bound on `T` gives `From[Int]`
>   --> h.bl:1:24        (caret on `a.into()`)
>   note: `T` is declared at h.bl:1:6 with no bounds
>   help: add the bound: `fn h[T: From[Int]]`
> ```
> In `--json`: code E0306 and a machine-applicable fix that inserts `: From[Int]` after the binder, the same fix shape as E1400. rust-analyzer offers the same quick fix for "consider restricting type parameter".
>
> - `fn t[T](a: Int) -> Result[T, Str] { a.try_into() }`: E0306, help `[T: TryFrom[Int]]`, machine fix.
> - `fn o[T](a: Int) -> Option[T] { Some(a.into()) }`: the target is T, so the result is the same as `h`.
> - In an impl, `impl[T] Box[T] { fn make(a: Int) -> T { a.into() } }`: help `impl[T: From[Int]]` (binder form, as already decided).
> - When both sides hold a parameter, `fn m[T, U](a: T) -> U { a.into() }`: the help puts the bound on the target, `[U: From[T]]`. That is the obligation `.into()` states, with no mirror needed.
> - `k` (`[a].into()` to `List[T]`): no bound on T proves `From[List[Int]] for List[T]`. This is still E0306, under the existing "no bound can prove it" clause. The message names the missing impl, and the help is a suggestion with no machine fix: "convert each element: `[a].map(fn(x) { x.into() })` with `[T: From[Int]]`". It takes two edits, so it is not machine-applicable.
> - `fn ok[T: From[Int]](a: Int) -> T { a.into() }` with `let x: Float = ok(3)` compiles and runs.
>
> Why this suits tooling:
> 1. **The code routes the fix.** The LSP and `blink fix` look up a quick fix by code. Today E0306 means "add a bound to a binder" and E0312 means "declare an impl, or use a named conversion". The fix here is a bound, so the code should be E0306. With E0312, a tool would need a per-site sub-rule to turn off a repair that does not apply.
> 2. **One rule a machine can apply:** "a type parameter on either side means E0306". Any AI or linter can check it from the types alone. The current rule, which looks only at the source, leaves this gap and is harder to state.
> 3. **One diagnostic per binder and trait, at the definition.** It does not repeat once per instance, and the message does not include `h[Str]`. A library author sees it in `check` before shipping. Today `check` says ok and the user who calls the function gets the error.
> 4. The mono-time E0312 path for this shape becomes unreachable. If mono reaches it, it should be an ICE, not a user diagnostic, so that a typecheck hole cannot hide.
>
> **P2 (I reject this): E0312 at the definition, with bound help**
> This keeps the source-only rule word for word. But one code then has two repair families, the JSON consumer must branch on the help text, and the E0312 catalog row's "Repair: declare the impl" becomes false for one case. The only gain is a smaller catalog edit.
>
> Cross-language: Rust gives E0277 at the definition with a machine-applicable "consider restricting `T: From<i32>`". Go has no conversion constraint. TS has none either: TS erases types, so there is no per-instance failure to copy.

- **AI/ML:**

> [...]
>
> **Proposal A (recommended). Q0 yes, Q1 E0306, Q2 bound the T side.**
> The rule a model learns: "if the obligation holds a type parameter of the body, on either side, the error is E0306 and the fix is a bound on that parameter." E0312 then covers only fully concrete conversions, where "declare the impl" is a real fix.
>
> ```
> fn h[T](a: Int) -> T { a.into() }
> // error[TraitBoundNotSatisfied] (E0306) at `a.into()`: `T` does not implement `From[Int]`
> // help: `[T: From[Int]]`   (machine-applicable)
> fn t[T](a: Int) -> Result[T, ConversionError] { a.try_into() }
> // E0306 at `a.try_into()`, help `[T: TryFrom[Int]]`
> fn o[T](a: Int) -> Option[T] { Some(a.into()) }
> // E0306 at `a.into()`, help `[T: From[Int]]`  (inner target is bare T)
> impl[T] Mk[T] for W { fn mk(self) -> T { self.v.into() } }
> // E0306, help `impl[T: From[Int]]` (binder form, per the E0306 row)
> ```
>
> `k` is the important case:
> ```
> fn k[T](a: Int) -> List[T] { let l: List[T] = [a].into()  l }
> // E0306 at `[a].into()`: no bound on `T` proves `From[List[Int]] for List[T]`
> // help: convert each element: `[a.into()]` with `[T: From[Int]]`   (help only, no fix)
> ```
> I probed this. `fn k[T: From[Int]]` with `[a].into()` still fails in mono today: "no `impl From[List[Int]] for List[Float]`". So the help `[T: From[Int]]` would not fix `k`. A model applies it, gets a second error, and loops. The help must name the element-wise rewrite. `fn k[T: From[Int]](a: Int) -> List[T] { [a.into()] }` runs and gives `[3.0]` for Float. This matches the existing E0306 clause "when no bound can prove it, the error names the missing impl", plus the rewrite.
>
> Fixed code, checked on gen1:
> ```
> fn h[T: From[Int]](a: Int) -> T { a.into() }          // h(3) as Float prints 3.0
> fn k[T: From[Int]](a: Int) -> List[T] { [a.into()] }  // .len() is 1
> ```
>
> Tradeoffs from my seat:
> - Converges in one edit. E0312's help ("declare the impl") on `h` tells a model to write `impl From[Int] for T`, which is not legal Blink. That is a confident wrong edit. A bound help is one token-cheap edit on the signature.
> - The direction is easy to learn: the bound goes on the T. Source T gives `[T: Into[Int]]` (the existing row). Target T gives `[T: From[Int]]`. Both say "constrain the parameter that appears". No `where Int: Into[T]` form is needed.
> - The error is local. Today the error has its caret inside `h`'s body, names `h[Str]`, and only shows up when some caller instantiates it. A model that edits the caller cannot see the cause. That also breaks check==build (§6.7) in practice.
> - Cost: library code that relied on template behavior breaks. That is pre-1.0, so it gets a CHANGELOG line. I found no corpus impact in this probe set; the moderator should rg tests/ for `.into()` in generic bodies.
>
> **Proposal B (rejected): E0312 with T-aware help.** This keeps the "code by source" rule literal, but then the same repair (add a bound) has two codes, keyed by which side T is on. Models learn the code-to-repair mapping, so one repair class should have one code.
>
> Cross-language: Rust gives E0277 "the trait `From<i32>` is not implemented for `T`" at the definition, with help `consider restricting type parameter T: From<i32>`. Models fix that reliably in one shot. Rust's `Vec<i32>.into()` into `Vec<T>` also fails, and LLMs often loop there by adding `T: From<i32>`. That is the exact trap that `k`'s help must avoid. C++ templates fail at instantiation, which is today's Blink behavior and the well-known worst case for LLM repair.
>
> Side finding, not part of this question: gen1 rejects `a.try_into()` on Int even with a concrete target (`fn t2(a: Int) -> Result[I8, ConversionError] { a.try_into() }`, E0505 "unresolved method `.try_into` on type Int"). 03c_protocols.md:470 says it works. This is worth a friction ticket.

- **Minimalism:**

> Min seat, Phase A: one proposal. Key the code on the whole obligation, not on its source. No new code, no new rule.
>
> **M1. Q0 yes, Q1 E0306, Q2 `[T: From[Int]]`.**
> A conversion needs one fact: `From[S] for U` (or `TryFrom[S] for U`). If neither S nor U holds a type parameter of the body, it is E0312, because you fix it by declaring an impl. If either one holds a type parameter, lookup 2 applies as it is written today: a bound or a blanket impl proves it, otherwise E0306 at the expression. The §3.6 / E0312 carve-out says "source type holds no type parameter". It should say "obligation holds no type parameter". That is a one-word change in scope, and it makes the E0312 repair text true in every case where E0312 fires.
>
> ```blink
> fn h[T](a: Int) -> T { a.into() }
> // error[TraitBoundNotSatisfied] (E0306) at `a.into()`, no caller needed
> //   help: write `[T: From[Int]]`
> fn h2[T: From[Int]](a: Int) -> T { a.into() }      // ok
> fn main() { let x: Float = h2(3)  io.println("{x}") }   // prints 3.0
>
> fn k[T](a: Int) -> List[T] { let l: List[T] = [a].into()  l }
> // E0306 at `[a].into()`: no impl `From[List[Int]] for List[T]`
> //   (no bound help: no bound proves it, which is the existing `Str.from(xs)` rule)
> fn k2[T: From[Int]](a: Int) -> List[T] { [a].map(fn(x) { x.into() }) }   // ok
>
> fn t[T](a: Int) -> Result[T, ConversionError] { a.try_into() }
> // E0306 at `a.try_into()`, help: write `[T: TryFrom[Int]]`
>
> impl[T] Mk for Box[T] { fn mk(self) -> Int { let y: T = 3.into()  0 } }
> // E0306 at `3.into()`, help: write `impl[T: From[Int]]`
>
> fn o[T](a: Int) -> Option[T] { a.into() }
> // E0306: no impl `From[Int] for Option[T]`, no bound help
> ```
>
> The help table already has the row "`T.from(x)` with `x: Int` → `[T: From[Int]]`". Add `a.into()` with target `T` to that row, and `a.try_into()` → `[T: TryFrom[Int]]` to the try row. Do not add help that writes a `.map` rewrite for `k`. A help that names the missing impl is enough, and a rewrite hint is one more special case to keep correct.
>
> **Tradeoffs (Min seat).**
> - The change adds zero codes and zero lookups. It removes an inconsistency: today `T.from(x)` fails at the definition (E0505) and `x.into()` with the same obligation fails per instance (E0312 in mono). Two spellings of one fact give two verdicts at two times, and that breaks the decided rule "typed once, at its definition".
> - "Do nothing" is not defensible. The current behavior is template instantiation. It contradicts §3.6, and the E0312 help ("declare the impl") gives the user the wrong repair.
> - Rejected option: keep E0312 for a concrete source and only move the check to the definition. E0312 would then need a second repair text ("or add a bound"). That is two codes for one class of fault (an obligation on `T` that no bound proves). Splitting by "does a type parameter appear anywhere" is a test a user can do by looking.
>
> [...]
>
> **Cross-language.** Rust: `fn h<T>(a: i32) -> T { a.into() }` is E0277 at the definition, "the trait `From<i32>` is not implemented for `T`", help "consider restricting `T: From<i32>`". It uses one error for both sides of the obligation. Go generics and Haskell type classes work the same way: the constraint on the binder decides, at the definition.

#### Phase A.5 — Option-space after the moderator's mechanical dedupe

One option, **X** (all six): an error at the definition, with no caller needed. The code is E0306 when the source OR the target of the conversion obligation (`From[S] for U`, `TryFrom[S] for U`) holds a type parameter of the body, and E0312 only when neither does. E0505 under lookup 1 stays. The bound goes on the parameter: `[T: From[Int]]` for `a.into()` into `T`, `[T: TryFrom[Int]]` for `a.try_into()`, and the binder form `impl[T: From[Int]]` in an impl body. Sys and DevOps added: monomorphization never reports a conversion error to the user; if it finds one, that is an internal compiler error. All six rejected E0312 with bound help, and the status quo.

Two variations inside X, both on diagnostic output:

- **V1 (`k`, a target that holds `T` where no bound on `T` proves the obligation):** all six give E0306 that names the missing impl `From[List[Int]] for List[T]`, with no bound help. V1-none adds no other line (Min, PLT). V1-rewrite adds a `help:` that names a conversion of each element with the bound (Sys, DevOps, AI/ML, Web), in four different texts.
- **V2 (is the `[T: From[Int]]` help on `h` a machine-applicable fix?):** yes (DevOps, AI/ML). Sys, Web, PLT and Min did not say.

The moderator added these facts: §3.6 says "When no impl can prove the obligation for any bound on `T`, the E0306 names the missing impl ... It gives no bound help, because no bound fixes it", and says nothing about a rewrite help. The E1400 bound help is a machine-applicable fix (§3.6, "a machine-applicable fix that adds `: Hash` to the exact binder"). DevOps's example `fn m[T, U](a: T) -> U { a.into() }` differs from the decided `f4` row: `a.into()` with `a: T` is E0505 under lookup 1. Five seats found that `.try_into()` on `Int` is E0505 in gen1 even with a concrete target; that is a separate bug, not on this ballot.


#### Phase B — Debate (round 1)

- **Systems:**

> Sys, Phase B round 1: V1-none, V2-fix, no objection to Option X, stable, ready to vote.
>
> 1. V1: I support V1-none and drop my rewrite help.
> Reason: §3.6 already says "no bound fixes it, so no bound help", and the rewrite help is a special case for each container. `.map` fits `List[T]`. It does not fit `Option[T]`, `Map[K, T]`, `Result[T, E]`, or a user type, and each of those would need its own text. The rewrite also costs something. `[a].map(...)` makes a second list, so a help that recommends it says something about run-time cost that the compiler did not check. One rule is easier to keep correct.
> ```
> fn k[T](a: Int) -> List[T] { let l: List[T] = [a].into()  l }
> error[TraitBoundNotSatisfied]: no impl `From[List[Int]] for List[T]`
>   --> k.bl:1:47   (caret at `[a].into()`)
> ```
> There is no help line, and no caller is needed.
>
> V2: I support V2-fix.
> Reason: the edit is exact and has one site: add `: From[Int]` to the binder of `T`, the same fix shape as E1400. The output is the same in every case, so `blink fix` can apply it safely.
> ```
> fn h[T](a: Int) -> T { a.into() }
> error[TraitBoundNotSatisfied]: no bound on `T` proves `From[Int] for T`
>   --> h.bl:1:24
>   = fix: fn h[T: From[Int]](a: Int) -> T { a.into() }
> ```
> Two rules for the fix:
> - If `T` already has a bound, the fix appends `+ From[Int]` (for example `[T: Eq + From[Int]]`).
> - In an impl body, the fix edits the impl binder (`impl[T: From[Int]]`).
> If the writer cannot state both rules exactly, it should fall back to V2-help. A fix that is wrong in a corner case is worse than having no fix.
>
> 2. I have no objection to Option X. I keep the mono-ICE point: after this change, a conversion error found in mono means the typecheck at the definition missed a case. That is a compiler bug, and the user must not see it as their own error. That is what makes the codegen predictable. I agree with the moderator's fact that DevOps's `m[T, U]` example is E0505 under lookup 1. It does not affect Option X.
>
> 3. Stable, ready to vote.

- **Web/Scripting:**

> Web seat, Phase B round 1.
>
> V1: V1-rewrite. The spec's "no bound help, because no bound fixes it" rules out a BOUND help. A rewrite help is a different help, so it does not conflict with that line. From my seat, an error that names a missing impl the user can never write, and then stops, leaves the user stuck. That costs a Stack Overflow question each time. One help line that names the fix that compiles closes the case. To answer Min's upkeep cost: limit the rewrite to one shape, a List/Option literal whose element converts to T. Any other compound target gets V1-none. Output:
> ```
> error[TraitBoundNotSatisfied] (E0306) at `[a].into()`: no impl `From[List[Int]] for List[T]`
>   help: convert each element, with `[T: From[Int]]`: `[a.into()]`
> ```
> Help only, no machine fix (two edits). The writer picks the rewrite text. `[a.into()]` reads best to a JS/Python dev.
>
> V2: V2-fix, but only where the one edit is enough to compile: `h`, `o`, `t`, and the impl binder. It inserts `: From[Int]` at the exact binder, or `+ From[Int]` when T already has bounds, the same as E1400. An LLM or IDE applies it with no guessing. When the edit is not enough (k), there is no fix, only help.
> ```
> fn h[T](a: Int) -> T { a.into() }
> error[TraitBoundNotSatisfied] (E0306) at `a.into()`
>   help: write `[T: From[Int]]`
>   = fix (--json, blink fix): fn h[T: From[Int]](a: Int) -> T { a.into() }
> ```
>
> Option X: no objection. I support the mono-ICE point. If the definition check is complete, a conversion error in mono means the compiler has a bug. A user who sees "in h[Str]" errors today is seeing that gap. It must not be a user diagnostic.
>
> Correction to my Phase A: I accept the decided f4 row. `a.into()` with `a: T` is E0505. Only a concrete source into T is E0306.
>
> Stable, ready to vote.

- **PLT:**

> PLT seat, Phase B round 1: V1-none, V2-fix, no objection to Option X. Stable, ready to vote.
>
> **V1: V1-none**
> "No bound proves `From[List[Int]] for List[T]`" is a fact the type checker proves. A rewrite help is a guess about what the user meant. In `k` the user may have meant `T = Int`, or a list of `T` built some other way. A `.map` or `[a.into()]` help also gives a body that needs a new bound, so it is two edits stacked on a guess. That is the same thing §3.6 already decided for `s`: "no bound fixes it", so the error names the impl and nothing more.
>
> Output:
> ```
> error[TraitBoundNotSatisfied] (E0306) at `[a].into()`: no impl `From[List[Int]] for List[T]`
> ```
> There is no help line.
>
> **V2: V2-fix**
> I support the fix only when the help names one weakest bound that makes the body type. That holds for `h`: `T: From[Int]` is exactly the obligation, put on the binder.
> - The fix is sound. Adding a bound never changes what the body means. It only moves the obligation to the callers.
> - Each concrete caller that the new bound rejects would have failed at mono before.
> - A generic caller now gets its own E0306 at definition time. That is correct, and it is the behavior we want.
> - This matches E1400 (adds `: Hash` to the exact binder).
>
> When the binder has bounds, the fix appends to them (`[T: Debug + From[Int]]`). In an impl body it edits the impl binder (`impl[T: From[Int]]`). There is no fix where V1 applies.
>
> Output:
> ```
> error[TraitBoundNotSatisfied] (E0306) at `a.into()`
>   help: write `[T: From[Int]]`
>   = fix: fn h[T: From[Int]](a: Int) -> T { a.into() }
> ```
>
> **Option X**
> No objection. I support the mono-ICE point. §3.6 already states that the verdict in the body holds for each instance, because impls do not overlap and Blink does not specialize. Conversions are not on the closed list of rules judged on each instance. So if mono finds a failed conversion obligation, the type checker had a bug, and an ICE is the correct report.
>
> The digest's note on DevOps's `m[T, U]` example is right. `a.into()` with `a: T` is E0505 under lookup 1, with help `[T: Into[U]]`, not E0306.
>
> **Ready**
> Stable, ready to vote.

- **DevOps/Tooling:**

> DevOps/Tooling, Phase B round 1.
>
> **V1: I now back V1-none, and I withdraw my rewrite help.** A rewrite help is only correct for some containers and some source shapes. For `[a].into()` it would be `.map`. For an `Option`, `Map` or a struct target it would need different text, and in some cases no rewrite exists. A help that is wrong for one shape is worse for a tool or an AI than no help at all, because a reader copies it as written. I agree with Min's "one more special case" point and with the §3.6 text "no bound help, because no bound fixes it". The message names both full types, and that is enough to show the element conversion. Output:
> ```
> error[TraitBoundNotSatisfied]: no impl `From[List[Int]] for List[T]`
>   --> k.bl:1:47   (caret on `[a].into()`)
> ```
> There is no help and no fix. In `--json` this is code E0306 with no `fix` field.
>
> **V2: I back V2-fix: the bound help on `h` is a machine-applicable fix.** It is the same shape as E1400 (add `: Tr` to the exact binder). It gets the same guard as E0505 and E0568: the fix is machine-applicable only when the binder is in the same file and the site passes the checker after the edit with no new diagnostic. Otherwise it is help only. Output:
> ```
> error[TraitBoundNotSatisfied]: no bound on `T` gives `From[Int]`
>   --> h.bl:1:24   (caret on `a.into()`)
>   help: write `[T: From[Int]]`
> ```
> In `--json` the diagnostic has a `fix` that inserts `: From[Int]` after `T` in `fn h[T]`, and `blink fix` applies it. The same holds for `t` with `[T: TryFrom[Int]]`, and for an impl, where the fix edits `impl[T]`. The LSP shows it as a quick fix. If this help is not a fix, the E0306 bound help and the E1400 bound help, which have the same shape, behave differently in tools, and nobody gains from that.
>
> **Correction:** my `m[T, U]` example was wrong. Under lookup 1, `a.into()` with `a: T` is E0505 with help `[T: Into[U]]`, as the decided §3.6 row says. I drop the example.
>
> **Option X:** I have no objection. I keep the mono-ICE point: after this change, a conversion error that only mono finds means typecheck has a hole, so mono should give an ICE, not a user diagnostic.
>
> Stable, ready to vote.

- **AI/ML:**

> AI/ML seat, Phase B round 1. Stable, ready to vote.
>
> **V1: rewrite.** For `k`, the message only names the impl that is missing (`From[List[Int]] for List[T]`). The user cannot write that impl, and no bound alone proves it. So a model has two bad options: try `impl From[List[Int]] for List[T]`, or add `[T: From[Int]]` and get the same error again. I watched that second loop happen on gen1. The spec line "no bound fixes it" is true for a bound alone, but a bound plus an element-wise conversion does fix it, so the error should say so. Output:
> ```
> error[TraitBoundNotSatisfied] (E0306) at `[a].into()`: no impl `From[List[Int]] for List[T]`
>   help: convert each element, with `[T: From[Int]]`: `[a].map(fn(x) { x.into() })`
> ```
> This is help only, with no fix (it takes two edits). Min's cost point is fair, so limit the help to one narrow shape: source `C[S]`, target `C[T]`, same constructor (List, Option, Set, Map value), and `From[S] for T` is a bound that would fix it. Any other shape gets V1-none output. I prefer `.map` to `[a.into()]` because the source is not always a literal. The writer picks the exact text.
>
> **V2: machine-applicable fix.** This is the same shape as E1400: insert `: From[Int]` after the exact binder, or `+ From[Int]` when the binder already has a bound. It is one edit and it converges. It should use the same guard as E0505/E0568: the fix is applied only when the rewritten definition passes the checker and adds no diagnostic. In an impl body it targets the impl binder.
> ```
> error[TraitBoundNotSatisfied] (E0306) at `a.into()`: `T` does not implement `From[Int]`
>   help: write `[T: From[Int]]`
>   = fix: fn h[T: From[Int]](a: Int) -> T { a.into() }
> ```
> `--json` carries the fix, and `blink fix` applies it. Agents use the fix field directly, so leaving it out costs a full round trip for every generic helper a model writes.
>
> **Option X: no objection.** I support the mono-ICE point. A conversion error that only appears at instantiation is the template behavior we are removing. If mono finds one, check and build already disagree, and that is a compiler bug, not a user error. I accept the correction on DevOps's `m` example: `a.into()` with `a: T` stays E0505 under lookup 1.

- **Minimalism:**

> Min seat, Phase B round 1: I vote V1-none and V2-fix, and I accept Option X with the mono-ICE point. Stable, ready to vote.
>
> **V1: V1-none.**
> ```
> fn k[T](a: Int) -> List[T] { let l: List[T] = [a].into()  l }
> error[TraitBoundNotSatisfied]: no impl `From[List[Int]] for List[T]`
>   --> k.bl:1:47
> ```
> No help line. §3.6 already has this rule for `s`: when no bound proves the obligation, the error names the missing impl and gives no bound help. V1-rewrite adds a second shape of help (a code rewrite plus a bound) that only this case uses. Four seats proposed it, and they wrote four different texts (`.map`, `[a.into()]`, `[T.from(a)]`). That shows the rewrite has no one correct form. It also has to work out how the list was built (literal, variable, call), which is the special-case growth I oppose. The missing-impl message already tells the user what is wrong.
>
> **V2: V2-fix,** with the condition that E1400 and E0505 already use: there is a fix only when the help adds a bound to one exact binder, and the rewritten item passes the checker with no new diagnostic. Otherwise there is help and no fix.
> ```
> error[TraitBoundNotSatisfied]: `T` does not implement `From[Int]`
>   --> h.bl:1:24
>   help: write `[T: From[Int]]`
>   = fix: fn h[T: From[Int]](a: Int) -> T { a.into() }
> ```
> My reason: E1400 already makes a bound help a machine-applicable fix. If E0306 bound help is not a fix, two codes with the same repair shape (add a bound to a binder) behave differently. One rule for both is less to learn. For `k` there is no fix, because there is no bound help.
>
> **Option X:** no objection. I support the mono-ICE point because it follows from "typed once, at its definition". One limit: the ICE covers trait and impl resolution only. The closed per-instance list (E0810 for `Ptr[T]`) stays a user error in mono, because §3.6 says so.
>
> Stable, ready to vote.

#### Phase C — Final vote

The ballot:

- **Q1.** X: E0306 at the definition when the source or the target holds a type parameter, E0312 only when neither does, and a conversion failure that monomorphization finds is an internal compiler error (the closed per-instance list of §3.6, such as E0810, is not affected). E: an error at the definition, but the code stays E0312, with the bound as its help.
- **Q2** (extra help for `k`). N: no further help line. RL: a rewrite `help:` only when the source is a `List` or `Option` literal. RC: a rewrite `help:` when the source is `C[S]` and the target is `C[T]` with the same constructor, and `From[S] for T` as a bound would fix it.
- **Q3.** F: the bound help is a machine-applicable fix under the E1400/E0505 guard (one exact binder in the same file, `+ From[Int]` when the binder has bounds, the impl binder in an impl body, and the edited item passes the checker with no new diagnostic; otherwise help only). H: `help:` only.

| Seat | Q1 (code) | Q2 (help for `k`) | Q3 (fix) |
|------|-----------|-------------------|----------|
| Systems | X | N | F |
| Web/Scripting | X | RC | F |
| PLT | X | N | F |
| DevOps/Tooling | X | N | F |
| AI/ML | X | RC | F |
| Minimalism | X | N | F |

Q1 X 6-0. Q2 N 4, RC 2 (Web, AI/ML). Q3 F 6-0. Q2 was closer than 5-1, so it went to Phase D.


- **Systems:**

> Sys vote, Phase C: Q1 X, Q2 N, Q3 F.
>
> Q1
> Vote: X
> Reasoning: With X, E0312 means one thing only: a pair of concrete types with no impl. The fix for that is always to declare the impl. A conversion into `T` is a missing bound, which is what E0306 already reports, so giving it E0312 would make one code cover two faults. The ICE rule matters to me: mono then only expands bodies that typecheck, so codegen is predictable and a generic body can be checked once.
> Concern: a case the definition check does not cover (for example a nested target inside an alias) shows up as an ICE when it should be a user error. The ICE text should say "compiler bug" and should name the obligation.
>
> Q2
> Vote: N
> Reasoning: §3.6 already says "no bound fixes it, so no bound help". RL and RC both add special cases for each container that must be kept correct. The `.map` rewrite also makes a second collection, which is a cost the compiler did not check and which the help would recommend without saying so. One rule with no exceptions is the predictable choice.
> Concern: users who hit `k` get no next step, and some of them will try a bound that cannot work.
>
> Q3
> Vote: F
> Reasoning: The edit is one exact insert at one binder, and the guard is the same as E1400 and E0505: the edited item must pass the checker with no new diagnostic. That makes the fix safe to apply automatically. The same output for every case is what tools need.
> Concern: when the bound is already present but written in a mirror form (`where Int: Into[T]`), or when `T` comes from an outer impl binder, the fix picks the wrong binder. The guard must reject those cases and leave help only.

- **Web/Scripting:**

> Web seat, Phase C vote.
>
> Q1: X
> Reasoning: E0306 already means "add a bound" in every other generic case, so `h` joins a group users already know. Under E, a code named NoConversionImpl, whose catalog repair says "declare the impl", would carry a bound fix. Users who search the code name would read the wrong repair. One code per fix keeps the docs and the search results correct.
> Concern: users who see a conversion error at the definition, with no caller, may not see why `h` fails. The message must name `T` and the `From[Int]` it lacks, not only the impl.
>
> Q2: RC
> Reasoning: I proposed RL, but `k2` (`xs.into()` on a variable list) is the more common real shape. A literal `[a].into()` is rare in real code. RL helps the rare case and leaves the common one stuck. RC keeps a strict guard (same constructor, a bound fixes the element), so it is still one rule a writer can test.
> Concern: the Map-value and Set cases need rewrite text that compiles (Set needs Hash on T). If the writer cannot give a correct line for one of them, that constructor must drop to N, not get a guess.
>
> Q3: F
> Reasoning: IDE and LLM users apply a fix with no guessing, and the guard (one edit, re-check clean) is the one E1400 and E0505 already use. So this adds no new upkeep. H makes every user type the same edit by hand.
> Concern: when the binder already has bounds, the `+ From[Int]` insert must put the new bound in the right place and keep the existing ones.

- **PLT:**

> PLT seat, Phase C votes: Q1 X, Q2 N, Q3 F.
>
> **Q1: X**
> 1. Vote: X.
> 2. Reasoning: Which code fires depends on whether the obligation is ground or open. E0312 is for a ground fact that no global impl gives. E0306 is for an open fact that the bounds plus the impls that hold for every `T` cannot prove. Which side of `From` the parameter sits on does not matter. Under E, two open `From` facts (`Int.from(a)` with `a: T`, and `a.into()` into `T`) get two codes, and the E0312 code family tells the user to declare an impl that overlaps the reflexive impl. The mono-ICE clause follows from the decided §3.6 rule: impls do not overlap and Blink does not specialize, so the verdict on the body holds for each instance.
> 3. Concern: An obligation can stay open only through an alias or an associated-type path. The checker must test "holds a type parameter" after it expands aliases, or a case can fall to E0312 by mistake.
>
> **Q2: N**
> 1. Vote: N.
> 2. Reasoning: "No bound fixes it" is a fact the checker proves. A per-element rewrite is a guess about what the user meant, and the guess then needs a new bound too. RL and RC add a shape-matched special case that the spec must keep in step with the impl set. A future `impl[A: Into[B]] From[List[A]] for List[B]` would make RC's help wrong, because that impl would prove the obligation. N matches the decided `s` row.
> 3. Concern: Users who wanted a per-element conversion get no pointer. The writer can cover that in the E0306 catalog text, not in a help line generated per site.
>
> **Q3: F**
> 1. Vote: F.
> 2. Reasoning: The fix inserts the principal bound, the one weakest bound that makes the body type. Adding a bound never changes what the body means. It only moves the obligation to the callers, and every concrete caller it rejects would have failed at mono before. The guard (one exact binder, the item re-checks clean) keeps the fix sound, and it is the same shape as E1400 and E0505.
> 3. Concern: A fix that changes a `pub` signature moves new E0306 errors to callers in other modules. The re-check guard covers only the edited item, so the user sees errors in other modules after `blink fix`.

- **DevOps/Tooling:**

> DevOps/Tooling, Phase C vote.
>
> **Q1: X**
> Reasoning: The LSP and `blink fix` pick a repair by code. In the E0306 family the repair is "add a bound to a binder", which is the right one here. E0312's repair is "declare an impl or use a named conversion", and you cannot write `impl From[Int] for T`. Under E, one code would carry two repair families, and a JSON consumer would have to read the help text to know which. The ICE rule for conversion failures found in mono makes a typecheck hole show up as a bug, so the user does not get a wrong per-instance error.
> Concern: if the typecheck test for "either side holds a type parameter" misses a shape (an alias, a nested type), mono will raise an ICE where today it gives a user error. The corpus needs rows for alias and nested targets.
>
> **Q2: N**
> Reasoning: A rewrite help that fits only some shapes is a special case, and someone must keep it correct. A tool or an AI copies help as written, so a wrong or partial rewrite is worse than none. The message already names both full types (`From[List[Int]] for List[T]`), which shows the element conversion.
> Concern: a user with a plain `xs.into()` between generic lists gets less guidance than rustc would give, so the §3c conversion docs must show the `.map` form.
>
> **Q3: F**
> Reasoning: It is the same edit shape as E1400's `: Hash` fix, so the E0306 and E1400 bound help should act the same in `blink fix` and in the LSP quick fix. The guard (one edit, one exact binder in the same file, and the item checks clean after the edit) is the one E0505 and E0568 already use, so the tools need no new rule.
> Concern: the `+ From[Int]` append on a binder that already has bounds, or on an impl binder, needs its own fix-application tests, or `blink fix` could write a bound list that does not parse.

- **AI/ML:**

> AI/ML Phase C vote: Q1 X, Q2 RC, Q3 F.
>
> Q1: X
> Reasoning: The thing models learn is the link from an error code to its fix. Under X, "the obligation holds a T, so add a bound on that T" is one code with one repair. E keeps E0312, whose catalog repair says "declare the impl", and for `h` that leads a model to write `impl From[Int] for T`, which is not legal Blink. X also keeps check and build in agreement, because nothing waits for an instance.
> Concern: if the writer is not careful, the row that splits E0312 from E0306 could read as "source or target" in one place and "source" in another (the catalog row and §3.6 ~7599 both need the edit), and models will learn the old text.
>
> Q2: RC
> Reasoning: The case I worry about most is k2, `xs.into()` from a `List[Int]` parameter. LLM code converts a container that came in as a parameter far more often than a literal, so RL leaves out the common shape. With N, a model adds `[T: From[Int]]`, gets the same E0306 again, and loops. I saw exactly that on gen1. RC's guard (same constructor, and the element bound would fix it) keeps the help from being wrong.
> Concern: a rewrite that holds for List may get used for Set or a Map value, where `.map` gives a different type or needs `Hash` on `T`. Each constructor's rewrite text needs its own test.
>
> Q3: F
> Reasoning: Agents read the `--json` fix field and apply it directly. A fix that holds only under the checker guard costs nothing when it is right, and falls back to help when it is not. It matches the E1400 shape models already see, so they learn one fix pattern for "add a bound".
> Concern: when the binder is also in scope through an outer impl or a trait method, the fix could land on the wrong binder. The guard catches this only if it re-checks the whole item, not only the edited signature.

- **Minimalism:**

> Min seat, Phase C vote: Q1 X, Q2 N, Q3 F.
>
> **Q1: X**
> Reasoning: One fault class (an obligation on a type parameter that nothing proves) gets one code. E0312's repair text ("declare the impl") is then true each time E0312 fires. E would keep E0312 but give it a second, unrelated repair (add a bound), so one code would mean two things. The rule "does a type parameter appear anywhere in the obligation" is a test a user can do by looking at the code.
> Concern: the mono ICE path could fire on a check that the definition-time pass misses (for example in a lambda or an impl default), and a user then sees an ICE for a bug in their own code. That needs corpus coverage before it lands.
>
> **Q2: N**
> Reasoning: §3.6 already settles this shape for `s`: name the missing impl, no bound help. RL and RC each add a scope rule (which literals, which constructors) that only this one help line uses. Phase A gave four different rewrite texts, which shows the hint has no single correct form. The message names the impl, and that is enough to act on.
> Concern: users who hit `k2`-shaped code may not see the `.map` route and add `[T: From[Int]]`, which does not fix it.
>
> **Q3: F**
> Reasoning: E1400 already makes "add a bound to the exact binder" a machine-applicable fix, under the same guard. If E0306 is help-only, two codes with the same repair shape act differently, which is one more rule to learn. The guard (one binder, the edited item passes the checker) keeps the fix safe.
> Concern: the "passes the checker" guard costs a re-check for each fix, and an implementation that skips the guard would ship fixes that add new errors.

#### Phase D — Focused debate on Q2

The moderator sent each seat the six Phase C Q2 texts and asked for a reply to the other seats. This round was debate, not a vote.

- **Systems:**

> Sys, Phase D Q2: my vote stays N.
>
> To AI/ML (the model adds the bound, gets the same E0306, and loops): this is the strongest point against N, and I accept that the loop is real. But RC is not the only way to stop it. The loop happens because the message does not say that a bound will not help. A fixed clause in the message, the same text in every case, can stop the loop: "no bound on `T` proves this", which follows the §3.6 "no bound fixes it" wording. The exact words are for the writer. That clause is true for every shape. It needs no rule about which constructors it covers, and the checker already proves it. RC prints a rewrite for some shapes only, and every other shape still loops.
>
> To Web and AI/ML (k2 is the common shape): I agree that k2 is more common than k. But wider coverage does not fix what is wrong with RC. Each constructor needs its own rewrite text (Set needs `Hash`, and Map maps the values only), and each text needs its own test. The help also recommends a second allocation without saying so.
>
> PLT's point decides it for me. A future blanket impl such as `impl[A: Into[B]] From[List[A]] for List[B]` would make RC's help wrong, so a stdlib change would silently make a diagnostic wrong. N cannot become wrong that way.
>
> The `.map` route then goes where DevOps and PLT put it: the E0306 catalog text and the §3c conversion docs, which `blink llms` serves. Models read those.
>
> My position does not change: N, plus the fixed "no bound fixes this" clause as wording for the writer.

- **Web/Scripting:**

> Web seat, Phase D Q2. My position stays RC.
>
> PLT (future blanket impl): if `impl[A: Into[B]] From[List[A]] for List[B]` existed, `k2` with `[T: From[Int]]` would compile, and the E0306 would then give the ordinary bound help. RC's guard fires only when no impl proves the obligation, so a new impl moves the case out of RC. It does not make RC wrong. The help logic must re-check this when an impl is added, which is a real upkeep cost, but a small one.
>
> Sys (a second collection): `List[Int]` to `List[T]` makes a new list under any impl, so `.map` costs nothing that the conversion the user wrote does not already cost.
>
> Min and DevOps (four rewrite texts, so no single correct form): the four texts are all correct. They differ only in style. The writer picks one per constructor and a test pins it.
>
> The fact that decides it for me is AI/ML's gen1 probe: under N, a model adds `[T: From[Int]]`, gets the same E0306, and loops. Sys, PLT and Min each name that same failure as their concern. Under N, four of six seats predict the outcome the help system exists to prevent.
>
> If N wins, I ask for one thing that stays inside N: a `note:` (not a help, no rewrite) that says "a bound on `T` does not fix this: no impl converts `List[Int]` to `List[U]` for any `U`". It states a checked fact (PLT's test), it is the same for every constructor (Min's test), and it stops the loop (AI/ML's test).
> ```
> error[TraitBoundNotSatisfied] (E0306): no impl `From[List[Int]] for List[T]`
>   note: a bound on `T` does not fix this; no impl converts `List[Int]` to `List[U]` for any `U`
> ```

- **PLT:**

> PLT seat, Phase D on Q2: I stay at N, I take back my future-impl argument, and I add a fact-only note that answers AI/ML's loop case.
>
> **My future-impl argument was wrong.** Suppose a lifting impl `impl[A: Into[B]] From[List[A]] for List[B]` existed. Then `k` would no longer reach the "no impl" branch. A bound would prove the obligation, so the error would be E0306 with `[T: From[Int]]` help. RC would not fire at all, so that impl would not make RC's help wrong. That leaves two reasons for N: the help is a guess at what the user meant, and RC adds a scope rule for each container.
>
> **AI/ML's loop case is real.** A model adds `[T: From[Int]]`, gets the same E0306 again, and loops. The cause is that N gives no fact that tells the reader a bound cannot help. Today that fact is only implied, by the missing help line. A per-container rewrite is not needed to fix that. A note the checker can prove is enough:
>
> ```
> error[TraitBoundNotSatisfied] (E0306) at `xs.into()`: no impl `From[List[Int]] for List[T]`
>   note: no bound on `T` proves this; `From` does not apply to each element of a `List`
> ```
>
> This note states a fact, not what the user meant. It holds for every constructor, so it needs no scope rule or text for each container. It is true exactly when the "no impl, no bound help" branch fires, because that branch fires only when no bound can prove the obligation. It also ends the loop: after reading it, a model knows that adding a bound will not help.
>
> **Answers to the RC concerns.**
> - Web and AI/ML both say Set needs `Hash` on `T` and a Map value needs its own text. That supports N: RC brings correctness work for each constructor and tests for each one.
> - Min's point that Phase A produced four different rewrite texts shows there is no single correct rewrite to give.
>
> **My position.** I stay at N. I want the note above, or wording close to it, as part of N: a fact line, not a rewrite. If the panel counts a fact note as outside N, I still vote N, and I ask the writer to put the "a bound cannot fix this" fact in the E0306 message text.

- **DevOps/Tooling:**

> DevOps/Tooling, Phase D, Q2. I stay on N.
>
> The AI/ML loop point is real and I take it seriously. A model adds `[T: From[Int]]`, gets the same E0306 back, and tries again. But RC is the wrong cure. PLT's point decides it for me. If someone later adds `impl[A: Into[B]] From[List[A]] for List[B]`, the obligation becomes provable, and RC's help is then wrong at every site where the compiler still emits it. Nothing in that help goes red when it goes stale. Web's own concern points the same way: Set needs `Hash` on `T`, and a Map value needs other text. RC is really three or four rewrites, and each one can drift away from the impl set.
>
> The loop comes from the message, not from the missing rewrite. Today the message does not say that a bound cannot help. That fact holds for every shape, so it needs no per-constructor text. Within N, I ask the writer to put it in the message itself:
> ```
> error[TraitBoundNotSatisfied]: no impl `From[List[Int]] for List[T]`, and no bound on `T` gives one
>   --> k2.bl:1:38   (caret on `xs.into()`)
> ```
> The text is fixed, and the checker has already proved what it says. A model that reads "no bound on `T` gives one" does not add the bound and loop. It turns to the element conversion that the two types already show. The text also stays correct if the impl set grows: once an impl exists, the checker proves the obligation, and this error does not fire.
>
> Sys's point holds too. The `.map` rewrite builds a second collection, and a fixed help line would recommend that cost without saying so. The §3c conversion docs are the right place to show `.map`, with its cost stated once.
>
> Position: N, unchanged. I add the message-text ask above as wording for the writer. It is not a new option.

- **AI/ML:**

> AI/ML seat, Phase D Q2.
>
> Rebuttal to PLT's point about a future impl: RC's guard already requires that no bound on `T` proves the obligation. If someone adds `impl[A: Into[B]] From[List[A]] for List[B]` later, `k` becomes a case the bound help covers, and RC simply stops firing. So that point does not make RC wrong.
>
> Sys's point about a second collection also cuts the other way. A `List` `.into()` would allocate too.
>
> Min's point is the strongest one. Phase A produced four different rewrite texts, so the per-site hint has no single right form. DevOps is also right that a tool copies whatever help says, so a partial rewrite for Set or Map is a real risk.
>
> What I care about is one failure: a model adds `[T: From[Int]]`, gets the same E0306 again, and loops. I don't need RC to stop that. A line that states the fact the checker has already proved is enough. It tells the model not to try a bound. The two full types in the message then show it the per-element route. That line uses no per-constructor rule and needs no rewrite text to keep correct.
>
> Position: I move to N, and ask that N's output carry a fixed note that states the §3.6 fact ("no bound fixes it"):
> ```
> error[TraitBoundNotSatisfied] (E0306) at `xs.into()`: no impl `From[List[Int]] for List[T]`
>   note: no bound on `T` proves this; a bound such as `[T: From[Int]]` does not fix it
> ```
> I'm asking for this as wording under N, not as a new option. I also back PLT's and DevOps's request that the E0306 catalog text and the §3c docs show the `.map` form, so a model that reads the docs finds the route.

- **Minimalism:**

> Min seat, Phase D Q2: I stay at N, and I offer one change that does not match on shape.
>
> AI/ML's loop is a real failure. With N as it stands, a model adds `[T: From[Int]]`, gets the same E0306, and tries again. But the cause is that the error does not say a bound cannot fix it. The cause is not a missing rewrite. RC fixes that one symptom with a rule that only some constructors use, and PLT's point decides it for me: the RC help is only as correct as today's impl set. A future `impl[A: Into[B]] From[List[A]] for List[B]` makes it wrong without any warning. Web's concern (Set needs `Hash`, a Map value is a different shape) shows that each constructor needs its own text and its own test. That is the special-case growth this seat exists to stop.
>
> Smaller fix inside N: every E0306 that gives no bound help (the decided `s` row, `k`, `k2`, `Option[T]`, a user trait with no mirror) also states that fact, in one fixed note:
>
> ```
> fn k2[T](xs: List[Int]) -> List[T] { xs.into() }
> error[TraitBoundNotSatisfied]: no impl `From[List[Int]] for List[T]`
>   note: no bound on `T` proves this obligation
> ```
>
> The note is the same text in every case, and the checker already proves the fact behind it, because that is how it decides to give no bound help. So it cannot go wrong when the impl set changes. It stops the loop, because the model learns that a bound is the wrong move. DevOps's point covers the rest: the §3c conversion docs and the E0306 catalog row show the `.map` form once, as documentation and not as a help line generated per site.
>
> My position does not change: N, plus the fixed note if the panel wants it. I would not vote for RC even with that note left out.

#### Phase D — Silent re-vote on Q2

All six seats proposed, in Phase D, a fixed line that says no bound fixes the error, on each E0306 that gives no bound help. That line changes the output, so the moderator put it on the ballot as Q2b. Q2a kept the Phase C choice between N and RC.

- **Q2a.** N: no rewrite help line. RC: a rewrite help line when the source and the target use the same container constructor and a bound would fix the element.
- **Q2b.** L: one fixed line on each E0306 that gives no bound help (the `s` row, `k`, `k2`, and the like), such as ``note: no bound on `T` proves this obligation``. O: no such line.

| Seat | Q2a | Q2b |
|------|-----|-----|
| Systems | N | L |
| Web/Scripting | N | L |
| PLT | N | L |
| DevOps/Tooling | N | L |
| AI/ML | N | L |
| Minimalism | N | L |

Q2a N 6-0. Q2b L 6-0.


- **Systems:**

> Sys re-vote, Phase D: Q2a N, Q2b L.
>
> Q2a
> Vote: N
> Reasoning: A rewrite help that depends on the container must be kept correct for each constructor, and a future blanket `From[List[A]] for List[B]` impl would make it wrong without anyone noticing. It would also recommend a second allocation that the compiler did not check. The `.map` route belongs in the E0306 catalog text and the §3c docs, where it can be tested once.
> Concern: if the docs never get the `.map` example, k2 users have no pointer at all.
>
> Q2b
> Vote: L
> Reasoning: The line states a fact the checker has already proved, with the same text on every E0306 that gives no bound help. It costs nothing to generate, it has no shape-dependent scope, and it breaks the loop in which a model adds `[T: From[Int]]` and gets the same error back. N plus L stops the loop without a rule that can go wrong.
> Concern: if a future impl would prove the obligation under some bound, the checker must stop emitting L in that case, so L must come from the same "no bound proves it" decision that suppresses the bound help, never from a separate test.

- **Web/Scripting:**

> Web seat, Phase D re-vote.
>
> Q2a
> 1. Vote: N
> 2. Reasoning: I voted RC to stop the bound loop. Line L stops it for every shape, not only for the constructors RC covers. With L in place, RC adds per-constructor text and tests (Set needs `Hash`, a Map value is a different shape) for a small gain. Two full types plus "no bound proves this" give a JS/Python dev enough to reach `.map`, as long as the §3c docs and the E0306 catalog row show that form.
> 3. Concern: a beginner with `xs.into()` between generic lists still has to find the `.map` route on their own. The docs must show it in the first example, not deep in the page.
>
> Q2b
> 1. Vote: L
> 2. Reasoning: this is the line that ends the loop AI/ML saw on gen1. It is fixed text, and it is true exactly when the branch with no bound help fires. So it cannot drift as the impl set grows. One plain sentence that says "don't try a bound" saves a Stack Overflow question each time.
> 3. Concern: the wording must read plainly ("a bound on `T` does not fix this") and not as type-theory text ("proves this obligation"). Users must see it as advice, and the writer should check that.

- **PLT:**

> PLT seat, Phase D re-vote: Q2a N, Q2b L.
>
> **Q2a: N**
> 1. Vote: N.
> 2. Reasoning: A rewrite line is a guess about what the user meant, and it needs its own scope rule and tested text for each container (`Hash` for Set, the Map-value form). The L line on Q2b fixes the loop that AI/ML and Web care about, and it guesses nothing. With L on the ballot, RC's extra benefit is small and its cost to keep correct stays.
> 3. Concern: A user who wanted a per-element conversion still has to find `.map` alone. The §3c conversion docs must show that form.
>
> **Q2b: L**
> 1. Vote: L.
> 2. Reasoning: The line is true exactly when this branch fires. The branch fires only when no bound on `T` can prove the obligation, so the line states a fact the checker has proved and adds no special case. It ends the loop of adding a bound and getting the same error, and it does so in the same words for every constructor and for user traits. Because the line is part of the same branch, it stays correct if the impl set changes: a new lifting impl would move the case to the bound-help branch.
> 3. Concern: The checker must reach the "no bound proves it" verdict by searching for a bound that would work. If it only infers it from "there is no impl", the line can be false when a blanket impl with a bound exists, as with `Line` in §3.6.

- **DevOps/Tooling:**

> DevOps/Tooling, Phase D re-vote.
>
> **Q2a: N**
> Reasoning: A rewrite help that matches on container shape can go wrong without anything turning red. If someone adds an impl like `From[List[A]] for List[B]`, the help becomes wrong. Set and Map values also need different text. A tool or a model copies help as written, so a rewrite that is wrong for some shapes is worse than none. The loop problem that RC was meant to solve is handled by Q2b, without any text that depends on the shape.
> Concern: users who want an element-wise conversion still have to find `.map` themselves, so the §3c docs must show it and state the cost of the second collection.
>
> **Q2b: L**
> Reasoning: This line removes the "add `[T: From[Int]]`, get the same error, repeat" loop. The text is fixed and the checker has already proved it, so it cannot go stale: if an impl later proves the obligation, the error does not fire at all. In `--json` a `note:` is a structured field, so the LSP and AI consumers can read it without parsing the message text.
> Concern: the note must appear only on the E0306 with no bound help. If it also appears on an E0306 that has a bound fix, it contradicts that fix, so it needs a test that checks the note is absent there.

- **AI/ML:**

> AI/ML Phase D re-vote: Q2a N, Q2b L.
>
> Q2a: N
> Reasoning: My only reason for RC was to stop the loop: add `[T: From[Int]]`, get the same E0306 again. Q2b's line stops that loop with no rule per container and no rewrite text that could go stale. The two full types in the message then show the route element by element. If the E0306 catalog text and §3c show the `.map` form, a model that reads the docs finds it.
> Concern: a model that reads only the inline output may still need a second try to find `.map`, so the docs example has to be there.
>
> Q2b: L
> Reasoning: The line states a fact the checker has already proved, so it can never be wrong, and it applies to every E0306 that gives no bound help (the `s` row, `k`, `k2`). For a model, an explicit "a bound does not fix this" is the cheapest way to stop a wasted edit cycle. It also keeps the output the same across shapes, which makes it easy to learn.
> Concern: if the writer's wording names only `T` while a body has more than one type parameter, the model may try a bound on the other parameter. The line should name every parameter in the obligation, or say "no bound".

- **Minimalism:**

> Min seat, Phase D re-vote: Q2a N, Q2b L.
>
> **Q2a: N**
> Reasoning: The RC help is only correct while today's impl set holds. A future `impl[A: Into[B]] From[List[A]] for List[B]` makes it wrong, and nothing warns anyone. Each constructor (Set with `Hash`, a Map value) needs its own rewrite text and its own test, so the help grows special cases. Q2b fixes the loop that RC was meant to fix, and it needs no shape matching.
> Concern: users who want a per-element conversion get only docs, so the §3c conversion section and the E0306 catalog row must show the `.map` form, or users will not find it.
>
> **Q2b: L**
> Reasoning: The checker already proves "no bound fixes this", because that is how it decides to give no bound help. Printing that fact costs one fixed line, and the line cannot go wrong when impls change. It stops a person or a model from adding `[T: From[Int]]` and getting the same error again. The same text appears on every E0306 that gives no bound help, so it adds no new rule.
> Concern: if the implementation prints the line from a separate condition, and not from the same decision that drops the bound help, the two can drift and the note will lie.

#### AI-First review: 5/5 pass

The moderator recorded a pass on all five criteria (Learnability, Consistency, Generability, Debuggability, Token Efficiency). 0 criteria fail.

### The text of the fixed note

The seats proposed these texts for the Q2b line:

| Seat | Proposed text |
|------|---------------|
| Systems | "no bound on `T` proves this" |
| Web/Scripting | ``note: a bound on `T` does not fix this; no impl converts `List[Int]` to `List[U]` for any `U` `` |
| PLT | ``note: no bound on `T` proves this; `From` does not apply to each element of a `List` `` |
| DevOps/Tooling | ``no impl `From[List[Int]] for List[T]`, and no bound on `T` gives one`` (in the message text) |
| AI/ML | ``note: no bound on `T` proves this; a bound such as `[T: From[Int]]` does not fix it`` |
| Minimalism | ``note: no bound on `T` proves this obligation`` |

The writer chose this text, the same in every case:

```
note: no bound fixes this; a bound on a type parameter does not give this impl
```

- It reads as advice in plain words, "no bound fixes this", not "proves this obligation" (Web's re-vote concern).
- It names no one parameter, so a model does not try a bound on another parameter of the body (AI/ML's re-vote concern).
- It holds no container name, so the same text fits `s`, `k2` and `Option[T]` (Min).
- It is a `note:`, which `--json` carries as a structured field (DevOps).
- It comes from the one search that decides the bound help, so it is never on an E0306 that gives a bound help or a `where` help (Sys, Min, DevOps). The search looks for a bound that proves the obligation, also through the bound that a blanket impl writes, so `Line.from(xs)` in §3.6 keeps its `[T: Display]` help (PLT).

### Note for the implementation

The implementation ticket must add these tests:

1. Fix-application tests for `blink fix`: the `+ From[Int]` append on a binder that already has bounds (`[T: Display]` becomes `[T: Display + From[Int]]`), and the fix on an impl binder (`impl[T]` becomes `impl[T: From[Int]]`) (DevOps, Web).
2. Corpus rows for a target that holds `T` through a type alias (`type Row[A] = List[A]`, target `Row[T]`) and through a nested type (`List[Option[T]]`) (DevOps, PLT, Sys). A shape that the definition check misses shows up as an internal compiler error under this decision.
3. A test that the fixed note is absent on an E0306 that gives a bound fix, such as `h` and `line` (DevOps).
4. Corpus coverage of the internal-error path for a conversion in a closure and in an impl or trait default body (Min).

The implementation ticket must also add the text to `llms.md` and `llms-full.md`, and a CHANGELOG *Breaking Changes* line: a generic body that converts into a type parameter with no bound is now E0306 at the definition, not an E0312 for each instance.

PLT, Sys and DevOps asked that the test also run "through associated-type paths". Blink has no associated types (§3c.2, *Why fixed `ConversionError`*), so §3.6 names only alias expansion and type arguments at each depth.

Three gen1 facts from the writer's checks, separate from this decision:

- `a.try_into()` on `Int` is E0505 "unresolved method" even with a concrete target, so `t` and `t2` do not run today.
- `fn k3[T: From[Int]](xs: List[Int]) -> List[T] { xs.map(fn(x) { x.into() }) }` is a TypeError today ("List[List[T]]"); the same body with a concrete `List[Float]` result is E0312 "Int does not convert to List[Float]". The form `xs.map(fn(x: Int) -> T { x.into() })` runs. The spec examples use that form.
- `let ys: List[T] = xs.map(fn(x) { x.into() })` in the same body gives an internal compiler error (`NodeCarriesNoType`).

### Final Spec

```blink
fn h[T](a: Int) -> T { a.into() }                        // E0306 at `a.into()`, no caller needed
                                                         //   help: write `[T: From[Int]]` (machine-applicable)
fn h2[T: From[Int]](a: Int) -> T { a.into() }            // ok

fn t[T](a: Int) -> Result[T, ConversionError] { a.try_into() }   // E0306, help: write `[T: TryFrom[Int]]`

fn d[T: Display](a: Int) -> Str {                        // E0306, the fix writes `[T: Display + From[Int]]`
    let v: T = a.into()
    "{v}"
}

fn w[T](a: Int) -> Str { 3.5.into() }                    // ground: E0312, help as today

fn k2[T](xs: List[Int]) -> List[T] { xs.into() }         // E0306: no impl `From[List[Int]] for List[T]`
                                                         //   note: no bound fixes this; a bound on a type parameter does not give this impl
fn k3[T: From[Int]](xs: List[Int]) -> List[T] {
    xs.map(fn(x: Int) -> T { x.into() })                 // ok: converts each element; builds a second list
}

type Box[T] { v: T }
trait Mk[R] { fn mk(self) -> R }
impl[T] Mk[T] for Box[T] { fn mk(self) -> T { 3.into() } }   // E0306, help: write `impl[T: From[Int]]`

fn main() {
    let x: Float = h2(3)
    io.println("{x}")                                    // 3.0
}
```

```
error[TraitBoundNotSatisfied]: `T` does not implement `From[Int]`
  --> h.bl:1:24
  help: write `[T: From[Int]]`
  = fix: fn h[T: From[Int]](a: Int) -> T { a.into() }

error[TraitBoundNotSatisfied]: no impl `From[List[Int]] for List[T]`
  --> k2.bl:1:38
  note: no bound fixes this; a bound on a type parameter does not give this impl
```

- **Q1 (X, 6-0):** when the source or the target of a conversion obligation holds a type parameter of the body, the code is E0306, or E0505 under lookup 1. When neither holds one, the code is E0312. The test runs after alias expansion, at each depth of a type argument. The error is at the definition, with no caller needed. The help puts the bound on the parameter: `[T: From[Int]]`, `[T: TryFrom[Int]]`, `impl[T: From[Int]]`. A conversion obligation that fails in an instance at monomorphization is an internal compiler error whose text says "compiler bug" and names the obligation. E0810 for `Ptr[T]` stays a user error on each instance.
- **Q2a (N, 6-0):** an E0306 that no bound fixes names the missing impl and gives no rewrite help. The `.map` route for a conversion of each element is a documented example in §3c.2 and in the E0306 catalog row, with its cost (a second list) stated once.
- **Q2b (L, 6-0):** each E0306 that gives no bound help carries the fixed note above. The note and the dropped bound help come from one search for a bound that proves the obligation.
- **Q3 (F, 6-0):** the E0306 bound help is machine-applicable under the guard of E1400 and E0505: one exact binder in the same file, `+ From[Int]` appended to a binder that has bounds, the impl binder in an impl body, and the whole edited item passes the checker with no new diagnostic. Otherwise help only, also when a `where` clause already states a fact about `T`, or when `T` comes from an outer impl binder or a trait method binder. A fix on a `pub` signature can move new E0306 errors to callers in other modules.
- **Catalog:** the E0306 and E0312 rows say "the source or the target" in the same words as §3.6.
- **Extends** [Trait Obligations in a Generic Body](generic-body-trait-obligations.md).
