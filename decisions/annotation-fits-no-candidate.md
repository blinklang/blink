[< All Decisions](../DECISIONS.md)

# An Expected Type That Fits No Candidate: Design Rationale

**Question:** a call has candidates (a global impl, a `where` item or a binder bound) that fit its receiver and arguments, but the expected type of the call (an annotation, a parameter type, a return type or a field type) fits none of them. Which error does the call get, where is it reported, and which help does it show? Before this vote the same mistake gave E0300, E0306, E0301 or E0522, depending on where the candidate came from.

**Result:** V1 6-0 (E0300), V2 6-0 in Phase D (the call is the site, for every E0300 on an expected type), V3 6-0 in Phase D (keep the `where` help as the second help line, with conditions). V2 and V3 had no majority or a 4-2 split in round 1 and went to a Phase D debate.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal, debate and vote rounds. The excerpts below are verbatim. Probe names (g1 to g6, h1 to h5) are the names used in the panel brief. Ticket numbers are cut.

#### Phase A: Independent proposals

Four seats (systems, web/scripting, DevOps/tooling, AI/ML) proposed E0300 (option E). PLT and minimalism proposed E0306 (option F).

- **Systems** (E0300 at the call, one note per candidate):
  > **Rule.** The compiler finds the candidates in two steps.
  >
  > 1. **Pre-fit.** It finds the candidates that fit the receiver and argument types, with no expected type.
  > 2. **Post-fit.** It removes the candidates that the expected type of the call rules out. The expected type comes from an annotation, a parameter type, a return type or a field type.

  > When the call has candidates and the program asks for a type that none of them gives, the bug is the type the program asks for, so E0300 is correct. E0306 ("no impl exists") is correct only when the receiver and arguments alone fit nothing.

  ```blink
  impl[T] Sh for H[T] where Cfg[T]: Get[T] {
      fn n(self) -> Str {
          let s: Int = self.c.get()   // error[TypeError] (E0300) at `self.c.get()`: expected Int, got T
                                      //   note: the `where` item `Cfg[T]: Get[T]` at line 7 is the one candidate
                                      //   help: annotate `let s: T`
                                      //   help: or write `where Cfg[T]: Get[Int]` on the impl
          self.c.name
      }
  }
  ```

- **Web/Scripting** (E0300 at the call, a label on the annotation):
  > **Rule.** Matching runs in two steps:
  > 1. **Arguments and receiver.** A candidate (a where item, a bound or a global impl) fits when the arguments and the receiver match it. If no candidate fits, the call is E0306 (already decided). If two or more fit and give different types, step 2 runs.
  > 2. **Expected type.** The expected type (an annotation, a parameter type, a return type or a field type) narrows the candidates from step 1, as §3c.2 says: ...

  > The note is required only when a candidate fixed an open type argument. A call with a fixed return type, such as `1.to_string()`, needs no note.

  > **"Trait bound not satisfied" is the wrong frame for a wrong annotation.** Most often, `let s: Int = ...` on a call that gives T means the annotation is wrong, not that a where item is missing. E0300 says "you wrote Int, the call gives T", which is the message a JS or Python developer expects.

- **PLT** (E0306, the expected type takes part in "fits"):
  > In a bidirectional system, the expected type of a call is an input to that call's typing judgment, just like its arguments and receiver. §3c.2 already treats it that way: the expected type fixes the type parameters, "and then one impl matches". So "fits" is already a relation over the inputs, the receiver, the arguments and the expected type together.

  > The code of a diagnostic should not change under the repair that makes the program compile. In g2, adding `impl Get[Str] for Cfg[Int]` makes `let s: Str = c.get()` compile with no other edit. So the defect is a missing instance, not a mismatch.

  ```blink
  let s: Str = c.get()               // E0306 at `c.get`: no `impl Get[Str] for Cfg[Int]`
                                     //   note: expected type Str (annotation on `s`)
                                     //   note: `impl[A] Get[A] for Cfg[A]` gives Int
  let n: Str = c.name.len()          // E0300 at the `let`: `len` has no open type argument
  ```

