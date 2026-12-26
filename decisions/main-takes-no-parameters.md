[< All Decisions](../DECISIONS.md)

# `main` Takes No Parameters: Design Rationale

The spec named `fn main()` as the entry point and did not say if it may have a parameter. `blink check` accepted one, and the build then stopped with a report of a compiler bug:

```blink fragment
fn main(n: Int) { io.println("{n}") }
// blink check: ok
// blink run:   internal compiler error[GeneratedCDidNotCompile], exit 101
```

In the quotes, `helper.main(3)` is a call from `src/app.bl` to `pub fn main(n: Int) ! IO` in `src/helper.bl`. That package worked.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals, debated the points that differed, and voted. The first question was whether the language must do anything.

#### Phase A: Independent proposals

All six seats answered that the language must act, and that the `main` of a program takes no parameter. They differed on a `main` in an imported module.

- **Systems** (entry file only): "Exit `101` asks the user to report a bug of ours for a program that cannot work."
- **Web/Scripting** (each module): "`fn main(args: List[Str])` is what a person from Java, C# or C writes first, and `def main(argv)` is common in Python."
- **PLT** (entry file only): "The runtime is the caller of `main`, and the call it makes is `main()`. That call must type-check, as each call must."
- **DevOps** (each module): "One file has one result: in the editor, in a CI loop that runs `check` on each file, in `check` of the package and as an import."
- **AI/ML** (each module): "A model learns one sentence: "`main` takes nothing". It needs no picture of the build."
- **Minimalism** (each module): "One rule, about one declaration. No exception for a type, for the entry file or for a command."

Rejected:

- `fn main(args: List[Str])`. AI/ML: ""Does `args` hold the program?" has two wrong answers from other languages, and a wrong guess compiles and runs with an off-by-one." PLT had it as a second choice: "It is sound: the runtime makes `main(env.args())`, a call with one fixed type."
- Typed parameters from the command line, `fn main(n: Int)`. Minimalism: "This is an argument parser in the language: which types, flag names, usage text, exit code, `Option`, `List`, `Bool`."
- No new error, with such a `main` as a plain fn. It was the second choice of Minimalism.

#### Phase B: Debate highlights

- **An imported `main`.** Systems and PLT moved to the rule for each module. The case that moved them:

```
$ blink check src/app.bl        # entry file only: ok, and the package prints `helper 3`
$ blink check src/helper.bl     # entry file only: an error at `n`
```

- Systems: "So F gives such a package a build, but not a clean check of each file." PLT: "So F would be the first rule about `main` that makes a good import a bad file."
- **A plain fn.** Minimalism gave it up: "`blink build int.bl` exits `0` with no binary for a file in which the author wrote a `main`."
- **`blink test`.** PLT had said that a test program does not call `main`, and moved: "Under E the fault is in the declaration, not in a call, so each command that compiles the file reports it."

In the quotes, E is the rule for each module, and F is the rule for the entry file only.

#### Phase C: Final vote

**Q0. Must the language change anything?** Yes, 6-0.

- **Systems:** "§6.7.1 promises that a program that check accepts also builds."
- **Web/Scripting:** "The user learns nothing about `env.args()`."
- **PLT:** "The runtime calls `main()`, and that call does not type-check against `fn main(n: Int)` or `fn main[T]()`."
- **DevOps:** "That breaks the promise of §6.7.1 for one short line that a new user writes."
- **AI/ML:** "A model writes `fn main(args: List[Str])` from habit, and nothing in the report of today leads it to `env.args()`."
- **Minimalism:** "One error at the declaration is the smallest repair."

**Q1. Which `main`?** Each top-level `fn main`, in every module, 6-0.

- **Systems:** "Under F, `helper.bl` is good in the package and can never pass its own check, and the only repair is the rename that E asks for."
- **Web/Scripting:** "One file has one answer, in the editor, in CI and as an import."
- **PLT:** "Today the entry role only permits more: a module that is clean as an import is clean alone, as far as `main` goes."
- **DevOps:** "The text of the file decides, so the editor, a CI step for each file, the check of the package and the import give one result."
- **AI/ML:** "An agent checks each file that it edits, and under F a module of a good package is red alone, so the agent changes correct code"
- **Minimalism:** "Under F the module of a correct package can never pass its own check, and the repair is the same rename that E asks for."

