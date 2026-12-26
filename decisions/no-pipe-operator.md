[< All Decisions](../DECISIONS.md)

# No Pipe Operator: Design Rationale

The spec used `|>` in a precedence row, in the rule for line continuation and in five examples, but no section said what its right side means. The compiler read the token and had no grammar rule for it, so no program with a pipe ever compiled. The examples agreed with no single meaning: one needed the left value as an added argument, one needed a bare function name, one needed closures, and one could not type-check at all.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and then voted. The first question was whether the language must have the operator at all. There was no debate round: every seat preferred removal.

#### Phase A: Independent proposals

- **Systems:** "A pipe computes nothing that a call does not, so its only gain is the reading order. Named steps give that order today". On errors: "Blink reports failure with `Result`, so many real steps need a `?`. Each such step needs parentheses around all that is on its left. A `let` step needs one character."
- **Web/Scripting:** "The first thing that a new user tries is `xs |> filter(fn(x) { x > 0 })`, as §2.7 shows. `filter` is a method, so that is an error. The spec made this mistake itself."
- **PLT:** "`|>` is at home in F#, OCaml and Elm because functions there are curried: `resize 200` is a value, and the pipe applies it. Blink has no currying and no partial application."
- **DevOps:** "`x |> f(a)` and `f(x, a)` are two spellings of one call. A formatter cannot choose between them without a style rule, a linter must have an opinion, and a model has a choice at each call."
- **AI/ML:** "They put `x` in different places. When `f` takes two values of one type, such as `div(a, b)`, the wrong habit compiles and gives a wrong number."
- **Minimalism:** "Removal is cheap now. No program that uses it has ever compiled. To add it later breaks nothing; to remove it later does."

Each seat also named the form to keep if the panel kept the operator. Five chose `x |> f(a)` as `f(x, a)`, with a call required on the right. PLT chose plain application, `x |> e` as `e(x)`. So `3 |> adder(2)` was `adder(3, 2)` for five seats and `adder(2)(3)` for one.

#### Phase C: Final vote

**Q0. Must the language have `|>`?** Remove it, 6-0.

- **Systems:** "A pipe makes the same machine code as a call or a `let` line, so it buys only reading order."
- **Web/Scripting:** "We can add a pipe later without a break; we cannot remove one later without a break."
- **PLT:** "Five seats chose `f(x, a)` as the fallback and I chose `e(x)`, which shows that the operator has no meaning that a reader can assume."
- **DevOps:** "All six seats came to this alone, and none has a program that needs the pipe."
- **AI/ML:** "`f(x, a)`, a `let` for each step and `x |> f(a)` are three spellings of one call, and Principle 1 says that a model must not have to choose."
- **Minimalism:** "Removal takes out a precedence row, a line-continuation case and several examples, and a later version can still add a pipe without a break."

**Q1. Which code does `3 |> dbl()` give?** `UnexpectedToken` (E1100) with a message of its own, 6-0. The other option was a new code, `NoPipeOperator`.

- **Systems:** "`xs[1]` is different: brackets are legal Blink, and only that use is wrong. A new code would add a catalog row for an operator that does not exist."
- **Web/Scripting:** "`0..<n` and `0...n` are the nearest cases, an operator from another language, and they already use this code with a help."
- **PLT:** "I change my Phase A position. The parser finds this mistake from the token alone, with no type". PLT had proposed the new code.
- **DevOps:** "The message and the help teach the user; a second name would not add an action that a tool can take."
- **AI/ML:** "A model repairs from the message and the help, and these are the same under both answers."
- **Minimalism:** "one more code for each operator that Blink does not have is a list with no end".

**Q2. Does the error carry a machine-applicable edit?** No, help only, 6-0. The other option was an edit when the right side is a call of a name.

- **Systems:** "When the wrong one type-checks, an automatic edit changes what the program computes with no message."
- **Web/Scripting:** "§2.19 and §2.13 refuse an edit for the same reason, and one policy is easier to learn."
- **PLT:** "The case with no arguments does not escape this: with `fn mk() -> fn(Int) -> Int`, `3 |> mk()` can mean `mk()(3)`, and the parser has no types."
- **DevOps:** "I change my position from Phase A." DevOps had proposed the edit. "Both compile when the types are equal, so an automatic edit can write a wrong number with no message."
- **AI/ML:** "A model that reads the help knows its own intent and can write the call itself."
- **Minimalism:** "An edit only for `f()` with no arguments would be safer, but it needs its own rule for a case that the help already repairs in one step."

#### Concerns that the seats gave

- **Deep nests.** "a deep nest of free functions reads inside out, and the user must find a name for each step." (Systems; Web/Scripting, PLT, DevOps and Minimalism said the same.) The help names the `let` form.
- **The help must not guess.** "with arguments on the right side the help must not write out a full call" (DevOps; Systems, PLT, AI/ML and Minimalism said the same). §2.19 says so and shows both cases.
- **One general code.** "a test must pin the message text and the single error" (DevOps).
- **Habit.** "models will still write `|>` from habit, so the message must repair it in one step, and `llms-full.md` should say in one line that Blink has no pipe operator" (AI/ML).

### AI-First Review

- **Learnability:** pass. There is one form of a call to learn.
- **Consistency:** pass. `|>` is a reserved token with a message, as `--` is.
- **Generability:** pass. A model does not choose between a call and a pipe.
- **Debuggability:** pass. One error names the operator, and the help gives the repair.
- **Token efficiency:** pass. A `let` for each step costs a name; a method chain and a nested call cost no more than a pipe.

### Final Spec

```blink
let a = dbl(3)                  // 6
let b = 3 |> dbl()              // error[UnexpectedToken]; help: call the function: `dbl(3)`
let c = 3 |> add(4)             // error[UnexpectedToken]; the help writes out no call
let d = 3 |> dbl() |> add(4)    // error[UnexpectedToken], one time
```

- Blink has no pipe operator. `|>` is a reserved token that no grammar rule accepts.
- `??` is the lowest level of the precedence table. No other pair of operators changes its order; the levels have new numbers.
- `|>` does not continue a line.
- One error for each chain, `UnexpectedToken`, and no error about the right side. Help only, no machine-applicable fix.
- `json.decode[T](s)` is `T.from_json(json.parse(s)?)`, in words and not with a pipe.
- This replaces the pipe part of the *Iterator/loop syntax* row, which was ratified 5-0 from the examples in the spec and gave no reason for the pipe.
- Spec: §2.7, §2.8, §2.19, §3c.1, §3.6.3.
