## 2. Syntax

Blink's syntax optimizes for three things in priority order: unambiguous parsing, token efficiency, and human readability. Every syntactic choice was resolved by independent expert vote (5 panelists: systems, web, PLT, DevOps, AI/ML). Contested decisions are explained in subsections below.

### 2.1 Hello World

```blink
fn main() {
    io.println("Hello, world!")
}
```

Three lines. No imports. No effect annotation on `main` (it's implicit). No ceremony.

With CLI arguments:

```blink
fn greet(name: Str) ! IO {
    io.println("Hello, {name}!")
}

fn main() {
    let name = env.args().get(1) ?? "world"
    greet(name)
}
```

`env.args()` returns the argument list. `.get(1)` returns `Str?` (i.e. `Option[Str]`). The `??` operator supplies a default when `None`. The `greet` function declares `! IO` because it prints; `main` doesn't need to because its effects are implicit.

**`main` takes no parameters.** The program starts at `main`, and nothing passes a value to it. A top-level `fn main` with a parameter or a type parameter is `MainTakesNoParameters`:

```blink pending
fn main(args: List[Str]) {          // error[MainTakesNoParameters]
    io.println(args.get(1) ?? "none")
}
```

```
error[MainTakesNoParameters]: `fn main` takes no parameters
  --> app.bl:1:9
  |
1 | fn main(args: List[Str]) {
  |         ^^^^ nothing passes a value to `args`
  |
  = help: write `fn main()` and read the command line with `env.args()`; item 0 is the program
  = help: for flags and options, use `std.args`
  = help: if this function is not the start of a program, give it another name, such as `run`
```

A function that needs a value gets another name, and `main` calls it:

```blink
fn run(n: Int) ! IO.Print {
    io.println("n = {n}")
}

fn main() {
    match env.args().get(1) {
        Some(s) => match s.parse_int() {
            Ok(n) => run(n)
            Err(_) => io.println("not a number: {s}")
        }
        None => io.println("usage: app <n>")
    }
}
```

The error is the same from `blink check`, `blink build`, `blink run` and `blink test`, with exit code `1`. `blink test` reports the file as `BUILD FAILED` (§8.10.5), also when no test calls `main`. Each `fn main` gets one report, at its first parameter, or at its first type parameter when it has no other:

| Declaration | Errors |
|-------------|--------|
| `fn main(n: Int)` | `MainTakesNoParameters` at `n` |
| `fn main(a: Int, b: Int)` | `MainTakesNoParameters` at `a` |
| `fn main(*, n: Int = 1)` | `MainTakesNoParameters` at `n` |
| `fn main(n: Int = 1)` | `MainTakesNoParameters` at `n`, and no `PositionalParamDefault`: a `*` before `n` does not make it legal |
| `fn main[T]()` | `MainTakesNoParameters` at `T` |
| `fn main[T](x: T)` | `MainTakesNoParameters` at `x`; the help shows `fn main()`, so `[T]` goes too |
| `fn main()` and `fn main(n: Int)` in one file | `DuplicateModuleBinding` at the second `main`, and `MainTakesNoParameters` at `n` |

The rule holds in every module, also one that another file imports (§10.1). It is about a `fn` at the top level of a file. A method, a type-scoped function and a local `let` with the name `main` are not in it:

```blink
type App {
    n: Int
}

trait Start {
    fn main(self, extra: Int) -> Int
}

impl Start for App {
    fn main(self, extra: Int) -> Int {      // OK: a method
        self.n + extra
    }
}

fn main() {
    io.println("{App { n: 1 }.main(2)}")    // prints 3
}
```

**The result of `main`.** `main` has no result, or a result that says only if the program failed:

| Declaration | How the program ends |
|-------------|----------------------|
| `fn main()`, or `fn main() -> ()` | at the end of the body, with exit code `0` |
| `fn main() -> Result[(), E]`, where `E` has `Display` | `Ok(())`: exit code `0`, and nothing is printed. `Err(e)`: one error line on stderr, and exit code `1` |
| `fn main() -> Never` | the body never reaches its end, so the exit code is that of the call that ends the process: `env.exit(4)` gives `4` |
| `fn main() -> Result[Never, E]`, where `E` has `Display` | as `Never`, or `Err(e)` as above |

Write `fn main()`, or `Result[(), E]` when the body uses `?`. The error line is `error: `, the `Display` text of the error, and a line end:

```blink
fn load(path: Str) -> Result[Str, Str] {
    Err("no file {path}")
}

fn main() -> Result[(), Str] {
    io.println("start")
    let text = load("app.conf")?
    io.println(text)
    Ok(())
}
// stdout: start
// stderr: error: no file app.conf
// exit code 1
```

`blink run` gives the same text and the same exit code as the built program. A program that wants another text or another code uses a `match`:

```blink
fn load(path: Str) -> Result[Str, Str] {
    Err("no file {path}")
}

fn main() {
    match load("app.conf") {
        Ok(text) => io.println(text)
        Err(e) => {
            io.eprintln("config: {e}")
            env.exit(2)
        }
    }
}
```

An `Err` is a failure that the program reports. It is not a panic, so no panic hook (§2.20) runs. `main` returns first, so each `with` in it closes, and all that the program wrote to stdout goes out before the error line:

```blink
import std.panic.{PanicInfo}

type Lock {
    name: Str
}

impl Closeable for Lock {
    fn close(self) ! IO.Print {
        io.println("unlock {self.name}")
    }
}

fn hook(_p: PanicInfo) -> Never ! Env.Exit {
    env.exit(70)
}

fn load(path: Str) -> Result[Str, Str] {
    Err("no file {path}")
}

fn main() -> Result[(), Str] {
    with on_panic(hook), Lock { name: "db" } as lock {
        let text = load("app.conf")?
        io.println("{lock.name}: {text}")
    }
    Ok(())
}
// stdout: unlock db
// stderr: error: no file app.conf      (after `unlock db` when both go to one pipe)
// exit code 1: the hook did not run
```

The error line needs no effect in the row of `main`, and no handler receives it (§4.4 *Runtime writes are not operations*). The edge cases:

| Case | Result |
|------|--------|
| `Err("a\nb")` | stderr has two lines, `error: a` and `b`; exit code `1` |
| stderr is closed | exit code `1` |
| the `Display` of the error panics | the panic report and no part of the error line; exit code `101` |

```blink
fn main() -> Result[(), Str] {
    Err("a\nb")
}
// stderr: error: a
//         b
// exit code 1
```

```blink
type Broken {
    code: Int
}

impl Display for Broken {
    fn fmt(self, _sb: StringBuilder) {
        panic("no text for {self.code}")
    }
}

fn main() -> Result[(), Broken] {
    Err(Broken { code: 3 })
}
// stderr: the panic report of "no text for 3", and no `error: `
// exit code 101
```

A body that can end only with an `Err` needs no `Ok(())`:

```blink
fn step(n: Int) -> Result[Int, Str] {
    if n == 3 { Err("lost the queue") } else { Ok(n + 1) }
}

fn main() -> Result[(), Str] {
    let mut n = 0
    loop {
        n = step(n)?
    }
}
// stderr: error: lost the queue
// exit code 1
```

`-> Never` says that the body does not reach its end, and the compiler checks it:

```blink
fn main() -> Never ! IO.Print, Env.Exit {
    io.println("bye")
    env.exit(4)
}
// stdout: bye
// exit code 4
```

```blink
fn main() -> Never ! IO.Print {
    io.println("bye")               // error[TypeError]: the body reaches its end
}
```

`process.exec` returns only when it fails (§4.4), so a `main` can end with it. The usual form has a `?`:

```blink
import std.process.{ProcessError}

fn main() -> Result[(), ProcessError] ! Process.Spawn, Env.Exit {
    process.exec("no-such-program", ["a"])?
}
// stderr: `error: ` and the `Display` text of the ProcessError
// exit code 1
```

The type of the call itself is legal too, and gives the same result:

```blink
import std.process.{ProcessError}

fn main() -> Result[Never, ProcessError] ! Process.Spawn, Env.Exit {
    process.exec("no-such-program", ["a"])
}
```

Only the end of the process reads the result. A call `main()` from a test or a function is an ordinary call. It gives the value, prints nothing and ends nothing:

```blink
fn main() -> Result[(), Str] {
    Err("no config")
}

test "main reports a missing config" {
    assert(main().is_err())
}
```

Each other result type is `InvalidMainResultType`, at the part of the type that is wrong. An exit code is not a result: `env.exit` gives it.

```blink pending
fn main() -> Int {                  // error[InvalidMainResultType]
    3
}
```

```
error[InvalidMainResultType]: `fn main` cannot have the result type `Int`
  --> app.bl:1:14
  |
1 | fn main() -> Int {
  |              ^^^ nothing reads this value
  |
  = help: to end with an exit code, call `env.exit(3)`; else remove `-> Int`
  = help: for a program that can fail, write `Result[(), E]`
```

| Declaration | Error | Help |
|-------------|-------|------|
| `fn main() -> Int` | `InvalidMainResultType` at `Int` | call `env.exit(n)` for an exit code, else remove the result type |
| `fn main() -> Str` | `InvalidMainResultType` at `Str` | remove the result type |
| `fn main() -> Option[Int]` | `InvalidMainResultType` at `Option[Int]` | write `Result[(), E]` |
| `fn main() -> Result[Int, Str]` | `InvalidMainResultType` at `Int` | write `Result[(), Str]`, and end the body with `Ok(())` |
| `fn main() -> Result[(), E]`, where `E` has no `Display` | `MissingDisplayImpl` (E0523) at `E` | `impl Display for E` |
| `fn main() -> Result[Int, E]`, where `E` has no `Display` | both: `InvalidMainResultType` at `Int`, and `MissingDisplayImpl` at `E` | one help for each |
| `fn main() -> Option[E]`, where `E` has no `Display` | only `InvalidMainResultType` at `Option[E]` | write `Result[(), E]` |

The user wrote no bound, so the message of E0523 says that `main` requires the `Display`:

```blink pending
type Bad {
    code: Int
}

fn main() -> Result[(), Bad] {      // error[MissingDisplayImpl]: `main` prints its error, so `Bad` must implement `Display`
    Err(Bad { code: 3 })
}
```

An alias has the verdict of the type that it stands for. The error is at the alias, and the message shows that type:

```blink pending
type Code = Int

fn main() -> Code {                 // error[InvalidMainResultType] at `Code`: `Code` is `Int`
    3
}
```

```blink
type Outcome = Result[(), Str]

fn main() -> Outcome {              // OK
    Ok(())
}
```

These errors hold for the same `fn main` as `MainTakesNoParameters`: each one at the top level of a file, in every module and from every command that compiles the file, with exit code `1`.

### 2.2 Locked Syntax Decisions

All decided through independent design and cross-team voting. None are revisitable.

| Element | Choice | Rationale |
|---------|--------|-----------|
| Function keyword | `fn` | 2 chars, 1 token. Unambiguous start-of-declaration. Rust/Zig normalized it. Sigils (`~`/`+`) were rejected 5-0 — they conflate visibility with declaration and are unfamiliar to both humans and LLM training data. |
| Entry point | `fn main()` | Convention-based. Compiler looks for `main`. No decorator, no annotation, no magic. It takes no parameters, and its result is `()`, `Never`, or a `Result` that holds only a failure (§2.1). A program with no `fn main` is not an error: `blink build` writes no binary and `blink run` stops with exit `2` (§6.7.7). |
| Blocks | `{ }` braces | Unambiguous nesting. LLMs produce brace errors far less often than indentation errors. Enables incremental parsing of broken code. See [2.3](#23-contested-braces-vs-indentation). |
| Statement terminator | Newline | No semicolons. Canonical formatting makes them redundant. Saves 1 token per line across every file. See [2.5](#25-contested-no-semicolons). |
| String delimiter | `"double quotes"` only | One string syntax. No single quotes, no backticks, no raw strings. Zero style debates. A prefix (`#`, `t`) changes how the content is read, never the delimiter. See [2.4.3](#243-template-literals-t). |
| String interpolation | `"Hello, {name}!"` | Universal — every string supports `{expr}`. No `f"..."` prefix needed. Literal brace via `\{`. A `t` prefix makes a template literal (§2.4.3). See [2.4](#24-contested-universal-interpolation). |
| Bindings | `let` / `let mut` | Immutable by default. `let mut` is a deliberate speed bump that says "this will change." `:=` was rejected 5-0 — it's ambiguous about mutability. Parameters follow the same rule: `mut name: T` (§3.6 *Mutable Parameters*). In a pattern, `mut` goes before each name that changes: `let (mut x, y) = pair` (§3.5 *Mutable Binders*). |
| Pattern matching | `match val { P => e }` | Expression-based. `=>` for arms (not `->`, which means return type). |
| Match arm separator | Newline | No commas between arms. Consistent with the newline-terminated philosophy. |
| Generic syntax | `List[Str]` | Square brackets. Zero parsing ambiguity with comparison operators. See [2.6](#26-contested-square-bracket-generics). |
| Type annotations | `name: Type` | Colon after identifier. Same syntax everywhere: params, let bindings, struct fields. |
| Return type | `-> Type` | Arrow after param list. Visually distinct from `:`. `::` was rejected 4-1 — conflicts with Haskell's type-of convention. Omit when returning `()`. |
| Effect annotation | `! Effect` | Bang after return type. Single character. Universal "danger/impurity" signal. |
| Comments | `//` line, `///` doc | No block comments. `///` produces structured data the compiler can query. |
| Expression-oriented | Last expr is return value | No `return` needed for the final expression. `return` exists only for early exit. |
| Keyword args | `fn f(a: T, *, b: U)` | Declaration-site `*` marker. Positional before, keyword after. Author decides — caller has no choice. Principle 2 preserved. |
| Option type | `T?` only | `Str?` is the one spelling of `Option[Str]` in a type. `Option[Str]` in a type is a diagnostic. Short in type position, universally understood. `Int??` is `Option[Option[Int]]`. See §3.2 *One Spelling for List and Option Types*. |
| List type | `List[T]` only | `List[Str]`, never `[Str]`. Square brackets in a type are a diagnostic. See §3.2 *One Spelling for List and Option Types*. |
| Option defaulting | `??` | `val ?? default` desugars to match on `Some`/`None`. The default may be a jump: `val ?? return e`. Borrowed from Swift's nil-coalescing. |
| Type names | `Str`, `Int`, `Bool`, `Float` | Short PascalCase. One casing rule for builtins and user types. Token-efficient — `Str` saves 3 chars over `String`, thousands of times per codebase. |
| Variant names | `Red`, `Circle(Float)` | Must start with an uppercase letter (E0555). A function after `T.` must not (E0556). So `Color.Red` is a variant and `Duration.ms(100)` is a function, by case alone. See §3.4 *Variant names*. |
| If/else | Expression, no parens | Always an expression. No parentheses around condition. Else mandatory when value is used. No `if let`. See [2.9](#29-ifelse-expressions). |
| While/loop | `while` and `loop` | `while cond { }` for conditional, `loop { }` for unconditional. Plain `break`/`continue`. No labels, no `while let`. See [2.11](#211-whileloop). |
| Visibility | `pub` keyword | Public items use `pub`. Everything else is module-private. See [2.12](#212-visibility). |
| Scoped resources | `with expr as name { }` | Deterministic resource cleanup. `Closeable` trait + LIFO close order. Reuses `with` from effect handlers; the type of the item disambiguates, and `as` only binds a name. 3-0 over `defer`. |
| Constants | `const NAME = expr` | Compile-time constants. Distinct from `let` (runtime). Literals + arithmetic + boolean ops + references to other consts. See [2.21](#221-const-declarations). |
| Tests | `test "name" { }` | First-class syntax. A test block is a root: it holds the built-in effects, `State`, `Async` and `Arena` (a user-declared effect needs `with`). Four built-in assertions. `panic()`, `todo()` and `unreachable()` diverge. Module-scoped tests access private items. `@tags(...)` for filtering. See [2.20](#220-test-blocks). |
| Spread/rest operator | `..` | General spread/rest sigil. Patterns: `{ name, .. }`, `[first, ..]` (ignore rest). Construction: `{ field: val, ..source }` (copy rest), `[..list1, x, ..list2]` (list spread). See [2.16](#216-spread--rest-operator-). |

**Local bindings.** These forms bind a name in a local scope:

- a parameter of a named function or of a closure (§2.8);
- `let` and `let mut`, and each name in a destructuring `let` pattern;
- each name in a `match` arm pattern;
- each name in a `for` loop pattern (§2.10);
- the name after `as` in `with expr as name { }`.

Each of these is immutable unless it is declared `mut`. In a pattern, `mut` goes directly before the name: `let (mut x, y) = pair`, `for (k, mut v) in pairs`, `Some(mut n) =>` (§3.5 *Mutable Binders*). The name after `as` in `with` is never `mut` (§2.18).

A local binding hides a module qualifier of the same name for its scope (§10.1 *Qualified Access*).

### 2.3 Contested: Braces vs Indentation

**Winner: braces (5-0)**

The claim that "indentation is trivial for AI" is empirically false. LLMs produce indentation errors 3-5x more often than brace errors, and the gap widens at 3+ nesting levels. Consequences:

- **Brace errors** are rare and produce clear, localized compiler diagnostics. A missing `}` points to exactly one block.
- **Indentation errors** can be silent. A mis-indented line may still parse — as part of the wrong block. The resulting program is syntactically valid but semantically wrong. This is the worst kind of bug.
- **Copy-paste** across chat, docs, web, and AI output frequently mangles whitespace. Tabs-vs-spaces is a solved non-problem with braces.
- **Incremental parsing** benefits directly. The compiler can identify block boundaries in broken code by scanning for `{}`  — critical for IDE features and the compiler-as-service architecture.

Spec 2 argued that "AI operates on the AST, not text." This is circular: if perfect AST tooling existed, surface syntax wouldn't matter. It doesn't exist yet. The syntax must be robust to text-level manipulation.

### 2.4 Contested: Universal Interpolation

**Winner: universal (voted as locked decision)**

Two string types (`"plain"` vs `f"interpolated"`) create problems:

1. The AI picks the wrong one — generating `"Hello, {name}"` without the `f` prefix, producing a literal `{name}` string. This is Python's most common string-related bug.
2. The formatter must handle two syntaxes for the same concept.
3. Developers forget the prefix, get no error, and ship broken output.

With universal interpolation, `"Hello, {name}!"` just works. When no `{expr}` is present, the literal is a plain `Str`. Literal braces use `\{`, which is rare enough (JSON templates, regex) to be acceptable. The trade is a one-character escape in edge cases vs eliminating an entire class of bugs in the common case.

Holes evaluate left to right, and each hole's value is appended before the next hole starts: `"{next()} {next()}"` calls the first `next()` first (§2.22).

**A hole does not start with `{`.** The first token of a hole's expression must not be `{`. Whitespace before that token does not change this. The rule applies to every string form at every depth: `"..."`, `t"..."`, `#"..."#`, `t#"..."#` and deeper. So `"a {{x}} b"` and `"a { {x} } b"` are compile error E1130 `InterpDoubleBrace`. They are not a hole that holds the block `{x}`. A block in a hole has the same value as its tail expression, so the rule removes no expression that a hole can hold. An expression that must start with a block goes in parentheses: `"{({ ... })}"`. The help names `\{` and `#"..."#` for a literal brace, and `( )` for a block. Inside `#"..."#` a lone `{` is literal text, so `#"{{x}}"#` is the text `{{x}}`, and `#"#{{x}}"#` is E1130.

```blink
fn main() {
    let x = 5
    io.println("a {x} b")     // a 5 b
    io.println("a \{x} b")    // a {x} b
    // io.println("a {{x}} b")  -- E1130 InterpDoubleBrace
}
```

**Escape sequences.** Strings support the following backslash escapes:

| Escape | Produces |
|--------|----------|
| `\n` | newline |
| `\r` | carriage return |
| `\t` | tab |
| `\\` | literal `\` |
| `\b` | backspace (U+0008) |
| `\f` | form feed (U+000C) |
| `\u{H}` | the Unicode scalar value with hex code `H` (see *Unicode escapes* below) |
| `\"` | literal `"` |
| `\{` | literal `{` (suppresses interpolation) |
| `\}` | literal `}` |

A bare `}` is literal text in every string form, so `\}` and `}` give the same character. Both are valid, and `blink fmt` keeps the spelling that the author wrote (§2.4.2).

**Char literal escape sequences.** Char literals (`'x'`) share the common escapes with strings (`\n \r \t \\ \b \f \u{H}`). They do not accept `\{`, `\}` or `\"`, and they add `\0` and `\'`:

| Escape | Produces |
|--------|----------|
| `\n` | newline |
| `\r` | carriage return |
| `\t` | tab |
| `\\` | literal `\` |
| `\b` | backspace |
| `\f` | form feed |
| `\0` | NUL byte |
| `\u{H}` | the Unicode scalar value with hex code `H` (see *Unicode escapes* below) |
| `\'` | literal `'` |

A char literal must contain exactly one Unicode scalar value, written as one raw UTF-8 character (`'é'`, `'😀'`) or as one escape. Surrogate code points (0xD800–0xDFFF) are rejected. A char literal cannot span lines: its text runs from the opening `'` to the next `'` on the same line, or to the end of the line if there is none. The lexer counts the scalar values in that text:

| Text | Code | Help |
|------|------|------|
| `''` | `EmptyCharLiteral` (E1124) | write one character between the quotes, such as `' '`; an empty `Str` is `""` |
| `'ab'` | `MultiCharLiteral` (E1125) | a char literal holds one character; use double quotes for a `Str`: `"ab"` |
| `'hello` with no closing `'` on the line | `MultiCharLiteral` (E1125) | same as above |
| `'` or `'a` with no closing `'` on the line | `UnterminatedLiteral` (E1126) | close the literal with `'` |

The span covers the literal's text, from the opening quote. `UnterminatedLiteral` follows the rule for unclosed literals below.

**Unicode escapes (`\u{H}`).** Both `"..."` and `'...'` accept `\u{H}`, which produces the Unicode scalar value with hex code `H`:

```blink
let esc = '\u{1b}'
let red = "\u{1b}[31m"            // ESC [ 3 1 m — no interpolation hole
let smile = "\u{1F600}"           // same Str as "😀"
let zwsp = "a\u{200b}b"           // three scalars
```

- `H` is 1 to 6 hex digits, upper or lower case. Leading zeros are allowed: `\u{41}`, `\u{041}` and `\u{0041}` are the same escape.
- The value must be a Unicode scalar value: 0x0–0xD7FF or 0xE000–0x10FFFF. These are the same bounds as `Char.from_code_point(n)` (§3c.3).
- The `{` after `\u` is part of the escape. It never starts an interpolation hole.
- A `Str` cannot hold NUL, so `"\u{0}"` is an error. In a char literal, `'\u{0}'` is the same `Char` as `'\0'`.
- `#"..."#` strings do no escape processing: in `#"\u{41}"#`, `\u{41}` is six characters.
- `\u{H}` is the only numeric escape. `\x..`, `\uXXXX` (no braces) and `\UXXXXXXXX` are errors in both literal kinds.
- `blink fmt` keeps the author's spelling of `H`. Debug output always uses one spelling: lowercase hex, no leading zeros (§3.6, *Scalar debug-forms*).

Each malformed escape is a lexer error in both literal kinds. Each error kind has its own registered code in the syntax diagnostic family. Its span covers the escape itself, not the start of the literal, and its help line shows the fix:

| Source | Code | Error | Help |
|--------|------|-------|------|
| `\u{}` | `EmptyUnicodeEscape` (E1114) | empty Unicode escape | write 1 to 6 hex digits: `\u{41}` |
| `\u{1234567}` | `UnicodeEscapeTooLong` (E1115) | more than 6 hex digits | write at most 6 hex digits |
| `\u{12g}` | `InvalidUnicodeEscapeDigit` (E1116) | `g` is not a hex digit | use only `0-9`, `a-f`, `A-F` |
| `\u{41` | `UnterminatedUnicodeEscape` (E1117) | unterminated Unicode escape | close the escape with `}`: `\u{41}` |
| `\u{d800}` | `SurrogateEscape` (E1118) | surrogate code point is not a Unicode scalar value | surrogates 0xD800–0xDFFF cannot appear in a `Char` or `Str` |
| `\u{110000}` | `UnicodeEscapeOutOfRange` (E1119) | value is above 0x10FFFF | the largest Unicode scalar value is `\u{10ffff}` |
| `\u0041`, `\U0001F600` | `UnicodeEscapeNeedsBraces` (E1120) | Unicode escape needs braces | write `\u{41}`, `\u{1f600}` |
| `\x1b` | `HexEscapeNotSupported` (E1121) | Blink has no `\x` escape | write `\u{1b}` |
| `"\u{0}"`, `"\0"` | `NulInStr` (E1122) | a `Str` cannot hold NUL | use `Bytes` for data that contains NUL |
| `"\q"`, `'\"'`, `"\'"` | `UnknownEscape` (E1123) | the escape is not valid in this literal kind | see below |

An escape that is not in the escape table for its literal kind, and that no other row covers, is `UnknownEscape`. One code serves both literal kinds. The help line lists the valid escapes for that literal kind. Where the escape has a known meaning in another language, the help gives the Blink fix first. For example, `"\d"` gets the raw string `#"\d"#`, `"\e"` gets `\u{1b}`, and `"\'"` gets a plain `'`. These examples are not normative: ERROR_CATALOG.md and `blink explain` list the cases covered, and the implementation sets the wording.

**Unclosed literals.** A `"..."`, `t"..."` or `#"..."#` literal with no closer before the end of the file is `UnterminatedLiteral` (E1126). The char-literal rule above uses the same code. One code serves every literal kind. The lexer reports it, and the parser does not report an error at the end of the file for it. The primary span is the opening delimiter, with its `t` or `#` prefix. A `note:` marks where the literal ran out: the end of the file for a string, the end of the line for a char. The help line names the exact closer to write: `'`, `"`, or `"` followed by as many `#` as the opening delimiter has.

**Recovery.** A lexer error is an error, so no `@allow` or `[lints]` entry reaches it (§4.16.8), and `--strict` does not change it. After an error the lexer still emits the literal's token: it drops a malformed escape, and a bad char literal becomes U+FFFD. Then it keeps lexing, so one run reports every lexer error in the file, and the compiler exits non-zero. Recovery must not cause a follow-on diagnostic: one bad literal gives exactly one diagnostic, and a dropped escape or a U+FFFD `Char` never causes a type error. Errors elsewhere in the file are still reported.

**Template literals.** A `t` before a string literal makes a template literal: in `db.query_one(t"SELECT * FROM users WHERE id = {id}")`, the compiler keeps `{id}` apart from the text as a bound value and does not concatenate it. A plain `"..."` literal is always a `Str`, whatever type the site expects. See §2.4.3 and §3b.5.

**Backticks are literal.** Backtick characters (`` ` ``) have **no special meaning** inside `"..."` or `#"..."#`. They are ordinary characters, even when used in markdown-style code spans inside test names or docstrings. Interpolation rules apply uniformly — a `{` inside a backtick-quoted region of a string still triggers interpolation. For strings that contain code snippets with literal `{` characters, write either:

```blink
// Short inline span — use \{ to escape the brace:
test "pool usage: `with pool.scoped() \{ pg.query(...) }`" {
    assert(true)
}

// Prose-heavy span — use #"..."# (extended delimiter), where { is literal:
test #"pool usage: `with pool.scoped() { pg.query(...) }`"# {
    assert(true)
}
```

When the compiler fails to parse an interpolation expression inside `"..."`, the diagnostic suggests both `\{` and `#"..."#` as alternatives. **Panel vote: 6-0** to reject backtick-suppression (would break `Template[C]` hole-bijection and add unbounded-distance lexer state). **3-2-1 soft consensus** on docs + targeted diagnostic over docs-only or docs + lint warning. See [DECISIONS.md](../DECISIONS.md).

#### 2.4.1 Compile-Time Intrinsics (`#`)

Blink uses the `#` prefix for **compile-time intrinsics** — expressions evaluated by the compiler during compilation, not at runtime. The `#` sigil visually distinguishes compile-time evaluation from runtime function calls, following Swift's precedent (`#file`, `#line`, `#embed`).

##### `#embed` — File Inclusion

For embedding large text content (documentation, templates, SQL, test fixtures), use `#embed` to include file contents at compile time:

```blink
const EMAIL_TEMPLATE: Str = #embed("templates/email.html")
const SCHEMA: Str = #embed("sql/schema.sql")
```

Rules:
- Path resolved relative to source file's directory
- File read at compile time; contents become a `Str` literal in the binary
- No interpolation, no escape processing on file contents
- Type is `Str`. Works everywhere `Str` works
- Compile error E1108 if file not found
- Compile error E1025 (`FileReadFailed`) if the file is there but cannot be read: no permission, a directory, a read error. The span is the argument. The message and the rule that splits E1025 from E1108 are in §10.5 *Files That Exist but Cannot Be Read*. An E1025 on an `#embed` file gets no help line
- Argument must be a string literal (no variables, no interpolation)

If `sql/schema.sql` is there but cannot be read (mode `000`):

```blink
const SCHEMA: Str = #embed("sql/schema.sql")
```

```
error[FileReadFailed]: read src/sql/schema.sql: Permission denied
  --> src/main.bl:1:28
  |
1 | const SCHEMA: Str = #embed("sql/schema.sql")
  |                            ^^^^^^^^^^^^^^^^
```

If there is no `sql/schema.sql`, the error is E1108.

When to use `#embed` vs inline strings:
- **Inline**: short strings, strings needing interpolation
- **`#embed`**: large text blobs, content with many special characters, templates

```blink
fn print_help() ! IO {
    const HELP_TEXT: Str = #embed("docs/help.txt")
    io.println(HELP_TEXT)
}
```

##### Future Intrinsics (v2+)

The `#` prefix is reserved for additional compile-time intrinsics:

| Intrinsic | Type | Purpose |
|-----------|------|---------|
| `#embed("path")` | `Str` | File contents (v1) |
| `#env("VAR")` | `Str` | Build-time environment variable |
| `#version()` | `Str` | Package version from blink.toml |
| `#target()` | `Str` | Compilation target (OS/arch) |
| `#file()` | `Str` | Current source file path |
| `#line()` | `Int` | Current source line number |

All `#` intrinsics share the same rules: evaluated at compile time, arguments must be literals, results are baked into the binary.

**Panel vote: 5-0** for compile-time file inclusion (resolving the raw/uninterpolated string gap). **5-0** for `#` sigil as compile-time intrinsic category (over `$` and unsigiled builtins). No new string syntax — the locked "one string syntax" decision is preserved. See [DECISIONS.md](../DECISIONS.md).

#### 2.4.2 Extended Delimiter Strings (`#"..."#`)

For inline strings containing many `"` or `\` characters — code generation, JSON literals, regex — Blink supports **extended delimiter strings** using the `#` prefix:

```blink
let json = #"{"name":"Alice","age":30}"#
let c_code = #"printf("hello \"world\"\n");"#
```

Inside `#"..."#`:
- `"` is a literal character (does not terminate the string)
- `\` is a literal character (no escape sequences — `\n` is two characters, not a newline)
- `#{expr}` is interpolation (same semantics as `{expr}` in regular strings)
- `{expr}` is literal text (NOT interpolation — the `#` prefix is required)

```blink
let name = "Alice"
let json = #"{"name":"#{name}","active":true}"#
// Result: {"name":"Alice","active":true}
```

**Adjustable depth.** If the string content contains `"#`, increase the `#` count on both ends. Interpolation prefix matches the delimiter depth:

| Delimiter | Terminator | Interpolation | Use when content contains |
|-----------|------------|---------------|--------------------------|
| `#"..."#` | `"#` | `#{expr}` | `"` and `\` |
| `##"..."##` | `"##` | `##{expr}` | `"#` |
| `###"..."###` | `"###` | `###{expr}` | `"##` |

Maximum depth is 3. Beyond that, use `#embed("path")` for file inclusion.

```blink
// Building a regex with interpolation — a main use case:
let pattern = #"^\s*#{name}\s*=\s*"(.*)"$"#
// With name = "port": ^\s*port\s*=\s*"(.*)"$

// Without extended delimiters, this would be:
let pattern = "^\\s*{name}\\s*=\\s*\"(.*)\"$"
```

Rules:
- Type is `Str`. Works everywhere regular strings work
- No escape sequences — `\n`, `\t`, `\\`, `\"` are all literal characters
- Interpolation via `#{expr}` (depth 1), `##{expr}` (depth 2), etc.
- `{expr}` without `#` prefix is literal text inside extended strings
- Multi-line: extended strings can span multiple lines (newlines are literal)
- Compile error E1110 if delimiter depth exceeds 3
- Compile warning W1111 if `{identifier}` appears inside `#"..."#` without `#` prefix (likely forgotten interpolation)
- Info diagnostic V1100 `EscapeHeavyString` on a `"..."` literal (not `t"..."`) when both are true:
  1. The body has 3 or more of the escapes `\"`, `\{` and `\\`.
  2. A `#"..."#` literal of depth 1 to 3 has the same value. This is false when the body has an escape that a `#"..."#` literal cannot write as its character (`\n`, `\r`, `\t`, `\b`, `\f`, `\u{H}`), or when the body's text holds the terminator or the hole opener of every depth up to 3.

  `\}` does not count toward the 3, and it does not stop the diagnostic. The machine-applicable fix writes the `#"..."#` literal at the smallest depth that fits. Each escape becomes its character, and each hole `{expr}` becomes a hole with that depth's opener (`#{expr}` at depth 1).
- `blink fmt` does not change the kind or the body (escape spelling included) of a literal; the `EscapeHeavyString` fix does.

**Which string form to use.** This rule is guidance for authors and tools, not a compile rule. `blink llms` and the diagnostic help texts copy it:
- **`"..."`**: most strings — short text, strings that need `\n`/`\t` escapes, interpolation. For one or two literal braces, write `\{`.
- **`#"..."#`**: text with `"` or `\`, or with many braces — JSON, regex, code generation, C string emission.
- **`#embed("path")`**: large text — templates, documentation, SQL schemas.

**Panel vote: 5-0** for extended delimiter strings. Parametric extension of existing string syntax (same `"` delimiter, same `Str` type), not a second string syntax. Locked "one string syntax" decision preserved. See [DECISIONS.md](../DECISIONS.md).

#### 2.4.3 Template Literals (`t"..."`)

A `t` prefix on a string literal makes a **template literal**. The compiler keeps its text and its holes apart: each `{expr}` becomes a value that the receiver binds as a parameter, and never text that the compiler concatenates. Database, shell and HTML APIs take a `Template[C]` (§3b.5), so their arguments are template literals:

```blink
fn get_user(id: Int) -> User? ! DB.Read {
    db.query_one(t"SELECT * FROM users WHERE id = {id}")
}
```

**One delimiter, optional prefixes.** Blink has one string delimiter, `"`. A prefix changes how the compiler reads the content, never the delimiter: `#` changes which characters are literal (§2.4.2), and `t` changes what the literal builds. Each new prefix needs a panel vote. There is no tag for each context, such as `sql"..."` or `html"..."`: the type `Template[C]` gives the context, not the literal.

**`t` composes with every literal form.** It also goes before an extended delimiter, at depths 1 to 3:

| Form | Hole | Literal `{` |
|------|------|-------------|
| `t"..."` | `{expr}` | `\{` |
| `t#"..."#` | `#{expr}` | `{` |
| `t##"..."##` | `##{expr}` | `{` |
| `t###"..."###` | `###{expr}` | `{` |

```blink
fn active_docs(owner: Int) -> List[Row] ! DB.Read {
    db.query(t#"SELECT * FROM docs WHERE meta @> '{"active": true}' AND owner = #{owner}"#)
}
```

Rules:
- The `t` must come directly before the `"` or the first `#`, with no space between. A `t` followed by anything else is an ordinary identifier.
- Escapes, holes, line breaks and delimiter depth follow the same rules as the form without `t` (§2.4, §2.4.2).
- W1111 fires inside `t#"..."#` as it does inside `#"..."#`: there, `{owner}` is literal text, and only `#{owner}` is a hole.

**Type.** A template literal has type `Template[α]`, where α is a new type variable. The type that the site expects solves α, by the same bidirectional check as for any other expression. A later use in the same definition can also solve it, as for `[]` and `None` (§3.4 *Under-Determined Types*):

```blink
fn get_user(id: Int) -> User? ! DB.Read {
    let q = t"SELECT * FROM users WHERE id = {id}"   // Template[α]
    db.query_one(q)                                  // α = DB
}
```

If α is not solved at the end of inference for the definition, the literal is `error[CannotInferType]` (E0301), and the span points at the `t"..."` literal. Each hole must have a Template value type, or be a `Raw[Str]`, which folds its text into the parts and raises `RawBypassesParam` (§3b.5).

**A plain literal is always a `Str`.** A `"..."` literal never becomes a template, whatever type the site expects. A plain literal where `Template[C]` is expected, and a template literal where `Str` is expected, are each `error[TemplateMismatch]` (E0310). The `help:` adds or removes the `t`, and a tool can apply it (§3b.5 *Compile Errors for `Str` and `Template` Mismatch*).

A forgotten `t` is a compile error, not a silent bug. That is the difference from the `f"..."` prefix that §2.4 rejects: there, a missing `f` compiles and gives the wrong output with no error.

**Panel vote: 6-0** on all nine questions. See [DECISIONS.md](../DECISIONS.md) and the [rationale](../decisions/template-literal-prefix.md).

#### 2.4.4 Numeric Literals

An integer literal is `INT_LIT`. A float literal is `FLOAT_LIT`. Patterns, ranges and const values use the same two tokens. This is their grammar:

```
INT_LIT   = DEC | "0x" HEX | "0b" BIN | "0o" OCT
DEC       = "0" | NZ ( "_"? DIGIT )*
HEX       = HEXD ( "_"? HEXD )*           HEXD = 0-9, a-f or A-F
BIN       = BD ( "_"? BD )*               BD   = 0 or 1
OCT       = OD ( "_"? OD )*               OD   = 0 to 7
FLOAT_LIT = DEC "." DIGITS EXP? | DEC EXP
EXP       = "e" "-"? DIGITS
DIGITS    = DIGIT ( "_"? DIGIT )*         DIGIT = 0-9, NZ = 1-9
```

```blink
let mask = 0x0F                          // Int, value 15
let big = 1_000_000                      // Int
let bits = 0b1010_0101                   // Int, value 165
let mode = 0o755                         // Int, value 493
let wide: U64 = 0xFFFF_FFFF_FFFF_FFFF    // OK: the value 2^64-1 fits U64
let ratio = 1_0.2_5                      // Float, value 10.25
let tiny = 1e-7                          // Float
let huge = 1.0e16                        // Float
let zero = 0e5                           // Float, value 0.0
```

Rules:

- **Bases.** A literal is decimal, or it starts with `0x` (hex), `0b` (binary) or `0o` (octal). The prefix is lowercase. A hex digit is upper or lower case: `0xff` and `0xFF` are the same value. Only decimal digits can make a `Float`: there is no hex float.
- **Digit separator.** `_` can stand only between two digits of one run of digits. A run is the integer digits, the digits after the prefix, the digits after `.`, or the digits of the exponent. `_` has no meaning: `1_000` and `1000` are the same literal. `1__0`, `1_`, `0x_FF`, `1_.5` and `1e_5` are errors.
- **Leading zero.** A decimal integer part of more than one digit does not start with `0`. `0`, `0.5` and `0e5` are literals. `007` and `00.5` are errors.
- **Float.** A `FLOAT_LIT` has `.` with digits on both sides, or an exponent, or both. `1e5` is a `Float`, not an `Int`, so `let n: Int = 1e5` is `error[TypeError]` (E0300), as `1.0` is. The exponent mark is `e`, in lowercase, and the only sign is `-`: `1E5` and `1e+5` are errors. A float literal has the type `Float` or `F32` (§3.2 *Float literal value*). Its value is the value of that type nearest to its decimal value, ties to even, in one rounding: `let a: F32 = 0.1` holds the `F32` nearest to 0.1. A literal whose value rounds to infinity at its type is `FloatLiteralOutOfRange` (E1138). A value that rounds to zero or to a subnormal number is not an error: `1e-999` is `0.0`.
- **The point.** A `.` is part of a literal only when a digit follows it. So `1..3`, `t.0` and `1.max(2)` read as they read without this subsection, and `.5` and `1.` are not literals. Write `0.5` and `1.0`.
- **No sign.** A literal has no sign. `-` is the unary operator, and §3.2 *Integer literal range* gives the rule for `-` in front of an integer literal.
- **A value, not a bit pattern.** A literal in any base stands for the exact number that its digits spell, and the length of the digit run has no limit. `0xFFFF_FFFF_FFFF_FFFF` is 2^64-1: it is valid under `U64`, and under `Int` it is `error[IntLiteralOutOfRange]` (E0318). The type comes from context, as for every integer literal (§3.2 *Literal syntax*).
- **Text.** A `Float` literal, with its `_` removed, is a text that `parse_float` accepts (§3.2.1 *Parsing*). `blink fmt` keeps the spelling of a literal: the base, the case of hex digits and the place of each `_`.

```blink
let a: Int = 0xFFFF_FFFF_FFFF_FFFF       // error[IntLiteralOutOfRange] (E0318)
let b: Int = 1e5                         // error[TypeError] (E0300): 1e5 is a Float
let c = 0xff == 0xFF                     // OK: true
```

**Malformed literals.** A run of ASCII letters, digits and `_` that starts with a digit and does not match the grammar is one lexer error, `MalformedNumericLiteral` (E1137). A `.` joins the run only when a digit follows it. In a decimal literal, a `+` or `-` joins the run when it follows `e` and a digit follows it. So `1e+5` is one run, and `0xe+5` is the hex literal `0xe`, then `+`, then `5`. The error has one message for each cause, and its span covers the whole run:

| Cause | Example | Help |
|-------|---------|------|
| uppercase prefix | `0XFF`, `0B1`, `0O7` | write the prefix in lowercase: `0xFF` (machine-applicable) |
| uppercase exponent mark | `1E5` | write `1e5` (machine-applicable) |
| `+` in the exponent | `1e+5` | write `1e5` (machine-applicable) |
| leading zero | `007`, `0755`, `00.5` | write `7`, or `0o7` for an octal number |
| `_` not between two digits | `1__0`, `1_`, `0x_FF`, `1_.5`, `1e_5` | put `_` only between two digits |
| no digit after the prefix | `0x`, `0b`, `0o` | write at least one digit after the prefix |
| a digit that the base does not have | `0b102`, `0o9` | name the base and the digit |
| no digit after the exponent mark | `1e` | write the digits of the exponent |
| suffix | `100u8`, `1.5f32`, `10i64` | Blink has no literal suffix; the type comes from context: write `let x: U8 = 100` |
| hex float | `0x1.8p3` | Blink has no hex float |

```
error[MalformedNumericLiteral]: leading zero in `0755`
 --> chmod.bl:2:16
  |
2 |     let mode = 0755
  |                ^^^^ a decimal literal cannot start with `0`
  |
  = help: write `755` for the decimal number, or `0o755` for the octal number
```

```
error[MalformedNumericLiteral]: `+` in the exponent of `1e+5`
 --> scale.bl:2:13
  |
2 |     let k = 1e+5
  |             ^^^^ an exponent has no `+`
  |
  = help: write `1e5`
```

**Out of range.** A float literal that rounds to infinity at its type is `FloatLiteralOutOfRange` (E1138). The message names the type, and the help names the largest finite value of that type. A `Float` literal:

```
error[FloatLiteralOutOfRange]: `1e999` is too large for `Float`
 --> big.bl:2:13
  |
2 |     let x = 1e999
  |             ^^^^^ rounds to infinity
  |
  = help: the largest finite `Float` is 1.7976931348623157e308
```

A literal at `F32` (§3.2 *Float literal value*):

```
error[FloatLiteralOutOfRange]: `3.5e38` is too large for `F32`
 --> weights.bl:2:18
  |
2 |     let b: F32 = 3.5e38
  |                  ^^^^^^ rounds to infinity
  |
  = help: the largest finite `F32` is 3.4028235e38
```

The `F32` form of E1138 comes from type checking, where the literal gets its type. It is an error too, and no `@allow` or `[lints]` entry reaches it.

**Recovery.** A lexer error is an error: no `@allow` or `[lints]` entry reaches it (§4.16.8). After the error, the lexer reads the whole malformed text as one literal token and goes on. So one bad literal gives one diagnostic, and no `UndefinedVariable` or type error follows from it.

### 2.5 Contested: No Semicolons

**Winner: newlines (voted as locked decision)**

If there is exactly one way to format code (canonical formatting enforced by `blink fmt`), newlines are unambiguous statement separators. Semicolons carry zero additional information — they are noise tokens. Over a codebase, removing them saves thousands of tokens from AI context windows.

Multi-line expression continuation is handled by deterministic rules (see [2.7](#27-multi-line-continuation)).

### 2.6 Contested: Square Bracket Generics

**Winner: square brackets (5-0)**

Angle brackets `<>` create genuine parsing ambiguity with comparison operators:

```
// Is this a generic call or two comparisons?
f(a<b, c>d)
```

C++, Java, and TypeScript all have heuristics and special cases to disambiguate. These heuristics make parsers slower, error messages worse, and incremental compilation harder. Square brackets have zero ambiguity:

```blink
let users: List[User] = fetch_users()
let map: Map[Str, List[Int]] = build_index()
fn first[T](items: List[T]) -> T? { items.get(0) }
```

`List[Str]` can never be confused with indexing (Blink uses `.get()` for element access) or comparison. A bracket suffix that holds a value, such as `xs[1]`, is `error[NoIndexOperator]` (E0313, §3.4 *Postfix Brackets That Are Not a Type Application*). This directly serves the compiler-as-service goal: a simpler parser means faster incremental compilation, better error recovery, and easier tooling.

### 2.7 Multi-line Continuation

Blink uses deterministic continuation rules. A statement continues to the next line when the current line ends with:

- An **infix operator**: `+`, `-`, `*`, `/`, `&&`, `||`, `==`, `!=`, `?`, etc.
- An **opening delimiter**: `(`, `{`, `[`
- A **comma** (inside argument lists, collection literals, etc.)
- The `=>` of a match arm (body continues on next line)

A statement also continues when the next line starts with:

- A **dot**: `.method()` chaining
- A **closing delimiter**: `)`, `}`, `]`
- An **infix operator** (alternative to trailing operator style)

```blink fragment
// Trailing operator — the line ends with `+`, continues
let total = price +
    shipping +
    tax

// Method chaining — next line starts with dot
let name = user
    .get_profile()
    .display_name()
    .to_uppercase()

// Open delimiter — continues until matching close
let config = Config(
    host: "localhost",
    port: 8080,
    debug: true
)

// Match arm body
match status {
    Ok(value) =>
        process(value)
    Err(e) =>
        log_error(e)
}
```

The leading style gives the same value:

```blink pending
fn total(price: Int, shipping: Int, tax: Int) -> Int {
    price
        + shipping
        + tax
}
// total(10, 2, 1) == 13
```

These rules are **deterministic and context-free** — no lookahead heuristics, no ambiguity. The formatter enforces canonical indentation for continued lines (one level deeper than the starting line).

### 2.8 Closures (Anonymous Functions)

Closures use the `fn` keyword — the same keyword as named functions. There is no alternate short form.

```blink fragment
let evens = numbers.filter(fn(x) { x % 2 == 0 })

let doubled = data.into_iter()
    .map(fn(x) { x * 2 })
    .filter(fn(x) { x > 0 })
    .collect()

async.scope {
    async.spawn(fn() { fetch_user(user_id) })
}

let add = fn(a: Int, b: Int) -> Int { a + b }
```

**Why no `|x|` syntax:** Principle 2 (one way to do everything) means one syntax for function abstraction: `fn`. The AI never has to choose between two closure forms. The formatter has one rule. Tutorials teach one pattern.

**Panel vote: 5-0** for `fn(params) { body }`. See [OPEN_QUESTIONS.md](../OPEN_QUESTIONS.md) 1.1.

#### Capture Semantics

Closures capture variables from enclosing scope by **shared reference**. All captures — immutable (`let`) and mutable (`let mut`) — share the original binding. "Shared reference" means the closure and the enclosing scope see the same binding. No explicit capture syntax is needed. No `move` keyword, no capture lists.

```blink
let threshold = 10
let above = items.filter(fn(x) { x > threshold })  // captures threshold

let mut count = 0
items.for_each(fn(x) {
    if x > threshold { count += 1 }
})
io.println("Found {count}")  // prints the actual count, not 0
```

**Immutable captures.** For a `let` binding, shared reference and by-value copy differ only when the value reaches a shared cell (§3.6 *Shared cells*). A change made to that cell through another name shows through the capture too. A value that reaches no shared cell never changes, so there is no difference.

**Mutable captures.** For `let mut` bindings, mutations through the closure are visible in the enclosing scope and vice versa.

```blink
let mut total = 0
let mut errors = 0
results.for_each(fn(r) {
    match r {
        Ok(v) => total += v
        Err(_) => errors += 1
    }
})
io.println("Total: {total}, Errors: {errors}")  // both reflect actual values
```

**`self` in a `mut self` method.** `self` is the place of the receiver there (§3.6 *Writes Through `mut self`*), and the closure can live longer than the call. So the closure does not share `self`. It holds the value that `self` had when the closure was made:

```blink pending
type Counter { n: Int }

trait Show {
    fn show(mut self) ! IO.Print
}

impl Show for Counter {
    fn show(mut self) ! IO.Print {
        let f = fn() { self.n }
        self.n = self.n + 1
        io.println("{f()} {self.n}")     // for `n: 0`, prints 0 1; a captured `let mut` would give 1 1
    }
}
```

A closure that writes `self` is `error[ParamAssign]` (E0612, §3.6). The same two rules hold for a handler (§4.7).

**Snapshot idiom.** When you want a copy independent of future mutations, bind a value type to a new `let`:

```blink
let mut count = 0
let snapshot = count  // explicit copy
let f = fn() { snapshot }  // captures immutable snapshot
count = 42
// f() == 0, count == 42
```

For a shared cell, a new `let` is a second name for the same cell, not a copy. `let snap = xs` does not copy the list `xs`. `xs.slice(0, xs.len())` makes a new list, but it copies one level only: a list of lists still shares the inner lists.

**Capture does not affect the function type.** A closure `fn(Int) -> Bool` that captures mutable variables has the same type as one that captures nothing. Captures are part of the closure's *value*, not its *type*. Higher-order functions, trait implementations, and type inference are unaffected by captures.

#### Closures and `async.spawn`

Closures passed to `async.spawn` **cannot capture a mutable root**. A mutable root is a name that can start a mutation (§3.2.2 *Construction and Mutability*): a `let mut` binding, a `mut` pattern binder (§3.5 *Mutable Binders*), a `mut` parameter, a `mut` binder in a parameter pattern, or `mut self`. A capture of any of them would create a data race between the spawned task and the enclosing scope. This is a compile error:

```blink
fn main() {
    let mut count = 0
    async.scope {
        async.spawn(fn() { count += 1 })  // error[E0650]
    }
}
```

```
error[MutableCaptureInSpawn]: mutable binding captured in spawned task
 --> app.bl:4:28
  |
2 |     let mut count = 0
  |             ----- mutable binding declared here
4 |         async.spawn(fn() { count += 1 })
  |                     ^^^    ^^^^^ mutable capture not permitted in spawn
  |
  = note: spawned tasks cannot share mutable state — data race risk
  = note: binding a List does not copy it (§3.6)
  = help: compute the value inside the task, or send results through a channel
  = help: for a scalar, copy it into a `let` before the spawn:
  |
  | let snapshot = count
  | async.spawn(fn() { use(snapshot) })
  |
  = help: for a List, `xs.slice(0, xs.len())` makes a new list (one level only)
```

The rule is on the binder, not on the type or on how the binder was introduced. `mut` makes a parameter a mutable root for a mutating call (§3.6 *Mutable Parameters*), and a mutating call from the task races with the spawner. The compiler reports E0650 at the capture, in `blink check`. When the root is a parameter or a pattern binder, a note points at its `mut`:

```blink
fn plain(mut b: List[Int]) -> Int ! Async {
    async.scope {
        let h = async.spawn(fn() { b.push(1) })   // ERROR E0650: `b` is a `mut` parameter
        h.await
    }
    b.len()
}

fn pattern((mut xs, n): (List[Int], Int)) -> Int ! Async {
    async.scope {
        let h = async.spawn(fn() { xs.len() + n })   // ERROR E0650: `xs` is a `mut` binder; the capture alone is the error
        h.await
    }
}

type Buf { data: Bytes }

trait Run {
    fn run(mut self) -> Int ! Async
}

impl Run for Buf {
    fn run(mut self) -> Int ! Async {
        async.scope {
            let h = async.spawn(fn() { self.data.len() })   // ERROR E0650: `mut self` is a mutable root
            h.await
        }
    }
}

fn ok(b: List[Int]) -> Int ! Async {
    async.scope {
        let h = async.spawn(fn() { b.len() })   // OK: `b` has no `mut`
        h.await
    }
}

fn copy_first(mut b: List[Int]) -> Int ! Async {
    let snap = b.clone()                       // the fix: copy into a `let`
    async.scope {
        let h = async.spawn(fn() { snap.len() })   // OK: `snap` is not a mutable root
        h.await
    }
}
```

```
error[MutableCaptureInSpawn]: mutable binding captured in spawned task
 --> run.bl:3:36
  |
1 | fn plain(mut b: List[Int]) -> Int ! Async {
  |          --- `b` is a mutable parameter
3 |         let h = async.spawn(fn() { b.push(1) })
  |                                    ^ mutable capture not permitted in spawn
  |
  = help: bind an immutable copy before the spawn: `let b2 = b.clone()`, then use `b2` in the task
```

An immutable capture of a value that reaches no shared cell is safe. The value cannot change while the task runs:

```blink
fn process(limit: Int) ! IO { io.println("limit {limit}") }

fn main() {
    let limit = 10
    async.scope {
        async.spawn(fn() {
            process(limit)  // OK: an Int never changes
        })
    }
}
```

**Shared cells in a spawned task.** An immutable capture can still reach a shared cell (§3.6 *Shared cells*), at any depth. Another name can change that cell: a `let mut` alias, a `mut` parameter, or a struct field. So `async.spawn` freezes it:

- From `async.spawn` until the spawner joins the task, each shared cell that the closure's captures reach is read-only. The spawner joins the task with `h.await`, or when the `async.scope` that owns the task exits (§4.13 *The owner of a task*).
- A write to a frozen cell, through any name and from any task, panics. A cell that more than one task reaches stays frozen until each of those tasks is joined. A cell that a module-level `let` reaches stays read-only after the join too (§2.12.1).
- Reads do not change.

The freeze ends in the spawner's program order, so a write panics or succeeds at the same line on every run. It never depends on thread timing. To change a cell that a task reads, await the task first:

```blink
fn main() {
    let xs = [1, 2, 3]
    let mut ys = xs                // ys and xs share one list (§3.6)
    async.scope {
        let h = async.spawn(fn() { xs.len() })
        ys.push(4)                 // PANIC: the task can still read xs
        let n = h.await
        ys.push(n)                 // OK: the task is joined
    }
}
```

The panic message names the write site, the `async.spawn` site, and the captured binding that reaches the cell. Other wording is not specified:

```
panic: write to a List that a spawned task can read
 --> app.bl:6:9
  |
6 |         ys.push(4)
  |         ^^ this List is frozen until the task is joined
  |
5 |         let h = async.spawn(fn() { xs.len() })
  |                 ----------- the task captured `xs`, which reaches this List
  |
  = help: await the task before this write
```

A synchronized object (§3.6 *Synchronized objects*) is not frozen. A task and its spawner may both use a captured `Channel`.

**Lint.** `warning[SpawnCaptureMutAlias]` fires on a write through a `let mut` that directly aliases a captured `let` (for example `let mut ys = xs`), when the write is inside the `async.scope` after the spawn and before the `h.await`. The check is not complete. It does not see an alias made through a call result (`id(xs)`), a struct literal (`W { xs: xs }`) or a `mut` parameter. A clean `blink check` does not prove that no write panics. The freeze is the guarantee.

For inter-task communication with mutable state, use channels:

```blink
fn compute_result() -> Int { 42 }

fn main() {
    let ch = channel.new[Int](buffer: 10)
    async.scope {
        async.spawn(fn() {
            ch.send(compute_result())  // explicit communication, no shared mutation
        })
        io.println("{ch.recv() ?? 0}")
    }
}
```

`ch.send` copies each shared cell the sent value reaches, so the receiver gets its own (§4.13 *Channel operations*).

**Handlers in a spawned task.** A task performs effect operations with the handlers in force at its `async.spawn` site (§4.13). A handler in force there is not a capture, so the freeze does not cover it. A handler in force at an `async.spawn` site whose captures reach a shared cell (§3.6 *Shared cells*) is *homed*:

- Its ops run on the task that ran its `with`, the *home task*. An op from another task waits until the home task runs it, then returns its result to that task.
- The home task runs waiting ops whenever it blocks in a blocking operation that the runtime provides: `.await`, `recv`, `send`, the exit of an `async.scope`, `time.sleep`, and blocking I/O such as a read or an accept. A foreign call (`@ffi`) does not run them.
- While an op of a homed handler runs on the home task, the waiting ops of that same handler do not run. Waiting ops of other homed handlers may run. So each op sees its handler's state as the last op left it.

The state of a homed handler is only ever changed by its home task, so a read of that state in the home task gives the same result on every run:

```blink
import std.testing.{capture_log}

fn main() {
    let msgs: List[Str] = []
    with capture_log(msgs) {       // capture_log reaches msgs, so it is homed on main's task
        async.scope {
            let h = async.spawn(fn() {
                io.log("task started")
                21 * 2
            })
            let n = h.await        // main's task runs the waiting log op here
            io.log("got {n}")
        }
    }
    io.println("{msgs.len()}")     // 2, on every run
}
```

A home task that computes for a long time, or that blocks in a foreign call, delays each waiting op until it next blocks in the runtime.

An op body that blocks can wait on a task that waits on an op of the same handler. If the op body waits with `.await` on a task, or exits an `async.scope` that joins it, and that task (directly, or through the tasks it awaits) has an op of the same handler waiting, the runtime panics. The message names the `with` site of the handler, the op, and the `async.spawn` site of the task. Other wording is not specified.

A cycle through a channel has no task to name. If the op body blocks in `recv` or `send`, and only a task that waits on an op of the same handler would end that wait, the two deadlock. The runtime does not detect every such cycle.

An op that a task calls belongs to that task, also when it runs on the home task. So:

- A panic in the op goes on in the task that called it, and the catch frames around that task count (§4.13 *A panic in a task*). The home task goes on, and it runs the next waiting op.
- If no catch frame is around the caller, the process ends inside the op. The panic hook runs on the thread of the home task. The default report also names the `async.spawn` site of the caller.
- If a scope stops the home task while it runs an op for another task, the op ends first, and then the home task stops. If a scope stops the caller, the op stops at its own next stop point, as the rest of the caller does.

```blink
import std.time.{Duration}

effect Stock {
    effect Take { fn take(n: Int) -> Int }
}

test "a panic in an op belongs to the caller" {
    let mut left: List[Int] = [5]
    with handler Stock {
        fn take(n: Int) -> Int {
            let now = left.get(0).unwrap()
            if n > now {
                panic("only {now} left")
            }
            left.set(0, now - n)
            now - n
        }
    } {
        async.scope {
            let bad = async.spawn(fn() {
                assert_panics(matching: "only 5 left") {
                    stock.take(9)       // runs on the home task, panics here
                }
            })
            bad.await
            let good = async.spawn(fn() { stock.take(2) })
            assert_eq(good.await, 3)    // the home task went on
        }
    }
    // passed
}
```

A caught panic can leave the state of the handler half changed, if the op changed a cell before it panicked. In this example the check comes before the change.

#### Closures and Scoped Resources

Closure captures compose with the `Closeable` escape rules. A closure that captures a `Closeable` binding cannot escape the `with...as` scope — this is already enforced by E0601:

```blink
with fs.open("data.txt")? as file {
    // OK: closure used synchronously, does not escape scope
    let lines = items.map(fn(item) { format_with(item, file) })

    // ERROR E0601: closure escapes, taking `file` with it
    return fn() { fs.read(file) }
}
```

An arena sets no such limit. A closure that captures a value made in a `with arena { }` block may leave the block, and the value stays valid (§5.2.1 *The value of the block*):

```blink
fn main() {
    let n = 7
    let show = with arena {
        let xs = ["a_{n}"]
        fn() { xs.join(",") }
    }
    io.println(show())    // a_7
}
```

#### Capture Rules Summary

- All captures are **shared reference** (the closure and the enclosing scope see one binding)
- `let` captures: immutable. Equivalent to a copy, except that a change to a shared cell (§3.6) through another name shows through the capture
- `let mut` captures: mutations visible across closure boundary
- `self` in a `mut self` method: the closure holds the value from when it was made; a write to `self` in the closure is compile error E0612 (§3.6)
- No explicit capture syntax (no `move`, no capture lists)
- `async.spawn` closures: immutable captures only. A capture of a mutable root is compile error E0650: a `let mut` binding, a `mut` pattern binder (§3.5 *Mutable Binders*), a `mut` parameter, a `mut` binder in a parameter pattern, or `mut self`
- A function value passed to `async.spawn` whose row contains `State`, closure or named function, is compile error E0651 (§4.16.6)
- An `async.spawn` with no `async.scope` written around it in the same function is compile error E0652, also in a closure. A closure that spawns after its scope has ended, or in another task, panics (§4.13 *The owner of a task*)
- `async.spawn` freezes each shared cell its captures reach until the spawner joins the task; a write to a frozen cell panics
- A handler in force at an `async.spawn` site whose captures reach a shared cell is homed: its ops run on the task that ran its `with`
- `Closeable` captures: the escape rule (E0601) applies transitively through closures
- Capture mode is not part of the function type

**Panel vote:** Shared reference 3-2 (PLT/AI/DevOps for shared; Sys/Web for by-value). No explicit syntax 4-1 (DevOps dissented for `move`). Spawn restriction 3-2 (PLT/DevOps/AI for compile error; Sys/Web for auto-copy). See [DECISIONS.md](../DECISIONS.md). Shared cells in a spawned task: freeze until join 4-2 (Web/AI for a copy at spawn); `SpawnCaptureMutAlias` warning 4-2 (Sys/DevOps for an error); copy at `ch.send` 5-1; E0650 help 5-1. See [decisions/spawn-shared-cell-freeze.md](../decisions/spawn-shared-cell-freeze.md). `Channel[T]` and `Handle[T]` are synchronized objects 6-0; homed handlers 6-0; an await-shape cycle on a homed handler panics 3-3, user tiebreak (PLT/Min/AI for a stated deadlock). See [decisions/channel-handle-synchronized-objects.md](../decisions/channel-handle-synchronized-objects.md).

### 2.9 If/Else Expressions

`if`/`else` is an expression — it evaluates to a value, like `match` and `with...as`. No parentheses around the condition (consistent with `for` loops). Braces required.

```blink
// Expression — both branches must return the same type
let status = if user.active { "online" } else { "offline" }

// Statement — value discarded, type is (), else optional
if amount <= 0 {
    return Err(AccountError.InvalidAmount)
}

// Else-if chains
let tier = if score >= 90 { "gold" }
    else if score >= 70 { "silver" }
    else { "bronze" }

// As the last expression in a function (implicit return)
fn abs(n: Int) -> Int {
    if n < 0 { -n } else { n }
}

// Inside match arms
match expr {
    Div(l, r) => {
        let divisor = eval(r)?
        if divisor == 0.0 {
            Err(CalcError.DivisionByZero)
        } else {
            Ok(eval(l)? / divisor)
        }
    }
}
```

#### Rules

- **Expression context** (let binding, return, argument): `else` is required. Both branches must unify to the same type. Missing `else` is a compile error.
- **Statement context** (value discarded): `else` is optional. The expression type is `()`. If `else` is present, both branches must be `()`.
- **No parentheses** around the condition. The condition is delimited by `if` and `{`. Sub-expression grouping with `()` inside the condition is normal expression syntax, not part of `if`.
- **No truthiness.** The condition must be `Bool`. `if 0 { }` and `if items { }` are compile errors. See [2.19](#219-operator-precedence--semantics).
- **No `if let`** for v1. Use `match` for pattern-based control flow, `??` for Option defaulting. Revisitable in v2 if `match` with single-arm + wildcard proves painful in practice.

**Panel vote: 5-0 unanimous** on all four sub-questions — if/else as expression, else required in expression context, no if-let for v1, parentheses forbidden. See [DECISIONS.md](../DECISIONS.md) for full deliberation.

### 2.10 For-Loops

```blink
for x in collection {
    process(x)
}
```

Iterates over any type implementing `IntoIterator` (§3c.1). No parentheses around the header. Braces required.

The compiler desugars `for x in expr { body }` to:

```blink
let mut __iter = expr.into_iter()
loop {
    match __iter.next() {
        Some(x) => { body }
        None => break
    }
}
```

`break` exits the loop. `continue` skips to the next `__iter.next()` call.

The loop pattern is a `match` arm pattern, so each name in it is immutable unless it is declared `mut` (§3.5 *Mutable Binders*):

```blink
for (name, mut score) in scores {
    score += bonus
    io.println("{name}: {score}")
}
```

#### Ranges

```blink
for i in 0..100 { }       // exclusive: 0 to 99
for n in 1..=100 { }      // inclusive: 1 to 100
for i in lo..hi { }       // a bound is any expression
for i in 0..n + 1 { }     // 0..(n + 1): arithmetic binds tighter than `..`
for i in 0..xs.len() { }  // 0..(xs.len())
```

`..` excludes the end. `..=` includes it. Take care if you know Kotlin: there `1..n` includes `n`, and in Blink you write `1..=n`. A range is a value: `let r = lo..hi` makes one, and `rand.int(lo..hi)` takes one (§4.4.7). Ranges are lazy iterables of type `Range[T: Ord]` which implements `IntoIterator`.

Each bound is an expression that binds tighter than `..`: a name, a call, a field, a parenthesized expression, a unary expression, or an arithmetic, shift or bitwise expression. `..` has its own row in the precedence table, and the row has no associativity (§2.19 *Range Operands*).

**Empty ranges.** `a..b` with `a >= b` is empty. `a..=b` with `a > b` is empty. A `for` loop over an empty range runs zero times. `rand.int` still panics on an empty range (§4.4.7).

```blink
for i in 5..5 { }     // runs 0 times
for i in 5..3 { }     // runs 0 times
for i in 5..=5 { }    // runs once, with i = 5
for i in 5..=4 { }    // runs 0 times
```

**Comparing ranges.** `==` on two ranges compares the start, the end and the kind (`..` or `..=`), and nothing else. It does not compare the elements. Every `Range[T]` is `Eq`, and `Debug` when `T` is `Debug`. It is not `Hash`, not `Ord` and not `Display` (§3.6 *Container Equality*).

```blink
let a = (0..3) == (0..3)       // true
let b = (0..3) == (0..=2)      // false: different kind, although both hold 0, 1 and 2
let c = (5..3) == (0..0)       // false: both are empty, but the bounds differ
```

To compare the elements, collect both sides into lists and compare the lists:

```blink
let xs: List[Int] = (0..3).into_iter().collect()
let ys: List[Int] = (0..=2).into_iter().collect()
let same = xs == ys            // true
```

**An inclusive range up to the largest value of its type.** `lo..=hi` yields `hi` last and stops, also when `hi` is the largest value of its type. It does not overflow, does not panic and does not wrap.

```blink
let top: U8 = 255
for i in 250..=top { }    // runs 6 times: 250 to 255, then stops
```

**Evaluation.** Each bound evaluates once, the start before the end, when the range value is created. This is the general rule for operands (§2.22), not a rule for ranges alone. It holds for every range value, not only in a `for` header. A change to a collection inside the loop does not change the bounds:

```blink
fn main() {
    let mut xs = [1, 2, 3]
    for i in 0..xs.len() {    // xs.len() is 3, read once
        xs.push(i)            // the loop still runs 3 times
    }
    io.println("{xs.len()}")  // 6
}
```

**No open-ended range.** A range has a start and an end. `a..`, `..b` and a bare `..` are not range expressions. A missing end or start is `error[UnexpectedToken]` with a help line that says what to write:

```blink
let r = 0..          // error[UnexpectedToken]: a range needs an end
for i in a.. { }     // same error, at the `{`
// help: write `lo..hi` or `lo..=hi`; Blink has no open-ended range
```

Inside `xs[...]` the help also says that Blink has no slice syntax. It names the methods: `xs.slice(a, b)` for a `List` or `Bytes`, and `s.byte_slice(a, b)` for a `Str` (§3.2).

A prefix `..` keeps its other meanings: the rest in a pattern, and the spread in a list literal or a struct copy-update (§2.16). Anywhere else, a prefix `..` is the missing-start case above, and its message reads "a range needs a start".

**Spellings from other languages.** Two spellings get a help line. Both stay `error[UnexpectedToken]`:

```blink
let a = 0..<n    // help: write `0..n`; in Blink, `..` excludes the end (machine-applicable fix: `0..n`)
let b = 0...n    // help: write `0..n` (end excluded) or `0..=n` (end included); no machine-applicable fix
```

`..<` has one meaning in every language that has it, so the fix is safe. `...` excludes the end in Ruby and includes it in Swift, so the compiler cannot know which one the author meant.

No comprehensions in v1 — `for` loops and method chaining (`.map()`, `.filter()`, `.collect()`) cover the same use cases. See §3c.1 for the full iterator protocol.

**Panel vote: 5-0 ratified.** See [OPEN_QUESTIONS.md](../OPEN_QUESTIONS.md) 2.3, 2.4. The range row of the precedence table, the empty and end-of-type cases and the help lines: [rationale](../decisions/range-precedence.md).

### 2.11 While/Loop

Two loop constructs for two distinct intents. `while` for conditional looping — keep going until the condition is false. `loop` for unconditional looping — run forever unless explicitly broken out of. No parentheses around the condition (consistent with `if` and `for`). Braces required.

```blink
// Conditional loop — checks before each iteration
while queue.has_next() {
    let item = queue.pop()?
    process(item)
}

// Retry with backoff
let mut attempts = 0
while attempts < max_retries {
    match try_connect(host) {
        Ok(conn) => return Ok(conn)
        Err(_) => {
            attempts += 1
            time.sleep(backoff(attempts))
        }
    }
}

// Infinite loop — event loop, server accept, REPL
loop {
    let event = events.next()
    match event {
        Event.Shutdown => break
        Event.Request(req) => handle(req)
    }
}

// Polling until a condition
let mut result = None
loop {
    let status = check_status()?
    if status.is_ready() {
        result = Some(status)
        break
    }
    time.sleep(poll_interval)
}
```

#### `break` and `continue`

`break` exits the innermost loop. `continue` skips to the next iteration. Both are jumps (*Jumps* below) — no break-with-value for v1.

```blink
for item in items {
    if item.is_skip() {
        continue
    }
    if item.is_done() {
        break
    }
    process(item)
}
```

`break` and `continue` work identically in `for`, `while`, and `loop`.

#### Rules

- **No parentheses** around the `while` condition. Delimited by `while` and `{`.
- **No truthiness.** The condition must be `Bool`. `while 1 { }` is a compile error.
- **Statement semantics.** Both `while` and `loop` evaluate to `()`. They are not expressions — you cannot `let x = while ... { }` or `let x = loop { }`. This is consistent with `for` loops.
- **No break-with-value** for v1. Use `let mut` + assign + `break` pattern. Revisitable in v2 if expression-oriented loops prove necessary.
- **No labeled breaks.** Nested loop exit uses extracted functions with early `return`. Labels are a backward-compatible addition if demand materializes.
- **No `while let`.** Consistent with `if let` rejection (5-0). Use `loop { match ... { P => body, _ => break } }` for pattern-based looping.
- **Linter recommendation:** `while true { }` should be written as `loop { }`. The linter warns and auto-fixes.

**Panel vote:** Both constructs 3-2. Plain break/continue 3-2. No labels 4-1. No while-let 5-0. See [DECISIONS.md](../DECISIONS.md).

#### Jumps

A **jump** is `return`, `return e`, `break` or `continue`. A jump has type `Never` (§3.3). A jump is not an expression. A jump may stand in these four positions and in no other:

- as a statement (a line of a block)
- as the tail of a block
- as the body of a match arm that has no braces
- as the right operand of `??`

In the last position, `a ?? d` means `match a { Some(n) => n  None => d }`, and `None => return e` is a legal arm. A jump adds nothing to the type: `o ?? return e` has the type of the value in `o`. A fn value on the right can add effects, as in a `match` (§4.15.1 *Fn values with different rows for one type parameter*). The operand of `return` takes as much as it can: `o ?? return a ?? b` means `o ?? return (a ?? b)`.

```blink
fn first_positive(xs: List[Int?]) -> Int {
    for x in xs {
        let n = x ?? continue            // jump as the right operand of `??`
        if n > 0 {
            return n
        }
    }
    -1
}

fn name_of(id: Int) -> Result[Str, Error] {
    let user = find(id) ?? return Err(Error.NotFound)
    let nick = user.nick ?? alias_of(id) ?? return Err(Error.NotFound)
    Ok(nick)
}

fn bad(o: Int?, ok: Bool) -> Int {
    let a = return 3                     // error[JumpNotAllowedHere]: a jump is not an expression
    let b = 1 + return 2                 // error[JumpNotAllowedHere]
    f(return 1)                          // error[JumpNotAllowedHere]
    let d = o ?? (return 0)              // error[JumpNotAllowedHere]: parentheses wrap an expression
    let e = ok && return 1               // error[JumpNotAllowedHere]
    0
}
```

Parentheses wrap an expression, so a jump inside parentheses is an error. The machine-applicable fix removes the parentheses.

#### Loop typing and divergence

Both `while` and `loop` are statements that evaluate to `()` (above). One refinement
makes value-returning functions sound: a `loop { }` that **no `break` targets** never
exits, so it has type `Never` (§3.2) rather than `()`, and may stand as the tail of a
function returning any type.

```blink
// `loop` with no reachable break diverges — a valid tail for -> Int
fn run() -> Int {
    loop {
        let ev = poll()
        if ev.is_quit() { return ev.code() }
    }
}
```

- **Only `loop` diverges.** A `while` or `for` can always finish — the condition may be
  false on entry, the iterable may be empty — so both are always `()`, never `Never`,
  even as the tail of a value-returning function. A `while`/`for` tail in a non-`()`
  function is `error[MissingReturn]` (E0311, §3.3).
- **`while true` is not special.** The type checker does not fold the condition;
  `while true { }` has type `()` like any other `while`. Write `loop { }` for an
  intentional infinite loop — the linter warns and auto-fixes `while true` → `loop`
  (above), which is also the form that type-checks as a diverging tail. Blessing
  `while true` as `Never` would force the checker to answer how far condition-folding
  extends (`while 1 < 2`? a `const`?) — a fuzzy boundary the single `loop` form avoids.
- **`break` targeting.** A `loop` diverges only when no `break` names it. The search does
  not cross into a nested loop (whose `break` targets that inner loop) or a closure body;
  `continue` does not stop divergence.

**Panel vote:** Reject-unless-diverges 6-0. One general body-completeness rule (not a
loop-only carve-out) 6-0. `while true` not special (loop-only divergence) 5-1. See
[loop-tail-fallthrough](../decisions/loop-tail-fallthrough.md).

### 2.12 Visibility

All items (functions, types, constants, modules) are **private by default**. The `pub` keyword makes an item visible outside its module.

```blink fragment
import std.password.{PasswordHash}

// Private — only accessible within this module
fn password_ok(stored: Str, pwd: Str) -> Bool {
    match PasswordHash.parse(stored) {
        Some(h) => h.verify(pwd)
        None => false
    }
}

// Public — part of the module's API
pub fn login(email: Str, pwd: Str) -> Result[User, AuthError] ! DB {
    let user = find_user(email)?
    if !password_ok(user.password_hash, pwd) {
        return Err(AuthError.BadCredentials)
    }
    Ok(user)
}

// Public type
pub type AuthError {
    BadCredentials
    AccountLocked
    RateLimited
}

// Private type — implementation detail
type LoginAttempt {
    email: Str
    at: Int
}
```

**Why default private:** Locality of reasoning. A private function can be changed without considering external callers. The public surface of a module is explicitly opted-into, making API boundaries clear to both humans and AI agents. An AI scanning a module's API only needs to read `pub` items — everything else is implementation detail it can skip, saving context window space.

### 2.12.1 Module-Level Bindings

Module-level `let` and `let mut` declare module-scoped bindings. These follow different rules from function-local bindings:

**Duplicate names are a compile error.** Module scope has two namespaces. The value namespace holds `let`, `let mut`, `const` and `fn`. The type namespace holds `type`, type alias, `trait` and `effect`. Each bare name has at most one declaration in each namespace. Module scope is a flat namespace: there is no inner scope for shadowing to inhabit, so a second declaration of a name has no defined meaning. The kinds of the two declarations do not matter: two `let`s, two `fn`s, a `let` and a `fn`, two `type`s, or a `type` and a `trait`, all collide. A `type` and a `fn` of one name do not collide, because they are in different namespaces.

Blink has no function overloading, so two `fn` declarations of one name are an error whatever their signatures. Neither one wins.

The compiler reports `DuplicateModuleBinding` (E1016). Two other codes report the same rule for other pairs: `AmbiguousImport` (E1005) when two imports bind one name, and `DuplicateSymbol` (E1012) when an import and a declaration bind one name (§10.5 *Imported and Declared Names*). The code tells which pair collided; the rule is the same.

```blink
// Valid — each name is unique in its namespace
let max_retries = 3
let mut request_count = 0

// INVALID — compile error E1016
let x = 1
let x = 2                    // error[E1016]: `x` is declared twice in module `main`

fn f() -> Int { 1 }
fn f(n: Int) -> Int { n }    // error[E1016]: `f` is declared twice in module `main`
```

```
error[E1016]: `f` is declared twice in module `main`
 --> src/main.bl:2:4
  |
1 | fn f() -> Int { 1 }
  |    - first declared here
2 | fn f(n: Int) -> Int { n }
  |    ^ declared again here
  |
  = help: rename one of the two declarations
```

The primary span is on the later declaration in source order, and a label marks the first. N declarations of one name give N-1 diagnostics, each one pointing at the first declaration. The fix has `applicability` `suggestion`: the compiler cannot know which declaration to rename. The program does not compile. To check the rest of the module after the error, the compiler binds the name to the first declaration. This is error recovery only; it does not make the first declaration the winner.

**A value or a type must not take the name of a bare variant.** A variant is not in the value namespace. It lives in the `T.` namespace of its type (§2.12.3). In an expression, a user variant always carries its enum (§3.4 *Variant Construction*), so a value or a type with the name of a user variant does not collide with it: `fn Red()` and the variant `Color.Red` can both exist. The four bare variants `Some`, `None`, `Ok` and `Err` are different. A bare `Ok` names the prelude variant in every module, so E1016 also covers:

- a module-scope `let`, `let mut`, `const` or `fn` named `Some`, `None`, `Ok` or `Err`;
- a type (a `type`, type alias, `trait` or `effect`) named `Some`, `None`, `Ok` or `Err`.

An import entry that binds a value or a type with one of these names is E1016 at the import entry. It is not E1012: E1012 is for an import and a declaration of one name in one module. The fix is an item alias, such as `import pal.{Ok as PalOk}`. A local binding with one of these names is legal, and gets W1011 (§10.6 *Shadowing Rules*).

```blink
// src/paint/mix.bl
type Color { Red, Green }
fn Red() -> Int { 1 }        // legal: the variant is always `Color.Red`
let Ok = 5                   // error[E1016]: `Ok` collides with variant `Result.Ok`
type None { Empty, Full }    // error[E1016]: `None` collides with variant `Option.None`
```

```
error[E1016]: `Ok` collides with variant `Result.Ok` (prelude)
 --> src/paint/mix.bl:4:5
  |
4 | let Ok = 5
  |     ^^ `Ok` is a variant of the prelude type `Result`
  |
  = note: `Some`, `None`, `Ok` and `Err` are bare in every module
  = help: rename the value
```

```
error[E1016]: `None` collides with variant `Option.None` (prelude)
 --> src/paint/mix.bl:5:6
  |
5 | type None { Empty, Full }
  |      ^^^^ `None` is a variant of the prelude type `Option`
  |
  = note: `Some`, `None`, `Ok` and `Err` are bare in every module
  = help: rename the type
```

At an import entry, the help gives an item alias instead, such as `import pal.{None as NoneCode}`.

The primary span is always on the declaration or the import entry, whatever the source order. A prelude variant has no source span, so the message says which prelude type has it. Each declaration with one of these names gives one diagnostic. As above, the `applicability` of the fix is `suggestion`.

**`pub let` exports immutable bindings.** A module-level `let` (without `mut`) can be marked `pub` to make it importable by other modules. For a compile-time constant, use `const` (see [2.21](#221-const-declarations)). Use `let` for a value that a `const` cannot hold, such as a list or a function literal. Its initializer must be static (below).

**`pub let mut` is forbidden.** Mutable module-level state must not be directly exposed to other modules. The compiler reports `PubLetMutForbidden` (E1013) for `pub let mut`.

```blink
// Compile-time constants — prefer const (§2.21)
pub const api_version = "2.0"
pub const default_timeout = 30

// Module state — use let
let mut connection_count = 0

// INVALID — compile error E1013
pub let mut shared_counter = 0  // error[PubLetMutForbidden]: `pub let mut` is forbidden
                                // help: expose mutable state through functions that declare `! State` (§4.16)
```

**A module-level `let` never changes.** Each shared cell (§3.6 *Shared cells*) that a module-level `let` reaches, at any depth, is read-only for the whole run. A write to it, through any name and from any function or module, panics. Reads do not change, and a function that only reads the `let` has no `State` in its row (§4.16.2).

```blink
let words = ["if", "for"]

fn is_word(s: Str) -> Bool { words.contains(s) }    // empty row

fn id(xs: List[Str]) -> List[Str] { xs }

fn add_word(s: Str) {
    let mut w = id(words)      // `w` and `words` share one list (§3.6)
    w.push(s)                  // PANIC: `words` is a module-level `let`
}

fn main() {
    io.println("{is_word("if")}")    // true
    add_word("while")
}
```

```
panic: write to a List that the module-level `let` `words` holds
 --> src/lex.bl:9:7
  |
9 |     w.push(s)
  |       ^^^^ `words` is a module-level `let`, so its List never changes
  |
  = help: declare it `let mut words`, or change a new list: `words.slice(0, words.len())`
```

The panic message names the write site and the binding. For a `pub let`, the help gives only the new list, because `pub let mut` is not allowed. Other wording is not specified.

The rule is about the list, not about the name. A `let mut` name that starts with the list of a module-level `let` can take another value, and `words.slice(0, words.len())` makes a new list that can change. A clone is a second name for the same list (§3.6.1 *Clone Semantics*), so a write through it panics:

```blink
let words = ["if", "for"]
let table = [["a"], ["b"]]

fn pick(user: List[Str]) -> Int {
    let mut w = words                       // warning[MutAliasOfImmutable] (§3.6)
    if user.len() > 0 { w = user }          // OK: changes the name `w`, not the list
    w.len()
}

fn main() {
    io.println("{pick(["x"])}")             // 1

    let mut more = words.slice(0, words.len())
    more.push("while")                      // OK: a new list
    io.println("{more.len()} {words.len()}")    // 3 2

    let mut rows = table.slice(0, table.len())
    rows.push(["c"])                        // OK: the outer list is new
    let mut first = rows.get(0).unwrap()
    first.push("z")                         // PANIC: this inner list is still the one in `table`
}
```

```blink
let words = ["if", "for"]

fn main() {
    let mut c = words.clone()               // the same list
    c.push("while")                         // PANIC
}
```

To keep a list that changes in a module, declare it `let mut`. Each function that uses it then has `State` in its row (§4.16).

The cost is one test at each write to a shared cell. §2.8 *Shared cells in a spawned task* needs a test at each write too. A read has no test. An alias that the warning does not see, such as `id(words)` above, fails only when the program runs.

**A module-level initializer is static.** The initializer of a module-level `let` or `let mut` must be a *static expression*. No user code runs before `main` or a test block starts, and an initializer has no effects. A static expression is one of these:

- A const expression (§2.21). This includes references to `const` bindings and type-scoped constants, and fn names (§2.21 *Fn Names*): `let ON_ERROR = default_error_handler` is static.
- A list literal or tuple literal whose elements are static.
- A struct literal whose field values are static.
- An enum variant whose payloads are static.
- An empty-collection constructor with no arguments: `[]`, `Map.new()`, `Set.new()`, `Map.new[K, V]()`, `Set.new[T]()` (§3.2.2 *Construction and Mutability*).
- A function literal. Its body does not run at initialization. The compiler checks the body as it checks any function body, and the body's effects go in the literal's type, not in the initializer. A body that reads a `let mut` gives the literal `State` in its row (§4.16).
- A handler literal (§4.7), for the same reason: to make it runs no code. No clause runs at initialization. The compiler checks each clause as it checks any handler clause, and the effects of the clauses go in the literal's type (§4.7.1 *The clause row*), not in the initializer. A clause that reads or writes a `let mut` gives the literal `State` in its clause row (§4.16).
- A foreign constant (§9.1, *`@ffi let` — Foreign Constants*), as a bare leaf only: the name alone, or the name as an element of a list literal, tuple literal, struct literal or variant literal. The target's C compiler sets its value, so the front end cannot fold it. An operator over it is not static.

Nothing else is static. In particular, these are not:

- A function call or method call, including other constructors such as `List.with_capacity(n)`.
- A read of a module-level `let` or `let mut`. To share a value, make it a `const`, or write the value again.
- `if`, `match`, a block, and `with`.
- String interpolation, because it calls `Display`. A plain string literal is a const expression.
- An operator that is not allowed in a const expression, such as an operator on a user type (§2.21).
- `return` and `?`. An initializer has no enclosing function.

The rule is the same for `let`, `let mut` and `pub let`. Because no initializer reads another module binding or runs a function, no initializer can see another one. The spec does not define the order in which module bindings are initialized, and the order cannot change any value. A cycle between initializers cannot occur.

A const expression in an initializer that would panic is error E0546 (§2.21).

A foreign constant is the one read of a name that this rule admits, and only as a bare leaf. It has no initializer, so it has no order and no cycle. `let mut` takes it too: `let mut last = SIGTERM` follows the same static rule.

```blink
let FATAL = [SIGSEGV, SIGBUS]                // OK: a list of bare leaves
let mut last = SIGTERM                       // OK: a bare leaf
let NEXT = SIGTERM + 1                       // error[NonInitExpr]: `SIGTERM` is a foreign constant: the target's C headers set its value, so an operator cannot fold it
                                             // help: compute it in a fn: `fn next_sig() -> Int { SIGTERM + 1 }`
let WANT = POLL_EVT_IN | POLL_EVT_OUT        // error[NonInitExpr]: `POLL_EVT_IN` is a foreign constant: the target's C headers set its value, so an operator cannot fold it
                                             // help: compute it in a fn: `fn want() -> Int { POLL_EVT_IN | POLL_EVT_OUT }`
let ALIAS = FATAL                            // error[NonInitExpr]: read of module `let` `FATAL`
```

```blink
let a = 10 / 0                  // error[ConstEvalPanic]: division by zero
let xs = [1, 10 / 0]            // error[ConstEvalPanic]: at the list element

fn main() {
    let b = 10 / 0              // compiles, gives a warning, and panics at run time
}
```

```blink
const MAX_RETRIES = 5

type Limits {
    low: Int
    high: Int
}

type Level { Debug, Info }

// Valid — static initializers
let retries = MAX_RETRIES * 2
let names = ["ada", "bob"]
let pair = (1, "one")
let default_level = Level.Info
let mut seen: Map[Str, Int] = Map.new()
let mut queue: List[Int] = []
let mut tags: Set[Str] = Set.new[Str]()
let mut limits = Limits { low: 0, high: MAX_RETRIES }
let double = fn(n: Int) -> Int { n * 2 }

fn build_table() -> Map[Str, Int] { Map.new() }
fn parse(s: Str) -> Result[Int, Str] { Ok(s.len()) }

// INVALID — compile error E1129
let table = build_table()        // function call
let first = names.get(0)         // method call
let copy = names                 // read of module `let` `names`
let label = "v{MAX_RETRIES}"     // string interpolation
let mode = if retries > 3 { 1 } else { 0 }  // `if` expression
let parsed = { parse("8080")? }  // block
```

The compiler reports `NonInitExpr` (E1129). There is one diagnostic for each initializer. The primary span is on the first part that is not static, in left-to-right order, and its label names the kind of that part: "function call", "method call", "`if` expression", "`match` expression", "block", "`with` expression", "string interpolation", "read of module `let` `x`", or "`?` has no enclosing function" (also for `return`). Each other part of the same initializer that is not static gets a secondary label, so one fix pass can repair them all. The diagnostic does not use `NonConstExpr` (E0533) or E0508/E0509, because those name a different rule.

```
error[NonInitExpr]: the initializer of module-level `table` is not static
 --> src/main.bl:3:13
  |
3 | let table = build_table()
  |             ^^^^^^^^^^^^^ function call
  |
  = note: a module-level initializer cannot run code before `main`
  = help: compute the value in `main`, or fill a `let mut` on first use;
          each function that reads the `let mut` has `State` in its row (§4.16)
```

For a read of a module `let`, the help says to make the source a `const`, or to write the value again. For `return` or `?`, the help says to move the code into a function that `main` calls.

A value that must be computed, such as a lookup table, has two forms. Compute it in `main` and pass it to the functions that need it. Or fill a `let mut` the first time a function asks for it:

```blink
let mut port_table: Option[Map[Str, Int]] = None

fn ports() -> Map[Str, Int] ! State {
    match port_table {
        Some(t) => t
        None => {
            let mut t: Map[Str, Int] = Map.new()
            t.insert("http", 80)
            t.insert("https", 443)
            port_table = Some(t)
            t
        }
    }
}
```

The second form reads a `let mut`, so `ports` and each function that calls it have `State` in their row (§4.16.2), and a `pub` function among them must declare it (E0552).

**A handler at module level.** A clause runs when the program calls the operation inside a `with`. By then, each module binding has its value, so a clause may read one. The type of the binding shows what the clauses do:

```blink
effect Ping { effect Op { fn ping() -> Int } }
fn ask() -> Int ! Ping { ping.ping() }

let BASE = 5
let mut n = 0

let FIXED = handler Ping.Op { fn ping() -> Int { 7 } }           // Handler[Ping.Op]
let NEXT = handler Ping.Op { fn ping() -> Int { BASE + 1 } }     // Handler[Ping.Op]
let COUNT = handler Ping.Op {                                    // Handler[Ping.Op ! State]
    fn ping() -> Int {
        n += 1
        n
    }
}
let LOUD = handler Ping.Op {                                     // Handler[Ping.Op ! IO.Print]
    fn ping() -> Int {
        io.println("in")
        7
    }
}

type Box { h: Handler[Ping.Op] }
let BOX = Box { h: handler Ping.Op { fn ping() -> Int { 7 } } }  // a static field value

fn main() {
    with FIXED { io.println("{ask()}") }                         // 7
    with NEXT { io.println("{ask()}") }                          // 6
    with COUNT { io.println("{ask()}") }                         // 1
    with COUNT { io.println("{ask()}") }                         // 2: each `with COUNT` counts on the same `n`
    with LOUD { io.println("{ask()}") }                          // in, then 7
    with BOX.h { io.println("{ask()}") }                         // 7
}
```

The program has one value of each binding. For a count that starts again at each `with`, write a function that makes the handler, with the count in a local `let mut`.

The effects of the clauses count in the row of the function that has the `with`, as for any other handler (§4.7.1 *Charge at the `with`*). A private function infers `State`, and a `pub` function declares it (§4.16.1):

```blink pending
effect Ping { effect Op { fn ping() -> Int } }
fn ask() -> Int ! Ping { ping.ping() }
let mut n = 0
let COUNT = handler Ping.Op {
    fn ping() -> Int {
        n += 1
        n
    }
}
let LOUD = handler Ping.Op {
    fn ping() -> Int {
        io.println("in")
        7
    }
}

pub fn total() -> Int ! State { with COUNT { ask() } }           // OK
fn local() -> Int { with COUNT { ask() } }                       // OK: `State` is inferred
pub fn hidden() -> Int { with COUNT { ask() } }                  // error[UndeclaredModuleState] (E0552)
fn quiet() -> Int { with LOUD { ask() } }                        // error[UndeclaredEffect] (E0500): IO.Print
let T: Handler[Ping.Op] = handler Ping.Op {                      // error[TypeError] (E0300): found `Handler[Ping.Op ! State]`
    fn ping() -> Int {
        n += 1
        n
    }
}
```

An operation that the literal leaves out goes to the handler around the `with`, not to a handler at the `let` (§4.7.1 *Where a forward goes*). So one binding can forward to a different handler at each `with`:

```blink
effect Ping {
    effect Op {
        fn ping() -> Int
        fn pong() -> Int
    }
}
let PONG = handler Ping.Op { fn pong() -> Int { 2 } }            // leaves out `ping`

fn both() -> Int ! Ping { ping.ping() * 10 + ping.pong() }

fn fixed(k: Int) -> Handler[Ping.Op] {
    handler Ping.Op {
        fn ping() -> Int { k }
        fn pong() -> Int { 1 }
    }
}

fn main() {
    with fixed(1), PONG { io.println("{both()}") }               // 12
    with fixed(3), PONG { io.println("{both()}") }               // 32
}
```

A call is not static, also when it gives a handler. When the initializer has a `Handler` type, the help does not offer a `const` or a `let mut`. When the whole initializer is a call, as in `H` below, the help says to make the call at the `with`. There is no `fix:`, because `mk` can make new state at each call, and only the author knows if one shared handler is right:

```blink pending
effect Ping { effect Op { fn ping() -> Int } }
fn mk() -> Handler[Ping.Op] { handler Ping.Op { fn ping() -> Int { 9 } } }
const DEBUG = false

let H = mk()                                                     // error[NonInitExpr]: function call
let M = if DEBUG { mk() } else { handler Ping.Op { fn ping() -> Int { 0 } } }
                                                                 // error[NonInitExpr]: `if` expression
```

```
error[NonInitExpr]: the initializer of module-level `H` is not static
 --> src/main.bl:5:9
  |
5 | let H = mk()
  |         ^^^^ function call
  |
  = note: a module-level initializer cannot run code before `main`
  = help: call `mk()` where you use it: `with mk() { .. }`,
          or write the handler literal here
```

**Function-local shadowing is unaffected.** Within function bodies, `let` shadowing remains allowed (§2.2). This distinction reflects different scoping models: function bodies use sequential lexical scoping (each `let` opens a new scope), while modules use a flat namespace (all bindings coexist).

```blink
let x = 1  // module-level

fn transform(x: Int) -> Int {
    let x = x * 2    // OK — function-local shadowing
    let x = x + 1    // OK — sequential lexical scope
    x
}
```

**A copy of a parameter under its own name gets no `warning[W0603] ShadowedVariable`.** The exemption has three conditions. The `let` is a top-level statement of the body that owns the parameter, a function or a closure. The name is a parameter of that function or closure. The initializer is the bare name. The line `blink fix` writes for `ParamAssign` has this form (§3.6 *Mutable Parameters*). Any other `let` that reuses a parameter name keeps W0603, such as `let a = a + 1` at the top of the body, or `let a = a` in a nested block:

```blink
fn gcd(a: Int, b: Int) -> Int {
    let mut a = a                       // no W0603: bare copy at the top of the body
    let mut b = b                       // no W0603
    while b != 0 {
        let t = b
        b = a % b
        a = t
    }
    a
}

fn grow(a: Int) -> Int {
    let a = a + 1                       // W0603: the initializer is not the bare name
    a
}

fn pick(a: Int, flag: Bool) -> Int {
    if flag {
        let a = a                       // W0603: not a top-level statement of the body
        return a + 1
    }
    a
}
```

### 2.12.2 Opaque Types

`pub type T { ... }` exports the name `T` and its body: its fields or its variants. Code in any module can build a `T`, match on it, and read its fields. `pub opaque type T { ... }` exports only the name. The body is visible only in the module that declares `T`.

```blink
// src/clock.bl
pub opaque type Stamp {
    nanos: Int
}

pub const Stamp.ZERO = Stamp { nanos: 0 }

pub fn Stamp.from_secs(s: Int) -> Stamp {
    Stamp { nanos: s * 1000000000 }
}
```

Outside the module `clock`:

```blink
import clock.{Stamp}

fn demo(s: Stamp) {
    let a = Stamp.ZERO                 // OK: a `pub` constant (§2.12.3)
    let b = Stamp.from_secs(5)         // OK: a `pub` type-scoped fn (§2.12.3)
    let c = Stamp { nanos: 5 }         // error[E1003]: the body of `Stamp` is private to `clock`
    let n = s.nanos                    // error[E1003]
    match s {
        Stamp { .. } => {}             // error[E1003]: no pattern on an opaque type
    }
}
```

**What the rule hides.** Outside the declaring module, code cannot:

- build a value with a struct literal, a spread (§2.16) or a variant;
- read or write a field;
- match a pattern on the type. This includes `T { .. }`, which names no field. Bind the value to a name, or use `_`.

Everything else works the same as for any type. Code can hold, pass, return and store a value, call trait methods on it, and use the `pub` constants and type-scoped functions of the type (§2.12.3).

**Enums.** An opaque enum hides all of its variants. Outside the declaring module, code cannot build a variant or match on one. No outside `match` on the type can exist, so no exhaustiveness question comes up.

**Where the rule applies.** The check uses the module of the source text:

- Generic code in the declaring module can use the body, wherever mono instantiates it. Generic code in another module cannot.
- A type alias does not open the type. `type Moment = Stamp` in another module is opaque there too.
- In a const expression (§2.21) outside the declaring module, `==`, `!=`, `<`, `>`, `<=` and `>=` on an opaque type are errors. At run time these operators call the type's `Eq` and `Ord` impls. Const evaluation compares the representation directly, which would read the hidden body.

**Value semantics do not change.** `opaque` changes visibility only. A value of an opaque type is copied, passed and stored like a value of any other type. An opaque type is not an `@ffi.opaque` handle (§9.1.4), which stands for a C type that has no layout on the Blink side.

**`opaque` is on the type, not on fields.** There is no per-field `pub`. A type with public fields is a plain `pub type`. A type that has an invariant to protect is a `pub opaque type`. A private type (no `pub`) needs no `opaque`: no other module can name it.

**Derived impls.** A derived impl runs in the declaring module, so it can use the body. *Note (informative):* `@derive(Debug)` on an opaque type works as on any type, and its output shows the hidden fields. To hide a field, such as a secret, write `impl Debug` by hand.

**Diagnostic.** A use of the body outside the declaring module is `PrivateItemAccess` (E1003), the same code as a use of an item that is not `pub`. The message names the type and its module, not a hidden field. The help names the public way in, such as a constant or a type-scoped function.

```
error[E1003]: the body of `Stamp` is private to module `clock`
 --> src/main.bl:5:13
  |
5 |     let c = Stamp { nanos: 5 }
  |             ^^^^^ `Stamp` is an opaque type
  |
  = help: build a `Stamp` with a `pub` constant or function of `Stamp`, such as `Stamp.from_secs`
```

`opaque` is a contextual word. It has this meaning only between `pub` and `type` (§2.23).

### 2.12.3 Type-Scoped Declarations

A module can declare a constant or a function in the scope of a type that the module declares. The name has the form `T.name`, and code reaches it as `T.name`:

```blink
pub opaque type MsgFlags {
    bits: Int
}

pub const MsgFlags.NONE = MsgFlags { bits: 0 }
pub const MsgFlags.PEEK = MsgFlags { bits: 1 }

pub type Duration {
    nanos: Int
}

pub fn Duration.ms(n: Int) -> Duration {
    Duration { nanos: n * 1000000 }
}

fn read(*, flags: MsgFlags = MsgFlags.NONE) { /* ... */ }

let d = Duration.ms(100)
```

A generic type takes its function in the same form:

```blink
pub type Stack[T] {
    items: List[T]
}

pub fn Stack.empty[T]() -> Stack[T] {
    Stack { items: [] }
}

let a: Stack[Int] = Stack.empty()
let b = Stack.empty[Str]()
```

**Constants.** `const T.NAME = <expr>` follows every rule of a plain `const` (§2.21). The right side must be a const expression. A type annotation is optional, with the same rule as a plain `const`. `T.NAME` is a const reference, so it is legal in every place that requires a const expression, such as a keyword default.

**Functions.** `fn T.name(params) -> R` is an ordinary function that has no receiver. A `self` parameter is a compile error: a method belongs to a trait (§3c.4 *No Inherent Methods*). Method syntax `x.name()` never reaches a type-scoped function. Only `T.name(...)` calls it. `T.name` with no argument list is a function value (§3.4 *A type-scoped or associated function named as a value*).

**Function names.** The name after `T.` in `fn T.name` must not start with an uppercase letter (Unicode `Lu` or `Lt`). An uppercase name after `T.` names a variant or a constant, never a function (§3.4 *Member case*), so a function with such a name could never be called. The declaration is `error[UppercaseTypeScopedFn]` (E0556). The message says why, and the help gives the lowercase name:

```blink
type Conn { fd: Int }

fn Conn.New(fd: Int) -> Conn {     // error[UppercaseTypeScopedFn]
    Conn { fd: fd }
}
```

```
error[UppercaseTypeScopedFn]: type-scoped function `New` must not start with an uppercase letter
  note: an uppercase name after `Conn.` is a variant or a constant, never a function
  help: rename the function to `new`
```

As for `LowercaseVariant` (§3.4 *Variant names*), the rename is machine-applicable only when the first character maps to exactly one lowercase character and `T` has no other `T.` member with the new name. The fix then renames the declaration and every use. The rule covers the name after `T.` only. A free function may start with an uppercase letter (§2.12.1). An associated function that a trait gives a type (§3c.4) is also reached as `T.name`, so its name in the trait follows the same rule.

**Rules for both kinds:**

- **Only the declaring module.** `T` must be a type that the same module declares. `const Other.X` or `fn Other.f()` for a type from another module is a compile error, and the message names the module that declares `Other`. The constants of a builtin type, such as `Float.INF`, belong to the prelude, which declares `Float` (§3.2 *Built-in Float Methods*).
- **Visibility.** `pub` exports the name. Without `pub`, the name is private to the module, as for any item (§2.12). An opaque type uses this to give the outside its way in.
- **Use from another module.** Import the type, then write `T.name`. The form `mod.T.name` is E1007. This holds in a pattern too (§3.5).
- **No constants on generic types for now.** `T` in `const T.NAME` must not take type parameters.
- **Functions on a generic type declare their own binders.** `fn T.name[A, B](params) -> R` puts the binders after the name, as for any generic function (§3.4 *Explicit Type Application*). The type head takes no list: `fn Stack[T].empty()` is a parse error, and its fix is `fn Stack.empty[T]()`. A call supplies the binders by inference or by a list after the name (`Stack.empty[Int]()`). The language does not check the order of the binders against the order in the type declaration.
- **One `T.` namespace.** The variants of `T`, its type-scoped constants and functions, and the associated functions that trait impls give `T` (§3c.4) all share the names after `T.`. Two of them with one name are `DuplicateModuleBinding` (E1016). The check covers the whole package, because a trait impl can live in any module of the package (§3.6). When the trait impl is in another package, the declaration site cannot see it, so the clash is an ambiguity at the use site (E0522). Name the trait's function with an impl-qualified call: `(Trait for T).name()` (§3c.4). A method that takes `self` is not in the `T.` namespace: `T.m(x)` for such a method is E0567 (§3.4 *A method called through its type name*).

**Why a top-level declaration, not a declaration in the type body.** The type body holds only the representation, fields or variants. For an opaque type, the body is the hidden part, and an API inside it would mix the two. The declaration text is also the same as the use text, so a search for `MsgFlags.NONE` finds both.

### 2.13 Declaration-Site Keyword Arguments

A function divides its positional parameters from its keyword parameters with the marker `*`. Positional params come before `*`, keyword params come after. The function author decides which params are keyword — the caller has no choice. Principle 2 preserved.

#### Syntax

```blink
// Positional only (simple fns, 1-2 params) — no change
fn add(a: Int, b: Int) -> Int { a + b }
add(1, 2)

// Mixed: positional before *, keyword after *
fn transfer(amount: Int, *, from: Account, to: Account) -> Result[Transaction, BankError] {
    // ...
}
transfer(300, from: alice, to: bob)

// All keyword (config-heavy)
fn start_server(*, host: Str = "0.0.0.0", port: Port = 8080, debug: Bool = false) ! Net {
    // ...
}
start_server(port: 3000)

// Keyword args are order-independent at call site
transfer(300, to: bob, from: alice)  // valid, binds the same way; `bob` is evaluated before `alice`
```

**Grammar of the marker.** The marker is one item of the parameter list: a bare `*`, with a comma after it as for any other item. A newline after the marker is allowed, so a long signature can put the marker on its own line. A parameter list has at most one marker. At least one keyword parameter must follow the marker: `fn f(a: Int, *)` is a parse error. `--` is not a marker (§2.19 *`--` is a reserved token*).

```blink
fn connect(
    url: Str,
    *,
    timeout_ms: Int = 5000,
    retries: Int = 3
) ! Net {
    // ...
}
```

#### Rules

- Params before `*` are **positional**: order matters, no labels at call site
- Params after `*` are **keyword-required**: labels required, order-independent at call site. Arguments evaluate in written order, not declaration order, and bind to their parameters after all of them are evaluated (§2.22)
- Default values only allowed on keyword params (after `*`)
- Default values must be const expressions (see [2.21](#221-const-declarations)), with one exception: a bare foreign constant (§9.1, *`@ffi let` — Foreign Constants*). A default is filled only at a call, and a call is never a const expression, so no const context can read a keyword default. The compiler needs no value for the name, because the target's C compiler sets it. Only the bare name is allowed: `sig: Int = SIGTERM` is legal, `sig: Int = SIGTERM + 1` is `NonConstExpr`. A struct field default has no such exception (§2.14)
- Labels are **call-site sugar** — the function type is `fn(Int, Account, Account)` regardless of `*`. Closures, higher-order functions, and the function type of a trait impl method are unaffected. An impl repeats its trait method's marker and keyword names (§3.6). See [3.3](#33-type-inference).
- A default does not change the function type either: the type has full arity. A direct call fills each omitted keyword parameter with its const default after all written arguments evaluate, and a fn value takes every argument. Each fill builds a new value: a call that omits a `List` parameter with default `[]` gets a new empty list
- **A default fits every instance.** The compiler checks a default once, at its declaration, against the declared parameter type. Each type parameter of the function stays abstract in that check, so a default is legal only if it has the declared type for every choice of the type parameters. An omitted argument adds no constraint to inference: a type parameter comes from the written arguments, from the expected type, or from an explicit `[...]` (§3.4 *Explicit Type Application*). A default never supplies a type parameter (§3 *No erasure*). A call that leaves a type parameter with no source is `error[CannotInferType]` (E0301) at the call (§3.4 *Under-Determined Types*). A default that does not fit is `TypeError` (E0300), reported at the default and never at a call
- The formatter never reorders arguments, struct-literal fields or list elements. Their written order is their evaluation order (§2.22), so a reorder would change what the program does

```blink
fn h[T](*, x: T = 3) -> T { x }                       // error: `3` is Int, and `x` is `T` for every `T`
fn g[T](*, x: Option[T] = None) -> Option[T] { x }    // ok: `None` has type `Option[T]` for every `T`
fn k[T](*, xs: List[T] = []) -> Int { xs.len() }      // ok: `[]` has type `List[T]` for every `T`

fn h2[T](a: T, *, b: Option[T] = None) -> T { b ?? a }

fn stop(c: Child, *, sig: Int = SIGTERM) -> Result[(), ProcessError] ! Process {   // ok: a bare foreign constant
    process.signal(c, sig)
}
fn bad(*, sig: Int = SIGTERM + 1) {}    // error[NonConstExpr]: only the bare name is allowed in a keyword default

fn main() {
    let a = h2(1)               // `T` is Int from `a`; `b` fills with `None`
    let n: Option[Int] = g()    // `T` is Int from the expected type
    let m = k[Str]()            // `T` is written at the call
    g()                         // error[CannotInferType]: nothing fixes `T`; write `g[Int]()`
}
```

A `Box[T]` default fits only when each field that mentions `T` takes a value that fits every `T`: for `type Box[T] { v: Option[T] }`, `Box { v: None }` fits and `Box { v: Some(3) }` does not. A parameter of a fn type can default to a fn name (§2.21 *Fn Names*): `fn retry(*, on_fail: fn(Str) ! IO = log_line)`.

**Both rules are enforced by `blink check`.** A label written on a positional parameter is rejected, and a keyword parameter supplied without its label is rejected. Neither rule is a style preference, and neither is left to the formatter. The marker exists to make the swap in `transfer(300, bob, alice)` impossible; a rule the checker does not enforce makes nothing impossible, and a normative sentence the compiler does not hold up teaches a calling discipline that does not exist.

**Where a label resolves.** A call-site label resolves in the callee's **keyword-parameter namespace** — the parameters declared after `*`, and nothing else. This rule governs calls to functions and to methods. A label in a variant-payload application or a struct literal names a **field**, not a parameter, and is outside this rule; the rule governing those labels is stated separately. One part of the ordering rule reaches a variant payload: a positional argument after a label there is `PositionalAfterKeyword` (E0527), as in a call (§3.4 *Variant Construction*).

**Extent of enforcement.** The rule is stated for every call against a declared `fn` signature, **method calls included**. A rule that held for `f(x: 1)` and not for `b.f(x: 1)` would select two behaviours by the receiver's spelling.

#### Call-Site Diagnostics

Five codes divide the call-site label rules. Each names a distinct mistake, and each has a distinct repair — which is why they are five codes and not one (§3.1 *Diagnostic Discipline*: diagnostics converge on a code when they converge on a repair).

| Code | Fires when | First repair |
|------|-----------|--------------|
| `MissingKeywordArg` (E0510) | A keyword parameter received no argument at all | Supply the argument, labelled |
| `UnlabeledKeywordArg` (E0529) | A keyword parameter received its argument **positionally** | Label the argument already written |
| `InvalidKeywordArg` (E0511) | A label names no keyword parameter of the callee | Correct the label to one the signature declares |
| `PositionalAfterKeyword` (E0527) | A positional argument follows a labelled one in a call, a variant paren payload included (§3.4) | Move it before the first label |
| `DuplicateKeywordArg` (E0528) | The same label appears twice in one call | Delete the repeated argument |

```blink
fn transfer(amount: Int, *, from: Account, to: Account) -> Int { amount }

// intentional-error examples -- each line is rejected, under the code named
transfer(300, alice, bob)                       // error[UnlabeledKeywordArg]: `from` and `to` are
                                                //   keyword parameters
                                                // help: label each argument with the parameter
                                                //   it is for: `from:`, `to:`

transfer(300, frm: alice, to: bob)              // error[InvalidKeywordArg]: `frm` names no keyword
                                                //   parameter of `transfer`
                                                // help: the keyword parameters are `from` and `to`

transfer(300, from: alice, bob)                 // error[PositionalAfterKeyword]

transfer(300, from: alice, from: bob)           // error[DuplicateKeywordArg]

transfer(amount: 300, from: alice, to: bob)     // error[InvalidKeywordArg]: `amount` is positional
                                                //   help: pass it without a label
```

`UnlabeledKeywordArg` and `MissingKeywordArg` fire on opposite conditions and must not be confused: the first means *the value is present and unlabelled*, the second means *the value is absent*. `MissingKeywordArg`'s repair inserts an argument; `UnlabeledKeywordArg`'s repair annotates one that is already written.

**`UnlabeledKeywordArg` has no machine-applicable fix.** Its help names the keyword parameters and does not assign a label to each written argument. A fix that labelled the arguments in declaration order would write `from: bob, to: alice` for the call `transfer(300, bob, alice)`: it would turn the swap this section exists to stop into code that compiles. Only the author knows which value is for which parameter.

**Predicted mistakes give one error.** Each mistake that a writer who knows another language is likely to make in a keyword signature or call — such as `name = value` in place of `name: value`, a `*args` or `**kw` parameter, or a second `*` — gives one error, with no follow-on errors from that construct. The error carries a machine-applicable fix only where the author already wrote the label, as in `name = value`.

**Panel votes.** Original panel (5 seats): `--` separator won 3-1-1 (3 for `--`, 1 for `;`, 1 for `*`); labels as call-site sugar, **5-0**. Re-audit (6 seats): `*` replaces `--`, **6-0**; `--` in a parameter list is an error at once with a fix to `*,`, **6-0** after 4-2 in round 1. See [DECISIONS.md](../DECISIONS.md) and [the re-audit rationale](../decisions/keyword-marker-reaudit.md).

#### Why `*`

The re-audit rule is: match the forms that models already know, unless the other form prevents a bug class. The bug class here is a swap of same-typed arguments. The declaration-site rule and its two enforced checks prevent it; the spelling of the marker does not. `--` prevented nothing that `*` does not, and models do not write `--` without being told. `*` is the Python form, so models already write it.

The marker does not read as multiplication. It stands where a parameter name would, and `*` has no prefix meaning in Blink: there is no unary deref and there are no variadic parameters. A `*` inside a default, as in `width: Int = 2 * 3`, is multiplication as usual; the marker never follows `=`. `;` stays rejected, because Blink rejected semicolons as statement terminators, and a `;` in a parameter list would teach models statement-terminator patterns.

The original panel chose `--` (see [the original rationale](../decisions/keyword-arguments-defaults.md)). `--` is now a reserved token with no meaning, and in a parameter list its error carries a machine-applicable edit to `*,` (§2.19).

#### Why Declaration-Site Control

If the *caller* decides whether to use labels (Python/Kotlin-style optional naming), every call site becomes a style decision: name or don't? This violates Principle 2. With declaration-site control, the function signature determines everything. The AI never chooses between two forms — it reads the signature and generates the one correct form.

#### The Problem This Solves

Positional-only args are safe for 1-2 parameters. At 3+ parameters of the same type, they become error-prone:

```blink
// Without keyword args — which is from, which is to?
transfer(300, alice, bob)   // correct
transfer(300, bob, alice)   // compiles, wrong, silent bug

// With keyword args — swap is impossible
transfer(300, from: alice, to: bob)   // correct
transfer(300, from: bob, to: alice)   // still explicit, reviewer sees intent
```

Models and people both swap same-typed positional arguments. Keyword labels stop this class of bug at the call site.

**Limit of the guard.** The guard covers direct calls and method calls on a concrete receiver. A fn value carries no labels: after `let g = transfer`, the call `g(300, bob, alice)` type-checks. A call through a trait bound reads the trait method's declaration (§3.6 *Keyword Parameters in Impls*).

### 2.14 Struct Field Defaults

Struct fields can declare default values. When constructing a struct, fields with defaults may be omitted — the default is used.

```blink
type ServerConfig {
    host: Str = "0.0.0.0"
    port: Port = 8080
    debug: Bool = false
    max_connections: Int = 100
}

// Only specify what differs from defaults
let config = ServerConfig { port: 3000, debug: true }
// host defaults to "0.0.0.0", max_connections defaults to 100
```

#### Rules

- Default values must be const expressions (see [2.21](#221-const-declarations)). A foreign constant (§9.1, *`@ffi let` — Foreign Constants*) is not one, and a field default may not name it, even as a bare name. A `const` struct literal that omits a field takes the field default (§2.21), so a field default must stay a const expression. A keyword default may name a foreign constant (§2.13)
- A field default on a generic type follows the rule of §2.13 *A default fits every instance*, with the type's own type parameters abstract. A default whose type nests a type parameter, such as `Option[T]`, follows it too: `type Box[T] { x: T = 3 }` is the same error, and `x: Option[T] = None` fits
- Each construction that omits a field with a default builds a new value for that field
- Fields without defaults are always required at construction
- An omitted field takes its default value
- A derived `from_json` also takes the default when the object has no entry for the field. An entry with `null` is not absent, so it does not take the default (§3.6.2 *Missing and Extra Keys*)
- Struct field defaults do not interact with the type system: `ServerConfig` is the same type regardless of which fields were explicitly provided

```blink
type KillOpts { sig: Int = SIGTERM }    // error[NonConstExpr]: a field default must be const, because `const X = KillOpts {}` fills it.
                                        //   `SIGTERM` is a foreign constant (the target's C headers set it).
                                        // help: use a keyword default on a constructor fn: `fn kill_opts(*, sig: Int = SIGTERM) -> KillOpts`, or make the field `Option[Int]`

fn kill_opts(*, sig: Int = SIGTERM) -> KillOpts { KillOpts { sig: sig } }    // ok

type Order { id: Int = next_id() }    // error[NonConstExpr]: the default for field `id` is not a compile-time constant:
                                      //   a field default must be const, because `const X = Order {}` fills it
                                      // help: compute the value in a constructor fn: `fn order() -> Order { Order { id: ... } }`, or make the field `Option[Int]`

fn order() -> Order { Order { id: next_id() } }    // ok
```

#### Checking a Literal's Fields

These rules apply to each literal that names fields:

- a struct literal `T { ... }`, with or without `..source` (§2.16);
- a variant brace literal (§3.4);
- a variant paren payload that writes a label (§3.4);
- the construction shorthand `{ ... }` (§2.15).

In each literal, the labels form a set. `blink check` reports three faults:

| Fault | Diagnostic | Where it points |
|-------|------------|-----------------|
| A label names a field that the type does not declare | `NoSuchField` (E0525) | the label |
| A label appears twice, or a label names a field that a positional argument of a variant payload filled | `DuplicateField` (E0316) | the second label, with a `note:` at the first label or at the argument that filled the field |
| A field without a default has no label, and there is no `..source` | `MissingField` (E0315) | the type or variant name; for the shorthand, its opening `{` |

In a variant paren payload, argument *i* written by position fills field *i* before these checks run (§3.4).

`MissingField` fires once per literal. It lists every missing field, with its type, in declaration order. A variant field has no default (§3.4), so a variant literal must label every field of its variant.

```blink
type Point {
    x: Float
    y: Float
}

let a = Point { x: 1.0 }
let b = Point { x: 1.0, y: 2.0, z: 3.0 }
let c = Point { x: 1.0, x: 3.0, y: 2.0 }
```

```
error[MissingField]: `Point` literal is missing field `y` (Float)
  help: add `y: ` and a value
error[NoSuchField]: `Point` has no field `z`
  help: `Point` declares: x (given), y (given)
error[DuplicateField]: field `x` is given twice
  note: first given here
  help: remove one of the two
```

**Copy-update.** With `..source`, a field that has no label takes its value from the source, so `MissingField` never fires. A label beside `..source` shadows the source field; it is not a duplicate. The same label written twice is still `DuplicateField`: `T { x: 1, x: 2, ..src }` is an error.

**Help lines.**

- `NoSuchField`: the candidates are the declared fields that the literal does not already label. The nearest-name rule of the Error Catalog (*Conventions*) picks at most one. With a suggestion, the `help:` line names it, and the rename is machine-applicable. Without one, the `help:` line lists the declared fields and marks those the literal already gives.
- `MissingField`: the `help:` line says to add each missing field with a value. It has no machine-applicable fix: a tool cannot choose the value, and an inserted `todo()` would turn a `blink check` error into a panic each time the literal runs.
- `DuplicateField`: the `help:` line says to remove one of the two. It has no machine-applicable fix, because each field expression is evaluated, and the tool cannot choose which to keep.
- A second repair that edits the declaration — "or add the field to `T`" on `NoSuchField`, "or give `y` a default in `T`" on a struct's `MissingField` — is offered only when `T` is declared in the root package (§10.5 *Project root discovery*; §3.1 rule 1). For a `T` in a dependency, only the first repair shows.

**Convergence (§3.1 rule 3).** When the unique suggestion for an unknown label is a missing field, that field leaves the `MissingField` list. If the list is then empty, `MissingField` does not fire. The typo `Point { x: 1.0, yy: 2.0 }` thus gives one `NoSuchField` with the help `y`, and the one rename clears it.

**Order.** Within one literal, the compiler reports every `DuplicateField`, then every `NoSuchField`, then `MissingField`. Inside each kind, reports come in source order. Convergence comes from the suppression above, not from this order; the order makes output the same on each run.

**Shorthand.** A diagnostic on a §2.15 shorthand literal names the inferred type and the parameter, because neither appears at the call site:

```
error[NoSuchField]: `ServerConfig` literal (argument `config` of `start_server`) has no field `prot`
  help: did you mean `port`?
```

#### Why Struct Defaults, Not Function Param Defaults

Function parameter defaults interact with closures (does `fn(Int) -> Int` match a function with a defaulted second param?), higher-order functions, and partial application. Struct field defaults are simpler — a struct is always fully constructed before a function sees it. The complexity stays at the construction site, not in the type system.

Struct defaults also serve as the primary **API evolution mechanism**: adding a new field with a default is always backwards-compatible. Existing construction sites continue to compile unchanged.

### 2.15 Struct Construction Shorthand

When a function takes a single struct argument, the type name can be omitted at the call site. The compiler infers it from the parameter type.

```blink
fn start_server(config: ServerConfig) ! Net {
    // ...
}

// Full form (always valid)
start_server(ServerConfig { port: 3000 })

// Shorthand — compiler infers ServerConfig from parameter type
start_server({ port: 3000 })
```

This reduces boilerplate for config-struct patterns without introducing a new calling convention. The function still takes exactly one positional argument — a struct. The shorthand is purely syntactic sugar at the call site.

The shorthand applies only when:
- The function has exactly one parameter at the relevant position
- That parameter's type is a struct (product type)
- The call site uses `{ field: value }` syntax without a type name

When the type is ambiguous (e.g., the parameter is a trait object or generic), the full form is required.

A shorthand literal follows the same field rules as the full form (§2.14 *Checking a Literal's Fields*). Its diagnostics name the inferred type and the parameter.

### 2.16 Spread / Rest Operator (`..`)

`..` is Blink's spread/rest operator. It means "the elements I didn't name" — in patterns it ignores them, in construction it copies them from a source.

#### v1 Contexts

| Context | Syntax | Meaning |
|---------|--------|---------|
| Struct pattern rest | `User { name, .. }` | Ignore remaining fields |
| List pattern rest | `[first, ..]` | Match remaining elements |
| Struct copy-update | `Account { balance: new_val, ..acct }` | Copy remaining fields from source |
| List literal spread | `[..list1, extra, ..list2]` | Expand elements into list |
| Range (infix) | `0..100`, `1..=100` | Exclusive/inclusive range (§2.10 *Ranges*, §2.19 *Range Operands*) |

Pattern rest and construction spread are duals: patterns discard "the rest," construction copies "the rest" from a source.

A `..` with an expression before it is a range. A prefix `..` is never a range: it is spread or rest only, in the positions of the table. Blink has no open-ended range (`a..`, `..b`, `..`).

#### Struct Copy-Update

When constructing a struct, `..source` at the end of the field list copies all unspecified fields from an existing value of the same type:

```blink
let updated = Account { balance: acct.balance + amount, ..acct }

// Multiple overrides — only changed fields are listed
let patched = Node { kind: NodeKind.Call, args: new_args, ..node }

// Works in any expression position
fn deposit(acct: Account, amount: Int) -> Account {
    Account { balance: acct.balance + amount, ..acct }
}
```

This is purely syntactic sugar. The compiler desugars `T { f1: e1, ..src }` to `T { f1: e1, f2: src.f2, f3: src.f3, ... }` at typecheck time.

**Rules:**

- The source must be the **same nominal type** as the struct being constructed. Cross-type spread is not supported (Blink uses nominal typing).
- `..source` must appear **last** in the field list. This is a hard parse rule — `{ ..src, field: val }` is a parse error.
- At most **one** `..source` per literal. Multiple spread sources are not supported.
- Explicitly provided fields **shadow** same-named fields from the source. A label written twice is still `DuplicateField` (E0316), with or without `..source` (§2.14 *Checking a Literal's Fields*).
- Source field values take precedence over field defaults (§2.14) for non-explicit fields.
- Copy-update applies to struct literals only. A variant brace literal with `..source` is `VariantSpread` (E0317); see §3.4 *Variant Construction*.

Copy-update composes with the construction shorthand (§2.15):

```blink
fn reconfigure(config: ServerConfig) -> ServerConfig {
    { debug: true, ..config }
}
```

#### List Literal Spread

Inside a list literal, `..expr` expands all elements from the source list:

```blink
let copy = [..original]
let combined = [..list1, ..list2, ..list3]
let prepended = [first_item, ..rest]
let interleaved = [..heads, separator, ..tails]
```

**Rules:**

- The spread source must be a `List[T]` with the same element type as the list being constructed. Type mismatches are compile errors. Only an effect row may differ: each element of the source must fit the new element type on its own, as a plain element does (§4.15.5, *A builder returns a new value*):

```blink pending
fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn main() {
    let calm = [quiet]
    let all: List[fn() -> () ! IO.Print] = [..calm, loud]   // OK: `quiet` fits, and `calm` does not change
    let xs = [1, 2]
    let ys: List[Float] = [..xs]                            // error[TypeError]: a spread converts nothing
}
```

- **Multiple** `..source` spreads are allowed per literal (unlike struct copy-update which allows only one).
- Spreads can appear at **any position** (unlike struct `..source` which must be last) — lists are ordered sequences with no key conflicts.
- Spreads evaluate **left-to-right** and produce a new list (eager copy, not lazy view). `[..a, ..a]` copies `a` twice. Spreads and plain elements evaluate together in written order (§2.22).
- Runtime cost: O(n) per spread source — same as any eager list construction.
- Two lists of the same type, effect rows included, and nothing else join with `a.append(b)`, not `[..a, ..b]` (§3.2.2 *Concatenation*; warning `BareSpreadConcat`, W0709).

**Panel vote: 5-0** for including list spread in v1. The pattern/construction duality (`[first, ..]` deconstructs, `[..list, extra]` constructs) and absence of `.clone()` on lists made this essential. See [DECISIONS.md](../DECISIONS.md).

#### Future Contexts

`..` is a general concept. Future versions may extend it to additional contexts (e.g., tuple spread). Each new context requires its own panel deliberation — the shared sigil is a surface-syntax decision, not a guarantee of uniform semantics across all contexts.

**v1 explicitly does not support:** tuple spread, function call spread. Using `..` in those positions is a parse error.

#### Panel Votes

- **Spread/rest as unified concept**: 5-0. See [DECISIONS.md](../DECISIONS.md).
- **`..` as rest sigil in patterns** (unifying struct `..` and list `..`, dropping `...`): 4-1 (PLT dissented for `*`).
- **`..source` for struct copy-update**: 4-1 (AI/ML dissented for `copy` keyword).
- **List literal spread in v1**: 5-0.

### 2.17 Annotations

Annotations use the `@` prefix and are **compiler-checked** — they are not comments, not decorators, not optional metadata. They participate in type checking, verification, and optimization.

The complete, normative list of annotations is the table in §11.1. A name not in that table is an error (`UnknownAnnotation`). The removed names `@effects` and `@module` have their own diagnostics (§11.1 *Rules for Every Annotation*). This section introduces the most common ones:

| Annotation | Purpose |
|------------|---------|
| `@requires(expr)` | Precondition. Must hold when function is called. |
| `@ensures(expr)` | Postcondition. Must hold when function returns. |
| `@where(expr)` | Type-level constraint on generics or refinements. |
| `@perf(constraint)` | Performance contract. Checked by `blink bench`. |
| `@capabilities(list)` | Required runtime capabilities (permissions). |

#### `@requires` and `@ensures` — Contracts

Preconditions and postconditions form verifiable contracts on function behavior. The compiler attempts static proof via SMT solver. Three outcomes: proven (no runtime check), disproven (compile error with counterexample), or unknown (runtime assertion inserted, warning emitted).

```blink
@requires(list.len() > 0)
@ensures(result <= list.len() - 1)
fn binary_search[T: Ord](list: List[T], target: T) -> Int? {
    // ...
}
```

The `@ensures` clause can reference `result` (the return value) and any parameter. Contract violations produce structured diagnostics the AI can act on directly.

#### `@where` — Type Constraints

Constrains generic parameters or refines types beyond what trait bounds express.

```blink
@where(N > 0)
fn chunks[T](list: List[T], n: Int) -> List[List[T]] {
    // compiler knows n > 0 — no division-by-zero possible
}
```

#### `@perf` — Performance Contracts

Declares performance expectations checked by the benchmark runner.

```blink
@perf(p99 < 200ms)
@perf(memory < 50mb)
pub fn process_batch(items: List[Item]) -> Summary ! DB, IO {
    // ...
}
```

`blink bench --check-contracts` runs benchmarks and fails if any `@perf` constraint is violated. This integrates into CI — performance regressions are caught the same way type errors are.

#### `@capabilities` — Runtime Permissions

Declares what system capabilities a function (or module) requires. The compiler verifies that callers have the necessary capabilities.

```blink
@capabilities(net, fs.read)
pub fn download_file(url: Str, dest: Str) -> Result[(), IOError] ! IO, Net {
    // ...
}
```

This enables sandboxing and least-privilege enforcement at the language level. A module declared with `@capabilities(net)` cannot perform filesystem operations, even if it has `! IO` in scope.

#### Annotation Placement

Annotations attach to the item immediately following them. Multiple annotations stack.

```blink
@capabilities(db, crypto)
@requires(email.len() > 0)
@ensures(result.is_ok() => result.unwrap().token.is_valid())
@perf(p99 < 200ms)
pub fn login(email: Str, pwd: Str) -> Result[Session, AuthError] ! DB, Crypto {
    // ...
}
```

The canonical ordering enforced by `blink fmt` is: `@capabilities` first (permissions), then `@requires`/`@ensures` (contracts), then `@where` (type constraints), then `@perf` (performance). See §11.1 for the complete ordering across all annotations.

### 2.18 Scoped Resources (`with...as`)

The `with...as` construct binds a scoped value, such as a `Closeable` value, to a name and guarantees cleanup when the block exits — whether by normal completion, `?` early return, or any other exit path.

```blink
// Single resource
with fs.open("data.txt")? as file {
    let data = fs.read(file)?
    transform(data)
}

// Multiple resources — LIFO cleanup order
with fs.open("in.txt")? as src, fs.create("out.txt")? as dst {
    let data = fs.read(src)?
    fs.write(dst, data)?
}
```

`with...as` is an expression. The block's value is its last expression, same as any other block.

```blink
let data = with fs.open("cache.dat")? as f {
    fs.read(f)?
}
```

#### Disambiguation with effect handlers

The `with` keyword serves two roles. The compiler tells them apart by the type of the item, not by `as`:

| Item type | Meaning |
|-----------|---------|
| `Handler[E]` or `Handler[E ! R]` | Effect handler: install it for the body (§4.7.1, *The clause row*) |
| A scoped value (`Scoped`, which includes every `Closeable` type) | Enter the value, run the body, exit the value (§4.7) |

`as name` only binds a name. It never changes what the item does. Without `as`, the compiler discards the bound value. The full rules are in §4.7.

Both roles compose in the same `with` statement via comma:

```blink
with mock_db(fixtures), fs.open("data.txt")? as f {
    let data = fs.read(f)?
    process(data)
}
```

Here `mock_db(fixtures)` is an effect handler and `f` is a scoped `Closeable` resource.

#### Rules

- The `?` in `with expr? as name` propagates BEFORE the scope — if acquisition fails, no cleanup needed
- `Closeable` bindings cannot escape the `with` block (compile error E0601)
- `Closeable` bindings cannot be stored in fields or collections within the block (compile error E0602)
- Multiple resources clean up in LIFO order (reverse declaration order)
- Partial acquisition: if `expr2` fails via `?`, only resources from earlier bindings are cleaned up
- The name after `as` is a plain name, never `mut`. Cleanup runs `close()` on the value that `with` acquired, and an assignment to the name would make it close a different value. `with expr as mut f` is `error[E0613] MutOnPattern`; the help says to remove `mut`. A method that writes to a file or a socket takes plain `self` (§3.6 *What `mut self` covers*), so the name needs no `mut` for such calls

---

### 2.19 Operator Precedence & Semantics

#### Precedence Table

From lowest to highest binding:

| Precedence | Operators | Associativity | Category |
|:----------:|-----------|:-------------:|----------|
| 1 (lowest) | `??` | right | coalesce |
| 2 | `\|\|` | left | logical or (short-circuit) |
| 3 | `&&` | left | logical and (short-circuit) |
| 4 | `==` `!=` | left | equality |
| 5 | `<` `>` `<=` `>=` | left | comparison |
| 6 | `..` `..=` | none | range (see *Range Operands*) |
| 7 | `+` `-` `*` `/` `%` `<<` `>>` `&` `^` `\|` | left | integer operator groups (see below) |
| 8 | `-` `!` `~` | right | unary prefix |
| 9 | `?` | left | postfix unwrap |
| 10 (highest) | `.` `()` | left | member access, call |

**Non-chaining comparisons.** `a < b < c` is a compile error. The compiler suggests `a < b && b < c`. Chained comparisons introduce context-sensitive operator semantics that contradict Blink's unambiguous-parsing priority. (Vote: 4-1)

**`--` is a reserved token.** The lexer reads `--` as one token, and no rule of the grammar accepts it. Blink has no decrement operator. The token stays reserved so that a mistake carried over from another language gets an error that names it, not a parse of some other meaning:

- In a parameter list, `--` is the keyword marker of an earlier Blink version. It is a parse error, and the error carries a machine-applicable edit that replaces `--` with `*,` (§2.13). The parser recovers at the marker, so the rest of the signature is checked and `blink fix` can apply the edit. The edit stays as long as `--` stays reserved.
- As a prefix, `--x` is an error. Its help says that Blink has no decrement, and to write `x -= 1`.
- As an infix, `a--b` is an error. Its help says to write `a - -b`.

The last two have help only, with no machine-applicable fix: the compiler cannot know which of the two meanings the author wanted. (Vote: 6-0)

**Blink has no pipe operator.** A call, a method chain, or one `let` for each step writes the same program. `|>` is a reserved token, for the same reason as `--`: the lexer reads it, no rule of the grammar accepts it, and the error names it.

```blink
fn dbl(x: Int) -> Int { x * 2 }
fn add(a: Int, b: Int) -> Int { a + b }

fn main() {
    let a = dbl(3)
    io.println("{add(a, 4)}")       // 10

    let b = 3 |> dbl()              // error[UnexpectedToken]: Blink has no pipe operator `|>`
                                    //   help: call the function: `dbl(3)`
    let c = 3 |> add(4)             // error[UnexpectedToken]: Blink has no pipe operator `|>`
                                    //   help: pass the value as an argument, or use one `let` for each step
    let d = 3 |> dbl() |> add(4)    // error[UnexpectedToken], one time for the whole chain
                                    //   help: use one `let` for each step
}
```

- One mistake gives one error. The compiler reports nothing about the count of arguments in `dbl()` above, and a chain of pipes gives one error, at its first `|>`.
- The help writes out the call only when the right side is a name or a call of a name with no arguments. `3 |> add(4)` is `add(3, 4)` to a reader from Elixir and `add(4)(3)` to a reader from F#, so the help does not choose one.
- There is help only, with no machine-applicable fix. When the types of the two readings agree, a wrong edit compiles and gives a wrong value.

(Votes: no pipe operator 6-0; `UnexpectedToken` and not a new code 6-0; no machine-applicable fix 6-0)

#### Integer Operator Groups

Level 7 is a partial order, not one level. It holds five groups:

| Group | Operators | Inside the group |
|-------|-----------|------------------|
| arithmetic | `+` `-` `*` `/` `%` | `*` `/` `%` bind tighter than `+` `-`; each chains left |
| shift | `<<` `>>` | chains left |
| bitwise and | `&` | chains left |
| bitwise xor | `^` | chains left |
| bitwise or | `\|` | chains left |

Each group binds tighter than the range, comparison and equality operators (levels 4 to 6), and looser than unary prefix (level 8). The five groups have no order among them. An operand of an operator in one group cannot be a bare operator expression of a different group. Write parentheses. If you do not, the compiler gives the parse error `MixedOperatorPrecedence` (E1127):

```blink
fn pack(hi: U32, lo: U32) -> U32 {
    (hi << 16) | lo                // OK: parentheses group the shift
}

let a = x << 1 >> 2                // OK: (x << 1) >> 2, one group
let b = x | y | z                  // OK: one group
let c = a + b * w                  // OK: one group, * binds tighter
let m = ~x & y                     // OK: unary binds tighter, (~x) & y

let e = x << n + 1                 // error[MixedOperatorPrecedence]: `<<` and `+`
let f = v << 24 | v << 16          // error[MixedOperatorPrecedence]: `|` and `<<`
let g = x | y & 3                  // error[MixedOperatorPrecedence]: `|` and `&`
let k = h * 31 ^ x                 // error[MixedOperatorPrecedence]: `^` and `*`
```

The `help:` line of `MixedOperatorPrecedence` shows both groupings, for example `(x << n) + 1` and `x << (n + 1)`. The language server offers both as rewrites. Neither rewrite is machine-applicable, because the compiler cannot know which one the author meant.

An expression of any group can be a bare operand of a comparison or equality operator:

```blink
let low_clear = flags & 0x0F == 0  // (flags & 0x0F) == 0
let fits = x << 1 < limit          // (x << 1) < limit
let same = a + b == c              // (a + b) == c
```

`blink fmt` (§8.8) prints parentheses around a bitwise or shift operand of a comparison, equality or range operator. It adds none around an arithmetic operand. Thus `flags & 0x0F == 0` and `(flags & 0x0F) == 0` both format to `(flags & 0x0F) == 0`, and `0..n | 1` formats to `0..(n | 1)`. One more case follows from *Range Operands* below: `blink fmt` prints parentheses around a range that is an operand of a comparison or equality operator.

**Why a partial order.** Languages do not agree on these levels. C and Rust put shifts below `+`. Go puts `<<` and `&` on the level of `*`, so `a & b << c` is `(a & b) << c` in Go and `a & (b << c)` in C and Rust. All operands are integers, so a reader who expects the wrong order gets a wrong value and no error. A parse error removes each mix where two languages give different values. The comparison edge stays ordered because the other grouping never type-checks: in `flags & 0x0F == 0`, the C grouping `flags & (0x0F == 0)` applies `&` to a `Bool`. The range edges follow the same test: in `x == 0..3`, the other grouping `(x == 0)..3` needs a `Bool` bound, and `Bool` is not `Ord`; in `0..n | 1`, the grouping `(0..n) | 1` applies `|` to a `Range`. So the range row is ordered against comparison and the integer groups, and these mixes are no parse error. (Votes: shift with arithmetic 6-0; two bitwise operators 6-0; bitwise with arithmetic 6-0; shift with bitwise 6-0 R2, was 4-2; bitwise above comparison 6-0 R2, was 3-2-1; shift as a bare comparison operand 5-1; formatter parentheses 5-1; diagnostic 5-1; unary `~` 6-0; range row 6-0; range operand of a comparison or equality 5-1; formatter parentheses for a range operand 6-0 after a second round.)

#### Range Operands

`..` and `..=` sit in level 6, between comparison and the integer operator groups. They have no associativity. Each operand is any expression at level 7 or higher: a name, a call, a field, a parenthesized expression, a unary expression, a `?` expression, or an arithmetic, shift or bitwise expression. Because the integer groups bind tighter, a bare arithmetic bound needs no parentheses:

```blink
for i in 0..n + 1 { }            // 0..(n + 1), not (0..n) + 1
for i in 0..xs.len() { }         // 0..(xs.len()), not (0..xs).len()
for i in xs.len()..4 { }         // the start is a call
let a = -2..3                    // (-2)..3: unary binds tighter
let b = (lo)..3                  // the parentheses are redundant; fmt prints lo..3
let c = 0..n | 1                 // 0..(n | 1); fmt prints 0..(n | 1)
let d = 0..(lim ?? 5)            // `??` is looser than `..`, so this needs parentheses
let r = rand.int(lo..hi)         // lo and hi are names: a start need not be a literal
```

**One range, no chain.** The operator has no associativity. A bound that is itself a bare range is the parse error `ChainedRange` (E1141). It has no machine-applicable fix, because the compiler cannot know which bounds the author meant:

```blink
let p = 0..1..2          // error[ChainedRange]
let q = 0..=1..2         // error[ChainedRange]
let s = (0..1)..2        // parses: a parenthesized range is a primary operand
                         // error[TypeError]: the bounds are a Range[Int] and an Int
```

**Looser operators take a whole range as one operand.** `??`, `||` and `&&` bind looser than `..`, so each takes the range as one operand:

```blink fragment
let u = opt ?? 0..n              // opt ?? (0..n)
```

This is a type error when `opt` is an `Int?` and the author meant `(opt ?? 0)..n`. The help line says so: "did you mean `(opt ?? 0)..n`?". `||` and `&&` need `Bool` operands, so a range there is a type error.

**A range next to a comparison or equality operator.** The row groups it: `..` binds tighter than `==` `!=` `<` `>` `<=` `>=`, and a bare range is a legal operand of each. There is no parse error for it. The other grouping never type-checks (`Bool` is not `Ord`), so no program gets a different value (*Why a partial order*, above).

```blink
fn main() {
    let x = 2
    let r = 0..3
    let ok = r == 0..3     // r == (0..3): both sides are a Range[Int]; fmt prints r == (0..3)
    let bad = x == 0..3    // error[TypeError]: an Int is compared with a Range[Int]
}
```

The `TypeError` for the `bad` line has a required help line. The line is keyed on the syntax of the operand, a bare range next to a comparison or equality operator, and not on the type mismatch. It reads: "to test that `x` is in the range, write `x >= 0 && x < 3`".

**What `blink fmt` prints.** The output comes from the precedence table, as for every operator. It keeps a parenthesis that changes the parse and drops one that does not:

```blink
for i in 0..(n + 1) { }          // fmt prints: for i in 0..n + 1 { }
let b = (lo)..3                  // fmt prints: let b = lo..3
let c = 0..n | 1                 // fmt prints: let c = 0..(n | 1)
let d = 0..(lim ?? 5)            // kept: the parentheses change the parse
let e = (0..n).into_iter()       // kept: the parentheses change the parse
let f = r == 0..3                // fmt prints: let f = r == (0..3)
```

One rule gives the first four lines: a bitwise or shift operand of a comparison, equality or range operator gets parentheses, and an arithmetic operand gets none. The last line is the range case of the same idea: a range that is an operand of a comparison or equality operator gets parentheses.

#### Operator Desugaring

All operators either desugar to trait method calls or are language primitives.

**Arithmetic** — `+`, `-`, `*`, `/`, `%`, and unary `-` desugar to trait methods (Add, Sub, Mul, Div, Rem, Neg). Arithmetic traits are sealed — only built-in numeric types implement them. Full trait definitions in §3.6.

```blink
// x + y  desugars to  Add.add(x, y)
// x - y  desugars to  Sub.sub(x, y)
// x * y  desugars to  Mul.mul(x, y)
// x / y  desugars to  Div.div(x, y)
// x % y  desugars to  Rem.rem(x, y)
// -x     desugars to  Neg.neg(x)
```

The left operand evaluates before the right one, and both before the trait method is called (§2.22).

Operands must be the same type. Mixed-type arithmetic (`Int + Float`) is a compile error — use explicit conversion: `x.to_float() + y`. (Vote: 5-0)

**Equality** — `==` and `!=` desugar to `Eq.eq` and `Eq.ne`. Any type can implement `Eq`. See §3.6.

**Comparison** — `<`, `>`, `<=`, `>=` desugar via `Ord.cmp` returning `Ordering`. Any type can implement `Ord`. See §3.6.

**Boolean operators** — `&&`, `||`, `!` are language primitives, not trait-dispatched. They require `Bool` operands. Short-circuit: the right operand of `&&` is only evaluated when the left is `true`; the right operand of `||` is only evaluated when the left is `false`. (Vote: 5-0)

```blink
if user.is_admin() || expensive_check(user) {
    grant_access()
}
```

**`?` and `??`** are language primitives for `Result`/`Option`. Already specified in §3.5. The right operand of `??` may be a jump (§2.11 *Jumps*), as in `x ?? return Err(NotFound)`.

#### No Truthiness

Only `true` and `false` are `Bool` values. There is no implicit conversion to `Bool`.

```blink
if 0 { }           // compile error: expected Bool, got Int
if items { }       // compile error: expected Bool, got List[T]

if items.len() > 0 { }    // correct: explicit Bool expression
if name.is_empty() { }    // correct: method returns Bool
```

The rule covers every place that takes a condition: `if`, `while`, match guards, and the operands of `&&`, `||` and `!`. An `Int` is never a condition, so `while 1 { }`, `!n` and `ready && n` (with `n: Int`) are compile errors; write `n != 0`. `Bool` and `Int` are different types in every other position too, including `==` between them (§3.4 *`Bool` Is Distinct from `Int`*).

Every language defines truthiness differently — Python, JS, and Ruby all disagree on what's falsy. LLMs cross-contaminate these rules at high rates. Requiring explicit `Bool` eliminates the bug class. (Vote: 5-0)

#### Assignment Operators

`+=`, `-=`, `*=`, `/=`, `%=` are syntactic sugar for reassignment with the corresponding operator:

```blink
let mut count = 0
count += 1       // desugars to: count = count + 1
count *= 2       // desugars to: count = count * 2
```

Only valid on `let mut` bindings. For a bare variable, `x += rhs` means `x = x + rhs`: `x` is read before `rhs` runs. (Vote: 5-0)

For a field path, `s.f op= rhs` reads `s.f`, evaluates `rhs`, applies `op`, and stores the result to `s.f`. A place has no sub-expressions that have effects, so this is the same as `s.f = s.f op rhs`. An index is not a place: `xs[i] += 1` is `error[NoIndexOperator]` (E0313, §3.4). See §2.22 *Assignment places*. (Vote: 6-0)

#### String Concatenation

`+` and `+=` do **not** work on `Str`. Both are `error[StrPlusUnsupported]` (E0521). Use interpolation or `.concat()`.

```blink
let full = first + " " + last   // error[StrPlusUnsupported] (E0521)
s += "x"                        // error[StrPlusUnsupported] (E0521)

let full = "{first} {last}"              // interpolation (preferred)
let full = first.concat(" ").concat(last) // .concat() for dynamic cases
```

Two reasons:

- `+` is the `Add` trait, and `Add` is commutative (§3.6 *Arithmetic Traits*). Joining strings is not: `"ab"` is not `"ba"`. So `Str` does not implement `Add`.
- Interpolation already joins any number of values, `Str` or not. A `+` on `Str` would be a second spelling for the same join (Principle 2).

(Vote: 5-0; re-audited 5-1)

**One diagnostic per chain.** A *chain* is a run of `+` that the parser groups as one left-nested tree. Its operands are the expressions between the `+` signs. An operand of higher precedence is one operand of the chain: in `n * 2 + s`, the operands are `n * 2` and `s`. A parenthesized `+` is its own chain. A chain with any operand of type `Str` gets one E0521 over the whole chain, not one per `+`.

**The fix.** The fix replaces the chain with one interpolated string. It has one hole per operand, in the written order. Where an operand is a `Str` literal, the fix copies its text into the string and writes each `{` and `}` as `\{` and `\}`. The fix is machine-applicable only when every operand has type `Str`. If any operand has another type, the fix is a suggestion with the exact replacement text, because that operand would need `Display`, and the author did not write that call.

```
error[StrPlusUnsupported]: `+` does not work on Str
 --> total.bl:3:15
  |
3 |     let msg = "total: " + a + b
  |               ^^^^^^^^^^^^^^^^^ a `Str` operand in a `+` chain
  |
  = help: join the operands with one interpolated string (not machine-applicable, because `a` and `b` are not `Str`):
          "total: {a}{b}"
```

Here `a: Int`. A `+=` on a `Str` place gets the same E0521. The place can be a variable or a field, such as `p.name += t`. The fix is `s = "{s}{t}"`, with the same rule for when it is machine-applicable. (Vote: 6-0 for the diagnostic and one error per chain; 5-1 for the rule on machine-applicable fixes)

### 2.20 Test Blocks

Tests are first-class syntax — `test` blocks are part of the grammar, understood by the parser, type-checked by the compiler, and run by the built-in test runner. No test framework to import.

```blink
test "add returns sum" {
    assert_eq(add(1, 2), 3)
    assert_eq(add(-1, 1), 0)
    assert_eq(add(0, 0), 0)
}

test "add is commutative" {
    prop_check(fn(a: Int, b: Int) {
        assert_eq(add(a, b), add(b, a))
    })
}
```

#### Syntax

```
test "description string" { body }
```

- `test` is a keyword. The description is a `Str` literal (no interpolation — must be a static string for test discovery).
- The body is a block expression evaluated by the test runner.
- `test` blocks are top-level declarations (peers of `fn`, `type`, etc.). They see all items in their file's module (§10.1).
- Test names must be unique within their module. Two tests of one module with the same name are a compile error: `DuplicateTestName` (E0851). A `test` and a `test.failing` (§8.10.6) share one name space. Two names are the same when their `Str` values are equal after escapes decode, not when their spelling is equal. A test name is not a binding, so a `fn`, `let` or `type` of the same text does not collide with it.
- A **test build** is the build that `blink test` makes. No other command makes one.
- Test bodies, test names, tags and the test runner exist only in a test build. Every other build, with any option, omits them.
- `blink check` and every build type-check test blocks, also a block that the build omits.
- A built program reserves no command-line flag for tests. `./app --test` gives `--test` to `main`, like any other argument.

```blink
fn add(a: Int, b: Int) -> Int {
    a + b
}

fn main() {
    io.println("{add(1, 2)}")
}

test "add works" {
    assert_eq(add(1, 2), 3)
}
```

`blink test` builds this file as a test build and runs `add works`. `blink build` and `blink run` make a program that has no `add works` test. All of them reject a test body that has a type error.

```blink
fn main() {
    let argv = env.args()
    if argv.contains("--test") {
        io.println("connection ok")
    }
}
```

A program from `blink build` has no test runner. `./app --test` runs `main`, and `env.args()` holds `--test`.

#### Effect Model: A Test Block Is a Root

A test block is a root, as `main` is (§4.6). A root holds the effects that the runtime installs a handler for, plus `State`, `Async` and `Arena`, which have no handler (§4.16.1, §4.13, §5.2.1). A test block holds every built-in effect that `main`'s root holds, plus `State`, `Async` and `Arena`. A test needs no `with` for a built-in effect, and it needs no effect row: a test has no caller, so no row would bind anyone.

A user-declared effect has no root handler at either root (§4.12). A user-declared effect that reaches a test block with no `with` that discharges it is `UnhandledEffect` (E0539). `main` follows the same rule (§4.6 *Unhandled user effects*).

```blink
// A test uses the files, the child processes, the environment and the output as `main` does
test "temp file round trip" {
    let path = "/tmp/round_trip.txt"
    fs.write(path, "abc").unwrap()
    assert_eq(fs.read(path).unwrap(), "abc")
}

test "child process runs" {
    let out = process.run("echo", ["ok"]).unwrap()
    assert_eq(out.out.trim(), "ok")
}

test "path is set" {
    assert(env.var("PATH").is_some())
}

test "two tasks" {
    async.scope {
        let a = async.spawn(fn() { 1 + 1 })
        let b = async.spawn(fn() { 2 + 2 })
        assert_eq(a.await + b.await, 6)
    }
}

test "debug line" {
    io.println("state = {42}")
}
```

`blink check` and `blink test` accept each test above. The root handler of the effect serves each call. For `io.println`, the runner's root IO handler serves the call. The spec does not say where that handler writes the text: a runner can install a handler that keeps the text of each test. `capture_print` overrides the root IO handler (see *A `with` overrides a root handler* below). A call to `fs.write` in a test reaches the real file system, unless a `with` in the test body overrides the `FS` handler.

**`Rand` at a test root.** The runner's seeded `Rand` handler (§8.10.4) is the root `Rand` handler of a test. A `rand.*` call in a test is not an error, and the seeded stream answers it:

```blink
test "id has 16 bytes" {
    let id = rand.bytes(16)
    assert_eq(id.len(), 16)
}
```

**A `with` overrides a root handler.** A `with` in the body of a test nests inside the root, so its handler answers the calls in its block. A mock, a capture handler and the other handlers of `std.testing` work in this way:

```blink
test "fetch with mock" {
    with mock_net(responses) {
        let result = fetch_data("https://example.com")
        assert_eq(result.unwrap(), "ok")
    }
}

test "run with a fixed environment" {
    with mock_env(initial) {
        assert_eq(env.var("MODE").unwrap(), "test")
    }
}

test "integration test with shared environment" {
    with mock_db(fixtures), capture_log([]) {
        run_migration()
        assert_eq(get_user(1).unwrap().name, "Alice")
    }
}
```

A test does not name a real handler: there is no `real_fs()` or `with fs.real()`, and a `test` block takes no effect row. The root already holds each built-in effect, so such a name would add nothing.

**A user-declared effect needs a `with`.** In the next test, nothing discharges `Store`:

```blink
effect Store {
    fn get(key: Str) -> Int
}

fn load() -> Int ! Store {
    store.get("count")
}

test "load reads the count" {
    assert_eq(load(), 1)
}
```

```
error[UnhandledEffect]: unhandled effect `Store` in test "load reads the count"
  --> src/count.bl:10:16
   |
10 |     assert_eq(load(), 1)
   |               ^^^^^^ `load` requires `! Store`
   |
   = help: user-declared effects have no root handler; wrap the call in `with <handler> { ... }` (§4.12)
```

This is `UnhandledEffect` (E0539). `main` is the other root, and the same code reports a user-declared effect that `main` does not discharge (§4.6 *Unhandled user effects*). The fix is a handler in a `with`:

```blink
test "load reads the count" {
    with memory_store() {
        assert_eq(load(), 1)
    }
}
```

A test is free of side effects only when its effective row is empty, or holds only `Arena` (§4.16.3): it reaches no built-in effect and touches no module state (§4.16.1). A test that calls `fs.write`, or that uses `State`, is not free of side effects.

**Panel vote: 6-0** that a test block is a root that holds the built-in effects, and 6-0 that this rule does not set how the runner captures output. See [DECISIONS.md](../DECISIONS.md) and [decisions/test-root-effects.md](../decisions/test-root-effects.md).

#### Error Propagation: `?` in Test Bodies

A test body may use the `?` operator on `Result[T, E]` or `Option[T]` without an explicit return-type annotation. When `?` appears anywhere in the body, the compiler implicitly elaborates the test body's return type to `Result[(), TestError]`. The surface form (`test "name" { body }`) is unchanged — no annotation is written, none is permitted (see [DECISIONS.md](../DECISIONS.md)).

```blink fragment
test "connect and query" {
    let conn = pg.connect(url)?
    let row = pg.query(conn, "SELECT 1 AS n")?
    assert_eq(row.get[Int]("n")?, 1)
}
```

`TestError` is a sealed stdlib type carrying a rendered error message plus diagnostic context:

```blink
pub type TestError {
    message: Str,
    error_type: Str,
    origin: SourceLocation,
}
```

`TestError` is an opaque type (§2.12.2) — user code cannot pattern-match on it or construct it, and it cannot be extended. The runner is its sole consumer.

**Lowering.** At each `?` site inside a test body, the `Err(e)` arm of the desugar (§3c.2 Rule 2) is rewritten to invoke `Display.display(e)` and return `Err(TestError { ... })`. For an operand of type `Result[T, E]`, the lowering is:

```blink
// expr? where expr : Result[T, E] inside a test body desugars to:
match expr {
    Ok(val) => val
    Err(e) => return Err(TestError {
        message: Display.display(e),
        error_type: "<static name of E>",
        origin: <span of `?`>,
    })
}
```

For `Option[T]` operands, the lowering is identical except the `None` arm produces a `TestError` whose `message` is `"None"` and `error_type` is `"Option"`.

**`Display` is required at each `?` site.** If `E` does not implement `Display`, the test fails to compile with E0514 pointing at the `?` site. This is the same rule the compiler uses for `?` outside tests under the exact-structural-match constraint (§3c.2 Rule 4): the test author must guarantee the error type can be rendered. The diagnostic suggests implementing `Display` for `E`, or deriving `Debug` for `E` and calling `.unwrap()`, which needs only `Debug` (§7.5).

**Hygiene.** The elaborated return type is internal to the test grammar form. User code cannot name it, dot into it, or observe it from outside. The runner is the sole caller of a test body and consumes the elaborated `Result[(), TestError]` directly.

**`return` in a test body.** For `return`, a test body has the return type `()`. This holds with `?` and without `?`: a `?` elsewhere in the body does not change what a `return` means. `return e` is checked against `()` as §3.3 says for a function with no `-> R`. A test body has no signature, so the error message says "test body" and `()`. It never shows the elaborated type that *Hygiene* above hides.

| Form | Result |
|------|--------|
| `return` | Compiles. The test passes at that line. |
| `return ()` | Compiles. The test passes at that line. |
| `return 5` | `TypeError` (E0300): `Int` does not match `()`, the return type of a test body. |
| `return Ok(())`, `return Err("x")` | `TypeError` (E0300): `Result` does not match `()`. |
| `return panic("x")` | Compiles, because the operand has type `Never`. The test fails by panic. |

The table is the same for a body with `?` and a body without `?`. A test passes or fails by its body ending, by a panic, or by a propagated `Err`. A `return` that the body reaches is a pass. The runner reports it as a plain pass, with no separate state for an early exit.

```blink
fn f() -> Result[Int, Str] { Ok(1) }

test "early exit" {
    let n = 1
    if n == 1 {
        return                       // OK: the test passes at this line
    }
    assert_eq(n, 2)
}

test "early exit after ?" {
    let x = f()?
    if x == 1 {
        return                       // OK: the test passes at this line
    }
    assert_eq(x, 2)
}

test "unit value" {
    let n = 1
    if n == 1 { return () }          // OK: the test passes at this line
}

test "unit value after ?" {
    let x = f()?
    if x == 1 { return () }          // OK: the test passes at this line
}

test "value" {
    return 5                         // error[TypeError] (E0300): Int does not match (), the return type of a test body
}

test "value after ?" {
    let x = f()?
    return x                         // error[TypeError] (E0300): Int does not match (), the return type of a test body
}

test "result" {
    return Ok(())                    // error[TypeError] (E0300): Result does not match (), the return type of a test body
}

test "result after ?" {
    let x = f()?
    return Err("x")                  // error[TypeError] (E0300): Result does not match (), the return type of a test body
}

test "fail by panic" {
    return panic("x")                // OK: the operand has type Never; the test fails by panic
}

test "fail by panic after ?" {
    let x = f()?
    if x == 1 { return panic("x") }  // OK: the operand has type Never; the test fails by panic
}
```

To fail a test, use `assert_eq`, `assert`, `panic`, or `?`. A `return` cannot fail a test.

The help of this E0300 does not say to add `-> T`, because a test has no signature. It says to drop the value, and to use `assert` or `panic` to make the test fail. `blink check` reports the error, as it does for any type error.

A `return` in a closure written in a test body is checked against the type of that closure, as in §3.3, with `?` in the test body or without:

```blink
test "closure return" {
    let x = f()?
    let g = fn(n: Int) { return n + 1 }   // OK: the closure returns Int
    assert_eq(g(x), 2)
    let h = fn(n: Int) -> Int { return n + 1 }
    assert_eq(h(x), 2)
}

test "closure return without ?" {
    let g = fn(n: Int) { return n + 1 }   // OK: the closure returns Int
    assert_eq(g(1), 2)
}
```

**Composition with HOFs.** Ordinary higher-order functions are *not* a test grammar form. A closure passed to `for_each` or any user-callable HOF follows the normal `?` rules from §3c.2 — the closure's own return type governs whether `?` is valid inside it, **not** the enclosing test body. A closure that uses `?` must itself return `Result[T, E]` or `Option[T]`:

```blink
import std.testing.{for_each}

test "all rows parse" {
    for_each([("a", "1"), ("b", "2")], fn(raw) {
        // error[QuestionMarkResultInNonResult]: `?` inside a closure returning `()`.
        // Fix: change closure return to Result, or call .unwrap() / match.
        let n = raw.parse_int()?
        assert(n > 0)
    })
}
```

The fix is to lift fallible work out of the closure or change the closure's return type. Test-body elaboration does **not** propagate inward into nested closures.

**`?` inside a `prop_check` property closure.** The property closure passed as the **direct syntactic argument** of the `prop_check` intrinsic (§2.20 *Property-Based Testing*) is the one exception, and it is not a propagation of the enclosing test body's elaboration — it is the *same* closed-surface elaboration applied on its own account. `prop_check` is a compiler intrinsic, not an ordinary HOF: the runner is the sole caller of the property closure and the user can never name or invoke it. When that closure contains `?`, its body is implicitly elaborated to `Result[(), TestError]` exactly as a test body is — no annotation, no trailing `Ok(())`:

```blink
fn parse_port(s: Str) -> Result[Int, ParseError] { /* ... */ }

test "port strings round-trip" {
    prop_check(fn(p: Int) {
        let s = p.display()
        let back = parse_port(s)?           // Err here = property failed for this input
        assert_eq(back, p)
    })
}
```

The trigger is **syntactic**: elaboration applies only when the closure literally appears as the argument in the `prop_check(...)` call. A closure bound to a `let` and then passed in is a first-class value that has already been type-checked against its own written return type, so it obeys plain §3c.2 Rules 2 and 3 (and `?` in it requires it to return `Result`/`Option`):

```blink
test "let-bound property closure is not elaborated" {
    // E0508: `?` inside a closure returning `()` — `prop` is a value, not
    // the direct argument of `prop_check`, so it is not elaborated.
    // Fix: inline the closure into the prop_check(...) call.
    let prop = fn(p: Int) {
        let back = parse_port(p.display())?
        assert_eq(back, p)
    }
    prop_check(prop)
}
```

Each `?` site inside an elaborated property closure renders via `Display[E]` and stamps `TestError.error_type` with the static name of `E` **at that site** — distinct `?` sites in one property may produce distinct `error_type` values (something a single declared error type could not express, since `?` performs no implicit conversion, §3c.2 Rule 4). `?` on an `Option[T]` operand is covered by the same elaboration: the `None` arm yields `TestError { message: "None", error_type: "Option", origin: <span> }`, identical to the test-body lowering. A returned `Err(TestError { ... })` is treated as "property failed for this input": the shrinker minimizes the generated input exactly as it does for an assertion failure, and the failure block prints the rendered error beneath the same `shrunk input:` line (see §8.10 Runner Output). This elaboration applies in `blink check` and in every build.

**Composition with `with`, `skip()`, panics, assertions.** `?` propagating an `Err` is one of the **catchable unwinds** of §4.7.2 — it runs `Scoped.exit(false)` and `Closeable.close()` on the way out, identical to assertion failure and `skip()`. Doc-tests are compiled as ordinary tests and obey the same rule.

**Validation symmetry.** `blink check` and every build apply the same elaboration rule — `?` is valid in a test body iff the body would type-check after the implicit `Result[(), TestError]` elaboration. They never disagree.

**Failure rendering.** A test that returns `Err(TestError { ... })` produces NDJSON `status: "failed"` with a new `cause` discriminator field (see §8.10 Runner Output). The `cause` enum is closed: `"assertion" | "propagated_error"`. Power-assert introspection is not applied to `?`-propagated errors (there is no source `assert(...)` to decompose); the `TestError.message` field provides the rendered context.

**Panel vote: 6-0 (Q1, Q2, Q3, Q4, Q6), 5-1 (Q5: aiml dissent on rejecting the annotation form).** See [decisions/test-block-question-mark.md](../decisions/test-block-question-mark.md).

#### Built-in Assertions

Four assertion functions are compiler built-ins, available in any test block without import:

| Function | Signature | On failure |
|----------|-----------|------------|
| `assert(expr)` | `fn assert(cond: Bool, msg: Str = "")` | Panics with source location and sub-expression values |
| `assert_eq(a, b)` | `fn assert_eq[T: Eq + Debug](left: T, right: T, msg: Str = "")` | Panics with both values rendered by `debug()` |
| `assert_ne(a, b)` | `fn assert_ne[T: Eq + Debug](left: T, right: T, msg: Str = "")` | Panics with the duplicated value rendered by `debug()` |
| `assert_matches(expr, pat)` | `fn assert_matches[T: Debug](expr: T, pattern)` | Panics with the actual value rendered by `debug()` and the expected pattern |

All assertions accept an optional trailing message for additional context. The message is a regular `Str` — Blink's universal string interpolation applies:

```blink
test "assertions demo" {
    assert(user.is_active())
    assert_eq(account.balance, 500, "after depositing {amount}")
    assert_ne(token_a, token_b)
    assert_matches(withdraw(acct, 9999), Err(BankError.InsufficientFunds))
}
```

`assert_eq` and `assert_ne` enforce their `T: Eq` bound with the same check as `==` (§3.6 *Container Equality*), and they compare with `==`. A type that `==` rejects, `assert_eq` rejects too (`E0306 TraitBoundNotSatisfied`); add `@derive(Eq)` to the type.

The failure output shows the values, so `assert_eq`, `assert_ne` and `assert_matches` also require `T: Debug`, and they render each value with `debug()` (§3.6.1 *Debug vs Display*). They do not use `Display`. `Debug` quotes strings, so `"1"` and `1`, or `"a "` and `"a"`, never print the same. Every type that is `Eq` through *Container Equality* is also `Debug` when its parts are `Debug` (§3.6.1 *Container Debug Rendering*), so `assert_eq(p.parse(""), Ok([]))` compiles as written. A user type needs `@derive(Debug)` or an `impl Debug`. There is no placeholder: a `T` with no `Debug` does not compile.

A missing `Debug` at an assertion call is `E0306 TraitBoundNotSatisfied`, the same code as a missing `Eq`. When `T` lacks both traits, one diagnostic names both. When `T` is a container, a note names the innermost type that has no `Debug`, found by the same walk that `E0520` uses for `@derive(Debug)`:

```
error[E0306]: trait bound not satisfied
 --> tests/inventory_test.bl:12:5
   |
12 |     assert_eq(stock, expected)
   |     ^^^^^^^^^^^^^^^^^^^^^^^^^^ `List[Item]` does not implement `Debug`
   |
   = note: `Item` does not implement `Debug` (element of `List[Item]`)
   = help: add `@derive(Debug)` to `Item`
```

**Note:** `assert_matches` is a compiler intrinsic whose second argument is a **pattern** (same syntax as `match` arms), not an expression. It cannot be passed as a higher-order function. The pattern is refutable, so it follows the refutable-pattern rule of §3.5 *Bare names: variant or binding*: a bare uppercase name is a variant, never a new binding.

Assertion failure panics — unwinding to the test runner, which marks the test as failed and continues running other tests. This is the one context where Blink uses panic semantics, since tests are controlled environments where unwinding is safe. The test runner's per-test frame is a **runtime catch boundary** in the sense of §4.7.2, so `Scoped.exit(false)` and `Closeable.close()` run during the unwind — `with db.transaction()? { assert_eq(...) }` rolls back the transaction on assertion failure.

**Panel vote: 4-1** for three built-ins (original §2.20 vote). PLT dissented (assert_ne is `assert(a != b)` — Principle 2 violation). See [DECISIONS.md](../DECISIONS.md). Testing framework deliberation added `assert_matches` (4-1, AI/ML dissented) and optional messages (3-2). See [DECISIONS.md](../DECISIONS.md).

#### `panic()` Function

`panic(msg: Str) -> Never` is a built-in available in all code — not just tests. It triggers an unwind with the given message. In test blocks, the test runner catches the unwind and marks the test as failed. In production code, panic ends the process with exit code 101 and writes a report to stderr (*Panic Hook*, below, says what the report holds). The one exception is a panic in a request that an HTTP server handles: the server's request frame catches it (§4.4.2 *A panic in a request*). The spec does not require a stack trace in the report. A `--debug` build may add a backtrace. A program may install a panic hook in `main` (*Panic Hook*, below). With a hook, a panic calls the hook, and the hook ends the process.

```blink
fn divide(a: Int, b: Int) -> Int {
    if b == 0 { panic("division by zero") }
    a / b
}
```

`panic` returns `Never` (§3.2), the bottom type. `Never` has no values and is a subtype of every type, so a call to `panic` fits in any expression position. Panic is *not* an algebraic effect — it is untracked divergence, like integer division by zero or array bounds violations. It cannot be caught or handled in normal code. Only the runtime catches it: the test runner, and the request frame of the built-in `Net.Listen` handler (§4.7.2). A panic hook is not a catch: it runs at the panic point, it cannot return, and the process still ends.

**Use `Result[T, E]` for recoverable errors.** `panic` is reserved for programmer errors, violated invariants, and genuinely unreachable states. In a library package, `PanicInLibrary` (W0705, below) warns on each `panic`. It does not fire on `todo()` or `unreachable()`.

**Panel vote: 5-0 unanimous.** See [DECISIONS.md](../DECISIONS.md).

#### `todo()` and `unreachable()`

Two more built-ins diverge the same way as `panic`. Each has two forms:

```
todo() -> Never
todo(msg: Str) -> Never
unreachable() -> Never
unreachable(msg: Str) -> Never
```

Both are available in all code. At run time each one is a `panic` (above): untracked divergence, caught by the test runner in a test block, process termination in production code (with exit code 101, or through the panic hook when `main` installs one). Neither is an effect, and neither adds a typing rule: each call has type `Never`, so it diverges by the rule in §3.3 *Divergence and Body Completeness*.

The two forms are a property of these built-ins only. A user function has one signature, and a positional parameter cannot have a default value (§2.13). Writing `msg: Str = ""` for these built-ins would show a signature that no user can write, so the spec lists both forms.

**Which one to use.**

| Situation | Write |
|---|---|
| Code that is not written yet | `todo()` or `todo("what is missing")` |
| A path that the author states can never run | `unreachable()` or `unreachable("why it cannot run")` |
| An error the caller can handle | `Result[T, E]` |
| Any other programmer error | `panic(msg)` |

```blink
fn refund(order: Order) -> Int {
    match order.status {
        Pending => 0
        Shipped => order.total
        Cancelled => todo("refund rules for cancelled orders")
    }
}

fn weekday_name(day: Int) -> Str {
    // `day` comes from `day_of_week()`, which returns 0 through 6
    match day {
        0 => "Sun"
        1 => "Mon"
        2 => "Tue"
        3 => "Wed"
        4 => "Thu"
        5 => "Fri"
        6 => "Sat"
        _ => unreachable("day_of_week returns 0 through 6")
    }
}
```

**`unreachable()` is a checked panic in every build mode. It is never undefined behavior.** No build mode, optimization level or flag lets the compiler assume that an `unreachable()` call does not run, or remove the call. If the author's claim is false, the program panics; it does not continue in an undefined state.

**Messages.** The panic message of `todo` contains the text `not yet implemented`. The panic message of `unreachable` contains the text `entered unreachable code`. When the call has a `msg`, the panic message also contains `msg`. These two substrings are stable: a test can match them with `assert_panics(matching: "not yet implemented")`. The rest of the message text is not specified here.

**`TodoInCode` (W0703).** Each call that resolves to the built-in `todo` gets this warning, in every context, test blocks included. A `todo` marks unfinished code, so CI can find each one before release. In a test, the `help:` line names `@skip("reason")` (*Skipping Tests*, below), which is the tool for a test that is not finished. Suppress the warning with `@allow(TodoInCode)`, or set its level with `W0703` under `[lints]` (§4.16.8).

```
warning[TodoInCode]: `todo()` left in code
 --> order.bl:5:22
  |
5 |         Cancelled => todo("refund rules for cancelled orders")
  |                      ^^^^ this panics if it runs
  |
  = help: write the missing code
  = note: upgrade to error in blink.toml: [lints] W0703 = "error"
```

`unreachable` has no warning. It states a claim about the program, not unfinished work.

**`PanicInLibrary` (W0705).** A library returns errors to its caller. It does not end the caller's program. This lint warns on `panic` in a library package.

- **Scope.** A package is a *library package* when its entry module `src/<name>.bl` (§10.1 *Package Entry Resolution*) declares no `fn main`. A package whose entry module declares `fn main` is an application, also when it exports `pub` items and also when the `main` is only a demo. A file outside a package is never library code. The note of `blink build` for a program with no `fn main` (§6.7.7) says "library", and it does not change this rule. If Blink adds a separate library target to a package, this rule applies to that target.
- **What fires.** In each module of a library package, outside test blocks, each reference that resolves to the built-in `panic` gets the warning. Private functions are included. A call fires, and so does a use of `panic` as a value (`let f = panic`); the span is on the reference, and a later call through `f` does not fire again. A call to a user function that panics does not fire; the lint checks that function's own body. The exemption is the same as for `todo` and `unreachable` above: it applies only to a reference that resolves to the built-in, so a user function named `panic`, `todo` or `unreachable` gets no special treatment.
- **Exemptions.** Neither `todo` nor `unreachable` triggers the lint. `todo` already has its own warning. `unreachable` is the form that the paragraph on `panic` allows for states that cannot occur.
- **Level.** The lint is a warning by default. Suppress it with `@allow(PanicInLibrary)` on the function, or set its level with `W0705 = "off"` or `W0705 = "error"` under `[lints]` (§4.16.8). A function-level `@allow` overrides `[lints]`. `@trusted(audit: K)` does not suppress it. The diagnostic has no machine-applicable fix, because each repair changes the function's interface.

```blink
pub fn average(total: Int, count: Int) -> Int {
    if count == 0 { panic("count is zero") }
    total / count
}
```

```
warning[PanicInLibrary]: `panic()` in a library package
 --> src/stats.bl:2:21
  |
2 |     if count == 0 { panic("count is zero") }
  |                     ^^^^^ this ends the caller's program
  |
  = help: return `Result[Int, E]` and return `Err(...)` for this error
  = note: package `stats` is a library: `src/stats.bl` declares no `fn main`
  = note: if this path can never run, use `unreachable()`
  = note: to keep this panic, add `@allow(PanicInLibrary)` to the function
```

The repair that the `help:` line names:

```blink
pub fn average(total: Int, count: Int) -> Result[Int, Str] {
    if count == 0 { return Err("count is zero") }
    Ok(total / count)
}
```

**The `help:` line.** There is one `help:` line, and it names `Result`. The type in it comes from the return type of the nearest enclosing function or closure:

| Return type | `help:` line |
|---|---|
| A concrete type, such as `Int` | ``return `Result[Int, E]` and return `Err(...)` for this error`` |
| `()` | ``return `Result[(), E]` and return `Err(...)` for this error`` |
| A type parameter, or `Never` | ``return `Result[T, E]` and return `Err(...)` for this error`` |
| Already `Result[R, E]` | ``return `Err(...)` for this error`` |

The diagnostic has three `note:` lines, in this order:

1. The scope fact: the package name and the entry file path that the compiler resolved. This note states the fact only. It never suggests adding a `fn main`.
2. `unreachable()`, only for a path that can never run.
3. `@allow(PanicInLibrary)`, to keep the panic.

The output never proposes changing `panic` to `unreachable` as the repair by itself, never names `Option`, and never names `@requires`. A `fn main` added to the entry module only to stop the warning is not a repair: it makes the package an application, and the `panic` still ends the caller's program.

**`blink explain W0705`.** The explain text names the repairs in this order. First, return `Result`. Second, for a condition that each caller must meet, state it with `@requires(...)` (§3b.2) and remove the check, so that no `panic` remains. Third, `unreachable()` for a path that can never run. Fourth, `@allow(PanicInLibrary)`. It says that adding `@requires` and changing the `panic` to `unreachable` is not a repair.

#### Panic Hook: `on_panic`

A program can run its own code when a panic ends it. That code is a **panic hook**. A hook lets a tool write its own report (a status line on stdout, a JSON error frame for an editor) and choose its exit code. A hook is not a catch. The fns that can panic keep their rows: they carry no row for the hook.

`on_panic(f)` is a built-in `with` item (§4.7). Its argument `f` has type `fn(PanicInfo) -> Never`, with whatever row `f` declares. `on_panic` is built in. `PanicInfo` is not: it is an ordinary type of the module `std.panic`, and it is not a compiler-known type name (§10.6). Code that writes the name imports it, as code imports `Duration` from `std.time` (§3.2.3):

```blink
// std.panic
pub type PanicInfo {
    message: Str
    file: Str
    line: Int?
}
```

`message` is the text that `panic` got. `line` is `None` when the line is not known. It is never `0`.

```blink
import std.panic.{PanicInfo}

fn report(p: PanicInfo) -> Never ! IO.Eprint, Env.Exit {
    let at = match p.line {
        Some(n) => "{p.file}:{n}"
        None => p.file
    }
    io.eprintln("fatal: {p.message} at {at}")
    env.exit(70)
}

fn deep(n: Int) -> Int {
    if n > 3 { panic("n out of range: {n}") }
    n
}

fn main() ! IO, Env {
    with on_panic(report) {
        io.println("{deep(9)}")
    }
}
```

stdout is empty. stderr is `fatal: n out of range: 9 at app.bl:12`. The exit code is 70. `deep` has no row.

**The name `PanicInfo` and its import.** Every module that writes the name `PanicInfo` imports it with `import std.panic.{PanicInfo}`. The import binds the qualifier `panic` too (§10.1). The qualifier does not change a call of `panic`: a qualifier is used only in `q.y`, so `panic("boom")` is still the built-in (§10.5 *Imported Names*). In the example above, `deep` calls `panic` in a module that imports `PanicInfo`.

`with on_panic(f)` needs no import. A closure hook with an inferred parameter writes no type name, so it needs no import either:

```blink
fn main() ! IO, Env {
    with on_panic(fn(p) {
        io.eprintln("fatal: {p.message}")
        env.exit(70)
    }) {
        run()
    }
}
```

A bare `PanicInfo` with no import is `UnknownType` (E0507). The help names the import line. The fix is machine-applicable (§8.6):

```blink
fn report(p: PanicInfo) -> Never ! Env.Exit {    // error[UnknownType] E0507
    env.exit(70)
}
```

```
error[UnknownType]: unknown type `PanicInfo`
  help: add `import std.panic.{PanicInfo}`
```

A user `type PanicInfo` is a plain namesake. `PanicInfo` is not a compiler-known type name, so the declaration gets no W1010 (§10.6). The hook takes the `PanicInfo` of `std.panic` only. A diagnostic that names both types prints each as `Name (module)` (§10.6 *Diagnostics that involve a shadowing name*, rule 3):

```blink
type PanicInfo {
    code: Int
}

fn report(p: PanicInfo) -> Never ! Env.Exit {
    env.exit(p.code)
}

fn main() ! Env {
    with on_panic(report) { run() }      // error[TypeError] E0300
}
```

```
error[TypeError]: expected `fn(PanicInfo (std.panic)) -> Never`, found `fn(PanicInfo (main)) -> Never`
```

A module that declares `type PanicInfo` and also imports the name `PanicInfo` has two bindings of one name. That is `DuplicateSymbol` (E1012, §10.5 *Imported and Declared Names*):

```blink
import std.panic.{PanicInfo}

type PanicInfo {                         // error[DuplicateSymbol] E1012
    code: Int
}
```

**Where the hook runs.** The hook runs at the panic point, on the thread that panicked. For a panic in a spawned task, that is the thread of the task; for a panic in an op of a homed handler, it is the thread of the home task (§2.8 *Handlers in a spawned task*). The hook runs once, and no other task runs its cleanups (§4.13 *A panic in a task*). Nothing unwinds: no `exit()` of a `with` item and no `close()` runs (§4.7.2). The hook cannot return, because its type is `-> Never`. A hook body that can fall through is the error of §3.3 *Divergence and Body Completeness*. The process ends when the hook calls `env.exit`.

**What the hook gets.** It gets each panic that no runtime catch frame takes (§4.7.2): `panic()`, `todo()`, `unreachable()`, a failed contract, a failed `debug_assert` (*`debug_assert`*, below), an overflow, an index out of bounds. A fatal runtime error (out of memory, stack overflow) is not a panic. The hook does not run for it.

**A fault that the runtime raises.** A fault that Blink code can cause is a panic, and it has a site in that code. The faults of this kind are an index out of bounds, a `set` or `pop` that is out of range, a `Str` index that is out of range, and an overflow. For such a fault:

- `message` is the text of the fault and nothing more. It has no lead-in such as `blink: `, so a hook sees one message form for `panic("...")` and for a fault.
- `file` and `line` name the call in Blink code that caused the fault. `file` is never `""`.
- The wording of the fault text is not normative. The text names the index and the length.

```blink
import std.panic.{PanicInfo}

fn report(p: PanicInfo) -> Never ! IO.Eprint, Env.Exit {
    let at = match p.line {
        Some(n) => "{p.file}:{n}"
        None => p.file
    }
    io.eprintln("fatal: {p.message} at {at}")
    env.exit(70)
}

fn main() ! IO, Env {
    with on_panic(report) {
        let mut xs = [1]
        let i = xs.len() + 3
        xs.set(i, 2)
    }
}
```

stderr is `fatal: list set index out of bounds: 4, length 1 at app.bl:14`. The exit code is 70. The message has no `blink: ` and `at` names line 14 of `app.bl`, the line of `xs.set(i, 2)`.

A fault that has no site in Blink code is a fatal runtime error (§4.7.2), not a panic. The hook does not run for it. The runtime writes its own report. An example is a fault in a check inside the runtime, caused by foreign code that breaks a rule of the runtime:

```blink
@ffi("c", "bad_name")
fn bad_name() -> Str ! ()      // the C side breaks the layout rule of `Str`

fn main() ! IO, Env {
    with on_panic(report) {
        io.println("{bad_name().len()}")
    }
}
```

`report` does not run, because the fault is in the runtime and not at a call that Blink code can name. The runtime writes its own report. This section does not give the form or the exit code of that report.

**The row of the hook.** The row of the hook is charged at the `with`, in `main`, in the way that the row of a handler clause is charged (§4.7.1). `main` holds every built-in effect (§4.6), so the hook may use them with no declaration. A user-declared effect in the row of the hook needs a handler that encloses the `with` (E0539). Each operation in the hook goes to the handlers that are in scope at the `with`. It does not go to the handlers in scope at the panic point:

```blink
import std.testing.{capture_eprint}

fn main() ! IO, Env {
    let got: List[Str] = []
    with on_panic(report) {
        with capture_eprint(got) {
            let _ = deep(9)     // `report` runs here
        }
    }
    // not reached: `report` ended the process. The stderr text went to the
    // terminal. `got` was never in scope at the `with on_panic`.
}
```

**One hook, in `main`.** A program has at most one hook. It stands in the body of `main`, as an item of a `with` that `main` itself holds. A hook in any other place is `PanicHookPlacement` (E0565), and so is a second hook in `main`. A library cannot take the crash report of the program that uses it. The places that fail are a fn other than `main`, a closure or nested fn in `main`, a `test` block, any other use of `on_panic` (it is only a `with` item), a `with` item that binds a name with `as`, and a second `on_panic`:

```blink
fn serve() ! IO {
    with on_panic(report) {              // error[PanicHookPlacement] E0565: `on_panic` outside `main`
        run()
    }
}

fn main() ! IO, Env {
    with on_panic(report) { run() }
    with on_panic(report) { run() }      // error[PanicHookPlacement] E0565: a second `on_panic` in `main`
}

test "no hook in a test" {
    with on_panic(report) { run() }      // error[PanicHookPlacement] E0565: `on_panic` in a `test` block
}
```

**The labels of E0565.** A site gets one E0565, and the label tells which rule it breaks:

| The site | Label |
|----------|-------|
| `on_panic` is not a `with` item (`let h = on_panic`, or `on_panic(report)` as a statement) | "`on_panic` is only a `with` item" |
| a fn other than `main` | "`on_panic` outside `main`" |
| a closure or nested fn in `main` | "`on_panic` outside `main`", and a note |
| a `test` block | "`on_panic` in a `test` block" |
| a second `on_panic` in `main` | "a second `on_panic` in `main`", and a secondary span on the first |
| `with on_panic(f) as x` | "`on_panic` gives no value to bind" |

The compiler decides the form of the site before its place. When one site breaks both rules, the form label is the one the compiler reports. The user repairs the form and the place in one edit, and gets no second E0565 on the same token. The help of the form label shows the whole repair:

```blink
fn serve() {
    let h = on_panic
    //      ^^^^^^^^ error[PanicHookPlacement] E0565: `on_panic` is only a `with` item
    //   help: write `with on_panic(f) { ... }` in the body of `main`
}
```

A closure or nested fn has a body of its own, and that body is not the body of `main`. So the label is "`on_panic` outside `main`", and the note says that the use is in a closure or a nested fn:

```blink
fn main() ! IO, Env {
    let f = fn() { with on_panic(report) { run() } }
    //                  ^^^^^^^^ error[PanicHookPlacement] E0565: `on_panic` outside `main`
    //   note: this is in a closure; its body is not the body of `main`
}
```

**A name bound with `as`.** The hook gives no value, so `as` has nothing to bind. `with on_panic(f) as x` is E0565. It is not E0839, because E0839 does not apply to `on_panic` (§4.7). The primary span is `as x`: it starts at the `as` keyword and ends after the name. It is not `on_panic`, because `on_panic(f)` is a correct hook and `as x` is the fault. The help is ``remove `as x` ``, and the fix is machine-applicable. The site still counts as the one hook of `main`: a later `on_panic` in `main` is still a second hook.

```blink
fn main() ! IO, Env {
    with on_panic(report) as x { run() }
    //                    ^^^^ error[PanicHookPlacement] E0565: `on_panic` gives no value to bind
    //   help: remove `as x`
}
```

**A user value named `on_panic`.** The name `on_panic` is not reserved, and a declaration with this name gets no warning. A binding named `on_panic` hides the built-in hook by lexical scope, as a binding named `trace` hides `trace.log` (§8.15.7 *A binding named `trace`*). The binding can be a module-level fn or `let`, a parameter, a local, or a name that a selective import binds. In the scope of that binding, `with on_panic(f)` is an ordinary `with` item (§4.7). It gets the typing rule of its value, and E0565 does not apply to it.

When that item has an error, `TypeError` (E0300) or `NonHandlerWithItem` (E0839), the error carries a note. The note names the hiding binding and says that it hides the built-in panic hook. The words of the note are free. The shape is the shape of the `trace` note (§8.15.7), but this note is required. The note is on the error in these cases:

- the hiding binding is a module-level fn or `let`, a parameter, a local, or a name from a selective import;
- the item is a call of the bare name `on_panic`.

The note is not on these errors:

- a qualified call `lib.on_panic(...)`: it names an item of the module `lib`, and nothing is hidden;
- an E0300 or an E0839 that has nothing to do with a binding named `on_panic`.

```blink
fn on_panic(x: Int) -> Int { x }

fn main() ! IO, Env {
    with on_panic(3) { run() }
}
// error[E0839]: a with-item must be a Handler[E] or a scoped value, got Int
//   = note: `on_panic` here is the fn at line 1, which hides the built-in panic hook
```

**A panic in the hook.** A panic inside the hook writes the default report and exits with code 101. The runtime does not call the hook a second time. A hook runs after the panic says that program data may be broken. A hook that walks that data can panic again, and then the default report is all that the program writes.

**The hook in tests.** `main` does not run under the test runner, so no hook is installed. The runner frame (or an `assert_panics` block) takes every panic (§4.7.2). A test checks the hook by calling it as a plain fn. `mock_env` makes `env.exit` panic, and `assert_panics` takes that panic (§8.10.3):

```blink
import std.panic.{PanicInfo}
import std.testing.{capture_print, mock_env}

test "report writes the status line and exits 101" {
    let out: List[Str] = []
    assert_panics(matching: "env.exit(101)") {
        with capture_print(out), mock_env(Map.new()).as_handler() {
            report(PanicInfo { message: "ice", file: "a.bl", line: Some(3) })
        }
    }
    assert(out.get(0).unwrap().contains("ice"))
}
```

This example uses a `report` that writes with `io.println` and ends with `env.exit(101)`.

**State for the report.** A hook that must name the current request reads it from module state. The program writes that state before it handles each request:

```blink
import std.panic.{PanicInfo}

let mut cur_uri = ""
let mut cur_id = 0

fn report(p: PanicInfo) -> Never ! IO.Print, Env.Exit, State {
    io.println("error id={cur_id} uri={cur_uri}: {p.message}")
    env.exit(101)
}

fn serve() ! IO, State {
    loop {
        let req = next_request()
        cur_uri = req.uri
        cur_id = req.id
        handle(req)
    }
}

fn main() ! IO, Env {
    with on_panic(report) {
        serve()
    }
}
```

A module `let mut` is one cell for all threads, and the language has no per-thread state (§4.16). If several threads handle requests at the same time, the cell holds the request of the thread that wrote last, and the report can name the wrong request. This section does not say whether the hook calls of two threads that panic at the same time overlap.

**No hook.** With no hook, a panic writes a report to stderr and the process exits with code 101. The report holds the panic message, and `file:line` when the line is known. The form and the layout of the report are not normative: the lead-in `panic: `, the suffix ` at file:line` and the order of the parts are free. A message can hold a newline, and then the message and the location can be on different lines. For a panic in a spawned task, the report also names the `async.spawn` site of the task (§4.13 *A panic in a task*). The report need not hold a stack trace. A `--debug` build may add a backtrace. The code differs from `env.exit(1)`, so a caller can tell a crash from a reported failure. The test runner keeps its own rule: a panic has no exit code of its own there (§8.10).

```blink
fn main() {
    panic("bad\nstate")
}
```

The exit code is 101. The report holds `bad`, `state` and `app.bl:2`. One runtime writes:

```
panic: bad
state at app.bl:2
```

Another layout is as correct. A fault that the runtime raises has the same rule:

```blink
fn main() ! IO {
    let mut xs = [1]
    let i = xs.len() + 3
    xs.set(i, 2)
}
```

The exit code is 101. The report holds `list set index out of bounds: 4, length 1` and `app.bl:4`. One runtime writes `panic: list set index out of bounds: 4, length 1 at app.bl:4`. The fault wording is not normative, so another runtime can write other words for the same fault.

**Panel vote:** **5-1** for a panic hook (Minimalism dissented: report through a root that holds the rows, or through a parent process). **5-1** for one hook, in `main` only (PLT dissented: any `with`, so a closure can hold per-request state). **6-0** for exit code 101 with no hook. See [DECISIONS.md](../DECISIONS.md) and [decisions/panic-hook-and-dev-trace.md](../decisions/panic-hook-and-dev-trace.md).

#### `assert_panics` — Asserting Expected Panics

`assert_panics` verifies that a block of code panics. It is the fifth test assertion, in the same family as `assert_matches`: a **compiler-recognized block**, not a function and not a closure value.

```blink
test "division by zero panics" {
    assert_panics {
        let _ = 10 / 0
    }
}

test "unwrap on empty list panics with the expected message" {
    assert_panics(matching: "unwrap called on None") {
        let xs: List[Int] = []
        let _ = xs.get(0).unwrap()
    }
}
```

The literal `10 / 0` in the first test gives no warning: `DivisionByLiteralZero` (W0704, §3.6 *Integer Division*) and `LiteralArithmeticOverflow` (W0708, §3.6 *Literal arithmetic overflow*) do not fire inside an `assert_panics` body.

**Form.** The body is a `{ ... }` block, *not* a `fn() { }` closure. It can appear only as the operand of `assert_panics` — it cannot be bound to a variable, passed as a higher-order argument, returned, or stored. This is the same syntactic discipline as the pattern argument of `assert_matches`: the construct is operand-only, so no first-class panic-catching handle ever exists. `assert_panics` itself yields no value (its type is `()`); you cannot write `let x = assert_panics { ... }`. There is no `PanicInfo` binding (that type belongs to the panic hook), no `Result`, no `Bool` — the only observable outcome is whether the surrounding test passes or fails.

**Optional `matching:`.** The optional `matching:` keyword argument takes a `Str` and is a **literal substring test**, not a pattern or regular-expression language. The assertion passes only if the panic message *contains* that substring. Substring (rather than exact) matching is deliberate: panic messages carry a volatile ` at file:line` suffix, and a substring matches the stable part (`"unwrap called on None"`, §7.5) while ignoring the location. There is no anchoring, glob, or regex syntax — `matching:` is a plain substring and will not grow metacharacter semantics. String interpolation in the `matching:` argument follows the standard rules.

**Test-only.** `assert_panics` is rejected outside a test block at the parser/typecheck layer (**E0833** `AssertPanicsOutsideTest`), exactly like `skip()`. It is privileged test syntax, not a general-purpose primitive — there is no way to reach it from `main()`, a library function, or any production code.

**No nesting.** An `assert_panics` block lexically nested inside another `assert_panics` block is a compile error (**E0834** `AssertPanicsNestedExpectPanic`). The outer matcher would swallow the inner's mechanism, making "which panic is *the* expected panic" ambiguous.

**Failure modes.** Two runtime diagnostics, both reported through the test runner:

- **E0831** `AssertPanicsBodyReturned` — the body returned normally without panicking. A `?`-propagated `Err` that exits the body without panicking is *also* a body-returned failure, not the expected panic.
- **E0832** `AssertPanicsMessageMismatch` — the body panicked, but the panic message did not contain the `matching:` substring. The failure output renders the expected substring, the **full actual panic message**, and the source location where the panic fired, so the author can correct either the pattern or the message.

**Pass semantics.** A passing `assert_panics` *consumes* the expected panic: the test's status is `"passed"`, **not** `"panicked"`. The top-level `"panicked"` status is reserved for an *unexpected* panic that escapes a test body. See §8.10 for runner output.

**Resource cleanup on the expected panic.** A panic caught by `assert_panics` is a **catchable unwind** in the sense of §4.7.2: in-scope `with`/`Closeable` resources opened *inside* the block run `Scoped.exit(false)` / `Closeable.close()` during the unwind, before the runner records the pass.

```blink pending
test "rolls back on the expected panic" {
    assert_panics(matching: "insufficient funds") {
        with db.transaction()? {
            force_withdraw(acct, 9999)   // panics
        }   // transaction.exit(ok=false) runs → rollback, then the panic is consumed
    }
}
```

**A panic in a spawned task.** An `assert_panics` block catches it if the `async.scope` opened inside the block. A block inside the scope, for example around only `h.await`, does not catch it (§4.13 *A panic in a task*):

```blink
test "the scope is inside the block" {
    assert_panics(matching: "bad row") {
        async.scope {
            async.spawn(fn() { panic("bad row") })
        }
    }
    // passed
}

test "the scope is outside the block" {
    async.scope {
        let h = async.spawn(fn() { panic("bad row") })
        assert_panics(matching: "bad row") {
            h.await
        }
    }
    // panicked: "bad row"
}
```

An *unexpected* panic in a program that is not a test terminates the process and bypasses cleanup, exactly as before. In a test, a panic that leaves an `async.scope` runs the cleanups of the tasks and of the body of that scope, also with no `assert_panics` block (§4.13). The one exception outside a test is the request frame of an HTTP server (§4.4.2 *A panic in a request*). With a panic hook in `main`, the hook runs at the panic point and cleanup is still bypassed. See §4.7.2 for the catchable-unwind set and the fence amendment.

**Why a block, not a closure.** A closure (`fn() { ... }`) is a first-class value: a user could bind it (`let g = ...`) and hold a value whose invocation is panic-catchable, leaking panic recovery into ordinary code. The only guarantee the compiler enforces is about where a catch frame is **created**: a catch frame can only be created by code written lexically inside a `test { ... }` block (**E0833**). A recognized block is never a value, so no expression in the language has a panic-catching type, and `panic: Never` stays sound in the narrow sense that no signature can promise recovery. A closure written inside a test may still *contain* an `assert_panics` block. Nothing confines the resulting function value after that. It may be passed to ordinary code, stored in module-level mutable state, and invoked later from a plain `fn` with no test on the call stack. The block form also keeps the surface familiar: like `pytest.raises(...)` / Rust `#[should_panic(expected = "...")]`, you wrap the region and optionally assert the message.

**Panel vote: 6-0** (all four questions). Resolved the deferred `assert_panics` question from the std.testing deliberation. See [DECISIONS.md](../DECISIONS.md) and [decisions/assert-panics-semantics.md](../decisions/assert-panics-semantics.md).

**`assert_panics` inside a closure written in a test body.** The `assert_panics` fence is **lexical**: the compiler checks where the construct is *written*, not where it runs. A closure written inside a `test` block may therefore contain `assert_panics`, whether it is passed directly as an argument — the `testing.for_each` shape below — or bound with `let` first. Both forms are accepted, and accepting them is deliberate.

**The closure must not outlive the `test` block that creates it.** Do not assign it to module-level state or store it in a field. Passing it directly as an argument rather than binding it with `let` does not by itself satisfy this: an argument is bound to the callee's parameter, and a parameter's type does not say whether the callee keeps the value. **The compiler does not check this**, so nothing will report it when it is violated. If the assertion inside an escaped closure fails when it is called from outside a running test, the behaviour is undefined.

Recommended shape: write the closure where it is consumed, and let the consumer call it within the test, as `testing.for_each` does.

```blink
import std.testing

fn nth(xs: List[Int], i: Int) -> Int {
    xs.get(i).unwrap()
}

test "nth rejects out-of-range indices" {
    let xs: List[Int] = [10, 20, 30]
    testing.for_each([
        ("negative", -1),
        ("past end",  3),
    ], fn(case: Int) {
        assert_panics {
            let _ = nth(xs, case)
        }
    })
}
```

**Panel vote: 5-1** on the paragraph text (Minimalism preferred a shorter rung), **6-0** on striking a non-expressible escape route from the enumeration, **5-1** on scoping the undefined behaviour to the failing assertion (Systems preferred the wider wording). **6-0** that no new language surface is added and the fence stays lexical. See [DECISIONS.md](../DECISIONS.md) and [decisions/assert-panics-closure-fence.md](../decisions/assert-panics-closure-fence.md).

#### Sub-tests and Parameterized Tests

Blink does **not** ship a `subtest` block, a `subtest(label, fn)` HOF, or any other "test-within-a-test" primitive. The test toolbox is intentionally two primitives — `test "..." { }` (§2.20) and `testing.for_each(cases, body)` (§8.10.2) — plus ordinary `fn` helpers for shared setup. Three patterns cover the parameterized-test design space:

**Pattern 1 — homogeneous parametric cases: `for_each`.** When the same assertions run against many inputs of the same shape, use `for_each` with explicit `(label, value)` pairs:

```blink
test "add handles signs" {
    testing.for_each([
        ("zero",     (0, 0, 0)),
        ("positive", (1, 2, 3)),
        ("negative", (-1, -2, -3)),
    ], fn(case: (Int, Int, Int)) {
        let (a, b, expected) = case
        assert_eq(add(a, b), expected)
    })
}
```

**Pattern 2 — heterogeneous phases: multiple `test` blocks with shared setup.** When phases of a workflow exercise different assertions and don't share an iteration shape, write each phase as its own top-level `test` block and factor the shared construction into a helper `fn`:

```blink
fn fresh_parser() -> Parser {
    Parser.new(default_config())
}

test "parser handles empty input" {
    let p = fresh_parser()
    assert_eq(p.parse(""), Ok([]))
}

test "parser handles whitespace-only input" {
    let p = fresh_parser()
    assert_eq(p.parse("   \n\t"), Ok([]))
}

test "parser handles unmatched delimiters" {
    let p = fresh_parser()
    assert(p.parse("(foo").is_err())
}
```

This is the canonical idiom for what other ecosystems use `subtest` / `t.Run` / `describe` for. Three flat tests give the runner three independent failures, each with its own name and stack frame, instead of one composite failure that masks which phase broke.

**Pattern 3 — shared effectful resources: `with` handlers around the body.** When all phases need the same effectful setup (database, mocked network, temp directory), put the `with` block inside each `test`, or factor it into a wrapper `fn` that takes the test body as a closure:

```blink
test "deposit then withdraw" {
    with mock_db(fixtures), capture_log([]) {
        let acct = open_account(1, "Test")
        assert_eq(deposit(acct, 500).unwrap().balance, 500)
        assert_eq(withdraw(acct, 200).unwrap().balance, 300)
    }
}
```

`with` handlers run their `exit(false)` on assertion failure (§4.7.2 / `Scoped` catchable-unwind), so transactional rollback, log capture, and temp-path cleanup all behave correctly across the unwind.

**Why no `subtest` primitive.** Adding `subtest` as either a stdlib HOF or a compiler-recognized block was deliberated and rejected. The shapes that go beyond `for_each` + flat `test` blocks all require either (a) a second catch-site for `panic` inside `test` (so siblings could continue after one fails), which would contradict §2.20's "panic is untracked divergence; only the test runner catches it" (a panic hook is not a catch) and §4.7.2's deferral of recoverable panics, or (b) sugar that adds language surface without expressivity gain. Future evidence-driven re-evaluation may reopen the question; the current evidence (no shipped feature missing it, `for_each` covers parametric, helper `fn` covers heterogeneous) is that the gap is documentation-shaped, not syntax-shaped.

**Panel vote: 5-1** (sys dissent for compiler builtin with static enumerability). See [DECISIONS.md](../DECISIONS.md) and [decisions/sub-tests.md](../decisions/sub-tests.md).

#### `debug_assert`

`debug_assert(cond: Bool, msg: Str = "")` is a compiler built-in. Unlike the four assertions of *Built-in Assertions*, it is available in all code, not only in `test` blocks. It is an `assert` that a debug build checks and a release build leaves out.

A build is a **debug build** when it is made with `--debug` (`blink build --debug`, `blink run --debug`), and every build that `blink test` makes is a debug build.

**Debug on.** In a debug build, `debug_assert(c, m)` is `assert(c, m)`, in every context. It has the same failure path, the same report and the same test record as `assert`. The failure message is `assertion failed: debug_assert(<cond>)`, where `<cond>` is the source text of `c`. When `m` is given, the message also holds `m`. The text `debug_assert(` in the message is stable, so a tool can tell this failure from the failure of an `assert`.

**Debug off.** In a build that is not a debug build, `c` is still checked by the typechecker: its types, its names and its effect rows count as they do in a debug build. The program does not evaluate `c` or `m`. The call is `()`.

```blink
fn check(n: Int) -> Bool {
    n > 0
}

fn main() ! IO {
    debug_assert(check(-1))
    io.println("done")
}
```

In a debug build, the report goes to stderr, `done` is not written, and the exit code is 101. In a build that is not a debug build, `check(-1)` does not run, stdout is `done` and the exit code is 0. `debug_assert(check)` does not compile in either build, because `check` is not a `Bool`.

**Outside a test.** A failed `debug_assert` ends the process with exit code 101, as a panic does (*No hook*, above), and `on_panic` gets it. The report is the report of a failed `assert`:

```blink
fn main() ! IO {
    let n = 3
    debug_assert(n > 5, "n is small")
    io.println("after")
}
```

With `--debug`, `after` is not written and the exit code is 101. stderr is:

```
assertion failed: debug_assert(n > 5)
  message: n is small
  n = 3
  --> app.bl:3:5
```

With a hook, the hook runs at that call, and `p.message` holds `assertion failed: debug_assert(n > 5)`. Without `--debug`, stdout is `after`.

**In a test.** A failed `debug_assert` is an assertion failure. The test runner marks the test as failed and runs the next test. The record is `"status": "failed"` with `"cause": "assertion"`, and it has the operand lines of an `assert` (*Sub-expression Values*, below):

```blink
test "u" {
    let n = 3
    debug_assert(n > 5)
}
```

```json
{"record": "test", "file": "app.bl", "name": "u", "status": "failed", "cause": "assertion", "assertion": "debug_assert(n > 5)", "introspection": [{"expr": "n", "value": "3"}], "omitted": [], "span": {"file": "app.bl", "line": 3, "col": 5}}
```

The record is not `"status": "panicked"`. A failed `debug_assert` is a test check, as a failed `assert` is.

**What it gets in each place.** A failed `debug_assert` in a debug build gets what a failed `assert` gets in the same place:

| Place | `assert(1 == 2)` | `debug_assert(1 == 2)` with `--debug` |
|-------|------------------|---------------------------------------|
| test body | `failed`, `cause: "assertion"` | `failed`, `cause: "assertion"` |
| `main`, no hook | report, exit code 101 | report, exit code 101 |
| `main`, with a hook | the hook runs | the hook runs |

Inside an `assert_panics` body, a failed `debug_assert` gets what a failed `assert` gets there. This section does not state that rule. If the rule for `assert` changes, the rule for `debug_assert` changes with it.

#### Assertion Failure Output

Assertion failures use **expression introspection** (Power Assert style). The compiler captures the source text, file/line/col, and decomposes sub-expressions to show their values:

```
assertion failed: assert(account.balance > minimum)
  account.balance = 450
  minimum = 500
  --> src/bank.bl:43:5
```

For `assert_eq` and `assert_ne`, the output uses left/right labels, and each value is rendered by `debug()`:

```
assertion failed: assert_eq(result, Ok(500))
  left:  Err(InsufficientFunds { deficit: 499 })
  right: Ok(500)
  --> src/bank.bl:44:5
```

For `assert_matches`, the output shows the actual value, rendered by `debug()`, and the expected pattern:

```
assertion failed: assert_matches(result, Err(BankError.InsufficientFunds))
  value:   Ok(500)
  pattern: Err(BankError.InsufficientFunds)
  --> src/bank.bl:45:5
```

When a custom message is provided, it appears as additional context:

```
assertion failed: assert_eq(result, Ok(500))
  message: after depositing 1000 into account A-42
  left:  Err(InsufficientFunds { deficit: 499 })
  right: Ok(500)
  --> src/bank.bl:44:5
```

The message expression is evaluated only on failure.

##### Sub-expression Values

For `assert(expr)`, the shape of `expr` sets which sub-expressions get a value line. The list of shapes is closed. Introspection goes one level deep: the compiler does not decompose an operand further.

| Shape of `expr` | Value lines |
|-----------------|-------------|
| Comparison: `a == b`, `a != b`, `a < b`, `a <= b`, `a > b`, `a >= b` | `a`, then `b` |
| Method call: `r.m(x, y)` | the receiver `r`, then each argument |
| Function call: `f(x, y)` | each argument |
| `!e` | the lines that `e` gets |
| `a && b`, `a \|\| b` at the top level | one `Bool` line for each operand that ran; the operands are not decomposed |
| Any other shape | no lines |

Arithmetic has no row of its own. In `assert(a + b == c)` the lines are `a + b` and `c`. A field access such as `account.balance` is one operand.

Each line is `<source text> = <value>`, and the value is rendered by `debug()` (§3.6.1 *Debug vs Display*). `Debug` quotes strings, so a `Str` value and an `Int` value never print the same. The lines come in source order. Each operand is evaluated once, left to right, as in the plain expression, and a line shows the value that the operator or the call received. The lines do not change what the program does.

```
assertion failed: assert(users.contains(name))
  users = ["ana", "bo"]
  name = "cy"
  --> tests/test_users.bl:8:5
```

```
assertion failed: assert(cart.is_open() && cart.total() > 0)
  cart.is_open() = true
  cart.total() > 0 = false
  --> tests/test_cart.bl:14:5
```

**Literal operands get no line.** A literal is one of these tokens: an `Int`, `Float`, `Char` or `Bool` literal, a `Str` literal with no interpolation, or a number literal with a unary `-`. The list is closed. A composite form, such as `[1, 2]`, `Point { x: 0, y: 0 }` or `Ok(500)`, is not a literal and keeps its line:

```
assertion failed: assert(account.balance > 500)
  account.balance = 450
  --> src/bank.bl:43:5
```

```
assertion failed: assert(result == Ok(500))
  result = Err(InsufficientFunds { deficit: 499 })
  Ok(500) = Ok(500)
  --> src/bank.bl:46:5
```

**An operand bound to a `mut` parameter gets no line.** This applies to the receiver of a mutating method (§3.2.2 *Construction and Mutability*) and to an argument bound to a `mut` parameter. The compiler does not bind that operand to a temporary. The call runs on the original place, as written. The callee signature decides this at compile time. The other operands of the call keep their lines:

```blink
trait Enqueue {
    fn try_push(mut self, job: Job) -> Bool
}

impl Enqueue for Queue {
    fn try_push(mut self, job: Job) -> Bool {
        // ...
    }
}

test "queue accepts the job" {
    let mut queue = Queue.new()
    let job = Job { id: 1 }
    assert(queue.try_push(job))     // a line for `job`; no line for `queue`
}
```

**An operand whose type has no `Debug` gets no value line.** The compiler decides this at typecheck, from the static type of the operand as written at the `assert` site and the bounds in scope. It never decides per instantiation. In `fn check[T: Eq](a: T, b: T) { assert(a == b) }`, `a` and `b` get no line, also when `T` is `Int`. There is no placeholder value and no compile error. In its place, the output shows one `note:` line for each such operand, after the value lines and before `-->`. The note text is fixed at compile time and has one of three forms:

| Static type of the operand | Note |
|----------------------------|------|
| A struct or enum that the package of the asserting module defines (the same test as the orphan rule, §3.6 *Trait Coherence*) | `note: <expr> not shown: <Type> has no Debug (add @derive(Debug))` |
| A type parameter | `note: <expr> not shown: <T> has no Debug bound` |
| Any other type: a type from another package, a function type, an opaque or FFI type, or a container whose element has no `Debug` | `note: <expr> not shown: <Type> has no Debug` |

`<Type>` and `<T>` are the static type as written at the `assert` site. A type parameter stays `T`. The derive hint appears only in the first form, where the type to change is the type that the note names.

```
assertion failed: assert(order.total.covers(limit))
  limit = 500
  note: order.total not shown: Money has no Debug (add @derive(Debug))
  --> src/shop.bl:21:5
```

```
assertion failed: assert(stock.contains(item))
  note: stock not shown: List[Item] has no Debug
  note: item not shown: Item has no Debug (add @derive(Debug))
  --> tests/test_inventory.bl:30:5
```

Which lines appear is decided at compile time from the source shape and static types; no runtime value changes the set of lines, except that a `&&`/`||` operand that did not run has no line. The `mut` rule and the `Debug` rule are static rules of this kind. They are not runtime exceptions.

**JSON output.** In `blink test --json`, the record for a failed `assert*` call carries these two fields, in addition to its other fields (§8.10 *Built-in Test Runner*):

- `introspection`: a list of `{"expr": <source text>, "value": <debug string>}`, one entry for each value line, in the same order. An operand with no line has no entry, not `null` and not a placeholder.
- `omitted`: a list of `{"expr": <source text>, "type": <static type as written>}`, one entry for each `note:` line, in the same order.

Both fields are always present. Each is `[]` when it has no entries.

```json
{"record": "test", "file": "src/shop.bl", "name": "order covers limit", "status": "failed", "cause": "assertion", "assertion": "assert(order.total.covers(limit))", "introspection": [{"expr": "limit", "value": "500"}], "omitted": [{"expr": "order.total", "type": "Money"}], "span": {"file": "src/shop.bl", "line": 21, "col": 5}}
```

**Panel vote:** Debug rendering, omission decided at typecheck, the fixed-set rule, the literal rule and the JSON fields 6-0. The `note:` line 5-1 (Minimalism dissented: a note is a stand-in one level up). The shape table 5-1 (Minimalism dissented: call rows make partial output the normal case). The note forms 6-0 after a 3-3 first round. See [decisions/power-assert-debug-rendering.md](../decisions/power-assert-debug-rendering.md).

The test runner distinguishes assertion failures (`"status": "failed"`) from unexpected panics (`"status": "panicked"`) in structured output, enabling CI to categorize "test found a bug" vs "test itself is broken."

**Panel vote: 4-1** for expression introspection. PLT dissented (left/right is structurally honest; introspection is ad-hoc compiler analysis). Majority: sub-expression values greatly improve debugging. See [DECISIONS.md](../DECISIONS.md).

#### Property-Based Testing

`prop_check` is a built-in for property-based testing. It generates random inputs based on the closure's parameter types and runs the body repeatedly.

```blink
test "sort is idempotent" {
    prop_check(fn(list: List[Int]) {
        assert_eq(sort(sort(list)), sort(list))
    })
}
```

`prop_check` is available in test blocks without import. The compiler infers generator strategies from parameter types. Run property tests specifically with `blink test --prop`.

A property body may use `?` directly — a fallible call inside the property is a first-class way to express "this must succeed for the property to hold." Because the property closure given as the direct argument of `prop_check` is elaborated like a test body (see *Error Propagation: `?` in Test Bodies* above), a propagated `Err` is reported as a property failure with the shrunk counterexample, not as a panic:

```blink
test "decoded bytes round-trip" {
    prop_check(fn(raw: List[U8]) {
        let decoded = decode(encode(raw))?
        assert_eq(decoded, raw)
    })
}
```

#### Duplicate Test Names

The compiler reports `DuplicateTestName` (E0851) when `blink check` reads the module, so `blink test` does not reach the C compiler. The primary span is the name literal of the later test, and a label marks the first. N tests of one name give N-1 diagnostics, each one pointing at the first test. The fix is a suggestion only, never machine-applicable: the compiler cannot know which test to rename. When the two spellings differ, a note shows the shared value.

The compiler still checks the body of the later test, so one run shows every error in it. This is error recovery only: the program does not compile and no test runs.

```blink
// Valid: a test name is not a binding, so it does not collide with `a`
fn a() -> Int { 1 }

test "a" { assert_eq(a(), 1) }
test "b" { assert_eq(a(), 1) }
```

```blink
// INVALID: compile error E0851
test "deposit" { assert(true) }
test "deposit" { assert(true) }    // error[E0851]: test `deposit` is declared twice in module `main`

test "ab" { assert(true) }
test "a\u{62}" { assert(true) }    // error[E0851]: the value of "a\u{62}" is "ab"
test.failing("ab", reason: "not built yet") { assert(false) }    // error[E0851]: `test.failing` shares the name space
```

```
error[E0851]: test `deposit` is declared twice in module `main`
 --> src/main.bl:2:6
  |
1 | test "deposit" { assert(true) }
  |      --------- first declared here
2 | test "deposit" { assert(true) }
  |      ^^^^^^^^^ declared again here
  |
  = help: give each test its own name
```

```
error[E0851]: test `ab` is declared twice in module `main`
 --> src/main.bl:2:6
  |
1 | test "ab" { assert(true) }
  |      ---- first declared here
2 | test "a\u{62}" { assert(true) }
  |      ^^^^^^^^^ declared again here
  |
  = note: both names have the value "ab"
  = help: give each test its own name
```

`blink explain E0851` gives the reason: the name of a test is its key in `blink test --filter` and in the test report.

#### Test Scope

Test blocks are top-level declarations in the same file as the code they test. Since one file = one module (§10.1), tests see **all items** in their module — both `pub` and private. No special scoping mechanism needed.

```blink
// auth/token.bl

fn hash_password(pwd: Str) -> Str {
    // private implementation detail
}

pub fn verify(pwd: Str, hash: Str) -> Bool {
    hash_password(pwd) == hash
}

// Test in the same file — can access private hash_password
test "hash_password produces consistent output" {
    let h1 = hash_password("secret")
    let h2 = hash_password("secret")
    assert_eq(h1, h2)
}

test "verify rejects wrong password" {
    assert(!verify("wrong", "expected_hash"))
}
```

The scoping rule is simple: a `test` block in a file sees everything in that file's module, same as any `fn` in the file. No special visibility modifiers needed. To test private internals, put the test in the same file as the implementation.

#### Discovery & Filtering

Tests are discovered at compile time — the compiler knows every `test` block's name, module path, file location, and tags.

```blink
@tags("slow", "integration")
test "full order flow" {
    with mock_db(fixtures), mock_payment() {
        let result = place_order(sample_order())
        assert(result.is_ok())
    }
}
```

The `@tags(...)` annotation attaches string tags to a test block for structured filtering. Tags are compile-time metadata. They exist only in a test build, with the test bodies.

**CLI filtering:**

```sh
blink test                           # run all tests
blink test --filter "deposit"        # name substring match
blink test auth/                     # run tests in auth/ module path
blink test --tag unit                # run tests tagged "unit"
blink test --tag slow --exclude      # run all tests EXCEPT tagged "slow"
blink test --prop                    # run property tests only
blink test --json                    # structured JSON output
```

**Panel vote: 4-1** for annotation tags. AI/ML dissented (tags are metadata LLMs forget; name conventions suffice). Majority: structured tag filtering is day-one CI infrastructure; without it, teams hack naming conventions. See [DECISIONS.md](../DECISIONS.md).

#### Skipping Tests

Blink provides two skip mechanisms for two fundamentally different use cases: compile-time unconditional skip via annotation, and runtime conditional skip via built-in function.

**`@skip` annotation — unconditional, compile-time:**

```blink
@skip
test "not implemented yet" {
    assert_eq(unimplemented_feature(), 42)
}

@skip("waiting on async support")
test "async test" {
    // ...
}
```

`@skip` takes an optional reason string. The compiler still type-checks the test body (catching errors in skipped tests during refactors), but the test runner does not execute it. Skipped tests appear in output with status `"skipped"`.

When both `@tags` and `@skip` are present, `@tags` comes first:

```blink
@tags("integration")
@skip("DB migration pending")
test "full order flow" {
    // ...
}
```

**`skip()` function — conditional, runtime:**

```blink
test "platform specific" {
    if !is_linux() {
        skip("only runs on Linux")
    }
    assert(check_platform_feature())
}
```

`skip(reason: Str) -> Never` is a built-in available in test blocks. It unwinds to the test runner (same machinery as assertion failure panics) and marks the test as `"skipped"` with the given reason. Use `skip()` for decisions that depend on runtime state: platform detection, environment variables, feature flags. Like assertion failure, `skip()` is a catchable unwind in the sense of §4.7.2 — `Closeable.close()` and `Scoped.exit(false)` run for any in-scope resources before the test runner records the skip. A test that allocates a temp directory and then `skip()`s on platform mismatch will release the temp directory. If a cleanup that runs during the skip fails an assertion, the test is `failed` and the skip reason is dropped (§4.7.2, *Cleanup that fails an assertion*).

**When to use which:**

| Situation | Mechanism |
|-----------|-----------|
| WIP / not yet implemented | `@skip("reason")` |
| Broken, will fix later | `@skip("reason")` |
| Platform-specific | `skip()` with condition |
| Requires specific environment | `skip()` with condition |

**JSON output for skipped tests:**

```json
{"record": "test", "file": "tests/test_async.bl", "name": "async test", "status": "skipped", "reason": "waiting on async support"}
```

Both `@skip` and `skip()` produce the same `"skipped"` status in JSON output. The `"skipped"` count in the summary reflects both.

**Panel vote: 3-2** for both mechanisms. PLT and AI/ML dissented (wanted `@skip` only — Principle 2 concern). Majority: compile-time and runtime skips are fundamentally different evaluation times; conflating them forces either losing static skipping at compile time or losing runtime conditional skipping. See [DECISIONS.md](../DECISIONS.md).

#### Doc-Tests

Code examples in `///` doc comments are compiled and run as tests:

```blink
/// Parses a string to an integer.
///
/// ```
/// assert_eq(parse_int("42"), Ok(42))
/// assert_eq(parse_int("nope"), Err(ParseError))
/// ```
fn parse_int(s: Str) -> Result[Int, ParseError] {
    // ...
}
```

Doc-tests verify that documentation stays in sync with implementation. They are run by `blink test` alongside regular test blocks.

#### Rules Summary

- `test` is a keyword — first-class syntax, not a macro or library
- Test names are static `Str` literals (no interpolation)
- A test block is a root, as `main` is: it holds every built-in effect that `main` holds, plus `State`, `Async` and `Arena`. A `with` in the test body overrides a root handler. A user-declared effect needs a `with` (E0539)
- `?` operator is valid inside a test body — the body is implicitly elaborated to `Result[(), TestError]`. `TestError` is sealed; `Display[E]` is required at each `?` site. No annotation form (`test "name" -> Result[...] { }`) exists or will be added
- Four built-in assertions: `assert`, `assert_eq`, `assert_ne`, `assert_matches`
- All assertions accept an optional trailing `Str` message for context
- `assert_matches` takes a pattern (not an expression) as its second argument
- `assert_panics { ... }` (optional `matching: Str` substring) asserts the block panics — a compiler-recognized block, test-only, valueless, non-nestable
- Assertion failure panics (unwind to test runner, expression introspection on failure)
- `panic(msg: Str) -> Never` available everywhere — untracked divergence, not an effect. An uncaught panic exits with code 101, or calls the hook that `main` installs with `with on_panic(f)` (one hook, in `main` only)
- Test runner distinguishes assertion failures from unexpected panics in JSON output
- `prop_check` built-in for property-based testing
- Tests in a file see all items (pub and private) in that file's module
- `@tags(...)` annotation for structured filtering
- `@skip` annotation for unconditional compile-time skip (body still type-checked)
- `skip(reason: Str) -> Never` built-in for conditional runtime skip
- Exist only in a test build
- JSON structured output via `blink test --json`

### 2.21 Const Declarations

The `const` keyword declares compile-time constants. Unlike a module-level `let`, whose value is set when the program starts, `const` bindings are evaluated by the compiler during compilation and their values are fixed at compile time. The right-hand side must be a **const expression**.

```blink
const MAX_RETRIES = 5
const TIMEOUT_MS = 30 * 1000
const API_VERSION = "2.1.0"
const DEFAULT_HOST = "0.0.0.0"
const MAX_PAYLOAD = 1024 * 1024 * 10
const DEBUG = false
```

#### Const Expressions

A **const expression** is built from a closed set of operations that the compiler can evaluate without executing the program:

| Category | What's Allowed | Examples |
|----------|---------------|----------|
| Scalar literals | `Int`, `Float`, `Str`, `Bool`, `Char`, `None` | `42`, `3.14`, `"hello"`, `true`, `'x'`, `None` |
| Arithmetic | `+`, `-`, `*`, `/`, `%`, unary `-` | `1024 * 64`, `TIMEOUT / 3` |
| Boolean | `&&`, `\|\|`, `!` | `true && !DEBUG` |
| Comparison | `==`, `!=`, `<`, `>`, `<=`, `>=`, on scalar operands (`Int` and the sized integers, `Float`, `Str`, `Bool`, `Char`) | `MAX > 0` |
| Const references | Other `const` bindings by name, and type-scoped constants (§2.12.3) | `MAX_PAYLOAD * 2`, `MsgFlags.NONE` |
| Struct literals | Struct construction with all-const fields | `ServerConfig { port: 8080 }` |
| Enum variants | Variant construction with const payloads | `LogLevel.Info`, `Some(42)` |
| Tuple literals | Tuple construction with all-const elements (§3.8) | `(1, MAX_RETRIES)` |
| Projection | A field (`.name`) or tuple element (`.0`) read from a const value | `DEFAULT_CONFIG.port`, `PAIR.0` |
| Fn names | A name that is a function value with no receiver (see *Fn Names* below) | `default_error_handler`, `Duration.ms` |
| Empty list literal | `[]`, in a keyword default or a struct field default only (see below) | `xs: List[Int] = []` |

**The empty list literal.** `[]` is a const expression in a keyword default (§2.13) and in a struct field default (§2.14), and nowhere else. It is allowed at any depth inside the default, such as the element of a tuple or the field of a struct literal. It is not allowed in a `const` declaration or in a range pattern bound, at any depth. A `List` is a shared cell (§3.6 *Shared cells*), so a `const` that held one would be a shared mutable global. A default has no such problem, because each fill builds a new value: a new empty list at each call that omits the argument, and at each construction that omits the field. A list literal with elements is not a const expression. In a `const` declaration, the error for `[]` names the two places where `[]` is allowed.

```blink
type Batch {
    ids: List[Int] = []                  // OK
    slot: (Int, List[Int]) = (0, [])     // OK: each `Batch {}` gets a new list
}

const EMPTY = []                         // error[NonConstExpr]: `[]` is const only in a keyword default or a field default
const SLOT = (0, [])                     // error[NonConstExpr]: the same rule inside a tuple
```

What is **not** a const expression:

- Function calls: `some_fn()` — even pure functions
- Method calls: `"hello".len()` — methods are function calls
- `let` bindings: referencing a `let` variable is not const
- Collection constructors: `Map.new()`, `Set.new()`, `List.with_capacity(n)` — these allocate
- Mutable state: anything involving `let mut`
- A foreign constant (§9.1, *`@ffi let` — Foreign Constants*), alone or in an expression: `const BAD_SIG = SIGBUS` is `NonConstExpr`. The target's C compiler sets its value, so the compiler cannot evaluate it. The help names the foreign constant as the cause and does not tell the author to make it a `const`.
- An operator on a user type: `MsgFlags.PEEK | MsgFlags.WAITALL`. The operator is a call to a trait impl (§3.6), so §2.21 does not admit it. To use a combination as a default, declare it as its own constant.
- A comparison whose operands are not scalars, such as two tuples or two structs. Compare the elements instead.
- A function literal: `fn(x: Int) -> Int { x }`. Declare a named `fn` and use its name.
- A method read from a value: `p.show`. It holds its receiver, so it is not a fixed value.

```blink
// Valid const expressions
const BUFFER_SIZE = 1024 * 64
const ENABLED = true && !DEBUG
const HALF_TIMEOUT = TIMEOUT_MS / 2
const PAIR = (1, MAX_RETRIES)
const FIRST = PAIR.0                // projection on a const value
const SAME = PAIR.0 == 1            // comparison of two scalars

// NOT valid — compile errors
// const BAD1 = "hello".len()       // error[NonConstExpr]: method calls not allowed
// const BAD2 = compute_max()       // error[NonConstExpr]: function calls not allowed
// const BAD3 = some_let_binding    // error[NonConstExpr]: `let` bindings are not const
// const BAD4 = (1, [1])            // error[NonConstExpr]: a list literal with elements is not const
// const BAD5 = PAIR == (1, 5)      // error[NonConstExpr]: comparison is const only on scalars; compare the elements
// const BAD6 = DEFAULT_HOST.len()  // error[NonConstExpr]: a method call on a const value is not const
```

**Purity does not imply constness.** A pure function (no `!` annotation) is effect-free at runtime, but is not const-evaluable. Const evaluation is a separate, narrower concept — it means "the compiler can compute this during compilation using a fixed set of total operations." Extending to `const fn` is a potential v2 feature; v1 keeps the boundary syntactically obvious.

#### Struct and Enum Constants

Struct literal syntax and enum variant construction are const-eligible when all field values are themselves const expressions. Struct field defaults from the type definition are used for omitted fields (those defaults are already required to be const).

```blink
type LogLevel {
    Debug
    Info
    Warn
    Error
}

const DEFAULT_LOG_LEVEL = LogLevel.Info

type ServerConfig {
    host: Str = "0.0.0.0"
    port: Int = 8080
    max_retries: Int = MAX_RETRIES
    debug: Bool = false
}

// All fields are const — valid
const DEFAULT_CONFIG = ServerConfig {
    host: "localhost"
    port: 3000
    debug: true
}

// Omitted fields use their (const) defaults — also valid
const PROD_CONFIG = ServerConfig {
    host: "0.0.0.0"
    port: 443
}
```

Only struct **literal** syntax (`Type { field: value }`) is const. Constructor functions like `Type.new()` are function calls and are not const, even if they return the same value.

A projection reads one part of a const value, so one value can feed several constants and defaults:

```blink
const PORT = DEFAULT_CONFIG.port                // 3000

type Probe {
    port: Int = DEFAULT_CONFIG.port             // OK: a field default
}
```

#### Fn Names

A name is a const expression when it is a function value with no receiver. §3.4 says which names are function values: a declared `fn` (`handle`, `http.handle`), a type-scoped or associated function (`Duration.ms`, §3.4 *A type-scoped or associated function named as a value*), a trait-qualified method (`Display.display`, §3.4 *A trait-qualified method named as a value*) and a payload variant (`Some`, §3.4 *A payload variant named as a value*). Each name that §3.4 makes a function value is also a const expression; this section keeps no list of its own. A method read from a value (`p.show`) holds its receiver and is not a const expression. A function literal is not a const expression either.

The name keeps its type, effect row included. Const means that the value is fixed when the program compiles, not that it has no effects: a call through the constant performs the effects of the function, and the caller must handle them as for a direct call.

A generic function, and a trait-qualified method, needs an expected type that fixes each type parameter (§3.4 *A generic function named as a value*). With no expected type, the error is `CannotInferType` (E0301).

```blink
import std.http.{Request, Response}

type ServerError {
    Internal(msg: Str)
}

fn default_error_handler(req: Request, err: ServerError) -> Response {
    match err {
        ServerError.Internal(msg) => Response.new(500, msg)
    }
}
fn log_line(s: Str) ! IO { io.println(s) }
fn identity[T](x: T) -> T { x }

const ON_ERROR = default_error_handler                  // OK
const LOG = log_line                                    // OK: type `fn(Str) ! IO`
const ID: fn(Int) -> Int = identity                     // OK: the annotation fixes `T`
const SHOW: fn(Int) -> Str = Display.display            // OK: the annotation fixes `Self`
const WRAP: fn(Int) -> Option[Int] = Some               // OK

type Server {
    error_handler: fn(Request, ServerError) -> Response = default_error_handler    // OK: a field default
}

fn retry(*, on_fail: fn(Str) ! IO = log_line) ! IO {   // OK: a keyword default
    on_fail("retrying")
}

const ID2 = identity                                    // error[CannotInferType]: nothing fixes `T`
const SQ = fn(x: Int) -> Int { x * x }                  // error[NonConstExpr]: a function literal is not const
                                                        // help: declare `fn sq(x: Int) -> Int { x * x }` and use `sq`
const EQ = log_line == log_line                         // error[TypeError]: fn types have no `==`
```

#### Where Const Expressions Are Required

Const expressions are evaluated in five contexts:

1. **`const` declarations** — the RHS must be a const expression
2. **Struct field defaults** — `type Foo { x: Int = <const> }`
3. **Keyword argument defaults** — `fn f(*, x: Int = <const>)`
4. **Range pattern bounds** — `match n { 1..=MAX => ... }`. A bound is a literal or the name of a `const`, not an expression (§3.5 *Range Patterns*).
5. **Module-level `let` initializers** — each const expression in a static expression (§2.12.1)

A foreign constant (§9.1, *`@ffi let` — Foreign Constants*) is not a const expression in any of these contexts. It is allowed as a bare leaf in contexts 3 and 5, because the compiler needs no value there: a keyword default is filled only at a call, and a module-level `let` initializer is static, not const. It is an error in contexts 1, 2 and 4: `NonConstExpr` for a `const` and for a struct field default, and `RangeBoundNotConst` (E0323) for a range pattern bound.

```blink
// Struct field defaults — const expressions
type RetryConfig {
    max_retries: Int = MAX_RETRIES
    backoff_ms: Int = TIMEOUT_MS / MAX_RETRIES
    timeout_ms: Int = 60 * 1000
}

// Keyword arg defaults — const expressions
fn connect(url: Str, *, timeout: Int = TIMEOUT_MS, retries: Int = MAX_RETRIES) ! Net.Connect {
    // ...
}

// Range pattern bounds — a const name
fn classify(code: Int) -> Str {
    match code {
        0 => "zero"
        1..=MAX_RETRIES => "retry range"
        200..=299 => "success"
        _ => "other"
    }
}
```

#### Const Evaluation Must Succeed

The compiler evaluates each const expression in the five contexts above. If an operation in that evaluation would panic at run time, the program does not compile, and the error is `ConstEvalPanic` (E0546). This covers integer `/` and `%` by zero (§3.6, *Integer Division*), signed `MIN / -1`, and integer overflow (§3.2, *Overflow behavior*). The rule is the same in each context. An `assert_panics` body (§2.20) does not change it, because a compile error is not a run-time panic.

```blink
const SHARDS = 0
const PER_SHARD = 1024 / SHARDS                // error[ConstEvalPanic]: division by zero
const TOO_BIG = 9223372036854775807 + 1         // error[ConstEvalPanic]: Int overflow

type Pool {
    size: Int = 64 % SHARDS                     // error[ConstEvalPanic]: division by zero
}

let share = 100 / SHARDS                        // error[ConstEvalPanic]: division by zero
let sizes = [1, 64 % SHARDS]                    // error[ConstEvalPanic]: division by zero, at the list element
```

A module-level `let` or `let mut` initializer is a static expression (§2.12.1). The rule applies to each const expression in it: the whole initializer, a list or tuple element, a struct field, a variant payload, and a `const` reference. The body of a function literal or of a handler clause is not part of the initializer and does not run at initialization, so the rule does not reach it. A literal that is out of range is E0318, not E0546, as in the other contexts (§3.2, *Integer literal range*).

The error points at the subexpression that fails. It has one `note:` for each `const` reference that leads to the failing value, so the reader can find the const that holds the 0:

```
error[ConstEvalPanic]: this const expression panics when the compiler evaluates it
  --> config.bl:2:19
   |
 2 | const PER_SHARD = 1024 / SHARDS
   |                   ^^^^^^^^^^^^^ division by zero
   |
note: `SHARDS` is 0
  --> config.bl:1:7
   |
 1 | const SHARDS = 0
   |       ^^^^^^
```

Outside the five contexts, a zero divisor is not a compile error: a local `let a = 10 / 0` in a function body compiles and panics at run time. §3.6 *Integer Division* gives the warning for a literal zero divisor. Overflow is the same: outside the five contexts, a local `let bad: I8 = 127 + 1` compiles and panics at run time, and §3.6 *Literal arithmetic overflow* gives the warning. The warnings W0704 and W0708 do not fire in a const context, so they do not fire in a module-level initializer.

#### Visibility

`const` declarations support `pub` for export, same as `let`:

```blink
pub const API_VERSION = "2.0"
pub const DEFAULT_PORT = 8080

const INTERNAL_LIMIT = 1000  // private to module
```

There is no `const mut` — constants are inherently immutable. `const mut` is a compile error (E1102).

#### Module-Level `let` vs `const`

`const` and `let` at module level serve different purposes:

| | `const` | `let` |
|-|---------|-------|
| Evaluation | Compile time | Compile time for const parts; program start for the rest |
| RHS | Must be const expression | Must be static expression (§2.12.1) |
| Mutability | Never | `let mut` allowed |
| `pub` export | Yes | Yes (immutable only) |

Module-level `let` holds module state. Its initializer must be a static expression (§2.12.1). That set is wider than the const expressions: it adds list and tuple literals, empty-collection constructors, function literals and handler literals. No other call is static.

```blink
// Compile-time constant
const MAX_RETRIES = 5

// Module state: a static initializer, set before `main` runs
let mut request_count = 0
let mut seen: Map[Str, Int] = Map.new()
```

The compiler folds const expressions at compile time. Arithmetic like `1024 * 64` gives `65536`, and struct consts have all fields resolved.

#### Error Codes

| Name | Code | Description |
|------|------|-------------|
| `NonConstExpr` | E0533 | A `const` right-hand side, a struct field default, or an expression inside a keyword default is not a compile-time constant |
| `ConstMutForbidden` | E1102 | `const` binding cannot be `mut` |
| `NonConstParamDefault` | E0532 | A parameter default is not a const expression |
| `RangeBoundNotConst` | E0323 | A range pattern bound is not a const expression |
| `ConstEvalPanic` | E0546 | Evaluation of a const expression would panic: integer `/` or `%` by zero, signed `MIN / -1`, or overflow |
| `NonInitExpr` | E1129 | Initializer of a module-level `let` or `let mut` is not a static expression (§2.12.1) |

```
error[NonConstExpr]: expression is not a compile-time constant
  --> server.bl:5:15
   |
 5 | const BAD = compute_max()
   |             ^^^^^^^^^^^^^ function calls are not allowed in const expressions
   |
   = help: const expressions allow: literals, arithmetic, boolean ops, comparisons,
           references to other `const` bindings, struct literals, and enum variants
```

A foreign constant gets the same code with a help that names the cause:

```
error[NonConstExpr]: expression is not a compile-time constant
  --> signals.bl:4:17
   |
 4 | const BAD_SIG = SIGBUS
   |                 ^^^^^^ `SIGBUS` is a foreign constant: the target's C headers set its value
   |
   = help: use `SIGBUS` in a function body, or in a module-level `let`
```

**Panel vote:** Const expression scope (literals + arithmetic) 5-0 unanimous. `const` keyword required 3-2 (PLT/DevOps/AI for `const`; Sys/Web for inferred `let`). Struct literals with const fields 3-1-1 (PLT/DevOps/AI for struct literals; Web for nested structs; Sys for scalars-only). Compiler-evaluated emit literals 5-0 unanimous. Tuples, projection and fn names 6-0, scalar-only comparison 5-1 (Sys for tuple comparison); see [rationale](../decisions/const-tuples-and-fn-names.md). See [DECISIONS.md](../DECISIONS.md).

### 2.22 Evaluation Order

An expression evaluates its operand sub-expressions exactly once, one at a time, left to right in written order. A read of a variable is an evaluation at its written position. Each operand finishes, side effects and panics included, before the next starts. If one exits early through `?` or a panic, the operands after it are not evaluated, and the expression does not perform its operation. Otherwise the expression then performs its own operation.

The forms whose semantics decide which sub-expressions run evaluate only the parts their sections select, and in the same relative order. The list is closed:

- `&&` and `||` (§2.19): the right operand runs only as short-circuit selects it.
- `??` (§3.5): the default runs only when the left side is `None`.
- `if` (§2.9) and `match` (§3.5), arms and guards: the condition or scrutinee runs first; then only the selected arm, and the guards tried before it, in written order.
- Loops, `while`, `loop` and `for` (§2.10, §2.11): the condition and the body run zero or more times. Each run follows this rule again.

A closure literal is a value. Making it does not run its body; the body runs at each call, under this rule at that call. A block expression is an ordinary operand: in `f({ tick(1) }, tick(2))` the block runs first.

An implementation may evaluate in another order only when no program can observe the difference. Observable means output, the value of any binding (including a `let mut` binding written through a closure, §2.8), which panic occurs, and whether evaluation terminates. An empty effect row is not enough to reorder: effect rows do not record writes to captured `let mut` bindings or overflow panics (§3).

#### What each form evaluates

These follow from the rule. They are not extra rules.

- **Call:** the callee, when it is an expression, then the receiver of a method call, then the arguments as written. Keyword arguments run in written order, not declaration order, and bind to their parameters after all of them are evaluated. When the method declares `mut self`, the receiver is a place: the call finds the place, runs the arguments, and then the body works on the value that the place holds at that time (§3.6 *Writes Through `mut self`*). Omitted keyword arguments take const defaults (§2.21), so their placement cannot be observed.
- **Operator:** left operand, then right operand, then the trait method. `x + y` is `Add.add(x, y)` (§2.19), so the call rule covers it.
- **Range:** `lo..hi` and `lo..=hi` are operators, so the rule covers them. The start runs, then the end, once each, when the range value is created. A `for` loop does not run them again on each turn, and a range passed as an argument runs them before the call (§2.10 *Ranges*).
- **Literal:** list elements and spreads (§2.16), tuple elements, struct-literal fields and variant payloads, as written. Struct-literal fields run in written order, not declaration order.
- **Interpolation:** holes left to right. Each hole's value is appended before the next hole starts. In a template literal `t"..."` (§2.4.3) the values list is built in the same order.
- **`with` items:** left to right, as §4.7 *Disambiguation rules* states.
- **Assignment `place = rhs`:** see *Assignment places* below.

```blink
fn f(*, a: Int, b: Int) -> Int { a + b }

fn tick(n: Int) -> Int {
    io.println("{n}")
    n
}

fn main() {
    let _ = f(b: tick(2), a: tick(1))   // prints 2, then 1: written order
    let _ = tick(3) + tick(4)           // prints 3, then 4
    io.println("{tick(5)} {tick(6)}")   // prints 5, 6, then "5 6"
    for i in tick(7)..tick(9) { }      // prints 7, then 9, once; the loop runs twice

    let mut n = 0
    let bump = fn() -> Int {
        n = n + 1
        n
    }
    io.println("{bump() + n * 100}")    // 101: n is read after bump() returns
    io.println("{bump()} {bump()}")     // "2 3"
}
```

An element write is a method call, so the call rule orders it. The arguments run before the method, and the method checks bounds when it runs:

```blink
fn fill() -> Int {
    io.println("fill")
    7
}

fn main() {
    let mut xs = [1, 2, 3]
    xs.set(10, fill())   // prints "fill", then panics: `set` runs after its arguments
}
```

#### Assignment places

A place is a `let mut` binding, `self` in a `mut self` method (§3.6 *Writes Through `mut self`*), or a field path `s.f.g` whose root is one of these. Each step of a field path names a struct field (`s.f`) or a tuple field (`t.0`), so a path such as `s.f.0` has no sub-expressions that have effects or can fail. No step goes through a `Ptr`: for `p: Ptr[S]`, `p.f = v` is not an assignment to a place, and the help calls `write` on the same path (§9.1.3, *Writes that are not to a place* below). `place = rhs` evaluates `rhs`, then reads the root, then stores. So a write that `rhs` makes to the same binding, through a closure, is not lost. Storage the compiler shares between values is never a place. A feature that adds places must keep that rule (§3.6.1 *Clone Semantics*). A store to a place is rule 1 of E0601 (§9.1.1 *Scope tags*).

```blink
type Stats {
    count: Int
    total: Int
}

fn main() {
    let mut s = Stats { count: 0, total: 0 }
    let record = fn() -> Int {
        s.count = s.count + 1
        5
    }
    s.total = record()
    io.println("{s.count} {s.total}")   // "1 5": the store reads s after record() returns
}
```

An index is not a place. Blink has no index operator (§2.6), so `xs[i] = v` and `xs[i] += v` are `error[NoIndexOperator]` (E0313, §3.4 *Postfix Brackets That Are Not a Type Application*). An element write is a method call: `List.set`, `Bytes.set` or `Map.insert`. The call rule orders it, as the `xs.set(10, fill())` example under *What each form evaluates* shows.

Compound assignment `place op= rhs` reads the place's current value, then evaluates `rhs`, applies `op`, and stores the result to the same place (§2.19).

```blink
fn main() {
    let mut n = 1
    let bump = fn() -> Int {
        n = n + 10
        0
    }
    n += bump()
    io.println("{n}")     // 1: n is read (1) before bump() runs, then 1 + 0 is stored
}
```

The formatter never reorders arguments, struct-literal fields or list elements, because their written order is their evaluation order (§2.13).

**Why not "unspecified".** C leaves argument order unspecified, and the C compilers Blink targets differ. An unspecified order would give one Blink program different output under gcc, clang and zig cc. No diagnostic can find the order-sensitive cases, because effect rows do not record writes to captured `let mut` bindings or overflow panics. That is under-determined behaviour with no error, which Blink rejects (§3.4, `E0301`).

**Panel vote: 6-0** on each point: written order everywhere, the closed list, compound assignment, the formatter rule, and assignment places. See [decisions/argument-evaluation-order.md](../decisions/argument-evaluation-order.md).

#### Writes that are not to a place

The left side of `=` or `op=` must be a place. When it is not, the compiler checks four cases in this order and reports only the first that applies. So the help is always the last fix the line needs:

1. **A step goes through a `Ptr`.** `error[NotAPlace]` (E0611). The `Ptr` can be the root (`p.f = v` for `p: Ptr[S]`) or a field in the middle of the path (`s.p.f = v` for `s.p: Ptr[S]`). The root kind does not matter: a `let`, a `let mut` and a parameter all give E0611.
2. **The root is a temporary**, such as a call result: `mk().x = 5`. `error[NotAPlace]` (E0611). No name reaches the value, so the store is lost. To find the root, strip the parentheses and the field steps from the left side. If what is left is not a name, it is a temporary. Sometimes no field step is left, and the whole left side is the temporary: `mk() = c`, `1 = 2`, `a + b = 3`, `(a, b) = (b, a)`. A tuple literal and a struct literal are temporaries too, so `(a, 2).0 = 5` and `C { x: 1 }.x = 5` are case 2. A name in parentheses is still that name: `(a) = 3` and `(a).x = 1` are places.
3. **The root is a parameter**, plain `self` included. `error[ParamAssign]` (E0612, §3.6 *Mutable Parameters*). `self` in a `mut self` method is a place, so this case does not apply to it. In a closure or handler inside that method, it does (§3.6 *Writes Through `mut self`*).
4. **The root is an immutable binding.** `error[MutationRequiresMut]` (E0610, §3.2.2 *Construction and Mutability*).

When two cases apply, the first one in the list wins. For `mk().p.f = v` case 1 wins, and the help is `mk().p.f.write(v)`. For `fn f(p: Ptr[S]) { p.f = 1 }` case 1 wins over case 3. A `Ptr` write is legal through a plain `let`, a parameter or a temporary (§3.6 *What `mut self` covers*), so "add `mut`" or "copy it to a new name" would not fix the line.

**A write through a `Ptr`.** The fix calls `write` on the same path (§9.1.3 *Field access on `Ptr[@ffi.struct T]`*), at any depth of embedded fields: `p.a.b = v` gets `p.a.b.write(v)`. One case changes the path. When the path steps through a `Ptr` field of a field address, a field address cannot go on through that field, so the fix loads the pointer with `.read()` after that field: `h.q.b = v` gets `h.q.read().b.write(v)`. A `Ptr` value at the root of the path is not such a field, so `s.p.f = v` for a value `s` still gets `s.p.f.write(v)`.

```blink
p.a.b = v      // fix: p.a.b.write(v)
h.q.b = v      // fix: h.q.read().b.write(v)   (`q` is a `Ptr` field of `h: Ptr[Holder]`)
s.p.f = v      // fix: s.p.f.write(v)          (`s` is a value; `s.p` is a `Ptr` value)
```

`place = rhs` runs `rhs` and then reads the root, but `write` declares plain `self`, and a call to such a method reads its receiver before its arguments (*What each form evaluates*). So `p.f.write(rhs)` reads `p` before `rhs` runs, and when `rhs` changes `p` through a closure, the two forms store to different memory. The fix keeps the order of `place = rhs`:

- **`rhs` is inert:** a literal, a name, or a field path of names (`cfg.limit`). It has no operator, call or other sub-expression, so it cannot run code. The machine-applicable fix writes `p.f.write(rhs)`.
- **Any other `rhs`, when the assignment is a statement in a block:** the machine-applicable fix binds `rhs` to a new name on the line before, with the type of the field, and then writes the name: `let v: T = rhs` and `p.f.write(v)`. The name is one that is not in scope at that line.
- **Otherwise**, for example the body of a match arm with no braces: help only. The help shows the two-line form.

`p.f op= rhs` through a `Ptr` gets help only, in every case: `p.f.write(p.f.read() op rhs)`. A note says this is a read and then a write, not one atomic step.

**The type of the new name.** `T` is the type of the field at that `Ptr` type, not the inferred type of `rhs`. `place = rhs` gives `rhs` the type of the place as its expected type. A `let` gets no expected type from the later `write`, so only the annotation keeps the meaning of the original line:

```blink
import blink.ffi

@ffi.struct(header: "sys/uio.h", name: "iovec")
type IoVec {
    iov_base: Int
    iov_len: U64
}

fn main() {
    with ffi.scope() as s {
        let p = s.alloc[IoVec]()
        // fix for: p.iov_len = 18446744073709551615 - 1
        let iov_len: U64 = 18446744073709551615 - 1
        p.iov_len.write(iov_len)
        io.println("{p.iov_len.read()}")
    }
}
```

With no `: U64`, the literal takes the type `Int`, and the `let` is `IntLiteralOutOfRange`. The annotation also keeps an error that the original line gave. For `p.x = n + 1` with `n: Int` and a field `x: I8`, the fix `let x: I8 = n + 1` reports `cannot assign Int to I8` at the `let`.

The fix prints a spelling of `T` only when every name in it, generic arguments included, resolves at the fix line to the same type, by the lookup that the type checker uses. The fix never adds an import. The compiler tries the spellings in this order and prints the first that resolves:

1. **The checker's form of `T`.** A name that resolves prints as it is. An alias prints as the alias if the alias resolves at the line, and as its target if only the target resolves.
2. **The qualified form**, for a bare name that does not resolve at the line when the name of its module does: `inner.Inner`.
3. **No spelling resolves.** The fix is help only. A note comes first and names the import to add. Then the two help lines show the type with its home module: `let i: inner.Inner = mk()`, then `p.i.write(i)`. A private type with no public path has no such spelling, so the help gives the type in words.

```blink
import blink.ffi
import inner
import inner.{Outer, mk}

fn main() {
    with ffi.scope() as s {
        let p = s.alloc[Outer]()
        // fix for: p.i = mk()
        // `inner` declares `Inner`, `Outer { i: Inner }` and `mk`; `Inner` is not selected
        let i: inner.Inner = mk()
        p.i.write(i)
    }
}
```

When the file has no `import inner`, no spelling resolves. The help names the import first:

```
error[NotAPlace]: cannot assign through a `Ptr`
 --> main.bl:7:5
  |
7 |     p.i = mk()
  |     ^^^ `p` is a `Ptr[Outer]`
  |
  = note: a field behind a `Ptr` is not a place; write it with `.write()`
  = note: the right side runs before `p` is read, so the fix keeps it on its own line
  = note: the type of `Outer.i` is `Inner (inner)`; add `import inner` first
  = help: `let i: inner.Inner = mk()`, then `p.i.write(i)`
```

```blink
@ffi.struct(header: "poll.h", name: "pollfd")
type PollFd { fd: I32, events: I16, revents: I16 }
```

```
error[NotAPlace]: cannot assign through a `Ptr`
 --> poll.bl:7:5
  |
7 |     p.events = next_events()
  |     ^^^^^^^^ `p` is a `Ptr[PollFd]`
  |
  = note: a field behind a `Ptr` is not a place; write it with `.write()`
  = note: the right side runs before `p` is read, so the fix keeps it on its own line
  = help: `let events: I16 = next_events()`, then `p.events.write(events)`
```

```
error[NotAPlace]: cannot assign through a `Ptr`
 --> stats.bl:9:5
  |
9 |     c.hits += 1
  |     ^^^^^^ `c` is a `Ptr[Counter]`
  |
  = note: this is a read and then a write, not one atomic step
  = help: `c.hits.write(c.hits.read() + 1)`
```

**A temporary root.** The help says to bind the value first. There is no machine-applicable fix:

```
error[NotAPlace]: cannot assign to a temporary value
 --> cfg.bl:4:5
  |
4 |     mk().x = 5
  |     ^^^^ no name holds this value, so the store is lost
  |
  = help: bind it first: `let mut c = mk()`, then `c.x = 5`
```

A path that starts in a literal gets the same help: `(a, 2).0 = 5` gets "bind it first: `let mut t = (a, 2)`, then `t.0 = 5`", and `C { x: 1 }.x = 5` gets the same with `C { x: 1 }`.

**A whole left side that is a temporary.** When no field step is left, the "bind it first" help does not fit. After `let mut t = mk()`, the line `t = c` stores into `t`, not into the call result. So the error has no help and no fix. The label is the same as for a path from a temporary, and the caret covers the whole left side, not an inner token. A `note` states the rule, in the word this section uses for it. It is a `note` and not a `help`, because no action exists that the line needs:

```
error[NotAPlace]: cannot assign to a temporary value
 --> cfg.bl:5:5
  |
5 |     mk() = c
  |     ^^^^ no name holds this value, so the store is lost
  |
  = note: a place is a `let mut` name, or a field path from one
```

Every other form gets this text, with the caret under all of the left side: a literal (`1 = 2`), an operator result (`a + b = 3`), a block, a cast, a unary operation, a method call, a closure and `x?`. The spec lists no form, because the root rule decides each one.

**A tuple on the left.** Blink has no destructuring assignment. A tuple expression of two or more elements on the left of `=` has the same message, label and rule note as any other whole left side. It adds a second `note`. It adds a `help` only when every element is a place, because the swap that the help shows is wrong advice for `(a, 2) = (b, 3)`. The help is text and is never a fix:

```
error[NotAPlace]: cannot assign to a temporary value
 --> swap.bl:6:5
  |
6 |     (a, b) = (b, a)
  |     ^^^^^^ no name holds this value, so the store is lost
  |
  = note: a place is a `let mut` name, or a field path from one
  = note: Blink has no destructuring assignment
  = help: to swap, use a temporary: `let t = a`, then `a = b`, then `b = t`
```

For `(a, 2) = (b, 3)` the output is the same, with no `help` line. A destructuring `let` is a different form (§2.2): `let (a, b) = (b, a)` declares two new names that shadow `a` and `b`, and swaps nothing.

**`op=` on a temporary.** A place error stops the check of the left side. So `mk() += 1` reports E0611 only. The operator is not type-checked, and the line gets no second error such as `arithmetic + requires numeric operand`.

```blink
type C {
    x: Int
}

fn mk() -> C {
    C { x: 1 }
}

fn main() {
    let mut a = 1
    let mut b = 2
    let c = mk()
    mk() = c             // error[NotAPlace]: no help
    1 = 2                // error[NotAPlace]: no help
    a + b = 3            // error[NotAPlace]: the caret covers `a + b`
    mk() += 1            // error[NotAPlace], and no other error
    (a, b) = (b, a)      // error[NotAPlace]: tuple note and swap help
    (a, 2) = (b, 3)      // error[NotAPlace]: tuple note, no swap help
    (a, 2).0 = 5         // error[NotAPlace]: bind it first
    (a) = 3              // a place: parentheses add no value
}
```

**An immutable root.** `x = v`, `x op= v` and `s.f = v` on a plain `let` root, or on a pattern binder with no `mut` (§3.5 *Mutable Binders*), are E0610, the same error as a mutating method call on that root. The fix depends on how the root is declared (§3.2.2). An assignment inside a closure to a captured binding gets the same error. A label marks the capture, and the fix goes at the `let`:

```
error[MutationRequiresMut]: cannot assign to `total`, which is not `mut`
 --> sum.bl:4:9
  |
2 |     let total = 0
  |         ----- declared here
3 |     let add = fn(n: Int) {
4 |         total = total + n
  |         ^^^^^ captured here
  |
  = help: declare it `let mut total`
```

**Rollout.** The rule of §8.16.1 *Rollout of a new error* applies. NotAPlace (E0611) and E0610 on an assignment are errors from the first release that has them: none of these programs had a meaning under this section. The same holds for E0610 on a pattern binder and for MutOnPattern (E0613, §3.5). ParamAssign (E0612) is an error from the first release that has it too (§3.6 *Mutable Parameters*): before 1.0 a new error has no warning release.

**Panel vote: 6-0** on each point: E0610 for an immutable root, NotAPlace for a `Ptr` step and a temporary root, a code for ParamAssign, the order of the four cases, the `Ptr` fix rules, help only for a module-level `let`, and errors at once. The `Ptr` fix rules passed 6-0 in a second round. See [decisions/assignment-place-diagnostics.md](../decisions/assignment-place-diagnostics.md).

**Panel vote, whole left side: 6-0** on the rule note and on the label (6-0 after a second round), 5-1 on the tuple note and swap help (Minimalism dissents), and 3-3 on the text of the tuple note, where the BDFL broke the tie. All six agreed on the rest: one code, no fix, the caret over the whole left side, the root rule, and no second error for `op=`. See [decisions/whole-target-temporary.md](../decisions/whole-target-temporary.md).

**Panel vote** on the type of the new name in the `Ptr` fix: 6-0 on the typed `let` and the resolve check. A qualified spelling when the module resolves: 5-1. Help with the home-qualified type when no spelling resolves: 3-3, owner broke the tie. Alias, then target: 4-2. The `PollFd` sample with `I16`: 5-1. `T` at that `Ptr` type: 5-1. See [decisions/ptr-write-fix-type.md](../decisions/ptr-write-fix-type.md).

### 2.23 Reserved Words

#### The Keyword Table

These words are **keywords**. The lexer reads each one as a keyword token in every position:

| Keyword | Note |
|---|---|
| `fn`, `let`, `mut`, `const`, `type`, `trait`, `impl`, `pub`, `import`, `as`, `self`, `effect`, `handler`, `with`, `test` | declarations, bindings and handlers |
| `if`, `else`, `match`, `for`, `in`, `while`, `loop`, `break`, `continue`, `return` | control flow |
| `assert`, `assert_eq`, `assert_ne`, `assert_panics` | built-in assertions (§2.20 *Built-in Assertions*) |
| `mod` | reserved, unused. Blink has no `mod name { }` block (§10.1.1 *No Inline Modules*). The parser keeps the word so that a `mod` block written from Rust habit gets a targeted error, not a parse error. |

`true` and `false` are literals of type `Bool` (§10.6). They are not names, and no position accepts them as a name.

`async` is **not** a keyword. It is an ordinary identifier, the namespace of the core concurrency forms `async.spawn` and `async.scope` (§4.13). It is not an effect handle (§4.4 *Compiler-known names that are not handles*).

`opaque` is **not** a keyword. It is a contextual word: it has meaning only between `pub` and `type` (§2.12.2). In every other position it is an ordinary identifier.

This table is the one list of keywords. §10.6 and the `blink explain E1103` text refer to it. A CI test fails if the set of words in this table is not exactly the set the lexer reads as keywords.

#### Members and Bindings

**A keyword may name a member. A keyword may never name a binding.**

A **member name** is a name that a program reaches only through a type or a value: after `.`, or as a field label. These are the member-name positions, and the list is closed:

1. A field declaration in a `type` body: `handler: fn(Request) -> Response`.
2. A field label in a struct literal, written with `:`: `Route { handler: f }`.
3. The name after `.`: field access `r.handler`, method call `r.match(path)`, and a qualified name `m.x`.
4. A field label in a struct pattern, written with `:`: `Route { handler: h, .. }`.
5. A method name declared in an `impl` or `trait` body: `fn match(self, path: Str) -> Bool`. A caller reaches the method only through `.`.
6. The name after `T.` in a type-scoped declaration (§2.12.3): `const T.NAME` or `fn T.name`. A caller reaches it only through `T.`.

In grammar terms, each of these positions takes a `MEMBER_NAME`, and every other name position takes an `IDENT`:

```
MEMBER_NAME ::= IDENT | KEYWORD      // KEYWORD = any word in the table above
```

Every other position that takes a name is a **binding** position, and a keyword there is `error[KeywordAsIdentifier]` (E1103). The binding positions include:

- `let` and `for` names, and pattern bindings
- function and closure parameters
- keyword-parameter names (§2.13), and so call-site labels too. A label names a parameter, and a parameter is a local of the function body. A body can never refer to a local named `type`, so a call-site label `type:` can never match a parameter.
- top-level names: `fn`, `type`, `trait`, `effect`, `const` and module-level `let`
- operation names declared in an `effect` body. A handler and the effect's own module can call an operation by its bare name, so the name is not a member name.

```blink
import std.http.{Request, Response}

@derive(Serialize, Deserialize)
type Event {
    type: Str
    id: Int
}

type Route {
    method: Str
    pattern: Str
    handler: fn(Request) -> Response
}

trait Matcher {
    fn match(self, path: Str) -> Bool
}

impl Matcher for Route {
    fn match(self, path: Str) -> Bool {
        path == self.pattern
    }
}

fn dispatch(r: Route, req: Request, fallback: Route) -> Response {
    let h = if r.match(req.path()) { r.handler } else { fallback.handler }
    h(req)
}

fn kind(e: Event) -> Str {
    match e {
        Event { type: t, .. } => t
    }
}
```

`Event` derives `Serialize` with the JSON key `"type"`. Blink has no `@json("name")` field rename (see [JsonValue derive signatures](../decisions/json-value-derive-and-str-backed-enums.md)), so a derived type can model a JSON key only when the field can have the same name. This rule is what lets a field have the name of a keyword.

**Field punning cannot name a keyword field.** Punning `{ name }` in a struct pattern means `{ name: name }`, and the second `name` is a binding (§3.5). So the punned form is legal only when the field name is also a legal binding name:

```
error[KeywordAsIdentifier]: field `type` cannot use the short form because `type` is a keyword
  --> app.bl:22:17
   |
22 |         Event { type, .. } => type
   |                 ^^^^ the short form binds a local named `type`
   = help: write `type: <name>`, for example `Event { type: t, .. }`
```

The E1103 message names the position. At a binding it says that a keyword cannot name a variable or a parameter and that keywords are legal only as member names. At a call-site label it says that keywords cannot name parameters.

#### Soft Keywords

A **soft keyword** is a word that the parser reads as a keyword only in one position, and as an ordinary identifier everywhere else. In v1 there is one soft keyword: `final`, as a modifier on a default method in a trait body (§3.6 *The `final` Modifier*). An edition may promote a soft keyword to a keyword (§8.16.1 *Editions*).

The member-name rule above does **not** make any keyword soft. A keyword in a member-name position is still a keyword token. The positions accept it as a name, and the word stays reserved in every binding position. A keyword never becomes legal as a binding.

**Panel vote: 6-0** on each point: keywords as member names, method names included, labels and effect operations reserved, `mod` reserved with its reason, the soft-keyword definition, and the CI check against the lexer. See [decisions/keywords-as-member-names.md](../decisions/keywords-as-member-names.md).
