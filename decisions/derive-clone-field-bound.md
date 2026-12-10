[< All Decisions](../DECISIONS.md)

# Clone Field Bound — Design Rationale

The question: does `@derive(Clone)` need each field type to be `Clone`? After [the derive-only Clone decision], every clone gives the same value as `let y = x`, and a derived `clone` calls nothing on a field. The spec did not say whether the derive still needs each field type to be `Clone`. The compiler used the field rule for `Option`, `Result`, tuples and `Range`, and did not use it for a user derive or for `List`, `Set` and `Map`:

```blink
type NoClone { y: Int }

@derive(Clone)
type W { a: NoClone }                 // compiled

@derive(Clone)
type B[T] { v: T }

fn dup[T: Clone](x: T) -> T { x.clone() }

fn f[T](b: B[T]) -> B[T] { b.clone() }   // compiled with no bound on T

fn main() {
    let b = B { v: NoClone { y: 2 } }
    let c = dup(b)                    // compiled
    let d = dup(Some(NoClone { y: 2 }))  // TraitBoundNotSatisfied (E0306)
    let e = dup([NoClone { y: 2 }])   // compiled
}
```

So a `T: Clone` bound proved nothing, and [the open hole in bound checking] (an unbounded `T` used beyond its bounds) stayed open for `.clone()`.

Panelist text below is verbatim. Local tracker IDs are replaced by bracketed descriptions.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds, with a focused round on the one question that did not reach 5-1. Three questions reached the ballot:

- **Q1, the main question.** **R**: `@derive(Clone)` needs each field type to be `Clone`, the same rule as the other derives. **X**: remove `Clone` from the language (a fallback that no seat recommended).
- **Q2, `List`, `Set` and `Map`.** **L-any**: they are `Clone` for every element type. **L-parts**: they are `Clone` only when their type arguments are, as for `Eq`.
- **Q3, built-in types the spec did not list** (fn types, `StringBuilder`, `Channel` and other handles, `Ptr`, effect handler values). **B-all**: every built-in type is `Clone`. **B-closed**: a later ticket decides the list, and until then a type that the table does not list is not `Clone`.

#### Phase A — Independent proposals

All six seats proposed R. On `List`, `Set` and `Map`, Systems, DevOps and Minimalism proposed L-any, and PLT, Web/Scripting and AI/ML proposed L-parts. On built-in types, Systems, PLT and AI/ML proposed B-all, Minimalism proposed B-closed, and DevOps asked for a separate ticket.

- **Systems (S1, R):** "After [the derive-only Clone decision], every clone is `let y = x`. A derived `clone()` is one value copy (a memcpy of the struct, or a pointer copy for a boxed enum). No user code runs, ever. So **this vote has no effect on codegen or on runtime cost under any option.** It decides one thing only: what the bound `T: Clone` proves to the type checker." "A bound that every type meets is dead weight: it costs a diagnostic on users (E0306 when they forget it) and proves nothing. Either the bound means something, or we delete it." On the other reading: "the honest systems version is to go all the way: make Clone hold for every type (like Swift Copyable), drop `@derive(Clone)` and the bound from the language, and let `let y = x` be the only copy."
- **PLT (P1, R):** "The spec contradicts itself today". "Reading (b) is neither. It is structural for built-in constructors and trivial for user constructors. Under (b), `(NoClone, Int)` and `Option[NoClone]` are not `Clone`, but `B[NoClone]`, which has the same shape as `Option`, is `Clone`. A bound `T: Clone` then proves only \"the head of T is a user type or its parts are Clone\", which no programmer can use." On the typing rule: "the instance being defined is assumed while its own fields are checked, so recursive types work". "A type parameter that no field stores (a phantom parameter) gets no bound."
- **Minimalism (M1, R):** "It is the option that removes a rule. (b) adds one." "**It deletes an exception.** One sentence covers all six derives and the built-in instances". On the built-in list: "until the table is complete, a field type the table does not list as Clone is not Clone (closed list, fail shut). Which of them should be Clone is a separate question — I would not decide it inside this ticket."
- **Web/Scripting (W1, R):** "So today the checker treats almost everything as Clone except a bare user struct. A user sees `T: Clone` reject `NoClone` directly but accept it wrapped in a list or in a derived struct. That is the worst DX shape: the rule has no edge a person can learn." "W1 only feels good if the 90% case just works."
- **DevOps (D1, R):** "So today the user sees two answers for one shape: `(Int, NoClone)` is not Clone, and `type P { a: Int, b: NoClone }` with `@derive(Clone)` is. Same structure, different verdict. That is the bug I care about."
- **AI/ML (A, R):** "**One rule, zero exceptions.** \"`@derive(X)` needs each field type to be X\" is the rule an LLM learns once from the Eq section and applies to all seven traits." On built-in types: "Nothing in Blink is move-only, so no built-in has a reason to refuse a bind copy."

