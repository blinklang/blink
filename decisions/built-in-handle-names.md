[< All Decisions](../DECISIONS.md)

# The Names of the Built-in Handles: Design Rationale

A package can have a module `src/fs.bl`, and its import binds the qualifier `fs`. The name `fs` is also the handle of the built-in effect `FS`. One part of the spec said that the handle wins only in a function that declares the effect. Other parts said that `rand.x` and `time.x` always mean the handle. So this program had two answers, and the compiler used a third rule, which looked at the members of the module:

```blink fragment
import fs                              // src/fs.bl: pub fn read(x: Int) -> Int

fn one() -> Int { fs.read(1) }         // the module, or the handle?
```

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and voted. The first question was whether the spec must say anything. All six said yes.

#### Phase A: Independent proposals

- **Systems:** "A built-in handle has one meaning in the whole language."
- **Web/Scripting:** "`fs.read(...)` is the file system, in every fn of every file."
- **PLT:** "Lookup of a name reads no row and no member. The row check comes after, and says only if the call is allowed."
- **DevOps:** "What `name` is in `name.x(...)` never depends on `x`."
- **AI/ML:** "One rule, by place and never by member."
- **Minimalism:** "The row decides if the call is *allowed*, never what the name *is*."

All six rejected the rule of the compiler, where the members of the module choose the meaning. All six kept these points: a local binding comes first where §3c.4 permits it; the handle of a user effect is the handle where its effect is available, and the module elsewhere; a forgotten row is E0500 with the row to add; and `io()` with no dot is a plain call. DevOps and AI/ML proposed that a built-in handle follows the rule of a user effect, and changed in the vote.

#### Phase C: Vote

- **Q1: What is a built-in handle name in a function without the effect? (6-0, always the handle)**
  - **Systems:** "Under B, an edit of a row, or a move of a line into `main`, changes what a call means."
  - **Web/Scripting:** "`fs.read(...)` has one meaning in every fn, so a reader needs no row and no import list."
  - **PLT:** "A row should only permit a call. With A, name lookup ends before types and rows start, and a new `! FS.Read` never changes what another line means."
  - **DevOps:** "With A, a row only permits, and a text search for `fs.` finds each use of the handle, which an audit needs."
  - **AI/ML:** "A model learns `fs.read` as one thing and does not look at the row to know what `fs` is."
  - **Minimalism:** "A row says what is permitted; it must not also choose what a name means."
- **Q2: An import that binds one of the nine names (5-1, no error at the import; PLT dissented)**
  - **Systems:** "Under C the import still serves types (`net.TcpStream`), and the error is at the call that is wrong."
  - **Web/Scripting:** "`import std.fs`, `import std.db` and a selective import are normal lines, and an error there (A) costs hundreds of files for no bug."
  - **PLT:** *(dissent)* "C leaves one silent case: a module `time` whose `read` has the type of the op runs the built-in in `main`, and only a W0602 that another use of the import can turn off tells it."
  - **DevOps:** "C has one rule, and the error is at the line that is wrong."
  - **AI/ML:** "They do no harm, so an error there costs a repair round for nothing."
  - **Minimalism:** "The import does no harm; only a wrong call does, and that call has an error with the edit."
- **Q5: `effect Trace`, `effect Channel`, `effect Ffi` and `effect Default` (6-0, E0559)**
  - **Systems:** "With B, two calls with the same text and the same argument types differ only by the row of the fn, and a forgotten row gives a trace line and no error."
  - **Web/Scripting:** "The names are few, and `Tracing` or `Audit` is as good."
  - **PLT:** "`effect Default` is worse: `default.op(x)` in a clause already means the outer handler."
  - **DevOps:** "An error at the declaration is loud, comes once, and has a simple repair."
  - **AI/ML:** "A rename at the declaration is one edit."
  - **Minimalism:** "Four more names in a list that exists, and `trace.log(a, b)` has one meaning in every file."

In the first vote Q3 was 3-3 and Q4 was 4-2, so the panel voted on both again after each seat read the reasons of the others.

#### Phase D: Second round

- **Q3: An uppercase name after the dot, such as `process.SIGTERM` (6-0, the module)**
  - **Systems:** "My reason for B was that the letter is a kind of member rule. That was too strong: the letter is in the text of the call, so no member list is read, and no new op or fn moves a name."
  - **Web/Scripting:** "A keeps types whole, so `db.Error { .. }` is the module in a literal and in a pattern."
  - **PLT:** "No program changes its meaning under A: an op with an uppercase first letter does not exist, so the only other reading is an error."
  - **DevOps:** "Condition: a gate checks that each op of the nine effects starts with a lowercase letter, and the spec says it."
  - **AI/ML:** "So A applies a rule that a model has learned."
  - **Minimalism:** "Under A, one of the four gets an exception for the nine names: functions."
