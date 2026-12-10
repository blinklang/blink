[< All Decisions](../DECISIONS.md)

# When a Failing Literal Does Not Report Again (E0306) — Design Rationale

The question: §3.6 *Bounds on a Type Declaration* said "A literal whose type comes from a written type does not report again." It did not say which paths "comes from" follows. Its three examples were one step each: an annotation on the same `let`, a parameter type, and a generic binder. The compiler filled the gap with a match on type spelling. So an unrelated written `S[Bad]`, such as the parameter of a function that nobody calls, hid the reports of literals whose `S[Bad]` came from inference.

The panel used this prelude:

```blink
trait Tr { fn m(self) -> Int }
type Bad { x: Int }
type S[T: Tr] { v: T, w: Int }
type P[A] { a: A, b: A }
fn k[T](a: T, b: T) -> Int { 0 }
fn id[T](a: T) -> T { a }
```

and these cases:

1. `let mut l: List[S[Bad]] = []` then `l.push(S { v: Bad { x: 1 }, w: 1 })`
2. `let n = k[S[Bad]](S {..}, S {..})`
3. `let p: P[S[Bad]] = P { a: S {..}, b: S {..} }`
4. `let d: S[Bad] = id(S { v: Bad { x: 1 }, w: 1 })`
5. Control, with no written `S[Bad]`: `let mut l = [S {..}]` then `l.push(S {..})`

Panelist text below is verbatim.

**Result:** 6-0 on each of three questions. No Phase D ran.

| Q | Result | Tally |
|---|---|---|
| Q1 | U: a failing literal is silent when inference, through any path, links it to a written type | 6-0 |
| Q2 | V1-reports: the linked written type must itself report the same failure (the same missing impl `X: Tr`) | 6-0 |
| Q3 | Via-call: the item's own written types, plus the signature of a function the item calls, linked at that call | 6-0 |

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds.

All six agreed on these points before the vote, so they were not on the ballot:

- The current sentence does not decide cases 1-4. The spec must say more.
- A match on type spelling never links a literal to a written type. That is the bug.
- The check runs when inference for the item ends. The count does not depend on line order.
- The §3.6 `g[V: Tr]` example stays: one report, at the literal.
- Nested: a written `W[Bad]` with `type W[T: Tr] { s: S[T] }` and an inner `S { v: Bad {..} }` literal gives one report, at `Bad` in `W[Bad]`. When the two bounds name different traits, both report.

#### Phase A — Independent proposals

All six said the current text does not decide cases 1-4. Systems, Web/Scripting, PLT, AI/ML and Minimalism proposed a link through inference (U), each with a different test for the written type. DevOps proposed a link through written types and signatures alone (D). Systems and Minimalism named "no skip at all" (N) as a fallback.

- **Systems (S1):** "at the end of an item's inference, a struct literal or variant constructor whose argument fails a bound does NOT report when its failing type argument is, by inference, the same type as a type argument at a written site that itself reports E0306 (or E0523/E1400) for the same type and the same trait." "What does NOT link: the same spelling in an unrelated item, or a written type that does not report (a written `List[Bad]` is no report of `Tr`, so it cannot cover an `S` literal)." On the nested case: "If `W` were `W[T: Tr2]` with `S` on `Tr`, the causes differ (`Bad: Tr2` vs `Bad: Tr`) and both report."
- **Web/Scripting (W1):** "a struct literal or variant constructor that fails a declaration bound reports E0306 **only when no written type fixes the failing type argument**." "Mental model in one line: **fix the type you wrote; values that had to match it don't report again. If you wrote no such type, each value that builds it reports.**"
- **PLT (P1):** "The argument **comes from a written type** when its class holds a type the program wrote". PLT asked the spec to state an invariant: "every failed bound obligation gets at least one report, and an obligation that a written type causes gets its report only at the written type." On scope: "classes do not cross item boundaries (a written parameter in `take` and a literal in `main` meet only through the call's instantiated signature, which is unification inside `main`'s item)."
- **DevOps (D1):** "A struct literal or variant constructor does not report E0306 when the type argument in its failed slot is fixed **by written types alone**." "When any step needs the type of a value (a sibling argument, an earlier element, another literal, a variable whose type was inferred), the origin is \"inferred\", and the literal reports, at the literal, per the per-site rule." DevOps set four tests: "One fix, one report." "Never hide a cause." "Stable across compiler versions." "Local."
- **AI/ML (A):** "A literal reports E0306 unless inference makes its type the same type as a written occurrence of that type. \"The same type\" follows every path inference follows. No path list." AI/ML found the trap: "`Bad` is written, but nobody wrote `S[Bad]`, so no written site reported this cause. The literal reports. A rule that tracks where each argument came from would wrongly skip this report."
- **Minimalism (M1):** "A literal is silent when inference joins it to a written type that reports the same missing impl". "A written type in another item never joins (inference is per item)." On its fallback (M0), every failing literal reports: "I rank M0 second. I would take it over any path list."

