[< All Decisions](../DECISIONS.md)

# A `where` Item Fixes the Types of a Call — Design Rationale

**Gap:** §3.4 names the sources of a type argument: an annotation, the expected type, a later use and explicit type application. A `where` item was not on the list. In `impl[T] Sh for W[T] where Cfg[T]: Load[T] { fn n(self) -> Str { Cfg.load(self.v).name } }` only the `where` item fixes `A` of `Cfg` at `Cfg.load`. Read as written, the call was E0301. A bound on a binder (`fn f[T: Conv[U], U: Display]`, `a.conv()`) already fixed a type. The panel had to say whether a `where` item fixes anything, what happens when two candidates fit, where a later contradiction is reported, and whether the receiver form and binder bounds follow the same rule.

**Result:** 6-0 on both questions. A `where` item and a bound on a type parameter are candidates for a call, with the same rank as a global impl. The rule of §3c.2 decides the call. A candidate and an impl that give the same types count as one candidate. Phase A split 5-1 (DevOps proposed that a `where` item proves and never fixes). DevOps moved in Phase B round 1. No Phase D.

| Q | Result | Tally |
|---|---|---|
| Q1 | A `where` item and a binder bound are candidates with the same rank as a global impl. One fits: it fixes the open types. Fits that give different types: E0301 at the call. None: E0306. A later use never picks. A later line that contradicts the fixed type is E0300 at that line, with a required note that names the call and the candidate. Same rule for a type head, a receiver and a binder bound | 6-0 |
| Q2 | A `where` item and a global impl that give the same type to each open type argument of the call count as one candidate: the call is OK. A candidate that leaves a type argument open differs from one that fixes it | 6-0 |

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds. The excerpts below are verbatim. Probe names are kept; ticket numbers are cut.

#### Phase A — Independent proposals

Five seats proposed that a `where` item is a candidate impl. DevOps proposed that a `where` item proves and never fixes.

- **Systems:**
  > A `where` item is a dictionary that the code that uses the generic code passes in. After monomorphization, every `where` item becomes exactly one real impl. No-overlap (§3.6) makes sure there is only one. A `where` item has no body, so S1 cannot change which code runs. It only decides which types the body has before mono. It adds nothing at run time.

- **Web/Scripting:**
  > Blink already lets one matching impl fix type parameters from the argument. In §3c.2, `let one = Box.from([1, 2])` is OK because "only the first impl matches", so the argument fixed `T` through the impl. In the body, a where item is the impl. A JS or Python dev who writes "`Cfg[T]` can load a `T`" and then sees "`A` is unbound" will not see the difference between the two cases.

  > The second reason is p4. A binder bound already fixes a type today (`T: Conv[U]` gives `a.conv(): U`). If a where item cannot do the same, moving a bound from the binder to a `where` clause, which is a routine readability edit, changes what compiles.

- **PLT:**
  > Inside an impl body, a where item is a hypothesis: it is evidence the body may assume. At each instance, the caller's impl supplies that evidence. [...] The gap is whether a given joins the §3c.2 candidate set.

  > A fact I measured with gen1 at main: the receiver form through a where item on a concrete head does not work at all today. [...] `Get.get(self.c)` gives the same E0505. Method lookup on a concrete head does not consult where items, even when the annotation fixes everything.

- **DevOps/Tooling:** *(dissent in Phase A)*
  > **A `where` item never breaks a body.** If a `where` item fixed the head, adding a second item for another method would turn a working call into E0301 (p5). The cause would be in the header, and the user would see no edit near the call. Under A, adding an item only adds proofs, so it never adds an error.

  > Rust lets where-clause (param-env) candidates drive inference. A well-known papercut follows: you add `where T: From<X>`, and an unrelated `.into()` or `From::from` call in the same body stops inferring, because the where-clause candidate wins over the impls. The error then appears far from the edit.

- **AI/ML:**
  > Here the single impl that fits fixes `T`. When two fit, the call is E0301. Today a `where` item follows a different rule: it proves the call but never fixes a type. Binder bounds (p4) already fix types, and they are a third case. So a model has to learn three behaviours for one idea: "the thing that satisfies the obligation". I want one behaviour.

