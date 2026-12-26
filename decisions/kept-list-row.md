[< All Decisions](../DECISIONS.md)

# A New Value That Keeps an Old List: Design Rationale

A list inside a type argument must have an exact row (§4.15.5), because a list can have two names. A struct literal got no such check when the program wrote no type. So a function with no effect in its signature could print:

```blink fragment
let h = Hooks { first: quiet, rest: [Hold { f: quiet }] }   // Hooks: the slot is empty
let mut h2 = Hooks { first: loud, ..h }                     // Hooks[! IO.Print], with the list of `h`
h2.rest.push(Hold { f: loud })
look(h.rest)                                                // `look` is pure, and it printed
```

A builder such as `with_first(h, loud)` and a push through a second name had the same result. Two earlier panels left the question open ([exact row](exact-row-in-type-argument.md), [list of callbacks](row-of-a-list-parameter.md)).

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and voted. The first question was whether the language must do anything. All six said yes.

#### Phase A: Independent proposals

- **Systems:** "A container that exists already fixes the slot of a literal, also when it comes from `..h`."
- **Web/Scripting:** "The rule in one line: a value with a wider row needs its own copy of the list."
- **PLT:** "The exact-row rule of 4.15.5 already names the unsound step: a list with row R1 used as a list with row R2. A to E are that same step in two places where the checker does not look."
- **DevOps:** "A pure row that prints is a false claim in the one place where a reviewer and an audit tool trust the signature."
- **AI/ML:** "A row inside a type argument must be equal, also when no person wrote the type".
- **Minimalism:** "A container that exists already keeps its row. This holds under a name, in a field, and in a parameter `T[! _]`."

All six agreed on these points, and no vote was necessary:

- The error is in the literal, not at the push, and it is there with no push too. PLT: "'Legal until a push' needs an analysis of each later use of `h2`, and of each fn that gets it."
- In the body of a fn, each `! _` parameter has a row of its own, and the `_` of the result is the union. The error is in the body, and a call has no error of its own.
- A builder that makes a new list stays legal, and so does a fn with one source of `_`.
- `Map`, `Set` and `Channel` have the same rule.

One or two seats each brought four more programs, and nobody objected: a list from a plain name (Minimalism), an `if` with an old value in one branch (Minimalism, DevOps), a list in each element (AI/ML), and a field `add: fn(Hold[! _]) -> ()` (AI/ML, see *Result*).

#### Phase C: Vote

- **Q1: Where does the error point? (6-0, at the old list; Systems and PLT changed)**
  - **Systems:** "The edit goes to the list, so the caret goes there."
  - **Web/Scripting:** "The new callback is what the author wants, so an error at `loud` reads as "you may not use `loud`"."
  - **PLT:** "With B all of them have one rule: the value that does not fit has the error."
  - **DevOps:** "The edit goes at the old list, so the error, the help and the place in an editor are the same."
  - **AI/ML:** "The caret must be where the edit goes, because a model edits the text at the caret."
  - **Minimalism:** "`loud` is correct code, and it gets the second label."
- **Q2: Which copy does the help print? (5-1, the spread `[..h.rest]`; Minimalism dissented)**
  - **Systems:** "`[..h.rest]` is one allocation and one loop, and it reads as a copy."
  - **Web/Scripting:** "`map(fn(x) { x })` looks like code that does nothing, and a reader will delete it."
  - **PLT:** "A spread puts old elements into a new list, so the same rule is sound for it: nobody has another name for the new list."
  - **DevOps:** "The spread also makes one copy where `map` and then `append` make two."
  - **AI/ML:** "`[..h.rest]` is what a model writes for a copy, from JavaScript and Python."
  - **Minimalism:** *(dissent)* "The spread reads better, but it needs a new sentence in 2.16 for the row of its place."
- **Q3: Does `blink fix` apply the copy? (6-0, no; Web/Scripting and Minimalism changed)**
  - **Systems:** "The copy changes what the program does: a later push to `h.rest` does not reach `h2.rest`."
  - **Web/Scripting:** "The other seats are right: the copy changes who sees a later push, and the types cannot tell if the author wanted one list or two."
  - **PLT:** "A machine fix must keep the meaning, and here only the author knows it."
  - **DevOps:** "`blink fix` in a CI job would make this choice with no reader."
  - **AI/ML:** "Most authors want that, but the compiler cannot know."
  - **Minimalism:** "The copy changes who sees a later push, and a tool must not decide that."
- **Q4: Does the result of `append` take the union of two rows? (5-1, no; Web/Scripting dissented)**
  - **Systems:** "`append` has an ordinary signature, and a special rule for one method cannot be read from it."
  - **Web/Scripting:** *(dissent)* "`append` returns a new list, so a user expects `s.routes.append([route])` to work, and 4.15.5 shows that exact line."
  - **PLT:** "A union for this method only is a typing rule that the signature does not show, and a user fn with the same signature would not have it."
  - **DevOps:** "An exception for one method would make that text false."
  - **AI/ML:** "`xs` fixes `T` in `filter`, and one method with its own rule is a thing to remember."
  - **Minimalism:** "An exception for one method, because we know that its body makes a new list, is a rule that no signature shows."
- **Q5: `Option`, `Result` and a tuple (6-0, they fit when what they hold fits; PLT changed)**
  - **Systems:** "The reason for an exact row is a second name that can add a callback."
  - **Web/Scripting:** "B gives two answers for one type by its place".
  - **PLT:** "`Option`, `Result` and a tuple cannot change after they exist, so to compare them by fit is sound: no second name can put a wider callback in."
  - **DevOps:** "A is one test for a field, a parameter and a `let`: "does it hold a container?"."
  - **AI/ML:** "One test covers all: what cannot change fits when what it holds fits."
  - **Minimalism:** "the reader must know which types can change; "`Option`, `Result` and a tuple" must be the whole list in the text."