- **DevOps/Tooling** (E0300 at the call, one note per candidate):
  > **None is left: E0300 at the call.** This rule is new. The primary span is the call. A secondary label is on the annotation, param, return or field type ("expected `Int` because of this"). There is one `note:` for each candidate from stage 1, which names it, gives its line and gives the type it gives. That is the same note shape as E0301 and as the later-line E0300 note in §3.6.

  > **The code does not change when the number of candidates changes.** Today, add one impl or `where` item and the same line goes from E0300 to E0306. That breaks `blink check --json` consumers and changes the error that tutorials and LLM training data show.

  ```blink
  impl[T] Sh for H[T] where Cfg[T]: Get[T], Cfg[T]: Get[Str] {
      fn n(self) -> Str {
          let s: Int = self.c.get()   // error[TypeError] (E0300) at `self.c.get()`
                                      //   note: `Cfg[T]: Get[T]` gives T
                                      //   note: `Cfg[T]: Get[Str]` gives Str
                                      //   help: change the annotation to `T` or `Str`
          let u: Str = self.c.get()   // OK: the annotation leaves one candidate
          u
      }
  }
  ```

- **AI/ML** (E0300 at the expected-type site, in Phase A):
  > **Thesis:** each error code should map to one repair, the same in every form. An AI reads the code first and the help line second. Today the same mistake gives E0300, E0306, E0301 or E0522 depending on where the candidate comes from (g1–g6, h2). That makes the code useless as a signal.

  > The expected type fits none of the candidates (whether there is one candidate or several): **E0300 at the expected-type site** (where E0300 lands today for a plain mismatch). It has one `note:` for each candidate, naming that candidate, its line and the type it gives. One `help:` changes the annotation to a type that a candidate gives.

  > Today's E0306 help is a trap. "write `where Cfg[T]: Get[Int]`" compiles. But it puts a new bound on every user of the impl and usually hides a typo in the annotation. A model follows help lines literally, so this help turns a local error into a semantic change that spreads to other code.

- **Minimalism** (E0306, the text in force already decides it):
  > **Position: the spec already decides this, so it does not need a new rule. It needs two examples and one note line.**

  > §3.6 has two examples marked "OK: the annotation leaves one candidate." For an annotation to leave one candidate, it must remove the others, so the annotation is part of whether a candidate fits.

  > **E0301 for Case B** says the candidates "tie" when none of them fits, which is false.

#### Phase B: Debate highlights

One round. All six seats ended it with "stable, ready to vote". Two seats moved from E0306 to E0300, one seat moved its site, and three seats measured what rustc does.

**PLT moved from F (E0306) to E (E0300):**
> Digest fact 3 is right. My "rejected alternative" described a hybrid that nobody proposed. Option E gives E0300 whatever the candidate count, so it does not have the dependence on cardinality that I objected to. That removes my main argument against E.

> My own Phase A rule needs an "open type argument" test to decide when E0300 still applies. That test is invisible at the call site.

PLT then set conditions on E:
> 1. **The order is part of the rule.** Stage 1 fits the receiver and arguments with no expected type. Stage 2 filters the result by the expected type.

> 2. **The note is required** whenever a candidate fixed an open type argument. One note per candidate, each with its line and the type it gives. [...] When several candidates are left and none fits, the message says "no candidate gives Int"; it does not claim a single type that the call gave.

**Minimalism moved from F (E0306) to E (E0300):**
> My Phase A case for F was that it adds the least: "the text already decides it." After reading the other five proposals, I now think E adds less, for three reasons.

> **E reuses an error shape the panel already decided, and F makes a new one.** §3.6 already has "E0300 + a required note that names the call and the candidate" for a later line that contradicts the fixed type. Under E, the call's own annotation gets that same error, with the same note.

> §3c.2 does not decide between E and F, and my Q0 claim was too strong.

**AI/ML moved its site from the expected-type site (the `let`) to the call:**
> **E-site: I move to the call** as the primary span, with a label on the annotation ("expected because of this"), as sys, devops and web proposed. That matches rustc's layout, which models know. One site for every form is better than my "where E0300 lands today", which is the let for g1 and the argument for h5.

**Rust facts, measured with rustc by three seats:**
- **AI/ML:**
  > Rust uses the one fitting candidate first and reports a mismatch (E0308) for both the where-clause case (Case A) and the single-global-impl receiver case (g2). The `Box::from` E0277 that min and plt cite comes from std having many `From` impls for `Box`. That is Case B, not Case A.
- **DevOps:**
  > So Rust commits to a single candidate and then reports a mismatch. It goes to E0277 only when there are several candidates. Rust's code depends on the count, which is the exact defect that every Blink proposal rejects.
- **Web:**
  > Rust changes its error code with the number of candidates: one candidate gives a mismatch, several give a missing-bound error. plt calls that non-compositional, and the plt critique hits Rust. It does not hit Option E.
- **PLT** withdrew its Rust argument:
  > That is an artifact of when the obligation is solved, not a design. I withdraw the Rust line as an argument.

**The repair test does not choose.** Four seats answered PLT's "the code should not change under the repair" argument the same way. Systems:
> But changing `let s: Str` to `let s: Int` also makes g2 compile, with no other edit. Both repairs exist in every case, so the test cannot choose between them.