#### Phase B — Debate highlights

One round. R stayed 6-0. On Q2, Minimalism and DevOps moved from L-any to L-parts, and PLT moved from L-parts to L-any. On Q3, Minimalism, DevOps and Web/Scripting moved to B-all.

- **PLT (moved to L-any):** "One cost I accept: if the language later loosens L-parts to L-any, nothing breaks; the reverse breaks code. That favours L-parts only when the answer is uncertain. It is not uncertain here: the spec already fixes cell sharing."
- **Systems (held L-any):** "We refuse Rust's over-bounding of `Id[T] { raw: Int }`, because that clone touches no `T`. Under L-parts, `type L[T] { xs: List[T] }` gets `T: Clone` for a clone that touches no `T` either. That is the same wart, one level down." "L-parts is stricter, and stricter is never unsound. So this is a preference for me, not a soundness point. If the vote splits, I can live with L-parts."
- **AI/ML (held L-parts):** "To predict E1401 under L-any, an AI must know which built-in generics are cells (List, Set, Map) and which store values (Option, Result, tuple, Range). The spec states that split in a different section (§3.6 *Shared cells*). Programmers do not keep that in mind when they write a derive."
- **Web/Scripting (held L-parts):** "To explain why the first line compiles, we have to explain cell sharing. That is a Stack Overflow question every month." "I concede two points. Few programs clone a list of a non-Clone type. And Systems is right that L-parts is \"stricter, never unsound\". So this is about which rule is easier to learn, not about soundness."
- **DevOps (moved to B-all, Ptr included):** "Fail-shut as a holding state has a tooling cost. Today `@derive(Clone) type H { f: fn(Int) -> Int }` compiles. Under fail-shut it becomes E1401 now and turns back into OK when the next ticket lands. Users then get an error that we already expect to remove." "If Ptr were not Clone, it would be the one built-in exception, the sentence above would gain a clause, and no unsafe copy would be stopped, because a bind copy of a Ptr is legal anyway."
- **Minimalism (moved to B-all):** "My fail-shut list was a way to avoid deciding the question inside this ticket." "`fn` types are Clone with no condition, because a fn value stores no value of its parameter or result types (PLT)."
- **Systems on Ptr:** "`Ptr[T]`: copies an address. It is Clone, but it appears only in an FFI region, so generic code outside FFI never sees it. To PLT on the sub-point: I agree that Ptr is Clone." "If Blink later adds a move-only or linear resource type, that type's declaration decides its own Clone status then."

All six ended Phase B with "stable, ready to vote".

#### Phase C — Final vote

- **Q1: does `@derive(Clone)` need each field type to be `Clone`?** — R (6-0)
  - **Systems:** R — "After [the derive-only Clone decision], every clone is one value copy and runs no user code, so R changes nothing in codegen or at run time. The only thing at stake is what `T: Clone` proves, and only R makes it prove something."
  - **Web/Scripting:** R — "One rule for all seven derives: \"a derive needs each field to have the trait.\" A JS or Python developer learns it once from Eq and never meets an exception."
  - **PLT:** R — "After [the derive-only Clone decision], Clone is a pure marker predicate. A marker is sound only when one inductive rule decides it for every type constructor. R is that rule". "The bounds come from a least fixed point over the parameters. The type being derived is assumed while its own fields are checked, so inference is decidable and recursive types derive."
  - **DevOps:** R — "Under R, `T: Clone` is a bound that proves something, so the E0306 help \"add `[T: Clone]`\" is advice worth following."
  - **AI/ML:** R — "All seven derives then follow one rule: \"`@derive(X)` needs each field type to be X\"."
  - **Minimalism:** R — "R takes away an exception: one rule then covers all seven derives and the built-in conditional instances."
