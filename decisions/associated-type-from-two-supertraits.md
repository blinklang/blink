[< All Decisions](../DECISIONS.md)

# An Associated Type from Two Supertraits: Design Rationale

Two traits can each declare `type Out`. The spec did not say what `Self.Out` is in a trait that has both as supertraits. The compiler used the order of the header, so a change of that order changed a type with no message, and the build could then fail:

```blink fragment
trait P { type Out  fn p(self) -> Self.Out }
trait Q { type Out  fn q(self) -> Self.Out }
trait B: P + Q { fn d(self) -> Self.Out { self.p() } }     // the `Out` of `P`, or of `Q`?
```

### Panel Deliberation

The six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) answered this question together with the [rules for associated types](associated-types.md). The numbers are those of the ballot. The first question was whether the language must do anything.

#### Phase A: Independent proposals

All six seats answered that the language must act, and that the error belongs at the place that writes `Self.Out`.

- **Systems:** "An error at the header would forbid the use of two libraries together for a name that nobody uses."
- **Web/Scripting:** "`check` passes, and the order of the header picks the type. That is the worst case."
- **PLT:** "The order of the header picks the type today, and the build fails."
- **DevOps:** "The author of `B` can own neither `P` nor `Q`, and could not repair a header error."
- **AI/ML:** "`trait B: P + Q` is legal, and `p1b`, `p1c` and `p2` still run."
- **Minimalism:** "The header `trait B: P + Q` is legal, and a `B` that never writes `Self.Out` runs as today (`p1b`, `p1c`)."

Rejected:

- The first or the last supertrait wins. DevOps: "the header order changes a type with no message".
- An error at the header. Web/Scripting: "it refuses programs that work."

One trait with two argument lists, `C[Int] + C[Str]`, is two sources. PLT: "`C[Int]` and `C[Str]` are two traits here, with two `Out`. One trait with the same arguments by two paths (`p7`) is one `Out`: legal, prints `1`."

#### Phase B: Debate highlights

- **A qualified type.** AI/ML proposed `(P for Self).Out` and moved: "I wrote that without `(P for Self).Out` a signature has no repair. sys (`fix.bl`) and web (`mid.bl`) show one that runs today". The repair is a trait in the middle, which has one supertrait.
- **What stays impossible.** Systems: "What stays impossible is one signature that names both. `(P for Self).Out` is then the right form, and it can come later, since each such program is an error until then."
- Minimalism moved from E0522 to a new error, and accepted the error for a second declaration.

#### Phase C: Final vote

**Q8. The error for `Self.Out` with two sources?** A new error, at the place that writes the name (A), 6-0. The other option (B) was E0522. The same error covers `S.Out` with `S: P + Q`.

- **Systems:** "The repair of E0522 is `Trait.method(x)`, and a type has no such form."
- **Web/Scripting:** "The fix that E0522 gives, `Trait.method(x)`, does not exist for a type."
- **PLT:** "The fault is like E0522, but the repair is not."
- **DevOps:** "The page of E0522 tells the user to write `Trait.method(x)`, and that form does not exist for a type."
- **AI/ML:** "The text of E0522 gives `Trait.method(x)`, which does not compile for a type."
- **Minimalism:** "The repair of E0522 is `Trait.method(x)`, and a type has no such form."

**Q9. `trait B: P { type Out }`, where `P` declares `Out`?** An error at the `Out` of `B` (A), 6-0. The other option (B) made the declaration legal. The error is `DuplicateMember`, with a note at `P`, and `Self.Out` in `B` gives no second error.

- **Systems:** "With B, no signature in `B` can write the `Out` of `B`, so the declaration has no use."
- **Web/Scripting:** "The author of `B` who writes `type Out` again most likely wants the one of `P`, or does not know that it is there."
- **PLT:** "With B, the declaration is legal but no signature can use the name: `Self.Out` in `B` and `S.Out` with `S: B` are both errors."
- **DevOps:** "One error at the line to edit, not one at each use."
- **AI/ML:** "One error at the line that must change is better than a legal name that nobody can use."
- **Minimalism:** "If B may declare it, no line of `B` can name it, so the form has no use."

**Q10. `(P for Self).Out` as a type?** Not now (A), 6-0.

- **Systems:** "Most cases have a repair that runs today with no new form."
- **Web/Scripting:** "Two `Out` in one trait is rare, and the trait in the middle works."
- **PLT:** "But the trait in the middle repairs most cases today, and no program needs the rest."
- **DevOps:** "No program needs it, the repair of question 8 runs today, and the form can come later with no break."
- **AI/ML:** "A `let` with no type and a trait in the middle both run today, so the form has no program that needs it."
- **Minimalism:** "No program needs it, and it changes a rule of §3c.4."

### Final Spec

§3.6 *Associated Types*:

```blink fragment
trait B: P + Q {                                           // legal
    fn d(self) -> Self.Out { self.p() }                    // error[AmbiguousAssociatedType] at `Self.Out`
}
fn f[S: P + Q](s: S) -> S.Out { s.p() }                    // error[AmbiguousAssociatedType] at `S.Out`

trait PD: P { fn d(self) -> Self.Out { self.p() } }        // the repair: one source
trait B2: PD + Q { }

trait B3: P { type Out }                                   // error[DuplicateMember] at `Out`; note: `P` declares it
```

- One declaration that arrives by two paths is one source, so it is legal. This case and `C[Int] + C[Str]` were not on the ballot. All six proposals call `C[Int] + C[Str]` two sources, and all six call the two paths one source.
- The order of a header or of a bound does not change a type.
- The panel voted for a new error, and the writer chose the spelling `AmbiguousAssociatedType`. The name was not voted.
- A signature that needs both types in one trait has no form today.

AI-first review (the score of the moderator, not a vote): learnability pass (two sources are an error, as for a method name); consistency pass (E0733 has the same rule for a method); generability pass (the header stays legal, and only the written name is an error); debuggability pass (the help prints the trait in the middle with the real names); token efficiency fail (the repair needs one more trait). 4/5.