#### Phase B — Debate highlights

One round. AI/ML's trap decided Q2. DevOps moved from D to U. Systems and Minimalism dropped N. Web/Scripting and PLT moved from V1-class to V1-reports, and AI/ML moved from V1-whole to V1-reports. Minimalism moved from same-item to via-call.

- **PLT withdrew V1-class:** "Under my V1-class, the failing argument `T`'s class holds the written `Bad` of `let b: Bad`, so the literal is silent, and `let b: Bad` reports nothing. Zero reports. That breaks the very invariant I asked the writer to state". "The thing that must be derived is the *application* `S[..]` that carries the bound, not its argument."
- **Web/Scripting moved:** "That is wrong: the program fails a bound and prints nothing." "From my seat this is the property a developer relies on: a literal is silent only when another error on screen has the same fix."
- **AI/ML moved from V1-whole:** "It decides the trap the same as V1-whole. And it guarantees the invariant by construction: a literal is silent only when a report exists at a written site for the same failure."
- **Systems on V1-whole:** "In `let x: W[Bad] = W { s: S { v: Bad { x: 1 }, w: 1 } }`, nobody wrote `S[Bad]`; the inner literal unifies with `W`'s field type `S[T]`, which reports nothing. V1-whole then reports the inner literal too: 2, not the 1 every seat wants."
- **DevOps moved from D to U:** "D gives 2 reports here, and U gives 1. Both reports have one fix". "D's \"break at a value\" was a cut I put in for no user-visible gain. I drop D and vote U."
- **Minimalism on D and late fill:** "If it were, the literal would be silent under every option (that is case 1). So U is the option that follows the late-fill decision, and D gives an extra report it does not allow."
- **PLT on D:** "Rename a subexpression into a `let` and the count changes: that is not compositional."
- **Minimalism conceded same-item:** "\"A written type in another item never joins\" breaks the §3.6 `f1` example, where the one report is at the parameter type in `f1`." "I withdraw \"same item\" as a separate clause. It is already implied by \"linked by inference\", and as I wrote it, it was wrong."
- **Systems dropped N:** "case 3 gives three lines for one missing `impl`, and after the user fixes the annotation the two literal reports turn into E0300 on the same lines, so they never named a second repair. I drop N."

All six ended Phase B with "stable, ready to vote". No Phase D ran: no question was closer than 6-0.

#### Phase C — Final vote

- **Q1: when a failing literal is silent** — U (6-0)
  - **Systems:** U — "the test reads the final unification classes once, when inference for the item ends, so the count does not depend on how the checker walks the item, on line order, or on whether the user pulls a literal into a `let`."
  - **Web/Scripting:** U — "A developer asks one question: \"did this value have to match a type I wrote?\" U answers it the way they read the code, through variables, helpers and pushes."
  - **PLT:** U — "The links are the ones the spec's own unification makes, so the count follows from the type system and not from a second notion of \"origin\"."
  - **DevOps:** U — "One fix should give one row in the problem list, one quick fix and one error in an LLM fix loop."
  - **AI/ML:** U — "One rule with no path list decides every construct the spec never names (`??`, fold, closures, push), so a model can apply it from the spec alone."
  - **Minimalism:** U — "One test, with no list of paths. A new language form (a new sugar, a new builtin method) needs no spec change and starts no new panel."
