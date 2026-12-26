[< All Decisions](../DECISIONS.md)

# A Module-Level `let` Never Changes — Design Rationale

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds.

**Context.** §4.16.2 says that a read of a module-level `let` puts no `State` in a row, because the value is "equal to a constant". §4.16.3 says that a function with an empty row "touches no module state". But a `List` is a shared cell, so this program changed `groups` from a function with an empty row. It printed `0 1`:

```blink
let groups: List[Str] = []

fn keep(s: Str) {
    let mut g = groups
    g.push(s)
}

fn size() -> Int { groups.len() }

fn main() {
    let before = size()
    keep("a")
    io.println("{before} {size()}")
}
```

#### Phase A — Independent proposals

- **Systems** (F1): "Each shared cell that a module-level `let` reaches is frozen from the start of the program and is never thawed. A write through any name panics. This is the freeze of §2.8 (`async.spawn`) with no end. No row changes."
- **Web/Scripting** (S1): "A read of a module-level `let` keeps the row empty when no shared cell gets out of the expression: a non-`mut` method that gives a plain value, `==`, a text hole, a loop over plain elements. Each other use of a shared cell adds `State`: bind, pass, return, store, capture."
- **PLT** (S2): "A module-level `let` whose cell can get out is module state, for all its readers." "If one line of the module lets it out, each function that uses the binding has `State`."
- **DevOps** (C): "a module-level `let` is a constant. Each use gives the value of its initializer, and no program can change it. A change through an alias changes a copy."
- **AI/ML** (F2): "The lists, maps, sets and other shared cells in the value of a module-level `let` are constant." "is an error, new code `MutAliasOfModuleLet`." "A change through an alias that rule 1 does not see panics at the line of the change."
- **Minimalism** (S2): "A module-level `let` or `const` is a constant while its module only reads it." "Then **each** access to that `let` in the module counts as an access to a `let mut`."

#### Phase B — Debate highlights

Every seat but Systems changed its position.

- **Systems** (stays with F1): "The panic is at the exact line, on every run, and names `TABLE`. The repair is `slice(0, n)`. No static proposal does better: S1 and S2 let the push change the table, and C hides it."
- **Web/Scripting** (S1 to F2): "S1 is wrong. After `keep`, `fn count() -> Int { groups.len() }` has an empty row and gives 0, then 1. S1 marks the writer and not the reader, so an empty row stays a false promise."
- **PLT** (S2 to F1): "The initializer is static, so the cells are a closed set, and each write to them is refused. A read then always gives the same value, so the empty row is sound. This needs no list of "uses that let it out", which S2 must keep complete."
- **DevOps** (C to F2): "C loses a change with no message." "A panic names the line; a lost change is found much later."
- **AI/ML** (F2 to F1): "I change from F2 to F1. `longest` is the reason."
- **Minimalism** (S2 to F1): "My S2 needs a list of what is a read, a rule that one line changes other functions, and a rule for `pub let`. F1 needs none of them: it makes "equal to a constant" true."

The two programs that decided the debate:

```blink
type Config { name: Str, tags: List[Str] }

let default_tags = ["web"]
let words = ["if", "for"]

// Web/Scripting: the shared default. It printed `web,beta`, with no warning.
fn config(name: Str) -> Config { Config { name: name, tags: default_tags } }

// AI/ML: it changes no list, so an error at the first line refuses a correct program.
fn longest(first: List[Str], second: List[Str]) -> List[Str] {
    let mut best = words
    if first.len() > best.len() { best = first }
    if second.len() > best.len() { best = second }
    best
}

fn main() {
    let mut a = config("a")
    a.tags.push("beta")                          // panics with the new rule
    io.println("{config("b").tags.join(",")}")
}
```

#### Phase C — Final vote

- **M1: What does a program do that changes a list of a module-level `let` through a second name?** F1: a warning at a direct alias, and a panic at the write. F2: the same panic, and an error at a direct alias. (F1 6-0; Web/Scripting and DevOps came from F2. F2 is the second choice of every seat.)
  - **Systems:** F1 — "The freeze is the guarantee in both options, so F2 adds no safety. It adds an error at a line that changes no list: `pick` starts from a table, then takes the list of the user, and that is correct code."
  - **Web/Scripting:** F1 — ""start with a default, then replace it" is ordinary JS and Python code, and it changes no list."
  - **PLT:** F1 — "An error should mean that the program is wrong; a warning is correct for "a push through this name will panic"."
  - **DevOps:** F1 — "W0608 already marks the same lines, `--strict` makes it an error in CI, and no new code is needed."
  - **AI/ML:** F1 — "An error must point at a fault, and line D has none: `pick(["a"])` gives 1 and changes no list."
  - **Minimalism:** F1 — "`--strict` gives the error to a project that wants it."