- **Q2: are `List`, `Set` and `Map` `Clone` for every element type?** — L-parts (4-2: Systems, Web/Scripting, DevOps, AI/ML; L-any: PLT, Minimalism). Systems moved to L-parts on Minimalism's round-1 point that L-any lets `List` opt in for an element type. Minimalism moved back to L-any because PLT withdrew the Phase A premise that point rested on.
  - **PLT:** L-any — "The case for L-parts in round 1 rests on my Phase A sentence". "I withdrew that sentence because it is false. A bind of `Option[NoClone]` makes a new `NoClone` value. A bind of `List[NoClone]` makes only a second name for the same cell". "L-parts is also sound."
  - **Web/Scripting:** L-parts — "L-parts is also the safe direction: moving to L-any later breaks nothing, and the reverse does."
  - **Systems:** L-parts — "Minimalism's point turns my own S2 argument against me: under L-any, `List` opts in on behalf of `NoClone`, whose author did not. L-parts is stricter and never unsound. It costs nothing at run time. A later loosening to L-any breaks no code; the reverse would. It also matches Eq on the same containers."
  - **DevOps:** L-parts — "With L-parts, the note always names the innermost user type and the help is always \"add `@derive(Clone)` to `type X`\"." "If we later loosen L-parts to L-any, no program breaks. The reverse change does break programs."
  - **AI/ML:** L-parts — "With L-parts, the rule an AI must predict is one sentence". "That sentence matches the Eq, Debug and Hash rows on the same containers."
  - **Minimalism:** L-any — "In round 1 I moved to L-parts because of PLT's Phase A argument, and PLT has now withdrawn it." "L-any also needs no compiler change and breaks no code."
- **Q3: which built-in types are `Clone`?** — B-all (6-0)
  - **Systems:** B-all — "Blink has no move-only type. A bind already copies every built-in: a closure pointer, a reference to a StringBuilder, Channel or handle, a Ptr address. So refusing Clone on any of them protects nothing and breaks callback-field structs that work today." "Ptr is Clone; FFI-only limits where it appears, not whether it copies."
  - **Web/Scripting:** B-all — "\"Not Clone\" then means \"a user type without `@derive(Clone)`\" (or one that holds such a type by value). That gives one cause and one fix."
  - **PLT:** B-all — "`fn` types are Clone with no condition, because a fn value stores no value of its parameter or result types. `Ptr` is Clone: an address copy, legal on bind already, and E0601 governs where it goes."
  - **DevOps:** B-all — "Ptr is Clone: E-PtrOutsideFfiContext already keeps it out of non-FFI types."
  - **AI/ML:** B-all — "\"Every built-in type is Clone\" is the shortest closed list." "Ptr is included: a word copy that a bind already makes."
  - **Minimalism:** B-all — "Nothing in Blink is move-only, so no built-in has a reason to refuse a bind copy."

Concerns recorded with the votes:

- **PLT (Q1):** "The writer must state the fixed point (the self hypothesis for recursive fields, and no bound for a phantom parameter). Otherwise an implementation that bounds every parameter, as Rust does, can claim that it meets the text."
- **PLT (Q3):** "If Blink later adds a linear or resource type, \"every built-in is Clone\" must not be read as covering it. That type's own declaration must decide, so the writer should say \"every built-in type in v1\" and not \"every built-in type\"."
- **Web/Scripting (Q1):** "Unless E1401 lists every non-Clone field type in one diagnostic, the fix loop feels slow."
- **DevOps (Q1):** "For a field whose type comes from another package without `@derive(Clone)`, E1403 leaves the user no local fix. The help must say \"remove Clone from this @derive\", or users will hit an error with no fix they can apply."
- **AI/ML (Q1):** "The E1401 help must give the second fix plainly: remove `Clone` from the outer derive and use `let y = x`."
- **Systems (Q1):** "They must share one field walk, or Clone and Eq will disagree on edge cases (recursive types, aliases, phantom params)."
- **DevOps, Minimalism (Q3):** "The writer must print the full list in the trait table (fn types, StringBuilder, Channel and the other handles, Ptr, effect handler values)." (DevOps)
- **Web/Scripting (Q3):** "The two known gen1 gaps, the ICE for fn and StringBuilder and the Bytes refusal \"not built yet\", must be fixed in the same change as R. Otherwise users see B-all in the spec and an ICE or a refusal in the compiler." AI/ML, DevOps, Minimalism and Systems raised the same concern.

#### Phase D — Focused round on Q2

The 4-2 result on Q2 got one focused round and a new silent vote. In the round, PLT's withdrawn premise was dropped as a reason by every seat. Systems moved back to L-any in the debate and then voted L-parts. Minimalism moved to L-parts.

