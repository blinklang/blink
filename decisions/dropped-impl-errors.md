[< All Decisions](../DECISIONS.md)

# After an Error in an Impl Header: Design Rationale

When an impl header has an error, the compiler can lose the trait or the target. It then drops the impl, and each use that needs the impl gave a second error:

```blink fragment
impl Tr for Self { fn m(self) -> Int { 1 } }   // E0569
let a = Point { x: 1 }.m()                     // E0505: "unresolved method `.m` on type Point"
let b = f(Point { x: 1 })                      // E0306: "`Point` does not satisfy the Tr bound"
```

The number of second errors grew with the number of uses, and their help named the impl that the author had written. The answers also differed by path: with a typo in the target, `.m()` gave a second error, and with a typo in the trait it did not.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and voted. The first question was whether the language must do anything. All six said yes.

#### Phase A: Independent proposals

- **Systems:** "A miss gets no error when a dropped impl could be the impl that is missing."
- **Web/Scripting:** "One mistake must look like one mistake."
- **PLT:** "Do not think of the impl as absent. Its header has a hole where the wrong name is."
- **DevOps:** "Put into the hole each trait or type that the program knows. If one of them makes the use legal, the compiler does not report the use."
- **AI/ML:** "So the second error costs more than a round: it makes wrong code."
- **Minimalism:** "The second errors are not only noise: their help is wrong."

All six had the same rule, and no vote was necessary on these points:

- The kind of the header error plays no role. Minimalism: "The cause of the bad name does not change what the author knows about the use."
- `f(3)` with an unknown target waits for the next run. PLT: "`impl Tr for Int` is a legal repair, so "`Int` has no `Tr`" is not known."
- A missing supertrait impl is the same miss. DevOps: "`impl Sub for Point` is a correct line, and an error there sends the author to a place with nothing to repair."
- Each other error stays, and so does a method that no trait and no body has, when the trait is known.
- An error is held back only when a header error was printed.

One to three seats each brought five more points, and nobody objected: a default method counts (PLT, AI/ML, DevOps), an unknown trait holds back nothing on another type (PLT, DevOps), a target such as `List[Pont]` holds back only lists (PLT, Systems), a trait of a failed import holds back each missing method on the target (PLT), and in `impl Self for Self` both parts are unknown (AI/ML).

#### Phase C: Vote

- **Q1: The trait is unknown, and no trait and no impl body has `.zzz`. Is it reported? (6-0, yes; AI/ML changed)**
  - **Systems:** "A repair of the header alone cannot make this call correct."
  - **Web/Scripting:** "The author can repair both in one edit, so show both."
  - **PLT:** "The compiler knows all of them, and no one has `zzz`, so no repair of the header makes `.zzz()` legal."
  - **DevOps:** "B hides each typo of a method name on `Point` for one run, and `Point` is the type that the author works on."
  - **AI/ML:** "A also gives i and j the same answer, so nobody has to explain why one bad header hides `.zzz` and the other does not."
  - **Minimalism:** "B needs a second rule for an unknown trait ("any method"), and it hides each typo on `Point`."
- **Q2: What type does a held-back call have? (6-0, the poison type; DevOps changed)**
  - **Systems:** "B works only when the trait is known and the signature has no `Self`, no associated type and no type parameter that the impl gives."
  - **Web/Scripting:** "The poison type is the rule that the user meets everywhere else: after an error, the value is quiet."
  - **PLT:** "B then needs the poison type for those cases also, so it is A plus a second rule."
  - **DevOps:** "My B finds one more true error in the first run, but it needs a second mechanism next to the poison type."
  - **AI/ML:** "One rule, "no answer now, so no error that follows from it", is easier to state and to test."
  - **Minimalism:** "So B is a second rule that works in some cases only."
- **Q3: Does the header error say that something was held back? (4-2, yes; Systems and Minimalism dissented)**
  - **Systems:** *(dissent)* "With two dropped impls, one use can wait for both, so the count needs a rule for which header owns it."
  - **Web/Scripting:** "Without the note, g looks like a tool that changes its mind: the author repairs one error, and a new one comes in a line that did not change."
  - **PLT:** "A run that holds something back must not look like a run that checked everything."
  - **DevOps:** "The use can be in another file: an editor shows that file as clean while the build fails, and the note gives the place."
  - **AI/ML:** "An agent takes the list of errors as the full list of work."
  - **Minimalism:** *(dissent)* "A note only for an impl header makes one case of a general rule look special."

#### Phase D: Round 2 for Q3

**Result: 5-1, a note with no number. Minimalism dissented, and Systems changed.**

