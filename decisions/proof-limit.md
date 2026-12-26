[< All Decisions](../DECISIONS.md)

# The Limit of a Proof: Design Rationale

The spec said that a proof without end is E0306, and it did not say when the compiler decides that. The compiler stopped at 32 steps on one path, and on other paths it did not stop. So a chain of 40 small types was an error, with a help text that told the user to pass another type:

```blink fragment
impl[X] Tr for T0[X] where T1[X]: Tr { .. }
impl[X] Tr for T1[X] where T2[X]: Tr { .. }    // and so on, to T39
```

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and voted. The first question was whether the spec must say anything.

#### Phase A: Independent proposals

All six seats proposed the same limit: the weight of the questions of one proof, 2^20, with the counting rule of §3.4, and no setting. AI/ML proposed E0306 also at `a == b`, and changed to E0300 in the vote.

- **Systems:** "No limit on steps. Each proof gets a fixed budget of weight, 2^20, counted as 3.4 counts copies."
- **Web/Scripting:** "No real program comes near it, the proof that grows stops at once, and the user learns no new number."
- **PLT:** "So a proof that never repeats a question must reach larger and larger types, and growth is the only thing that a limit has to catch."
- **DevOps:** "If it is a detail, a program can pass on one release or host and fail on the next."
- **AI/ML:** "The 32 of today refuses a correct finite program and tells the user to "pass an argument whose type implements Tr", which is false: the type does implement it."
- **Minimalism:** "No new number, no new code, no key."

All six rejected a number of steps and a setting. PLT, AI/ML and Minimalism also rejected a rule that each `where` item must be smaller than its impl, because it refuses the chain above. No two proposals were in conflict on the limit, so there was no debate round.

#### Phase C: Vote

- **Q0: Must the spec state the limit? (6-0, yes)**
  - **Systems:** "The limit decides which programs compile, so two compilers must agree on it."
  - **Web/Scripting:** "The limit decides if a program compiles, so two hosts or two releases must not give two answers."
  - **PLT:** "The limit decides which programs are legal, so two compilers must agree on it."
  - **DevOps:** "The limit decides which programs compile, so two hosts and two releases must agree on it."
  - **AI/ML:** "With no text, a reader cannot tell a rule from a bug."
  - **Minimalism:** "The limit decides if a program compiles, so two hosts and two releases must have a text to agree with."
- **Q1: What is the limit? (6-0, the weight of one proof, 2^20, no setting)**
  - **Systems:** "Weight measures the work, and a number of steps does not: 40 steps are nothing for small types and too much for a type that doubles."
  - **Web/Scripting:** "The chain of 40 types is a correct program, and a count of steps refuses it for no reason that a user can see."
  - **PLT:** "The budget is for one proof, so an unrelated function cannot break a bound that holds."
  - **DevOps:** "A setting would make a package build only for the users who copy it."
  - **AI/ML:** "The number and the way to count are those of 3.4, so there is one thing to learn."
  - **Minimalism:** "It uses the weight and the number that the reader has from E0325, accepts each finite program in the facts, and always stops."
- **Q2: The code at `a == b` (6-0, the code of an unmet bound at that place: E0300)**
  - **Systems:** "The code tells what the program did wrong at that place: `==` on a type with no proved `Eq`."
  - **Web/Scripting:** "A user who looks up E0300 finds the page about `==`, which is what the program wrote."
  - **PLT:** "The code says what the user wrote that failed, and the words say why."
  - **DevOps:** "The words and the notes are the same in both, so aiml's "one cause, one name" is met by the words."
  - **AI/ML:** "With B, `a == b` on a type with no `Eq` is E0300 and on a type with an endless proof is E0306, so one line has two codes for one question: "does it have `Eq`?""
  - **Minimalism:** "B makes `==` the one place with two codes for "no `Eq`", by the reason why the proof failed."
- **Q3: Must the compiler tell endless growth from a heavy finite proof? (6-0, no)**
  - **Systems:** "A test for growth is a guess, and a wrong guess refuses a finite program."
  - **Web/Scripting:** "Nobody can tell the two apart in every case, and "did not find the end of the proof" is true for both."
  - **PLT:** "No general test can tell the two apart, because a proof can grow at one step and shrink at the next."
  - **DevOps:** "More steps are the only way to know, and the repair is the same: change the `where` item."
  - **AI/ML:** "No check can tell them apart for each program."
  - **Minimalism:** "The user makes the same repair in both cases, and a second analysis would only change words."
- **Q4: Does a stored answer cost nothing? (6-0, no: the order never changes a verdict)**
  - **Systems:** "With B, the order of two lines or two files changes the verdict, and an edit in one function breaks another."
  - **Web/Scripting:** "With B an error comes or goes when a user moves a line or deletes a call that has nothing to do with it."
  - **PLT:** "The verdict must be a property of the bound and the impls, not of what the compiler proved before."
  - **DevOps:** "`blink check` on one file, the daemon and a full build ask in different orders."
  - **AI/ML:** "Nobody can repair such an error from its text."
  - **Minimalism:** "Moving a function to another file must not break a program."
