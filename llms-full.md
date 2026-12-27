# Blink Language Reference

> Blink is a statically-typed, effect-tracked language compiling to C. **Compiler v0.66.0**.

**CRITICAL — Read before writing any Blink code:**
- `fn` keyword, `{ }` braces, NO semicolons — newlines separate statements
- `"double quotes"` ONLY — no single quotes for strings
- Universal string interpolation: `"Hello, {name}!"` — every string supports `{expr}`
- `io.println(...)` NOT `print(...)` — IO goes through effect handles
- NO `+` or `+=` on strings (E0521) — use interpolation `"{a}{b}"` or `.concat()`
- Square bracket generics: `List[T]` NOT `List<T>`
- Method calls always: `x.len()` NOT `x.len` (no properties)
- `main` has implicit effects — no annotation needed on `fn main()`

- `Map.remove(k)` returns the old value as `Option[V]`, `xs.get(i)` returns `Option[T]`, and `xs.sort()` returns a new list: it does not change `xs` (a dropped result warns W0606).
- **There is no index operator.** Any `[...]` after a value (read or write: `xs[0]`, `m["k"]`, `xs[i] = v`) is `E0313 NoIndexOperator`. Use `.get(i)` (returns `Option`), `.set(i, v)` on a `List` or `Bytes`, `.insert(k, v)` on a `Map`. A tuple field is `t.0`; `t._0` is rejected. A field that does not exist is `E0525 NoSuchField`.

```blink
fn main() ! IO {
    let mut m = Map.new[Str, Int]()
    m.insert("k", 1)
    let old: Option[Int] = m.remove("k")  // the old value, not Bool
    let xs = [3, 1, 2]
    let first: Option[Int] = xs.get(0)    // not xs[0]
    let sorted: List[Int] = xs.sort()     // a new list; xs is unchanged
    io.println("{old ?? 0} {first ?? 0} {sorted.len()}")
}
```

## Syntax Quick Reference

```blink
// Variables
let x = 42                       // immutable
let mut count = 0                // mutable
let name: Str = "Alice"          // type annotation
let (a, b) = (10, 20)           // tuple destructuring
let (mut lo, hi) = (0, 9)       // mut goes on each name: only `lo` is mutable

// Functions
fn add(a: Int, b: Int) -> Int {
    a + b                        // last expression is return value
}

fn greet(name: Str, *, greeting: Str = "Hello") ! IO {   // ! declares effects
    io.println("{greeting}, {name}!")
}

// Keyword arguments: parameters after `*,` must be passed by label.
// A default must be a constant, and may only follow `*,`.
greet("Alice", greeting: "Hi")
greet("Bob")                     // greeting gets "Hello"

// Closures
let double = fn(x: Int) -> Int { x * 2 }
numbers.map(fn(x) { x * 2 })

// Structs
type Point { x: Float, y: Float }
let p = Point { x: 1.0, y: 2.0 }
io.println("x={p.x}")

// Struct field defaults
type Config { host: Str = "localhost", port: Int = 8080 }
let c = Config { host: "0.0.0.0" }  // port gets default 8080

// Enums (ADTs)
type Shape {
    Circle(radius: Float)
    Rect(w: Float, h: Float)
}
let s = Shape.Circle(5.0)   // an expression names the enum; only Some, None, Ok, Err are bare

// Pattern matching (expression — returns value)
let area = match s {
    Circle(r) => 3.14 * r * r
    Rect(w, h) => w * h
}

// List patterns in match
match args {
    [] => show_help()
    ["build"] => build()
    ["daemon", sub] => handle_sub(sub)
    [cmd, ..] => io.println("unknown: {cmd}")  // .. = rest wildcard (no binding)
}

// OR-patterns: every alternative binds the same names, with the same types and mut
match e {
    Click(x, y) | Touch(x, y) => io.println("at {x},{y}")
    Quit => {}
}

// mut on a binder in a match arm
match o {
    Some(mut n) => {
        n *= 2
        io.println("{n}")
    }
    None => {}
}
match p {
    Point { mut x, .. } => {
        x += 10                  // changes the binder `x` only, not `p.x`
        io.println("{x}")
    }
}

// Control flow
if x > 0 { "positive" } else { "non-positive" }  // expression
for item in list { io.println(item) }
for i in 0..n { }                     // 0 to n-1: `..` excludes the end
for i in 1..=n { }                    // 1 to n: `..=` includes the end (Kotlin's `1..n` does too)
for i in 0..n + 1 { }                 // 0..(n + 1): a bound is any expression that binds tighter than `..`
for i in lo..hi { }                   // names and calls work as bounds: `xs.len()..4`, `rand.int(lo..hi)`
for c in "héy" { io.println("{c}") }      // over a Str: each Unicode scalar value, as a Char
for x in some_set { io.println("{x}") }   // over a Set
for (k, v) in some_map { io.println("{k}={v}") }   // over a Map
for (name, mut score) in pts {            // only `score` is mutable
    score += 1
    io.println("{name}={score}")
}
while count < 10 { count += 1 }
loop { if done { break } }

// Error handling
fn parse(s: Str) -> Result[Int, ConversionError] {
    s.trim().parse_int()
}
let val = parse(input)?           // propagate error (in Result-returning fn)
let val = maybe_val ?? "default"  // unwrap Option with default

// Traits
impl Display for Point {
    fn fmt(self, mut sb: StringBuilder) { sb.write("({self.x}, {self.y})") }
}
let s = Point { x: 1, y: 2 }.display()   // "(1, 2)" — display() is synthesized from fmt

// Tests (built-in, no framework needed)
test "addition works" {
    assert_eq(add(2, 3), 5)
}
```

## Types