The concern of the seats was the package with `helper.main(3)`, which worked and now needs a rename. A user cannot make that change in a dependency.

**Q2. `blink test` on a file with `fn main(n: Int)` and one test?** `BUILD FAILED`, 6-0.

- **Systems:** "A green test on a file that cannot build hides the fault."
- **Web/Scripting:** "A file that is red in `check` and green in `test` surprises a user and helps nobody."
- **PLT:** "Each command that checks the file must then report it, also one that never calls `main`."
- **DevOps:** "A file that is green in `blink test` and red in `blink check` confuses a CI log."
- **AI/ML:** "An agent that runs only `blink test` must not see green on a file that cannot build."
- **Minimalism:** "under E the declaration is the fault, and each command that compiles the file sees it."

**Q3. `fn main(n: Int = 1)`: one error or two?** Only the new error, 6-0.

- **Systems:** "The repair of `PositionalParamDefault` is a `*` before `n`, and that program is refused too."
- **Web/Scripting:** "One report with one repair, `fn main()`, removes both faults."
- **PLT:** "A report whose repair leads to another error is a wrong report."
- **DevOps:** "One report with the repair that works is better than two."
- **AI/ML:** "One report with one repair, `fn main()`, removes both faults."
- **Minimalism:** "The one repair, `fn main()`, removes both faults."

**Q4. `fn main()` and `fn main(n: Int)` in one file?** `DuplicateModuleBinding` and the new error, 6-0.

- **Systems:** "The two rules look at different things, and hiding one needs a special case."
- **Web/Scripting:** "They are two faults at two places, and to hide one needs an exception."
- **PLT:** "If the user deletes `fn main()` to repair the duplicate, `main(n: Int)` is still wrong."
- **DevOps:** "A user who deletes `fn main()` and keeps the other one already has the second error on the screen."
- **AI/ML:** "With the duplicate alone, an agent can delete the good `fn main()` and get the second error in the next round."
- **Minimalism:** "they are two faults, and to hide one needs a special case."

**Q5. Where is the one report for `fn main[T](x: T)`?** At `x`, 4-2. After Phase B the seats were 3-3, so each seat first answered the other side and then voted. The other option was `T`, the first thing in source order.

- **Systems** (moved from `T`): "The help on `env.args()` is about the value `x`, and it does not fit a mark at `T`."
- **Web/Scripting:** "When `x` goes, `T` has no use, so `x` is the fault to show."
- **DevOps** (moved from `T`): "PLT is right: when `x` goes, `T` has no use, so `x` is the fault to show."
- **AI/ML:** "if it removes `[T]`, the next report is an unknown type `T`, away from the cause."
- **PLT** *(dissent, moved from `x`)*: "That is one rule for all forms, with no order between type and value parameters to learn."
- **Minimalism** *(dissent)*: ""the value parameter, when there is one" is a rule with a condition." It added: "This is a weak vote, and I accept X."

Both sides asked that the help show the full form `fn main()`, because `[T]` must go too.

Not decided here: the result type of `main`. §4.6 decides the effects that a call to `main` is charged.

### Final Spec

§2.1, with §2.2, §6.7.7 and §10.1:

```blink fragment
fn main(args: List[Str]) { }        // error[MainTakesNoParameters] at `args`
fn main(*, n: Int = 1) { }          // error[MainTakesNoParameters] at `n`
fn main(n: Int = 1) { }             // the same, and no PositionalParamDefault
fn main[T]() { }                    // error[MainTakesNoParameters] at `T`
fn main[T](x: T) { }                // error[MainTakesNoParameters] at `x`
fn main() { }                       // OK: read the command line with `env.args()`
```

- The rule holds for each top-level `fn main`, in every module and from every command.
- A method, a type-scoped function and a local `let` with the name `main` are not in it.
- Each `fn main` gets one report. A second `main` in the file gets `DuplicateModuleBinding` too.
- The help names `env.args()` with item 0, `std.args`, and a rename.

AI-first review: learnability pass (one sentence with no condition); consistency pass (one result for a file from each command); generability pass (`fn main()` is the only form); debuggability pass (an error at the parameter in place of a report of a compiler bug, with the repair); token efficiency pass (no new syntax).