- **Q5: Which proofs have the limit? (6-0, all, also through `@derive`)**
  - **Systems:** "It is one prover, and a place with no limit is a place where `check` can hang."
  - **Web/Scripting:** "B permits a hang at three of the four places."
  - **PLT:** "Each of these places asks the same question, "does this type implement this trait?", so each must get the same answer."
  - **DevOps:** "A path with no stated limit is a path that can hang, and one of them does so today."
  - **AI/ML:** "With B a program could compare two values with `==` and not pass them to a function that needs `Eq`."
  - **Minimalism:** "One rule for all proofs is shorter than a list of places, and B leaves places where the compiler can hang."
- **Q6: A `--json` field for the limit? (5-1, yes; Minimalism dissented)**
  - **Systems:** "One number in the JSON costs nothing, and a tool must not search in text."
  - **Web/Scripting:** "An editor or a bot must be able to tell "over the limit" from "came back to the same question" with no search in the text, and it costs one field."
  - **PLT:** "The note tells the user which of the two causes stopped the proof, and a tool must not read text to learn it."
  - **DevOps:** "A CI tool or an agent must be able to separate "over the limit" from "no impl" without reading the text, because the code is the same."
  - **AI/ML:** "The field is there only when the limit stopped the proof, so it carries a fact and not a constant."
  - **Minimalism:** *(dissent)* "No tool needs the field now, and the number in it is a constant. It can be added later with no break."
- **Q7: A long proof that really fails (6-0, the error names the last type)**
  - **Systems:** "`Int` is the only thing that the user can repair, and the compiler has it in hand when the proof fails."
  - **Web/Scripting:** "The outer type is 900 levels of text that says nothing."
  - **PLT:** ""Did not find the end" would be false for this proof."
  - **DevOps:** "The user can add `impl Tr for Int`; nothing can be done about `Box[Box[..]]`."
  - **AI/ML:** "`Int` has no `Tr` is the one fact that leads to the repair."
  - **Minimalism:** "`Int` is the only thing in the message that the user can repair."

#### Second ballot

All six seats raised it as a concern on Q7: what the error names when two `where` items of one impl fail. No option covered it, so the panel voted again.

- **Q8: One `where` item has no end, and another really fails (4-2, the first item in the source gives the error; Systems and PLT dissented)**
  - **Systems:** *(dissent)* ""`Int` does not implement `Name`" is a fact, and the other text says only that the compiler did not find an end, so the fact must win."
  - **Web/Scripting:** "It is also one rule with Q9: the first item in the source that stops the proof gives the text."
  - **PLT:** *(dissent)* ""Did not find the end" says only what the compiler does not know, so the known fact must win, whatever the order of the items."
  - **DevOps:** "The compiler reads the items in the order of the source and stops at the first one that fails, so the text is the same on each host and needs no more search."
  - **AI/ML:** "In A, "within the budget" hides a second question: when the compiler follows the items in order, `B[List[T]]: Tr` uses the whole budget before `T: Name` is asked, so A needs its own order of search in the spec."
  - **Minimalism:** "The user must repair both items in each option, so A saves no step, and it needs a rule for which questions the compiler still asks after the budget is used."
- **Q9: Two items really fail (6-0, the error names the first in the source)**
  - **Systems:** "The first failure ends the proof, so the compiler does no more work, and the text is short and always the same."
  - **Web/Scripting:** "One cause with one repair is easy to read, and a proof with many branches could give a long list with B."
  - **PLT:** "One failure is enough to refuse the bound, and the first in the order of the source is a rule that each compiler can follow."
  - **DevOps:** "I give up "show both". One rule for Q8 and Q9 is worth more than the saved round: the first item that fails gives the text."
  - **AI/ML:** "One cause and one repair in each error keep it short, also when the failed items are deep in the proof."
  - **Minimalism:** "One error, one cause, one repair at a time; the next check shows the next one."

### Result

- The spec states the limit: one proof weighs at most 2^20 (§3.6 *The limit of a proof*). A step count is not part of the language.
- The verdict does not depend on other calls, on the order of the calls and of the files, or on the host.
- One message for a proof without end, with the code that an unmet bound has at that place: for example E0306, E0300, E0523 or E1401.
- A proof that really fails names the type to repair. The first `where` item in the source that stops the proof gives the error.
- Not a vote: the compiler follows each `where` item to its end before the next one. This follows from Q8, where the item with no end wins when it is first.
- Not a vote: the help points at the `where` item, and never says to pass another type or to write an impl. The panel asked for this, except for the words about an impl.
- Not a vote: the name `proof_limit` of the `--json` field and the exact words of the notes are the writer's choice, on the form that the ballot showed.
- Not a vote: E1401 keeps the header and the field labels that §3.6.1 *Error Reporting* gives it. No ballot showed a `@derive`.
- Not measured: the time of a proof near the limit.
- AI-first review (the moderator's score, not a vote): learnability passes, because the number and the count are those of §3.4. Consistency passes: no new error code, and no configuration key. Generability passes: normal code never comes near the limit. Debuggability passes: the error names the impl and the `where` item to change, and the limit note says which cause stopped the proof. Token efficiency passes: the program has nothing to write.
