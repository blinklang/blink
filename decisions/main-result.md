[< All Decisions](../DECISIONS.md)

# The Result of `main`: Design Rationale

The spec did not say which result types `fn main` may have, or what the process does with the value. This program passed `blink check`, printed nothing and exited `0`:

```blink
fn main() -> Result[(), Str] { Err("bad") }
```

The help of `?` in a plain `fn main()` sent each user to that form: "change the return type to Result[T, E]".

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals, debated the points that differed, and voted. The first question was whether the language must do anything.

#### Phase A: Independent proposals

All six seats answered that the language must act. All six had the same first choice, R, and the same second choice, N:

- **R:** `main` has no result, or `Result[(), E]` where `E` has `Display`. An `Err` prints one line on stderr and exits `1`.
- **N:** `main` has no result at all. A program that can fail writes a `match`.

- **Systems:** "A program that fails and exits 0 is a wrong answer to the shell, `make`, systemd and CI."
- **Web/Scripting:** "He does it, and then his script fails with no text and exit 0. A shell script or a CI job goes on as if all was well."
- **PLT:** "The caller of `main` is not Blink code. For any other function the result type makes the caller deal with the `Err`. At `main` nobody does, so the type promises a report that never comes."
- **DevOps:** "The exit code is the one thing that a shell, CI, systemd or a container reads from a program. Today it says "success" for a failure."
- **AI/ML:** "The compiler's own help makes the bug."
- **Minimalism:** ""Do nothing" keeps a program that fails, prints nothing and exits 0. The help of `?` leads the user to that program."

Rejected:

- `fn main() -> Int` as the exit code. PLT: "The host keeps 8 bits: `env.exit(256)` exits 0 (ran). It also gives an exit code with no `Env.Exit`, the effect that shows it."
- `Result[Int, E]`. PLT: "Is `Ok(3)` success or exit 3? A reader cannot tell."
- An `Err` as a panic with `101`. DevOps: "A wrong input then looks like a bug, and runs the hook that sends a fault report."
- The `Debug` text. Web/Scripting: "`Bind(..)` is text for the author of the program. A fallback hides that the good text is missing."
- A trait such as `Termination` in Rust. Minimalism: "A new name to learn for what `env.exit` does."
- `?` in `fn main()` with no result type, as in a test body. AI/ML: "The signature must show the failure. A test body has no signature, so it can be different."
- A warning only. DevOps: "The binary still exits 0, and the warning is far from the machine that runs it."

#### Phase B: Debate highlights

- **`fn main() -> Never`.** Minimalism had it as an error and moved: "The fault that we repair is a value that is lost without a word. My rule refused a program that has no fault, and needed its own help text to do it."
- **`E` with no `Display`.** Systems, DevOps and Minimalism had the new error and moved to E0523. DevOps: "One fault has one code, so a search for the code finds one answer."
- **The text before the error.** Web/Scripting had it free and moved to a fixed `error: `: "the hand-written `match` with `io.eprintln("error: {e}")` gives the same line, so a user can go from one form to the other and change only the code."
- **`Result[Never, E]`.** PLT withdrew it, because a loop that ends only with an `Err` passes as `Result[(), E]`. In the same round Web/Scripting found a program for it. The other seats first saw that program on the ballot:

```blink
import std.process.{ProcessError}

fn main() -> Result[Never, ProcessError] ! Process.Spawn, Env.Exit {
    process.exec("no-such-program", ["a"])
}
```

- **Order of the output.** Web/Scripting: "Systems ran the two streams in one pipe, and the error line came before an earlier `start`. A new user reads that as "the program failed before it started". So this point must be in the rule."
- **A panic in `Display`.** PLT: "Make the text of `e` before the first byte of the line goes out. Then a panic in `Display` gives only the panic report, not a half line `error: `."

#### Phase C: Final vote

**Q0. Must the language change anything?** Yes, 6-0.

- **Systems:** "The exit code is the only value that the operating system reads from a process, and today it is false."
- **Web/Scripting:** "He cannot find that fault by reading, because the code looks correct."
- **PLT:** "A program that failed exits 0 with no text, and the help of `?` leads there."
- **DevOps:** "I ran `blink run gate.bl && echo DEPLOYED`, and it printed DEPLOYED."
- **AI/ML:** "An agent reads exit 0 as success, and no later signal corrects it."
- **Minimalism:** "No rule in the spec says what happens, so there is nothing to reuse by silence."

**Q1. The main rule: R, N, or as today?** R, 6-0.

