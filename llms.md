# Blink

> Blink is a statically-typed, effect-tracked programming language that compiles to C. Designed for AI-first development: minimal syntax, no semicolons, universal string interpolation, algebraic effects, and contracts.

Targets native binaries via C codegen.

## Install

**Binary** (Linux/macOS): download from [GitHub Releases](https://github.com/blinklang/blink/releases/latest) and place on PATH.

**Docker**:
```
docker pull ghcr.io/blinklang/blink:latest
docker run --rm -v "$PWD":/workspace ghcr.io/blinklang/blink run myfile.bl
```

Tags: `latest`, `0.61`, `0.61.0` (semver). Image is `debian:bookworm-slim` with `gcc`, `zig`, `blink`, and `libgc-dev`.

## Recent Changes

See `CHANGELOG.md` (also printed by `blink llms`).

Key facts:
- `fn` keyword, `{ }` braces, no semicolons, newline-separated statements
- `"double quotes"` only, universal interpolation: `"Hello, {name}!"`
- A hole must not start with `{` (E1130): write `\{` for a literal brace, `"{({ ... })}"` for a block
- Square bracket generics: `List[T]`, `Map[K, V]`, `Result[T, E]`
- Error handling: `Result[T, E]` + `?` propagation, `Option[T]` + `??` default
- Effects: `fn foo() ! IO, DB` — tracked in signatures, provided by handlers
- A type that stores a callback with a `_` row has one row slot: `type Cleanup[! _] { action: fn() -> () ! _ }`, used as `Cleanup[! FS.Delete]`; bare `Cleanup` is the empty row. A literal takes the slot from its closures, and a call of the stored closure (or a `with` on the value) is charged the slot. A value never changes its row: a builder such as `server_get` returns a new value. Bad slots are E0551, E0571-E0573
- A closure's effect row is charged where the closure is called, or passed to a `! _` param or a built-in that runs it (`map`, `async.spawn`), never where it is written; the row stays on the closure type. `let f = fn() { io.println("x") }` charges nothing; `f()` in a fn without `IO.Print` is E0500 at `f()` (E0539 in `main` for a user effect), with a note naming the closure binding and the op line. A pass to a `! _` param is E0500 "call to `apply` needs effect `IO.Print`, which `f` does not declare". A fn that calls its own `! _` fn param must have `_` in its row; one that only stores it (`fn job(f: fn() ! _) -> Job[! _]`) needs none
- A fn that reads or writes a module-level `let mut`, calls a fn whose row declares `State` (such as `Stmt.new()`), or holds a `with` of a handler whose clause row has `State` has `State` in its row. A private fn, a closure, `main` and a test block get it from the compiler; a `pub fn` or a trait impl method writes it (`pub fn next_id() -> Int ! State`), or it is E0552; `blink fix` adds it. A fn value passed to `async.spawn` whose row has `State` is E0651: pass the data in, return it from the task, or use a `Channel`
- `io.println(...)` not `print(...)` — IO goes through effect handles
- NO `+` or `+=` on strings (E0521) — use interpolation or `.concat()`
- `mut` goes on each name in a pattern: `let (mut x, y) = pair`, `for (k, mut v) in pairs`, `Some(mut n) =>`. `let mut (x, y)` is `E0613`; `blink fix` rewrites it
- An assignment to a parameter or to a field of one (`c.at = 5`, `self.n += 1`) is `E0612`, with or without `mut`: it changes only this function's copy. Shadow it at the top of the body, `let mut c = c`, or return a new value
- Before 1.0 a new error is an error in the first release that has it; there is no warning release. An error that has a fix keeps it, and `blink fix` applies it. The warning-first rule applies from 1.0
- The unit type is `()`. `Void` exists only in `Ptr[Void]`
- A type parameter cannot be `Void`, written or inferred. With `fn is_null_any[T](p: Ptr[T]) -> Bool` and `vp: Ptr[Void]`, `is_null_any(vp)` is E0828 at `vp`: "`T := Void` is inferred from `vp: Ptr[Void]`". So is `Box { p: vp }` for `type Box[T] { p: Ptr[T] }`. Only `null_ptr[Void]()` and `scope.take(ptr)` accept a `Void` pointee. Call the method on the pointer (`vp.is_null()`) or write the fn for `Ptr[Void]`. A C out-param that fills a `void*` is a `Ptr[Void]` cell: `scope.alloc[Ptr[Void]]()`
- No silent type defaults: an empty `[]`, a bare `None` or an unused `Map.new()` is `E0301`. Annotate it, or write `Map.new[K, V]()`, `Set.new[T]()`
- One empty form per type: `[]` for `List`, `Map.new()`, `Set.new()`, `Bytes.new()`, `StringBuilder.new()`. `Map()`, `Set()`, `Bytes()` and `List.new()` do not exist: each is an error (E0504 or E0505) with a fix
- `K.zed` or `K.zed(1)`, where the type has no such member and the name does not start with an uppercase letter, is E0505 (UnresolvedMethod): 'no member `zed` on type `K`', span on the member. A module path `m.nope` has the same head and span. The help names the nearest function, constant or variant. A fix is offered only when the edited site type-checks, the payload forms agree, and one candidate is nearest. A struct field gets a note: read it on a value (`p.x`). An uppercase member (`K.Zed`) stays E0547, and its help lists the type-scoped constants.
- `K.A { }` or `K.A { x: 1 }` on a unit variant is E0300 (TypeError): 'variant `A` has no payload, and the literal has braces', span on the braces, and a label in them gets no other error. The help writes `K.A`. A fix is offered only when the braces are empty and `K.A` type-checks at that place. `K.A()` is 'variant `A` takes no arguments' (E0321 VariantArgumentCount), span on `()`, help only.
- A struct and an enum variant may share a name. Variants are written `Enum.Variant` in expressions; patterns resolve by the matched type. A variant named like its own enum is E0518. A file cannot rename its module: its path names it, and `@module` is E1008. A bare name that a sibling file declares gives E0504 with a help naming that file.
- Integer literals are decimal, `0x`, `0b` or `0o`; `_` goes between digits (`0xFF_00`, `1_000`); no leading zero (`0755` is `E1137`, write `0o755`). `1e5` and `1.5e-3` are `Float`; the exponent is lowercase `e` with `-` only. An integer literal must fit its type (`let x: U8 = 300` is `E0318`); a literal with no expected type, or one that meets an unsolved type variable (`id(N)`), is `Int`. `-128` and `-(128)` are one literal, so `let b: I8 = -128` is valid. A tree of only literals (`x + (2 * 3)`) takes the type of the other operand
- Type parameters are rigid in a generic body: arithmetic, `==` and `<` on `T` need a bound (`T: Add`, `T: Eq`, `T: Ord`), else `E0306` in the body. The same holds when `T` is inside the operand: `xs == ys` with `xs: List[T]` needs `[T: Eq]`, and `a < b` with `a: Rk[T]` for `@derive(Eq, Ord) type Rk[T]` needs `[T: Ord]`. A range `lo..hi` with `lo: T` needs `[T: Ord]`. Bounds are checked at the call (`E0306`). A conversion in the body is checked once, at the definition: `Int.from(a)` with `a: T` needs `[T: Into[Int]]`, and `Int.try_from(a)` needs `[T: TryInto[Int]]`, else `E0306` in the body whether or not code calls it. `T.from(x)` needs `[T: From[S]]` with `S` the type of `x` (`E0505`). A conversion into a type parameter needs a `From` bound on that parameter. `fn h[T](a: Int) -> T { a.into() }` is error E0306 at the definition, with no caller needed. Help: write `[T: From[Int]]`; for `a.try_into()`, `[T: TryFrom[Int]]`; in an impl body, `impl[T: From[Int]]`. When the source or the target of a conversion holds a type parameter, a failed conversion is E0306. When neither does, it is E0312. When no bound can fix it (`xs.into()` from `List[Int]` into `List[T]`), E0306 says `note: no bound fixes this; a bound on a type parameter does not give this impl`. Convert each element: `xs.map(fn(x: Int) -> T { x.into() })` with `[T: From[Int]]`. An associated type `S.Out` has no bounds: `Int.from(x)` with `x: S.Out` is `E0306`, `x.into()` is `E0505`, and a `Set`/`Map` key that holds it is `E1400`, in the body. A conversion on `Self` in a trait default body is `E0305` unless a supertrait gives it (`trait Tr: Into[Str]`). A bound on a type declaration (`type S[T: Tr]`) holds wherever a program writes or infers `S[X]`. Explicit call type arguments: `f[T](x)`
- `Self` is the impl's type only in the impl body. A `Self` in an impl header (the trait, the target, their type arguments, the binders, the `where` clause) is `E0569`: write the type, `impl From[Point] for Point`. A trait header keeps `Self`
- In an impl body `Self.V(..)`, `Self { x: 1 }` and a `Self.V` or `Self { x }` pattern compile as the type name does. In a trait default body each is `E0570`: `Self` is abstract there, so declare `fn make() -> Self` in the trait and call `Self.make()`
- `E0324 InstantiationCycle`: a generic fn or type that needs a larger copy of itself, for example `fn r[T](x: T, n: Int) { r[List[T]]([x], n - 1) }` or `type P[T] { Node(p: P[(T, T)]) }`. It is an error even if unused, and `n` plays no part. Repair with a recursive type: `type Nest[T] { One(v: T), Many(items: List[Nest[T]]) }`
- An alias whose expansion reaches itself (`type A = A`, `type L = List[L]`, `type F = fn(Int) -> F`) is error E0327 CyclicTypeAlias. To make a recursive type, declare a struct: `type L { items: List[L] }`.
- `@derive`, `@where`, `@invariant`, `@ffi.struct`, `@ffi.opaque` on a type alias are E1110. `@src`, `@deprecated`, `@allow` are legal on an alias and describe the name. `blink fix` deletes the `@derive` line on an alias; to derive, put `@derive` on the struct or enum the alias names, or declare a newtype.
- `E0325 InstanceLimit`: the program needs more than 1,048,576 total weight of generic instances. An instance weighs 1 plus the nodes in its type arguments. No flag changes the limit.
- A call from a fn to itself follows the rule of any other call: `r([], n - 1)` in `fn r[T]` is `E0301`; write `r[T]([], n - 1)`.
- A method may declare its own type parameters: `fn m[U](self, ...)` in a trait, impl or default method. One instance exists per (impl binders, method binders). Brackets after a method name fill only the method's own binders: `c.m[Int]()`, `Tr.m[Int](c)`. A wrong count is E0303. An impl method repeats its trait method's binder list: same count, same position, same bounds, names may differ. A mismatch is E0906. An unfixed binder at a bare call is E0301, and the help prints the receiver. W0604 on a trait method binder fires only on a `final` default. No two type binders in scope share a name (E0326).
- Ranges: `0..n` excludes `n`, `0..=n` includes it (Kotlin's `1..n` includes the end). A bound is any expression: `for i in 0..n + 1` is `0..(n + 1)`, `lo..hi` and `xs.len()..4` are legal. No open-ended range (`0..`) and no `0..<n`; `a..b..c` is `E1141`
- `(0..3) == (0..=2)` is `false`: `==` on ranges compares start, end and kind (`..` or `..=`), not the elements. Collect both sides to compare elements: `let a: List[Int] = (0..3).into_iter().collect()`. `Range[T]` is `Eq` for every `T`, and `Debug` and `Clone` when `T` is. It has no `Hash` (E1400 as a `Map` key or `Set` element), no `Ord` and no `Display` (E0523).
- `Bytes.debug()` is `"Bytes(" + b.to_hex() + ")"`: `Bytes.from_str("hi").debug()` is `Bytes(6869)`, empty bytes are `Bytes()`. The text is the same in `@derive(Debug)` fields, in the `debug()` of a `List`, `Option` or `Map`, in traces, and in the `unwrap` and `assert_eq` message of a `Bytes` value. `debug()` never cuts its output (a trace cuts at 200 characters). The text is not source: `Bytes(6869)` is not a call and does not rebuild the value
- A tuple's `debug()` is each element's debug text in parentheses: `(1, "a").debug()` is `(1, "a")`, also in fields, containers and the `assert_eq` message
- `JsonValue.debug()` is the variant form: `Object([("a", Int(1))])`, `Float(NaN)`, `Null`. `"{v}"` is compact JSON, the same bytes as `json.stringify(v)` (NaN gives `null`). `JsonError` has `Eq`, `Clone` and `Debug`
- `json.parse` (and `json.decode`) accepts nesting depth 512 or less; deeper input is `Err(JsonError)` with `path: ""` and the line and column of the first `[` or `{` past 512, never a crash. `json.stringify`, `json.pretty`, `"{v}"`, `v.debug()` and `==` on `JsonValue` return at any depth; your own recursive walk of a deep value can still overflow the stack
- Keyword parameters follow `--`: `fn f(a: Int, -- b: Str = "x")`. Defaults are constants
- A default must fit every instance of a parameter type that names a type parameter: `x: T = 3` is `E0300`, `x: Option[T] = None` and `xs: List[T] = []` fit. A default never fixes `T`. `[]` is a const only as a keyword or field default
- `Map.remove` returns `Option[V]`. `m[k] = v` is an error; use `m.insert(k, v)`. `channel.new[T](buffer: n)`; `ch.recv()` returns `Option[T]`
- `Float` has a total order (`NaN == NaN`, `-0.0 == 0.0`); use `x.ieee_eq(y)` for IEEE equality. `x == -0.0` is also true for `0.0` and warns (W0706); test the sign with `x.is_sign_negative()`; test for NaN with `x.is_nan()` and for a finite value with `x.is_finite()` (`x.is_infinite()` for `Float.INF` or `-Float.INF`)
- A float literal at an `F32` site, or beside an `F32` operand (`x * 2.0`, `x < 1.0`), is an `F32` rounded once from its digits; `x * 2` is E0300 (write `2.0`), a name never converts (`let y: F32 = 2.0`), and a literal past `F32` range is E1138. `Float` to `F32`: `f.to_f32_checked()` or `F32.try_from(f)`, `Err` only for a finite value too large; `F32` to `Float`: `x.to_float()` or `Float.from(x)`, exact
- `F32` has `debug()` and `clone()` but no `Display`. `x.debug()` writes the shortest digits that read back to the same `F32`: one that holds `0.1` gives `0.1`, while `x.to_float().debug()` gives `0.10000000149011612`. The same text shows in `@derive(Debug)` fields, containers, `assert_eq` messages, `unwrap` panics and `--trace` values
- `F32` is `Serialize` and `Deserialize`: `to_json` gives the `Float` of the shortest digits that give the `F32` back through `Float` (`0.1`, not `0.10000000149011612`), and `from_json` rounds a JSON number to the nearest `F32`. A finite value too large for `F32` is `Err`
- A derived enum writes `{"variant": "Name", "fields": f}`; a Str-backed enum writes its bare string. `f` is an object for a named payload, an array for a positional one (one value is still `[v]`), and `{}` for a unit variant and for every variant of a payload-less enum: `Color.Green` writes `{"variant":"Green","fields":{}}`, never `"Green"`. `from_json` reads an absent `"fields"` as the empty payload of the variant's kind, skips extra keys, and refuses the old `{"type": ...}` shape at `$.variant`
- Derived `from_json` fills a field by the first rule that fits: the key is present (a present `null` too) → the field type reads it; absent with a default → the default, new per decode; absent with no default → the field type reads `null` (`T?` gives `None`), else ``missing field `id` (Int) at $.id`` with the type as written (`(T)` for `v: T`). Unknown keys are skipped, so a key typo leaves a `T?` field `None`. A struct reads only an object. Named variant fields follow the same rules under `$.fields`. A field type that reads `null` also fills an absent key, so a derived reader cannot require a key that may hold `null`. To tell absent from a clear, use your own `Patch[T] { Keep, Clear, Replace(value: T) }` field as `name: Patch[Str] = Patch.Keep`: absent is `Keep`, `{"variant": "Clear"}` is `Clear`
- `Float` and `F32` have built-in math methods (`x.sqrt()`, `x.ln()`, `y.atan2(x)`) and constants (`Float.PI`, `Float.INF`); there is no `math.sqrt(x)` and no `.log()`
- Random values: `rand.int(1..=6)` (a Range, never `rand.int(0, 10)`), `rand.float()` in `[0.0, 1.0)`, `rand.bytes(n)`; effect `Rand`. The default is a CSPRNG. `shuffle` and `choice` come from `import std.random.{shuffle, choice}`; `rand.shuffle(xs)` is E0505
- `@trusted(audit: "ID")` needs an audit id. `@ffi.opaque(header: "h.h", name: "c_type")` declares a C handle type; it needs both `header` and `name` (E1134), and a `blink_` or `__blink_` name is E0849. `lib/std` declares a handle to a runtime C type as `@runtime("blink_x") type T`, with no body
- The entry point is a top-level `fn main` in the file you name; a `main` in an imported module is not it. With none, `blink build` writes no binary, prints `note: no fn main; compiled as a library, no binary written` and exits 0, and `blink run` exits 2 before the compile. Each adds a did-you-mean when a top-level fn is one edit from `main`
- `blink build`, `run` and `test` compile one C unit per module. `--no-per-module` or `BLINK_PER_MODULE=0` builds one C unit, to bisect a per-module bug
- An uncaught panic exits with code 101. That covers `panic`, `todo`, `unreachable`, a failed `assert` outside a test, and a panic the runtime raises (an index out of bounds, an overflow). Under `blink test` the runner records the panic as a failed test, and `blink test` exits 1
- A test body returns () for `return`, with or without `?`. `return` and `return ()` end the test as a pass. `return 5`, `return Ok(())` and `return Err("x")` are E0300. `return panic("x")` fails the test. To fail a test, use assert, panic or `?`. A `return` in a closure uses the closure's own type.
- Hook: `with on_panic(f)` in main's body, once, f: fn(PanicInfo) -> Never. PanicInfo { message: Str, file: Str, line: Int? }. `PanicInfo` is a type of `std.panic`: write `import std.panic.{PanicInfo}` to name it. `with on_panic(f)` and a closure hook `fn(p) {...}` need no import. A qualifier is used only in `q.y`; `panic("x")` stays the built-in after `import std.panic.{PanicInfo}`. Runs at the panic point, nothing unwinds, row charged to main. Not a catch. A panic in the hook gives the default report and exit 101. A hook elsewhere or a second hook is E0565. E0565 labels: `on_panic` is only a `with` item / outside `main` (a closure adds a note) / in a `test` block / a second `on_panic` in `main` / `with on_panic(f) as x` gives no value to bind (span `as x`, help remove `as x`). A binding named `on_panic` hides the built-in; the E0300/E0839 at the item notes the hiding binding. Under `blink test` the hook never runs; test it by calling it directly under mock_env(Map.new()) and assert_panics.
- `trace.log(channel, msg)` writes `[trace:<channel>] <msg>` to stderr when `BLINK_TRACE_CHANNELS` turns the channel on. It has no row and no handler sees it. The program reads the var once, at start: a `,` list, each item trimmed of space and tab, empty items skipped, exact case, `all` anywhere turns on every channel. `msg` is not evaluated when the channel is off. Under `--trace` it writes a `note` event in place of the line, with `channel` and `msg`, or nothing when no traced frame is on its thread; `event:note`, `fn:`, `module:` and `depth:` select it, and `effect:` and `state:` never do. `msg` is lazy and may only read state; anything else is E0566. A fn, parameter or local named `trace` hides `trace.log` in its own scope; a fn of another module does not
- `blink test` ends each test binary after a 10m timeout. `--timeout`, `--memory` and `--processes` set the limits (`30m`, `2G`, `1024`; `none` turns one off); `[test] timeout = "30m"` in blink.toml sets the timeout. A bad value exits 2 before any build

## Standard Library

`std.args` (CLI parsing), `std.db` (the DB effect interface; the SQLite driver is the package `blinklang/sqlite`; the `with` of a connection finalizes each open `Stmt` and closes the database when it exits, also by `?`, `return`, `break` or a caught panic; an uncaught panic skips that exit), `std.http` (HTTP client/server), `std.json` (JSON), `std.net` (TCP and Unix-domain sockets; `wait_any` waits on several Unix handles at once, and on `Os("poll", EBADF)` a loop drops the handles that `is_closed()` reports and waits again; `is_closed()` reports only a close by this program, at the time of the call), `std.panic` (`PanicInfo`), `std.path` (path utilities), `std.random` (`shuffle`, `choice`), `std.semver` (versions), `std.toml` (TOML).
Prelude (auto-imported): `std.str` (string ops), `std.list` (list HOFs), `std.map` (map HOFs), `std.num`, `std.sb`, `std.bytes`, `std.time`, `std.traits` (core traits).
Run `blink doc --list` to list modules, `blink doc <module>` for details.

## Docs

- [Full LLM Reference](llms-full.md): Complete self-contained language reference with all syntax, builtins, methods, and examples
- [Language Spec Index](SPEC.md): Design decisions, philosophy, detailed specification
- [Syntax & Closures](sections/02_syntax.md): fn, let, match, strings, closures, annotations
- [Types & Generics](sections/03_types.md): Structs, enums, generics, traits, tuples
- [Effects & Concurrency](sections/04_effects.md): Effect system, handlers, capabilities, async
- [Modules & FFI](sections/07_trust_modules_metadata.md): Imports, modules, all 15 annotations

## Examples

- [Hello World](examples/hello.bl): CLI args, string interpolation, effects
- [Todo App](examples/todo.bl): Structs, enums, traits, Result, pattern matching, tests
- [Calculator](examples/calculator.bl): Recursive ADTs, contracts, refinement types
- [FizzBuzz](examples/fizzbuzz.bl): Basic control flow
- [Web API](examples/web_api.bl): HTTP server with effects

## Optional

- [Tooling](sections/06_tooling.md): Compiler daemon, LSP, formatter, test framework, package manager
- [Contracts](sections/03b_contracts.md): Refinement types, @requires/@ensures, verification
- [Memory & Errors](sections/05_memory_compile_errors.md): GC, arenas, compilation, diagnostics