- **Q4: A module-level declaration with one of the nine names (4-2, a `fn` is legal and a `let` or `const` is E0710; DevOps and Minimalism dissented)**
  - **Systems:** "When the arguments fit the op, `main` holds the effect and the built-in runs with no error."
  - **Web/Scripting:** "With C the file is correct until someone adds the first `env.len()`, and then the error is far from the cause, once for each use."
  - **PLT:** "To put a name in place of its value must not change what the program means."
  - **DevOps:** *(dissent)* "But B also refuses `let env = "prod"` with `show(env)`, where nothing is wrong."
  - **AI/ML:** "B gives one error, at the cause, with one repair: rename it."
  - **Minimalism:** *(dissent)* "B refuses `let env = "prod"` in a file that has no error and no doubt."

#### Third vote on Q3

The ballot of the second round showed `time.Duration.ms(5)` as legal. That was wrong: a type behind a qualifier with a function after it is E1007 for every module (§2.12.3). The panel got the correct text and voted again on Q3. The result was the same, 6-0.

- **Systems:** "With E1007 there, `time` is then like each other module, and its help gives the exact fix."
- **Web/Scripting:** "The rule loses one of its good lines, but it stays the one that a user can predict: a type or a constant after the dot is the module, and then `time.Duration.ms(5)` gets the same E1007 and the same help as `http.Request.new(..)`."
- **PLT:** "A gives the nine names no rule of their own after an uppercase letter."
- **DevOps:** "The correction makes A more regular: after the handle name, an uppercase letter gives the module, and then the module follows the rules of each other module, E1007 included."
- **AI/ML:** "I named the `time.Duration.ms(5)` line as ok in round 2, and that was wrong; my reason stands without it."
- **Minimalism:** "Under B the same line gets E0505, so `time` and `http` give two different errors for one mistake, and `process.SIGTERM` is refused with no gain."

#### Quick ballot: a local in `main` or a test

`fn main() { let time = 42 }` and `test "t" { let env = "prod" }` have no written row. Is the `let` legal (A), or is it E0710 (B)? The first vote was 3-3. The second was **4-2 for E0710**: DevOps changed, and Web/Scripting and Minimalism dissented.

- **Systems:** "With A, `fn main()` and `fn main() ! Time` hold the same effect and refuse different programs, so a row that adds nothing changes what is legal."
- **Web/Scripting:** *(dissent)* "`let env = "prod"` in a test and `let db = ..` or `let time = ..` in `main` are lines that each JS and Python developer writes in the first hour, and nothing in the source says that the name is taken."
- **PLT:** "A row that states what is true already must not change which programs are legal."
- **DevOps:** "The repair is one rename, at the cause."
- **AI/ML:** "One rule is easier to learn: where `time.now()` can run as the handle, `time` is not a name for a local."
- **Minimalism:** *(dissent)* "B adds a rule that reserves nine common words in each script and each test, also when the body never uses the effect."

DevOps asked for the words of the note: "it must say "`main` (or a test) holds every built-in effect, so `env` is reserved" and give a name such as `env_name`."

### Result

```blink fragment
import std.process
import fs                              // legal, no error here

fn a() -> Int { fs.tidy(1) }           // E0505: the handle has no `tidy`; fix: `import fs.{tidy}` and `tidy(1)`
fn b() -> Int { process.SIGTERM }      // OK: uppercase, so the constant of the module
fn time() -> Int { 5 }                 // OK: a call `time()` has no dot
let rand = 6                           // E0710: `rand.x` could never read it
effect Trace { }                       // E0559
```

- In `name.x`, the names `io`, `fs`, `net`, `db`, `env`, `time`, `rand`, `crypto` and `process` are the built-in handles in every function. The row only permits the call (§3c.4 *The names of the built-in handles*).
- `main` and a test hold every built-in effect, so a local with one of the nine names is E0710 there.
- Not a vote: `main` with a written row, such as `fn main() ! IO.Log`, still holds every built-in effect (§4.4), so `let fs = 3` is E0710 there too. The ballot had only bodies with no row.
- An import of a module with such a name is legal. A type, a trait or a constant of the module is reached through the name when its own name starts with an uppercase letter. No other name of the module is.
- The name of an operation of a built-in effect starts with a lowercase letter (§4.4).
- The rule for the handle of a user effect does not change (§4.12).
- Known cost: a module `time` with a function that has the signature of an operation is silently not called. W0602 shows it, unless the file also uses the module for a type or a constant. The panel accepted this.
- Not a vote: the error at a call has a note when the hidden module has a function with that name, and the alias import is help and not a fix. The panel asked for this in the writer notes.
- Not a vote: one wrong call gets one error, and no E0500 beside it. The panel asked for this too.
- Not a vote: the words of the messages, and E0710 for `let mut` as for `let`.
- AI-first review (the moderator's score, not a vote): learnability passes, because `fs.read` means one thing in every file. Consistency passes with a cost: a module function with one of the nine names is an exception to qualified access, and `rand.x` and `time.x` had it before. Generability passes: a line keeps its meaning when it moves to another function. Debuggability passes: each error names the handle, the hidden module and the edit. Token efficiency passes: the program has nothing to write.