| Type | Example | Notes |
|------|---------|-------|
| Int | `42`, `-1` | 64-bit signed integer |
| Float | `3.14`, `-0.5` | 64-bit double |
| Str | `"hello"` | Immutable UTF-8 string |
| Char | `'a'`, `'\n'` | Unicode scalar value (single-quote literal) |
| Bool | `true`, `false` | Boolean |
| List[T] | `[1, 2, 3]` | Dynamic array. Empty list: `[]`; the type comes from an annotation or a later use. All elements of a list literal must have one type. |
| () | `()` | Unit type: the type of "no value". Write `-> ()`, `Result[(), E]`, `Map[Str, ()]`. `Void` is valid only inside `Ptr[...]` |
| Map[K, V] | `Map.new()` | Hash map (empty: `Map.new()`, or `Map.new[K, V]()` to write the types; not `{}`) |
| Set[T] | `Set.new()` | Hash set (empty: `Set.new()`, or `Set.new[T]()` to write the type) |
| Option[T] | `Some(v)`, `None` | Nullable value |
| Result[T, E] | `Ok(v)`, `Err(e)` | Error-or-value |
| Ordering | `Ordering.Less`, `Ordering.Equal`, `Ordering.Greater` | Result of `.cmp(other)`; prelude enum auto-imported via `std.traits`. Produced by `@derive(Ord)` and the ordering operators. |
| Bytes | `Bytes.new()` | Byte buffer |
| StringBuilder | `StringBuilder.new()` | Mutable string builder |
| I8 / I16 / I32 | — | Sized signed integers (8/16/32-bit). C-style wrapping casts. FFI use. |
| U8 / U16 / U32 / U64 | — | Sized unsigned integers. C-style wrapping casts. FFI use. |


**One spelling per type.** Write `List[T]` for a list type and `T?` for an option type. `[T]` in a type is error `ListTypeBrackets` (E1131). `Option[T]` in a type is error `OptionTypeLongForm` (E1132). Both have a machine-applicable fix.

**One empty form per type.** An empty `List` is `[]`. An empty `Map`, `Set`, `Bytes` or `StringBuilder` is `Type.new()`. These forms do not exist: `Map()`, `Map[K, V]()`, `Set()`, `Set[T]()`, `Bytes()`, `List.new()`, `List.new[T]()`, `List()`, `StringBuilder()`. The first seven are errors (E0504 or E0505) with a fix. `List()` and `StringBuilder()` are E0504 with help that names the one empty form.

**Sized integers and `Int` never mix.** A sized integer against an `Int` is a type error whose help names the conversion: `.to_int()` to widen, `.to_X_checked()` to narrow. `x.to_bits()` on `Int`, `I32`, `I16` or `I8` gives the bit pattern as `U64`, `U32`, `U16` or `U8`, and `Int.from_bits(u)` reads it back. Each fixed-width `Bytes` method uses the type in its name: `read_u16_be` gives `U16`, `write_u16_be` takes `U16`.

**Enums are nominally distinct from `Int`.** An enum value is not interchangeable with `Int` at `let` / argument / return positions — passing one where the other is expected is a type error. Convert a fieldless enum explicitly with `.to_int()` / `Type.from_int(n)`; an enum with a payload variant has neither. (`==` between a fieldless enum and its int still works.)
**Newtypes.** A newtype is a struct with exactly one field (`pub type Errno { code: Int }`). It is a new type, distinct from its field type, with no implicit conversion. `type X = Int` is an alias, not a newtype. Blink has no tuple structs: `type Errno(Int)` does not parse, and `e.0` is E0525. Build it with `Errno { code: 5 }`. A variant with the name of its own enum is `E0518 NameCollision`.

### Type Inference and Checking Rules