**Help and site, still open after round 1:**
- (dissent) **Web** moved to drop the `where` help:
  > **E-help: I move to aiml's position and drop the where-item help.** The only help is to change the annotation to a type a candidate gives.
- (dissent) **Minimalism** held weakly for dropping it:
  > **E-help:** drop the where-item help. I hold this weakly.
- **Systems, DevOps, PLT and AI/ML** kept it as the second line. AI/ML:
  > **E-help: I move to keep the where-item help, with a required order.** The annotation help comes first. The where-item or bound help comes second, only in a generic body, and only in Case A (one candidate).

#### Phase C: Vote

**V1. Candidates fit the receiver and arguments, but the expected type fits none of them: E (E0300), 6-0.** F (E0306) got no vote. The vote also recorded as agreed, with no objection from any seat: one rule for every form; E0306 at the call when the receiver and arguments fit nothing; the candidate note required when a candidate fixed an open type argument; E0522 gone for two binder bounds; "no candidate gives Int" for several candidates left.

- **Systems:** E
  > E0306 must keep one meaning: the receiver and arguments fit no candidate, so an impl or bound is missing. A tool or an LSP quick-fix can then act on the code alone.

  Concern:
  > In Case B, E0300 has no single "got" type. The implementation must use the "no candidate gives Int" form, or it will print a false "got X".
- **Web/Scripting:** E
  > The developer wrote a type, and the call gives another type. "Expected Int, got T" says exactly that, and a JS, TS or Python developer reads it without having to think about traits or impls.

  Concern:
  > The E0306 versus E0300 split depends on whether the receiver and arguments fit some candidate. If the arguments are also wrong, the developer may first see E0306 and then E0300 after fixing them, so the spec must show an example of that two-step case.
- **PLT:** E
  > E makes E0300 the code for every case where a written type disagrees with what a call gives. It does not depend on whether a trait parameter is open, which the reader cannot see at the call.

  Concern:
  > The two-stage order must be written as part of the rule. Otherwise an implementer may fold the expected type into stage 1, and the codes drift back to F per form.
- **DevOps/Tooling:** E
  > E gives one code for "the value has the wrong type", so the code does not depend on how the callee is declared. Under F, `c.name.len()` and `c.get()` give different codes, and the call site shows no reason why.

  Concern:
  > Implementers may drop the candidate note from the E0300, and then the user sees "got T" with no source for it. The note must be a tested requirement.
- **AI/ML:** E
  > Under E, E0300 means one thing for every call: "the expected type disagrees with what the call gives."

  Concern:
  > In Case B there is no single "got" type, so if the writer drops the plt condition 2 wording, the message may name one candidate's type as if it were the call's type and mislead the reader.
- **Minimalism:** E
  > E reuses the shape the panel already decided for a later line, E0300 plus a note that names the candidate. A wrong annotation then gets one error shape, whether it is on the call's line or on a later line.

  Concern:
  > an author who meant to add a where item now has to read the note to find that repair, because the code no longer points to it.

**V2 (site), round 1: S2 4, S3 2, S1 0.** S2 (sys, web, devops, aiml): the call is the primary span, with a label on the expected-type site, for every E0300 on an annotation, plain mismatches included. S3 (plt, min): at the expected-type site. S1 (the call for this rule only): no vote. A 4-2 result opened Phase D.
- **Systems:** S2 (fallback S1)
  > One site rule for every E0300 on an expected type is what a tool can rely on. h3, h5 and the later-line E0300 in §3.6 already report at the expression.
- **Web/Scripting:** S2
  > Pre-1.0, moving the site of a plain mismatch costs nothing.
- **DevOps/Tooling:** S2
  > With S2, every annotation mismatch has one layout: primary span on the expression, "expected because of this" on the annotation. That is what rustc and the TypeScript server do, and it is what h3 and h5 already do for param and return types.
- **AI/ML:** S2
  > S1 brings back the hidden split I objected to under F. `let s: Str = c.first()` would report at the `let`, while `let t: Str = c.get()` reports at the call, and the split depends on a signature fact that the call site does not show.
- **(dissent) PLT:** S3
  > S3 puts every E0300 on an annotation at the same site, with no new rule. S2 would also be consistent, but it widens the ticket. I rank S3 first, S2 second and S1 last.
- **(dissent) Minimalism:** S3
  > S3 adds no site rule. An E0300 on an annotation lands where every E0300 lands today: at the `let` for a `let`, and at the expression for a parameter or return type (h3, h5).

