[< All Decisions](../DECISIONS.md)

# A Missing `Arena`, std Functions and `with arena`: Design Rationale

A `with arena { }` block covers what a called function makes only when the row of the call has `Arena`. No std function that makes a value had it, so the block did nothing for the list of `split_path`. To add the row was not free: a caller with no `Arena` in its own row was E0500.

```blink
import std.http_dispatch.{split_path}

fn main() {
    let p = "/a/b/c"
    with arena {
        let parts = split_path(p)    // before: garbage-collected, and no message said so
        io.println("{parts.len()}")
    }
}
```

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal, debate and vote rounds. The first question was whether anything must change.

#### Phase A: Independent proposals

- **Systems:** "Write `! Arena` on the std functions that make a value for their caller. Make a missing `Arena` in the row of a *caller* legal, because it changes only where memory comes from."
- **Web/Scripting:** "No std function that makes a value gets it. For a call with no `Arena` in its row the block promises nothing, but the compiler may still use the arena when it can show that the `}` is safe."
- **PLT:** "**a call or a function value is never an error because `Arena` is missing.** With no arena, the values go to the garbage collector."
- **DevOps:** "No std function gets `Arena` in its row now. One thing is missing: a block that covers nothing costs time and says nothing. That gets a warning."
- **AI/ML:** "No std function that makes a value gets `Arena` in its row. Say that once, so that a reader does not have to look."
- **Minimalism:** "Nothing changes in the language, and no std signature changes"

All six agreed on one rule for std, for a package and for the program itself, and that `split_path` with no arena stays legal.

Measured gain of coverage for `split_path` (each seat ran its own program on a busy machine, so only the large differences count):

| Seat | No arena | Covered | Block open, not covered |
|---|---|---|---|
| Systems | 1.11 to 1.13 s CPU | 0.22 to 0.23 s CPU | 0.99 to 1.04 s CPU |
| Web/Scripting | 1400 to 3100 ms | 63 to 90 ms | 1085 to 2169 ms |
| DevOps | 1.5 s CPU | 0.9 to 1.1 s CPU | 9 to 10 s CPU |

The compiler measured was a branch under work. The 9 to 10 s of DevOps for an open block, and a count of 0 bytes for `split` and for `xs.map(fn(s) { s })` in a block, are defects of that branch and not results of the rules.

#### Phase B: Debate

After the measurements were side by side, all six supported the proposal of Systems and PLT (P1 in the quotes), and five of them the warning of DevOps with it.

- **Systems:** "Coverage saves about 28% here. Without it the block costs about 10%. So the gain is real and smaller than for `split_path`: my "about 4 times" is for many small lists in one block, and must not be read as the usual gain."
- **Web/Scripting:** "**My main reason against `! Arena` on std was E0500 in the helper.** Change 2 of sys and plt removes it."
- **PLT:** "If the block covers `split_path`, all 1,000,000 lists stay until the `}`."
- **DevOps:** "P1 without its second part (a missing `Arena` is never an error) I still reject."
- **AI/ML:** "I wrote that a benchmark with a clear gain would change my vote."
- **Minimalism:** "That is not a small language, it is a second library in each program."

#### Phase C: Vote

- **Q1: Is a missing `Arena` in a row an error?** (6-0, never. This replaces the decided line that a caller of an `! Arena` function opens a block or declares `! Arena`)
  - **Systems:** "An error for that makes a memory choice of one function a duty for every function above it, also in a program with no arena."
  - **Web/Scripting:** "An arena is about speed, so to forget it must cost speed and not a compile error."
  - **PLT:** "An effect error must protect a result. `Arena` says only where a value is placed, and a value that goes to the collector is always safe, so to drop `Arena` is sound."
  - **DevOps:** "E0500 here makes an author choose between coverage for some callers and errors for all others."
  - **AI/ML:** "With B a model repairs E0500 by adding `! Arena` to each caller up to `main`."
  - **Minimalism:** "A takes out an error and a special case, and leaves one sentence to learn."