- **Minimalism:**
  > A `where` item is the third thing in that family. It is an impl that the body assumes. So the smallest language does not need a new rule here. It needs one fewer exception.

  > A `where` item and a global impl that both fit also give E0301. I reject Rust's rule that a param-env candidate wins over an impl.

#### Phase B — Debate highlights

One round. Two points were open: A against B, and the case of a `where` item and a global impl that give the same types (Minimalism had proposed E0301 for it; Systems, Web and AI/ML had proposed OK).

- **DevOps** moved to A:
  > I proposed B mainly because "adding a `where` item never breaks a body." That argument does not hold, for two reasons:
  > 1. §3c.2 already gives up the same property for global impls ("a new impl in a library can make a call an error"). Under A, the item that breaks a call is in the same impl header, a few lines up, which is closer than any library impl.
  > 2. PLT showed that B is not sound against §3c.2 unless it gets the patch "a given is still counted at the call". [...] Patched B carries the full candidate machinery and then discards its result, and that is a harder rule to explain in a diagnostic.

- **DevOps**, on the note at a later contradiction:
  > **The p6 note is required, not optional.** It is the late-fill rule of §3.4 ("without it the message does not say why the type is ..."). It must name both the call and the `where` item, because that item is the only source of `Int`.

- **AI/ML**, answering the Rust point:
  > In Rust, the where clause *wins* silently, and the error shows up far from the edit. A has no winner. If adding `where Cfg[Int]: Load[T]` makes a call ambiguous, the error is E0301 *at that call*, it names the new item, and it gives the repair: [...]

- **Minimalism** changed its position on the same-type case:
  > In Phase A I wrote "a `where` item and a global impl that both fit also give E0301". I take that back for the case where both give the same instance. E0301 is *CannotInferType*. If every candidate that fits gives the same type, that type is inferred, so there is nothing to refuse.

  > The other reading costs too much. If p1 broke when a library adds the blanket impl that makes its `where` item true, that would punish correct code for being redundant.

- **Minimalism**, on §3.6 "a bound constrains, it does not determine":
  > This sentence is about impl selection: whether a binder that appears in no header position can be filled. It does not cover inference inside a body. A changes nothing there, and E0909 stays as it is.

- **PLT** gave the exact test for "the same":
  > "Same" means the same substitution, not just "both fit". A global impl that leaves `A` open, next to a given that fixes it, gives a different substitution: [...]

All six said "stable, ready to vote" after round 1.

#### Phase C — Final vote

- **Q1: does a `where` item (and a binder bound) fix the type arguments of a call it proves?** (6-0, A)
  - **Systems:** A — "A `where` item is a dictionary that the caller supplies. At mono it turns into exactly one real impl, so if it is a candidate with the same rank as a global impl, the type checker models what codegen actually does. B makes a `where` item weaker than the impl it becomes, and nothing in codegen justifies that." Concern: "In p6 the E0300 is on a later line, while its cause is the `where` item. If the note does not name both the call and the `where` item, users will look for the bug in the wrong place."
  - **Web/Scripting:** A — "A is the rule users already learned from `Box.from([1, 2])`: one fitting candidate fixes the type, and two give E0301. [...] A also keeps the binder form and the `where` form of a bound equivalent, so moving a bound into `where` never changes what compiles." Concern: "a type can now come from a header line far from the call, so the E0300 note that names the call and the where item must ship with the rule, not later."
  - **PLT:** A — "Under A, a where item, a binder bound and a global impl all follow one rule: one match fixes the types, matches that differ are E0301 at the call, and a later use never picks. [...] Coherence (no overlap, no specialization) means the evidence chosen in the body is the same impl at every instance, so A is parametric and sound." Concern: "Typing loses weakening. Adding a where item can turn an OK call into E0301, and the p6 E0300 appears a line away from the call that fixed the type, so the note naming the call and the where item must be good."
  - **DevOps/Tooling:** A — "Under A, every diagnostic points at the call or at the line that does not fit. Each one has a note naming the source of the type: the `where` item, the bound or the impl. That note is the same data that LSP hover and inlay hints need, so tooling gets one model for impls, bounds and `where` items." Concern: "If the note naming `Cfg.load` and the `where` item is dropped or vague, the error can look impossible. The note must be a required part of the rule, as in the §3.4 late-fill rule."
  - **AI/ML:** A — "A gives a model one judgment for a global impl, a `where` item and a binder bound. [...] Every error under A is local and names its cause: E0301 is at the call with a note at each candidate, and E0300 is at the contradicting line with a note naming the item." Concern: "adding a `where` item to a header can turn a working call in the body into E0301. The E0301 note must name the new item and print both repairs (annotation and impl-qualified head), or models will churn on it."
  - **Minimalism:** A — "A doesn't add a rule. It removes one exception. §3c.2 already lets a single matching impl fix types (`Box.from([1, 2])`), and binder bounds already fix them (p4). A puts `where` items under that same rule." Concern: "Adding a second `where` item can turn a call that worked into E0301. The note at each candidate and an annotation help have to make the repair obvious."

