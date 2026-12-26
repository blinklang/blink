[< All Decisions](../DECISIONS.md)

# A C Compiler That Cannot Compile: Design Rationale

A C compiler can start and still compile no program: the host has no C library headers, a `cc` wrapper passes an unknown flag, or the disk is full. The compiler then blamed something else. A correct program with no `@ffi` got `GeneratedCDidNotCompile` (I0017), exit `101`, with "the cause is a bug of the compiler". A correct program with `@ffi("cos", header: "math.h")` got `ForeignHeaderNotFound` (E0859) or `ForeignHeaderDidNotCompile` (E0863) at the `@ffi` line. `CCompilerDidNotRun` (E0860) covers only a C compiler that gave no verdict.

The spec calls the one-line C file the **probe file**. The seats call it "the test file" or "the control file". In the quotes, `cc_exit1` is a `cc` that fails on every file, `cc_badflag` is a wrapper with an unknown flag, `cc_noout` acts as a `cc` on a full disk, `hello.bl` is a program with no `@ffi`, and `ffi.bl` binds `cos` from `math.h`.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals, debated the points that differed, and voted. One question had a second round. The first question was whether the language must do anything.

#### Phase A: Independent proposals

All six seats answered that the language must act. All six proposed the same test: after a C compile fails, compile one small file, and blame the C compiler if that file fails too.

- **Systems:** "The report blames Blink for a fault of the host, and exit `101` tells a script the same." On a test before the first unit: "With objects in the cache, `hello.bl` builds and exits `0` with a `cc` that has no system headers [ran]. A test up front turns that good build into an error."
- **Web/Scripting:** "This is the first program of a new user, on a machine with half a C toolchain". On the false help of E0863: "tells the user to remove a safety check from correct code."
- **PLT:** "Each claim follows from a failed compile only if the C compiler can compile something. No step tests that now, so all three claims can be false."
- **DevOps:** "One cause has two exit codes, and the exit code depends on whether the program has a header."
- **AI/ML:** "Today the report orders a wrong action. `hello.bl` says "a bug of the compiler" and "Please report it"; an agent files a false bug."
- **Minimalism:** "If `<stdio.h>` alone fails, nothing is known about `math.h`, and "install the library that provides `math.h`" is wrong advice."

The seats differed on the code (Minimalism: E0860 with a new name), on one message or two (DevOps: two), on package names in the help (Web, DevOps), on the include paths of the test file (Systems: those of the program too), and on the note of I0017.

Rejected by all: no change; only a softer note on I0017; a test of the C compiler before each build; a decision from the text of the C compiler.

#### Phase B: Debate highlights

- **The code.** Minimalism gave up E0860: "My "three messages with one repair" was wrong for the signal case. A good `cc` that the out-of-memory killer stops needs no repair, so the name `CCompilerNotUsable` states a false thing there."
- **One message.** DevOps gave up two messages: "the copied text shows which kind it is, directly below the first line. I have no script that needs the two kinds apart". PLT: "The second test gives a fact about one more compile, not about the cause."
- **The help.** Web gave up package names: "`cc` is a wrapper with a flag that the real compiler does not know. The help says "install `build-essential`"; the user installs it, it was there already, and nothing changes."
- **The command.** DevOps: "`-o /dev/null` passes on a full disk. I ran it".
- **A vendored `stdio.h`.** Systems gave up the include paths of the program: "a package vendors a bad `stdio.h`, and the report says to repair or replace `cc`. The user replaces it, and nothing changes." PLT: "with the paths of the program in the test, a fail no longer shows that the program is not the cause."
- **The note of I0017.** Systems, Web/Scripting and AI/ML moved to "probable". AI/ML: "the test proves that the C compiler can compile a small file, not that the host is good".

#### Phase C: Final vote

**Q0. Must the language say this?** Yes, 6-0. The test file holds `#include <stdio.h>` alone, and the new report replaces E0855, E0858, E0859, E0861, E0862, E0863 and I0017.

- **Systems:** "The test runs only after a failure, so a build that works starts no extra process."
- **Web/Scripting:** "The first program of a new user must not say "this is a compiler bug" when a system package is missing."
- **PLT:** "The test file holds nothing from the program or from Blink, so if it fails, neither of them is the cause."
- **DevOps:** "One report with exit 1 for each program lets CI use 101 for Blink bugs only."
- **AI/ML:** "E0855 belongs in the list, because "not an integer constant" is also a false claim about correct source there."
- **Minimalism:** "The report of today states a false cause, and one test file of one line corrects three wrong reports."

**Q1. Which code?** A new code, `CCompilerCannotCompile` (E0865), 6-0. The other option was E0860 with a new name for all its cases.

- **Systems:** "A `cc` that was killed can succeed on the next run; a `cc` that cannot compile will not."
- **Web/Scripting:** "The name in brackets is the first thing that a user reads and searches for, and it must be true."
- **PLT:** "E0860 means that the tool gave no verdict. Here it gave one, on a file that must pass."
- **DevOps:** "CI can select a retry by code with N, and not with R."
- **AI/ML:** "The name says what occurred, and what a model knows of E0860 stays true."
- **Minimalism:** "N adds one row and leaves E0860 and its "never" sentence as they are, which is the smaller change."

**Q2. One message or two?** One, 6-0.