**V3 (the `where` help), round 1: H1 3, H3 2, H2 1.** H1 (sys, devops, plt): keep it as the second help line, in a generic body only. H3 (web, min): drop it. H2 (aiml): keep it only with one candidate. No majority, so Phase D.
- **Systems:** H1
  > The help lines should not change with the number of candidates. That is the same compositional argument that decided V1 between E and Reading 2.
- **DevOps/Tooling:** H1
  > In Case A, the `where` item is a real repair, and each help line becomes an LSP quick-fix. Dropping it removes a code action that users of generic code need.
- **PLT:** H1
  > `where Cfg[T]: Get[Int]` is a valid repair in every case, Case B included: it adds a candidate that the expected type then picks.
- **AI/ML:** H2
  > a model takes the first help line most often, so putting the annotation help first carries most of the risk that the where help causes. With two or more candidates, a where help adds a third choice to a message that already lists one annotation for each candidate.
- **(dissent) Web/Scripting:** H3
  > A help line that clears the error by adding a bound to every user of the impl is a trap. A novice or a model will take it because it makes the error go away.
- **(dissent) Minimalism:** H3
  > A help line that widens the impl's contract to fit what is most often an annotation typo is the wrong default for a line that people and models follow without thinking.

#### Phase D: Round 2 (V2, V3)

Phase D debated V2 and V3 only. V1 and the agreed list stayed closed. Three seats moved on V2 (PLT and minimalism to S2) and three on V3 (web, aiml and minimalism to H1). The final vote was silent and final.

**Debate highlights.**
- **DevOps** gave the argument that moved PLT:
  > On a `let` that receives the call, one source line can give any of three errors: E0306 (no candidate fits the inputs) at the call; E0301 (a tie) at the call; E0300 (the expected type fits no candidate) at the `let`. So a one-character edit to the receiver or the annotation moves the red squiggle from the expression to the `let` and back.
- **PLT moved from S3 to S2:**
  > My vote for S3 was about scope only. On consistency, S2 and S3 are equal. devops raised a point I had not weighed: one call can raise any of E0306, E0301 and E0300, and only S2 keeps all three on the same span.
- **Minimalism moved from S3 to S2:**
  > My only objection to S2 was scope. On reflection, S2 is the smaller rule: **S2 has one site.** The primary span is always the expression, with a label on the annotation, parameter, return or field type. **S3 has more than one.**
- **Minimalism moved from H3 to H1:**
  > I still think the where help has lower value than the annotation help. But PLT's point holds: `where Cfg[T]: Get[Int]` is a valid repair in every case. H1 and H3 are both independent of the candidate count, and H2 is not, so H2 is out for me.
- **Web moved from H3 to H1:**
  > devops's point convinced me: each help line becomes an LSP quick-fix, and a quick-fix menu that offers both repairs is good developer experience.
- **AI/ML moved from H2 to H1:**
  > Leaving it out only when two or more candidates fit makes the help set depend on the count, which is the dependence I voted against in V1.
- **DevOps**, on why a help line beats a note:
  > An LSP quick-fix or `blink fix --json` turns a help line into an edit. A note gives only a location; nothing can apply it.
- Conditions on H1 from the debate: the spec fixes the order (annotation help first, from aiml); with two or more candidates the annotation helps merge into one line (from devops); and the `where` help states its effect (plt) or reads as a conditional (web).

**V2: S2, 6-0.**
- **Systems:** S2
  > S2 gives one site rule for every E0300 on an expected type. It also puts the squiggle where E0306 and E0301 put theirs, so a change from one code to another does not move it.

  Concern:
  > The plain-mismatch span move could ship late or not at all. That would leave the S1 split in the compiler, so it needs its own tracked implementation ticket.
- **Web/Scripting:** S2
  > Every E0300 on an expected type has one layout: the squiggle is on the expression that gives the wrong type, with "expected because of this" on the annotation.

  Concern:
  > The change to the plain-mismatch site touches many goldens, so if it is not tracked as its own impl ticket, a half-done rollout leaves the S1 split in place.
- **PLT:** S2
  > S2 is the only site rule with no exceptions. Every E0300 on an expected type reports at the expression, which is where h3, h5 and the later-line E0300 in §3.6 already report.

  Concern:
  > The plain-mismatch site change and its golden churn must ship as its own tracked impl ticket. If they do not, the split that S1 would make ships by default.
- **DevOps/Tooling:** S2
  > On one `let` line, E0306, E0301 and this rule's E0300 all report at the call expression. The red underline then stays in place when an edit changes which code fires.

  Concern:
  > The impl ticket may move only this rule's site and leave the plain `let` mismatch where it is, which ships the S1 split anyway. The ticket must cover the plain path and its test goldens.