- **Q2: a `where` item and a global impl that fit and give the same types** (6-0, one candidate)
  - **Systems:** one — "No-overlap (§3.6) means a redundant `where` item and the global impl are discharged by the same impl at mono: one body, one address. No body choice is ambiguous and the type is fully inferred, so E0301 (\"cannot infer type\") would report a failure that did not happen." Concern: "The redundant `where` item stays silent unless a lint reports it, so the header claims a dependency that the body does not need."
  - **Web/Scripting:** one — "E0301 means \"the compiler cannot tell which type\", and here there is only one type. [...] Q2-two would let a library that adds a blanket impl break untouched code with no change in meaning." Concern: "\"same substitution\" must be judged after the candidates are unified at the call, or an open-vs-fixed pair could slip through as \"same\". The ballot's last sentence covers this, and it needs a test."
  - **PLT:** one — "Two candidates that give the same substitution for every open variable are the same evidence at every instance (coherence), so E0301 would report a choice that does not exist." Concern: "The compiler must compare substitutions after it resolves aliases and its own inference variables. If it compares unresolved forms, it will call identical substitutions different and report a false E0301."
  - **DevOps/Tooling:** one — "An E0301 whose two notes give the same type has helps that print the same repair, so the user cannot act on it." Concern: "The comparison must be exact substitution equality on every open variable of the call, including one that a candidate leaves open."
  - **AI/ML:** one — "Q2-two would let an upstream blanket impl break downstream bodies that wrote a correct `where` item, far from the edit. It also traps a model that followed §3.6's advice to state the obligation." Concern: "the \"same substitution\" test needs an exact rule for a candidate that leaves a variable open."
  - **Minimalism:** one — "E0301 is *CannotInferType*. When every fitting candidate gives the same substitution, the type is inferred, so the error has nothing to report. Q2-one is just E0301 read correctly, not an extra rule." Concern: "\"Same substitution\" must compare open variables strictly."

### Final Spec

§3.6 *A Bound Fixes the Types of a Call*, with cross-references from §3.4 *Under-Determined Types* and §3c.2 *A Generic Qualifier That Matches Two Impls*.

```blink
trait Load[S] { fn load(s: S) -> Self }
type Cfg[A] { name: Str, a: List[A] }
type W[T] { v: T }
trait Sh { fn n(self) -> Str }

impl[T] Sh for W[T] where Cfg[T]: Load[T] {
    fn n(self) -> Str { Cfg.load(self.v).name }      // OK: the `where` item fixes `A` as `T`
}

impl[T] Sh for W[T] where Cfg[Int]: Load[T] {
    fn n(self) -> Str {
        let c = Cfg.load(self.v)                     // OK: `c` is Cfg[Int]
        let a: List[T] = c.a                         // E0300 at `c.a`, note names `Cfg.load` and the `where` item
        c.name
    }
}
```

- In a generic body, a `where` item and a bound on a type parameter are candidates for a call, with the same rank as a global impl. No candidate wins by rank.
- One candidate fits: it fixes the open types. Candidates that give different types: E0301 at the call. None: E0306.
- A later use never picks. A later line that contradicts the fixed type is E0300 at that line, with a required note.
- Candidates that give the same type to each open type argument are one candidate. A candidate that leaves an argument open differs from one that fixes it.
- The same rule covers a type head, a receiver and a binder bound.
- E0909 does not change: a `where` item still does not fill an impl binder that the header does not name.