- **A type that nothing fixes is `E0301 CannotInferType`.** This covers an empty `[]`, a bare `None`, `Map.new()` or `Set.new()` that no use types, a `channel.new` whose element type nothing fixes, an unannotated closure parameter that no context types, `for x in []`, and a generic call whose type parameter no argument or return names. Fix it with an annotation (`let xs: List[Int] = []`) or an explicit type argument (`Map.new[Str, Int]()`, `Set.new[Int]()`, `channel.new[Int](buffer: 4)`).
- **A keyword default must fit every instance of the parameter type.** `fn h[T](*, x: T = 3)` is `E0300`; `x: Option[T] = None` and `xs: List[T] = []` fit. `[]` is a const only as a keyword or field default.
- **A type parameter is rigid inside its generic body.** `T` is not `Int`: using it as one is `E0300` at the definition. Arithmetic on `T` needs the trait in the bound (`+` needs `Add`, `-` `Sub`, `*` `Mul`, `/` `Div`, `%` `Rem`, unary `-` `Neg`): `fn add[T: Add](a: T, b: T) -> T { a + b }`. A bitwise operator needs `BitAnd` (`&`), `BitOr` (`|`), `BitXor` (`^`), `Shl` (`<<`), `Shr` (`>>`) or `BitNot` (`~`); only the integer types have these.
- **Bounds and arguments are checked at the call.** `sum("a", "b")` for `fn sum[T: Add]` is `E0306`. Arguments must agree on each type parameter: `pick(1, "a")` is `E0300`.
- **A conversion, an operator or `==` in a generic body is checked once, at the definition (§3.6).** A bound proves it, or an impl that holds for every type. `a == b` with `a: T` needs `[T: Eq]`, `a < b` needs `[T: Ord]`, `a + b` needs `[T: Add]`, and `Int.from(a)` needs `[T: Into[Int]]`; else `E0306` in the body, whether or not any code calls it. The same holds when `T` is inside the operand: `xs == ys` with `xs: List[T]` needs `[T: Eq]`.
- **A fn's tail is checked against its declared return type.** A fn with a return type whose body can end with no value (a `while`, a `for`, or a `loop` that a `break` leaves) is `E0311 MissingReturn`. An `if` with no `else` used as a value is `E0304 MissingElse`.
- **Operators need operands they apply to.** `+ - * / %`, unary `-` and the compound forms on `Bool`, `()`, structs, `Str - Str` or opaque handles are `E0300`.
- **In a `match` arm pattern (and in `assert_matches`), a bare name that starts with an uppercase letter is a variant, never a binding.** `Dott =>` on a `Shape` is `E0547`; `MAX =>` or `Red =>` on an `Int`, or `Empty =>` on a `List`, is `E0308 EnumPatternNeedsEnumScrutinee`. An arm with `E0308` is a bad arm: an unguarded one turns off `E0004` for that match. To bind the value, write a lowercase name. To compare with a value, write a guard: `n if n == MAX =>`. In `let`, `for` and parameters, any bare name binds.
- **A variant pattern must use the payload form its variant declares; any other form is `E0300`.** A bare name fits a unit variant only: `Circle =>` on `Circle(Int)` is an error. A paren pattern needs one sub-pattern for each field (`Rect(w, h)`); too few, too many, a paren pattern on a `{ }` variant, and a payload on a unit variant are errors. There is no `Circle(..)`. To match every value of a variant with a payload, write `Circle { .. }` (or `Circle(_)`, `Rect(_, _)`). The note lists the fields in order. Each error is a bad arm.
- A type-scoped fn is declared `fn T.name(...)` with no `self`, in the module that declares `T` (§2.12.3), and called `T.name(...)`: `pub fn Duration.ms(ms: Int) -> Duration` is `Duration.ms(5)`. A `self` parameter is `E0575`, and a type of another module or the prelude is `E0576`.
- **A struct or variant literal must name each field once.** A field with no default and no `..source` is `E0315 MissingField`; a label twice is `E0316 DuplicateField`; `..source` in a variant brace literal is `E0317 VariantSpread` (copy-update is for structs only). A paren variant names every field or none (`M(Int, b: Int)` is `E0320 MixedVariantFields`). In a paren payload, positional arguments come first (a positional argument after a label is `E0527 PositionalAfterKeyword`) and argument *i* fills field *i*, so `Circle(1.0, radius: 2.0)` on `Circle(radius: Float, tag: Int)` is `E0316` and `E0315`.
- **In an expression, write a variant with its enum: `Color.Red`, `Shape.Circle(1.0)`, `QueryError.NotFound { msg: m }`.** A bare `Red`, `Circle(1.0)` or `NotFound { ... }` is `E0554 UnqualifiedVariant`, also with an expected type, and also for stdlib enums: `Ordering.Less`, `JsonValue.Bool(true)`. Only `Some`, `None`, `Ok` and `Err` are bare (`Option.Some(1)` is also legal). A pattern does not change: `match c { Red => ... }` finds the variant from the matched value's type.
- **A method that takes `self` is called on a value, not through its type.** `Int.abs(-3)`, `Str.len(s)` and `let f = Str.len` are `E0567 MethodThroughTypeName`: "`abs` is a method of `Int`, not a function of the type". Write `(-3).abs()` or `s.len()`, or name the trait: `Clone.clone(x)`. A type-scoped function with no `self` (`Duration.ms(5)`) is still called through the type.
- **An integer literal must fit the type it takes, else `E0318 IntLiteralOutOfRange`** (`300` does not fit in `U8`). A literal with no expected type is `Int`. `-128` is one literal, so `let b: I8 = -128` is valid; under an unsigned type every negative literal is `E0318`.
- **A statement that drops the result of `append`, `slice`, `reverse`, `sort`, `sort_by` (List) or `union` (Set) warns `W0606 DiscardedCollectionCopy`:** they return a new value and do not mutate. A method of your own type warns too when it takes `self` (not `mut self`), has no `mut` param, has an empty row at this call, and returns the receiver's type (a row slot is ignored).
- **A write through a name that is not `mut` is `E0610`.** This covers `=`, `op=` and a call of a method that declares `mut self` (`push`, `pop`, `set`, `clear`, `insert`, `remove`, `StringBuilder.write`, the `Bytes` writers, and your own `mut self` methods). The root is the first name of the path: `s.xs.push(3)` needs `s` to be `mut`. A parameter, `self` and a closure parameter are roots too: write `fn add(mut xs: List[Int])`. Use `let mut x`, or `mut` before the binder: `Some(mut ys) => ys.push(1)`. A path from a call or a literal needs nothing, and `Ptr.write` takes a plain `self`. `blink fix` inserts the `mut`.
- **An impl may drop a `mut` of its trait, never add one: `E0614 ImplAddsMut`.** `impl Display` writes `fn fmt(self, mut sb: StringBuilder)`.
- **A parameter is never assigned.** `c.at = 5` or `self.n += 1` on a parameter is `E0612 ParamAssign`, with or without `mut`: the write changes only this function's copy. Copy it with `let mut a = a` at the top of the body, or return a new value. `blink fix` inserts that line, except for a write to `self` and a write in `Scoped.enter()`, which get help only. W0603 does not fire on that line. E0612 is an error, not a warning.
- **The left side of `=` or `op=` must be a place: a `let mut` name, or a field path from one.** Anything else is `E0611 NotAPlace`, with no fix: a call (`mk() = c`), a literal, an operator result (`a + b = 3`), and a path that starts in a tuple or struct literal (`(a, 2).0 = 5`). `mk() += 1` is one error. A name in parentheses, `(a) = 3`, is a place.
- **Blink has no destructuring assignment.** `(a, b) = (b, a)` is `E0611`. `let (a, b) = (b, a)` is valid, but it declares two new names and swaps nothing. To swap, use a temporary: `let t = a`, then `a = b`, then `b = t`.
- **`mut` goes before a name, not before a pattern.** `let mut (x, y) = pair` and `for mut (k, v) in pairs` are `E0613 MutOnPattern`; write `let (mut x, mut y) = pair`. `blink fix` makes this edit.
- **The alternatives of an OR-pattern must bind the same names, with the same types and the same `mut`** (`E0005 InconsistentPatternBindings`). `Click(mut x, y) | Touch(x, y)` is an error; write `mut x` in both.
- **A fn that touches module state has `State` in its row (§4.16.1).** A private fn, a closure, `main` and a test block get `State` from the compiler. A `pub fn` or a trait impl method that reads or writes a module `let mut`, in its body or through a call, must write it. So must one that calls a fn or fn value whose row has `State`, or holds a `with` of a handler whose clause row has `State`. Example: `pub fn next_id() -> Int ! State`. Without it the fn is `E0552 UndeclaredModuleState`. A trait method with a default body that touches module state must write `State` too, in any trait.
- **A value in a string interpolation, `sb.write(x)`, `io.print`/`io.println`/`io.eprint`/`io.eprintln`/`io.log`, or a `[T: Display]` parameter must implement `Display`** (`E0523` at each; other failed bounds are `E0306`). `Option`, `Result`, `List`, `Map` and `Set` have no `Display`: match on `io.read_line()` before you print it. `io.print_raw` and `io.eprint_raw` take `Str`.
- **`==`, `!=`, `assert_eq` and `assert_ne` need `Eq`** (`[T: Eq]` on a type parameter, else `E0306` in the body), also through `Option`, `Result`, containers and enum payloads (`E0306`, with the `@derive(Eq)` fix). `assert_eq`, `assert_ne` and `assert_matches` also need `Debug` (`@derive(Debug)`): a failure shows each value by `debug()`, with no placeholder. `x.into()`, `x.try_into()`, `T.from(x)` and `T.try_from(x)` need a matching `From`/`TryFrom` impl (`E0312` when neither side holds a type parameter). `x.try_into()` is the mirror of `T.try_from(x)`, as `x.into()` is of `T.from(x)`; a program never writes an impl of `Into` or `TryInto`. `Int` widens to `Float` through `From[Int]`.