- **Q2: what the linked written type must be** — V1-reports (6-0)
  - **Systems:** V1-reports — "it is the only option that keeps \"every failed bound gets at least one report\" by construction".
  - **Web/Scripting:** V1-reports — "The `let b: Bad` trap shows that V1-class can print zero reports for a real failure, which is the worst possible outcome."
  - **PLT:** V1-reports — "silence is sound only when a linked written site reports the same obligation `X: Tr`."
  - **DevOps:** V1-reports — "It is the invariant written as the rule: a literal goes silent only when a row with the same fix stays on screen."
  - **AI/ML:** V1-reports — "A missing error is the one case a model cannot self-correct from."
  - **Minimalism:** V1-reports — "It is the only option that needs no added clause".
- **Q3: where the linked written type may be** — Via-call (6-0)
  - **Systems:** Via-call — "a call instantiates the callee's signature into the caller's inference, so the link forms inside the caller's item and only when a value actually flows through that call."
  - **Web/Scripting:** Via-call — "An uncalled `fn take` links to nothing, so the bug stays fixed."
  - **PLT:** Via-call — "A callee's signature enters the caller's inference at the call, instantiated there, so linking through it is still per-item inference."
  - **DevOps:** Via-call — "The callee's signature is an input to the caller's inference, and the §3.6 `f1` example needs this link."
  - **AI/ML:** Via-call — "It keeps the §3.6 `f1` example (one report, at the parameter) and still fixes the bug: an uncalled `take` links nothing."
  - **Minimalism:** Via-call — "It is what \"linked by inference\" already means: a callee's signature is instantiated inside the caller's inference, and nothing else crosses the item boundary."

Concerns recorded with the votes:

- **Systems:** "\"same failure\" must key on the identity of the argument type and of the trait, not their names, or two namesake `Bad` types from different modules will cover each other." "the callee's report mark must be computed before the caller's literal test runs (or computed on demand), or the skip depends on item order, which the spec forbids."
- **Web/Scripting:** "a silent literal far from the written type (a fold seed, a closure body) is hard to find. The one report should list the covered literals as related locations so the editor can show them."
- **PLT:** "\"Same failure\" must be keyed on the missing impl (`X: Tr`), not on the type constructor, or the nested `W[Bad]` case will regress to 2 in the implementation."
- **DevOps:** "If a later inference change adds or removes a link, the count changes in golden tests with no change in the program. So the impl needs tests that pin the count on each path listed in the ticket." "The one report should carry the call-site literal as a related location (LSP relatedInformation, `--json` related spans)".
- **AI/ML:** "\"The same failure\" needs a precise test (same argument and same trait). If the implementer compares spelling, not identity, the bug comes back in a new form."
- **Minimalism:** "The writer may state Via-call as a separate rule next to U. It should be one consequence of U, not a second clause that a later reader could read as a separate path list."

### Final Spec

The examples use §3.6's `S[T: Tr] { v: T }`, with `fn f1(s: S[Bad])` from the same section.

```blink
type P[A] { a: A, b: A }
fn k[T](a: T, b: T) -> Int { 0 }
fn id[T](a: T) -> T { a }

fn linked() {
    let mut l: List[S[Bad]] = []                  // E0306 at `Bad`
    l.push(S { v: Bad { x: 1 } })                 // no report: `push` links it to the annotation of `l`
    let n = k[S[Bad]](S { v: Bad { x: 1 } }, S { v: Bad { x: 2 } })
                                                  // one E0306, at `Bad` in `k[S[Bad]]`
    let p: P[S[Bad]] = P { a: S { v: Bad { x: 1 } }, b: S { v: Bad { x: 2 } } }
                                                  // one E0306, at `Bad` in the annotation
    let d2: S[Bad] = id(S { v: Bad { x: 1 } })    // one E0306, at `Bad` in the annotation
    let r = f1(S { v: Bad { x: 1 } })             // no report here: the one report is at `Bad` in `f1`
}

fn late_fill() {
    let mut m = []
    m.push(S { v: Bad { x: 1 } })                 // no report: the late fill links it to `z`
    let z: List[S[Bad]] = m                       // E0306 at `Bad`
}

fn not_linked() {
    let mut l = [S { v: Bad { x: 1 } }]           // E0306 at `S`
    l.push(S { v: Bad { x: 2 } })                 // E0306 at `S`: nobody wrote the type, so each literal reports
    let b: Bad = Bad { x: 1 }                     // OK: `Bad` alone breaks no bound
    let s = S { v: b }                            // E0306 at `S`: `let b: Bad` reports nothing, so it covers nothing
}
```