- **AI/ML:** "I concede PLT's correction." "My round-1 reply quoted the withdrawn sentence, and that sentence must not be the reason for L-parts." "Rust is the main source of \"derive Clone\" in training data, and there `Vec<T>: Clone` needs `T: Clone`."
- **DevOps:** "Minimalism's \"opt-in hole\" point leaned on the same premise, so I drop it as a reason too. My Phase C vote did not rest on that premise. It rested on the diagnostic surface and on which change can be undone later, and both still hold."
- **Web/Scripting:** "It does not, if we write the L-parts rule the way AI/ML did: a type is Clone when every value it stores is of a Clone type." "`fn(A) -> B` stores no `A` and no `B`. That is one test, applied the same way to every type."
- **Minimalism:** "YAGNI says to ship the smaller promise. L-parts promises less: it holds back `List[NoClone]: Clone`. If real code shows a need, we can grant it later with no break."
- **PLT:** "Both options are sound, and no seat says otherwise." "If L-parts wins, I do not object on soundness."
- **Systems:** "This is the strongest argument for L-parts, and I grant it. But it argues only for a cautious choice when the answer is uncertain."

Phase D vote: **L-parts 5-1** (Systems, Web/Scripting, DevOps, AI/ML, Minimalism; PLT dissents for L-any).

- **Systems:** L-parts — "Blink has already moved one built-in, Bytes, from shared storage to value semantics. If List ever goes the same way (copy-on-write, or an inline small-list form), L-any becomes wrong and must be tightened, and that breaks code. L-parts holds under either representation, and a later loosening breaks nothing."
- **Web/Scripting:** L-parts — "Under L-parts a user decides Clone by reading the type: \"does this type hold values of T? then it needs T: Clone\"." "the test reads type arguments and a closure's captures do not appear in its type."
- **DevOps:** L-parts — "Both options are sound, so the deciding question for my seat is which rule a diagnostic can explain at the derive site."
- **AI/ML:** L-parts — "A fn type is opaque about its captures, so it holds no A or B, and no exception is needed."
- **Minimalism:** L-parts — "L-parts promises less, and loosening it to L-any later breaks no program."
- **PLT:** L-any (dissent) — "Both rules are sound, and the Phase D replies now agree on that." "I grant the two real L-parts points: the Vec prior in training data, and the fact that only L-parts can be loosened later with no break. They are good reasons from the DX and caution seats, but neither is a soundness reason, and soundness is this seat's test."

Concerns recorded with the Phase D votes:

- **PLT:** "The writer must state the L-parts test at the level of the type (\"a built-in is Clone when each type argument it stores a value of is Clone; a `fn` type stores none\"), must decide `Channel[T]` explicitly, and must give \"same shape as Eq, can be loosened later\" as the reason, never \"a clone reaches nothing a bind does not\"."
- **Systems:** "The writer must state the criterion as \"Clone when every value it holds by its type arguments is Clone\", and must decide `Channel[T]` and `fn` types by that same sentence."
- **AI/ML:** "The writer must state the \"holds values of its type arguments\" criterion once, with `fn(NoClone) -> Int` (Clone: captures are not in the type) and `Channel[T]` (decided explicitly) as worked examples."
- **DevOps:** "`fn` types hold no value of their signature types even when a closure captures one, `Channel[T]` is decided explicitly, and phantom parameters get no bound."
- **Web/Scripting:** "The change breaks code that clones a `List`, `Set` or `Map` of a non-Clone type, and the type can be a foreign one. The CHANGELOG line and the E0306 note must name that case. They must also give the fix: `let ys = xs` shares the same cell with no bound."
- **Minimalism:** "the CHANGELOG must name List, Set and Map of a non-Clone type."

### Final Spec

A type is `Clone` when every value its type says it holds is `Clone`. A user type holds its fields. A built-in generic type holds values of the type arguments that it stores.