- **Systems:** "My objection was to the count and to the word "need", not to the link."
- **Web/Scripting:** "Here `f(3)` or `"{p}"` is in another file and does not name the impl, so a later error there looks like a new fault."
- **PLT:** "There the use names the broken thing; `p.m()` does not name the header, so nothing links the two."
- **DevOps:** "A dropped `impl Tr for Self` holds back errors on each type, in files that do not name the impl, and an editor shows those files as clean."
- **AI/ML:** "with two dropped impls one use can wait for both, and then a number is a claim that the compiler cannot support."
- **Minimalism:** *(dissent)* "None of them has a note, so a note here says by its absence that the others hide nothing."

### Result

§3.6 *After an Error in an Impl Header*, with changes to §3.4 *Poison* and §6.3.5:

```blink fragment
impl Tr for Self { fn m(self) -> Int { 1 } }   // E0569, with the note
let a = Point { x: 1 }.m()                     // no error
let b = f(3)                                   // no error in this run
let c = Point { x: 1 }.zzz()                   // E0505: no trait has `zzz`
let d = Point { x: 1 }.m() + nope              // E0506 at `nope` only
```

- A missing impl or a missing method gets no error when a dropped impl could be the one that is missing. Only the known parts of the header count, and the compiler does not guess.
- This changes §6.3.5: one run no longer reports all name errors when an impl header has an error.
- Known costs, which the panel accepted: a true error such as `f(3)`, or a wrong type for the result of a held-back call, comes one run later. If the trait is one that no file of the program loads, the E0505 at its default method is false for one run.
- Not a vote: the place of the first use in the note. Systems, Web/Scripting, PLT and DevOps wrote a note with a place, and AI/ML wrote one without it. Minimalism wanted no place.
- Not a vote: the words of the note, and that the note comes after the help. AI/ML asked that the repair of the header comes first.
- Not a vote: in `impl Self for Self`, a method that no trait and no body has is E0505 in the same run. The agreed list said that each miss waits, but it came before the vote on Q1, and the reason of that vote is the same here.
- Not a vote: `impl From[Pont] for Point` holds back only a missing `From` impl for `Point`. This follows from the rule, as `List[Pont]` does.
- A later quick ballot decided the note when the header has no error of its own, as in `type Pt = Missing` with `impl Show for Pt` (**6-0**): it is on the error that made the compiler drop the impl.
  - **Systems:** "It is the only error that is printed, and the use `3.show()` looks correct where it stands."
  - **Web/Scripting:** "It is the only error that was printed, and its repair can remove the miss."
  - **PLT:** "It is the only error on the screen, and it is the cause; with no note, nothing links it to `3.show()`."
  - **DevOps:** "A hold-back with no note hides a fact from the user, and the note belongs to the line to fix."
  - **AI/ML:** "The note belongs to the error whose repair brings the impl back."
  - **Minimalism:** "One rule: the note is on the error that caused the impl to drop."
- The same ballot decided the argument count when the trait is unknown, as in `Point { x: 1 }.show(1, 2)` with a body that has `show(self)` (**4-2 for no error, Systems and PLT dissented; then 6-0 for the error**): it is an error in the same run.
  - **Systems:** "No name in the header alone repairs the call."
  - **Web/Scripting:** "But an impl method must have the count of its trait method, and the body says `show(self)`, so a trait that takes two arguments makes the impl wrong too."
  - **PLT:** "This is a proof from the impl body, not a guess about `Shwo`, and not a look at all traits: when the body has the method, its count is enough."
  - **DevOps:** "The decided text already keeps a wrong count as an error of the same run, and `.zzz` has the same standard of proof."
  - **AI/ML:** "The limit: report it only when the dropped body and each trait of the program that has `show` refuse the count."
  - **Minimalism:** "Count against the methods that could answer the call: the impl body and each trait that has `show`, as for `.zzz`; if one accepts the count, hold the call."
- Not a vote: PLT counts only the method in the body, and does not ask the other traits. The spec has the test of Systems, DevOps, AI/ML, Minimalism and Web/Scripting, which holds the call back when one trait accepts the count.
- Not a vote: a call is held back when the method is not in the body. Systems and PLT wrote this in their reasons, and no seat wrote against it in the second vote.
- Known cost of the count: if the body is the wrong part, the error is at a call that is right.
- AI-first review (the moderator's score, not a vote): learnability passes, because the author sees fewer errors and learns nothing new. Consistency passes, because it is the poison rule for one more cause. Generability passes, because no program changes its meaning. Debuggability passes: one mistake gives one error, and the note says that the next run can show more. Token efficiency passes, because the output is shorter.