- **Systems:** "The cost is one compare after `main` returns, and nothing for a `main` with no result."
- **Web/Scripting:** "`?` in `main` is the first thing that a script author tries, and R makes it do what he expects."
- **PLT:** "`?` in `main` then also closes each `with`, and the form written by hand with `env.exit(1)` inside a `with` does not (ran)."
- **DevOps:** "Shells, CI and systemd read the exit code, and people read stderr; R gives both the correct value with no extra code."
- **AI/ML:** "A model writes `fn main() -> Result[(), Str]` with no example, and R makes that form do what the model expects."
- **Minimalism:** "N is the smaller rule, but it moves the cost to each program: a second fn, a `match` and an `env.exit(1)`."

The vote for R includes five points, with no objection from a seat: stdout goes out before the error line; the exit code is `1` also when stderr is closed; a panic in the `Display` of the error gives the panic report only, and `101`; an alias of a legal type is legal; the rule holds for the same `fn main` as `MainTakesNoParameters`.

**Q2. `fn main() -> Never`?** Legal, 6-0.

- **Systems:** "No value is lost, and the compiler proves that the body does not reach its end."
- **Web/Scripting:** "`Never` has no value to lose, so an error would refuse a correct program."
- **PLT:** "An error here would refuse only correct programs."
- **DevOps:** "For a service that must not end by itself, that is a useful check."
- **AI/ML:** "No value is lost, so an error would repair no wrong program."
- **Minimalism:** "The rule exists to stop the loss of a value, and `Never` has no value."

**Q3. `fn main() -> Result[Never, E]`?** Legal, 6-0. Each seat first answered the best argument of the other side, and five seats changed from Phase B.

- **Systems:** "To accept `Never` alone and refuse it in `Result` needs a reason that I do not have."
- **Web/Scripting:** "The reason for the error at `Int` is that a value is lost; at `Never` that reason is false."
- **PLT:** "With Q2 legal, the rule is one sentence: the part that is not an error is `()` or `Never`."
- **DevOps:** "I asked for a program, and Web gives one from my own field: a start script that ends in `process.exec`."
- **AI/ML:** "The program of Web is a correct first try: the body is one library call, and the result type is the type of that call."
- **Minimalism:** "If the bare `Never` is legal and the one inside `Result` is not, the user must learn a difference that has no reason."

The concern of the seats was that a user then sees two forms. So the help names only `Result[(), E]`, and §2.1 shows it as the usual form.

**Q4. `Result[(), E]`, where `E` has no `Display`: which error?** E0523 `MissingDisplayImpl` at `E`, 6-0.

- **Systems:** "`main` puts a `Display` bound on `E`, and E0523 is the error of a `Display` bound that fails."
- **Web/Scripting:** "One fault with one code gives one page to read."
- **PLT:** "The new error then has one meaning and one repair: change the result type."
- **DevOps:** "The fault is a missing impl, and that code already has the correct message and repair."
- **AI/ML:** "With the new error, a model can remove the `Result` when only an `impl` is missing."
- **Minimalism:** "The code, the help and the repair exist."

All six asked that the message say that `main` requires the `Display`, because no bound is visible in the source.

**Q5. The text before the error: fixed, or free?** Fixed, `error: `, 6-0.

- **Systems:** "Tests and log filters read this line, and a fixed prefix of seven bytes costs nothing."
- **Web/Scripting:** "A test of a command-line program can compare all of stderr."
- **PLT:** "It is also the line of the form written by hand, so a change from one form to the other keeps the output."
- **DevOps:** "Log rules and tests of command-line tools compare this line, and a compiler upgrade must not break them."
- **AI/ML:** "A model that writes a test of a command-line program must know all of stderr from the spec."
- **Minimalism:** "Some text must be there, so to leave it free saves no rule."

**Q6. The name of the new error.** First vote 3-3: `MainResultType` (Systems, Web/Scripting, DevOps) and `MainResultNotAllowed` (PLT, AI/ML, Minimalism). It went to a second round.

#### Phase D: Second round on Q6

`InvalidMainResultType`, 4-2. DevOps, PLT, Systems and Web/Scripting each wrote in this name, and AI/ML and Minimalism voted for `MainResultType`. No seat voted for `MainResultNotAllowed`.

