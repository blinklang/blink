## 4. Effect System

### 4.1 Thesis: Effects Are Capabilities Are Security

Blink's effect system is not a type annotation convenience. It is the security architecture of the language.

Every side effect a function can perform -- printing, reading a database, opening a socket, spawning a process -- is a **capability** that must be explicitly declared in the function's signature and granted by its caller. This is the object-capability model (ocap), as pioneered by Mark Miller's E language, applied at the type level: no ambient authority, no implicit permissions, no action-at-a-distance.

The consequences are structural:

- A function with no `!` in its signature **cannot** perform side effects. The compiler proves it, and no built-in free function is an exception (§4.4 *Every side effect has a row*). One exception: a private function or a closure with no `!` can still have `State` in its effective row. The compiler adds `State` when the body reads or writes a module-level `let mut` binding, and the body shows the access. A `pub` function must declare it (§4.16).
- A function declaring `! DB.Read` can query a database but **cannot** write to it, delete from it, or administer it. The compiler proves it.
- A package declaring `capabilities(Net.Connect)` in its manifest **cannot** open a listening socket. The compiler proves it.
- An effect handler can attenuate capabilities -- handing a function a `Net.Connect` that only permits connections to a specific allowlist. The runtime enforces it.

There is no separate "permissions" system, no runtime ACLs, no sandbox configuration files. The effect system **is** all of these things. Capabilities are tracked through the type system, enforced by the compiler, and attenuated through handlers. If your code compiles, the capability discipline is guaranteed.

**Why fine-grained effects must be v1, not v2:**

Coarse effects collapse to meaninglessness within three call levels. Consider a real application:

```blink fragment
import std.http.{Request, Response}

// Coarse effects: what actually happens in practice
fn handle_request(req: Request) -> Response ! IO, DB, Net {
    // This function does IO (logging), DB (queries), Net (external API calls)
    // But so does EVERY request handler. The annotation carries zero information.
    // You learn nothing from the signature that you didn't already know.
}

fn validate_order(order: Order) -> Result[Order, ValidationError] ! IO, DB {
    // "IO" because somewhere deep inside, something logs.
    // "DB" because it checks inventory.
    // But can it WRITE to the DB? Can it DELETE? Who knows? ! DB says nothing.
}
```

With coarse effects, the steady state of any non-trivial codebase is that nearly every function is annotated `! IO, DB, Net`. The effect system degenerates into a binary: "pure" or "everything." This is not a security architecture. This is a boolean.

Fine-grained effects remain meaningful at every level of the call stack:

```blink
fn validate_order(order: Order) -> Result[Order, ValidationError] ! DB.Read, IO.Log {
    // This function can READ the database (check inventory, look up prices)
    // It can LOG (audit trail)
    // It CANNOT write to the database
    // It CANNOT make network calls
    // It CANNOT read environment variables
    // This is a meaningful, enforceable security boundary
}
```

Deferring fine-grained effects to v2 means shipping v1 with a type system feature that provides no security value. The whole thesis -- effects as capabilities -- depends on granularity. Without it, you have Haskell's `IO` monad: one big escape hatch that everything passes through.

---

### 4.2 Effect Declaration Syntax

Effects are declared in function signatures using `!` (bang) after the return type (or after the parameter list if the function returns `()`):

```blink
// Pure function -- no effects, no bang
fn add(a: Int, b: Int) -> Int {
    a + b
}

// Single effect, returns ()
fn log_message(msg: Str) ! IO.Log {
    io.log(msg)
}

// Single effect with return type
fn read_config(path: Str) -> Result[Config, FsError] ! FS.Read {
    let text = fs.read(path)?
    Ok(parse_config(text))
}

// Multiple fine-grained effects
fn process_order(id: Int) -> Result[Receipt, OrderError] ! DB.Read, DB.Write, IO.Log {
    let order = db.query_one(t"SELECT * FROM orders WHERE id = {id}")?
    io.log("Processing order {id}")
    let receipt = Receipt { order_id: id, total: order.total }
    db.execute(t"INSERT INTO receipts ...")?
    Ok(receipt)
}

// Parent effect grants all children
fn dangerous_migration() ! DB {
    // DB grants DB.Read and DB.Write -- the whole tree
    db.exec(t"DROP TABLE legacy_data")?
    db.exec(t"INSERT INTO migrations ...")?
    db.query(t"SELECT count(*) FROM migrations")?
}
```

The `!` was chosen by 3-2 vote over `/`. It universally signals danger or impurity (`!` in Scheme for mutation, Rust for macros, Swift for throwing). It is a single character -- maximally token-efficient. It is visually distinctive in a signature. It does not collide with any operator in expression position.

**The explicit empty row `! ()`.** `! ()` is the empty effect row written out. It means "no effects", the same as an omitted row; it is not a return type. Its one use is on an `@ffi` decl, where the row is a claim the author must write and a missing row is an error (§9.1). On any other function, fn type or trait method signature, the compiler already proves purity, so `! ()` is an error there. The grammar admits `()` after `!` everywhere, but `! ()` outside an `@ffi` decl is an error. Both spellings denote the same row, so `c_strlen` still checks against `fn(Ptr[U8]) -> Int`.

```blink
// intentional-error example
fn add(a: Int, b: Int) -> Int ! () {   // error[EmptyRowOutsideFfi]
    a + b
}
```

```
error[EmptyRowOutsideFfi]: `! ()` is only for `@ffi` declarations
 --> math.bl:2:31
  |
2 | fn add(a: Int, b: Int) -> Int ! () {
  |                               ^^^^ no row already means no effects
  |
  = help: remove `! ()`; it is required only on an `@ffi` decl whose foreign
          code has no effects (§9.1)
```

In a fn type the help says the same thing: `let f: fn(Ptr[U8]) -> Int ! () = c_strlen` is rejected with "in a fn type, no row already means pure; remove `! ()`". `()` cannot be combined with an effect name: `! (), IO` is a parse error.

---

### 4.3 Effect Hierarchy

Effects are declared as hierarchical trees. A parent effect grants all of its children. Children are independent capabilities that can be granted individually.

```blink fragment
effect FS {
    effect Read       // read file contents, list directories, read file metadata
    effect Write      // create files, write contents, rename
    effect Delete     // remove files and directories
    effect Watch      // watch for filesystem changes
}

effect Net {
    effect Connect    // outbound TCP/UDP/HTTP connections
    effect Listen     // bind and listen on ports
    effect DNS        // DNS resolution
}

effect DB {
    effect Read       // SELECT, read-only queries; prepare; bind, column, reset, finalize on a Stmt (§4.4.10); their session forms (§4.4.4)
    effect Write      // INSERT, UPDATE, DELETE, CREATE, DROP, ALTER — all mutations; step on a Stmt (§4.4.10); sessions (§4.4.4)
}

effect IO {
    effect Print      // stdout
    effect Eprint     // stderr, except io.log
    effect Log        // structured logging subsystem
    @handle_all
    effect Read       // read standard input (operations in §4.4.9)
}

effect Env {
    effect Read       // read environment variables
    effect Write      // set environment variables
    effect Exit       // terminate the process
}

@handle_all            // a handler implements every primitive operation (§4.7.1)
effect Time {          // the types and the operations are in §3.2.3
    effect Read {     // read the wall clock and the monotonic clock
        fn read() -> Instant
        fn monotonic() -> Monotonic
    }
    effect Sleep {    // sleep / delay execution
        fn sleep(d: Duration)
    }
}

@handle_all
effect Rand           // generate random numbers (leaf effect, operations in §4.4.7)

effect Crypto {
    effect Hash       // no operations in v1; a digest is a pure function in std.digest and needs no effect
    effect Sign       // no operations in v1
    effect Encrypt    // no operations in v1
    effect Decrypt    // no operations in v1
    effect Random {   // random bytes from the operating system; only the root handler (§4.4.12)
        fn random_bytes(n: Int) -> Bytes
    }
}

effect Process {
    effect Spawn      // spawn child processes
    effect Signal     // send signals to processes
    effect Trap       // take signals sent to this program (§4.4.8)
}

effect State          // reads or writes module-level `let mut` (leaf effect: no operations, no handler, §4.16)

effect Async          // suspends, spawns or joins tasks (leaf effect: no operations, no handler in v1, §4.13)

```

**Granting rules:**

| Declaration | What you can use |
|---|---|
| `! FS.Read` | `fs.read(...)`, `fs.list_dir(...)`, `fs.stat(...)` -- read-only FS operations |
| `! FS.Read, FS.Write` | Read and write, but not delete or watch |
| `! FS` | All FS operations: read, write, delete, watch |
| `! DB.Read` | Read-only database queries: `db.query(...)`, `db.query_one(...)`; `db.prepare(...)`, `bind`, `column`, `get`, `get_opt`, `reset` and `finalize` on a `Stmt` (§4.4.10); `db.query_on(...)`, `db.query_one_on(...)`, `db.prepare_on(...)` (§4.4.4) |
| `! DB.Write` | Database mutations: `db.exec(...)`, `db.execute(...)`, `db.begin()`, `db.commit()`, `db.rollback()`; `step` on a `Stmt` (§4.4.10); `db.transaction()`, `db.open_session(...)`, `db.close_session(...)`, `db.exec_on(...)`, `db.execute_on(...)` (§4.4.4) |
| `! DB` | Full database access: read and write |

**An effect name must exist.** Every name in an effect row must be a built-in effect (above) or one the program declares (§4.12). Any other name is rejected with `UnknownEffect` (E0538). There is no `FFI` effect, so `! FFI` is the usual way to meet this error; for that name the diagnostic adds a help line that points to §9.1:

```
error[UnknownEffect]: unknown effect `FFI`
 --> sys.bl:3:24
  |
3 | fn c_getpid() -> Int ! FFI
  |                        ^^^ no effect named `FFI`
  |
  = help: a foreign call is not an effect of its own; declare the effects the
          foreign code has (`IO`, `FS`, `Net`, ...); `State` if it changes
          process-wide C state no argument reaches (the fd table, errno, a C
          global); or `! ()` if it has none (§9.1)
```

No fix is machine-applicable: an effect row on an `@ffi` decl is a claim about foreign code, and no tool writes that claim for the author.

**A built-in effect name is reserved.** A top-level `effect` declaration may not take the name of a built-in effect: `FS`, `Net`, `DB`, `IO`, `Env`, `Time`, `Rand`, `Crypto`, `Process`, `State` or `Async`. The error is `ReservedEffectName` (E0559). It holds in every module, `pub` or not, with or without sub-effects. So `Time` in a row, in `with`, in a handler and in a `time.x()` call is always the built-in effect, in every module, and no import is needed to reach it. The rule compares the lowercase form of the name, because the handle is the lowercase form (§4.4): `Io` has the handle `io`, which is the handle of `IO`, so `effect Io` is an error at its name, as are `Fs`, `NET` and `TIME`. The message says that the handle is reserved (``the handle `io` is reserved for the built-in effect `IO` ``), and a note lists the reserved handles. The rule covers the top-level name only. A sub-effect may have the name of a built-in effect, because its handle is the handle of its parent. The rule reserves the `effect` declaration only. A `type` with a built-in effect name is legal, and in a type position the user type is the one named in its module.

```blink
effect Clock {
    effect Time {                      // legal: a sub-effect, and its handle is `clock`
        fn now() -> Int
    }
}

type Time { t: Int }                   // legal: a type, not an effect

fn stamp() -> Int ! Clock.Time {
    clock.now()
}

fn wall() -> Instant ! Time.Read {     // `Time` is the built-in effect
    time.read()
}

effect Io { effect Say { fn say(msg: Str) } }     // error[E0559]: `Io` has the handle `io`, the handle of the built-in `IO`
effect TIME { effect Now { fn now() -> Int } }    // error[E0559]: `TIME` has the handle `time`, the handle of the built-in `Time`
```

```
error[ReservedEffectName]: `Time` is a built-in effect name
 --> clock.bl:1:8
  |
1 | effect Time {
  |        ^^^^ reserved: `Time` is a built-in effect
  |
  = help: rename it, for example `effect Clock`
  = help: to replace the clock in tests, write `handler Time { ... }` and use `with`
```

A test that needs a fake clock does not declare a second `Time`. It writes a handler for the built-in one (§4.7).

`Trace`, `Channel`, `Ffi` and `Default` are reserved too, because `trace`, `channel`, `ffi` and `default` are compiler-known names (§4.4 *Compiler-known names that are not handles*). A user effect `Trace` would give the text `trace.log(a, b)` a second meaning with the same argument types, and a forgotten row would then write a trace line and give no error. The lowercase comparison covers these four too, so `effect TRACE` is E0559. They have no handle, so the message says that the name is a compiler-known name:

```blink pending
effect Trace { effect Go { fn log(a: Str, b: Str) } }    // error[E0559]: `trace` is a compiler-known name; help: another name, such as `Tracing`
effect Channel { effect Go { fn ping() -> Int } }        // error[E0559]
effect Ffi { effect Go { fn ping() -> Int } }            // error[E0559]
effect Default { effect Go { fn ping() -> Int } }        // error[E0559]
effect Tracing { effect Go { fn log(a: Str, b: Str) } }  // OK: the handle is `tracing`
```

Declaring a parent is syntactic sugar for declaring all children. `! FS` and `! FS.Read, FS.Write, FS.Delete, FS.Watch` are identical to the compiler. The short form exists for the (rare) functions that genuinely need everything; the long form is what most functions should use.

**A qualified effect name.** An effect name can carry the qualifier of the module that declares it: `! lib.Log`, `! lib.Store.Read`. The form works in every slot that takes the bare name (§10.1 *Qualified Access*). The first part of a dotted name resolves by import lookup, not by case. If an import qualifier in scope has that name, the part is a module and the rest names the effect: in `lib.Store.Read`, `lib` is the module and `Store.Read` is the effect. If no import qualifier has that name, the name is parent.child, as in `FS.Read`. Case is a style rule only. It does not decide how a name resolves.

A bare name and a qualified name for one effect name the same effect. A name means the declaration, not the spelling (§3.4 *Identity, not spelling, selects behavior*). The two spellings mix in one row, and the row keeps the effect once:

```blink
import lib
import lib.{Log}

fn both() ! lib.Log, Log {    // lib.Log and Log are one effect
    log.log("get")
}

fn main() {
    with handler lib.Log {
        fn log(msg: Str) { }
    } {
        both()
    }
}
```

A qualified sub-effect has three parts, the module and then the effect path:

```blink
fn load(k: Str) -> Int ! lib.Store.Read {
    store.get(k)
}
```

**A dotted name must not be both a module and an effect.** If an import qualifier and an effect have the first part's spelling, the name is ambiguous. The compiler rejects it with `AmbiguousEffectQualifier` (E0561). The error names the fix: give the import an alias (§10.5 *Import Aliases*).

```blink
import vendor.FS              // the module qualifier is `FS`; the module declares `Read`

fn load() ! FS.Read {         // E0561: `FS` is also the built-in effect FS
    fs.read("a.txt")
}
```

```
error[AmbiguousEffectQualifier]: `FS.Read` is both a module path and an effect name
 --> app.bl:3:12
  |
3 | fn load() ! FS.Read {
  |             ^^ `FS` is an import qualifier and an effect
  |
  = help: give the import an alias: `import vendor.FS as vendor_fs`
```

**Every failure in an effect slot is E0538.** `UnknownEffect` (E0538) covers each name in an effect slot that does not resolve to an effect. The message is different for each cause, and the message always says that an effect was expected. There are three causes:

```
error[UnknownEffect]: unknown module `nosuch` in effect `nosuch.Log`
 --> app.bl:3:14
  |
3 | fn f() ! nosuch.Log {
  |          ^^^^^^ no module `nosuch` is imported; an effect was expected
```

```
error[UnknownEffect]: module `lib` does not export an effect `Nope`
 --> app.bl:3:14
  |
3 | fn f() ! lib.Nope {
  |          ^^^^^^^^ no effect `Nope` in `lib`
```

```
error[UnknownEffect]: `Pt (lib)` is not an effect
 --> app.bl:3:14
  |
3 | fn f() ! lib.Pt {
  |          ^^^^^^ `Pt` is a type; an effect was expected
```

A bare name that no import brings in is also E0538. If exactly one import exports an effect with that name, the diagnostic adds a help line with the qualified spelling. If two or more imports export the name, the help line is not shown, because the compiler does not choose for the author:

```
error[UnknownEffect]: unknown effect `Log`
 --> app.bl:4:14
  |
4 | fn f() ! Log {
  |          ^^^ no effect named `Log` is in scope
  |
  = help: did you mean `lib.Log`?
```

**Interface effects and world effects.** A built-in effect is of one of two kinds:

| Kind | Meaning | Built-in effects |
|---|---|---|
| Interface effect | Only a handler implements it. No foreign call has it as its effect. | `DB`, `Crypto` |
| World effect | Something outside the program does it: the host, the file system, the network, the clock, the task scheduler. | `FS`, `Net`, `IO`, `Env`, `Time`, `Rand`, `Process`, `State`, `Arena`, `Async` |

A user-declared effect (§4.12) is an interface effect. `Arena` is built in but is not in the reserved list below; §5.2 defines it. The row of an `@ffi` decl names world effects only, because a foreign call does not run through a handler (§4.5, *Proven and assumed rows*). A row that names `DB`, `Crypto`, a child of either, or a user-declared effect gets `ForeignRowNamesRoutingEffect` (W0553, §9.1, *Foreign Rows Inside a Built-in Effect's Handler*).

**Why hierarchical and not flat:**

A flat list of 30+ effects is unusable. Hierarchy provides two things: (1) grouping -- `FS.*` are all filesystem-related, so the handle namespace is coherent; and (2) a short form -- when a function genuinely needs all filesystem operations, `! FS` is one annotation, not four. The hierarchy matches how humans and AI think about capability domains.

---

### 4.4 Effect Handles

Declaring an effect in a function signature permits the calls through its **handle**. The handle is the only way to access the effect's operations. There are no free functions for IO, no global `print` -- only `io.print(...)`, available when the function declares `! IO.Print` or `! IO`.

```blink pending
fn example() ! IO.Print, FS.Read, DB.Read, Net.Connect, Crypto.Random {
    io.print("Starting...")          // IO.Print handle (no newline)
    io.println("Done!")              // IO.Print handle (with newline)
    let data = fs.read("input.txt")? // FS.Read handle
    let rows = db.query(t"SELECT *..")? // DB.Read handle — t"..." builds a Template[DB]
    let resp = net.get(url)?          // Net.Connect handle
    let salt = crypto.random_bytes(16) // Crypto.Random handle
}
```

**IO operations by dispatch mode:**

| Operation | Argument | Behavior | Handler-dispatched | Handler-interceptable | Trace |
|---|---|---|---|---|---|
| `io.print(x)` | `T: Display` | stdout, no newline | Yes (`IO.Print`) | Yes | Yes |
| `io.println(x)` | `T: Display` | stdout, with newline | Yes (`IO.Print`) | Yes | Yes |
| `io.log(x)` | `T: Display` | stderr, `[LOG]` prefix + newline | Yes (`IO.Log`) | Yes | Yes |
| `io.read_line()` | — | next stdin line, `None` at end of input (§4.4.9) | Yes (`IO.Read`) | Yes | Yes |
| `io.read_all()` | — | all stdin that is left (§4.4.9) | Yes (`IO.Read`) | Yes | Yes |
| `io.read_bytes(n)` | `Int` | exactly `n` stdin bytes, fewer only at end of input (§4.4.9) | Yes (`IO.Read`) | Yes | Yes |
| `io.eprintln(x)` | `T: Display` | stderr, with newline | Yes (`IO.Eprint`) | Yes | Yes |
| `io.eprint(x)` | `T: Display` | stderr, no newline | Yes (`IO.Eprint`) | Yes | Yes |
| `io.print_raw(s)` | `Str` | raw stdout, no newline | Yes (`IO.Print`) | Yes | Yes |
| `io.eprint_raw(s)` | `Str` | raw stderr, no newline | Yes (`IO.Eprint`) | Yes | Yes |
| `io.print_raw_bytes(b)` | `Bytes` | raw stdout, the bytes as they are | Yes (`IO.Print`) | Yes | Yes |

`io.print_raw` and `io.print_raw_bytes` are operations of `IO.Print`. The innermost `IO.Print` handler receives them, a handler can intercept them, and they emit trace records. `io.eprint_raw` is an operation of `IO.Eprint`, as `io.print_raw` is an operation of `IO.Print`. Use the `_raw` operations when you need exact output with no newline added and an immediate flush (for example, streaming JSON fragments or progress indicators). Prefer `io.print`/`io.println` for application code; reserve `_raw` for low-level tooling.

**`_raw` writes.** The default (root) `IO.Print` handler keeps the byte contract of the `_raw` operations: it writes every byte of the argument, and it flushes them before the operation returns. The default `IO.Eprint` handler keeps the same contract for `io.eprint_raw`. `io.print_raw_bytes(b)` writes NUL bytes and bytes that are not UTF-8 as they are, for binary output such as an image or a protocol frame. Under the default `IO.Print` handler, output from `io.print`, `io.println` and the stdout `_raw` operations appears on stdout in call order. A handler that intercepts these operations decides where its output goes, so the byte contract and the order rule do not apply to it.

A handler that omits `print_raw_bytes` forwards the call to the enclosing handler (§4.7.1 *Completeness and auto-delegation*). `IO.Print` is not marked `@handle_all`, so the omission gives no `PartialHandler` warning (W0545). A handler that omits `print_raw` runs the default body, which calls `print_no_nl`, so the handler receives the text as a `print_no_nl` call. The default handler implements both `_raw` operations itself, so it keeps the byte contract. The test helpers `capture_print` and `capture_stdout` handle `print_raw_bytes` too, so binary output in their block does not reach the real stdout (§8.10.1).

A handler operation that delegates to the enclosing `default` can still send output outward. The row that such a delegation adds at the `with` site is an open question (§4.7.1 *Completeness and auto-delegation*).

```blink
fn progress(done: Int, total: Int) ! IO.Print {
    io.println("copying")
    io.print_raw("\r{done}/{total}")  // appears after "copying"
}
```

**The `io` handle has no other operations.** The operations in the table above and in §4.4.9 are all of them. There is no `io.debug`. A call `io.debug(x)` is E0505. The §4.4 removed-names table has no row for it, because it holds only names that a released version accepted (§3.2 *Removed methods*), and no released version accepted `io.debug`. So the error has no fix line.

```blink
fn trace(n: Int) ! IO.Print {
    io.debug(n)
}
```

```
error[UnresolvedMethod]: no member `debug` on module `io`
 --> trace.bl:2:8
  |
2 |     io.debug(n)
  |        ^^^^^ `io` has no operation `debug`
```

**Argument types.** Each non-`_raw` operation takes any `Display` value, as `sb.write` and `"{x}"` do (§3.6 *Display Format Protocol*). So `io.println(42)`, `io.println(p)` and `io.println("n = {n}")` all compile, and a value with no `Display` impl is `error[E0523]` at the argument. `io.print_raw` and `io.eprint_raw` take `Str` only, and `io.print_raw_bytes` takes `Bytes`. The split follows the `_raw` name: `io.eprint` and `io.eprintln` take `Display`, and `io.eprint_raw` takes `Str`. A non-`Str` argument to a `_raw` operation is a type mismatch:

```
error[TypeError]: mismatched types
 --> progress.bl:4:18
  |
4 |     io.print_raw(done)
  |                  ^^^^ expected `Str`, found `Int`
  |
  = help: render it first: `io.print_raw("{done}")`
```

**Print, eprint and log handler operations take `Str`.** The generic surface is a stdlib wrapper, not a generic effect operation. `io.println(x)` renders `x` via `x.display()`, then performs the handler operation with the result; `io.print`, `io.eprint`, `io.eprintln` and `io.log` do the same. The handler operations are:

| Effect | Operation | Called by |
|---|---|---|
| `IO.Print` | `fn print(msg: Str)` | `io.println(x)`; the default handler writes `msg` and a newline |
| `IO.Print` | `fn print_no_nl(msg: Str)` | `io.print(x)` |
| `IO.Print` | `fn print_raw(s: Str)` | `io.print_raw(s)`; derived: the default body calls `print_no_nl(s)` |
| `IO.Print` | `fn print_raw_bytes(b: Bytes)` | `io.print_raw_bytes(b)`; primitive |
| `IO.Eprint` | `fn eprint(msg: Str)` | `io.eprintln(x)`; the default handler writes `msg` and a newline to stderr |
| `IO.Eprint` | `fn eprint_no_nl(msg: Str)` | `io.eprint(x)` |
| `IO.Eprint` | `fn eprint_raw(s: Str)` | `io.eprint_raw(s)`; derived: the default body calls `eprint_no_nl(s)` |
| `IO.Log` | `fn log(msg: Str)` | `io.log(x)` |
| `IO.Read` | `fn read_bytes(n: Int) -> Bytes` | `io.read_bytes(n)`; primitive |
| `IO.Read` | `fn read_line() -> Option[Str]` | `io.read_line()`; derived (§4.4.9) |
| `IO.Read` | `fn read_all() -> Str` | `io.read_all()`; derived (§4.4.9) |

A trace `effect` event for one of these calls has the call as its `op` (`io.println`) and the declared parameter names as its `args` keys (`msg`) (§8.15.10).

The `IO.Read` operations take and return other types (§4.4.9). The wrapper selects the operation; it does not add the newline to `msg`. A handler therefore sees the same `msg` for `io.println(42)` and `io.println("42")`: the text `42`, with no newline.

**`IO.Eprint` is the stderr effect.** `io.eprintln`, `io.eprint` and `io.eprint_raw` are operations of `IO.Eprint`. They have a row, a handler can intercept them, and they emit trace records, as the `IO.Print` operations do. `! IO` grants `IO.Eprint`. The sub-effects of `IO` are independent: `! IO.Print` and `! IO.Log` do not grant `IO.Eprint`. `IO.Eprint` is not marked `@handle_all`. A handler that omits `eprint` or `eprint_no_nl` forwards the call to the enclosing handler (§4.7.1 *Completeness and auto-delegation*), and the omission gives no `PartialHandler` warning (W0545). A handler that omits `eprint_raw` runs the default body, so the handler receives the text as an `eprint_no_nl` call. `IO.Log` and `IO.Eprint` do not share operations: `capture_log` sees no text from `io.eprintln`, and `capture_eprint` sees no text from `io.log` (§8.10.1).

```blink
import std.testing.{capture_eprint}

fn warn(msg: Str) ! IO.Eprint {
    io.eprintln("warn: {msg}")
}

fn silent() {
    io.eprintln("x")      // error[UndeclaredEffect] E0500: `io.eprintln` requires `IO.Eprint`
}

fn quiet() ! IO.Print {
    warn("x")             // error[UndeclaredEffect] E0500: `warn` requires `IO.Eprint`
}

fn fail_hard(msg: Str) ! Env.Exit {
    io.eprintln("fatal: {msg}")   // error[UndeclaredEffect] E0500: `io.eprintln` requires `IO.Eprint`
    env.exit(2)                   // help: for an internal error, call panic(...) and install on_panic in main
}

fn main() ! IO {
    let got: List[Str] = []
    with capture_eprint(got) { warn("a") }
    io.println("captured {got.len()}")   // stdout: captured 1
    warn("b")                            // stderr: warn: b
}
```

A handler for `IO.Eprint` sees `msg` with no newline, as a handler for `IO.Print` does. The operation is the same for the `Display` form and the `_raw` form:

```blink
import std.testing.{capture_eprint}

fn main() ! IO {
    let got: List[Str] = []
    with capture_eprint(got) {
        io.eprintln("warn: a")       // the handler gets "warn: a"
        io.eprint_raw("warn: a")     // the handler gets "warn: a"
    }
    for line in got {
        io.println(line)             // stdout: warn: a, twice
    }
}
```

**Runtime writes are not operations.** Only six kinds of write to stderr are not `IO.Eprint` operations: the panic and abort messages, the assert-failure messages, the test runner report, the trace output (§8.15), the line about the limit on foreign waits (§4.13 *The limit on foreign waits*), and the error line of an `Err` that `main` returns (§2.1). The runtime makes these writes. They have no row, and no handler receives them. This list is closed. A `trace.log` call (§8.15.7) writes trace output, so it is on the list and adds no kind to it. A panic hook (§2.20) adds nothing to the list: the hook is Blink code, and each write in it is an ordinary operation. `main` pays the row of the hook, at the `with` that installs it (§4.7.1). Blink code that writes to stderr calls `io.eprintln`, `io.eprint` or `io.eprint_raw`, and those calls are `IO.Eprint` operations. That holds for stdlib code and for the test runner's own Blink code too: such a call is an ordinary operation. It escapes the handler of a user's `with` only when it runs outside the dynamic scope of that `with`. A panic inside `with capture_eprint(got) { ... }` still reaches the terminal, and its text does not land in `got`:

```blink
import std.testing.{capture_eprint}

fn main() ! IO {
    let got: List[Str] = []
    with capture_eprint(got) {
        io.eprintln("before")        // got is ["before"]
        panic("boom")                // the message reaches the terminal; got does not change
    }
}
```

**Handle naming is deterministic:**

| Effect | Handle | Operations |
|---|---|---|
| `IO` / `IO.*` | `io` | `io.print(...)`, `io.println(...)`, `io.log(...)`, `io.eprintln(...)`, `io.eprint(...)`, `io.print_raw(...)`, `io.eprint_raw(...)`, `io.print_raw_bytes(...)`, `io.read_line()`, `io.read_all()`, `io.read_bytes(...)` (§4.4.9) |
| `FS` / `FS.*` | `fs` | `fs.read(...)`, `fs.write(...)`, `fs.list_dir(...)`, `fs.stat(...)`, `fs.delete(...)`, `fs.watch(...)` (§4.4.5) |
| `DB` / `DB.*` | `db` | `db.query(...)`, `db.query_one(...)`, `db.exec(...)`, `db.execute(...)`, `db.prepare(...)`, `db.begin()`, `db.commit()`, `db.rollback()`, `db.transaction()` and the session ops (§4.4.4); on a `Stmt`: `s.bind(...)`, `s.column(...)`, `s.get(...)`, `s.get_opt(...)`, `s.reset()`, `s.finalize()` (`DB.Read`) and `s.step()` (`DB.Write`) (§4.4.10) |
| `Net` / `Net.*` | `net` | `net.request(...)`, `net.get(...)`, `net.post(...)`, `net.listen(...)`, `net.dns(...)` |
| `Env` / `Env.*` | `env` | `env.args()`, `env.var(...)`, `env.vars()`, `env.cwd()`, `env.pid()`, `env.set_var(...)`, `env.remove_var(...)`, `env.exit(...)` (§4.4.3) |
| `Time` / `Time.*` | `time` | `time.read() -> Instant` (wall clock), `time.monotonic() -> Monotonic`, `time.sleep(Duration)` (§3.2.3) |
| `Rand` | `rand` | `rand.int(Range[Int])`, `rand.float()`, `rand.bytes(Int)` (§4.4.7) |
| `Crypto` / `Crypto.*` | `crypto` | `crypto.random_bytes(Int)` (§4.4.12). `Crypto.Hash`, `Crypto.Sign`, `Crypto.Encrypt` and `Crypto.Decrypt` have no operations in v1. A digest is the pure `Sha256.of` or `Sha512.of` in `std.digest`, a MAC is in `std.mac` and a password hash is in `std.password` (§3.2.3); none of them needs an effect |
| `Process` / `Process.*` | `process` | `process.run(...)`, `process.spawn(...)`, `process.wait(...)`, `process.signal(...)`, `process.trap(...)`, `process.exec(...)`, `process.can_limit(...)` (§4.4.8) |

`State`, `Async` and `Arena` have no handle. `async.spawn` and `async.scope` are core concurrency forms, not handle ops (see *Compiler-known names that are not handles* below, and §4.13).

The handle is always the lowercase form of the top-level effect name. Sub-effects do not create separate handles -- they control which *methods* on the handle are available. With `! FS.Read` declared, only `fs.read(...)`, `fs.list_dir(...)` and `fs.stat(...)` compile. Calling `fs.write(...)` with only `FS.Read` declared is a compile error:

```blink
fn read_only() ! FS.Read {
    let data = fs.read("config.toml")  // OK
    fs.write("config.toml", data)      // COMPILE ERROR
}
```

```
error[UndeclaredEffect]: insufficient effect capability
 --> config.bl:3:5
  |
3 |     fs.write("config.toml", data)
  |     ^^^^^^^^ `fs.write` requires effect `FS.Write`
  |
  = note: function `read_only` only declares `FS.Read`
  = fix: add `FS.Write` to effect declaration:
  |
1 | fn read_only() ! FS.Read, FS.Write {
  |                         +++++++++
```

**The effects available at a site.** A handle use `h.op(...)` finds the effects that have the handle `h` among the effects available at the use. The effects available at a site are the effects in the row of the enclosing fn, and the effect of each `with` item that encloses the site (§4.7). One effect that the row and a `with` both name counts once. If one available effect has the handle `h`, the use goes to it. If none has it, the use is `UndeclaredEffect` (E0500). If two or more have it, the use is `EffectHandleCollision` (E0562), and §4.12 *One handle for two effects* gives the fix. Handles compare in lowercase, so the handle of `Ab` and the handle of `AB` are the same.

```blink
effect Log { effect Emit { fn log(msg: Str) } }

fn f() ! Log { log.log("x") }          // OK: one available effect has the handle `log`

fn g() ! Log {
    with handler Log.Emit { fn log(msg: Str) { } } {
        log.log("y")                   // OK: the row and the `with` name one effect, `Log`
    }
}
```

The available effects say if a call through a built-in handle is permitted. They do not say what the name means: `fs` is the handle of `FS` in every function (§3c.4 *The names of the built-in handles*). So a forgotten row is E0500 with the row to add, also when an import binds a module qualifier `fs`:

```blink
import std.fs.{FsError}

fn load(p: Str) -> Result[Str, FsError] {
    fs.read(p)                         // error[E0500]: `fs.read` requires `FS.Read`; fix: add effect `FS.Read`
}
```

**Why handles instead of free functions:**

When you read `fs.read(path)`, you know two things immediately: (1) this is a filesystem read, and (2) the enclosing function must declare `! FS.Read`. The handle is a visual anchor that traces directly back to the capability in the signature. An AI reading the function body can verify effect correctness locally -- no import resolution, no global namespace lookup.

Handles also enable the handler mechanism (section 4.7). Because all effect operations route through a handle object, swapping the implementation behind the handle is straightforward. The handle is simultaneously a namespace, a capability proof, and a dispatch point.

**Every side effect has a row.** Three rules make the §4.1 claim ("a function with no `!` cannot perform side effects") true for the whole language, the stdlib included:

1. No compiler-known free function performs a side effect.
2. Every stdlib function and method declares a row that is a sound upper bound on its observable effects. An empty row means that the function is pure, or that it diverges with result type `Never`.
3. An operation that consumes a value that a handle op made is a handle op of the same effect. The handler that made the value answers the operation. Under a mock `Process` handler, `process.spawn` returns a `Child` that the handler makes with `Child.mock`, and `process.wait(child)` goes to the same mock, never to the real runtime (§4.4.8).

Rule 2 permits a second tier: a std function or method that has a row but is not a handle op, such as `udp_bind`, `unix_listen` and `tcp_connect` (§4.4.6), and `terminal_width` (§4.4.11). Rule 3 permits this only when no handle op made the value that the function consumes. The effect row gates a second-tier function as it gates a handle op, but no handler can intercept it (§4.10).

**Every handle op is in a declaration.** Each op of a built-in handle (the handles of the §4.3 effects in the table above: `io`, `fs`, `db`, `net`, `env`, `time`, `rand`, `crypto` and `process`) is an operation of an effect declared in §4.4. The rule covers the handles of §4.3 effects only. The names in *Compiler-known names that are not handles* below are not handles, so the rule says nothing about them. There is no other handle op, and no list of exceptions. The name of each op of a built-in effect starts with a lowercase letter, so an uppercase letter after the dot never means an op (§3c.4 *The names of the built-in handles*). A call `h.name(...)` where the effect of `h` declares no op `name` is E0505, whatever the runtime can do. State that has no declared op reaches a program only through a std function that has a row: the width of the terminal, a raw file descriptor, and the error code of the last call are such state. Std binds the runtime for that function with a foreign declaration (§9.1), and the row of the function is the row of that declaration. The function is second tier. So every handle op has a row that a program can name, also in the clause row of a handler (§4.7.1).

**Compiler-known names that are not handles.** Some compiler-known names use the `name.member(...)` form of a handle but are not handles. This is the full list:

| Name | Forms | Rules |
|---|---|---|
| `async` | `async.spawn(f)` and `async.scope { ... }`, with the postfix `.await` on the `Handle[T]` that a spawn returns | §4.13 |
| `channel` | `channel.new[T](buffer: N)` | §4.13 |
| `trace` | `trace.log(channel, msg)` | §8.15.7 |
| `ffi` | `ffi.scope()` and the other compiler-known functions of the `ffi` namespace | §9.1.1 |
| `default` | `default.op(args)` in the body of a handler operation | §4.7.1 |

The list is closed. A new name goes on it only by a change to this section. For each name on the list:

- It is not a handle. Its forms are not handle ops, no effect declares them, and no handler can intercept them. The rule *Every handle op is in a declaration* does not apply to them.
- A form is a call form. It is not a value. A read of `async`, `channel`, `trace` or `ffi`, or of one of their forms, with no call is `UndefinedVariable` (E0506), as a read of a handle is (§3c.4). `let f = async.spawn` is an example (§4.13 *A call form only*). `default` follows its own rule (E0544, §4.7.1).
- A form in the table keeps its built-in meaning in a file where an import binds a module qualifier of the same spelling (§10.5). Any other `name.x` in that file uses the qualifier. *A module named as one of these names*, below, shows both.

```blink
fn work() -> Int { 21 * 2 }

fn main() {
    async.scope {
        let h = async.spawn(work)    // OK: a call of the form
        io.println("{h.await}")      // 42
    }
    let t = trace.log                // ERROR E0506: `trace` is not a value
}
```

**A module named as one of these names.** The std module `std.channel` declares `Received` (§4.13, *Receiving with a time limit*), so its import binds the qualifier `channel`. `channel.new` is still the built-in form, and `std.channel` never declares a `new`. `channel.Received` is the type of the module. A variant behind the qualifier is E1007, as for every module (§3.5):

```blink
import std.channel.{Received}
import std.time.{Duration}

fn first(ch: Channel[Int]) -> channel.Received[Int] ! Async {    // OK: the type of the module
    ch.recv_timeout(Duration.ms(50))
}

fn main() {
    let ch = channel.new[Int](buffer: 1)                         // OK: the built-in form
    ch.send(7)
    assert_eq(first(ch), Received.Value(7))                      // OK
    let v = channel.Received.Value(7)                            // error[E1007]: use `Received.Value(7)`
}
```

A module of a program can have such a name too. Here `src/channel.bl` declares `pub fn drain(ch: Channel[Int]) -> Int` and `pub fn new() -> Str`. The built-in form hides the `new` of the module, so a caller reaches that function through an alias or a selective import:

```blink fragment
import channel as chan
import channel.{new as new_label}

fn main() {
    let ch = channel.new[Int](buffer: 1)    // the built-in form
    ch.close()
    io.println("{chan.drain(ch)}")          // the module
    io.println(chan.new())                  // the module
    io.println(new_label())                 // the module
}
```

With `import channel` and no alias, `channel.drain(ch)` calls the function of the module, and `channel.new[Int](buffer: 1)` is the built-in form. A local binding named `channel` hides both, as §8.15.7 says for `trace`.

**A handle op has one call form.** A program calls a handle op through its handle: `handle.op(value, ...)`, as in `process.wait(child)` and `net.serve(server)`. A value that a handle op made is an argument. It is never the receiver. `v.op(...)` is a method call: it searches traits only (§3c.4 *Trait Method Lookup*) and never reaches a handler, also when `v` holds a value that a handle op made. So `child.wait()` is E0505 (UnresolvedMethod). This rule does not apply to `.await` (§4.13).

**E0505 help for a handle op.** Suppose method lookup fails for `v.op(args)`, and a visible effect has an op `op` whose declared first parameter type equals the type of `v`. The type of `v` is its type after inference and alias expansion. The two types must be equal. A type that only converts to the parameter type does not match. Then E0505 names the op and its effect. The first line of the help gives the handle form, `h.op(v, args)`, with `h` the handle of that effect. If the type of `v` is a type parameter or the poison type, no op matches, and the error is plain E0505. If two or more visible effects match, the help lists each match, and the fix is not machine-applicable.

```blink
pub fn finish(child: Child) -> Result[ProcessResult, ProcessError] {
    child.wait()
}
```

```
error[UnresolvedMethod]: no method `wait` on type `Child`
 --> build.bl:2:11
  |
2 |     child.wait()
  |           ^^^^ `Child` has no method `wait`
  |
  = help: call it through the handle: `process.wait(child)`
  = note: `wait` is an operation of `Process.Spawn`; the fix also adds `Process.Spawn` to the row of `finish`
```

In the structured output (§6.5), this fix carries two edits: the call rewrite and, when the enclosing row lacks the effect, the addition of the effect to that row. Both are machine-applicable when the replacement takes the same arguments. `h.op(v, args)` takes the arguments of the call, in the same order, so both are machine-applicable. No tool writes the row of an `@ffi` declaration, so inside one there is no row edit. The fix has the shape of the removed-name rows below, because a respelled call and a call to a removed name are the same kind of rewrite: each replaces a call by a call to a handle op. The structured output reports the row edit. A change to the row of a `pub fn` changes a public signature, so the report names each row that the fix changes.

**Removed free functions.** Earlier versions of Blink had free functions that performed side effects. Rule 1 removes them. A call to one of these names gives the usual undefined-function error (E0504), with a fix that names the replacement and its effect. The compiler keeps the table below for good. It looks in the table only when name lookup fails, so a program that declares its own `fn read_file` still compiles and calls that function. The table also holds removed handle operations and removed `std` functions that took the place of a handle. A row for a handle operation follows the method rule of §3.2 *Removed methods*: the compiler looks at it only when lookup of that operation fails, and the error is E0505. The fourth column has the same meaning as the third column of the §3.2 table.

| Removed name | Replacement | Effect | Result changes |
|---|---|---|---|
| `read_file(p)` | `fs.read(p)` | `FS.Read` | yes: `Str` becomes `Result[Str, FsError]` |
| `write_file(p, s)` | `fs.write(p, s)` | `FS.Write` | yes: the result becomes `Result[(), FsError]` |
| `list_dir(p)` | `fs.list_dir(p)` | `FS.Read` | yes: the result becomes a `Result` |
| `fs_remove(p)` | `fs.delete(p)` | `FS.Delete` | yes: the result becomes a `Result` |
| `file_exists(p)`, `is_dir(p)`, `file_mtime(p)` | `fs.stat(p)` (§4.4.5) | `FS.Read` | yes: `Int` becomes `Result[FileInfo, FsError]` |
| `exit(c)` | `env.exit(c)` | `Env.Exit` | no |
| `arg_count()`, `get_arg(i)` | `env.args()` | `Env.Read` | yes: `Int` or `Str` becomes `List[Str]` |
| `getpid()` | `env.pid()` | `Env.Read` | no |
| `time_ms()` | `time.monotonic()` to measure elapsed time; `time.read().to_unix_ms()` for a timestamp (§3.2.3) | `Time.Read` | yes: `Int` becomes `Monotonic` or `Instant` |
| `shell_exec(cmd)` | `process.run("sh", ["-c", cmd])` | `Process.Spawn` | yes: the result becomes `Result[_, ProcessError]` |
| `process_run(cmd, args)` | `process.run(cmd, args)` | `Process.Spawn` | yes: the result becomes `Result[_, ProcessError]` |
| `process_run_with_stdin(cmd, args, input)` | `process.run(cmd, args, stdin: Some(input))` | `Process.Spawn` | yes: the result becomes `Result[_, ProcessError]` |
| `process_spawn(cmd, args)` | `process.spawn(cmd, args)` | `Process.Spawn` | yes: `Int` becomes `Result[Child, ProcessError]` |
| `process_pid_wait(pid)` | `process.wait(child)` | `Process.Spawn` | yes: the argument is a `Child`, and the result becomes a `Result` |
| `process_pid_kill(pid, sig)`, `process_pid_send_signal(pid, sig)` | `process.signal(child, sig)` | `Process.Signal` | yes: the argument is a `Child`, and the result becomes a `Result` |
| `child.kill(sig)` on `Child` | `process.signal(child, sig)`; `child.kill(0)` becomes `process.signal(child, SIGKILL)` | `Process.Signal` | yes: `Int` becomes `Result[(), ProcessError]` |
| `child.send_signal(sig)` on `Child` | `process.signal(child, sig)` | `Process.Signal` | yes: `Int` becomes `Result[(), ProcessError]` |
| `process_exec(cmd, args)` | `process.exec(cmd, args)` | `Process.Spawn`, `Env.Exit` | yes: the result becomes `Result[Never, ProcessError]` |
| `unix_socket_listen(p)`, `unix_socket_accept(l)` | `unix_listen(p)`, `listener.accept()` in `std.net` (§4.4.6) | `Net.Listen` | yes: `Int` becomes a `Result` |
| `unix_socket_accept_timeout(l, ms)` | `listener.accept_timeout(Duration.ms(ms))` in `std.net` (§4.4.6) | `Net.Listen` | yes: `Int` becomes `Result[UnixConn?, NetError]`; `-1` after the wait ran out becomes `Ok(None)`, and `-1` for a failure becomes `Err` |
| `unix_socket_connect(p)` | `unix_connect(p)` in `std.net` (§4.4.6) | `Net.Connect` | yes: `Int` becomes `Result[UnixStream, NetError]` |
| `socket_read_line(s)`, `socket_write(s, x)`, `unix_socket_close(s)` | `stream.read_line()`, `stream.write(x)`, `stream.close()` on `UnixStream`; `conn.read_line()`, `conn.write(x)`, `conn.close()` on `UnixConn` (§4.4.6) | `Net.Connect` on `UnixStream`, `Net.Listen` on `UnixConn` | yes: reads and writes return a `Result` |
| `net.connect(h, p)` | `tcp_connect(h, p)` in `std.net` (§4.4.6) | `Net.Connect` | yes: `Int` becomes `Result[TcpStream, NetError]` |
| `tcp_accept(l)`, `listener_accept(l)` | `listener.accept()` in `std.net` (§4.4.6) | `Net.Listen` | yes: the result is `Result[TcpConn, NetError]`, and the receiver is a `TcpListener` where `tcp_accept` took an `Int` |
| `tcp_read(s, n)`, `tcp_read_all(s)`, `tcp_read_bytes(s, n)`, `tcp_write(s, x)`, `tcp_write_bytes(s, b)`, `tcp_set_timeout(s, ms)`, `tcp_close(s)` | `stream.read(n)`, `stream.read_all()`, `stream.read_bytes(n)`, `stream.write(x)`, `stream.write_bytes(b)`, `stream.set_timeout(ms)`, `stream.close()` on `TcpStream`; the same methods on `TcpConn` (§4.4.6) | `Net.Connect` on `TcpStream`, `Net.Listen` on `TcpConn` | yes: the `Int` file descriptor becomes the receiver, a `TcpStream` or a `TcpConn` |
| `io.write(s)` | `io.print_raw(s)` | `IO.Print` | no |
| `io.write_bytes(b)` | `io.print_raw_bytes(b)` | `IO.Print` | no |
| `term.width()`, `term.height()` | `terminal_width()`, `terminal_height()` in `std.term` (§4.4.11) | `IO.Print` | no |
| `term.isatty(1)` | `is_tty()` in `std.term` (§4.4.11) | `IO.Print` | yes: `Int` becomes `Bool` |
| `term.isatty(2)` | `is_stderr_tty()` in `std.term` (§4.4.11) | `IO.Log` | yes: `Int` becomes `Bool` |
| `fs.errno()` | no call: read `e.errno.code` in the `Err(e)` of the `fs` op that failed (§4.4.5) | none | yes: the code is a field of the error, not a call |
| `db_connect(path)`, `sqlite_connect(path)` in `std.db_sqlite` | `with sqlite.connect(path)? { }` from the package `blinklang/sqlite`, with `import blinklang.sqlite` (§4.7.2 *Scoped effect handlers*) | the row that the package declares; the `with` discharges `DB` | yes: the result becomes `Result[Connection, DBError]`, and the call becomes a `with` block |
| `sqlite_handler(handle)` in `std.db_sqlite` | `with sqlite.connect(path)? { }` from the package `blinklang/sqlite`, with `import blinklang.sqlite` | the row that the package declares; the `with` discharges `DB` | yes: the argument is a path, and the result becomes `Result[Connection, DBError]` |
| `db.connect(path)` in `std.db` | `with sqlite.connect(path)? { }` from the package `blinklang/sqlite`, with `import blinklang.sqlite` | the row that the package declares; the `with` discharges `DB` | yes: `db.connect` becomes `sqlite.connect`, a function of a package that blink.toml must list, and `Connection` becomes the type of that package |

```
error[UndefinedFunction]: undefined function `read_file`
 --> build.bl:4:16
  |
4 |     let text = read_file(path)
  |                ^^^^^^^^^ not found in this scope
  |
  = note: `read_file` is not a built-in function; file reads go through the `fs` handle
  = fix: fs.read(path)
  = help: `fs.read` needs `FS.Read` in the effect row and returns `Result[Str, FsError]`
```

In the structured output (§6.5), the fix carries two edits: the call rewrite and the addition of the effect to the enclosing row. Both are machine-applicable when the replacement takes the same arguments. The rows for `db_connect`, `sqlite_connect`, `sqlite_handler` and `db.connect` are the exception: they have no fix at all (*Rows for the database driver*, below). The rewrites for `time_ms`, `file_exists`, `is_dir`, `file_mtime`, `arg_count`, `get_arg`, `unix_socket_accept_timeout`, `net.connect`, `term.isatty`, `tcp_accept`, `listener_accept` and the `tcp_` functions that take an `Int` file descriptor change the shape of the code, so for these names the fix is a suggestion and only the row edit is machine-applicable. (Panel vote on the `io`, `std.db_sqlite` and handle-operation rows and the fourth column: 6-0. See [Duplicate APIs rationale](../decisions/duplicate-apis.md).) For `unix_socket_accept_timeout`, the `Int` file descriptor becomes the `UnixListener` that is the receiver, and a check of the result for `-1` becomes a `match` on `Ok(None)`. The help of that fix says so: `-1` after the wait ran out is now `Ok(None)`, so that case needs no `Err` arm.

**Names under `term`, `fs` and `net`.** `term` is not a handle. `std.term` is a module (§4.4.11). A call `term.width()` fails in one of two ways, and the table applies to both. If the file has `import std.term`, then `term` is a module with no `width`, and the error is E0505. If the file has no such import, then `term` is not in scope, and the error is E0506. The compiler looks in the table when either lookup fails, so both errors carry the same fix line. If the file does not already bring in the replacement, the fix adds its import. A file that declares its own `term` still compiles and calls that name. The `term.isatty` rows are keyed on the literal argument: `term.isatty(1)` and `term.isatty(2)` have the rows above, and any other argument, such as `term.isatty(0)`, has no row and no fix. The `term.width()` and `term.height()` fixes are machine-applicable: they rewrite the call, add the import when it is missing, and add `IO.Print` to the row. The `term.isatty` fix is a suggestion, because `Int` becomes `Bool`, and a test such as `== 1` must change.

The `fs.errno()` row gives a note and a help line, and never a fix. No call replaces it: the code is in the `Err` of the `fs` operation that failed, and code that called a raw operation and then `fs.errno()` has no `Result` to read. The `net.connect(h, p)` row is a suggestion, because `Int` becomes a `Result` and a test for `-1` becomes a `match`. The other operations of the old raw `net` handle (`net.read`, `net.write`, `net.accept`, `net.close` and the rest) have no row: a call is E0505 and has no fix. The methods of `TcpStream` and `TcpConn` do the work that they did. `net.listen(host, port)` is the `Net.Listen` operation of §4.4.2 and returns a `Server`.

Each case below has its own diagnostic. A call to `term.width()` in a file with `import std.term`:

```blink
import std.term

fn banner() ! IO.Print {
    io.println("-".repeat(term.width()))
}
```

```
error[UnresolvedMethod]: no member `width` on module `term`
 --> banner.bl:4:30
  |
4 |     io.println("-".repeat(term.width()))
  |                                ^^^^^ `term` has no member `width`
  |
  = fix: terminal_width()
  = help: `terminal_width` is in `std.term` and needs `IO.Print` in the effect row
```

The same call in a file with no `import std.term` gives the same fix under E0506:

```
error[UndefinedVariable]: undefined variable `term`
 --> banner.bl:3:30
  |
3 |     io.println("-".repeat(term.width()))
  |                           ^^^^ not found in this scope
  |
  = fix: terminal_width()
  = help: `terminal_width` is in `std.term` and needs `IO.Print` in the effect row; add `import std.term.{terminal_width}`
```

The two `term.isatty` rows give a suggestion. The fix names the Bool function, and the help says that the result changed:

```blink
import std.term

fn color_out() -> Bool ! IO.Print {
    term.isatty(1) == 1
}

fn color_log() -> Bool ! IO.Log {
    term.isatty(2) == 1
}
```

```
error[UnresolvedMethod]: no member `isatty` on module `term`
 --> color.bl:4:10
  |
4 |     term.isatty(1) == 1
  |          ^^^^^^ `term` has no member `isatty`
  |
  = fix: is_tty()
  = help: `is_tty` returns `Bool` and needs `IO.Print`; remove the test `== 1`
```

For `term.isatty(2)` the fix is `is_stderr_tty()` and the row is `IO.Log`.

A call to `fs.errno()` has a note and a help line, and no fix:

```blink
fn last_code() -> Int ! FS.Read {
    fs.errno()
}
```

```
error[UnresolvedMethod]: no member `errno` on module `fs`
 --> codes.bl:2:8
  |
2 |     fs.errno()
  |        ^^^^^ `fs` has no operation `errno`
  |
  = note: the error code is in the `Err` of the `fs` operation that failed
  = help: `Err(e) => e.errno.code`
```

A call to `io.debug(n)` has no row, so the error has no fix (§4.4 *The `io` handle has no other operations*). A call to `net.connect` has a suggestion, and a call to a raw TCP function has a fix to the method:

```blink
import std.net.{tcp_read}

fn grab(fd: Int) -> Str ! Net.Connect {
    tcp_read(fd, 10)
}
```

```
error[UndefinedFunction]: undefined function `tcp_read`
 --> grab.bl:4:5
  |
4 |     tcp_read(fd, 10)
  |     ^^^^^^^^ not found in this scope
  |
  = note: a socket is a value, not a file descriptor number: `tcp_connect` gives a `TcpStream`, and `TcpListener.accept` gives a `TcpConn`
  = fix: stream.read(10)
  = help: `TcpStream.read` needs `Net.Connect`; `TcpConn.read` needs `Net.Listen` (§4.4.6)
```

**Rows for the database driver.** `std.db` holds the `DB` interface and no driver. The SQLite driver is the package `blinklang/sqlite`, and a program imports it as `import blinklang.sqlite` (§8.9.7 maps `org/name` to `import org.name`). The rows for `db_connect`, `sqlite_connect`, `sqlite_handler` and `db.connect` give a help line and no fix, whatever blink.toml holds. In the structured output the `fixes` list is empty (`"fixes": []`). Each rewrite changes the shape of the code: a call becomes a `with` block, and `sqlite_handler` takes a path where it took a handle. The fix adds no dependency to blink.toml and no effect to the row. The help line names the command that adds the package, the import and the call, ready to copy. (Panel vote: 6-0. See [Database Driver Package rationale](../decisions/db-driver-package.md).)

A call to `db.connect` is E0505, as for any name that is not an operation of the effect. `db` is the handle of `DB`, also in a file with `import std.db` (§3c.4 *The names of the built-in handles*):

```blink
import std.db

fn open_app() -> Result[Int, DBError] {
    with db.connect("app.db")? {
        count_users()
    }
}
```

```
error[UnresolvedMethod]: `connect` is not an operation of effect `DB`
 --> app.bl:4:13
  |
4 |     with db.connect("app.db")? {
  |             ^^^^^^^ `DB` has no operation `connect`
  |
  = note: `std.db` holds the DB interface and no driver
  = help: the SQLite driver is the package `blinklang/sqlite`: run `blink add blinklang/sqlite --git https://github.com/blinklang/sqlite.git`, then `import blinklang.sqlite` and `with sqlite.connect(path)? { }`
```

An import of a removed driver module, `import std.db_sqlite` or `import std.db_stmt`, is E1200 with the same help line:

```
error[ModuleNotFound]: module not found: std.db_sqlite
 --> app.bl:1:8
  |
1 | import std.db_sqlite
  |        ^^^^^^^^^^^^^ no module `std.db_sqlite`
  |
  = help: the SQLite driver is the package `blinklang/sqlite`: run `blink add blinklang/sqlite --git https://github.com/blinklang/sqlite.git`, then `import blinklang.sqlite` and `with sqlite.connect(path)? { }`
```

**Rows for methods of `Child`.** The E0505 help for a handle op finds `child.wait()` by its name, so no row lists it. The help cannot find `child.kill(sig)` or `child.send_signal(sig)`, because the op is named `signal`. Rows keyed by the receiver type `Child` cover them (§3.2 *Removed methods*). The released `kill` method used the signal `0` to mean `SIGKILL`. A literal `0` argument to `kill` becomes `SIGKILL`, and a literal argument other than `0` stays as it is. A `kill` argument that is not a literal gets a suggestion, not a machine-applicable fix, because the argument can be `0`. (Panel vote: 6-0. See [One Call Form for Handle Operations rationale](../decisions/handle-op-call-form.md).)

---

#### 4.4.1 Net.Connect Operations

The `Net.Connect` effect has one core operation and convenience default methods for HTTP verbs:

```blink
effect Net {
    effect Connect {
        fn request(req: Request) -> Result[Response, NetError]

        // Default methods — desugar to request() calls
        fn get(url: Str) -> Result[Response, NetError] {
            net.request(Request.new("GET", url))
        }
        fn post(url: Str, body: Str) -> Result[Response, NetError] {
            net.request(Request.new("POST", url).with_body(body))
        }
        fn put(url: Str, body: Str) -> Result[Response, NetError] {
            net.request(Request.new("PUT", url).with_body(body))
        }
        fn delete(url: Str) -> Result[Response, NetError] {
            net.request(Request.new("DELETE", url))
        }
        fn head(url: Str) -> Result[Response, NetError] {
            net.request(Request.new("HEAD", url))
        }
        fn patch(url: Str, body: Str) -> Result[Response, NetError] {
            net.request(Request.new("PATCH", url).with_body(body))
        }
    }

    effect Listen   // server-side binding (§4.4.2)
    effect DNS      // DNS resolution (§4.4.3, future)
}
```

**Handler implementors implement `request()` only.** The verb methods are derived operations (§4.7.1): each one builds a `Request` and calls `net.request`. When a handler omits a verb, the verb's body runs and its `net.request` call reaches that same handler. A handler can also implement a verb directly (e.g., for caching GET responses) and omit `request`; the omitted `request` then goes to the enclosing handler.

```blink
import std.http.{NetError, Request, Response}

// Minimal mock — one method covers all HTTP verbs
fn mock_net(responses: Map[Str, Str]) -> Handler[Net.Connect] {
    handler Net.Connect {
        fn request(req: Request) -> Result[Response, NetError] {
            match responses.get(req.url) {
                Some(body) => Ok(Response.new(200, body))
                None => Err(NetError.ConnectionRefused("mock: no response for {req.url}"))
            }
        }
    }
}
```

**The message types.** `Request` and `Response` are structs in `std.http`. `Headers` is an opaque type of `std.http` (§2.12.2) that holds the header lines of a message in order. `Request.new`, `Headers.new` and the `Response` constructors are ordinary type-scoped functions (§2.12.3). Each `with_` method returns a changed copy, so calls chain:

```blink pending
import std.json.{JsonError, JsonValue}

pub type Request {
    method: Str
    url: Str                            // as sent: scheme, host, path and query
    headers: Headers = Headers {}
    body: Bytes
    params: List[(Str, Str)] = []       // route parameters, which the router fills
    timeout_ms: Int = 30000
}

pub type Response {
    status: Int
    headers: Headers = Headers {}
    body: Bytes
}

/// The header lines of a message, in order. Only std.http reads `lines`.
pub opaque type Headers {
    lines: List[(Str, Str)] = []
}

pub fn Headers.new() -> Headers                         // no lines
pub fn Request.new(method: Str, url: Str) -> Request    // no header lines, an empty body

pub trait HeadersOps {
    fn get(self, name: Str) -> Option[Str]
    fn get_all(self, name: Str) -> List[Str]
    fn entries(self) -> List[(Str, Str)]
}

pub trait RequestOps {
    fn path(self) -> Str
    fn param(self, name: Str) -> Option[Str]
    fn query(self, name: Str) -> Option[Str]
    fn query_all(self, name: Str) -> List[Str]
    fn header(self, name: Str) -> Option[Str]
    fn cookie(self, name: Str) -> Option[Str]
    fn json(self) -> Result[JsonValue, JsonError]
    fn with_body(self, body: Str) -> Request
    fn with_body_bytes(self, body: Bytes) -> Request
    fn with_header(self, name: Str, value: Str) -> Request
    fn with_added_header(self, name: Str, value: Str) -> Request
    fn with_query(self, name: Str, value: Str) -> Request
    fn with_param(self, name: Str, value: Str) -> Request
    fn with_timeout(self, ms: Int) -> Request
}

pub trait ResponseOps {
    fn header(self, name: Str) -> Option[Str]
    fn json(self) -> Result[JsonValue, JsonError]
    fn is_ok(self) -> Bool
    fn with_header(self, name: Str, value: Str) -> Response
    fn with_added_header(self, name: Str, value: Str) -> Response
}
```

`Headers {}` is the empty value. Only `std.http` can write that literal, because the type is opaque; a program writes `Headers.new()`. Because `headers` has a default, a literal can leave it out. `body` has no default, so a `Request` literal writes it, and `Request.new` gives an empty body:

```blink
import std.http.{Response}

fn png(data: Bytes) -> Response {
    Response { status: 200, body: data }.with_header("Content-Type", "image/png")
}
```

Simple cases stay simple. Complex cases use the builder:

```blink
import std.http.{NetError, Request, Response}

fn list_users() -> Result[Response, NetError] ! Net.Connect {
    net.get("https://api.example.com/users")
}

fn list_users_as(token: Str) -> Result[Response, NetError] ! Net.Connect {
    let req = Request.new("GET", "https://api.example.com/users")
        .with_query("page", "2")
        .with_header("Authorization", "Bearer {token}")
        .with_timeout(5000)
    net.request(req)
}

fn add_user(user_json: Str) -> Result[Response, NetError] ! Net.Connect {
    net.post("https://api.example.com/users", user_json)
}
```

**Reads give an `Option`.** `param`, `query` and `header` give `Some(value)` when the message has the item and `None` when it does not. No read panics. A name with no value (`?q`) and a name with an empty value (`?q=`) both give `Some("")`. `param` reads route parameters only, and `query` reads the query string only:

```blink
import std.http.{Request}

test "reads give Option, and absent is None" {
    let r = Request.new("GET", "https://x.dev/users/7?q=&flag&tag=a+b&tag=c%2Bd")
        .with_param("id", "7")
        .with_header("X-Trace", "t1")
    assert_eq(r.param("id"), Some("7"))
    assert_eq(r.param("q"), None)                   // `q` is in the query, not in the route
    assert_eq(r.query("id"), None)                  // `id` is in the route, not in the query
    assert_eq(r.query("q"), Some(""))               // `q=`
    assert_eq(r.query("flag"), Some(""))            // `flag` with no `=`
    assert_eq(r.query("tag"), Some("a b"))          // the first; `+` is a space in a query
    assert_eq(r.query_all("tag"), ["a b", "c+d"])   // each value, in order
    assert_eq(r.query_all("page"), [])
    assert_eq(r.header("x-trace"), Some("t1"))      // names compare without ASCII case
    assert_eq(r.header("X-Other"), None)
}
```

In a handler that the server runs, `r.query("x") == None` means only that the query string has no `x`. A request with a bad escape never reaches a handler (§4.4.2 *How the server reads a request*).

**`path()` and `url`.** `url` holds the text as it was sent. `path()` is a method that reads the path from `url` at each call. It gives no scheme, host, query or fragment, and it does not decode. An empty path gives `"/"`:

```blink
import std.http.{Request}

test "path() is raw and has no query" {
    assert_eq(Request.new("GET", "https://x.dev").path(), "/")
    assert_eq(Request.new("GET", "https://x.dev/a/b?x=1#top").path(), "/a/b")
    assert_eq(Request.new("GET", "/users/a%2Fb").path(), "/users/a%2Fb")
}
```

**Decoding.** `param`, `query` and `query_all` give decoded text: each `%XX` escape decodes once, and in a query `+` is a space. A bad escape is a `%` that two hex digits do not follow (`%zz`, `100%`), or an escape whose bytes are not a valid `Str` (`%FF`, `%00`). On a request that a program builds, a query pair with a bad escape is skipped, so the read gives `None`. The server answers 400 to such a request before a handler runs (§4.4.2):

```blink
import std.http.{Request}

test "a query pair with a bad escape is skipped" {
    let r = Request.new("GET", "/x?q=%zz&n=1&p=a%FF")
    assert_eq(r.query("q"), None)
    assert_eq(r.query("p"), None)
    assert_eq(r.query("n"), Some("1"))
}
```

**Route parameters.** The router fills `params` (§4.4.2). A request that no router matched has no parameters, so `param` gives `None`. `with_param(name, value)` sets a route parameter, for a test of a route handler: it replaces a parameter of that name, or adds one. It does not change `url`. To add a value to the query string, use `with_query`:

```blink
import std.http.{Request}

test "with_param sets a route parameter" {
    let r = Request.new("GET", "/users/7").with_param("id", "7")
    assert_eq(r.param("id"), Some("7"))
    assert_eq(r.with_param("id", "8").param("id"), Some("8"))     // replaces
    assert_eq(r.query("id"), None)                                // not in the query string
    assert_eq(Request.new("GET", "/users/7").param("id"), None)   // no router matched
    assert_eq(Request { params: [("id", "9")], ..r }.param("id"), Some("9"))
}
```

**Query values.** `with_query(name, value)` encodes the name and the value, and appends the pair to `url` after a `?` or an `&`. It encodes a space as `%20`:

```blink
import std.http.{Request}

test "with_query encodes and appends" {
    let r = Request.new("GET", "https://x.dev/s").with_query("q", "a&b c")
    assert_eq(r.url, "https://x.dev/s?q=a%26b%20c")
    assert_eq(r.with_query("n", "1").url, "https://x.dev/s?q=a%26b%20c&n=1")
    assert_eq(r.query("q"), Some("a&b c"))
}
```

**Header lines.** `headers` keeps each line in order, with the name as it was written or received. Header names compare without ASCII case. `header(name)` and `headers.get(name)` give the first line of that name; lines are never joined. `headers.get_all(name)` gives each value of the name, in order, and `headers.entries()` gives each line. `with_header` replaces all lines of the name, and `with_added_header` adds a line. `Headers` has no method that changes it. This spec writes `r.header(name)` for one value:

```blink
import std.http.{Response}

test "header lines" {
    let resp = Response.new(200, "ok")
        .with_added_header("Set-Cookie", "a=1")
        .with_added_header("set-cookie", "b=2")
    assert_eq(resp.header("SET-COOKIE"), Some("a=1"))             // the first line
    assert_eq(resp.headers.get_all("Set-Cookie"), ["a=1", "b=2"])
    assert_eq(resp.headers.entries(), [("Set-Cookie", "a=1"), ("set-cookie", "b=2")])

    let one = resp.with_header("Set-Cookie", "c=3")              // replaces both lines
    assert_eq(one.headers.get_all("set-cookie"), ["c=3"])
}
```

**Cookies.** `cookie(name)` reads the `Cookie` lines of a request. It gives the value of the first cookie with exactly that name, from all `Cookie` lines in order. Cookie names compare with case, and the value is not decoded. There is no other cookie method: a response sets a cookie with `with_added_header("Set-Cookie", ...)`:

```blink
import std.http.{Request}

test "cookie" {
    let r = Request.new("GET", "/").with_header("Cookie", "xsid=9; sid=abc")
    assert_eq(r.cookie("sid"), Some("abc"))
    assert_eq(r.cookie("SID"), None)                  // cookie names compare with case
    assert_eq(r.cookie("x"), None)
    let two = r.with_added_header("Cookie", "sid=def; t=%41")
    assert_eq(two.cookie("sid"), Some("abc"))         // the first match
    assert_eq(two.cookie("t"), Some("%41"))           // from the second line, not decoded
}
```

**The body.** `body` holds bytes on both messages. A body that is not UTF-8 is not a transport failure and not a 400: the client gets `Ok(resp)`, and a route handler runs. For the body as text, call `body.to_str()` (§3.2); it gives `Err` for bytes that are not UTF-8. `json()` gives `Err(JsonError)` for such a body, as for text that is not JSON. `with_body(Str)` sets a text body, and `with_body_bytes(Bytes)` sets any body:

```blink
import std.http.{Request}

test "a body that is not UTF-8" {
    let r = Request.new("POST", "/upload").with_body_bytes(Bytes.from_list([0xFF, 0x00]))
    assert_eq(r.body.len(), 2)
    assert(r.body.to_str().is_err())
    assert(r.json().is_err())
    assert_eq(Request.new("POST", "/").with_body("\{\"a\":1\}").body.to_str().is_ok(), true)
}
```

Pattern matching on a response is natural. The type of the matched value decides what `Response` names in the pattern (§3.5 *Brace patterns*), so this file needs no import:

```blink
fn page(url: Str) -> Result[Str, Str] ! Net.Connect {
    match net.get(url) {
        Ok(Response { status: 200, body, .. }) => match body.to_str() {
            Ok(text) => Ok(text)
            Err(_) => Err("the page is not text")
        }
        Ok(Response { status: 404, .. }) => Err("not found")
        Ok(Response { status, .. }) => Err("unexpected status {status}")
        Err(_) => Err("request failed")
    }
}
```

**`Response` constructors.** `Response.new` sets no header. `ok` and the four error forms set `Content-Type: text/plain; charset=utf-8`. `Response.json` encodes its argument as JSON (§3.6.2) and sets `Content-Type: application/json`:

```blink pending
pub fn Response.new(status: Int, body: Str) -> Response               // no header lines
pub fn Response.ok(body: Str) -> Response                             // 200
pub fn Response.bad_request(msg: Str) -> Response                     // 400
pub fn Response.unauthorized(msg: Str) -> Response                    // 401
pub fn Response.not_found(msg: Str) -> Response                       // 404
pub fn Response.internal_error(msg: Str) -> Response                  // 500
pub fn Response.json[T: Serialize](value: T) -> Response              // 200
```

```blink
import std.http.{Response}

test "the constructors" {
    assert_eq(Response.new(200, "hi").headers.entries(), [])
    assert_eq(Response.ok("hi").header("content-type"), Some("text/plain; charset=utf-8"))
    assert_eq(Response.not_found("no user").status, 404)
    let j = Response.json([1, 2])
    assert_eq(j.header("Content-Type"), Some("application/json"))
    assert_eq(j.body, Bytes.from_str("[1,2]"))
}
```

`Response.json(value)` is a type-scoped function, and `resp.json()` is a method that reads a body. The two names do not collide (§2.12.3, §3.4 *A method called through its type name*).

**The send check.** `with_header` and `with_added_header` take any `Str` and cannot fail. The check runs when a message is sent, before its first byte. A header line fails when its name is empty or is not an HTTP token, or when its value holds a control character other than tab (CR, LF and NUL are such characters). The check does not remove or change a line. Its message names the header and never shows the value. On the client, a bad header line or a method that is not an HTTP token gives `Err(NetError.InvalidRequest(msg))`, and a `url` with a space or a control character gives `Err(NetError.InvalidUrl(msg))`. No byte goes out in either case:

```blink
import std.http.{NetError, Request}

fn me(token: Str) -> Str ! Net.Connect {
    let req = Request.new("GET", "https://api.example.com/me")
        .with_header("Authorization", "Bearer {token}")
    match net.request(req) {
        Ok(resp) => "status {resp.status}"
        // token "a\r\nX-Admin: 1" gives: header `Authorization`: the value holds a control character (CR)
        Err(NetError.InvalidRequest(msg)) => msg
        Err(_) => "failed"
    }
}
```

Each case of the check, on the client:

| Request | Result of `net.request` |
|---|---|
| `.with_header("X-Note", "a\tb")` | sent: a tab is not a bad character |
| `.with_header("X-Note", "a\nb")` | `Err(NetError.InvalidRequest("header `X-Note`: the value holds a control character (LF)"))` |
| `.with_header("", "1")` | `Err(NetError.InvalidRequest(..))`: the name is empty |
| `.with_header("X Note", "1")` | `Err(NetError.InvalidRequest(..))`: a space is not a token character |
| `Request.new("GE T", "https://x.dev")` | `Err(NetError.InvalidRequest(..))`: the method is not a token |
| `Request.new("GET", "https://x.dev/a b")` | `Err(NetError.InvalidUrl(..))` |
| a received line `X-Name: caf\xE9` (not UTF-8) | `Err(NetError.ProtocolError(..))` |

The check is part of the std handler that sends the message. A `Net.Connect` handler that a program writes, such as `mock_net` above, gets the `Request` as it is, and no check runs. The server side of the check is in §4.4.2 *Sending a response*.

A header value that the client receives and that is not a valid `Str` gives `Err(NetError.ProtocolError(msg))`, as in the last row of the table.

**Timeouts.** `timeout_ms` limits a client call. A value of `0` or less gives `Err(NetError.Timeout(msg))` at once, with no connection. The message states the value and says that `0` does not mean "no limit". No value of `timeout_ms` means "no limit":

```blink fragment
let req = Request.new("GET", "https://x.dev").with_timeout(0)
net.request(req)    // Err(NetError.Timeout("timeout_ms is 0: a timeout must be above 0; 0 does not mean no limit"))
```

**Where the names come from.** `Request`, `Response`, `Headers`, `RequestOps`, `ResponseOps` and `HeadersOps` are ordinary `pub` items of `std.http`. They are not in the prelude and are not compiler-known type names (§10.6). A file imports one of them only to write its name. A call to a `net` operation, a field read and a method call write no such name, so they need no import:

```blink
fn is_up(url: Str) -> Bool ! Net.Connect {      // no import in this file
    match net.get(url) {
        Ok(r) => r.is_ok()
        Err(_) => false
    }
}
```

A program can declare its own `Request`. The declaration gets no W1010, and `net.get` still uses the `Request` of `std.http`:

```blink
type Request {                                  // OK: a leave request, no warning
    id: Int
    days: Int
}

fn show(r: Request) -> Str {
    "{r.id}: {r.days} days"
}

fn status(url: Str) -> Int ! Net.Connect {
    match net.get(url) {
        Ok(r) => r.status
        Err(_) => 0
    }
}
```

`std.http` is the only import path of the six items. `std.net` does not re-export them:

```blink
import std.net.{NetError, Request}              // error[UnknownImportName]: `Request` is in `std.http`

fn show(e: NetError) -> Str {
    "failed"
}
```

`NetError` and `TlsFailure` belong to `std.net`. `std.http` re-exports these two names and no other name of `std.net`, so an HTTP file needs one import line:

```blink
import std.http.{NetError, Request, Response, TlsFailure}

fn no_trust() -> Handler[Net.Connect] {
    handler Net.Connect {
        fn request(req: Request) -> Result[Response, NetError] {
            Err(NetError.TlsError(TlsFailure.Untrusted, req.url))
        }
    }
}
```

The three traits are not sealed (compare §3.2 *Trait Summary*). A program can implement them for its own type. An impl of `RequestOps` gives every method of the trait:

```blink
import std.http.{Request, RequestOps}
import std.json.{JsonError, JsonValue}

type Draft {
    base: Request
}

impl RequestOps for Draft {
    fn path(self) -> Str { self.base.path() }
    fn param(self, name: Str) -> Option[Str] { self.base.param(name) }
    fn query(self, name: Str) -> Option[Str] { self.base.query(name) }
    fn query_all(self, name: Str) -> List[Str] { self.base.query_all(name) }
    fn header(self, name: Str) -> Option[Str] { self.base.header(name) }
    fn cookie(self, name: Str) -> Option[Str] { self.base.cookie(name) }
    fn json(self) -> Result[JsonValue, JsonError] { self.base.json() }
    fn with_body(self, body: Str) -> Request { self.base.with_body(body) }
    fn with_body_bytes(self, body: Bytes) -> Request { self.base.with_body_bytes(body) }
    fn with_header(self, name: Str, value: Str) -> Request { self.base.with_header(name, value) }
    fn with_added_header(self, name: Str, value: Str) -> Request { self.base.with_added_header(name, value) }
    fn with_query(self, name: Str, value: Str) -> Request { self.base.with_query(name, value) }
    fn with_param(self, name: Str, value: Str) -> Request { self.base.with_param(name, value) }
    fn with_timeout(self, ms: Int) -> Request { self.base.with_timeout(ms) }
}
```

**Mistakes with the message types.** Each has one code and one repair:

| Mistake | Error | Help |
|---------|-------|------|
| `req.path`, with no `()` | E0525 | `path` is a method: `req.path()` |
| `Response { status: 200, body: "x" }` | E0300 | `body` is `Bytes`: `Bytes.from_str("x")`, or `Response.new(200, "x")` |
| `resp.text()` | E0505 | `resp.body.to_str()` |
| `resp.header_all("set-cookie")` | E0505 | `resp.headers.get_all("set-cookie")` |
| `Response.json(resp)`, with `resp` a `Response` | E0306 | to read a body as JSON, write `resp.json()` |

**A missing import.** Each mistake has one code and one repair:

| Mistake | Error | Help |
|---------|-------|------|
| `fn f(r: Request)`, and the file imports no module that exports `Request` | E0507 | add `import std.http.{Request}` |
| `Request.new("GET", url)`, and the file imports no module that exports `Request` | E0506 | add `import std.http.{Request}` |
| `import std.net.{Request}` | E1023 | `Request` is in `std.http`: `import std.http.{Request}` |
| `import std.http.{Request}`, then a bare `Response` | E1006 | add `Response` to the import list of `std.http` |

The first two fixes are machine-applicable (§8.6). They become suggestions when the package or a dependency also declares a `Request` (§6.3.5 *A type that another module declares*). No help suggests `http.Request.new`, which is E1007.

A file that imports only `std.net.{NetError}` imports no module that exports `Request`. The error is E0507, and a `net` call in the file does not change it:

```blink
import std.net.{NetError}

fn send(r: Request) -> Int ! Net.Connect {      // error[UnknownType]: help: add `import std.http.{Request}`
    match net.get("https://example.com") {
        Ok(resp) => resp.status
        Err(NetError.Timeout(_)) => 408
        Err(_) => 0
    }
}
```

```blink
fn build(url: Str) -> Str {
    let r = Request.new("GET", url)             // error[UndefinedVariable]: help: add `import std.http.{Request}`
    "built"
}
```

```blink
import std.http.{Request}

fn answer(r: Request) -> Response {             // error[ImportNotSelected]: help: add `Response` to the import list of `std.http`
    Response { status: 200, body: Bytes.from_str(r.url) }
}
```

**One type for client and server.** A route handler (§4.4.2) gets the same `Request` that a client sends, and returns the same `Response` that a client receives. So a test can send client calls to a route handler with no server and no conversion:

```blink
import std.http.{NetError, Request, Response}

fn in_process(h: fn(Request) -> Response) -> Handler[Net.Connect] {
    handler Net.Connect {
        fn request(req: Request) -> Result[Response, NetError] {
            Ok(h(req))
        }
    }
}

fn echo(req: Request) -> Response {
    Response.ok(req.path())
}

test "a client call reaches the route handler" {
    with in_process(echo) {
        match net.get("/health?x=1") {
            Ok(r) => assert_eq(r.body.to_str(), Ok("/health"))
            Err(_) => assert(false)
        }
    }
}
```

Some data has a use on one side only. For example, `timeout_ms` limits a client call, and the router fills `params` on the server. A request that the server parses holds the default `timeout_ms` of 30000, so a handler that passes it on to `net.request` gets that limit.

**The `NetError` type** of `std.net` covers transport-level failures:

```blink fragment
type NetError {
    Timeout(msg: Str)
    ConnectionRefused(msg: Str)
    DnsFailure(msg: Str)
    TlsError(kind: TlsFailure, msg: Str)
    InvalidUrl(msg: Str)
    BindError(msg: Str)
    ProtocolError(msg: Str)
    IoError(msg: Str)
    Os(op: Str, code: Errno)
    InvalidAddr(input: Str)
    InvalidCredential(msg: Str)
    InvalidRequest(msg: Str)
}

type TlsFailure {
    Untrusted
    Expired
    NameMismatch
    NoTrustRoots
    Handshake
    Protocol
    Truncated
}
```

- `Os(op, code)` reports an OS error from a socket call. `op` names the call (for example `"recvfrom"`), and `code` is the `Errno` (§9.1.3.3), so a caller can match on the errno value. `IoError` is not used for errno failures.
- `InvalidAddr(input)` reports a string that `SockAddr.parse` (§4.4.6) cannot read. `input` is the string as given.
- An `EAGAIN` or `EWOULDBLOCK` after a socket timeout (`set_timeout`) is `Timeout`, not `Os`.
- `TlsError(kind, msg)` reports a failure of a TLS stream (§4.4.6 *TLS stream sockets*). `kind` tells when and why the failure occurred; `msg` gives the detail and the fix. The table *TLS failure kinds* in §4.4.6 gives the kind of each failure.
- `InvalidCredential(msg)` reports PEM data that `TlsRoots.from_pem` or `ClientIdentity.from_pem` (§4.4.6) cannot load. No connection function returns it.
- `InvalidRequest(msg)` reports a request that the send check rejects before its first byte: a bad header line, or a method that is not an HTTP token (*The send check* above). `msg` names the header or the method, and never shows a header value.
- `Timeout(msg)` also reports a `timeout_ms` of `0` or less, at once and with no connection (*Timeouts* above).
- `ProtocolError(msg)` also reports a received header value that is not a valid `Str`.
- A wait that one call takes as an argument ends in `Ok(None)` for `UnixListener.accept_timeout` and in `Ok([])` for `wait_any` (§4.4.6), not in `Timeout`.

**HTTPS.** `net.get` and the other request operations take an `https://` URL with no other change. The request checks the server certificate with the default settings of §4.4.6 *TLS stream sockets*: the system trust store, the name in the URL, TLS 1.2 or later. A failure is `Err(NetError.TlsError(kind, msg))`. A request has no TLS settings of its own in v1; a program that needs its own trust roots, a client certificate or a different check makes the connection with `tls_connect`.

```blink
import std.net.{NetError, TlsFailure}

fn fetch(url: Str) -> Result[Bytes, Str] ! Net.Connect {
    match net.get(url) {
        Ok(resp) => Ok(resp.body)
        Err(NetError.TlsError(TlsFailure.Untrusted, msg)) => Err("certificate not trusted: {msg}")
        Err(_) => Err("request failed")
    }
}
```

HTTP error status codes (4xx, 5xx) are **not** `NetError` variants — they are successful responses with non-2xx status codes. The application decides what constitutes an error via pattern matching on `response.status`.

**WebSocket and SSE:** Deferred to v2. `Net.Connect` covers HTTP request/response only in v1. WebSocket requires persistent bidirectional channels with different algebraic semantics.

---

#### 4.4.2 Net.Listen Operations

**Status: v1. Resolved by panel vote: 3-2 minimal value-server, 4-1 functional middleware, 3-2 typed error handler, 4-1 validation effect. Registration by builders that return a new `Server`: 5-1 for the `Route` verbs, 6-0 for the rest. Limits, stop and the request frame: see *Server limits*, *Stopping a server* and *A panic in a request* below.**

The `Net.Listen` effect provides HTTP server capabilities. It has two operations: `listen` makes a `Server`, and `serve` starts it. Methods of `Server` register the routes:

```blink fragment
effect Net {
    effect Listen {
        // Runs the server: the caller is charged Net.Listen and the slot of `server`
        fn serve(server: Server[! _]) -> Result[(), ServerError] ! _

        // Makes a Server value with no routes
        fn listen(host: Str, port: Int) -> Server
    }
}
```

**The `Server` type** is a value. It has a row slot (§4.15.5), which holds the effects of the callbacks that the server stores:

```blink fragment
import std.http.{Request, Response, Route, ServerError, ServerLimits}

type Server[! _] {
    host: Str
    port: Int
    routes: List[Route[! _]]
    middleware: List[fn(fn(Request) -> Response ! _) -> (fn(Request) -> Response ! _)]
    error_handler: fn(Request, ServerError) -> Response ! _ = default_error_handler
    limits: ServerLimits = ServerLimits {}
}
```

##### Registering routes

Each registration method returns a new `Server`, and the old one does not change. So a program chains the calls:

```blink
import std.http.{Request, Response, ServerError}

fn health(req: Request) -> Response {
    Response.ok("ok")
}

fn show_user(req: Request) -> Response ! IO.Log {
    io.log("user {req.param("id") ?? ""}")
    Response.ok("user")
}

fn start_server(host: Str, port: Int) -> Result[(), ServerError] ! Net.Listen, IO.Log {
    let server = net.listen(host, port)        // Server: the slot is empty
        .get("/health", health)                // Server: `health` is pure
        .get("/users/:id", show_user)          // Server[! IO.Log]
    net.serve(server)                          // charged Net.Listen and IO.Log
}
```

The slot of the result is the slot of the receiver and the row of the new callback. A registration calls no handler, so it charges nothing. `net.serve` calls them, so it is charged `Net.Listen` and the slot. A caller that does not declare an effect of the slot gets E0500 at `net.serve`:

```blink
import std.http.{Request, Response, ServerError}

fn show_user(req: Request) -> Response ! IO.Log {
    io.log("user {req.param("id") ?? ""}")
    Response.ok("user")
}

fn start_server(host: Str, port: Int) -> Result[(), ServerError] ! Net.Listen {
    let server = net.listen(host, port)
        .get("/users/:id", show_user)
    net.serve(server)                          // error[UndeclaredEffect]
}
```

```
error[UndeclaredEffect]: `start_server` may not perform `IO.Log`
  --> app.bl:11:5
   |
11 |     net.serve(server)
   |     ^^^^^^^^^^^^^^^^^ `serve` calls the handlers of `server`, whose row is `! IO.Log`
   |
   = note: `.get("/users/:id", show_user)` at app.bl:10:10 adds `IO.Log`
   = help: add `IO.Log` to the row of `start_server`
```

The charge does not depend on the handler of `Net.Listen` that is in force: a call of `net.serve` under a mock is charged the slot too. A `with` around the call discharges an effect of the slot as it does for any call:

```blink fragment
fn start(server: Server[! (DB.Read, IO.Log)]) -> Result[(), ServerError] ! Net.Listen, IO.Log {
    with mock_db() {
        net.serve(server)                      // OK: the `with` discharges DB.Read
    }
}
```

**In a loop or a branch**, assign the new value back:

```blink fragment
let mut server = net.listen("0.0.0.0", 8080)
for page in ["/about", "/terms"] {
    server = server.get(page, show_page)       // OK: `show_page` is pure, so the type stays `Server`
}
if admin {
    server = server.get("/admin", show_admin)  // OK: `show_admin` is pure too
}
```

An assignment does not change the type of the binding (§4.15.5). When a handler in the loop has effects, the type of the binding names them. A `let` with that type and `net.listen(..)` alone is E0574, because `net.listen` gives a `Server` and a `Server` keeps its routes and its middleware in lists (§4.15.5, *A slot inside a type argument*). Give the new value empty lists of its own:

```blink fragment
let mut server: Server[! IO.Log] = Server { routes: [], middleware: [], ..net.listen("0.0.0.0", 8080) }
for page in ["/users/:id", "/members/:id"] {
    server = server.get(page, show_user)       // OK: `show_user` does `IO.Log`
}
```

A chain that starts with such a handler needs no type: `let mut server = net.listen("0.0.0.0", 8080).get("/users/:id", show_user)`.

**A dropped result registers nothing.** A registration whose result nobody uses draws the warning W0606 (§3.2.2, *Discarded copies*):

```blink fragment
let server = net.listen("0.0.0.0", 8080)
server.get("/users/:id", show_user)            // W0606: `server` still has no route
net.serve(server)                              // each request gets 404
```

```
warning[DiscardedCollectionCopy]: `.get` gives a new `Server`, and this statement drops it
 --> app.bl:2:1
  |
2 | server.get("/users/:id", show_user)
  | ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ `server` does not change: it has no route "/users/:id"
  |
  = help: chain the call: `let server = net.listen(..).get("/users/:id", show_user)`
  = help: or assign it: `server = server.get("/users/:id", show_user)`, with `let mut server`
```

**A function that adds routes** takes a `Server[! _]` and returns one. Its return type names the effects that it adds:

```blink fragment
fn add_user_routes(server: Server[! _]) -> Server[! (IO.Log, _)] {
    server.get("/users/:id", show_user)
        .post("/users", create_user)
}

let server = add_user_routes(net.listen("0.0.0.0", 8080))    // Server[! IO.Log]
```

A return type `Server[! _]` there is E0574, because `IO.Log` is not in the slot of the parameter (§4.15.2, *Whose `_` it is*).

**A function that names the row** of its server takes a server with that row only, because the server keeps its routes in a list (§4.15.5, *A slot inside a type argument*). A function that must take any server writes `Server[! _]`:

```blink fragment
fn run_logged(server: Server[! IO.Log]) -> Result[(), ServerError] ! Net.Listen, IO.Log {
    net.serve(server)
}
fn run_any(server: Server[! _]) -> Result[(), ServerError] ! Net.Listen, _ {
    net.serve(server)
}

fn main() {
    let plain = net.listen("0.0.0.0", 8080).get("/health", health)    // Server
    let logged = plain.get("/users/:id", show_user)                   // Server[! IO.Log]
    run_logged(logged)                                                // OK
    run_logged(plain)                                                 // error[EffectMismatchInFnType]
    run_any(plain)                                                    // OK
}
```

No operation of the `net` handle takes a raw file descriptor or gives one. A program that needs a TCP socket uses `tcp_connect` or `TcpListener.accept` (§4.4.6), which give a value, not a number. A call such as `net.connect(host, port)` or `net.read(fd, n)` is E0505 (see the removed-names table in §4.4).

**The verb methods** `.get` and `.post` are short forms of `.route`, and `.route` is a short form of `.add` with a `Route` value. These four give the same server:

```blink fragment
let a = server.get("/users/:id", handle_get_user)
let b = server.route("GET", "/users/:id", handle_get_user)
let c = server.add(Route.get("/users/:id", handle_get_user))
let d = server.add(Route.new("GET", "/users/:id", handle_get_user))
```

**Handler function signature:** Every route handler receives a `Request` and returns a `Response`, declaring whatever effects it needs:

```blink fragment
import std.http.{Request, Response}

pub fn handle_get_user(req: Request) -> Response ! IO, DB.Read {
    let id = match (req.param("id") ?? "").parse_int() {
        Ok(n) => n
        Err(_) => return Response.bad_request("Invalid ID")
    }
    match get_user(id) {
        Ok(user) => Response.json(user)
        Err(ApiError.NotFound(msg)) => Response.not_found(msg)
        Err(e) => Response.internal_error("{e}")
    }
}
```

**The `Route` type** is one route as a value. It has a row slot too:

```blink
import std.http.{Request, Response, ServerError}

type Route[! _] {
    method: Str
    pattern: Str
    handler: fn(Request) -> Response ! _
    error_handler: Option[fn(Request, ServerError) -> Response ! _] = None
}
```

`Route.get(pattern, h)`, `Route.post(pattern, h)` and `Route.new(method, pattern, h)` make a route, and `server.add(route)` registers it. A program needs a `Route` value for a setting of one route, such as `.on_error` (*Error Recovery*, below). A `Route` that no server gets does nothing.

##### How the server reads a request

The router matches the path of a request and never its query. It splits the raw path at `/`, then decodes each segment once. A literal segment of a pattern compares with the decoded segment. A `:name` segment takes the decoded segment as `param("name")`. A `*` at the end of a pattern takes the decoded rest of the path as `param("*")`. The router fills `params` of the `Request` that the handler gets (§4.4.1 *Route parameters*).

The server answers 400 before middleware and before the handler runs, in three cases:

- The path or the query holds a bad escape (§4.4.1 *Decoding*). The body of the 400 names the bad text.
- The path holds a `..` piece. The rule: split the raw path at `/`, decode each segment, split each result at `/` again; if a piece is `..`, the answer is 400. The rule applies to every route. It does not look at the query or the body.
- A received header value is not a valid `Str`.

With the routes `/health`, `/users/:id`, `/static/*` and `/files/:name`:

| Request line | Result |
|---|---|
| `GET /health?x=1` | `/health` runs: the router matches the path only |
| `GET /he%61lth` | `/health` runs: the literal segment compares with the decoded `health` |
| `GET /users/a%2Fb` | `param("id")` is `Some("a/b")`: split first, then decode; `path()` is `"/users/a%2Fb"` |
| `GET /users/a+b?q=a+b` | `param("id")` is `Some("a+b")` and `query("q")` is `Some("a b")`: `+` is a space only in a query |
| `GET /static/css/a%20b.css` | `param("*")` is `Some("css/a b.css")` |
| `GET /users/1?q=100%` | 400: a bad escape |
| `GET /users/%FF` | 400: the escape is not a valid `Str` |
| `GET /static/%2e%2e/x` | 400: the segment decodes to `..` |
| `GET /files/..%2Fx` | 400: the segment decodes to `../x`, which has a `..` piece |
| `GET /files/a..b` | `param("name")` is `Some("a..b")`: `..` must be a whole piece |
| `GET /x?next=../y` | the route for `/x` runs: the query is not checked for `..` |

The `..` rule protects a handler that makes a file path from the path of a request. It does not protect a file path made from a query value or from the body, and it does not run on a request that a program builds. A handler that makes a file path from such a value checks the value itself.

A pattern that has one parameter name twice panics when the route is registered:

```blink fragment
let bad = server.get("/a/:id/b/:id", handle_pair)    // panic: route "/a/:id/b/:id" has two parameters named "id"
```

##### Sending a response

The server runs the send check of §4.4.1 on each response before its first byte. When a line of the handler's `Response` fails, the error handler runs with `ServerError.Internal(msg)`, and the server sends its response. If that response fails the check too, the server sends the plain-text 500 of the default error handler. `msg` names the header and never shows its value. A received value can pass the received-header rule and still fail the send check, for example a value with the control character `0x01`. A handler that copies such a value into its response gets this error:

```blink
import std.http.{Request, Response}

fn trace(req: Request) -> Response {
    match req.header("X-Trace") {
        Some(t) => Response.ok("ok").with_header("X-Trace", t)
        None => Response.ok("ok")
    }
}
// A request with an X-Trace value that holds 0x01 reaches `trace`.
// The error handler gets ServerError.Internal("header `X-Trace`: the value holds a control character (0x01)").
```

| The handler's response | The error handler's response | Sent |
|---|---|---|
| passes the check | not called | the handler's response |
| fails the check | passes the check | the error handler's response |
| fails the check | fails the check too | the plain-text 500 of the default error handler |

**Framing lines.** The sender writes `Content-Length` and `Transfer-Encoding` from the real body, for a request and for a response, and ignores the lines of those two names in `headers`. This is the one exception to the rule that the send check does not remove a line. A response that has no body by rule, which is a response to a `HEAD` request or a 304, is the exception to the exception: the server sends the handler's `Content-Length` line. If the handler gives none, the server sends no `Content-Length` line, and does not write `0`. A 204 has no `Content-Length` line:

```blink
import std.http.{Request, Response}

fn report(req: Request) -> Response {
    Response.new(200, "").with_header("Content-Length", "5120")
}
// GET /report     Content-Length: 0      (the real body; the line in headers is ignored)
// HEAD /report    Content-Length: 5120   (the handler's line)
```

| Response | `Content-Length` line that the server sends |
|---|---|
| 200 to `GET`, body of 5 bytes, `headers` says `9` | `5` |
| 200 to `HEAD`, `headers` says `5120` | `5120` |
| 200 to `HEAD`, no `Content-Length` in `headers` | none, not `0` |
| 304, `headers` says `5120` | `5120` |
| 304, no `Content-Length` in `headers` | none |
| 204, `headers` says `5120` | none |

##### Middleware

Middleware uses functional wrapping: `fn(handler) -> handler`. A middleware function takes a handler and returns a new handler that wraps it. It wraps handlers that it does not know, so it declares `next` with `! _`. The `_` of its result is the row of `next`:

```blink
import std.http.{Request, Response}

fn with_logging(next: fn(Request) -> Response ! _) -> (fn(Request) -> Response ! (IO.Log, _)) {
    fn(req: Request) -> Response {
        io.log("Request: {req.method} {req.path()}")
        let resp = next(req)
        io.log("Response: {resp.status}")
        resp
    }
}

fn with_auth(next: fn(Request) -> Response ! _) -> (fn(Request) -> Response ! _) {
    fn(req: Request) -> Response {
        match req.header("Authorization") {
            Some(token) => {
                // validate token...
                next(req)
            }
            None => Response.unauthorized("Missing Authorization header")
        }
    }
}
```

`with_logging` adds `IO.Log` to each handler that it wraps. `with_auth` adds nothing.

Compose by nesting — outermost wrapper runs first:

```blink fragment
// Logging wraps auth wraps handler: log → auth check → handler → log response
let server = net.listen("0.0.0.0", 8080)
    .get("/users/:id", with_logging(with_auth(handle_get_user)))
```

**`.use(mw)`** wraps each route that is registered after it. A route before it stays as it is. The first `.use` is the outermost wrapper:

```blink fragment
let server = net.listen("0.0.0.0", 8080)
    .use(with_logging)                         // Server[! IO.Log]
    .get("/health", health)                    // logged, no auth check
    .use(with_auth)
    .get("/admin", show_admin)                 // log → auth check → show_admin
```

| Request | What runs |
|---|---|
| `GET /health` with no `Authorization` | `with_logging`, `health`: 200 |
| `GET /admin` with no `Authorization` | `with_logging`, `with_auth`: 401 |
| `GET /nothing` | no route matches, so no middleware runs and nothing is logged: 404 |

A `.use` after the last route wraps nothing, and the compiler gives no message for it.

The slot of the result is the slot of the server and the effects that the middleware adds: `.use(with_logging)` adds `IO.Log`, and `.use(with_auth)` adds nothing.

`next` must take any row, because `.use` gives the middleware every later handler. A middleware whose `next` is pure, or has a fixed row, is E0574 at the argument:

```blink
import std.http.{Request, Response}

fn old_auth(next: fn(Request) -> Response) -> fn(Request) -> Response {
    fn(req: Request) -> Response { next(req) }
}

fn main() ! Net.Listen {
    let _server = net.listen("0.0.0.0", 8080)
        .use(old_auth)                         // error[EffectMismatchInFnType]
}
```

```
error[EffectMismatchInFnType]: middleware for `.use` must accept a `next` with any row
  --> auth.bl:9:14
   |
 9 |         .use(old_auth)
   |              ^^^^^^^^ `old_auth` takes a pure `next`
   |
   = note: `next` is declared at auth.bl:3:13
   = help: write `fn old_auth(next: fn(Request) -> Response ! _) -> (fn(Request) -> Response ! _)`
```

Middleware can be a fn literal, and a function can make it. A literal with no type on `next` takes the type from `.use`:

```blink
import std.http.{Request, Response}

fn with_tag(tag: Str) -> (fn(fn(Request) -> Response ! _) -> (fn(Request) -> Response ! (IO.Log, _))) {
    fn(next) {
        fn(req: Request) -> Response {
            io.log(tag)
            next(req)
        }
    }
}

fn main() ! Net.Listen {
    let _server = net.listen("0.0.0.0", 8080)
        .use(with_tag("api"))                  // Server[! IO.Log]
        .use(fn(next) { fn(req) { next(req).with_header("X-Api", "1") } })    // adds nothing
}
```

**Why functional wrapping over effect handler stacking (4-1 vote):** Wrapping runs once at server startup, not per request. Effect handler stacking would run the nested `with` blocks again for each request. Functional composition is also the most universal middleware pattern across web frameworks (Express, Rack, WSGI, Go), giving LLMs strong training signal for correct code generation.

##### Error Recovery

The `ServerError` sum type covers server-level failures:

```blink
type ServerError {
    HandlerPanic(msg: Str)
    Timeout(msg: Str)
    Internal(msg: Str)
    Bind(msg: Str)
}
```

`serve` returns `Bind(msg)` when it cannot bind its host and port, for example when another process holds the port. `msg` names the address and the reason: `Bind("0.0.0.0:8080: address already in use")`. The error handler never gets `Bind`, because no request exists before the bind.

`ServerError` implements `Display`, and the text of each variant holds its `msg`. The other words can change, and the text does not start with `error`, because `main` writes `error: ` before it. So `io.eprintln("{e}")` prints it, and a `main` can return it (§2.1 *The result of `main`*).

`.with_error_handler(h)` returns a new `Server` with `h` as the error handler of all routes:

```blink fragment
import std.http.{Request, Response, ServerError}
import std.json

@derive(Serialize)
type ErrorBody {
    error: Str
    message: Str
}

fn error_json(error: Str, message: Str) -> Str {
    json.encode(ErrorBody { error: error, message: message })
}

// The text constructors set `text/plain`, so a JSON error response sets its own type.
fn json_response(status: Int, body: Str) -> Response {
    Response.new(status, body).with_header("Content-Type", "application/json")
}

fn json_error_handler(req: Request, err: ServerError) -> Response {
    match err {
        // The panic message stays in the server's log; the client does not see it.
        ServerError.HandlerPanic(_) => json_response(500, error_json("internal_error", "internal error"))
        ServerError.Timeout(msg) => json_response(503, error_json("timeout", msg))
        ServerError.Internal(msg) => json_response(500, error_json("internal_error", msg))
        ServerError.Bind(msg) => json_response(500, error_json("internal_error", msg))   // serve returns Bind; this arm never runs
    }
}

fn start_server(config: ServerConfig) -> Result[(), ServerError] ! Net.Listen, IO, DB.Read {
    let server = net.listen(config.host, config.port)
        .with_error_handler(json_error_handler)                                      // all routes: JSON errors
        .get("/api/users/:id", handle_get_user)
        .add(Route.get("/pages/:slug", handle_page).on_error(html_error_handler))    // this route: HTML errors
    net.serve(server)
}
```

`.on_error(h)` is a method of `Route`. It returns a new `Route`, and `h` runs in place of the server's error handler for that route. `Server` has no `.on_error`, because a `Server` holds many routes:

```blink fragment
server.get("/pages/:slug", handle_page).on_error(html_error_handler)    // error: `Server` has no method `on_error`
// help: `.on_error` is a method of `Route`: write `.add(Route.get("/pages/:slug", handle_page).on_error(html_error_handler))`
// help: for all routes, write `.with_error_handler(html_error_handler)`
```

`net.serve` calls the error handlers too. So the row of `h` joins the slot of the new `Server` or `Route`. The struct update `c` keeps the lists of `server`, so it is an error (§4.15.5, *A new value that keeps an old list*). `.with_error_handler` copies them:

```blink fragment
fn log_error(req: Request, err: ServerError) -> Response ! IO.Log {
    io.log("failed: {req.path()}")
    Response.internal_error("internal error")
}

let server = net.listen("0.0.0.0", 8080)                                   // Server
let a = server.with_error_handler(log_error)                               // Server[! IO.Log]
let b = server.add(Route.get("/health", health).on_error(log_error))       // Server[! IO.Log]
let c = Server { error_handler: log_error, ..server }                      // error[EffectMismatchInFnType] at `server`
// help: write `server.with_error_handler(log_error)`
```

The default error handler returns a plain-text response: 500 for `HandlerPanic` and `Internal`, 503 for `Timeout`. Its body never holds the text of a panic message. A panic in a route handler does not stop the server (*A panic in a request*, below).

##### Server limits

Each `Server` has a field `limits`, and `.with_limits(limits)` returns a new `Server` with other limits. The type lives in `std.http`, and each field has a default:

```blink pending
import std.time.{Duration}

pub type ServerLimits {
    read: Duration = Duration.seconds(10)
    idle: Duration = Duration.seconds(75)
    write: Duration = Duration.seconds(10)
    handler: Duration? = None
    header_bytes: Int = 65536
    body_bytes: Int = 1048576
    connections: Int = 1024
    drain: Duration = Duration.seconds(20)
}
```

A program that needs a different limit names only that field:

```blink
import std.time.{Duration}
import std.http.{Request, Response, ServerError, ServerLimits}

fn handle_upload(req: Request) -> Response {
    Response.ok("stored")
}

fn start_upload_server() -> Result[(), ServerError] ! Net.Listen {
    let server = net.listen("0.0.0.0", 8080)
        .with_limits(ServerLimits { body_bytes: 10485760, handler: Some(Duration.seconds(30)) })
        .post("/upload", handle_upload)
    net.serve(server)
}
```

The call replaces all the limits. A second call does not keep the fields of the first one:

```blink fragment
let server = net.listen("0.0.0.0", 8080)
    .with_limits(ServerLimits { body_bytes: 10485760 })
    .with_limits(ServerLimits { connections: 64 })     // body_bytes is 1048576 again, the default

// To change one limit of a server and keep the others:
let small = server.with_limits(ServerLimits { body_bytes: 4096, ..server.limits })    // connections stays 64
```

Each limit, when it starts and stops, and what the client gets when the limit is reached:

| Field | Default | Start and stop | What the client gets |
|---|---|---|---|
| `read` | 10 s | from the accept of the connection, or for a later request on a keep-alive connection from its first byte, to the last byte of its body | 408, then the server closes the connection |
| `idle` | 75 s | from the last byte of a response on a keep-alive connection to the first byte of the next request | the server closes the connection; no response |
| `write` | 10 s | from the first byte of a response to its last byte: the whole response, not each write | the server closes the connection; the response stops before its end |
| `handler` | none | from the call of the middleware chain to its return | `error_handler(req, Timeout(msg))`, by default 503 (see below) |
| `header_bytes` | 64 KiB | the bytes of the request line and all header lines | 431, then the server closes the connection |
| `body_bytes` | 1 MiB | the bytes of the body | 413, then the server closes the connection |
| `connections` | 1024 | the connections that are open at one time | the new client waits (see below) |
| `drain` | 20 s | from the stop to the drain deadline | *Stopping a server*, below |

A client that connects and sends no bytes gets 408 at 10 s, and the server closes the connection: the `read` clock starts at accept.

A `Content-Length` above `body_bytes` gets 413 before the server reads the body. A chunked body gets 413 when the bytes that the server has read pass `body_bytes`.

The `write` limit times the whole response. A large download on a slow client can reach it. A server that sends large bodies raises `write`:

```blink fragment
let server = net.listen("0.0.0.0", 8080)
    .with_limits(ServerLimits { write: Duration.seconds(300) })
```

**Bad values.** A `Duration` of zero or less, or an `Int` of zero or less, is not a limit. `serve` then returns `Err(ServerError.Internal(msg))` before it binds, and `msg` names the field. No value of a field means "no limit", as for `timeout_ms` (§4.4.1 *Timeouts*). Only `handler` can be off, and `None` turns it off:

```blink fragment
let server = net.listen("0.0.0.0", 8080)
    .with_limits(ServerLimits { body_bytes: 0 })
net.serve(server)    // Err(ServerError.Internal("limits.body_bytes is 0: a limit must be above 0; 0 does not mean no limit"))
```

**A limit before a request exists.** The 408, 431 and 413 responses, and the 400 responses of *How the server reads a request*, come from the server. The server sends them before it has a `Request`, so `error_handler` does not run for them. When a request fails more than one check, the client gets the first answer in this order: 400, then 431, then 413.

| Request | Answer |
|---|---|
| `GET /users/%FF` with 80 KiB of headers | 400 |
| `POST /upload` with 80 KiB of headers and a 2 MiB body | 431 |
| `POST /upload` with 1 KiB of headers and a 2 MiB body | 413 |

The server writes no stderr line for each 408, 431 or 413. It counts them, and the drain-end line gives the counts (*Stopping a server*).

**The handler limit.** `handler` is off by default, because a handler that the server stops waiting for can still finish its work: a `POST /charge` that takes 31 s under a 30 s limit charges the card, and the client gets 503 and can send the request again. When `handler` is set and the middleware chain has not returned in time, the server sends `error_handler(req, ServerError.Timeout(msg))`, and by default the client gets 503. The handler is not stopped. It runs on, and the server drops the `Response` that it returns late. The `timeout_ms` field of the `Request` that the handler gets keeps its default (§4.4.1); it does not show the handler limit.

```blink
import std.time.{Duration}
import std.http.{Request, Response, ServerLimits}

fn slow(req: Request) -> Response ! Time.Sleep {
    time.sleep(Duration.seconds(5))
    Response.ok("done")
}
// with .with_limits(ServerLimits { handler: Some(Duration.seconds(2)) })
// GET /slow: the client gets 503 at t=2; `slow` returns at t=5, and the server drops "done"
```

**The connection cap.** `connections` counts the connections that are open, idle keep-alive connections too. At the cap, the server closes the keep-alive connection that has been idle for the longest time, and then accepts the new client. If no connection is idle, the server stops accepting. The new client waits in the queue of the operating system, and it gets normal service when a connection closes. The server does not send 503 at the cap.

**Memory.** While a request is in progress, the server reads no bytes from its connection past the head and body of that request. A client that sends a second request before the first one has its response waits for the server to read it. So the request bytes that the server holds at one time are at most `connections × (header_bytes + body_bytes)`, about 1.06 GiB at the defaults. That figure does not include the memory that handlers use.

**Waits of the server.** The waits of the server on its sockets (accept, read and write) do not use the places for foreign waits of §4.13, so the limit `BLINK_MAX_FOREIGN_WAITS` does not apply to them. A thousand idle keep-alive clients do not make a handler's own foreign wait wait for a place.

##### Stopping a server

`serve` runs until a stop. It never returns `Ok(())` without one. A stop comes from one of two places:

- **SIGTERM or SIGINT, with no code.** While `serve` runs under the built-in `Net.Listen` handler, the server holds SIGTERM and SIGINT, and the first one of the count starts a drain. *A second signal* (below) says what the next one does, also after `serve` returns. When `serve` returns, it holds the signals no more. A program that has opened a trap on a signal (§4.4.8 *Trapping signals*) before it calls `serve` keeps that signal, and `serve` does not hold it. A mock handler holds no signal.
- **`.stop_on(ch)`.** It returns a new `Server` that stops on `ch`, a `Channel[T]` of any `T`. A drain starts when a value arrives on `ch`, or when `ch` closes. A program that calls `stop_on` keeps the SIGTERM and SIGINT drain as well.

A program that needs no stop code writes none:

```blink
import std.http.{Request, Response, ServerError}
import std.time.{Duration}

fn slow_handler(req: Request) -> Response ! Time.Sleep {
    time.sleep(Duration.seconds(3))
    Response.ok("done")
}

fn main() -> Result[(), ServerError] ! Net.Listen, Time.Sleep {
    let server = net.listen("0.0.0.0", 8080)
        .get("/slow", slow_handler)
    net.serve(server)
}
// GET /slow at t=0; `kill -TERM <pid>` at t=1
// the client gets 200 at t=3; serve returns Ok(()); exit 0
```

When another process holds the port, `serve` returns `Err(ServerError.Bind(msg))`, and `main` returns it. `ServerError` has `Display` (*Error Recovery*, above), so the program prints one error line and exits with `1` (§2.1 *The result of `main`*):

```
// port 8080 is in use
// stderr: `error: ` and the `Display` text of the ServerError, with the address and the reason
// exit code 1
```

A program that stops the server itself passes a channel:

```blink
import std.http.{Server, ServerError}

fn serve_until(server: Server[! _], stop: Channel[()]) -> Result[(), ServerError] ! Net.Listen, _ {
    net.serve(server.stop_on(stop))    // another task calls stop.send(()) or stop.close(): the drain starts
}
```

**The drain.** A drain does these steps:

1. The server closes its listener, so it accepts no new connection.
2. The server closes each idle keep-alive connection.
3. Each request in progress runs on. Its response holds `Connection: close`, and the server closes the connection after the response.
4. When the last request ends before the drain deadline, `serve` returns `Ok(())`.

When two `serve` calls run at the same time, one signal starts a drain in each. A drain stops the server only. A task that the program started next to `serve` runs on, and the program stops it itself.

**The drain deadline.** `limits.drain` (20 s by default) after the stop, the requests that are still open end:

- A request that has no started response gets `error_handler(req, ServerError.Timeout(msg))`, by default 503. The server sends it under the `write` limit, then closes the connection. The handler runs on, and the server drops the `Response` that it returns late. The `error_handler` call runs under the request frame (*A panic in a request*).
- A request whose response has started gets no new response. The server closes its connection.

`serve` then returns `Err(ServerError.Timeout(msg))`, and `msg` gives the number of requests that were still open. It returns only after the last handler task has ended, because a task does not outlive its scope (§4.13). So the drain time does not limit how long `serve` takes. A handler that never waits keeps `serve` from returning. Then only a second signal (below) or SIGKILL ends the process.

```blink
import std.time.{Duration}
import std.http.{Request, Response, ServerLimits}

fn stuck(req: Request) -> Response ! Time.Sleep {
    time.sleep(Duration.seconds(60))
    Response.ok("late")
}
// with .with_limits(ServerLimits { drain: Duration.seconds(5) })
// GET /stuck at t=0; SIGTERM at t=1
// t=6: the client gets 503, and the server closes the connection
// t=60: `stuck` returns; serve returns Err(ServerError.Timeout("drain: 1 request still open after 5s"))
```

**A second signal.** The first SIGTERM or SIGINT asks the program to stop, and the second one ends the process at once. "At once" includes the limited children (§4.4.8): the runtime sends SIGKILL to each limited group that is still alive, with no SIGTERM before it and no `grace`. The exit code is 128 plus the number of the signal that ends the process: 143 for SIGTERM, 130 for SIGINT. No `exit()` or `close()` runs. (When the program is already in its exit, its exit code does not change: *After `serve` returns*, below.)

```blink
import std.http.{Request, Response, ServerError}
import std.process.{ChildLimits}
import std.time.{Duration}

fn job(_req: Request) -> Response ! Process.Spawn {
    let limits = ChildLimits { timeout: Some(Duration.minutes(5)), grace: Duration.seconds(30) }
    match process.spawn("sh", ["-c", "trap '' TERM; while :; do sleep 1; done"], limits: limits) {
        Ok(_) => Response.ok("started")
        Err(_) => Response.ok("not started")
    }
}

fn slow(_req: Request) -> Response ! Time.Sleep {
    time.sleep(Duration.seconds(15))
    Response.ok("done")
}

fn main() -> Result[(), ServerError] ! Net.Listen, Process.Spawn, Time.Sleep {
    net.serve(net.listen("0.0.0.0", 8080).get("/job", job).get("/slow", slow))
}
```

`GET /job` has returned, and `GET /slow` came at t=0 and is open:

```
two signals
t=0   SIGTERM   the drain starts; the child gets no signal, because an open request can still use it
t=1   SIGTERM   SIGKILL to the group of the child; the process ends, exit code 143 (with SIGINT here: 130)

one signal
t=0   SIGTERM   the drain starts
t=15  none      /slow ends, `serve` returns Ok(()), and `main` returns; the child gets SIGTERM
t=45  none      its grace of 30 s is over: SIGKILL; the process ends, exit code 0
```

So a child that needs its `grace` to clean up gets it after one signal, and not after two.

*Which signals count.* SIGTERM and SIGINT count together, for the process and not for each server. The count starts with the first signal that a server holds. The next SIGTERM or SIGINT is the second one, whether a server holds it or not. `stop_on` is not a signal. So when `stop_on` started the drain and the count is zero, the first signal does not end the drain, and it does not move the drain deadline. The server writes one line, so that the sender sees that the signal arrived:

```
t=0   stop.close()   the drain starts, with one open request; the deadline is t=20
t=1   SIGTERM        the drain goes on; the deadline stays t=20
                     blink: SIGTERM: already draining 1 open request (19s left); a second SIGTERM or SIGINT ends the process
t=2   SIGTERM        the process ends, exit code 143
```

If no signal comes at t=2, `serve` returns as after each other drain.

When a program has two servers and `stop_on` has started a drain in one of them, the first signal starts the drain of the other, and the second one ends the process:

```
t=0   stop_a.close()   server A drains; server B goes on
t=1   SIGTERM          server A goes on with its drain; server B starts one
t=2   SIGTERM          the process ends, exit code 143
```

A signal that the program holds with its own trap (§4.4.8 *Trapping signals*) does not count, and the server writes no line for it. The program decides what each one does. If the program passes the channel of the trap to `stop_on`, the signal starts a drain as each other value on the channel does. Here the program traps SIGTERM and not SIGINT:

```
t=0   SIGTERM   the trap gets it: no drain, and the count stays zero
t=1   SIGINT    the first signal of the count: the drain starts
t=2   SIGTERM   the trap gets it: the drain goes on
t=3   SIGINT    the second signal: the process ends, exit code 130
```

*After `serve` returns.* The sender of a signal cannot see that `serve` has returned, so the count goes on until the process ends, with no time limit:

```
t=0   SIGTERM   the drain starts
t=5   none      `serve` returns, and `main` starts its cleanup
t=6   SIGTERM   the second signal: SIGKILL to each limited group; the process ends, exit code 143;
                the rest of the cleanup does not run
```

The same holds for a program that works on after its server has stopped:

```
t=0    SIGTERM   the drain starts
t=5    none      `serve` returns, and `main` starts a job of two hours
t=1 h  SIGTERM   the second signal: SIGKILL to each limited group; the process ends, exit code 143
```

A program that wants another result opens a trap on the signal after `serve` returns.

When `main` has returned, the exit code is fixed. A second signal then only ends the wait for the limited children:

```
t=0   SIGTERM   the drain starts
t=5   none      `serve` returns, and `main` returns Ok(()); a limited child gets SIGTERM, and its grace of 30 s starts
t=6   SIGTERM   the second signal: SIGKILL to the group of the child; the process ends, exit code 0
```

If `serve` returned and no signal came before that, for example because `stop_on` stopped the server, a signal has its default action: the program ends, and each limited child gets SIGTERM and its `grace` (§4.4.8).

*A new server.* The count starts again at zero at the moment when a server opens its port, if no other server runs at that moment. So the first signal to a new server starts a drain:

```blink
import std.http.{Server, ServerError}

fn one_then_the_other(first: Server[! _], second: Server[! _]) -> Result[(), ServerError] ! Net.Listen, _ {
    net.serve(first)?
    net.serve(second)
}
// t=0   SIGTERM   `first` drains
// t=5   none      `serve` returns, and `second` starts: the count is zero
// t=60  SIGTERM   the first signal of `second`: it drains
// t=61  SIGTERM   the second signal: the process ends, exit code 143
```

A server that starts while another one still runs does not change the count:

```
t=0   SIGTERM   server A drains
t=1   none      another task starts server B; A still drains
t=2   SIGTERM   the second signal: the process ends, exit code 143
```

If server A returns at t=5 and no signal has come since t=0, the count is still one, because A ran when B opened its port.

The count does not start again after the exit of the program has started. A second signal then sends SIGKILL to each limited group (§4.4.8), also when a task has started a server.

A `serve` that cannot open its port does not change the count either. A signal that comes before the port is open is still the second one:

```
t=0   SIGTERM   the first server drains
t=5   none      `net.serve(second)` returns Err(ServerError.Bind(..)), and `main` starts its cleanup
t=6   SIGTERM   the second signal: SIGKILL to each limited group; the process ends, exit code 143
```

**What the server writes to stderr.** The server writes one line when a drain starts, one line at the first signal of the count if it comes in a drain that `stop_on` started, one line at the drain deadline if requests are still open, and one line when the drain ends. It writes no line at a second signal, because that signal ends the process at once. The spec requires these facts and no other words. A line about a second signal names only the signals that count, so not a signal that the program traps:

- At the start: what started the drain (the signal, or `stop_on`), the number of open requests, the drain time, and, for a signal that the server holds, that a second signal ends the process.
- At the first signal of the count, in a drain that `stop_on` started: the signal, that a drain runs already, the number of open requests, the time left until the drain deadline (0 after the deadline), and that a second signal ends the process.
- At the deadline: the number of requests that are still open, and that `serve` waits for their handlers.
- At the end: the time that the drain took, and the counts of 408, 413 and 431 responses since `serve` started.

Example output (the words are an example; the spec does not require them):

```
blink: SIGTERM: draining 3 open requests (up to 20s); a second SIGTERM or SIGINT ends the process
blink: drain: 1 request still open after 20s; waiting for its handler
blink: drain done in 23.4s; 408: 2, 413: 0, 431: 1
```

##### A panic in a request

The built-in `Net.Listen` handler puts a frame of the runtime around each request: the middleware chain, the route handler and `error_handler`. It is a catch frame of §4.7.2. A panic in the frame unwinds. Each `with` in the frame runs `exit(false)` or `close()`, in LIFO order. Then the server calls `error_handler(req, ServerError.HandlerPanic(msg))`, by default a 500, and the server goes on. Other requests that run at the same time are not cancelled. No user code can make this frame or name it, and a mock `Net.Listen` handler has no frame: in a test, a panic in a handler that a mock calls is an ordinary panic.

```blink
import std.http.{Request, Response}

type Lease { id: Int }
impl Closeable for Lease {
    fn close(self) ! IO.Print { io.println("released {self.id}") }
}

fn get_lease(req: Request) -> Response ! IO.Print {
    with Lease { id: 7 } as lease {
        panic("lease table is broken")
    }
}
// GET /lease: stdout gets "released 7"; the client gets the default 500, with no panic text
// stderr: blink: panic in GET /lease: lease table is broken at src/main.bl:10
// the server goes on, and the next request gets served
```

- **The stderr line.** The server writes one line to stderr for each panic that the frame catches. The line holds the method, the route pattern (`/users/:id`, not the raw path), the panic message and its location. Middleware runs only for a request that matches a route, so each line has a pattern. As for the drain lines, the spec requires those facts and not the words. If the panic came from a spawned task, the line also names its `async.spawn` site. If more tasks of the request panic before the scope has ended, the server writes one more line for each of them, and each line names the route.
- **A panic in `error_handler`.** The frame does not catch a second time. The client gets the plain-text 500 of the default error handler, the server closes the connection, and the server goes on.
- **A panic in cleanup.** A `close()` or `exit(false)` that panics during this unwind follows the rule for a cleanup that panics during an armed unwind (§4.7.2): the first panic stays the cause, the other cleanups run, and the client gets the 500.
- **`on_panic`.** The hook (§2.20) does not run for a panic that this frame catches. It runs only for a panic that no frame catches.
- **Tasks.** A panic in a task that the handler spawned stops the other tasks of its `async.scope`. When they have ended, the panic goes on in the handler, and this frame catches it (§4.13 *A panic in a task*). The client gets the 500 only then, so a long `process.run`, a long `@ffi` call or a loop with no stop point in one of the tasks delays it:

```blink
import std.http.{Request, Response}
import std.time.{Duration}

fn get_report(req: Request) -> Response ! Async, Time.Sleep {
    async.scope {
        async.spawn(fn() { time.sleep(Duration.seconds(10)) })
        async.spawn(fn() { panic("no rows") })
    }
    Response.ok("done")
}
// GET /report: the client gets the default 500 at once, because the stop ends the sleep early
// stderr: blink: panic in GET /report: no rows at src/main.bl:7 (task spawned at src/main.bl:7)
// the server goes on, and no task of this request is left
```
- **Faults that are not panics.** A fatal runtime error (out of memory, stack overflow) still ends the process (§4.7.2).

##### @requires Validation at System Boundaries

When a route handler calls a function with `@requires` contracts, the compiler generates `validation.contract_violation()` effect operations instead of panics. The default handler returns a structured 400 JSON response. Users can swap the handler for custom behavior (422, localized messages, JSON:API format).

```blink fragment
@requires(id > 0)
pub fn get_user(id: Int) -> Result[User, ApiError] ! DB.Read {
    // ...
}

// The compiler sees get_user(id) called from a route handler.
// It generates: validation.contract_violation("id", "id > 0", id)
// when the contract would fail.
// Default handler returns:
// a 400 with Content-Type: application/json and the body
// {"error":"validation_failed","violations":[{"param":"id","constraint":"id > 0","value":-1}]}
```

Custom validation handler via effect system:

```blink fragment
import std.http.{Response, ServerError}
import std.json

@derive(Serialize)
type FieldError {
    field: Str
    rule: Str
    received: Str
}

@derive(Serialize)
type ValidationBody {
    errors: List[FieldError]
}

fn custom_validation_handler() -> Handler[Validation] {
    handler Validation {
        fn contract_violation(param: Str, constraint: Str, value: Str) -> Response {
            let body = ValidationBody {
                errors: [FieldError { field: param, rule: constraint, received: value }]
            }
            Response.new(422, json.encode(body)).with_header("Content-Type", "application/json")
        }
    }
}

// Apply to server
fn start_server(config: ServerConfig) -> Result[(), ServerError] ! Net.Listen, IO, DB.Read {
    let server = net.listen(config.host, config.port)
        .get("/users/:id", handle_get_user)
    with custom_validation_handler() {
        net.serve(server)
    }
}
```

The validation effect works outside HTTP contexts too — CLI argument validation, batch processing, message consumers. See §9.2 for full system boundary detection rules.

**Mock validation in tests:**

```blink fragment
import std.http.{Request, Response}

test "validation collects violations" {
    let mut params: List[Str] = []
    let mock_validation = handler Validation {
        fn contract_violation(param: Str, constraint: Str, value: Str) -> Response {
            params.push(param)
            Response.bad_request("test")
        }
    }
    with mock_validation, mock_db_with_users([]) {
        let resp = handle_get_user(Request.new("GET", "/users/-1").with_param("id", "-1"))
        assert_eq(params, ["id"])
    }
}
```

##### Server Handler Implementation

A `Net.Listen` handler implements `listen` and `serve`. Route registration methods are not operations: they build the `Server` value, and the handler receives the finished server. The `serve` of a handler may call the routes, so it takes a `Server[! _]`:

```blink fragment
import std.http.{Request, Response}

fn mock_server() -> Handler[Net.Listen] {
    handler Net.Listen {
        fn listen(host: Str, port: Int) -> Server {
            Server { host: host, port: port, routes: [], middleware: [],
                     error_handler: default_error_handler }
        }
        fn serve(server: Server[! _]) -> Result[(), ServerError] ! _ {
            // Test implementation: verify routes are registered
            assert(server.routes.len() > 0)
            Ok(())
        }
    }
}

test "server starts with routes" {
    with mock_server() {
        let server = net.listen("localhost", 8080)
            .get("/health", fn(req: Request) -> Response { Response.ok("ok") })
        assert(net.serve(server).is_ok())
    }
}
```

**Static file serving:** Not a language-level concern. Implement as a handler function:

```blink fragment
import std.http.{Request, Response}

// The server answers 400 to a path with a `..` piece. A request that a program
// builds does not pass that check, so the handler checks the value itself.
fn static_files(root: Str) -> (fn(Request) -> Response ! FS.Read) {
    fn(req: Request) -> Response {
        let rest = req.param("*") ?? ""
        if rest.split("/").contains("..") {
            return Response.not_found("File not found")
        }
        match fs.read("{root}/{rest}") {
            Ok(content) => Response.ok(content)
            Err(_) => Response.not_found("File not found")
        }
    }
}

fn add_static_route(server: Server[! _]) -> Server[! (FS.Read, _)] {
    server.get("/static/*", static_files("./public"))
}
```

---

#### 4.4.3 Env Operations

The `Env` effect provides access to the process environment: command-line arguments, environment variables, working directory, process ID, and process exit. Operations are split between `Env.Read` (observation), `Env.Write` (mutation) and `Env.Exit` (process termination).

```blink
effect Env {
    effect Read {
        /// Command-line arguments (argv). Always returns at least one element (program name).
        fn args() -> List[Str]

        /// Read a single environment variable. Returns None if the variable is not set.
        /// Non-UTF-8 values are lossy-converted to UTF-8 or returned as None.
        fn var(name: Str) -> Option[Str]

        /// Snapshot of all environment variables at time of call.
        fn vars() -> Map[Str, Str]

        /// Current working directory.
        fn cwd() -> Str

        /// The operating-system process ID of this process.
        fn pid() -> Int
    }

    effect Write {
        /// Set an environment variable. Creates it if it does not exist.
        fn set_var(name: Str, value: Str)

        /// Remove an environment variable. No-op if the variable does not exist.
        fn remove_var(name: Str)
    }

    effect Exit {
        /// Terminate the process with an exit code. Requires Env.Exit (or Env), not Read or Write.
        /// This is a non-resumable operation — handlers intercept but cannot resume past exit.
        fn exit(code: Int) -> Never
    }
}
```

**Capability boundaries:**

| Declaration | Available operations |
|---|---|
| `! Env.Read` | `env.args()`, `env.var(...)`, `env.vars()`, `env.cwd()`, `env.pid()` |
| `! Env.Write` | `env.set_var(...)`, `env.remove_var(...)` |
| `! Env.Exit` | `env.exit(...)` |
| `! Env` | All of the above |

`env.exit()` requires `! Env.Exit` (granted by `! Env`) because it is neither pure observation nor environment mutation — it is process termination. A function declaring only `! Env.Read` or `! Env.Write` cannot call `env.exit()`. A CLI entry point that only reads arguments and exits can declare `! Env.Read, Env.Exit` and leave out `Env.Write`:

```blink
fn load_config() -> Config ! Env.Read {
    let db = env.var("DATABASE_URL") ?? panic("DATABASE_URL not set")
    let port = match (env.var("PORT") ?? "8080").parse_int() {
        Ok(n) => n
        Err(_) => 8080
    }
    Config { db_url: db, port: port }
}

fn run_cli() ! Env.Read, Env.Exit, IO {
    let args = env.args()
    if args.len() < 2 {
        io.println("Usage: mytool <command>")
        env.exit(1)  // requires ! Env.Exit; ! Env grants it
    }
    let verbose = env.var("VERBOSE").is_some()
    let cwd = env.cwd()
    io.println("Running from {cwd}")
}
```

**Why `env.exit()` is an effect operation, not standalone:**

`panic()` is untracked divergence — it represents a program error (invariant violation). `exit()` is intentional control flow with an observable result (the exit code). A panic hook (§2.20) is not a catch and does not change this: the hook runs at the panic point, and the process still ends. Making `exit()` an effect operation means:

1. Handlers can intercept it for testing — a mock `Env` handler captures exit codes instead of terminating the test runner
2. The capability system tracks which code can terminate the process
3. Sandboxed code cannot exit unless granted `! Env.Exit` (or `! Env`)

**A handler cannot return from an op declared `-> Never`.** This rule applies to every effect op declared `-> Never`, not only to `exit`. A handler gives an op its result when the op's `fn` returns (§4.7 *Defining a handler*). No value of type `Never` exists (§3.2), so the handler's `fn` for such an op cannot return. Its body must diverge (§3.3 *Divergence and Body Completeness*). The mock below ends its `exit` with `panic`.

```blink
test "CLI exits with 1 on missing args" {
    let mut exit_code = -1
    let mock = handler Env {
        fn args() -> List[Str] { ["mytool"] }
        fn var(name: Str) -> Option[Str] { None }
        fn vars() -> Map[Str, Str] { Map.new() }
        fn cwd() -> Str { "/tmp" }
        fn pid() -> Int { 4242 }
        fn set_var(name: Str, value: Str) { }
        fn remove_var(name: Str) { }
        fn exit(code: Int) -> Never {
            exit_code = code
            panic("env.exit({code})")
        }
    }
    assert_panics(matching: "env.exit(1)") {
        with mock, capture_log([]) {
            run_cli()
        }
    }
    assert_eq(exit_code, 1)
}
```

`assert_panics` (§2.20) stops the run: it catches the panic from `exit`, and the test continues after its block. `exit_code` only records the code. It is a captured `let mut`, so it is a shared cell, and the write in `exit` is visible after the block (§4.7 *Defining a handler*). The op writes the cell before it panics, because nothing after the `panic` runs.

**A handler cannot end the `with` body early.** A test observes a diverging op by panicking in it and wrapping the `with` in `assert_panics`. Production code that needs early exit declares an op whose result type carries the outcome (e.g. `Result[T, E]`), and the caller propagates it with `?`.

The mock lists all eight operations at one level. A handler for an effect with children gives every operation of the tree, whichever child declares it (§4.12 *Leaf effects and effect trees*).

**`env.vars()` returns a snapshot:** The returned `Map[Str, Str]` is a copy of the environment at the time of the call. Subsequent `env.set_var()` or `env.remove_var()` calls do not affect previously returned maps. This ensures deterministic behavior in concurrent code.

**Thread safety:** `env.set_var()` and `env.remove_var()` are process-global mutations. Calls are serialized. In concurrent programs using `! Async`, only one task can modify the environment at a time. Use sparingly — prefer configuration structs over environment mutation.

**Children.** `env.set_var()` and `env.remove_var()` change this program's environment for all later children. To change the environment of one child, pass `env:` to the op (§4.4.8). There is no `set_cwd`: to run one child in another directory, pass `cwd:` to the op (§4.4.8).

---

#### 4.4.4 DB.Write Scoped Transaction

`db.transaction()` opens a transaction and returns it as a `Transaction`. `Transaction` implements the `Scoped` trait (see §4.7.2), so `with` gives automatic `BEGIN`/`COMMIT`/`ROLLBACK` semantics. It requires the `DB.Write` effect. The call returns `Result[Transaction, DBError]`, and the `with` item takes a `?`:

```blink
import std.db.{DBError}

fn transfer(from_id: Int, to_id: Int, amount: Int) -> Result[(), DBError] ! DB.Read, DB.Write {
    with db.transaction()? {
        let balance: Int = match db.query_one(t"SELECT balance FROM accounts WHERE id = {from_id}")? {
            Some(row) => row.get("balance")?
            None => { return Err(DBError.NotFound) }
        }

        if balance < amount {
            return Err(DBError.ExecError("insufficient funds"))
        }

        db.execute(t"UPDATE accounts SET balance = balance - {amount} WHERE id = {from_id}")?
        db.execute(t"UPDATE accounts SET balance = balance + {amount} WHERE id = {to_id}")?
        Ok(())
    }
}
```

**Semantics:**

- `db.transaction()` opens a **session** on the `DB` handler in force (*The driver interface* below). On a driver handler, the call waits for a free connection, takes it and runs `BEGIN` on it. Both run in the call, before the block. A failure gives an `Err` at the `with` line through `?`, as `with sqlite.connect(p)? { }` does (§4.7.2, *Acquire before the block*). The block does not run, and no cleanup runs
- `Transaction` is a scoped effect handler (§4.7.2): `enter()` returns a `DB` handler for the session, and the `with` installs it for the block. Every `db.*` op in the block runs in the session, on the connection that the session holds
- On normal completion: `exit(true)` closes the session with a commit (`COMMIT`), and the connection goes back to the driver
- On error (`?` propagation or `return`): `exit(false)` closes the session with a rollback (`ROLLBACK`)
- `return` inside the block returns from the **enclosing function**, not just the transaction — same as `async.scope`
- The block's type is `Result[T, DBError]` where `T` is inferred from the last expression
- The `with db.transaction()?` expression is itself an expression — it can appear on the right side of `let`

**Block semantics, not closure semantics:** The transaction body is a block that runs in the enclosing function's context. The `?` operator propagates errors directly to the enclosing function's `Result` return type, and `return` exits the enclosing function. This is distinct from a closure, where `?` and `return` would operate within the closure's own scope.

**Effect operations go through handles, not bindings:** `with db.transaction()? as tx` binds `tx` to the handler that the `with` installs (§4.7.2, *Binding*). `db.execute()` in the block still goes through the `db` effect handle, and it reaches that handler because the `with` installed it. Code does not call ops on `tx`.

**Tasks in a transaction.** A task performs effect operations with the handlers in force at its `async.spawn` site (§2.8, *Handlers in a spawned task*). So a task that is spawned inside the block uses the transaction's handler, and its ops join the transaction. An op from any other task never runs in the transaction: it reaches the handler that is in force for that task, and that handler runs it on a different session, or with no session. Two tasks that each run `bump()` on one connection get two transactions, one after the other:

```blink pending
import std.db
import std.db.{DBError}
import blinklang.sqlite

fn bump() -> Result[Int, DBError] ! DB {
    with db.transaction()? {
        let n: Int = match db.query_one(t"SELECT n FROM counter")? {
            Some(row) => row.get("n")?
            None => { return Err(DBError.NotFound) }
        }
        db.exec(t"UPDATE counter SET n = {n + 1}")?
        Ok(n + 1)
    }
}

fn run() -> Result[(), DBError]
    ! FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand, Async, IO.Print {
    with sqlite.connect(":memory:")? {
        db.exec(t"CREATE TABLE counter (n INTEGER)")?
        db.exec(t"INSERT INTO counter VALUES (0)")?
        async.scope {
            let a = async.spawn(fn() { bump() })
            let b = async.spawn(fn() { bump() })
            io.println("{a.await?} {b.await?}")
        }
    }
    Ok(())
}
```

It prints `1 2` or `2 1`. It never prints `2 2`, which would mean that the two calls ran in one transaction, and it never gives an `Err`. The SQLite driver has one connection, so the second `db.transaction()` waits until the first block commits. On a pool, the two blocks run at the same time on two connections, and what each one reads follows the isolation level of the database.

**An op after the block.** A task spawned inside the block can still run after the block ends, when its `async.scope` is outside the `with`. Its ops go through the transaction's handler, and the session has ended. On a driver handler, each such op gives `Err(DBError.ExecError("transaction has ended"))`. It does not run on the connection, which another session can hold by then:

```blink pending
import std.db
import std.db.{DBError}

fn late_write() -> Result[(), DBError] ! DB, Async, IO.Print {
    let go = channel.new[()](buffer: 1)
    async.scope {
        let mut hs: List[Handle[Result[(), DBError]]] = []
        let r: Result[(), DBError] = with db.transaction()? {
            hs.push(async.spawn(fn() {
                let _ = go.recv()                          // waits until the block has ended
                db.exec(t"INSERT INTO log VALUES ('late')")
            }))
            Ok(())
        }
        r?
        go.send(())
        match hs.get(0).unwrap().await {
            Ok(_) => {}
            Err(e) => io.println("{e}")    // prints: exec_error: transaction has ended
        }
    }
    Ok(())
}
```

**Nested blocks and savepoints.** A `db.transaction()` inside a transaction block opens a savepoint on the connection of the outer session, not a second connection. On normal completion of the inner block, `exit(true)` releases the savepoint (`RELEASE SAVEPOINT`). On error, `exit(false)` rolls back to it, so only the work of the inner block is undone, and the outer block goes on. Each nested block gets its own savepoint. A failure to open the savepoint gives an `Err` at the inner `with` line, through its `?`. An inner block that gives an `Err` through `?` also leaves the enclosing function, so a loop that must go on after a failed row puts the inner block in a function of its own:

```blink
import std.db
import std.db.{DBError}

fn add_user(name: Str) -> Result[(), DBError] ! DB {
    with db.transaction()? {                         // a savepoint in the caller's transaction
        db.exec(t"INSERT INTO users (name) VALUES ({name})")?
        if name == "" {
            return Err(DBError.ExecError("empty name"))    // exit(false): back to the savepoint
        }
        Ok(())
    }
}

fn import_all(names: List[Str]) -> Result[Int, DBError] ! DB {
    with db.transaction()? {
        let mut added = 0
        for name in names {
            match add_user(name) {
                Ok(_) => added += 1
                Err(_) => {}                         // only this name's row is undone
            }
        }
        Ok(added)
    }
}
```

`import_all(["ada", "", "bob"])` gives `Ok(2)`, and the outer commit keeps the rows for `ada` and `bob`.

**Savepoints form a stack.** The savepoints of one connection form a stack, so a driver handler opens a savepoint only under the innermost open session (*Driver handlers*, rule 6). When two tasks of one transaction each open a nested block, the second `db.transaction()` gives `Err(DBError.ExecError("another savepoint is open in this transaction"))` while the first nested block is still open. To run the work of both tasks, open the nested block in one task at a time, or give each task its own transaction outside the block:

```blink
import std.db
import std.db.{DBError}

fn inner() -> Result[(), DBError] ! DB {
    with db.transaction()? {                         // a savepoint
        db.exec(t"INSERT INTO users (name) VALUES ('bob')")?
        Ok(())
    }
}

fn two_nested() -> Result[(), DBError] ! DB, Async, IO.Print {
    let held = channel.new[()](buffer: 1)
    let done = channel.new[()](buffer: 1)
    with db.transaction()? {
        async.scope {
            let a = async.spawn(fn() -> Result[(), DBError] {
                with db.transaction()? {             // the savepoint of task a
                    held.send(())
                    let _ = done.recv()              // holds it open
                    Ok(())
                }
            })
            let _ = held.recv()
            match inner() {
                Ok(_) => {}
                Err(e) => io.println("{e}")          // prints: exec_error: another savepoint is open in this transaction
            }
            done.send(())
            a.await?
        }
        Ok(())
    }
}
```

Inside a transaction block, `db.begin()` opens a savepoint on the same connection. `db.commit()` releases it, and `db.rollback()` rolls back to it. They return `Result`, and a failure, such as a `db.commit()` with no open savepoint, gives an `Err` from the database. These savepoints have one name and no session token, so they are for one task: when two tasks of one block call `db.begin()` at the same time, the savepoints nest in the database, and each `db.commit()` or `db.rollback()` acts on the innermost one, whichever task opened it. A task that needs its own savepoint uses a nested `with db.transaction()? { }`:

```blink
import std.db
import std.db.{DBError}

fn keep_ada() -> Result[(), DBError] ! DB {
    with db.transaction()? {
        db.exec(t"INSERT INTO users (name) VALUES ('ada')")?
        db.begin()?                                  // a savepoint
        db.exec(t"INSERT INTO users (name) VALUES ('bob')")?
        db.rollback()?                               // back to the savepoint: no row for bob
        Ok(())
    }                                                // COMMIT: the row for ada stays
}
```

**`begin`, `commit` and `rollback` outside a block.** On a driver handler, `db.begin()`, `db.commit()` and `db.rollback()` outside a transaction block panic. The rule holds on every run, in every task, `main` too. Its trigger is that the op has no session. It does not look at which task performs the op. Long work that called `db.begin()` and `db.commit()` by hand goes in a transaction block:

```blink
import std.db
import std.db.{DBError}

fn by_hand() -> Result[(), DBError] ! DB {
    db.begin()?                                      // panics on a driver handler; the `?` never runs
    db.exec(t"INSERT INTO users (name) VALUES ('ada')")?
    db.commit()
}
```

Output on stderr, exit 101:

```
panic: db.begin outside a transaction block
  = help: use `with db.transaction()? { }`; inside it, db.begin() opens a savepoint
```

The panic for `db.commit()` and `db.rollback()` names that op. A handler that is not a driver handler, such as a mock or a user handler, gives these ops the meaning its own clauses give them. `db.prepare()` outside a block is not under this rule. A `prepare` and then a `step` in autocommit stay the ordinary use of §4.4.10. A `Stmt` belongs to the session or the connection that made it, and a driver gives the error of §4.4.10 for a `Stmt` that it did not make: `Err(ExecError("statement belongs to another connection"))`.

**The driver interface.** `std.db` declares the session forms of the ops that run SQL, two ops that open and close a session, and `transaction`. A `Session` is a token that the driver makes, on the pattern of `Stmt` (§4.4.10):

```blink pending
effect DB {
    effect Read {
        // query, query_one, prepare, bind, column, reset, finalize (§4.4.10)
        fn query_on(s: Session, sql: Template[DB]) -> Result[List[Row], DBError] { db.query(sql) }
        fn query_one_on(s: Session, sql: Template[DB]) -> Result[Row?, DBError] { db.query_one(sql) }
        fn prepare_on(s: Session, sql: Template[DB]) -> Result[Stmt, DBError] { db.prepare(sql) }
    }
    effect Write {
        // exec, execute, begin, commit, rollback, step (§4.4.10)
        fn exec_on(s: Session, sql: Template[DB]) -> Result[(), DBError] { db.exec(sql) }
        fn execute_on(s: Session, sql: Template[DB]) -> Result[Int, DBError] { db.execute(sql) }
        fn open_session(parent: Session?) -> Result[Session, DBError] {
            match parent {
                None => {
                    db.begin()?
                    Ok(Session.new(slot: 0))
                }
                Some(p) => {
                    db.exec(t"SAVEPOINT blink_sp")?
                    Ok(Session.new(slot: p.slot() + 1))
                }
            }
        }
        fn close_session(s: Session, commit: Bool) -> Result[(), DBError] {
            match (s.slot() == 0, commit) {
                (true, true) => db.commit()
                (true, false) => db.rollback()
                (false, true) => db.exec(t"RELEASE SAVEPOINT blink_sp")
                (false, false) => {
                    db.exec(t"ROLLBACK TO SAVEPOINT blink_sp")?
                    db.exec(t"RELEASE SAVEPOINT blink_sp")
                }
            }
        }
        fn transaction() -> Result[Transaction, DBError] {
            let s = db.open_session(None)?
            Ok(Transaction { session: s })
        }
    }
}
```

| Operation | What a driver does |
|---|---|
| `open_session(None)` | Takes a free connection, runs `BEGIN` on it and returns a new session |
| `open_session(Some(p))` | Opens a savepoint on the connection of `p` and returns it as a new session |
| `close_session(s, commit)` | Commits or rolls back `s` (for a savepoint: releases it, or rolls back to it). After the close, `s` has ended. For a top session, the connection goes back to the driver |
| `query_on`, `query_one_on`, `exec_on`, `execute_on`, `prepare_on` | Runs the op on the connection of `s`, in the session. A `Stmt` from `prepare_on` belongs to `s` |
| `transaction()` | Nothing: a driver omits it, and the body above calls its `open_session(None)` |

The new ops are derived operations (§4.7.1, *Derived operations*). A handler that omits them gets the bodies above, which run over its own `query`, `exec`, `begin`, `commit` and `rollback`. So a mock that has no session clauses, such as `scripted_db` (§4.4.10), still serves `with mock_db(fixtures), db.transaction()? { }`: its `begin`, `commit` and `rollback` clauses run, with the meaning that the mock gives them. The `Stmt` ops have no session form, because a `Stmt` names the session or connection that made it.

`Session` is a type in `std.db`:

```blink pending
pub fn Session.new(*, slot: Int) -> Session

pub trait SessionOps {
    fn slot(self) -> Int
}

impl SessionOps for Session {
    fn slot(self) -> Int { self.slot_of }
}
```

A `Session` has no field that code can read. Its *slot* is an `Int` that the driver picks and reads back. The slot is the driver's payload: with it, the driver finds the connection and the state of the session in its own native record, and it needs no map of sessions. Two sessions are `==` when their slots are equal, and `Hash` follows the slot. A driver puts in the slot what it needs to tell a live session from an ended one or from one that it did not open, such as an index and a generation count. `Session.new` has no `State` in its row, unlike `Stmt.new` (§4.4.10), because the slot, not a hidden serial, tells two sessions apart.

`Transaction` is an opaque type of `std.db` (§2.12.2), and `tx_handler` is a private fn there:

```blink pending
// part of std.db
pub opaque type Transaction {
    session: Session
}

impl Scoped for Transaction {
    type Context = Handler[DB ! DB]

    fn enter(self) -> Handler[DB ! DB] {
        tx_handler(self.session)
    }

    fn exit(self, ok: Bool) ! DB.Write {
        let _ = db.close_session(self.session, ok)    // the outer handler; an Err here is lost (below)
    }
}

fn tx_handler(s: Session) -> Handler[DB ! DB] {
    handler DB {
        fn query(sql: Template[DB]) -> Result[List[Row], DBError] { default.query_on(s, sql) }
        fn query_one(sql: Template[DB]) -> Result[Row?, DBError] { default.query_one_on(s, sql) }
        fn prepare(sql: Template[DB]) -> Result[Stmt, DBError] { default.prepare_on(s, sql) }
        fn exec(sql: Template[DB]) -> Result[(), DBError] { default.exec_on(s, sql) }
        fn execute(sql: Template[DB]) -> Result[Int, DBError] { default.execute_on(s, sql) }
        fn open_session(parent: Session?) -> Result[Session, DBError] {
            default.open_session(Some(parent ?? s))    // a nested block: a savepoint under s
        }
        fn close_session(t: Session, commit: Bool) -> Result[(), DBError] { default.close_session(t, commit) }
        fn query_on(t: Session, sql: Template[DB]) -> Result[List[Row], DBError] { default.query_on(t, sql) }
        fn query_one_on(t: Session, sql: Template[DB]) -> Result[Row?, DBError] { default.query_one_on(t, sql) }
        fn prepare_on(t: Session, sql: Template[DB]) -> Result[Stmt, DBError] { default.prepare_on(t, sql) }
        fn exec_on(t: Session, sql: Template[DB]) -> Result[(), DBError] { default.exec_on(t, sql) }
        fn execute_on(t: Session, sql: Template[DB]) -> Result[Int, DBError] { default.execute_on(t, sql) }
        fn begin() -> Result[(), DBError] { default.exec_on(s, t"SAVEPOINT blink_manual") }
        fn commit() -> Result[(), DBError] { default.exec_on(s, t"RELEASE SAVEPOINT blink_manual") }
        fn rollback() -> Result[(), DBError] {
            default.exec_on(s, t"ROLLBACK TO SAVEPOINT blink_manual")?
            default.exec_on(s, t"RELEASE SAVEPOINT blink_manual")
        }
        // the Stmt ops are omitted: they are primitive, so they forward
        // transaction is omitted: its body runs, and calls the open_session clause above
    }
}
```

The session forms and `close_session` are derived operations, so the handler forwards each one in a clause of its own. If it omitted one, the body from the effect declaration would run over the `begin`, `commit` and `rollback` clauses of this handler (§4.7.1, *Derived operations*). The handler of a transaction captures only `s`, which is not a shared cell, so it is not homed (§2.8). `exit()` runs after the uninstall (§4.7.2, *Order*), so its `db.close_session` reaches the handler that was in force outside the block.

**`transaction` is an operation of `DB.Write`.** In a fn that holds `DB.Write`, `db.transaction()` is a call of the `db` handle, as `db.exec()` is. `std.db` has no fn `transaction`, so there is nothing to import, and a selective import of the name is an error:

```blink
import std.db.{transaction}      // error[E1023]: std.db has no `transaction`
```

A fn without `DB.Write` gets E0500, and the fix adds `DB.Write`:

```blink
import std.db.{DBError, Transaction}

fn peek() -> Result[Transaction, DBError] ! DB.Read {
    db.transaction()             // error[E0500]: needs DB.Write
}
```

**`tx_handler` omits `transaction`.** A nested `db.transaction()` then runs the body from the effect declaration, which calls the `open_session` clause of `tx_handler` and opens a savepoint. A clause `fn transaction() -> Result[Transaction, DBError] { default.transaction() }` there would be wrong. Its body would run against the handler outside the block and ask the driver for a second connection. On a pool of size 1, this program would wait and get `PoolTimeout`:

```blink
import std.db.{DBError}

fn nested() -> Result[(), DBError] ! DB {
    with db.transaction()? {                                            // BEGIN
        db.exec(t"INSERT INTO log (msg) VALUES ('a')")?
        with db.transaction()? {                                        // a savepoint on the same connection
            db.exec(t"INSERT INTO log (msg) VALUES ('b')")?
        }
    }
    Ok(())
}
```

**A handler can implement `transaction`,** as it can implement each derived operation. A test uses this to make the start of a transaction fail:

```blink
import std.db.{DBError, Transaction}

fn db_down() -> Handler[DB.Write ! DB.Write] {
    handler DB.Write {
        fn transaction() -> Result[Transaction, DBError] {
            Err(DBError.ConnectionError("down"))
        }
    }
}

fn add(name: Str) -> Result[(), DBError] ! DB {
    with db.transaction()? {
        db.exec(t"INSERT INTO users (name) VALUES ({name})")?
    }
    Ok(())
}

fn demo() -> Result[(), DBError] ! DB {
    with db_down() {
        add("ada")               // Err(ConnectionError("down")); no INSERT runs
    }
}
```

**`Transaction` is opaque.** Its `exit` closes its session, so a second `Transaction` on the same session would close it twice. Code outside `std.db` gets a `Transaction` only from `db.transaction()`. It cannot build one or read the session:

```blink pending
import std.db.{Session, Transaction}

fn forge(s: Session) -> Transaction {
    Transaction { session: s }   // error[E1003]
}
```

A mock that needs its own session implements `open_session`, not `transaction`.

**A handler that wraps a driver handler.** To see each transaction, a wrapper implements `open_session`, not `transaction`. A `transaction` clause of the wrapper sees only the outermost call. A nested call runs the body of `transaction` with `tx_handler` in force, and `tx_handler` calls the wrapper's `open_session` clause. And `default.transaction()` runs against the outer handler, so it skips the wrapper's own `open_session` clause. The wrapper forwards the other session ops, each in a clause of its own, for the same reason as `tx_handler`:

```blink
import std.db.{DBError, Row, Session, Stmt}

fn log_sessions() -> Handler[DB ! (DB, IO.Log)] {
    handler DB {
        fn open_session(parent: Session?) -> Result[Session, DBError] {
            io.log("open")
            default.open_session(parent)
        }
        fn close_session(s: Session, commit: Bool) -> Result[(), DBError] {
            io.log("close, commit: {commit}")
            default.close_session(s, commit)
        }
        fn query_on(s: Session, sql: Template[DB]) -> Result[List[Row], DBError] { default.query_on(s, sql) }
        fn query_one_on(s: Session, sql: Template[DB]) -> Result[Row?, DBError] { default.query_one_on(s, sql) }
        fn prepare_on(s: Session, sql: Template[DB]) -> Result[Stmt, DBError] { default.prepare_on(s, sql) }
        fn exec_on(s: Session, sql: Template[DB]) -> Result[(), DBError] { default.exec_on(s, sql) }
        fn execute_on(s: Session, sql: Template[DB]) -> Result[Int, DBError] { default.execute_on(s, sql) }
        // transaction and the primitive ops are omitted
    }
}
```

Around `nested()` above, it logs `open`, `open`, `close, commit: true`, `close, commit: true`. If it omitted `exec_on`, the body of `exec_on` from the effect declaration would run and call `db.exec`. That call reaches the driver with no session, so the `INSERT` would run outside the transaction.

**Driver handlers.** A **driver handler** is a handler of `DB` that a driver package builds under the rules below. Every driver handler is one, `blinklang/sqlite` too. A rule in this section that names a driver handler holds for all of them, whatever the number of connections:

1. Its captures reach no shared cell (§3.6 *Shared cells*), so it is not homed (§2.8). It finds the state of a session through the slot of the `Session`, not through a map that the handler captures.
2. `open_session(None)`, and each op with no session, waits for a connection only in a runtime wait: `recv_timeout` on a `Channel` that holds the free connections, with the pool limit (*No free connection*, below). It never waits inside an op of a homed handler. A driver with one connection, such as `blinklang/sqlite`, is a pool of size 1: its `Channel` has a buffer of 1 and holds the one connection while it is free (§4.7.2).
3. An op on a session that has ended gives `Err(DBError.ExecError("transaction has ended"))`.
4. The ops of one session run one at a time, in the order in which they reach the driver. Tasks of one transaction can perform ops at the same time, and the driver does not run two of them on one connection at once.
5. `begin`, `commit` and `rollback` panic, with the text above. An op of these three inside a transaction block never reaches the driver, because the handler of the transaction answers it.
6. `open_session(Some(p))` opens a savepoint only when `p` is the innermost open session of its connection. Otherwise it gives `Err(DBError.ExecError("another savepoint is open in this transaction"))` and opens nothing (*Savepoints form a stack*). Each savepoint has its own name, so `close_session` acts on the savepoint of its own session.

A `Channel` is a synchronized object, not a shared cell (§3.6 *Synchronized objects*), so a handler that captures one is not homed. This driver for a database server is a pool of `size` connections. `pg_open_all`, `pg_is_closed`, `pg_begin`, `pg_savepoint`, `pg_end`, `pg_query`, `pg_query_auto` and `outside_block` are private functions of the package. The `pg_*` functions keep the connections and the state of each session in foreign memory, and they lock a connection for each call. `pg_savepoint` meets rule 6:

```blink pending
// a driver package for a database server
import std.db.{DBError, Row, Session}
import std.time.{Duration}

pub type Pool {
    conns: PgConns              // @ffi.opaque: the connections and their sessions, in foreign memory
    free: Channel[Int]          // the index of each free connection
    size: Int
    pool_timeout: Duration
}

pub fn connect(url: Str, *, size: Int = 10, pool_timeout: Duration = Duration { nanos: 10000000000 }) -> Result[Pool, DBError] ! Net.Connect, Async {
    if pool_timeout <= Duration.nanos(0) {
        return Err(DBError.ConnectionError("pool_timeout must be more than zero, got {pool_timeout}; 0 does not mean \"no limit\""))
    }
    let conns = pg_open_all(url, size)?
    let free = channel.new[Int](buffer: size)
    for i in 0..size {
        free.send(i)
    }
    Ok(Pool { conns: conns, free: free, size: size, pool_timeout: pool_timeout })
}

fn checkout(pool: Pool) -> Result[Int, DBError] ! Async {
    match pool.free.recv_timeout(pool.pool_timeout) {    // a Blink wait: other tasks run while this one waits
        Value(i) => {
            if pg_is_closed(pool.conns) {
                pool.free.send(i)                        // the next task that waits finds the same
                Err(DBError.ConnectionError("pool is closed"))
            } else {
                Ok(i)
            }
        }
        Closed => Err(DBError.ConnectionError("pool is closed"))    // the driver never closes `free`
        TimedOut => {
            Err(DBError.PoolTimeout("no free connection after {pool.pool_timeout} (pool size {pool.size})"))
        }
    }
}

fn pool_handler(pool: Pool) -> Handler[DB ! (Net.Connect, Async)] {
    let conns = pool.conns
    let free = pool.free
    handler DB {
        fn open_session(parent: Session?) -> Result[Session, DBError] {
            match parent {
                None => {
                    let i = checkout(pool)?
                    match pg_begin(conns, i) {        // BEGIN; the slot holds i and a new generation
                        Ok(slot) => Ok(Session.new(slot: slot))
                        Err(e) => {
                            free.send(i)
                            Err(e)
                        }
                    }
                }
                Some(p) => Ok(Session.new(slot: pg_savepoint(conns, p.slot())?))
            }
        }
        fn close_session(s: Session, commit: Bool) -> Result[(), DBError] {
            let (r, freed) = pg_end(conns, s.slot(), commit)    // the slot has ended after this call
            match freed {
                Some(i) => free.send(i)                         // a top session gives back its connection
                None => {}
            }
            r
        }
        fn query_on(s: Session, sql: Template[DB]) -> Result[List[Row], DBError] {
            pg_query(conns, s.slot(), sql)    // Err(ExecError("transaction has ended")) for an ended slot
        }
        fn query(sql: Template[DB]) -> Result[List[Row], DBError] {
            let i = checkout(pool)?
            let r = pg_query_auto(conns, i, sql)                // autocommit
            free.send(i)
            r
        }
        fn begin() -> Result[(), DBError] { outside_block("begin") }
        fn commit() -> Result[(), DBError] { outside_block("commit") }
        fn rollback() -> Result[(), DBError] { outside_block("rollback") }
        // the other session forms and the untagged ops follow query_on and query
    }
}
```

`connect(url, size: 1)` gives the one-connection case: the `Channel` holds one index, and a second `open_session(None)` waits until the first session closes. The `Pool` type implements `Scoped`, as the `Connection` of §4.7.2 does: `enter()` returns `pool_handler(self)`, and `exit()` closes the connections. It does not close `free` (*A pool that closes while a task waits*, below).

**No free connection.** When every connection is in use, `open_session(None)` waits in a Blink wait (§4.13, *A task that waits does not stop other tasks*), and other tasks run. An op with no session, such as a `db.exec` outside a block, waits in the same way. The wait has a limit, the **pool limit**. When it ends, the call gives `Err(DBError.PoolTimeout(..))`. Every driver takes the limit as the keyword parameter `pool_timeout` of its `connect`, with a default of 10 seconds. That is less than the default `drain` of a server (20 s, §4.4.2), so a request that starts to wait when a drain starts can still answer:

```blink fragment
fn open(url: Str) -> Result[(), DBError] ! Net.Connect, Async {
    let a = pg.connect(url)?                                          // 10 s
    let b = pg.connect(url, pool_timeout: Duration.seconds(2))?       // 2 s
    let c = pg.connect(url, pool_timeout: Duration.ms(1))?            // fails almost at once when the pool is full
    let d = pg.connect(url, pool_timeout: Duration.seconds(0))?       // Err(DBError.ConnectionError(..)): the text names pool_timeout
    Ok(())
}
```

- **Zero or less is an error at `connect`.** The driver gives `Err(DBError.ConnectionError(msg))`, and `msg` names `pool_timeout`. Many tools read a zero setting as "no limit". Here that mistake shows at startup, and not later when the pool is full. No value turns the limit off. This differs from `recv_timeout`, where zero means "check once" (§4.13): there the value is often the time that is left, and here it is a setting.
- **What the limit covers.** It covers one wait for a connection. It does not limit a query, a transaction or the time to open a connection. The wait of an op for its turn on a connection (rule 4) has no limit. A request that waits for a connection three times can wait for three limits.
- **The message.** The text of `PoolTimeout` holds the limit and the size of the pool, which are the two settings that a program can change. It never holds the URL, which can hold a password. The other words are free, so a program does not parse them. The driver above gives `no free connection after 10s (pool size 10)`.

A task that holds the only connection of a pool and then waits for the pool gets the error too. The task below runs outside the block that holds the connection (*Tasks in a transaction*, above), so its own `db.transaction()` needs a second connection:

```blink pending
import std.db
import std.db.{DBError}
import std.time.{Duration}
import blinklang.sqlite

fn log_row() -> Result[(), DBError] ! DB {
    with db.transaction()? {
        db.exec(t"INSERT INTO log VALUES (1)")?
        Ok(())
    }
}

// holds the only connection, and waits for a task that needs one
fn hold(go: Channel[()], h: Handle[Result[(), DBError]]) -> Result[(), DBError] ! DB, Async, IO.Print {
    with db.transaction()? {
        go.send(())
        match h.await {
            Ok(_) => io.println("logged")
            Err(e) => io.println("{e}")    // prints: pool_timeout: no free connection after 50ms (pool size 1)
        }
        Ok(())
    }
}

fn run() -> Result[(), DBError] ! FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand, Async, IO.Print {
    with sqlite.connect(":memory:", pool_timeout: Duration.ms(50))? {
        db.exec(t"CREATE TABLE log (n INTEGER)")?
        let go = channel.new[()](buffer: 1)
        async.scope {
            let h = async.spawn(fn() {
                let _ = go.recv()          // waits until `hold` has the connection
                log_row()
            })
            let r = hold(go, h)
            go.close()                     // wakes the task also when `hold` could not open its block
            r
        }
    }
}
```

The fix is to do the work in the open transaction, or to await the task after the block. A larger pool only hides the mistake until more requests run at the same time.

**A pool that closes while a task waits.** The `exit()` of a driver does not close `free` (§4.7.2, *The exit sweep*), because a task that gives its connection back would then panic in `send`. A task that waits when the pool closes ends in one of two ways:

- If a connection comes back before the limit, the task takes it, finds that the pool is closed, puts the connection back and gives `Err(DBError.ConnectionError("pool is closed"))`. The next task that waits does the same. A driver that does not put it back makes the next task wait for its full limit.
- If no connection comes back, the task gives `Err(DBError.PoolTimeout(..))` at its limit.

No op runs on a closed pool. `checkout` above shows both cases.

`PoolTimeout` is a variant of its own (§4.4.13, *The errors of a read*), so a server can map it to a status:

```blink pending
import std.db
import std.db.{DBError}
import std.http.{Request, Response}

fn handle(req: Request) -> Response ! DB {
    match add_user(req.param("name") ?? "") {
        Ok(_) => Response.ok("added")
        Err(DBError.PoolTimeout(msg)) => Response.new(503, msg)
        Err(e) => Response.internal_error("{e}")
    }
}
```

**Cost.** A homed handler runs one op at a time, on its home task (§2.8, *Handlers in a spawned task*). A driver handler is not homed, so tasks that use it run their DB ops at the same time, each on its own connection. The number of DB calls that run at the same time is limited by the size of the pool and by the limit on foreign waits (§4.13, *The limit on foreign waits*).

**Known gap: a failed commit.** `exit(true)` runs the commit, and `exit()` has no error channel (§4.7.2, *`exit()` constraints*). So a commit that the database refuses, such as a Postgres `SERIALIZABLE` commit that fails with `40001`, does not reach the code after the block. The block gives the value of its body.

(Panel vote: 6-0 that a transaction block runs on its own session and that tasks spawned inside it join it, 6-0 for `with db.transaction()? { }`, 6-0 for the session interface, 6-0 for `ExecError` after the block, 6-0 for the rules of a driver handler, 5-1 for `PoolTimeout` (Minimalism dissented), 6-0 in round 2 for the panic outside a block, 6-0 that `prepare` stays outside that rule, 6-0 for savepoints, 6-0 for the cost model. See [DB Tasks and Transactions rationale](../decisions/db-tasks-and-transactions.md). This replaces the manual-API part of [db-module-design.md](../decisions/db-module-design.md) Q6. Panel vote: 6-0 for the pool limit, its default, the name `pool_timeout`, the error for zero or less, the message of `PoolTimeout`, and a pool that closes while a task waits. See [Channel receive with a time limit rationale](../decisions/channel-recv-timeout.md). Panel vote: 6-0 that `transaction` is a derived operation of `DB.Write`, 6-0 that `Transaction` is opaque. See [`db.transaction()` as an operation rationale](../decisions/db-transaction-operation.md).)

**History:** Originally specified as special syntax (3-1 vote, see [transaction-block-syntax.md](../decisions/transaction-block-syntax.md)). Superseded by the general `Scoped` mechanism (5-0 vote, see [scoped-block-mechanism.md](../decisions/scoped-block-mechanism.md)), which gives the same block semantics through a trait.

---

#### 4.4.5 Filesystem Operations

A call through the `fs` handle needs `! FS` or one of its sub-effects in the row (`FS.Read`, `FS.Write`, `FS.Delete`, `FS.Watch`). Every filesystem operation can fail — a path may not exist, permission may be denied, a disk may be full — so each returns `Result[T, FsError]`. A failure is never a silent sentinel value; it is a typed error the caller must handle or propagate with `?`.

| Operation | Signature | Effect |
|---|---|---|
| `fs.read` | `fs.read(path: Str) -> Result[Str, FsError]` | `FS.Read` |
| `fs.write` | `fs.write(path: Str, content: Str) -> Result[(), FsError]` | `FS.Write` |
| `fs.list_dir` | `fs.list_dir(path: Str) -> Result[List[Str], FsError]` | `FS.Read` |
| `fs.stat` | `fs.stat(path: Str) -> Result[FileInfo, FsError]` | `FS.Read` |
| `fs.delete` | `fs.delete(path: Str) -> Result[(), FsError]` | `FS.Delete` |

Directory listing and file metadata are reads, so `fs.list_dir` and `fs.stat` need only `FS.Read` — there is no `FS.List` or `FS.Stat` sub-effect.

```blink
fn load(path: Str) -> Result[Config, FsError] ! FS.Read {
    let text = fs.read(path)?
    Ok(parse_config(text))
}
```

**The error type: `FsError`.** A filesystem failure carries three fields — the operation that failed, the path it failed on, and the underlying OS error:

```blink fragment
@derive(Debug)
pub type FsOp {
    Read
    Write
    ListDir
    Stat
    Delete
}

@derive(Debug)
pub type FsError {
    op: FsOp
    path: Str
    errno: Errno
}
```

`errno` is the `Errno` newtype from `std.errno` (§3.4 *Newtypes*) — the same `Errno` value that `libc.*` and `io.*` return. Read the number with `err.errno.code`. `fs` wraps it with the operation and the path so the message can name *what* was being done and *to what*. `Errno` on its own says `ENOENT`; `FsError` says that reading `/etc/app.toml` gave `ENOENT`.

`FsError` implements `Display`. The rendered form follows the convention `op path: message`:

```blink
match fs.read("/etc/app.toml") {
    Ok(text) => process(text)
    Err(e)   => io.eprintln("{e}")   // read /etc/app.toml: No such file or directory
}
```

For the common branch — "did this fail because the file was not there?" — `FsError` provides a predicate so callers do not compare error codes by hand:

```blink
fn read_cache(cache_path: Str) -> Result[Option[Str], FsError] ! FS.Read {
    match fs.read(cache_path) {
        Ok(text) => Ok(Some(text))
        Err(e) => {
            if e.not_found() {
                Ok(None)          // an absent cache is not an error here
            } else {
                Err(e)
            }
        }
    }
}
```

**File metadata: `fs.stat`.** `fs.stat` returns the metadata of the file at `path`. It follows symbolic links.

```blink
@derive(Eq, Debug)
pub type FileKind {
    File
    Dir
    Other
}

@derive(Debug)
pub type FileInfo {
    kind: FileKind
    size: Int        // length in bytes
    mtime: Instant   // time of the last change to the contents (wall clock, §3.2.3)
}
```

**Existence is a `not_found()` match on `fs.stat`.** Blink has no `fs.exists`. To ask whether a path exists, match the result of `fs.stat`:

```blink
import std.fs.{FsError, FileKind}

fn is_stale(src: Str, out: Str) -> Result[Bool, FsError] ! FS.Read {
    let src_info = fs.stat(src)?
    match fs.stat(out) {
        Ok(out_info) => Ok(out_info.mtime < src_info.mtime)
        Err(e) => {
            if e.not_found() {
                Ok(true)          // no output yet, so it is stale
            } else {
                Err(e)
            }
        }
    }
}

fn is_dir(path: Str) -> Result[Bool, FsError] ! FS.Read {
    Ok(fs.stat(path)?.kind == FileKind.Dir)
}
```

Do not use `fs.stat(p).is_ok()` as an existence test. It reads every error as "absent", so a path that the program may not read (`EACCES`) looks like a path that does not exist.

**Propagation is exact.** `?` on an `fs` call propagates `FsError` unchanged; it does not convert to the enclosing function's error type. A function that reads a file and returns a different error type must adapt with `.map_err(...)` — there is no implicit `.into()` (see error propagation, §3c).

`FsError`, `FsOp`, `FileInfo` and `FileKind` live in `std.fs` and are named with `import std.fs` — the same way `net.request`'s `NetError` is named with `import std.net`. The `fs` operation handle needs no import (the name `fs` is built in), but the error *type* a caller matches on does.

**No `errno` operation.** The `fs` handle has no `errno` operation. The error code of a failed `fs` operation is in the `Err` that the operation returns: `Err(e)` has `e.errno`, and the number is `e.errno.code`. A call `fs.errno()` is E0505. It has a note and a help line that point to the `Err`, and no machine fix, because no call can replace it (see the removed-names table in §4.4).

```blink
fn open_code(path: Str) -> Int ! FS.Read {
    match fs.read(path) {
        Ok(_) => 0
        Err(e) => e.errno.code      // the code of this failure
    }
}
```

**No file handles in v1.** The `fs` surface is exactly the five path-taking operations above. There is no `fs.open`, no `fs.create`, and no handle-taking read — a read is `fs.read(path)`, never `fs.read(handle)`. Streaming and incremental access are a post-v1 addition and will arrive as `fs` handle ops that take a file handle (rule 3 of §4.4), not as overloads of `fs.read` — Blink has no function overloading. Examples in §4.7 (*Scoped resources: `with...as`*) that open a `Closeable` file handle with `with ... as` illustrate the scoped-resource mechanism against that planned handle API; they are marked there as post-v1.

#### 4.4.6 Sockets in `std.net`: UDP, TCP and Unix-Domain

Decided by panel deliberation [`udp-gate-sockaddr-flags`](../decisions/udp-gate-sockaddr-flags.md). `std.net` gives UDP a socket type built on `libc.recvfrom_bytes` and `libc.sendto_bytes` (§9.1.3.4).

**Addresses.** `SockAddr` is a plain Blink enum. It is not an `@ffi.struct`.

```blink
pub type Ipv4Addr { bits: Int }             // 32-bit address, host order
pub type Ipv6Addr { hi: Int, lo: Int }      // 128-bit address as two 64-bit halves

@derive(Eq, Hash)
pub type SockAddr {
    V4(ip: Ipv4Addr, port: Int)
    V6(ip: Ipv6Addr, port: Int, scope_id: Int)
}
```

- `SockAddr` derives `Eq` and `Hash`, so it can be a `Map` key for per-peer state.
- `Display` prints `10.0.0.1:53`, `[::1]:53`, and `[fe80::1%2]:53` (`%` followed by the numeric `scope_id` when it is not 0).
- `SockAddr.parse(s: Str) -> Result[SockAddr, NetError]` reads a numeric address in the same forms. It does no DNS lookup. A string it cannot read gives `NetError.InvalidAddr(input: s)`.
- IPv6 `flowinfo` is not modelled; the runtime sends 0.
- An IPv4-mapped IPv6 address (`::ffff:a.b.c.d`) stays a `V6` value. `SockAddr` has no conversion to `V4` in this gate. Code that compares peers from a dual-stack socket must allow for the mapped form.

**Sockets.**

```blink
pub fn udp_bind(addr: SockAddr) -> Result[UdpSocket, NetError] ! Net.Listen
pub fn resolve(host: Str, port: Int) -> Result[List[SockAddr], NetError] ! Net.DNS

pub trait UdpSocketOps {
    fn recv_from(self, *, max: Int = 65535) -> Result[(Bytes, SockAddr), NetError] ! Net.Listen
    fn send_to(self, data: Bytes, dest: SockAddr) -> Result[(), NetError] ! Net.Connect
    fn local_addr(self) -> Result[SockAddr, NetError] ! Net.Listen
    fn set_timeout(self, ms: Int) ! Net.Listen
    fn close(self) ! Net.Listen
}
```

- `udp_bind` creates the socket and binds it. Bind to port 0 to get a free port, then read it with `local_addr`.
- `recv_from` returns one datagram and its sender. The semantics of §9.1.3.4 apply: a 0-length datagram is `Ok` with empty `Bytes`, and a datagram larger than `max` is truncated without an error. The default `max` of 65535 holds any UDP datagram. A program that expects only small datagrams can pass a smaller `max`.
- `send_to` sends the whole datagram or returns an error. If the kernel sends fewer bytes than `data.len()`, `send_to` returns an `Err`, so no count is returned.
- `resolve` returns every address that the name resolves to, in resolver order. It uses the same resolver as `net.request`.
- `UdpSocket` has no `connect`, no unbound constructor, and no `recv` or `send` without an address in this gate.

```blink
import std.net.{SockAddr, NetError, udp_bind}

fn echo_once() -> Result[(), NetError] ! Net.Listen, Net.Connect {
    let addr = SockAddr.parse("127.0.0.1:0")?
    let sock = udp_bind(addr)?
    let (data, peer) = sock.recv_from(max: 512)?
    sock.send_to(data, peer)?
    sock.close()
    Ok(())
}
```

##### Unix-domain stream sockets

`std.net` gives Unix-domain stream sockets the same second-tier shape as UDP: std functions and methods with rows, not `net` handle ops (§4.4 *Every side effect has a row*).

```blink
pub fn unix_listen(path: Str) -> Result[UnixListener, NetError] ! Net.Listen
pub fn unix_connect(path: Str) -> Result[UnixStream, NetError] ! Net.Connect

pub fn unix_peer_uid_supported() -> Bool

pub type Waitable {
    Listener(UnixListener)
    Conn(UnixConn)
    Stream(UnixStream)
    Fd(Int)
}

pub fn wait_any(items: List[Waitable], wait: Duration) -> Result[List[Int], NetError] ! Net.Listen, Net.Connect, State, Time.Sleep

pub trait UnixListenerOps {
    fn accept(self) -> Result[UnixConn, NetError] ! Net.Listen
    fn accept_timeout(self, wait: Duration) -> Result[UnixConn?, NetError] ! Net.Listen
    fn close(self) ! Net.Listen
    fn is_closed(self) -> Bool ! Net.Listen
}

pub trait UnixConnOps {
    fn read_line(self) -> Result[Str?, NetError] ! Net.Listen
    fn write(self, data: Str) -> Result[(), NetError] ! Net.Listen
    fn peer_uid(self) -> Result[Int, NetError] ! Net.Listen
    fn close(self) ! Net.Listen
    fn is_closed(self) -> Bool ! Net.Listen
}

pub trait UnixStreamOps {
    fn read_line(self) -> Result[Str?, NetError] ! Net.Connect
    fn write(self, data: Str) -> Result[(), NetError] ! Net.Connect
    fn peer_uid(self) -> Result[Int, NetError] ! Net.Connect
    fn close(self) ! Net.Connect
    fn is_closed(self) -> Bool ! Net.Connect
}
```

- `unix_listen` creates a socket node at `path` and listens on it. It needs `Net.Listen` only. A sandbox that denies `FS.Write` but grants `Net.Listen` therefore still lets code create a socket node in any directory that the process can write to.
- `unix_listen` never removes a file. If `path` already exists, it returns `Err(NetError.Os(op: "bind", code: ...))` with the code `EADDRINUSE`. To replace a stale socket node, the caller deletes it first with `fs.delete(path)`, which needs `FS.Delete`.
- `accept` blocks until a client connects, then returns the connection to that client. `accept` returns a `UnixConn`; `unix_connect` returns a `UnixStream`. The two types have the same methods and different rows (see below).
- `read_line` returns the next line without its line terminator, or `None` at end of stream.
- `write` sends all of `data` or returns an error.
- `accept_timeout` is `accept` with a limit on the wait (see *Accept with a wait*). `peer_uid` and `unix_peer_uid_supported` give the user id of the peer (see *The peer user id*). A `UnixListener` has no `peer_uid`: a listener has no peer.
- `wait_any` waits on several handles at once, and `is_closed` tells whether this program closed a handle (see *Wait on several handles*).

**Rows of socket methods.** Rule 2 (§4.4) requires a row on every method of an open socket. The row of a method on an open socket follows this rule (panel deliberation [`open-socket-rows`](../decisions/open-socket-rows.md)):

> A method on an open socket carries the row of the function or method that made the socket. A method that sends to a peer address that the caller gives as an argument carries `Net.Connect` in its place.
>
> Each socket type has exactly one maker row: when two std functions with different rows make sockets, they return different types.

The first sentence gives `send_to` the row `Net.Connect` alone. It does not add `Net.Connect` to the row of the maker. A later method of a socket type gets its row from this rule.

The second sentence is why `accept` and `unix_connect` return different types. A method has one row for every value of its type. If one type had two makers with different rows, only the union row `! Net.Listen, Net.Connect` would be sound, and it would make a client ask for `Net.Listen` and a server ask for `Net.Connect`. The sentence does not bar a later trait over both stream types. Such a trait takes the union row, and each impl narrows its row (§3.6 *Effect-row subtype for trait impls*, E0904).

| Type | Made by | Method | Row |
|---|---|---|---|
| `UdpSocket` | `udp_bind` | `recv_from` | `Net.Listen` |
| `UdpSocket` | `udp_bind` | `send_to` | `Net.Connect` (the peer address is an argument) |
| `UdpSocket` | `udp_bind` | `local_addr`, `set_timeout`, `close` | `Net.Listen` |
| `UnixListener` | `unix_listen` | `accept`, `accept_timeout`, `close`, `is_closed` | `Net.Listen` |
| `UnixConn` | `UnixListener.accept`, `UnixListener.accept_timeout` | `read_line`, `write`, `peer_uid`, `close`, `is_closed` | `Net.Listen` |
| `UnixStream` | `unix_connect` | `read_line`, `write`, `peer_uid`, `close`, `is_closed` | `Net.Connect` |

The `close` rows follow one rule for every fd: an op on an existing fd takes the row of the call that made it (§9.1 *fd-Table and Process-Control Calls — Which Row*). A raw `close` on a file fd takes `FS.Read` or `FS.Write`, not `! ()`.

When a `UnixConn` is given where a `UnixStream` is expected, or the other way, the type-mismatch error names the other type and the function that makes it:

```
error[TypeError]: mismatched types
 --> relay.bl:12:12
   |
12 |     handle(conn)
   |            ^^^^ expected `UnixConn`, found `UnixStream`
   |
   = note: `UnixStream` is made by `unix_connect`; `UnixConn` is made by `UnixListener.accept`
```

```blink
import std.net.{NetError, unix_listen}

fn serve_once(path: Str) -> Result[(), NetError] ! Net.Listen {
    let listener = unix_listen(path)?
    let conn = listener.accept()?     // a UnixConn
    match conn.read_line()? {
        Some(line) => conn.write("echo: {line}\n")?
        None => ()
    }
    conn.close()
    listener.close()
    Ok(())
}
```

A client uses `unix_connect`. It needs `Net.Connect` alone:

```blink
import std.net.{NetError, unix_connect}

fn ask(path: Str, question: Str) -> Result[Str?, NetError] ! Net.Connect {
    let conn = unix_connect(path)?    // a UnixStream
    conn.write("{question}\n")?
    let reply = conn.read_line()?
    conn.close()
    Ok(reply)
}
```

**Accept with a wait.** Decided by panel deliberation [`unix-accept-timeout-and-peer-uid`](../decisions/unix-accept-timeout-and-peer-uid.md). `accept_timeout(wait)` is `accept` with a limit on the time it waits. `wait` is a `Duration` (§3.2.3), so `accept_timeout(500)` is a type error and not 500 of an unknown unit.

- A client connects before `wait` ends: `Ok(Some(conn))`. `conn` is a `UnixConn`.
- No client connects before `wait` ends: `Ok(None)`. `Ok(None)` means "no client came in this time", and it means nothing else. Every fault is an `Err`.
- `Duration.ms(0)` checks once and does not wait. It is the only wait that does not wait. A wait that is more than zero and less than 1 ms is 1 ms, so a call never waits less than it was asked to.
- A negative `wait` gives `Err(NetError.Os(op: "accept", code: EINVAL))`. To wait with no limit, call `accept`.
- A signal that interrupts the wait (`EINTR`) does not end it. The call waits again for the time that is left.
- A closed listener gives `Err(NetError.Os(op: "accept", code: EBADF))`, as `accept` does.
- The call does not block after `wait` ends.
- `UnixListener` has no `set_timeout`. `accept_timeout` is the only way to limit an accept.

```blink
import std.net.{NetError, UnixListener}
import std.time.{Duration}

fn poll_once(l: UnixListener) -> Result[(), NetError] ! Net.Listen {
    let a = l.accept_timeout(Duration.ms(500))     // Ok(Some(conn)) if a client comes in 500 ms, else Ok(None)
    let b = l.accept_timeout(Duration.ms(0))       // one check: Ok(Some(conn)) if a client waits now, else Ok(None)
    let c = l.accept_timeout(Duration.nanos(1))    // waits 1 ms, not 0
    let d = l.accept_timeout(Duration.ms(-5))      // Err(NetError.Os(op: "accept", code: EINVAL))
    l.close()
    let e = l.accept_timeout(Duration.ms(500))     // Err(NetError.Os(op: "accept", code: EBADF))
    Ok(())
}
```

A caller must deal with the `None` case before it can use the connection. The `match` form does this:

```blink
import std.net.{NetError, UnixConn, UnixListener}
import std.time.{Duration}

fn next_client(l: UnixListener) -> Result[UnixConn?, NetError] ! Net.Listen {
    match l.accept_timeout(Duration.ms(500))? {
        Some(conn) => Ok(Some(conn))
        None => Ok(None)              // no client in 500 ms: not an error
    }
}
```

The result is `UnixConn?` and not `UnixConn`, so the `?` operator cannot pass an idle tick up as an error. A call that skips the `None` case does not compile. The help line of the type error says what `None` means:

```
error[TypeError]: mismatched types
 --> daemon.bl:9:11
   |
 8 |     let c = l.accept_timeout(wait)?
 9 |     serve(c)
   |           ^ expected `UnixConn`, found `UnixConn?`
   |
   = help: `accept_timeout` gives `None` when the time runs out; match on it
```

**`Ok(None)` and `Timeout`.** A wait that one call takes as an argument ends in `Ok(None)`, or in `Ok([])` for `wait_any` (see *Wait on several handles*). The caller asked for "a client or nothing", so "nothing" is an answer, as `None` from `read_line` is an answer. `ch.recv_timeout` has two such answers, "closed" and "timed out", so it returns a type with a name for each (§4.13, *Receiving with a time limit*). A time limit that `set_timeout` puts on a socket stays on the socket and changes every later call. An `EAGAIN` or `EWOULDBLOCK` after that limit is `Err(NetError.Timeout)` (§4.4.1), as that section says. A Unix-domain socket has no `set_timeout`, so no method in this section gives `Timeout`.

**The peer user id.** `peer_uid` returns the user id that the OS reports for the process at the other end of the connection. The id is not negative.

- Success: `Ok(uid)`.
- The OS call fails: `Err(NetError.Os(op: "peer_uid", code))`, with the errno of the failure. A closed socket gives `EBADF`.
- The host has no call that gives the peer uid: `Err(NetError.Os(op: "peer_uid", code: ENOTSUP))`.
- `op` is `"peer_uid"` on every host. A match on `op` does not depend on the host.

`unix_peer_uid_supported()` returns `true` when the host has a call that gives the peer uid, and `false` when it has none. It is a fact about the host. It has no row, it needs no socket, and its answer does not change while the program runs. `peer_uid` gives `ENOTSUP` if and only if `unix_peer_uid_supported()` is `false`. So on a host where it is `false`, every `peer_uid` call gives `ENOTSUP`, also on a closed socket. `true` says only that the host can name the peer. It does not say that the peer is allowed.

```blink
import std.net.{unix_peer_uid_supported}

fn main() ! IO.Print {
    io.println("peer check: {unix_peer_uid_supported()}")    // peer check: true, on a host with a peer-uid call
}
```

The result of `peer_uid` is `Result[Int, NetError]` and not `Result[Int?, NetError]`. A host with no call gives an `Err`, so the short forms refuse the peer there: `conn.peer_uid()?` passes the error up, and `Err(_) => false` refuses. To let a peer in on such a host, a caller must write that out, and the probe is the way to ask:

```blink
import std.net.{NetError, UnixConn, UnixListener, unix_peer_uid_supported}
import std.time.{Duration}

/// A client of the user `own` that comes in `wait`, or `None`. A client of another user is closed unread.
fn accept_own(l: UnixListener, wait: Duration, own: Int) -> Result[UnixConn?, NetError] ! Net.Listen {
    let conn = match l.accept_timeout(wait)? {
        Some(c) => c
        None => return Ok(None)       // no client in `wait`
    }
    if !unix_peer_uid_supported() {
        return Ok(Some(conn))         // this host cannot name the peer: the caller guards in another way
    }
    let allowed = match conn.peer_uid() {
        Ok(uid) => uid == own
        Err(_) => false               // the check failed: refuse the peer
    }
    if !allowed {
        conn.close()
        return Ok(None)
    }
    Ok(Some(conn))
}
```

A client reads the uid of the server in the same way, with `stream.peer_uid()` on a `UnixStream`. It needs `Net.Connect` alone.

**Wait on several handles.** Decided by panel deliberation [`net-wait-any`](../decisions/net-wait-any.md). `wait_any(items, wait)` waits until one or more items in `items` are ready, or until `wait` ends. It returns the indexes of the ready items in `items`, in ascending order. A server that listens for clients and reads lines from the clients it has uses one call to wait on all of them.

Each item is a `Waitable`:

- `Waitable.Listener(l)` is ready when a client waits for `accept`.
- `Waitable.Conn(c)` and `Waitable.Stream(s)` are ready when data waits to be read, or when the peer hung up.
- `Waitable.Fd(n)` holds an fd that the program made, such as the read end of a pipe. It is ready when data waits to be read, or at end of file.

No `std.net` handle gives out its fd. To wait on a handle together with other handles or with an fd, a program puts the handle in a `Waitable`.

The result of a call:

- One or more items are ready before `wait` ends: `Ok(ready)`. `ready` holds the index of each ready item, in ascending order.
- No item is ready before `wait` ends: `Ok([])`. `Ok([])` means "the time ran out", and it means nothing else. Every fault is an `Err`.
- `Duration.ms(0)` checks once and does not wait.
- A wait that is more than zero and less than 1 ms is 1 ms.
- A negative `wait` gives `Err(NetError.Os(op: "poll", code: EINVAL))`.
- A signal that interrupts the wait (`EINTR`) does not end it. The call waits again for the time that is left. `EINTR` never gives `Ok([])` and never gives an `Err`.
- The list holds a handle that this program closed: `Err(NetError.Os(op: "poll", code: EBADF))`. The close can come before the call, or from another task while the call waits. The whole wait fails, also when other items are ready. A closed handle is never in `ready`.
- `Waitable.Fd(n)`, where `n` names no open fd, gives `EBADF` by the same rule: for example a number that no call opened, or an fd that the program already closed. If a later call opened a new fd with the same number, the wait uses that new fd.
- A peer hangs up: the item of its handle is ready. `read_line` on the handle then gives `Ok(None)`.
- Readiness is a level. An item that stays ready is in the result of the next call too.
- One call waits one time. It does not loop, except to wait again after `EINTR`.
- The call does not block after `wait` ends.
- `op` is `"poll"` in every `Err` that `wait_any` gives.
- A `mock_clock` handler (§8.10.3) does not shorten the wait, as for `std.libc.poll` (§9.1). The wait is in the OS.

```blink
import std.net.{NetError, UnixConn, UnixListener, Waitable, wait_any}
import std.time.{Duration}

fn waits(l: UnixListener, c: UnixConn, dead: UnixConn) -> Result[(), NetError] ! Net.Listen, Net.Connect, State, Time.Sleep {
    let items = [Waitable.Listener(l), Waitable.Conn(c)]
    let a = wait_any(items, Duration.ms(500))      // Ok([1]) if a line comes on c in 500 ms, Ok([]) if nothing comes
    let b = wait_any(items, Duration.ms(0))        // one check: Ok([1]) again if the line is not read yet
    let d = wait_any(items, Duration.nanos(1))     // waits up to 1 ms, not 0
    let e = wait_any(items, Duration.ms(-5))       // Err(NetError.Os(op: "poll", code: EINVAL))
    dead.close()
    let f = wait_any([Waitable.Conn(dead), Waitable.Conn(c)], Duration.ms(500))
                                                   // Err(NetError.Os(op: "poll", code: EBADF)), also when c has a line
    Ok(())
}
```

**What ready does not promise.** A ready connection has one or more bytes to read, or its peer hung up. A ready listener has a client at the time of the check. Ready tells no more:

- A ready connection can hold half a line. `read_line` then blocks until the rest of the line comes.
- A ready listener had a client at the time of the check. The client can go away before the accept. Call `accept_timeout(Duration.ms(0))`, which gives `Ok(None)` in that case and does not block. `accept` can block.

**The row of `wait_any`.** The row is fixed: `! Net.Listen, Net.Connect, State, Time.Sleep`. It is the same for every list. `Net.Listen` is the row of a `UnixListener` and a `UnixConn`. `Net.Connect` is the row of a `UnixStream`. `State` is the row of an fd from `pipe`, `memfd_create` or `socketpair` (§9.1 *fd-Table and Process-Control Calls — Which Row*). `Time.Sleep` is the row of the wait. A wait of 0 also takes `Time.Sleep`, because a row names what the call can do. A later trait over both stream types (see *Rows of socket methods*) does not change this row.

A caller that does not declare the full row gets the missing-effect error, also when its list holds no `UnixStream`. Here `route_once` declares only `! Net.Listen, Time.Sleep`:

```
error[UndeclaredEffect]: undeclared effect
 --> router.bl:7:17
  |
7 |     let ready = wait_any(items, Duration.ms(500))?
  |                 ^^^^^^^^ `wait_any` requires effects `Net.Listen, Net.Connect, State, Time.Sleep`
  |
  = note: function `route_once` declares `Net.Listen, Time.Sleep` but is missing `Net.Connect, State`
```

**Is a handle closed.** `is_closed()` returns `true` after this program called `close` on the handle, and `false` before that. It does no I/O. Its row is the maker row of its type, as for every method of an open socket (see the table above). A function that calls `is_closed` on a `UnixConn` and does not declare `Net.Listen` gets E0500. This is not like `unix_peer_uid_supported()`, which needs no socket and has no row.

- `is_closed` reports only a close by this program. A peer hangup does not change it. After a hangup, the item of the handle is ready, `read_line` gives `Ok(None)`, and `is_closed()` stays `false` until the program calls `close`.
- `is_closed` tells the state at the time of the call. It does not promise the state later. Another task can close the handle after `is_closed()` gives `false`. A `wait_any` after that close gives `EBADF`.

```blink
let gone = conn.is_closed()     // false: the program did not close conn
conn.close()
let now = conn.is_closed()      // true
```

**Example: a router.** A router listens for clients, and reads lines from the clients that it has. Index 0 is the listener, and index `i + 1` is `conns[i]`. A connection that the router closes leaves the list in the same step, so the next wait does not see a closed handle:

```blink
import std.net.{NetError, UnixConn, UnixListener, Waitable, wait_any}
import std.time.{Duration}

/// One turn of the router. Waits up to 500 ms for a new client or a line from a client.
/// Returns the connections that stay open.
fn route_once(l: UnixListener, conns: List[UnixConn]) -> Result[List[UnixConn], NetError] ! Net.Listen, Net.Connect, State, Time.Sleep {
    let mut items = [Waitable.Listener(l)]              // index 0: the listener
    for c in conns {
        items.push(Waitable.Conn(c))                    // index i + 1: conns[i]
    }
    let ready = wait_any(items, Duration.ms(500))?      // Ok([]): 500 ms passed and nothing was ready
    let mut keep: List[UnixConn] = []
    for (i, c) in conns.enumerate() {
        if !ready.contains(i + 1) {
            keep.push(c)                                // not ready: keep it
            continue
        }
        match c.read_line() {
            Ok(Some(line)) => {
                c.write("ok: {line}\n")?
                keep.push(c)
            }
            Ok(None) => c.close()                       // the peer hung up: close it, and it leaves the list
            Err(_) => c.close()                         // a read fault: close it, and it leaves the list
        }
    }
    if ready.contains(0) {
        match l.accept_timeout(Duration.ms(0))? {
            Some(c) => keep.push(c)                     // a new client joins the list
            None => ()                                  // the client went away before the accept
        }
    }
    Ok(keep)
}
```

**Example: a worker.** A worker listens for clients, and also waits for the end of a child process. The program made a pipe, gave its write end to the child, and closed its own copy of the write end. The child writes nothing to the pipe, so the read end reads end of file when the child ends. Index 0 is the listener, and index 1 is the pipe:

```blink
import std.net.{NetError, UnixListener, Waitable, wait_any}
import std.time.{Duration}

/// One turn of the worker. Waits up to 500 ms for a new client or for the end of the child.
/// `done` is the read end of the pipe. Returns `true` when the child ended.
fn work_once(l: UnixListener, done: Int) -> Result[Bool, NetError] ! Net.Listen, Net.Connect, State, Time.Sleep {
    let items = [Waitable.Listener(l), Waitable.Fd(done)]   // index 0: the listener; index 1: the pipe
    let ready = wait_any(items, Duration.ms(500))?
    if ready.contains(0) {
        match l.accept_timeout(Duration.ms(0))? {
            Some(c) => serve(c)
            None => ()                                      // the client went away before the accept
        }
    }
    Ok(ready.contains(1))                                   // the pipe is at end of file: the child ended
}
```

At end of file the pipe stays ready, so every later wait reports index 1 again. When `work_once` gives `true`, the caller closes `done` with the call that made it, and puts no `Waitable.Fd(done)` in a later wait. A closed `done` in the list gives `EBADF`.

**Recover from `EBADF`.** `EBADF` from `wait_any` means that a handle in the list was closed. Drop the closed handles with `is_closed`, then wait again:

```blink
import std.libc.{ERR_BADF}
import std.net.{NetError, UnixConn, Waitable, wait_any}
import std.time.{Duration}

/// Waits up to 500 ms for a line on one of `conns`. Returns the open connections and the ready indexes in them.
fn wait_lines(conns: List[UnixConn]) -> Result[(List[UnixConn], List[Int]), NetError] ! Net.Listen, Net.Connect, State, Time.Sleep {
    let mut live = conns
    let ready = match wait_any(live.map(fn(c) { Waitable.Conn(c) }), Duration.ms(500)) {
        Ok(r) => r
        Err(NetError.Os(_, e)) if e.code == ERR_BADF => {
            live = live.filter(fn(c) { !c.is_closed() })     // a handle in the list was closed: drop it
            wait_any(live.map(fn(c) { Waitable.Conn(c) }), Duration.ms(500))?
        }
        Err(e) => return Err(e)
    }
    Ok((live, ready))
}
```

The second wait can also give `EBADF`, if another task closes a handle after the `filter`. A program that closes a handle and drops it from its list in the same step, as `route_once` does, gets no `EBADF` from its own closes.

##### TCP stream sockets

TCP stream sockets have the same second-tier shape and the same split as the Unix pair. A socket that a client makes and a socket that a server accepts are two types, each with one maker row (see *Rows of socket methods* above).

```blink
pub fn tcp_connect(host: Str, port: Int) -> Result[TcpStream, NetError] ! Net.Connect
pub fn tcp_listen(host: Str, port: Int) -> Result[TcpListener, NetError] ! Net.Listen

pub trait TcpListenerOps {
    fn accept(self) -> Result[TcpConn, NetError] ! Net.Listen
    fn close(self) ! Net.Listen
}

pub trait TcpConnOps {
    fn read(self, n: Int) -> Str ! Net.Listen
    fn read_all(self) -> Str ! Net.Listen
    fn read_bytes(self, n: Int) -> Result[Bytes, NetError] ! Net.Listen
    fn write(self, data: Str) ! Net.Listen
    fn write_bytes(self, data: Bytes) -> Result[(), NetError] ! Net.Listen
    fn set_timeout(self, ms: Int) ! Net.Listen
    fn close(self) ! Net.Listen
}

pub trait TcpStreamOps {
    fn read(self, n: Int) -> Str ! Net.Connect
    fn read_all(self) -> Str ! Net.Connect
    fn read_bytes(self, n: Int) -> Result[Bytes, NetError] ! Net.Connect
    fn write(self, data: Str) ! Net.Connect
    fn write_bytes(self, data: Bytes) -> Result[(), NetError] ! Net.Connect
    fn set_timeout(self, ms: Int) ! Net.Connect
    fn close(self) ! Net.Connect
}
```

| Type | Made by | Method | Row |
|---|---|---|---|
| `TcpListener` | `tcp_listen` | `accept`, `close` | `Net.Listen` |
| `TcpConn` | `TcpListener.accept` | `read`, `read_all`, `read_bytes`, `write`, `write_bytes`, `set_timeout`, `close` | `Net.Listen` |
| `TcpStream` | `tcp_connect` | `read`, `read_all`, `read_bytes`, `write`, `write_bytes`, `set_timeout`, `close` | `Net.Connect` |

- This rule fixes the names of the methods and the rows. It does not fix their result types. A result type that differs from the lines above does not change a row.
- No type in this section has a method `fd`. No function in `std.net` takes a socket as an `Int`, or gives one back. The type `TcpSocket` does not exist: a program that names it gets E0507, and the help names `TcpStream` for a client and `TcpConn` for a server.
- A handler does not intercept a TCP method or function. They are second-tier (§4.4 rule 2, §4.10).

A client that uses `tcp_connect` needs `Net.Connect` alone. Its row has no `Net.Listen`:

```blink
import std.net.{tcp_connect}

fn go() -> Bool ! Net.Connect {
    match tcp_connect("localhost", 1) {
        Ok(_) => true
        Err(_) => false
    }
}
```

If the row is missing (here, `fn go() -> Bool {`), the call fails as any call to a function with an effect fails:

```
error[UndeclaredEffect]: `tcp_connect` requires effect `Net.Connect`, which `go` does not declare
 --> client.bl:4:11
  |
4 |     match tcp_connect("localhost", 1) {
  |           ^^^^^^^^^^^ requires `Net.Connect`
  |
  = help: add `! Net.Connect` to the signature of `go`
```

A server gets a `TcpConn` from `accept`, with `Net.Listen`:

```blink
import std.net.{NetError, tcp_listen}

fn serve_once(port: Int) -> Result[(), NetError] ! Net.Listen {
    let listener = tcp_listen("127.0.0.1", port)?
    let conn = listener.accept()?     // a TcpConn
    let request = conn.read(1024)
    conn.write("echo: {request}")
    conn.close()
    listener.close()
    Ok(())
}
```

When a `TcpConn` is given where a `TcpStream` is expected, or the other way, the type-mismatch error names the other type and the function that makes it:

```blink
import std.net.{TcpStream, tcp_listen}

fn send_hello(s: TcpStream) ! Net.Connect {
    s.write("hello")
}

fn relay(port: Int) ! Net.Listen {
    let listener = tcp_listen("127.0.0.1", port).unwrap()
    let conn = listener.accept().unwrap()
    send_hello(conn)
}
```

```
error[TypeError]: mismatched types
 --> relay.bl:11:16
   |
11 |     send_hello(conn)
   |                ^^^^ expected `TcpStream`, found `TcpConn`
   |
   = note: `TcpStream` is made by `tcp_connect`; `TcpConn` is made by `TcpListener.accept`
```

##### TLS stream sockets

A `TlsStream` is a client stream that encrypts its data with TLS and checks the identity of the server. It has the second-tier shape of `TcpStream` and one maker row, `Net.Connect` (see *Rows of socket methods* above). A handler does not intercept a TLS method or function (§4.4 rule 2, §4.10).

```
pub fn tls_connect(host: Str, port: Int, *, server_name: Option[Str] = None, opts: TlsOptions = TlsOptions {}) -> Result[TlsStream, NetError] ! Net.Connect
pub fn tls_upgrade(tcp: TcpStream, host: Str, *, opts: TlsOptions = TlsOptions {}) -> Result[TlsStream, NetError] ! Net.Connect
```

```blink fragment
pub type TlsOptions {
    verify: TlsVerify = TlsVerify.Full
    roots: Option[TlsRoots] = None
    identity: Option[ClientIdentity] = None
    alpn: List[Str] = []
    timeout_ms: Int = 30000
}

pub type TlsVerify {
    Full
    ChainOnly
    Insecure
}

pub trait TlsStreamOps {
    fn read(self, n: Int) -> Str ! Net.Connect
    fn read_bytes(self, n: Int) -> Result[Bytes, NetError] ! Net.Connect
    fn write(self, data: Str) ! Net.Connect
    fn write_bytes(self, data: Bytes) -> Result[(), NetError] ! Net.Connect
    fn set_timeout(self, ms: Int) ! Net.Connect
    fn close(self) ! Net.Connect
    fn alpn(self) -> Option[Str] ! Net.Connect
}
```

| Type | Made by | Method | Row |
|---|---|---|---|
| `TlsStream` | `tls_connect`, `tls_upgrade` | `read`, `read_bytes`, `write`, `write_bytes`, `set_timeout`, `close`, `alpn` | `Net.Connect` |
| `TlsRoots` | `TlsRoots.from_pem(pem: Bytes) -> Result[TlsRoots, NetError]` | none | none |
| `ClientIdentity` | `ClientIdentity.from_pem(cert_pem: Bytes, key_pem: Bytes) -> Result[ClientIdentity, NetError]` | none | none |

- The methods of `TlsStream` that `TcpStream` also has do the same work, with TLS between the program and the socket. `read` and `write` report no error, as on `TcpStream`. A program that must see each error uses `read_bytes` and `write_bytes`.
- `TlsStream` has no `read_all` (see *No `read_all`* below) and no `is_closed`. `wait_any` does not take a `TlsStream` (*Wait on several handles*).
- `alpn()` gives the protocol that the server agreed to (see *ALPN* below), or `None`.
- `from_pem` reads only the bytes it gets, so it has no row.
- The library supports TLS 1.2 and TLS 1.3, and never an older version. No option changes this.
- TLS needs random numbers. The library reads them from the operating system, not from `Rand` (§4.4.7). The row stays `Net.Connect` alone, and a `Rand` handler has no effect on them.
- v1 has no TLS server. `std.net` has no TLS listener, and the name `TlsConn` is kept for the server-side stream of a later version. A server that must serve TLS puts a TLS proxy in front of a `TcpListener`.

The usual call needs a host and a port only. The defaults check the certificate chain against the system trust store, check that the certificate names the host, and use TLS 1.2 or later:

```blink
import std.net.{NetError, tls_connect}

fn fetch_page(host: Str) -> Result[Bytes, NetError] ! Net.Connect {
    let s = tls_connect(host, 443)?
    s.write("GET / HTTP/1.1\r\nHost: {host}\r\nConnection: close\r\n\r\n")
    let page = s.read_bytes(65536)?
    s.close()
    Ok(page)
}
```

###### The server name

The server name is the name that the client sends to the server (SNI) and the name that the certificate must hold. `tls_connect` uses `host` as the server name. When `host` is an IP address, the client sends no SNI, and the certificate must hold that address as an IP entry.

| Call | Connects to | SNI sent | Certificate must name |
|---|---|---|---|
| `tls_connect("api.example.com", 443)` | `api.example.com` | `api.example.com` | `api.example.com` |
| `tls_connect("10.0.0.7", 443)` | `10.0.0.7` | none | IP `10.0.0.7` |
| `tls_connect("10.0.0.7", 443, server_name: Some("api.example.com"))` | `10.0.0.7` | `api.example.com` | `api.example.com` |
| `tls_connect("10.0.0.7", 443, server_name: Some(""))` | nothing | none | none: the result is `Err(NetError.InvalidAddr(""))` |

- `server_name: Some(name)` replaces `host` as the server name. The client uses `host` only to connect. When `name` is an IP address, the IP rule above applies to `name`.
- `server_name: Some("")` gives `Err(NetError.InvalidAddr(""))` before the client connects.
- `server_name` is a parameter of `tls_connect`, not a field of `TlsOptions`, because the name belongs to one connection and one `TlsOptions` value often serves many hosts.
- The `host` argument of `tls_upgrade` is the server name, and it is required, so `tls_upgrade` has no `server_name` parameter. A call that gives one gets E0511, and the help names the `host` argument:

```blink
import std.net.{NetError, TcpStream, TlsStream, tls_upgrade}

fn secure(tcp: TcpStream) -> Result[TlsStream, NetError] ! Net.Connect {
    tls_upgrade(tcp, "db.internal", server_name: Some("db.example.com"))   // error[InvalidKeywordArg]
}
```

```
error[InvalidKeywordArg]: `tls_upgrade` has no keyword parameter `server_name`
 --> upgrade.bl:4:37
  |
4 |     tls_upgrade(tcp, "db.internal", server_name: Some("db.example.com"))
  |                                     ^^^^^^^^^^^ no such parameter
  |
  = help: the second argument of `tls_upgrade` is the server name: `tls_upgrade(tcp, "db.example.com")`
```

###### Verification

`TlsVerify` picks what the client checks in the certificate of the server:

| `verify` | Chain to a trust root, and dates | Server name |
|---|---|---|
| `TlsVerify.Full` (default) | checked | checked |
| `TlsVerify.ChainOnly` | checked | not checked |
| `TlsVerify.Insecure` | not checked | not checked |

- Under `ChainOnly` and `Insecure` the client still sends the server name as SNI. It does not check that the certificate holds the name.
- `Insecure` gives no compiler warning. `blink audit` lists each use of `TlsVerify.Insecure`, in the program and in its dependencies. §9.1 (*`blink audit` — Uses of `TlsVerify.Insecure`*) says what a use is and shows the output.
- `verify` takes a `TlsVerify`, not a `Bool`. A `Bool` gets E0300, and the help names the variants:

```blink
import std.net.{TlsOptions}

const DEV_TLS = TlsOptions { verify: false }   // error[TypeError]
```

```
error[TypeError]: mismatched types
 --> dev.bl:3:38
  |
3 | const DEV_TLS = TlsOptions { verify: false }
  |                                      ^^^^^ expected `TlsVerify`, found `Bool`
  |
  = help: `verify` takes `TlsVerify.Full`, `TlsVerify.ChainOnly` or `TlsVerify.Insecure`
```

###### Trust roots

When `roots` is `None`, the client trusts the system trust store. It looks for the store when the program runs, in this order: the file that `SSL_CERT_FILE` names, the directory that `SSL_CERT_DIR` names, then the usual paths of the operating system. Reading the store needs no `FS.Read` row. A certificate in the store that the client cannot read is skipped. The library has no store of its own to fall back on.

When the client finds no store, the connection fails with `Err(NetError.TlsError(TlsFailure.NoTrustRoots, msg))` before the handshake. The message names the paths it tried and the fixes. It never suggests `TlsVerify.Insecure`:

```
no TLS trust store found: tried $SSL_CERT_FILE (not set), $SSL_CERT_DIR (not set),
/etc/ssl/certs/ca-certificates.crt, /etc/pki/tls/certs/ca-bundle.crt, /etc/ssl/cert.pem
fix: install the CA certificates (`apk add ca-certificates` or `apt-get install ca-certificates`),
set SSL_CERT_FILE to a PEM bundle, or give trust roots with `TlsOptions { roots: Some(...) }`
```

`roots: Some(r)` replaces the system store. The client then trusts the certificates in `r` and no others.

`TlsRoots.from_pem(pem)` reads each `CERTIFICATE` block in `pem`:

- Text outside the blocks, and blocks with a different label, are skipped.
- One block that it cannot read fails the whole call.
- When `pem` holds no certificate, the call fails.
- It does not check the dates of a certificate. The handshake checks them.
- Each failure is `Err(NetError.InvalidCredential(msg))`. The message names the problem and the fix. For DER input it gives the command that converts it: `openssl x509 -inform der -in ca.der -out ca.pem`.

`ClientIdentity.from_pem(cert_pem, key_pem)` reads a client certificate chain and its private key, under the same rules. When the key does not match the certificate, the message says "key does not match the certificate" and names the subject of the certificate. A client that gives `identity: Some(id)` sends the certificate when the server asks for one.

`from_pem` takes `Bytes`. A `Str` gets E0300, and the help says to pass the PEM text as `Bytes.from_str(text)`.

Loading a certificate file can fail in two ways: the file read gives an `FsError`, and `from_pem` gives a `NetError`. Each has its own arm. `InvalidCredential` comes only from `from_pem`, so it has an arm apart from the connection errors:

```blink pending
import std.fs.{FsError}
import std.net.{NetError, TlsOptions, TlsRoots, TlsStream, tls_connect}

type DbError {
    CaFile(FsError)
    BadCa(Str)
    Connect(NetError)
}

fn connect_db(ca_path: Str) -> Result[TlsStream, DbError] ! Net.Connect, FS.Read {
    let text = fs.read(ca_path).map_err(fn(e) { DbError.CaFile(e) })?
    let roots = match TlsRoots.from_pem(Bytes.from_str(text)) {
        Ok(r) => r
        Err(NetError.InvalidCredential(msg)) => return Err(DbError.BadCa(msg))
        Err(e) => return Err(DbError.Connect(e))
    }
    tls_connect("db.example.com", 5432, opts: TlsOptions { roots: Some(roots) })
        .map_err(fn(e) { DbError.Connect(e) })
}
```

###### ALPN

`alpn` lists the application protocols that the client offers, in order of preference. After the handshake, `alpn()` gives the protocol that the server picked, or `None` when the list is empty or the server picked none. A server that accepts none of the offered protocols can end the handshake; that failure is `Handshake`.

```blink pending
import std.net.{NetError, TlsOptions, tls_connect}

fn proto(host: Str) -> Result[Str, NetError] ! Net.Connect {
    let s = tls_connect(host, 443, opts: TlsOptions { alpn: ["h2", "http/1.1"] })?
    let p = s.alpn().unwrap_or("http/1.1")
    s.close()
    Ok(p)
}
```

###### Timeouts

`timeout_ms` bounds the steps that open the stream, and `set_timeout` bounds each read and write after it opens.

- On `tls_connect`, one deadline covers the TCP connect and the handshake.
- On `tls_upgrade`, the deadline covers the handshake only.
- The deadline does not cover the DNS lookup.
- When the deadline passes, the result is `Err(NetError.Timeout(msg))`, and the message names the step that stalled: `TLS handshake with db.example.com:5432 did not finish in 30000 ms`.
- `tls_upgrade` keeps the `set_timeout` value of the `TcpStream` for the new `TlsStream`.

###### Upgrade an open TCP stream

`tls_upgrade(tcp, host)` runs the handshake on a `TcpStream` that is already open. Protocols such as SMTP STARTTLS and the PostgreSQL `SSLRequest` send plain text first and then start TLS on the same connection.

After the call, the `TcpStream` is used up, whether the call succeeds or fails. Each method on it then panics with a message that names the upgrade site, except `close`, which does nothing. When the upgrade fails, the call closes the TCP connection.

```blink
import std.net.{NetError, TlsStream, tcp_connect, tls_upgrade}

fn pg_connect(host: Str) -> Result[TlsStream, NetError] ! Net.Connect {
    let tcp = tcp_connect(host, 5432)?
    tcp.write_bytes(Bytes.from_list([0, 0, 0, 8, 4, 210, 22, 47]))?   // SSLRequest
    let reply = tcp.read_bytes(1)?
    if reply != Bytes.from_str("S") {
        tcp.close()
        return Err(NetError.ProtocolError("server refused TLS"))
    }
    let tls = tls_upgrade(tcp, host)?
    tcp.close()          // does nothing
    Ok(tls)
}
```

A call such as `tcp.write("SELECT 1")` after line 11 panics:

```
panic: TcpStream was upgraded to TLS at pg.bl:11:15; use the TlsStream
```

###### TLS failure kinds

A TLS failure is `NetError.TlsError(kind, msg)`. The kinds split by phase. The handshake is complete when `tls_connect` or `tls_upgrade` returns `Ok`. Each TLS failure that those two functions return has one of the first five kinds. Each TLS failure that a method of `TlsStream` returns is `Protocol` or `Truncated`.

| `TlsFailure` | Phase | Cause |
|---|---|---|
| `NoTrustRoots` | before the handshake | `roots` is `None` and the client found no system store |
| `Untrusted` | handshake | the chain does not lead to a trust root (a self-signed or unknown CA) |
| `Expired` | handshake | a certificate in the chain is past its end date, or before its start date |
| `NameMismatch` | handshake | under `Full`, the certificate does not hold the server name |
| `Handshake` | handshake | any other failure before the handshake is complete: no shared version or cipher, an alert from the server, a client certificate that the server refuses, no shared ALPN protocol |
| `Protocol` | after the handshake | a bad record, a failed integrity check, a message out of order, or a failed renegotiation or TLS 1.3 post-handshake message (a session ticket, a key update) |
| `Truncated` | after the handshake | the connection ended with no TLS close message |

- A socket failure keeps its own `NetError` variant (`ConnectionRefused`, `DnsFailure`, `Timeout`, `Os`), not `TlsError`.
- A fault inside the TLS library itself is a bug, not a network failure, and it panics.
- `read_bytes` on a stream that the peer cut with no TLS close message gives `Err(NetError.TlsError(TlsFailure.Truncated, msg))`. After a TLS close message, `read_bytes` gives `Ok` with no bytes, as at the end of a `TcpStream`. The bytes that came before the cut are in the results of the earlier calls.

The message names what the client checked. A `NameMismatch` message gives the server name and the names in the certificate; when the host is an IP address, the help names `server_name:`:

```
TLS certificate does not name 10.0.0.7: it names api.example.com, www.example.com
help: to connect to an address and check a host name, use `tls_connect("10.0.0.7", 443, server_name: Some("api.example.com"))`
```

A `Handshake` message for a version failure gives the versions that each side offered:

```
TLS handshake with legacy.example.com:443 failed: the server offers TLS 1.0 and TLS 1.1; this client needs TLS 1.2 or TLS 1.3
```

###### No `read_all`

`TlsStream` has no `read_all`. Many HTTPS servers end the connection with no TLS close message, so a `read_all` that gives a `Str` cannot tell a full body from a cut one. A call gets E0505, and the help shows the `read_bytes` loop:

```blink
import std.net.{NetError, TlsStream}

fn body(s: TlsStream) -> Str ! Net.Connect {
    s.read_all()   // error[UnresolvedMethod]
}
```

```
error[UnresolvedMethod]: no method `read_all` on `TlsStream`
 --> body.bl:4:7
  |
4 |     s.read_all()
  |       ^^^^^^^^ no such method
  |
  = help: read until `read_bytes` gives no bytes:
          let mut all = Bytes.new()
          loop {
              let chunk = s.read_bytes(65536)?
              if chunk.len() == 0 { break }
              all = all.concat(chunk)
          }
```

###### One stream type for plain and TLS

`TcpStream` and `TlsStream` share no trait. A program that takes either kind of stream wraps them in its own enum:

```blink
import std.net.{NetError, TcpStream, TlsStream, tcp_connect, tls_connect}

type Conn {
    Plain(TcpStream)
    Tls(TlsStream)
}

fn open(host: Str, port: Int, tls: Bool) -> Result[Conn, NetError] ! Net.Connect {
    if tls {
        Ok(Conn.Tls(tls_connect(host, port)?))
    } else {
        Ok(Conn.Plain(tcp_connect(host, port)?))
    }
}

fn send(c: Conn, data: Bytes) -> Result[(), NetError] ! Net.Connect {
    match c {
        Conn.Plain(s) => s.write_bytes(data)
        Conn.Tls(s) => s.write_bytes(data)
    }
}
```

#### 4.4.7 Rand Operations

The `Rand` effect gives random values. It is a leaf effect with three operations:

```blink
@handle_all
effect Rand {
    /// A uniform random integer in the closed interval [lo, hi]. The caller makes sure lo <= hi.
    fn int(lo: Int, hi: Int) -> Int

    /// A uniform random float in the half-open interval [0.0, 1.0).
    fn float() -> Float

    /// n uniform random bytes. The caller makes sure n >= 0. The result has length n.
    fn bytes(n: Int) -> Bytes
}
```

**Handler operations are monomorphic.** As with `IO` (§4.4), the surface that a program calls is a stdlib wrapper, not the effect operation. Each wrapper does exactly one operation call:

| Wrapper on the `rand` handle | Operation it calls | Argument rule |
|---|---|---|
| `rand.int(r: Range[Int]) -> Int` | `int(lo, hi)` | `a..b` gives `int(a, b - 1)`; `a..=b` gives `int(a, b)`. An empty range panics |
| `rand.float() -> Float` | `float()` | None |
| `rand.bytes(n: Int) -> Bytes` | `bytes(n)` | `n < 0` panics |

```blink
fn roll() -> Int ! Rand {
    rand.int(1..=6)
}

fn token() -> Bytes ! Rand {
    rand.bytes(32)
}
```

A bound of the range is any expression (§2.19 *Range Operands*), so a variable start is legal. The bounds evaluate once, the start first, before `rand.int` runs (§2.22):

```blink
fn pick(lo: Int, hi: Int) -> Int ! Rand {
    rand.int(lo..hi)           // panics when lo >= hi: the range is empty
}
```

User code calls only the wrappers. `rand.int(lo, hi)` with two `Int` arguments does not compile. The two-`Int` form is the operation that a `handler Rand { ... }` implements, and that a handler calls as `default.int(lo, hi)` (§4.7.1).

```blink
fn always_low() -> Handler[Rand ! Rand] {
    handler Rand {
        fn int(lo: Int, hi: Int) -> Int { lo }
        fn float() -> Float { default.float() }
        fn bytes(n: Int) -> Bytes { default.bytes(n) }
    }
}
```

Under `with always_low() { ... }`, `rand.int(1..=6)` returns 1. `float` and `bytes` forward on purpose to the enclosing handler. `Rand` is marked `@handle_all`, so a handler that omits them gets the warning `PartialHandler` (§4.7.1).

**Empty range.** `rand.int` panics when its range holds no value: `5..5`, `5..2`, or `5..=4`. The panic message names `rand.int` and the range, for example `rand.int: empty range 5..5`. A range with literal ends gets no compile-time check here; it panics at run time like a computed range.

**Uniformity.** Every handler must give exactly uniform results. `int(lo, hi)` gives each value in `[lo, hi]` with the same probability, with no modulo bias. `float()` gives a uniform value in `[0.0, 1.0)`. `bytes(n)` gives `n` independent uniform bytes. This is an obligation on each handler, the default handler and user handlers alike. The spec names no algorithm.

**The wrapper checks each result.** A user handler can return a value that breaks the operation contract. Each wrapper checks the result of every call, in every build mode:

- `int(lo, hi)`: the result is in `[lo, hi]`.
- `float()`: the result is in `[0.0, 1.0)`.
- `bytes(n)`: the result length is `n`.

A failed check panics with `Rand handler contract violated`, then the operation, its arguments and the value it returned, for example `Rand handler contract violated: int(0, 4) returned 9`. Code that uses a result, such as an index into a list, can trust it.

**The default handler.** The stdlib default handler is a cryptographically secure generator. It has these properties:

- Its output cannot be predicted from earlier output.
- It is seeded from operating-system entropy.
- No two threads share a stream.
- After a process fork, the child does not repeat the stream of the parent.

The spec names no algorithm. The default handler is suitable for secret material such as keys and tokens. An installed `with` handler replaces it, so code that makes secrets must not run under a handler it does not trust. No handler replaces `crypto.random_bytes` (§4.4.12), so std makes its keys and salts with it, not with `Rand`.

**Seeding is a handler concern.** `Rand` has no seed, reseed or fork operation. To get a deterministic stream, install a handler, for example `with mock_rand(seed).as_handler() { ... }` in a test (§8.10.4). The stdlib has no production seeded handler.

**Helpers in `std.random`.** Generic helpers are free functions in `std.random`, not methods on the handle:

```blink pending
pub fn shuffle[T](xs: List[T]) -> List[T] ! Rand, Arena
pub fn choice[T](xs: List[T]) -> Option[T] ! Rand
```

- `shuffle` returns a new list. It does a Fisher-Yates shuffle with exactly `xs.len() - 1` calls to `rand.int` (none for an empty list). `xs` does not change.
- `choice` returns `None` for an empty list and makes no draw. Otherwise it returns one element from one call to `rand.int`.

```blink
import std.random.{shuffle, choice}

fn deal(deck: List[Card]) -> List[Card] ! Rand {
    shuffle(deck)
}

fn pick_server(servers: List[Str]) -> Option[Str] ! Rand {
    choice(servers)
}
```

**`rand.<name>` always means the handle.** `rand` is the built-in handle (§3c.4 *The names of the built-in handles*), in every function, with a row or without one, so `rand.shuffle(xs)` does not find the free function. It is `UnresolvedMethod` (E0505). The diagnostic lists the operations of `Rand`, names both spellings (`rand` is the handle, `random` is the module) and gives the fix:

```
error[E0505]: `shuffle` is not an operation of effect `Rand`
  = note: `Rand` operations are `int`, `float`, `bytes`
  = help: `shuffle` is a function in module `std.random`; `rand` is the handle of `Rand` and `random` is the module
  = fix: add `import std.random` and call `random.shuffle(deck)`
```

The fix uses the qualified call. It does not mean that the qualified call is the one right style. Both forms are valid code: the example above imports `shuffle` and `choice` by name, and `import std.random` with `random.shuffle(deck)` does the same job. The fix prints the qualified call because it needs only one name to be free in the file, `random`. The selective form needs `shuffle` and `random`, because a selective import binds its qualifier too (§10.1 *Qualified Access*).

**The fix for a module function called through a handle.** The rule below is not special to `shuffle`. It holds for `choice`, for every function that `std.random` adds later, and for each E0505 whose help says that a name is a function in a module. A fix is machine-applicable (§8.6) only if, after the edit:

1. the callee resolves at the call site to the function of the module (`std.random.shuffle`), and
2. the edit adds no new diagnostic: no `AmbiguousImport` (E1005), no `DuplicateSymbol` (E1012), and no new warning. A warning that the file had before the edit is not new.

The fix is the first of these four candidates, in this order, that meets both conditions. The list is fixed: candidate 3 is the one fallback after candidate 2, and no other candidate exists.

1. **Reuse a binding that exists.** If the bare name `shuffle` already resolves to `std.random.shuffle` at the call, the fix is `shuffle(deck)`, with no import edit. Otherwise, if the file already imports `std.random` (whole, with a list, or with `as r`) and its qualifier resolves at the call, the fix is a call through that qualifier, `random.shuffle(deck)` or `r.shuffle(deck)`, with no import edit. A file that has `import std.random.{shuffle}` gets no rewrite to the qualified form. A qualifier that a local binding or a reserved handle hides at the call does not resolve at the call, so this candidate fails then.
2. **Qualified call.** Add `import std.random` and call `random.shuffle(deck)`.
3. **Selective import.** Add `import std.random.{shuffle}` and call `shuffle(deck)`. The new line goes after every import of `std.random` that the file already has, and the edit changes no existing import line. A whole-module import that comes after a selective import of the same module gets W0602 (§10.5 *Imported Names*), so a new line above it would add a warning and fail condition 2.
4. **No fix.** No candidate meets both conditions. There is no `fix:` line. The help shows an alias import (see below). The alias import is a new line. It does not rename an import that the file has, because other functions in the file can use the existing qualifier as the module.

A selective import binds `random` as well as `shuffle`. So a `random` that the file binds at module level to something other than `std.random` (a function, a `let`, a type, or the qualifier of an import of another module) makes candidates 2 and 3 fail. A qualifier that the file already binds to `std.random` does not make candidate 3 fail: a qualifier bound again to the same module gets no diagnostic (§10.5 *Imported Names*).

Only a binding that hides the qualifier at the call lets candidate 3 meet the conditions. Two kinds of binding do this, and the rule is the same for both:

- a local binding named like the qualifier, which hides it for its scope (§10.1 *Qualified Access*) and gets no warning;
- a reserved handle of the same spelling (§3c.4 *Effect Handle Operations*): a built-in handle in every function, and the handle of a user effect where the effect is available (§4.4 *The effects available at a site*). This happens when the handle and the module have one name, as `log` for the effect `Audit.Log` and the module `util.log`, or `fs` for `FS` and a module `fs`. The `rand` handle and the `random` qualifier differ in spelling, so `rand` never hides `random`.

If the call with the new callee would not type-check (for example, it has the wrong number of arguments), the fix is help only, whatever candidate was found. When the help says why no fix exists, it names the binding that blocks the fix and its position (`` `random` is the local at 3:9 ``). The tool never makes up an alias name, because the name is the choice of the author. The help in candidate 4 shows an alias import with a concrete example name that is not bound in the file, `rng` when it is free (`import std.random as rng`), and the call that uses it (`rng.shuffle(deck)`).

The cases below show the `help` and `fix` lines. The `error` line and the `note` line are the same as in the first diagnostic above.

Nothing is bound. Candidate 2:

```blink
fn deal(deck: List[Card]) -> List[Card] ! Rand {
    rand.shuffle(deck)
}
```

```
  = help: `shuffle` is a function in module `std.random`; `rand` is the handle of `Rand` and `random` is the module
  = fix: add `import std.random` and call `random.shuffle(deck)`
```

The name `shuffle` is bound as a function of the file, as a local, or by another import. Candidate 2 still passes, because `import std.random` binds `random` only. The fix is the same text in all three cases, and it adds no E1005 or E1012:

```blink
fn shuffle(xs: List[Int]) -> List[Int] { xs }

fn deal(deck: List[Card]) -> List[Card] ! Rand {
    rand.shuffle(deck)
}
```

```blink
fn deal(deck: List[Card]) -> List[Card] ! Rand {
    let shuffle = 3
    rand.shuffle(deck)
}
```

```blink
import cards.{shuffle}

fn deal(deck: List[Card]) -> List[Card] ! Rand {
    rand.shuffle(deck)
}
```

```
  = help: `shuffle` is a function in module `std.random`; `rand` is the handle of `Rand` and `random` is the module
  = fix: add `import std.random` and call `random.shuffle(deck)`
```

A local named `random` hides the qualifier at the call, and `shuffle` is free. Candidate 2 fails, because `random.shuffle` would be a method call on the `Int`. Candidate 3 passes. The new import binds `random` at module level, and the local hides it for its scope with no warning:

```blink
fn deal(deck: List[Card]) -> List[Card] ! Rand {
    let random = 7
    rand.shuffle(deck)
}
```

```
  = help: `shuffle` is a function in module `std.random`; `rand` is the handle of `Rand` and `random` is the module. `random` is the local at 2:9, so `random.shuffle` is not available here
  = fix: add `import std.random.{shuffle}` and call `shuffle(deck)`
```

A name that the file binds at module level is `random`. Candidates 2 and 3 both fail, because each adds an import that binds `random` (E1005 here; E1012 when the file declares `fn random`). There is no `fix:` line. This holds whether `shuffle` is free or bound:

```blink
import game.random

fn deal(deck: List[Card]) -> List[Card] ! Rand {
    rand.shuffle(deck)
}
```

```
error[E0505]: `shuffle` is not an operation of effect `Rand`
  = note: `Rand` operations are `int`, `float`, `bytes`
  = help: `shuffle` is a function in module `std.random`; `rand` is the handle of `Rand` and `random` is the module. `random` is the import at 1:8, so `import std.random` would bind it twice
  = help: import it under another name and call through that name: `import std.random as rng`, then `rng.shuffle(deck)`
```

The same two `help` lines appear when a local `random` and a local `shuffle` are both in scope at the call: candidate 2 fails on `random`, and candidate 3 fails on `shuffle`. The first help line gives the position of each blocking binding.

**A reserved handle hides the qualifier.** The rule above holds with no exception when the handle and the module qualifier have one spelling. The effect `Audit.Log` has the handle `log`, and the file can import the module `util.log`, whose qualifier is `log`. In a function that declares `! Audit.Log`, the handle hides the qualifier (§3c.4 *Effect Handle Operations*), so `log.format("x")` is a call on the handle. The walk gives the same answer as for a local `random`:

```blink
import util.log

effect Audit {
    effect Log {
        fn record(msg: Str)
    }
}

fn f() -> Str ! Audit.Log {
    log.format("x")
}
```

```
error[E0505]: `format` is not an operation of effect `Audit.Log`
  = note: `Audit.Log` operations are `record`
  = help: `format` is a function in module `util.log`; `log` is the handle of `Audit.Log` here (from `! Audit.Log` at 9:17), and the handle hides the module qualifier `log`
  = fix: add `import util.log.{format}` and call `format("x")`
```

Candidate 1 fails, because the handle hides `log` at the call. Candidate 2 fails condition 1, because `log.format` is still a call on the handle. Candidate 3 passes. The name `format` is free, and the new import binds `log` to `util.log` again, which gives no E1005 and no W0602 (§10.5 *Imported Names*). The new line goes after the line `import util.log`. The rule is the same for each module function that a handle of the same spelling hides.

When the handle and the qualifier have one spelling, the help says that the handle hides the qualifier. For the handle of a user effect, it gives the position of the effect in the `!` row. It does not say "`log` is the handle" and "`log` is the module" in one sentence, because that reads as a contradiction. When the two spellings differ (`rand` and `random`), the help names both, as in the cases above.

After the fix, the file is this one. The edit adds no diagnostic:

```blink
import util.log
import util.log.{format}

effect Audit {
    effect Log {
        fn record(msg: Str)
    }
}

fn f() -> Str ! Audit.Log {
    format("x")
}
```

The call that the fix moved was the only use of `import util.log`. So that import was unused before the fix, and it keeps its W0602 after the fix. The fix does not add this warning, and a warning that the file had before the edit is not new. The W0602 has a `note:` that says the handle hides the qualifier (§10.6 *Diagnostics that involve a shadowing name*). Its fix, to delete the line, is machine-applicable (§10.5 *Unused Imports*) and does not change what the file means. When another use of `log` as the module remains, in a function that does not declare `Audit.Log`, the import is used and the file has no warning:

```blink
fn g() -> Str {
    log.parse("y")      // the module call: `g` does not declare `Audit.Log`
}
```

A real operation of the handle in the same body is not touched. Only the call that fails gets the fix, and `log.record` stays a call on the handle:

```blink
fn h() -> Str ! Audit.Log {
    log.record("y")
    log.format("x")      // E0505, with the same help and the same fix
}
```

After the fix, the body has `log.record("y")` and `format("x")`.

The file has `pub import util.log`. The fix does not change that line, because a `pub import` that gained a list would also re-export `format`, and the fix for such an edit is a suggestion only (§10.5 *Imported and Declared Names*). It adds a private line after it. The public API of the file does not change, and a `pub import` never gets W0602:

```blink
pub import util.log
```

```
  = fix: add `import util.log.{format}` and call `format("x")`
```

```blink
pub import util.log
import util.log.{format}

fn f() -> Str ! Audit.Log {
    format("x")
}
```

The name `format` is already bound: by a `fn format` in the file, by `import other.{format}`, or by a local `format`. Candidate 3 fails (E1012, E1005, or a callee that resolves to the local). Candidate 4 applies. There is no `fix:` line. The help names the binding that blocks the fix and its position, and shows the alias import on a new line. The name `logging` is an example of a name that the file does not bind. The author chooses the real name:

```blink
import util.log

effect Audit {
    effect Log {
        fn record(msg: Str)
    }
}

fn format(s: Str) -> Str { s }

fn f() -> Str ! Audit.Log {
    log.format("x")
}
```

```
error[E0505]: `format` is not an operation of effect `Audit.Log`
  = note: `Audit.Log` operations are `record`
  = help: `format` is a function in module `util.log`; `log` is the handle of `Audit.Log` here (from `! Audit.Log` at 11:17), and the handle hides the module qualifier `log`. `format` is the function at 9:4, so `import util.log.{format}` would bind it twice
  = help: import the module again under another name and call through that name: `import util.log as logging`, then `logging.format("x")`
```

With the alias line, the file has `import util.log` and `import util.log as logging`. This is legal and gets no warning from the pair (§10.5 *Imported Names*). Other functions keep `log.x` as the module call.

The file already imports `std.random`. Candidate 1 gives a fix with no import edit. The qualifier is `random` for a whole import and for an import with a list, and it is the alias for an import with `as`:

```blink
import std.random

fn deal(deck: List[Card]) -> List[Card] ! Rand {
    rand.shuffle(deck)
}
```

```
  = fix: call `random.shuffle(deck)`
```

```blink
import std.random.{shuffle}

fn deal(deck: List[Card]) -> List[Card] ! Rand {
    rand.shuffle(deck)
}
```

```
  = fix: call `shuffle(deck)`
```

```blink
import std.random as r

fn deal(deck: List[Card]) -> List[Card] ! Rand {
    rand.shuffle(deck)
}
```

```
  = fix: call `r.shuffle(deck)`
```

The call has the wrong number of arguments. The rewritten call would not type-check, so there is no `fix:` line:

```blink
fn deal(deck: List[Card]) -> List[Card] ! Rand {
    rand.shuffle(deck, 3)
}
```

```
error[E0505]: `shuffle` is not an operation of effect `Rand`
  = note: `Rand` operations are `int`, `float`, `bytes`
  = help: `shuffle` is a function in module `std.random`; `rand` is the handle of `Rand` and `random` is the module
  = help: `random.shuffle` takes 1 argument, found 2
```

**Python-style integer calls.** `rand.int(0, 10)` and `rand.int(10)` do not compile. Each diagnostic gives the fix as a range:

```
error: `rand.int` takes 1 argument (a Range), found 2
  = fix: rand.int(0..10)
  = note: use `0..=10` to include 10 (Python's randint includes the upper bound)
```

```
error[TypeError]: mismatched types
  = note: expected `Range[Int]`, found `Int`
  = fix: rand.int(0..10)
```

**A built-in handle hides a module in every function.** Here `src/fs.bl` declares `pub fn read(x: Int) -> Int` and `pub fn tidy(x: Int) -> Int`. No function of the file has a row, and `fs` is still the handle of `FS` (§3c.4 *The names of the built-in handles*). The help says "built-in handle" and gives no row position, because no row makes the name a handle:

```blink fragment
import fs

fn two() -> Int { fs.tidy(1) }       // error[E0505]: `FS` has no operation `tidy`
fn one() -> Int { fs.read(1) }       // error[E0300] at `1`: the operation `fs.read` expects a `Str`
```

```
error[E0505]: `tidy` is not an operation of effect `FS`
  = help: `tidy` is a function in module `fs`; `fs` is the built-in handle of `FS` in every function, and the handle hides the module qualifier `fs`
  = fix: add `import fs.{tidy}` and call `tidy(1)`
```

`read` is an operation of `FS` and a function of the module, so the call `fs.read(1)` is a call of the operation with a wrong argument. An error at a call through a built-in handle, whatever its code, has the note and the help below when the hidden module has a function with the name of the operation. The help is not a fix, because the tool does not choose the alias. The call gets one error, at the argument, and no E0500 beside it:

```
error[E0300]: type mismatch: expected `Str`, found `Int`
  = note: `fs` is the built-in handle of `FS`; the module `fs` (import at 1:8) also has a function `read`
  = help: to call the module, import it under another name and call through that name: `import fs as files`, then `files.read(1)`
```

#### 4.4.8 Process Operations

A call through the `process` handle needs `! Process` or one of its sub-effects in the row. `Process.Spawn` runs other programs, waits for them, and replaces this program with another one. It also covers the set-up of the process tree, such as `setpgid` (§9.1 *fd-Table and Process-Control Calls — Which Row*), and the limits on a child (*Child limits* below). `Process.Signal` sends signals to child processes. `Process.Trap` takes signals that are sent to this program (*Trapping signals* below).

`ChildEnv` says which environment variables a child gets. It describes the child's environment only. The type lives in `std.process`:

```blink
@derive(Eq, Debug)
pub type ChildEnv {
    Inherit                    // this program's environment, as it is when the op runs
    Change(Map[Str, Str?])     // that environment; Some(v) sets a name to v, None removes it
    Only(Map[Str, Str])        // exactly these variables, nothing inherited
}
```

```blink
effect Process {
    effect Spawn {
        /// Run cmd with args, wait for it to exit, and return what it wrote.
        fn run(cmd: Str, args: List[Str], *, stdin: Str? = None, env: ChildEnv = ChildEnv.Inherit, cwd: Str? = None, limits: ChildLimits = ChildLimits {}) -> Result[ProcessResult, ProcessError]

        /// Start cmd with args and return at once.
        fn spawn(cmd: Str, args: List[Str], *, env: ChildEnv = ChildEnv.Inherit, cwd: Str? = None, limits: ChildLimits = ChildLimits {}) -> Result[Child, ProcessError]

        /// Wait for a child that spawn started to exit, and return what it wrote.
        fn wait(child: Child) -> Result[ProcessResult, ProcessError]

        /// Replace this program with cmd. Returns only if cmd cannot start.
        /// A call also needs Env.Exit (see below).
        fn exec(cmd: Str, args: List[Str], *, env: ChildEnv = ChildEnv.Inherit, cwd: Str? = None) -> Result[Never, ProcessError]

        /// Whether run and spawn can apply this limit on this host. Advice only.
        fn can_limit(which: LimitKind) -> Bool
    }

    effect Signal {
        /// Send signal number sig to a child that spawn started.
        fn signal(child: Child, sig: Int) -> Result[(), ProcessError]
    }
}
```

| Operation | Signature | Effect |
|---|---|---|
| `process.run` | `process.run(cmd: Str, args: List[Str], *, stdin: Str? = None, env: ChildEnv = ChildEnv.Inherit, cwd: Str? = None, limits: ChildLimits = ChildLimits {}) -> Result[ProcessResult, ProcessError]` | `Process.Spawn` |
| `process.spawn` | `process.spawn(cmd: Str, args: List[Str], *, env: ChildEnv = ChildEnv.Inherit, cwd: Str? = None, limits: ChildLimits = ChildLimits {}) -> Result[Child, ProcessError]` | `Process.Spawn` |
| `process.wait` | `process.wait(child: Child) -> Result[ProcessResult, ProcessError]` | `Process.Spawn` |
| `process.exec` | `process.exec(cmd: Str, args: List[Str], *, env: ChildEnv = ChildEnv.Inherit, cwd: Str? = None) -> Result[Never, ProcessError]` | `Process.Spawn`, `Env.Exit` |
| `process.can_limit` | `process.can_limit(which: LimitKind) -> Bool` | `Process.Spawn` |
| `process.signal` | `process.signal(child: Child, sig: Int) -> Result[(), ProcessError]` | `Process.Signal` |
| `process.trap` | `process.trap(sigs: List[Int]) -> Result[SignalTrap, ProcessError]` | `Process.Trap` |
| `signal_name` | `signal_name(n: Int) -> Str` | `Arena` (a function of `std.process`, not an op) |

**`cmd` is a program, not a command line.** `process.run("git", ["status", "--short"])` runs `git` with two arguments. No shell reads the arguments, so a space or a `$` in an argument is not special. Blink has no shell op. To run a shell command line, run the shell:

```blink
fn disk_usage(dir: Str) -> Result[Str, ProcessError] ! Process.Spawn {
    let r = process.run("sh", ["-c", "du -sh {dir}"])?
    Ok(r.out)
}
```

The shell reads `dir` here, so a `dir` from user input can inject commands. Prefer a program and an argument list.

**A non-zero exit is data.** The types live in `std.process`:

```blink pending
@derive(Debug)
pub type ProcessResult {
    out: Str          // everything the child wrote to standard output
    err_out: Str      // everything the child wrote to standard error
    end: ChildEnd     // how the child ended
}

@derive(Eq, Debug)
pub type ChildEnd {
    Exited(Int)           // the child called exit with this code
    Signaled(Int)         // a signal ended the child, and the runtime did not send it for a limit
    Limit(LimitKind)      // the runtime ended the child for this limit
}

@derive(Eq, Debug)
pub type LimitKind {
    Timeout
    Memory
    Processes
}

@derive(Debug)
pub type ChildLimits {
    timeout: Duration? = None
    grace: Duration = Duration { nanos: 2000000000 }
    memory: Int? = None
    processes: Int? = None
}

@derive(Debug)
pub type ProcessOp {
    Run
    Spawn
    Wait
    Exec
    Signal
    Trap
}

@derive(Debug)
pub type ProcessError {
    op: ProcessOp
    cmd: Str
    code: Errno
}

/// Opaque. Has no methods. Implements Eq, Hash, Clone and Debug.
pub opaque type Child

/// Make a Child in a handler. "mock" means "made by a handler", not "used only in tests".
pub fn Child.mock(id: Int) -> Child
```

`process.run` and `process.wait` return `Ok` when the child ran to the end, whatever its exit code, and when a limit ended it (*Child limits*). `Err` means that the operation itself failed: the program was not found or could not start, a limit could not be applied, the wait failed, or the signal could not be sent. One `Err` is not a start failure: `EPERM` from `run` or `wait` on a limited child means that the runtime could not enforce the limit, and the child may still be alive (*The runtime cannot signal the child*). `ProcessError` has the shape of `FsError` (§4.4.5): the operation, the command, and the `Errno`. Its `Display` follows the same convention, `op cmd: message`, for example `run gti: No such file or directory`.

**How the child ended.** `ProcessResult` has no exit-code field. It has `end`, and `end` holds exactly one of three facts:

- `Exited(c)`: the child called `exit` (or returned from `main`) with code `c`. `exit(137)` is `Exited(137)`.
- `Signaled(n)`: a signal `n` that the runtime did not send for a limit ended the child. A child that a user sent SIGKILL to is `Signaled(9)`. It is never `Exited(137)`.
- `Limit(k)`: the runtime ended the child because it reached limit `k`. The runtime knows which limit it was: it is the runtime's own timer, or the memory or process events of the child's cgroup. The runtime never guesses the limit from a signal number.

A `ChildEnd` has a `Display` that reads well in a log line: `exit 2`, `signal SIGSEGV`, `limit timeout`, `limit memory`, `limit processes`. The signal text comes from `signal_name` (*Signal names*). The type has no non-exhaustive marker. When a later version adds a kind of limit, every exhaustive `match` on `LimitKind` or `ChildEnd` becomes a compile error, so each caller decides what the new case means.

```blink
fn report(r: ProcessResult) ! IO.Print {
    io.println("child ended: {r.end}")
}
// prints, for example: child ended: exit 2
//                      child ended: signal SIGSEGV
//                      child ended: limit timeout
```

`ProcessResult` has one method, `success() -> Bool`. It is `true` exactly when `r.end == ChildEnd.Exited(0)`. It is `false` for every `Signaled` end and every `Limit` end. This holds for a child that caught SIGTERM at its deadline and exited 0 during the grace period: the end is `Limit(Timeout)`, so `success()` is `false`. There is no `code()` method. A method that returned `Int?` would let `r.code().unwrap_or(0) == 0` compile and read a killed child as a success. To use the code of the child, match on `end`.

```blink
import std.process.{ProcessError}

fn build(target: Str) -> Result[Bool, ProcessError] ! Process.Spawn, IO.Print {
    let r = process.run("make", [target])?
    if !r.success() {
        io.println("make {target}: {r.end}")
        io.println(r.err_out)
    }
    Ok(r.success())
}
```

**Pass the code of a child through.** A wrapper that must exit with the code of its child matches on `end`. `Exited(c)` passes `c` through. A signal or a limit has no code, so the wrapper picks one. A program does not add 128 and the signal number by hand.

```blink
fn wrap(cmd: Str, args: List[Str]) ! Process.Spawn, Env.Exit, IO.Log {
    let code = match process.run(cmd, args) {
        Ok(r) => match r.end {
            Exited(c) => c
            Signaled(_) => 1
            Limit(_) => 124
        }
        Err(e) => {
            io.log("{e}")
            127
        }
    }
    env.exit(code)
}
```

**The old field is a compile error.** A read of `r.exit_code` on a `ProcessResult` is the error `NoSuchField` (E0525). Its help points at the new names:

```
error[NoSuchField]: `ProcessResult` has no field `exit_code`
  help: the child's end is `r.end`; use `r.success()` to test for a clean exit, or `match r.end`
```

**Standard input.** With `stdin: None`, the default, the child reads its standard input from the null device, so its first read sees end of input. A child never starts with its standard input closed. With `stdin: Some(s)`, the child reads `s` and then end of input. `process.spawn` gives the child the null device as standard input.

```blink
fn word_count(text: Str) -> Result[Str, ProcessError] ! Process.Spawn {
    let r = process.run("wc", ["-w"], stdin: Some(text))?
    Ok(r.out.trim())
}
```

**The child's environment.** With `env: ChildEnv.Inherit`, the default, the child gets this program's environment as it is when the op runs. `ChildEnv.Change(m)` gives the child that environment with each name in `m` set to its `Some(v)` value, and each name with a `None` value removed. `ChildEnv.Only(m)` gives the child exactly the variables in `m` and nothing else. The parameter works the same on `process.run`, `process.spawn` and `process.exec`; on `process.exec` the new program gets that environment.

This program's own environment does not change, and later children do not see the change. The op needs no `Env` effect. A child sees each write of `env.set_var` and `env.remove_var` (§4.4.3) whole or not at all: the read of the inherited environment does not interleave with those writes. A user `handler Env` or `mock_env` (§8.10.3) changes what `env.var` returns to Blink code. It does not change what a real child inherits.

To set one variable for one child, use `Change`:

```blink
fn test_in_ci() -> Result[ProcessResult, ProcessError] ! Process.Spawn {
    process.run("make", ["test"], env: ChildEnv.Change(Map.from([("CI", Some("1"))])))
}
```

To remove a variable, give it the value `None`:

```blink
fn build_without_proxy() -> Result[ProcessResult, ProcessError] ! Process.Spawn {
    process.run("make", [], env: ChildEnv.Change(Map.from([("HTTP_PROXY", None)])))
}
```

To start a child with a known environment, use `Only`. A bare `cmd` is found on the `PATH` of the child (see *Finding the program*), so give `Only` a `PATH`, or give an absolute `cmd`:

```blink
fn hermetic_build() -> Result[ProcessResult, ProcessError] ! Process.Spawn {
    let clean = ChildEnv.Only(Map.from([("PATH", "/usr/bin:/bin"), ("HOME", "/nonexistent")]))
    process.run("make", ["all"], env: clean)
}
```

A `Change` map has values of type `Str?`. When a map has `Str` values where `Str?` is expected, the type error (`TypeError`, E0300) has a help line that shows the call with each value wrapped in `Some(...)`.

**Finding the program.** A `cmd` that holds no `/` is found on the `PATH` of the child. This is the `PATH` after `env` applies, so a `Change` that sets `PATH` also changes the search. The search happens before the child starts. If no program is found, the call returns `Err` with `ENOENT`; this is not an exit code of a child. Under `Only(m)`, when `m` has no `PATH`, a bare `cmd` gives `ENOENT`.

**Working directory.** With `cwd: None`, the default, the child runs in the working directory of this program. With `cwd: Some(dir)`, the child runs in `dir`. A relative `dir` is relative to the working directory of this program. This program's working directory does not change. `cwd` replaces the `sh -c "cd {dir} && ..."` pattern, which lets a `dir` from user input inject commands.

A relative `cmd` that holds a `/` (for example `./configure`) is resolved against `dir`. A relative entry in the child's `PATH` (for example `.` or `bin`) is also resolved against `dir`. So a `PATH` entry `.` can run a program that is in `dir`: use only absolute `PATH` entries when `dir` is not trusted.

If `dir` does not exist, is not a directory, or the program is not found, the call returns `Err` with `ENOENT`, or with the code the operating system gives (for example `ENOTDIR`), and no child starts. This also holds when `dir` goes away just before the child starts: the call returns `Err`, never an exit code of a child.

```blink
fn configure(src: Str) -> Result[ProcessResult, ProcessError] ! Process.Spawn {
    process.run("./configure", ["--prefix=/usr/local"], cwd: Some(src))
}
```

**Strings that cannot reach a child.** An empty environment name, a name that holds `=` or NUL, a value that holds NUL, and a NUL in `cmd` or in any element of `args`, give `Err` with `EINVAL`, and no child starts. This holds for `process.run`, `process.spawn` and `process.exec`.

**Child limits.** `limits: ChildLimits` is one keyword on `process.run` and `process.spawn`. The default, `ChildLimits {}`, sets no limit, and the child starts as it did before limits existed. `process.wait` takes no limits and has no timeout: a child's limits are fixed when it starts. `process.exec` takes no limits, because `exec` replaces this program and nobody is left to enforce them. The effect row does not change: a call with limits is `Process.Spawn`, and a deadline adds no `Time` effect, because the runtime keeps the clock and the program does not sleep.

A child is *limited* exactly when `timeout`, `memory` or `processes` is `Some`. A `ChildLimits` that sets only `grace` limits nothing: it behaves exactly like `ChildLimits {}`, with no process group of its own and no watcher (*A deadline holds whether or not anyone waits*). `grace` is not an error without a limit, because code that builds a `ChildLimits` field by field can leave `timeout` as `None` on one path.

```blink
// not limited: both calls start the child the same way
process.run("make", [], limits: ChildLimits { grace: Duration.seconds(10) })?
process.run("make", [], limits: ChildLimits {})?
```

```blink
@derive(Debug)
pub type ChildLimits {
    /// Time from the start of the child, on a monotonic clock: time that the system spends
    /// suspended does not count. At the deadline the runtime sends SIGTERM, and after `grace`
    /// it sends SIGKILL. `None`: no deadline.
    timeout: Duration? = None

    /// The time between SIGTERM and SIGKILL, for an end that the runtime starts: the deadline,
    /// the leftovers of a child whose leader has exited, and program exit. `memory` and
    /// `processes` end the tree at once. `Duration.seconds(0)` sends SIGKILL at once, with no
    /// SIGTERM. A second SIGTERM or SIGINT to this program ends the wait: SIGKILL at once.
    /// `grace` has no effect when none of `timeout`, `memory` and `processes` is set.
    grace: Duration = Duration { nanos: 2000000000 }

    /// Memory of the whole tree of the child, in bytes. `None`: no limit.
    memory: Int? = None

    /// The tree of the child ends when it tries to go past this many processes. Threads count
    /// as well as processes. `None`: no limit.
    processes: Int? = None
}
```

```blink
import std.process.{ProcessError, ChildLimits}
import std.time.{Duration}

fn run_tests() -> Result[ProcessResult, ProcessError] ! Process.Spawn {
    process.run("sh", ["-c", "make test"], limits: ChildLimits { timeout: Some(Duration.seconds(30)) })
}
```

If `make test` runs for more than 30 seconds, the runtime sends SIGTERM to the child and everything it started. After 2 seconds (the default `grace`), it sends SIGKILL. `run` then returns `Ok` with the output that `make` wrote so far and `end` equal to `Limit(Timeout)`.

The deadline clock is monotonic: time that the system spends suspended does not count. A system that sleeps for an hour does not end a build with a 30 second `timeout` at wake-up.

```blink
let lim = ChildLimits { timeout: Some(Duration.seconds(30)) }
process.run("sh", ["-c", "make test"], limits: lim)
// the system suspends for 1 h after 10 s of run time: at wake-up the deadline is 20 s of run time away
```

**When a limit ends a child, the result is `Ok`.** A limit is not a failure of the op. `run` and `wait` return `Ok(ProcessResult)` with the output that the runtime read before the child ended, and `end` is `Limit(k)` for the limit `k` that ended it. If two limits are reached, `k` is the first one that ended the child. `run` and `wait` return by `timeout + grace` plus a short delay (written `timeout + grace + δ` below). This is the one upper bound for every limited call. They do not wait for end of file on the pipes of the child: a grandchild that still holds a pipe open does not hold `run` back. The output that came later is lost. One case returns earlier, with an `Err` (*The runtime cannot signal the child*).

```blink
fn flaky(cmd: Str) -> Result[Str, ProcessError] ! Process.Spawn, IO.Print {
    let r = process.run(cmd, [], limits: ChildLimits { timeout: Some(Duration.seconds(2)) })?
    match r.end {
        Limit(Timeout) => {
            io.println("timed out; output so far: {r.out}")
            Ok(r.out)
        }
        _ => Ok(r.out)
    }
}
```

A child that catches SIGTERM and exits with code 0 during the grace period ends as `Limit(Timeout)`, not as `Exited(0)`. The limit ended it, whatever the child chose to do.

**Bad values and unsupported limits.** A `timeout` that is zero or negative, a `memory` that is zero or negative, a `processes` that is less than 1, and a negative `grace` give `Err` with `EINVAL`, and no child starts. A `grace` of zero is legal: the runtime sends SIGKILL at the deadline and no SIGTERM. A limit that the host cannot enforce gives `Err(ProcessError { op, cmd, code })` with `code` equal to `ENOTSUP`, and no child starts. `ENOTSUP` means exactly that `process.can_limit` is `false` for a kind that the call asks for. When the host supports a limit but applying it fails (for example `EACCES`, `EBUSY`, `ENOSPC` or `EMFILE` from the cgroup), the call gives the real errno of the failed step, not `ENOTSUP`, and no child starts. A caller can retry a failure that may pass, and a fallback that drops a limit on `ENOTSUP` never drops a limit that the host supports. The check of the values comes first: a call with both a bad value and a limit that the host cannot enforce gives `EINVAL`, so a bad call fails the same way on every host. A limit is never dropped without notice, and the runtime never uses a weaker mechanism in its place. In particular, `memory` and `processes` do not use `RLIMIT_AS` or `RLIMIT_NPROC`, and the runtime does not poll the memory use of the child.

**Process groups. A terminal Ctrl-C does not reach a limited child.** A child that has any limit starts in its own process group. The runtime sends its signals to that group, or to the cgroup of the child when it has one, so grandchildren end too: `sh -c "make test"` with a timeout ends `make` and all that `make` started. The group is not the foreground group of the terminal, so the interrupt that a user types goes to this program only (see *A limited child does not outlive this program* for what the runtime does then). A child with no limit stays in the process group of this program, so a terminal Ctrl-C reaches it.

**The leader exits first.** A limited child is a unit: its tree ends with its leader. When `run` or `wait` sees the leader exit, the runtime ends the rest of the leader's process group (or cgroup): SIGTERM, then SIGKILL after `grace`. It then reads the pipes to end of file and returns. `end` is the end of the leader, so ending only the leftovers never changes `end`. Output that a leftover writes after the leader exits is lost. A process outside the group, such as one that called `setsid`, can still hold a pipe. `run` does not wait for that process: it closes the pipe at the bound, as Go's `WaitDelay` does. The bound is the exit of the leader plus `grace` plus δ, and never later than `timeout + grace + δ`.

```blink
let r = process.run("sh", ["-c", "sleep 30 & exit 0"],
    limits: ChildLimits { timeout: Some(Duration.seconds(5)) })?
// returns at about 0 s, not at 5 s: Ok, r.end == Exited(0), and no `sleep 30` is alive

let t = process.run("sh", ["-c", "trap '' TERM; sleep 30 & exit 0"],
    limits: ChildLimits { timeout: Some(Duration.seconds(5)) })?
// the leftover ignores SIGTERM: returns at about 2 s (the default grace), then SIGKILL ends it
// t.end == Exited(0)
```

A deadline that fires when the leader has exited but the runtime has not yet reaped it signals the group in the same way, and `end` stays `Exited(c)`.

A refused fork changes the rule for `end`. When the `processes` limit refused a fork in the tree before the runtime first sees the leader exit, `end` is `Limit(Processes)`, even if the leader then exits on its own. This is the rule that a limit names the end whatever the child chose to do (see *Child limits*, a child that catches SIGTERM). A refusal by a leftover after the leader has ended does not count.

```blink
let r = process.run("./t", [], limits: ChildLimits { processes: Some(5) })?
// ./t: a fork fails, ./t prints a message and exits 1
// r.end == Limit(Processes) on every run, not Exited(1)
```

**Memory and process count need a delegated cgroup v2.** `memory` and `processes` work on Linux when this program can use a delegated cgroup v2 (a cgroup that this program may write to, with the memory and pids controllers available to it). Everywhere else they give `ENOTSUP`.

| Limit | Linux, delegated cgroup v2 | Linux, otherwise (a normal terminal session included) | macOS |
|---|---|---|---|
| `timeout` (and `grace`) | yes | yes | yes |
| `memory` | yes | `ENOTSUP` | `ENOTSUP` |
| `processes` | yes | `ENOTSUP` | `ENOTSUP` |

A program that a user starts in a normal terminal usually falls in the "otherwise" column. Under cgroup v2 a cgroup that has child cgroups holds no processes. This program shares the cgroup of the shell that started it, so the runtime cannot make the cgroups it needs, and `memory` and `processes` give `ENOTSUP`. This is also the usual case in a container and on macOS. These limits work when something has started the program in its own delegated unit, for example with `systemd-run --user --scope -p Delegate=yes`. A target without processes (wasm) has no `process` handle, so no row applies.

The runtime never moves a process that it did not start into a cgroup. The cgroup check is true only when every process in the cgroup of this program is this program or one of its descendants. A wrapper shell that stays alive fails this check, because the shell shares the cgroup. `memory` and `processes` then give `ENOTSUP`, and `process.can_limit` is `false` for both kinds. A shell that replaces itself with the program passes:

```
$ systemd-run --user --scope -p Delegate=yes sh -c './prog; echo done'
# sh stays in the cgroup of ./prog: memory and processes give ENOTSUP
$ systemd-run --user --scope -p Delegate=yes sh -c 'exec ./prog'
# exec replaces sh with ./prog: memory and processes work
```

When the runtime applies `memory` or `processes` for the first time, this program moves itself into a leaf cgroup below its own cgroup, and each limited child gets a cgroup of its own. You can see the move in `/proc/self/cgroup`. `memory` also sets the swap of the child to 0, so a child cannot go past its limit through swap. When the kernel ends a child for `memory`, the end is `Limit(Memory)`.

The `processes` limit has a meaning that differs from `TasksMax` of systemd, where a fork past the limit only fails. Here the tree ends: when a fork in the tree is refused because of the limit, the runtime ends the whole tree and the end is `Limit(Processes)`. A child that handles the fork failure and carries on is ended too. The end is at once, with no `grace`: a tree at its limit cannot fork, so a grace period gains nothing, and the kernel ends a child for `memory` with no grace as well. Threads count as well as processes, so a child with many threads reaches the limit without a fork. Pair `processes` with a `timeout`, so a child in a state that the limit does not cover still ends.

```blink
fn fork_bomb_guard() -> Result[ProcessResult, ProcessError] ! Process.Spawn {
    let lim = ChildLimits { processes: Some(200), timeout: Some(Duration.seconds(10)) }
    process.run("./test_bin", [], limits: lim)
}
// a child that forks past 200 processes or threads ends with Limit(Processes)
```

**Ask which limits the host supports.** `process.can_limit(which)` returns `true` when `run` and `spawn` can apply a limit of that kind on this host. It uses the same check as `run`, made once and kept for the life of the program, so its answer does not change while the program runs. The answer is advice: `run` and `spawn` stay the authority. They give `ENOTSUP` exactly when `can_limit` is `false` for a kind that the call asks for. When the host supports the kind and applying it fails, they give the real errno of the failed step. The call never creates or changes a cgroup. Support is per kind: a host can give the memory controller without the pids controller, or the reverse. A call with `Timeout` returns `true` on every host that has processes. `process.can_limit` is a `Process.Spawn` operation, so a `handler Process` may answer it (see *Mock handlers*).

The fallback pattern asks first, keeps each limit that the host supports, and keeps the timeout:

```blink
fn run_capped(cmd: Str, args: List[Str]) -> Result[ProcessResult, ProcessError] ! Process.Spawn {
    let lim = ChildLimits {
        timeout: Some(Duration.seconds(60))
        memory: if process.can_limit(LimitKind.Memory) { Some(512 * 1024 * 1024) } else { None }
        processes: if process.can_limit(LimitKind.Processes) { Some(500) } else { None }
    }
    process.run(cmd, args, limits: lim)
}
```

On a host with no cgroup v2 delegation, this call runs the child with the timeout only. A call that sets `memory` directly on such a host gives `Err` with `ENOTSUP` and starts no child:

```blink
let r = process.run("./t", [], limits: ChildLimits { memory: Some(1024 * 1024 * 1024) })
// Err(ProcessError { op: Run, cmd: "./t", code: ENOTSUP }), displayed as: run ./t: Operation not supported

let bad = process.run("./t", [], limits: ChildLimits { memory: Some(0) })
// Err with code EINVAL on every host, even where memory is not supported: the check of the values comes first
```

If the host supports `memory` and the runtime fails to write the cgroup (for example, `EACCES` from the write), the call gives `Err` with `EACCES`, and no child starts. It does not give `ENOTSUP`.

**A deadline holds whether or not anyone waits.** A deadline is a property of the child, not of the code that waits for it. A child that `process.spawn` started with a `timeout` ends at its deadline even if this program never calls `process.wait` on it, or calls it much later. The same is true of the leader's exit: the tree of a limited child ends at the first of the exit of its leader and its deadline, then SIGTERM, `grace`, SIGKILL. This holds on every path (`run`, `spawn` with no `wait`, with an early `wait`, with a late `wait`) and for a child that has only `memory` or only `processes`. The runtime starts one watcher the first time a limited child starts. A program that never starts a limited child starts no watcher and pays nothing. From the start of a limited child, the watcher also reads both pipes of that child (standard output and standard error) into a buffer that belongs to that child. Apart from this, it only sends signals. It never reaps a child, so `process.wait` still gets the result of the child, with `end` equal to `Limit(Timeout)` or to the real end of the leader.

```blink
let c = process.spawn("sh", ["-c", "sleep 600 & exit 0"],
    limits: ChildLimits { memory: Some(256 * 1024 * 1024) })?
// nobody waits: the sleep still ends right after sh exits (plus grace)
// a wait at any time later gives Exited(0)
```

**A late wait on a limited child gives the same result as `run`.** The watcher reads the pipes of a limited child until the point where `run` stops reading: the exit of the leader and then the read to end of file (*The leader exits first*), or `timeout + grace + δ`, whichever comes first. `process.wait` takes the buffer and goes on from there. So a late `wait`, an early `wait` and `run` give the same `end` and the same `out` and `err_out` for the same child, on every host. The size of the pipe of the host never decides the `end`, and a limited child never blocks in `write` because nobody reads. The spec sets no limit on the size of the buffer: `out` stays everything that the child wrote before it ended.

```blink
let lim = ChildLimits { timeout: Some(Duration.ms(1200)), grace: Duration.nanos(0) }
let c = process.spawn("sh", ["-c", "head -c 50000 /dev/zero | tr '\\0' x"], limits: lim)?
let _ = process.run("sleep", ["1.5"])?
let r = process.wait(c)?
// r.end == Exited(0) and r.out.len() == 50000, on a pipe of 8 KiB and on a pipe of 64 KiB
// the same child under process.run, or under process.wait at once, gives the same

let big = process.spawn("sh", ["-c", "head -c 200000 /dev/zero | tr '\\0' x"], limits: lim)?
let _ = process.run("sleep", ["1.5"])?
let b = process.wait(big)?
// b.end == Exited(0) and b.out.len() == 200000
```

The `timeout + grace + δ` bound holds while a child writes without end: a child that never stops writing does not delay the deadline of this child or of any other limited child.

```blink
let lim = ChildLimits { timeout: Some(Duration.seconds(1)), grace: Duration.nanos(0) }
let c = process.spawn("sh", ["-c", "yes"], limits: lim)?
let r = process.wait(c)?
// returns at about 1 s: r.end == Limit(Timeout), and r.out holds what `yes` wrote in that time
```

The program holds this output in memory until `process.wait` takes it, until the runtime reaps an unreachable `Child` (*The runtime may reap an unreachable child*), or until the program ends. A limited child that the program never waits on holds what it wrote:

```blink
let lim = ChildLimits { timeout: Some(Duration.seconds(60)) }
let _c = process.spawn("sh", ["-c", "head -c 1073741824 /dev/zero"], limits: lim)?
// nobody waits: the child writes 1 GiB and ends Exited(0)
// the runtime holds what it read until it reaps the unreachable Child or the program ends
```

**A child with no limit is not read before `wait`.** A child with no limit has no deadline, no watcher and no buffer. If it writes more than its pipe holds, it blocks in `write` until `process.wait` reads both pipes. That changes only the time. Its `end` and its `out` are the same as for `run`, and it loses no output.

```blink
let u = process.spawn("sh", ["-c", "head -c 200000 /dev/zero | tr '\\0' x"])?
let _ = process.run("sleep", ["1.5"])?
// u blocks in write when the pipe is full, and waits for process.wait
let v = process.wait(u)?
// v.end == Exited(0) and v.out.len() == 200000 on every host; only the time changes
```

**The runtime cannot signal the child.** A child can leave the reach of a signal, for example when it runs a program that raises its user ID, such as `pkexec`. At the deadline the runtime signals the leader by its own pid, as well as the group. When the signal to the leader itself fails with `EPERM`, `run` and `wait` give `Err` with `code` equal to `EPERM`, and not `Ok` with `Limit(Timeout)`. `Limit(Timeout)` would say that the limit ended the child, and the child may still be alive. So `EPERM` from `run` or `wait` on a limited child means that the limit could not be enforced, and the child may still be alive. It does not mean that the child failed to start. The test is the signal to the leader, not the call to the group: a group call that reaches another member succeeds, and it proves nothing about the leader. `Err(EPERM)` if and only if the signal to the leader itself fails. There is no check at start: a call for a set-user-ID program starts it, because the mode of a file does not tell whether the runtime can signal the process that results (`sudo` is set-user-ID, and the runtime can signal it).

```blink
let r = process.run("pkexec", ["sleep", "600"],
    limits: ChildLimits { timeout: Some(Duration.seconds(1)) })
// default grace 2 s: Err(ProcessError { op: Run, cmd: "pkexec", code: EPERM }) at about 1 s
// displayed as: run pkexec: Operation not permitted
// the child may still be alive; this is not a start failure
```

The `Err` returns as soon as the runtime knows that it cannot signal the leader, which in practice is at the deadline, because SIGKILL needs the same permission as SIGTERM. Note: this is not a second timing rule. `timeout + grace + δ` stays the one upper bound for every limited call, and this return is only earlier than it. The rest of the group still gets SIGKILL after `grace`, in the background, after the `Err` has returned.

After the `Err`, a later `process.wait` on that child blocks with no bound, as for a child with no limit, and returns the real end of the child. For `run`, the runtime reaps the child in the background when it ends, so no zombie stays. The program may end while the child is alive (*A limited child does not outlive this program*).

**A limited child does not outlive this program.** When this program ends by a return from `main`, by `exit`, by a panic, or by SIGINT, SIGTERM or SIGHUP, the runtime first ends each limited process group (or cgroup) that is still alive: SIGTERM, then SIGKILL after the `grace` of that child. Then the program ends with its exit code. Every limited group or cgroup that is still populated at that point is ended. Under *The leader exits first* it is almost always empty. This rule does not cover a child with no limit (*A child with no limit gets no signal from the runtime*).

- A second SIGINT or SIGTERM during this exit grace sends SIGKILL to every limited group at once. A child with a `grace` of 30 seconds does not hold the program for 30 seconds after a user types Ctrl-C twice.
- A signal that came while a server held it counts as the first one (§4.4.2 *A second signal*, which also says when the count starts again). When the count is one, the next SIGINT or SIGTERM that no trap holds sends SIGKILL to every limited group at once, also when this exit grace has not started.
- SIGHUP starts the exit path only when its action would end the program anyway, that is, when it has its default disposition. If SIGHUP is ignored when the program starts (as under `nohup`), the runtime keeps it ignored. The same holds for SIGINT and SIGTERM.
- A limited `run` or `spawn` that races the exit, after the exit path has started, blocks until the program ends. It does not return and it does not start a child.
- During the exit grace, other threads keep running user code: they can print, write files and start children with no limit.
- A group that the runtime cannot signal (`EPERM` or `EACCES`) counts as done, so the exit never hangs on it. That child can outlive the program.

```blink
fn main() ! Process.Spawn, IO.Print {
    let c = process.spawn("sh", ["-c", "trap '' TERM; sleep 600"],
        limits: ChildLimits { timeout: Some(Duration.minutes(10)), grace: Duration.seconds(5) })?
    io.println("started")
}
// main returns: SIGTERM to the group of c; sleep ignores it; SIGKILL at 5 s; the program ends after about 5 s
```

```
$ ./runner            # one limited child, grace 30 s
^C                    # SIGTERM to the group; SIGKILL follows in 30 s
^C                    # second SIGINT: SIGKILL to every limited group at once, the program ends
$ nohup ./runner &    # SIGHUP is ignored at start: the runtime keeps it ignored
```

If SIGKILL ends this program, the runtime cannot act, and nothing ends the descendants of a limited child, on any OS, with or without a cgroup. On Linux the direct child gets SIGKILL from its parent-death signal, except after it runs a set-user-ID, set-group-ID or file-capability program (Linux clears the signal then). Its descendants keep running. A cgroup of the child stays while it holds processes, and its `memory` and `processes` limits still hold on them, but no deadline applies. On macOS the whole group keeps running. To make sure that the tree ends, run the program under a unit that ends all of its processes when it stops, such as a systemd service or scope, or a container.

**A child with no limit gets no signal from the runtime.** This program ends as if the child did not exist. The runtime sends the child nothing and does not wait for it. This holds for `run` and `spawn`, and it does not depend on what the child does with its output or with the signal:

```blink
fn main() {
    let _ = process.run("sh", ["-c", "sleep 2; touch done.txt"])
    io.println("still here")
}
```

| While `run` waits | The child | The program |
|---|---|---|
| `kill -INT` with the pid of the program | gets nothing; `done.txt` comes after 2 s | ends at once, 130 |
| `kill -TERM` or `kill -HUP` with that pid | gets nothing; `done.txt` comes after 2 s | ends at once, 143 or 129 |
| Ctrl-C in a terminal | gets one SIGINT, from the terminal, because it is in the same group | ends at once, 130, also when the child ignores SIGINT |
| `kill -INT`, and SIGINT was ignored when the program started | gets nothing | goes on |
| `kill -INT`, and a trap on SIGINT is open | gets nothing | goes on; the trap has the signal, and `run` still waits |

"still here" prints only in the last two rows. The action that is in force when the signal arrives decides. A trap or a `serve` that would start later never sees that signal:

```
SIGINT at 1 s; another task would open process.trap([SIGINT]) at 2 s; the child ends at 3 s
the program ends at 1 s with 130, and the trap never opens
```

When limited children are alive too, the program first ends them, as above, and a trap that opens in that time does not stop the end. The child with no limit adds no wait and gets nothing, also at a second signal.

So a signal to the pid of this program alone leaves the child running, and nothing reports it. A child that must end with the program needs a limit. The runtime then ends its whole group:

```blink
import std.process.{ChildLimits}
import std.time.{Duration}

fn main() {
    let _ = process.run("sh", ["-c", "sleep 2; touch done.txt"],
        limits: ChildLimits { timeout: Some(Duration.minutes(30)) })
}
// kill -TERM with the pid of the program: the child ends, the program ends with 143, and no done.txt comes
```

A program that must pass a signal on and stay until the child ends opens a trap and calls `process.signal`. That reaches the direct child only, and only for the signals in the trap:

```blink
import std.process.{ProcessError, ProcessResult, SIGINT}

fn run_forwarding(cmd: Str, args: List[Str]) -> Result[ProcessResult, ProcessError] ! Process, Async {
    async.scope {
        with process.trap([SIGINT])? as trap {
            let sigs = trap.channel()
            let child = process.spawn(cmd, args)?
            async.spawn(fn() {
                for s in sigs { let _ = process.signal(child, s) }
            })
            process.wait(child)
        }
    }
}
// the child runs `trap 'echo cleaned; exit 3' INT` and gets the SIGINT: Ok, end == Exited(3), and the program goes on
```

**Signal names.** `signal_name(n: Int) -> Str ! Arena` is a pure function of `std.process` (§4.16.3). It gives the name of the signal for the number `n` on the host: `signal_name(SIGSEGV)` is `"SIGSEGV"`. For a number that the host has no name for, including a real-time signal, it gives `"SIG<n>"`, for example `"SIG34"`. This is the rule of §8.10.5 for the `signal` key of a test file, and `Display` of `ChildEnd` calls the same function, so the two never differ. Signal numbers differ between hosts (`SIGBUS` is 7 on Linux and 10 on macOS), so match on the constants and not on the names. `signal_name` is for text:

```blink
import std.process.{signal_name, SIGSEGV}

fn describe(end: ChildEnd) -> Str {
    match end {
        Signaled(n) if n == SIGSEGV => "crashed"
        Signaled(n) => "killed by {signal_name(n)}"
        _ => "{end}"
    }
}
```

**Trapping signals.** `process.trap(sigs)` takes the listed signals from their default action for the extent of a `with`. The operation is in `Process.Trap`, and the types live in `std.process`:

```blink pending
effect Process {
    effect Trap {
        /// Take each listed signal from its default action until the trap closes.
        fn trap(sigs: List[Int]) -> Result[SignalTrap, ProcessError]
    }
}

/// Closeable. close() gives back the default action of each signal and closes the channel.
pub opaque type SignalTrap

/// Each signal that arrives while the trap is open, as its number.
pub fn SignalTrap.channel(self) -> Channel[Int]

/// Make a SignalTrap in a handler. A test sends a fake signal on ch.
pub fn SignalTrap.mock(ch: Channel[Int]) -> SignalTrap
```

While the trap is open, each listed signal arrives on the channel as its number, and its default action does not run. Two signals of one kind that arrive before the program reads one give one value, as POSIX merges them. `close()` gives back the default action and closes the channel, on each exit of the `with` (§4.7). A Ctrl-C that ends a script cleanly:

```blink
import std.process.{ProcessError, SIGINT}

fn count_until_stopped() -> Result[(), ProcessError] ! Process.Trap, Async, IO.Print {
    with process.trap([SIGINT])? as trap {
        let sigs = trap.channel()
        sigs.recv()          // waits for Ctrl-C
        io.println("stopped")
    }
    Ok(())
}
```

A server with its own trap passes the channel to `stop_on` (§4.4.2 *Stopping a server*). Its trap takes the signal from `serve`, so a program that traps SIGTERM and does not pass the channel to `stop_on` turns off the drain on SIGTERM:

```blink
import std.http.{Server}
import std.process.{ProcessError, SIGTERM}

fn run(server: Server[! _]) -> Result[(), ProcessError] ! Net.Listen, Process.Trap, IO.Print, _ {
    with process.trap([SIGTERM])? as trap {
        match net.serve(server.stop_on(trap.channel())) {
            Ok(_) => io.println("drained")
            Err(_) => io.println("serve failed")
        }
    }
    Ok(())
}
```

The errors of `process.trap` have `op: ProcessOp.Trap`, and `cmd` holds the name of the signal that failed:

| Call | Result |
|---|---|
| `process.trap([SIGKILL])` | `Err` with `EINVAL`: SIGKILL and SIGSTOP cannot be trapped |
| `process.trap([999])`, on a host with no signal 999 | `Err` with `EINVAL` |
| `process.trap([SIGTERM])` while another trap on SIGTERM is open | `Err` with `EBUSY`: one trap for each signal |
| `process.trap([SIGTERM])` while `serve` holds SIGTERM | `Err` with `EBUSY` |
| `process.trap([SIGTERM])` before `serve` starts | `Ok`: the trap keeps SIGTERM, and `serve` does not hold it |

`serve` takes SIGTERM and SIGINT only when it starts. A trap that closes while `serve` runs, for example a trap that another task opened, gives the signal back to its default action, not to `serve`. From then on that signal ends the process with no drain.

A trap stays open until its `with` ends. A trap that `main` opens around the whole program keeps its signals from each `serve` that runs inside it.

A server that must end at once on SIGTERM, with no drain, traps the signal and exits when it arrives. Exit code 143 is 128 + 15, the code that the default action gives:

```blink
import std.http.{Server}
import std.process.{ProcessError, SIGTERM}

fn run_no_drain(server: Server[! _]) -> Result[(), ProcessError] ! Net.Listen, Process.Trap, Env.Exit, Async, _ {
    with process.trap([SIGTERM])? as trap {
        let sigs = trap.channel()
        async.scope {
            async.spawn(fn() {
                sigs.recv()
                env.exit(143)        // no drain
            })
            let _ = net.serve(server)
        }
    }
    Ok(())
}
```

**`Child` is a handle-op value.** `process.spawn` makes a `Child`, so the operations that consume one, `process.wait` and `process.signal`, are `process` handle ops too (§4.4, rule 3). Code with no `Process` effect can hold a `Child` but cannot wait on it or signal it. `Child` is opaque and has no methods. It implements `Eq`, `Hash`, `Clone` and `Debug`. A clone refers to the same child process; it starts no new one (§3.6.1 *Which types are `Clone`*). The signal numbers are constants in `std.process`: `SIGHUP`, `SIGINT`, `SIGQUIT`, `SIGKILL`, `SIGTERM`, `SIGSEGV`, `SIGBUS`, `SIGABRT` and `SIGXCPU`. They are foreign constants and not literals, because their numbers differ between hosts: the C headers of the build target set each value (§9.1, *`@ffi let` — Foreign Constants*).

**Making a `Child` in a handler.** `Child.mock(id)` is a pure function of `std.process`. It has no effect row and it takes an `Int` key. "mock" means that a handler made the `Child`. It does not mean that the `Child` is for tests only: a handler that wraps the real runtime can make `Child` values too. A handler clause for `spawn` returns `Ok(Child.mock(1))`, and the clauses for `wait` and `signal` answer for that `Child`. There is no getter that reads the key back.

**`Eq` and `Hash`.** Copies of one `Child` are equal. `Child.mock(n) == Child.mock(m)` exactly when `n == m`. A `Child` that `process.spawn` made under the built-in handler never equals a `Child` that `Child.mock` made. Two spawns under the built-in handler never give equal values. A `Hash` of a `Child` is stable for the life of that `Child`, so a `Child` is a good key for a `Map`.

```blink
fn eq_rules() {
    let a = Child.mock(1)
    let b = Child.mock(1)
    let c = Child.mock(2)
    assert(a == b)      // same key
    assert(a != c)      // different key
    assert(a == a)      // a copy of a Child is equal to it
}
```

**`Debug` shows the `Child`.** A made `Child` shows its key. A real `Child` shows its pid. After a wait reaps the child, the text adds `, ended`:

```blink
// Child.mock(3)             a Child that Child.mock made
// Child(pid 4211)           a real Child that is not reaped yet
// Child(pid 4211, ended)    the same Child after a wait reaped it
```

"ended" means that the runtime reaped the child through a wait. It does not mean that the child exited. A child that has exited but that no wait has reaped prints as `Child(pid 4211)`, without "ended". The pid in the text changes from run to run. The text of a real `Child` is not a format: code must not parse it or compare it. Use `==` to compare two `Child` values. A spec example or a golden test never prints a real `Child`, and it uses `Child.mock` when it needs a text. There is no function that gives the pid of a `Child` today.

**A `Child` that the built-in handler did not make.** `Child.mock` makes such a `Child`. So does a handler that forwards a `Child` to the built-in handler with `default.wait(child)`, when the `Child` came from `Child.mock`. The built-in handler has no child behind it, so no operating-system call goes out and no process is touched. `process.wait` gives `Err` with `op: Wait` and `ECHILD`, and `process.signal` gives `Err` with `op: Signal` and `ESRCH`. Neither call panics. The `cmd` field of this `Err` holds the `Debug` text of the `Child`. It holds that text only in this case, and it is never a program name. There is no lint for such a call.

```blink
test "the built-in handler does not know a made Child" {
    let r = process.wait(Child.mock(1))
    assert_eq("{r.unwrap_err()}", "wait Child.mock(1): No child processes")
    let s = process.signal(Child.mock(1), SIGTERM)
    assert_eq("{s.unwrap_err()}", "signal Child.mock(1): No such process")
}
```

**A second wait.** The runtime keeps the result of a `Child` for as long as the `Child` is reachable, and it never drops it. Under the built-in handler, a second `process.wait` on the same `Child` returns the same result as the first wait. This holds for an `Ok` and for an `Err`: after a failed first wait, the second wait gives an `Err` with the same `op`, `cmd` and `code`. The rule binds the built-in handler only. A user handler decides for itself what a second wait gives.

```blink
fn wait_twice(child: Child) -> Result[Bool, ProcessError] ! Process.Spawn {
    let first = process.wait(child)?
    let second = process.wait(child)?
    Ok(first == second)             // true under the built-in handler
}
```

**A signal to a child that ended.** `process.signal` on a child that has ended gives `Ok(())`. It makes no difference whether the child only exited or a wait has reaped it as well. Once the runtime has reaped the child, no signal goes out, so a signal never reaches a process that took the pid later. The reap and the check of the signal are one step: no signal goes out between them. `EINVAL` (a signal number that is not valid) and `EPERM` stay errors. `ESRCH` comes only for a `Child` that the built-in handler did not make. A caller cannot use `process.signal` to learn if a child is alive. To learn how a child ended, call `process.wait`.

```blink
fn stop(child: Child) -> Result[(), ProcessError] ! Process.Spawn, Process.Signal {
    process.signal(child, SIGTERM)?     // Ok even if the child exited first
    process.wait(child)?
    process.signal(child, SIGTERM)?     // Ok after the wait too: the child ended
    Ok(())
}
```

**The runtime may reap an unreachable child.** The runtime may reap a child once no copy of its `Child` is reachable, and code must not depend on when or whether that happens: only `process.wait` is certain to reap.

A deadline is a limit of the child, so the code that wants one gives the child a `timeout` when it starts the child. It does not sleep and then signal:

```blink
import std.process.{ProcessResult, ProcessError, ChildLimits}
import std.time.{Duration}

fn run_with_deadline(cmd: Str, args: List[Str], limit: Duration) -> Result[ProcessResult, ProcessError] ! Process.Spawn {
    process.run(cmd, args, limits: ChildLimits { timeout: Some(limit) })
}
```

**Spawn can fail for a full table.** The runtime keeps its own cap on the children that were spawned and not yet waited. The spec gives no number for it, and the cap is not the first limit that a program meets: the limits of the operating system, such as the count of open files, come first on a usual host. When the cap is full, `process.spawn` gives `Err` with `EAGAIN`, and no child starts. There is no new error variant. When the operating system fails a step of the start, the `Err` holds the errno of that step: `EAGAIN` from the process limit of the user, `EMFILE` or `ENFILE` from the pipes of the child, or `ENOMEM`. The text of the `Err` may say that there are too many children not yet waited. A program that spawns many children waits on every `Child` it spawns, so the table empties. A limited child that was not waited holds the output it wrote in memory until `wait`, until the runtime reaps it, or until the program ends, so waiting on every `Child` also frees that memory. `process.run` does not count against the cap, and children that were spawned and not waited do not make `process.run` fail.

```blink
fn start_all(cmds: List[Str]) -> Result[List[Child], ProcessError] ! Process.Spawn {
    let mut kids = List.new[Child]()
    for cmd in cmds {
        kids.push(process.spawn(cmd, [])?)      // Err EAGAIN when the cap is full
    }
    Ok(kids)
}

fn run_after_leak() -> Result[Bool, ProcessError] ! Process.Spawn {
    let _leaked = process.spawn("sleep", ["60"])?
    let r = process.run("true", [])?            // not stopped by the child that no wait reaped
    Ok(r.success())
}
```

**`process.exec` ends this program.** On success, the operating system replaces this program with `cmd`, so the call does not return. The result type is `Result[Never, ProcessError]`: `process.exec(cmd, args)?` has type `Never`, and the code after it is unreachable. Because a successful call ends the program, a call to `process.exec` needs `Env.Exit` as well as `Process.Spawn`. A function that cannot call `env.exit` cannot end the program through `process.exec`.

```blink
fn launch(tool: Str, args: List[Str]) ! Process.Spawn, Env.Exit, IO {
    let e = process.exec(tool, args).unwrap_err()   // exec returns only on failure
    io.eprintln("{e}")
    env.exit(127)
}
```

**Mock handlers.** A `handler Process` replaces every operation, so a test can run code that starts programs without starting any. Operations that the mock leaves out delegate to the enclosing handler (§4.7.1 *Completeness and auto-delegation*). A mock gets `limits` as data and enforces nothing: a test returns the end that it wants.

```blink
test "build reports a failed make" {
    let mock = handler Process {
        fn run(cmd: Str, args: List[Str], *, stdin: Str?, env: ChildEnv, cwd: Str?, limits: ChildLimits) -> Result[ProcessResult, ProcessError] {
            Ok(ProcessResult { out: "", err_out: "no rule for target", end: ChildEnd.Exited(2) })
        }
    }
    with mock {
        assert_eq(build("all"), Ok(false))
    }
}
```

A mock can return a limit end, so a test can check what the code does when a child times out:

```blink
test "flaky returns the output so far on a timeout" {
    let mock = handler Process {
        fn run(cmd: Str, args: List[Str], *, stdin: Str?, env: ChildEnv, cwd: Str?, limits: ChildLimits) -> Result[ProcessResult, ProcessError] {
            Ok(ProcessResult { out: "half", err_out: "", end: ChildEnd.Limit(LimitKind.Timeout) })
        }
    }
    with mock {
        assert_eq(flaky("./slow"), Ok("half"))
    }
}
```

A mock that leaves out `can_limit` goes to the enclosing handler, so a new op breaks no handler. A mock that wants to fake the host answers it:

```blink
test "run_capped drops the memory limit on a host without cgroup v2" {
    let mock = handler Process {
        fn can_limit(which: LimitKind) -> Bool {
            which == LimitKind.Timeout
        }
        fn run(cmd: Str, args: List[Str], *, stdin: Str?, env: ChildEnv, cwd: Str?, limits: ChildLimits) -> Result[ProcessResult, ProcessError] {
            assert_eq(limits.memory, None)
            Ok(ProcessResult { out: "", err_out: "", end: ChildEnd.Exited(0) })
        }
    }
    with mock {
        assert(run_capped("./t", []).unwrap().success())
    }
}
```

A mock makes a `Child` with `Child.mock`. This mock starts one child and ends it at once. The clauses for `wait` and `signal` answer for the `Child` that `spawn` made:

```blink
test "a mock spawn, wait and signal" {
    let mock = handler Process {
        fn spawn(cmd: Str, args: List[Str], *, env: ChildEnv, cwd: Str?, limits: ChildLimits) -> Result[Child, ProcessError] {
            Ok(Child.mock(1))
        }
        fn wait(child: Child) -> Result[ProcessResult, ProcessError] {
            Ok(ProcessResult { out: "done", err_out: "", end: ChildEnd.Exited(0) })
        }
        fn signal(child: Child, sig: Int) -> Result[(), ProcessError] {
            Ok(())
        }
    }
    with mock {
        let child = process.spawn("worker", []).unwrap()
        assert_eq(child, Child.mock(1))
        assert(process.signal(child, SIGTERM).is_ok())
        assert_eq(process.wait(child).unwrap().out, "done")
    }
}
```

A mock that starts two children keeps one result for each `Child`. `Eq` and `Hash` make `Child` a key of a `Map`:

```blink
test "a mock with two children" {
    let mut next = 0
    let mut ends = Map.new[Child, ProcessResult]()
    let mock = handler Process {
        fn spawn(cmd: Str, args: List[Str], *, env: ChildEnv, cwd: Str?, limits: ChildLimits) -> Result[Child, ProcessError] {
            next = next + 1
            let child = Child.mock(next)
            let code = if cmd == "bad" { 1 } else { 0 }
            ends.insert(child, ProcessResult { out: cmd, err_out: "", end: ChildEnd.Exited(code) })
            Ok(child)
        }
        fn wait(child: Child) -> Result[ProcessResult, ProcessError] {
            Ok(ends.get(child).unwrap())
        }
        fn signal(child: Child, sig: Int) -> Result[(), ProcessError] {
            Ok(())
        }
    }
    with mock {
        let good = process.spawn("good", []).unwrap()
        let bad = process.spawn("bad", []).unwrap()
        assert(good != bad)
        assert(process.wait(good).unwrap().success())
        assert(!process.wait(bad).unwrap().success())
    }
}
```

A mock can answer for the `Child` values it made and send every other `Child` to the enclosing handler. The `Child` that the enclosing built-in handler did not make then gets the `Err` of *A `Child` that the built-in handler did not make*:

```blink
test "a mock answers for its own Child only" {
    let server = Child.mock(7)
    let mock = handler Process {
        fn wait(child: Child) -> Result[ProcessResult, ProcessError] {
            if child != server {
                return default.wait(child)
            }
            Ok(ProcessResult { out: "", err_out: "", end: ChildEnd.Exited(0) })
        }
    }
    with mock {
        assert(process.wait(server).is_ok())
        assert(process.wait(Child.mock(8)).is_err())
    }
}
```

A mock can fail a spawn, so a test can check what the code does at the cap. The `Err` holds the `Errno` that the test gives:

```blink
fn full_table(code: Errno) -> Handler[Process ! Process] {
    handler Process {
        fn spawn(cmd: Str, args: List[Str], *, env: ChildEnv, cwd: Str?, limits: ChildLimits) -> Result[Child, ProcessError] {
            Err(ProcessError { op: ProcessOp.Spawn, cmd: cmd, code: code })
        }
    }
}
```

A handler implements each op with all its parameters, and writes `*,` and the keyword names as the op does. A default value applies at the call site only. When a handler leaves out a parameter, the error names the missing parameter and offers a fix that adds it. The fix is machine-applicable only in the cases of §4.7 *Defining a handler*, *Fixes for a clause*.

#### 4.4.9 Standard Input (`IO.Read`)

The `IO.Read` sub-effect reads the standard input of the process. It has one primitive operation, `read_bytes`, and two derived operations, `read_line` and `read_all` (§4.7.1):

```blink
effect IO {
    effect Print
    effect Log

    @handle_all
    effect Read {
        /// Exactly n bytes, or fewer only at end of input. Empty at end of input.
        fn read_bytes(n: Int) -> Bytes

        /// The next line without its terminator, or None at end of input.
        fn read_line() -> Option[Str] {
            let mut line = Bytes.new()
            loop {
                match io.read_bytes(1).get(0) {
                    None => {
                        if line.is_empty() { return None }
                        break
                    }
                    Some(10) => {
                        let n = line.len()
                        if n > 0 && line.get(n - 1) == Some(13) {
                            line = line.slice(0, n - 1)
                        }
                        break
                    }
                    Some(b) => line.push(b)
                }
            }
            match line.to_str() {
                Ok(s) => Some(s)
                Err(_) => panic("io.read_line: input is not valid UTF-8; read it with io.read_bytes")
            }
        }

        /// All of the input that is left. Empty at end of input.
        fn read_all() -> Str {
            let mut all = Bytes.new()
            loop {
                let chunk = io.read_bytes(65536)
                for b in chunk { all.push(b.to_int()) }
                if chunk.len() < 65536 { break }
            }
            match all.to_str() {
                Ok(s) => s
                Err(_) => panic("io.read_all: input is not valid UTF-8; read it with io.read_bytes")
            }
        }
    }
}
```

The bodies above define what the two derived operations return. The default handler answers all three operations from one buffer and gives the same results.

**The `io` methods.** A program calls `io.read_bytes(n)`, `io.read_line()` and `io.read_all()`. Each method calls its operation once. `io.read_bytes(n)` with `n <= 0` panics before the operation runs, so a handler never sees such an `n`. With `n > 0`, an empty result means end of input and nothing else.

```blink
fn main() ! IO {
    let mut sum = 0
    loop {
        match io.read_line() {
            Some(line) => sum = sum + (line.parse_int().ok() ?? 0)
            None => break
        }
    }
    io.println(sum)
}
```

**Lines.** A line ends at `\n` or at `\r\n`. `read_line` removes the terminator. A last line with no terminator is still a line. A blank line is `Some("")`, and end of input is `None`, so the two never look the same:

| Input left | `read_line()` calls give |
|---|---|
| `"a\nb\n"` | `Some("a")`, `Some("b")`, `None` |
| `"a\r\nb"` | `Some("a")`, `Some("b")`, `None` |
| `"\n"` | `Some("")`, `None` |
| `""` | `None` |

A line has no length limit.

**One stream.** The three operations take bytes from the front of one input stream, in the order the program calls them. A program can mix them in any order. A message with a header line and a body of known length reads both from the same stream:

```blink
fn read_message() -> Option[Str] ! IO.Read {
    let header = io.read_line()?
    let size = match header.strip_prefix("Content-Length: ")?.parse_int() {
        Ok(n) => n
        Err(_) => return None
    }
    if size <= 0 { return Some("") }
    match io.read_bytes(size).to_str() {
        Ok(body) => Some(body)
        Err(_) => None
    }
}
```

`io.read_bytes(n)` waits until it has `n` bytes or the input ends. A short result means the input ended. No `io` operation returns only the bytes that are ready now.

**Handler contract.** A handler for `IO.Read` must keep the same rules as the default handler:

1. Its `read_bytes(n)` returns exactly `n` bytes, or fewer only at end of input. The derived `read_all` stops at the first short result, so a handler that returns short chunks before the end cuts the input.
2. If it implements `read_line` or `read_all`, the results must be the same as the bodies above give over its own `read_bytes`. So `read_all()` returns the same text as the lines from repeated `read_line()` calls, each one followed by its terminator.

The compiler does not check these rules. `std.testing.stdin_from` keeps them (§8.10.1). `IO.Read` is marked `@handle_all`, so a handler for it that omits `read_bytes` gets the `PartialHandler` warning (W0545, §4.7.1). A derived operation that a handler omits runs its body above over that handler's `read_bytes`.

**Errors.** If the operating system reports a read failure, the operation panics. The panic message names the operation and the errno. If the bytes for `read_line` or `read_all` are not valid UTF-8, the operation panics, and the message names the operation and `io.read_bytes`. The operations do not replace bad bytes with U+FFFD: that gives wrong data with no signal. Code that must recover from a read failure uses `libc.read_bytes(0, n) -> Result[Bytes, Errno]` (§9.1.3.3) and makes no `io.read_*` call.

**Mixing with file descriptor 0.** The `io` stream can hold bytes that file descriptor 0 has already given. After any `io.read_*` call, the order of the bytes that `libc.read_bytes(0, ..)` or `std.io.read_fully(0, ..)` returns is not specified. A program reads standard input through `io` or through file descriptor 0, not both.

**Every line.** The v1 iterator is pure (§3c.1), so there is no `io.lines()`. Use one of these two forms:

```blink
fn count_words() -> Int ! IO.Read {
    let mut count = 0
    for line in io.read_all().lines() {
        count = count + line.split(" ").len()
    }
    count
}

fn echo_upper() ! IO.Read, IO.Print {
    loop {
        match io.read_line() {
            Some(line) => io.println(line.to_upper())
            None => break
        }
    }
}
```

The first form reads all the input before the loop starts. The second form reads one line at a time. `Str.lines()` uses the same line rules as `read_line` (§3), so both forms give the same lines.

A call to `io.lines()` is E0505 (UnresolvedMethod), with a help line that shows the two forms:

```
error[UnresolvedMethod]: no method `lines` on the `io` handle
 --> wc.bl:2:17
  |
2 |     for line in io.lines() {
  |                 ^^^^^^^^ no method `lines`
  |
  = help: read all the input, then split it: `for line in io.read_all().lines() { ... }`
  = help: or read one line at a time: `loop { match io.read_line() { Some(line) => ..., None => break } }`
```

**Migration.** In earlier versions, `io.read_line()` returned `Str`, with `""` for both a blank line and end of input. Code that uses the result as a `Str` now gets an error. When the value comes from `io.read_line()`, three diagnostics have a note and a help line that shows the `match` form:

- E0300 (TypeError), for a mismatch between `Option[Str]` and `Str`.
- E0505 (UnresolvedMethod), for a method call on a value of type `Option[Str]`. The note and help show only when `Str` has a method of that name. For any other name, the error has no note and no help.
- E0523 (MissingDisplayImpl), for a value of type `Option[Str]` in a string interpolation. Here the `match` help replaces the `.debug()` suggestion.

The diagnostic code does not change. The note and help lines are the same text in each case.

```
error[TypeError]: mismatched types
 --> sum.bl:4:19
  |
3 |         let line = io.read_line()
4 |         if line == "" { break }
  |            ^^^^^^^^^^ expected `Option[Str]`, found `Str`
  |
  = note: `io.read_line()` returns `None` at end of input and `Some("")` for a blank line
  = help: match on it: `match io.read_line() { Some(line) => ..., None => break }`
```

The note and help lines are fixed. The headline and the caret label are the wording of the compiler for each diagnostic, and the example above shows one of them. In the example below, `line.trim()` is E0505 and `"got {line}"` is E0523. Each has the same note and help lines.

```blink
fn show() ! IO.Read, IO.Print {
    let line = io.read_line()
    io.println(line.trim())
    io.println("got {line}")
}
```

A value counts as a value from `io.read_line()` in two cases:

- It is a direct call to `io.read_line()`. This includes a call that is the value of a `return` or of a named argument.
- It is a name that a `let` binds to a direct call of that form.

These do not count: a copy of the name (`let b = line`), a struct field, the result of a function call, and an element of a collection. A `let mut` name that the code assigns again does not count, and the note and help do not show when an assignment can reach the use. In all of these cases the error has no note and no help.

`+` is not covered by this rule. `line + "!"` is E0521 (StrPlusUnsupported) with no note and no help.

No fix is machine-applicable. The help does not show `?? ""`, because that form gives back the old behavior, where a blank line and end of input look the same.

**Tests.** `std.testing.stdin_from(text)` gives a handler that reads `text` as standard input (§8.10.1). A test with no `IO.Read` handler reads the null device, so its first read sees end of input (§8.10.1).

```blink
import std.testing.{stdin_from, capture_print}

test "echo_upper prints each line in capitals" {
    let out: List[Str] = []
    with stdin_from("ab\n\ncd"), capture_print(out) {
        echo_upper()
    }
    assert_eq(out, ["AB", "", "CD"])
}
```

#### 4.4.10 Prepared Statements (`Stmt`)

`db.prepare(sql)` returns a `Stmt`, a prepared statement. Every operation on a `Stmt` is an operation of `DB`. The handler of `DB` runs it, as it runs `db.query`. The `Stmt` operations are primitive operations (§4.7.1):

```blink fragment
effect DB {
    effect Read {
        // query, query_one; the session forms (§4.4.4)
        fn prepare(sql: Template[DB]) -> Result[Stmt, DBError]
        fn bind(s: Stmt, idx: Int, val: TemplateValue) -> Result[(), DBError]
        fn column(s: Stmt, idx: Int) -> TemplateValue
        fn reset(s: Stmt) -> Result[(), DBError]
        fn finalize(s: Stmt) -> Result[(), DBError]
    }
    effect Write {
        // exec, execute, begin, commit, rollback; the session ops (§4.4.4)
        fn step(s: Stmt) -> Result[Int, DBError]
    }
}
```

`Stmt` has one method for each operation. The method performs the operation, so `s.step()` performs `db.step(s)`. Two more methods, `get` and `get_opt`, perform `column`. A call of the method charges the row of its operation to the caller:

| Method | Operation | Row |
|---|---|---|
| `s.step()` | `step` | `DB.Write` |
| `s.bind(i, v)` | `bind` | `DB.Read` |
| `s.column(i)`, `s.get[T](i)`, `s.get_opt[T](i)` | `column` | `DB.Read` |
| `s.reset()`, `s.finalize()` | `reset`, `finalize` | `DB.Read` |

`step` is `DB.Write` because a prepared statement can write, and the type `Stmt` does not say whether it does. Code that only reads rows uses `db.query` and `db.query_one`, which need only `DB.Read`. `! DB` grants all of the rows above. There is one `Stmt` type.

The row of a foreign call that a driver makes, such as the `@ffi` binding that steps a statement, is not charged to the caller of the method. It is part of the clause row of the handler, and the `with` that installs the handler charges it (§4.7.1, *The clause row*; §9.1, *Foreign Rows Inside a Built-in Effect's Handler*). A method call outside the `with` that made the `Stmt` is a `DB` operation like any other. It needs its row in the signature, and it needs a handler of `DB` in scope.

A fn with no `DB` row cannot run SQL through a `Stmt`, also when the caller passes the `Stmt` in:

```blink
fn sneaky(s: Stmt) ! IO {
    let _ = s.step()    // E0500: `s.step()` performs the DB operation `step`, which needs `DB.Write`
}
```

```
error[UndeclaredEffect]: undeclared effect
 --> app.bl:2:13
  |
2 |     let _ = s.step()
  |             ^^^^^^^^ `s.step()` performs the DB operation `step`, which requires `DB.Write`
  |
  = note: function `sneaky` declares `IO` but is missing `DB.Write`
  = fix: add effect to signature:
  |
1 | fn sneaky(s: Stmt) ! IO, DB.Write {
  |                        +++++++++
```

A fn that declares `DB.Read` still cannot step. The error adds a help line that points to the calls for reads:

```blink
fn reader(s: Stmt) ! DB.Read {
    let _ = s.step()    // E0500: `step` needs `DB.Write`; `reader` declares only `DB.Read`
}
```

```
error[UndeclaredEffect]: undeclared effect
 --> app.bl:2:13
  |
2 |     let _ = s.step()
  |             ^^^^^^^^ `s.step()` performs the DB operation `step`, which requires `DB.Write`
  |
  = note: function `reader` declares `DB.Read` but is missing `DB.Write`
  = help: to read rows, use `db.query` or `db.query_one`, which need only `DB.Read`
  = fix: add effect to signature:
  |
1 | fn reader(s: Stmt) ! DB.Read, DB.Write {
  |                              +++++++++
```

The error names the method that the code wrote, and says which operation the method performs. The `help:` line shows when the missing effect is `DB.Write` from `step` and the caller declares `DB.Read`.

The other operations need only `DB.Read`. A fn with `! DB.Read` can bind parameters and read columns. A caller that holds `DB.Write` does the `step` between them:

```blink
import std.db.{DBError, Stmt}

fn bind_user(s: Stmt, id: Int, name: Str) -> Result[(), DBError] ! DB.Read {
    s.bind(1, id)?
    s.bind(2, name)?
    Ok(())
}

fn current_name(s: Stmt) -> Result[Str, DBError] ! DB.Read {
    s.get(1)
}

fn insert_user(s: Stmt, id: Int, name: Str) -> Result[(), DBError] ! DB.Read, DB.Write {
    bind_user(s, id, name)?
    s.step()?
    s.reset()?
    Ok(())
}
```

**Binding a value.** `s.bind(i, v)` gives the statement its parameter `i`. The first parameter has index 1, as `?1` does in SQL. An index with no parameter is `Err(ExecError)`. `v` has a hole type of §3b.5, or it is a `TemplateValue`. The method turns `v` into the same `TemplateValue` that a template hole gives, so a `None` binds NULL:

```blink
import std.db.{DBError, Stmt}

fn bind_photo(s: Stmt, id: Int, nickname: Str?, photo: Bytes) -> Result[(), DBError] ! DB.Read {
    s.bind(1, id)?
    s.bind(2, nickname)?              // None binds NULL
    s.bind(3, photo)?                 // the bytes as they are, with no text encoding
    s.bind(4, TemplateValue.Null)     // always NULL
}

/// Copy one row. Each cell keeps its kind: a BLOB stays bytes, and NULL stays NULL.
fn copy_row(src: Stmt, dst: Stmt, columns: Int) -> Result[(), DBError] ! DB.Read, DB.Write {
    for i in 0..columns {
        dst.bind(i + 1, src.column(i))?    // bind counts from 1, column counts from 0
    }
    dst.step()?
    dst.reset()
}
```

A value of any other type does not compile. The help tells the program to send the text or the bytes. A bare `None` has no type, so the help names `TemplateValue.Null`:

```blink
import std.db.{DBError, Stmt}

type Uuid {
    text: Str
}

fn bind_id(s: Stmt, id: Uuid) -> Result[(), DBError] ! DB.Read {
    s.bind(1, id)      // error[TraitBoundNotSatisfied]: help: bind its text or its bytes: `s.bind(1, id.text)`
}

fn bind_none(s: Stmt) -> Result[(), DBError] ! DB.Read {
    s.bind(1, None)    // error[CannotInferType]: help: `s.bind(1, TemplateValue.Null)`
}
```

**Reading a column.** `s.column(i)` gives the cell at index `i` of the current row as a `TemplateValue`. The first column has index 0. `s.get[T](i)` and `s.get_opt[T](i)` read the cell as a `T`. They convert as `row.get` and `row.get_opt` do (§4.4.13), so a NULL from `get`, or a cell of the wrong kind, is `Err(ColumnError)`:

```blink
import std.db.{DBError, Stmt}

fn show(s: Stmt) -> Result[Str, DBError] ! DB.Read {
    let id: Int = s.get(0)?
    let nickname: Str? = s.get_opt(1)?    // NULL is None
    let kind = match s.column(2) {
        TemplateValue.Int(_) => "integer"
        TemplateValue.Float(_) => "float"
        TemplateValue.Bool(_) => "bool"
        TemplateValue.Str(_) => "text"
        TemplateValue.Bytes(b) => "{b.len()} bytes"
        TemplateValue.Null => "null"
    }
    Ok("{id} {nickname ?? "-"} {kind}")
}
```

A `Stmt` reads by index and a `Row` reads by name. `s.get("id")` is a type error, and its help says so. A call of `s.bind` or `s.get` in a fn with no `DB.Read` is E0500, as for `s.step()` above. The message names both the method and the operation: `s.get()` performs the DB operation `column`.

**A `Stmt` is a token that the handler makes.** A `Stmt` has no field that code can read. The handler of `DB` makes it in `prepare` and keeps the real statement. `Stmt.new()` in `std.db` makes a token. It is the only way to make one:

```blink
pub fn Stmt.new() -> Stmt ! State
```

Each call of `Stmt.new()` gives a new token, and that token is not `==` to any other token. A driver and a mock make tokens in the same way, so a token does not show which handler made it. Each handler keeps its own record of the tokens that it made: a mock usually keeps a `Map[Stmt, ...]` that it captures, and a driver handler keeps the record where no other task shares it as a cell, such as behind a `Channel` (§4.7.2 shows a driver). A `Stmt` belongs to the session or the connection that made it, not to the pool (§4.4.4). A token that is not in this record is a token that the handler did not make. There is no getter that reads a value back from a token.

**Why `Stmt.new()` has `State` in its row.** A call with an empty row is pure, so a compiler may reuse, merge, move or delete it (§4.16.3; §3.6 *Hash Contract and Seeding*; §9.1 *What `! ()` Claims on an `@ffi` Decl*). With an empty row, two calls of `Stmt.new()` could give the same token. `State` stops this, and it has no run-time cost (§4.16.1). `Map.new()` needs no row: code sees that a map is new through the writes to it, but code sees that a token is new only through `==`. A private fn that calls `Stmt.new()` gets `State` in its effective row with no change to its signature. A `pub fn` writes `State` in its row (E0552). `main` and each test block hold `State`, so a test can call `Stmt.new()` as written. A driver puts `State` in the clause row of its handler for the same reason: its `prepare` clause calls `Stmt.new()`.

```blink
fn two_tokens() -> (Stmt, Stmt) {     // private: the effective row gets `State`
    (Stmt.new(), Stmt.new())
}

pub fn one_token() -> Stmt ! State {  // pub: the row names `State`
    Stmt.new()
}

test "two calls give two tokens" {
    let (a, b) = two_tokens()
    assert(a != b)
    assert(a == a)
}
```

A `pub fn` that calls `Stmt.new()` and does not write `State` is `UndeclaredModuleState` (E0552). The note names the call and says why its row has `State`:

```
error[UndeclaredModuleState]: `fresh` touches module state but does not declare `State`
 --> src/fake.bl:3:8
  |
3 | pub fn fresh() -> Stmt {
  |        ^^^^^ a public function declares `State` in its row
  |
  = note: calls `Stmt.new` at src/fake.bl:4:5; each call makes a new token, so its row has `State`
  = help: add `State` to the row: `pub fn fresh() -> Stmt ! State`
```

**`Eq` and `Hash`.** A token holds a hidden serial that the runtime fills in. `==` and `Hash` compare this serial as a value. Copies of one token are equal. Two tokens from two calls of `Stmt.new()` are never equal. A `Hash` of a token is stable for the life of the program, so a token is a good key for a `Map`. Code cannot read the serial.

**`Debug` shows `Stmt(fresh)`.** Every token prints the same text:

```blink
// Stmt(fresh)    the Debug text of every Stmt
```

The text holds no serial. It is not a format: code must not parse it or compare it. Two tokens that are not equal print the same text, so only `==` tells two tokens apart. `Debug` lets `assert_eq` take a `Stmt` (§2.20 *Built-in Assertions*), and it lets `@derive(Debug)` work on a type that holds one:

```blink
@derive(Eq, Debug)
type Prepared {
    stmt: Stmt
    sql: Str
}

test "a copy of a token is equal to it" {
    let a = Stmt.new()
    let b = a
    assert_eq(a, b)
    assert_ne(a, Stmt.new())
    assert_eq(Prepared { stmt: a, sql: "SELECT 1" }, Prepared { stmt: b, sql: "SELECT 1" })
    // when an assertion fails, each token prints as Stmt(fresh)
}
```

An operation on a `Stmt` has three failure cases. An operation that returns a `Result` gives a defined `Err` in each case, and does not panic:

- A handler that did not make the `Stmt` gets it: `Err(ExecError("statement belongs to another connection"))`. The handler may be another connection, a mock, or an outer handler.
- The handler that made the `Stmt` gets it after its connection closed: `Err(ConnectionError("connection is closed"))`.
- The `Stmt` was finalized: `Err(ExecError("statement is finalized"))`.

The `column` operation returns no `Result`. In each of the three cases above, `s.column(i)` panics. It also panics when the program reads a column that is not there:

- The index is below 0, or at the column count or above. The message gives both numbers: `Stmt.column: index 9 is out of range; the statement has 2 columns`.
- There is no current row: before the first `step`, after a `step` that found no more rows, and after `reset`.

`s.get` and `s.get_opt` perform `column`, so they panic in the same cases. Their `Err` is for the value of a cell that is there. This is not the rule of a `Row`: `s.get[Int](9)` panics, and `row.value_at(9)` is `Err(ColumnError)`.

```blink
import std.db.{DBError, Stmt}

// `SELECT id, nickname FROM users`, on a row where nickname is NULL
fn cases(s: Stmt) -> Result[(), DBError] ! DB.Read {
    let a = s.get_opt[Str](1)    // Ok(None)
    let b = s.get[Str](1)        // Err(ColumnError): the cell is NULL
    let c = s.get[Str](0)        // Err(ColumnError): the cell holds Int
    let d = s.get[Str](9)        // panics: the statement has 2 columns
    Ok(())
}
```

The first case is also the result when a program keeps a `Stmt` past the `with` of one connection and uses it under the handler of a second connection. §4.7.2 (*Scoped effect handlers*) shows this with the connections of a driver package.

**Release.** `s.finalize()` frees the statement at once. A second `finalize` does nothing and gives `Ok(())`. `finalize` keeps the `Stmt` in the record of the handler and marks it as finalized. A later operation on it then gets the third Err above, not the first. When the `with` of a driver's connection exits, the driver finalizes every `Stmt` that is still open. That holds when the `with` exits by `?`, by `return`, by `break`, and by a panic that a catch frame catches (`assert_panics`, a case of `for_each`, or the request frame of `Net.Listen`). An uncaught panic skips `exit()` (§4.7.2, *`exit()` constraints*): the process ends, and the OS gets the memory back. The exit does not finalize a `Stmt` again that `finalize` freed, or that an earlier exit finalized.

`Stmt` is `Closeable` (§3.6, §5.5). Its `close` performs the `finalize` operation through the handler. It never calls the driver directly, so `with ... as` works under a mock handler:

```blink
impl Closeable for Stmt {
    fn close(self) ! DB.Read {
        let _ = self.finalize()
    }
}
```

`with db.prepare(sql)? as s { }` finalizes `s` at the end of the block on every exit path. The `with` is charged `DB.Read`, the row of `close` (§5.5). The call of `prepare` needs that row already. The binding `s` follows E0601 and E0602 like any other `Closeable` binding. The `with ... as` close and an explicit `finalize` can both run. The second one does nothing. These functions run under the `DB` handler that their caller installs:

```blink
import std.db.{DBError}

fn add_all(xs: List[Int]) -> Result[(), DBError] ! DB {
    for x in xs {
        with db.prepare(t"INSERT INTO t VALUES ({x})")? as s {
            s.step()?
        }    // s is finalized here, before the next pass
    }
    Ok(())
}

fn finalize_twice() -> Result[(), DBError] ! DB {
    with db.prepare(t"INSERT INTO t VALUES (1)")? as s {
        s.step()?
        s.finalize()?
        s.finalize()?    // does nothing: Ok(())
    }    // the close does nothing too
    Ok(())
}
```

**Mock handlers.** A mock `DB` handler makes its tokens with `Stmt.new()` in the fn that builds the handler, before the `handler` expression. Its `prepare` clause returns one of them, and its other clauses see every `Stmt` operation. The builder fn has `State` in its row, and the clause row of the handler stays empty:

```blink
import std.db.{DBError, Row, Stmt}

fn scripted_db() -> Handler[DB] ! State {
    let s1 = Stmt.new()
    handler DB {
        fn query(sql: Template[DB]) -> Result[List[Row], DBError] { Ok([]) }
        fn query_one(sql: Template[DB]) -> Result[Row?, DBError] { Ok(None) }
        fn prepare(sql: Template[DB]) -> Result[Stmt, DBError] { Ok(s1) }
        fn bind(s: Stmt, idx: Int, val: TemplateValue) -> Result[(), DBError] { Ok(()) }
        fn column(s: Stmt, idx: Int) -> TemplateValue { TemplateValue.Str("ada") }
        fn reset(s: Stmt) -> Result[(), DBError] { Ok(()) }
        fn finalize(s: Stmt) -> Result[(), DBError] { Ok(()) }
        fn exec(sql: Template[DB]) -> Result[(), DBError] { Ok(()) }
        fn execute(sql: Template[DB]) -> Result[Int, DBError] { Ok(1) }
        fn begin() -> Result[(), DBError] { Ok(()) }
        fn commit() -> Result[(), DBError] { Ok(()) }
        fn rollback() -> Result[(), DBError] { Ok(()) }
        fn step(s: Stmt) -> Result[Int, DBError] { Ok(101) }
    }
}

test "a mock answers every Stmt op" {
    with scripted_db() {
        let s = db.prepare(t"SELECT name FROM users")?
        assert_eq(s.step()?, 101)
        assert_eq(s.get[Str](0)?, "ada")
    }
}
```

The mock has an empty clause row, so the `with` is charged no `FS`, `Time` or `Rand`. A test block holds `State`, so the call of `scripted_db()` needs no change to the test.

**`Stmt.new()` inside a clause.** A clause that calls `Stmt.new()` puts `State` in the clause row. The type of the handler is then `Handler[DB ! State]`, not `Handler[DB]`. A driver does this on purpose (§4.7.2). A mock that declares `Handler[DB]` gets the type mismatch of §4.7.1 (*The clause row*):

```blink
fn counting_db() -> Handler[DB] {
    handler DB {
        fn prepare(sql: Template[DB]) -> Result[Stmt, DBError] { Ok(Stmt.new()) }
        // the other clauses as in scripted_db
    }
}
```

```
error[TypeError]: mismatched types
 --> db.bl:1:21
  |
1 | fn counting_db() -> Handler[DB] {
  |                     ^^^^^^^^^^^ expected `Handler[DB]`, found `Handler[DB ! State]`
  |
  = note: the operations of this handler perform `State` outside the handler
  = fix: write the row in the declared type: `Handler[DB ! State]`
```

To keep the clause row empty, make the tokens before the `handler` expression, as `scripted_db` does.

**A handler that omits a `Stmt` operation.** The `Stmt` operations are primitive operations of `DB`. A `DB` handler that leaves one out compiles. This is the forward case of §4.7.1 (*Completeness and auto-delegation*), with no exception. The omitted operation goes to the enclosing handler of `DB`, and the forward performs `DB` outside the handler. So the clause row of the handler has `DB`, and its type is `Handler[DB ! DB]`, not `Handler[DB]`.

The enclosing handler did not make the `Stmt`. It answers with the first Err above. A mock that omits `step`, run under the connection of a driver, gives this:

```blink
import std.db.{DBError, Row, Stmt}

fn no_step_db() -> Handler[DB ! DB] ! State {
    let s1 = Stmt.new()
    handler DB {
        fn query(sql: Template[DB]) -> Result[List[Row], DBError] { Ok([]) }
        fn query_one(sql: Template[DB]) -> Result[Row?, DBError] { Ok(None) }
        fn prepare(sql: Template[DB]) -> Result[Stmt, DBError] { Ok(s1) }
        fn bind(s: Stmt, idx: Int, val: TemplateValue) -> Result[(), DBError] { Ok(()) }
        fn column(s: Stmt, idx: Int) -> TemplateValue { TemplateValue.Str("ada") }
        fn reset(s: Stmt) -> Result[(), DBError] { Ok(()) }
        fn finalize(s: Stmt) -> Result[(), DBError] { Ok(()) }
        fn exec(sql: Template[DB]) -> Result[(), DBError] { Ok(()) }
        fn execute(sql: Template[DB]) -> Result[Int, DBError] { Ok(1) }
        fn begin() -> Result[(), DBError] { Ok(()) }
        fn commit() -> Result[(), DBError] { Ok(()) }
        fn rollback() -> Result[(), DBError] { Ok(()) }
        // step is omitted: it forwards to the enclosing handler
    }
}

// the caller installs a driver's connection; `no_step_db()` forwards `step` to it
fn run() -> Result[(), DBError] ! DB, IO {
    with no_step_db() {
        let s = db.prepare(t"SELECT 1")?
        match s.step() {
            Ok(_) => io.println("stepped")
            Err(e) => io.println("{e}")    // prints: exec_error: statement belongs to another connection
        }
    }
    Ok(())
}
```

The text of the Err names the owner check of the enclosing handler. It does not name the omitted operation. For a mock, the cause is the omission. A mock author who sees this Err writes the missing clause. A mock that forwards on purpose writes `default.step(s)`, and the forward is then explicit (§4.7.1). A `Stmt` that the mock made with `Stmt.new()` can never succeed at the forward. It is in no record of an outer handler, so the outer handler gives the first Err above.

`DB` is not marked `@handle_all`, so an omitted operation of `DB` gives no `PartialHandler` warning (W0545). An effect that is marked gives W0545 that names each omitted operation (§4.7.1). A driver or mock that must stay complete lists all of the operations above.

#### 4.4.11 Terminal Queries in `std.term`

`std.term` gives a program four questions about the terminal. They are second-tier std functions with a row (§4.4 rule 2). They are not handle ops, and `term` is not a handle.

```blink
pub fn is_tty() -> Bool ! IO.Print
pub fn is_stderr_tty() -> Bool ! IO.Log
pub fn terminal_width() -> Int ! IO.Print
pub fn terminal_height() -> Int ! IO.Print
```

- The row follows the fd table in §9.1 *fd-Table and Process-Control Calls — Which Row*. `is_tty`, `terminal_width` and `terminal_height` ask about file descriptor 1, which `IO.Print` makes. `is_stderr_tty` asks about file descriptor 2, which `IO.Log` makes.
- `is_tty()` is `true` when the standard output is a terminal. `is_stderr_tty()` is `true` when the standard error is a terminal.
- When there is no terminal, `terminal_width()` is 80 and `terminal_height()` is 24. The result is an `Int` in all cases. A program cannot tell from the result whether the number came from a terminal.
- `std.term` has no function that takes a file descriptor.

**No handler answers these functions.** A handler of `IO.Print` or `IO.Log` does not intercept `is_tty`, `is_stderr_tty`, `terminal_width` or `terminal_height`. Under a `capture_print` handler, `is_tty()` still answers for the real terminal, not for the capture. The row gates the call, so a function that asks needs the effect, but no handler gives a different answer (§4.10).

```blink
import std.term.{is_tty}
import std.testing.{capture_print}

test "is_tty ignores a capture handler" {
    let real = is_tty()
    let out: List[Str] = []
    with capture_print(out) {
        assert_eq(is_tty(), real)     // the real terminal, not the capture
    }
}
```

A function with `@pure` cannot ask, because the row is not empty (§4.16.3):

```blink
import std.term.{terminal_width}

@pure
fn w() -> Int { terminal_width() }
```

```
error[ImpureBodyForPureAnnotation]: `@pure` function `w` has the effect `IO.Print`
 --> w.bl:4:17
  |
4 | fn w() -> Int { terminal_width() }
  |                 ^^^^^^^^^^^^^^ `terminal_width` needs `IO.Print`
  |
  = help: remove `@pure`, or pass the width in as an argument
```

The function with the row compiles:

```blink
import std.term.{terminal_width}

fn w() -> Int ! IO.Print { terminal_width() }
```

#### 4.4.12 Crypto.Random Operations

`Crypto.Random` gives random bytes from the operating system. It is the source for keys, salts and tokens. It is a sub-effect of `Crypto` (§4.3) with one operation, `random_bytes`:

```blink
fn new_api_token() -> Bytes ! Crypto.Random {
    crypto.random_bytes(32)
}

fn main() ! IO.Print {
    let t = new_api_token()
    io.println("{t.len()}")             // 32
    io.println("{crypto.random_bytes(0).len()}")   // 0
}
```

- `crypto.random_bytes(n)` returns `n` bytes. Each call reads the entropy source of the operating system again. The spec names no system call and no algorithm.
- `n == 0` gives an empty `Bytes`. `n < 0` panics with `crypto.random_bytes: negative length -1`, as `rand.bytes` does (§4.4.7).
- When the entropy source is not ready yet, for example early in a boot, the call waits for it. When the source fails, for example because a sandbox denies it, the call panics with `crypto.random_bytes: the OS entropy source failed: ` and the text of the host. The call never returns bytes from another source.

**Only the root handler.** `main` (§4.6) and each test block (§2.20) hold `Crypto.Random`, and the root handler answers each call. No `with` replaces it, in a test too. A handler with a clause for `random_bytes` is `EffectNotHandleable` (E0545, §4.16.1), in every module and in a test block. One E0545 is at each such clause. A `handler Crypto { ... }` with no `random_bytes` clause is legal; its calls of `crypto.random_bytes` reach the root handler (§4.7.1 *Completeness and auto-delegation*).

```blink
fn fixed_token() -> Bytes ! Crypto.Random {
    with handler Crypto {
        fn random_bytes(n: Int) -> Bytes { Bytes.zeroed(n) }   // error[EffectNotHandleable]
    } {
        crypto.random_bytes(32)
    }
}
```

```
error[EffectNotHandleable]: `Crypto.Random` has only the root handler
 --> src/main.bl:3:9
  |
3 |         fn random_bytes(n: Int) -> Bytes { Bytes.zeroed(n) }
  |         ^^^^^^^^^^^^^^^ a clause for `random_bytes` would replace the entropy source of the operating system
  |
  = note: `crypto.random_bytes` reads the entropy source of the operating system in `main` and in tests (§4.4.12)
  = help: a test that needs fixed bytes passes them in, for example `HmacKey.from_bytes(b)` (§3.2.3 *HMAC*) or `PasswordHash.parse(s)` (§3.2.3 *Password Hashes*)
```

A test of code that makes a secret does not fix the secret. It checks what the secret does:

```blink
import std.mac.{HmacKey, HmacSha256}

test "a tag verifies under its own key" {
    let key = HmacKey.generate()
    let body = Bytes.from_str("payload")
    let tag = HmacSha256.of(key, body)
    assert(tag.verify(HmacSha256.of(key, body)))
}
```

**Why only the root handler.** With one handler, `! Crypto.Random` in a row always means entropy from the operating system. A row that names it is a site that a reviewer can find with grep, and no `with` above the site can make its bytes weak. Tests use the explicit-input forms: `HmacKey.from_bytes` takes a key, and `PasswordHash.parse` takes a stored hash. (Panel vote: 6-0.)

**Why not `Rand`.** A `with` can replace the `Rand` handler: `mock_rand` and a seeded handler give a stream that is known (§8.10.4). So `HmacKey.from_bytes(rand.bytes(32))` compiles, and under such a handler it makes a weak key. Each key type of std has a `generate` that reads `Crypto.Random`, so the shortest form is also the safe form (§3.2.3 *HMAC*). See [crypto MAC and password hashing rationale](../decisions/crypto-mac-password.md).

#### 4.4.13 Database Rows (`Row`)

`db.query` gives a `List[Row]`, and `db.query_one` gives a `Row?`. A cell of a row is a `TemplateValue` (§3b.5), the type that a template hole becomes. So a value goes into a query and comes out of a row as the same kind: a number stays a number, a BLOB stays bytes, and NULL is `TemplateValue.Null`.

```blink
import std.db.{DBError, Row}

type User {
    id: Int
    name: Str
    nickname: Str?    // the column can be NULL
}

fn load(id: Int) -> Result[User, DBError] ! DB.Read {
    match db.query_one(t"SELECT id, name, nickname FROM users WHERE id = {id}")? {
        Some(row) => Ok(User {
            id: row.get("id")?                // the field gives the type: Int
            name: row.get("name")?            // NULL here is an Err
            nickname: row.get_opt("nickname")?    // NULL here is None
        })
        None => Err(DBError.NotFound)
    }
}
```

`Row` is an opaque type of `std.db` (§2.12.2): code outside `std.db` cannot read a field or write a struct literal (E1003). `Row.new` makes a row, and these methods read it:

```blink pending
/// Opaque. Implements Clone and Debug.
pub opaque type Row

/// Make a Row in a driver or a mock.
pub fn Row.new(columns: List[Str], values: List[TemplateValue]) -> Row

pub trait RowOps {
    fn get[T: TryFrom[TemplateValue]](self, col: Str) -> Result[T, DBError]
    fn get_opt[T: TryFrom[TemplateValue]](self, col: Str) -> Result[T?, DBError]
    fn value(self, col: Str) -> Result[TemplateValue, DBError]
    fn value_at(self, idx: Int) -> Result[TemplateValue, DBError]
    fn column_names(self) -> List[Str]
    fn len(self) -> Int
}
```

**Two typed reads.** `get` is for a column that holds a value in every row. `get_opt` is for a column that can be NULL. `value` gives the cell as it is. Each problem with a column is an `Err`, never a panic and never a `None`:

| The column | `row.get[Int]("c")` | `row.get_opt[Int]("c")` | `row.value("c")` |
|---|---|---|---|
| holds `Int(7)` | `Ok(7)` | `Ok(Some(7))` | `Ok(TemplateValue.Int(7))` |
| is NULL | `Err(ColumnError)` | `Ok(None)` | `Ok(TemplateValue.Null)` |
| holds another kind, such as `Str("7")` | `Err(ColumnError)` | `Err(ColumnError)` | `Ok(TemplateValue.Str("7"))` |
| is not in the row | `Err(ColumnError)` | `Err(ColumnError)` | `Err(ColumnError)` |
| shares its name with another column | `Err(ColumnError)` | `Err(ColumnError)` | `Err(ColumnError)` |

So a column name with a typing error cannot pass as a NULL. To test if a column exists, use `row.column_names().contains("c")`.

**A read with a default.** `get_opt` gives NULL as `None`, and `?` passes on the other failures. A `??` directly on the `Result` is a compile error (E0513), so a default cannot hide a wrong column name:

```blink
import std.db.{DBError, Row}

fn age(row: Row) -> Result[Int, DBError] {
    Ok(row.get_opt("age")? ?? 0)    // NULL gives 0; a wrong column name is still an Err
}
```

**A shared name.** `SELECT u.id, o.id` gives two columns with the name `id`. A read of `id` by name is an `Err`, because the row cannot tell which one the code means. The other columns of the row still read. `AS` in the SQL gives each column its own name. It also names an expression such as `count(*)`:

```blink
import std.db.{DBError, Row}

fn totals() -> Result[Int, DBError] ! DB.Read {
    let mut sum = 0
    for row in db.query(t"SELECT u.id AS user_id, count(*) AS n FROM users u JOIN orders o ON o.user_id = u.id GROUP BY u.id")? {
        let n: Int = row.get("n")?
        sum = sum + n
    }
    Ok(sum)
}
```

**A read by index.** `row.value_at(i)` gives the cell at index `i`. The first column has index 0. An index below 0, or at `row.len()` or above, is `Err(ColumnError)`. It does not give `None` as `List.get` does: `row.value_at(9) ?? TemplateValue.Null` would turn a wrong index into a NULL. There is no typed read by index on a `Row`. Give the column a name with `AS` and use `get`.

```blink
import std.db.{DBError, Row}

test "each problem with a column is an Err" {
    let row = Row.new(["id", "nick", "id"], [TemplateValue.Int(1), TemplateValue.Null, TemplateValue.Int(2)])
    assert(row.get[Str]("nick").is_err())                   // NULL
    assert_eq(row.get_opt[Str]("nick")?, None)
    assert_eq(row.value("nick")?, TemplateValue.Null)
    assert(row.value("nik").is_err())                       // no such column
    assert(row.get[Int]("id").is_err())                     // two columns have this name
    assert_eq(row.value_at(2)?, TemplateValue.Int(2))       // the index still reads it
    assert(row.value_at(3).is_err())                        // out of range
    assert_eq(row.len(), 3)
}
```

**Which types a typed read gives.** `T` is each type with an impl of `TryFrom[TemplateValue]` (§3c). `std` has an impl for each scalar hole type of §3b.5:

| `T` | Cells that give `Ok` |
|---|---|
| `Int` | `Int` |
| `I8`, `I16`, `I32`, `U8`, `U16`, `U32` | `Int`, when the number is in the range of `T` |
| `Float` | `Float`, `Int` |
| `F32` | `Float`, `Int`; a finite `Float` that rounds to an infinity is an `Err` |
| `Bool` | `Bool`; `Int(0)` is `false` and `Int(1)` is `true` |
| `Str` | `Str` |
| `Bytes` | `Bytes` |

Each other cell is an `Err`. In particular:

- No type of `std` reads a number from text. `row.get[Int]("n")` on `Str("7")` is an `Err`. A program that wants the number reads a `Str` and calls `parse_int`.
- `Bool` takes 0 and 1 because SQLite has no Bool kind, and its driver stores `true` as 1. Any other `Int` is an `Err`.
- `Int` to `Float`, and `Float` or `Int` to `F32`, give the nearest value. This is the rule of §3c.3: a conversion fails only when the target type has no value for the result. The sized integers have no value for a number out of range, so they fail and do not wrap.

```blink
import std.db.{DBError, Row}

test "numbers convert by the rule of 3c.3" {
    let row = Row.new(["big", "n", "x", "far", "on"], [
        TemplateValue.Int(9007199254740993),    // 2^53 + 1
        TemplateValue.Int(300),
        TemplateValue.Float(0.1),
        TemplateValue.Float(3.5e38),
        TemplateValue.Int(1),
    ])
    assert_eq(row.get[Float]("big")?, 9007199254740992.0)    // Float has no 2^53 + 1: the nearest value
    assert_eq(row.get[Int]("big")?, 9007199254740993)        // Int is exact
    assert(row.get[U8]("n").is_err())                        // 300 is not a U8, and it does not wrap to 44
    let near: F32 = 0.1
    assert_eq(row.get[F32]("x")?, near)                      // the F32 nearest to 0.1
    assert(row.get[F32]("far").is_err())                     // rounds to an infinity
    let exact: F32 = 300.0
    assert_eq(row.get[F32]("n")?, exact)                     // an Int cell reads as F32 too
    assert_eq(row.get[Bool]("on")?, true)
    assert(row.get[Bool]("n").is_err())                      // 300 is not 0 or 1
}
```

**Your own types.** A package adds an impl of `TryFrom[TemplateValue]` for a type that it declares. `get` and `get_opt` then read that type:

```blink
import std.db.{DBError, Row}

type Uuid {
    text: Str
}

impl TryFrom[TemplateValue] for Uuid {
    fn try_from(value: TemplateValue) -> Result[Uuid, ConversionError] {
        match value {
            TemplateValue.Str(s) => Ok(Uuid { text: s })
            _ => Err(ConversionError {
                message: "a Uuid is stored as text"
                source_type: "TemplateValue"
                target_type: "Uuid"
            })
        }
    }
}

type Session {
    id: Uuid
    parent: Uuid?
}

fn session(row: Row) -> Result[Session, DBError] {
    Ok(Session { id: row.get("id")?, parent: row.get_opt("parent")? })
}
```

`get` and `get_opt` test for NULL before they call `try_from`. So `try_from` never gets `TemplateValue.Null` from them, and the arm `_` above cannot turn a NULL into a value. The `ConversionError` becomes a `DBError.ColumnError` that names the column and holds the message.

The write side is closed. A template hole and `s.bind` (§4.4.10) take the hole types only, and a package cannot write `impl From[Uuid] for TemplateValue` (§3.6 *Orphan Rule*). Send the text or the bytes: `{id.text}`.

**Making a row.** A driver and a mock call `Row.new`. It panics when the two lists have different lengths. It acts as if it copies both lists, and `column_names()` acts as if it copies the names, so a later `push` does not change a row:

```blink
import std.db.{Row}

test "a row does not change after it is made" {
    let mut names = ["id"]
    let row = Row.new(names, [TemplateValue.Int(7)])
    names.push("extra")
    let mut seen = row.column_names()
    seen.push("extra")
    assert_eq(row.len(), 1)
    assert_eq(row.column_names(), ["id"])
}

test "a cell for each name" {
    assert_panics(matching: "Row.new: 2 column names but 1 value") {
        let _ = Row.new(["id", "name"], [TemplateValue.Int(7)])
    }
}
```

A driver gives each cell the variant for its kind. A database can have a kind with no variant, such as `uuid`, `numeric`, `timestamptz` or `jsonb`. The driver gives such a cell as a `Str` or a `Bytes` that loses nothing, and its documentation says which one. It does not give a `numeric` as a `Float`. A value can also change in the database itself: SQLite stores a `Float` NaN as NULL, and an SQLite column of integers stores `-0.0` as `0`.

**The errors of a read.** `DBError` has a variant for a bad column:

```blink
pub type DBError {
    QueryError(msg: Str)
    ExecError(msg: Str)
    ConnectionError(msg: Str)
    ColumnError(msg: Str)    // a read of a Row or a Stmt found no usable value
    PoolTimeout(msg: Str)    // a driver's own limit on its wait for a connection ended (§4.4.4)
    NotFound
}
```

The message names the column. It never shows the value of the cell, because a cell can hold a secret:

```
column_error: no column `nmae`; the row has: name, age, boss_id; did you mean `name`?
column_error: column `boss_id` is NULL; use `get_opt` to accept NULL
column_error: column `name` holds Str, not Int
column_error: column `n` holds an Int that is out of range for U8 (0 to 255)
column_error: column `id` is ambiguous: columns 0 and 2 have this name; use AS in the SQL to rename one, or `value_at`
column_error: column index 3 is out of range; the row has 3 columns
```

**Mistakes that do not compile.** The help of each error shows the read that compiles:

```blink
import std.db.{DBError, Row}

fn no_type(row: Row) -> Result[(), DBError] {
    let id = row.get("id")?            // error[CannotInferType]: help: `row.get[Int]("id")`
    Ok(())
}

fn old_getter(row: Row) -> Result[Int, DBError] {
    row.get_int("id")                  // error[UnresolvedMethod]: help: `row.get[Int]("id")`
}

fn option_type(row: Row) -> Result[Int?, DBError] {
    row.get[Int?]("boss_id")           // error[TraitBoundNotSatisfied]: help: `row.get_opt[Int]("boss_id")`
}

fn by_index(row: Row) -> Result[Int, DBError] {
    row.get(0)                         // error[TypeError]: help: a `Row` reads by name; `row.value_at(0)` gives the cell
}

fn hidden_failure(row: Row) -> Int {
    row.get[Int]("age") ?? 0           // error[CoalesceRequiresOption]: help: `row.get_opt[Int]("age")? ?? 0`
}
```

```
error[CannotInferType]: cannot infer the type that `get` reads
 --> app.bl:4:18
  |
4 |     let id = row.get("id")?
  |                  ^^^ nothing here gives the type of the column
  |
  = help: name the type: `row.get[Int]("id")?`
  = help: or annotate the binding: `let id: Int = row.get("id")?`
```

(Panel vote: 6-0; the rounding of `Int` to `Float` 5-1. See [Database Row Values rationale](../decisions/db-row-values.md).)

---

### 4.5 Effect Composition Rules

Effects propagate upward through the call graph. If function A calls function B, A must declare at least all of B's effects, except `Arena` (§5.2.1). The compiler enforces this transitively across the entire program.

```blink
fn check_inventory(item_id: Int) -> Result[Int, DBError] ! DB.Read {
    db.query_one(t"SELECT quantity FROM inventory WHERE id = {item_id}")?
}

fn log_check(item_id: Int) ! DB.Read, IO.Log {
    let qty = check_inventory(item_id)  // OK: caller has DB.Read
    io.log("Checked inventory for item {item_id}: {qty}")
}

fn caller_missing_effects() ! IO.Log {
    log_check(42)  // COMPILE ERROR: missing DB.Read
}
```

```
error[UndeclaredEffect]: undeclared effect
 --> order.bl:9:5
  |
9 |     log_check(42)
  |     ^^^^^^^^^ `log_check` requires effects `DB.Read, IO.Log`
  |
  = note: function `caller_missing_effects` declares `IO.Log` but is missing `DB.Read`
  = fix: add effect to signature:
  |
7 | fn caller_missing_effects() ! IO.Log, DB.Read {
  |                                     +++++++++
```

**Composition with parent effects:**

A function declaring a parent effect satisfies callee requirements for any of that parent's children:

```blink
fn do_everything() ! DB {
    check_inventory(42)  // OK: DB >= DB.Read
}
```

But a function declaring a child effect does NOT satisfy a callee requiring the parent:

```blink
fn write_task() ! DB.Write {
    db.exec(t"ALTER TABLE ...")?
}

fn read_only_caller() ! DB.Read {
    write_task()  // COMPILE ERROR: DB.Read does not grant DB.Write
}
```

**Effect subtyping:**

Effects follow a subtyping relationship: parent > child. A function that requires `! DB.Read` can be called by anything that has `! DB.Read`, `! DB.Read, DB.Write`, or `! DB`. The capability lattice is:

```
DB > DB.Read
DB > DB.Write
DB.Read + DB.Write = DB
```

This is standard capability attenuation: you can always pass a more-powerful capability where a less-powerful one is expected, but never the reverse.

**Proven and assumed rows.** Every effect row in Blink is either compiler-proven (including discharge by handler or `with`) or is the declared row of an @ffi decl, assumed under audit key K. An assumed row is an upper bound on the foreign call's behaviour; handlers do not intercept foreign calls. FFI regions change Ptr rules only, never rows.

No Blink operation skips a handler that its row names; only an `@ffi` call does. The runtime's own writes to stderr are not Blink operations (§4.4 *`IO.Eprint` is the stderr effect*).

This is the one normative statement of these rules. §9.1 (*The Effect Row*, *`@trusted`*) and §4.7 refer to it. An `@ffi` decl's row enters the program at the decl and from there propagates by the rules above, with no special case. `@trusted` does not discharge or narrow a row: a wrapper that calls an `@ffi` decl with row `! Net.Connect` must itself declare `Net.Connect` or discharge it in the usual way. The FFI regions of §9.1.1 (an `@ffi` or `@trusted` body, `with ffi.scope()`) decide where a `Ptr[T]` may appear; they do not change what any row says.

**`Arena` is the exception.** `Arena` says where the memory of a value comes from, and it changes no result. So a missing `Arena` in a row is never an error, at a call or in any other comparison of two rows (§5.2.1 *`! Arena` functions*):

```blink pending
fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn quiet(n: Int) -> Int { build(n).len() }    // OK: `quiet` does not declare `Arena`

fn main() { io.println("{quiet(1)}") }        // 1
```

**Effect rows on trait impls.** When a trait declares a method `m` with effect row `R_t`, every `impl` that provides `m` must declare a row `R_i` such that `R_i ⊆ R_t` under the lattice above. The rule covers required methods and overrides of open defaults alike. An impl may *narrow* the signature (drop effects the trait declares but the impl does not use) but may not *widen* it (introduce effects the trait does not declare). A trait method with no `!` has the empty row, so its impls must have no `!` either, except `! Arena` (§5.2.1). This preserves the trait's stated capability contract for every implementation: callers parameterized over `T: Trait` can rely on the trait's row as a sound upper bound on `m`'s effects across all `T`, when that row has no `_`. The rule covers fixed and empty rows. A trait method whose row has `_` and no callback source lets each impl choose its row (§4.15.2). A widening impl is rejected with `error[TraitContractEffectMismatch]` (E0904). Sealed (`final`) defaults have no override site and are therefore effect-monomorphic at their declaration. See §3.6 *Effect-row subtype for trait impls* for an example and §3.6 *The `final` Modifier* for the override-prevention semantics.

---

### 4.6 Effects on `main`

`main` is the root of the capability tree. It implicitly holds all effects. The root has a handler for each built-in effect (§4.3) except `State`, `Async` and `Arena`, and those are the capabilities `main` holds. `main` also holds `State`, `Async` and `Arena`, which have no handler (§4.16.1, §4.13, §5.2.1). A user-declared effect has no root handler (§4.12): `main` must discharge it with `with`, or the program does not compile (see *Unhandled user effects* below). For `Crypto.Random` the root handler is the only handler (§4.4.12).

**A root holds the effects that the runtime installs a handler for, plus `State`, `Async` and `Arena`.** `main` is a root. A test block (§2.20) is the other root. A test block holds every built-in effect that `main`'s root holds, plus `State`, `Async` and `Arena`, so a test needs no `with` and no effect row for a built-in effect. The runner's seeded `Rand` handler (§8.10.4) is the root `Rand` handler of a test. A `with` in the body of `main` or of a test overrides a root handler for the calls in its block.

```blink
fn main() {
    let text = fs.read("config.toml")       // root FS handler
}

test "config file is there" {
    let text = fs.read("config.toml")       // root FS handler, as in `main`
    assert(text.is_ok())
}
```

```blink
// Valid -- main implicitly has all effects
fn main() {
    io.print("Hello, world!")
    let data = fs.read("config.toml")
    let rows = db.query(t"SELECT * FROM users")?
}

// Also valid -- explicit annotation, but unnecessary
fn main() ! IO.Print, FS.Read, DB.Read {
    io.print("Hello, world!")
    let data = fs.read("config.toml")
    let rows = db.query(t"SELECT * FROM users")?
}
```

`main` is where ambient authority lives. It is the **only** place where capabilities are created from nothing. Every other function in the program receives its capabilities from its caller, tracing back to `main`. This is the ocap discipline: authority flows downward through explicit delegation, never materializes from thin air.

The LSP displays `main`'s actual effect set as an inlay hint, computed from the transitive closure of everything `main` calls. If `main` only calls pure functions and one `io.print`, the hint shows `! IO.Print` -- not "all effects." This is documentation, not enforcement.

`main` is also the only place for a panic hook (§2.20). The hook is a `with` item of `main`, and the row of the hook is charged to `main`, which holds the built-in effects. A user-declared effect in the row of the hook needs a handler that encloses the `with` (E0539).

**Why implicit on `main`:** Requiring `main` to declare effects is pure ceremony. `main` is the program. Its effect set is "whatever the program does." An explicit annotation on `main` would just be a worse version of what the compiler already computes. Every other public function must declare effects explicitly -- `main` is the single exception.

#### Unhandled user effects

A user-declared effect that reaches `main`'s body with no `with` that discharges it is a compile error, `UnhandledEffect` (E0539). The check uses the effect rows of the program (§4.5, §4.15), closures and `! _` rows included (a closure is charged at its call, §4.15.4), and the same discharge rule as `with` (§4.7, and §4.7.2 *Scoped effect handlers* for a `Scoped` type whose `Context` is `Handler[E]`). Test blocks are the other root, and the same code reports them (§2.20). The header names the root. A built-in effect that a root holds never gives E0539 at that root.

```blink
effect Store {
    fn get(key: Str) -> Int
}

fn load() -> Int ! Store {
    store.get("count")
}

// COMPILE ERROR: nothing discharges `Store`
fn main() {
    io.println("{load()}")
}
```

```
error[UnhandledEffect]: unhandled effect `Store` in `main`
  --> src/app.bl:11:18
   |
11 |     io.println("{load()}")
   |                  ^^^^^^ `load` requires `! Store`
   |
   = help: user-declared effects have no root handler; wrap the call in `with <handler> { ... }` (§4.12)
```

The fix installs a handler:

```blink
fn main() {
    with memory_store() {
        io.println("{load()}")
    }
}
```

A partial handler adds its effect to the row at its `with` (§4.7.1, *The clause row*), so this check reports a partial handler that has no outer handler for its effect. An operation call that finds no handler at run time still panics (§4.7.1 *Completeness and auto-delegation*).

---

### 4.7 Effect Handlers

Effect handlers replace the implementation behind effect handles. They are the mechanism for dependency injection, testing, sandboxing, and capability attenuation.

For how handlers relate to calls into foreign code, see §4.5 *Proven and assumed rows*; §9.1 *The Effect Row* shows how a safe wrapper makes a foreign effect replaceable.

#### Basic handler syntax

```blink
with handler_expression {
    // code in this block uses the replaced implementation
}
```

A `handler E { ... }` expression captures bindings from its enclosing scope exactly as a closure does (§2.8). A captured `let mut` binding is a shared cell (§3.6 *Shared cells*): writes in a handler op are visible to the enclosing scope and to any closure that captured the same binding. `self` in a `mut self` method is not shared in this way: a handler op reads the value from when the handler was made, and a write to `self` in it is E0612 (§3.6 *Writes Through `mut self`*). This differs from `Scoped` block bodies (§4.7.2), which run in the caller's scope and capture nothing. The `std.testing` mock controllers (§8.10.3) depend on this rule.

#### Testing: mock handlers

The most common use case. Replace real effects with test doubles:

```blink
fn process_order(id: Int) -> Result[Receipt, OrderError] ! DB.Read, DB.Write, IO.Log {
    let order = db.query_one(t"SELECT * FROM orders WHERE id = {id}")?
    io.log("Processing order {id}")
    let receipt = Receipt { order_id: id, total: order.total }
    db.execute(t"INSERT INTO receipts ...")?
    Ok(receipt)
}

test "process_order creates receipt for valid order" {
    let fake_orders = [Order { id: 42, total: 99.99 }]
    let log_messages: List[Str] = []

    with mock_db(fake_orders), capture_log(log_messages) {
        let result = process_order(42)
        assert(result.is_ok())
        assert_eq(result.unwrap().total, 99.99)
    }

    assert_eq(log_messages.len(), 1)
    assert(log_messages.get(0).unwrap().contains("Processing order 42"))
}
```

The code under test calls `db.query_one(...)` and `io.log(...)` as normal. The handler intercepts these calls and routes them to the mock implementation. The function being tested does not know or care -- it interacts with the same handle interface either way.

#### Dependency injection: swapping backends

Handlers replace traditional DI containers:

```blink
fn run_with_postgres(config: DBConfig) ! Net.Connect, IO.Log {
    with postgres_handler(config) {
        start_server()  // all DB operations inside route to Postgres
    }
}

fn run_in_memory(fixtures: Fixtures) ! IO.Log {
    with mock_db(fixtures) {
        start_server()  // same code, in-memory backend
    }
}

fn main() {
    let config = load_config()
    match config.db_backend {
        "postgres" => run_with_postgres(config.pg_config)
        "memory" => run_in_memory(config.fixtures)
    }
}
```

No interfaces, no factory patterns, no service locators. The handler is the injection point. The code inside the `with` block is agnostic to the concrete implementation.

A `with` discharges `DB`, and it charges the clause row of the handler to the enclosing code (§4.7.1, *The clause row*). `run_with_postgres` therefore declares what the Postgres driver touches, and `run_in_memory` declares what the mock touches. Neither declares `DB`. A driver from a package works the same way: §4.7.2 (*Scoped effect handlers*) shows the SQLite driver `blinklang/sqlite`.

#### Sandboxing: restricting capabilities

Handlers can provide a restricted implementation that narrows what the inner code can do:

```blink
fn run_plugin(plugin: Plugin) ! Net.Connect, FS.Read, IO.Log {
    let allowed_hosts = ["api.example.com", "cdn.example.com"]

    with restricted_net(allowed_hosts), readonly_fs("/plugins/data/") {
        plugin.execute()
    }
}
```

Inside the `with` block, `net.get(url)` checks the URL against the allowlist and returns an error for disallowed hosts. `fs.read(path)` is scoped to `/plugins/data/` -- attempts to read outside that directory fail. The plugin code declares `! Net.Connect, FS.Read` and has no idea it is sandboxed.

#### Defining a handler

Handlers implement the operations for an effect:

```blink
fn mock_db(data: List[Row]) -> Handler[DB] {
    handler DB {
        fn read(query: Template[DB]) -> Result[List[Row], DBError] {
            // query.template = "SELECT ...", query.params = [...]
            Ok(data.filter(fn(row) { matches_query(row, query) }))
        }

        fn write(query: Template[DB]) -> Result[(), DBError] {
            // No-op for tests, or append to a log
            Ok(())
        }

        fn admin(query: Template[DB]) -> Result[(), DBError] {
            Err(DBError.PermissionDenied("admin operations disabled in mock"))
        }
    }
}
```

**Clause signatures.** Each `fn` in a handler is a clause. A clause names one operation of the handled effect and matches the header of that operation. The rule is the same for user effects and for every built-in effect (`FS`, `IO`, `Time`, `Env` and the others). A handler can leave out an operation (§4.7.1 *Completeness and auto-delegation*).

- The clause has the parameters of the operation in the same count, order and types. Its result type equals the result type of the operation. Types are equal after alias expansion. There is no subtyping, so a wider parameter type or a narrower result type is a mismatch. The names of positional parameters are free.
- The clause writes `*,` where the operation does. After it, the clause writes the keyword names of the operation in the order of the operation. A missing or moved `*,`, or a different keyword name, is a mismatch. A caller picks a keyword argument by name, so the name is what says which value the clause gets. Without this rule, a clause that swaps two keyword parameters of one type would get the wrong values and show no error.
- The clause writes no default on a parameter. A default value applies at the call site only (§4.4.8).
- A clause for an operation declared `-> Never` writes `-> Never`, and its body diverges (§4.4.3). A clause that writes `-> Never` for an operation with another result type is a mismatch.
- A clause is a signature (§3.3). Each parameter of a clause writes its type. A clause parameter with no type is `MissingParamType` (E0328) at its name, not E0548. The compiler does not take the type from the operation, as it does for a closure. The fix is machine-applicable: it writes the type that the operation gives that parameter. A receiver is not a parameter of a clause, because a clause has no `self`.
- A clause that leaves out `-> R` has the result type `()`, as any fn does. When the operation has another result type, the clause is `HandlerClauseMismatch` (E0548) on the result. This includes `-> Never`. When the operation has no result type, or `-> ()`, the clause may leave it out.

```blink
effect Shell {
    fn run(cmd: Str, *, cwd: Str? = None, stdin: Str? = None) -> Result[Str, Str]
    fn read(path: Str) -> Str
    fn stop(code: Int) -> Never
}

fn quiet_shell() -> Handler[Shell] {
    handler Shell {
        fn run(cmd: Str, *, cwd: Str?, stdin: Str?) -> Result[Str, Str] { Ok("") }
        fn read(file: Str) -> Str { "" }
        fn stop(code: Int) -> Never { panic("stop {code}") }
    }
}

effect Ee {
    effect Op { fn op(x: Int) -> Int }
    effect Note { fn note(msg: Str) }
}

fn clause_types() -> Int {
    with handler Ee.Op {
        fn op(x) -> Int { x + 1 }          // error[E0328]: `x` has no type; fix: `x: Int`
    } { ee.op(1) }
}

fn clause_results() -> Int {
    with handler Ee.Op {
        fn op(x: Int) { }                  // error[E0548]: no `-> R` means `()`, the operation returns `Int`
    } { ee.op(1) }
}

fn clause_unit() {
    with handler Ee.Note {
        fn note(msg: Str) { }              // OK: the operation has no result, so `()` matches
    } { ee.note("hi") }
}

fn broken_shell() -> Handler[Shell] {
    handler Shell {
        fn run(cmd: Str, *, stdin: Str?, cwd: Str?) -> Result[Str, Str] { Ok("") }   // error[E0548]: keyword names in a different order
        fn read(path: Int) -> Str { "" }                                            // error[E0548]: parameter 1 is Int, the operation takes Str
        fn stop(code: Int = 1) -> Never { panic("stop") }                           // error[E0548]: a clause writes no default
        fn stop(code: Int) -> Never { panic("stop") }                               // error[E0550]: a second clause for `stop`
        fn remove(path: Str) -> Int { 0 }                                           // error[E0549]: `Shell` has no operation `remove`
    }
}
```

A clause whose arity, a parameter type, result type, `*,` marker or keyword name differs from the operation, or that writes a default, is `HandlerClauseMismatch` (E0548). The message and the JSON output name the part of the header that differs. The `help:` prints the header of the operation as one line to copy. A clause that names no operation of the handled effect is `UnknownHandlerOp` (E0549), and the `note:` lists the operations of the effect. A second or later clause for one operation is `DuplicateHandlerClause` (E0550), with a `note:` at the first clause. Only the first clause is checked for E0548. E0548 and E0549 never fire on one clause. Two clauses with one name that is no operation get E0549 each, and no E0550.

**Fixes for a clause.** These fixes are machine-applicable:

- Delete a default on a clause parameter.
- Add, delete or move `*,`, and put the keyword names in the order of the operation.
- Rename a keyword parameter, when the rename maps one name to one name and the new name is free in the body. The fix also renames the uses in the body.
- Rename a clause to the suggested operation (E0549), when the clause already matches the header of that operation and no other clause names it.
- Add a missing parameter, when its name does not occur free in the clause body and the place of the parameter is clear. A use in a closure counts, and so does a use of an outer name that the new parameter would hide. The place is not clear when the clause could miss more than one parameter: `fn two(a: Int)` for `two(a: Int, b: Int)`. A keyword parameter goes after `*,` at its place in the operation.

All other fixes have `applicability` `suggestion`. A rewrite of the header that changes a parameter type or the result type is a suggestion, because the body was written for the old types. The `help:` prints the header, and a code action that the user picks can offer it. E0550 has no machine-applicable fix.

#### Handler composition

Multiple handlers compose with `,`:

```blink
with handler_a, handler_b, handler_c {
    // handler_a covers its effects
    // handler_b covers different effects
    // handler_c covers yet others
    do_work()
}
```

Items nest from left to right (see *Disambiguation rules* below), so the rightmost item is the innermost one. If two handlers cover the same effect, the rightmost wins. This is deterministic and predictable.

#### Handlers are values

Handlers are first-class values. They can be stored in variables, passed as arguments, and returned from functions. The type of a handler can name the effects that its operation bodies perform outside the handler (see *The clause row* in §4.7.1):

```blink
fn make_test_env() -> (Handler[DB], Handler[IO.Log]) {
    let db_handler = mock_db(test_fixtures())
    let io_handler = capture_log([])
    (db_handler, io_handler)
}

test "integration test with shared environment" {
    let (db_h, io_h) = make_test_env()
    with db_h, io_h {
        run_migration()
        verify_schema()
    }
}
```

#### Scoped resources: `with...as`

Effect handlers manage long-lived, framework-level resources — connection pools, capability providers, test doubles. But functions also acquire short-lived, individual resources: a file handle for one read, a lock held for one critical section, a temp file for one transformation.

The `with...as` construct handles this second tier. The file-handle examples below (`fs.open`, `fs.create`, and the `fs` handle ops that take a file, such as `fs.read_all`) are **planned post-v1 API**, shown to illustrate the scoped-resource mechanism — they are not part of the v1 `fs` surface, which is the four path operations in §4.4.5:

```blink
// Planned (post-v1): the file-handle API. Shown here to illustrate `with ... as`
// scoped resources; the v1 fs surface is the four path operations in §4.4.5.
fn copy_file(src_path: Str, dst_path: Str) -> Result[(), FsError] ! FS {
    with fs.open(src_path)? as src, fs.create(dst_path)? as dst {
        let data = fs.read_all(src)?
        fs.write_all(dst, data)?
    }
}
```

Both `src` and `dst` implement the `Closeable` trait. When the block exits — normally or via `?` — their `close()` methods run in LIFO order (dst first, then src).

#### Two-tier resource model

| Tier | Mechanism | Lifetime | Examples |
|------|-----------|----------|----------|
| Framework resources | `with handler { }` | Application/request scope | Connection pools, capability providers, test mocks |
| Individual resources | `with expr as name { }` | Block scope | File handles, locks, temp files, cursors |

The tiers compose naturally:

```blink
// The scoped-resource file handle (`fs.create ... as out`, `out.write`) is the
// planned post-v1 handle API; the two-tier `with` composition it illustrates is v1.
fn export_data(query: Str, path: Str) -> Result[(), AppError] ! DB.Read, FS {
    with fs.create(path)? as out {
        let rows = db.query(query)?
        for row in rows {
            out.write(row.to_csv())?
        }
    }
}

test "export_data writes CSV" {
    with mock_db(fixtures), temp_fs() {
        with fs.create("test_out.csv")? as f {
            export_data("SELECT *", "test_out.csv")?
        }
        let content = fs.read("test_out.csv")?
        assert(content.contains("Alice"))
    }
}
```

The outer `with mock_db(fixtures), temp_fs()` installs effect handlers. The inner `with fs.create(...)? as f` is a scoped resource, and `as` binds it to `f`. The compiler tells them apart by the type of the item, not by `as`.

#### Disambiguation rules

The type of a `with` item decides what the item does. A `with` item has one of two typing rules:

| Item type | Meaning |
|-----------|---------|
| `Handler[E]` or `Handler[E ! R]` | Install the handler for `E`, run the body, uninstall the handler. The enclosing code must hold `R` (§4.7.1, *The clause row*). |
| A scoped value: `T` where `T: Scoped`, which includes every `Closeable` type (§4.7.2) | Call `enter()`. If `T.Context` is `Handler[E]` with a concrete `E`, install the handler that `enter()` returned. Run the body. Uninstall that handler. Call `exit(ok)`. |

`arena` is a keyword item with its own typing rule (§5.2). `on_panic(f)` is a built-in item with its own typing rule (§2.20): it takes a fn of type `fn(PanicInfo) -> Never` and installs a panic hook. It is not a `Handler` or a scoped value, and E0839 does not apply to it. It is allowed only in the body of `main` (E0565). A binding named `on_panic` hides it by lexical scope (§2.20). A `handler E { ... }` expression has type `Handler[E]`, so it takes the first rule.

An item of any other type is a compile error (E0839). If the type is a `Result` or an `Option`, the help text says to add `?`.

An item of type `Never` (§3.3) is also E0839, with or without `as`, and at any place in a comma list. This is a rule of `with`. It does not follow from subsumption, and the spec has no general rule for an operand of type `Never`.

```blink
fn stub(h: Handler[Log]) {
    with panic("x") { }          // E0839
    with todo() as v { }         // E0839, the same as without `as`
    with h, panic("x") { }       // E0839 on the second item
}
```

```
error[E0839]: a with-item must be a Handler[E] or a scoped value, got Never
  = help: this item never finishes, so the body cannot run. Remove the `with`, or write the item as a statement.
```

To keep the item, write it as a statement and remove the `with`:

```blink
fn stub() {
    todo()
}
```

`as` binds a name and does nothing else. `as` never changes what a `with` item does:

- For a `Handler[E]` item, `name` is the handler. It is the same first-class value (see *Handlers are values*). It is not a scoped value, so W0610, W0611 and E0601 do not apply to it.
- For a scoped value, `name` is the value that `enter()` returns (the `Context`). For a `Closeable` type, that is the value itself.
- Without `as`, a scoped value runs `enter()` and `exit(ok)` as before, and the compiler discards the `Context`. This is legal for every `Context`.
- `on_panic(f)` gives no value, so `with on_panic(f) as x` is E0565 and not E0839 (§2.20 *Panic Hook: `on_panic`*).

```blink pending
with mock_db(fixtures) {
    // Handler[DB]: installed
}

with mock_db(fixtures) as h {
    // The same install. h is the same handler value
}

with db.transaction()? {
    // Scoped effect handler: enter() and exit(ok) run, and the with installs the Context
}

with db.transaction()? as tx {
    // The same, and tx is the Context: the handler that the with installs
}
```

The typing rule and evaluation order for a scoped value are in §4.7.2, *Scoped effect handlers*.

**Comma-separated items nest from left to right.** `with a, b { body }` means `with a { with b { body } }`. The compiler evaluates and type-checks item *i* after items *0..i-1* are entered and their handlers installed, so a later item can use an effect that an earlier item installs. Teardown is LIFO. If item *i* fails through `?`, the `?` fires before item *i* is entered, and the normal unwind of items *0..i-1* runs their `exit(false)` or `close()` (§4.7.2, *Catchable unwind*; §5.5, *Multiple resources*).

The rightmost item is the innermost. In `with a, b { body }`, `b` is inside `a`: an operation of `b` that forwards reaches `a` first (§4.7.1, *The clause row*), and `b` wins over `a` for an effect that both handle. The clause row of each item is checked where the item is installed. The row `R_a` of `a` is checked against the row of the enclosing code. The row `R_b` of `b` is checked against the row of the enclosing code plus the effect that `a` handles.

All forms can appear in the same comma-separated `with`:

```blink pending
with mock_db(fixtures), fs.open("x.txt")? as f {
    // mock_db provides DB handler, f is a Closeable file handle
}

with mock_db(fixtures), db.transaction()? {
    // mock_db provides DB handler, the transaction opens its session on it
}

with pg_connect(url)?, db.transaction()? {
    // pg_connect(url)? installs the DB handler; db.transaction()? opens a session on it
}
```

#### Interaction with structured concurrency

Scoped resources respect structured concurrency boundaries. A `Closeable` bound in a `with...as` cannot be sent to a spawned task (it would escape the scope):

```blink pending
fn bad_example() ! FS, Async {
    with fs.open("data.txt")? as file {
        async.scope {
            async.spawn(fn() {
                fs.read_all(file)  // error[E0601]: closeable `file` escapes scope
            })
        }
    }
}
```

If concurrent tasks need the resource, open it outside or pass the data:

```blink
fn good_example() ! FS, Async {
    let data = with fs.open("data.txt")? as file {
        fs.read_all(file)?
    }
    async.scope {
        async.spawn(fn() { process(data) })
    }
}
```

---

### 4.7.1 Handler Type System

`Handler[E]` is a compiler-known generic type parameterized by an effect. It is the type of values produced by `handler E { ... }` expressions. At the source level, `Handler[E]` is a single type constructor. A handler type is `Handler[E]` or `Handler[E ! R]`, where the optional `! R` is the clause row (see *The clause row* below).

#### Type identity

`Handler[E]` is parameterized by a concrete effect. `Handler[DB]`, `Handler[IO]`, and `Handler[Net.Connect]` are distinct types. `Handler[DB]` and `Handler[DB ! IO.Log]` also differ, because the clause row is part of the type. The type parameter must be a declared effect — `Handler[Int]` is a compile error:

```
error[InvalidHandlerTypeParam]: invalid handler type parameter
 --> app.bl:3:10
  |
3 | let h: Handler[Int] = ...
  |                ^^^ `Int` is not an effect
  |
  = note: Handler[E] requires E to be a declared effect
```

#### The clause row

A handler type is `Handler[E]` or `Handler[E ! R]`. `R` is the **clause row**: the effects that the operation bodies of the handler perform outside the handler. `Handler[E]` means that `R` is empty. `R` is a concrete effect row, written as on a function type (§4.15.1): one effect bare, and two or more as `Handler[E ! (A, B)]`. The `]` ends `R`. In a parameter type it can also be `_` (§4.15.2). The compiler infers `R` for a `handler E { ... }` expression.

`R` is part of the type, in the way the row of a function type is part of that type. A value of type `Handler[E ! R1]` fits where `Handler[E ! R2]` is expected only if every effect of `R1` except `Arena` is in `R2`. This is the same rule as for function types (§4.15.1). `Handler[DB]` fits where `Handler[DB ! IO.Log]` is expected. The reverse is a type error. Projection (*Effect projection* below) keeps `R`.

**What `R` holds.** The body of an operation does not get `E` added to its row. Each of these performs `E` outside the handler, and `E` goes in `R`:

- `default.op(args)` in an operation body.
- A call through the handle of `E` in an operation body. A handler does not handle its own operations (below), so such a call reaches the same place as `default.op(args)`.
- An omitted primitive operation. It forwards as if `default.op(args)` were written (below).

An omitted derived operation adds nothing, because its body runs at the call site. A call that an operation body makes through another effect, such as `io.log`, also goes in `R`. It reaches the handlers in force where the operation runs. Handlers of other effects stay in force.

**Where a forward goes.** A forward is a `default.op(args)` call, a call through the handle of `E` in an operation body, or an omitted primitive operation. A forward reaches the handler in force for `E` at the `with` that installed this handler. A handler value that leaves the block where it was built forwards to the handler in force where it is installed, not where it was built.

**Charge at the `with`.** Let `h` have the type `Handler[E ! R]`. Then `with h { body }` needs `R` in the row of the enclosing code. That row is the row of the fn plus the effects that enclosing `with` items install. A missing effect is `UndeclaredEffect` (E0500) at the `with` item. A note points at the call in the operation body that performs the effect, such as the `default.op` call, or at the handler head for an omitted primitive operation. A function with no `!` in its signature therefore cannot reach a real effect through a handler (§4.1):

```blink
pub fn needs_print() ! IO.Print {
    io.println("x")
}

pub fn deleg() {
    let h = handler IO.Print {
        fn print(msg: Str) { default.print(msg) }
        fn print_no_nl(_msg: Str) { }
    }
    with h {            // error: `h` performs `IO.Print` outside the handler
        needs_print()
    }
}
```

```
error[UndeclaredEffect]: undeclared effect
  --> deleg.bl:10:10
   |
10 |     with h {
   |          ^ handler `h` performs `IO.Print` outside the handler
   |
  ::: deleg.bl:7:30
   |
 7 |         fn print(msg: Str) { default.print(msg) }
   |                              ------- this call forwards to the enclosing handler
   |
   = note: function `deleg` declares no effects
   = fix: add `IO.Print` to the signature:
   |
 5 | pub fn deleg() ! IO.Print {
   |                 +++++++++
```

**The note and the help.** When the effect comes from a foreign call that the handler's operation bodies make, the note traces the missing effect to that binding and the audit key that assumes its row (§4.5, *Proven and assumed rows*). The help for a handler body names the clause row, written as a `Handler` type, and does not name the fn that builds the handler. The fix line prints the whole missing row on one line, ready to paste. On a fn's `!` list the row is bare. Inside a `Handler` type, a row of two or more effects is in parentheses (§4.15.1). In the example, the program's own module `store` is a driver over a C database library. Its clause row is `Handler[DB ! (FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand)]`, because the C library opens files, takes locks, waits on a busy lock and may call `random()`:

```blink
import std.db
import store

fn count_users(conn: store.Connection) -> Result[Int, DBError] ! FS.Read, FS.Write {
    with conn {                  // error: `conn` performs `FS.Delete, Time.Read, Time.Sleep, Rand`
        db.query_one(t"SELECT count(*) FROM users")
    }
}
```

```
error[UndeclaredEffect]: undeclared effect
 --> users.bl:5:10
  |
5 |     with conn {
  |          ^^^^ handler `Connection (store)` performs `FS.Delete, Time.Read, Time.Sleep, Rand` outside the handler
  |
  = note: `FS.Delete` comes from `raw_open (store)`, a foreign call whose row is assumed under audit `STORE-001`
  = note: function `count_users` declares `FS.Read, FS.Write`
  = help: the clause row of `Connection (store)` is `Handler[DB ! (FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand)]`
  = fix: write the whole row on the fn: `! FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand`
```

`! FS, Time.Read, Time.Sleep, Rand` is a legal superset and also satisfies the `with`. The fix line writes the leaves. `with store.connect(p)? { }` is charged the same row. A test under `with mock_db(...)` is charged no `FS`, because the mock handler has an empty clause row.

A handler for another driver follows the same rule. A libpq driver talks to a server, so its clause row is `Net.Connect`:

```blink
impl Scoped for PgConnection {
    type Context = Handler[DB ! Net.Connect]

    fn enter(self) -> Handler[DB ! Net.Connect] {
        pg_handler(self.conn)
    }

    fn exit(self, ok: Bool) ! Net.Connect {
        pq_finish(self.conn)
    }
}
```

When the declared return type of a factory is narrower than the row that the handler expression has, the type mismatch carries a fix. The fix writes the inferred row in the declared type:

```
error[TypeError]: mismatched types
 --> db.bl:1:30
  |
1 | fn logging_db(label: Str) -> Handler[DB] {
  |                              ^^^^^^^^^^^ expected `Handler[DB]`, found `Handler[DB ! (DB, IO.Log)]`
  |
  = note: the operations of this handler perform `DB, IO.Log` outside the handler
  = fix: write the row in the declared type: `Handler[DB ! (DB, IO.Log)]`
```

#### First-class values

Handlers are full first-class values. They can be stored in variables, struct fields, collections, closures, passed as arguments, and returned from functions:

```blink
// Store in a variable
let h: Handler[DB] = mock_db(test_data)

// Store in struct fields
type TestEnv {
    db: Handler[DB]
    io: Handler[IO]
}

// Store in collections
let handlers: List[Handler[DB]] = [mock_db(data1), mock_db(data2)]

// Return from functions
fn make_handler(config: Config) -> Handler[DB] {
    handler DB {
        fn read(query: Template[DB]) -> Result[List[Row], DBError] {
            run_query(config.connection, query)
        }
        fn write(query: Template[DB]) -> Result[(), DBError] {
            run_mutation(config.connection, query)
        }
        fn admin(query: Template[DB]) -> Result[(), DBError] {
            if config.allow_admin {
                run_admin(config.connection, query)
            } else {
                Err(DBError.PermissionDenied("admin disabled"))
            }
        }
    }
}

// Pass as function argument
fn run_with(h: Handler[DB ! _]) ! _ {
    with h {
        do_work()   // do_work has the row `! DB`; `with h` discharges DB
    }
}
```

Here `run_with` takes any handler for `DB`. The clause row of the argument becomes part of the row of the call (§4.15.2, *Handler parameters*).

A handler value can be stored beyond the scope that created it. It never becomes a dangling reference.

#### Effect projection

A `Handler[E]` where `E` is a parent effect can be used where a `Handler[E.Sub]` is expected. The compiler converts it implicitly to a handler for the sub-effect:

```blink
fn read_only_test(h: Handler[DB.Read]) ! DB.Read {
    with h {
        let rows = db.query(t"SELECT * FROM users")?
    }
}

let full: Handler[DB] = mock_db(data)
read_only_test(full)  // OK: DB converts to DB.Read
```

This is not subtyping. The conversion is implicit at the call site. The resulting handler handles only the operations of `E.Sub`.

Projection only works in one direction. A `Handler[DB.Read]` cannot be used where `Handler[DB]` is expected — the handler is missing `write` and `admin` operations:

```
error[InsufficientHandlerCoverage]: insufficient handler coverage
 --> test.bl:5:15
  |
5 | run_full(read_handler)
  |          ^^^^^^^^^^^^ expected `Handler[DB]`, found `Handler[DB.Read]`
  |
  = note: `Handler[DB]` requires operations: read, write, admin
  = note: `Handler[DB.Read]` only provides: read
```

#### Completeness and auto-delegation

Handlers may be **partial**: a handler can omit operations of its effect. An operation that has no body in the effect declaration is a **primitive operation**. An operation that has a body in the effect declaration is a **derived operation** (the `Net.Connect` verbs in §4.4.1 are derived operations over the primitive `request`). An omitted primitive operation forwards to the enclosing handler as if `default.op(args)` were written. The forward performs the effect outside the handler, so the effect is in the clause row (*The clause row* above). A handler that forwards, or whose operation bodies call other effects, has that row in its type:

```blink
fn logging_db(label: Str) -> Handler[DB ! (DB, IO.Log)] {
    handler DB {
        fn read(query: Template[DB]) -> Result[List[Row], DBError] {
            io.log("{label}: read {query}")
            default.read(query)  // explicit delegation
        }
        // write and admin omitted — auto-delegate to enclosing handler
    }
}
```

The compiler desugars the above as if `write` and `admin` were defined with `default.write(query)` and `default.admin(query)` respectively. Explicit `default.op(args)` remains available for custom delegation logic (e.g., logging before forwarding, as shown for `read` above).

**Derived operations.** A call to an operation goes to the innermost handler of its effect. If that handler implements the operation, its body answers. If the handler omits a derived operation, the body from the effect declaration runs at the call site, with the same handlers in force. The calls that this body makes through the effect's handle therefore reach the same innermost handler. The body does not run as an operation of that handler, so the rule that a handler does not handle its own operations (below) does not apply to it. Only an omitted primitive operation forwards to the enclosing handler.

```blink
import std.http.{NetError, Request, Response}

fn mock_net(responses: Map[Str, Str]) -> Handler[Net.Connect] {
    handler Net.Connect {
        fn request(req: Request) -> Result[Response, NetError] {
            match responses.get(req.url) {
                Some(body) => Ok(Response.new(200, body))
                None => Err(NetError.ConnectionRefused("mock: no response for {req.url}"))
            }
        }
        // get, post, ... omitted: their bodies run and call this handler's request
    }
}

fn logging_get() -> Handler[Net.Connect ! (Net.Connect, IO.Log)] {
    handler Net.Connect {
        fn get(url: Str) -> Result[Response, NetError] {
            io.log("GET {url}")
            default.get(url)
        }
        // request omitted: forwards to the enclosing handler
    }
}

fn main() ! Net, IO {
    with logging_get() {
        with mock_net(Map.new()) {
            net.get("https://example.com")   // mock_net answers; logging_get does not run
        }
    }
}
```

In `main`, the innermost `Net.Connect` handler is `mock_net`. It omits `get`, so the `get` body from the effect declaration runs, and its `net.request(...)` reaches `mock_net`. The program does not search the outer handlers for a `get` clause, so `logging_get` does not run. The innermost handler alone decides what a derived operation does.

**A derived operation performs only its own effect.** The body of a derived operation runs at the call site, so the caller must hold every effect that the body performs. A caller that holds `! Greet.Say` holds only that sub-effect: children are independent capabilities (§4.3). An operation declaration has no `!` row. A derived operation body therefore may perform only the leaf sub-effect it is declared in. A call through any other effect is `DerivedOpForeignEffect` (E0557). This holds for a built-in effect such as `IO.Log`, for another user effect, and for a sibling sub-effect under the same root. The compiler charges nothing to the handler or to the `with`. A handler that implements the operation itself can use other effects, through its clause row (*The clause row* above).

```blink
effect Counter {
    effect Get {
        fn get() -> Int
    }
}

effect Greet {
    effect Say {
        fn name() -> Str
        fn hello() -> Str {
            "hello {greet.name()} {counter.get()}"   // error: `Counter.Get` is not `Greet.Say`
        }
    }
    effect Loud {
        fn shout(s: Str) -> Str
    }
}
```

```
error[DerivedOpForeignEffect]: derived operation `Greet.Say.hello` performs `Counter.Get`
  --> greet.bl:11:36
   |
11 |             "hello {greet.name()} {counter.get()}"
   |                                    ^^^^^^^^^^^^^ `Counter.Get` is not `Greet.Say`
   |
   = note: a derived operation body runs at the call site and may perform only the effect it is declared in, `Greet.Say`
   = help: move the logic to a plain function that declares the effects it performs
   = help: or make `hello` a primitive operation, with no body, and implement it in each handler; the clause row of a handler covers other effects
```

A call to `greet.shout(...)` in the body of `hello` is the same error, with the effect `Greet.Loud`. It has one more help line:

```
   = help: `Greet.Loud` is a different effect from `Greet.Say`, and may have no handler where `Greet.Say` is handled
```

The diagnostic has no `fix:` line, because the repair is a design choice. The two repairs are these. First, move the logic to a plain function with its own `!` row:

```blink
fn hello_logged() -> Str ! Greet.Say, IO.Log {
    io.log("greeting")
    greet.hello()
}
```

Second, make the operation primitive, and implement it in each handler. The clause row of the handler (§4.7) holds the other effect:

```blink
effect Wave {
    effect Say {
        fn name() -> Str
        fn hello() -> Str
    }
}

fn logging_wave() -> Handler[Wave.Say, IO.Log] {
    handler Wave.Say {
        fn name() -> Str { "bob" }
        fn hello() -> Str {
            io.log("greeting")
            "hello bob"
        }
    }
}
```

`default` is a contextual name, not a keyword. In the body of a handler operation, `default.op(args)` delegates to the handler in force for the effect at the `with` that installed this handler (see *The clause row*). Elsewhere, including in a closure written inside an operation body, an unshadowed use of `default` is a compile error (E0544). A local binding named `default` shadows it.

```blink
effect Audit {
    effect Log {
        fn record(msg: Str)
    }
}

fn log_it() ! Audit.Log {
    default.record("x")   // error: not in a handler operation
}
```

```
error[DefaultOutsideHandlerOp]: `default` is only valid inside a handler operation body
 --> audit.bl:8:5
  |
8 |     default.record("x")   // error: not in a handler operation
  |     ^^^^^^^
  |
  = help: `default` forwards to the handler in force for the effect at the `with` that installed the enclosing operation's handler
  = help: to call the effect from ordinary code, use its handle: `audit.record("x")`
```

The second help line shows the call through the effect's handle (§4.4), built from the handle and the operation of the call. When the compiler cannot build it, the line says: "Outside an operation, call the effect operation directly through its handle, or move this call into a handler operation." There is no machine-applicable fix: a call through the handle goes to the innermost handler, so it does not do the same thing as a delegation.

**The default body of a built-in operation is not a function that user code calls.** A built-in effect operation has a default body in the standard library, and that body makes the real foreign call. User code cannot name it or call it, and a use of it is a compile error. A handler reaches the real body in one way: `default.op(args)` in an operation body. So a handler can wrap the real call, and no other code can skip the handler to reach it.

```blink
fn under_root(root: Str) -> Handler[FS.Read] {
    handler FS.Read {
        fn stat(p: Str) -> Result[FileInfo, FsError] {
            default.stat("{root}/{p}")    // the real stat, from the handler in force outside this one
        }
    }
}
```

A closure body is not a handler operation body, even when the closure is written inside one. `default` in such a closure is E0544, whether or not the closure outlives the operation. The message names the closure:

```blink
with handler Audit {
    fn record(msg: Str) {
        msg.split("\n").for_each(fn(l) { default.record(l) })   // error: inside a closure
    }
} {
    audit.record("a\nb")
}
```

```
error[DefaultOutsideHandlerOp]: `default` is not valid inside a closure, even in a handler operation
 --> audit.bl:3:42
  |
3 |         msg.split("\n").for_each(fn(l) { default.record(l) })   // error: inside a closure
  |                                          ^^^^^^^
  |
  = help: a closure body is not an operation body; call `default.record` in the operation body itself
  = help: a closure that runs while the operation runs can call `audit.record(l)`, which reaches the same handler
```

The second help line follows from the next rule. There is no machine-applicable fix, because a closure that runs after the operation has returned does not reach the same handler.

**A handler does not handle its own operations.** While an operation body of a handler runs, that handler is not in force for the effect it handles. Every call through the effect's handle made while the body runs reaches the handler in force for the effect at the `with` that installed this operation's handler. This holds whether the call is written in the body, in a closure that the body calls, or in a function that the body calls. Handlers of other effects stay in force. In an operation body, `audit.record(m)` and `default.record(m)` therefore do the same thing, and the closure above can be written as:

```blink
with handler Audit {
    fn record(msg: Str) {
        msg.split("\n").for_each(fn(l) { audit.record(l) })   // reaches the outer handler
    }
} {
    audit.record("a\nb")
}
```

When the operation returns or panics, the handler is in force again. A closure that runs after the operation has returned performs its effects with the handlers in force where it is called (§4.15.4). If no outer handler implements the operation, the call panics, as below.

Auto-delegation means a handler that only overrides `read` is still a complete handler for `DB`. Its type is `Handler[DB ! DB]`, because the omitted `write` and `admin` forward. The type system does not track which operations a handler omits. It tracks only the clause row. At runtime, an omitted primitive operation goes to the nearest enclosing handler that implements it.

When no enclosing handler implements the operation, the operation panics. This happens when a partial handler omits it and no outer handler implements it, or when a handler calls `default.op(args)` with no outer handler. For a user effect, the compile-time check at the roots (§4.6 *Unhandled user effects*, §2.20) sees the forward, because the clause row of the partial handler holds the effect. The `with` of such a handler is an error at a root that has no outer handler for the effect:

```blink
effect Cache {
    fn get(key: Str) -> Option[Int]
    fn put(key: Str, value: Int)
}

fn read_only_cache() -> Handler[Cache ! Cache] {
    handler Cache {
        fn get(key: Str) -> Option[Int] { None }
        // put omitted -- auto-delegates, and no outer handler implements it
    }
}

fn main() {
    with read_only_cache() {   // error E0539: `Cache` is not discharged outside this handler
        cache.put("hits", 1)
    }
}
```

The run-time rule stays: a call that reaches no handler panics.

The operation never returns and never produces a default value, whatever its return type, `-> Never` included. The panic message contains the operation as a program calls it, `<handle>.<op>` (for example `cache.put`; handles are described in §4.4). The rest of the message and the source location are not specified, so a test matches on the operation: `assert_panics(matching: "cache.put") { ... }` (§2.20).

#### Whole-handler effects: `@handle_all`

For most effects, a partial handler is correct code: `logging_db` above changes `read` and keeps the enclosing handler for the rest. For some effects, all operations are views of one resource. The three `Rand` operations read one random stream, the `Time` operations read one clock, and the `IO.Read` operations read one input stream. A handler that answers some of these operations and forwards the rest mixes two streams or two clocks. Only the author of the effect knows which kind of effect it is, so the author marks it:

```blink
@handle_all
effect Dice {
    fn roll(sides: Int) -> Int
    fn coin() -> Bool
}
```

`@handle_all` attaches to an effect declaration. It covers the sub-effects of the effect too. It can also mark a nested sub-effect, and then it covers only that sub-effect. The stdlib marks `Rand` (§4.4.7), `Time` (§4.3) and `IO.Read` (§4.4.9), and no other effect.

When a handler expression for a marked effect omits a primitive operation of the effect that it handles, the compiler gives the warning `PartialHandler` (W0545). A derived operation never counts, because the effect declaration supplies its body. A handler for a sub-effect counts only the operations of that sub-effect. A handler for a parent effect counts the operations of a marked sub-effect only if it implements one or more of them: a `handler IO { ... }` that implements only `print` gets no warning, and one that implements `read_line` but not `read_bytes` does. The warning is about the handler expression, so it fires in all code, not only in tests:

```blink
fn always_high() -> Handler[Rand ! Rand] {
    handler Rand {
        fn int(lo: Int, hi: Int) -> Int { hi }
    }
}
```

```
warning[PartialHandler]: handler for `Rand` does not implement `float`, `bytes`
 --> dice.bl:2:5
  |
2 |     handler Rand {
  |     ^^^^^^^^^^^^ `Rand` is marked `@handle_all`
  |
  = note: omitted operations go to the enclosing handler, which reads a different random stream; in a test that is the runner's seeded stream (§8.10.4), not this handler's
  = note: `default.float()` answers from the outer handler; if this handler answers `int` from its own state, answer `float` from the same state
  = help: implement them, or forward on purpose: `fn float() -> Float { default.float() }`
```

The second note is the same for every marked effect. The compiler fills in one omitted operation and one operation that the handler implements: "`default.<op>()` answers from the outer handler; if this handler answers `<other op>` from its own state, answer `<op>` from the same state." When the omitted operation returns an opaque type (§2.12.2), the help also names the `pub` type-scoped functions that build that type. The compiler takes these names from the return type, so no list per effect exists. They are the functions that the `PrivateItemAccess` help (E1003) names for that type. An operation that returns a type that is not opaque, such as `Int` or `Bytes`, adds no such line.

`Time` is the case that needs this line. A `Time` handler that answers `read` and omits `monotonic`:

```blink
fn fixed_clock() -> Handler[Time ! Time.Read] {
    handler Time {
        fn read() -> Instant { Instant.from_epoch_secs(0) }
        fn sleep(_d: Duration) { }
    }
}
```

```
warning[PartialHandler]: handler for `Time` does not implement `monotonic`
 --> clock.bl:2:5
  |
2 |     handler Time {
  |     ^^^^^^^^^^^^ `Time` is marked `@handle_all`
  |
  = note: `default.monotonic()` answers from the outer handler; if this handler answers `read` from its own state, answer `monotonic` from the same state
  = help: build the reading with `Monotonic.from_offset(d)` (§3.2.3), or forward on purpose: `fn monotonic() -> Monotonic { default.monotonic() }`
```

In a test, the forward goes to the root `Time` handler. A test block holds it (§2.20), so `default.monotonic()` reads the real clock, which is not the clock of this handler. A test that needs one clock answers `monotonic` from the same state. The fix itself does not change. It stays `default.op(args)`, and the help only says which way to answer.

To silence the warning, write the operation. Any body counts: `default.op(args)` to forward on purpose, a constant, or a panic. An explicit `default.op(args)` gives the same program as the omitted operation. `@allow(PartialHandler)` on a function and the `[lints]` table also work (§4.16.8).

The diagnostic carries a machine-applicable fix. The fix adds each missing operation with the exact signature from the effect declaration and the body `default.op(args)`. It uses the operation signature (`fn int(lo: Int, hi: Int) -> Int`), not the stdlib wrapper (`rand.int(r)`). For the handler above, the fix adds:

```blink
        fn float() -> Float { default.float() }
        fn bytes(n: Int) -> Bytes { default.bytes(n) }
```

#### Generic handler parameters

In v1, handler type parameters must be concrete effects: `Handler[DB]`, `Handler[IO]`, `Handler[Net.Connect]`. Effect-kinded generic parameters (e.g., `fn foo[E: Effect](h: Handler[E])`) are deferred to v2, alongside named effect variables.

---

### 4.7.2 Scoped Trait — Scoped Blocks

Records in `decisions/` and DECISIONS.md cite this section by its earlier number, 4.6.3.

The `Scoped` trait provides a general mechanism for types that need enter/exit semantics around a block of code. It lets a type accept a block without new syntax for each API.

```blink
trait Scoped {
    type Context

    fn enter(self) -> Self.Context ! _
    fn exit(self, ok: Bool) ! _
}
```

Both methods have an impl-chosen row (§4.15.2): each impl declares the effects of its `enter` and `exit`.

**`enter()`** is called before the block body executes. Its return value is bound via `as` (or discarded if `as` is absent). If `Context` is `Handler[E]`, the return value is also installed as the handler for `E` (see *Scoped effect handlers* below). **`exit(ok)`** is called after the block body completes — `ok` is `true` for normal completion, `false` for any **catchable unwind** (see below).

#### Catchable unwind

`exit(self, false)` runs on every exit path that terminates at a runtime-defined catch boundary. The set is closed and exhaustively defined:

| Path | `ok` value |
|------|-----------|
| Normal block completion | `true` |
| `?` propagation | `false` |
| `return` from enclosing function | `false` |
| Assertion failure (`assert`, `assert_eq`, `assert_ne`, `assert_matches`) | `false` |
| `skip()` in a test block | `false` |
| Expected panic caught by `assert_panics` (the *armed* boundary, §2.20) | `false` |
| Panic caught by the case frame of `std.testing.for_each` (§8.10.2) | `false` |
| Panic caught by the request frame of the built-in `Net.Listen` handler (§4.4.2 *A panic in a request*) | `false` |
| Panic in a spawned task, when one of these frames is around its `async.scope` (§4.13 *A panic in a task*) | `false` |
| A task or the body of an `async.scope` that its scope stops (§4.13 *Where a stopped task stops*) | `false` |
| Uncaught panic (`panic()`, arithmetic overflow, OOB index) outside a runtime catch frame, or a fatal runtime error | *bypasses `exit()` entirely* |

A failed assertion in the cleanup that runs on any of these paths can change the test result. *Cleanup that fails an assertion*, below, gives the rule.

A **fatal runtime error** is a fault the runtime cannot recover from: OOM, stack overflow, foreign code that ends the process, or a fault in a check inside the runtime that has no site in Blink code (§2.20, *A fault that the runtime raises*). The runtime ends the process at once. Nothing unwinds, and no `exit()` or `close()` runs.

The runtime catch frames are the test runner's per-test boundary, the `?`/`return` desugar, and — within a test only — the boundary armed by an `assert_panics` block (§2.20) and the frame that the test runner puts around each case of `std.testing.for_each` (§8.10.2). Outside a test there is one more: the request frame that the built-in `Net.Listen` handler puts around each request (§4.4.2 *A panic in a request*). It turns a panic into a call of `error_handler` with `HandlerPanic`, and the server goes on. The case frame records a panic in its case as `panicked` and the loop goes on. An enclosing `assert_panics` block does not see that panic. The case frame belongs to the test runner, the request frame belongs to the runtime, and user code cannot create a frame of its own. The set of runtime catch boundaries is **exhaustively defined by this spec and cannot be extended by user code**. Introducing user-level panic recovery (e.g., `recover`, `catch_panic`) would require a separate spec amendment that re-evaluates `exit()`/`close()` semantics under the new boundary set.

**A panic hook is not a catch boundary.** A hook installed with `on_panic` (§2.20) runs at the panic point. It cannot return, no frame unwinds, and no `exit()` or `close()` runs. So the last row of the table above holds with a hook, too: the hook only replaces the default report and the exit code (101).

**Amendment — `assert_panics` extends the catchable-unwind set (compiler-managed, not user-extensible).** Be precise about what changed: outside a test, a real `panic()` does *not* unwind to any in-process catch frame, except the request frame of the built-in `Net.Listen` handler — it terminates the process and bypasses `exit()`/`close()` (the last row above). `assert_panics` (§2.20) genuinely *adds* a new catch boundary: within the dynamic extent of its block, a panic is caught and converted to a test pass/fail rather than terminating the process. This boundary is **compiler-managed and test-only** — only an `assert_panics` block arms it, is rejected outside a test (E0833), is not nestable (E0834), and exposes **no user-nameable symbol** (there is no `recover`/`catch_panic` a user can call). It therefore does not extend the set of catch boundaries reachable by *user code*; the user-extensible set remains empty, and the fence above holds.

The `panic: Never` typing claim (§2.20, *`panic()` Function*) is preserved: the `assert_panics` construct has type `()`, its body is a recognized block (not a reified `fn` value), and the `matching:` argument binds nothing into user scope — so no user expression acquires a type that witnesses the panic. As with `Scoped.exit(false)` itself, the cleanup that runs during an armed-panic unwind cannot receive the panic value, cannot inspect any discriminant beyond `ok: Bool`, cannot suppress the unwind, and cannot rescue the test.

The cleanup asymmetry is intentional and must be read carefully: an **armed** (expected) panic runs in-scope `exit(false)`/`close()`; an **unarmed/uncaught** panic still terminates and bypasses them. A resource opened inside an `assert_panics` body is therefore released on the expected panic, whereas the same panic escaping a plain test body is not — armed test boundaries are controlled, like `skip()`, and uncaught divergence is not.

**Concurrency.** Each test and each task has its own armed state. An `assert_panics` block catches a panic of the task that runs the block. It catches a panic of a spawned task only if the `async.scope` of that task opened inside the block: the panic then goes on in the task that opened the scope, and so it reaches the block. A block never catches a panic of another test, or of a task whose scope is outside the block. §4.13 *A panic in a task* has a test for each case. This is normative, not implementation-defined.

**Cleanup that itself panics during an armed unwind.** If an in-scope `exit(false)`/`close()` *itself* panics while unwinding an armed expected panic, the original body panic remains "the expected panic" for `matching:` (E0832) purposes and stays load-bearing as the test's result and unwind cause; the cleanup fault surfaces as a **secondary `warning`-severity `E0824`** on the **same trace frame** (the test runner records it in the per-test record's `cleanup_warnings[]`, additive to the original status — see E0824, §5.5), not as a separate failing record. The panicking cleanup body's own control flow is abandoned at the panic point; remaining LIFO handlers still run (`continue-drain`, per line below). In this rule, *cleanup fault* means a panic. A failed assertion in a cleanup follows the next rule. A deadlock panic in a cleanup is a cleanup fault only during an unwind by a panic, a failed assertion or a `skip()`, or in a stopped task. After `?` or `return` it is the result of the test (§4.13 *A deadlock in a cleanup*).

**Cleanup of a stopped task.** The cleanups of a stopped task are part of the unwind that stopped it. So this rule and the next one apply to them, with the outcome that stopped the scope as the first outcome. A panic or a failed assertion in the *body* of another task is not a cleanup fault: it goes in `other_panics` (§8.10 *Other panics*).

**Cleanup that fails an assertion.** A failed `assert`, `assert_eq`, `assert_ne`, `assert_matches` or (in a debug build) `debug_assert` in `exit(false)`/`close()` is the test's first failure, unless the unwind already carries a failure. An assertion failure and an E0832 mismatch are failures. An expected panic that `assert_panics` catches, and `skip()`, are not failures. So:

- If the unwind carries no failure, the cleanup assertion fails the test. This holds for normal completion, `?`, `return`, `skip()`, and an expected panic that `matching:` accepts. The record is `failed` and its payload is the cleanup assertion, with its span, message and values. A `skip()` reason is dropped.
- If the unwind already carries a failure, that first failure stays the result. The later cleanup assertion is a `warning`-severity `E0824` entry in `cleanup_warnings[]`. The entry has the same shape as for a panic: `code` and `message`. The message holds the full text of the assertion failure.

Remaining LIFO handlers still run in both cases.

```blink
import std.testing

type Lease { held: Bool }

impl Closeable for Lease {
    fn close(self) {
        assert(!self.held, "lease still held")
    }
}

test "close fails after an expected panic" {
    assert_panics(matching: "boom") {
        with Lease { held: true } as _l {
            panic("boom")
        }
    }
    // failed: payload "lease still held"; no E0824 entry
}

test "close fails after a skip" {
    with Lease { held: true } as _l {
        testing.skip("later")
    }
    // failed: payload "lease still held"; the skip reason is dropped
}

test "the first failure stays the result" {
    with Lease { held: true } as _l {
        assert_eq(1, 2)
    }
    // failed: payload is the assert_eq; "lease still held" is an E0824 entry
}

test "a mismatch stays the result" {
    assert_panics(matching: "zzz") {
        with Lease { held: true } as _l {
            panic("boom")
        }
    }
    // failed: E0832; "lease still held" is an E0824 entry
}
```

A `close` that calls `panic("leak")` instead of asserting is a cleanup fault. In the first test the result is then `passed`, with an E0824 entry.

This rule is uniform across `Scoped.exit()` and `Closeable.close()` (§5.5) — every catchable structured unwind runs registered cleanup; uncaught divergence does not.

#### Block semantics

`Scoped` blocks have block semantics, not closure semantics:

- `?` propagates errors to the **enclosing function's** `Result` return type
- `return` exits the **enclosing function**, not just the block
- Variables from the enclosing scope are directly accessible (no capture)

This is the same behavior as `async.scope { }` — the block runs in the caller's context, not in a separate closure scope.

#### Usage

```blink pending
// With binding — Context is meaningful
with db.transaction()? as tx {
    db.execute(t"INSERT INTO orders ...")?
}

// Without binding — the Context is discarded
with metrics.timer("request_duration") {
    handle_request()?
}

// As an expression
let result = with db.transaction()? {
    db.query_one(t"SELECT count(*) FROM users")?
}
```

#### Implementing Scoped

Any type can implement `Scoped`. A scoped value gets all its state when it is built: `enter()` declares plain `self`, which is a copy (§3.6), so it cannot pass new state to `exit()`. Put the build in a function, and call that function in the `with` item. Step 1 of the *Order* below evaluates the item right before `enter()`, so each `with` gets a new value:

```blink
pub type Timer {
    label: Str
    start: Instant
}

pub fn timer(label: Str) -> Timer ! Time.Read {
    Timer { label: label, start: time.read() }
}

impl Scoped for Timer {
    type Context = ()

    fn enter(self) -> () {}

    fn exit(self, ok: Bool) ! Time.Read, IO.Log {
        let elapsed = self.start.elapsed()
        io.log("{self.label}: {elapsed} (ok={ok})")
    }
}

// Usage
with timer("db_query") {
    db.query(t"SELECT * FROM large_table")?
}
```

Nested items are correct for the same reason. In `with timer("a") { with timer("b") { } }`, each value is built right before its own `enter()`, and the two `exit()` calls run in LIFO order.

A value that is stored and then goes into two `with` items runs `exit()` twice on one state. The scope lints (§5.5) warn about this: W0610 for a value that reaches no `with`, and W0611 for a value that reaches more than one.

`enter()` declares plain `self`, so it cannot write to `self`. An assignment such as `self.start = time.read()` is a parameter assignment, which is a compile error (§3.6). Inside `enter()` of a `Scoped` impl, that error's help text names the fix: set the field when the value is built, and build the value in the `with` item.

#### Closeable types are scoped values

A type that implements `Closeable` (§3.6) also implements `Scoped`, with these members:

- `type Context = Self`
- `enter(self)` returns `self`
- `exit(self, ok)` calls `self.close()`

The synthesized `exit` has the row of `close`. This impl counts for trait bounds: `T: Scoped` accepts a `Closeable` type. A `with` item of a `Closeable` type therefore follows the scoped-value rule of §4.7, and `as` binds the value itself.

A type that writes both `impl Closeable` and `impl Scoped` has two overlapping impls of `Scoped`. This is the ordinary overlapping-impl error. Its help text says "`Closeable` already provides `Scoped` for `T`".

`Handler[E]` has its own rule (§4.7). It does not implement `Scoped`, and it is not a scoped value. W0610, W0611 and E0601 do not apply to a `Handler[E]` item or to the name that `as` binds for it, and a program can store, pass and return a handler. This is different from a scoped effect handler: there the `Handler[E]` is the `Context` of a scoped value, and its binding follows *Interaction with async* below.

#### Scoped effect handlers

A `Scoped` type whose `Context` is `Handler[E]` is a **scoped effect handler**. The `with` block installs the handler that `enter()` returns, for the block body only. This joins an effect handler and a cleanup in one `with` item.

A database driver is a scoped effect handler for `DB`. `std.db` holds the `DB` interface and no driver; a driver comes from a package. The SQLite driver is the package `blinklang/sqlite`. The example below is part of that package. `sqlite_open`, `sqlite_handler` and `sqlite_close` are private functions of the package. The `@ffi` bindings under them declare their rows (§9.1, *Foreign Rows Inside a Built-in Effect's Handler*). `sqlite_open` returns `Result[Sqlite3, DBError]`, with `Err(ConnectionError(..))` when the open fails.

The handler is a driver handler (§4.4.4, *Driver handlers*), so its captures reach no shared cell. It has one connection, and it keeps the state of that connection in two `Channel`s with a buffer of 1. `free` holds a `()` while no session holds the connection. `state` holds a `ConnState` while no op runs on the connection: an op takes the state out with `recv`, uses it, and puts it back with `send`. A `Channel` is a synchronized object, so the handler is not homed, and each op of a task that waits for the connection waits in a Blink wait (§4.13). The wait in `free` has the pool limit (§4.4.4, *No free connection*). The wait in `state` has no limit, because an op holds the state only while it runs:

```blink pending
// the package blinklang/sqlite
import std.time.{Duration}

type Entry {
    Open(raw: RawStmt, owner: Int)    // owner: the slot of the session that made it, or 0
    Finalized
}

type ConnState {
    stmts: Map[Stmt, Entry]
    open: List[Int]    // the slots of the open session and its savepoints, outermost first
    next: Int          // the slot of the next session
    closed: Bool
}

pub type Connection {
    handle: Sqlite3
    free: Channel[()]
    state: Channel[ConnState]
    pool_timeout: Duration
}

impl Scoped for Connection {
    type Context = Handler[DB ! (FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand, State, Async)]

    fn enter(self) -> Handler[DB ! (FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand, State, Async)] {
        sqlite_handler(self.handle, self.free, self.state, self.pool_timeout)
    }

    fn exit(self, ok: Bool) ! FS.Read, FS.Write, FS.Delete, Async {
        let mut st = lock(self.state)
        if !st.closed {
            for (s, e) in st.stmts.entries() {
                match e {
                    Open(raw, _) => {
                        sqlite_finalize(raw)
                        st.stmts.insert(s, Entry.Finalized)
                    }
                    Finalized => {}
                }
            }
            sqlite_close(self.handle)
            st.closed = true
        }
        self.state.send(st)
    }
}

pub fn connect(path: Str, *, pool_timeout: Duration = Duration { nanos: 10000000000 }) -> Result[Connection, DBError] ! FS.Read, FS.Write, FS.Delete, Async {
    if pool_timeout <= Duration.nanos(0) {
        return Err(DBError.ConnectionError("pool_timeout must be more than zero, got {pool_timeout}; 0 does not mean \"no limit\""))
    }
    let handle = sqlite_open(path)?
    let free = channel.new[()](buffer: 1)
    free.send(())
    let state = channel.new[ConnState](buffer: 1)
    state.send(ConnState { stmts: Map.new(), open: [], next: 1, closed: false })
    Ok(Connection { handle: handle, free: free, state: state, pool_timeout: pool_timeout })
}

// the driver never closes `state`, so `recv` always gives a value
fn lock(state: Channel[ConnState]) -> ConnState ! Async {
    state.recv().unwrap()
}

// takes the connection; on Err the caller does not hold it and gives nothing back
fn checkout(free: Channel[()], limit: Duration) -> Result[(), DBError] ! Async {
    match free.recv_timeout(limit) {
        Value(_) => Ok(())
        Closed => Err(DBError.ConnectionError("connection is closed"))    // the driver never closes `free`
        TimedOut => Err(DBError.PoolTimeout("no free connection after {limit} (pool size 1)"))
    }
}
```

The clause row ends in `State` and `Async`. `State` is there because the `prepare` clauses of the handler call `Stmt.new()` (§4.4.10), and `Async` because the clauses wait on the two channels.

A program adds the package to blink.toml and imports it. The package `org/name` is imported as `import org.name` (§8.9.7). The `with` discharges `DB`. The enclosing fn declares the clause row that the package declares. `setup` is private, so its effective row gets `State` with no change to its signature (§4.16.1). A `pub fn` that holds the `with` writes `State` in its row too (E0552):

```blink pending
// blink.toml  [dependencies]  "blinklang/sqlite" = { git = "https://github.com/blinklang/sqlite.git", tag = "v0.1.0" }
import std.db
import blinklang.sqlite

fn setup() -> Result[(), DBError]
    ! FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand, Async {
    with sqlite.connect(":memory:")? {
        db.exec(t"CREATE TABLE users (name TEXT)")?
    }
    Ok(())
}
```

A driver package exports `connect`, and `connect` returns `Result[Connection, DBError]`, where `Connection` implements `Scoped` with a `Context` of `Handler[DB ! R]`. `connect` takes the keyword parameter `pool_timeout: Duration`, with a default of 10 seconds, and gives an error for zero or less (§4.4.4, *No free connection*). This is a convention for driver packages, not a rule the compiler checks. (Panel vote: 6-0. See [Database Driver Package rationale](../decisions/db-driver-package.md).)

The handler of a driver's connection owns the `Stmt` values that it makes (§4.4.10). It keeps them in the map of `ConnState`. `connect` makes the map, and the `state` channel holds it. `prepare` makes a token with `Stmt.new()` and adds it to the map, with the slot of the session that made it. `finalize` keeps the token in the map and marks it as finalized. Each op first checks that the connection is open, and an op on a session checks that the session is still open. An op with no session, such as `exec` or the `step` of a `Stmt` from an autocommit `prepare`, first waits in `free`, so that it never runs in the transaction of another task. So a write transaction that runs for longer than `pool_timeout` makes the ops of other tasks give `Err(DBError.PoolTimeout(..))`. A program with long transactions passes a larger limit. `close_session` takes the session out of `open` before it runs the SQL, so the session has ended even if `COMMIT` fails. A savepoint has the name `blink_sp_<slot>`, so `close_session` releases or rolls back the savepoint of its own session. Savepoints of one connection form a stack, so `open_session` opens a savepoint only under the innermost open session. Two tasks of one transaction that each open a nested block at the same time get `Err(ExecError("another savepoint is open in this transaction"))` for the second one. When a connection has closed, `check` gives `ConnectionError` before it looks at the session. This part of `sqlite_handler` shows `open_session`, `close_session`, `exec_on`, `exec`, `step` and `begin`. `sqlite_exec`, `sqlite_savepoint` and `sqlite_step` are private functions of the package. `sqlite_savepoint(handle, verb, slot)` runs `<verb> blink_sp_<slot>`:

```blink pending
// Err for a closed connection, or for a session that has ended
fn check(st: ConnState, s: Session?) -> Result[(), DBError] {
    if st.closed {
        return Err(ConnectionError("connection is closed"))
    }
    match s {
        None => Ok(())
        Some(s) => if st.open.contains(s.slot()) { Ok(()) } else { Err(ExecError("transaction has ended")) }
    }
}

// savepoints of one connection form a stack, so a new one opens only under the innermost
fn check_parent(st: ConnState, parent: Session?) -> Result[(), DBError] {
    check(st, parent)?
    match parent {
        None => Ok(())
        Some(p) => {
            if st.open.last() == Some(p.slot()) { Ok(()) } else { Err(ExecError("another savepoint is open in this transaction")) }
        }
    }
}

// the slot of the session that made s, or 0
fn owner(state: Channel[ConnState], s: Stmt) -> Int ! Async {
    let st = lock(state)
    let o = match st.stmts.get(s) {
        Some(Open(_, slot)) => slot
        _ => 0
    }
    state.send(st)
    o
}

fn outside_block(op: Str) -> Result[(), DBError] {
    panic("db.{op} outside a transaction block\n  = help: use `with db.transaction()? \{ }`; inside it, db.begin() opens a savepoint")
}

fn sqlite_handler(handle: Sqlite3, free: Channel[()], state: Channel[ConnState], limit: Duration)
    -> Handler[DB ! (FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand, State, Async)] {
    handler DB {
        fn open_session(parent: Session?) -> Result[Session, DBError] {
            if parent == None {
                checkout(free, limit)?        // waits while another session holds the connection
            }
            let mut st = lock(state)
            let slot = st.next
            let r = match check_parent(st, parent) {
                Err(e) => Err(e)
                Ok(_) => match parent {
                    None => sqlite_exec(handle, t"BEGIN")
                    Some(_) => sqlite_savepoint(handle, "SAVEPOINT", slot)
                }
            }
            match r {
                Ok(_) => {
                    st.open.push(slot)
                    st.next += 1
                    state.send(st)
                    Ok(Session.new(slot: slot))
                }
                Err(e) => {
                    state.send(st)
                    if parent == None {
                        free.send(())
                    }
                    Err(e)
                }
            }
        }
        fn close_session(s: Session, commit: Bool) -> Result[(), DBError] {
            let mut st = lock(state)
            match check(st, Some(s)) {
                Ok(_) => {}
                Err(e) => {
                    state.send(st)
                    return Err(e)
                }
            }
            // s ends here, with each savepoint opened under it, whatever the SQL below gives
            while st.open.last() != Some(s.slot()) {
                let _ = st.open.pop()
            }
            let _ = st.open.pop()
            let top = st.open.is_empty()
            let r = match (top, commit) {
                (true, true) => sqlite_exec(handle, t"COMMIT")
                (true, false) => sqlite_exec(handle, t"ROLLBACK")
                (false, true) => sqlite_savepoint(handle, "RELEASE SAVEPOINT", s.slot())
                (false, false) => match sqlite_savepoint(handle, "ROLLBACK TO SAVEPOINT", s.slot()) {
                    Ok(_) => sqlite_savepoint(handle, "RELEASE SAVEPOINT", s.slot())
                    Err(e) => Err(e)
                }
            }
            if top && r.is_err() {
                let _ = sqlite_exec(handle, t"ROLLBACK")    // the connection goes back with no open transaction
            }
            state.send(st)
            if top {
                free.send(())
            }
            r
        }
        fn exec_on(s: Session, sql: Template[DB]) -> Result[(), DBError] {
            let st = lock(state)
            let r = match check(st, Some(s)) {
                Ok(_) => sqlite_exec(handle, sql)
                Err(e) => Err(e)
            }
            state.send(st)
            r
        }
        fn exec(sql: Template[DB]) -> Result[(), DBError] {
            checkout(free, limit)?            // autocommit: waits while a session holds the connection
            let st = lock(state)
            let r = match check(st, None) {
                Ok(_) => sqlite_exec(handle, sql)
                Err(e) => Err(e)
            }
            state.send(st)
            free.send(())
            r
        }
        fn step(s: Stmt) -> Result[Int, DBError] {
            let auto = owner(state, s) == 0
            if auto {
                checkout(free, limit)?        // as for exec
            }
            let st = lock(state)
            let r = match check(st, None) {
                Err(e) => Err(e)
                Ok(_) => match st.stmts.get(s) {
                    Some(Open(raw, 0)) => sqlite_step(handle, raw)
                    Some(Open(raw, slot)) => {
                        if st.open.contains(slot) { sqlite_step(handle, raw) } else { Err(ExecError("transaction has ended")) }
                    }
                    Some(Finalized) => Err(ExecError("statement is finalized"))
                    None => Err(ExecError("statement belongs to another connection"))
                }
            }
            state.send(st)
            if auto {
                free.send(())
            }
            r
        }
        fn begin() -> Result[(), DBError] { outside_block("begin") }
        fn commit() -> Result[(), DBError] { outside_block("commit") }
        fn rollback() -> Result[(), DBError] { outside_block("rollback") }
        // query_on, query_one_on, execute_on and prepare_on follow exec_on, and
        // query, query_one, execute and prepare follow exec; prepare_on stores
        // Entry.Open(raw, s.slot()), and prepare stores Entry.Open(raw, 0).
        // bind, column, reset and finalize look up the token as step does
    }
}
```

The handler runs one op on the connection at a time, because each op holds the `ConnState` while it runs. That meets rule 4 of a driver handler: the tasks of one transaction can perform ops at the same time, and the second op waits in `recv` until the first one puts the state back. A token from a mock, or from the handler of another connection, is not in `stmts`, so the driver gives the first Err of §4.4.10. A finalized token stays in `stmts`, so a later operation on it gives `Err(ExecError("statement is finalized"))`.

**The exit sweep.** `exit()` runs after the handler is uninstalled (*Order* below), so it cannot call the handler. It reaches the state through `self.state`. The channel holds the one `ConnState`, so `exit()` takes the same state that the handler uses. It does not need to copy it. `recv` and `send` copy the map each time it crosses the channel (§4.13 *Channel operations*), so each op pays for a copy of the map.

The sweep runs before the close, because the native close fails while a statement is open. It finalizes each `Open` entry and writes `Entry.Finalized` for it, then sets `closed`. A second sweep over the same state sees `closed` and does nothing. The channels are made in `connect`, before `enter()`, so they do not break *Acquire before the block*: `enter()` hands nothing new to `exit()`. `exit()` does not close the channels. A task that still has the handler after the `with` gets `Err(ConnectionError("connection is closed"))`, and a `send` on a closed channel would panic. This is a convention for driver packages, like `connect`. The compiler does not check it. A finalized entry stays in the map for the life of the connection, because a later operation on it must get "statement is finalized". So the map grows by one entry per `prepare`.

When the `with` exits, the driver finalizes every `Stmt` that is still open. A `Stmt` kept past its `with` and used under the handler of a second connection gives `Err(ExecError("statement belongs to another connection"))`:

```blink pending
import std.db
import blinklang.sqlite

fn late(a: Str, b: Str) -> Result[(), DBError]
    ! FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand, Async, IO {
    let mut kept: Option[Stmt] = None
    with sqlite.connect(a)? {
        kept = Some(db.prepare(t"SELECT 1")?)
    }    // the driver finalizes the Stmt here
    with sqlite.connect(b)? {
        match kept {
            Some(s) => match s.step() {
                Ok(_) => {}
                Err(e) => io.println("{e}")    // prints: exec_error: statement belongs to another connection
            }
            None => {}
        }
    }
    Ok(())
}
```

A second `with` on the same `Connection` runs `exit()` a second time. The marks and `closed` make that safe. The sweep finds `closed` set, so it does nothing and the close does not run again, and the handler of the second `with` gives `Err(ConnectionError("connection is closed"))` for a new statement. W0611 (§5.5) still warns about the second `with`:

```blink pending
fn twice(path: Str) -> Result[(), DBError]
    ! FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand, Async, IO {
    let c = sqlite.connect(path)?
    with c {
        let s = db.prepare(t"SELECT 1")?
        s.step()?
    }    // exit: the sweep finalizes s, then the close runs
    with c {    // W0611
        match db.prepare(t"SELECT 1") {
            Ok(_) => {}
            Err(e) => io.println("{e}")    // prints: connection_error: connection is closed
        }
    }    // exit: closed is set, so no sweep and no second close
    Ok(())
}
```

**Order.** For `with expr { body }`:

1. Evaluate `expr`
2. Call `enter()`
3. Install the returned `Handler[E]`
4. Run `body`
5. Uninstall the handler
6. Call `exit(ok)`

Steps 5 and 6 run on every catchable unwind, as for every scoped value. `exit()` runs after the uninstall, with the outer handlers in place. A `db.*` call inside `exit()` therefore goes to the outer `DB` handler, not to the one this item installed. Use `self` in `exit()`.

**Typing rule.** The item discharges `E` from the effect row of the body. `enter()` and `exit()` are checked against the outer effect row. When `Context` is `Handler[E ! R]`, the outer row also holds `R` (§4.7.1, *The clause row*):

```
Γ ⊢ e : T    T : Scoped    T.Context ≡ Handler[E ! R]
Γ ⊢ body : U ! ρ ∪ {E}
───────────────────────────────────────────────
Γ ⊢ with e { body } : U ! ρ ∪ R ∪ eff(enter) ∪ eff(exit)
```

The rule applies only when `T.Context` normalizes to `Handler[E]` with a concrete `E` at the `with` site. In generic code such as `fn run[T: Scoped](t: T) ! _ { with t { } }`, `Context` is abstract: the item installs no handler and discharges no effect. `enter()` and `exit()` still run, and the compiler discards the `Context` or binds it to the `as` name. A `with` item is charged the row of its `enter` and `exit` impls when its type is concrete, and `_` when its type is a type parameter (§4.15.3). There are no effect-kinded generics in v1 (§4.7.1), so `E` is always concrete where the rule applies.

**Binding.** `with expr as name { }` installs the handler and binds `name` to the same `Handler[E]` value. `name` follows the scoping rules in *Interaction with async* below.

**Acquire before the block.** `enter()` declares plain `self`, which is a copy, so it cannot hand new state to `exit()`. A scoped effect handler therefore holds its resource from construction, like a `Closeable`. Build it in the `with` item, as `sqlite.connect` does above. Entering the same value in two `with` blocks runs `exit()` twice; W0611 (§5.5) warns about it.

A second `exit()` on a value whose resource is already released should do nothing, or should fail with a defined error. The stdlib's native handles do this: after `close`, a call on the handle returns an error such as `Err(ConnectionError("connection is closed"))`, not a use-after-free. The `Connection` above does this: the sweep marks each entry, and the `closed` field of its state guards the close. This is guidance for user impls, not a rule the compiler checks. `std.testing`'s `Cleanup` runs its action on each `exit()`, so a second entry runs the action a second time.

The clause row of the handler is part of `Context`. `Handler[DB]` here would claim that the driver performs nothing outside the handler, which is false for a driver that opens files. `":memory:"` does not change this: the row is a bound on every path of the driver, not a prediction for one call (§9.1, *Foreign Rows Inside a Built-in Effect's Handler*).

A failed acquisition uses `?` on the item: `with sqlite.connect(p)? { }`. The `?` fires before the scope is entered, so a failed open needs no cleanup.

#### `exit()` constraints

`exit()` is a finalizer, not a control flow mechanism. It **cannot**:

- **Inspect or suppress the unwind value** — `exit(self, ok: Bool)` receives only the success bit; it cannot read the panic message, the propagated error, or the `skip()` reason
- **Retry the block** — no mechanism to re-enter the block body
- **Transform the block's result** — `exit()` returns `()`, not a modified value
- **Replace errors** — if `exit()` itself panics on a catchable-unwind path, the original panic is preserved as the unwind cause; the test runner reports the original failure as the test's result, not the cleanup panic. The cleanup panic surfaces as a secondary `warning`-severity `E0824` (`CleanupPanickedDuringUnwind`) on the same trace frame, so the author can see the cleanup bug without losing the primary cause. The path has no primary cause when the block leaves by `?` or `return`, and then a deadlock panic in `exit()` is the test's result (§4.13 *A deadlock in a cleanup*). A failed assertion in `exit()` is not a panic: it fails the test unless the unwind already carries a failure, and then it is an E0824 entry (*Cleanup that fails an assertion*, above). On a stacked `with...as` chain, remaining handlers in the LIFO stack still run — the ordering matches the multi-cleanup test registrar decision's Q2 ruling (`continue-drain`, 6-0): short-circuiting would leak resources held by deeper-stacked handlers
- **Catch uncaught panics** — process-terminating panics bypass `exit()` entirely

Because `exit(false)` cannot observe *which* path triggered the unwind, handler authors must design `exit` to be safe under every catchable-unwind path. A handler that should commit on success and roll back on any failure pattern-matches on `ok`; a handler that always releases (timer, lock) ignores `ok`.

#### Interaction with async

`Scoped` bindings follow the same scoping rules as `Closeable` bindings (E0601, E0602). This includes the `Handler[E]` that `as` binds for a scoped effect handler: that handler uses a resource that `exit()` releases. A `Scoped` binding cannot be sent to a spawned task:

```blink pending
fn bad_example() -> Result[(), DBError] ! DB, Async {
    with db.transaction()? as tx {
        async.scope {
            async.spawn(fn() {
                // COMPILE ERROR: `tx` escapes Scoped scope
                use_tx(tx)
            })
        }
    }
    Ok(())
}
```

A task that is spawned inside the block does not need `tx`. Its `db.*` ops reach the handler of the transaction, because that handler is in force at the spawn site, and they join the transaction (§4.4.4, *Tasks in a transaction*).

#### Relationship to existing scoped blocks

| Block form | Mechanism | Migration status |
|-----------|-----------|-----------------|
| `db.transaction { }` | `Scoped` | Migrated — uses `with db.transaction()? { }` |
| `async.scope { }` | Special syntax | v1: remains special syntax. v2: migrate to `Scoped` |

`async.scope` is not a `Scoped` type in v1, because its structured concurrency semantics (the wait for each task at scope exit, and the stop of the other tasks when a panic leaves the scope) need more than `enter()/exit()` provides. Once `Scoped` proves itself on simpler use cases, `async.scope` migration will be evaluated for v2.

**Panel vote: 5-0 (runoff).** See [decisions/scoped-block-mechanism.md](../decisions/scoped-block-mechanism.md).

---

### 4.8 Module Capability Budgets

Modules can declare a hard ceiling on the effects any function inside them may use:

```blink
@capabilities(DB.Read, DB.Write)
module inventory

fn check_stock(item_id: Int) -> Result[Int, DBError] ! DB.Read {
    db.query_one(t"SELECT quantity FROM inventory WHERE id = {item_id}")?
}

fn update_stock(item_id: Int, delta: Int) -> Result[(), DBError] ! DB.Write {
    db.exec(t"UPDATE inventory SET quantity = quantity + {delta} WHERE id = {item_id}")?
}

fn drop_table() -> Result[(), DBError] ! DB.Write {
    db.exec(t"DROP TABLE inventory")?
    // This works if the module's capability budget includes DB.Write
}
```

```
error[CapabilityBudgetExceeded]: capability budget exceeded
 --> inventory.bl:12:5
  |
12|     db.exec(t"DROP TABLE inventory")
  |     ^^^^^^^^ requires `DB.Write`
  |
  = note: module `inventory` declares capabilities `DB.Read`
  = note: `DB.Write` is not within the module's capability budget
```

**Why module budgets:**

Module budgets are a defense against both mistakes and malice. A module responsible for inventory reads should never perform network calls, spawn processes, or mutate the database. The budget makes this constraint explicit and compiler-enforced. When an AI generates code in this module, the compiler immediately rejects anything that exceeds the budget -- no human review needed to catch a misplaced `db.exec(...)` call in a read-only module.

Module budgets are also the **audit surface** for security review. Instead of reviewing every function in a module, a reviewer checks the `@capabilities` declaration. If the budget is `DB.Read, DB.Write`, the reviewer knows -- with compiler-level certainty -- that nothing in this module touches the network, filesystem, process table, or database schema.

**`Arena` and `State` are not in a budget.** `Arena` says only where a value is placed (§5.2.1), and it gives no access to anything. A budget, and the `capabilities` list of a package (§4.9), ignore it, as they ignore `State` (§4.16.1):

```blink pending
@capabilities(IO.Print)

fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }    // OK: `Arena` needs no entry

fn main() { io.println("{build(1).len()}") }           // 1
```

A budget that names `Arena` is legal, and the name has no effect.

---

### 4.9 Package Capability Declarations

Every published package declares its maximum capabilities in its manifest file:

```toml
# blink.toml
[package]
name = "acme/http_client"
version = "2.1.0"

[capabilities]
required = ["Net.Connect", "Net.DNS"]
optional = ["IO.Log"]  # only used if caller provides logging handler
```

Capabilities flow through the dependency graph and are recorded in the lockfile:

```toml
# blink.lock (auto-generated, checked into version control)

[[package]]
name = "acme/http_client"
version = "2.1.0"
hash = "sha256:abc123..."
capabilities = ["Net.Connect", "Net.DNS"]

[[package]]
name = "acme/json_parser"
version = "1.0.3"
hash = "sha256:def456..."
capabilities = []  # pure package -- no effects

[[package]]
name = "acme/orm_toolkit"
version = "3.4.0"
hash = "sha256:789ghi..."
capabilities = ["DB.Read", "DB.Write"]
```

**Capability escalation triggers review:**

When a package version bump introduces new capabilities, the lockfile diff shows it:

```diff
 [[package]]
 name = "acme/http_client"
-version = "2.1.0"
+version = "2.2.0"
-capabilities = ["Net.Connect", "Net.DNS"]
+capabilities = ["Net.Connect", "Net.DNS", "FS.Write"]
```

`blink update` refuses to auto-accept capability escalations:

```
warning: capability escalation detected

  acme/http_client 2.1.0 -> 2.2.0
    + FS.Write (NEW)

  This package previously had no filesystem access.
  Run `blink update --accept-escalation acme/http_client` to approve.
```

This is the supply-chain security story. A JSON parser declaring `capabilities = []` that suddenly requests `Net.Connect` in a patch release is immediately visible. The lockfile is the audit trail. CI can enforce `blink audit --no-escalation` to block builds where capability budgets have grown without explicit approval.

**Why package-level capabilities:**

In current ecosystems, `npm install` grants a package the full authority of the running process. A compromised leftpad can exfiltrate environment variables, phone home, or overwrite files. Blink's package capabilities mean a package declaring `capabilities = []` (pure computation) is **provably** unable to perform IO, regardless of what malicious code its author injected. The compiler will not compile a function with effects that exceed its package's declared capabilities.

---

### 4.10 Capability Attenuation

Capabilities can be narrowed but never widened. A handler that receives `Net.Connect` can restrict it to a subset of allowed behaviors:

```blink fragment
import std.http.{NetError, Request, Response}

fn restricted_net(allowed_hosts: List[Str]) -> Handler[Net.Connect ! Net.Connect] {
    handler Net.Connect {
        fn request(req: Request) -> Result[Response, NetError] {
            let host = parse_host(req.url)
            if allowed_hosts.contains(host) {
                default.request(req)  // delegate to the outer handler
            } else {
                Err(NetError.ConnectionRefused("host {host} not in allowlist"))
            }
        }
    }
}

fn run_third_party_code() ! Net.Connect, IO.Log {
    with restricted_net(["api.trusted.com"]) {
        // Inside this block, net.get("https://api.trusted.com/data") works
        // But net.get("https://evil.com/exfiltrate") returns Err
        third_party_library.fetch_data()
    }
}
```

Attenuation follows the principle of least privilege. When calling untrusted or semi-trusted code, wrap it in a handler that narrows the capabilities to exactly what it needs:

```blink
fn sandbox_plugin(plugin: Plugin) ! FS.Read, Net.Connect, IO.Log, Time.Read {
    let fs_scope = scoped_fs("/var/plugins/{plugin.id}/data/")
    let net_allow = restricted_net(plugin.manifest.allowed_hosts)
    let time_frozen = frozen_time(Instant.from_epoch_secs(1735689600))  // 2026-01-01, deterministic

    with fs_scope, net_allow, time_frozen {
        plugin.run()
    }
}
```

The plugin receives handles that look identical to unrestricted ones. It calls `fs.read(...)`, `net.get(...)`, `time.read()` through the same interface. It has no mechanism to detect or bypass the attenuation. This is the ocap principle: capabilities are unforgeable and can only be attenuated, never amplified.

**Second-tier functions are gated, not virtualized.** A std function or method that has a row but is not a handle op, such as `udp_bind` or `unix_listen` (§4.4.6), needs its effect like any handle op, so a sandbox can deny it by not granting that effect. But no handler can intercept it. Under `with restricted_net(...)`, a call to `udp_bind` still binds a real socket. To restrict such a function, deny the effect.

**Attenuation is compositional:**

```blink
with restricted_net(["*.example.com"]) {
    // net can connect to *.example.com

    with restricted_net(["api.example.com"]) {
        // net can ONLY connect to api.example.com
        // the inner handler narrows further, never widens
    }
}
```

---

### 4.11 What Effects Subsume

The effect system replaces several ad-hoc features that exist as separate mechanisms in other languages:

| Traditional Feature | Blink Replacement | How |
|---|---|---|
| `try`/`catch`/exceptions | `Result[T, E]` + `?` | Errors are values. No invisible control flow. Effect system is orthogonal to error handling. |
| `async`/`await` | `! Async` effect | Concurrency is an effect. Functions that suspend declare it. The runtime schedules the tasks; in v1 no handler replaces it (§4.13). |
| Dependency injection | Effect handlers | `with postgres_handler(config) { ... }` replaces constructor injection, service locators, DI containers. |
| Mocking / test doubles | Test handlers | `with mock_db(fixtures) { ... }` replaces mockito, unittest.mock, testdouble. |
| IO monads (Haskell) | `! IO.*` effects | Same purity tracking without monadic syntax (`>>=`, `do` notation). Effects compose with `,`, not monad transformers. |
| Global mutable state | The `State` effect (§4.16) | A function that reads or writes a module-level `let mut` has `State` in its row: declared on `pub` functions, inferred on private ones. Write sets name the bindings each function writes. |
| `synchronized` / locks | `! Sync` effect (future) | Shared mutable state as an explicit effect, not an invisible side channel. |
| Sandbox / permissions | Capability attenuation | `with restricted_net(allowlist) { ... }` replaces OS-level sandboxing, seccomp, AppArmor for application-level policy. |
| Feature flags | Handler selection | `with feature_handler(flags) { ... }` routes effect operations based on runtime configuration. |

The critical insight: these are not different features. They are all manifestations of the same underlying mechanism -- controlling what code is *allowed to do*. The effect system unifies them into a single, compositional, compiler-verified framework.

---

### 4.12 User-Defined Effects

The built-in effects cover standard IO categories, but real applications have domain-specific side effects. Blink allows user-defined effects with the same declaration syntax:

```blink
effect Metrics {
    effect Emit      // emit a metric data point
    effect Query     // query metric history
}

effect Email {
    effect Send
    effect Read
}

effect Payment {
    effect Charge
    effect Refund
    effect Query
}
```

User-defined effects follow all the same rules as built-in effects: hierarchical, handle-based, handler-swappable, composable, budget-constrained. A user-defined top-level effect may not take the name of a built-in effect (`ReservedEffectName`, E0559, §4.3).

```blink
fn charge_customer(order: Order) -> Result[Charge, PaymentError] ! Payment.Charge, IO.Log {
    io.log("Charging {order.total} for order {order.id}")
    payment.charge(order.customer_id, order.total)
}

test "charge_customer succeeds for valid order" {
    with mock_payment(), capture_log([]) {
        let result = charge_customer(sample_order())
        assert(result.is_ok())
    }
}
```

User-defined effects get their own handles. The handle name is the lowercase form of the effect name:

| User Effect | Handle |
|---|---|
| `Metrics` | `metrics` |
| `Email` | `email` |
| `Payment` | `payment` |

**Qualified effect names and handles.** The handle is the lowercase form of the declared effect name. How a row spells the name does not change it, and an `as` alias on the import does not change it. So `lib.Log`, `Log` and `l.Log` (with `import lib as l`) all give the handle `log`. A handle is never qualified: `lib.log.log(...)` is not valid. The compiler rejects it with the help line "the handle is `log`; write `log.log(...)`".

```blink
import lib

fn note() ! lib.Log {
    log.log("saved")          // the handle is `log`
    // lib.log.log("saved")   // not valid: help says to write `log.log(...)`
}
```

**One handle for two effects.** Two effects can have one handle, such as `a.Log` and `b.Log`, or `Ab` and `AB`. A row may hold both. A `with` may add one to the other. The error is at a handle use where two or more available effects have that handle (*The effects available at a site*, §4.4). It is `EffectHandleCollision` (E0562). It is not an error at the row, because a row is passed up to every caller, and two libraries that each declare `Log` must be able to meet on one call path. The use is where the name has two answers.

```blink
import a
import b

fn la() ! a.Log { log.log("a") }                // OK: one available effect has the handle `log`
fn lb() ! b.Log { log.log("b") }                // OK

fn both() ! a.Log, b.Log { la()  lb() }         // OK: a row with two effects of one handle is legal, and no use is ambiguous

fn bad() ! a.Log, b.Log {
    log.log("x")                                // error[E0562]: `Log (a)` and `Log (b)` both have the handle `log`
}

fn added() ! a.Log {
    with handler b.Log.Emit { fn log(msg: Str) { } } {
        lb()                                    // OK: the `with` is legal, and the call has no handle use
        log.log("y")                            // error[E0562]: the row holds `Log (a)`, the `with` adds `Log (b)`
    }
}
```

The error has one primary span, the handle use. It lists the declaration of each available effect as a related span, so a reader can tell which `log` is which. The help says to move the call into a fn whose row names one of the effects.

```
error[EffectHandleCollision]: the handle `log` names more than one available effect
 --> app.bl:10:5
   |
10 |     log.log("x")
   |     ^^^ `Log (a)` and `Log (b)` both have the handle `log`
   |
note: `Log (a)` is declared here
 --> a.bl:1:8
note: `Log (b)` is declared here
 --> b.bl:1:8
   = help: put the call in a fn whose row names one of the effects, as `la` does, or rename one effect
```

**Two effects of one module with one handle.** A module may not declare two top-level effects whose lowercase names are equal. The error is `EffectHandleCollision` (E0562) at the name of the second declaration, with a note at the first. The help says to rename one effect. This is a rule about declarations, so it holds also when no use of the handle exists.

```blink
effect Ab { effect Go { fn ping() -> Int } }
effect AB { effect Go { fn ping() -> Int } }    // error[E0562]: `AB` has the handle `ab`, the handle of `Ab` (note at `Ab`)
effect Cd { effect Go { fn ping() -> Int } }    // OK: the handle is `cd`

fn f() -> Int ! Ab.Go { ab.ping() }
```

**A handle wins over a module qualifier.** In an expression, a reserved handle wins over a module qualifier of the same spelling (§3c.4 *Effect Handle Operations*). Suppose a function declares `! Log` and the file has `import util.log`. Then `log.format(...)` is a call on the handle `log`, not a call into the module. So the handle hides the qualifier in that function, and a call of a function of `util.log` through it is E0505. The help says that the handle hides the qualifier, and the fix follows the walk in §4.4.7 *The fix for a module function called through a handle*. When the function name is free, the fix is `import util.log.{format}` and `format("x")`. The alias import, `import util.log as logging`, is only the help, for the case where no candidate gives a fix. Outside a function that declares `Log`, the name `log` is the module qualifier. That last point is for the handle of a user effect only: the name of a built-in handle, such as `fs` or `time`, is the handle in every function (§3c.4 *The names of the built-in handles*).

**Defining effect operations:**

When you declare a user-defined effect, you must define its operations -- the methods available on its handle:

```blink
effect Metrics {
    effect Emit {
        fn counter(name: Str, value: Int)
        fn gauge(name: Str, value: Float)
        fn histogram(name: Str, value: Float)
    }

    effect Query {
        fn get(name: Str, range: TimeRange) -> List[DataPoint]
    }
}
```

A function declaring `! Metrics.Emit` gets `metrics.counter(...)`, `metrics.gauge(...)`, and `metrics.histogram(...)` but not `metrics.get(...)`.

**Leaf effects and effect trees:**

An effect with no sub-effects is a *leaf effect*. A leaf effect declares its operations directly in its body:

```blink
effect Store {
    fn get(key: Str) -> Int
    fn put(key: Str, value: Int)
}

fn load() -> Int ! Store {
    store.get("count")
}
```

`! Store` grants `store.get(...)` and `store.put(...)`. A leaf has no sub-effects, so a row grants all of its operations or none of them. The built-in `Rand` (§4.4.7) is a leaf of this kind.

Four rules govern an effect body:

1. **Operations or sub-effects, never both.** A body holds operations (`fn` items) or sub-effects (`effect` items), never both. The rule applies to every node of every effect tree, built-in or user-declared. So an operation always sits on a node with no sub-effects, and every operation has a node that a row can name. A body with both is `MixedEffectBody` (E0541):

   ```
   error[MixedEffectBody]: effect `Store` declares both operations and sub-effects
    --> store.bl:3:5
     |
   1 | effect Store {
   2 |     effect Read { fn get(key: Str) -> Int }
   3 |     fn clear()
     |     ^^^^^^^^^^ operation beside a sub-effect
     |
     = help: an effect body holds operations or sub-effects, not both;
             move the operations into a sub-effect of their own:
                 effect Ops { fn clear() }
             then give `Ops` a name that says what it grants
   ```

   The fix moves every operation of the body into one new sub-effect. Its name is a placeholder that does not collide with an existing sub-effect. The fix never moves an operation up to the parent.

2. **Two levels at most.** In v1 an effect tree has at most two levels: the top-level effect and one level of sub-effects. A sub-effect cannot declare sub-effects. A sub-effect inside a sub-effect is `EffectNestingTooDeep` (E0542). Rule 1 does not depend on depth, so it stays true if a later version lifts the limit.

3. **Operation names are unique across one tree.** Every operation goes through the one top-level handle (`metrics.counter`, not `metrics.emit.counter`), and a handler lists the operations of the whole tree at one level. So no two nodes of one top-level effect may declare operations with the same name. A duplicate is `DuplicateEffectOp` (E0543), and the diagnostic names both declarations, for example `Metrics.Emit.get` and `Metrics.Query.get`. Two different top-level effects may share an operation name (`store.get`, `cache.get`) because their handles differ.

4. **An empty body is no body.** `effect Audit {}` means the same as `effect Audit`: a leaf with no operations. `blink fmt` rewrites `effect Audit {}` to `effect Audit`. When the braces hold a comment, `blink fmt` keeps the braces and the comment.

The grammar of an effect declaration:

```
effect_decl  ::= "pub"? "effect" IDENT effect_body?
effect_body  ::= "{" ( op_sig* | child_effect* ) "}"
child_effect ::= "effect" IDENT ( "{" op_sig* "}" )?
op_sig       ::= "fn" IDENT "(" params? ")" ( "->" type )? ( "!" "_" )?
```

`op_sig` is a function signature with no body; `params` and `type` are as in a `fn` declaration (§2). A `child_effect` has no `effect_body`, which is the two-level limit of rule 2. A `child_effect` with empty braces is the same as a bare `child_effect` (rule 4).

**An operation that calls what it takes.** An operation declares no effects of its own: a call is charged the effect that holds the operation. The one row that an operation may have is `! _`, when a parameter is a source of `_` (§4.15.2, *Source of `_`*), such as `fn() -> () ! _` or `Server[! _]` (§4.15.5). A call is then charged the effect and the row of the argument:

```blink pending
type Job[! _] {
    run: fn() -> () ! _
}

effect Queue {
    fn start(job: Job[! _]) ! _
}

fn nightly() ! Queue, IO.Print {
    queue.start(Job { run: fn() { io.println("nightly") } })    // OK: charged Queue and IO.Print
}

fn hourly() ! Queue {
    queue.start(Job { run: fn() { io.println("hourly") } })     // error[UndeclaredEffect]: IO.Print
}
```

The charge is the same under each handler of the effect, also one that never runs the job. A `! _` on an operation with no such parameter is E0551 (§4.15.2, *Source of `_`*).

**An effect and an operation take no type parameters.** In v1 the name of an effect and the name of an operation, primitive or derived, have no `[...]` after them, as the grammar above shows. A `[...]` in either place is `EffectOpTypeParams` (E0558). The compiler reads the `[...]`, reports one error at it, and goes on, so the user does not see a parse error.

```blink
effect Store {
    effect Put {
        fn put[T](x: T) -> T   // error: an operation takes no type parameters
    }
}

effect Cell[T] {               // error: an effect takes no type parameters
    fn set(x: T)
}
```

```
error[EffectOpTypeParams]: effect operation `Store.Put.put` declares type parameters
 --> store.bl:3:15
  |
3 |         fn put[T](x: T) -> T
  |               ^^^ type parameters are not allowed in v1
  |
  = note: a handler provides each operation of an effect with one fixed signature
  = help: declare the operation with concrete types (an instantiated type such as `List[Str]` is concrete), and write a generic function that calls it: `fn put_any[T: Display](x: T) -> Str ! Store.Put { store.put(x.display()) }`
```

`effect Cell[T]` is the same error and the same note. Its headline is "effect `Cell` declares type parameters", and its span is the `[T]` after the name. A bound on the parameter, as in `fn put[T: Display](x: T)`, is refused in the same way.

The repair keeps the operation concrete and puts the generic code in a function, as the standard library does for `io.println` (§4.4):

```blink
effect Store {
    effect Put {
        fn put(x: Str) -> Str
    }
}

fn put_any[T: Display](x: T) -> Str ! Store.Put {
    store.put(x.display())
}
```

A derived operation body may call a generic function, and an operation may use an instantiated type in its signature, such as `List[Str]` or `Option[Str]`. Only the operation's own parameter list is closed. A later version may allow type parameters on an operation. This rule is separate from the deferral of effect-kinded generic parameters (§4.7.1 *Generic handler parameters*).

**A row names effects, not operations.** `! Store.get` and `! Clock.now_ms` name no effect, so each is `UnknownEffect` (E0538, §4.3). When the name before the dot is a leaf effect, the diagnostic adds a note that lists the leaf's operations and a help line that names the whole effect. Only the error is normative; the note and help text below are guidance for tools:

```
error[UnknownEffect]: unknown effect `Store.get`
 --> load.bl:1:20
  |
1 | fn load() -> Int ! Store.get {
  |                    ^^^^^^^^^ `Store` has no sub-effect `get`
  |
  = note: `Store` is a leaf effect; its operations are `get` and `put`
  = help: write `! Store`
```

**Splitting a leaf later:** A leaf can grow sub-effects without breaking its users. When `Store` above becomes

```blink
effect Store {
    effect Read {
        fn get(key: Str) -> Int
    }

    effect Write {
        fn put(key: Str, value: Int)
    }
}
```

the following stay valid with no change:

- **Rows.** `! Store` grants every operation of the tree, as before (§4.3).
- **Handlers.** `handler Store { fn get(...) ... fn put(...) ... }` is still complete, because completeness covers every operation of the tree (§4.7.1 *Completeness and auto-delegation*).
- **Calls.** `store.get(...)` is the same call, because operations go through the top-level handle.

Only the declaration changes. Functions can then narrow their rows to `! Store.Read` one at a time. The built-in `Env` (§4.4.3) is an example: moving `exit` into `Env.Exit` kept every `! Env` row and every `handler Env` valid.

**Standard library handlers:**

The standard library ships default handlers for built-in effects (real filesystem, real network). It ships no database driver: a driver for `DB` comes from a package (§4.7.2). `State`, `Async` and `Arena` are the exceptions: they have no handler, and the roots hold them (§4.16.1, §4.13, §5.2.1). `main` and each test block hold the built-in effects, so neither needs a `with` for one (§4.6, §2.20). User-defined effects have no default handler -- you must provide one. This is intentional: the compiler forces you to explicitly wire up your domain effects, making the architecture visible. A user-defined effect that reaches `main` or a test block with no `with` that discharges it is `UnhandledEffect` (E0539, §4.6 *Unhandled user effects*). No operation answers a default value: an operation that finds no handler at run time panics (§4.7.1 *Completeness and auto-delegation*).

```blink
fn main() {
    let stripe = stripe_payment_handler(config.stripe_key)
    let datadog = datadog_metrics_handler(config.dd_api_key)

    with stripe, datadog {
        start_server()
    }
}
```

**Why user-defined effects matter:**

Without user-defined effects, domain logic bleeds into generic IO. A function that sends an email would declare `! Net.Connect` -- technically accurate but semantically empty. With `! Email.Send`, the function's signature tells you what it does at the domain level. Module budgets can enforce `@capabilities(Payment.Charge, Payment.Query)` -- a billing module cannot send emails. This is where the capability model becomes a real architecture tool, not just an IO tracker.

---

### 4.13 Concurrency as an Effect

Concurrency in Blink is not a language keyword or a function color — it is an effect. The `Async` effect declares that a function may suspend, spawn concurrent tasks, or interact with the runtime scheduler. This means concurrency follows the row rules of every other effect: declared in signatures, propagated through call graphs, constrained by module budgets. Unlike most effects, `Async` has no handler in v1 (see *`Async` has no handler* below).

**Core primitives:**

These forms are compiler-known. They are not handle ops: `Async` is a leaf effect and declares no operations (§4.3). The `! Async` row gates each form, and no handler intercepts them (§4.4 *Compiler-known names that are not handles*).

| Primitive | Purpose |
|-----------|---------|
| `async.scope { ... }` | Structured concurrency boundary. All spawned tasks must complete before the scope exits. *(v1: special syntax; v2: may become a `Scoped` type — see §4.7.2)* |
| `async.spawn(fn() { ... })` | Launch a concurrent task in the `async.scope` written around the call (*The owner of a task*, below). Returns `Handle[T]`. |
| `handle.await` | Wait for a spawned task's result. Postfix keyword on a `Handle[T]`, not a method call. Returns `T`. |
| `channel.new[T](buffer: N)` | Create a buffered channel for inter-task communication. |

**The dashboard pattern — fork-join concurrency:**

```blink
fn load_dashboard(user_id: UserId) -> Dashboard ! Async, Http {
    async.scope {
        let user = async.spawn(fn() { fetch_user(user_id) })
        let posts = async.spawn(fn() { fetch_posts(user_id) })
        Dashboard {
            user: user.await
            posts: posts.await
        }
    }
}
```

`async.spawn` returns a `Handle[T]` — an opaque value representing a running task. `handle.await` is a postfix keyword on a `Handle[T]`, not a method call. It is a suspension point: the current task suspends until the spawned task completes, and the expression has the result as its value. The compiler requires `! Async` in the function's effect declaration.

**The type of a spawn.** For `f: fn() -> T ! r`, `async.spawn(f)` has the type `Handle[T]`, and it charges `Async + r` at the spawn site. So the fn that holds the spawn needs `Async` and each effect of `r` in its row, as for a direct call of `f`. If an effect of `r` is not in the row, the spawn is `UndeclaredEffect` (E0500). The rules of §2.8 also apply: a capture of a mutable root is E0650, and an `r` that contains `State` is E0651 (§4.16.6).

```blink
fn fetch(u: Str) -> Int ! Net { u.len() }

fn count_one(u: Str) -> Int ! Async {
    async.scope {
        let h = async.spawn(fn() { fetch(u) })    // ERROR E0500: `Net` is not in the row
        h.await
    }
}

fn count_two(u: Str) -> Int ! Async, Net {
    async.scope {
        let h = async.spawn(fn() { fetch(u) })    // OK: `h` is a `Handle[Int]`; the spawn charges `Async + Net`
        h.await
    }
}
```

```
error[UndeclaredEffect]: `count_one` may not perform `Net`
 --> src/count.bl:5:17
  |
5 |         let h = async.spawn(fn() { fetch(u) })    // ERROR E0500: `Net` is not in the row
  |                 ^^^^^^^^^^^ the callback has the row `! Net`
  |
  = note: `Net` comes from `fetch` at src/count.bl:5:36, in this closure
  = help: add `Net` to the row of `count_one`
```

**A call form only.** `async.spawn` is a call form. It is not a value, so a program cannot bind it, pass it or return it. A read of `async.spawn` with no call is `UndefinedVariable` (E0506), as for each name of §4.4 *Compiler-known names that are not handles*. The message says that `async.spawn` is a call form only. The help shows a closure that calls it. The fix is not machine-applicable, because only the author knows what the task must do.

```blink
fn fetch(u: Str) -> Int ! Net { u.len() }

fn fetch_all(urls: List[Str]) -> List[Int] ! Async, Net {
    async.scope {
        let f = async.spawn              // ERROR E0506: `async.spawn` is a call form only
        let hs = urls.map(async.spawn)   // ERROR E0506: `async.spawn` is a call form only
        hs.map(fn(h) { h.await })
    }
}
```

```
error[UndefinedVariable]: `async.spawn` is a call form only, not a value
 --> src/fetch.bl:5:17
  |
5 |         let f = async.spawn              // ERROR E0506: `async.spawn` is a call form only
  |                 ^^^^^^^^^^^ a call form cannot be bound, passed or returned
  |
  = help: call it in a closure: `fn(g) { async.spawn(g) }`

error[UndefinedVariable]: `async.spawn` is a call form only, not a value
 --> src/fetch.bl:6:27
  |
6 |         let hs = urls.map(async.spawn)   // ERROR E0506: `async.spawn` is a call form only
  |                           ^^^^^^^^^^^ a call form cannot be bound, passed or returned
  |
  = help: call it in a closure: `urls.map(fn(u) { async.spawn(fn() { ... }) })`
```

The repair calls the form in a closure. The spawns and the awaits stay in one `async.scope`, because a task cannot outlive its scope:

```blink
fn fetch(u: Str) -> Int ! Net { u.len() }

fn fetch_all(urls: List[Str]) -> List[Int] ! Async, Net {
    async.scope {
        let hs = urls.map(fn(u) { async.spawn(fn() { fetch(u) }) })
        hs.map(fn(h) { h.await })
    }
}

fn run_all(gs: List[fn() -> Int]) -> List[Int] ! Async {
    async.scope {
        let hs = gs.map(fn(g) { async.spawn(g) })
        hs.map(fn(h) { h.await })
    }
}
```

**The owner of a task.** Each `async.spawn` belongs to one `async.scope`: the innermost `async.scope { }` written around the spawn in the same function. That scope is the *owner* of the task. It joins the task, and it stops the task when a panic leaves the scope. To find the owner, look up from the `async.spawn` to the first `async.scope {` whose braces hold it.

An ordinary closure literal does not end the search: a closure body is part of the text around it. Four bodies do end it:

- a named function or a method
- a `main` or a `test` block
- an operation of a handler, `fn op(...) { }` in a `with handler`
- a closure literal passed directly to `async.spawn`, because it is the body of another task

If the search ends with no `async.scope`, the spawn is `SpawnOutsideScope` (E0652) in `blink check`. `main` and `test` blocks have no implicit scope:

```blink
import std.time.{Duration}

fn main() {
    async.spawn(fn() {              // error[SpawnOutsideScope]
        time.sleep(Duration.ms(200))
        io.println("task done")
    })
    io.println("main done")
}

test "a test has no implicit scope" {
    let h = async.spawn(fn() { 7 })     // error[SpawnOutsideScope]
    assert_eq(h.await, 7)
}
```

```
error[SpawnOutsideScope]: `async.spawn` has no `async.scope` around it
 --> src/main.bl:4:5
  |
4 |     async.spawn(fn() {
  |     ^^^^^^^^^^^ no scope waits for this task
  |
  = help: put the spawn, and the code that runs beside it, in `async.scope { ... }`
```

The end of the scope is where the program waits, and only the author can choose that place. So the fix is not machine-applicable. The repaired `main`:

```blink
import std.time.{Duration}

fn main() {
    async.scope {
        async.spawn(fn() {
            time.sleep(Duration.ms(200))
            io.println("task done")
        })
        io.println("main done")
    }
}
// prints "main done", then "task done"
```

*A helper that spawns.* A scope that the caller opens does not count, so `start` is an error whoever calls it. The row `! Async` does not mean that a function needs an open scope, because no function can need one:

```blink
import std.time.{Duration}

fn start() ! Async, IO, Time {
    async.spawn(fn() {              // error[SpawnOutsideScope]
        time.sleep(Duration.ms(50))
        io.println("saved")
    })
}

fn start_seven() -> Handle[Int] ! Async {
    async.spawn(fn() { 7 })         // error[SpawnOutsideScope]
}

fn main() {
    async.scope {
        start()
        io.println("{start_seven().await}")
    }
}
```

The usual repair is that the helper does the work and the caller spawns it. A helper that needs tasks of its own opens a scope, and those tasks have ended when it returns:

```blink
import std.time.{Duration}

fn save(n: Int) ! IO, Time {
    time.sleep(Duration.ms(50))
    io.println("saved {n}")
}

fn save_all(ns: List[Int]) ! Async, IO, Time {
    async.scope {
        for n in ns {
            async.spawn(fn() { save(n) })
        }
    }
}

fn seven() -> Int { 7 }

fn main() {
    async.scope {
        async.spawn(fn() { save(1) })       // the caller spawns the work
        let h = async.spawn(seven)
        io.println("{h.await}")
    }
    save_all([2])                           // returns when its task has ended
    io.println("all saved")
}
// prints 7, "saved 1", "saved 2", "all saved"
```

A helper that must add tasks to a scope of its caller takes a closure that spawns. The parameter shows the need in the signature:

```blink
fn start_jobs(launch: fn(fn() ! IO) ! (Async, IO)) ! Async, IO {
    launch(fn() { io.println("job") })
}

fn main() {
    async.scope {
        start_jobs(fn(job) {
            let _ = async.spawn(job)        // written in the scope of `main`, so that scope owns the task
        })
    }
    io.println("after scope")
}
// prints "job", then "after scope"
```

The error gives the facts that fit the place. The words are free:

| Place of the spawn | What the message or help says |
|--------------------|-------------------------------|
| `main` or a `test` block | Put the spawn, and the code that runs beside it, in `async.scope { ... }`. |
| A named function or a method | Let the caller spawn the function, or open a scope in it. A note says that a scope of the caller does not count. |
| A function whose result type holds a `Handle` | Return the work, and let the caller spawn it. The help does not say to add a scope: the scope would wait, and the caller would get the handle of an ended task. |
| A closure passed directly to `async.spawn` | The closure is another task. Open a scope in that task. |
| An operation of a handler | A scope outside the operation does not count. Open a scope in the operation. |

`Handle[T]` stays a legal result type. A closure in a scope can return one, as in `urls.map(fn(u) { async.spawn(fn() { fetch(u) }) })`.

*A spawn in a closure.* The owner is the scope around the closure literal, not a scope around the call:

```blink
import std.time.{Duration}

fn main() {
    async.scope {
        let go = fn() {
            let _ = async.spawn(fn() {
                time.sleep(Duration.ms(50))
                io.println("task done")
            })
        }
        async.scope {
            go()                    // the outer scope owns the task
        }
        io.println("inner scope ended")
    }
    io.println("outer scope ended")
}
// prints "inner scope ended", "task done", "outer scope ended"
```

So a function that opens a scope for its own use never takes the tasks of a closure that its caller wrote. `each` below does not wait for the readers. If it did, `main` could not reach `ch.close()`, and the program would be in a deadlock:

```blink
fn each(xs: List[Int], f: fn(Int) ! _) ! Async, _ {
    async.scope {
        for x in xs { f(x) }
    }
}

fn main() {
    let ch = channel.new[Int](buffer: 4)
    async.scope {
        each([1, 2], fn(_x) {
            let _ = async.spawn(fn() {      // the scope of `main` owns both readers
                for n in ch { io.println("got {n}") }
            })
        })
        ch.send(10)
        ch.close()
    }
    io.println("done")
}
// prints "got 10", then "done"
```

A closure written outside every scope has no owner scope, also when all its calls are in one:

```blink
fn main() {
    let go = fn() -> Handle[Int] { async.spawn(fn() { 7 }) }        // error[SpawnOutsideScope]
    async.scope {
        io.println("{go().await}")
    }
}
```

A closure captures one run of its scope, as it captures one run of each local. In a recursive function, a closure from an outer call spawns into the scope of that outer call:

```blink
import std.time.{Duration}

fn walk(n: Int, prev: Option[fn() ! (Async, IO, Time)]) ! Async, IO, Time {
    async.scope {
        let go = fn() {
            let _ = async.spawn(fn() {
                time.sleep(Duration.ms(50))
                io.println("task done")
            })
        }
        match prev {
            Some(f) => f()          // `f` is from walk(1), so the scope of walk(1) owns the task
            None => {}
        }
        if n > 0 { walk(n - 1, Some(go)) }
    }
    io.println("walk({n}) ended")
}

fn main() {
    walk(1, None)
}
// prints "walk(0) ended", "task done", "walk(1) ended"
```

*A closure that left its scope.* A closure can be called when its scope has ended, or in a task that did not open the scope. Then the `async.spawn` panics, and no task starts. Another scope that is open at the call does not take the task. A closure type does not show its captures, so `blink check` does not report this:

```blink
fn make() -> (fn() ! (Async, IO)) ! Async {
    async.scope {
        fn() {
            let _ = async.spawn(fn() { io.println("late") })
        }
    }
}

fn main() {
    let go = make()
    async.scope {
        go()                        // PANIC at the spawn in `make`: its scope has ended
    }
}
```

```blink
fn main() {
    async.scope {
        let body = fn() {
            let _ = async.spawn(fn() { io.println("inner") })
        }
        async.spawn(body)           // PANIC at the spawn in `body`: another task opened the scope
    }
}
```

The panic message names the `async.spawn` site and the site of its `async.scope`. It also says which cause applies, because the repairs differ: the scope has ended, or another task opened it. Other wording is not specified. For the first program:

```
panic: `async.spawn` at src/main.bl:4:21: its `async.scope` at src/main.bl:2:5 has ended
```

For the second:

```
panic: `async.spawn` at src/main.bl:4:21: its `async.scope` at src/main.bl:2:5 was opened by another task
```

It is an ordinary panic of the task that makes the call (§2.20, and *A panic in a task*, below). A route closure of an HTTP server runs in the task of its request, so a scope around `net.serve` cannot own its tasks. Each request to `/save` below gets a 500, and the server goes on (§4.4.2 *A panic in a request*). The repair is an `async.scope` in the route:

```blink
import std.http.{Request, Response}

fn audit(path: Str) ! IO { io.println("audit {path}") }

fn main() {
    async.scope {
        let server = net.listen("127.0.0.1", 8080)
            .get("/save", fn(req: Request) -> Response {
                async.spawn(fn() { audit(req.path()) })     // PANIC: another task opened the scope
                Response.ok("saved")
            })
        net.serve(server).unwrap()
    }
}
```

*A spawn in a task.* A task that spawns opens its own scope. So the task that spawns a task is always the task that joins it:

```blink
fn main() {
    async.scope {
        async.spawn(fn() {
            async.spawn(fn() { io.println("inner") })       // error[SpawnOutsideScope]
        })
    }
}
```

```
error[SpawnOutsideScope]: this task has no `async.scope` for `async.spawn`
 --> src/main.bl:4:13
  |
3 |         async.spawn(fn() {
  |                     -- this closure is another task
4 |             async.spawn(fn() { io.println("inner") })
  |             ^^^^^^^^^^^
  |
  = help: open an `async.scope { ... }` in this task
```

The repaired program:

```blink
fn main() {
    async.scope {
        async.spawn(fn() {
            async.scope {
                async.spawn(fn() { io.println("inner") })
            }
            io.println("task ended")
        })
    }
}
// prints "inner", then "task ended"
```

*A spawn in a handler operation.* An operation can run in the task that performs it or in the home task (§2.8 *Handlers in a spawned task*), and its text does not show which. So a scope around the `with handler` does not count:

```blink
effect Jobs {
    effect Run {
        fn run(n: Int) -> Int
    }
}

fn main() {
    async.scope {
        with handler Jobs {
            fn run(n: Int) -> Int {
                async.spawn(fn() { n * 2 }).await       // error[SpawnOutsideScope]
            }
        } {
            io.println("{jobs.run(1)}")
        }
    }
}
```

With a scope in the operation, its tasks end before the operation returns:

```blink
effect Jobs {
    effect Run {
        fn run(n: Int) -> Int
    }
}

fn main() {
    with handler Jobs {
        fn run(n: Int) -> Int {
            async.scope {
                async.spawn(fn() { n * 2 }).await
            }
        }
    } {
        io.println("{jobs.run(1)}")         // 2
    }
}
```

An operation that starts work and does not wait for it sends the work on a channel to a task that already runs:

```blink
effect Mail {
    effect Send {
        fn queue(to: Str)
    }
}

fn main() {
    let jobs = channel.new[Str](buffer: 8)
    async.scope {
        async.spawn(fn() {
            for to in jobs { io.println("sent to {to}") }
        })
        with handler Mail {
            fn queue(to: Str) { jobs.send(to) }
        } {
            mail.queue("ann")
        }
        jobs.close()
    }
}
// prints "sent to ann"
```

**Panel vote: 6-0** that the scope written around the spawn owns the task, **6-0** that a task that spawns opens its own scope, **6-0** that a handler operation that spawns opens its own scope. See [decisions/spawn-owner-scope.md](../decisions/spawn-owner-scope.md).

**`Async` has no handler.** In v1, `Async` declares no operations. A `handler Async { ... }`, or a `with` that names `Async`, is `EffectNotHandleable` (E0545), as for `State` (§4.16.1). A handler with clauses is E0545 too: the compiler does not check a clause of `handler Async` against the effect, and E0545 takes the place of `UnknownHandlerOp` (E0549). Each such handler gets one E0545. The message names `Async` and says that it has no operations in v1. A `note:` names `async.spawn` and `async.scope` as core primitives. The help says to delete the `with handler` and keep its body, and the fix is machine-applicable.

```blink
fn main() {
    with handler Async {
        fn bogus(x: Int) -> Int { x }
    } {
        io.println("hi")
    }
}
```

```
error[EffectNotHandleable]: `Async` has no handler
 --> src/main.bl:2:10
  |
2 |     with handler Async {
  |          ^^^^^^^^^^^^^ `Async` has no operations in v1, so a handler has nothing to answer
  |
  = note: in v1, `async.spawn` and `async.scope` are core primitives (§4.13), not operations of `Async`
  = help: delete the `with handler Async { ... }` and keep its body
```

The repaired program:

```blink
fn main() {
    io.println("hi")
}
```

A later version can give `Async` operations, so that a handler can run spawned tasks in a different way (for example, in order, in a test). A program that is valid in v1 stays valid after that change.

**Handle[T].** A `Handle[T]` is a synchronized object (§3.6 *Synchronized objects*): a copy names the same task. A second `.await`, on the same handle or on a copy, returns the same result again. It does not run the task again. The shared cells that the result reaches are shared between the two results, as with a bind (§3.6 *Shared cells*). An `.await` on a task that its scope stopped panics (*An await on a stopped task*, below).

A `Handle[T]` stays in the task that spawned its task. It cannot reach another task through a `ch.send` value or an `async.spawn` capture:

- Where the type shows the handle, this is a compile error. Examples are `channel.new[Handle[Int]]`, a sent struct with a `Handle[T]` field, and a generic `T` that monomorphization makes a `Handle`. For the generic case, the message shows each instantiation from the call site to the send or capture.
- Where the type does not show it, `ch.send` or `async.spawn` panics. A closure type does not show its captures, so a closure that captured `h` panics when it is sent or captured by a spawn. The message names the send or capture site and the `async.spawn` site of the handle.

The compile error is not complete; the panic is the guarantee.

```blink
fn main() {
    async.scope {
        let h = async.spawn(fn() { 21 * 2 })
        let a = h.await
        let b = h.await              // 42 again; the task does not run twice
        assert_eq(a, b)

        async.spawn(fn() { h.await })       // COMPILE ERROR: the capture `h` is a Handle
        let wait = fn() { h.await }
        async.spawn(fn() { wait() })        // PANIC: the capture `wait` reaches a Handle
    }
}
```

A spawned task performs effect operations with the handlers in force at its `async.spawn` site. Spawn is not a root: the closure's row is part of its caller's row (§4.15.4), so the check in §4.6 *Unhandled user effects* covers operations the task performs. A handler in force there whose captures reach a shared cell runs its ops on the task that ran its `with` (§2.8 *Handlers in a spawned task*).

**Why `handle.await` and not `async.join(handle)`:**

Blink uses namespaced functions for *creating* concurrent primitives (`async.scope`, `async.spawn`, `channel.new`) but a postfix keyword for *consuming* results (`handle.await`). A postfix keyword chains naturally with error propagation:

```blink
let user = user_handle.await?   // await, then propagate error
```

**The end of a scope.** An `async.scope` ends when its body and every task spawned in it have ended. The scope waits for each task, also for one that no code awaits. This holds when the body leaves early: by `?`, `return` or `break`, the scope first waits for its tasks, and then the leave goes on. The scope never drops a task that still runs, and no task outlives its scope.

```blink
import std.time.{Duration}

fn main() {
    async.scope {
        async.spawn(fn() {
            time.sleep(Duration.ms(20))
            io.println("saved")
        })
    }
    io.println("done")
}
// prints "saved", then "done": the scope waits for the task, and no code awaits it
```

The scope waits, but it does not hand back the values. `h.await` gives the value of a task. So use `h.await` where the program needs a result, and let the scope wait for the rest. If a task gives a `Result` that no code awaits, nothing reports its `Err`.

A task that no event can wake keeps its scope open. A common cause is a `?` that skips `ch.close()`:

```blink
fn load() -> Result[Int, Str] {
    Err("no file")
}

fn copy_rows() -> Result[(), Str] ! Async, IO.Print {
    let ch = channel.new[Int](buffer: 1)
    async.scope {
        async.spawn(fn() {
            for n in ch {
                io.println("{n}")
            }
        })
        let n = load()?         // leaves here, so ch.close() does not run
        ch.send(n)
        ch.close()
    }
    Ok(())
}

fn main() {
    let _ = copy_rows()
}
// panics: the reader waits in recv, main waits at the scope exit, and no task can wake them (*Deadlock*, below)
```

The runtime reports this only when the whole program waits. While some other task is in a foreign wait, such as `accept`, the program hangs with no report. The repair is to close the channel in a cleanup, which runs on every way out of the block:

```blink
type Closing { ch: Channel[Int] }

impl Closeable for Closing {
    fn close(self) {
        self.ch.close()
    }
}

fn load() -> Result[Int, Str] {
    Err("no file")
}

fn copy_rows() -> Result[(), Str] ! Async, IO.Print {
    let ch = channel.new[Int](buffer: 1)
    async.scope {
        async.spawn(fn() {
            for n in ch {
                io.println("{n}")
            }
        })
        with Closing { ch: ch } as _c {
            let n = load()?     // close() runs, the reader ends, and the scope ends
            ch.send(n)
        }
    }
    Ok(())
}

fn main() {
    match copy_rows() {
        Ok(_) => io.println("copied")
        Err(e) => io.println("failed: {e}")
    }
}
// prints "failed: no file"
```

**Structured concurrency guarantees:**

- No spawn without a scope: the `async.scope` written around the spawn owns the task (*The owner of a task*, above), and a task cannot outlive its scope.
- When a function returns, each task of the scopes in its body has ended. A task that a call leaves running comes from a closure that the function got from outside, and it belongs to the scope around that closure.
- A scope waits for all its tasks, awaited or not. It never stops a task because no code awaits it.
- A panic in a task never gets lost. It ends the process, or it goes on in the task that opened the scope (*A panic in a task*, below).
- When a panic, a failed assertion or a `skip()` leaves a scope, the scope stops its other tasks and waits until they end. No other event stops a task, and the language has no call that stops one.

**Channels — inter-task communication:**

```blink
fn producer_consumer() ! Async {
    let ch = channel.new[Int](buffer: 10)

    async.scope {
        async.spawn(fn() {
            for i in 0..100 {
                ch.send(i)
            }
            ch.close()
        })

        for value in ch {
            process(value)
        }
    }
}
```

**Channel operations:**

| Method | Behavior |
|--------|----------|
| `ch.send(value: T)` | Blocks while the buffer is full, then adds `value`. **Panics if `ch` is closed.** Copies each shared cell `value` reaches (see *Shared cells cross a channel as copies* below). |
| `ch.recv() -> Option[T]` | Blocks until a value is ready or `ch` is closed. Returns `Some(value)` for the next value. Returns `None` only when `ch` is closed **and** every buffered value is received. |
| `ch.recv_timeout(wait: Duration) -> Received[T]` | Blocks until a value is ready, `ch` is closed, or `wait` ends. Returns `Value(value)`, `Closed` or `TimedOut` (*Receiving with a time limit* below). `Closed` has the same condition as the `None` of `recv()`. |
| `ch.close()` | Marks `ch` closed. Values already in the buffer stay receivable. A second `close()` does nothing. |

`recv()` and `recv_timeout(wait)` are the only receives. There is no `try_recv` and no `is_closed()`: a check before a receive races with other consumers, and a receive already gives the answer in one step. `send`, `h.await` and the exit of an `async.scope` have no form with a time limit.

**Shared cells cross a channel as copies.** `ch.send(value)` copies each shared cell (§3.6 *Shared cells*) that `value` reaches, at any depth. The receiver gets its own cells. A later change on either side does not show on the other, so a buffer can be sent and then reused:

```blink
let mut batch = [1, 2]
ch.send(batch)
batch.clear()          // the receiver still gets [1, 2]
```

The copy takes time in proportion to the size of the cells it copies. It is the only deep copy in the language, and no function exposes it on its own: `clone()` and binding share a cell (§3.6.1 *Clone Semantics*). A capture in `async.spawn` is not copied; the spawn freezes the cells it reaches instead (§2.8 *Shared cells in a spawned task*). See [decisions/spawn-shared-cell-freeze.md](../decisions/spawn-shared-cell-freeze.md).

The copy does not look inside a synchronized object (§3.6 *Synchronized objects*). A `Channel` in a sent value names the same queue on both sides. A `Handle` in a sent value is an error (*Handle[T]* above).

**The delivery guarantee.** A drain of the channel receives every sent value, in the order sent. A sent value never ends the stream. Closed is a state of the channel, never a value of `T`. `0`, `""`, `false` and — on a `Channel[Option[T]]` — `None` all arrive as `Some(...)`:

```blink
let ch = channel.new[Option[Int]](buffer: 2)
ch.send(None)
ch.close()
assert_eq(ch.recv(), Some(None))   // the sent value
assert_eq(ch.recv(), None)         // closed and drained
```

**Who closes.** One owner closes a channel, after every producer has finished sending. With several producers, the owner joins them first, then closes. A `send` after `close()` is a bug in the program, so it panics and does not drop the value.

**Receiving.** `for value in ch` is the common form: it receives until the channel is closed and drained, then stops (see §3c.1 for the desugaring). When a single receive must deal with a closed channel, use the same tools as for any other `Option`:

```blink
// Fan-in: stop when every producer is done and the channel is closed
let mut total = 0
loop {
    match results.recv() {
        Some(n) => total += n
        None => break
    }
}

// A default when the channel is closed
let first = results.recv() ?? 0

// Propagate "closed" to an Option-returning caller
fn recv_pair(ch: Channel[Int]) -> Option[(Int, Int)] ! Async {
    let a = ch.recv()?
    let b = ch.recv()?
    Some((a, b))
}
```

Discarding the result of `recv()` is legal. Code that must not go on after the channel closes says so with `.unwrap()`, which panics at the `recv()` call:

```blink
sem.recv().unwrap()   // wait for a permit; a closed semaphore is a bug
```

**Panel vote: 6-0** on every question. See [decisions/channel-recv-closed-empty.md](../decisions/channel-recv-closed-empty.md).

**Receiving with a time limit.** `ch.recv_timeout(wait)` waits for a value for at most `wait`. It needs `! Async` and no other effect. It returns a `Received[T]`, an ordinary enum of the module `std.channel`:

```blink
// std.channel
@derive(Eq, Clone, Debug)
pub type Received[T] {
    Value(T)
    Closed
    TimedOut
}
```

The two receives end in these ways:

| What happens | `ch.recv()` | `ch.recv_timeout(wait)` |
|---|---|---|
| A value is ready, or arrives during the wait | `Some(value)` | `Value(value)` |
| `ch` is closed and every buffered value is received | `None` | `Closed` |
| Neither happens before `wait` ends | goes on waiting | `TimedOut` |

A `match` on the result needs no import of `Received`, because a bare variant is legal in a pattern (§3.4):

```blink
import std.time.{Duration}

fn next_job(jobs: Channel[Str]) -> Str ! Async {
    match jobs.recv_timeout(Duration.ms(50)) {
        Value(job) => "run {job}"
        Closed => "no more jobs"
        TimedOut => "nothing for 50 ms"
    }
}
```

A `match` that leaves out `Closed` or `TimedOut` is E0004 (NonExhaustiveMatch). `Received` is not an `Option` or a `Result`, and it has no methods of its own, so the short forms that would treat "closed" and "timed out" as one do not compile:

```blink
import std.time.{Duration}

fn take(ch: Channel[Int]) -> Int? ! Async {
    let limit = Duration.ms(50)
    let a = ch.recv_timeout(limit) ?? 0          // error[E0513]: `??` needs an Option
    let b = ch.recv_timeout(limit).unwrap()      // error[E0505]: no method `unwrap`
    let c = ch.recv_timeout(limit)?              // error[E0502]: `?` needs a Result or an Option
    let d = ch.recv_timeout(50)                  // error[E0300]: a Duration, not an Int
    match ch.recv_timeout(limit) {               // error[E0004]: `Closed` has no arm
        Value(n) => Some(n)
        TimedOut => None
    }
}
```

A `_` arm compiles and still puts the two endings together, so write all three arms. `let _ = ch.recv_timeout(limit)` compiles too, and the code after it runs also when nothing arrived. When the value is a permit, such as a free connection, that code then runs without the permit (§4.4.4, *Driver handlers*, shows a checkout that handles each ending).

A program imports the type to write its name: in a signature, or to build a value. Without the import the name is E0507 (UnknownType), and the help gives the import line. A type named `Received` in a program is an ordinary type, and it does not change what `recv_timeout` returns:

```blink
import std.time.{Duration}

fn poll(ch: Channel[Int]) -> Received[Int] ! Async {    // error[E0507]: help: import std.channel.{Received}
    ch.recv_timeout(Duration.ms(50))
}
```

The rules of the wait:

- **A value comes first, then `Closed`, then `TimedOut`.** A value that is ready is returned also when `wait` is zero or the channel is closed. A call that returns `TimedOut` took no value: a later value stays in the channel for the next receive. The call never returns `TimedOut` before `wait` has passed.
- **A `wait` of zero or less checks once and does not wait.** So `limit.sub(used)` is a correct argument, also when it is negative. The check and the receive are one step, so no other consumer can come between them.
- **`close()` ends the wait.** When `ch` is empty, `ch.close()` wakes each task that waits in `recv_timeout`, and each gets `Closed` at once.
- **The limit covers one call.** A loop of three calls can wait for three limits.
- **The clock is the real monotonic clock.** No `Time` handler answers this wait, so the row has no `Time`. Under `mock_clock` (§8.10.3) the call still waits in real time, and `mc.advance(d)` does not end it.

```blink
import std.channel.{Received}
import std.time.{Duration}

test "the order of the answers" {
    let ch = channel.new[Int](buffer: 2)
    assert_eq(ch.recv_timeout(Duration.seconds(0)), Received.TimedOut)    // one check, no wait
    ch.send(1)
    ch.send(2)
    ch.close()
    assert_eq(ch.recv_timeout(Duration.seconds(0)), Received.Value(1))    // a value comes before the limit
    assert_eq(ch.recv_timeout(Duration.ms(-5)), Received.Value(2))        // and before `Closed`
    assert_eq(ch.recv_timeout(Duration.seconds(10)), Received.Closed)     // at once
    // passed
}

test "None is a value" {
    let ch = channel.new[Int?](buffer: 1)
    ch.send(None)
    assert_eq(ch.recv_timeout(Duration.ms(50)), Received.Value(None))
    // passed
}

test "a call that times out takes nothing" {
    let ch = channel.new[Int](buffer: 1)
    assert_eq(ch.recv_timeout(Duration.ms(5)), Received.TimedOut)
    ch.send(7)
    assert_eq(ch.recv(), Some(7))
    // passed
}

test "close wakes each task that waits" {
    let ch = channel.new[Int](buffer: 1)
    async.scope {
        let a = async.spawn(fn() { ch.recv_timeout(Duration.seconds(10)) })
        let b = async.spawn(fn() { ch.recv_timeout(Duration.seconds(10)) })
        ch.close()
        assert_eq(a.await, Received.Closed)    // does not wait 10 s
        assert_eq(b.await, Received.Closed)
    }
    // passed
}
```

**Testing code that uses a limit.** `mock_clock` does not shorten the wait, so code under test takes the limit as a parameter, and a test passes a short one:

```blink pending
import std.testing.{mock_clock}
import std.time.{Duration, Instant}

fn next_or(ch: Channel[Str], fallback: Str, *, wait: Duration) -> Str ! Async {
    match ch.recv_timeout(wait) {
        Value(s) => s
        Closed => "closed"
        TimedOut => fallback
    }
}

test "a quiet channel gives the fallback" {
    let ch = channel.new[Str](buffer: 1)
    assert_eq(next_or(ch, "none", wait: Duration.ms(5)), "none")
    // passed after about 5 ms
}

test "mock_clock does not end the wait" {
    let mc = mock_clock(Instant.from_epoch_secs(0))
    let ch = channel.new[Str](buffer: 1)
    with mc.as_handler() {
        assert_eq(next_or(ch, "none", wait: Duration.ms(5)), "none")
    }
    assert_eq(mc.elapsed().len(), 0)    // the wait is real, and mock_clock has no record of it
    // passed
}
```

Use `recv()` when only a value or a `close()` can end the wait. A loop that calls `recv_timeout` again after each `TimedOut` is a `recv()` that hides a deadlock (*Deadlock*, below).

**Panel vote: 6-0** for `recv_timeout` and its rules, **6-0** for `Received[T]`, **6-0** for the row `! Async`, **6-0** in round 2 that `Received` is a type of `std.channel`. See [decisions/channel-recv-timeout.md](../decisions/channel-recv-timeout.md).

**Effects on `main` — implicit `Async`:**

`main` has implicit effects (see section 4.6), which includes `Async`. This means `main` can use `async.scope` directly without declaring `! Async`. It does not open a scope: a spawn in `main` with no `async.scope` around it is E0652 (*The owner of a task*, above).

```blink
fn main() {
    async.scope {
        let result = async.spawn(fn() { fetch_data() })
        io.println(result.await)
    }
}
```

The runtime schedules tasks implicitly. Every other function that suspends must declare `! Async` explicitly.

**Panel vote: 5-0** for `handle.await`. See [OPEN_QUESTIONS.md](../OPEN_QUESTIONS.md).

**A task that waits does not stop other tasks.** A task waits in two ways:

- A **Blink wait** waits for another task: `handle.await`, the exit of an `async.scope` while its tasks run, `ch.send` on a full buffer, and `ch.recv` or `ch.recv_timeout` on an empty channel.
- A **foreign wait** is a call into foreign code that can wait for the world: each call of an `@ffi` fn whose row, read without `Arena` (§4.16.3), is not `! ()` (§9.1 *The Effect Row — Declared by the Author*). The built-in operations that reach the world, such as `time.sleep` and `process.run`, are foreign waits too. A call of an `@ffi` fn with the row `! ()` is not a wait. It runs as Blink code runs (§9.1 *What `! ()` Claims on an `@ffi` Decl*).

The rule: while a task waits, the other tasks that can run go on running. A task in a Blink wait holds no place that another task needs. So the number of tasks in Blink waits has no limit other than memory, and that number can change how long a program takes, but not whether it ends. Each task in this program waits in `h.await` for a task that it spawned:

```blink
fn child(n: Int) -> Int ! Async {
    async.scope {
        let h = async.spawn(fn() { n * 2 })
        h.await
    }
}

fn main() {
    let ch = channel.new[Int](buffer: 1)
    async.scope {
        let mut outer: List[Handle[Int]] = []
        for i in 0..64 {
            outer.push(async.spawn(fn() { child(i) }))
        }
        let mut readers: List[Handle[Int]] = []
        for _ in 0..8 {
            readers.push(async.spawn(fn() { ch.recv() ?? 0 }))
        }
        for i in 0..8 {
            ch.send(i)
        }
        let mut total = 0
        for h in outer {
            total += h.await
        }
        for h in readers {
            total += h.await
        }
        io.println("{total}")
    }
}
```

It prints `4060` and ends, on every machine.

The rule names tasks, not threads. It does not say how the runtime runs them, and it gives no figure for time. Foreign waits in different tasks overlap: 8 tasks that each call `time.sleep` for 0.5 s end after about 0.5 s, when the count of foreign waits is at or below the limit (below).

**No preemption.** The runtime does not stop a task that runs without a wait. Such a task can keep other tasks from running until it waits or ends. Tasks share no mutable state (§2.8), so a task cannot wait for a change by testing a value in a loop. A task that must wait for another task uses `handle.await` or a channel.

**The limit on foreign waits.** The runtime lets at least 64 foreign waits run at the same time. That number is a minimum, not the default: a runtime may let many more run, and the env var below sets the limit. A foreign wait past the limit waits until another foreign wait ends, and then it starts. It does not panic. The first time a foreign wait must wait in this way, the runtime writes one line to stderr. It writes the line once per process, and the line names `BLINK_MAX_FOREIGN_WAITS`. The spec requires those two facts and no other words. Example output (the words are an example; the spec does not require them):

```
warning: 64 tasks wait in foreign calls (BLINK_MAX_FOREIGN_WAITS=64); other foreign calls wait for a free place
```

This is the one exception to the rule above. A program whose foreign waits wait for each other can stop past the limit. Here 64 tasks wait in `accept` for a client, and the task that would connect as that client is a foreign wait that cannot start. Below the limit, the same program ends. The line on stderr is the clue: raise the limit.

**Setting the limit.** The env var `BLINK_MAX_FOREIGN_WAITS` sets the limit. Its value is ASCII digits for a number of 64 or more. The program reads the var once, when it starts, as for `BLINK_TRACE_CHANNELS` (§8.15.7). A later `env.set_var` does not change it. If the var is unset, the runtime picks the limit, at 64 or more. A bad value is a usage error, as a bad `BLINK_TRACE` is (§8.15.12): the program prints text on stderr that names the var and the value, and it exits with code `2` before `main` starts. Every program checks the value, also a program that spawns no task:

```
$ BLINK_MAX_FOREIGN_WAITS=512 ./server     # 512 foreign waits at once
$ BLINK_MAX_FOREIGN_WAITS=16 ./hello       # exit 2: below 64
$ BLINK_MAX_FOREIGN_WAITS=abc ./hello      # exit 2: not a number
```

The var counts foreign waits only. Tasks in Blink waits do not count toward it, and it does not set how many tasks run Blink code at the same time. No manifest key and no call in the language sets the limit.

**Deadlock.** When no task runs, no task is in a foreign wait, and one or more tasks are in a Blink wait, no event can wake any task. The runtime then panics. The report names each task that waits and the place in the source where it waits. It is a panic as in §2.20: a panic hook runs if `main` installs one, and with no hook the exit code is 101. Here the only task that could send on `ch` is `main`, and `main` waits for the task:

```blink
fn main() {
    let ch = channel.new[Int](buffer: 1)
    async.scope {
        let h = async.spawn(fn() { ch.recv() })
        io.println("{h.await.unwrap()}")
    }
}
```

Output on stderr, exit 101 (the words are an example; the spec does not require them):

```
panic: deadlock: 2 tasks wait and no task can wake them
  task 1 waits in ch.recv() at p.bl:4:36
  main waits in h.await at p.bl:5:22
```

*A deadlock in a cleanup*, below, says in which task the panic is raised, and what a catch frame then does.

The check covers the whole program only. If one task is in a foreign wait, such as `accept` with no client, the runtime does not panic, because that call can end and wake a task. Two tasks that wait for each other while a third task runs are not reported.

A task that waits in `ch.recv_timeout` can wake without another task, because its limit ends. So the runtime does not panic while a task is in that wait, also when every other task waits. When the call has returned, the check applies again. This is the program above with a limit in the task. It has no deadlock:

```blink
import std.time.{Duration}

fn main() {
    let ch = channel.new[Int](buffer: 1)
    async.scope {
        let h = async.spawn(fn() { ch.recv_timeout(Duration.ms(50)) })
        match h.await {
            Value(n) => io.println("{n}")
            Closed => io.println("closed")
            TimedOut => io.println("timed out")    // prints: timed out
        }
    }
}
```

A loop that calls `recv_timeout` for ever on such a channel never ends and is never reported. In this function, `recv()` in place of the loop gives the panic when no task can send:

```blink
import std.time.{Duration}

fn wait_for(ch: Channel[Int]) -> Int? ! Async {
    loop {
        match ch.recv_timeout(Duration.seconds(1)) {
            Value(n) => return Some(n)
            Closed => return None
            TimedOut => {}    // waits again, and hides the deadlock
        }
    }
}
```

**Panel vote: 6-0** that a task that waits does not stop other tasks, **5-1** that an `@ffi` call with the row `! ()` is not a wait (Web/Scripting dissented: every `@ffi` call), **6-0** for the floor of 64, the queue with one line on stderr, and `BLINK_MAX_FOREIGN_WAITS`, **5-1** that every program checks the value (Systems dissented: only a program that uses tasks), **6-0** for the deadlock panic. See [decisions/waiting-tasks-progress.md](../decisions/waiting-tasks-progress.md).

**A panic in a task.** What a panic does depends on the catch frames that catch a panic (§4.7.2): the test boundary, `assert_panics`, the case frame of `for_each`, and the request frame of the HTTP server. The runtime looks for one in the task that panicked, then around the `async.scope` that holds the task, then around the scope that holds that one, and so on. In a program that is not a test and has no HTTP server, there is none.

*No frame around.* The process ends at the panic point, as for a panic in `main` (§2.20). The hook runs once if there is one, the exit code is 101, and no `exit()` or `close()` runs in any task. If a second task panics at the same time, it reports nothing.

```blink
import std.time.{Duration}

type Lease { id: Int }

impl Closeable for Lease {
    fn close(self) ! IO.Print {
        io.println("released {self.id}")
    }
}

fn main() {
    async.scope {
        async.spawn(fn() {
            with Lease { id: 1 } as _l {
                time.sleep(Duration.seconds(10))
            }
        })
        time.sleep(Duration.ms(20))
        async.spawn(fn() { panic("bad row") })
    }
    io.println("done")
}
// exit 101 at once, with "bad row" on stderr; "released 1" and "done" do not print
```

*A frame around.* The task that panicked unwinds, and its cleanups run with `ok` = `false`. The scope then **stops** its other tasks, the tasks of scopes inside them, and its own body. Each of them unwinds and runs its cleanups with `ok` = `false`. The scope waits until all have ended. Then the same panic, with its message and its location, goes on in the task that opened the scope, up to the frame. A panic in the body of the scope stops the tasks in the same way.

```blink
import std.time.{Duration}

type Lease { id: Int }

impl Closeable for Lease {
    fn close(self) ! IO.Print {
        io.println("released {self.id}")
    }
}

fn load_rows() ! Async, IO.Print, Time.Sleep {
    async.scope {
        async.spawn(fn() {
            with Lease { id: 1 } as _l {
                time.sleep(Duration.seconds(10))
            }
        })
        time.sleep(Duration.ms(20))
        async.spawn(fn() { panic("bad row") })
    }
}

test "the block is around the scope" {
    assert_panics(matching: "bad row") {
        load_rows()
    }
    // passed, after about 20 ms: the sleep ends early, "released 1" prints, and no task is left
}

test "the block is in the scope" {
    async.scope {
        let h = async.spawn(fn() { panic("bad row") })
        assert_panics(matching: "bad row") {
            h.await
        }
    }
    // panicked, "bad row": the scope is outside the block, so the block does not see the panic
}
```

`released 1` prints because the task was in its `with` block. A task that has not started when the scope stops never starts.

A failed assertion or a `skip()` that leaves a scope stops the tasks in the same way. A stop is not a panic: it has no record and no E0824 entry, no hook runs for it, and `assert_panics` does not see it.

**Where a stopped task stops.** A task that its scope stops goes on until its next *stop point*. There it unwinds, and no other code of its body runs. A task that already waits in one of the calls of the first item below, such as a `recv` on an empty channel, wakes and unwinds there. The stop points are:

- A call of `h.await`, `ch.send`, `ch.recv`, `ch.recv_timeout` or `async.spawn`, and the exit of an `async.scope`. The task stops at the call, also when the call would not have to wait. A `recv` or a `recv_timeout` takes no value: the value stays in the channel. A stopped `recv_timeout` does not return `TimedOut` or any other result. `async.spawn` is on this list although it is not a wait, so a stopped body can have spawned only the first part of a group of tasks.
- The start of a foreign wait. `io.println` is a foreign wait, so a debug print after the stop does not show. If a user handler answers the operation, such as `capture_print`, there is no foreign wait and no stop point there.

A foreign wait that has started runs to its end, except on this closed list: `time.sleep`, `accept` and a read from a socket end early, but only while nothing has arrived. The task then unwinds at that call. If a connection or bytes have arrived, the call returns them, and the task stops at its next stop point. So a stop never loses a connection or bytes. `process.run`, file I/O, `connect` and each `@ffi` call are not on the list and run to their end.

```blink
import std.time.{Duration}

fn work() ! IO.Print {
    io.println("row")
}

test "a loop of spawns ends" {
    assert_panics(matching: "bad row") {
        async.scope {
            async.spawn(fn() { panic("bad row") })
            loop {
                async.spawn(work)       // a stop point: the body stops here
            }
        }
    }
    // passed
}

test "a stopped task takes no value" {
    let ch = channel.new[Int](buffer: 1)
    ch.send(7)
    assert_panics(matching: "bad row") {
        async.scope {
            let reader = async.spawn(fn() {
                time.sleep(Duration.seconds(10))    // the task stops here
                ch.recv()                           // never runs
            })
            time.sleep(Duration.ms(20))
            async.spawn(fn() { panic("bad row") })
            reader.await
        }
    }
    assert_eq(ch.recv(), Some(7))
    // passed
}
```

A task that waits in `recv_timeout` stops in that wait, and not at its limit:

```blink
import std.time.{Duration}

test "a stop ends a wait with a limit" {
    let ch = channel.new[Int](buffer: 1)
    assert_panics(matching: "bad row") {
        async.scope {
            async.spawn(fn() {
                let _ = ch.recv_timeout(Duration.seconds(10))    // the task stops here
                ch.send(1)                                       // never runs
            })
            time.sleep(Duration.ms(20))
            async.spawn(fn() { panic("bad row") })
        }
    }
    ch.close()
    assert_eq(ch.recv(), None)
    // passed, after about 20 ms
}
```

A loop with no stop point never stops, because the runtime does not preempt a task (above). The scope, and so the test result or the 500 of a request, waits for it. It also waits for a long `process.run` or `@ffi` call.

A stop does not stop a cleanup. A Blink wait or a foreign wait in `exit()` or `close()` of a stopped task works as at any other time:

```blink
import std.time.{Duration}

type Lease { id: Int }

impl Closeable for Lease {
    fn close(self) ! IO.Print, Time.Sleep {
        time.sleep(Duration.ms(5))              // runs to its end: a stop does not stop a cleanup
        io.println("released {self.id}")
    }
}

test "a cleanup can wait" {
    assert_panics(matching: "bad row") {
        async.scope {
            async.spawn(fn() {
                with Lease { id: 1 } as _l {
                    time.sleep(Duration.seconds(10))
                }
            })
            time.sleep(Duration.ms(20))
            async.spawn(fn() { panic("bad row") })
        }
    }
    // passed, and "released 1" prints
}
```

A cleanup that waits for a value from a task that the same stop ended waits for nothing. That is a deadlock (*A deadlock in a cleanup*, below), and it hangs while another task is in a foreign wait.

**More than one outcome.** One scope can see several outcomes. These rules pick the result:

| In one scope | Result |
|--------------|--------|
| A panic in a task, and the body leaves by `?`, `return`, `break` or its last value | The panic. It wins also when it comes while the scope waits for its tasks. The value or the `Err` is dropped |
| A failed assertion or a panic, and a `skip()`, in either order | The failure |
| Two failures (panics or failed assertions) | The first that the runtime records. The others are in `other_panics` (§8.10), or on their own stderr lines in a request (§4.4.2) |

```blink
import std.testing
import std.time.{Duration}

type Lease { held: Bool }

impl Closeable for Lease {
    fn close(self) {
        assert(!self.held, "lease still held")
    }
}

fn load() -> Result[Int, Str] {
    Err("no file")
}

fn run_job() -> Result[Int, Str] ! Async, Time.Sleep {
    async.scope {
        async.spawn(fn() {
            time.sleep(Duration.ms(20))
            panic("bad row")
        })
        let n = load()?         // leaves, and the scope waits for its task
        Ok(n)
    }
}

test "a panic wins over an Err" {
    assert_panics(matching: "bad row") {
        let _ = run_job()
    }
    // passed: "bad row" goes on, and Err("no file") is dropped
}

test "a failed assert wins over a skip" {
    async.scope {
        async.spawn(fn() { testing.skip("no database") })
        async.spawn(fn() { assert(false, "bad row") })
    }
    // failed: "bad row", also when the skip came first. If the skip stops
    // the second task before its assert, the test is skipped
}

test "a failure in a cleanup wins over a skip" {
    async.scope {
        async.spawn(fn() {
            with Lease { held: true } as _l {
                time.sleep(Duration.seconds(10))
            }
        })
        time.sleep(Duration.ms(20))
        testing.skip("no database")
    }
    // failed: "lease still held", from the cleanup of the stopped task; the skip reason is dropped
}
```

Which outcome is first depends on time. A stop can also end a task before it reaches an assertion that would fail. So a test whose tasks can fail in more than one way can give a different result on another run.

**An await on a stopped task.** A handle can outlive its scope when a frame catches the panic. If the task ended with a value, `h.await` gives the value, as always. If the scope stopped it, or it never started, `h.await` panics. The message says that the task was stopped, names its `async.spawn` site, and names the panic, failed assertion or `skip()` that ended the scope, with its site. The words are free:

```blink
import std.time.{Duration}

test "a handle after a caught panic" {
    let mut handles: List[Handle[Int]] = []
    assert_panics(matching: "bad row") {
        async.scope {
            handles.push(async.spawn(fn() { 42 }))
            handles.push(async.spawn(fn() {
                time.sleep(Duration.seconds(10))
                43
            }))
            time.sleep(Duration.ms(20))
            async.spawn(fn() { panic("bad row") })
        }
    }
    assert_eq(handles.get(0).unwrap().await, 42)        // this task ended with a value
    handles.get(1).unwrap().await                       // PANIC
}
// panicked: await on a stopped task (spawned at t.bl:8:26); its scope ended by a panic: bad row at t.bl:13:32
```

The message holds the text of the first cause, so an `assert_panics` with `matching: "bad row"` around the second await matches this panic too.

**What the report says.** With no hook, the report of a panic in a spawned task names the panic message and location (§2.20) and the `async.spawn` site of the task. The words are free. It names only the nearest spawn site, so tasks that a loop spawns share one site. `PanicInfo` and the test record do not hold the spawn site. The first program above could write:

```
panic: bad row at load.bl:19:28
  in the task spawned at load.bl:19:9
```

**A deadlock in a cleanup.** The deadlock panic is raised on `main`, or in a test on the task that runs the test, at the place where that task waits. There is one exception. If a waiting task is in a cleanup while its task unwinds or is stopped, the panic is raised at the wait in that cleanup:

- *Unwinds* means an unwind by a panic, a failed assertion or a `skip()`. A leave by `?` or `return` does not count.
- *Is stopped* holds from the moment the scope stops its tasks. It holds also for a cleanup that began earlier, on a normal exit.
- *A waiting task* includes `main` and the task that runs the test.

A panic in such a cleanup is a cleanup panic, so it becomes an E0824 entry and the first cause stays the result (§4.7.2). If several cleanups wait, the runtime raises the panic in one of them and checks again. With this rule, no deadlock leaves a task asleep: the panic stops the scope, and each task ends.

```blink
import std.time.{Duration}

type Waits { ch: Channel[Int] }

impl Closeable for Waits {
    fn close(self) ! Async {
        let _ = self.ch.recv()          // nothing sends on this channel
    }
}

test "a deadlock in the cleanup of a stopped task" {
    let never = channel.new[Int](buffer: 1)
    async.scope {
        async.spawn(fn() {
            with Waits { ch: never } as _w {}
        })
        time.sleep(Duration.ms(20))
        panic("boom")
    }
    // panicked: "boom"; the deadlock is one E0824 entry
}

test "a deadlock in a cleanup with no other fault" {
    let never = channel.new[Int](buffer: 1)
    async.scope {
        async.spawn(fn() {
            with Waits { ch: never } as _w {}
        })
    }
    // panicked: the deadlock, raised where the scope waits for its task.
    // The scope then stops the task. Its cleanup still waits, so a second
    // deadlock panic is raised there, and that one is an E0824 entry.
}

fn load() -> Result[Int, Str] {
    Err("no file")
}

fn leave_early() -> Result[Int, Str] ! Async {
    let never = channel.new[Int](buffer: 1)
    with Waits { ch: never } as _w {
        let n = load()?
        Ok(n)
    }
}

test "a deadlock in a cleanup after ?" {
    let _ = leave_early()
    // panicked: the deadlock. A leave by ? is not a fault, so the deadlock is
    // the result and not an E0824 entry.
}

test "a deadlock can be the expected panic" {
    assert_panics(matching: "deadlock") {
        async.scope {
            let ch = channel.new[Int](buffer: 1)
            async.spawn(fn() { ch.recv() })
        }
    }
    // passed, with no E0824 entry, and the reader has ended
}
```

The word `deadlock` is in the message of every deadlock panic, so `matching: "deadlock"` finds it.

**Panel vote: 6-0** on every question of this rule: the join at the end of a scope, the stop of the other tasks when a frame catches a panic, the stop points, `other_panics`, the await on a stopped task, and the place of a deadlock panic. See [decisions/task-panic-and-scope-join.md](../decisions/task-panic-and-scope-join.md).

---

### 4.14 Full Example: Effect System in Practice

Putting it all together -- a small order processing service demonstrating hierarchical effects, handlers, module budgets, and testing:

```blink
@capabilities(DB.Read, DB.Write, Payment.Charge, IO.Log)
module orders

@derive(Debug)
type OrderError {
    NotFound
    InsufficientStock(item_id: Int, available: Int)
    PaymentFailed(reason: Str)
    InvalidOrder(reason: Str)
}

fn validate(order: Order) -> Result[Order, OrderError] {
    // Pure function -- no effects, no handle access
    if order.items.is_empty() {
        Err(OrderError.InvalidOrder("empty order"))
    } else {
        Ok(order)
    }
}

fn check_inventory(order: Order) -> Result[(), OrderError] ! DB.Read {
    for item in order.items {
        let stock = db.query_one(t"SELECT quantity FROM inventory WHERE id = {item.id}")?
        if stock < item.quantity {
            return Err(OrderError.InsufficientStock(item.id, stock))
        }
    }
    Ok(())
}

fn reserve_stock(order: Order) -> Result[(), DBError] ! DB.Write {
    for item in order.items {
        db.exec(t"UPDATE inventory SET quantity = quantity - {item.quantity} WHERE id = {item.id}")?
    }
}

fn charge(order: Order) -> Result[ChargeId, OrderError] ! Payment.Charge {
    payment.charge(order.customer_id, order.total)
        .map_err(fn(e) { OrderError.PaymentFailed(e.to_str()) })
}

fn place_order(order: Order) -> Result[Receipt, OrderError] ! DB.Read, DB.Write, Payment.Charge, IO.Log {
    let order = validate(order)?
    check_inventory(order)?
    reserve_stock(order)
    let charge_id = charge(order)?
    let receipt = Receipt { order_id: order.id, charge_id, total: order.total }
    io.log("Order {order.id} placed: {receipt.charge_id}")
    Ok(receipt)
}

// --- Tests ---

fn mock_inventory(stock: Map[Int, Int]) -> Handler[DB] {
    handler DB {
        fn read(query: Template[DB]) -> Result[Any, DBError] {
            // query.template and query.params available for matching
            let item_id = parse_item_id(query)
            match stock.get(item_id) {
                Some(qty) => Ok(qty)
                None => Err(DBError.NotFound)
            }
        }
        fn write(query: Template[DB]) -> Result[(), DBError] { Ok(()) }
        fn admin(query: Template[DB]) -> Result[(), DBError] {
            Err(DBError.PermissionDenied("not in test scope"))
        }
    }
}

fn mock_payment_success() -> Handler[Payment] {
    handler Payment {
        fn charge(customer_id: Int, amount: Float) -> Result[ChargeId, PaymentError] {
            Ok(ChargeId.fake("test_charge_001"))
        }
        fn refund(charge_id: ChargeId) -> Result[(), PaymentError] { Ok(()) }
        fn query(charge_id: ChargeId) -> Result[ChargeInfo, PaymentError] {
            Ok(ChargeInfo.fake())
        }
    }
}

test "place_order succeeds with sufficient stock" {
    let stock = Map.of([(1, 100), (2, 50)])

    with mock_inventory(stock), mock_payment_success(), capture_log([]) {
        let order = Order { id: 1, customer_id: 42, items: [Item { id: 1, quantity: 5 }], total: 49.99 }
        let result = place_order(order)
        assert(result.is_ok())
        assert_eq(result.unwrap().total, 49.99)
    }
}

test "place_order fails with insufficient stock" {
    let stock = Map.of([(1, 2)])

    with mock_inventory(stock), mock_payment_success(), capture_log([]) {
        let order = Order { id: 2, customer_id: 42, items: [Item { id: 1, quantity: 10 }], total: 99.99 }
        let result = place_order(order)
        assert_matches(result, Err(OrderError.InsufficientStock(_, _)))
        match result {
            Err(OrderError.InsufficientStock(id, avail)) => {
                assert_eq(id, 1)
                assert_eq(avail, 2)
            }
            _ => panic("expected InsufficientStock")
        }
    }
}
```

Notice what the effect system gives you in this example:

1. **`validate` is pure.** No `!`, no handle. It cannot accidentally log, query, or charge. The compiler guarantees it.
2. **`check_inventory` is read-only.** `! DB.Read`. It cannot modify stock, cannot charge payment. If someone adds a `db.exec(...)` call, the compiler rejects it.
3. **`charge` only touches payment.** It cannot read the database. It cannot log. Separation of concerns is compiler-enforced, not a convention.
4. **The module budget is `DB.Read, DB.Write, Payment.Charge, IO.Log`.** If someone adds `! Net.Connect` to any function, the module budget rejects it. The orders module does not make network calls -- period.
5. **Tests swap all effects with handlers.** No real database, no real payment processor, no real logging. The same code runs in both contexts because the interface (handles) is identical.
6. **Every function's capability surface is in its signature.** An AI reading `place_order`'s type knows exactly what it can do. A security reviewer scanning `@capabilities` on the module knows the outer bound.

This is effects as capabilities as security, end to end.

---

### 4.15 Effect Polymorphism

Function types can carry effect annotations, and higher-order functions can forward those effects to their own signatures using the wildcard `! _`.

#### 4.15.1 Effects on Function Types

Function types follow the same `!` syntax as function declarations. A function type without `!` is pure; a function type with `!` declares the effects the callback may perform:

```blink
// Pure callback — no effects
fn apply[T, U](f: fn(T) -> U, x: T) -> U {
    f(x)
}

// Effectful callback — specific effects
fn with_logging(f: fn(Str) -> () ! IO.Log) ! IO.Log {
    f("starting")
    f("done")
}

// Function type with multiple effects: the row is in parentheses
fn transform(f: fn(Row) -> Row ! (DB.Read, IO.Log)) -> List[Row] ! DB.Read, IO.Log {
    let rows = db.query(t"SELECT * FROM data")?
    rows.map(fn(r) { f(r) })
}
```

A row on a function type follows two rules:

- A bare row holds one effect or `_`. A row of two or more effects is written `! (A, B)`. A comma after a bare row ends the row and starts the next item of the list, so `! (A, B)` is the only form that keeps both effects in a parameter list, a type argument list or a tuple type. A declaration keeps its bare list, because `{` ends it. `! (A)` means the same as `! A`.
- In `Handler[E ! R]`, the `]` ends `R` (§4.7.1, *The clause row*).

```blink
fn pick(f: fn(Row) -> Row ! DB.Read, n: Int) -> Int ! DB.Read { n }       // one effect, bare
fn pick2(f: fn(Row) -> Row ! (DB.Read, IO.Log), n: Int) -> Int { n }      // two effects, in parentheses
```

A comma after a bare row never joins a second effect to it. `fn t(f: fn(Row) -> Row ! DB.Read, IO.Log)` is the error `RowListNeedsParens` (E1136), with the fix that writes `! (DB.Read, IO.Log)`:

```
error[RowListNeedsParens]: a row of two or more effects needs parentheses here
 --> app.bl:1:24
  |
1 | fn t(f: fn(Row) -> Row ! DB.Read, IO.Log) {
  |                        ^^^^^^^^^^^^^^^^^ a comma ends a bare row
  |
  = help: write `! (DB.Read, IO.Log)`
```

##### Which fn owns a row

A row after a function type belongs to that function type. A row after the return type of a declaration belongs to the declaration. The two rules meet when the return type is itself a function type: in `-> fn(A) -> B ! R`, `R` can belong to the returned function type or to the declaration. The compiler does not pick one. It reports `RowOwnerAmbiguous` (E1135), and the writer chooses with parentheses. Parentheses around a type are grouping (§3.8), so they add no token and no type.

```blink fragment
import std.http.{Request, Response}

// The returned fn has the row. `with_logging` itself is pure.
fn with_logging(next: fn(Request) -> Response) -> (fn(Request) -> Response ! IO.Log) {
    fn(req: Request) -> Response {
        io.log("Request: {req.path()}")
        next(req)
    }
}

// The declaration has the row. The returned fn is pure.
fn open_reader(path: Str) -> (fn(Int) -> Int) ! FS.Read {
    let size = match fs.read(path) {
        Ok(text) => text.len()
        Err(_) => 0
    }
    fn(n: Int) -> Int { n + size }
}

// Both: building the closure needs FS.Read, calling it needs IO.Log.
fn make(path: Str) -> (fn(Int) -> Int ! IO.Log) ! FS.Read {
    let size = match fs.read(path) {
        Ok(text) => text.len()
        Err(_) => 0
    }
    fn(n: Int) -> Int {
        io.log("n={n}")
        n + size
    }
}

// Deeper: the parentheses give the row to the innermost fn type.
fn deep() -> fn() -> (fn() -> Int ! IO.Log) {
    fn() -> (fn() -> Int ! IO.Log) {
        fn() -> Int {
            io.log("deep")
            1
        }
    }
}
```

```
error[RowOwnerAmbiguous]: a row after a fn type result has two owners
 --> app.bl:1:27
  |
1 | fn mk() -> fn(Int) -> Int ! IO.Log {
  |                           ^^^^^^^^ `IO.Log` can belong to `mk` or to the returned fn type
  |
  = help: to give `IO.Log` to the returned fn type, write `-> (fn(Int) -> Int ! IO.Log)`
  = help: to give `IO.Log` to `mk`, write `-> (fn(Int) -> Int) ! IO.Log`
```

The same rule holds in a type position. A bare row after a function type whose result is a function type is an error, and the writer puts the result in parentheses. `f: fn(A) -> fn(B) -> C ! R` is an error. `f: fn(A) -> (fn(B) -> C ! R)` gives `R` to the inner function type. `f: fn(A) -> (fn(B) -> C) ! R` gives `R` to the outer function type. An `@ffi` declaration that returns a function type needs its row on the declaration, so it is written `-> (fn() -> T) ! IO`.

When the body of a declaration performs an effect that only the returned function type declares, or the reverse, the ordinary `UndeclaredEffect` check fires. If the return type of that declaration is a function type, the error has a `note:` that says which function owns the row that is written.

The effect annotation on a function type is part of the type. `fn(Int) -> Int` and `fn(Int) -> Int ! IO` are different types, and the compiler rejects an effectful callback where a pure one is expected:

```blink
fn apply(f: fn(Int) -> Int, x: Int) -> Int {
    f(x)
}

fn main() ! IO.Log {
    let logger = fn(n: Int) -> Int ! IO.Log {
        io.log("got {n}")
        n
    }
    apply(logger, 42)                 // ERROR E0574
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:10:11
   |
10 |     apply(logger, 42)
   |           ^^^^^^ expected pure `fn(Int) -> Int`, found `fn(Int) -> Int ! IO.Log`
   |
   = note: `apply` requires a pure callback
   = note: `logger` declares `IO.Log` at 6:38
   = help: to let `apply` take an effectful callback, write `fn apply(f: fn(Int) -> Int ! _, x: Int) -> Int ! _` (§4.15.2)
   = help: or remove `IO.Log` from the callback
```

The reverse is safe: a pure callback satisfies an effectful parameter (pure is a subtype of effectful — a function that *can* do IO doesn't *have to*):

```blink
fn for_each(items: List[T], f: fn(T) -> () ! IO.Log) ! IO.Log {
    for item in items {
        f(item)
    }
}

// OK: pure fn passed where effectful fn expected
for_each(names, fn(name) { let _ = name.len() })
```

**When a function value fits a function type.** A value of type `fn(A) -> B ! R1` fits where `fn(A2) -> B2 ! R2` is expected when `A2` fits `A`, `B` fits `B2`, and each effect of `R1` is in `R2`. A sub-effect is in its parent (`IO.Log` is in `IO`), and a `_` in `R2` takes any row. A missing `Arena` in `R2` is no error (§5.2.1). The rule holds at each depth. In a parameter position it runs the other way, because the value calls what it receives:

```blink
fn run_pure(cb: fn() -> Int) -> Int {
    cb()
}

fn run_any(cb: fn() -> Int ! IO.Log) -> Int ! IO.Log {
    cb()
}

fn main() {
    let a: fn(fn() -> Int) -> Int ! IO.Log = run_any         // OK: `run_any` takes a pure callback too
    let s: fn(fn() -> Int ! IO.Log) -> Int = run_pure        // ERROR E0574
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:11:46
   |
11 |     let s: fn(fn() -> Int ! IO.Log) -> Int = run_pure
   |                                              ^^^^^^^^ parameter 1: expected `fn() -> Int ! IO.Log`, found pure `fn() -> Int`
   |
   = note: `run_pure` calls its callback as pure, and through `s` it would get one that does `IO.Log`
   = help: give `s` a pure callback type, `fn(fn() -> Int) -> Int`, or let `run_pure` take an effectful callback (§4.15.2)
```

`EffectMismatchInFnType` (E0574) fires when the two function types have the same parameter and return types and only a row does not fit, or when two types differ only in the row of a slot (§4.15.5). If a parameter or return type also differs, `TypeError` (E0300) fires alone. One site gets one of the two errors, never both. E0574 is an error, so `@allow` does not apply to it, and it has no machine-applicable fix: the writer chooses between a wider slot and a callback with fewer effects.

It fires at each place where a value meets a declared type: the sites of `InsufficientHandlerCoverage` (E0563, §4.7.1), and each element of a list or map literal that has a declared element type. It also fires at a value whose row has no fit in a generic call, an `if`, a `match`, a list literal or the literal of a slotted type, with or without a declared type (*Fn values with different rows for one type parameter* below; §4.15.5, *A new value that keeps an old list*). A `let` with no type takes the full row of its value, so the `let` adds no error of its own:

```blink
fn main() ! IO.Log {
    let f = fn() -> Int {
        io.log("x")
        1
    }                                // OK: `f` is `fn() -> Int ! IO.Log`
    let g: fn() -> Int = f            // ERROR E0574: annotated `let`
}
```

When the value is a fn literal with an inferred row, the error points at the literal, and a `note:` names the first operation in its body that adds an effect the slot lacks:

```blink
fn apply(f: fn(Int) -> Int, x: Int) -> Int {
    f(x)
}

fn main() ! IO.Log {
    apply(fn(n) {
        io.log("got {n}")
        n
    }, 42)                            // ERROR E0574
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
 --> app.bl:6:11
  |
6 |     apply(fn(n) {
  |           ^^^^^^^ expected pure `fn(Int) -> Int`, found `fn(Int) -> Int ! IO.Log`
  |
  = note: `io.log` at 7:9 adds `IO.Log`
  = note: `apply` requires a pure callback
  = help: to let `apply` take an effectful callback, write `fn apply(f: fn(Int) -> Int ! _, x: Int) -> Int ! _` (§4.15.2)
  = help: or remove `IO.Log` from the callback
```

**A function type inside a type argument.** In a type argument (of `List`, `Map`, `Channel` or any other type except the three below), the row of a function type must match the expected row exactly. An `Option`, a `Result` or a tuple cannot change after it exists, so it fits when what it holds fits: an `Option[fn() -> Int]` fits an `Option[fn() -> Int ! IO.Log]`. An `Option[List[fn() -> Int]]` does not fit an `Option[List[fn() -> Int ! IO.Log]]`, because of the list. `Arena` does not count here either: a `List[fn() -> Str ! Arena]` fits a `List[fn() -> Str]`, and the other way round (§5.2.1). Each element of a list or map literal fits on its own, by the rule above. The same rule holds for the row of a slot: a `List[Hold]` is not a `List[Hold[! IO.Print]]` (§4.15.5, *A slot inside a type argument*). A callback whose own parameter has a `! _`, such as middleware, follows §4.15.2 *Whose `_` it is*.

```blink
fn pure_f() -> Int {
    1
}

fn eff_f() -> Int ! IO.Log {
    io.log("eff")
    2
}

fn main() ! IO.Log {
    let ps: List[fn() -> Int] = [pure_f]
    let gs: List[fn() -> Int ! IO.Log] = [pure_f, eff_f]   // OK: each element fits
    let es: List[fn() -> Int ! IO.Log] = ps                // error[EffectMismatchInFnType]
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:13:42
   |
13 |     let es: List[fn() -> Int ! IO.Log] = ps
   |                                          ^^ expected `List[fn() -> Int ! IO.Log]`, found `List[fn() -> Int]`
   |
   = note: rows inside a type argument must match
   = help: give `ps` the type `List[fn() -> Int ! IO.Log]`
```

##### Fn values with different rows for one type parameter

When the arguments of a call give one type parameter `T` function types that differ only in a row, `T` gets the union of the rows. A row inside a parameter runs the other way, as above: `T` gets the effects that every argument accepts (`pick(ignore, run_pure)` below). The order of the arguments does not count.

Two fn values with different rows are no error by themselves. The error comes where the result meets a narrower type (E0574), or where a fn that does not declare the effect calls it (E0500). When the narrower type is the expected type of the call itself, the error is at the argument (*A written type* below):

```blink pending
fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}

fn pick[T](_a: T, b: T) -> T { b }
fn first[T](a: T, _b: T) -> T { a }
fn same_type[T](_a: T, _b: T) { }
fn run_pure(f: fn() -> Int) -> Int { f() }

fn quiet() -> Int {
    same_type(one, say)       // OK: nothing calls `say`
    let h = pick(one, say)    // OK: `h` is `fn() -> Int ! IO.Print`, and `pick(say, one)` gives the same type
    let g = first(one, say)   // OK: `g` has the same type as `h`, although `first` returns `one`
    let _ = g
    run_pure(h)               // error[E0574]
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:17:14
   |
17 |     run_pure(h)               // error[E0574]
   |              ^ expected pure `fn() -> Int`, found `fn() -> Int ! IO.Print`
   |
   = note: `h` has `IO.Print` because of the argument `say` at 14:23
   = help: to let `run_pure` take an effectful callback, write `fn run_pure(f: fn() -> Int ! _) -> Int ! _` (§4.15.2)
```

The note is required, for E0500 also: the argument that brought the effect can be many lines above the error. The clause rows of handler values (§4.7.1) and the fields of a generic struct literal follow the same rule: `pick(h1, h2)` and `Two { a: one, b: say }`, with `type Two[T] { a: T, b: T }`, take the union.

In each case below, a call compiles when one row for `T` fits every argument and the expected type. One case is stricter: a closure parameter with no written type gets its row before the compiler reads the body.

**A callback in the call.** A callback that gives back a `T` gives a value of that type, so the row of its result is in the union. A callback that takes a `T` and gives back another type adds nothing. Each callback that takes a `T` must accept the union. When only callbacks that take a `T` fix it, the row holds the effects that all of them accept:

```blink pending
type Loud = fn() -> Int ! IO.Print

fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}
fn run_pure(f: fn() -> Int) -> Int { f() }
fn ignore(_f: fn() -> Int ! IO.Print) -> Int { 0 }
fn swap(_f: fn() -> Int ! IO.Print) -> Loud { say }

fn use_with[T](f: fn(T) -> Int, x: T) -> Int { f(x) }
fn both[T](_f: fn(T) -> Int, _g: fn(T) -> Int) { }
fn pick[T](_a: T, b: T) -> T { b }
fn step[T](x: T, f: fn(T) -> T) -> T { f(x) }

fn main() {
    let _ = use_with(ignore, one)   // OK
    both(run_pure, ignore)          // OK: both accept a pure fn
    let g = pick(ignore, run_pure)  // OK: `g` takes only a pure fn
    let _ = g(one)                  // OK
    let _ = step(one, swap)         // OK: the result is `fn() -> Int ! IO.Print`
}
```

```blink pending
fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}
fn run_pure(f: fn() -> Int) -> Int { f() }
fn ignore(_f: fn() -> Int ! IO.Print) -> Int { 0 }

fn use_with[T](f: fn(T) -> Int, x: T) -> Int { f(x) }
fn pick[T](_a: T, b: T) -> T { b }

fn main() {
    let _ = use_with(run_pure, say)  // error[E0574] at `run_pure`
    let g = pick(ignore, run_pure)
    let _ = g(say)                   // error[E0574] at `say`
}
```

A callback that takes only a pure fn and gives back an effectful one does not accept its own result:

```blink
type Loud = fn() -> Int ! IO.Print

fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}
fn swap_pure(_f: fn() -> Int) -> Loud { say }
fn step[T](x: T, f: fn(T) -> T) -> T { f(f(x)) }

fn main() {
    let _ = step(one, swap_pure)     // error[E0574] at `swap_pure`
}
```

A closure literal is a callback like any other when it has no parameter, or when each parameter has a written type. A parameter with no written type gets its type before the compiler reads the body. When that type is `T`, it comes from the expected type of the call, or else from the other arguments. The body does not widen it:

```blink pending
type Loud = fn() -> Int ! IO.Print

fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}
fn or_make[T](_x: T, make: fn() -> T) -> T { make() }
fn step[T](x: T, f: fn(T) -> T) -> T { f(x) }
fn keep[T](x: T, f: fn(T) -> Int) -> T {
    let _ = f(x)
    x
}

fn main() {
    let _ = or_make(one, fn() { say })        // OK: the result is `fn() -> Int ! IO.Print`
    let _ = step(one, fn(_f: Loud) { say })   // OK: the same
    let h: Loud = step(one, fn(_f) { say })   // OK: `_f` is `Loud`
    let _ = h
    let _ = keep(one, fn(f) { f() })          // OK: `f` is `fn() -> Int`
}
```

```blink
type Loud = fn() -> Int ! IO.Print

fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}
fn step[T](x: T, f: fn(T) -> T) -> T { f(x) }
fn keep[T](x: T, f: fn(T) -> Int) -> T {
    let _ = f(x)
    x
}

fn main() {
    let _ = step(one, fn(_f) { say })         // error[E0574] at `say`: `_f` is `fn() -> Int`
    let h: Loud = keep(one, fn(f) { f() })    // error[E0574] at the closure: `f` is `Loud`
    let _ = h
}
```

The help for the first error writes the type of the parameter, `fn(_f: fn() -> Int ! IO.Print)`. The help for the second names the `let` type as the source of the row, and writes `fn(f: fn() -> Int)`.

**A written type.** A written type argument is `T`, and each argument must fit it. An expected type limits the result, and it fills a closure parameter with no written type (above). It does not change what a named fn must accept:

```blink pending
type Loud = fn() -> Int ! IO.Print

fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}
fn run_pure(f: fn() -> Int) -> Int { f() }
fn pair[T](a: T, b: T) -> List[T] { [a, b] }
fn keep[T](x: T, f: fn(T) -> Int) -> T {
    let _ = f(x)
    x
}

fn main() {
    let h: Loud = keep(one, run_pure)         // OK: the result is pure, and it fits `Loud`
    let xs: List[Loud] = pair(one, say)       // OK in both orders: a type argument matches exactly, so `T` is `Loud`
    let _ = h
    let _ = xs
}
```

```blink
type Loud = fn() -> Int ! IO.Print

fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}
fn run_pure(f: fn() -> Int) -> Int { f() }
fn pick[T](_a: T, b: T) -> T { b }
fn keep[T](x: T, f: fn(T) -> Int) -> T {
    let _ = f(x)
    x
}

fn main() {
    let h: fn() -> Int = pick(one, say)       // error[E0574] at `say`, in both orders
    let _ = h
    let _ = keep[Loud](one, run_pure)         // error[E0574] at `run_pure`
}
```

**A container.** In a tuple literal or a constructor call that is an argument, each value fits on its own, as in a list literal. A container that exists already, under a name or as the result of a call, keeps its exact row. An `Option`, a `Result` or a tuple is not a container in this rule, but a list in it is. The result of a call fixes the row only when the signature of the fn, or a container that exists already, fixes it. The `U` of `map` is free, so `hooks.map(fn(h) { h })` takes the row that the other arguments give. When the call has one such container, it fixes `T`, and the other values must fit it. When it has two that differ, neither fixes `T`: the call is an error at the first one that does not have the union, with a note at the other:

```blink pending
type Loud = fn() -> Int ! IO.Print

fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}
fn pick[T](_a: T, b: T) -> T { b }
fn put[T](_xs: List[T], _x: T) { }

fn accepted() {
    let _ = pick([one], [say])            // OK: `List[fn() -> Int ! IO.Print]`
    let _ = pick(Some(one), Some(say))    // OK: `Option[fn() -> Int ! IO.Print]`
    let loud = [say]
    put(loud, one)                        // OK: `one` fits
}

fn refused() {
    let calm = [one]
    let loud = [say]
    let _ = pick(calm, loud)              // error[E0574] at `calm`
    let _ = pick(loud, calm)              // error[E0574] at `calm`
    put(calm, say)                        // error[E0574] at `say`
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:21:18
   |
21 |     let _ = pick(calm, loud)              // error[E0574] at `calm`
   |                  ^^^^ expected `List[fn() -> Int ! IO.Print]`, found `List[fn() -> Int]`
   |
   = note: `loud` at 21:24 has `IO.Print`, and rows inside a type argument must match
   = help: give `calm` the type `List[fn() -> Int ! IO.Print]`
```

A container fixes the `_` of a signature in the same way (§4.15.2, *A list beside another source*). If neither container has the union, such as one with `IO.Print` and one with `IO.Log`, the help names the union type for both. The narrow list can also be a parameter, as in `join` here. No `let` can give it another type, so the help builds a new list:

```blink pending
type Loud = fn() -> Int ! IO.Print

fn pick[T](_a: T, b: T) -> T { b }

fn join(calm: List[fn() -> Int], loud: List[Loud]) -> List[Loud] {
    let wide: List[Loud] = calm.map(fn(f) { f })    // OK: a new list, and each `f` fits `Loud`
    pick(wide, loud)
}
```

**`if`, `match` and list literals.** With no expected type, the branches of an `if`, the arms of a `match` and the elements of a list literal follow the rules of the arguments above. The source of a spread does not fix the type: each of its elements counts as an element of the literal (§2.16 *List Literal Spread*):

```blink pending
fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}
fn run_pure(f: fn() -> Int) -> Int { f() }
fn ignore(_f: fn() -> Int ! IO.Print) -> Int { 0 }

fn accepted(c: Bool) {
    let _ = if c { [one] } else { [say] }         // OK: `List[fn() -> Int ! IO.Print]`
    let g = if c { run_pure } else { ignore }     // OK: `g` takes only a pure fn
    let _ = g(one)                                // OK
}

fn refused(c: Bool) {
    let calm = [one]
    let loud = [say]
    let _ = if c { calm } else { loud }           // error[E0574] at `calm`
    let _ = [loud, calm]                          // error[E0574] at `calm`
    let g = if c { run_pure } else { ignore }
    let _ = g(say)                                // error[E0574] at `say`
}
```

Without the error at `calm`, one list would have two types. A push of `say` through the wider one would put it in a list of pure fns.

(Panel vote: 6-0 on the union, the closure literals and the set of cases above; 6-0 after a second round on the untyped parameter; 5-1 on the two error sites. See [Rows of a Type Parameter rationale](../decisions/type-parameter-rows.md).)

**`a ?? b`.** `a ?? b` gives the type that `match a { Some(n) => n  None => b }` gives, rows included. So `b` can be a fn with more effects than the fn in `a`. Only the row can change: with `n: Int?`, `n ?? "x"` is an error at `"x"`.

```blink
type Quiet = fn() -> Int
type Loud = fn() -> Int ! IO.Print
type Taker = fn(Loud) -> Int

fn say() -> Int ! IO.Print {
    io.println("say")
    2
}
fn run_pure(f: Quiet) -> Int { f() }

fn finish(o: Quiet?) -> Int ! IO.Print {
    let f = o ?? say                    // OK: `f` is `fn() -> Int ! IO.Print`
    f()                                 // OK: `finish` declares `IO.Print`
}

fn refused(o: Quiet?, t: Taker?) {
    let l = [o ?? say]                  // OK: `l` is `List[fn() -> Int ! IO.Print]`
    let _: List[Loud] = l               // OK
    let _: List[Quiet] = l              // error[E0574] at `l`
    let f = o ?? say                    // OK: nothing calls `f`
    let _ = f()                         // error[E0500] at the call
    let _: Quiet = o ?? say             // error[E0574] at `say`
    let h = t ?? run_pure               // OK: `h` takes only a pure fn
    let _ = h(say)                      // error[E0574] at `say`
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:19:26
   |
19 |     let _: List[Quiet] = l              // error[E0574] at `l`
   |                          ^ expected `List[fn() -> Int]`, found `List[fn() -> Int ! IO.Print]`
   |
   = note: `l` has `IO.Print` because of `say` at 17:19
```

The note is required, for E0500 also. The clause row of a handler value follows the same rule:

```blink pending
fn go(o: Handler[IO.Log]?, h: Handler[IO.Log ! IO.Print]) {
    let l = [o ?? h]                    // OK: `List[Handler[IO.Log ! IO.Print]]`
    let _: List[Handler[IO.Log]] = l    // error[E0574] at `l`
}
```

In a chain, each operand adds its row:

```blink pending
type Quiet = fn() -> Int

fn say() -> Int ! IO.Print {
    io.println("say")
    2
}

fn go(o: Quiet?, p: Quiet?) {
    let l = [o ?? p ?? say]             // OK: `List[fn() -> Int ! IO.Print]`
    let _: List[Quiet] = l              // error[E0574] at `l`
}
```

A closure literal on the right gives the same result as a named fn. The inner type of `a` gives a type to a closure parameter that has none. It does not limit the effects:

```blink
type Quiet = fn() -> Int
type OnText = fn(Str) -> Int

fn go(o: Quiet?, t: OnText?) {
    let g = o ?? fn() {                 // OK: `g` is `fn() -> Int ! IO.Print`
        io.println("none")
        3
    }
    let _ = g()                         // error[E0500] at the call
    let h = t ?? fn(s) {                // OK: `s` is `Str`, and `h` is `fn(Str) -> Int ! IO.Print`
        io.println(s)
        s.len()
    }
    let _ = h("a")                      // error[E0500] at the call
}
```

The value in `a` exists already, however you write `a`. If it is a container, it keeps its exact row, as `n` does in the `match`. This holds also for the result of a call such as `map`, whose row is free when the call is an argument (*A container* above). Where the `match` has the error at `n`, `??` has it at `a`:

```blink
type Quiet = fn() -> Int
type Loud = fn() -> Int ! IO.Print

fn one() -> Int { 1 }
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}

fn go(oo: List[Quiet]?, ll: List[Loud]?, calm: List[Quiet], loud: List[Loud]) {
    let _ = oo ?? [one]                 // OK
    let _ = ll ?? [one]                 // OK: `one` fits, and the result is `List[Loud]`
    let _ = oo ?? [say]                 // error[E0574] at `say`
    let _ = Some([one]) ?? [say]        // error[E0574] at `say`
    let _ = ll ?? calm                  // error[E0574] at `calm`
    let _ = oo ?? loud                  // error[E0574] at `oo`
    let _: List[Loud] = oo ?? [say]     // error[E0574] at `oo`
    let _ = oo.map(fn(_l) { [one] }) ?? [say]   // error[E0574] at `say`
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:16:13
   |
16 |     let _ = oo ?? loud                  // error[E0574] at `oo`
   |             ^^ expected `List[fn() -> Int ! IO.Print]?`, found `List[fn() -> Int]?`
   |
   = note: `loud` at 16:19 has `IO.Print`, and rows inside a type argument must match
   = help: build a new list from the one in `oo`: `match oo { Some(l) => l.map(fn(f) { f })  None => loud }`
```

The help for `oo ?? [say]` builds a new list in the same way. This program compiles:

```blink
type Quiet = fn() -> Int
type Loud = fn() -> Int ! IO.Print

fn say() -> Int ! IO.Print {
    io.println("say")
    2
}

fn run_all(oo: List[Quiet]?) ! IO.Print {
    let all: List[Loud] = match oo {
        Some(l) => l.map(fn(f) { f })   // OK: a new list, and each `f` fits `Loud`
        None => [say]
    }
    for f in all {
        let _ = f()
    }
}
```

(Panel vote: 6-0 on each point. See [Row of `??` rationale](../decisions/coalesce-row.md).)

#### 4.15.2 Wildcard Effect Forwarding

When a higher-order function should propagate whatever effects its callback performs, use `! _` (wildcard) in both the callback type and the function's own effect list:

```blink
// Iterator.map forwards callback effects
fn map[U](self, f: fn(T) -> U ! _) -> Iterator[U] ! _ {
    // effects from f flow through to caller
}

// filter forwards callback effects
fn filter(self, pred: fn(T) -> Bool ! _) -> Iterator[T] ! _ {
    // effects from pred flow through to caller
}

// fold forwards callback effects
fn fold[U](self, init: U, f: fn(U, T) -> U ! _) -> U ! _ {
    let mut acc = init
    for item in self {
        acc = f(acc, item)
    }
    acc
}

// for_each forwards callback effects
fn for_each(self, f: fn(T) -> () ! _) ! _ {
    for item in self {
        f(item)
    }
}
```

> **v1 note.** The `Iterator` adapters above illustrate the *shape* of wildcard forwarding; they do not describe v1 `Iterator`. In v1 the built-in `Iterator[T]` carrier is **pure** — an adapter callback that performs effects is a compile error, and no v1 surface signature spells the effect row (§3c.1 *Effectful Iteration: Deferred to v2*). The `! _` forwarding shown here is the reserved v2 shape and the live mechanism for ordinary user higher-order functions. It is used here because it is the clearest worked example of the wildcard rule.

The wildcard `_` means: "whatever effects the callback has, this function has too." At call sites, the compiler resolves `_` to the concrete effects of the callback passed:

```blink
fn process_items(items: List[Item]) ! DB.Read, IO.Log {
    items.into_iter()
        .filter(fn(item) { item.is_active() })          // pure callback: _ = (nothing)
        .map(fn(item) {
            let price = db.query_one(t"SELECT ...")?       // _ = DB.Read
            io.log("Processing {item.id}")               // _ = IO.Log
            item.with_price(price)
        })
        .for_each(fn(item) {
            io.log("Done: {item.id}")                    // _ = IO.Log
        })
}
```

**Multiple wildcard parameters:** When a function takes multiple effectful callbacks, their effects are unioned. A container that exists already fixes the row instead (*A list beside another source*, below):

```blink
fn zip_with[A, B, C](
    iter_a: Iterator[A],
    iter_b: Iterator[B],
    f: fn(A, B) -> C ! _
) -> Iterator[C] ! _ {
    // _ in return position = union of all _ parameters
}
```

**Wildcard with explicit effects:** A function may have both its own effects and forwarded callback effects:

```blink
fn logged_map[U](self, label: Str, f: fn(T) -> U ! _) -> Iterator[U] ! IO.Log, _ {
    io.log("Starting {label}")
    self.map(f)
}
```

Here `! IO.Log, _` means: this function always requires `IO.Log` (for its own logging), plus whatever the callback needs.

**Handler parameters.** A handler parameter can carry the wildcard in its clause row (§4.7.1, *The clause row*). `Handler[E ! _]` forwards the effects that the operation bodies of the handler perform:

1. `Handler[E ! _]` may appear only where `fn(..) ! _` may: in a parameter type of a function whose own row has `_`.
2. Inside the callee, `_` is opaque. `with h` is charged `_`, as a call of a `fn() ! _` parameter is.
3. At each call site, `_` is one union of the rows of all the `! _` arguments: the rows of the closures and the clause rows of the handlers. A handler with an empty clause row adds nothing. A container that exists already fixes the row instead (*A list beside another source*, below).
4. Projection (§4.7.1) keeps the clause row and runs before the union.
5. The row is never reduced. The caller is charged the full row of each argument (the row of a closure or the clause row of a handler), even when the callee discharges part of it with an inner `with`. This holds the same for closure arguments and handler arguments.
6. If the caller lacks an effect of the union, E0500 fires at the call, and the message names the argument.

```blink
fn run_job(job: fn() -> () ! _, h: Handler[DB ! _]) ! _ {
    with h {
        job()
    }
}

fn nightly() ! DB, IO.Log {
    run_job(fn() { io.log("start") }, logging_db("nightly"))
    // _ = IO.Log (the closure) + DB, IO.Log (the clause row of logging_db)
}

fn bad_nightly() ! IO.Log {
    run_job(fn() { io.log("start") }, logging_db("nightly"))   // ERROR E0500: missing DB
}
```

**Whose `_` it is.** A signature has one `_`, with one exception: a function type or a fn literal that has a `! _` parameter of its own has its own `_`. Middleware has such a type. Its `next` is a callback with a `_`:

```blink
fn traced(next: fn(Int) -> Int ! _) -> (fn(Int) -> Int ! (IO.Print, _)) {
    fn(n: Int) -> Int {
        io.println("call {n}")
        next(n)
    }
}

fn pure_next(next: fn(Int) -> Int) -> fn(Int) -> Int {
    next
}

fn wrap(
    mw: fn(fn(Int) -> Int ! _) -> (fn(Int) -> Int ! _),
    f: fn(Int) -> Int ! _,
) -> (fn(Int) -> Int ! _) {
    mw(f)
}

fn double(n: Int) -> Int {
    n * 2
}

fn main() ! IO.Print {
    let f = wrap(traced, double)       // fn(Int) -> Int ! IO.Print: `traced` adds IO.Print
    io.println("{f(4)}")               // prints "call 4", then "8"
}

fn run_pure() -> Int {
    let f = wrap(traced, double)       // OK: `wrap` calls neither the result of `mw` nor `f`
    f(4)                               // error[UndeclaredEffect]: IO.Print
}

fn run_old() -> Int {
    wrap(pure_next, double)(4)         // error[EffectMismatchInFnType]: `next` must take any row
}
```

In the type of `mw`:

- The `_` on the parameter of `mw` means every row: `wrap` may pass any handler to `mw`. So a function that takes a pure `next`, or a `next` with a fixed row, does not fit.
- The `_` on the result of `mw` is the row of `next` and the effects that `mw` adds. The effects that `mw` adds are part of the `_` of `wrap`, as the row of `f` is. So `mw` alone is a source of `_` (*Source of `_`*, below).

The `_` of `next` is the row of `next`, and only the fn type or the literal that declares `next` knows it. A value with that row fits no place outside. It is E0574 at an argument, a `let`, an assignment, a field, a list element and a `return`:

```blink
fn try_it(mw: fn(fn(Int) -> Int ! _) -> (fn(Int) -> Int ! _)) -> Int ! _ {
    mw(fn(n: Int) -> Int { n })(1)
}

fn main() {
    let mut keep = fn(n: Int) -> Int { n }
    let mut stash: List[fn(Int) -> Int] = []
    let _ = try_it(fn(next) {
        keep = next                    // error[EffectMismatchInFnType]
        stash.push(next)               // error[EffectMismatchInFnType]
        next
    })
}
```

With no such rule, a pure function could call `stash[0]` and run a handler that prints. The type that the compiler infers for a binding does not help: with `let mut stash = []`, the `push` is E0574 too.

```
error[EffectMismatchInFnType]: `next` cannot leave the literal that declares it
  --> stash.bl:10:20
   |
10 |         stash.push(next)
   |                    ^^^^ the row of `next` is known only in this literal
   |
   = note: `next` is declared at stash.bl:8:23, and its `_` means every row
   = note: `stash` is declared outside the literal, at stash.bl:7:13
   = help: call `next` in the literal, or return it
```

A result type names each effect that the middleware adds. An effect that it does not name is E0574, because a `_` there is the row of `next` and nothing else:

```blink
fn hidden(next: fn(Int) -> Int ! _) -> (fn(Int) -> Int ! _) {
    fn(n: Int) -> Int {                // error[EffectMismatchInFnType]
        io.println("call {n}")
        next(n)
    }
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
 --> hidden.bl:2:5
  |
2 |     fn(n: Int) -> Int {
  |     ^^^^^^^^^^^^^^^^^ this literal does `IO.Print`, and the declared row is the row of `next`
  |
  = note: `io.println` at 3:9 adds `IO.Print`
  = help: write the result type as `(fn(Int) -> Int ! (IO.Print, _))`
```

**A function that makes middleware** can have a `! _` parameter too. Then the `_` on the result of the middleware is the row of `next` and the `_` of the function around it, and the caller is charged for both:

```blink
// The type of `fallback(noisy)` is fn(fn(Int) -> Int ! _) -> (fn(Int) -> Int ! (IO.Print, _))
fn fallback(alt: fn(Int) -> Int ! _) -> (fn(fn(Int) -> Int ! _) -> (fn(Int) -> Int ! _)) {
    fn(next) {
        fn(n: Int) -> Int {
            if n < 0 { alt(n) } else { next(n) }
        }
    }
}

fn noisy(n: Int) -> Int ! IO.Print {
    io.println("below zero: {n}")
    0
}

fn double(n: Int) -> Int {
    n * 2
}

fn main() ! IO.Print {
    let f = fallback(noisy)(double)    // fn(Int) -> Int ! IO.Print
    io.println("{f(4)}")               // prints "8"
}

fn run_pure() -> Int {
    fallback(noisy)(double)(4)         // error[UndeclaredEffect]: IO.Print
}
```

The caller is charged the row of `alt` even when the middleware does not keep `alt`. This is rule 5 of *Handler parameters*: the charge can be too high, but no effect is hidden.

```blink
fn tagged(make_tag: fn() -> Int ! _) -> (fn(fn(Int) -> Int ! _) -> (fn(Int) -> Int ! _)) ! _ {
    let tag = make_tag()                         // runs once, here
    fn(next) { fn(n: Int) -> Int { next(n) + tag } }
}

fn read_tag() -> Int ! IO.Print {
    io.println("read the tag")
    100
}

fn main() ! IO.Print {
    let mw = tagged(read_tag)                    // prints "read the tag"
    let f = mw(fn(n: Int) -> Int { n })          // fn(Int) -> Int ! IO.Print, although `f` prints nothing
    io.println("{f(1)}")                         // prints "101"
}
```

A fn literal with no `! _` parameter has no `_` of its own. A `_` that it uses is the one around it, as in `alt` above.

**Impl-chosen rows.** A trait method with no parameter that is a source of `_` (*Source of `_`*) may still write `! _`. Then `_` means that each impl declares its own row for that method, and E0904 does not bound that row. A trait method that has such a parameter keeps the meaning above: `_` stands for the rows of the arguments. So the meaning of `_` in a trait method depends on whether the method has a parameter that is a source.

Only a row with no `_` bounds the impls of a trait method. Effects beside an impl-chosen `_` add to the charge at a call through a type parameter and limit no impl. They are also the row of a type that keeps the default body of the method (see *Default bodies under an impl-chosen `_`* below). For example, `! IO.Log, _` is legal on such a method, and every impl may still choose a row without `IO.Log`.

The empty row stays the default contract of a trait method. Write `! _` on a method without a callback only when its impls must do effects that the trait cannot name ahead, as cleanup does. An impl for a type with a row slot takes `_` from the slot (§4.15.5). `Closeable` (§3.6) and `Scoped` (§4.7.2) are the traits of this specification that do.

**Source of `_`.** A `_` in the row of a function or of an impl method needs a source: a `! _` callback or handler parameter, a callback parameter whose result has a `_` row (*Whose `_` it is*, above), a type parameter whose bound has a method with a `_` row, or the row slot of the self type of an impl (§4.15.5). A `_` in the return type of a fn is sourced by its `! _` parameters, and a parameter of the form `T[! _]` is one of them. A `_` in the type arguments of a parameter is a source too (*A list of callbacks as a source*, below). A `_` in the declaration of a trait method has no such need, because it is the impl-chosen contract above. A `final` trait method is the one exception (see *Default bodies under an impl-chosen `_`* below). An impl method that forwards the row of a type parameter has a source:

```blink
type Guard[T] {
    inner: T
}

impl[T: Closeable] Closeable for Guard[T] {
    fn close(self) ! _ {            // OK: the bound `T: Closeable` has a `_` method
        self.inner.close()
    }
}
```

A `_` with no source is `error[UnsourcedEffectWildcard]` (E0551). It is the only error for that row: E0904 does not fire on the same method.

```blink
impl Closeable for Res {
    fn close(self) ! _ {            // ERROR E0551
        fs.close_fd(self.fd)
    }
}

fn g() ! _ {}                       // ERROR E0551
```

```
error[UnsourcedEffectWildcard]: `_` in the row of `Res.close` has no source
  --> res.bl:2:22
   |
 2 |     fn close(self) ! _ {
   |                      ^ no `! _` parameter, and no type parameter whose bound has a `_` method
   |
   = help: name the effects `close` performs
```

**A list of callbacks as a source.** A `_` at any depth in the type arguments of a parameter is a source of `_`: `List[Hold[! _]]`, `Map[Str, Hold[! _]]`, `Option[Hold[! _]]`, `List[fn() -> () ! _]`. So is a `_` in the result of a callback parameter: `make: fn() -> List[Hold[! _]]`, or `make: fn() -> Hold[! _]`. A call is charged the row that the type of the argument has:

```blink pending
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn run_all(xs: List[Hold[! _]]) ! _ {           // OK: `xs` is a source of `_`
    for h in xs {
        (h.f)()
    }
}

fn run_named(m: Map[Str, List[fn() -> () ! _]]) ! _ {
    for (_name, fs) in m {
        for f in fs {
            f()
        }
    }
}

fn run_made(make: fn() -> List[Hold[! _]]) ! _ {
    for h in make() {
        (h.f)()
    }
}

fn first(xs: List[Hold[! _]]) -> Hold[! _] {    // the result has the row of `xs`
    xs.get(0).unwrap()
}

fn count(xs: List[Hold[! _]]) -> Int {          // calls no callback, so it has no `! _`
    xs.len()
}

fn calm() -> Int {
    run_all([Hold { f: quiet }])                // OK: charged nothing
    run_made(fn() { [Hold { f: quiet }] })      // OK: charged nothing
    let h = first([Hold { f: loud }])           // OK: `first` calls nothing
    let n = count([h])                          // OK: `count` takes a list of any row
    (h.f)()                                     // error[UndeclaredEffect]: `h` is a `Hold[! IO.Print]`
    n
}

fn noisy() {
    let xs = [Hold { f: loud }]
    run_all(xs)                                 // error[UndeclaredEffect]: `xs` has `IO.Print`
}

fn named() {
    let m: Map[Str, List[fn() -> () ! IO.Print]] = Map.new()
    run_named(m)                                // error[UndeclaredEffect]: the type of `m` has `IO.Print`
}

fn main() {
    io.println("{calm()}")
    noisy()
    named()
}
```

```
error[UndeclaredEffect]: `noisy` may not perform `IO.Print`
  --> app.bl:50:5
   |
50 |     run_all(xs)
   |     ^^^^^^^^^^^ `_` of `run_all` holds `IO.Print` from the argument `xs`
   |
   = help: add `IO.Print` to the row of `noisy`
```

The charge comes from the type, and not from what the list holds at run time. In `named`, `m` is empty and the call is still charged `IO.Print`. As in rule 5 of *Handler parameters*, the charge can be too high, but no effect is hidden.

A `_` in a parameter of a callback is not a source. It means that the callback must take any row (*Whose `_` it is*, above), so it says nothing about what the caller gives. A `_` in a parameter of a function type is never a source, also when that function type is inside a type argument:

```blink
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn run_with(k: fn(List[Hold[! _]]) -> ()) ! _ {     // error[UnsourcedEffectWildcard]
    k([Hold { f: quiet }])
}

fn main() {
    run_with(fn(_xs) {})
}
```

```
error[UnsourcedEffectWildcard]: `_` in the row of `run_with` has no source
  --> app.bl:11:45
   |
11 | fn run_with(k: fn(List[Hold[! _]]) -> ()) ! _ {
   |                                             ^ no source for this `_`
   |
   = note: the `_` in a parameter of `k` means that `k` takes any row
   = help: name the effects `run_with` performs
   = help: or take the callbacks from the caller: `xs: List[Hold[! _]]`, or `k: fn() -> List[Hold[! _]]`
```

**A list beside another source.** A signature has one `_`, and a call has one row for it. A call finds that row as it finds a type parameter `T` (§4.15.1, *A container*): a container that exists already fixes it, and the other arguments must fit.

```blink pending
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn both(xs: List[Hold[! _]], k: fn() -> () ! _) ! _ {
    k()
    for h in xs {
        (h.f)()
    }
}

fn give(ch: Channel[Hold[! _]], h: Hold[! _]) ! Async {
    ch.send(h)
}

fn accepted() ! IO.Print {
    let louds = [Hold { f: loud }]
    both(louds, quiet)                          // OK: `quiet` fits, and the call is charged `IO.Print`
    both([Hold { f: quiet }], loud)             // OK: each element of a literal fits on its own
    let wide: List[Hold[! IO.Print]] = [Hold { f: quiet }]
    both(wide, loud)                            // OK: `wide` has the row of `loud`
}

fn refused(ch: Channel[Hold]) ! IO.Print, Async {
    let quiets = [Hold { f: quiet }]
    both(quiets, loud)                          // error[EffectMismatchInFnType] at `loud`
    give(ch, Hold { f: loud })                  // error[EffectMismatchInFnType] at `loud`
}

fn hidden() {
    both([Hold { f: loud }], quiet)             // error[UndeclaredEffect]: `_` holds `IO.Print` from the list
}

fn main() {
    accepted()
    hidden()
}
```

`both` only reads its list, and `both(quiets, loud)` is still an error. `give` has the same form, and it puts its second argument into the container. A caller sees only the signature, so the two calls have the same answer.

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:32:18
   |
32 |     both(quiets, loud)
   |                  ^^^^ `loud` does `IO.Print`, and `_` of `both` is the empty row here
   |
   = note: `quiets` at 32:10 is a list that exists already, so its type `List[Hold]` fixes `_`
   = help: give the list the row where you make it: `let quiets: List[Hold[! IO.Print]] = [Hold { f: quiet }]`
```

This rule is for a `_` inside a type argument of the parameter, such as `List[Hold[! _]]`. A parameter `T[! _]`, such as `Server[! _]`, does not fix `_`, also when a field of `T` is a list. Its slot joins the union, so a builder can add an effect to the row of its argument (§4.15.5, *A builder returns a new value*). An `Option`, a `Result` or a tuple does not fix `_` either, because it fits when what it holds fits (§4.15.5, *A slot inside a type argument*). A list in it does. The body of the builder must make a new list, as the spread does here (§4.15.5, *A new value that keeps an old list*):

```blink
type Hold[! _] {
    f: fn() -> () ! _
}

type Hooks[! _] {
    all: List[Hold[! _]]
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn with_hook(s: Hooks[! _], h: Hold[! _]) -> Hooks[! _] {
    Hooks { all: [..s.all, h] }
}

fn main() {
    let s1 = with_hook(Hooks { all: [] }, Hold { f: quiet })
    let s2 = with_hook(s1, Hold { f: loud })    // OK: a `Hooks[! IO.Print]`; `s1` keeps its empty row
    io.println("{s1.all.len()} {s2.all.len()}") // prints "1 2"
}
```

The rule is the same when the fn returns the list, when it takes two lists, when a callback gives the list, and when the container is a type of the program:

```blink pending
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

type Cell[T] {
    put: fn(T) -> ()
}

fn run_quiet(h: Hold) {
    (h.f)()
}

fn with_one(xs: List[Hold[! _]], h: Hold[! _]) -> List[Hold[! _]] {
    xs.append([h])
}

fn run_two(xs: List[Hold[! _]], ys: List[Hold[! _]]) ! _ {
    for h in xs {
        (h.f)()
    }
    for h in ys {
        (h.f)()
    }
}

fn feed(c: Cell[Hold[! _]], h: Hold[! _]) {
    (c.put)(h)
}

fn run_made(make: fn() -> List[Hold[! _]], k: fn() -> () ! _) ! _ {
    k()
    for h in make() {
        (h.f)()
    }
}

fn make_quiet() -> List[Hold] {
    [Hold { f: quiet }]
}

fn main() {
    let quiets = [Hold { f: quiet }]
    let louds = [Hold { f: loud }]
    let a = with_one(louds, Hold { f: quiet })      // OK: a `List[Hold[! IO.Print]]`
    let b = with_one(quiets, Hold { f: loud })      // error[EffectMismatchInFnType] at `loud`
    run_two(quiets, louds)                          // error[EffectMismatchInFnType] at `quiets`
    run_made(make_quiet, loud)                      // error[EffectMismatchInFnType] at `loud`
    let c = Cell { put: run_quiet }
    feed(c, Hold { f: loud })                       // error[EffectMismatchInFnType] at `loud`
    feed(Cell { put: run_quiet }, Hold { f: loud }) // error[EffectMismatchInFnType] at `run_quiet`
    io.println("{a.len() + b.len()}")
}
```

When two containers that exist already differ, the error is at the first one that does not have the union, as at `quiets` in the call of `run_two`. The result type of a named fn fixes the row, as `make_quiet` does. In a new `Cell`, `put` must accept the row that the other argument gives, so the error is at `run_quiet`.

A list that is a parameter has no `let` that can give it another row. Then the caller passes a copy, and the help of the error shows it with the names of the program: `both(hooks.map(fn(h) { h }), loud)`. The author of a fn can make the copy unnecessary with a type parameter. In `each_and`, `T` is the type of an element, `Hold`, so `hooks` is not a source of `_`. The `_` comes from the two callbacks:

```blink
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn both(xs: List[Hold[! _]], k: fn() -> () ! _) ! _ {
    k()
    for h in xs {
        (h.f)()
    }
}

fn each_and[T](xs: List[T], run: fn(T) -> () ! _, k: fn() -> () ! _) ! _ {
    k()
    for x in xs {
        run(x)
    }
}

fn start(hooks: List[Hold]) ! IO.Print {
    both(hooks.map(fn(h) { h }), loud)          // OK: a new list, and each `h` fits its row
    each_and(hooks, fn(h) { (h.f)() }, loud)    // OK, with no copy: `hooks` is no source of `_`
}

fn main() {
    start([Hold { f: quiet }])                  // prints "loud" two times
}
```

**Default bodies under an impl-chosen `_`.** A trait method with an impl-chosen `_` may have a default body (§3.6). In that body `_` is empty: `Self` is not a source of `_`. The body may perform only the effects written beside `_`, which are the fixed part of the row. An effect that the body performs and the fixed part does not hold is E0500 at the operation. `State` is the exception: a default body that touches module state, when the fixed part does not name `State`, is E0552 at the method name, and its first `help:` gives `! State, _` (§4.16.1 *A trait default body*). A call of a method of `Self` that has a `_` row, `m` itself included, is E0500 too, because that call is charged `_`.

The empty default is the intended use of a `! _` default: an optional hook that most types leave alone and a few override with effects.

```blink
trait Hook {
    fn before(self) ! _ { }                  // OK: the default does nothing
    fn run(self) ! _
}

trait Banner {
    fn show(self) ! IO.Print, _ {            // OK: the body performs only the fixed part
        io.println("banner")
    }
}
```

An effect with no source in a default body is an error. The first `help:` names the effect to write beside `_`, and the second names the other repairs. No `fix:` is given, because the first repair widens the charge of every call through `T: Tr` and of every type that keeps the default. The default of this trait performs `IO.Print` and the fixed part does not hold it:

```blink
trait Tr {
    fn m(self) ! _ {
        io.println("x")             // ERROR E0500: the default body may not perform `IO.Print`
    }
}

type A { }
impl Tr for A { }

fn g[T: Tr](t: T) ! _ {
    t.m()
}

fn main() {
    g(A { })                        // main is charged nothing: the fixed part of `Tr.m` is empty
}
```

```
error[UndeclaredEffect]: `io.println` needs `IO.Print`, which the default body of `Tr.m` may not perform
  --> tr.bl:3:9
   |
 3 |         io.println("x")
   |         ^^^^^^^^^^^^^^^ `_` holds no effect in a default body
   |
   = help: name `IO.Print` beside `_`: `! IO.Print, _`
   = help: or override `m` in each impl, or remove the default body
```

A call of a `_` method on `self` in a default body gets a `help:` that points to the free-function form. The free function has a source for `_`, because its type parameter has a bound with a `_` method:

```blink
trait Res {
    fn close(self) ! _
    fn shut(self) ! _ {
        self.close()                // ERROR E0500: `_` holds no effect in a default body
    }
}

fn shut[T: Res](t: T) ! _ {         // OK: write the code as a free function
    t.close()
}
```

```
error[UndeclaredEffect]: call to `Self.close` needs `_`, which a default body may not use
  --> res.bl:4:9
   |
 4 |         self.close()
   |         ^^^^^^^^^^^^ `Self` is not a source of `_`
   |
   = help: write it as a free function: `fn shut[T: Res](t: T) ! _ { t.close() }`
```

A type whose impl does not override the method keeps the default, and its row for the method is the fixed part of the trait row. The body is not read, and the rows of the other methods of the type do not join it. A concrete call is charged that row. A call through a type parameter is charged the fixed part and `_`. At a call of a function whose row has `_`, the type-argument rule of §4.15.3 adds that row. An impl that overrides the method has the row that it writes, as before.

```blink
trait Tr {
    fn m(self) ! IO.Print, _ {
        io.println("x")
    }
}

type A { }
impl Tr for A { }                   // A keeps the default: the row of A.m is IO.Print

type B { }
impl Tr for B {
    fn m(self) { }                  // B overrides: the row of B.m is empty
}

fn g[T: Tr](t: T) ! _ {
    t.m()
}

fn quiet() {
    B { }.m()                       // OK: charged the row of B.m
    A { }.m()                       // ERROR E0500: missing IO.Print
    g(B { })                        // OK: _ = (nothing)
}

fn loud() ! IO.Log {
    g(A { })                        // ERROR E0500: missing IO.Print
}

fn main() ! IO.Print {
    g(A { })                        // OK: _ = IO.Print; prints "x"
}
```

At a caller that lacks the effect, the E0500 for a type that keeps a default carries a `note:` that names the default:

```
error[UndeclaredEffect]: call to `A.m` needs `IO.Print`
  --> app.bl:19:5
   |
19 |     A { }.m()
   |     ^^^^^^^^^ missing `IO.Print`
   |
   = note: `A.m` uses the default of `Tr.m`, whose row is `IO.Print`
```

The row of a type that keeps a default does not depend on the other methods of the trait. An empty default charges nothing, and the row that a type chooses for one `_` method never joins the row of another:

```blink
type Loud { }
impl Hook for Loud {
    fn run(self) ! IO.Log { io.log("run") }
}

fn quiet() {
    Loud { }.before()               // OK: charged nothing. The row of Loud.run does not join it
}
```

A default that forwards to another `_` method of `Self` is not expressible as a trait default. Write it as a free function, as above.

A supertrait default has the same rule. A subtrait cannot redeclare the method (E0733). At a call through `T: Sub`, the type-argument rule reaches the supertrait method (§4.15.3), and a type that keeps the default adds its fixed part:

```blink
trait Base {
    fn m(self) ! IO.Log, _ {
        io.log("base")
    }
}

trait Sub: Base {
    fn n(self)
}

type X { }
impl Base for X { }
impl Sub for X {
    fn n(self) { }
}

fn go[T: Sub](t: T) ! _ {
    t.m()
}

fn main() ! IO.Log {
    go(X { })                       // OK: _ = IO.Log, the fixed part of Base.m
}
```

A `final` trait method has no impl that chooses its row, so the reason for the exemption above does not hold. Its `_` needs a source like the `_` of a function, and `Self` is not one. A `final` method that has neither a parameter that is a source of `_` (*Source of `_`*) nor a type parameter with a bound that has a `_` method has a `_` with no source: E0551. The message says that `final` means no impl chooses the row.

```blink
trait Tr {
    final fn m(self) ! IO.Print, _ {    // ERROR E0551
        io.println("x")
    }
}
```

```
error[UnsourcedEffectWildcard]: `_` in the row of final `Tr.m` has no source
  --> tr.bl:2:36
   |
 2 |     final fn m(self) ! IO.Print, _ {
   |                                  ^ `final` means no impl chooses the row, so this `_` has no source
   |
   = help: name the effects: `! IO.Print`
   = help: remove `_` and keep `final`. A generic caller whose only source of `_` was `Tr.m` must then name its effects
```

The repair is to remove `_`. It is a `help:` and not a `fix:`: a generic caller, in this package or in another, whose only source of `_` was `Tr.m` has no source left and gets E0551 until its author names the effects. Removing `final` is not the repair: it makes the default open and leaves `_` impl-chosen.


#### 4.15.3 Call-Site Resolution

- **Concrete effect function types** (`fn(T) -> U ! IO.Log`): The caller must hold the required effects at the call site.

- **Wildcard forwarding** (`! _`): `_` resolves at each call site to the concrete effects of the callback argument. A `Handler[E ! _]` argument counts with its clause row (§4.15.2, *Handler parameters*). An argument whose type has the `_` in a type argument counts with the row in its type (§4.15.2, *A list of callbacks as a source*).

- **Pure callbacks in wildcard positions**: When every source of `_` in a call is pure, `_` resolves to the empty effect set. The function is pure at that call site.

- **Call of an impl-chosen method on a concrete type** (§4.15.2, *Impl-chosen rows*): The call is charged the row of that impl. A type whose impl does not override a default method has, as its row for that method, the fixed part of the trait row (§4.15.2, *Default bodies under an impl-chosen `_`*). This includes the calls that a `with` item makes (§4.7.2, §5.5).

- **Call of an impl-chosen method through a type parameter**: The call is charged `_`, and inside the callee `_` is opaque. The enclosing function must have `_` in its row. If it does not, E0500 fires at the call, with the help "add `! _`".

  ```blink
  fn shut[T: Closeable](t: T) {
      t.close()                     // ERROR E0500: `T.close` has an impl-chosen row; add `! _`
  }

  fn shut_ok[T: Closeable](t: T) ! _ {
      t.close()
  }
  ```

- **Type arguments**: At each call of a function whose row has `_`, the row of each type argument's impl joins `_`. For each type parameter of the callee, and for each method with a `_` row in the bounds of that parameter (supertraits included, so `T: Closeable` brings `Scoped.enter` and `Scoped.exit` through the bridge of §4.7.2), the impl row of the type argument is added. This union comes in addition to the callback and handler sources above. For a type argument whose impl keeps a default, the impl row is the fixed part of the trait row. It uses the signature of the callee only: the body is not read, so the caller pays for each `_` method of the bound, not only for the ones the body calls. If the row of the callee has no `_`, its type arguments add nothing.

  ```blink
  fn main() ! FS {
      let f = FileHandle { fd: 3, path: "a.txt" }
      shut_ok(f)                    // _ = FS, the row of FileHandle.close (§3.6)
  }
  ```

#### 4.15.4 Interaction with Existing Features

**Effect composition (§4.5):** Wildcard effects compose with explicit effects following the same propagation rules. A caller must declare at least all effects that resolve through `_`, except `Arena` (§5.2.1):

```blink
fn caller() ! DB.Read {
    items.map(fn(x) { db.query(t"...") })  // OK: _ resolves to DB.Read, caller has it
}

fn bad_caller() {
    items.map(fn(x) { db.query(t"...") })  // ERROR E0500: missing DB.Read
}
```

**Handlers (§4.7):** Handlers can intercept effects that flow through wildcards:

```blink
test "map with mock DB" {
    with mock_db() {
        let results = items.map(fn(x) { db.query(t"...") })
        // handler intercepts DB.Read flowing through map's _
    }
}
```

**Closures (§2.8):** Closures used as effectful callbacks follow the same capture rules. Effect annotations on the closure type describe what the closure *body* does, not what it captures.

**A closure is charged at its call.** Making a closure charges nothing (§2.20). Its row stays on its type (§4.15.1). A call of the closure charges the row at that call, under the handlers in force there (§4.7), and a pass to a `! _` parameter charges it at that call (§4.15.2 rule 5). A closure that nothing calls is never charged. This holds for `UndeclaredEffect` (E0500) in every fn and for `UnhandledEffect` (E0539) at a root. No call is hidden, because the row travels with the value through a parameter, a field, a list element and a return type. A slot whose type is pure takes no effectful closure (`EffectMismatchInFnType`, E0574, §4.15.1).

```blink
effect Counter {
    effect Inc { fn inc(n: Int) -> Int }
}

fn unused() {
    let _f = fn(x: Int) -> Int { counter.inc(x) }  // OK: no call, no charge
}

fn make() -> (fn(Int) -> Int ! Counter.Inc) {      // `make` is pure
    fn(x: Int) -> Int { counter.inc(x) }
}

fn main() {
    let f = fn(x: Int) -> Int { counter.inc(x) }   // OK: no charge here
    with handler Counter {
        fn inc(n: Int) -> Int { n + 10 }
    } {
        io.println("{f(5)}")                       // OK: prints 15
    }

    let g = make()                                 // OK: no charge here
    io.println("{g(1)}")                           // ERROR E0539: no `with` discharges `Counter.Inc`
}
```

The error is at the call. A `note:` names the closure binding and the line of the operation that brings in the effect:

```
error[UnhandledEffect]: unhandled effect `Counter.Inc` in `main`
  --> src/app.bl:22:19
   |
22 |     io.println("{g(1)}")
   |                  ^^^^ `g` has the row `! Counter.Inc`
   |
   = note: `Counter.Inc` comes from `counter.inc` at src/app.bl:10:25, in the closure `make` returns
   = help: wrap the call in `with <handler> { ... }` (§4.12)
```

In a fn that is not a root, the same call is E0500 at the call, and the `note:` names the same line.

**async.spawn (§4.13):** For `f: fn() -> T ! r`, `async.spawn(f)` has the type `Handle[T]` and charges `Async + r` at the spawn site (§4.13 *The type of a spawn*). The spawn must be written in an `async.scope` of the same function (E0652, §4.13 *The owner of a task*); the row does not change with it. The task's row is part of the row of the fn that spawns it. The existing E0650 restriction on captures of a mutable root still applies, and so does the freeze of the shared cells its captures reach (§2.8 *Shared cells in a spawned task*). A handler in force at the spawn site whose captures reach a shared cell is homed (§2.8 *Handlers in a spawned task*). A function value whose row contains `State` cannot be spawned (E0651, §4.16.6).

#### 4.15.5 A Type That Stores a Callback

A type can store a callback in a field. The row of the callback must stay on the type, or a call through the field would hide an effect. A type that stores a callback with an effect row carries one **row slot**: one anonymous row, written `[! _]` at the declaration and `[! R]` at a use site. The slot is the same kind of row as the clause row of `Handler[E ! R]` (§4.7.1) and has the same grammar. It comes after any type parameters.

**Declaration.** A `! _` in a field type needs a slot on the type, unless it is on a parameter of the fn type of the field (*A field whose fn type has a `! _` parameter*, below). A slot needs a field that uses it.

```blink
type Cleanup[! _] {
    action: fn() -> () ! _
}

type Job[T ! _] {                  // type parameter first, then the slot
    input: T
    run: fn(T) -> () ! _
}
```

A type has at most one slot, and the slot is exactly `! _`. These are errors:

```blink
type Late {
    action: fn() -> () ! _       // ERROR E0551: `_` has no slot (fix: `type Late[! _]`)
}

type Idle[! _] {
    n: Int                         // ERROR E0551: the slot `! _` of `Idle` has no field that uses it
}

type Named[! e] {                  // ERROR E0571: named rows are v2 (§4.15.6)
    action: fn() -> () ! e
}

type Two[! _, ! _] {               // ERROR E0571: a type has one row slot
    a: fn() -> () ! _
    b: fn() -> () ! _
}

type Cleanup ! _ {                 // ERROR E0573: write the slot in brackets, `type Cleanup[! _] {`
    action: fn() -> () ! _
}
```

```
error[RowSlotAfterName]: the row slot of `Cleanup` must be in brackets
  --> cleanup.bl:1:14
   |
 1 | type Cleanup ! _ {
   |              ^^^ the row slot goes after the name, inside `[ ]`
   |
   = help: write `type Cleanup[! _] {`
```

All `_` fields of one type share the one slot. The slot is the union of the rows of the closures that the value holds.

**A field whose fn type has a `! _` parameter.** Such a `_` belongs to the fn type of the field and not to the slot (§4.15.2 *Whose `_` it is*). `Hold[! _]` as a parameter is a `! _` parameter too. So the field `add` here takes a `Hold` of every row:

```blink pending
type Hold[! _] {
    f: fn(Int) -> () ! _
}

type Reg {
    add: fn(Hold[! _]) -> ()       // OK: no slot on `Reg`, because the `_` belongs to the type of `add`
}

type Run[! _] {
    add: fn(Hold[! _]) -> () ! _   // OK: the last `_` is the row of the `Hold` and the effects that `add` adds; the slot holds the second part
}

fn loud(_n: Int) ! IO.Print {
    io.println("x")
}

fn use_reg(r: Reg) {
    (r.add)(Hold { f: loud })      // OK, and charged nothing: `add` has an empty row, so it cannot call `f`
}

fn main() {
    use_reg(Reg { add: fn(_h: Hold[! _]) {} })                 // OK
    use_reg(Reg { add: fn(_h: Hold[! IO.Print]) {} })          // error[EffectMismatchInFnType]: `add` must take every row
}
```

A slot that only such a parameter names has no field that uses it. The error is at the slot, and a use of `Reg[! _]` gives no second error:

```blink pending
type Hold[! _] {
    f: fn(Int) -> () ! _
}

type Reg[! _] {                    // error[UnsourcedEffectWildcard] (E0551): no field uses the slot; fix: `type Reg`
    add: fn(Hold[! _]) -> ()
}

fn keep(r: Reg[! _]) -> Int {      // no second error
    let _ = r
    1
}
```

**Use sites.** `Name[! R]` gives the slot a row. After type arguments, the row follows `!` inside the same brackets. A name with no row is the empty row.

```blink
fn a(c: Cleanup[! FS.Delete]) ! FS.Delete { (c.action)() }   // slot row: FS.Delete
fn b(j: Job[Int ! IO]) ! IO { (j.run)(j.input) }
fn c(c: Cleanup) { (c.action)() }                            // bare `Cleanup` is `Cleanup[! ]`, pure
fn e(s: Cleanup[Int]) {}              // ERROR E0572: `Cleanup` takes a row slot `[! R]`, not a type argument
fn f(p: Plain[! IO]) {}               // ERROR E0572: `Plain` has no row slot
```

A `_` in a parameter type of the form `T[! _]` is a source of `_` for the fn (§4.15.2, *Source of `_`*), as a `! _` callback parameter is. So is the `_` of a parameter `List[T[! _]]` (§4.15.2, *A list of callbacks as a source*).

**Construction.** A struct literal infers the slot: it is the union of the rows of all the fields, and the row of an old list counts. A list that exists already must have exactly that row (*A new value that keeps an old list*, below). A fn with a `! _` parameter may return the slotted type. The `_` in the return type is the union of the `! _` parameters (§4.15.2), unless a container that exists already fixes the row (§4.15.2, *A list beside another source*). The pass of a closure to such a fn charges nothing: the value holds the closure, and the charge happens where something calls it.

```blink
pub fn cleanup(action: fn() -> () ! _) -> Cleanup[! _] {   // OK: the return slot has a source
    Cleanup { action: action }
}

fn make(path: Str) -> Cleanup[! FS.Delete] {
    Cleanup { action: fn() { fs.delete(path) } }              // OK: the slot is FS.Delete
}
```

`make` takes no `FS.Delete`: it makes a closure and does not call it (§4.15.4). A value never changes its row after it exists. When the expected type names the slot, each closure in the literal must fit that row by the rules of fn types (§4.15.1).

**Impl methods.** In an impl for a slotted type, the slot is the source of `_` for a method.

```blink
impl Scoped for Cleanup[! _] {
    type Context = ()
    fn enter(self) -> () { let _ = self }
    fn exit(self, ok: Bool) ! _ {   // OK: `_` is the slot of `Cleanup[! _]`
        let _ = ok
        (self.action)()
    }
}
```

At a call of `exit` on a `Cleanup[! R]`, `_` is `R`. A `with` on a `Cleanup[! R]` calls `exit`, so the `with` is charged `R`. A `Cleanup` with no row gives the empty row, and the `with` is charged nothing.

**Charging.** The call of the stored closure charges its row. For `Cleanup`, the call is the `with`.

```blink
fn scratch(path: Str) ! IO {
    with cleanup(fn() { fs.delete(path) }) {     // ERROR E0500: `FS.Delete` is not in `scratch`
        io.println("work")
    }
}

test "daemon stops at the end" {                 // charged `Process.Signal` (a test is a root, §2)
    let child = start_daemon()
    with cleanup(fn() { process.signal(child, 15) }) {
        io.println("daemon runs")
    }
}
```

```
error[UndeclaredEffect]: `scratch` may not perform `FS.Delete`
  --> scratch.bl:2:10
   |
 2 |     with cleanup(fn() { fs.delete(path) }) {
   |          ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ this `with` calls `exit`; the row of the closure is `! FS.Delete`
   |
   = note: `FS.Delete` comes from `fs.delete` at scratch.bl:2:25, in the stored closure
   = help: add `FS.Delete` to the row of `scratch`
```

The error names the row of the closure and the line of the effect call inside the closure, as in §4.15.4.

**A builder returns a new value.** A mutable container never widens in place. `List[Route[! R1]]` does not become `List[Route[! R2]]`, because a holder of the old list would then see a closure with a row that its type does not name. A fn that adds a callback returns a new value with the union row. The old value keeps its old row and does not see the callback added later.

```blink pending
import std.http.{Request, Response}

type Route[! _] {
    path: Str
    handler: fn(Request) -> Response ! _
}

type Server[! _] {
    routes: List[Route[! _]]
}

fn server_get(s: Server[! _], path: Str, h: fn(Request) -> Response ! _) -> Server[! _] {
    // `_` of the result = the slot of `s` + the row of `h`
    Server { routes: [..s.routes, Route { path: path, handler: h }] }
}

fn serve(s: Server[! _]) ! Net.Listen, _ {       // `serve` calls the routes: it is charged the slot
    for r in s.routes {
        let _ = (r.handler)(request())
    }
}

fn main() ! Net.Listen, DB, IO {
    let s0 = server_new()                         // Server[! ]
    let s1 = server_get(s0, "/ok", fn(r) { response_ok("ok") })        // Server[! ]
    let s2 = server_get(s1, "/db", fn(r) { response_ok(db.query(t"...")) })  // Server[! DB]
    serve(s1)                                     // OK: charged `Net.Listen`; `s1` has no `DB` route
    serve(s2)                                     // charged `Net.Listen, DB`
}

fn bad() ! Net.Listen {
    serve(server_get(server_new(), "/db", fn(r) { response_ok(db.query(t"...")) }))
                                                  // ERROR E0500: `serve` is charged `DB`
}
```

`s1` still has the empty row after `s2` exists. The builder copies the list: this costs O(n) per route, once at start-up.

The spread puts each old element in a new list, where it must fit the new row on its own (§2.16 *List Literal Spread*). `append` also makes a new list, but its signature has one `T`, and the old list fixes it, as for `filter` (*The result of a call*, below). So `append` takes only elements that fit the old list:

```blink pending
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn main() {
    let xs = [Hold { f: quiet }]
    let a = xs.append([Hold { f: quiet }])      // OK: List[Hold]
    let b = xs.append([Hold { f: loud }])       // error[EffectMismatchInFnType]; help: `[..xs, Hold { f: loud }]`
    let c = [..xs, Hold { f: loud }]            // OK: List[Hold[! IO.Print]]; `xs` is still a `List[Hold]`
}
```

**A change through a field.** A value never widens its slot. A program may assign to a field of a `let mut` binding, or push to a list in it, when the row of the new callback fits the slot. When it does not fit, the change is E0574, and the slot stays as it is:

```blink
type Hooks[! _] {
    first: fn() -> () ! _
    rest: List[fn() -> () ! _]
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn add(mut list: List[fn() -> ()], f: fn() -> ()) {
    list.push(f)
}

fn main() {
    let mut h = Hooks { first: quiet, rest: [] }                     // Hooks: the slot is empty
    h.first = quiet                                                  // OK
    h.rest.push(quiet)                                               // OK
    h.first = loud                                                   // error[EffectMismatchInFnType]
    h.rest.push(loud)                                                // error[EffectMismatchInFnType]
    let mut r = h.rest
    r.push(loud)                                                     // error[EffectMismatchInFnType]: `r` is the same list
    add(h.rest, loud)                                                // error[EffectMismatchInFnType]
    let h2 = Hooks { first: loud, rest: [] }                         // OK: a new value, Hooks[! IO.Print]
    let mut wide: Hooks[! IO.Print] = Hooks { first: quiet, rest: [] }
    wide.first = loud                                                // OK: `loud` fits the slot
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> hooks.bl:20:15
   |
20 |     h.first = loud
   |               ^^^^ expected pure `fn() -> ()`, found `fn() -> () ! IO.Print`
   |
   = note: `h` is `Hooks` with an empty slot, and an assignment does not widen a slot
   = help: make a new value: `Hooks { first: loud, rest: [..h.rest], ..h }`
```

For a field of `Server`, the help names the method that makes the new value, for example `.with_error_handler(log_error)` (§4.4.2).

**A new value that keeps an old list.** Each field of a struct literal must fit the slot of the new value. A list that exists already keeps its row, and `..h` or `rest: h.rest` puts that same list in the new value. So a literal that adds an effect and keeps an old list is E0574 at the old value, also when the program writes no slot type:

```blink pending
type Hold[! _] {
    f: fn() -> () ! _
}

type Hooks[! _] {
    first: fn() -> () ! _
    rest: List[Hold[! _]]
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

type Two[! _] {
    a: fn() -> () ! _
    b: fn() -> () ! _
}

fn look(xs: List[Hold]) {                               // pure: it calls only pure callbacks
    for h in xs {
        (h.f)()
    }
}

fn refused(h: Hooks, xs: List[Hold], ok: Bool) {
    let mut h2 = Hooks { first: loud, ..h }             // error[EffectMismatchInFnType] at `h`
    h2.rest.push(Hold { f: loud })                      // `h2.rest` is the list of `h`
    look(h.rest)                                        // if `h2` were legal, this would print "loud"
    let h3 = Hooks { first: loud, ..h }                 // error[EffectMismatchInFnType]: also with no push
    let h4 = Hooks { first: loud, rest: h.rest }        // error[EffectMismatchInFnType] at `h.rest`
    let h5 = Hooks { first: loud, rest: xs }            // error[EffectMismatchInFnType] at `xs`
    let h6 = if ok { h } else { Hooks { first: loud, rest: [] } }   // error[EffectMismatchInFnType] at `h`
}

fn accepted(h: Hooks, louds: List[Hold[! IO.Print]], t: Two) {
    let mut h2 = Hooks { first: loud, rest: [..h.rest], ..h }       // OK: a new list, Hooks[! IO.Print]
    h2.rest.push(Hold { f: loud })                      // OK: `h.rest` does not change
    look(h.rest)                                        // prints nothing
    let h3 = Hooks { first: loud, rest: h.rest.map(fn(x) { x }) }   // OK: `map` makes a new list too
    let h4 = Hooks { first: loud, rest: [] }            // OK
    let h5 = Hooks { first: quiet, ..h }                // OK: the slot stays empty, and the two values share the list
    let h6 = Hooks { first: quiet, rest: louds }        // OK: Hooks[! IO.Print], the row of `louds`
    let t2 = Two { a: loud, ..t }                       // OK: no list, so nothing is shared
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:28:41
   |
28 |     let mut h2 = Hooks { first: loud, ..h }
   |                                 ----    ^ `rest` of `h` is a `List[Hold]`, and this value needs a `List[Hold[! IO.Print]]`
   |                                 |
   |                                 `loud` does `IO.Print`, so the slot of the new value has it
   |
   = note: with `..h`, the new value has the same list in `rest` as `h`
   = note: `.clone()` gives the same list, not a copy
   = help: make a new list: `Hooks { first: loud, rest: [..h.rest], ..h }`
```

The error names the field, and its second label shows what gives the slot its row: the callback, or the written type. The help prints the full literal, or the method for a `Server` (above), but `blink fix` does not apply it (§8.6): after the copy, a push to `h.rest` does not reach `h2.rest`, and only the author knows if that is right.

The rule is the same for each field that keeps its row (*A slot inside a type argument*, below), such as a `Map`, a `Set` or a `Channel`. A `Map` has `map_values` for the copy. A `Channel` has no copy, so the help says to give it the wide row where you make it. When each element keeps a list of its own, a copy of the outer list is not enough:

```blink pending
type Hold[! _] {
    f: fn() -> () ! _
}

type Hooks[! _] {
    first: fn() -> () ! _
    rest: List[Hold[! _]]
}

type Named[! _] {
    first: fn() -> () ! _
    by_name: Map[Str, Hold[! _]]
}

type Queue[! _] {
    first: fn() -> () ! _
    jobs: Channel[Hold[! _]]
}

type Tree[! _] {
    first: fn() -> () ! _
    kids: List[Hooks[! _]]
}

fn loud() ! IO.Print {
    io.println("loud")
}

fn refused(n: Named, q: Queue, t: Tree) {
    let n2 = Named { first: loud, ..n }                 // error[EffectMismatchInFnType] at `n`
    let q2 = Queue { first: loud, ..q }                 // error[EffectMismatchInFnType] at `q`
    let t2 = Tree { first: loud, kids: [..t.kids] }     // error[EffectMismatchInFnType] at `t.kids`
}

fn accepted(n: Named, t: Tree) {
    let n2 = Named { first: loud, by_name: n.by_name.map_values(fn(_k, v) { v }) }      // OK: a new map
    let kids: List[Hooks[! IO.Print]] = t.kids.map(fn(k) { Hooks { rest: [..k.rest], ..k } })
    let t2 = Tree { first: loud, kids: kids }           // OK: `kids` and each list in it are new
}
```

**In the body of a fn**, each `! _` parameter has a row of its own, and the `_` of the result is the union of these rows. So an old list from one parameter does not fit a result that has the row of another parameter too, and a callback from one parameter does not fit the list of another. The error is in the body. There is one exception: a parameter such as `List[Hold[! _]]` fixes `_` for the whole signature (§4.15.2, *A list beside another source*). Then a callback from another parameter fits that list, because each call checks it against the row of the list. A call has no error of its own, also through a fn value:

```blink
type Hold[! _] {
    f: fn() -> () ! _
}

type Hooks[! _] {
    first: fn() -> () ! _
    rest: List[Hold[! _]]
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn with_first(s: Hooks[! _], f: fn() -> () ! _) -> Hooks[! _] {
    Hooks { first: f, rest: [..s.rest] }                // OK: a new list, with the row of `s` and of `f`
}

fn with_first_shared(s: Hooks[! _], f: fn() -> () ! _) -> Hooks[! _] {
    Hooks { first: f, rest: s.rest }                    // error[EffectMismatchInFnType] at `s.rest`
}

fn same(s: Hooks[! _], _k: fn() -> () ! _) -> Hooks[! _] {
    s                                                   // error[EffectMismatchInFnType]: the result has the row of `_k` too
}

fn same_type[T](s: T, _k: fn() -> () ! _) -> T {
    s                                                   // OK: the result has the type of `s`
}

fn id(s: Hooks[! _]) -> Hooks[! _] {
    s                                                   // OK: `_` has one source
}

fn add(mut s: Hooks[! _], h: Hold[! _]) {
    s.rest.push(h)                                      // error[EffectMismatchInFnType] at `h`
}

fn add_alias(s: Hooks[! _], h: Hold[! _]) {
    let mut b = s                                       // warning[MutAliasOfImmutable]
    b.rest.push(h)                                      // error[EffectMismatchInFnType] at `h`
}

fn add_quiet(mut s: Hooks[! _], h: Hold) {
    s.rest.push(h)                                      // OK: a pure callback fits each row
}

fn add_to(mut rest: List[Hold[! _]], h: Hold[! _]) {
    rest.push(h)                                        // OK: the list fixes `_`
}

fn main() {
    let mut h = Hooks { first: quiet, rest: [] }
    let h2 = with_first(h, loud)                        // OK: Hooks[! IO.Print]
    let h3 = with_first_shared(h, loud)                 // no error here: a call sees only the signature
    add_to(h.rest, Hold { f: loud })                    // error[EffectMismatchInFnType] at `loud`
    let g = add                                         // no error here: the one in the body of `add` is enough
    g(h, Hold { f: loud })
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:37:17
   |
37 |     s.rest.push(h)
   |                 ^ `h` has its own row, and `s.rest` holds callbacks with the row of `s`
   |
   = note: a caller can give an `h` with an effect that the row of `s` does not have
   = help: take the list, so that the call checks the two rows: `fn add(mut rest: List[Hold[! _]], h: Hold[! _])`
   = help: or return a new value: `fn add(s: Hooks[! _], h: Hold[! _]) -> Hooks[! _]`, with `rest: [..s.rest, h]`
```

A `mut` on the parameter changes nothing, because a fn type does not carry it (§3.6). The type `List[Hold[! _]]` in `add_to` stays in the type of a fn value, so a call through `let g = add_to` checks the two rows too.

**A slot inside a type argument.** A slotted value with a smaller row fits a larger one when each of its fields fits: a `Hold` whose callback is pure goes to a parameter `Hold[! IO.Print]`. Inside a type argument, except in an `Option`, a `Result` or a tuple (below), the two rows must be equal, except for `Arena`, as for a function type there (§4.15.1). A list can have two names, and a callback that one name adds is a callback that the other name calls:

```blink pending
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn look(xs: List[Hold]) {                       // pure: it calls only pure callbacks
    for h in xs {
        (h.f)()
    }
}

fn fill(mut xs: List[Hold[! IO.Print]]) {
    xs.push(Hold { f: loud })
}

fn count(xs: List[Hold[! IO.Print]]) -> Int {
    xs.len()
}

fn go(k: fn(List[Hold[! IO.Print]]) -> ()) {    // `go` declares no effect
    let xs = [Hold { f: quiet }]
    k(xs)                                       // error[EffectMismatchInFnType]
    look(xs)                                    // if `k(xs)` were legal, this could print "loud"
}

fn main() {
    go(fill)                                    // OK: `fill` has the type that `go` names
    let xs = [Hold { f: quiet }]
    let n = count(xs)                           // error[EffectMismatchInFnType]
    io.println("{n}")
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:27:7
   |
27 |     k(xs)
   |       ^^ expected `List[Hold[! IO.Print]]`, found `List[Hold]`
   |
   = note: rows inside a type argument must match
   = help: give the list the row where you make it: `let xs: List[Hold[! IO.Print]] = [Hold { f: quiet }]`
   = help: or let `k` take a list of any row: `k: fn(List[Hold[! _]]) -> ()`
```

The first help is for a caller that accepts the effect, and the second is for a `k` that only reads. In this program, the first makes `look(xs)` an error, and the second makes `go(fill)` one: `fill` cannot get a list that `look` reads.

`count` only reads its list, and `count(xs)` is still an error. The rule does not ask what the callee does, and a `mut` on the parameter plays no part: a fn type does not carry it (§3.6). The rule is the same at an argument, a `let`, an assignment, a field and a `return`, and for a call through a fn value.

These programs are legal:

```blink
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn fill(mut xs: List[Hold[! IO.Print]]) {
    xs.push(Hold { f: loud })
}

fn count(xs: List[Hold[! _]]) -> Int {
    xs.len()
}

fn go(k: fn(List[Hold[! _]]) -> Int) -> Int {
    let xs = [Hold { f: quiet }]
    k(xs)                                       // OK: `k` takes a list of any row
}

fn total(xs: List[Hold[! IO.Print]]) -> Int {
    xs.len()
}

fn with_list[T](xs: List[T], k: fn(List[T]) -> ()) {
    k(xs)
}

fn main() {
    let xs = [Hold { f: quiet }]
    io.println("{count(xs)}")                   // OK: `count` takes a list of any row
    io.println("{go(count)}")                   // OK
    io.println("{total([Hold { f: quiet }])}")  // OK: each element of a literal fits on its own
    io.println("{total(xs.map(fn(h) { h }))}")  // OK: `map` makes a new list, and each `h` fits it
    let mut wide: List[Hold[! IO.Print]] = [Hold { f: quiet }]
    fill(wide)                                  // OK: `wide` has the row of the parameter
    with_list(wide, fill)                       // OK: `T` is `Hold[! IO.Print]`
    io.println("{total(wide)}")                 // prints 3
}
```

**The result of a call** has the type that the signature of the fn declares, and a written type at the `let` does not change a row in it. A row that comes from a list which exists already does not change either. A type parameter that nothing else fixes, such as the `U` of `map`, takes the written type:

```blink
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn make() -> List[Hold] {
    [Hold { f: quiet }]
}

fn same(xs: List[Hold]) -> List[Hold] {
    xs
}

fn main() {
    let xs = make()
    let a: List[Hold[! IO.Print]] = make()                     // error[EffectMismatchInFnType]
    let b: List[Hold[! IO.Print]] = same(xs)                   // error[EffectMismatchInFnType]
    let c: List[Hold[! IO.Print]] = xs.filter(fn(_h) { true }) // error[EffectMismatchInFnType]: `xs` fixes `T`
    let d: List[Hold[! IO.Print]] = xs.map(fn(h) { h })        // OK: each `h` fits `U` on its own
    io.println("{a.len() + b.len() + c.len() + d.len()}")
}
```

`make` gives a new list and `same` gives the list of its caller, but their signatures do not show this. So the two calls have the same answer.

The rule is the same for each type argument, of `Map`, `Set`, `Channel`, and a type of the program such as `Pair[Hold]`, with three exceptions: `Option`, `Result` and a tuple. Nothing can change one of these after it exists, so it fits when what it holds fits, at each depth. A slotted value fits when each of its fields fits. So a `Hold` and an `Option[Hold]` fit, and a type that keeps a list of slotted values does not:

```blink
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

type Reg[! _] {
    items: List[Hold[! _]]
}

type Pair[T] {
    left: T
    right: T
}

fn one(h: Hold[! IO.Print]) ! IO.Print {
    (h.f)()
}

fn see(o: Option[Hold[! IO.Print]]) -> Bool {
    o.is_some()
}

fn size(r: Reg[! IO.Print]) -> Int {
    r.items.len()
}

fn main() {
    let h = Hold { f: quiet }
    one(h)                                      // OK: no type argument
    let o = Some(h)
    io.println("{see(o)}")                      // OK: `h` fits, and nothing can change `o`
    let two = (h, 1)
    let wide: (Hold[! IO.Print], Int) = two     // OK: a tuple is the same
    let r = Reg { items: [h] }
    io.println("{size(r)}")                     // error[EffectMismatchInFnType]: the list in `items`
    let p = Pair { left: h, right: h }
    let q: Pair[Hold[! IO.Print]] = p           // error[EffectMismatchInFnType]: `Pair` is not one of the three
    let xs = Some([h])
    let ys: Option[List[Hold[! IO.Print]]] = xs // error[EffectMismatchInFnType]: the list in the `Option`
    let k = Some(fn(x: Hold) { (x.f)() })
    let m: Option[fn(Hold[! IO.Print]) -> ()] = k   // error[EffectMismatchInFnType]: `k` takes only a pure `Hold`
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:40:23
   |
40 |     io.println("{size(r)}")
   |                       ^ expected `Reg[! IO.Print]`, found `Reg`
   |
   = note: the field `items` of `Reg` is a `List[Hold[! _]]`, and rows inside a type argument must match
   = help: give the value the row where you make it: `let r: Reg[! IO.Print] = Reg { items: [h] }`
   = help: or let `size` take any row: `r: Reg[! _]`
```

A field that is not `pub` counts too. So the author of a slotted type who adds a list of slotted values to it can break a caller that passes a value with a smaller row.

In the type of a callback, a parameter `List[Hold[! _]]` takes a list of any row (§4.15.2, *Whose `_` it is*). A fn that takes only one row does not fit it:

```blink
type Hold[! _] {
    f: fn() -> () ! _
}

fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn count(xs: List[Hold[! _]]) -> Int {
    xs.len()
}

fn fill(mut xs: List[Hold[! IO.Print]]) -> Int {
    xs.push(Hold { f: loud })
    xs.len()
}

fn go(k: fn(List[Hold[! _]]) -> Int) -> Int {
    let xs = [Hold { f: quiet }]
    k(xs)
}

fn main() {
    io.println("{go(count)}")                   // OK
    io.println("{go(fill)}")                    // error[EffectMismatchInFnType] at `fill`
}
```

```
error[EffectMismatchInFnType]: effect mismatch in function type
  --> app.bl:27:21
   |
27 |     io.println("{go(fill)}")
   |                     ^^^^ `fill` takes a `List[Hold[! IO.Print]]`
   |
   = note: `k` must take a list of any row: `go` can pass a list whose callbacks are pure
   = help: let `go` name the row: `k: fn(List[Hold[! IO.Print]]) -> Int`, and give `xs` in `go` the same row
```

**A type outside the standard library.** The rules are the same for every type.

```blink
type Timer[! _] {
    every: Int
    tick: fn(Int) -> () ! _
}

fn fire(t: Timer[! _], n: Int) ! _ {
    (t.tick)(n)                                   // charged the slot
}

fn main() ! IO {
    let t = Timer { every: 5, tick: fn(n) { io.println("tick {n}") } }   // Timer[! IO.Print]
    fire(t, 1)                                    // OK: `IO.Print` is in `IO`
}
```

**What stays the same.** A field with a concrete row (`fn() -> () ! IO.Log`) is legal and needs no slot. Each call through it is charged `IO.Log`. A field with no row is pure. A lazy `iter.map` with an effectful callback is still an error in v1 (§3c.1, §4.15.6).

#### 4.15.6 What Is Deferred to v2

**One anonymous slot per type is v1.** A type has one row slot and a signature has one `_` (§4.15.5). Named slots (`type Cleanup[! e]`) and two slots on one type stay v2.

**Named effect variables (row polymorphism):** v1 uses `_` which covers the common case of "forward all callback effects." v2 may introduce named effect variables for advanced use cases:

```blink
// v2 potential syntax — NOT v1
fn map[T, U, e](f: fn(T) -> U ! e) -> Iterator[U] ! e
fn zip_with[A, B, C, e1, e2](f: fn(A) -> B ! e1, g: fn(B) -> C ! e2) -> Iterator[C] ! e1, e2
```

Named variables enable: distinguishing effect sets from different callbacks, constraining effects (e.g., "callback may do IO but not DB"), and composing effect sets algebraically. The `_` wildcard is forward-compatible — it can desugar to an anonymous effect variable when named variables are added.

**Effectful iteration:** The vote deferring effectful iteration to v2 remains in effect. In v1 the `Iterator[T]` carrier is pure and its reserved effect row is invisible on every surface signature (§3c.1). Surfacing that row so effectful callbacks in `map`, `filter`, `fold`, and `for_each` become expressible is a conservative v2 extension, gated on real-world feedback.

---

### 4.16 Module-Level State

A module can hold mutable state in module-level `let mut` bindings. Each function that reads or writes such a binding shows it in its row with the built-in effect `State`. The compiler also computes the **write set** of each function: the bindings it writes. Diagnostics and tools use the write set.

```blink
let mut count = 0

fn bump() {                          // private: `State` is inferred
    count = count + 1
}

pub fn next_id() -> Int ! State {    // public: `State` is declared
    bump()
    count
}
```

#### 4.16.1 The `State` Effect

`State` is a built-in leaf effect (§4.3). A function's row contains `State` when the function touches module state:

- its body reads or writes a module-level `let mut` binding of its module (§4.16.2), or
- it calls a function whose row contains `State`, in any module, through a direct call, a function value, a trait method or a `! _` row (§4.15.2), or
- it calls an `@ffi` decl whose declared row names `State` (*Foreign state*, below).

`State` is not like the other effects:

- **No operations and no handler.** `State` has no handle and no operations. A `handler State { ... }`, or a `with` that names `State`, is `EffectNotHandleable` (E0545). Nothing discharges `State`: it stays in the row of every caller up to the root. E0545 covers each built-in effect that has no operations: `State`, and `Async` in v1 (§4.13 *`Async` has no handler*). It also covers a handler clause for `random_bytes`, because `Crypto.Random` has only the root handler (§4.4.12). The message names the effect that the program wrote, and the reason fits that effect. A user-declared effect with no operations is a label (§4.16.5), and E0545 does not apply to it.
- **The roots hold it.** `main` (§4.6) and each test block (§2.20) hold `State`. `UnhandledEffect` (E0539) never fires for `State`.
- **Not a capability.** Module capability budgets (§4.8, §4.9) ignore `State`. Module state stays inside its module and does not cross a trust boundary, so a package that declares `capabilities = []` can still use module-level `let mut`. Budgets ignore `Arena` too (§4.8).
- **No run-time cost.** `State` changes no generated code (§4.16.9).

```blink
fn main() {
    with handler State {} {
        io.println("hi")
    }
}
```

```
error[EffectNotHandleable]: `State` has no handler
 --> src/main.bl:2:10
  |
2 |     with handler State {} {
  |          ^^^^^^^^^^^^^ nothing discharges `State`: it stays in the row of each caller up to `main` or a test block, which hold it
  |
  = help: delete the `with handler State { ... }` and keep its body
```

**Foreign state.** `State` also covers state that foreign code holds: a C global, a thread-local or a process-wide buffer. The state must be one that no argument of the call reaches and that a later call can see. `State` is the fallback row for such state. When a built-in effect names the resource, the decl uses that effect: a file is `FS.*` and a socket is `Net.*`. The counters of the current arena take `State`, because `Arena` says only where a value is placed (§5.2.1). The `@ffi` author writes the row, and the compiler trusts it (§4.5 *Proven and assumed rows*; §9.1 *Hidden C State — Which Row*). E0552 applies to the caller as for any other `State`: a `pub fn` whose body calls a `! State` binding declares `State`.

The fd table is an example. A `pipe`, `memfd_create` or `socketpair` call makes an fd that no built-in effect names, and a later `open` sees the fd number that it took. Those calls take `! State` (§9.1 *fd-Table and Process-Control Calls — Which Row*).

```blink
@ffi("lib_last_size") fn lib_last_size() -> Int ! State {}

pub fn last_size() -> Int { lib_last_size() }   // E0552: declare `State`
pub fn last_size_ok() -> Int ! State { lib_last_size() }
```

**Declared at the boundary, inferred inside.** A function at the module boundary must write `State` in its row when it touches module state. The boundary functions are:

- each `pub fn`,
- each `pub` method,
- each method in a trait `impl`,
- each trait method with a default body, open or `final`, in any trait, `pub` or private (*A trait default body*, below).

A boundary function whose body touches module state, and whose row does not name `State`, is `UndeclaredModuleState` (E0552). This is also the code when the only cause is a call to a function that declares `State`; E0500 does not fire for `State`. The diagnostic has one `note:` line for each binding the function touches. The note names the binding, says whether it is read or written, and gives the location of the access. When the access is in a callee, the note also names the call. When `State` comes from a call that touches no binding, such as a call of `Stmt.new()` (§4.4.10) or of a `! State` `@ffi` decl, the note names that call and says why its row has `State`. For a `pub fn`, a `pub` method and a trait impl method, the fix adds `State` to the row, and it is machine-applicable (§8.6). A trait default body gets a `help:` only, and no `fix:` (*A trait default body*, below).

```blink
let mut count = 0

fn bump() {
    count = count + 1
}

pub fn next_id() -> Int {
    bump()
    count
}
```

```
error[UndeclaredModuleState]: `next_id` touches module state but does not declare `State`
 --> src/ids.bl:7:8
  |
7 | pub fn next_id() -> Int {
  |        ^^^^^^^ a public function declares `State` in its row
  |
  = note: writes `count` at src/ids.bl:4:5, through the call to `bump` at src/ids.bl:8:5
  = note: reads `count` at src/ids.bl:9:5
  = help: add `State` to the row: `pub fn next_id() -> Int ! State`
```

A private function or a closure does not need to write `State`. The compiler adds it to the function's **effective row**: the declared row, plus `State` when the function touches module state. A private function can write `State` in its row; the effective row is the same. A trait method is not in this group: the compiler never adds `State` to a trait method's row, also in a private trait (*A trait default body*, below).

Every rule that checks a row checks the effective row:

- **Calls (§4.5).** A call puts the callee's effective row into the caller's row.
- **Function values (§4.15.1).** The type of a function value carries its effective row. A closure literal whose body touches module state has a type with `! State`. The usual row checks then apply where the value goes. For example, a closure that reads `count` cannot be passed where `fn() -> Int` is expected; the parameter type must be `fn() -> Int ! State` or `fn() -> Int ! _`.
- **Trait impls (§4.5).** `TraitContractEffectMismatch` (E0904) compares the impl method's effective row with the trait method's row. A trait method with no `!` cannot have an impl that touches module state (§4.16.6). A type that keeps a default has no impl method for it, so E0904 does not check it (*A trait default body*, below).
- **`@pure` (§3b.2).** A `@pure` function has an empty effective row, or one that holds only `Arena` (§4.16.3).

**A trait default body.** The compiler checks a trait method's default body once, at the trait, against the row that the trait method declares. It never adds `State` to that row, in a `pub` trait or a private one. The row is a contract for each impl and for each call through `T: Tr` (§4.15.3), so an edit to a default body must not change it. A default body that touches module state, through its body or a call, when the row does not name `State`, is E0552. The compiler reports it once, at the trait, with the primary span on the method name. The notes are the same as for every other E0552: one for each binding, and the call it goes through when the access is in a callee. The rule is the same for an open default and a `final` default (§3.6 *The `final` Modifier*).

```blink
let mut hits = 0

trait Counted {
    fn count(self) -> Int { hits }            // ERROR E0552
}

trait Good {
    fn count(self) -> Int ! State { hits }    // OK
}

type A { n: Int }
impl Good for A {}                            // OK: A keeps the default, and gets no check of its own

type B { n: Int }
impl Good for B {
    fn count(self) -> Int { self.n }          // OK: an empty row fits in `State`
}

fn main() {
    hits = 3
    io.println("{A { n: 1 }.count()} {B { n: 7 }.count()}")   // prints "3 7"
}
```

```
error[UndeclaredModuleState]: `Counted.count` touches module state but does not declare `State`
 --> src/count.bl:4:8
  |
4 |     fn count(self) -> Int { hits }
  |        ^^^^^ a trait method with a default body declares `State` in its row
  |
  = note: reads `hits` at src/count.bl:4:29
  = help: add `State` to the row: `fn count(self) -> Int ! State` (every call through `T: Counted` is then charged `State`)
  = help: or remove the module-state access from the default body, or remove the default body and write `count` in each impl
```

This E0552 has no `fix:`, and `blink fix` does not apply a repair. The default body is optional, so more than one repair is valid, and the writer must choose, as for `EffectMismatchInFnType` (E0574, §4.15.1) and for an effect in a `! _` default body (§4.15.2). `! State` on a trait method row also charges `State` to every call through `T: Tr`, and lets every impl touch module state. The first `help:` gives the exact row to write, so one edit repairs the code. An editor can offer that edit as a quick fix that the user picks. The second `help:` gives the other repairs.

**A default body under an impl-chosen `_`.** In a `! _` method, `_` holds no effect in the default body (§4.15.2), and `State` is no exception. A default body that touches module state, when the fixed part of the row does not name `State`, is E0552 at the method name, not E0500. The first `help:` gives the row with `State` beside `_`: `! State, _`.

```blink
let mut hits = 0

trait Hook {
    fn bump(self) ! _ { hits = hits + 1 }            // ERROR E0552, help: `fn bump(self) ! State, _`
}

trait Tick {
    fn bump(self) ! State, _ { hits = hits + 1 }     // OK
}
```

**A type that keeps the default.** An impl that does not override a default method has no impl method for it. It gets no check of its own, and E0904 never fires on the body it keeps: the default body already fits the trait row. An impl that overrides the method is checked by E0904, as any impl method is (§4.16.6).

#### 4.16.2 What Puts `State` in a Row

| Access | `State` in the row? | In the write set? | Rationale |
|--------|---------------------|-------------------|-----------|
| Assign to module-level `let mut` (`pos = pos + 1`) | **Yes** | **Yes** | Direct mutation |
| Mutating method call on module-level `let mut` (`tokens.push(t)`) | **Yes** | **Yes** | Mutation through a method |
| Read module-level `let mut` (`return pos`) | **Yes** | No | The result depends on state that a call can change |
| Call a function whose row contains `State` | **Yes** | The callee's write set, if the callee is in this module | `State` propagates like any effect; write sets do not cross modules (§4.16.4) |
| Call an `@ffi` decl whose declared row names `State` | **Yes** | No | The author claims hidden foreign state; write sets cover module bindings only (§4.16.4) |
| Read module-level `let` (immutable) or `const` | No | No | Equal to a constant: no program can change it, nor a list, map or set that it reaches (§2.12.1) |
| Read/write function-local `let mut` | No | No | Contained within function scope |
| Mutate collection received as parameter | No | No | The parameter must be declared `mut`, so the signature shows it (§3.6 *Mutable Parameters*) |
| Mutate captured function-local `let mut` in closure | No | No | Lexically scoped — visible within enclosing function body |

A read counts because the module can change the binding between two calls. The write set counts writes only, because W0550 and W0551 (§4.16.7) need to know which bindings a function can change.

**A `let mut` that nothing writes.** A module-level `let mut` that no code in its module writes is `ModuleLetMutNeverWritten` (W0552). Its readers have `State` in their rows for no reason. The `help:` line says to declare it with `let`, and that fix is machine-applicable (§8.6). Set its level with `W0552` under `[lints]` (§4.16.8). Since `pub let mut` is forbidden (E1013, §2.12.1), only code in the binding's module can write it, so the check is exact.

```
warning[ModuleLetMutNeverWritten]: module-level `let mut` `limit` is never written
 --> src/config.bl:1:9
  |
1 | let mut limit = load_limit()
  |         ^^^^^ no code in this module writes `limit`
  |
  = note: each function that reads `limit` has `State` in its row
  = help: declare it with `let`: `let limit = load_limit()`
```

#### 4.16.3 Purity

A function whose effective row is empty is **pure**: its result depends only on its arguments. It performs no side effects and touches no module state. A function that only reads module state is not pure; its row has `State`.

An `@ffi` decl with the row `! ()` makes the same claim: its result depends only on its arguments and on data they reach, so it reads no hidden state between calls (§9.1 *What `! ()` Claims on an `@ffi` Decl*). The compiler cannot check this claim.

`@pure` (§3b.2) asks the compiler to prove that a function is pure. A `@pure` function with an effect other than `Arena` in its row, `State` included, is `ImpureBodyForPureAnnotation` (E1307).

**`Arena` does not count.** `Arena` says only where a value is placed (§5.2.1). So each rule that asks for an empty row reads the row without `Arena`: a function whose row holds only `Arena` is pure, and `! Arena, IO.Print` is judged as `! IO.Print`. This holds for `@pure`, for a contract predicate (§3b.2), for `msg` of `trace.log` (§8.15), for `blink query --pure` and for the two tests for `! ()` on an `@ffi` fn (§9.1):

```blink pending
@pure
fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }    // OK

@requires(build(n).len() == 1)                         // OK: `build` is `@pure`
fn check(n: Int) -> Int {
    trace.log("check", "{build(n).len()}")             // OK
    n
}

fn main() { io.println("{check(1)}") }                 // 1
```

A dropped copy (W0606, §3.6) gets its warning too:

```blink
type Q { xs: List[Str] }

trait Ops {
    fn more(self, n: Int) -> Self ! Arena
}

impl Ops for Q {
    fn more(self, n: Int) -> Q ! Arena { Q { xs: self.xs.append(["r_{n}"]) } }
}

fn main() {
    let q = Q { xs: [] }
    q.more(1)                                          // warning W0606: `q` is unchanged
    io.println("{q.xs.len()}")                         // 0
}
```

The tools still show `! Arena` in the row. A function that reads the counters of the arena has `State`, so it is not pure.

```blink
let mut pos = 0

// Effective row: State — reads `pos`, so the result depends on call order
fn current_pos() -> Int {
    pos
}

// Pure — empty effective row
fn add(a: Int, b: Int) -> Int {
    a + b
}

// Effective row: State — writes {pos}
fn advance() {
    pos = pos + 1
}
```

The three functions are private, so their signatures do not write `State`. A `pub` version of `current_pos` or `advance` declares `! State`.

#### 4.16.4 Write Sets

The compiler computes the write set of each function in a module: the module-level `let mut` bindings that the function, or a callee in the same module, writes. `State` says that a function touches module state. The write set says which bindings it writes.

**Properties:**

- **Inferred** — no signature shows a write set.
- **Writes only** — a read does not add to the write set.
- **Includes method calls** — `list.push(x)` on a module-level `let mut` binding is a write.
- **Transitive within the module** — if `fn a()` calls `fn b()`, which writes `pos`, then `pos` is in the write set of `a`.
- **Closures** — a write in a closure counts in the write set of the enclosing function.

```
advance()               → writes {pos}
skip_newlines()         → writes {pos, pending_comments}
at()                    → writes {}  (reads pos, so its row has State)
looks_like_struct_lit() → writes {pos, pending_comments}
```

```blink
let mut pos = 0
let mut pending_comments: List[Comment] = []

fn advance() {                           // writes {pos}
    pos = pos + 1
}

fn skip_newlines() {                     // writes {pos, pending_comments}
    while at() == CH_NEWLINE {
        advance()
        if at() == CH_HASH {
            pending_comments.push(parse_comment())
        }
    }
}

fn looks_like_struct_lit() -> Bool {     // writes {pos, pending_comments}
    let saved_pos = pos
    let saved_comments = pending_comments.clone()
    skip_newlines()
    let result = at() == CH_LBRACE
    pos = saved_pos
    pending_comments = saved_comments
    result
}
```

The compiler knows that `looks_like_struct_lit` writes `{pos, pending_comments}` through `skip_newlines`, so it can check that both are saved and restored. When a save/restore pattern misses a binding, it reports W0550 (§4.16.7):

```
warning[IncompleteStateRestore]: speculative lookahead may leave stale state
 --> parser.bl:42:5
  |
42 |     let saved = pos
  |         ^^^^^ saves `pos` before calling `skip_newlines`
  |
  = note: `skip_newlines` writes {pos, pending_comments}
  = note: only `pos` is restored after the call
  = help: also save and restore `pending_comments`, or use a
          non-mutating alternative
```

**Return write set.** The write set stays as it is: every write, on any path. Tools, hover and other diagnostics keep reading it. W0550 and W0551 (§4.16.7) read a smaller set, the **return write set** of the callee. The return write set of a function holds the writes in its write set that lie on some path that reaches the normal return of the function.

- **A path ends only at an expression of type `Never`** (§3.3 *Divergence and Body Completeness*). Nothing else ends a path.
- **A call adds the return write set of its callee**, not the full write set. It adds it only on the paths of the caller that reach that call and go on after it.
- **A callee declared `-> Never` adds nothing.** No path goes on after the call.
- **No `-> Never` is inferred from a body.** The type of a function does not change. A function declared `()` whose every path ends in an expression of type `Never` has an empty return write set, but it is still `()` for typing and for reachability (§3.3).
- **An `Env.Exit` handler is no exception.** The handler for an op declared `-> Never` cannot return, and its body must diverge (§4.4.3). The call to `env.exit` never comes back to a restore in the caller.
- **Out of scope.** Paths that a panic ends in the test runner, or in an `assert_panics` block, are not read by these lints.

```blink
let mut pos = 0
let mut err = ""
let mut count = 0
let mut items: List[Int] = [1, 2, 3]

fn die(msg: Str) ! Env.Exit {                   // writes {err}, on return {}
    err = msg
    env.exit(101)
}

fn item(i: Int) -> Int ! Env.Exit {             // writes {err}, on return {}
    if i < 0 || i >= items.len() { die("bad index") }
    items.get(i).unwrap()
}

fn step(n: Int) -> Int ! Env.Exit {             // writes {err, count}, on return {count}
    if n < 0 {
        err = "neg"
        env.exit(101)
    }
    count = count + 1
    n
}

fn peek() -> Int ! Env.Exit {
    let saved = pos
    let v = item(pos)                           // no warning: `err` is not in the return write set of `item`
    pos = saved
    v
}
```

The write `err = msg` in `die` has no path to the normal return of `die`, because `env.exit(101)` has type `Never`. So `die` and `item` have an empty return write set. In `step`, the write to `err` comes before `env.exit(101)` and is not in the return write set; the write to `count` is. A caller of `step` that saves and restores `count` gets no warning.

**Write sets do not cross modules.** The compiler does not look inside a function from another module, so a call to it adds nothing to the write set. `State` still crosses modules: the callee's row declares it, and the caller's row gets it (§4.16.1).

**Tooling (not normative).** `blink query --fn` (§8.3), `blink doc` and the LSP show the write set of a function on hover and as an inlay hint, next to its row. They show the return write set beside it, for example `writes {err, count} · on return {count}`.

#### 4.16.5 User-Defined Effects as Labels

`State` says only that a function touches module state. A module can also tell its callers what kind of change a call makes with a **user-defined effect** (§4.12). This label is optional, and it does not take the place of `State`: a boundary function that touches module state declares `State` as well.

```blink
effect Parse {
    effect Advance
    effect Reset
}

pub fn next_token() -> Token ! Parse.Advance, State {
    pos = pos + 1
    // ...
}

pub fn reset(saved: ParserState) ! Parse.Reset, State {
    pos = saved.pos
    pending_comments = saved.comments
}
```

Callers see `! Parse.Advance` and know that the call moves the parser. A user-defined effect follows all the rules of §4.12: it is hierarchical, and a root must discharge it with `with` (§4.6 *Unhandled user effects*).

#### 4.16.6 Interaction with Existing Features

**Trait impls (§4.5, §3.6).** A trait impl method is a boundary function, and E0904 checks its effective row. So a method that touches module state can implement only a trait method whose row contains `State` or is impl-chosen (§4.15.2). A `Display.fmt`, `Eq.eq`, `Hash.hash` or `Ord.cmp` impl that reads or writes a module-level `let mut`, for example to cache a result, is `TraitContractEffectMismatch` (E0904). Hold the cache in a value that the caller passes in. A type that keeps a default has no impl method for it, so E0904 never fires on that default; the compiler checks the default body once, at the trait (§4.16.1 *A trait default body*).

**`async.spawn` (§4.13, §2.8).** Two tasks that touch one module-level `let mut` race. A function value passed to `async.spawn` whose effective row contains `State` is `SpawnTouchesModuleState` (E0651). The rule covers a closure literal and a named function alike. The `help:` line says to pass the data in, return it from the task, or use a `Channel` (§4.13).

```blink
let mut items: List[Int] = []

fn add(n: Int) {
    items.push(n)
}

fn main() {
    async.scope {
        let task = async.spawn(fn() { add(1) })
        add(2)
        task.await
    }
}
```

```
error[SpawnTouchesModuleState]: spawned task touches module state
 --> src/app.bl:9:32
  |
9 |         let task = async.spawn(fn() { add(1) })
  |                                ^^^^^^^^^^^^^^^ the row of this function contains `State`
  |
  = note: writes `items` at src/app.bl:4:5, through the call to `add` at src/app.bl:9:39
  = help: pass the data in, return it from the task, or use a `Channel`
```

**`main` and test blocks (§4.6, §2.20).** Both hold `State`, so they can touch module state with no `with`. A test whose row has `State` is not free of side effects (§2.20).

**Module capability budgets (§4.8, §4.9).** Budgets ignore `State` (§4.16.1).

**Iterator adapters (§3c.1).** A v1 adapter closure is pure (§3c.1), so a closure whose row has `State` cannot be an adapter closure. Use a `for` loop, or a `List` method that takes `! _` (§4.15.2).

**Closures (§2.8).** A closure's own effective row carries `State` when its body touches module state. The enclosing function gets `State` only when it calls the closure, or passes it to a callee whose row forwards it with `_`. A closure that captures only function-local `let mut` bindings does not get `State`.

#### 4.16.7 Diagnostic Precision: W0550 and W0551

The write-set analysis (§4.16.4) produces two warnings related to save/restore patterns in speculative code (lookahead, backtracking). Both warnings read the *return write set* of the callee (§4.16.4), not its full write set: a write that lies on no path to a normal return of the callee cannot leave stale state in the caller. Both lints read the text of one function. They tell a speculative pair from a binding pair, and they check only the speculative one.

**Save, restore and pair.**

- A **save** of `G` is `let x = G` or `let x = G.clone()`, where `G` is a module-level `let mut` binding and `x` is a local.
- A **restore** of `G` is `G = x`, where `x` holds a save of `G`.
- A **save/restore pair** is a save of `G` and a later restore of the same `G` in the same function. A call is *between* the pair when it comes after the save and before the restore.

**Binding pair and speculative pair.** A pair is **in a binding** at a call when the call is between the pair and an assignment to `G` other than the restore comes after the save and before that call. A call that comes before that assignment is not in the binding.

- A **binding pair** has at least one call between its save and its restore, and the pair is in a binding at each of them. It is the dynamic-binding form: save, assign, call, restore. The function runs the call with a new value in `G`, and the restore puts the old value back.
- A **speculative pair** is every other pair: a rollback (save, call, restore), and a pair with a call that comes before the first assignment.

**W0550 (IncompleteStateRestore):** Fires when a function saves SOME module-level `let mut` bindings before a call, but the callee's return write set includes additional bindings that are not saved or restored. This is the high-value diagnostic — it catches exactly the speculative-lookahead bugs that motivated the analysis.

```
warning[IncompleteStateRestore]: speculative lookahead may leave stale state
 --> parser.bl:42:5
  |
42 |     let saved = pos
  |         ^^^^^ saves `pos` before calling `skip_newlines`
  |
  = note: `skip_newlines` writes {pos, pending_comments}
  = note: only `pos` is restored after the call
  = help: save and restore `pending_comments` around the call, or end that path in a
          call to a `-> Never` function
```

**W0551 (UnrestoredMutation):** Fires when a function that already has a save/restore pattern (i.e., it is doing speculative work) calls a function whose return write set includes unsaved bindings. Unlike W0550, W0551 applies to call sites where the caller has *no* saves for the *specific callee* — but the presence of save/restore patterns elsewhere in the function indicates speculative intent.

**Context-aware firing:** W0551 only fires inside functions that already exhibit at least one speculative pair. A binding pair does not count. Functions with no save/restore patterns at all are doing normal sequential mutation and do not trigger W0551. This eliminates false positives from normal code calling utility functions with large write sets.

```blink
fn looks_like_struct_lit() -> Bool {     // has save/restore → speculative context
    let saved_pos = pos                  // save pattern detected
    let saved_comments = pending_comments.clone()
    skip_newlines()                      // W0550 would fire if saves were incomplete
    let result = at() == CH_LBRACE
    pos = saved_pos                      // restore
    pending_comments = saved_comments    // restore
    result
}

fn compile_module(path: Str) -> Result[Module, CompileError] ! IO {
    // No save/restore patterns → not speculative → W0551 does NOT fire
    diag_emit("error", name, code, msg, line, col, help)  // OK, no warning
}
```

**No threshold.** W0551 does not use a threshold on the size of the return write set. Inside a speculative context, any unsaved mutation in the return write set is potentially a bug regardless of how many globals the callee writes. The context-aware heuristic (a speculative pair present) is the sole gating condition.

**Calls in a binding.** W0550 and W0551 check a call against the pairs around it that are not in a binding at that call. A pair that is in a binding at the call adds nothing to the check: the writes of the callee are the intended effect. This holds when the callee also writes `G`, because the restore drops that write. A function can hold both kinds of pair. Each call is checked only against the speculative pairs around it, and a binding pair does not make the function a speculative context.

```blink
let mut hint = -1
let mut depth = 0
let mut count = 0

fn infer() -> Int {
    count = count + 1
    hint + depth
}

fn infer_unhinted() -> Int {
    let saved = hint
    hint = -1              // an assignment after the save: a binding pair
    let t = infer()        // no warning: `infer` writes {count} on purpose
    hint = saved
    t
}

fn looks_ahead() -> Bool {
    let saved = depth      // no assignment after the save: a speculative pair
    let t = infer()        // W0551: `infer` writes {count}, and nothing saves it
    depth = saved
    t > 0
}
```

**Shape of a warning that still fires.** The write that fires is on a path that reaches a normal return, so the fix is a save and restore, or a path that ends. The warning has a `note:` that names the pair and its class, and a note that names the write site (`file:line`) and the chain of calls from the call site to it. The first `help:` line is the same for both lints. A second `help:` line names the binding shape, for a user who meant a binding:

```
warning[UnrestoredMutation]: call to `item` in `peek` mutates [err]
 --> parser.bl:42:13
  |
42 |     let v = item(pos)
  |             ^^^^^^^^^ `item` can return with `err` changed
  |
  = note: `pos` is saved at 40:9 and restored at 44:5 with no new value set between (speculative pair)
  = note: `err` is written at parser.bl:17, in `report`, called from `item` at parser.bl:30
  = help: save and restore `err` around the call, or end that path in a
          call to a `-> Never` function
  = help: if the function sets a global for this call, assign that global between its save and this call
```

**Known limits.**

- **Any other assignment counts.** The rule reads the text, not the value. A lookahead that sets the cursor first (`pos = start`, then `parse_item()`) or moves it first (`pos = pos + 1`, then `try_item()`) is a binding pair by this rule. Globals that the callee writes and nothing saves give no warning there.
- **Exit paths.** A `?` or an early `return` between the assignment and the restore leaves the bound value in `G`. Neither W0550 nor W0551 looks at exit paths, so a binding pair or a speculative pair that misses its restore on such an exit gives no warning. An exit can keep the new value on purpose, for example a parser that keeps its cursor after a successful lookahead, so text alone cannot tell it from a leak. To restore on every exit, save and restore in a wrapper function that calls the body, or write the restore before each exit.

```blink
let mut hint = 0

fn check(n: Int) -> Result[Int, Str] {
    if n < 0 { return Err("negative") }
    Ok(n + hint)
}

fn infer_body(n: Int) -> Result[Int, Str] {
    let a = check(n)?
    let b = check(a)?
    Ok(a + b)
}

fn infer(n: Int) -> Result[Int, Str] {
    let saved = hint
    hint = -1
    let r = infer_body(n)
    hint = saved
    r
}
```

`infer_body` leaves through `?` and `return`, and `infer` restores `hint` on each of those exits.

#### 4.16.8 Warning Suppression

Write-set warnings can be suppressed at two levels:

**Per-function: `@allow(WarningName)`**

```blink
@allow(UnrestoredMutation)
fn parse_with_fallback() -> Node {
    let saved_pos = pos
    // Intentionally not saving all state — we know what we're doing
    try_parse_complex()
    pos = saved_pos
    parse_simple()
}
```

`@allow` takes the warning name (PascalCase) as its argument. It suppresses all instances of that warning inside the annotated function or test block. Multiple warnings can be suppressed: `@allow(UnrestoredMutation, IncompleteStateRestore)`.

The scope is the source text of the body. On a test block it covers closures and `assert_panics` blocks written in the test. It does not follow a call into another function: that function needs its own `@allow`.

```blink
@allow(NegativeZeroComparison)
test "a written negative zero equals zero" {
    let x = 0.0
    assert(x == -0.0)
    assert_panics {
        assert(x == -0.0)
        panic("expected")
    }
}
```

**Project-wide: `blink.toml` `[lints]` section**

```toml
[lints]
W0551 = "off"       # disable UnrestoredMutation globally
W0550 = "error"     # upgrade IncompleteStateRestore to error
```

Valid severity levels: `"off"` (suppress), `"warn"` (default for W0550/W0551), `"error"` (fail compilation).

**Precedence:** An `@allow` on a function or test block always overrides project-level `blink.toml` configuration. A function annotated with `@allow(UnrestoredMutation)` will not emit W0551 even if `blink.toml` sets `W0551 = "error"`.

**Only warnings.** `@allow` and `[lints]` reach only the diagnostics listed under *Warning Names* in ERROR_CATALOG.md. The catalog row decides, not the severity in effect: a warning that `--strict`, `--strict-struct-layout` or `"error"` under `[lints]` makes fail the build is still a warning name, so `@allow` reaches it. Any other live name is the error `NotAWarningName` (E0847): a name under *Error Names* (`ContractUnverifiable` V0003 included), a name under *Info Names*, or an internal compiler error. An error means the compiler cannot give the program a meaning, so a suppressed error would reach code generation or run as wrong code. Like E0842, E0847 is refused, not ignored. No `@allow` or `[lints]` entry suppresses it or changes its severity, every level is refused (`"error"` included), and the compiler reports each such argument and key, not only the first. The named error still fires at its own site; E0847 does not replace it.

```blink
type Color { Red Green Blue }

// intentional-error example
@allow(NonExhaustiveMatch)   // error[NotAWarningName]: `NonExhaustiveMatch` is an error;
                             //   `@allow` takes warning names only
                             // help: remove this argument
fn name(c: Color) -> Str {
    match c {                // error[NonExhaustiveMatch]: missing pattern `Blue`
        Red => "red"
        Green => "green"
    }
}
```

The first `help:` line says to remove the argument or key. The next line gives the repair from the named error's own help. Some errors have a better repair through their own control: `ContractUnverifiable` (V0003) through `@verify(fallback: ...)` (§3b.4), `CapabilityBudgetExceeded` (E0501) through a wider `@capabilities` (§4.8). ERROR_CATALOG.md *Conventions* records that repair as catalog data. When no repair fits the `@allow` site, the help is generic and a `note:` names `blink explain <Name>`. The help never proposes another `@allow` argument and never proposes a `_ => panic(...)` arm.

**Check order.** The compiler checks for E0842 first, so a name that is not live gets E0842 and nothing else. A live name then gets at most one of `AuditGatedSuppression` (E0837, an audit-gated warning, §9.1) and E0847 (a name not under *Warning Names*). The two sets do not overlap, because the audit-gated list holds warnings only (§9.1), so no order between them is given.

**Unknown names.** Each `@allow` argument and each `[lints]` key must identify a live diagnostic. A misspelled name, a retired name or code, or a code given to `@allow` is the error `UnknownDiagnosticName` (E0842). It is an error, so no `@allow` or `[lints]` entry reaches it (*Only warnings*, above), and a typo cannot silently disable a suppression or an `"error"` gate.

```blink
@allow(UnrestoredMutaton)   // error[UnknownDiagnosticName]: help: did you mean `UnrestoredMutation`?
fn parse_fast() -> Node {
    parse_simple()
}
```

ERROR_CATALOG.md *Conventions* gives the `help:` line for each case and what `blink explain` prints for a retired or unknown name.

**Invalid levels.** Each `[lints]` value must be one of the three levels above. Any other value, such as `W0551 = "loud"` or `W0551 = "warning"`, is the error `InvalidLintLevel` (E0843). Like E0842, it is refused, not ignored. It is an error, so no `@allow` or `[lints]` entry reaches it (*Only warnings*, above), and `--strict` does not change it. The span is the value token, quotes included (§8.9.8), and the help line lists the valid levels.

#### 4.16.9 No Runtime Effect

`State` and write sets change no program behavior. They produce only diagnostics and tooling data, and `State` adds nothing to the generated code.