- **Systems:** "The user repairs the C compiler in both cases, and the copied text shows which case it is."
- **Web/Scripting:** "A second compile and a second text give no new action."
- **PLT:** "The build knows one fact, that the test file does not compile."
- **DevOps:** "Two costs one more process and one more rule."
- **AI/ML:** "A second compile adds a rule to learn and can select the wrong message, as with a wrapper that fails only on a file that has an `#include`."
- **Minimalism:** "The repair is the same, and the copied text shows the kind."

**Q3. What help?** A command that shows the fault without Blink, and no package names, 6-0.

- **Systems:** "Package names are wrong for a bad flag, a bad wrapper or a full disk, and the list goes out of date."
- **Web/Scripting:** "A command that a user can paste shows the fault without Blink and confirms the repair."
- **PLT:** "A package name is a claim about the cause, and the build does not know the cause; for a wrapper with a bad flag it is wrong advice."
- **DevOps:** "The command shows the fault with no Blink in it, and the user can give it to the person who owns the image."
- **AI/ML:** "The command is a check with no Blink in it that turns green when the host is good, so an agent can work until it passes."
- **Minimalism:** "The command shows the fault with no Blink in it, and it shows when the repair is done."

**Q4. Does the test file see a vendored directory with a bad `stdio.h`?** No, 6-0.

- **Systems:** "The test must ask one question only: does this C compiler work on this host?"
- **Web/Scripting:** "If the test file sees the vendored directory, the command from the help succeeds and the report looks false."
- **PLT:** "The report is sound only if the test file is independent of the program."
- **DevOps:** "The fault is in the package, and the report of today points at the `@ffi` line or names the native dependency."
- **AI/ML:** "The new report blames the host C compiler, so the test must see only the host."
- **Minimalism:** "The test is about the C compiler of the host, so nothing of the program may be in it."

**Q5. What does the note of I0017 say, when the test file compiles and the generated C does not?** "The probable cause is a bug of the compiler", 5-1. Exit `101` stays.

- **Systems:** "The test file passes on some hosts that still have a fault, so "the cause is a bug of the compiler" claims more than the build knows."
- **Web/Scripting:** "The build did not test that the cause is a bug of Blink, so "probable" is the honest word."
- **PLT:** "The test makes a Blink bug probable, not certain: a disk can fill up after the test, or an old C compiler can refuse a construct."
- **DevOps:** **(dissent)** "Exit 101 means a bug of the compiler, and the note must agree with the exit code. "Probable" in each report makes each real bug look like a possible fault of the host, and fewer users report it."
- **AI/ML:** ""Probable" is what the test supports."
- **Minimalism:** "it claims only what the build tested; this panel started because a note claimed more than that."

#### Phase D: Round 2

**Q5b. Does I0017 also have a second note, "if the text above names a fault of the host, such as a full disk, repair that first"?** In the first vote 3 seats asked for it, 2 asked for the first note only, and DevOps asked for no change. After one more round: **3-3**, a tie. **User tiebreak:** no second note. The user gave no reason.

- **Systems:** Yes. "The second note names it and is a condition: when the text shows a C type error, it does not apply, and the line that asks for a report still stands."
- **PLT:** Yes. ""Probable" says that there is another cause, and P1 does not say which one or what to do then."
- **AI/ML:** Yes. "An agent acts on a stated condition with an example ("such as a full disk") better than on the word "probable" alone, and the cost is one line on a rare report."
- **Web/Scripting:** No. "after the test file passes, this report is nearly always our bug, and my seat speaks for the usual case."
- **DevOps:** No. "In each real compiler bug the second note asks the user to sort C errors in code that they did not write, and a wrong answer costs us the report."
- **Minimalism:** No. "a user who can follow it has already read "No space left on device" in the text above and knows the action; a user who cannot tell a host fault from bad C gets no help from it."
- **No second note.** The user decided the tie on Q5b. I0017 keeps the one note that Q5 decided, that a bug of the compiler is the probable cause.

### Final Spec

§6.7.3 *The C compiler that cannot compile*, §6.7.4, §8.10.5 and §9.1:

```
$ blink build hello.bl               # the host has no C library headers
error[E0865] (CCompilerCannotCompile): the C compiler `cc` cannot compile a file that holds only `#include <stdio.h>`
  note: the cause is this C compiler or its host, not your Blink source
  note: the C compiler said (first 10 lines):
        <stdin>:1:10: fatal error: stdio.h: No such file or directory
  help: repair or replace this C compiler; this command shows the fault without Blink:
        echo '#include <stdio.h>' | cc -O1 -x c -c - -o build/stdio_probe.o -Werror=incompatible-pointer-types -Werror=int-conversion
$ echo $?
1
```

- The compiler compiles the probe file only after a C compile of the build fails. A build that works pays nothing.
- E0865 is the only error of the build. A program with an `@ffi` header and a program without one get the same report.
- The probe file gets the C compiler, the target and the flags that Blink gives to every unit, and nothing that the program or its packages bring. A flag of a `cc` wrapper is a part of the C compiler.
- A link that fails stays E0857. A C compiler that cannot start, or that a signal ends, stays E0860.
- The note of I0017 says that a bug of the compiler is the probable cause.

AI-first review: learnability pass (one test, one rule); consistency pass (a §6.7.3 row with exit `1`, as E0860); generability pass (no syntax changes); debuggability pass (the command turns green when the host is good); token efficiency pass (no source text changes).
