# Blink Language Reference

> Blink is a statically-typed, effect-tracked language compiling to C. **Compiler v0.63.0**.

## Install

**Binary** (Linux/macOS): download from [GitHub Releases](https://github.com/blinklang/blink/releases/latest) and place on PATH.

**Docker**:
```
docker pull ghcr.io/blinklang/blink:latest
docker run --rm -v "$PWD":/workspace ghcr.io/blinklang/blink run myfile.bl
```

Tags: `latest`, `0.63`, `0.63.0` (semver). Image is `debian:bookworm-slim` with `gcc`, `zig`, `blink`, and `libgc-dev`.

## Recent Changes

Release history is not in this output. Run `blink llms --topic breaking` or `blink llms --topic new` to print it.

**CRITICAL — Read before writing any Blink code:**
- `fn` keyword, `{ }` braces, NO semicolons — newlines separate statements
- `"double quotes"` ONLY — no single quotes for strings
- Universal string interpolation: `"Hello, {name}!"` — every string supports `{expr}`
- `io.println(...)` NOT `print(...)` — IO goes through effect handles
- NO `+` or `+=` on strings (E0521) — use interpolation `"{a}{b}"` or `.concat()`
- Square bracket generics: `List[T]` NOT `List<T>`
- Method calls always: `x.len()` NOT `x.len` (no properties)
- `main` has implicit effects — no annotation needed on `fn main()`

## FFI (Foreign Function Interface)

Blink can call C functions via the `@ffi` annotation and `Ptr[T]` type.

### @ffi Annotation

```blink
@ffi("sqlite3", "sqlite3_open")
fn sqlite3_open(filename: Ptr[Int], db: Ptr[Ptr[Int]]) -> Int ! FS.Read, FS.Write, FS.Delete
```

`@ffi("library", "symbol")` — first arg is library name, second is C symbol name.

`@ffi` binds a module-level function only. On a fn in an `impl` or `trait` block, with or without `self` or a body, it is `E1110 UnexpectedAnnotation` at the `@ffi`, in `blink check`. Declare a module-level `@ffi fn` and call it from the method.

An `@ffi` decl must have an effect row: the Blink effects the foreign code has (`! FS.Read`, `! Net.Connect`). There is no `FFI` effect. If the foreign code has no effects, write the empty row `! ()`: `fn c_strlen(s: Ptr[U8]) -> Int ! ()`. A decl with no row is `E0802`. `! ()` anywhere else is `E0564 EmptyRowOutsideFfi`, and the `@effects(...)` annotation is gone (`E1139 EffectsAnnotationRemoved`).

`! ()` on an `@ffi` decl also claims that the call reads no hidden state: its result depends only on its arguments and on data they reach. State that no argument reaches and that a later call can see (`errno`, a thread-local buffer, the counters of the current arena) is not `! ()`. Fix order: (1) have the producer return the data (a `mut out: Bytes`, a record); (2) use the effect that names the resource (`! Arena`, `! FS.Read`, `! Net.Connect`); (3) use `! State` as the fallback (GC switches, raw `strerror`). A `pub` wrapper of a `! State` binding declares `State` (`E0552`). Shims return `-errno`; no binding reads `errno`. `free(p)` and handle ops such as `fn tcp_handle_fd(h: TcpHandle) -> Int ! ()` are `! ()`. `mut` goes on an `@ffi` param of a Blink value type (`fn bytes_push(mut b: Bytes, byte: Int) ! ()`), not on a `Ptr` or `@ffi.opaque` param. A decl with no params, a non-Void return and `! ()` gets `W0817 ZeroArgPureForeign`; suppress it with `@allow(ZeroArgPureForeign)`, not `@trusted`. A `! ()` call may not move across a call that can write what its arguments reach.

An op on an existing fd takes the row of the call that made it: `fn sha256_close(fd: I32) -> I32 ! FS.Read` (fds from a read-only `open`), `fn bfs_close(fd: I32) -> I32 ! FS.Read, FS.Write, State` (fds from `open_read`, `open_write` and `pipe`). Fd 0 counts as made by `IO.Read`, fd 1 by `IO.Print`, and fd 2 by `IO.Log, IO.Eprint`. A decl whose audit lists several makers takes the union of their rows; prefer one decl per fd kind, so a caller holds only the row of the fd it passes. `pipe`, `memfd_create` and `socketpair` are `! State`, not `! ()`. A built-in effect that names the resource replaces `State`. `dup2` takes the union of both fds' rows (`! FS.Read, FS.Write, IO.Print, IO.Log, IO.Eprint` to point stdout or stderr at a log file). `dup` and `fcntl` take the row of the fd; an `fcntl` cmd with an effect of its own (`F_SETLK`) adds that leaf. `flock` takes the row of the fd and `FS.Write`. `lseek` takes the row of the fd: `FS.Read` for a path fd, `State` for a memfd. `setpgid` is `! Process.Spawn`; `kill` pays `Process.Signal`. A missing effect at a caller is `E0500`; a `pub` wrapper of a `! State` binding declares `State` (`E0552`). The `E0538` help for `! FFI` and the `E0802` help name `State` as a choice.

An `@ffi` fn takes and returns only types with a C form: `I8`, `I16`, `I32`, `Int`, `U8`, `U16`, `U32`, `U64`, `Float`, `Bool`, `Ptr[T]`, `Buf[T]`, an `@ffi.opaque` handle or an `Option` of one, and an `@ffi.struct` by value; a return can also be `()`, or `Never` as the whole return. Any other type, an alias of one, and a type parameter are `E0848 FfiIncompatibleType` at the type; `@trusted` does not cover it. For a `Str`, take `Ptr[U8]` and pass `scope.cstr(s)` inside `with ffi.scope() as scope`.

An `@ffi` row names what the foreign code touches, never an effect that only a handler implements. A row that names `DB`, `Crypto`, a child of either, or a user effect is `W0553 ForeignRowNamesRoutingEffect` at the decl; one warning names each such effect. A foreign call does not run through a handler, so that row is charged to the caller and never discharged. `@allow(ForeignRowNamesRoutingEffect)` suppresses it; `@trusted` does not. A driver handler for `DB` has a clause row that lists what the driver touches: libpq is `Handler[DB ! Net.Connect]`. `with` discharges `DB` and charges that row to the enclosing code; a missing leaf is `E0500` at the `with`. A driver's file I/O does not go through `fs.*` ops, so a mock `FS` handler does not cover it.

`@runtime("blink_symbol")` binds a function of the Blink runtime. Only `lib/std` writes it, and the symbol starts with `blink_`; anywhere else, or on another symbol, it is `E0849 InvalidRuntimeBinding` at the symbol string. A `@runtime` fn has no body, writes its real effect row (`! ()` is `E0564`), needs no `@trusted`, may be `pub`, and binds a module-level fn only (`E1110` on a method). A C function uses `@ffi`.

### @ffi let (foreign constant)

```blink
@ffi("SIGBUS", header: "signal.h")
pub let SIGBUS: Int
```

A bodyless `@ffi` `let` is a constant that the target's C headers set (`SIGBUS` is 7 on Linux and 10 on macOS). The type is `Int` or a sized integer, never `mut`, and `header:` is required (`E0853`, `E0854`). No `@trusted` is needed. `blink check` sees the type only; `blink build` checks that the name is an integer constant that fits, for the target (`E0855`). A `let` with no initializer and no `@ffi` is `E1140`.

Where it works: a function body, a guard, a module-level `let` as a bare name or a list/tuple/struct/variant element (`let FATAL = [SIGSEGV, SIGBUS]`), and a keyword default as a bare name (`fn stop(c: Child, *, sig: Int = SIGTERM)`). Where it does not: `const X = SIGBUS` (`NonConstExpr`), a range-pattern bound (`E0323`), a struct field default (`NonConstExpr`), and an operator over it in a module-level `let` (`let W = A | B` is `E1129`; compute it in a fn).

### @trusted Audit Marker

```blink
@trusted(audit: "SEC-101")
@ffi("c", "malloc")
fn malloc(size: Int) -> Ptr[Int] ! ()
```

An `@ffi` fn is never `pub`, also with `@trusted` (`E0801`): wrap it in a `pub fn`. `@trusted(audit: K)` marks an FFI function as audited for safety. The `audit:` key is required: a bare `@trusted` or an empty `audit:` is `E0836`. `K` is not free text: it names a record in the `audits.toml` beside the `blink.toml` found by walking up from the file's own path (§9.1, §10.5); the cwd is never an input. `src/`, `tests/`, `examples/` and `bench/` share that one file. A file with no `blink.toml` above it is in no package and has no records, so each `@trusted(audit: K)` in it is `E0829`; an `audits.toml` beside it does not count, and without `@trusted` `W0800` stays a warning. The record holds the claim (§9.1). Every audit diagnostic names the `audits.toml` it read or says the file is in no package. A record holds only `claim` and `pins`; any other key is `E0830 AuditRecordUnknownKey`. A value of the wrong type is `E0852` and a TOML syntax error is `E1024`. `@allow` and `[lints]` cannot name an audit-gated diagnostic (`W0800`, `W0310`); this is `E0837`. Write `@trusted(audit: ...)` on the function instead. A `@trusted` fn, as an `@ffi` fn, may name `Ptr[T]`, or an `@ffi.struct` that holds a `Ptr`, in its signature; elsewhere that is `E0811`. A pin is `ast1:` plus a hash of the prefix, `K`, the item's parse tree (every annotation except its own `@trusted` tag, in `blink fmt` order) and the `import` lines of the file that bind a name the item uses; `blink fmt` and comments never stale it, and a pin does not cover callee bodies. A pin key is `<module>.<item>` (`db.sqlite.raw_open`, `report.(Show for Thing).show`, `report.test "name"`), or `"tests/db_test.bl".item` in a file outside `src/`. `blink audit pin K` re-pins all carriers of `K` and drops keys with no carrier; `blink audit pin K <key>` pins one item. It scans the package of the working directory, writes `audits.toml`, and refuses (exit 1) on a duplicate key, no carrier, a file that fails to parse, or an item that does not carry `K` (§9.1).

### Ptr[T] Type

| Method | Returns | Purpose |
|--------|---------|---------|
| `.deref()` | T | Dereference pointer. `T` is the pointee type: `Ptr[U8].deref()` is `U8`. Rejected (`E0825`) on `Ptr[Void]` |
| `.addr()` | Int | Get raw address |
| `.write(val)` | () | Write value at pointer. `val` is checked against `T`, and a literal takes `T` (`Ptr[U8].write(300)` is `E0318`). Rejected (`E0825`) on `Ptr[Void]` |
| `.is_null()` | Bool | Null check |
| `.to_str()` | Str | Convert to string (for char*) |
| `.as_cstr()` | Str | Read as C string |
| `.offset(i)` | Ptr[T] | Advance by `i * sizeof(T)` strides. Only valid for pointers from `scope.alloc_n[T](n)`; rejected (`E0813`) on a singleton `scope.alloc()`, and `E0838` when the stride is unknown |
| `.field.read()` / `.field.write(v)` | T / () | Typed field access for `Ptr[@ffi.struct T]` — lowered to direct C field reads/writes. A path may run through embedded structs (`p.a.b.read()`); it stops at a `Ptr` field (`h.q.read().b.write(v)`). A path with no `read()`/`write(v)` at its end is `E0850 BareFieldAddress` |

### ffi.scope() Resource Management

`ffi.scope()` is a `Closeable` — bind it with `with ... as` (§9.1.1). All allocations made through the scope are freed when the `with` block exits (normal return, `?` early return, or any other exit path). Binding it directly (`let s = ffi.scope()`) is rejected with **E0819**: without a block to exit, the arena would never be freed.

```blink
with ffi.scope() as scope {
    let cstr = scope.cstr("hello")          // C string copy (auto-freed)
    let buf: Ptr[U8] = scope.alloc[U8]()    // zero-initialized cell (auto-freed)
    let arr = scope.alloc_n[MyStruct](16)   // contiguous array of 16 cells, returns Ptr[MyStruct] to first
    let kept = scope.take(buf)              // transfer ownership out of scope (not freed at exit)
}
// scope frees every allocation here, at block exit
```

| Method | Signature | Description |
|--------|-----------|-------------|
| `scope.alloc[T]()` | `fn alloc[T](self) -> Ptr[T]` | Allocate one zero-initialized cell of `T`, tracked by the scope |
| `scope.alloc_n[T](n)` | `fn alloc_n[T](self, n: Int) -> Ptr[T]` | Allocate a contiguous array of `n` cells; combine with `Ptr.offset(i)` for stride-correct iteration |
| `scope.cstr(s)` | `fn cstr(self, s: Str) -> Ptr[U8]` | Scoped null-terminated C string copy |
| `scope.take(ptr)` | `fn take[T](self, ptr: Ptr[T]) -> Ptr[T]` | Transfer ownership out of the scope so it survives block exit (wrap in a `Closeable` for long-lived handles) |

A scope-allocated pointer that escapes the block without `.take()` is a compile error (E0601, reused from `Closeable`).

### @ffi.opaque (C handle type)

```blink
@ffi.opaque(header: "stdio.h", name: "FILE")
type CFile

@ffi("c", "fopen")
@trusted(audit: "SEC-103")
fn c_fopen(path: Ptr[U8], mode: Ptr[U8]) -> Option[CFile] ! IO { }
```

`@ffi.opaque(header, name)` declares a nominal type for a C handle such as `FILE*` or `sqlite3*`. It lowers to a bare pointer. It has no deref, `==`, fields or arithmetic, and `Option[CFile]` uses `NULL` for `None`. `blink audit --ffi` lists it as `opaque-ffi-handle`. A struct literal whose head is an `@ffi.opaque` type is `E0300`.

Write both `header` and `name`, in every package. Without one of them it is `E1134 AnnotationArguments` at the argument list, "`@ffi.opaque` needs both `header` and `name`", and the help prints the form `@ffi.opaque(header: "h.h", name: "c_type")`. A `name` that starts with `blink_` or `__blink_` is a C type of the Blink runtime, so it is `E0849 InvalidRuntimeBinding` at the name string, in `lib/std` too.

`lib/std` declares a handle to a C type that the runtime owns with `@runtime` on a type with no body:

```blink
@runtime("blink_tcp_handle")
pub type TcpHandle
```

It names no header: the runtime declares the C type. It follows the `@runtime` fn rules: only `lib/std`, and only a `blink_` symbol (`E0849`). It has no literal and no fields, as an `@ffi.opaque` type has none. A value comes from a `@runtime` fn that returns it, or from a `Ptr` cell read in an FFI region. `blink audit --ffi` does not list it. `@runtime` on a type with a body or on an alias is `E1110`.

#### Closed state for a wrapper over a C handle

A `Closeable` or `BlockHandler` wrapper over a C handle must make a second `close()` or `exit()` do nothing, and a call after close return an error. Keep the closed state behind the handle, not in a `Bool` field: values are copied, so a field flag in one copy goes stale in the others. Point the opaque type at a small C box that your shim allocates (GC memory, so it outlives the C resource). Close frees the resource and clears the box. Every shim checks the box first:

```c
/* my_file.h, listed in [native-dependencies] headers */
typedef struct { FILE* f; } my_file;          /* f is NULL once closed */

/* my_file.c */
int64_t my_file_close(my_file* b) {
    if (!b->f) return 0;                       /* second close: no-op */
    FILE* f = b->f;
    b->f = NULL;
    return fclose(f);
}
int64_t my_file_is_closed(my_file* b) { return b->f ? 0 : 1; }
```

```blink
@ffi.opaque(header: "my_file.h", name: "my_file")
type File

@ffi("my_file_is_closed")
@trusted(audit: "SEC-104")
fn file_is_closed(f: File) -> Int ! () { }

pub fn read_line(f: File) -> Result[Str, FileError] {
    if file_is_closed(f) != 0 {
        return Err(FileError.Closed("file is closed"))
    }
    // ...
}
```

`std.db` does this: after a `Connection` closes, every `db.*` call through it returns `Err(ConnectionError("connection is closed"))`, and a `Stmt` call after `finalize()` returns `Err(ExecError("statement is finalized"))`. `std.net` does it too: after a `TcpStream` or `TcpConn` closes, `read_bytes` and `write_bytes` return `Err(IoError("socket is closed"))`.

`Ptr[T]` accepts only FFI-valid pointee types (`E0810` otherwise, also inside aliases, fields, payloads, closure and trait signatures, and nested `Ptr[Ptr[T]]`). `Bool` is not a valid pointee. A field read through a `Ptr` types only when the pointee is an `@ffi.struct`.

#### A `Ptr` at an `@ffi` call

```blink
@ffi.struct(header: "netinet/in.h", name: "sockaddr_in")
type SockIn { sin_family: U16, sin_port: U16, sin_addr: U32, sin_zero: I64 }

@ffi("connect", header: "sys/socket.h")
@trusted(audit: "NET-CONNECT")
fn c_connect(fd: I32, addr: Ptr[Void], len: U32) -> I32 ! () {}

with ffi.scope() as scope {
    let a4: Ptr[SockIn] = scope.alloc[SockIn]()
    c_connect(-1, a4, 16)          // OK: Ptr[T] passes to Ptr[Void] at an @ffi call argument
    let v: Ptr[Void] = a4          // E0300: a let, a field, a return and a non-@ffi call keep the types apart
}
```

- A type parameter cannot be `Void` (E0828 VoidOutsidePtr, §9.1.1), written or inferred. `Void` has no size and no value, so a generic fn or type never takes it; only `Ptr[Void]`, `null_ptr[Void]()` and `scope.take(ptr)` do. The signature decides, never the body:

```blink
type Box[T] { p: Ptr[T] }
fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }

let vp: Ptr[Void] = null_ptr[Void]()
is_null_any(vp)                    // E0828 at `vp`: `T := Void` is inferred from `vp: Ptr[Void]`
is_null_any[Void](vp)              // E0828 at `Void`: `Void` as the argument of `T` in `is_null_any[T]`
let b = Box { p: vp }              // E0828 at `vp`
vp.is_null()                       // OK: call the method on the pointer
with ffi.scope() as scope {
    let cell = scope.alloc[Ptr[Void]]()   // a C out-param that fills a `void*`; scope.alloc[Void]() is E0828
    let h = scope.take(cell.deref())      // OK: `Ptr[Void]`
}
```

- Coercion: only at an argument of an `@ffi` call, one level deep. `Ptr[Ptr[U8]]` passes to `Ptr[Void]`, not to `Ptr[Ptr[Void]]`. E0601 reads the argument's own type.
- Erase: the C call keeps the pointee type only for an `@ffi.struct` or `@ffi.opaque` pointee (`Ptr[SockIn]` is `struct sockaddr_in *`, `Ptr[Ptr[Sqlite3]]` is `sqlite3 **`). Every other pointee (`Void`, a scalar, a `Ptr` to these) is `void *` at every depth.
- `name:` is the C type exactly as the header of every target spells it, and the compiler writes it as written. Write `@ffi.opaque(header: "stdio.h", name: "FILE")`, not `struct _IO_FILE` (glibc) or `struct __sFILE` (macOS).
- E0861 ForeignPrototypeMismatch: `blink build`, `blink test` and `blink run` compile each `@ffi` call against its header's prototype (a `Ptr` to a different named C type, a wrong argument count) before the unit compile; exit 1 at the `@ffi` line. `blink check` does not run it.
- E0861 prints only what a probe proved: one line and one label for each failing slot ("parameter 1 `fds`: the header takes a pointer to `int`; this declaration passes `struct sockaddr_in *`"), a proved parameter count, and a help only when a probe proves the fix (`Ptr[I32]`, a mirror of the program, `Ptr[Void]`, or a parameter to remove). With no slot proved, the text is "`f` does not match its prototype in `h`" and the help says to compare each `Ptr`, by-value struct, the count and the result with the header. A binding with no `header:` whose symbol another unit header declares is tested too; its note names that header. A named header that does not declare the symbol for this target is E0861 too, with one help: remove `header:`.
- A scalar or `Void` pointee is not checked: `Ptr[I32]` for a `time_t *` builds and can corrupt memory. `blink audit` marks each such param and result "pointee not checked against the header".
- E0863 ForeignHeaderDidNotCompile: before the prototype test, the build compiles each `@ffi` header alone, with the C compiler, flags and pins of the unit. A header that does not compile alone stops the build (exit 1) at the first `@ffi` line that names it, with no E0861 or E0862 for that header. A plain warning in the header gives nothing.
- The pins `-Werror=incompatible-pointer-types -Werror=int-conversion` come last on each C compile of a build, after every flag of the user, so a user flag cannot turn one off.
- A C compiler that accepts a pointer type mismatch under the pins (`tcc`, or a user flag such as `-Wno-error=incompatible-pointer-types` before the pins) gets one note per build when the program has any `@ffi` fn, the std ones too: "note: this C compiler accepts a pointer type mismatch, so the prototype test cannot find a wrong pointer type in an `@ffi` declaration". It prints on stderr before `built:`, before the program output of `blink run` and before the result of `blink test`. It is not a warning: `--strict` passes and the exit is 0. Under `--json` it is one entry with `severity` "note", no code and no span. One canary compile finds it, and the build keeps the verdict for the C compiler and its flags. `blink check` prints nothing.

### @ffi.struct (C struct layout twin)

```blink
@ffi.struct(header: "sys/stat.h", name: "struct stat")
type Stat {
    st_dev: U64,
    st_ino: U64,
    st_mode: U32,
    // ...
}
```

`@ffi.struct(header, name)` declares the Blink type as the layout twin of the named C struct. Codegen emits `_Static_assert` for `sizeof` and each field's `offsetof` so a drift in field order or padding fails the C compile rather than silently corrupting memory. Fields are restricted to non-GC-managed types (`E0812` rejects `Str`, `Bytes`, `List`, `Map`, `Set`, `Result`, `Option`, traits, non-`@ffi.struct` types). Headers must be declared in `[native-dependencies].<dep>.headers` in `blink.toml`, otherwise `W0812` fires (escalates to error under `--strict-struct-layout`).

### Bytes.with_ptr (Bytes ↔ Ptr[U8] alias)

```blink
@ffi("c", "write")
fn c_write(fd: I32, buf: Ptr[U8], n: U64) -> I64 ! IO

@trusted(audit: "SEND-ALL")
fn send_all(fd: I32, data: Bytes) -> I64 ! IO {
    data.with_ptr(fn(p) -> I64 { c_write(fd, p, data.len().to_u64()) })
}
```

`Bytes.with_ptr(fn(p) { ... })` is the only sanctioned path from a `Bytes` to a `Ptr[U8]`. The closure's `p` is a `Ptr[U8]`, so a `with_ptr` call is legal only inside an FFI region: an `@ffi` or `@trusted` fn body, or a `with ffi.scope()` block (§9.1.1). Outside one, the closure is `E0811`. The closure body pins the buffer and may hold statements. A no-grow check rejects a call on the receiver to a method that the `Bytes` table marks *grows*, `push` and the `write_*_le/be` family (`E0814`); `concat` and `slice` return a new `Bytes` and do not grow. Passing the receiver as an argument is `E0815`. Calling `Bytes.as_ptr()` outside a `with_ptr` closure is `E0817`. For plain syscalls, prefer the `std.libc.*_bytes` wrappers, which need no pointer.

### blink shim init (third-tier FFI escape hatch)

```sh
build/blink shim init <name>
```

Scaffolds `vendor/<name>.c`, `vendor/<name>.h`, and `src/<name>.bl` with an unaudited `@ffi` binding (`-> I32 ! ()`) and a safe `pub` wrapper around vendored C. `blink check` warns W0800 until you review the binding and do the review steps the command prints: add a record to `audits.toml`, put `@trusted(audit: "<NAME>-1")` on the binding, and run `blink audit pin <NAME>-1`. The command writes no `@trusted` and does not create `audits.toml`. Use this when neither `std.libc.*` nor `@ffi.struct` covers the case — varargs, signal handlers, packed structs, alignment overrides.

### Native Dependencies (blink.toml)

```toml
[native-dependencies]
mylib = { type = "vendored", path = "vendor/mylib.c" }
libcurl = { type = "system" }
```

A `vendored` entry compiles the named C file into the program; a `system` entry links the shared library the system has. The stdlib vendors no C library: a package that needs one, such as `blinklang/sqlite`, declares it in its own `blink.toml`.

### blink audit

```sh
build/blink audit src/main.bl          # FFI audit report
build/blink audit --require-all src/main.bl  # exit 1 when an @ffi fn is unaudited or an audit tag does not hold
build/blink audit pin K                # write the pins of record K in audits.toml
```

Lists all `@ffi` calls, their audit status (`@trusted` or unaudited), and pointer operations.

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

fn greet(name: Str, -- greeting: Str = "Hello") ! IO {   // ! declares effects
    io.println("{greeting}, {name}!")
}

// Keyword arguments: parameters after `--` must be passed by label.
// A default must be a constant, and may only follow `--`.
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
fn parse(s: Str) -> Result[Int, Str] {
    if s == "" { Err("empty") } else { Ok(s.to_int()) }
}
let val = parse(input)?           // propagate error (in Result-returning fn)
let val = maybe_val ?? "default"  // unwrap Option with default

// Traits
impl Display for Point {
    fn fmt(self, sb: StringBuilder) { sb.write("({self.x}, {self.y})") }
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
| Instant | `time.read()` | Point in time |
| Ptr[T] | `Ptr[Int]` | Raw pointer (FFI) |
| Duration | `Duration.ms(100)` | Time span |
| Template[C] | `"SELECT * FROM t WHERE id = {id}"` | Parameterized template string (context `C` = `DB`, etc.). Interpolated values auto-extracted as parameters. `Raw(expr)` escapes parameterization. |
| I8 / I16 / I32 | — | Sized signed integers (8/16/32-bit). C-style wrapping casts. FFI use. |
| U8 / U16 / U32 / U64 | — | Sized unsigned integers. C-style wrapping casts. FFI use. |
| Errno | `Errno { code: rc }` | Newtype over `Int`: a one-field struct (`pub type Errno { code: Int }`, `import std.errno`). The error arm of the libc `*_bytes` wrappers. Read the code with `e.code`. See **Newtypes** below. |

**One spelling per type.** Write `List[T]` for a list type and `T?` for an option type. `[T]` in a type is error `ListTypeBrackets` (E1131). `Option[T]` in a type is error `OptionTypeLongForm` (E1132). Both have a machine-applicable fix.

**One empty form per type.** An empty `List` is `[]`. An empty `Map`, `Set`, `Bytes` or `StringBuilder` is `Type.new()`. These forms do not exist: `Map()`, `Map[K, V]()`, `Set()`, `Set[T]()`, `Bytes()`, `List.new()`, `List.new[T]()`, `List()`, `StringBuilder()`. The first seven are errors (E0504 or E0505) with a fix. `List()` and `StringBuilder()` are E0504 with help that names the one empty form.

**Enums are nominally distinct from `Int`.** An enum value is not interchangeable with `Int` at `let` / argument / return positions — passing one where the other is expected is a type error. Convert a fieldless enum explicitly with `.to_int()` / `Type.from_int(n)`; an enum with a payload variant has neither. (`==` between a fieldless enum and its int still works.)

**Newtypes.** A newtype is a struct with exactly one field (`pub type Errno { code: Int }`). It is a new type, distinct from its field type, so `Result[Int, Errno]` cannot confuse the count with the errno. Build it with `Errno { code: 5 }`, read it with `e.code`. There is no implicit conversion in either direction. `type X = Int` is an alias, not a newtype. An alias whose expansion reaches itself (`type A = A`, `type L = List[L]`, `type F = fn(Int) -> F`) is error E0327 CyclicTypeAlias. To make a recursive type, declare a struct: `type L { items: List[L] }`. `@derive`, `@where`, `@invariant`, `@ffi.struct`, `@ffi.opaque` on a type alias are E1110. `@src`, `@deprecated`, `@allow` are legal on an alias and describe the name. `blink fix` deletes the `@derive` line on an alias; to derive, put `@derive` on the struct or enum the alias names, or declare a newtype. Blink has no tuple structs and no `newtype` keyword. Name the field for what it holds; use `value` when nothing better fits. JSON follows struct rules (`{"code":2}`). A variant with the name of its own enum (`type Token { Token(Str), End }`) is error E0518.

### Type Inference and Checking Rules

- **A type that nothing fixes is `E0301 CannotInferType`.** This covers an empty `[]`, a bare `None`, `Map.new()` or `Set.new()` that no use types, a `channel.new` whose element type nothing fixes, an unannotated closure parameter that no context types, `for x in []`, and a generic call whose type parameter no argument or return names. Fix it with an annotation (`let xs: List[Int] = []`) or an explicit type argument (`Map.new[Str, Int]()`, `Set.new[Int]()`, `channel.new[Int](buffer: 4)`).
- **A call through a generic qualifier that matches two impls is `E0301` at the call.** `Box.from(xs)` and `xs.into()` with `impl[T] From[List[T]] for Box[T]` and `impl[T] From[List[List[T]]] for Box[T]` and `xs: List[List[Int]]` match both impls, and no impl wins by specificity. An expected type picks one (`let a: Box[Int] = Box.from(xs)`, a parameter, a return or a field), as does the impl-qualified head `(From[List[List[Int]]] for Box[Int]).from(xs)`. A later use does not pick, and `Box.from[Int](xs)` stays `E0301`.
- **A keyword default must fit every instance of the parameter type.** The compiler checks it once, at the declaration, with each type parameter abstract: `fn h[T](-- x: T = 3)` is `E0300` at the default, and `x: Option[T] = None` or `xs: List[T] = []` fits. An omitted argument fixes no type parameter, so `g()` with nothing else that fixes `T` is `E0301`; write `g[Int]()`. A field default on a generic type follows the same rule. `[]` is a const only as a keyword or field default; each fill builds a new list, and `const E = []` is an error.
- **Explicit type arguments at a call:** `pair[Int, Str](1, "a")`, `x.method[T]()`, `mod.f[T]()`. A wrong count is `E0303 TypeArgArity`, as is a bare `List` or `Map[Int]`; a method counts only its own type parameters, not its impl's. A list with no call after it (`let f = identity[Int]`) is `E0314 TypeArgsWithoutCall`.
- **A type parameter is rigid inside its generic body.** `T` is not `Int`: using it as one is `E0300` at the definition. Arithmetic on `T` needs the trait in the bound (`+` needs `Add`, `-` `Sub`, `*` `Mul`, `/` `Div`, `%` `Rem`, unary `-` `Neg`): `fn add[T: Add](a: T, b: T) -> T { a + b }`.
- **Bounds and arguments are checked at the call.** `sum("a", "b")` for `fn sum[T: Add]` is `E0306`. Arguments must agree on each type parameter: `pick(1, "a")` is `E0300`.
- **A bound on a type declaration (`type S[T: Tr]`) holds wherever a program writes or infers `S[X]`:** annotations, signatures, fields, aliases, impl headers, literals and variant calls. A failure is `E0306` (`E0523` for `Display`). The error points at the type argument when the type is written. It points at the head of a value (`S`, `E.L`) when inference gives the argument, with the note `T := Bad`. Each error carries `note: S declares T: Tr at a.bl:5:8`, in `--json` too, and so does an `E0306` at a call. The compiler adds no bound: `fn f[U](s: S[U])` is `E0306` at `U`, with the fix `[U: Tr]`, and `S { v: u }` with `u: U` is `E0306` at `S` with `T := U`. Each binder and trait reports once, and the rest of `f` then reads `U` as `U: Tr`. An argument that holds `U`, such as `S[Bx[U]]`, is judged through the impls that hold for it: with `impl[X: Tr] Tr for Bx[X]`, it is `E0306` at `Bx[U]` for `U`, with the fix `[U: Tr]`, as at a call. With no impl of `Tr` for `Bx`, it is `E0306` at `Bx[U]`, with no fix. In a trait, `S[Self]` needs the supertrait: `trait Q: Tr`. In `impl Q for Bad`, `S[Self]` is `S[Bad]`. Each site with a failing argument gets its own error.
- **`E0324 InstantiationCycle`.** A generic fn or type that needs a larger copy of itself, for example `fn r[T](x: T, n: Int) { r[List[T]]([x], n - 1) }` or `type P[T] { Node(p: P[(T, T)]) }`. It is an error even if unused, and `n` plays no part. Repair with a recursive type: `type Nest[T] { One(v: T), Many(items: List[Nest[T]]) }`.
- **Method type parameters.** A method may declare its own type parameters: `fn m[U](self, ...)` in a trait, impl or default method. One instance exists per (impl binders, method binders). Brackets after a method name fill only the method's own binders: `c.m[Int]()`, `Tr.m[Int](c)`. A wrong count is E0303. An impl method repeats its trait method's binder list: same count, same position, same bounds, names may differ. A mismatch is E0906. An unfixed binder at a bare call is E0301, and the help prints the receiver. W0604 on a trait method binder fires only on a `final` default. No two type binders in scope share a name (E0326).
- **`E0325 InstanceLimit`.** The program needs more than 1,048,576 total weight of generic instances. An instance weighs 1 plus the nodes in its type arguments. No flag changes the limit.
- **A call from a fn to itself follows the rule of any other call.** `r([], n - 1)` in `fn r[T]` is `E0301`; write `r[T]([], n - 1)`.
- **A polymorphic impl proves each supertrait under its own bounds.** `impl[T] Ord for H[T]` is `E0911` when `H[T]` is `Eq` only where `T: Eq`: write `impl[T: Eq] Ord for H[T]`. `T: Ord` also passes, because it gives `T: Eq`. The compiler adds no bound you did not write. A derived supertrait impl counts, with the bounds `@derive(Eq)` would carry.
- **A fn's tail is checked against its declared return type.** A fn with a return type whose body can end with no value (a `while`, a `for`, or a `loop` that a `break` leaves) is `E0311 MissingReturn`. An `if` with no `else` used as a value is `E0304 MissingElse`.
- **An undeclared type name is `E0507 UnknownType`.** A user type named `Tuple`, `Fn` or `Self` is `E0524 ReservedTypeName`.
- **`Self` in an impl header is `E0569 SelfOutsideTraitOrImpl`.** The `Self` of an impl binds at the `{` of its body. So the trait, the target, the type arguments of both, the binders with their bounds and the `where` clause cannot write it: `impl Tr for Box[Self]`, `impl From[Self] for Point` and `impl Tr for Point where Self: Eq` each get one E0569 at the `Self`. Write the type: `From[Point]`, `where Point: Eq`. A trait header keeps `Self`: `trait Sub: Tg[Self]`.
- **`Self` heads a value path or a pattern as the impl's type.** In an impl body, `Self.V`, `Self.V(..)`, `Self.V { .. }`, `Self { .. }`, `Self.f(..)` and a `Self.V` or `Self { .. }` pattern compile as the same text with the type name does, and get the same errors. A local or a type parameter with the type's name does not change what `Self` names. In a trait default body `Self` is abstract, so each build form and each `Self`-headed pattern is `E0570 SelfShapeInDefaultBody`, one error at the `Self` token. `Self.f()` there is legal when the trait declares `f`.
- **Operators need operands they apply to.** `+ - * / %`, unary `-` and the compound forms on `Bool`, `()`, structs, `Str - Str` or opaque handles are `E0300`.
- **There is no index operator.** Any `[...]` after a value (read or write: `xs[0]`, `m["k"]`, `xs[i] = v`) is `E0313 NoIndexOperator`. Use `.get(i)` (returns `Option`), `.set(i, v)` on a `List` or `Bytes`, `.insert(k, v)` on a `Map`. A tuple field is `t.0`; `t._0` is rejected. A field that does not exist is `E0525 NoSuchField`.
- **A variant that its enum does not declare is `E0547 NoSuchVariant`**, in a pattern at any depth (`Somee(v)`, `Some(Somee(v))`, `K.Zed`) and in a qualified construction (`K.Zed`, `K.Zed(1)`, `K.Zed { .. }`). The help names the nearest variant, or lists the variants. A qualified `Q.V` where `Q` is not an enum (`Int.Zed`, `Point.Zed`, `List.Zed(v)`) is also `E0547`, whatever the scrutinee type. A qualified variant of another enum, or a struct pattern of another struct, is `E0300`; so is a qualified enum pattern or a struct pattern on a type parameter. An arm with a bad pattern covers nothing; when it has no guard, the match gets no `E0004`. It gets no `UnreachableArm` either.
- **In a `match` arm pattern (and in `assert_matches`), a bare name that starts with an uppercase letter is a variant, never a binding.** `Dott =>` on a `Shape` is `E0547`; `MAX =>` or `Red =>` on an `Int`, or `Empty =>` on a `List`, is `E0308 EnumPatternNeedsEnumScrutinee`. An arm with `E0308` is a bad arm: an unguarded one turns off `E0004` for that match. To bind the value, write a lowercase name. To compare with a value, write a guard: `n if n == MAX =>`. In `let`, `for` and parameters, any bare name binds.
- **A variant pattern must use the payload form its variant declares; any other form is `E0300`.** A bare name fits a unit variant only: `Circle =>` on `Circle(Int)` is an error. A paren pattern needs one sub-pattern for each field (`Rect(w, h)`); too few, too many, a paren pattern on a `{ }` variant, and a payload on a unit variant are errors. There is no `Circle(..)`. To match every value of a variant with a payload, write `Circle { .. }` (or `Circle(_)`, `Rect(_, _)`). The note lists the fields in order. Each error is a bad arm.
- **In a `match` arm pattern, the name before `as` does not start with an uppercase letter.** `Red as Green =>`, `MAX as m =>` and `Whole as Shape.Circle(r) =>` are `E0560 UppercaseBinder`, and the arm is a bad arm. To bind the value, write a lowercase name: `red as Green`. To compare with a constant, write a guard: `m if m == MAX =>`.
- **In `Name { .. }`, the type at the pattern position decides what `Name` is.** On an enum with a variant `Name`, it is that variant, also when a struct `Name` is in scope. On a struct, it must be that struct, so `Point { x, .. }` on a `Point` and `let User { name, .. } = u` are struct patterns, and a struct name need not start with an uppercase letter. A typo (`Pointt { .. }` on a `Point`) is `E0507 UnknownType`; another struct, or a struct that is no variant of the enum, is `E0300`. `Enum.Name { .. }` always names the variant.
- **A literal pattern can be negative; a `Float` literal cannot be a pattern.** `-1 =>` and `-128..=-2 =>` are valid, with no parentheses (`(-1)` is not a pattern). A `Float` literal, as a pattern or as a range bound, is `E0322 FloatLiteralPattern`: write a guard, `x if x == 0.5 =>`. A range bound is an integer or `Char` literal, or the name of a `const` (`0..=MAX`, `limits.MAX`). It is never an expression: `0..=MAX + 1` is `E0323 RangeBoundNotConst`. `MAX =>` alone is still `E0308`. A foreign constant (`@ffi let`, see the `@ffi` section) is not a `const`: as a bound it is `E0323`, and the help says to use a guard.
- **A variant name starts with an uppercase letter; a function after `T.` does not.** `type Shape { circle(Float) }` is `E0555 LowercaseVariant` (also `_x` and a caseless first letter: write `Circle`). `fn Conn.New()` is `E0556 UppercaseTypeScopedFn` (write `fn Conn.new()`). So in a pattern a bare lowercase name with no payload always binds, and `zed(1)` is `E0547` on an enum. In an expression `K.Upper` is a variant or a constant (a miss on an enum is `E0547`), and `K.lower` is a function or a constant, never a variant.
- A type-scoped fn is declared `fn T.name(...)` with no `self`, in the module that declares `T` (§2.12.3), and called `T.name(...)`: `pub fn Duration.ms(ms: Int) -> Duration` is `Duration.ms(5)`. A `self` parameter is `E0575`, and a type of another module or the prelude is `E0576`.
- `K.zed` or `K.zed(1)`, where the type has no such member and the name does not start with an uppercase letter, is E0505 (UnresolvedMethod): 'no member `zed` on type `K`', span on the member. A module path `m.nope` has the same head and span. The help names the nearest function, constant or variant. A fix is offered only when the edited site type-checks, the payload forms agree, and one candidate is nearest. A struct field gets a note: read it on a value (`p.x`). An uppercase member (`K.Zed`) stays E0547, and its help lists the type-scoped constants.
- `K.A { }` or `K.A { x: 1 }` on a unit variant is E0300 (TypeError): 'variant `A` has no payload, and the literal has braces', span on the braces, and a label in them gets no other error. The help writes `K.A`. A fix is offered only when the braces are empty and `K.A` type-checks at that place. `K.A()` is 'variant `A` takes no arguments' (E0321 VariantArgumentCount), span on `()`, help only.
- **A struct or variant literal must name each field once.** A field with no default and no `..source` is `E0315 MissingField`; a label twice is `E0316 DuplicateField`; `..source` in a variant brace literal is `E0317 VariantSpread` (copy-update is for structs only). A paren variant names every field or none (`M(Int, b: Int)` is `E0320 MixedVariantFields`). In a paren payload, positional arguments come first (a positional argument after a label is `E0527 PositionalAfterKeyword`) and argument *i* fills field *i*, so `Circle(1.0, radius: 2.0)` on `Circle(radius: Float, tag: Int)` is `E0316` and `E0315`.
- **A paren payload constructs only a variant declared with `( )`.** On a variant declared with `{ }`, `Shape.At(1, 2)`, `Shape.At(x: 1, y: 2)` and a mixed payload are `E0300` (one error, whose help writes `Shape.At { x: 1, y: 2 }`). A brace literal builds a `{ }` variant and a `( )` variant whose fields all have names (`Shape.Circle { radius: 1.0, tag: 3 }`). A brace literal on `Pair(Int, Int)` is `E0525`, and the help writes `Shape.Pair(1, 2)`.
- **A wrong argument count on a variant is `E0321 VariantArgumentCount`**, for `Some`, `Ok`, `Err`, `None` and user variants (`E0300` stays for a wrong argument type). A variant with fields gets a `note:` that lists them; a variant with no payload takes no arguments (`Shape.Dot(1.0)`: remove the parentheses). `Ok` takes one argument: the unit success is `Ok(())`. `Ok()` at `Result[(), E]` is an error with the machine-applicable fix `Ok(())`; `Ok()` at any other success type is an error with no fix. `let r = Ok()` is E0321 only, not E0301. Before 1.0 a new error has no warning release (§8.16.1).
- **A struct or variant brace pattern gets the same label checks.** An unknown label is `E0525 NoSuchField` (the fix for a punned `yy` is `y: yy`), a label twice is `E0316 DuplicateField`, and fields left out with no `..` are `E0319 PatternMissingRest` (the fix adds `..`). `E0525` and `E0316` make a bad arm; `E0319` alone does not.
- **An integer literal must fit the type it takes, else `E0318 IntLiteralOutOfRange`** (`300 does not fit in U8 (0 to 255)`). The check uses the exact value of the written digits, so no literal wraps. A literal with no expected type is `Int`; the help offers `let big: U64 = N` when the value fits `U64`. A literal that meets an unsolved type variable (`id(N)`, `Some(N)`, `[1, N]`, `xs.push(N)`) has no expected type either: the help is `id[U64](N)` for a generic call and an annotation on the binding for a constructor, list or push. `-` on a literal, also through parens (`-(128)`), is one literal: `let b: I8 = -128` is valid, and under an unsigned type every negative literal is `E0318`, `-0` included. Literal patterns, range bounds and `const` values get the same check. `@allow` does not turn it off. A tree of only literals, parentheses, unary `-` and `+ - * / % & | ^ << >>` takes the integer type of the other operand, on either side: `x + (2 * 3)` and `x + 2 * 3` are `I8` when `x: I8`. A literal in the tree that does not fit is `E0318`; literals that fit with an overflowing operation compile, give `W0708`, and panic. A tree with a name in it follows the ordinary rules.
- **`mod.Type { x, .. }` is a struct pattern wherever `Type { x, .. }` is.** The qualified spelling of a struct is `mod.Type`; of a variant, `Type.Variant`. For `A.B { .. }`, resolution picks the form: a type `A` in scope wins (`Type.Variant`), else an imported module `A` makes it `mod.Type`. When `A` is both, the error carries a `note:` that suggests an import alias for the module. `mod.Type.Variant` in a pattern is `E1007`: import the type and write `Type.Variant`.
- **Numeric literal text (§2.4.4).** An integer literal is decimal, `0x`, `0b` or `0o` (lowercase prefix, hex digits of either case). `_` stands only between two digits of a run, the exponent included: `0xFF_00`, `1_000`. A decimal integer part of more than one digit does not start with `0`: `0755` is `E1137 MalformedNumericLiteral`; write `0o755`. A float literal is `digits.digits` with an optional exponent, or digits with an exponent, so `1e5` is a `Float`. The exponent mark is `e` and the sign is `-` only: `1E5` and `1e+5` are `E1137` with a fix. `.5` and `1.` are not literals. A literal that rounds to infinity (`1e999`) is `E1138 FloatLiteralOutOfRange`; underflow rounds to zero. There is no suffix and no hex float.
- **In an expression, write a variant with its enum: `Color.Red`, `Shape.Circle(1.0)`, `QueryError.NotFound { msg: m }`.** A bare `Red`, `Circle(1.0)` or `NotFound { ... }` is `E0554 UnqualifiedVariant`, also with an expected type, and also for stdlib enums: `Ordering.Less`, `JsonValue.Bool(true)`. Only `Some`, `None`, `Ok` and `Err` are bare (`Option.Some(1)` is also legal). A pattern does not change: `match c { Red => ... }` finds the variant from the matched value's type.
- **A variant with a positional payload, written with no argument list, is a function value.** `xs.map(Some)` and `xs.map(Tree.Leaf)` work; `Tree.Node` of `Node(Tree, Tree)` is `fn(Tree, Tree) -> Tree` (two parameters, not a tuple), and payload labels drop. The enum's type parameters come from the expected type, as for a generic fn named as a value; when nothing fixes them it is `E0301` at the reference (`let f = Some`, or `xs.map(Ok)` with `E` unfixed): annotate, `let f: fn(Int) -> Option[Int] = Some`. A variant with named fields is not a function value (`E0300`; write `fn(r) { Shape.Circle { radius: r } }`). A variant with no payload is a value, not `fn() -> E`: write `fn() { Color.Red }`. As a value, `Ok` is only `fn(T) -> Result[T, E]`: write `fn() { Ok(()) }` for `fn() -> Result[(), E]`.
- **`T.name` with no argument list is a function value** for a type-scoped fn (`Duration.ms`), one on a generic type (`Stack.empty`), a trait associated fn (`W.make`, `Int.default`) and one reached through a type parameter (`T.from`). `xs.map(Duration.ms)` works. The type is the declaration's type (`Self` is the head type); a fn's own `[...]` list gives the binders, and the expected type fixes them. When nothing fixes them it is `E0301` at the reference: `let e: fn() -> Stack[Int] = Stack.empty`. `Stack.empty[Int]` with no call is `E0314`. A name that two impls give `T` is `E0522` at the reference, and the help writes a closure: `fn(n) { (Alpha for Widget).make(n) }`; `(Alpha for Widget).make` with no call is not a value. `let s: Stack[Int] = Stack.empty` is `E0300`: call it, `Stack.empty()`. Method syntax does not reach it (§2.12.3).
- **A trait method with `self` named through its trait is a function value.** `Same.same` is `fn(Self, Self) -> Bool`; the expected type fixes `Self`, the trait's type parameters and the method's own: `let f: fn(Int, Int) -> Bool = Same.same`, `xs.map(Clone.clone)`, `xs.map(Display.display)`. It runs what `Same.same(x, y)` runs. When nothing fixes a binder it is `E0301` at the reference (`let g = Same.same` with no later call); when the fixed `Self` has no impl it is `E0306` at the reference.
- **A method that takes `self` is called on a value, not through its type.** `Int.abs(-3)`, `Str.len(s)` and `let f = Str.len` are `E0567 MethodThroughTypeName`: "`abs` is a method of `Int`, not a function of the type". Write `(-3).abs()` or `s.len()`, or name the trait: `Clone.clone(x)`. A type-scoped function with no `self` (`Duration.ms(5)`) is still called through the type.
- **A trait function with no `self` goes through the type, not the trait.** `From.from(3)`, `Alpha.make()` and `[1, 2].map(From.from)` are `E0568 AssociatedFnThroughTrait`: the trait names no type whose impl to run, and the expected type never picks one. Write `W.from(3)` or `[1, 2].map(W.from)`. When the expected type fixes `Self`, the help names that type, and `blink fix` applies it when the type has one impl of the name and the rewritten site checks.
- **Two `impl` blocks that can apply to one type for one trait are `E0526 OverlappingImpls`.**
- **Two module-scope declarations of one name in one namespace are `E1016 DuplicateModuleBinding`** (values: `let`, `const`, `fn`; types: `type`, `alias`, `trait`, `effect`). A `let`, `fn` or type named `Some`, `None`, `Ok` or `Err` is also `E1016`, and so is an import entry that binds one (alias it: `import pal.{Ok as PalOk}`). A name of any other variant is free for a value or a type. A struct and an enum variant may share a name. Variants are written `Enum.Variant` in expressions; patterns resolve by the matched type. A variant named like its own enum is E0518. A file cannot rename its module: its path names it, and `@module` is E1008. A bare name that a sibling file declares gives E0504 with a help naming that file. A bare `Name { ... }` is only a struct literal; write `Enum.Variant { ... }` for the variant.
- **A declaration of any kind whose name an import binds is `E1012 DuplicateSymbol`:** a listed name, the name after `as`, or a module qualifier. `blink fix` drops a listed name from a plain import; when the list empties it leaves `import alpha`, or removes the line if nothing resolves through the qualifier.
- **Two `test` or `test.failing` blocks of one module with the same name are `E0851 DuplicateTestName`.** Names compare by `Str` value after escapes decode, so `"ab"` and `"a\u{62}"` collide. `blink check` reports it, with the span on the later name and a label on the first. A `fn`, `let` or `type` of the same text does not collide. The help is `give each test its own name`.
- **A local named `Some`, `None`, `Ok` or `Err` hides the prelude variant and warns `W1011 ShadowedVariant`.**
- **A selective import of a name that the module does not declare is `E1023 UnknownImportName`** (`import other.{x, nothre}`; also `pub import`). The compiler reports it when it reads the import, used or not, with the span on the listed name. The help names the nearest `pub` item or `pub import` name of the module, or lists the candidates. A name that the module declares without `pub` is `E1003`. The entry gets no `W0602`, and a use of the name gets no `E0504`, `E0507` or `E1006`. With one suggestion, the fix renames the listed name and every use that resolves to it; with an alias (`nothre as n`) it renames the listed name only.
- **A hole in a template literal `t"..."` whose type is not a Template value type is `E0534 TemplateHoleType`.** A hole whose type is or contains a type parameter, such as `Option[T]`, is also `E0534`, whatever the bounds; repair it with `{x.display()}` and `T: Display`, or a concrete type.
- **`type`, `trait` or `effect` named like a builtin type or prelude trait shadows it and warns `W1010 ShadowedPreludeName`.** To reach the builtin, write `import blink.core.{Eq as CoreEq}`. A module that imports such a declaration gets no W1010; an import alias that is a compiler-known name (`import geo.sim.{Error as Option}`) gets it at the alias.
- **A fn declared `-> Never` must not return, else `E0311`.** `panic(msg)`, `todo()`, `unreachable()` and `skip()` have type `Never`, so they fit any expected type. `todo()` warns `W0703 TodoInCode`.
- **A statement that drops the result of `append`, `slice`, `reverse`, `sort`, `sort_by` (List) or `union` (Set) warns `W0606 DiscardedCollectionCopy`:** they return a new value and do not mutate.
- **A list literal of two spreads and nothing else warns `W0709 BareSpreadConcat`:** write `a.append(b)`; `blink fix` does it. A literal with a plain element, with three sources, or with a source that is a list literal (`[..a, ..[2, 3]]`) does not warn.
- **A write through a name that is not `mut` is `E0610`.** This covers `=`, `op=` and a mutating method (`push`, `pop`, `set`, `clear`, `insert`, `remove`) on a plain `let` or on a pattern binder. Use `let mut x`, or `mut` before the binder: `Some(mut ys) => ys.push(1)`.
- **A field behind a `Ptr` is not a place.** `p.f = v` and `p.f += v` for `p: Ptr[S]` are `E0611 NotAPlace`, whatever the root is. Write `p.f.write(v)` (same path at any depth, `p.a.b.write(v)`; `h.q.read().b.write(v)` when the path goes through a `Ptr` field), or `p.f.write(p.f.read() + v)`, which is a read and then a write, not one atomic step. When the fix binds a non-trivial right side first, the `let` carries the field type: `let iov_len: U64 = 18446744073709551615 - 1`, then `p.iov_len.write(iov_len)`.
- **A parameter is never assigned.** `c.at = 5` or `self.n += 1` on a parameter is `E0612 ParamAssign`, with or without `mut`: the write changes only this function's copy. Copy it with `let mut a = a` at the top of the body, or return a new value. `blink fix` inserts that line, except for a write to `self` and a write in `Scoped.enter()`, which get help only. W0603 does not fire on that line. E0612 is an error, not a warning.
- **Before 1.0 a new error is an error in the first release that has it; there is no warning release.** An error that has a fix keeps it, and `blink fix` applies it. The warning-first rule applies from 1.0 (§8.16.1).
- **The left side of `=` or `op=` must be a place: a `let mut` name, or a field path from one.** Anything else is `E0611 NotAPlace`, with no fix: a call (`mk() = c`), a literal, an operator result (`a + b = 3`), and a path that starts in a tuple or struct literal (`(a, 2).0 = 5`). `mk() += 1` is one error. A name in parentheses, `(a) = 3`, is a place.
- **Blink has no destructuring assignment.** `(a, b) = (b, a)` is `E0611`. `let (a, b) = (b, a)` is valid, but it declares two new names and swaps nothing. To swap, use a temporary: `let t = a`, then `a = b`, then `b = t`.
- **A closure passed to `async.spawn` may not capture a mutable root: `E0650 MutableCaptureInSpawn`.** A mutable root is a `let mut`, a `mut` pattern binder, a `mut` parameter, a `mut` binder in a parameter pattern, or `mut self`. A read is an error too. `fn f(mut b: Bytes)` with `async.spawn(fn() { b.push(1) })` is `E0650` at `b`, and a label marks its `mut`. Copy it into a `let` before the spawn (`let snap = b`) and capture the copy, or send values over a channel.
- **A fn that touches module state has `State` in its row (§4.16.1).** A private fn, a closure, `main` and a test block get `State` from the compiler. A `pub fn` or a trait impl method that reads or writes a module `let mut`, in its body or through a call, must write it: `pub fn next_id() -> Int ! State`, or `! State, IO.Print` beside other effects. The same holds when the fn calls a fn or a fn value whose row declares `State` (`Stmt.new()`, a `! State` binding), calls a parameter whose fn type has `State` in its row, or holds a `with` of a handler whose clause row has `State` (`with kh()` where `kh() -> Handler[K ! State]`). Without it the fn is `E0552 UndeclaredModuleState`, with a `note:` for each binding and the call it goes through, and a fix that `blink fix` applies. A trait method with a default body must write it too, in any trait, pub or private, open or `final`: `trait Good { fn count(self) -> Int ! State { hits } }`. The compiler never infers a trait method's row, so a default body that touches module state with no `State` in the row is `E0552` once, at the trait method name. In a `! _` method, write `! State, _`. This `E0552` gives `help:` only, no `fix:`, and `blink fix` does not apply it: write the row the help shows, or remove the access, or remove the default body and write the method in each impl. An impl that keeps the default gets no check and no `E0904`. A fn value passed to `async.spawn` whose row has `State`, closure literal or named fn, is `E0651 SpawnTouchesModuleState` (§4.16.6): pass the data in, return it from the task, or use a `Channel`.
- **`mut` goes before a name, not before a pattern.** `let mut (x, y) = pair` and `for mut (k, v) in pairs` are `E0613 MutOnPattern`; write `let (mut x, mut y) = pair`. `blink fix` makes this edit.
- **The alternatives of an OR-pattern must bind the same names, with the same types and the same `mut`** (`E0005 InconsistentPatternBindings`). `Click(mut x, y) | Touch(x, y)` is an error; write `mut x` in both.
- **`for x in <non-iterable>` is `E0302`.**
- **A value in a string interpolation, `sb.write(x)`, `io.print`/`io.println`/`io.eprint`/`io.eprintln`/`io.log`, or a `[T: Display]` parameter must implement `Display`** (`E0523` at each; other failed bounds are `E0306`). `Option`, `Result`, `List`, `Map` and `Set` have no `Display`: match on `io.read_line()` before you print it. `io.print_raw` and `io.eprint_raw` take `Str`.
- **`==`, `!=`, `assert_eq` and `assert_ne` need `Eq`** (`[T: Eq]` on a type parameter, else `E0306` in the body), also through `Option`, `Result`, containers and enum payloads (`E0306`, with the `@derive(Eq)` fix). `x.into()`, `x.try_into()`, `T.from(x)` and `T.try_from(x)` need a matching `From`/`TryFrom` impl (`E0312` when neither side holds a type parameter). `x.try_into()` is the mirror of `T.try_from(x)`, as `x.into()` is of `T.from(x)`; a program never writes an impl of `Into` or `TryInto`. `Int` widens to `Float` through `From[Int]`.
- **A conversion, an operator or `==` in a generic body is checked once, at the definition (§3.6).** A bound proves it, or an impl that holds for every type. `a == b` with `a: T` needs `[T: Eq]`, `a < b` needs `[T: Ord]` and `a + b` needs `[T: Add]`, else `E0306` once for each binder and trait. The same holds when `T` is inside the operand: `xs == ys` with `xs: List[T]` needs `[T: Eq]`, and `a < b` with `a: Rk[T]` for `@derive(Eq, Ord) type Rk[T]` needs `[T: Ord]`. A range `lo..hi` with `lo: T` needs `[T: Ord]`. A derived method named on such a type is the same: `b.debug()` with `b: Box[T]` needs `[T: Debug]`, and `b.hash()`, `b.to_json()` and `Box.from_json(j)` need `[T: Hash]`, `[T: Serialize]` and `[T: Deserialize]`, else `E0306` (the member is looked up on `Box[T]`, so it is not `E0505`). `fn f[T](a: T) -> Int { Int.from(a) }` is `E0306` in the body, with the help "write `[T: Into[Int]]`", whether or not code calls `f`. `fn f2[T: Into[Int]](a: T) -> Int { Int.from(a) }` is valid, and `f2("x")` is `E0306` at the call. `Int.try_from(a)` needs `[T: TryInto[Int]]`. The help adds to the bounds `T` has (`[T: Debug + Into[Int]]`); in an impl it writes `impl[T: Into[Int]]`. A conversion into a type parameter needs a `From` bound on that parameter. `fn h[T](a: Int) -> T { a.into() }` is error E0306 at the definition, with no caller needed. Help: write `[T: From[Int]]`; for `a.try_into()`, `[T: TryFrom[Int]]`; in an impl body, `impl[T: From[Int]]`. When the source or the target of a conversion holds a type parameter, a failed conversion is E0306. When neither does, it is E0312. When no bound can fix it (`xs.into()` from `List[Int]` into `List[T]`), E0306 says `note: no bound fixes this; a bound on a type parameter does not give this impl`. Convert each element: `xs.map(fn(x: Int) -> T { x.into() })` with `[T: From[Int]]`. A source that holds `T` inside, such as `Str.from(xs)` with `xs: List[T]`, names the impl it needs and gives the same note. A member on `T` comes from its bounds only: `T.from(a)` with `a: T` is `E0505` with the help "use `a`", and `T.from(x)` with `x: Int` gets the help `[T: From[Int]]`. An associated type of a type parameter, such as `S.Out` with `S: Has`, has no bounds, and no syntax writes one: `Int.from(s.get())` is `E0306` in the body, `s.get().into()` is `E0505` (a member comes from bounds), and a `Set` element or `Map` key that holds `S.Out` is `E1400`, even when every impl binds `Out` to `Int`. Convert or key by it in the impl, where its type is known. In a trait default body, a conversion on `Self` (`Str.from(self)`, or `Str.from([self])`) is `E0305` unless a supertrait clause gives it: `trait Tr: Into[Str]` licenses `Str.from(self)`.
- **In a generic impl body, a `where` item proves a trait call on a type with a concrete head (§3.6 *A Bound Fixes the Types of a Call*).** Take `impl[T] Sh for H[T] where Cfg[T]: Get[T]`. The head form `Cfg.load(x)` finds the `where` item. So do the receiver form `let s: T = self.c.get()` and the qualified form `let t: T = Get.get(self.c)`.
- **A `where` item, a bound and a global impl are candidates of the same rank for a trait call (§3.6 *A Bound Fixes the Types of a Call*).** First, the arguments keep the candidates that fit. One that fits fixes the open type arguments: with `where Cfg[T]: Load[T]`, `let c = Cfg.load(self.v)` is `Cfg[T]`. A `where` item and an impl that give the same types are one candidate. A `where` item with no type parameter, such as `where Cfg[Int]: Get[Str]`, is no candidate. Two impls of one trait for one type are two candidates. When the arguments fit no `where` item, or none of two or more candidates, the call is `E0306`, with a note for each candidate. In `T.from(1)` with `[T: From[U8] + From[U16]]`, the literal is `Int` (§3.2), and it fits neither. `T.from(b)` with `b: U8` uses `From[U8]`. Then the expected type of the call removes candidates: `let n: Int = Foo { n: 1 }.conv()` picks `Conv[Int]`. Two or more left that give different types are `E0301` at the call, with a note for each and a help. A later use never picks. A later line that needs another type than the candidate fixed is `E0300` at that line, and its note names the call and the candidate. When the expected type removes every candidate, the call is `E0300` at the call, not at the `let`. With `[T: Conv[Int]]`, `let s: Str = a.conv()` says "expected Str, got Int". A label marks `Str`, and the note says "the bound `T: Conv[Int]` at line N gives Int". One help says "change the annotation to `Int`", and one says to write `T: Conv[Str]`. With two candidates, the message is "expected W, and no candidate gives W". A name that two different traits declare stays `E0522`. A bare generic qualifier follows the same rule: `let i: Box[Str] = Box.from([[1, 2], [3]])` with two matching `From` impls is `E0300` at the call.
- **`const X = some_fn()` is `E0533`.** A const takes a constant expression.

### Sized Integer Type Methods

Conversion methods available on `I8`, `I16`, `I32`, `U8`, `U16`, `U32`, `U64`, and `Int`:

| Method | Returns | Purpose |
|--------|---------|---------|
| `.to_i8()` | I8 | Cast to 8-bit signed (wrapping) |
| `.to_i16()` | I16 | Cast to 16-bit signed (wrapping) |
| `.to_i32()` | I32 | Cast to 32-bit signed (wrapping) |
| `.to_u8()` | U8 | Cast to 8-bit unsigned (wrapping) |
| `.to_u16()` | U16 | Cast to 16-bit unsigned (wrapping) |
| `.to_u32()` | U32 | Cast to 32-bit unsigned (wrapping) |
| `.to_u64()` | U64 | Cast to 64-bit unsigned (wrapping) |
| `.to_int()` | Int | Widen to 64-bit signed `Int` |

Arithmetic on sized ints (`+`, `-`, `*`, `/`, `%`, unary `-`) **traps on
overflow**, division by zero, and signed `INT_MIN / -1`. Use the
explicit modular escape hatches when you want wrap-around (there is no `wrapping_div`, `wrapping_rem` or `wrapping_neg`):

| Method | Returns | Purpose |
|--------|---------|---------|
| `.wrapping_add(rhs)` | self type | Modular addition |
| `.wrapping_sub(rhs)` | self type | Modular subtraction |
| `.wrapping_mul(rhs)` | self type | Modular multiplication |

Value methods on the sized ints and `Int`:

| Method | Returns | Purpose |
|--------|---------|---------|
| `.min(y)` / `.max(y)` | self type | Smaller / larger; `y` must have the receiver's type; a tie returns `self` |
| `.abs()` | `Int` | `Int` only; panics on the minimum, which has no positive `Int` |

`Type.from(x)` and `Type.try_from(x)` cover the widening / narrowing
conversion matrix between sized ints — see the `From` / `TryFrom`
traits in `std.traits`.

No implicit promotion between sized types and `Int`. Always use `.to_int()` to widen.

`Int`, the sized ints, `Char` and `Str` have `.eq(other) -> Bool` and `.cmp(other) -> Ordering`. `Bool` has `.eq(other)`.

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

## Operators

| Op | Types | Notes |
|----|-------|-------|
| `+` `-` `*` `/` `%` | Int, Float | Arithmetic (NO `+` on Str, E0521). A `Bool` operand is rejected (`E0300`) — Blink has no truthiness, so count with `if c { 1 } else { 0 }`. |
| `==` `!=` `<` `>` `<=` `>=` | Int, Float, Str, `Instant`/`Duration`, `Bytes`, and any struct/enum with `@derive(Eq)` (for `==`/`!=`) or `@derive(Ord)` (for ordering) | Comparison. Operands are type-checked (`E0300` on mismatched/unordered types); struct/enum comparisons desugar to derived `eq`/`cmp`. |
| `&&` `\|\|` `!` | Bool | Logical |
| `..` `..=` | Int, sized ints, any `Ord` type | Range, `Range[T]`. Binds looser than `+ - * / % << >> & ^ \|` and tighter than comparison, equality, `??`, `\|>`, `&&`, `\|\|`: `0..n + 1` is `0..(n + 1)`, `opt ?? 0..n` is `opt ?? (0..n)`, `0..(lim ?? 5)` needs parentheses. No chain (`a..b..c` is `E1141 ChainedRange`) and no open-ended form (`0..`, `..b` are `UnexpectedToken` with help; there is no slice syntax: use `xs.slice(a, b)` or `s.byte_slice(a, b)`). `0..<n` and `0...n` are `UnexpectedToken` with help. A bare range next to `==` or `<` is legal and groups by the row: `r == 0..3` is `r == (0..3)`, and `x == 0..3` with `x: Int` is a `TypeError`: write `x >= 0 && x < 3`. Bounds run once, start first, when the range is made. `a..b` with `a >= b` is empty (zero loop turns); `lo..=hi` with `hi` at the type max ends after `hi`, with no overflow. `blink fmt` prints `0..(n \| 1)` and `r == (0..3)` with parentheses and `0..n + 1` without |
| `?` | Result[T,E] | Propagate error — enclosing fn must return Result |
| `??` | Option[T] | Unwrap or default |
| `\|>` | Any | Pipe: `x \|> f()` = `f(x)` |
| `+=` `-=` `*=` `/=` | Int, Float | Compound assignment (mut only). NO `+=` on Str (E0521) |
| `&` `\|` `^` `~` | Int, sized ints | Bitwise AND / OR / XOR / NOT. Shifts and each of `&` `^` `\|` are separate groups: mixing two groups, or a group with `+ - * / %`, needs parentheses (`(d << 24) \| (d << 16)`, error E1127 otherwise). All bind tighter than comparison: `flags & 0x0F == 0` is `(flags & 0x0F) == 0` |
| `<<` `>>` | Int, sized ints | Shift (amount is `U32`; arithmetic on signed, logical on unsigned). Out-of-range literal shifts caught at compile time; non-literal amounts get a runtime bounds check. |

## Builtin Functions

| Function | Returns | Purpose |
|----------|---------|---------|
| ~~`read_file(path)`~~ | — | **Removed** — use `fs.read(path)` (effect `FS.Read`), which returns `Result[Str, FsError]`; a bare call is E0504 |
| ~~`write_file(path, content)`~~ | — | **Removed** — use `fs.write(path, content)` (effect `FS.Write`); a bare call is E0504 |
| ~~`list_dir(path)`~~ | — | **Removed** — use `fs.list_dir(path)` (effect `FS.Read`); a bare call is E0504 |
| ~~`fs_remove(path)`~~ | — | **Removed** — use `fs.delete(path)` (effect `FS.Delete`); a bare call is E0504 |
| ~~`file_exists(path)`~~, ~~`is_dir(path)`~~, ~~`file_mtime(path)`~~ | — | **Removed** — use `fs.stat(path)` (effect `FS.Read`), which returns `Result[FileInfo, FsError]`; a bare call is E0504 |
| `path_join(a, b)` | Str | Join path components — **moved to `std.path`**, use `import std.path` |
| `path_dirname(path)` | Str | Directory part of path — **moved to `std.path`** |
| `path_basename(path)` | Str | Filename part of path — **moved to `std.path`** |
| ~~`get_env(name)`~~ | — | **Removed in v0.35** — use `env.var(name)` |
| ~~`shell_exec(cmd)`~~ | — | **Removed** — use `process.run("sh", ["-c", cmd])` (effect `Process.Spawn`); a bare call is E0504 |
| ~~`process_run(cmd, args)`~~ | — | **Removed** — use `process.run(cmd, args)` (effect `Process.Spawn`); a bare call is E0504 |
| ~~`process_run_with_stdin(cmd, args, input)`~~ | — | **Removed** — use `process.run(cmd, args, stdin: Some(input))`; a bare call is E0504 |
| ~~`process_exec(cmd, args)`~~ | — | **Removed** — use `process.exec(cmd, args)` (effects `Process.Spawn`, `Env.Exit`); a bare call is E0504 |
| ~~`process_spawn(cmd, args)`~~ | — | **Removed** — use `process.spawn(cmd, args)`, which returns `Result[Child, ProcessError]`; a bare call is E0504 |
| ~~`process_pid_wait(pid)`~~ | — | **Removed** — use `process.wait(child)`; a bare call is E0504 |
| ~~`process_pid_kill(pid, sig)`~~, ~~`process_pid_send_signal(pid, sig)`~~ | — | **Removed** — use `process.signal(child, sig)` (effect `Process.Signal`); a bare call is E0504 |
| ~~`exit(code)`~~ | — | **Removed** — use `env.exit(code)` (effect `Env.Exit`); a bare `exit(code)` is E0504 |
| `panic(msg)` | Never | Abort with `msg`; never returns. An uncaught panic exits with code 101 |
| `todo()` | Never | Mark unfinished code; panics; warns `W0703` |
| `unreachable()` | Never | Mark code that must not run; panics |
| ~~`arg_count()`~~, ~~`get_arg(idx)`~~ | — | **Removed** — use `env.args()` (effect `Env.Read`), which returns `List[Str]`; a bare call is E0504 |
| ~~`time_ms()`~~ | — | **Removed** — use `time.monotonic()` (effect `Time.Read`), which returns a `Monotonic`; `b.since(a).to_ms()` gives the milliseconds between two readings, and `time.read().to_unix_ms()` a timestamp; a bare call is E0504 |
| ~~`getpid()`~~ | — | **Removed** — use `env.pid()` (effect `Env.Read`); a bare call is E0504 |
| `str_from_code_point(n)` | Str | Convert char code to 1-char string (was `str_from_char_code`) |
| ~~`unix_socket_listen(path)`~~, ~~`unix_socket_connect(path)`~~, ~~`unix_socket_accept(fd)`~~, ~~`unix_socket_accept_timeout(fd, ms)`~~, ~~`socket_read_line(fd)`~~, ~~`socket_write(fd, data)`~~, ~~`unix_socket_close(fd)`~~ | — | **Removed** — use `std.net`: `unix_listen(path)` (effect `Net.Listen`) and `unix_connect(path)` (effect `Net.Connect`) return a `Result`, and `listener.accept()`, `listener.accept_timeout(wait)`, `read_line()`, `write(x)` and `close()` are methods of `UnixListener`, `UnixConn` and `UnixStream` (§4.4.6); a bare call is E0504 |

TCP sockets live in `std.net`: `import std.net` (see Standard Library). `tcp_connect(host, port)` returns `Result[TcpStream, NetError]` and needs `Net.Connect`; `tcp_listen(host, port)` returns `Result[TcpListener, NetError]`, and `listener.accept()` returns `Result[TcpConn, NetError]`, both with `Net.Listen`. `host` picks the interface to listen on: `"127.0.0.1"` takes loopback connections only, and `"0.0.0.0"` takes them on every interface; a host that does not resolve, and an empty host, give `NetError.DnsFailure`, and a port outside 0 to 65535 gives `BindError`. `TcpStream` and `TcpConn` have `read(n)`, `read_all()`, `read_bytes(n)`, `write(x)`, `write_bytes(b)`, `set_timeout(ms)` and `close()`; each `TcpStream` method needs `Net.Connect` and each `TcpConn` method needs `Net.Listen`. A socket is a value, not an fd: no method gives out its fd, and no function takes a socket as an `Int`.

## Namespace Methods

```blink
// IO (effect: IO)
io.println("text")              // print + newline to stdout
io.print("text")                // print without newline
io.eprintln("error")            // print to stderr + newline (effect IO.Eprint; `! IO` grants it)
io.eprint("error")              // print to stderr, no newline (IO.Eprint)
io.log("debug info")            // stderr with [LOG] prefix
io.read_line()                  // -> Option[Str]: next stdin line without \n or \r\n; Some("") blank, None at end
io.read_all()                   // -> Str: the rest of stdin
io.read_bytes(n)                // -> Bytes: exactly n bytes, fewer only at end of input; n <= 0 panics
io.print_raw("text")            // stdout, no newline, flushed (IO.Print op: handler-dispatched)
io.print_raw_bytes(b)           // every byte of b to stdout, flushed (IO.Print op)
io.eprint_raw("error")          // stderr, no newline, flushed (IO.Eprint op: rowed, handler-dispatched)

// Filesystem (effect: FS) — the signed surface returns Result[T, FsError];
// `import std.fs` to name FsError/FsOp in a caller that handles the error.
fs.read(path)                   // -> Result[Str, FsError]
fs.write(path, content)         // -> Result[(), FsError]
fs.delete(path)                 // -> Result[(), FsError] (delete file, backed by unlink(2))
fs.list_dir(dir)                // -> Result[List[Str], FsError] (filenames)
fs.stat(path)                   // -> Result[FileInfo, FsError] (follows symlinks; FileInfo { kind: FileKind (File|Dir|Other), size: Int, mtime: Instant }; effect: FS.Read)
// FsError { op: FsOp, path: Str, errno: Errno } — the error the fs.* surface returns.
"{err}"                         // Display renders `op path: message`, e.g. `read /etc/app.toml: No such file or directory`
err.not_found()                 // -> Bool: true only when the failure was ENOENT (file not there)
// `fs.errno()` does not exist: read the code from the Err, as `e.errno.code`. `io.debug` does not exist either. Both are E0505.

// Environment (effect: Env)
env.args()                      // -> List[Str] (all CLI args)
env.var(name)                   // -> Option[Str] (read env var, effect: Env.Read)
env.vars()                      // -> Map[Str, Str] (every env var, effect: Env.Read)
env.cwd()                       // -> Str (current working directory, effect: Env.Read)
env.pid()                       // -> Int (operating-system process ID, effect: Env.Read)
env.set_var(name, value)        // set env var (effect: Env.Write)
env.remove_var(name)            // remove env var (effect: Env.Write)
env.exit(code)                  // terminate process (effect: Env.Exit)
// A `handler Env` clause takes an op's own name and header: fn var(name: Str) -> Option[Str], fn exit(code: Int) -> Never, ...

// Time
time.read()                     // -> Instant (wall clock, effect: Time.Read)
time.monotonic()                // -> Monotonic (a clock that never goes back, effect: Time.Read)
i.elapsed()                     // -> Duration since the Instant i (effect: Time.Read; reads the installed Time handler)
time.sleep(duration)            // sleep for Duration (effect: Time.Sleep)

// Rand (effect: Rand). The default handler is a CSPRNG seeded from the OS
rand.int(1..=6)                 // -> Int: uniform in the range; an empty range (5..5) panics
rand.int(0..n)                  // for now write a literal start and a literal or name end:
                                // `rand.int(lo..hi)` and `rand.int(0..xs.len())` fail; bind `let n = xs.len()` first
rand.float()                    // -> Float: uniform in [0.0, 1.0)
rand.bytes(32)                  // -> Bytes of length n; n < 0 panics
// rand.int(0, 10) and rand.int(10) do not compile; the fix is rand.int(0..10)
// rand.shuffle(xs) is E0505: shuffle and choice are functions in std.random
import std.random.{shuffle, choice}
shuffle(xs)                     // -> List[T]: a new list; xs does not change
choice(xs)                      // -> Option[T]: None for an empty list

// Async (effect: Async)
async.scope { ... }             // synchronous scope for spawned tasks
async.spawn(fn() { ... })       // spawn task, returns Handle; see "Async Tasks and async.spawn"

// Channel[T]
let ch = channel.new[Int](buffer: 8)  // bounded queue; the buffer size is required
ch.send(v)                      // blocks while full; panics if ch is closed
ch.recv()                       // -> Option[T]: Some(next value), None once closed AND drained
ch.close()                      // a second close does nothing
for v in ch { ... }             // one recv() per turn; ends on the first None
let v = ch.recv() ?? 0          // handle the closed case; .unwrap() panics on it

// Database (effect: DB) — `import std.db` gives the DB interface and no driver
// The SQLite driver is the package blinklang/sqlite: run `blink add blinklang/sqlite --git https://github.com/blinklang/sqlite.git`
// blink.toml  [dependencies]  blinklang/sqlite = { git = "https://github.com/blinklang/sqlite.git" }  (the line that command writes)
import blinklang.sqlite
// The enclosing fn must return a Result whose error takes DBError (`import std.db_error.{DBError}`)
with sqlite.connect(path)? {    // returns Result[sqlite.Connection, DBError]; `?` unwraps it. Installs the DB handler for the scope
    // all db.* operations use this connection within scope
}
// db.connect, db_connect, sqlite_connect, sqlite_handler, std.db_sqlite and std.db_stmt are gone:
// each is an error whose help names the package
// The Context of sqlite.Connection is
// Handler[DB ! (FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand, State)]: its bindings
// touch the file, read the clock, sleep on a busy lock and draw Rand for a temp file name, and its
// prepare makes each token with Stmt.new(). The `with` charges that row to the fn around it; a
// leaf the fn does not declare is E0500 at the `with`. A pub fn that holds the `with` writes it:
// pub fn setup(p: Str) -> Result[(), DBError] ! FS, Time, Rand, State

// Queries use Template[DB] for injection safety
// String interpolation auto-parameterizes:
let name = "Alice"
db.query("SELECT * FROM users WHERE name = {name}")?
// Compiles to: SELECT * FROM users WHERE name = ?  [params: "Alice"]
// Use Raw() to opt out: db.query("SELECT * FROM {Raw(table_name)}")?

// Queries (effect: DB.Read) — return Result[T, DBError]
db.query(tpl)                   // -> Result[List[Row], DBError] (all rows)
db.query_one(tpl)               // -> Result[Option[Row], DBError] (first row or None)

// Mutations (effect: DB.Write)
db.exec(tpl)                    // -> Result[(), DBError] (DDL/DML, no return)
db.execute(tpl)                 // -> Result[Int, DBError] (returns last insert rowid)

// Row type (named column access)
row.get("col")                  // -> Option[Str] (by column name)
row.get_int("col")              // -> Option[Int] (typed access)
row.get_str("col")              // -> Option[Str] (explicit string)
row.get_at(idx)                 // -> Option[Str] (positional fallback)
row.column_names()              // -> List[Str]

// Prepared statements (low-level, for batch operations). Each Stmt method performs a DB op the handler runs.
db.prepare(tpl)                 // -> Result[Stmt, DBError] (DB.Read; Closeable — use with...as)
stmt.bind_int(idx, val)         // bind integer parameter (DB.Read)
stmt.bind_text(idx, val)        // bind string parameter (DB.Read)
stmt.step()                     // -> Result[Int, DBError] (DB.Write; for reads use db.query / db.query_one)
stmt.column_int(idx)            // -> Int (DB.Read)
stmt.column_text(idx)           // -> Str (DB.Read)
stmt.reset()                    // reset for re-use (DB.Read)
stmt.finalize()                 // free statement (DB.Read); a second finalize does nothing
// The connection's `with` finalizes every open Stmt when it exits: at the end of the block, by ?,
// return or break, and on a panic that a catch frame catches (assert_panics, a for_each case).
// An uncaught panic skips exit(): the process ends. A Stmt that finalize freed is not finalized again.
// How a driver does it (§4.7.2): connect makes the map and the flag, so every with of one
// Connection shares them, and exit sweeps the map, then closes once:
//   pub type Connection { handle: Sqlite3, stmts: Map[Stmt, Entry], closed: List[Bool] }
//   fn exit(self, ok: Bool) {
//       let mut stmts = self.stmts          // Map is a shared cell: the map the handler writes; never clone()
//       for (s, e) in stmts.entries() {
//           match e { Open(raw) => { sqlite_finalize(raw); stmts.insert(s, Entry.Finalized) }, Finalized => {} }
//       }
//       if self.closed.is_empty() { sqlite_close(self.handle); let mut closed = self.closed; closed.push(true) }
//   }
// A second `with c` (W0611) finalizes and closes nothing again; its prepare and step get
// Err(ConnectionError("connection is closed")).
// A Stmt used under a handler that did not make it: Err(ExecError("statement belongs to another connection")).
// A mock DB handler that omits a Stmt op forwards it to the outer handler and gets that Err (§4.4.10).
Stmt.new()                      // -> Stmt ! State: a new token, == only to its copies; Eq, Hash, Debug "Stmt(fresh)"
// A mock that makes its tokens before the handler keeps State out of its clause row:
//   fn mock_db() -> Handler[DB] ! State {
//       let s1 = Stmt.new()
//       handler DB { fn prepare(_sql: Template[DB]) -> Result[Stmt, DBError] { Ok(s1) } ... }
//   }
// A clause that calls Stmt.new() puts State in the clause row (§4.7.1):
//   fn fresh_db() -> Handler[DB ! State] {
//       handler DB { fn prepare(_sql: Template[DB]) -> Result[Stmt, DBError] { Ok(Stmt.new()) } ... }
//   }
// Each DB op a mock omits also goes in the clause row: omit step, and the type is Handler[DB ! DB.Write].
// Write `! State` on each fn that calls Stmt.new(), also a private one: the compiler does not
// add State for you yet.
// Not built yet: a Stmt field in a @derive(Debug) type.

// Transactions (effect: DB.Write) — via BlockHandler
with db.transaction() {         // scoped: auto-commit on success, auto-rollback on error
    db.exec("INSERT ...")?
}
db.begin()                      // -> Result[(), DBError] (manual)
db.commit()                     // -> Result[(), DBError]
db.rollback()                   // -> Result[(), DBError]

// DBError enum variants: QueryError, ExecError, ConnectionError, NotFound

// Net (effect: Net.Listen for listen, Net.Connect for connect)
net.listen(host, port)          // -> Int (listen fd); binds `host`; a negative Int on failure (-2: host does not resolve)
// The handle gives out no other fd. Sockets are std.net values:
import std.net.{tcp_connect, tcp_listen}
tcp_connect(host, port)         // -> Result[TcpStream, NetError] (Net.Connect)
tcp_listen(host, port)          // -> Result[TcpListener, NetError] (Net.Listen); host "127.0.0.1" = loopback only, "0.0.0.0" = all interfaces
listener.accept()               // -> Result[TcpConn, NetError] (Net.Listen)
stream.read(max_bytes)          // -> Str; also read_all, read_bytes, write, write_bytes, close, set_timeout
// net.connect, net.read, net.write, net.accept, net.close and the other raw fd calls are E0505
```

`rand.float()` is in `[0.0, 1.0)`, but `lo + rand.float() * (hi - lo)` can round up to `hi`. For a
value in `[lo, hi)`, draw again while the result is `hi`. This needs a finite `hi - lo`; a wider
span, such as `-Float.MAX` to `Float.MAX`, gives `inf` or NaN:

```blink
fn uniform(lo: Float, hi: Float) -> Float ! Rand {
    let mut x = lo + rand.float() * (hi - lo)
    while x == hi { x = lo + rand.float() * (hi - lo) }
    x
}
```

For a fixed stream in a test, install a handler: `handler Rand { fn int(lo: Int, hi: Int) -> Int { lo } ... }`
implements the operations `int(lo, hi)` (closed range), `float()` and `bytes(n)`. `rand.int`
checks each result of a handler and panics with `Rand handler contract violated` on a value out of range.

## Async Tasks and async.spawn

`async.spawn(f)` starts `f` as a task and returns a `Handle`; `h.await` gives its result.
`async.scope { ... }` waits for every task spawned in it before it ends.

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

## String Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `.len()` | Int | Length in codepoints (O(1)) |
| `.is_empty()` | Bool | Check if empty |
| `.contains(s)` | Bool | Substring check |
| `.starts_with(s)` | Bool | Prefix check |
| `.ends_with(s)` | Bool | Suffix check |
| `.index_of(s)` | Option[Int] | Codepoint index of first match |
| `.concat(s)` | Str | Concatenate |
| `.substring(start, end)` | Str | Codepoint range `[start, end)`; clamps |
| `.split(sep)` | List[Str] | Split by separator |
| `.lines()` | List[Str] | Split at `\n` and `\r\n`; no empty last item |
| `.trim()` | Str | Strip leading and trailing whitespace |
| `.trim_right()` | Str | Strip trailing whitespace |
| `.trim_left()` | Str | Strip leading whitespace |
| `.to_upper()` | Str | Uppercase |
| `.to_lower()` | Str | Lowercase |
| `.replace(old, new)` | Str | Replace all occurrences |
| `.to_int()` | Int | Leading digits as an integer (lax) |
| `.parse_int()` | Result[Int, ConversionError] | Optional `+` or `-`, then digits; `"+007"` is `Ok(7)`; `Err` on any other text (whitespace too: call `.trim()` first) or overflow |
| `.parse_float()` | Result[Float, ConversionError] | `[+-]? DIGITS ('.' DIGITS)? ([eE] [+-]? DIGITS)?`, or a sign and `nan`, `inf` or `infinity` in any ASCII case; correctly rounded; `.5`, `1.` and a value that overflows (`1e999`) are `Err`; the `Err` message names whitespace, an unexpected character, missing digits or out of range |
| `.char_at(idx)` | Option[Char] | Char at codepoint index, `None` if out of range |
| `.byte_len()` | Int | Length in bytes (O(1)) |
| `.byte_at(idx)` | U8 | Raw byte at byte offset; panics when out of bounds |
| `.byte_slice(start, end)` | Str | Byte range `[start, end)`; clamps; panics inside a codepoint |
| `.byte_index_of(s, from)` | Option[Int] | Byte offset of first match at or after `from` |
| `.eq(other)` / `.cmp(other)` | Bool / Ordering | Equality and byte order |
| `.into_iter()` | Iterator[Char] | Lazy iterator over the chars |

## Char Methods

`Char` is a Unicode scalar value. Literal: `'a'`, `'\n'`, `'\t'`, `'\\'`, `'\''`.

| Method | Returns | Purpose |
|--------|---------|---------|
| `.to_int()` | Int | Unicode code point as integer |
| `.to_str()` | Str | Single-character string |
| `.eq(other)` / `.cmp(other)` | Bool / Ordering | Equality and order by code point |

**Construction:**
```blink
let c: Char = 'a'
let result = Char.from_code_point(65)   // -> Result[Char, ConversionError]
let result2 = Char.try_from(65)         // -> Result[Char, ConversionError] (TryFrom[Int] trait impl)
let s = str_from_code_point(65)         // -> Str ("A"), from std.str
```

## List[T] Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `[]` | List[T] | Create an empty list; T comes from the annotation or a later use |
| `List.with_capacity(n)` | List[T] | Create an empty list with room for at least n elements; T as for `[]`, or write `List.with_capacity[T](n)`. n <= 0 is the same as `[]` |
| `.len()` | Int | Length |
| `.capacity()` | Int | Elements the list holds before it grows; always >= `.len()` |
| `.is_empty()` | Bool | Check if empty |
| `.push(item)` | () | Append (mutates) |
| `.pop()` | Option[T] | Remove last |
| `.get(idx)` | Option[T] | Element at index (None if OOB) |
| `.last()` | Option[T] | Last element (None if empty) |
| `.index_of(v)` | Option[Int] | Index of first element `== v`; needs `T: Eq` |
| `.set(idx, val)` | () | Set element (mutates) |
| `.insert(idx, val)` | () | Insert at idx, shift the rest right (mutates); idx == len appends, idx outside 0..=len panics |
| `.remove(idx)` | T | Remove and return the element at idx, shift the rest left (mutates); idx outside 0..len panics |
| `.contains(elem)` | Bool | Membership check by `==`; needs `T: Eq` |
| `.append(other)` | List[T] | Concatenate, returns a new list. Two lists join with this, not `[..a, ..b]` (`W0709 BareSpreadConcat`) |
| `.slice(start, end)` | List[T] | Sub-list |
| `.join(sep)` | Str | Join as string (List[Str]) |
| `.map(fn(T)->U)` | List[U] | Transform each |
| `.filter(fn(T)->Bool)` | List[T] | Keep matching |
| `.fold(init, fn(A,T)->A)` | A | Reduce |
| `.find(fn(T)->Bool)` | Option[T] | First match |
| `.any(fn(T)->Bool)` | Bool | Any match? |
| `.all(fn(T)->Bool)` | Bool | All match? |
| `.count()` | Int | Count elements |
| `.for_each(fn(T)->())` | () | Apply to each element |
| `.chain(other)` | List[T] | Concatenate, returns a new list (eager) |
| `.flat_map(fn(T)->List[U])` | List[U] | Map then flatten (eager) |
| `.zip(other)` | List[(T,U)] | Pair elements (eager, list of tuples) |
| `.enumerate()` | List[(Int,T)] | Index each element (eager, list of tuples) |
| `.take(n)` | List[T] | First n (eager) |
| `.skip(n)` | List[T] | All but first n (eager) |
| `.sort()` | List[T] | Stable sorted copy; receiver unchanged; needs `T: Ord` |
| `.sort_by(fn(T,T)->Ordering)` | List[T] | Stable sorted copy; receiver unchanged |
| `.clear()` | () | Remove all elements (mutates); does not lower `.capacity()` |

Use `List.with_capacity(n)` only when the final size is known. `.capacity()` is for tests and diagnostics; do not branch on it.

## Iterator[T] (Lazy)

Blink has two iteration worlds. Collections (`List`, `Set`, `Map`, `Range`, `Str`) are **eager** — an adapter like `list.map(f)` runs now and returns a new collection. `Iterator[T]` is the **lazy** world — a single-pass recipe that touches no elements until a consuming method or a `for` loop pulls from it.

`.into_iter()` is the one door into the lazy world; `.collect()` is the one door back to a `List`. There is no implicit conversion in either direction, so the boundary is always visible in source. `.collect()` is an iterator method only — a collection is already collected, so `list.collect()` is a compile error (`E0505`).

```blink
let first_two = names
    .into_iter()                       // cross into the lazy world
    .filter(fn(n) { n.len() > 3 })
    .take(2)
    .collect()                         // cross back — first_two : List[Str]
```

| Method | Returns | Purpose |
|--------|---------|---------|
| `.map(fn(T)->U)` | Iterator[U] | Transform each (lazy) |
| `.filter(fn(T)->Bool)` | Iterator[T] | Keep matching (lazy) |
| `.flat_map(fn(T)->Iterator[U])` | Iterator[U] | Map then flatten (lazy) |
| `.take(n)` | Iterator[T] | First n (lazy) |
| `.skip(n)` | Iterator[T] | Skip first n (lazy) |
| `.zip(other)` | Iterator[(T,U)] | Pair with another iterator (lazy) |
| `.enumerate()` | Iterator[(Int,T)] | Index each element (lazy) |
| `.chain(other)` | Iterator[T] | Concatenate iterators (lazy) |
| `.collect()` | List[T] | Drain into a List (door back) |
| `.fold(init, fn(A,T)->A)` | A | Reduce (drains) |
| `.count()` | Int | Count elements (drains) |
| `.any(fn(T)->Bool)` | Bool | Any match? (drains) |
| `.all(fn(T)->Bool)` | Bool | All match? (drains) |
| `.find(fn(T)->Bool)` | Option[T] | First match (drains) |
| `.for_each(fn(T))` | () | Apply to each (drains) |

`Iterator[T]` is a sealed, opaque built-in: it is not user-implementable, exactly as `Str` and `List` are closed. It is a restartable recipe, not a stateful cursor — collecting it twice recomputes from the source.

## Map[K, V] Methods

`K` may be `Str`, `Int`, `Bool`, `Char`, any sized-int (`I8`..`U64`), a tuple of hashable types, or a user `struct`/`enum` that implements `Hash` and `Eq`, by `@derive(Hash, Eq)` or by written `impl`s. `Float`/`F32`/`F64` keys and user types with no `Hash` impl are rejected with `E1400 MapKeyNotHashable`. Tuples auto-derive `Hash`/`Eq` structurally.

A type parameter used as a key needs a `Hash` bound: `fn count[K: Hash](xs: List[K]) -> Map[K, Int]`. A generic body is checked once, from its written bounds, so a key use of an unbounded `K` (`m.insert(k, v)`, `s.contains(k)`, a `Map[K, V]` or `Set[K]` annotation in the body) is `E1400` in the body, whether or not code calls it. The fix adds `K: Hash`; in an impl method, put the bound on the trait method and repeat it on the method.

| Method | Returns | Purpose |
|--------|---------|---------|
| `Map.new()` / `Map.new[K, V]()` | Map[K,V] | Create empty map (NOT `{}`). Index assignment `m[k] = v` is an error; use `insert` |
| `.insert(key, val)` | () | Insert/update (method form) |
| `.get(key)` | Option[V] | Safe lookup — pattern-match `Some(v)` / `None` |
| `.contains_key(key)` | Bool | Key exists? |
| `.contains(key)` | Bool | Key exists? (alias of `contains_key`) |
| `.remove(key)` | Option[V] | Remove key, returns the old value, or `None` if absent |
| `.len()` | Int | Entry count |
| `.keys()` | List[K] | All keys |
| `.values()` | List[V] | All values |
| `.entries()` | List[(K,V)] | All (key, value) pairs, in the order `for (k, v) in m` gives |
| `.clear()` | () | Remove all entries (mutates) |

## Set[T] Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `Set.new()` / `Set.new[T]()` | Set[T] | Create empty set |
| `.insert(elem)` | Bool | Add element to set |
| `.remove(elem)` | Bool | Remove element from set |
| `.contains(elem)` | Bool | Membership check |
| `.len()` | Int | Number of elements |
| `.is_empty()` | Bool | Check if empty |
| `.union(other)` | Set[T] | Union of two sets |

## Bytes Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `Bytes.new()` | Bytes | Create empty byte buffer |
| `Bytes.zeroed(n)` | Bytes | Create zero-filled buffer of length `n` |
| `Bytes.from_str(s)` | Bytes | Create from string |
| `.push(byte)` | () | Append byte (mutates) |
| `.get(idx)` | Option[Int] | Byte at index |
| `.set(idx, byte)` | () | Set byte (mutates) |
| `.len()` | Int | Length |
| `.is_empty()` | Bool | Check if empty |
| `.slice(start, end)` | Bytes | Sub-buffer |
| `.concat(other)` | Bytes | Concatenate |
| `.to_str()` | Result[Str, Str] | Convert to UTF-8 string; Err on bad UTF-8 or a NUL byte |
| `.to_hex()` | Str | Hex encoding |
| `.debug()` | Str | `"Bytes(" + b.to_hex() + ")"`, never cut |
| `.read_u16_be(offset)` | Result[Int, Str] | Read unsigned 16-bit big-endian at offset |
| `.read_u16_le(offset)` | Result[Int, Str] | Read unsigned 16-bit little-endian at offset |
| `.read_u32_be(offset)` | Result[Int, Str] | Read unsigned 32-bit big-endian at offset |
| `.read_u32_le(offset)` | Result[Int, Str] | Read unsigned 32-bit little-endian at offset |
| `.read_i32_be(offset)` | Result[Int, Str] | Read signed 32-bit big-endian at offset |
| `.read_i32_le(offset)` | Result[Int, Str] | Read signed 32-bit little-endian at offset |
| `.read_i64_be(offset)` | Result[Int, Str] | Read signed 64-bit big-endian at offset |
| `.read_i64_le(offset)` | Result[Int, Str] | Read signed 64-bit little-endian at offset |
| `.write_u16_be(val)` | () | Append unsigned 16-bit big-endian (grows buffer) |
| `.write_u16_le(val)` | () | Append unsigned 16-bit little-endian (grows buffer) |
| `.write_u32_be(val)` | () | Append unsigned 32-bit big-endian (grows buffer) |
| `.write_u32_le(val)` | () | Append unsigned 32-bit little-endian (grows buffer) |
| `.write_i32_be(val)` | () | Append signed 32-bit big-endian (grows buffer) |
| `.write_i32_le(val)` | () | Append signed 32-bit little-endian (grows buffer) |
| `.write_i64_be(val)` | () | Append signed 64-bit big-endian (grows buffer) |
| `.write_i64_le(val)` | () | Append signed 64-bit little-endian (grows buffer) |
| `.set_u16_be(off, v)` | Result[(), Str] | In-place write unsigned 16-bit big-endian at offset (no growth, bounds-checked) |
| `.set_u16_le(off, v)` | Result[(), Str] | In-place write unsigned 16-bit little-endian at offset |
| `.set_i16_be(off, v)` | Result[(), Str] | In-place write signed 16-bit big-endian at offset |
| `.set_i16_le(off, v)` | Result[(), Str] | In-place write signed 16-bit little-endian at offset |
| `.set_u32_be(off, v)` | Result[(), Str] | In-place write unsigned 32-bit big-endian at offset |
| `.set_u32_le(off, v)` | Result[(), Str] | In-place write unsigned 32-bit little-endian at offset |
| `.set_i32_be(off, v)` | Result[(), Str] | In-place write signed 32-bit big-endian at offset |
| `.set_i32_le(off, v)` | Result[(), Str] | In-place write signed 32-bit little-endian at offset |
| `.set_u64_be(off, v)` | Result[(), Str] | In-place write unsigned 64-bit big-endian at offset |
| `.set_u64_le(off, v)` | Result[(), Str] | In-place write unsigned 64-bit little-endian at offset |
| `.set_i64_be(off, v)` | Result[(), Str] | In-place write signed 64-bit big-endian at offset |
| `.set_i64_le(off, v)` | Result[(), Str] | In-place write signed 64-bit little-endian at offset |
| `.with_ptr(fn(p) { ... })` | T | Pin buffer and call closure with `Ptr[U8]` (FFI alias path; only inside an FFI region; no growth allowed inside) |

`Bytes.debug()` is `"Bytes(" + b.to_hex() + ")"`: `Bytes.from_str("hi").debug()` is `Bytes(6869)`, `Bytes.zeroed(2).debug()` is `Bytes(0000)`, empty bytes are `Bytes()`. The text is the same in `@derive(Debug)` fields, in the `debug()` of a `List`, `Option` or `Map`, in traces, and in the `unwrap` and `assert_eq` message of a `Bytes` value. `debug()` never cuts its output (a trace cuts at 200 characters). The text is not source: `Bytes(6869)` is not a call and does not rebuild the value.

A tuple's `debug()` is each element's debug text, joined by `", "` in parentheses: `(1, "a").debug()` is `(1, "a")`. The text is the same in `@derive(Debug)` fields, in the `debug()` of a `List`, `Option` or `Map`, and in the `assert_eq` message. A tuple that holds `()` has no `debug()`.

`JsonValue.debug()` is the derived variant form: `Object([("a", Int(1))])`, `Float(1.0)` against `Int(1)`, `Float(NaN)`, `Null`. `"{v}"` is the compact JSON text, the same bytes as `json.stringify(v)`, so a NaN or infinite `Float` is `null` there. `assert_eq` shows each side by `debug()`, so `Null` and `Float(NaN)` stay apart. `JsonError` has `Eq`, `Clone` and `Debug`.

`json.parse` accepts a value of depth 512 or less: each `[` or `{` adds 1, and a scalar is depth 0. Deeper input gives `Err(JsonError)` with `path: ""`, and the message names 512 and the line and column of the first `[` or `{` past it. It never crashes, however long the input. `json.decode[T]` parses first, so it gives the same `Err`. Code can build a deeper value: `json.stringify`, `json.pretty`, `"{v}"`, `v.debug()` and `==` return for it at any depth, but `json.parse` does not accept their text. This covers only these std operations. A recursive function of your own, or a derived impl on a recursive type of your own, still ends the process on a stack overflow (section 4.7.2).

## StringBuilder Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `StringBuilder.new()` | StringBuilder | Create empty builder |
| `StringBuilder.with_capacity(n)` | StringBuilder | Create with pre-allocated capacity |
| `.write(x)` | () | Append any `Display` value, rendered by its `fmt` |
| `.write_char(ch)` | () | Append one `Char` |
| `.to_str()` | Str | Build final string |
| `.len()` | Int | Current length |
| `.capacity()` | Int | Allocated capacity |
| `.clear()` | () | Reset to empty |
| `.is_empty()` | Bool | Check if empty |

## Float Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `.eq(other)` / `.cmp(other)` | Bool / Ordering | Total order, as `==` and `<` below |
| `.ieee_eq(other)` | Bool | IEEE 754 equality: `NaN.ieee_eq(NaN)` is `false`, `0.0.ieee_eq(-0.0)` is `true` |
| `.is_nan()` | Bool | NaN check (needs `import std.float`) |
| `.is_finite()` | Bool | `true` unless the value is a NaN or an infinity; built-in, no import (`F32` too) |
| `.is_infinite()` | Bool | `true` for `inf` and `-inf` only; a NaN is neither finite nor infinite |
| `.truncate()` | Int | Drop the fraction |
| `.to_int_checked()` | Result | Float to Int; fails out of range |
| `.to_f32_checked()` | Result[F32, ConversionError] | Nearest `F32` (ties to even); `Err` only for a finite value too large for `F32`; NaN and infinities convert. Same as `F32.try_from(f)`. `x.to_float()` on an `F32` widens exactly |
| `.to_bits()` | U64 | IEEE 754 bit pattern (`F32`: `U32`); not a conversion |
| `Float.from_bits(b)` | Float | Value with bit pattern `b: U64` (`F32.from_bits(U32)`); every pattern is valid, NaN payloads are kept |
| `.is_sign_negative()` | Bool | The sign bit: `true` for `-0.0` and for a NaN with the sign bit set |
| `.debug()` / `.clone()` | Str / Float | Text form / copy. `F32` has both but no `Display`; its text uses binary32 digits, so an `F32` that holds `0.1` gives `0.1` and its `to_float()` gives `0.10000000149011612` |
| `.abs()` / `.sqrt()` | Float | Sign bit cleared / square root (`(-0.0).sqrt()` is `-0.0`); exact; no import |
| `.min(y)` / `.max(y)` | Float | Smaller / larger in the total order; `NaN.max(x)` is NaN, `NaN.min(x)` is `x`; a tie returns `self` |
| `.clamp(lo, hi)` | Float | Limit to `[lo, hi]`; NaN receiver gives NaN; panics on a NaN bound or `lo > hi`; not the same as `x.max(lo).min(hi)` |
| `.pow(y)` / `.exp()` | Float | C99 `pow`; e to the power of `self` |
| `.ln()` / `.log2()` / `.log10()` | Float | Logarithms. There is no `.log()` (E0505; the help names these three) |
| `.sin()` / `.cos()` / `.tan()` / `.asin()` / `.acos()` / `.atan()` | Float | Trigonometry in radians |
| `y.atan2(x)` | Float | Angle of the point (x, y); `self` is y |
| `Float.PI`, `E`, `INF`, `NAN`, `MAX`, `EPSILON`, `MIN_POSITIVE` | Float | Constants (also on `F32`); `MIN_POSITIVE` is the smallest positive normal value. No `MIN` and no `NEG_INF`: write `-Float.MAX`, `-Float.INF` |

A float literal takes `F32` where the context wants one: `let a: F32 = 0.1`, an `F32` argument, field, return or list element, and a literal or literal tree beside an `F32` operand of `+ - * /` or a comparison (`x * 2.0`, `x * (1.5 + 0.25)`, `x < 1.0`). `F32` has no `%`. It rounds once, from the decimal digits to the nearest `F32`, not through `Float`. An integer literal never takes `F32`: `x * 2` is E0300 at the `2` (write `2.0`). A name never converts: with `let y = 2.0`, `x * y` is E0300 with the help `let y: F32 = 2.0`. A literal that rounds to an infinity at `F32`, such as `3.5e38`, is E1138; the largest finite `F32` is `3.4028235e38`.

`Float` has a total order: `==`, `<` and sort treat `NaN` as equal to itself and above all numbers, and `-0.0` as equal to `0.0`. Use `ieee_eq` for IEEE comparison. No `Float` equality tells `-0.0` from `0.0`; to test the sign, use `x.is_sign_negative()`. A comparison with a written `-0.0` operand (`x == -0.0`, `x < -0.0`, `x.ieee_eq(-0.0)`, `assert_eq(x, -0.0)`) gives the same result for `0.0` and warns `NegativeZeroComparison` (W0706). To test for negative zero, use `x == 0.0 && x.is_sign_negative()`. Equal bits imply `==`, but `==` does not imply equal bits. `to_bits`, `from_bits` and `is_sign_negative` need no import. `Float.INF` is positive infinity (`-Float.INF` is negative infinity) and `Float.NAN` is a NaN with no fixed sign or payload; both need no import. `x == Float.NAN` is `true` for every NaN, so test for NaN with `x.is_nan()`, and for a finite value with `x.is_finite()`.

A `Float` shows as the shortest decimal that reads back to the same value (§3.6 *Float Text Form*). `display()`, `debug()`, `to_string()`, a `"{x}"` hole, `sb.write(x)`, derived `Debug`, and assert messages all write this one text. A finite value always has a `.`, so it never reads as an `Int`. The plain form holds from `0.0001` to below `1.0e16`; outside it the text is `d.ddde<k>`. `-0.0` shows as `0.0`, every NaN as `NaN`, and the infinities as `inf` and `-inf`.

```blink
0.1.display()          // "0.1"
(0.1 + 0.2).display()  // "0.30000000000000004"
3.0.display()          // "3.0"
0.00001.display()      // "1.0e-5"
10000000000000000.0.display()  // "1.0e16"
[1.0, 2.5].debug()     // "[1.0, 2.5]"
```

## Option[T] Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `.is_some()` | Bool | Has value? |
| `.is_none()` | Bool | Empty? |
| `.unwrap()` | T | Extract value (panics on None) |
| `.map(fn(T) -> U ! _)` | U? | `Some(f(x))` for `Some(x)`, else `None`. The callback effects pass to the caller |
| `.ok_or(e)` | Result[T, E] | `Ok(x)` for `Some(x)`, else `Err(e)` |

Not provided: `unwrap_or` (use `??`: `opt_val ?? "default"`), `unwrap_or_else`, `expect`, `and_then` (use `?` or `match`).

Use `??` operator for safe unwrap with default: `opt_val ?? "default"`

Use `?` operator to propagate None: `let val = opt_fn()?` (in Option-returning fn)

## Result[T, E] Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `.is_ok()` | Bool | Success? |
| `.is_err()` | Bool | Failure? |
| `.unwrap()` | T | Extract Ok value (panics on Err) |
| `.unwrap_err()` | E | Extract Err value (panics on Ok) |
| `.map(fn(T) -> U ! _)` | Result[U, E] | `Ok(f(x))` for `Ok(x)`, else the same `Err`. The callback effects pass to the caller |
| `.map_err(fn(E) -> F ! _)` | Result[T, F] | `Err(f(e))` for `Err(e)`, else the same `Ok`. The callback effects pass to the caller |
| `.ok()` | T? | `Some(x)` for `Ok(x)`, else `None` |

Default from a Result: `r.ok() ?? d`.

Not provided: `unwrap_or` (use `.ok() ??`), `unwrap_or_else`, `expect`, `and_then` (use `?` or `match`).

Use `?` operator to propagate errors: `let val = fallible()?`

## Template[C] Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `.parts()` | List[Str] | Template string parts (split around interpolation points) |
| `.count()` | Int | Number of substitution values |
| `.type_tag(idx)` | Int | Type tag at index (1=INT, 2=FLOAT, 3=BOOL, 4=STR) |
| `.get_str(idx)` | Str | String value at index |
| `.get_int(idx)` | Int | Integer value at index |
| `.get_float(idx)` | Float | Float value at index |
| `.get_bool(idx)` | Bool | Boolean value at index |

These methods enable writing database drivers entirely in Blink without C FFI helpers.

## ProcessResult Fields

```blink
import std.process
let result = process.run("ls", ["-la"])?
result.out          // Str — stdout
result.err_out      // Str — stderr
result.end          // ChildEnd — how the child ended
result.success()    // Bool — true exactly for Exited(0)
```

`result.end` says how the child ended: `Exited(code)`,
`Signaled(n)` or `Limit(kind)`, never `Exited(128 + n)`. There is no `exit_code` field; reading one is E0525. `result.success()` is true exactly for `Exited(0)`.
`signal_name(n)` gives the host's name for a signal (`"SIGSEGV"`), or `"SIG<n>"`. An end
displays as `exit 3`, `signal SIGSEGV` or `limit timeout`.

## Process Child

`Child` is opaque and implements `Eq`, `Hash` and `Debug`, with no other methods: copies of one child are `==`, two spawns never are, and a `Child` keys a `Map` or a `Set`. A handler
makes one with `Child.mock(id)` ("made by a handler", not "test only"; not built yet: a call is E0505 UnresolvedMethod at check). No getter reads
the key or the pid. A real `Child` prints as `Child(pid 4211)`, and `Child(pid 4211, ended)`
after a wait reaped it. That text changes from run to run: never parse or compare it.

```blink
test "two children in a mock" {
    let mut next = 0
    let mut ends = Map.new[Child, ProcessResult]()
    let mock = handler Process {
        fn spawn(cmd: Str, args: List[Str], *, env: ChildEnv, cwd: Str?, limits: ChildLimits) -> Result[Child, ProcessError] {
            next = next + 1
            let child = Child.mock(next)
            ends.insert(child, ProcessResult { out: cmd, err_out: "", end: ChildEnd.Exited(0) })
            Ok(child)
        }
        fn wait(child: Child) -> Result[ProcessResult, ProcessError] {
            Ok(ends.get(child).unwrap())
        }
    }
    with mock {
        let a = process.spawn("a", []).unwrap()
        let b = process.spawn("b", []).unwrap()
        assert(a != b)
        assert_eq(process.wait(b).unwrap().out, "b")
    }
}
```

- `process.wait(child)` twice gives the same result, `Ok` or `Err`, under the built-in handler.
- `process.signal` on a child that ended gives `Ok(())`, waited or not.
- A `Child` that the built-in handler did not make: `wait` gives `Err` ECHILD, `signal` gives
  `Err` ESRCH, and `cmd` holds the `Debug` text (`wait Child.mock(1): No child processes`).
- `process.spawn` gives `Err` EAGAIN when the runtime cap on children not yet waited is full.

## Process Limits

```blink
import std.process.{ChildEnd, ChildLimits, LimitKind}
import std.time.{Duration}

let lim = ChildLimits { timeout: Some(Duration.seconds(30)), grace: Duration.seconds(2) }
let r = process.run("sh", ["-c", "make test"], limits: lim)?
match r.end {
    ChildEnd.Limit(LimitKind.Timeout) => io.println("timed out; output so far: {r.out}")
    _ => {}
}
```

- `limits:` is a keyword on `process.run` and `process.spawn` only. `ChildLimits {}` sets no limit.
  A `ChildLimits` that sets only `grace` sets no limit either: it behaves as `ChildLimits {}`.
  The deadline clock is monotonic: time the system spends suspended does not count.
- At the deadline the runtime sends SIGTERM to the child's process group (to its cgroup when
  it has one), and SIGKILL after `grace`. A `grace` of zero sends SIGKILL at once. The end is
  `Limit(Timeout)`, even when the child caught SIGTERM and exited 0, so `success()` is false.
- A limit that ends a child gives `Ok`, not `Err`. From the deadline on, `run` and `wait`
  return by timeout + grace + a short delay; a grandchild that holds a pipe does not hold them.
- The runtime reads both pipes of a limited child from `spawn` on, so a late `wait`, an early
  `wait` and `run` give the same `end` and the same `out` and `err_out`. The runtime keeps the
  output of a child that nobody waited on in memory, with no size bound, until `wait` or until
  this program exits. Call `wait` on each limited child. A child with
  no limit gets no early read: when its pipe is full, it blocks in write until `wait`.
- When the leader of a limited child exits first, the runtime ends the rest of its group (or
  cgroup) with SIGTERM and SIGKILL after `grace`, then reads the pipes and returns. So
  `sh -c "sleep 30 & exit 0"` with a 5 s timeout returns at about 0 s with `Exited(0)` and no
  `sleep` alive. This holds for `spawn` too, whoever calls `wait` and when. A refused fork
  before the leader's exit is seen gives `Limit(Processes)`, even if the leader exits on its own.
- A zero or negative `timeout` or a negative `grace` gives `Err` EINVAL and starts no child.
  So do a `memory` of zero or less and a `processes` under 1. EINVAL comes before ENOTSUP.
- If the deadline signal to the leader itself fails with EPERM (a set-user-ID child such as
  `pkexec`), `run` and `wait` give `Err` EPERM, not `Ok(Limit(Timeout))`: the limit was not
  enforced and the child may still be alive. It returns at the deadline, and never later than
  timeout + grace + a short delay.
- `memory` (bytes) and `processes` work only on Linux when this program has a delegated cgroup v2
  of its own, as under `systemd-run --user --scope -p Delegate=yes prog` (not `sh -c prog`,
  as the cgroup then holds a process that the program did not start). Everywhere else (a
  normal terminal, most containers, macOS) they give `Err` ENOTSUP and start no child. On first
  use the program moves itself into a leaf below its cgroup, and each such child gets a cgroup
  of its own, with swap 0. A child that the kernel ends for memory ends as `Limit(Memory)`; a
  fork refused at the `processes` cap while the child still runs ends the whole tree at once,
  with no grace, as `Limit(Processes)`. ENOTSUP means exactly that `process.can_limit` is false;
  another error of the cgroup (such as EBUSY or EACCES) comes back as that errno. The runtime
  never moves a process it did not start into a cgroup, so `systemd-run --scope sh -c prog`
  gives ENOTSUP for `memory` and `processes`, and `systemd-run --scope sh -c 'exec prog'` works.
- `process.can_limit(which)` says which kinds the host supports; `Timeout` is supported
  wherever processes are.
- A limited child leads its own process group, so a terminal Ctrl-C reaches this program only.
  When this program ends (return, `env.exit`, panic, SIGINT, SIGTERM, SIGHUP), the runtime first
  ends each limited child that is still alive (and each process in its cgroup), with SIGTERM and
  its grace, then ends as it would have. A second SIGINT or SIGTERM in that time sends SIGKILL
  at once. A SIGKILL to this program leaves the descendants of a limited child running, on
  every OS.

## Duration Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `Duration.nanos(n)` | Duration | From nanoseconds |
| `Duration.ms(n)` | Duration | From milliseconds |
| `Duration.seconds(n)` | Duration | From seconds |
| `Duration.minutes(n)` | Duration | From minutes |
| `Duration.hours(n)` | Duration | From hours |
| `.to_nanos()` | Int | As nanoseconds |
| `.to_ms()` | Int | As milliseconds |
| `.to_seconds()` | Int | As seconds |
| `.add(other)` | Duration | Add durations |
| `.sub(other)` | Duration | Subtract durations |
| `.scale(n)` | Duration | Multiply by integer |
| `.is_zero()` | Bool | Zero duration? |
| `.to_iso8601()` | Str | ISO 8601 duration (`PT1H2M3.5S`) |

## Instant Methods

| Method | Returns | Purpose |
|--------|---------|---------|
| `time.read()` | Instant | Current wall-clock time |
| `Instant.from_epoch_secs(n)` | Instant | From unix timestamp; panics outside the std.time range |
| `Instant.parse(s)` | Result[Instant, ConversionError] | RFC 3339 text, offset applied to give UTC |
| `.since(other)` | Duration | Difference between instants (`later.since(earlier)`) |
| `.add(dur)` | Instant | Add duration; panics outside the std.time range |
| `.date()` | Date | UTC calendar day |
| `.hour()` / `.minute()` / `.second()` | Int | UTC fields; the fraction is dropped |
| `.to_unix_ms()` | Int | As unix milliseconds |
| `.to_unix_secs()` | Int | As unix seconds |

The std.time range is 1677-09-22T00:00:00Z ..= 2262-04-11T23:47:16.854775807Z. The calendar
fields round down: 500 ms before the epoch is `1969-12-31`, hour 23, second 59.

## Monotonic Methods

`import std.time.{Monotonic}` to name the type. Use it, not `Instant`, to measure elapsed
time: the wall clock can step.

| Method | Returns | Purpose |
|--------|---------|---------|
| `time.monotonic()` | Monotonic | Current reading (needs `! Time.Read`) |
| `.since(other)` | Duration | Time between two readings (`later.since(earlier)`) |
| `Monotonic.from_offset(d)` | Monotonic | A reading for a `Time` handler to answer; panics on a negative offset |

```blink
let start = time.monotonic()
// ... work ...
let elapsed = time.monotonic().since(start)
io.println("Took {elapsed.to_ms()} ms")
io.println("Took {elapsed}")          // Display: "1.234s"

let d = Duration.seconds(5)
time.sleep(d)
```

## Date and Weekday

`import std.time.{Instant, Date, Weekday}`. There is no `DateTime`: an `Instant` is already a
point in UTC, and a `Date` is a calendar day with no time and no zone.

| Function / Method | Returns | Purpose |
|-------------------|---------|---------|
| `Date.from_ymd(y, m, d)` | Result[Date, ConversionError] | Day from year, month, day |
| `Date.parse(s)` | Result[Date, ConversionError] | `YYYY-MM-DD` only |
| `.year()` / `.month()` / `.day()` | Int | Calendar fields |
| `.weekday()` | Weekday | Day of the week |
| `.add_days(n)` | Date | `n` may be negative; panics outside 1677-09-22..2262-04-11 |
| `.days_since(earlier)` | Int | Days from `earlier`; negative when `earlier` is later |
| `.to_instant()` | Instant | 00:00:00Z on this day |
| `time.read().date()` | Date | Today in UTC (needs `! Time.Read`) |

`Weekday` is `Monday, Tuesday, Wednesday, Thursday, Friday, Saturday, Sunday`.
`Weekday.Monday.to_int()` is 0 and `Weekday.Sunday.to_int()` is 6. The ISO 8601 day number
is `to_int() + 1`. `Display` writes `2026-10-17` for a Date and `Saturday` for a Weekday;
`Debug` writes the same text. Both are `Eq`, `Ord`, `Hash` and `Clone`, so they key a Map.

`Instant.parse` accepts `YYYY-MM-DDTHH:MM:SS[.f]` then `Z` or `+HH:MM` / `-HH:MM`. The
separator is `T` or one space. Seconds and an offset are required; the fraction has 1 to 9
digits. Nothing else is accepted: no lowercase `t` or `z`, no comma fraction, no second 60.
Errors give the byte and what was found:

```blink
Date.parse("2026-1-07")          // Err: "invalid date: expected digit at byte 6 (found '-')"
Date.parse("2026-02-30")         // Err: "invalid date: day 30 out of range 1..28 for 2026-02"
Instant.parse("2026-02-14 12:00:00")
// Err: "invalid timestamp: no UTC offset at byte 19; append Z if the time is UTC"
Instant.parse("2026-02-14 12:00:00+01:00")   // Ok: 2026-02-14T11:00:00Z
```

Group log lines by day. Cut the stamp with `substring`, never `split(" ")`: a space
separator splits the stamp in two.

```blink
import std.time.{Instant, Date, Weekday}

// Each line starts with a 20-byte stamp: "2026-10-17 09:30:00Z GET /"
fn count_by_date(lines: List[Str]) -> Result[Map[Date, Int], ConversionError] {
    let mut counts: Map[Date, Int] = Map.new()
    for line in lines {
        let d = Instant.parse(line.substring(0, 20))?.date()
        counts.insert(d, (counts.get(d) ?? 0) + 1)
    }
    Ok(counts)
}

fn report(launch: Date) ! Time.Read, IO.Print {
    let today = time.read().date()
    io.println("{today} is a {today.weekday()}, {today.days_since(launch)} days after launch")
}
```

Not in v1: time zones, `add_months`, format strings, `today()`, leap seconds. Interpolate
the fields instead: `"{d.year()}/{d.month()}"`.

## JSON (with @derive)

```blink
@derive(Serialize, Deserialize)
type Task { id: Int, title: Str, done: Bool }

import std.json

let task = Task { id: 1, title: "Test", done: false }
let text = json.encode(task)                 // -> Str
let back = json.decode[Task](text)           // -> Result[Task, JsonError]
let value = task.to_json()                   // -> JsonValue
let again = Task.from_json(value)            // -> Result[Task, JsonError]
```

`to_json` gives a `JsonValue` and `from_json` takes one; JSON text in their place is E0537.
A `JsonError` has a `message` and a `path` such as `$.tags[2]`, and the message ends
"at <path>".

A field type must have a JSON form. `Char` is a one-character string. `I8` to `U32` are
integers, and `from_json` refuses a value out of range. An `F32` writes the shortest digits
that give it back through `Float` (one holding `0.1` writes `0.1`), and reads a JSON number
rounded to the nearest `F32`; a finite value too large for `F32` is an error. `U64`,
`Bytes`, `Range[T]`, `Map`, `Set`, tuples and functions have none: store a `U64` as a `Str`, `Bytes` as `b.to_hex()`, and
a range as a struct with `start` and `end` fields.
`None` is `null` and `Some(v)` is `v`. `Ok(v)` is `{"Ok": v}` and `Err(e)` is `{"Err": e}`.

An enum writes a `{"variant": name, "fields": f}` envelope, unless it is Str-backed: then
it writes its backing string (`Status.Done` with `Done = "done"` writes `"done"`).

```blink
@derive(Serialize, Deserialize)
type Shape { Circle(Float, Float), Labeled(radius: Float), At { x: Int, y: Int }, Dot }

@derive(Serialize, Deserialize)
type Color { Red, Green }

json.encode(Shape.Circle(1.5, 2.0))         // {"variant":"Circle","fields":[1.5,2.0]}
json.encode(Shape.Labeled(radius: 1.5))     // {"variant":"Labeled","fields":{"radius":1.5}}
json.encode(Shape.At { x: 1, y: 2 })        // {"variant":"At","fields":{"x":1,"y":2}}
json.encode(Shape.Dot)                      // {"variant":"Dot","fields":{}}
json.encode(Color.Green)                    // {"variant":"Green","fields":{}}
```

A positional payload is an array, also for one value (`[v]`). A value that is not an object
is an error at `$`. `from_json` skips extra keys
and does not care about key order. An absent `"fields"` reads as the empty payload of the
variant's kind, so a positional variant with items is then an error at `$.fields`. A
missing, non-string or unknown `"variant"` is an error at `$.variant`, the old
`{"type": ...}` shape included; an unknown name lists every variant. A positional payload
needs exactly its item count; an item error is at `$.fields[i]`.
A field declared `T??` is refused, since `None` and `Some(None)` would both be `null`.
To tell an absent key from a clear, declare your own `type Patch[T] { Keep, Clear, Replace(value: T) }`
with `@derive(Deserialize)` and write the field as `name: Patch[Str] = Patch.Keep`. An absent key
is then `Keep`, and `{"variant": "Clear"}` is `Clear`; a `null` is an error, as for any enum.

`from_json` fills each struct field by the first rule that fits:

1. The key is present: the field type reads its value. A present `null` is not absent, so
   the default does not apply: `nickname: Str? = Some("anon")` reads `null` as `None`.
2. The key is absent and the field has a default: the field takes the default, a new value
   on each decode.
3. The key is absent and there is no default: the field type reads `null`. An option gives
   `None`; any type that refuses `null` gives the error
   ``missing field `id` (Int) at $.id``, with the type as the declaration writes it
   (`(T)` for `v: T`, at each instance).

```blink
@derive(Deserialize)
type UserUpdate { id: Int, name: Str?, tags: List[Str] = [] }

json.decode[UserUpdate]("{\"id\": 1}")       // Ok: name is None, tags is []
json.decode[UserUpdate]("{\"name\": \"A\"}") // Err: missing field `id` (Int) at $.id
```

A key that names no field is skipped, so a typo such as `"nmae"` leaves an option field
`None` with no error. A derived reader cannot require a key and also take `null` for it: a
field type that reads `null` also fills an absent key. A struct reads only
an object, so an absent struct field with no default is a missing field. The fields of a
named variant follow the same rules under `$.fields` (a variant field has no default).

`JsonValue` API (`import std.json` and `import std.json.{JsonValue, JsonValueOps, JsonError}`):

```blink
let v = json.parse(text)?                     // -> Result[JsonValue, JsonError]
let name = match v.get("name") {              // get(key), at(i) -> Option[JsonValue]
    Some(f) => f.as_str() ?? ""
    None => ""
}
let out = JsonValue.Object(fields: [("name", JsonValue.Str(value: name))])
io.println(json.stringify(out))               // compact text; json.pretty(out) indents
```

| Call | Returns | Purpose |
|------|---------|---------|
| `json.parse(s)` | `Result[JsonValue, JsonError]` | Parse JSON text |
| `json.stringify(v)` / `json.pretty(v)` | `Str` | Compact / indented JSON text |
| `v.get(key)` / `v.at(i)` | `Option[JsonValue]` | Object entry / array item |
| `v.len()` / `v.keys()` | `Int` / `List[Str]` | Child count / object keys in order |
| `v.as_str()` `as_int()` `as_float()` `as_bool()` | `Option[T]` | Read a scalar (`as_float` reads an Int too) |
| `v.is_null()` `is_str()` `is_int()` ... `is_object()` | `Bool` | Test the variant |

The node-index functions (`json_parse`, `json_get`, `json_new_object`, `json_clear` and the
rest) and the `JSON_*` kind tags are gone. A call or an import of a `json_*` name is E0504,
with the `JsonValue` call to write in its place.

## CLI Argument Parsing (std.args)

```blink
import std.args

fn main() {
    let mut p = argparser_new("myapp", "Description")
    p = set_version(p, "1.0.0")                          // shows in --version and help
    p = add_command(p, "run", "Run the app")
    p = add_command(p, "daemon.start", "Start daemon")   // nested subcommand
    p = add_command(p, "daemon.stop", "Stop daemon")
    p = add_command_alias(p, "d", "daemon")              // "d start" = "daemon start"
    p = add_flag(p, "--verbose", "-v", "Verbose output")
    p = command_add_flag(p, "run", "--watch", "-w", "Watch mode")  // command-scoped flag
    p = add_option(p, "--output", "-o", "Output file")
    p = add_positional(p, "file", "Input file")
    p = command_add_positional(p, "daemon.start", "target", "File to watch")

    let a = argparse(p)                  // parse process args
    // let a = parse_argv(p, my_argv)    // or parse explicit List[Str]
    let cmd = args_command(a)            // "daemon start" (space-joined)
    let path = args_command_path(a)      // ["daemon", "start"] (List[Str])
    let verbose = args_has(a, "verbose")
    let output = args_get(a, "output")
    let all_outputs = args_get_all(a, "output")  // all values for repeated option
    let file = args_positional(a, 0)
    let rest = args_rest(a)              // args after "--"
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

Files are modules. `pub` marks items visible to importers. `import` brings `pub` items into scope.

A file's module name comes from its path under `src/` (`src/auth/token.bl` is `auth.token`). The file that declares `fn main` follows the same rule: `blink run src/main.bl` runs the module `main`, and a sibling can `import main` and call `main.shared()`. The package entry is `src/<name>.bl`, where `<name>` is the last segment of `[package].name`. A file is one module however the build reaches it. A file outside `src/` (a script, `tests/`, `examples/`) has no module name, and no file can import it.

**Qualified access:** `import auth` enables qualified access only — `auth.login()`, `auth.Token`, `auth.Verifier` (a trait), `auth.MAX_RETRIES`. Bare (unqualified) names like `login()` require selective imports (`import auth.{login}`). Only the leaf module name, or the alias after `as`, works as qualifier (`num.parse_int()`, not `std.num.parse_int()`). The alias is local to the file that writes it. Local variables shadow module names. A qualified trait or type name works in every slot that takes the bare name: a bound (`U: lib.Tr`), a `where` constraint, both names of an impl header (`impl lib.Tr for lib.Pt`), a supertrait clause, the argument of `@derive(...)`, and the head of an impl-qualified call (`(lib.Mk for W).make()`). The qualifier changes neither scope nor the orphan check, and an impl header does not put its trait in scope: call its methods with `import lib.{Tr}` or `lib.Tr.name(x)`. A type in a trait slot is `E0740 TypeNotTrait`.

**Packages:** a package name is `org/name` (`name = "blinklang/sqlite"`) or a bare name for a package that is never a dependency. Each segment matches `[a-z][a-z0-9_]*`; no hyphens (E1011). The entry file is `src/<last segment>.bl`. In blink.toml, quote each dependency key: `"blinklang/sqlite" = { git = "https://github.com/blinklang/sqlite.git", tag = "v0.1.0" }`. The key must equal the dependency's `[package].name` (E1026). Import a dependency by its name with `.` for `/`: `import blinklang.sqlite` binds `sqlite`; `import blinklang.sqlite.protocol` is `src/protocol.bl` of that package. A bare `import sqlite` finds only local `src/sqlite.bl`; inside the package, it finds the package's own file. The orgs `std` and `blink` are reserved, and no blink.toml entry overrides a bundled std package.

Selective imports (`import mod.{a, b}`) restrict which *unqualified* items are visible — unselected items produce a compile error for bare names, but qualified access (`mod.item`) still works. Aliases (`as`) rename the item at the import site; the original name is no longer accessible. When two modules export the same name and both are imported without selection, the compiler emits an ambiguity error — use qualified access (`foo.name()` vs `bar.name()`) or selective imports to disambiguate.

**Qualified effect names:** `! lib.Log` and `! lib.Store.Read` work in every effect slot (a row, `handler`, `with handler`, `Handler[...]`, `@capabilities(...)`, `Template[...]`). The first part of a dotted name resolves by import lookup, not by case. A bare and a qualified spelling of one effect are the same effect. The handle is the lowercase declared name, with no qualifier and no alias: `lib.Log` and `l.Log` both give `log.log(...)`, and `lib.log.log(...)` is not valid. An alias renames the name in the file only, not the handle. Handles compare in lowercase, so `Ab` and `AB` have one handle. A row may hold two effects with one handle (`! a.Log, b.Log`), and a `with` may add one to the other; a handle use where two or more available effects (the row and each enclosing `with`) have that handle is `E0562 EffectHandleCollision`. Two top-level effects of one module with one handle are E0562 at the second name. A first part that is both an import qualifier and an effect is `E0561 AmbiguousEffectQualifier`: alias the import. A name in an effect slot that is not an effect is `E0538 UnknownEffect`.

## Annotations (ordered)

| Annotation | Target | Purpose |
|------------|--------|---------|
| `@module(name)` | module | Removed: a file's path names its module. Each `@module` is `E1008 InvalidModuleAnnotation` |
| `@capabilities(...)` | module | Effect ceiling. Each budget binds only the fns of the module that declares it: an effect outside it is `E0501 CapabilityBudgetExceeded` |
| `@derive(...)` | type | Auto-generate traits. Accepted names: `Serialize`, `Deserialize`, `Eq`, `Ord`, `Clone`, `Hash`, `Debug`. You can also write `impl Serialize for T` and `impl Deserialize for T`; the trait names need no import, `JsonValue` and `JsonError` come from `std.json`. `Clone` comes only from `@derive(Clone)`: a written `impl Clone` is `E1403 WrittenCloneImpl`, and `x.clone()` gives the same value as `let y = x` (a copy that does more work is a method with its own name, such as `fn dup(self) -> Pt`). A type is `Clone` only when each value it holds is: a `List`, `Set`, `Map`, `Option`, `Result`, tuple or channel of a non-`Clone` type is not `Clone` (`xs.clone()` is `E0306`; write `let ys = xs`, which gives the same value), and `@derive(Clone)` on a type with a non-`Clone` field is `E1401`, one error that lists each field. Functions, `StringBuilder`, `()` and the other built-in types are `Clone`. Every type a std module declares is `Clone`. A clone of a std handle, such as `Child`, `TcpConn` or `Stmt`, shares the resource and opens no new one. A handle type that a program declares cannot derive `Clone` (`E1401`). A derive asks `T: Clone` only of a parameter that a field holds a value of, so `fn(T) -> Int` and a phantom `T` ask nothing. `Ord` synthesizes a lexicographic `.cmp(other) -> Ordering` and auto-includes `Eq` (`Ord: Eq`); enables `<`/`>`/`<=`/`>=`. Each name resolves by scope: in a module that declares its own `Eq`, `@derive(Eq)` names that trait and is rejected; write `import blink.core.{Eq as CoreEq}` and `@derive(CoreEq)`. Any name that is not a derivable compiler-known trait is `E1402 NotDerivable`. |
| `@src(req)` | fn | Requirement traceability |
| `@perf(constraint)` | fn | Performance contract, such as `@perf(p99 < 200ms)` or `@perf(memory < 50mb)`. `blink bench --check-contracts` runs the benchmarks and fails when a constraint is violated. `blink fmt` puts it after `@where` |
| `@alt("ID", "label")` | fn | An alternative implementation of the function with the same name, kept in the codebase and type-checked. `blink alt list`, `blink alt select ID` and `blink alt compare` work with alternatives. `blink.toml` selects the active one per environment (`[alternatives]`) |
| `@requires(expr)` | fn | Precondition. Needs `@verify(fallback: ...)` on the fn, or it is `V0003 ContractUnverifiable` |
| `@ensures(expr)` | fn | Postcondition (`result` = return value). Needs `@verify(fallback: ...)` on the fn, or it is `V0003 ContractUnverifiable`; with `"runtime"` it is checked at every return. Inside the predicate, `old(arg)` snapshots an argument's value at fn entry. |
| `@where(expr)` | fn, type | Type constraint; on a fn, runtime-checked at param/return coercion |
| `@invariant(expr)` | type | Type invariant |
| `@pure` | fn | No effects, no mutation, no FFI; may only call other `@pure` fns. Recursion allowed. A handle operation (`io.println`, `fs.write`, ...) in a `@pure` fn is E1307. A derived operation body may call only operations of its own leaf effect (E0557). |
| `@modifies(...)` | fn | Reserves syntax for the future SMT backend (parses-and-validates only) |
| `@ffi("lib", "sym")` | module-level fn | FFI binding — link to C function; not on an impl or trait method (`E1110`) |
| `@trusted` | fn | FFI audit marker — function reviewed for safety |
| `@verify(fallback: "runtime" \| "trust")` | fn | What to do with a `@requires`/`@ensures` the compiler cannot prove (today: every one). `"runtime"` checks it and panics on violation; `"trust"` accepts it unchecked |
| `@allow(UnusedVariable)` | fn, type, test block | Suppress specific diagnostic warning, by name. On a test block it covers the whole body, closures and `assert_panics` blocks included; it does not reach a helper fn the test calls |
| `@deprecated(msg)` | fn, type | Deprecation warning. Optional: `since`, `removal`, `replacement`, `fix` fields |

## Common Patterns

```blink
// Read + process file
import std.fs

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
    let text = fs.read(path).map_err(fn(e) { "config not readable: {e}" })?
    json.decode[Config](text).map_err(fn(e) { e.message })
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

**The clause row (§4.7.1).** A handler value has the type `Handler[E ! R]`. `R` holds what its clauses perform outside the handler: each effect a clause calls, each `default.op` call, and each operation the handler omits (it forwards to the enclosing handler). The handler above has `R = IO.Print`. The `with` that installs the handler is charged `R`, so its fn must hold `R` (else `E0500` at the `with`; in `main`, a user effect in `R` that no outer `with` handles is `E0539`). The fn that builds the handler is not charged `R`. A forward goes to the handler in force at the `with`, not where the handler was built. A return type, parameter, field or `let` writes the row: `fn mk() -> Handler[IO ! IO] { handler IO { fn print(msg: Str) { io.println("[H] {msg}") } } }`. `Handler[IO]` there is a type mismatch (E0300), and the fix writes the row. A parameter `h: Handler[E ! _]` of a fn whose own row has `_` takes a handler of any clause row: inside the fn `_` is opaque, so `with h { .. }` is charged `_`, and each call is charged the clause row of the handler it passes, as for a closure parameter `fn() -> () ! _` (§4.15.2): `fn run_job(job: fn() -> () ! _, h: Handler[Audit ! _]) ! _ { with h { job() } }`. A call that passes `printing()` of type `Handler[Audit ! IO.Print]` from a fn without `IO.Print` is E0500, "call to `run_job` needs effect `IO.Print`, which `nightly` does not declare". `Handler[E ! _]` anywhere else (a return type, a field, a `let`, a parameter of a fn whose row has no `_`) is E0572. A `Handler[E ! _]` value does not fit a `Handler[E]` parameter (E0300).

A clause is a signature: it writes the type of each parameter, and the types match the operation's. An untyped clause parameter, `fn op(x) -> Int`, is `MissingParamType` (E0328) at `x`; the type is not taken from the operation, and the fix writes it. A clause with no `-> R` returns `()`, as any fn does, so a clause for an operation that returns a value writes `-> R`.

A handler of a sub-effect handles only that sub-effect's operations. A `Handler[E.Sub]` where a `Handler[E]` is expected (an argument, an annotated `let`, a return value, a struct field or an assignment) is `E0563 InsufficientHandlerCoverage`.

An effect and an effect operation take no type parameters (`fn put[T](x: T)` and `effect Cell[T]` are `EffectOpTypeParams`, E0558). Declare the operation with concrete types and write a generic `fn` that calls it, as `io.println` does.

An operation can have a default body in the effect declaration (`fn b() { ... }`); a handler may omit it. The body may perform only the leaf sub-effect it is declared in; any other effect is `DerivedOpForeignEffect` (E0557), so move that logic to a plain `fn` with its own `!` row. `@handle_all` on an effect (or sub-effect) says a handler must write every operation that has no body; a handler that omits one warns `W0545 PartialHandler`. `IO.Read` is such an effect, so a test can handle it with `std.testing.stdin_from(text)`:

```blink
import std.testing.{stdin_from}
with stdin_from("1\n2") { /* code that reads stdin sees "1\n2" */ }
```

**Rows with `_`:**

- A `_` in a row needs a source: a `! _` callback or handler parameter, a type parameter whose bound has a method with a `_` row (`T: Closeable`), a parameter of the form `T[! _]`, or the row slot of the self type of an impl (`impl BlockHandler for Cleanup[! _]`). Else it is `E0551 UnsourcedEffectWildcard`. A `_` in a trait method declaration needs no source. A `_` in a return type is the union of the rows of the `! _` and `T[! _]` parameters.
- A row slot is one anonymous `! _` in brackets after the type parameters: `type Cleanup[! _] { run: fn() -> Int ! _ }`. Any other slot, such as `type Cleanup[! E]` or a concrete row, is `E0571 InvalidRowSlot`. `Cleanup[Int]` (a type in the slot) and `Plain[! IO]` (a row on a type with no slot) are `E0572 RowSlotMismatch`. `type Cleanup ! _ {` is `E0573 RowSlotAfterName`; write `type Cleanup[! _] {`.
- A type that stores a callback with a `_` row needs the slot: a field `fn() -> () ! _` in a type with no slot is `E0551`, and so is a slot that no field uses. A type parameter comes first: `type Job[T ! _]`.
- Use sites: `Cleanup[! FS.Delete]`, `Job[Int ! IO]`, `Cleanup[! _]` as a parameter (it is a source of `_`, so `fn f(c: Cleanup[! _]) -> Int` is valid). A bare `Cleanup` has the empty row, so its callbacks are pure.
- A struct literal takes its slot from the rows of the closures in its fields: `Timer { every: 5, tick: fn(n) { io.println("{n}") } }` is a `Timer[! IO.Print]`. A fn with a `! _` parameter may return the slotted type, `fn cleanup(action: fn() -> () ! _) -> Cleanup[! _]`, and the pass of a closure to it is not a call of the closure.
- The call of a stored closure charges the slot row at that call: `(t.tick)(1)`, a call of `fn fire(t: Timer[! _]) ! _`, and a `with` on a `Cleanup[! R]` (it runs `exit`) are each charged `R`. So `with cleanup(fn() { let _ = fs.delete(path) })` in a `! IO` fn is `E0500` at the `with`, and a test is charged the `Process.Signal` of a `process.signal` cleanup.
- A closure effect row is charged where the closure is called, or passed to a `! _` param or a built-in that runs it (`map`, `async.spawn`), never where it is written; the row stays on the closure type. A fn that makes a closure, returns it or stores it is not charged its row. A pass to a `! _` param is charged as the callee's `_`: E0500 "call to `apply` needs effect `IO.Print`, which `f` does not declare". A fn that calls its own `! _` fn param must have `_` in its row; one that only stores it (`fn job(f: fn() ! _) -> Job[! _]`) needs none (§4.15.5). A call of a fn value is E0500 (E0539 at a root such as `main`) at the call, with a label that gives the row and a note that names the closure binding and the op line:

```blink
fn make() -> (fn(Int) -> Int ! Counter.Inc) {
    fn(x: Int) -> Int { counter.inc(x) }   // not charged here
}
fn main() {
    let g = make()
    io.println("{g(1)}")   // E0539 at g(1): `g` has the row `! Counter.Inc`
}                          // note: `Counter.Inc` comes from `counter.inc` at app.bl:2:25, in the closure `make` returns
```

- A value never changes its row after it exists, and a list of slotted values never widens in place. A builder that adds a callback returns a new value with the union row: `std.http_server`'s `server_get(s, path, h)` returns a new `Server` with copied route lists, and `s` keeps its old row and its old routes. `server_serve(s)` is charged `Net.Listen, IO` and the slot of `s`, not the row of a route added later.
- A fn type's row is part of the type. A fn value with an effect that the expected row lacks is `E0574 EffectMismatchInFnType`: `apply(logger, 42)` where `apply` takes `f: fn(Int) -> Int` and `logger` does `IO.Log`. A pure fn fits an effectful fn type, and `_` takes any row. A closure or fn that touches a module `let mut` has `State` in its row, so it fits `fn() -> Int ! State` or `! _`, not `fn() -> Int`. In a parameter of a fn type the rule is reversed, and in a type argument (`List[fn() -> Int ! IO]`) the rows must match exactly. Widen the parameter to `! _` (and give the fn `! _`), give a struct a row slot, or remove the effect from the callback.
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

`close`, `enter` and `exit` have the impl-chosen row `! _`: each impl names the effects it performs. A `with` item of a concrete type is charged the row of its impl. A `with t`, or a `t.close()`, through a type parameter can run any impl, so the fn must declare `! _` (E0500 with the help "add `! _`" if it does not). A call of such a fn is charged the impl rows of its type arguments:

```blink
type Log { name: Str }

impl Closeable for Log {
    fn close(self) ! IO.Print { io.println("closed {self.name}") }
}

fn shut[T: Closeable](t: T) ! _ { t.close() }

fn main() ! IO.Print {
    shut(Log { name: "a" })  // charged Log.close's row: IO.Print
}
```

Hook: `with on_panic(f)` in main's body, once, f: fn(PanicInfo) -> Never. PanicInfo { message: Str, file: Str, line: Int? }. `PanicInfo` is a type of `std.panic`: write `import std.panic.{PanicInfo}` to name it. `with on_panic(f)` and a closure hook `fn(p) {...}` need no import. A qualifier is used only in `q.y`; `panic("x")` stays the built-in after `import std.panic.{PanicInfo}`. Runs at the panic point, nothing unwinds, row charged to main. Not a catch. A panic in the hook gives the default report and exit 101. A hook elsewhere or a second hook is E0565. E0565 labels: `on_panic` is only a `with` item / outside `main` (a closure adds a note) / in a `test` block / a second `on_panic` in `main` / `with on_panic(f) as x` gives no value to bind (span `as x`, help remove `as x`). A binding named `on_panic` hides the built-in; the E0300/E0839 at the item notes the hiding binding. Under `blink test` the hook never runs; test it by calling it directly under mock_env(Map.new()) and assert_panics.

## BlockHandler Trait & Scoped Blocks

Types that implement `BlockHandler` (from `std.traits`) provide scoped enter/exit semantics with an associated `Context` type.

```blink
pub trait BlockHandler {
    type Context
    fn enter(self) -> Self.Context ! _
    fn exit(self, ok: Bool) ! _
}

// Example: database transactions
with db.transaction() {
    db.exec("INSERT INTO users (name) VALUES ({name})")?
    db.exec("UPDATE stats SET count = count + 1")?
}
// auto-commit on success, auto-rollback on error/early exit
```

`self` is passed by value, so `enter()` cannot pass state to `exit()`, and `self.x = ...` in `enter()` is a compile error. Give the value all its state when it is built, and call the builder in the `with` item, so each `with` gets a new value:

```blink
pub fn timer(label: Str) -> Timer ! Time.Read {
    Timer { label: label, start: time.monotonic() }
}

impl BlockHandler for Timer {
    type Context = ()
    fn enter(self) -> () {}
    fn exit(self, ok: Bool) ! Time.Read, IO.Log {
        io.log("{self.label}: {time.monotonic().since(self.start)}")
    }
}

with timer("db_query") { run_query()? }
```

A scoped value must reach exactly one `with`. W0611 `ScopedValueEnteredTwice` warns when one execution path takes a value into two, for example a value built before a loop and entered inside it. A copy of a scoped value is the same value.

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

`Display` (from `std.traits`) is the canonical "make my type printable" trait. You implement **one** method — `fn fmt(self, sb: StringBuilder)` — rendering your value into the given `StringBuilder`. The compiler synthesizes a sealed `fn display(self) -> Str` for every impl (it allocates a fresh `StringBuilder`, calls your `fmt`, and returns the result), so you never write `display()` yourself.

```blink
import std.traits

impl Display for Point {
    fn fmt(self, sb: StringBuilder) {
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

## Standard Library

| Module | Description | Example |
|--------|-------------|---------|
| `std.args` | CLI argument parsing (flags, options, commands) | `import std.args` |
| `std.arena` | Arena introspection: `bytes_used() -> Int ! Arena` returns live bytes in the innermost active `with arena { }` block | `import std.arena` |
| `std.db` | The `DB` effect (`DB.Read`, `DB.Write`) with `Template[DB]` queries, `Stmt`, transactions; no driver: the SQLite driver is the package `blinklang/sqlite` | `import std.db` |
| `std.float` | Float helpers: `is_nan(x)` is `@pure`; `close_to(x, y, tol)` carries an `@ensures` clause. Methods: `x.is_nan()`, `x.close_to(y, t)`. There is no `fabs`: use the built-in `x.abs()`. Float's `==` and `<` are a total order (NaN == NaN, NaN sorts above every other value, -0.0 == 0.0); the built-in `x.ieee_eq(y)` is the IEEE 754 escape, where NaN is unequal to everything | `import std.float` |
| `std.http` | HTTP client and server | `import std.http` |
| `std.io` | Derived I/O combinators. `read_fully(fd: Int, n: Int) -> Result[Bytes, Errno] ! IO.Read, FS.Read, Net.Connect, Net.Listen, State` loops `libc.read_bytes` until exactly `n` bytes are read or EOF (a short read keeps looping; fewer than `n` is returned only at EOF, still `Ok`) | `import std.io` |
| `std.errno` | `Errno` — newtype over `Int` (`pub type Errno { code: Int }`), the error arm of the `*_bytes` syscall wrappers. Read the code with `e.code` | `import std.errno` |
| `std.json` | JSON values and text: `JsonValue` (with `Debug`, `Display`) and `JsonError` (with `path`), `parse(text)`, `stringify(v)`, `pretty(v)`, `encode(x)` for a `Serialize` value and `decode[T](text)` for a type that derives `Deserialize`. The `json_*` node-index functions are removed | `import std.json` |
| `std.libc` | Curated libc syscall wrappers. `Pollfd`, `POLL_EVT_IN/PRI/OUT/ERR/HUP/NVAL` (foreign constants from `poll.h`), `poll(fds, timeout_ms) -> Result[List[Pollfd], Str] ! IO.Read, IO.Print, IO.Log, IO.Eprint, FS.Read, FS.Write, Net.Connect, Net.Listen, State, Time.Sleep` (semantics match `poll(2)`). Binary syscall wrappers returning `Result[…, Errno]`, each with the union of the rows of the calls that can make its fd: `read_bytes(fd, max)` (`! IO.Read, FS.Read, Net.Connect, Net.Listen, State`), `recv_bytes(fd, max)` (`! Net.Connect, Net.Listen, State`) and `getentropy_bytes(n)` (`! Rand`) → `Result[Bytes, Errno]`; `write_bytes(fd, data)` (`! IO.Print, IO.Log, IO.Eprint, FS.Write, Net.Connect, Net.Listen, State`) and `send_bytes(fd, data)` (`! Net.Connect, Net.Listen, State`) → `Result[Int, Errno]` (count written). Errno constants (foreign constants from `errno.h`): `ERR_INVAL`, `ERR_NOTSUP`, `ERR_EXIST`, `ERR_NOTEMPTY`. A short read/write is `Ok` with a shorter `Bytes` / smaller count; only a `-1` syscall return is `Err(Errno { code: rc })` | `import std.libc` |
| `std.net` | TCP and Unix-domain stream sockets: `TcpStream` (made by `tcp_connect`, methods need `Net.Connect`), `TcpListener` and `TcpConn` (made by `tcp_listen` and `TcpListener.accept`, methods need `Net.Listen`), `NetError` (`Timeout`, `ConnectionRefused`, `DnsFailure`, `TlsError`, `InvalidUrl`, `BindError`, `ProtocolError`, `IoError`, `Os(op, code)`, `InvalidAddr(input)`), `tcp_listen(host, port) -> Result[TcpListener, NetError]`, `tcp_connect(host, port) -> Result[TcpStream, NetError]`; `unix_listen(path) -> Result[UnixListener, NetError]` and `unix_connect(path) -> Result[UnixStream, NetError]`; `UnixListener` has `accept() -> Result[UnixConn, NetError]`, `accept_timeout(wait: Duration) -> Result[UnixConn?, NetError]` (`Ok(None)` when no client comes in `wait`; `Duration.ms(0)` checks once, a wait under 1 ms waits 1 ms, a negative wait is `Os("accept", EINVAL)`) and `close()`; `UnixConn` and `UnixStream` have `read_line() -> Result[Str?, NetError]`, `write(data) -> Result[(), NetError]`, `peer_uid() -> Result[Int, NetError]` (the user id of the process at the other end; `Os("peer_uid", ENOTSUP)` on a host with no call for it) and `close()`; each of the three has `is_closed() -> Bool` (`true` once this program closed it through any copy; no I/O; a peer hangup does not change it, and it tells only the state at the time of the call); `unix_peer_uid_supported() -> Bool` tells if the host has that call and needs no effect; `unix_listen` and every `UnixListener` and `UnixConn` call need `Net.Listen`, and `unix_connect` and every `UnixStream` call need `Net.Connect`; `wait_any(items: List[Waitable], wait: Duration) -> Result[List[Int], NetError]` waits until one or more items are ready and gives their indexes in ascending order, or `Ok([])` when `wait` ends first; `Waitable` is `Listener(UnixListener)`, `Conn(UnixConn)`, `Stream(UnixStream)` or `Fd(Int)` (an fd the program made, such as a pipe end); a listener is ready when a client waits, the others when data waits or at a hangup or end of file, and readiness is a level; a negative wait is `Os("poll", EINVAL)`; a handle in the list that this program closed, before or during the wait, or an `Fd` that is not open, fails the whole wait with `Os("poll", EBADF)` (a close during the wait does not end it early): drop the closed handles with `live.filter(fn(c) { !c.is_closed() })` and wait again; the row of `wait_any` is always `! Net.Listen, Net.Connect, State, Time.Sleep` | `import std.net` |
| `std.panic` | `PanicInfo`, the type a panic hook takes | `import std.panic.{PanicInfo}` |
| `std.path` | Path utilities: `path_join(a, b)`, `path_dirname(path)`, `path_basename(path)`, `path_parent(path)` (POSIX `dirname(1)` semantics — strips trailing slashes before walking up) | `import std.path` |
| `std.process` | Process types: `Child`, which `process.spawn(cmd, args)` returns; `process.wait(child)` returns its `ProcessResult` and `process.signal(child, sig)` signals it. `ProcessResult.end: ChildEnd`, `ProcessResult.success() -> Bool`, `ChildEnd`, `LimitKind`, `signal_name(n)`. Signal constants (foreign constants: the target's C headers set each number): `SIGHUP`, `SIGINT`, `SIGQUIT`, `SIGABRT`, `SIGBUS`, `SIGKILL`, `SIGSEGV`, `SIGTERM`, `SIGXCPU` | `import std.process` |
| `std.random` | Random helpers over the `Rand` effect: `shuffle[T](xs) -> List[T]` (Fisher-Yates, a new list) and `choice[T](xs) -> Option[T]` (`None` for an empty list). Call them by their bare names; `rand.shuffle(xs)` is E0505, and its fix calls the helper through `std.random` and adds the import it needs | `import std.random.{shuffle, choice}` |
| `std.semver` | Semantic version parsing and constraints | `import std.semver` |
| `std.testing` | Test helpers: `capture_log`, `capture_print`, `capture_eprint` (handler factories that intercept IO for assertions; `capture_eprint` has type `Handler[IO.Eprint]`, and a panic message does not land in its list); `assert_close(a, b, tol)`, `assert_close_rel(a, b, rel)` (float assertions, panic on NaN / negative tol); `for_each[T](cases: List[(Str, T)], body: fn(T))` (table-driven test helper); `skip(reason: Str)` (skip a test from its body; rejected outside tests as `E0827`); `cleanup(action: fn() -> () ! _) -> Cleanup[! _]` (a `with cleanup(f) { ... }` runs `f` on each exit from the block, normal or by `?`, `return`, an assert failure or `skip()`; the `with` is charged the row of `f`) | `import std.testing` |
| `std.term` | Terminal styling and control: ANSI colors (`red`, `green`, `blue`, etc.), text styles (`bold`, `dim`, `italic`, `underline`, `strikethrough`), background colors, TTY detection and size (`is_tty() -> Bool` and `terminal_width() -> Int` and `terminal_height() -> Int` need `IO.Print`; `is_stderr_tty() -> Bool` needs `IO.Log`; `terminal_width()` and `terminal_height()` give 80 and 24 with no terminal; no handler intercepts them; there is no `term` handle, so `term.width()` is E0505, and E0506 without the import), cursor control (`move_up`, `clear_screen`, `hide_cursor`, etc.) | `import std.term` |
| `std.toml` | TOML parser. `toml_parse_doc(s)` returns a `TomlDoc`: each entry's path segments (`TomlSeg`), value and spans (`TomlEntry`), and each header (`TomlHeader`), the first syntax error (`TomlDoc.error`, a `TomlError` with a `TomlFault`) and each duplicate key or table (`TomlDoc.duplicates`). It reads TOML 1.0. `toml_parse(s)` fills the global store and returns -1 for an error or a duplicate | `import std.toml` |

### Prelude Modules (auto-imported, no `import` needed)

| Module | Functions |
|--------|-----------|
| `std.str` | `str_split`, `str_join`, `str_replace`, `str_lines`, `str_trim`, `str_to_upper`, `str_to_lower`, `json_escape_str` |
| `std.list` | `list_map[T,U]`, `list_filter[T]`, `list_fold[T,U]`, `list_any[T]`, `list_all[T]`, `list_for_each[T]`, `list_concat[T]`, `list_slice[T]` |
| `std.map` | `map_for_each[K: Hash,V]`, `map_filter[K: Hash,V]`, `map_fold[K: Hash,V,U]`, `map_map_values[K: Hash,V,U]`, `map_merge[K: Hash,V]` |
| `std.num` | `parse_int`, `parse_float`, `int_to_str`, `float_to_str` |
| `std.sb` | StringBuilder extensions |
| `std.bytes` | Bytes type operations |
| `std.time` | Duration/Instant constructors and methods; `Monotonic` (`time.monotonic()`, `Monotonic.from_offset(d)`, `b.since(a) -> Duration`) |
| `std.traits` | Core traits: `Closeable`, `BlockHandler`, `Sized`, `Contains`, `From[T]`, `Into[T]`, `TryFrom[T]`, `TryInto[T]`, `ConversionError`, `StrOps`, `ListOps`, `MapOps`, `SetOps`, `BytesOps`, `StringBuildOps`, `Joinable`. `Sized` is the canonical length / emptiness trait — `Str`, `List`, `Map`, `Set`, `Bytes`, and `StringBuilder` all provide it (uniform `.len()` / `.is_empty()`). |

Run `blink doc <module>` for full documentation (e.g. `blink doc std.args`).
Run `blink doc --list` to list available modules.

## Gotchas

- `{}` is NOT an empty map — use `Map.new()`. `{}` in expression position is a compile error. Similarly, use `Set.new()` for empty sets.
- `fs.read`, `fs.write`, `fs.list_dir`, `fs.stat` and `fs.delete` return a `Result` — add `?` or match on it
- `process.run(cmd, args)` returns `Result[ProcessResult, ProcessError]`; `r.out` is stdout and `r.success()` tests for a clean exit
- `process.spawn` gives `Err` EAGAIN when too many children are not yet waited: wait on every `Child` you spawn. EMFILE comes at about 510 children at `ulimit -n 1024`: raise `ulimit -n`
- No `return` needed for last expression in function body
- `match` must be exhaustive — cover all variants or use `_ =>` wildcard
- An arm that the unguarded arms above it already cover is warning `UnreachableArm` (W0710): an arm after `_`, or a repeated variant, `true`, `false` or literal. Remove it or move it above. It never reports a live arm and may miss a dead one
- List patterns in `match` ALWAYS need a wildcard `_` or rest `...` arm — finite patterns can't cover unbounded lists
- `(0..3) == (0..=2)` is `false`: `==` on ranges compares start, end and kind (`..` or `..=`), not the elements. Collect both sides to compare elements: `let a: List[Int] = (0..3).into_iter().collect()`. `Range[T]` is `Eq` for every `T`, and `Debug` and `Clone` when `T` is. It has no `Hash` (E1400 as a `Map` key or `Set` element), no `Ord` and no `Display` (E0523).
- A range with no end or no start (`0..`, `..5`) is E1100. `0..<n` gets a fix and `0...n` gets help. `0..1..2` is E1141. `@derive(Hash)` or `@derive(Ord)` over a `Range` field is E1401.
- `let mut` required for any variable you want to reassign. In a pattern, `mut` goes on each name: `let (mut x, y) = pair`, not `let mut (x, y) = pair`
- Function args separated by commas in calls, but by newlines in multi-line definitions
- `assert`, `assert_eq`, `assert_ne` only available inside `test` blocks and debug mode
- `assert_panics { ... }` (and `assert_panics(matching: "substr") { ... }`) is a compiler-recognized, test-only block assertion that passes only if its body panics — valueless and non-nestable
- A test body returns () for `return`, with or without `?`. `return` and `return ()` end the test as a pass. `return 5`, `return Ok(())` and `return Err("x")` are E0300. `return panic("x")` fails the test. To fail a test, use assert, panic or `?`. A `return` in a closure uses the closure's own type.

## Build & Run

```sh
build/blink build src/main.bl     # compile to build/main
build/blink run src/main.bl       # compile + run

# The entry point is a top-level `fn main` in the file you name (§6.7.7). A `main` in an
# imported module, or a method named `main`, is not it. With no entry point:
#   build compiles every module, writes no binary (and removes an old one at the output
#   path), prints `note: no fn main; compiled as a library, no binary written` on stderr
#   and exits 0. --strict does not change that.
#   run stops before the compile with `error: no fn main in x.bl; nothing to run`, exit 2.
#   Both add `help: did you mean \`main\`?` when a top-level fn is one edit from `main`
#   (`mian`, `Main`, `amin`, `mains`). check and test do not change.
#   build --json writes the note on stderr, as every build diagnostic, one line {"severity":"note","kind":"no_entry_point",
#   "message":...,"help":...}; stdout gets {"status":"ok"} with no "output". run --json writes
#   {"usage_error":{"kind":"no_entry_point","message":...,"help":...}} on stdout.
build/blink test                    # discover + run all test blocks
# `blink test` makes the test build. No other command makes one, so every other build,
# with any option, leaves out `test` blocks. Every build still typechecks each test body.
build/blink check src/main.bl     # no binary; a clean check promises the build (exit 0, 1, or 101 = compiler bug)
build/blink fix src/main.bl       # apply the machine-applicable fixes of its diagnostics
build/blink fmt src/main.bl       # format in place
build/blink doc --list              # list available stdlib modules
build/blink doc std.args            # print module documentation
build/blink doc std.json --json     # module docs as JSON
build/blink audit src/main.bl     # FFI audit report
build/blink update                  # update deps + blink-version in blink.toml

# Output format: --format json prints what --json prints; human is the default.
# check, build, fmt, run and test take it. --json beside another --format value is an error.
# A check --json diagnostic can carry "fixes": fixes in order, preferred first. Each has
# description, applicability ("machine-applicable" or "suggestion") and edits. blink fix applies
# the first machine-applicable fix of a diagnostic. E0319 lists `..` first, then `f: _` (a suggestion).
build/blink check src/main.bl --format json

# blink test --json: one JSON object per line (§8.10.5). "record" is "test" (one per test, as
# it ends), "file" (one per file) or "run" (last). Ignore a record value you do not know.
# Test status: passed | failed | panicked | skipped. A summary has total, passed, failed,
# panicked, skipped, duration_ms. File outcome: ran | build_failed (with diagnostics, all-zero
# summary) | aborted (one of signal, exit_code, limit + its limit_* key, or diagnostics: one diagnostic for a runner fault, E0856 or I0016; running when known).
# The run line adds files: total, ran, build_failed, aborted. Exit 1 when failed + panicked +
# build_failed + aborted > 0; exit 2 on a usage error, with no lines. A directory with no test file (a .bl file with a test block) and a path that does not exist are usage errors; a file you name is taken as given.
# A file the front end accepts can fail a later step; it then has one diagnostic for the step:
# I0017 the generated C did not compile (ice), E0857 the link failed, E0858 a native dependency
# did not build. Its notes hold the tool's output (cut at 200 lines, the last note says so).
# blink build and blink run give the same diagnostics; I0017 and other I-codes exit 101, the others exit 1.
# E0859 a header that an @ffi declaration names is not on the host: the build tests each header
# before the unit compile, at the @ffi line, exit 1. blink check reads no header.
# E0861 a call that an @ffi declaration gives does not compile against the prototype in its header:
# the build tests each call after the header test, before the unit compile, at the @ffi line, exit 1.
# It names each failing slot, and gives a help only when a probe proves the fix.
# I0018: a test build failed and printed no diagnostic. I0021 CompilerPanic: a panic in blink or blinkc (exit 101).
build/blink test --json
# Human output: dots, then BUILD FAILED <file> and its diagnostics, ABORTED <file> and how it
# ended, and the output of a failed file (of every file with --verbose). The summary line:
#   2 passed, 0 failed (of 2); 1 file did not build, 2 files aborted

# blink test runs each test binary with limits (§8.10.7). A flag beats [test] in blink.toml,
# which beats the default. Only the timeout is on by default (10m); none turns a limit off.
# Every value needs a unit (ms s m h; K M G); 0 is not a limit. A bad value, or a memory or
# process limit with no delegated cgroup v2, is a usage error: exit 2 before any build.
# A binary past a limit prints ABORTED, the limit and a help: line, and the run exits 1.
# The build steps run with no limit.
build/blink test --timeout 30m --memory 2G --processes 1024
#   blink.toml:  [test]
#                timeout = "30m"
# [test] takes timeout only. Any other key (memory = "2G" too) is W1002 and sets no limit.

# Default builds (no mode flag) compile the C at -O1
build/blink build src/main.bl

# Release builds (optimized with -O2)
build/blink build src/main.bl --release
build/blink build src/main.bl -R

# build, run and test compile one C unit per module by default, in parallel and
# cached one object per unit, so an edit recompiles only the units it changed.
# --jobs N (or BLINK_JOBS=N) caps the units compiled at once; the default is
# the CPU count.
build/blink run src/main.bl --jobs 4

# One C unit for the whole program, to bisect a per-module bug. A flag beats
# BLINK_PER_MODULE (0 or 1), which beats the default. --per-module asks for the
# default by name.
build/blink build src/main.bl --no-per-module
BLINK_PER_MODULE=0 build/blink test tests/main_test.bl

# Cross-compilation (single target)
build/blink build src/main.bl --target linux
build/blink build src/main.bl -T macos-arm64

# Multi-target builds (compile to C once, link per target)
build/blink build src/main.bl -T linux -T macos-arm64
# Produces: build/main-linux, build/main-macos-arm64

# Combined
build/blink build src/main.bl --release -T linux -T macos-arm64
# Aliases: linux, linux-arm64, macos, macos-arm64, macos-amd64
# Also accepts raw zig target triples: x86_64-linux-gnu, aarch64-macos, etc.
```

### Emit modes (`--emit`)

`blink build --emit <mode>` selects the output shape:

```sh
# Default: emit a linked native binary.
build/blink build src/main.bl

# Emit a single monolith C file (build/main.c). Use this to inspect
# generated C, or to bisect a codegen regression against one TU.
build/blink build src/main.bl --emit c

# Emit one .c per program module into a directory, with the headers each
# unit includes (blink.types.h, <m>.h, <m>.priv.h). The output target is a DIRECTORY:
# pass it as the second positional, or via -o.
build/blink build src/main.bl --emit per-module-dir build/main_modules
build/blink build src/main.bl --emit per-module-dir -o build/main_modules

# Link the per-module set with a pinned (sorted) link order:
cc -o build/main_modules/bin $(ls build/main_modules/*.c | sort) -Ibuild -lm -lgc
```

`per-module-dir` is the documented surface for per-module emit. Each module
`.c` includes the headers of the symbols it names so cross-module calls and
typedefs resolve; the entry module owns runtime globals and every other module
externs them. The legacy hidden `__emit-per-module <file.bl> <outdir>`
subcommand still works as a deprecation alias for one release. See
`docs/build/per-module-o-default.md` for the rationale and for how the default
build uses per-module units.

### Compiler Daemon

The compiler daemon is a background process that keeps checked programs in memory, watches their files and rechecks a program when one of its files changes. A project has one daemon; its socket is in `.blink/` at the project root. While it runs, `blink check`, `blink query`, `blink build` and `blink run` use it. When it cannot serve a build or run (its compiler, environment or settings differ from the client's), the command builds cold, with the same result.

```sh
# Start the daemon for the project that holds this entry file
blink daemon start src/main.bl
blink daemon start src/main.bl --max-entries 4   # entry files kept checked at once (default 8)

# Status and stop take no file argument
blink daemon status      # uptime, memory, graph size
blink daemon stop

# These commands use the daemon when it runs:
blink check src/auth.bl  # incremental recheck
blink query src/auth.bl  # symbol lookup from the cached index
blink build src/main.bl  # warm build; falls back to a cold build
blink run src/main.bl
```

Start the daemon at the start of an edit session to get faster checks and builds.

### Debugging & Inspection Flags

```sh
# Debug builds (debug_assert enabled, -g -O0)
build/blink build src/main.bl --debug
build/blink build src/main.bl -d

# AST dump (JSON) — inspect parsed syntax tree
build/blink ast src/main.bl                    # full AST as JSON
build/blink ast src/main.bl --imports          # resolve imports, show merged AST
build/blink ast src/main.bl --node 42          # dump subtree for node ID 42

# Compiler phase tracing — trace lex/parse/typecheck/codegen phases
build/blink build src/main.bl --blink-trace all
build/blink build src/main.bl --blink-trace parse    # single phase

# Treat warnings as errors
build/blink build src/main.bl --strict
```

### Runtime Execution Tracing (`--trace`)

Writes NDJSON to stderr: one line for each function enter and exit, `let mut` change, effect operation and `trace.log` call whose channel is on. In a program that is not built with `--trace`, user code has no trace code, and an effect operation called from std code reads one flag.

```sh
# Trace everything
build/blink run app.bl --trace

# Filter by function, module, or depth
build/blink run app.bl --trace=fn:parse_expr
build/blink run app.bl --trace=fn:Point.norm            # one method
build/blink run app.bl --trace=fn:main.main.fn@11:25    # one closure
build/blink run app.bl --trace=module:parser,depth:2    # AND with ,
build/blink run app.bl --trace=fn:skip_ws+parse_block   # OR with +

# Filter by event type
build/blink run app.bl --trace=event:enter+exit          # only enter/exit
build/blink run app.bl --trace=event:effect              # only effect operations
build/blink run app.bl --trace=event:state               # only state changes
build/blink run app.bl --trace=event:note                # only trace.log notes

# Filter by effect or state variable
build/blink run app.bl --trace=effect:FS.Write
build/blink run app.bl --trace=state:count

# A binary built with --trace reads BLINK_TRACE only; unset traces every call
build/blink build --trace app.bl -o app
BLINK_TRACE=fn:parse_block ./app
```

- Only `--trace` makes `blink run` build traced. `BLINK_TRACE=all build/blink run app.bl` builds an untraced program and prints a note that says to use `--trace`.
- `blink run --trace=<filters>` gives the program `BLINK_TRACE=<filters>`. A bare `--trace` gives `all`. `BLINK_TRACE=1` is not a value.
- `fn:` matches a frame name, or its last whole dot segments: `fn:norm` and `fn:Point.norm` both match `geo.Point.norm`. `effect:` matches the effect or a parent, by whole segments, with or without the module: `effect:Log` matches `main.Log.Out`. `module:` and `state:` match the exact name.
- Frame names: `module.function`, `module.Type.method` (`module.Trait.method` for a trait default that an impl leaves out, as `module` is the trait's module), `<frame>.fn@L:C` for a closure, `<frame>.handler@L:C.<EffectPath>.<op>` for a handler body, `module.<EffectPath>.<op>` for a default body. A std fn is not a frame: its effects and calls are credited to the user frame that called it.
- A bad filter (an unknown key, an empty value, `all` beside another item, a `depth:` value that is not ASCII digits, an unknown event type) is a usage error: exit code 2 before `main` runs. `blink run` finds it before it builds.
- Under `blink run`, a `fn:`, `module:`, `effect:` or `state:` value that matches no name of the program is the same error, as in ``error: bad --trace value "fn:ad": no function named `ad`; did you mean `add`?``. A traced binary that you start yourself does not check names; a name that matches nothing gives an empty trace.
- There is no event limit. If the reader of the trace closes the stream (`./app 2>&1 | head -1`), the program stops tracing and runs to its own end.

Trace event types:

| Event | Fields | Description |
|-------|--------|-------------|
| `enter` | `span`, `args` | Function entry with source location and arguments |
| `exit` | `duration_us`, `return` | Function exit with duration and return value |
| `effect` | `effect`, `op`, `args` | One event for each dispatch, before the handler body enters. `effect` is the effect path (`IO.Print`; a user effect has its module: `main.Log.Out`). `op` is the call as written (`io.println`). `args` has every parameter by its declared name |
| `state` | `var`, `op`, `value` | A change to a `let mut` binding. `op` is `assign`, or the name of the mutating method (`push`). `value` is the whole binding after the change. The first binding gives no event |
| `note` | `channel`, `msg` | A `trace.log` call whose channel is on. `event:note`, `fn:`, `module:` and `depth:` apply to it; `effect:` and `state:` never select it. `channel` is never cut |

All events include: `ts_us`, `event`, `fn`, `module`, `depth`. A value is its `Display` text, else its `Debug` text, else `<TypeName>`. Values longer than 200 characters are cut, with `"truncated":true`.

### Trace Notes (`trace.log`)

`trace.log(channel: Str, msg: Str)` is a built-in call with no row: a fn that calls it declares nothing, and no handler sees it (a `capture_eprint` list does not get the line). With its channel on, and with no `--trace`, it writes `[trace:<channel>] <msg>` to stderr, in program order with the other stderr writes of the thread. Under `--trace` it writes a `note` event in place of that line, with the frame of the call, so each stderr line stays JSON. A call with no traced frame on its thread, such as one directly in a module `let` block, writes no event.

```blink
fn lower(id: Int) -> Int {
    trace.log("mono", "lower {id}")
    id + 1
}
```

```sh
BLINK_TRACE_CHANNELS=mono ./app        # [trace:mono] lower 4
BLINK_TRACE_CHANNELS="walk, mono" ./app
BLINK_TRACE_CHANNELS=all ./app         # every channel
```

```json
{"ts_us":40,"event":"note","fn":"main.lower","module":"main","depth":1,"channel":"mono","msg":"lower 4"}
```

- The program reads `BLINK_TRACE_CHANNELS` once, when it starts; a later `env.set_var` changes nothing. It is separate from `BLINK_TRACE`.
- The value splits on `,`. Each item is trimmed of ASCII space and tab, an empty item is skipped, and an item matches a channel by exact text (case counts). `all` in any place turns on every channel. No value gives a warning.
- `msg` is not evaluated when the channel is off, so a `msg` that panics panics only with the channel on. The channel argument is always evaluated. Only the channel decides this: under `--trace`, a filter that leaves the note out still runs `msg`.
- `msg` is lazy and may only read state; anything else is E0566. It may read a module `let` or `let mut` directly and call fns with an empty row; a write, a call of a fn with a row, a call of a fn that reads or writes a module `let mut`, and a handler operation such as `env.cwd()` are `TraceMessageEffect`. Compute such a value before the call.
- A trace call keeps no code alive: if the compiler drops an unused call to a fn with an empty row, that fn's lines do not appear.
- A fn, parameter or local named `trace` hides `trace.log` in its own scope, and `trace.log` there is a method call on it (E0505 if it has no `log`). A `pub fn trace` in another module does not hide it: with `import a`, `trace.log` is the built-in and `a.trace` is the fn. `trace` alone is no value.

### Low-level Compiler Flags (blinkc)

```sh
build/blinkc src/main.bl output.c              # compile to C
build/blinkc src/main.bl output.c --dump-ast    # dump AST during compilation
build/blinkc src/main.bl output.c --stats       # print compilation statistics
build/blinkc src/main.bl output.c --debug       # debug mode
build/blinkc src/main.bl output.c --emit blink   # emit formatted Blink (formatter)
```

## Arena

Opt-in bump allocation via the `! Arena` effect. See spec §5.2 / §5.2.1 for the
full semantics; this topic covers the one rule you cannot derive from prose:
**handler composition order around `arena`**.

### The `! Arena` effect marker

Functions that allocate into the caller's arena carry `! Arena` in their
effect row:

```blink
fn build_node(x: i32) -> Node ! Arena {
    Node { value: x, next: none }   // allocated in caller's arena
}
```

Callers inside `with arena { }` satisfy the effect automatically. Callers
outside must either propagate the effect (by carrying `! Arena` themselves)
or wrap the call in `with arena { }` so the allocation has a target.

**Lint W0701** warns when `! Arena` is redundant — e.g. a function whose body
is a single `with arena { }` already captures the effect at the block level,
so the outer signature doesn't need it.

### When to reach for `with arena { }`

Wrap a hot path where GC pressure is measurable and all transient allocations
can die at the same program point:

```blink
let summary = with arena {
    process_batch(items)   // allocates freely inside; freed at `}`
}
```

The block is an expression. Its tail value is deep-copied (promoted) into the
next allocator out — the **nearest enclosing arena** if one is active,
otherwise the **GC heap**. Allocations not reachable from the tail are freed
in one shot at `}`.

### Execution timeline: `with h1, arena, h2 { body }`

Blink composes `with` handlers left-to-right on entry, right-to-left on exit
(standard LIFO). The arena is just another `BlockHandler`, so the rule that
matters is **positional**: anything right of `arena` runs its `exit()` before
promotion; anything left runs `exit()` after.

Timeline for `with h1, arena, h2 { body }`:

1. `h1.enter()`
2. `arena.enter()` — snapshots `__blink_current_arena` (the promotion target)
3. `h2.enter()`
4. `body` executes; produces `tail` allocated inside the inner arena
5. `h2.exit(ok)` — **pre-promotion**: `tail` still points into the inner arena
6. `blink_9promote_<T>(tail, snapshot_target)` — deep-copies `tail` into the
   allocator captured at step 2
7. `arena.exit(ok)` — restores TLS, destroys the inner arena
8. `h1.exit(ok)` — **post-promotion**: observes the promoted `tail`

**Rule of thumb:** handlers **right** of `arena` see pre-promotion state;
handlers **left** see post-promotion state. Position in the `with` clause =
position in the teardown timeline.

### Worked example

```blink
// `logger` logs the final promoted value. `trace` records the raw
// in-arena shape before it's deep-copied out.
fn main() {
    with logger, arena, trace {
        let tmp = [1, 2, 3]
        tmp                       // tail expression
    }
    // trace.exit saw `tmp` as an arena-local list.
    // logger.exit saw `tmp` after promotion into the GC heap —
    // .len() etc. read through a freshly-walked copy.
}
```

If `trace` tried to stash a reference to `tmp` past `arena.exit()`, that
reference would dangle — which is why `! Arena` escape analysis exists
(`E0700`). Handlers **left** of `arena` are the safe place to retain the
result, because by the time their `exit()` runs, the value has already been
copied out.

### Nested arenas

Each `with arena { }` snapshots its own outer target at `enter()`. Inner
tails promote into the outer arena; the outermost block promotes into the
GC heap. No handler-stack walk, no extra TLS slots — see spec §5.2.1 pt 4.

### Nested closure captures

Closure-typed tails whose captures include other closures (or arena-allocated
values reachable through those closures) now promote correctly. Each
`blink_closure` carries a per-capture type-descriptor table; the generated
`blink_9promoteclosure_<Mangled>` walks it and recurses structurally, so a
closure capturing a closure capturing a list-of-records deep-copies in one
pass. See `decisions/arena-nested-closure-capture-promotion.md`.

### Early exits

`return expr` and `expr?` inside `with arena { body }` promote `expr` into
the same target the tail would have used, then run `arena.exit(false)` (which
still destroys the inner arena), then propagate. See spec §5.2.1 pt 2.

### Diagnostics

- `E0700 ArenaValueEscapes` — value allocated in the block reaches a
  non-promotable position (closure capture, field store on an outside
  target, argument to a non-arena-local parameter, etc.). E0700 prints the
  resolved promotion target (`GC heap` or `outer arena`) so nested-arena
  escapes are debuggable.
- `E0701 ArenaTypeContainsCycle` — a type crossing the boundary holds a
  value of its own type; the walker cannot copy it into another allocator.
  The compiler checks a crossing type with no type parameter in the body. It
  checks a generic arena helper at each call, with the concrete type, so
  `keep(fn() { 7 })` passes and `keep(fn() { Node { … } })` fails. The error
  points at the first call with no type parameter. A note names each generic
  call on the way, the arena line and the field that closes the cycle:

  ```
  error[ArenaTypeContainsCycle]: `Node` leaves the arena as `T`, and `Node` holds a value of its own type
    --> main.bl:30:13
     |
  30 |     let n = wrap(fn() { Node { v: 1, next: None } })
     |             ^
    note: required by `keep[T]`, called at main.bl:9:5
    note: `T` leaves the arena in `keep`, at main.bl:5:18
    note: `Node` holds itself through field `next: Option[Node]`
    help: build this value outside the `with arena { }` block, or return a part of it whose type does not hold itself
  ```
- `E0702a ArenaClosureTailNonLiteral` — the tail evaluates to a closure whose
  origin isn't a closure literal bound in this block (e.g. returned from a
  call, or reassigned through a variable). Fix: construct the closure outside
  the `with arena { }` block, or bind it via
  `let f = fn(…) { … }` immediately inside the block.
- `E0702d ArenaClosureUnsupportedCapture` — a closure-tail capture is of a
  kind the descriptor walker can't materialize. Rare after the nested-closure
  capture work (see "Nested closure captures" above); fix by constructing the
  closure outside the arena block.

See §5.2.1 "Expression-form semantics" point 3 for the spec cross-reference.