- **Q2: Do the std functions that make a new value for their caller get `! Arena`?** (6-0, yes; each seat voted no for the case that Q1 keeps the error)
  - **Systems:** "With 1A the row costs a caller nothing, and it is the only way in which a block can help code that uses std."
  - **Web/Scripting:** "The other way to get that speed is to copy the function out of std."
  - **PLT:** "With 1A the row costs a caller nothing, and the signature shows what the block covers."
  - **DevOps:** "The gain is measured on two functions: large for many `split_path` calls in one block, about 28% for `json.parse` (sys)."
  - **AI/ML:** "The signature shows the coverage, so nobody has to read a body or copy the function into the program."
  - **Minimalism:** "The other way is that each user copies the std function to add one word."
- **Q3: An impl method with `! Arena`, where the trait method has none** (6-0, legal; on a known type the call is covered, through a bound it is not)
  - **Systems:** "In `all` the row of the trait decides, also in the copy for `P`, because coverage must not change with the copy that the compiler builds."
  - **Web/Scripting:** "With E0904 a user could not write `! Arena` on an impl of a library trait and could not add it to the trait."
  - **PLT:** "E0904 is the same comparison of rows as in question 1, so 1A with 3B has an exception that nothing justifies."
  - **DevOps:** "When the type is known, go-to-definition leads to the impl, and its signature is the one that a reader sees."
  - **AI/ML:** "If a missing `Arena` is never an error, the trait contract must follow the same rule, or a model must learn an exception."
  - **Minimalism:** "The call uses the row of the declaration that it resolves to: the impl when the type is known, the trait when the call goes through a bound."
- **Q4: The row of `arena.bytes_used`** (6-0, `! State`; it reads the arena that is open)
  - **Systems:** "That is the more useful tool, because a helper that measures gives the true number, where B gives a 0 that looks like a measurement."
  - **Web/Scripting:** "`used() > 0` is what a user expects from a small helper for measurements."
  - **PLT:** "The number changes between two equal calls, so the row must say that hidden state is read, and that row must stay a duty."
  - **DevOps:** "A wrong number from a measuring tool is worse than an error."
  - **AI/ML:** "B breaks this: `used` gives 0 without `Arena` and a number with it, so a missing `Arena` changes a result."
  - **Minimalism:** "With it `Arena` means one thing, "may place a value in the arena of the caller", and the read of a counter has the effect that exists for that."
- **Q5: A warning for a block that covers nothing** (6-0, yes)
  - **Systems:** "The check reads the text of the block and the rows of its calls, so it is cheap and the same on each run."
  - **Web/Scripting:** "The user wrote `with arena` to get speed and gets none, and the compiler knows it from the rows alone."
  - **PLT:** "It finds the plain form of the check that 1A takes away, and the repair is one word on `quiet`."
  - **DevOps:** "It needs only the text of the block and the rows of its calls, so an edit in the body of a library cannot add or remove it."
  - **AI/ML:** "With 1A this is the one message that a program gets when a function in the block has no `Arena`."
  - **Minimalism:** *(against it in Phase B)* "I said that the case is rare. That is wrong: `with arena { handle(item) }` is a usual form, and there one forgotten `! Arena` makes the block empty."

All six gave the same concern on Q1 and Q5: a function in the middle that forgets `! Arena` ends the coverage, and one interpolated string makes the warning silent. So no text may say that no warning means that the block covers the work.

#### Second ballot: rules that ask for an empty row

The first ballot left out the rules that do not compare two rows but ask for a row that is empty. Each seat answered for seven programs, with no option list. All six gave one rule and the same seven results.

- **Q6: Does `Arena` count where a rule asks for an empty row?** (6-0, no)
  - **Systems:** "a check that asks for an empty row does not count `Arena`; a function whose row holds only `Arena` is pure."
  - **Web/Scripting:** "If one of these seven rules counted `Arena`, then `split_path` in a trace message, or a package with `capabilities = []`, would get an error for a program that does not use an arena."
  - **PLT:** "these rules ask "does the call do something, or read something, that its arguments do not show?". `Arena` does neither."
  - **DevOps:** "If the row made the warning silent, the first ballot would take a useful warning away from std calls."
  - **AI/ML:** "With one exception in the table, a model must learn which rules count `Arena` and which do not."
  - **Minimalism:** "So the result of an `Arena`-only function depends only on its arguments, which is what 4.16.3 calls pure."

#### Third ballot: what a block can cover, and `@ffi` rows

A reader of the draft found that no vote said which values count for the warning of Q5, and that two rules for `@ffi` functions also ask for `! ()`. Each seat answered for nine texts of a block and for the two rules, with no option list.