## Escape Sequences

| Escape | Produces |
|--------|----------|
| `\n` | newline |
| `\r` | carriage return |
| `\t` | tab |
| `\\` | literal `\` |
| `\"` | literal `"` |
| `\'` | literal `'` (in Char literals) |
| `\b` | backspace |
| `\f` | form feed |
| `\{` | literal `{` (suppresses interpolation) |
| `\}` | literal `}` |

A hole must not start with `{`, whitespace skipped: `"a {{x}} b"` and `"a { {x} } b"` are E1130 InterpDoubleBrace, in every string form. For a literal brace write `\{` or use `#"..."#`. A hole that starts with a block needs parentheses: `"{({ ... })}"`.

### Extended Strings

Extended strings `#"..."#` allow literal `"` and `\` without escaping. Use `#{expr}` for interpolation.

```blink
let raw = #"path\to\file"#              // no escaping needed
let json = #"{"key": "value"}"#         // literal quotes
let msg = #"Hello, #{name}!"#           // interpolation with #{...}
let nested = ##"contains #"inner"#"##   // depth-2 nesting
let text = #"{{x}}"#                    // a lone { is text: "{{x}}"
```

A `t` before the quote (`t"..."`, `t#"..."#`) makes a `Template[C]`: each hole stays apart from the text. A plain `"..."` is always a `Str`. A `Template[C]` parameter rejects a `Str` (E0310); the parameter type is what makes the call safe, not the `t`. Add the `t` to a literal, never to a `Str` variable.

## Operators

| Op | Types | Notes |
|----|-------|-------|
| `+` `-` `*` `/` `%` | Int, Float | Arithmetic (NO `+` on Str, E0521). A `Bool` operand is rejected (`E0300`) — Blink has no truthiness, so count with `if c { 1 } else { 0 }`. |
| `==` `!=` `<` `>` `<=` `>=` | Int, Float, Str, `Instant`/`Duration`, `Bytes`, and any struct/enum with `@derive(Eq)` (for `==`/`!=`) or `@derive(Ord)` (for ordering) | Comparison. Operands are type-checked (`E0300` on mismatched/unordered types); struct/enum comparisons desugar to derived `eq`/`cmp`. |
| `&&` `\|\|` `!` | Bool | Logical |
| `..` `..=` | Int, sized ints, any `Ord` type | Range, `Range[T]`. `0..n` excludes `n`, `0..=n` includes it. Binds looser than `+ - * / % << >> & ^ \|` and tighter than comparison, so `0..n + 1` is `0..(n + 1)`. No open-ended form (`0..`) and no slice syntax: use `xs.slice(a, b)` or `s.byte_slice(a, b)`. |
| `?` | Result[T,E] | Propagate error — enclosing fn must return Result |
| `??` | Option[T] | Unwrap or default |
| `+=` `-=` `*=` `/=` | Int, Float | Compound assignment (mut only). NO `+=` on Str (E0521) |
| `&` `\|` `^` `~` | Int, sized ints | Bitwise AND / OR / XOR / NOT. Shifts and each of `&` `^` `\|` are separate groups: mixing two groups, or a group with `+ - * / %`, needs parentheses (`(d << 24) \| (d << 16)`, error E1127 otherwise). All bind tighter than comparison: `flags & 0x0F == 0` is `(flags & 0x0F) == 0` |
| `<<` `>>` | Int, sized ints | Shift (amount is `U32`; arithmetic on signed, logical on unsigned). Out-of-range literal shifts caught at compile time; non-literal amounts get a runtime bounds check. |

Blink has no pipe operator: write `f(x)`, a method chain or one `let` for each step.

`o.map(f)` on an `Option[T]` and `r.map(f)` on a `Result[T, E]` apply `f` to the value in `Some` or `Ok`; `None` and `Err` pass through: `xs.get(0).map(fn(n) { n * 2 }) ?? 0`.

## Async Tasks and async.spawn

`async.spawn(f)` starts `f` as a task and returns a `Handle`; `h.await` gives its result.
The innermost `async.scope { ... }` written around the spawn in the same function owns the task and waits for it. No scope there: `E0652 SpawnOutsideScope`, also in `main`, in a test, in a spawned closure and in a handler op. A helper does the work and the caller spawns it.
A panic in a task stops the other tasks of the scope at their next stop point (await, send, recv,
spawn, `time.sleep`, scope exit, the start of a foreign wait). The scope joins them, then raises that panic where it opened, so
`assert_panics` around the scope catches it. A stop is not a panic, and a cleanup is not stopped.

The closure may not capture a mutable root, not even to read it (`E0650 MutableCaptureInSpawn`).
The task and the scope that spawned it would share the root with no order between their reads
and writes. The five mutable roots:

- a `let mut` binding
- a `mut` pattern binder (`let (mut a, b)`, `Some(mut v)`, `for mut i`)
- a `mut` parameter
- a `mut` binder in a parameter pattern
- `mut self`

A closure held in a `let` and then spawned carries its captures, so the rule applies to it too.
The error points at the capture, and a label marks the `mut`. Copy the value into a `let`
before the spawn and capture the copy, or send values over a channel:

```blink
fn fill(mut b: Bytes) -> Int ! Async {
    let snap = b                                  // a copy; the task does not see b
    let n = async.scope {
        let h = async.spawn(fn() { snap.len() })  // OK
        // async.spawn(fn() { b.push(1) })        // E0650: `b` is a `mut` parameter
        h.await
    }
    b.push(2)
    n + b.len()
}
```

## Imports & Modules

```blink
import lexer                     // import module (all pub items)
import std.args                  // import stdlib module
import mylib.{add, multiply}     // selective: only add and multiply
import mylib.{add as plus}       // alias: import add, call it plus
import mylib.{add as plus, multiply}  // mix alias + plain
import legacy.auth as la         // qualifier alias: la.login(), and `auth` is not bound
import db.conn as dbc.{Connection}    // binds `dbc` and `Connection`
```

A diagnostic writes `Box (a.deep)` for a type that the site cannot see as `Box`. This is not source: import the type to name it.

Files are modules. `pub` marks items visible to importers. `import` brings `pub` items into scope.
A file's module name comes from its path under `src/` (`src/auth/token.bl` is `auth.token`). The file that declares `fn main` follows the same rule: `blink run src/main.bl` runs the module `main`, and a sibling can `import main` and call `main.shared()`. The package entry is `src/<name>.bl`, where `<name>` is the last segment of `[package].name`. A file is one module however the build reaches it. A file outside `src/` (a script, `tests/`, `examples/`) has no module name, and no file can import it.

**Qualified access:** `import auth` gives qualified access only: `auth.login()`, `auth.Token`. A bare name needs a selective import: `import auth.{login}`. Only the last segment of the module name, or the alias after `as`, is a qualifier: `num.parse_int()`, not `std.num.parse_int()`.

## Annotations (ordered)

| Annotation | Target | Purpose |
|------------|--------|---------|
| `@capabilities(...)` | module | Effect ceiling. Each budget binds only the fns of the module that declares it: an effect outside it is `E0501 CapabilityBudgetExceeded` |
| `@derive(...)` | type | Auto-generate traits: `Serialize`, `Deserialize`, `Eq`, `Ord`, `Clone`, `Hash`, `Debug`. `Ord` includes `Eq` and enables `.cmp` and `< > <= >=`. `Clone` comes only from `@derive(Clone)`: a written `impl Clone` is `E1403`, and `@derive(Clone)` on a type with a non-`Clone` field is `E1401`. Any other name is `E1402 NotDerivable`. |
| `@src(req)` | fn | Requirement traceability |
| `@perf(constraint)` | fn | Performance contract, such as `@perf(p99 < 200ms)` or `@perf(memory < 50mb)`. `blink bench --check-contracts` runs the benchmarks and fails when a constraint is violated. `blink fmt` puts it after `@where` |
| `@alt("ID", "label")` | fn | An alternative implementation of the function with the same name, kept in the codebase and type-checked. `blink alt list`, `blink alt select ID` and `blink alt compare` work with alternatives. `blink.toml` selects the active one per environment (`[alternatives]`) |
| `@requires(expr)` | fn | Precondition. Needs `@verify(fallback: ...)` on the fn, or it is `V0003 ContractUnverifiable` |
| `@ensures(expr)` | fn | Postcondition (`result` = return value). Needs `@verify(fallback: ...)` on the fn, or it is `V0003 ContractUnverifiable`; with `"runtime"` it is checked at every return. Inside the predicate, `old(arg)` snapshots an argument's value at fn entry. |
| `@where(expr)` | fn, type | Type constraint; on a fn, runtime-checked at param/return coercion |
| `@invariant(expr)` | type | Type invariant |
| `@pure` | fn | No effects, no mutation, no FFI; may only call other `@pure` fns. Recursion allowed. A handle operation (`io.println`, `fs.write`, ...) in a `@pure` fn is E1307. A derived operation body may call only operations of its own leaf effect (E0557). |
| `@ffi("lib", "sym")` | module-level fn | FFI binding — link to C function; not on an impl or trait method (`E1110`) |
| `@trusted` | fn | FFI audit marker — function reviewed for safety |
| `@verify(fallback: "runtime" \| "trust")` | fn | What to do with a `@requires`/`@ensures` the compiler cannot prove (today: every one). `"runtime"` checks it and panics on violation; `"trust"` accepts it unchecked |
| `@allow(UnusedVariable)` | fn, type, test block | Suppress specific diagnostic warning, by name. On a test block it covers the whole body, closures and `assert_panics` blocks included; it does not reach a helper fn the test calls |
| `@deprecated(msg)` | fn, type | Deprecation warning. Optional: `since`, `removal`, `replacement`, `fix` fields |

## Common Patterns

```blink
// Read + process file
import std.fs.{FsError}
import std.json

@derive(Deserialize)
type Config { port: Int }

fn print_todos(path: Str) -> Result[(), FsError] ! FS.Read, IO {
    let content = fs.read(path)?
    for line in content.split("\n") {
        if line.contains("TODO") {
            io.println("Found: {line}")
        }
    }
    Ok(())
}

// Error handling chain
fn load_config(path: Str) -> Result[Config, Str] ! FS.Read {
    let text = match fs.read(path) {
        Ok(t) => t
        Err(e) => return Err("config not readable: {e}")
    }
    match json.decode[Config](text) {
        Ok(c) => Ok(c)
        Err(e) => Err(e.message)
    }
}

// Build output with list
let mut parts: List[Str] = []
parts.push("header")
parts.push("body")
let output = parts.join("\n")
fs.write("out.txt", output).unwrap()

// Map usage
let mut scores: Map[Str, Int] = Map.new()
scores.insert("alice", 95)
match scores.get("alice") {
    Some(s) => io.println("Score: {s}")
    None => io.println("No score")
}

// Process execution
let result = process.run("git", ["rev-parse", "HEAD"])?
if result.success() {
    io.println("Commit: {result.out.trim()}")
}

// Random bytes from the OS (effect: Crypto.Random). Only the root handler answers: a
// `with` or a `random_bytes` clause is E0545. n < 0 panics.
let token = crypto.random_bytes(32)
```

## User-Defined Effects

Declare custom effects with `effect` blocks. Sub-effects group related operations. A top-level effect may not take the name of a built-in effect (`FS`, `Net`, `DB`, `IO`, `Env`, `Time`, `Rand`, `Crypto`, `Process`, `State`, `Async`): `effect Time` is `ReservedEffectName` (E0559). To replace the clock in a test, write `handler Time { ... }` and use `with`.

```blink
effect Metrics {
    effect Emit {
        fn counter(name: Str, value: Int)
        fn gauge(name: Str, value: Float)
    }
    effect Query {
        fn get_counter(name: Str) -> Int
    }
}
```

Use effects via namespaced dispatch:

```blink
fn record(name: Str, val: Int) ! Metrics.Emit {
    metrics.counter(name, val)
}
```

Handle effects with `with handler`:

```blink
with handler Metrics {
    fn counter(name: Str, value: Int) {
        io.println("captured: {name} = {value}")
    }
    fn gauge(_name: Str, _value: Float) {}
    fn get_counter(_name: Str) -> Int { 42 }
} {
    metrics.counter("requests", 1)  // intercepted by handler
    let v = metrics.get_counter("requests")  // returns 42
}
// after with-block, default handler restored
```

Handlers nest — inner handlers shadow outer ones for the same effect.
**The clause row (§4.7.1).** A handler value has the type `Handler[E ! R]`. `R` holds what its clauses perform outside the handler, and the `with` that installs the handler is charged `R`, so its fn must hold `R` (else `E0500` at the `with`). A return type, parameter, field or `let` writes the row: `fn mk() -> Handler[IO ! IO] { ... }`. `Handler[IO]` there is a type mismatch (`E0300`).

A clause is a signature: it writes the type of each parameter, and the types match the operation's. An untyped clause parameter, `fn op(x) -> Int`, is `MissingParamType` (E0328) at `x`; the type is not taken from the operation, and the fix writes it. A clause with no `-> R` returns `()`, as any fn does, so a clause for an operation that returns a value writes `-> R`.

A handler of a sub-effect handles only that sub-effect's operations. A `Handler[E.Sub]` where a `Handler[E]` is expected (an argument, an annotated `let`, a return value, a struct field or an assignment) is `E0563 InsufficientHandlerCoverage`.

**Rows with `_`:**

- A `_` in a row needs a source: a `! _` callback or handler parameter, a type parameter whose bound has a method with a `_` row (`T: Closeable`), a parameter of the form `T[! _]`, or the row slot of the self type of an impl (`impl BlockHandler for Cleanup[! _]`). Else it is `E0551 UnsourcedEffectWildcard`. A `_` in a trait method declaration needs no source. An effect operation may write `! _` (`fn start(job: Job[! _]) ! _`): a call runs the row its args carry on top of the effect that holds it, and a handler clause for it writes `! _` too. Any other row on an operation is a syntax error. A `_` in a return type is the union of the rows of the `! _` and `T[! _]` parameters.
- A row slot is one anonymous `! _` in brackets after the type parameters: `type Cleanup[! _] { run: fn() -> Int ! _ }`. Any other slot, such as `type Cleanup[! E]` or a concrete row, is `E0571 InvalidRowSlot`. `Cleanup[Int]` (a type in the slot) and `Plain[! IO]` (a row on a type with no slot) are `E0572 RowSlotMismatch`. `type Cleanup ! _ {` is `E0573 RowSlotAfterName`; write `type Cleanup[! _] {`.
- A type that stores a callback with a `_` row needs the slot: a field `fn() -> () ! _` in a type with no slot is `E0551`, and so is a slot that no field uses. A type parameter comes first: `type Job[T ! _]`.
- Use sites: `Cleanup[! FS.Delete]`, `Job[Int ! IO]`, `Cleanup[! _]` as a parameter (it is a source of `_`, so `fn f(c: Cleanup[! _]) -> Int` is valid). A bare `Cleanup` has the empty row, so its callbacks are pure.
- A closure's effect row is charged where the closure is called, or passed to a `! _` param or a built-in that runs it (`map`, `async.spawn`), never where it is written.
- A fn value with an effect that the expected fn type lacks is `E0574 EffectMismatchInFnType`. To accept any callback, write `! _` on the callback parameter and on the fn.
- An impl method's row may not be wider than its trait method's row (`E0904 TraitContractEffectMismatch`). Give the trait method `! _` to let each impl choose.
- A generic fn that calls `t.close()`, or holds `with t`, through a `Closeable` or `BlockHandler` bound must declare `! _` (E0500).

## `with` Items, `as`, and Closeable

A `with` item is one of two things:

- a `Handler[E]`: the block runs with that handler installed;
- a scoped value: a type that implements `BlockHandler` (from `std.traits`). Its `enter()` runs before the block and its `exit(ok)` runs after it, on every exit path.

Any other item is E0839, with or without `as`. A `Result` or `Option` item needs `?` first: `with open_resource(path)? as f { ... }`. An item of type `Never` (`with panic("x") { }`, `with todo() as v { }`) is also E0839. Remove the `with`, or write the item as a statement.

`as` only binds a name. It does not change what the item does. `with h as name` installs the handler and binds it; `with v as name` binds the scoped value's Context (what `enter()` returns). Without `as`, the Context is discarded, whatever its type.

A type that implements `Closeable` is a scoped value. The compiler gives it `BlockHandler` with `Context` = the type itself, `enter()` returning the value, and `exit` calling `close()` (with `close()`'s effects). So `close()` runs at block exit, including early exits (break, return, error propagation), and `T: BlockHandler` accepts a Closeable type. Do not also write `impl BlockHandler` for a Closeable type: the two impls overlap, which is a compile error.

```blink
import std.traits

impl Closeable for MyResource {
    fn close(self) {
        // cleanup logic
    }
}

// close() is called on scope exit
with open_resource("file.txt") as f {
    io.println("using: {f.name}")
}

// Without `as`: the value is entered and closed, but not named
with open_resource("lock") {
    io.println("holding the lock")
}

// Multiple resources: closed in reverse order (b, then a)
with open_resource("a") as a, open_resource("b") as b {
    io.println("using: {a.name} and {b.name}")
}
```

A type parameter is a scoped value only when a bound makes it one: `fn hold[T: Closeable](t: T) ! _ { with t { ... } }` is accepted, and `fn hold[T](t: T) { with t { ... } }` is E0839. In a generic body the Context is abstract, so a `with t` there installs no handler.

`with on_panic(f)` in the body of `main`, once, installs a panic hook `f: fn(PanicInfo) -> Never`. It runs at the panic point and is not a catch. `PanicInfo` is a type of `std.panic`: `import std.panic.{PanicInfo}` names it. A hook anywhere else, or a second hook, is `E0565`.

## BlockHandler Trait & Scoped Blocks

Types that implement `BlockHandler` (from `std.traits`) provide scoped enter/exit semantics with an associated `Context` type.

```blink
pub trait BlockHandler {
    type Context
    fn enter(self) -> Self.Context ! _
    fn exit(self, ok: Bool) ! _
}

// Example: database transactions
with db.transaction()? {
    db.exec(t"INSERT INTO users (name) VALUES ({name})")?
    db.exec(t"UPDATE stats SET count = count + 1")?
}
// auto-commit on success, auto-rollback on error/early exit
```

`self` is passed by value, so `enter()` cannot pass state to `exit()`: give the value all its state when it is built, and call the builder in the `with` item, so each `with` gets a new value.

## Associated Types on Traits

Traits can declare associated type members with `type Name`. Implementers must define these types.

```blink
trait BlockHandler {
    type Context                    // associated type declaration
    fn enter(self) -> Self.Context ! _  // used in method signatures
    fn exit(self, ok: Bool) ! _
}

impl BlockHandler for Transaction {
    type Context = ()               // implementer defines the type
    fn enter(self) -> () { ... }
    fn exit(self, ok: Bool) { ... }
}
```

## Display Trait

`Display` (from `std.traits`) is the canonical "make my type printable" trait. You implement **one** method — `fn fmt(self, mut sb: StringBuilder)` — rendering your value into the given `StringBuilder`. The compiler synthesizes a sealed `fn display(self) -> Str` for every impl (it allocates a fresh `StringBuilder`, calls your `fmt`, and returns the result), so you never write `display()` yourself.

```blink
import std.traits

impl Display for Point {
    fn fmt(self, mut sb: StringBuilder) {
        sb.write("({self.x}, {self.y})")
    }
}

let p = Point { x: 1, y: 2 }
io.println(p.display())   // "(1, 2)" — display() is synthesized, not written

// Built in for the scalar types
42.display()      // "42"
3.5.display()     // "3.5"
true.display()    // "true"
'x'.display()     // "x"
"hi".display()    // "hi"

// Usable as a generic bound
fn show[T: Display](x: T) -> Str { x.display() }
show(p)           // "(1, 2)"
show(42)          // "42"
```

`display()` is **sealed** — writing your own `fn display(self) -> Str` inside an `impl Display` is rejected with E0731. Implement `fmt` and delete the override; `display()` is derived from it. `ne` of `Eq` is sealed in the same way. `final` marks a default method that no impl may override; on a trait method with no body it is `E0732 FinalRequiresBody`.

## Prelude Names

These need no import. Types: `Int`, `Float`, `Str`, `Char`, `Bool`, `()`, `List[T]`, `Map[K, V]`, `Set[T]`, `Option[T]`, `Result[T, E]`, `Ordering`, `Bytes`, `StringBuilder`, `Range[T]`, `Handler[E]`, `Duration`, `Instant`, `ConversionError`, and the sized integers `I8 I16 I32 U8 U16 U32 U64`. `Ptr[T]` is legal only in the signature or body of an `@ffi` or `@trusted` fn. `Errno` needs `import std.errno.{Errno}`. `PanicInfo` needs `import std.panic.{PanicInfo}`.

Traits, no import needed:

- `Display`: `fmt(self, sb: StringBuilder)`. `display(self) -> Str` is sealed: no impl writes it.
- `Eq`: `eq(self, other: Self) -> Bool`. `ne` is sealed.
- `Ord`: `cmp(self, other: Self) -> Ordering`. Needs `Eq`. A type that has it takes `< > <= >=`.
- `Hash`: `hash(self) -> U64`. Needs `Eq`. A `Map` key type must have `Hash` and `Eq`.
- `Clone`: `clone(self) -> Self`. A program cannot write `impl Clone`: use `@derive(Clone)`.
- `Debug`: `debug(self) -> Str`.
- `Sized`: `len(self) -> Int` and `is_empty(self) -> Bool`.
- `Contains[T]`: `contains(self, value: T) -> Bool`.
- `Joinable`: `join(self, separator: Str) -> Str`.
- `Closeable`: `close(self) ! _`.
- `BlockHandler`: `type Context`, `enter(self) -> Self.Context ! _` and `exit(self, ok: Bool) ! _`.
- `BitAnd` (`&`), `BitOr` (`|`), `BitXor` (`^`), `BitNot` (`~`), `Shl` (`<<`), `Shr` (`>>`): bounds for a bit operator on a type parameter. Only the integer types have them. A shift amount is `U32`.
- `From[T]`: `from(value: T) -> Self` (no `self`). `Into[T]`: `into(self) -> T`.
- `TryFrom[T]`: `try_from(value: T) -> Result[Self, ConversionError]`. `TryInto[T]`: `try_into(self) -> Result[T, ConversionError]`.
- `StrOps`, `ListOps[T]`, `MapOps[K, V]`, `SetOps[T]`, `BytesOps`, `StringBuildOps`: the method sets of the built-in types.
- `Serialize`: `to_json(self) -> JsonValue`. `Deserialize`: `from_json(json: JsonValue) -> Result[Self, JsonError]`. Both come from `@derive`; `std.json` holds them.

## Topics

Each line below names a topic. `blink llms --topic <name>` prints it, and `blink llms --list` names every topic.

- FFI: `blink llms --topic ffi`
- Install: `blink llms --topic install`
- Build, run, test and the CLI flags: `blink llms --topic build`
- Emit modes: `blink llms --topic emit`
- Compiler daemon: `blink llms --topic daemon`
- Tracing and `trace.log`: `blink llms --topic trace`
- Arena: `blink llms --topic arena`
- Type rules, generics and inference: `blink llms --topic generics`
- Pattern and variant rules: `blink llms --topic patterns`
- Literal, name and assignment rules: `blink llms --topic literals`
- Module state and generic body rules: `blink llms --topic state`
- Imports, packages and effect qualifiers: `blink llms --topic imports`
- Annotations: `blink llms --topic annotations`
- Effects: handler rows, row slots, closures: `blink llms --topic effects`
- `with`, `Closeable`, `BlockHandler`: `blink llms --topic closeable`
- Builtin functions: `blink llms --topic builtin`
- Namespace functions (`io`, `fs`, `env`, `net`, `rand`, `db`): `blink llms --topic namespace`
- Methods: `blink llms --topic string`, `list`, `map`, `set`, `bytes`, `char`, `float`, `option`, `result`, `iterator`, `stringbuilder`, `template`
- Sized integers: `blink llms --topic integer`
- Time: `blink llms --topic duration`, `instant`, `monotonic`, `date`
- Processes: `blink llms --topic process`
- JSON: `blink llms --topic json`
- Command-line arguments: `blink llms --topic cli`
- Standard library modules: `blink llms --topic standard`
- Language facts: `blink llms --topic facts`
- Release history: `blink llms --topic breaking` and `blink llms --topic new`

## Gotchas

- A keyword may name a member (a field, a method, the name after `.`, a struct-pattern label) and never a binding: `type Route { handler: fn(Int) -> Int }` and `r.handler` are fine; `let handler = 1`, a parameter `type` and a pun `Route { handler, .. }` are `E1103`. Write `Route { handler: h, .. }`. A method named `match` is legal only in an `impl` or `trait`; a top-level `fn match` is `E1103`. The keyword table is in the spec, section 2.23
- `{}` is NOT an empty map — use `Map.new()`. `{}` in expression position is a compile error. Similarly, use `Set.new()` for empty sets.
- `fs.read`, `fs.write`, `fs.list_dir`, `fs.stat` and `fs.delete` return a `Result` — add `?` or match on it
- `process.run(cmd, args)` returns `Result[ProcessResult, ProcessError]`; `r.out` is stdout and `r.success()` tests for a clean exit
- No `return` needed for last expression in function body
- `match` must be exhaustive — cover all variants or use `_ =>` wildcard
- An arm that the unguarded arms above it already cover is warning `UnreachableArm` (W0710): an arm after `_`, or a repeated variant, `true`, `false` or literal. Remove it or move it above. It never reports a live arm and may miss a dead one
- List patterns in `match` ALWAYS need a wildcard `_` or rest `..` arm — finite patterns can't cover unbounded lists
- `let mut` required for any variable you want to reassign. In a pattern, `mut` goes on each name: `let (mut x, y) = pair`, not `let mut (x, y) = pair`
- Function args separated by commas in calls, but by newlines in multi-line definitions
- `assert`, `assert_eq`, `assert_ne` only available inside `test` blocks and debug mode
- `assert_matches(value, pattern)` and `assert_matches(value, pattern, "msg")` test a value against a match pattern. The second operand is a pattern, not an expression: a bare uppercase name is a variant, never a binding. A lowercase name binds, but nothing after the pattern can read it, the message included. The message runs only on failure
- `assert_panics { ... }` (and `assert_panics(matching: "substr") { ... }`) is a compiler-recognized, test-only block assertion that passes only if its body panics — valueless and non-nestable
- A test body returns () for `return`, with or without `?`. `return` and `return ()` end the test as a pass. `return 5`, `return Ok(())` and `return Err("x")` are E0300. `return panic("x")` fails the test. To fail a test, use assert, panic or `?`. A `return` in a closure uses the closure's own type.
- E0860 `CCompilerDidNotRun` (exit 1): `blink build` could not start its C compiler (`cc`, or `zig cc` for `--target`; not found or not executable), or a signal ended it. The message starts with ``could not start the C compiler`` or has ``ended on signal N (NAME)``. The source is not the cause: install the tool or free memory. A C compiler that runs and refuses the generated C, with any exit status, is I0017 (exit 101). A missing tool is reported once, before any unit compiles. SIGINT or SIGTERM to the compiler itself prints no diagnostic. `blink check` runs no C compiler and never reports E0860