- **AI/ML:** S2
  > one layout for every annotation mismatch is the simplest thing for a model to learn: the primary span is on the expression and the label is on the annotation.

  Concern:
  > the site change for plain mismatches changes many existing E0300 goldens. If it is not tracked as its own impl ticket, S1's split ships by accident.
- **Minimalism:** S2
  > S2 gives one site rule for every E0300 on an expected type: the span is on the expression, with a label on the expected type. S3 needs one site per kind of expected type, and S1 splits one code into two sites by a fact the reader cannot see.

  Concern:
  > the plain-mismatch site move gets lost in the impl work, and S1's split ships by accident. It needs its own tracked impl ticket.

**V3: H1, 6-0, with the conditions above.**
- **Systems:** H1
  > When the order is fixed and the annotation helps merge, the error has two help lines in every case, and the help set does not depend on the number of candidates.

  Concern:
  > If the implementation does not keep the order, the where help comes first, and models then add bounds to fix plain typos.
- **Web/Scripting:** H1
  > The annotation help comes first, and the annotation helps merge into one line, so the likely repair is the obvious one. That deals with the trap I raised in Phase C.

  Concern:
  > If the where help is not worded as a conditional, or does not state its cost to the impl's users (plt's note), models will still apply it to typos.
- **PLT:** H1
  > The where item is a valid repair in every case, and the help line is the only line a tool can turn into a code action.

  Concern:
  > If the spec does not fix the order of the two help lines, an implementer may emit the where help first, and models will apply it to plain typos.
- **DevOps/Tooling:** H1
  > Only a help line can become an LSP quick-fix or a `blink fix` edit. A note cannot. Keeping the `where` help therefore keeps the one automatic repair for an author who meant to widen the impl.

  Concern:
  > A tool that applies every help line, or the first one it can parse, may still add a bound that every user of the impl inherits. Tooling should show the `where` repair as a separate code action, not as the preferred one.
- **AI/ML:** H1
  > the where item is a valid repair in every case, and keeping it no matter how many candidates fit avoids the count-dependence that V1 rejected.

  Concern:
  > if the spec leaves the help order to the implementation, the where help may come first and models will add bounds that spread to every user of the impl.
- **Minimalism:** H1
  > Putting the annotation help first, as one merged line, gives the likely repair first in every case, with exactly two help lines.

  Concern:
  > if the spec does not fix the order, an impl prints the where help first, and models follow it on a typo.

### Final Spec

```blink
trait Get[R] { fn get(self) -> R }

impl[T] Sh for H[T] where Cfg[T]: Get[T], Cfg[T]: Get[Str] {
    fn n(self) -> Str {
        let a = self.c.get()        // E0301 at the call: two candidates, no expected type
        let b: Str = self.c.get()   // OK: the expected type leaves one candidate
        let s: Int = self.c.get()   // E0300 at `self.c.get()`: no candidate gives Int
                                    //   label at `Int`: expected because of this
                                    //   note: `Cfg[T]: Get[T]` gives T
                                    //   note: `Cfg[T]: Get[Str]` gives Str
                                    //   help: change the annotation to `T` or `Str`
                                    //   help: or write `where Cfg[T]: Get[Int]` on the impl:
                                    //         every user of the impl must then meet it
        b
    }
}
```

- Two stages. The receiver and arguments select the candidates; none fits: E0306 at the call. Then the expected type removes candidates. One left: it fixes the types. Several left with different types: E0301. None left: E0300 at the call.
- Every E0300 on an expected type (annotation, param, return, field type) is reported at the expression, with a label "expected because of this" on the written type. Plain mismatches are included. The plain-mismatch site move is its own implementation ticket, with its golden churn.
- One note per candidate: its line or impl, and the type it gives. The note is required when a candidate fixed an open type argument. A call with no open type argument needs no note.
- Two or more candidates removed: the message says "no candidate gives X" and names no single "got" type.
- Help order is fixed. The first help changes the written type; with several candidates, one merged line names each candidate's type. The second help, in a generic body only, is the where item or bound, and states that every user must then meet it. Every error has at most two help lines.
- Two binder bounds: E0300 with an expected type, E0301 without; never E0522. The "annotate the binding" help on an already annotated binding goes away.
- The same rule holds for a global impl alone, a where item, a binder bound, a type head, a receiver and a trait-qualified call.
- Spec: sections/03_types.md §3.4 "Where a Type Mismatch Is Reported" and §3.6 "A Bound Fixes the Types of a Call"; sections/03c_protocols.md §3c.2.