- **Q7: Which values count as "a value that a block can cover"?** (5-1, AI/ML dissent: a new list, map, set, `Bytes`, `StringBuilder` or `Str`, a function literal that captures, and a value of a type that holds itself. A number, and a struct, tuple or enum value of a type that does not hold itself, count only for the parts that the text makes)
  - **Systems:** "A tree is a main use of an arena, so a rule "an enum value never counts" would warn on a good block."
  - **Web/Scripting:** "It reads the declaration of the type, so it is still a rule on types and not on byte counts."
  - **PLT:** "a struct, a tuple or a variant is its parts, so only a new part can be covered."
  - **DevOps:** "In a to d the block has nothing worth a free, so silence would hide the case that the warning is for."
  - **AI/ML:** *(dissent: a struct, a tuple and an enum value with a payload count too)* "To separate `Tree` from `P`, the spec must say how values are kept in memory, and it does not."
  - **Minimalism:** "A reader can answer each row from the types and the text, with no word about where a value is kept."
- **Q8: Do the foreign-wait rule and W0817 count `Arena`?** (6-0, no)
  - **Systems:** "Where the result is placed says nothing about how long the C code takes."
  - **Web/Scripting:** "With no warning, a wrong `! Arena` would hide the fault."
  - **PLT:** "If `Arena` made it a wait, that word would change the order in which tasks run, and an arena changes no result."
  - **DevOps:** "A C function that can wait must name its effect: `! Arena, Net.Connect` is a wait."
  - **AI/ML:** "If `! Arena` stopped the warning, a model would add it for that purpose, and the claim would stay false."
  - **Minimalism:** "A foreign function that blocks must name the effect that it waits for, as today."

All six said that a value of a type that holds itself gives no warning, and the seats that spoke of an unclear type asked for silence there. The common concern on Q7: if a compiler later keeps a large plain struct in the arena, the definition must change with it. On Q8: a slow C function with only `! Arena` stops the other tasks with no message, as with `! ()`.

#### AI-First review (score of the moderator)

- **Learnability: pass.** One sentence, "a missing `Arena` is never an error", and the row at the call shows the coverage.
- **Consistency: pass.** Std, a package and the program follow one rule. `Arena` is the one effect with this exception, and the exception is the same in every comparison and every test for an empty row.
- **Generability: pass.** A program with no `Arena` in any row compiles.
- **Debuggability: fail.** A forgotten `! Arena` ends the coverage with no message when the block also covers one small value. The counters of `std.arena` are the way to see it.
- **Token efficiency: pass.** No caller has to write the row.

### Final Spec

```blink
fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn quiet(n: Int) -> Int { build(n).len() }           // OK, and not covered by a block around `quiet`

fn main() {
    let f: fn(Int) -> List[Str] = build              // OK, and a call of `f` is not covered
    with arena {
        io.println("{quiet(1)} {f(1).len()} {build(1).len()}")    // 1 1 1: only the last list is covered
    }
}
```

- A missing `Arena` in a row is never an error. The row at the call decides what a block covers.
- A std function that makes a new value for its caller, and keeps it nowhere, has `! Arena`. One with a cache does not.
- An impl method may add `! Arena`. No other effect may be added.
- `arena.bytes_used` has `! State`. It reads the innermost arena that is open, and gives 0 with none.
- A block that covers no value gets a warning. An open row (`! _`, `! E`) or one covered value makes it silent.
- A block can cover a new list, map, set, `Bytes`, `StringBuilder` or `Str`, a function literal that captures, and a value of a type that holds itself. Any other struct, tuple or enum value counts as its parts.
- A rule that asks for an empty row, and a capability budget, do not count `Arena`. The two tests for `! ()` on an `@ffi` function are such rules.
- Not a vote: a budget that names `Arena` is legal, and the name has no effect. The compiler does this today, and it stays.
- The full text is in §5.2.1, §4.8 and §4.16.3.

The main cost: a forgotten `! Arena` ends the coverage, in most cases with no message. A covered value also lives until the `}`, so one block around a long loop can use more memory than no block: 173 MB against 6 MB for 1,000,000 calls of `split_path` (PLT).

This decision replaces two points of earlier ones: the duty of a caller in [Arena arguments](arena-argument-escape.md), and `Arena` as the row of the arena counters in [Rows of `@ffi` decls](ffi-hidden-state-rows.md).