```blink
type NoClone { y: Int }

@derive(Clone)
type W { a: NoClone }                 // error[NonDerivableTrait] (E1401): `NoClone` is not `Clone`

@derive(Clone)
type L { items: List[NoClone] }       // error[NonDerivableTrait] (E1401): names `NoClone`

@derive(Clone)
type B[T] { v: T }                    // impl[T: Clone] Clone for B[T]

@derive(Clone)
type Tag[T] { n: Int }                // impl[T] Clone for Tag[T]: no field holds a `T`

@derive(Clone)
type Tree[T] { Leaf  Node(v: T, kids: List[Tree[T]]) }   // impl[T: Clone] Clone for Tree[T]

@derive(Clone)
type H { f: fn(Int) -> Int, sb: StringBuilder, g: fn(NoClone) -> Int }   // OK

fn dup[T: Clone](x: T) -> T { x.clone() }

fn f[T](b: B[T]) -> B[T] {
    b.clone()                         // error[TraitBoundNotSatisfied] (E0306): `B[T]` is `Clone` only if `T` is
}

fn main() {
    let b = B { v: NoClone { y: 1 } }
    let c = dup(b)                    // E0306: `B[NoClone]` is `Clone` only if `NoClone` is `Clone`
    let e = b                         // OK: a bind copy needs no `Clone`
    let xs = [NoClone { y: 1 }]
    let ys = dup(xs)                  // E0306: `List[NoClone]` is `Clone` only if `NoClone` is `Clone`
    let zs = xs                       // OK: shares the list with no bound
}
```

Locked points:

- `@derive(Clone)` needs each field type to be `Clone`, the same rule as the other derives. A concrete field type that is not `Clone` is `NonDerivableTrait` (E1401) at the declaration.
- On a generic type, the derive infers the fewest bounds: a field that holds a value of a type parameter adds `Clone` on it. A type parameter that no field holds a value of gets no bound. While the fields are checked, the instance being made is assumed, so a recursive type derives. An implementation that bounds every type parameter does not meet the rule.
- A `clone` call or a `T: Clone` bound on a type that is not `Clone` is `TraitBoundNotSatisfied` (E0306). In a generic body, `b.clone()` on `B[T]` with no `T: Clone` is E0306 at the definition. This closes the "unbounded `T` used beyond its bounds" hole for `.clone()`.
- `List[T]`, `Set[T]`, `Option[T]` and `Range[T]` are `Clone` when `T` is; `Map[K, V]` when `K` and `V` are; `Result[T, E]` when `T` and `E` are; a tuple when each element type is. The reason for `List`, `Set` and `Map`: the same shape as `Eq`, and the condition can be removed later with no break.
- Every built-in type in v1 is `Clone`. Scalars, `Str`, `Bytes`, `Never`, `StringBuilder`, `fn` types, `Handler[E]`, `Ptr[T]` and `Template[C]` are `Clone` with no condition. A `fn` type holds no value of its parameter or return types, and what a closure captures is not part of its type. `Ptr[T]` holds an address, not a `T`. `Channel[T]`, `Handle[T]`, `Iterator[T]` and `Buf[T]` hold values of `T`, so they are `Clone` when `T` is. A later linear or resource type states its own `Clone` status.
- "Not `Clone`" means a user type with no `@derive(Clone)`, or a type that holds a value of one at any depth.
- Every clone still gives the same value as `let y = x` ([the derive-only Clone decision]). This decision changes only which types are `Clone`.
- E1401 lists every failing field in one diagnostic and names the innermost user type and the chain. The fix `@derive(Clone)` is machine-applicable only for a type in the same package. For a type of another package, the help says only that package can derive `Clone`. The help also offers to remove `Clone` from the `@derive` and copy with `let y = x`. For `List`, `Set` and `Map`, a note says `let ys = xs` shares the value with no bound. No help offers a written `impl Clone` or a wrapper type.
- The E1403 help for a type of another package no longer offers a wrapper type (a type that holds a value that is not `Clone` is not `Clone` either). It offers `let y = x` or a request to the owner. This replaces help case 4 of [the derive-only Clone decision].

### Concerns

- PLT dissents on Q2: L-any is also sound, and the clone of a `List` makes no new element. The spec gives L-parts only the reasons "same shape as `Eq`" and "can be loosened later with no break".
- Code that clones a `List`, `Set` or `Map` of a type that is not `Clone`, or derives `Clone` over one, breaks. The type can be from another package. This is a breaking change before 1.0 and gets a CHANGELOG line that names that case and gives `let ys = xs` as the fix.
- The compiler gaps that the panel found must be fixed in the same change: an ICE for a closure or `StringBuilder` under `T: Clone`, and a refusal of `Bytes` under `T: Clone`.
- `Clone` and `Eq` must use one field walk in the derive check, or they will disagree on recursive types, aliases and phantom parameters (Systems).