- **Q6: Does `mut` on a parameter `T[! _]` fix `_` at the call? (6-0, no; Minimalism changed)**
  - **Systems:** "A fn type erases `mut` (3.6), so a rule that `mut` turns on is lost at `let g = add`."
  - **Web/Scripting:** "The body check stops the direct call and the fn value at one place, once."
  - **PLT:** "With B the body has the error, so each way to call the fn is safe."
  - **DevOps:** "With B the body is checked once, and both programs of fact 5 stop at the push, in the fn that is wrong."
  - **AI/ML:** "With B the body is wrong once, and no use of the fn needs a check."
  - **Minimalism:** "B also removes a rule that the compiler has now."

Every result was 5-1 or better, so there was no second round.

#### A late question: W0709

Q2 and Q4 together broke a warning. W0709 rewrites a literal of two spreads to `a.append(b)`. When the rows differ, that call is now E0574, and its help prints the spread again. The panel voted 6-0: W0709 comes only when both lists have the same type, rows included.

- **Systems:** "The fix of a warning must give a program that compiles."
- **Web/Scripting:** "For `b` and `c` there is no other way in one step, so the warning is false".
- **PLT:** "The condition must compare with the type of the literal, not only the two lists with each other."
- **DevOps:** "With W0709 there, `blink fix` turns a legal program into E0574, and the help of E0574 sends the author back to the spread."
- **AI/ML:** "If one type is not known, it must stay silent."
- **Minimalism:** "That is the exact case in which `a.append(b)` is legal."

### Result

§4.15.5 *A new value that keeps an old list*, *In the body of a fn* and *A slot inside a type argument*, §2.16 *List Literal Spread*, §3.2.2 *Concatenation*:

```blink fragment
Hooks { first: loud, ..h }                          // E0574 at `h`: `rest` is a List[Hold]
Hooks { first: loud, rest: [..h.rest], ..h }        // OK: a new list
Hooks { first: quiet, ..h }                         // OK: the slot does not grow, so the list can be shared
xs.append([Hold { f: loud }])                       // E0574: `xs` fixes the row
[..xs, Hold { f: loud }]                            // OK: a new list, and each element fits on its own
[..calm, ..noisy]                                   // OK, with no W0709: the rows differ
let wide: Option[Hold[! IO.Print]] = Some(h)        // OK: nothing can change an Option
```

- A container that exists already keeps its row, also in a literal with no written type.
- This changes two earlier answers. `Option`, `Result` and a tuple no longer need an equal row ([exact row](exact-row-in-type-argument.md), Q2). `Hooks { first: loud, ..h }` and `Server { error_handler: log_error, ..server }` were legal in the spec, and are E0574.
- Known costs, which the panel accepted: a type `Pair[T]` of the program stays exact, although nothing can change it. A method that takes `mut self` and pushes a callback of any row cannot be written. An author with many such literals edits each by hand.
- Not a vote: an `Option`, a `Result` or a tuple does not fix `_` or `T` at a call. This follows from Q5.
- Not a vote: the `Server` literal of §4.4.2 has `middleware: []`, because the middleware list carries the slot too. The panel had the measured program.
- Not a vote: that PLT and DevOps also compare the two lists of W0709 with the type of the literal. The four other seats did not name this case, and it follows from their reason: the edit must compile.
- Not a vote: `Hooks { first: quiet, rest: louds }` is a `Hooks[! IO.Print]`. The old list gives the slot its row, as it does in a call.
- A later quick ballot decided what the `_` in a field `add: fn(Hold[! _]) -> ()` means (**6-0**): it belongs to the fn type of `add`, as in a signature (§4.15.2), and it is not the slot of the type. So `type Reg[! _]` with only that field is E0551 at the slot.
  - **Systems:** "The slot reading is unsound: a slot in a parameter runs the other way."
  - **Web/Scripting:** "A field must read the same as a parameter with the same text."
  - **PLT:** "If `_` were the slot, a smaller slot would not fit a larger one, and "the slot is the union of the rows" would be false for this field."
  - **DevOps:** "By *Whose `_` it is*, a fn type with a `! _` parameter has its own `_`, and `Hold[! _]` is such a parameter."
  - **AI/ML:** "A rule is needed now, as one sentence and this example in 4.15.5, because a slot in a parameter is a hole: a wider row there says that `add` takes more than it does."
  - **Minimalism:** "The spec needs one example, because "a `! _` parameter" does not say if a type slot counts."
- That changes a line of this panel. The seats called `Sink { first: loud, ..s }` with such a field an error, and it is legal: `add` takes every row. PLT: "today the text and that line give two answers." AI/ML: "It is legal here when `add` takes every row, and prints nothing that a row hides."
- Not a vote: `type Reg { add: fn(Hold[! _]) -> () ! _ }`, with a `_` in the result and no slot. DevOps called it legal. Systems, PLT and AI/ML wrote that the last `_` uses the slot. The ballot did not have this program. The older rule of §4.15.5 stands for it: a `_` in the result needs a slot, so it is E0551. Without a slot, the effects that `add` adds have no place in the type.
- Not decided here: the help at a call and at `??` still prints `map` for a copy (§4.15.1, §4.15.2). Q2 was about a struct literal.
- Not a vote: the words of the messages and the names of the example types.
- AI-first review (the moderator's score, not a vote): learnability passes, because one sentence covers a name, a field and a parameter. Consistency passes with a cost: `append` and a spread give two answers for two rows. Generability passes: the spread is the usual form for a copy. Debuggability passes: the error is at the place of the edit, and the help is the full literal. Token efficiency passes: a program writes a copy only where the row grows.