- **Systems:** "It says the fault, which PLT, AI/ML and Minimalism ask for, and "result type" cannot be read as the type `Result` that is not allowed, which Systems, Web and DevOps object to."
- **Web/Scripting:** "It says that something is wrong, which is what PLT, AI/ML and Minimalism ask for. It says that the wrong thing is the type, so nobody reads it as "`main` cannot have a `Result`", which is what Systems, DevOps and I object to."
- **PLT:** "A name that says a false thing is worse than a name that says too little."
- **DevOps:** "It uses the same words as the message, "cannot have the result type `Int`", and the catalog has this form already in `InvalidPtrTypeParam`."
- **AI/ML:** *(dissent)* "The catalog has this pattern for a type that is not legal at a place: `TemplateHoleType` (E0534)."
- **Minimalism:** *(dissent)* "The name alone does not say that something is wrong; if other seats want that, I also accept `InvalidMainResultType`, which has no false reading."

#### Phase C, second ballot: three points from the writer

**Q7. `fn main() -> Result[Int, Bad]`, where `Bad` has no `Display`: two errors?** Yes, both, 6-0.

- **Systems:** "The two faults are independent and are at two places, so one compile gives the user both repairs."
- **Web/Scripting:** "The two faults are at two places and have two repairs, so the user corrects both in one try."
- **PLT:** "the two faults are independent, each has its own place and its own repair, and the repair of one does not remove the other."
- **DevOps:** "The two faults have different places and different repairs, so one CI run must show both."
- **AI/ML:** "The two faults have two places and two repairs, so a model that gets both reports repairs the signature in one try."
- **Minimalism:** "to report only one needs an extra rule for order."

**Q8. `?` on an `Option` in `main` (E0509): does the help name `.ok_or(...)` and `match`, and not `Option` as the result type?** Yes, 6-0.

- **Systems:** "a help must not lead to a second error."
- **Web/Scripting:** "A result type `Option` in `main` is an error, so a help that offers it sends the user from one error to the next."
- **PLT:** "the `.ok_or("...")?` form makes the user write the text that the process then prints."
- **DevOps:** "The help of today would send the user from one error to the next one, `InvalidMainResultType`."
- **AI/ML:** "`.ok_or("...")?` also gives the text that the user of the program sees."
- **Minimalism:** "A help must not offer a type that the next compile refuses, and `.ok_or(e)` and `match` are both in §5 now."

Four seats asked that the help also name the last line `Ok(())`.

**Q9. The `Display` text of `ServerError`: does each variant hold its `msg`, with the other words free?** Yes, 6-0.

- **Systems:** "The `msg` has the facts that an operator needs (the address and the cause), and the other words can change with no harm."
- **Web/Scripting:** "a text with no `msg` would make the line from `main` useless."
- **PLT:** "`msg` holds the fact that the user needs, such as the port in use, and the words around it are no promise that a program can build on; it can `match` the variant."
- **DevOps:** "An operator needs the address and the cause, both are in `msg`, and a test can look for that part while the library stays free to improve the other words."
- **AI/ML:** "The `msg` is the part that a user or a test looks for ("address already in use"), and fixed words for each variant are library text that the language does not need."
- **Minimalism:** "the other words are a choice of the library, as they are for `ProcessError` and `FsError`."

Not decided here: a call that drops an `Err`, as in `fn main() { f() }`. That program still exits `0`. The seats asked that this question stay open.

### Final Spec

§2.1, with §2.2, §3c.2 and §4.4:

```blink fragment
fn main() { }                                  // exit 0
fn main() -> Result[(), Str] { Err("bad") }    // stderr: error: bad     exit 1
fn main() -> Result[(), Str] { Ok(()) }        // exit 0
fn main() -> Never { env.exit(4) }             // exit 4
fn main() -> Result[Never, ProcessError] { process.exec("no-such-program", ["a"]) }   // as an `Err` above
fn main() -> Int { 3 }                         // error[InvalidMainResultType] at `Int`; use `env.exit(3)`
fn main() -> Option[Int] { None }              // error[InvalidMainResultType] at `Option[Int]`
fn main() -> Result[Int, Str] { Ok(3) }        // error[InvalidMainResultType] at `Int`
fn main() -> Result[(), Bad] { Ok(()) }        // error[MissingDisplayImpl] at `Bad`, a type with no `Display`
```

- An `Err` is not a panic: no panic hook runs, and each `with` in `main` closes first.
- The error line is not an `IO.Eprint` operation. `main` does not declare it, and no handler receives it.
- A call `main()` from a test or a function is an ordinary call.
- The help of `?` in a plain `fn main()` gives the result type with the real error type, and the last line `Ok(())`.

AI-first review (the score of the moderator, not a vote): learnability pass (one sentence: the part that is not an error is `()` or `Never`); consistency pass (a test body treats an `Err` from `?` in the same way); generability pass (the form that a model writes first is correct); debuggability pass (a failure prints its text and exits `1`, and each wrong type has its own help); token efficiency pass (no `match` and no `env.exit(1)` in a small program).