```blink
fn take(s: S[Bad]) -> Int { s.v.x }               // E0306 at `Bad`

fn main() {
    let n = k(S { v: Bad { x: 1 } }, S { v: Bad { x: 2 } })   // E0306 at each `S`
    let mut l = [S { v: Bad { x: 1 } }]           // E0306 at `S`
    l.push(S { v: Bad { x: 3 } })                 // E0306 at `S`
}
```

```blink
trait Tr2 { fn n(self) -> Int }
type O[T: Tr] { s: S[T] }                         // OK
type O2[T: Tr2] { s: S[T] }                       // E0306 at `T` in `S[T]` (no implied bounds)

fn nested() {
    let o: O[Bad] = O { s: S { v: Bad { x: 1 } } }       // one E0306, at `Bad` in `O[Bad]`
    let o2: O2[Bad] = O2 { s: S { v: Bad { x: 1 } } }    // E0306 at `Bad` in `O2[Bad]` (no `Bad: Tr2`)
                                                         // and E0306 at the inner `S` (no `Bad: Tr`)
}
```

Counts:

| Program | E0306 reports |
|---|---|
| Case 1: `l: List[S[Bad]]`, then `l.push(S {..})` | 1, at the annotation |
| Case 2: `k[S[Bad]](S {..}, S {..})` | 1, at the type argument |
| Case 3: `let p: P[S[Bad]] = P { a: S {..}, b: S {..} }` | 1 |
| Case 4: `let d: S[Bad] = id(S {..})` | 1, at the annotation |
| Control: `let mut l = [S {..}]`, then `l.push(S {..})` | 2, one at each literal |
| Trap: `let b: Bad = Bad { x: 1 }`, then `S { v: b }` | 1, at the literal |
| Late fill: `m.push(S {..})`, then `let z: List[S[Bad]] = m` | 1, at the annotation |
| `f1(S {..})` with `fn f1(s: S[Bad])` | 1, at `Bad` in the parameter of `f1` |
| The bug program: uncalled `take`, `k(S {..}, S {..})`, `[S {..}]`, `push(S {..})` | 5: one in `take`, one at each literal |

Locked points:

- A failing literal does not report when inference, through any path, links it to a written type that reports the same failure. There is no list of paths: a variable, an assignment, a binder that a written type argument or receiver fixes, a generic return, `??`, a fold start value, a closure checked against a written function type, `push` or `insert`, a field and a late fill all count.
- The same failure is the same missing impl `X: Tr`: the same type and the same trait. It is not the same spelling and not the same declaration. Two namesake types from two modules never cover each other. A written type that reports nothing never covers.
- Every failed bound gets at least one report.
- A match on type spelling never links a literal to a written type.
- The test runs when inference for the item ends. The count does not depend on line order, or on whether a literal sits in a `let`.
- A call puts the callee's signature into the caller's inference. That is how a callee's parameter or return type links a literal. It is a consequence of the link rule, not a second rule. Other items' bodies and uncalled functions never link.
- The `g[V: Tr]` example stays: one report, at the literal.
- A written outer `W[Bad]` with `type W[T: Tr] { s: S[T] }` covers an inner `S` literal. When the two bounds name different traits, both report.
- The same rule holds for E0523.

### Concerns

- The test must use the identity of the type and of the trait. An implementation that compares names brings back the bug in a new form.
- A covered literal can be far from the one report: in a fold seed, a closure body, or a call whose callee sits in another file. The panel asked for related locations on the one report, at each covered literal and at the call site. That is tooling, and it goes to the implementation, not the spec.
- A change in what inference links changes the count with no change in the program. The implementation needs a test that pins the count on each path the panel named.