- **M2: Four points** (each 6-0)
  - a. The row of a function that only reads a module-level `let` stays empty, also in a helper and in another module. **Minimalism:** "No program can change the list, so a read depends on nothing hidden."
  - b. `let sink = make()` stays `NonInitExpr` (E1129). **PLT:** "a static initializer makes a closed set of cells, and none of them belongs to a `let mut`."
  - c. The join of a task does not make such a list writable. **AI/ML:** "If a join made the cell writable, the row of `is_word` would be false again."
  - d. A write through a clone panics too. **Minimalism:** "A clone is a second name for the same cell, so it needs no rule of its own."

#### Confirmation after the cost was measured

The votes above came before anybody had measured the test at each write. The seats then got the numbers and one question: "Does this change your vote on M1 or M2?" All six said no to both.

Medians of 5 runs against a build with no test, instructions / cycles. A and B are two places for the flag. A tests it first in each write. B tests it only when a push, insert or write must grow the cell, and first in each other write.

| Program | noise | A | B |
|---|---|---|---|
| push, 100M, reserved | 0.00 % / +2.4 % | +23.5 % / +24.8 % | -5.9 % / +0.8 % |
| index `set`, 100M | 0.00 % / -0.5 % | +41.2 % / +19.5 % | +41.2 % / +21.3 % |
| `Map`, 1M inserts, 20M updates | -0.03 % / +0.2 % | +1.8 % / +0.5 % | +0.1 % / -5.3 % |
| `blink check` of the compiler | -0.04 % / -1.1 % | +1.27 % / -0.8 % | +0.24 % / -3.7 % |
| the same, 26 cells frozen | | +1.18 % / -0.9 % | +0.30 % / -11.5 % |

The cycles in the last three rows are noise (spread 11 to 37 %). The freeze of 26 cells takes 220 to 800 ns at each start.

Limits: these numbers come from C code edited by hand. No compiler with the feature was built, `Set` and `StringBuilder` were not timed, and the test suite did not run with frozen cells.

Four alias writes compile today with no warning: `for mut r in N { r.push(9) }`, a function that returns the `let`, a struct field that holds it, and `let mut e = N.get(0).unwrap()`.

- **Systems:** "The one real cost is an index `set` in a tight loop: about 20 % more cycles with A or B. I accept it, because F2 has the same freeze and the same cost, and a rule with no test at the write leaves the empty row false." Concern: "The index `set` cost hits number loops that never touch a module-level `let`".
- **Web/Scripting:** "The common write in application code is a push or a map insert, and with place B neither shows a measurable extra cost in cycles." Concern: "a tight loop of index writes costs about 20 % more cycles (sort, grid and matrix code)".
- **PLT:** "The soundness of an empty row depends on the test at each write, and the measured cost does not make me give that up". Concern: "placement B is sound only if each write to a frozen cell reaches the test (a push into spare capacity too)".
- **DevOps:** "The four alias writes with no warning make the panic more important, not less, because it is the only thing that finds them." Concern: "the full test suite must run with the freeze on before it ships, because no run has shown that yet".
- **AI/ML:** "I voted for the freeze because it makes the empty row of `is_word` true, and a cost at each write does not change that." Concern: "My vote for F1 relied on W0608 to give the repair before the program runs, and these four forms give no warning".
- **Minimalism:** "F2 needs the same freeze and the same test at each write, so the measured cost is no reason to prefer it." Concern: "the index-set cost falls on every program, also one with no module-level `let`".

#### Concerns that the seats gave in the vote

- **DevOps:** "`keep` panics on each run, but a build without `--strict` passes, so a user who does not read warnings finds the fault only at run time."
- **Minimalism:** "A user who ignores W0608 ships a panic, so the warning must say "a change through `g` panics; declare `let mut groups`, or build a new list", and must not offer `.clone()`."
- **Web/Scripting:** "The help must not say `.clone()`. `words.slice(0, words.len())` is correct, but hard to find. A short name for "a new list with the same items" needs its own ticket."

### Final Spec

```blink
let words = ["if", "for"]

fn is_word(s: Str) -> Bool { words.contains(s) }    // empty row, and it is true

fn main() {
    let mut w = words                 // warning[MutAliasOfImmutable]
    w.push("while")                   // PANIC: `words` is a module-level `let`
}
```

- Each shared cell that a module-level `let` reaches is read-only for the whole run (§2.12.1). A write through any name panics.
- No row changes. The sentences of §4.16.2 and §4.16.3 are now true.
- There is no new error. `MutAliasOfImmutable` stays a warning, with its own message for a module-level `let`.
- The repair is `let mut`, or a new list from `slice`. It is never `.clone()`.
- **Breaking change.** A program that changed such a list through a second name now panics at the write.
- **Cost.** One test at each write to a shared cell. §2.8 needs a test at each write for spawned tasks too. In the measurement above, a loop that does only index `set` takes about 20 % more cycles, and a check of the compiler takes 0.24 % to 1.27 % more instructions. An alias that the warning does not see fails only when the program runs.
