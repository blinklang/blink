# Blink Language Topics

Run `blink llms --topic <name>` to print the sections whose title holds the name. Run `blink llms --list` to list every title.

## Install

**Binary** (Linux/macOS): download from [GitHub Releases](https://github.com/blinklang/blink/releases/latest) and place on PATH.

**Docker**:
```
docker pull ghcr.io/blinklang/blink:latest
docker run --rm -v "$PWD":/workspace ghcr.io/blinklang/blink run myfile.bl
```

Tags: `latest`, `0.66`, `0.66.0` (semver). Image is `debian:bookworm-slim` with `gcc`, `zig`, `blink`, and `libgc-dev`.

## FFI (Foreign Function Interface)

Blink can call C functions via the `@ffi` annotation and `Ptr[T]` type.

## @ffi Annotation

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

## @ffi let (foreign constant)

```blink
@ffi("SIGBUS", header: "signal.h")
pub let SIGBUS: Int
```

A bodyless `@ffi` `let` is a constant that the target's C headers set (`SIGBUS` is 7 on Linux and 10 on macOS). The type is `Int` or a sized integer, never `mut`, and `header:` is required (`E0853`, `E0854`). No `@trusted` is needed. `blink check` sees the type only; `blink build` checks that the name is an integer constant that fits, for the target (`E0855`). A `let` with no initializer and no `@ffi` is `E1140`.

Where it works: a function body, a guard, a module-level `let` as a bare name or a list/tuple/struct/variant element (`let FATAL = [SIGSEGV, SIGBUS]`), and a keyword default as a bare name (`fn stop(c: Child, *, sig: Int = SIGTERM)`). Where it does not: `const X = SIGBUS` (`NonConstExpr`), a range-pattern bound (`E0323`), a struct field default (`NonConstExpr`), and an operator over it in a module-level `let` (`let W = A | B` is `E1129`; compute it in a fn).

## @trusted Audit Marker (ffi)


```blink
@trusted(audit: "SEC-101")
@ffi("c", "malloc")
fn malloc(size: Int) -> Ptr[Int] ! ()
```

An `@ffi` fn is never `pub`, also with `@trusted` (`E0801`): wrap it in a `pub fn`. `@trusted(audit: K)` marks an FFI function as audited for safety. The `audit:` key is required: a bare `@trusted` or an empty `audit:` is `E0836`. `K` is not free text: it names a record in the `audits.toml` beside the `blink.toml` found by walking up from the file's own path (§9.1, §10.5); the cwd is never an input. `src/`, `tests/`, `examples/` and `bench/` share that one file. A file with no `blink.toml` above it is in no package and has no records, so each `@trusted(audit: K)` in it is `E0829`; an `audits.toml` beside it does not count, and without `@trusted` `W0800` stays a warning. The record holds the claim (§9.1). Every audit diagnostic names the `audits.toml` it read or says the file is in no package. A record holds only `claim` and `pins`; any other key is `E0830 AuditRecordUnknownKey`. A value of the wrong type is `E0852` and a TOML syntax error is `E1024`. `@allow` and `[lints]` cannot name an audit-gated diagnostic (`W0800`, `W0310`); this is `E0837`. Write `@trusted(audit: ...)` on the function instead. A `@trusted` fn, as an `@ffi` fn, may name `Ptr[T]`, or an `@ffi.struct` that holds a `Ptr`, in its signature; elsewhere that is `E0811`. A pin is `ast1:` plus a hash of the prefix, `K`, the item's parse tree (every annotation except its own `@trusted` tag, in `blink fmt` order) and the `import` lines of the file that bind a name the item uses; `blink fmt` and comments never stale it, and a pin does not cover callee bodies. A pin key is `<module>.<item>` (`db.sqlite.raw_open`, `report.(Show for Thing).show`, `report.test "name"`), or `"tests/db_test.bl".item` in a file outside `src/`. `blink audit pin K` re-pins all carriers of `K` and drops keys with no carrier; `blink audit pin K <key>` pins one item. It scans the package of the working directory, writes `audits.toml`, and refuses (exit 1) on a duplicate key, no carrier, a file that fails to parse, or an item that does not carry `K` (§9.1).

## Ptr[T] Type (ffi)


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

## ffi.scope() Resource Management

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

## @ffi.opaque (C handle type)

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

## @ffi.struct (C struct layout twin)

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

## Bytes.with_ptr and with_mut_ptr (Bytes ↔ Ptr[U8] alias) (ffi)


```blink
@ffi("c", "write")
fn c_write(fd: I32, buf: Ptr[U8], n: U64) -> I64 ! IO

@trusted(audit: "SEND-ALL")
fn send_all(fd: I32, data: Bytes) -> I64 ! IO {
    data.with_ptr(fn(p) -> I64 { c_write(fd, p, data.len().to_bits()) })
}

@ffi("c", "read")
fn c_read(fd: I32, buf: Ptr[U8], n: U64) -> I64 ! IO

@trusted(audit: "READ-SOME")
fn read_some(fd: I32, n: Int) -> Bytes ! IO {
    let mut buf = Bytes.zeroed(n)
    let got = buf.with_mut_ptr(fn(p) -> I64 { c_read(fd, p, n.to_bits()) })
    buf.slice(0, got.to_int())
}
```

A pin is the only sanctioned path from a `Bytes` to a `Ptr[U8]`. Use `with_ptr` when C only reads: C must not write through its pointer. Use `with_mut_ptr` when C writes: it takes `mut self`, so the receiver needs a `mut` root (`E0610`), and the write changes only that receiver, never another name for the same bytes. The closure's `p` is a `Ptr[U8]`, so a pin is legal only inside an FFI region: an `@ffi` or `@trusted` fn body, or a `with ffi.scope()` block (§9.1.1). Outside one, the closure is `E0811`. The closure body pins the buffer and may hold statements. A no-grow check rejects a call on the receiver to a method that the `Bytes` table marks *grows*, `push` and the `write_*_le/be` family (`E0814`); `concat` and `slice` return a new `Bytes` and do not grow. Passing the receiver as an argument is `E0815`. There is no `Bytes.as_ptr()` (`E0817`). For plain syscalls, prefer the `std.libc.*_bytes` wrappers, which need no pointer.

## blink shim init (third-tier FFI escape hatch) (ffi)


```sh
build/blink shim init <name>
```

Scaffolds `vendor/<name>.c`, `vendor/<name>.h`, and `src/<name>.bl` with an unaudited `@ffi` binding (`-> I32 ! ()`) and a safe `pub` wrapper around vendored C. `blink check` warns W0800 until you review the binding and do the review steps the command prints: add a record to `audits.toml`, put `@trusted(audit: "<NAME>-1")` on the binding, and run `blink audit pin <NAME>-1`. The command writes no `@trusted` and does not create `audits.toml`. Use this when neither `std.libc.*` nor `@ffi.struct` covers the case — varargs, signal handlers, packed structs, alignment overrides.

## Native Dependencies (blink.toml) (ffi)


```toml
[native-dependencies]
mylib = { type = "vendored", path = "vendor/mylib.c" }
curl = { type = "system" }
z = { type = "pkg-config", pkg-config = "zlib", libs = ["z"] }
```

The key is the name `@ffi("<key>", ...)` uses. `libs` lists the link names, in link order; it defaults to the key, and a name has no `lib` prefix (`E0844`). A `vendored` entry compiles the named C file into the program. A `system` entry links `-l<name>` for each name and never runs `pkg-config`. A `pkg-config` entry links what `pkg-config --libs <package>` prints on the host (`E0845` when `pkg-config` is missing, `E0846` when the lookup fails). Every entry of the root manifest links.

A cross build (`--target`) links no `system` entry unless it says `link = "dynamic"`, and a `pkg-config` entry needs `libs`: it links the static `lib<name>.a` of each name (`E0821`). The stdlib vendors no C library: a package that needs one, such as `blinklang/sqlite`, declares it in its own `blink.toml`.

## blink audit (ffi)


```sh
build/blink audit src/main.bl          # FFI audit report
build/blink audit --require-all src/main.bl  # exit 1 when an @ffi fn is unaudited or an audit tag does not hold
build/blink audit pin K                # write the pins of record K in audits.toml
```

Lists all `@ffi` calls, their audit status (`@trusted` or unaudited), and pointer operations. The audit typechecks the program first: one that does not compile gets its errors, no inventory and a non-zero exit (§9.1.4).

## Types: Time, Pointer, Template and Errno Rows (types, instant, ptr, errno)

Rows of the type table that the core leaves out.

| Type | Example | Notes |
|------|---------|-------|
| Instant | `time.read()` | Point in time |
| Ptr[T] | `Ptr[Int]` | Raw pointer (FFI) |
| Duration | `Duration.ms(100)` | Time span |
| Template[C] | `t"SELECT * FROM t WHERE id = {id}"` | Template literal (context `C` = `DB`, etc.). Holes are kept apart from the text and reach the handler as values. A plain `"..."` is always a `Str`: a `Template[C]` parameter rejects it (E0310, fix: add the `t`). `Raw(expr)` escapes parameterization. |
| Errno | `Errno { code: rc }` | Newtype over `Int`: a one-field struct (`pub type Errno { code: Int }`, `import std.errno`). The error arm of the libc `*_bytes` wrappers. Read the code with `e.code`. See **Newtypes** below. |
**Newtypes.** A newtype is a struct with exactly one field (`pub type Errno { code: Int }`). It is a new type, distinct from its field type, so `Result[Int, Errno]` cannot confuse the count with the errno. Build it with `Errno { code: 5 }`, read it with `e.code`. There is no implicit conversion in either direction. `type X = Int` is an alias, not a newtype. An alias whose expansion reaches itself (`type A = A`, `type L = List[L]`, `type F = fn(Int) -> F`) is error E0327 CyclicTypeAlias. To make a recursive type, declare a struct: `type L { items: List[L] }`. `@derive`, `@where`, `@invariant`, `@ffi.struct`, `@ffi.opaque` on a type alias are E1110. `@src`, `@deprecated`, `@allow` are legal on an alias and describe the name. `blink fix` deletes the `@derive` line on an alias; to derive, put `@derive` on the struct or enum the alias names, or declare a newtype. Blink has no tuple structs and no `newtype` keyword. Name the field for what it holds; use `value` when nothing better fits. JSON follows struct rules (`{"code":2}`). A variant with the name of its own enum (`type Token { Token(Str), End }`) is error E0518.

## Type Rules: Generics, Bounds and Inference (generics, inference)

- **A call through a generic qualifier that matches two impls is `E0301` at the call.** `Box.from(xs)` and `xs.into()` with `impl[T] From[List[T]] for Box[T]` and `impl[T] From[List[List[T]]] for Box[T]` and `xs: List[List[Int]]` match both impls, and no impl wins by specificity. An expected type picks one (`let a: Box[Int] = Box.from(xs)`, a parameter, a return or a field), as does the impl-qualified head `(From[List[List[Int]]] for Box[Int]).from(xs)`. A later use does not pick, and `Box.from[Int](xs)` stays `E0301`.
- **A keyword default must fit every instance of the parameter type.** The compiler checks it once, at the declaration, with each type parameter abstract: `fn h[T](*, x: T = 3)` is `E0300` at the default, and `x: Option[T] = None` or `xs: List[T] = []` fits. An omitted argument fixes no type parameter, so `g()` with nothing else that fixes `T` is `E0301`; write `g[Int]()`. A field default on a generic type follows the same rule. `[]` is a const only as a keyword or field default; each fill builds a new list, and `const E = []` is an error.
- **Explicit type arguments at a call:** `pair[Int, Str](1, "a")`, `x.method[T]()`, `mod.f[T]()`. A wrong count is `E0303 TypeArgArity`, as is a bare `List` or `Map[Int]`; a method counts only its own type parameters, not its impl's. A list with no call after it (`let f = identity[Int]`) is `E0314 TypeArgsWithoutCall`.
- **A bound on a type declaration (`type S[T: Tr]`) holds wherever a program writes or infers `S[X]`:** annotations, signatures, fields, aliases, impl headers, literals and variant calls. A failure is `E0306` (`E0523` for `Display`). The error points at the type argument when the type is written. It points at the head of a value (`S`, `E.L`) when inference gives the argument, with the note `T := Bad`. Each error carries `note: S declares T: Tr at a.bl:5:8`, in `--json` too, and so does an `E0306` at a call. The compiler adds no bound: `fn f[U](s: S[U])` is `E0306` at `U`, with the fix `[U: Tr]`, and `S { v: u }` with `u: U` is `E0306` at `S` with `T := U`. Each binder and trait reports once, and the rest of `f` then reads `U` as `U: Tr`. An argument that holds `U`, such as `S[Bx[U]]`, is judged through the impls that hold for it: with `impl[X: Tr] Tr for Bx[X]`, it is `E0306` at `Bx[U]` for `U`, with the fix `[U: Tr]`, as at a call. With no impl of `Tr` for `Bx`, it is `E0306` at `Bx[U]`, with no fix. In a trait, `S[Self]` needs the supertrait: `trait Q: Tr`. In `impl Q for Bad`, `S[Self]` is `S[Bad]`. Each site with a failing argument gets its own error.
- **`E0324 InstantiationCycle`.** A generic fn or type that needs a larger copy of itself, for example `fn r[T](x: T, n: Int) { r[List[T]]([x], n - 1) }` or `type P[T] { Node(p: P[(T, T)]) }`. It is an error even if unused, and `n` plays no part. Repair with a recursive type: `type Nest[T] { One(v: T), Many(items: List[Nest[T]]) }`.
- **Method type parameters.** A method may declare its own type parameters: `fn m[U](self, ...)` in a trait, impl or default method. One instance exists per (impl binders, method binders). Brackets after a method name fill only the method's own binders: `c.m[Int]()`, `Tr.m[Int](c)`. A wrong count is E0303. An impl method repeats its trait method's binder list: same count, same position, same bounds, names may differ. A mismatch is E0906. An unfixed binder at a bare call is E0301, and the help prints the receiver. W0604 on a trait method binder fires only on a `final` default. No two type binders in scope share a name (E0326).
- **`E0325 InstanceLimit`.** The program needs more than 1,048,576 total weight of generic instances. An instance weighs 1 plus the nodes in its type arguments. No flag changes the limit.
- **A call from a fn to itself follows the rule of any other call.** `r([], n - 1)` in `fn r[T]` is `E0301`; write `r[T]([], n - 1)`.
- **A polymorphic impl proves each supertrait under its own bounds.** `impl[T] Ord for H[T]` is `E0911` when `H[T]` is `Eq` only where `T: Eq`: write `impl[T: Eq] Ord for H[T]`. `T: Ord` also passes, because it gives `T: Eq`. The compiler adds no bound you did not write. A derived supertrait impl counts, with the bounds `@derive(Eq)` would carry.
- **An undeclared type name is `E0507 UnknownType`.** A user type named `Tuple`, `Fn` or `Self` is `E0524 ReservedTypeName`.
- **`Self` in an impl header is `E0569 SelfOutsideTraitOrImpl`.** The `Self` of an impl binds at the `{` of its body. So the trait, the target, the type arguments of both, the binders with their bounds and the `where` clause cannot write it: `impl Tr for Box[Self]`, `impl From[Self] for Point` and `impl Tr for Point where Self: Eq` each get one E0569 at the `Self`. Write the type: `From[Point]`, `where Point: Eq`. A trait header keeps `Self`: `trait Sub: Tg[Self]`.
- **`Self` heads a value path or a pattern as the impl's type.** In an impl body, `Self.V`, `Self.V(..)`, `Self.V { .. }`, `Self { .. }`, `Self.f(..)` and a `Self.V` or `Self { .. }` pattern compile as the same text with the type name does, and get the same errors. A local or a type parameter with the type's name does not change what `Self` names. In a trait default body `Self` is abstract, so each build form and each `Self`-headed pattern is `E0570 SelfShapeInDefaultBody`, one error at the `Self` token. `Self.f()` there is legal when the trait declares `f`.

## Type Rules: Patterns and Variants (patterns, variants)

- **A variant that its enum does not declare is `E0547 NoSuchVariant`**, in a pattern at any depth (`Somee(v)`, `Some(Somee(v))`, `K.Zed`) and in a qualified construction (`K.Zed`, `K.Zed(1)`, `K.Zed { .. }`). The help names the nearest variant, or lists the variants. A qualified `Q.V` where `Q` is not an enum (`Int.Zed`, `Point.Zed`, `List.Zed(v)`) is also `E0547`, whatever the scrutinee type. A qualified variant of another enum, or a struct pattern of another struct, is `E0300`; so is a qualified enum pattern or a struct pattern on a type parameter. An arm with a bad pattern covers nothing; when it has no guard, the match gets no `E0004`. It gets no `UnreachableArm` either.
- **In a `match` arm pattern, the name before `as` does not start with an uppercase letter.** `Red as Green =>`, `MAX as m =>` and `Whole as Shape.Circle(r) =>` are `E0560 UppercaseBinder`, and the arm is a bad arm. To bind the value, write a lowercase name: `red as Green`. To compare with a constant, write a guard: `m if m == MAX =>`.
- **In `Name { .. }`, the type at the pattern position decides what `Name` is.** On an enum with a variant `Name`, it is that variant, also when a struct `Name` is in scope. On a struct, it must be that struct, so `Point { x, .. }` on a `Point` and `let User { name, .. } = u` are struct patterns, and a struct name need not start with an uppercase letter. A typo (`Pointt { .. }` on a `Point`) is `E0507 UnknownType`; another struct, or a struct that is no variant of the enum, is `E0300`. `Enum.Name { .. }` always names the variant.
- **A literal pattern can be negative; a `Float` literal cannot be a pattern.** `-1 =>` and `-128..=-2 =>` are valid, with no parentheses (`(-1)` is not a pattern). A `Float` literal, as a pattern or as a range bound, is `E0322 FloatLiteralPattern`: write a guard, `x if x == 0.5 =>`. A range bound is an integer or `Char` literal, or the name of a `const` (`0..=MAX`, `limits.MAX`). It is never an expression: `0..=MAX + 1` is `E0323 RangeBoundNotConst`. `MAX =>` alone is still `E0308`. A foreign constant (`@ffi let`, see the `@ffi` section) is not a `const`: as a bound it is `E0323`, and the help says to use a guard.
- **A variant name starts with an uppercase letter; a function after `T.` does not.** `type Shape { circle(Float) }` is `E0555 LowercaseVariant` (also `_x` and a caseless first letter: write `Circle`). `fn Conn.New()` is `E0556 UppercaseTypeScopedFn` (write `fn Conn.new()`). So in a pattern a bare lowercase name with no payload always binds, and `zed(1)` is `E0547` on an enum. In an expression `K.Upper` is a variant or a constant (a miss on an enum is `E0547`), and `K.lower` is a function or a constant, never a variant.
- `K.zed` or `K.zed(1)`, where the type has no such member and the name does not start with an uppercase letter, is E0505 (UnresolvedMethod): 'no member `zed` on type `K`', span on the member. A module path `m.nope` has the same head and span. The help names the nearest function, constant or variant. A fix is offered only when the edited site type-checks, the payload forms agree, and one candidate is nearest. A struct field gets a note: read it on a value (`p.x`). An uppercase member (`K.Zed`) stays E0547, and its help lists the type-scoped constants.
- `K.A { }` or `K.A { x: 1 }` on a unit variant is E0300 (TypeError): 'variant `A` has no payload, and the literal has braces', span on the braces, and a label in them gets no other error. The help writes `K.A`. A fix is offered only when the braces are empty and `K.A` type-checks at that place. `K.A()` is 'variant `A` takes no arguments' (E0321 VariantArgumentCount), span on `()`, help only.
- **A paren payload constructs only a variant declared with `( )`.** On a variant declared with `{ }`, `Shape.At(1, 2)`, `Shape.At(x: 1, y: 2)` and a mixed payload are `E0300` (one error, whose help writes `Shape.At { x: 1, y: 2 }`). A brace literal builds a `{ }` variant and a `( )` variant whose fields all have names (`Shape.Circle { radius: 1.0, tag: 3 }`). A brace literal on `Pair(Int, Int)` is `E0525`, and the help writes `Shape.Pair(1, 2)`.
- **A wrong argument count on a variant is `E0321 VariantArgumentCount`**, for `Some`, `Ok`, `Err`, `None` and user variants (`E0300` stays for a wrong argument type). A variant with fields gets a `note:` that lists them; a variant with no payload takes no arguments (`Shape.Dot(1.0)`: remove the parentheses). `Ok` takes one argument: the unit success is `Ok(())`. `Ok()` at `Result[(), E]` is an error with the machine-applicable fix `Ok(())`; `Ok()` at any other success type is an error with no fix. `let r = Ok()` is E0321 only, not E0301. Before 1.0 a new error has no warning release (§8.16.1).
- **A struct or variant brace pattern gets the same label checks.** An unknown label is `E0525 NoSuchField` (the fix for a punned `yy` is `y: yy`), a label twice is `E0316 DuplicateField`, and fields left out with no `..` are `E0319 PatternMissingRest` (the fix adds `..`). `E0525` and `E0316` make a bad arm; `E0319` alone does not.
- **An integer literal must fit the type it takes, else `E0318 IntLiteralOutOfRange`** (`300 does not fit in U8 (0 to 255)`). The check uses the exact value of the written digits, so no literal wraps. A literal with no expected type is `Int`; the help offers `let big: U64 = N` when the value fits `U64`. A literal that meets an unsolved type variable (`id(N)`, `Some(N)`, `[1, N]`, `xs.push(N)`) has no expected type either: the help is `id[U64](N)` for a generic call and an annotation on the binding for a constructor, list or push. `-` on a literal, also through parens (`-(128)`), is one literal: `let b: I8 = -128` is valid, and under an unsigned type every negative literal is `E0318`, `-0` included. Literal patterns, range bounds and `const` values get the same check. `@allow` does not turn it off. A tree of only literals, parentheses, unary `-` and `+ - * / % & | ^ << >>` takes the integer type of the other operand, on either side: `x + (2 * 3)` and `x + 2 * 3` are `I8` when `x: I8`. A literal in the tree that does not fit is `E0318`; literals that fit with an overflowing operation compile, give `W0708`, and panic. A tree with a name in it follows the ordinary rules.
- **`mod.Type { x, .. }` is a struct pattern wherever `Type { x, .. }` is.** The qualified spelling of a struct is `mod.Type`; of a variant, `Type.Variant`. For `A.B { .. }`, resolution picks the form: a type `A` in scope wins (`Type.Variant`), else an imported module `A` makes it `mod.Type`. When `A` is both, the error carries a `note:` that suggests an import alias for the module. `mod.Type.Variant` in a pattern is `E1007`: import the type and write `Type.Variant`.
- **Numeric literal text (§2.4.4).** An integer literal is decimal, `0x`, `0b` or `0o` (lowercase prefix, hex digits of either case). `_` stands only between two digits of a run, the exponent included: `0xFF_00`, `1_000`. A decimal integer part of more than one digit does not start with `0`: `0755` is `E1137 MalformedNumericLiteral`; write `0o755`. A float literal is `digits.digits` with an optional exponent, or digits with an exponent, so `1e5` is a `Float`. The exponent mark is `e` and the sign is `-` only: `1E5` and `1e+5` are `E1137` with a fix. `.5` and `1.` are not literals. A literal that rounds to infinity (`1e999`) is `E1138 FloatLiteralOutOfRange`; underflow rounds to zero. There is no suffix and no hex float.

## Type Rules: Literals, Names and Assignment (literals, assignment, names)

- **A variant with a positional payload, written with no argument list, is a function value.** `xs.map(Some)` and `xs.map(Tree.Leaf)` work; `Tree.Node` of `Node(Tree, Tree)` is `fn(Tree, Tree) -> Tree` (two parameters, not a tuple), and payload labels drop. The enum's type parameters come from the expected type, as for a generic fn named as a value; when nothing fixes them it is `E0301` at the reference (`let f = Some`, or `xs.map(Ok)` with `E` unfixed): annotate, `let f: fn(Int) -> Option[Int] = Some`. A variant with named fields is not a function value (`E0300`; write `fn(r) { Shape.Circle { radius: r } }`). A variant with no payload is a value, not `fn() -> E`: write `fn() { Color.Red }`. As a value, `Ok` is only `fn(T) -> Result[T, E]`: write `fn() { Ok(()) }` for `fn() -> Result[(), E]`.
- **`T.name` with no argument list is a function value** for a type-scoped fn (`Duration.ms`), one on a generic type (`Stack.empty`), a trait associated fn (`W.make`, `Int.default`) and one reached through a type parameter (`T.from`). `xs.map(Duration.ms)` works. The type is the declaration's type (`Self` is the head type); a fn's own `[...]` list gives the binders, and the expected type fixes them. When nothing fixes them it is `E0301` at the reference: `let e: fn() -> Stack[Int] = Stack.empty`. `Stack.empty[Int]` with no call is `E0314`. A name that two impls give `T` is `E0522` at the reference, and the help writes a closure: `fn(n) { (Alpha for Widget).make(n) }`; `(Alpha for Widget).make` with no call is not a value. `let s: Stack[Int] = Stack.empty` is `E0300`: call it, `Stack.empty()`. Method syntax does not reach it (§2.12.3).
- **A trait method with `self` named through its trait is a function value.** `Same.same` is `fn(Self, Self) -> Bool`; the expected type fixes `Self`, the trait's type parameters and the method's own: `let f: fn(Int, Int) -> Bool = Same.same`, `xs.map(Clone.clone)`, `xs.map(Display.display)`. It runs what `Same.same(x, y)` runs. When nothing fixes a binder it is `E0301` at the reference (`let g = Same.same` with no later call); when the fixed `Self` has no impl it is `E0306` at the reference.
- **A trait function with no `self` goes through the type, not the trait.** `From.from(3)`, `Alpha.make()` and `[1, 2].map(From.from)` are `E0568 AssociatedFnThroughTrait`: the trait names no type whose impl to run, and the expected type never picks one. Write `W.from(3)` or `[1, 2].map(W.from)`. When the expected type fixes `Self`, the help names that type, and `blink fix` applies it when the type has one impl of the name and the rewritten site checks.
- **Two `impl` blocks that can apply to one type for one trait are `E0526 OverlappingImpls`.**
- **The package of an `impl` must define the trait or the type, else `E0577 OrphanImpl`** (`impl Closeable for Str`). Built-in traits and types are no user package's; std and each dependency are other packages. Wrap the type in one of your own.
- **Two module-scope declarations of one name in one namespace are `E1016 DuplicateModuleBinding`** (values: `let`, `const`, `fn`; types: `type`, `alias`, `trait`, `effect`). A `let`, `fn` or type named `Some`, `None`, `Ok` or `Err` is also `E1016`, and so is an import entry that binds one (alias it: `import pal.{Ok as PalOk}`). A name of any other variant is free for a value or a type. A struct and an enum variant may share a name. Variants are written `Enum.Variant` in expressions; patterns resolve by the matched type. A variant named like its own enum is E0518. A file cannot rename its module: its path names it, and `@module` is E1008. A bare name that a sibling file declares gives E0504 with a help naming that file. A bare `Name { ... }` is only a struct literal; write `Enum.Variant { ... }` for the variant.
- **A declaration of any kind whose name an import binds is `E1012 DuplicateSymbol`:** a listed name, the name after `as`, or a module qualifier. `blink fix` drops a listed name from a plain import; when the list empties it leaves `import alpha`, or removes the line if nothing resolves through the qualifier.
- **Two `test` or `test.failing` blocks of one module with the same name are `E0851 DuplicateTestName`.** Names compare by `Str` value after escapes decode, so `"ab"` and `"a\u{62}"` collide. `blink check` reports it, with the span on the later name and a label on the first. A `fn`, `let` or `type` of the same text does not collide. The help is `give each test its own name`.
- **A local named `Some`, `None`, `Ok` or `Err` hides the prelude variant and warns `W1011 ShadowedVariant`.**
- **A selective import of a name that the module does not declare is `E1023 UnknownImportName`** (`import other.{x, nothre}`; also `pub import`). The compiler reports it when it reads the import, used or not, with the span on the listed name. The help names the nearest `pub` item or `pub import` name of the module, or lists the candidates. A name that the module declares without `pub` is `E1003`. The entry gets no `W0602`, and a use of the name gets no `E0504`, `E0507` or `E1006`. With one suggestion, the fix renames the listed name and every use that resolves to it; with an alias (`nothre as n`) it renames the listed name only.
- **A hole in a template literal `t"..."` whose type is not a Template value type is `E0534 TemplateHoleType`.** A hole whose type is or contains a type parameter, such as `Option[T]`, is also `E0534`, whatever the bounds; repair it with `{x.display()}` and `T: Display`, or a concrete type.
- **`type`, `trait` or `effect` named like a builtin type or prelude trait shadows it and warns `W1010 ShadowedPreludeName`.** To reach the builtin, write `import blink.core.{Eq as CoreEq}`. A module that imports such a declaration gets no W1010; an import alias that is a compiler-known name (`import geo.sim.{Error as Option}`) gets it at the alias.
- **A fn declared `-> Never` must not return, else `E0311`.** `panic(msg)`, `todo()`, `unreachable()` and `skip()` have type `Never`, so they fit any expected type. `todo()` warns `W0703 TodoInCode`.
- **A list literal of two spreads and nothing else warns `W0709 BareSpreadConcat`:** write `a.append(b)`; `blink fix` does it. A literal with a plain element, with three sources, or with a source that is a list literal (`[..a, ..[2, 3]]`) does not warn.
- **A field behind a `Ptr` is not a place.** `p.f = v` and `p.f += v` for `p: Ptr[S]` are `E0611 NotAPlace`, whatever the root is. Write `p.f.write(v)` (same path at any depth, `p.a.b.write(v)`; `h.q.read().b.write(v)` when the path goes through a `Ptr` field), or `p.f.write(p.f.read() + v)`, which is a read and then a write, not one atomic step. When the fix binds a non-trivial right side first, the `let` carries the field type: `let iov_len: U64 = 18446744073709551615 - 1`, then `p.iov_len.write(iov_len)`.
- **Before 1.0 a new error is an error in the first release that has it; there is no warning release.** An error that has a fix keeps it, and `blink fix` applies it. The warning-first rule applies from 1.0 (§8.16.1).
- **A closure passed to `async.spawn` may not capture a mutable root: `E0650 MutableCaptureInSpawn`.** A mutable root is a `let mut`, a `mut` pattern binder, a `mut` parameter, a `mut` binder in a parameter pattern, or `mut self`. A read is an error too. `fn f(mut b: Bytes)` with `async.spawn(fn() { b.push(1) })` is `E0650` at `b`, and a label marks its `mut`. Copy it into a `let` before the spawn (`let snap = b`) and capture the copy, or send values over a channel.
- **A spawn needs an `async.scope` written around it in the same function: `E0652 SpawnOutsideScope`.** A closure literal does not end the search, so a spawn in a closure in a scope belongs to that scope. A named fn, a method, `main`, a `test`, a handler op and a closure passed directly to `async.spawn` end it. The closure holds the scope of one run. A call after that scope ended, or in a task that did not open it, panics at the spawn (`its `async.scope` at file:line:col has ended` or `was opened by another task`) and starts no task.

## Type Rules: Module State and Generic Bodies (state, generic body)

- **A fn that touches module state has `State` in its row (§4.16.1).** A private fn, a closure, `main` and a test block get `State` from the compiler. A `pub fn` or a trait impl method that reads or writes a module `let mut`, in its body or through a call, must write it: `pub fn next_id() -> Int ! State`, or `! State, IO.Print` beside other effects. The same holds when the fn calls a fn or a fn value whose row declares `State` (`Stmt.new()`, a `! State` binding), calls a parameter whose fn type has `State` in its row, or holds a `with` of a handler whose clause row has `State` (`with kh()` where `kh() -> Handler[K ! State]`). Without it the fn is `E0552 UndeclaredModuleState`, with a `note:` for each binding and the call it goes through, and a fix that `blink fix` applies. A trait method with a default body must write it too, in any trait, pub or private, open or `final`: `trait Good { fn count(self) -> Int ! State { hits } }`. The compiler never infers a trait method's row, so a default body that touches module state with no `State` in the row is `E0552` once, at the trait method name. In a `! _` method, write `! State, _`. This `E0552` gives `help:` only, no `fix:`, and `blink fix` does not apply it: write the row the help shows, or remove the access, or remove the default body and write the method in each impl. An impl that keeps the default gets no check and no `E0904`. A fn value passed to `async.spawn` whose row has `State`, closure literal or named fn, is `E0651 SpawnTouchesModuleState` (§4.16.6): pass the data in, return it from the task, or use a `Channel`.
- **A module `let mut` that no code writes is warning `W0552 ModuleLetMutNeverWritten` (§4.16.2).** Each fn that reads it has `State` in its row for no reason. Declare it with `let`; `blink fix` makes the edit. Set its level with `W0552` under `[lints]`.
- **A `mut` binder that nothing writes is warning `W0607 UnusedMut` (§3.6).** Applies to `let mut`, a `mut` parameter and a `mut` pattern binder. A write is `=`, `op=`, a `mut self` call, an argument to a `mut` parameter, or a `let mut b = a` that shares a collection. Silent for a `mut` that a trait declares, `@ffi` and bodiless fn params, module `let mut` (W0552), std and dependency files, and a program with an error. `blink fix` removes the `mut`.
- **`let mut b = a`, or `a` passed to a `mut` parameter, where `a`'s root is not `mut` and its type holds a `List`, `Map`, `Set` or `StringBuilder`, is warning `W0608 MutAliasOfImmutable` (§3.6).** A change through `b` shows through `a`. Make the root `mut` (`blink fix` does it for an argument) or make a new collection (`[..a]` for a list). `a.clone()` is no fix: it shares the same cells (§3.6.1). Checks direct aliases only; silence is no proof of no alias. `@allow(MutAliasOfImmutable)` silences it.
- **An impl may leave out a trait method that has a default body (§3.6).** With `trait Greet { fn name(self) -> Str  fn hi(self) -> Str { "hi {self.name()}" } }`, an `impl Greet for Dog` needs only `name`, and `d.hi()` runs the default with `Self` as `Dog`. The caller is charged the effects of the default. A required method that is left out is `E0900`. When two traits answer one call, it is `E0522`.
- **`for x in <non-iterable>` is `E0302`.**
- **A conversion, an operator or `==` in a generic body is checked once, at the definition (§3.6).** A bound proves it, or an impl that holds for every type. `a == b` with `a: T` needs `[T: Eq]`, `a < b` needs `[T: Ord]` and `a + b` needs `[T: Add]`, else `E0306` once for each binder and trait. The same holds when `T` is inside the operand: `xs == ys` with `xs: List[T]` needs `[T: Eq]`, and `a < b` with `a: Rk[T]` for `@derive(Eq, Ord) type Rk[T]` needs `[T: Ord]`. A range `lo..hi` with `lo: T` needs `[T: Ord]`. A derived method named on such a type is the same: `b.debug()` with `b: Box[T]` needs `[T: Debug]`, and `b.hash()`, `b.to_json()` and `Box.from_json(j)` need `[T: Hash]`, `[T: Serialize]` and `[T: Deserialize]`, else `E0306` (the member is looked up on `Box[T]`, so it is not `E0505`). `fn f[T](a: T) -> Int { Int.from(a) }` is `E0306` in the body, with the help "write `[T: Into[Int]]`", whether or not code calls `f`. `fn f2[T: Into[Int]](a: T) -> Int { Int.from(a) }` is valid, and `f2("x")` is `E0306` at the call. `Int.try_from(a)` needs `[T: TryInto[Int]]`. The help adds to the bounds `T` has (`[T: Debug + Into[Int]]`); in an impl it writes `impl[T: Into[Int]]`. A conversion into a type parameter needs a `From` bound on that parameter. `fn h[T](a: Int) -> T { a.into() }` is error E0306 at the definition, with no caller needed. Help: write `[T: From[Int]]`; for `a.try_into()`, `[T: TryFrom[Int]]`; in an impl body, `impl[T: From[Int]]`. When the source or the target of a conversion holds a type parameter, a failed conversion is E0306. When neither does, it is E0312. When no bound can fix it (`xs.into()` from `List[Int]` into `List[T]`), E0306 says `note: no bound fixes this; a bound on a type parameter does not give this impl`. Convert each element: `xs.map(fn(x: Int) -> T { x.into() })` with `[T: From[Int]]`. A source that holds `T` inside, such as `Str.from(xs)` with `xs: List[T]`, names the impl it needs and gives the same note. A member on `T` comes from its bounds only: `T.from(a)` with `a: T` is `E0505` with the help "use `a`", and `T.from(x)` with `x: Int` gets the help `[T: From[Int]]`. An associated type of a type parameter, such as `S.Out` with `S: Has`, has no bounds, and no syntax writes one: `Int.from(s.get())` is `E0306` in the body, `s.get().into()` is `E0505` (a member comes from bounds), and a `Set` element or `Map` key that holds `S.Out` is `E1400`, even when every impl binds `Out` to `Int`. Convert or key by it in the impl, where its type is known. `Self.Out` in a trait default body follows the same rule. In a trait default body, a conversion on `Self` (`Str.from(self)`, or `Str.from([self])`) is `E0305` unless a supertrait clause gives it: `trait Tr: Into[Str]` licenses `Str.from(self)`.
- **In a generic impl body, a `where` item proves a trait call on a type with a concrete head (§3.6 *A Bound Fixes the Types of a Call*).** Take `impl[T] Sh for H[T] where Cfg[T]: Get[T]`. The head form `Cfg.load(x)` finds the `where` item. So do the receiver form `let s: T = self.c.get()` and the qualified form `let t: T = Get.get(self.c)`.
- **A `where` item, a bound and a global impl are candidates of the same rank for a trait call (§3.6 *A Bound Fixes the Types of a Call*).** First, the arguments keep the candidates that fit. One that fits fixes the open type arguments: with `where Cfg[T]: Load[T]`, `let c = Cfg.load(self.v)` is `Cfg[T]`. A `where` item and an impl that give the same types are one candidate. A `where` item with no type parameter, such as `where Cfg[Int]: Get[Str]`, is no candidate. Two impls of one trait for one type are two candidates. When the arguments fit no `where` item, or none of two or more candidates, the call is `E0306`, with a note for each candidate. In `T.from(1)` with `[T: From[U8] + From[U16]]`, the literal is `Int` (§3.2), and it fits neither. `T.from(b)` with `b: U8` uses `From[U8]`. Then the expected type of the call removes candidates: `let n: Int = Foo { n: 1 }.conv()` picks `Conv[Int]`. Two or more left that give different types are `E0301` at the call, with a note for each and a help. A later use never picks. A later line that needs another type than the candidate fixed is `E0300` at that line, and its note names the call and the candidate. When the expected type removes every candidate, the call is `E0300` at the call, not at the `let`. With `[T: Conv[Int]]`, `let s: Str = a.conv()` says "expected Str, got Int". A label marks `Str`, and the note says "the bound `T: Conv[Int]` at line N gives Int". One help says "change the annotation to `Int`", and one says to write `T: Conv[Str]`. With two candidates, the message is "expected W, and no candidate gives W". A name that two different traits declare stays `E0522`. A bare generic qualifier follows the same rule: `let i: Box[Str] = Box.from([[1, 2], [3]])` with two matching `From` impls is `E0300` at the call.
- **`const X = some_fn()` is `E0533`.** A const takes a constant expression.

## Sized Integer Type Methods (integer, i8, u8, u32)


A conversion that keeps every value has a plain name: `.to_X()` exists on a receiver only where `X` has a `From` impl for it (§3c.3). It never wraps. Any other pair is `E0505` UnresolvedMethod, and the help names the checked method.

| Receiver | Plain `.to_X()` | Other pairs |
|----------|-----------------|-------------|
| `I8` | `to_i16`, `to_i32`, `to_int` | `.to_X_checked()` is `Err` when the value does not fit |
| `I16` | `to_i32`, `to_int` | same |
| `I32` | `to_int` | same |
| `U8` | `to_u16`, `to_u32`, `to_u64`, `to_i16`, `to_i32`, `to_int` | same |
| `U16` | `to_u32`, `to_u64`, `to_i32`, `to_int` | same |
| `U32` | `to_u64`, `to_int` | same |
| `Int` | none (`to_float` only) | `to_X_checked()` keeps the value; `.to_bits()` keeps the bits (to `U64`) |
| `U64` | none | `to_int_checked()` and `Int.from_bits(u)`; to any other type: `u.to_int_checked()?.to_X_checked()` |

`.to_X()` to the receiver's own type is allowed on a sized integer (`Int.to_int()` is not a method). `Float.to_int()` still cuts toward zero.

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

Each pair below has a method `.to_X_checked()` that returns `Result[X, ConversionError]` and is the same call as `X.try_from(x)`. The pairs are the narrowings of the table in §3c.3 and three more that have an impl (`I32` to `I8` and `I16`, `I16` to `I8`). The pairs: `Int` to `I8`, `I16`, `I32`, `U8`, `U16`, `U32`, `U64`; `U64` to `Int`, `U8`, `U16`, `U32`; `I32` to `I8`, `I16`, `U8`, `U16`, `U32`; `I16` to `I8`, `U8`, `U16`; `I8` to `U8`; `U32` to `I32`, `U8`, `U16`; `U16` to `I16`, `U8`; `U8` to `I8`. A pair not listed (such as `U16` to `I8` or `I8` to `U16`) has no checked method. `Float` has `.to_int_checked()`, `.to_i8_checked()` to `.to_i32_checked()` and `.to_u8_checked()` to `.to_u64_checked()`: `Err` for a NaN, an infinity, a fraction (`-0.5` too) and a value out of range; `-0.0` gives `Ok(0)`.

No implicit promotion between sized types and `Int`. Always use `.to_int()` to widen.

`x.to_bits()` on `Int`, `I32`, `I16` and `I8` gives the bit pattern as `U64`, `U32`, `U16` and `U8`: `(-1).to_bits()` is `0xFFFF_FFFF_FFFF_FFFF`. `Int.from_bits(u: U64)`, `I32.from_bits(U32)`, `I16.from_bits(U16)` and `I8.from_bits(U8)` read it back. Both are total and keep the width: `i32_value.to_bits()` is not `i32_value.to_int().to_bits()`. The unsigned types have neither method. A sized integer against an `Int`, as an operand, an argument or a declared type, is a TypeError that names the conversion: `.to_int()` where it widens, and `.to_X_checked()` where the value may not fit. `U64` and `Int` have no widening: the help gives `x.to_int_checked()` (keeps the value) and `Int.from_bits(x)` (keeps the bits), and `n.to_u64_checked()` and `n.to_bits()` the other way.

`Int`, the sized ints, `Char` and `Str` have `.eq(other) -> Bool` and `.cmp(other) -> Ordering`. `Bool` has `.eq(other)`.

## Operators: the Range Row (range, operators)

| Op | Types | Notes |
|----|-------|-------|
| `..` `..=` | Int, sized ints, any `Ord` type | Range, `Range[T]`. Binds looser than `+ - * / % << >> & ^ \|` and tighter than comparison, equality, `??`, `&&`, `\|\|`: `0..n + 1` is `0..(n + 1)`, `opt ?? 0..n` is `opt ?? (0..n)`, `0..(lim ?? 5)` needs parentheses. No chain (`a..b..c` is `E1141 ChainedRange`) and no open-ended form (`0..`, `..b` are `UnexpectedToken` with help; there is no slice syntax: use `xs.slice(a, b)` or `s.byte_slice(a, b)`). `0..<n` and `0...n` are `UnexpectedToken` with help. A bare range next to `==` or `<` is legal and groups by the row: `r == 0..3` is `r == (0..3)`, and `x == 0..3` with `x: Int` is a `TypeError`: write `x >= 0 && x < 3`. Bounds run once, start first, when the range is made. `a..b` with `a >= b` is empty (zero loop turns); `lo..=hi` with `hi` at the type max ends after `hi`, with no overflow. `blink fmt` prints `0..(n \| 1)` and `r == (0..3)` with parentheses and `0..n + 1` without |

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
| ~~`str_from_code_point(n)`~~ | — | **Removed** — use `Char.from_code_point(n)?`, then `"{c}"`; a bare call is E0504 |
| ~~`unix_socket_listen(path)`~~, ~~`unix_socket_connect(path)`~~, ~~`unix_socket_accept(fd)`~~, ~~`unix_socket_accept_timeout(fd, ms)`~~, ~~`socket_read_line(fd)`~~, ~~`socket_write(fd, data)`~~, ~~`unix_socket_close(fd)`~~ | — | **Removed** — use `std.net`: `unix_listen(path)` (effect `Net.Listen`) and `unix_connect(path)` (effect `Net.Connect`) return a `Result`, and `listener.accept()`, `listener.accept_timeout(wait)`, `read_line()`, `write(x)` and `close()` are methods of `UnixListener`, `UnixConn` and `UnixStream` (§4.4.6); a bare call is E0504 |

TCP sockets live in `std.net`: `import std.net` (see Standard Library). `tcp_connect(host, port)` returns `Result[TcpStream, NetError]` and needs `Net.Connect`; `tcp_listen(host, port)` returns `Result[TcpListener, NetError]`, and `listener.accept()` returns `Result[TcpConn, NetError]`, both with `Net.Listen`. `host` picks the interface to listen on: `"127.0.0.1"` takes loopback connections only, and `"0.0.0.0"` takes them on every interface; a host that does not resolve, and an empty host, give `NetError.DnsFailure`, and a port outside 0 to 65535 gives `BindError`. `TcpStream` and `TcpConn` have `read(n)`, `read_all()`, `read_bytes(n)`, `write(x)`, `write_bytes(b)`, `set_timeout(ms)` and `close()`; each `TcpStream` method needs `Net.Connect` and each `TcpConn` method needs `Net.Listen`. A socket is a value, not an fd: no method gives out its fd, and no function takes a socket as an `Int`.

## Namespace Methods (namespace, io, fs, env, net, rand, db, channel)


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
async.scope { async.spawn(fn() { ... }) }  // a spawn needs a scope around it: E0652; see "Async Tasks and async.spawn"

// Channel[T]
let ch = channel.new[Int](buffer: 8)  // bounded queue; the buffer size is required
ch.send(v)                      // blocks while full; panics if ch is closed
ch.recv()                       // -> Option[T]: Some(next value), None once closed AND drained
ch.recv_timeout(Duration.ms(50))  // -> Received[T] ! Async: Value(v), Closed or TimedOut; match all three
ch.close()                      // a second close does nothing
for v in ch { ... }             // one recv() per turn; ends on the first None
let v = ch.recv() ?? 0          // handle the closed case; .unwrap() panics on it

// Database (effect: DB) — `import std.db` gives the DB interface and no driver
// The SQLite driver is the package blinklang/sqlite: run `blink add blinklang/sqlite --git https://github.com/blinklang/sqlite.git`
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
// `t"..."` makes the Template; the param type bars a Str:
let name = "Alice"
db.query(t"SELECT * FROM users WHERE name = {name}")?
// Compiles to: SELECT * FROM users WHERE name = ?  [params: "Alice"]
// Use Raw() to opt out: db.query(t"SELECT * FROM {Raw(table_name)}")?

// Queries (effect: DB.Read) — return Result[T, DBError]
db.query(tpl)                   // -> Result[List[Row], DBError] (all rows)
db.query_one(tpl)               // -> Result[Option[Row], DBError] (first row or None)

// Mutations (effect: DB.Write)
db.exec(tpl)                    // -> Result[(), DBError] (DDL/DML, no return)
db.execute(tpl)                 // -> Result[Int, DBError] (returns last insert rowid)

// Row (opaque; Row.new(names, values) builds one). T: Int, I8..U32, Float, F32, Bool, Str, Bytes, or TryFrom[TemplateValue]
row.get[T]("col")               // -> Result[T, DBError]; NULL, no column, wrong kind, shared name: Err(ColumnError(msg))
row.get_opt[T]("col")           // -> Result[Option[T], DBError]; NULL is Ok(None)
row.value("col") / row.value_at(idx)  // -> Result[TemplateValue, DBError]
row.column_names() / row.len()  // -> List[Str] / Int

// Prepared statements (low-level, for batch operations). Each Stmt method performs a DB op the handler runs.
db.prepare(tpl)                 // -> Result[Stmt, DBError] (DB.Read; Closeable — use with...as)
stmt.bind(idx, val)             // val: Int, I8..U32, Float, F32, Bool, Str, Bytes or Option of these; no U64/Char (DB.Read)
stmt.step()                     // -> Result[Int, DBError] (DB.Write; for reads use db.query / db.query_one)
stmt.column(idx)                // -> TemplateValue (DB.Read)
stmt.get[T](idx) / stmt.get_opt[T](idx)  // -> Result[T, DBError] / Result[Option[T], DBError] (op column)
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

// Transactions (DB.Write): topic db-transaction
with db.transaction()? {        // commit, or rollback on error
    db.exec(t"INSERT ...")?
}
db.begin()                      // -> Result[(), DBError] (manual)
db.commit()                     // -> Result[(), DBError]
db.rollback()                   // -> Result[(), DBError]

// DBError enum variants: QueryError, ExecError, ConnectionError, ColumnError, PoolTimeout, NotFound

// Net (effect: Net.Listen for listen, Net.Connect for connect)
net.listen(host, port)          // -> Server (binds nothing)
net.serve(server)               // -> Result[(), ServerError]; binds and serves; Err(ServerError.Bind("host:port: reason")) on a bind failure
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

## DB Transactions (db-transaction, transaction)

```blink
import std.db
import std.db.{DBError}

fn add(name: Str) -> Result[(), DBError] ! DB {
    with db.transaction()? {
        db.exec(t"INSERT INTO users (name) VALUES ({name})")?
    }
    Ok(())
}
```

- `transaction` is an op of `DB.Write` (a derived op). A handler may implement it. `import std.db.{transaction}` is E1023. A fn with only `DB.Read` that calls it is E0500.
- The call opens a session and returns `Result[Transaction, DBError]`. An `Err` shows at the `with` line, and the block does not run. The block commits on normal exit and rolls back on `return Err`, `?` or a panic.
- Every `db.*` call in the block runs on that one session.
- A nested `db.transaction()` opens a savepoint on the same connection. It takes no second connection, so it cannot give `PoolTimeout`.
- A task spawned in the block joins the transaction. Its op after the block gives `Err(ExecError("transaction has ended"))` on a driver handler.
- In the block, `db.begin()`, `db.commit()` and `db.rollback()` are savepoints on the session. Outside a block they panic on a driver handler.
- A handler that wraps a driver handler implements `open_session`, not `transaction`: a `transaction` clause sees only the outermost call, and `default.transaction()` skips the `open_session` clause of the wrapper. It forwards the other session ops, each in a clause of its own.
- A driver handler gives `Err` for an op on an ended session, and opens a savepoint only under the innermost open session. A `transaction` clause that fails early gives `Err(ConnectionError(..))`.
- A mock that has none of the session ops still serves the block: the default bodies call its `begin`, `commit` and `rollback` clauses.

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
| `.trim_right()`, `.trim_end()` | Str | Strip trailing whitespace |
| `.trim_left()`, `.trim_start()` | Str | Strip leading whitespace |
| `.to_upper()` | Str | Uppercase |
| `.to_lower()` | Str | Lowercase |
| `.replace(old, new)` | Str | Replace all occurrences |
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
| `.append(other)` | List[T] | Concatenate, returns a new list. Two lists join with this, not `[..a, ..b]` (`W0709 BareSpreadConcat`); spread `[..a, x, ..b]` is for a mix of lists and elements |
| `.slice(start, end)` | List[T] | Sub-list |
| `.join(sep)` | Str | Join as string (List[Str]) |
| `.map(fn(T)->U)` | List[U] | Transform each |
| `.filter(fn(T)->Bool)` | List[T] | Keep matching |
| `.fold(init, fn(A,T)->A)` | A | Reduce |
| `.find(fn(T)->Bool)` | Option[T] | First match |
| `.any(fn(T)->Bool)` | Bool | Any match? |
| `.all(fn(T)->Bool)` | Bool | All match? |
| `.count()` | Int | Count elements |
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

## Map[K: Hash, V] Methods

`K` may be `Str`, `Int`, `Bool`, `Char`, any sized-int (`I8`..`U64`), a tuple of hashable types, or a user `struct`/`enum` that implements `Hash` and `Eq`, by `@derive(Hash, Eq)` or by written `impl`s. `Float`/`F32`/`F64` keys and user types with no `Hash` impl are rejected with `E1400 MapKeyNotHashable`. Tuples auto-derive `Hash`/`Eq` structurally.

`Map` and `Set` act as if declared `Map[K: Hash, V]` and `Set[T: Hash]`, and the compiler adds no bound for you. A type parameter used as a key needs `: Hash` on its binder (fn, impl, trait method, type or alias): `fn size[K: Hash, V](m: Map[K, V]) -> Int`. An unbounded `K` is `E1400`, one per binder, at the first written `Map[K, V]` or `Set[K]` type (parameter, return, field, variant payload, alias target, `fn` type, local annotation, `impl` header, trait method signature, type argument) or key use in a body (`m.insert(k, v)`), whether or not code calls it. The fix adds `K: Hash`; in an impl method, put the bound on the trait method and repeat it on the method.

| Method | Returns | Purpose |
|--------|---------|---------|
| `Map.new()` / `Map.new[K, V]()` | Map[K,V] | Create empty map (NOT `{}`). Index assignment `m[k] = v` is an error; use `insert` |
| `.insert(key, val)` | () | Insert/update (method form) |
| `.get(key)` | Option[V] | Safe lookup — pattern-match `Some(v)` / `None` |
| `.contains(key)` | Bool | Key exists? |
| `.remove(key)` | Option[V] | Remove key, returns the old value, or `None` if absent |
| `.len()` | Int | Entry count |
| `.keys()` | List[K] | All keys |
| `.values()` | List[V] | All values |
| `.entries()` | List[(K,V)] | All (key, value) pairs, in the order `for (k, v) in m` gives |
| `.clear()` | () | Remove all entries (mutates) |
| `.filter(pred)` | Map[K,V] | New map of the entries where `pred(k, v)` is true; the receiver is unchanged |
| `.map_values(f)` | Map[K,U] | New map with the same keys; each value is `f(k, v)` |
| `.fold(init, f)` | U | `f(acc, k, v)` for each entry in iteration order, from `init` |
| `.merge(other)` | Map[K,V] | New map; `other`'s value wins for a key in both. Shallow: a `Map` value is replaced |

## Set[T: Hash] Methods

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
| `Bytes.from_list(xs)` | Bytes | Copy of a `List[U8]`: `Bytes.from_list([0, 255, 10])` |
| `.push(byte)` | () | Append byte (mutates) |
| `.get(idx)` | Option[U8] | Byte at index |
| `.set(idx, byte)` | () | Set byte (mutates) |
| `.len()` | Int | Length |
| `.is_empty()` | Bool | Check if empty |
| `.slice(start, end)` | Bytes | Sub-buffer |
| `.concat(other)` | Bytes | Concatenate |
| `.to_str()` | Result[Str, Str] | Convert to UTF-8 string; Err on bad UTF-8 or a NUL byte |
| `.to_list()` | List[U8] | Copy of the bytes |
| `.to_hex()` | Str | Hex encoding |
| `.debug()` | Str | `"Bytes(" + b.to_hex() + ")"`, never cut |
| `.read_u16_be(offset)` | Result[U16, Str] | Read unsigned 16-bit big-endian at offset; Err only for an offset out of bounds |
| `.read_u16_le(offset)` | Result[U16, Str] | Read unsigned 16-bit little-endian at offset; Err only for an offset out of bounds |
| `.read_i16_be(offset)` | Result[I16, Str] | Read signed 16-bit big-endian at offset; Err only for an offset out of bounds |
| `.read_i16_le(offset)` | Result[I16, Str] | Read signed 16-bit little-endian at offset; Err only for an offset out of bounds |
| `.read_u32_be(offset)` | Result[U32, Str] | Read unsigned 32-bit big-endian at offset; Err only for an offset out of bounds |
| `.read_u32_le(offset)` | Result[U32, Str] | Read unsigned 32-bit little-endian at offset; Err only for an offset out of bounds |
| `.read_i32_be(offset)` | Result[I32, Str] | Read signed 32-bit big-endian at offset; Err only for an offset out of bounds |
| `.read_i32_le(offset)` | Result[I32, Str] | Read signed 32-bit little-endian at offset; Err only for an offset out of bounds |
| `.read_u64_be(offset)` | Result[U64, Str] | Read unsigned 64-bit big-endian at offset; Err only for an offset out of bounds |
| `.read_u64_le(offset)` | Result[U64, Str] | Read unsigned 64-bit little-endian at offset; Err only for an offset out of bounds |
| `.read_i64_be(offset)` | Result[Int, Str] | Read signed 64-bit big-endian at offset; Err only for an offset out of bounds |
| `.read_i64_le(offset)` | Result[Int, Str] | Read signed 64-bit little-endian at offset; Err only for an offset out of bounds |
| `.write_u16_be(val)` | () | Append unsigned 16-bit big-endian (grows buffer); `val: U16` |
| `.write_u16_le(val)` | () | Append unsigned 16-bit little-endian (grows buffer); `val: U16` |
| `.write_i16_be(val)` | () | Append signed 16-bit big-endian (grows buffer); `val: I16` |
| `.write_i16_le(val)` | () | Append signed 16-bit little-endian (grows buffer); `val: I16` |
| `.write_u32_be(val)` | () | Append unsigned 32-bit big-endian (grows buffer); `val: U32` |
| `.write_u32_le(val)` | () | Append unsigned 32-bit little-endian (grows buffer); `val: U32` |
| `.write_i32_be(val)` | () | Append signed 32-bit big-endian (grows buffer); `val: I32` |
| `.write_i32_le(val)` | () | Append signed 32-bit little-endian (grows buffer); `val: I32` |
| `.write_u64_be(val)` | () | Append unsigned 64-bit big-endian (grows buffer); `val: U64` |
| `.write_u64_le(val)` | () | Append unsigned 64-bit little-endian (grows buffer); `val: U64` |
| `.write_i64_be(val)` | () | Append signed 64-bit big-endian (grows buffer); `val: Int` |
| `.write_i64_le(val)` | () | Append signed 64-bit little-endian (grows buffer); `val: Int` |
| `.set_u16_be(off, v)` | Result[(), Str] | In-place write unsigned 16-bit big-endian at offset (no growth, bounds-checked); `v: U16` |
| `.set_u16_le(off, v)` | Result[(), Str] | In-place write unsigned 16-bit little-endian at offset (no growth, bounds-checked); `v: U16` |
| `.set_i16_be(off, v)` | Result[(), Str] | In-place write signed 16-bit big-endian at offset (no growth, bounds-checked); `v: I16` |
| `.set_i16_le(off, v)` | Result[(), Str] | In-place write signed 16-bit little-endian at offset (no growth, bounds-checked); `v: I16` |
| `.set_u32_be(off, v)` | Result[(), Str] | In-place write unsigned 32-bit big-endian at offset (no growth, bounds-checked); `v: U32` |
| `.set_u32_le(off, v)` | Result[(), Str] | In-place write unsigned 32-bit little-endian at offset (no growth, bounds-checked); `v: U32` |
| `.set_i32_be(off, v)` | Result[(), Str] | In-place write signed 32-bit big-endian at offset (no growth, bounds-checked); `v: I32` |
| `.set_i32_le(off, v)` | Result[(), Str] | In-place write signed 32-bit little-endian at offset (no growth, bounds-checked); `v: I32` |
| `.set_u64_be(off, v)` | Result[(), Str] | In-place write unsigned 64-bit big-endian at offset (no growth, bounds-checked); `v: U64` |
| `.set_u64_le(off, v)` | Result[(), Str] | In-place write unsigned 64-bit little-endian at offset (no growth, bounds-checked); `v: U64` |
| `.set_i64_be(off, v)` | Result[(), Str] | In-place write signed 64-bit big-endian at offset (no growth, bounds-checked); `v: Int` |
| `.set_i64_le(off, v)` | Result[(), Str] | In-place write signed 64-bit little-endian at offset (no growth, bounds-checked); `v: Int` |
| `.with_ptr(fn(p) { ... })` | T | Pin buffer and call closure with `Ptr[U8]` for C to read (only inside an FFI region; no growth allowed inside) |
| `.with_mut_ptr(fn(p) { ... })` | T | As `with_ptr`, but C may write through `p`; `mut self` |

A `Bytes` is a value: a write through one name never shows through another. Each writer (`set`, `set_*`, `push`, `write_*`, `with_mut_ptr`) takes `mut self`, so its root must be `mut` (`E0610`).

The value of a fixed-width method has the type in its name (`i64` is `Int`), and the offset is an `Int`. A literal must fit the type: `b.write_u16_be(70000)` is `IntLiteralOutOfRange`. An `Int` length converts where it enters or leaves the buffer: `b.write_u16_be(n.to_u16_checked().unwrap())`, and `b.read_u16_be(0)?.to_int()`. `read_i64_be(o)` is `Int.from_bits(read_u64_be(o)?)`, and the same holds for 32 and 16 bits. A did-you-mean for a name of this form never offers another width, sign or byte order.

`Bytes.debug()` is `"Bytes(" + b.to_hex() + ")"`: `Bytes.from_str("hi").debug()` is `Bytes(6869)`, `Bytes.zeroed(2).debug()` is `Bytes(0000)`, empty bytes are `Bytes()`. The text is the same in `@derive(Debug)` fields, in the `debug()` of a `List`, `Option` or `Map`, in traces, and in the `unwrap` and `assert_eq` message of a `Bytes` value. `debug()` never cuts its output (a trace cuts at 200 characters). The text is not source: `Bytes(6869)` is not a call and does not rebuild the value.

A tuple's `debug()` is each element's debug text, joined by `", "` in parentheses: `(1, "a").debug()` is `(1, "a")`. The text is the same in `@derive(Debug)` fields, in the `debug()` of a `List`, `Option` or `Map`, and in the `assert_eq` message. `().debug()` is `()`, also as a tuple element.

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
| `.to_int_checked()` / `.to_u64_checked()` | Result[T, ConversionError] | Float to an integer type (also `to_i8_checked` to `to_u32_checked`); `Err` for NaN, infinity, a fraction or out of range; `-0.0` is `Ok(0)`. Same as `T.try_from(f)` |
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
| `.values()` | List[TemplateValue] | One value per hole, in order |

`TemplateValue` is a prelude enum: `Int(Int)`, `Float(Float)`, `Bool(Bool)`, `Str(Str)`, `Bytes(Bytes)` and `Null`. A narrow hole widens: `I8` to `U32` give `Int` and `F32` gives `Float`. An `Option` hole gives its value, or `Null` for `None`. A `Raw[Str]` hole adds no value. Any other hole type is E0534. Read a template with `match` on each value; there is no indexed reader (`count`, `type_tag`, `get_*` are removed).

**Times, durations and lists** are not hole types. Convert the value at the hole; the query still gets one parameter.

| Hole type | Write |
|-----------|-------|
| `Instant` | `{at.display()}`. Where the query gives the parameter no type, Postgres needs a cast: `{at.display()}::timestamptz` |
| `Instant?` | `{done.map(fn(i) { i.display() })}`; `None` sends `Null` |
| `Duration` | `{d.to_nanos()}` for an integer column that holds nanoseconds; a function of the database package for an interval column |
| `Duration?` | `{d.map(fn(x) { x.to_nanos() })}`, with the same columns |
| `List[U8]` | `{Bytes.from_list(xs)}` |
| any other `List[T]` | A function of the database package that makes one value from the list |

Never send `{d.display()}` for a `Duration`: Postgres reads `-1h2m3.5s` as the interval `-00:57:56.5`, with no error. With a package function for a list, write `WHERE id = ANY({array(ids)})`, not `IN`: a list in one parameter is one value, so `IN` compares against the whole text.

The context `C` is an effect name or a marker type. A top-level effect name is legal in any type-argument position (`List[DB]`, `Option[Sql]`, `g[DB]()`) and gives that effect's own type. It is E0535 EffectTypeAsValue anywhere else a type is written (`fn f(x: DB)`, `let x: DB`, a tuple element, an alias target), and it is not an effect position (`Handler[C]` stays an error). A sub-effect (`DB.Read`) is E0536. With no context to infer, E0301 asks for a written one: `ident[DB](...)`.

```blink
fn show(t: Template[Sql]) -> Str {
    let mut out = ""
    for v in t.values() {
        match v {
            TemplateValue.Int(n) => { out = "{out}i{n} " }
            TemplateValue.Str(s) => { out = "{out}s{s} " }
            _ => { out = "{out}? " }
        }
    }
    out
}
```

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
- A child with no limit gets no signal from the runtime. SIGINT, SIGTERM or SIGHUP ends this
  program at once and leaves that child running (a terminal Ctrl-C reaches both). Give a child
  that must end with the program a limit.

## Signal Traps (signals, trap, sigterm, sigint)

`process.trap(sigs)` takes each listed signal from its default action until the `with` ends (effect `Process.Trap`). The signal then arrives on a channel as its number:

```blink fragment
import std.process.{SIGINT, SIGTERM}
with process.trap([SIGINT, SIGTERM])? as trap {
    let sigs = trap.channel()        // Channel[Int]
    match sigs.recv() {              // waits for Ctrl-C or SIGTERM
        Some(sig) => io.println("got {signal_name(sig)}")
        None => {}                   // the trap closed
    }
}                                    // each signal has its action from before again
```

- Two signals of one kind that arrive before the program reads one give one value.
- `Err` has `op: ProcessOp.Trap`, and `cmd` names the signal: EINVAL for SIGKILL, SIGSTOP and a number that is no signal; EBUSY while another trap holds the signal, and on Linux always for 16 (SIGSTKFLT) and 30 (SIGPWR), which the garbage collector uses. On `Err` no signal is taken.
- A child gets the action from before the trap: the default one, or ignored as under `nohup`.
- `SignalTrap.mock(ch)` makes a trap in a handler clause for `trap`. It holds no signal: a test sends a number on `ch`.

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

## Imports and Modules: Details (imports, modules, packages)

**Qualified access:** `import auth` enables qualified access only — `auth.login()`, `auth.Token`, `auth.Verifier` (a trait), `auth.MAX_RETRIES`. Bare (unqualified) names like `login()` require selective imports (`import auth.{login}`). Only the leaf module name, or the alias after `as`, works as qualifier (`num.parse_int()`, not `std.num.parse_int()`). The alias is local to the file that writes it. Local variables shadow module names. A qualified trait or type name works in every slot that takes the bare name: a bound (`U: lib.Tr`), a `where` constraint, both names of an impl header (`impl lib.Tr for lib.Pt`), a supertrait clause, the argument of `@derive(...)`, and the head of an impl-qualified call (`(lib.Mk for W).make()`). The qualifier changes neither scope nor the orphan check, and an impl header does not put its trait in scope: call its methods with `import lib.{Tr}` or `lib.Tr.name(x)`. A type in a trait slot is `E0740 TypeNotTrait`.

**Packages:** a package name is `org/name` (`name = "blinklang/sqlite"`) or a bare name for a package that is never a dependency. Each segment matches `[a-z][a-z0-9_]*`; no hyphens (E1011). The entry file is `src/<last segment>.bl`. In blink.toml, quote each dependency key: `"blinklang/sqlite" = { git = "https://github.com/blinklang/sqlite.git", tag = "v0.1.0" }`. The key must equal the dependency's `[package].name` (E1026). Import a dependency by its name with `.` for `/`: `import blinklang.sqlite` binds `sqlite`; `import blinklang.sqlite.protocol` is `src/protocol.bl` of that package. A bare `import sqlite` finds only local `src/sqlite.bl`; inside the package, it finds the package's own file. The orgs `std` and `blink` are reserved, and no blink.toml entry overrides a bundled std package.

Selective imports (`import mod.{a, b}`) restrict which *unqualified* items are visible — unselected items produce a compile error for bare names, but qualified access (`mod.item`) still works. Aliases (`as`) rename the item at the import site; the original name is no longer accessible. When two modules export the same name and both are imported without selection, the compiler emits an ambiguity error — use qualified access (`foo.name()` vs `bar.name()`) or selective imports to disambiguate.

**Qualified effect names:** `! lib.Log` and `! lib.Store.Read` work in every effect slot (a row, `handler`, `with handler`, `Handler[...]`, `@capabilities(...)`, `Template[...]`). The first part of a dotted name resolves by import lookup, not by case. A bare and a qualified spelling of one effect are the same effect. The handle is the lowercase declared name, with no qualifier and no alias: `lib.Log` and `l.Log` both give `log.log(...)`, and `lib.log.log(...)` is not valid. An alias renames the name in the file only, not the handle. Handles compare in lowercase, so `Ab` and `AB` have one handle. A row may hold two effects with one handle (`! a.Log, b.Log`), and a `with` may add one to the other; a handle use where two or more available effects (the row and each enclosing `with`) have that handle is `E0562 EffectHandleCollision`. Two top-level effects of one module with one handle are E0562 at the second name. A first part that is both an import qualifier and an effect is `E0561 AmbiguousEffectQualifier`: alias the import. A name in an effect slot that is not an effect is `E0538 UnknownEffect`.

## Annotations: Details (annotations, derive, alt)

| Annotation | Target | Purpose |
|------------|--------|---------|
| `@module(name)` | module | Removed: a file's path names its module. Each `@module` is `E1008 InvalidModuleAnnotation` |
| `@derive(...)` | type | Auto-generate traits. Accepted names: `Serialize`, `Deserialize`, `Eq`, `Ord`, `Clone`, `Hash`, `Debug`. You can also write `impl Serialize for T` and `impl Deserialize for T`; the trait names need no import, `JsonValue` and `JsonError` come from `std.json`. `Clone` comes only from `@derive(Clone)`: a written `impl Clone` is `E1403 WrittenCloneImpl`, and `x.clone()` gives the same value as `let y = x` (a copy that does more work is a method with its own name, such as `fn dup(self) -> Pt`). A type is `Clone` only when each value it holds is: a `List`, `Set`, `Map`, `Option`, `Result`, tuple or channel of a non-`Clone` type is not `Clone` (`xs.clone()` is `E0306`; write `let ys = xs`, which gives the same value), and `@derive(Clone)` on a type with a non-`Clone` field is `E1401`, one error that lists each field. Functions, `StringBuilder`, `()` and the other built-in types are `Clone`. Every type a std module declares is `Clone`. A clone of a std handle, such as `Child`, `TcpConn` or `Stmt`, shares the resource and opens no new one. A handle type that a program declares cannot derive `Clone` (`E1401`). A derive asks `T: Clone` only of a parameter that a field holds a value of, so `fn(T) -> Int` and a phantom `T` ask nothing. `Ord` synthesizes a lexicographic `.cmp(other) -> Ordering` and auto-includes `Eq` (`Ord: Eq`); enables `<`/`>`/`<=`/`>=`. Each name resolves by scope: in a module that declares its own `Eq`, `@derive(Eq)` names that trait and is rejected; write `import blink.core.{Eq as CoreEq}` and `@derive(CoreEq)`. Any name that is not a derivable compiler-known trait is `E1402 NotDerivable`. |
| `@modifies(...)` | fn | Reserves syntax for the future SMT backend (parses-and-validates only) |

## Effects: Handler Rows, Row Slots and Closures (effects, handlers, rows)

**The clause row (§4.7.1).** A handler value has the type `Handler[E ! R]`. `R` holds what its clauses perform outside the handler: each effect a clause calls, each `default.op` call, and each operation the handler omits (it forwards to the enclosing handler). The handler above has `R = IO.Print`. The `with` that installs the handler is charged `R`, so its fn must hold `R` (else `E0500` at the `with`; in `main`, a user effect in `R` that no outer `with` handles is `E0539`). The fn that builds the handler is not charged `R`. A forward goes to the handler in force at the `with`, not where the handler was built. A return type, parameter, field or `let` writes the row: `fn mk() -> Handler[IO ! IO] { handler IO { fn print(msg: Str) { io.println("[H] {msg}") } } }`. `Handler[IO]` there is a type mismatch (E0300), and the fix writes the row. A parameter `h: Handler[E ! _]` of a fn whose own row has `_` takes a handler of any clause row: inside the fn `_` is opaque, so `with h { .. }` is charged `_`, and each call is charged the clause row of the handler it passes, as for a closure parameter `fn() -> () ! _` (§4.15.2): `fn run_job(job: fn() -> () ! _, h: Handler[Audit ! _]) ! _ { with h { job() } }`. A call that passes `printing()` of type `Handler[Audit ! IO.Print]` from a fn without `IO.Print` is E0500, "call to `run_job` needs effect `IO.Print`, which `nightly` does not declare". `Handler[E ! _]` anywhere else (a return type, a field, a `let`, a parameter of a fn whose row has no `_`) is E0572. A `Handler[E ! _]` value does not fit a `Handler[E]` parameter (E0300).

An effect and an effect operation take no type parameters (`fn put[T](x: T)` and `effect Cell[T]` are `EffectOpTypeParams`, E0558). Declare the operation with concrete types and write a generic `fn` that calls it, as `io.println` does.

An operation can have a default body in the effect declaration (`fn b() { ... }`); a handler may omit it. The body may perform only the leaf sub-effect it is declared in; any other effect is `DerivedOpForeignEffect` (E0557), so move that logic to a plain `fn` with its own `!` row. `@handle_all` on an effect (or sub-effect) says a handler must write every operation that has no body; a handler that omits one warns `W0545 PartialHandler`. `IO.Read` is such an effect, so a test can handle it with `std.testing.stdin_from(text)`:

```blink
import std.testing.{stdin_from}
with stdin_from("1\n2") { /* code that reads stdin sees "1\n2" */ }
```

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

- A value never changes its row after it exists, and a list of slotted values never widens in place. A builder that adds a callback returns a new value with the union row: `std.http_server`'s `s.get(path, h)` (also `.post`, `.route(method, path, h)`, `.add(route)`, `.use(mw)`) returns a new `Server` with copied route lists, and `s` keeps its old row and its old routes. `server_serve(s)` is charged `Net.Listen, IO` and the slot of `s`, not the row of a route added later.
- A fn type's row is part of the type. A fn value with an effect that the expected row lacks is `E0574 EffectMismatchInFnType`: `apply(logger, 42)` where `apply` takes `f: fn(Int) -> Int` and `logger` does `IO.Log`. A pure fn fits an effectful fn type, and `_` takes any row. A closure or fn that touches a module `let mut` has `State` in its row, so it fits `fn() -> Int ! State` or `! _`, not `fn() -> Int`. In a parameter of a fn type the rule is reversed, and in a type argument (`List[fn() -> Int ! IO]`) the rows must match exactly. Widen the parameter to `! _` (and give the fn `! _`), give a struct a row slot, or remove the effect from the callback. A fn that returns a fn type with `! _` may not return a literal with an effect of its own: write `! (IO.Print, _)`.

## with, Closeable and BlockHandler: Details (closeable, blockhandler, on_panic)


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

## Standard Library

| Module | Description | Example |
|--------|-------------|---------|
| `std.args` | CLI argument parsing (flags, options, commands) | `import std.args` |
| `std.arena` | Arena introspection: `bytes_used() -> Int ! Arena` returns live bytes in the innermost active `with arena { }` block | `import std.arena` |
| `std.channel` | `Received[T]` | `import std.channel.{Received}` |
| `std.db` | The `DB` effect (`DB.Read`, `DB.Write`) with `Template[DB]` queries, `Stmt`, transactions; no driver: the SQLite driver is the package `blinklang/sqlite` | `import std.db` |
| `std.float` | Float helpers: `is_nan(x)` is `@pure`; `close_to(x, y, tol)` carries an `@ensures` clause. Methods: `x.is_nan()`, `x.close_to(y, t)`. There is no `fabs`: use the built-in `x.abs()`. Float's `==` and `<` are a total order (NaN == NaN, NaN sorts above every other value, -0.0 == 0.0); the built-in `x.ieee_eq(y)` is the IEEE 754 escape, where NaN is unequal to everything | `import std.float` |
| `std.http` | HTTP client and server. `Request` (`method`, `url`, `headers`, `body: Bytes`, `params`, `timeout_ms = 30000`) and `Response` (`status`, `headers`, `body: Bytes`) are ordinary types of this module, for client and server. Their methods are in the topic HTTP Messages. A `net` call, a field read and a method call need no import (`r.is_ok()`); `import std.http.{Request, Response}` only writes the names. `std.net` does not export them. `std.http` also exports `NetError` and `TlsFailure`, and no other name of `std.net`. | `import std.http` |
| `std.io` | Derived I/O combinators. `read_fully(fd: Int, n: Int) -> Result[Bytes, Errno] ! IO.Read, FS.Read, Net.Connect, Net.Listen, State` loops `libc.read_bytes` until exactly `n` bytes are read or EOF (a short read keeps looping; fewer than `n` is returned only at EOF, still `Ok`) | `import std.io` |
| `std.digest` | `Sha256`, `Sha512` (digests: `of(Bytes)`, `from_hex(Str) -> Option`, `to_hex`, `to_bytes`; `Eq`, `Clone`, `Debug`), `Sha256State`, `Sha512State` (hashers: `new()`, `update(mut self, Bytes)`, `finish()`), traits `Digest` and `DigestWriter[D]` (`D` is the digest `finish` gives) | `import std.digest.{Sha512, Sha512State}` |
| `std.mac` | `HmacKey` (`from_bytes(Bytes)`, `generate() ! Crypto.Random`; no `Eq`, no `to_bytes`), `HmacSha256`, `HmacSha512` (tags: `of(key, data)`, `verify(other)` in constant time, `from_hex`, `from_bytes`, `to_hex`, `to_bytes`; no `Eq`), `HmacSha256State`, `HmacSha512State` (`new(key)`, `update(mut self, Bytes)`, `finish()`), free fn `mac.equal(a, b)` for two `Bytes` in constant time. `==` on `Bytes` or `Str` is not constant time | `import std.mac.{HmacKey, HmacSha256}` |
| `std.errno` | `Errno` — newtype over `Int` (`pub type Errno { code: Int }`), the error arm of the `*_bytes` syscall wrappers. Read the code with `e.code` | `import std.errno` |
| `std.json` | JSON values and text: `JsonValue` (with `Debug`, `Display`) and `JsonError` (with `path`), `parse(text)`, `stringify(v)`, `pretty(v)`, `encode(x)` for a `Serialize` value and `decode[T](text)` for a type that derives `Deserialize`. The `json_*` node-index functions are removed | `import std.json` |
| `std.libc` | Curated libc syscall wrappers. `Pollfd`, `POLL_EVT_IN/PRI/OUT/ERR/HUP/NVAL` (foreign constants from `poll.h`), `poll(fds, timeout_ms) -> Result[List[Pollfd], Str] ! IO.Read, IO.Print, IO.Log, IO.Eprint, FS.Read, FS.Write, Net.Connect, Net.Listen, State, Time.Sleep` (semantics match `poll(2)`). Binary syscall wrappers returning `Result[…, Errno]`, each with the union of the rows of the calls that can make its fd: `read_bytes(fd, max)` (`! IO.Read, FS.Read, Net.Connect, Net.Listen, State`), `recv_bytes(fd, max)` (`! Net.Connect, Net.Listen, State`) and `getentropy_bytes(n)` (`! Rand`) → `Result[Bytes, Errno]`; `write_bytes(fd, data)` (`! IO.Print, IO.Log, IO.Eprint, FS.Write, Net.Connect, Net.Listen, State`) and `send_bytes(fd, data)` (`! Net.Connect, Net.Listen, State`) → `Result[Int, Errno]` (count written). Errno constants (foreign constants from `errno.h`): `ERR_INVAL`, `ERR_NOTSUP`, `ERR_EXIST`, `ERR_NOTEMPTY`. A short read/write is `Ok` with a shorter `Bytes` / smaller count; only a `-1` syscall return is `Err(Errno { code: rc })` | `import std.libc` |
| `std.password` | `PasswordHash`, an Argon2id hash (opaque; `Clone`, `Debug` as `PasswordHash(..)`; no `Eq`, `Display`, `Hash` or `Ord`): `PasswordHash.new(pwd) ! Crypto.Random` (16-byte salt, `m=19456`, `t=2`, `p=1`), `PasswordHash.parse(stored) -> Option` (canonical `argon2id` PHC strings with `v=19`; `m` at most 262144, `t` and `p` at most 16), `to_str()` (PHC text to store), pure `verify(pwd) -> Bool` (constant-time). | `import std.password.{PasswordHash}` |
| `std.net` | TCP and Unix-domain stream sockets: `TcpStream` (made by `tcp_connect`, methods need `Net.Connect`), `TcpListener` and `TcpConn` (made by `tcp_listen` and `TcpListener.accept`, methods need `Net.Listen`), `NetError` (`Timeout`, `ConnectionRefused`, `DnsFailure`, `TlsError(kind, msg)` (`kind` is a `TlsFailure`: `Untrusted`, `Expired`, `NameMismatch`, `NoTrustRoots`, `Handshake`, `Protocol`, `Truncated`), `InvalidUrl`, `BindError`, `ProtocolError`, `IoError`, `Os(op, code)`, `InvalidAddr(input)`, `InvalidCredential(msg)`), `tcp_listen(host, port) -> Result[TcpListener, NetError]`, `tcp_connect(host, port) -> Result[TcpStream, NetError]`; `tls_connect(host, port, *, server_name: Option[Str] = None, opts: TlsOptions = TlsOptions {}) -> Result[TlsStream, NetError]` (needs `Net.Connect`; `TlsOptions` is `verify: TlsVerify` (`Full` default, `ChainOnly` skips the name check, `Insecure` skips all checks), `roots: Option[TlsRoots]` (`None` uses the system store: `SSL_CERT_FILE`, `SSL_CERT_DIR`, then the OS paths), `identity: Option[ClientIdentity]`, `alpn: List[Str]` (an empty entry, one over 255 bytes or one with a newline is `InvalidAddr`) and `timeout_ms: Int = 30000`, which bounds connect and handshake; a name sets the check name and the SNI, an IP address sends no SNI and must match an IP SAN, and `server_name: Some("")` is `InvalidAddr`; `TlsStream` has `read(max)`, `read_bytes(max)`, `write`, `write_bytes`, `set_timeout(ms)`, `close()` and `alpn() -> Option[Str]`; a read of 0 bytes is a TLS close message, and an end with none is `TlsError(Truncated, ..)`; `TlsRoots.from_pem(pem: Bytes)` and `ClientIdentity.from_pem(cert, key)` return `Result[_, NetError]`, and a bad block or a key that does not match is `InvalidCredential(msg)`); `tls_upgrade(tcp: TcpStream, host, *, opts: TlsOptions = TlsOptions {}) -> Result[TlsStream, NetError]` (needs `Net.Connect`) runs the handshake on an open `TcpStream` after a plain step (STARTTLS, PostgreSQL `SSLRequest`); `host` is the server name, so `server_name:` is E0511; the `TcpStream` is used up on success and on failure: each later method but `close` panics with `TcpStream was upgraded to TLS at <file>:<line>:<col>; use the TlsStream`, `close` does nothing, a failed call closes the socket, the `set_timeout` value carries over, and `opts.timeout_ms` bounds the handshake only; `unix_listen(path) -> Result[UnixListener, NetError]` and `unix_connect(path) -> Result[UnixStream, NetError]`; `UnixListener` has `accept() -> Result[UnixConn, NetError]`, `accept_timeout(wait: Duration) -> Result[UnixConn?, NetError]` (`Ok(None)` when no client comes in `wait`; `Duration.ms(0)` checks once, a wait under 1 ms waits 1 ms, a negative wait is `Os("accept", EINVAL)`) and `close()`; `UnixConn` and `UnixStream` have `read_line() -> Result[Str?, NetError]`, `write(data) -> Result[(), NetError]`, `peer_uid() -> Result[Int, NetError]` (the user id of the process at the other end; `Os("peer_uid", ENOTSUP)` on a host with no call for it) and `close()`; each of the three has `is_closed() -> Bool` (`true` once this program closed it through any copy; no I/O; a peer hangup does not change it, and it tells only the state at the time of the call); `unix_peer_uid_supported() -> Bool` tells if the host has that call and needs no effect; `unix_listen` and every `UnixListener` and `UnixConn` call need `Net.Listen`, and `unix_connect` and every `UnixStream` call need `Net.Connect`; `wait_any(items: List[Waitable], wait: Duration) -> Result[List[Int], NetError]` waits until one or more items are ready and gives their indexes in ascending order, or `Ok([])` when `wait` ends first; `Waitable` is `Listener(UnixListener)`, `Conn(UnixConn)`, `Stream(UnixStream)` or `Fd(Int)` (an fd the program made, such as a pipe end); a listener is ready when a client waits, the others when data waits or at a hangup or end of file, and readiness is a level; a negative wait is `Os("poll", EINVAL)`; a handle in the list that this program closed, before or during the wait, or an `Fd` that is not open, fails the whole wait with `Os("poll", EBADF)` (a close during the wait does not end it early): drop the closed handles with `live.filter(fn(c) { !c.is_closed() })` and wait again; the row of `wait_any` is always `! Net.Listen, Net.Connect, State, Time.Sleep` | `import std.net` |
| `std.panic` | `PanicInfo`, the type a panic hook takes | `import std.panic.{PanicInfo}` |
| `std.path` | Path utilities: `path_join(a, b)`, `path_dirname(path)`, `path_basename(path)`, `path_parent(path)` (POSIX `dirname(1)` semantics — strips trailing slashes before walking up) | `import std.path` |
| `std.process` | Process types: `Child`, which `process.spawn(cmd, args)` returns; `process.wait(child)` returns its `ProcessResult` and `process.signal(child, sig)` signals it. `ProcessResult.end: ChildEnd`, `ProcessResult.success() -> Bool`, `ChildEnd`, `LimitKind`, `signal_name(n)`. Signal constants (foreign constants: the target's C headers set each number): `SIGHUP`, `SIGINT`, `SIGQUIT`, `SIGABRT`, `SIGBUS`, `SIGKILL`, `SIGSEGV`, `SIGTERM`, `SIGXCPU` | `import std.process` |
| `std.random` | Random helpers over the `Rand` effect: `shuffle[T](xs) -> List[T]` (Fisher-Yates, a new list) and `choice[T](xs) -> Option[T]` (`None` for an empty list). Call them by their bare names; `rand.shuffle(xs)` is E0505, and its fix calls the helper through `std.random` and adds the import it needs | `import std.random.{shuffle, choice}` |
| `std.semver` | Semantic version parsing and constraints | `import std.semver` |
| `std.testing` | Test helpers: `capture_log`, `capture_print`, `capture_eprint` (handler factories that intercept IO for assertions; `capture_eprint` has type `Handler[IO.Eprint]`, and a panic message does not land in its list); `assert_close(a, b, tol)`, `assert_close_rel(a, b, rel)` (float assertions, panic on NaN / negative tol); `for_each[T](cases: List[(Str, T)], body: fn(T))` (table-driven test helper); `skip(reason: Str)` (skip a test from its body; rejected outside tests as `E0827`); `cleanup(action: fn() -> () ! _) -> Cleanup[! _]` (a `with cleanup(f) { ... }` runs `f` on each exit from the block, normal or by `?`, `return`, an assert failure or `skip()`; the `with` is charged the row of `f`) | `import std.testing` |
| `std.term` | Terminal styling and control: ANSI colors (`red`, `green`, `blue`, etc.), text styles (`bold`, `dim`, `italic`, `underline`, `strikethrough`), background colors, TTY detection and size (`is_tty() -> Bool` and `terminal_width() -> Int` and `terminal_height() -> Int` need `IO.Print`; `is_stderr_tty() -> Bool` needs `IO.Log`; `terminal_width()` and `terminal_height()` give 80 and 24 with no terminal; no handler intercepts them; there is no `term` handle, so `term.width()` is E0505, and E0506 without the import), cursor control (`move_up`, `clear_screen`, `hide_cursor`, etc.) | `import std.term` |
| `std.toml` | TOML parser. `toml_parse_doc(s)` returns a `TomlDoc`: each entry's path segments (`TomlSeg`), value and spans (`TomlEntry`), and each header (`TomlHeader`), the first syntax error (`TomlDoc.error`, a `TomlError` with a `TomlFault`) and each duplicate key or table (`TomlDoc.duplicates`). It reads TOML 1.0. `toml_parse(s)` fills the global store and returns -1 for an error or a duplicate | `import std.toml` |

## Prelude Modules (auto-imported, no `import` needed)

| Module | Functions |
|--------|-----------|
| `std.str` | Methods of `Str` live here; it has no `pub` free functions (§3.2 *Removed function forms*) |
| `std.num` | Number parsing is `Str.parse_int()` and `Str.parse_float()`; it has no `pub` free functions |
| `std.sb` | StringBuilder extensions |
| `std.bytes` | Bytes type operations |
| `std.time` | Duration/Instant constructors and methods; `Monotonic` (`time.monotonic()`, `Monotonic.from_offset(d)`, `b.since(a) -> Duration`) |
| `std.traits` | Core traits: `Closeable`, `BlockHandler`, `Sized`, `Contains`, `From[T]`, `Into[T]`, `TryFrom[T]`, `TryInto[T]`, `ConversionError`, `StrOps`, `ListOps`, `MapOps`, `SetOps`, `BytesOps`, `StringBuildOps`, `Joinable`. `Sized` is the canonical length / emptiness trait — `Str`, `List`, `Map`, `Set`, `Bytes`, and `StringBuilder` all provide it (uniform `.len()` / `.is_empty()`). |

Run `blink doc <module>` for full documentation (e.g. `blink doc std.args`).
Run `blink doc --list` to list available modules.

## Gotchas: Processes and Ranges (gotchas)

- `process.spawn` gives `Err` EAGAIN when too many children are not yet waited: wait on every `Child` you spawn. EMFILE comes at about 510 children at `ulimit -n 1024`: raise `ulimit -n`
- `(0..3) == (0..=2)` is `false`: `==` on ranges compares start, end and kind (`..` or `..=`), not the elements. Collect both sides to compare elements: `let a: List[Int] = (0..3).into_iter().collect()`. `Range[T]` is `Eq` for every `T`, and `Debug` and `Clone` when `T` is. It has no `Hash` (E1400 as a `Map` key or `Set` element), no `Ord` and no `Display` (E0523).
- A range with no end or no start (`0..`, `..5`) is E1100. `0..<n` gets a fix and `0...n` gets help. `0..1..2` is E1141. `@derive(Hash)` or `@derive(Ord)` over a `Range` field is E1401.
- `(0..3) == (0..=2)` is `false`: `==` on ranges compares start, end and kind (`..` or `..=`), not the elements. Collect both sides to compare elements: `let a: List[Int] = (0..3).into_iter().collect()`. `Range[T]` is `Eq` for every `T`, and `Debug` and `Clone` when `T` is. It has no `Hash` (E1400 as a `Map` key or `Set` element), no `Ord` and no `Display` (E0523).
- A range with no end or no start (`0..`, `..5`) is E1100. `0..<n` gets a fix and `0...n` gets help. `0..1..2` is E1141. `@derive(Hash)` or `@derive(Ord)` over a `Range` field is E1401.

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
# A test record can hold other_panics: [{message}], the panics of tasks that came after the first
# outcome (human output: "also panicked:" lines). It does not change status or exit code.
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
# E0860 the C compiler (cc, or zig cc for --target) could not start, or a signal ended it: the host is
# the cause, exit 1, no span. A cc that runs and exits non-zero, any status, is I0017.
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

## Emit modes (`--emit`)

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

## Compiler Daemon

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

## Debugging & Inspection Flags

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

## Runtime Execution Tracing (`--trace`)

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

## Trace Notes (`trace.log`)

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

## Low-level Compiler Flags (blinkc)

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

## The `! Arena` effect marker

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

## When to reach for `with arena { }`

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

## Execution timeline: `with h1, arena, h2 { body }`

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

## Arena: Worked Example (arena)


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

## Nested arenas

Each `with arena { }` snapshots its own outer target at `enter()`. Inner
tails promote into the outer arena; the outermost block promotes into the
GC heap. No handler-stack walk, no extra TLS slots — see spec §5.2.1 pt 4.

## Arena: Nested Closure Captures (arena)


Closure-typed tails whose captures include other closures (or arena-allocated
values reachable through those closures) now promote correctly. Each
`blink_closure` carries a per-capture type-descriptor table; the generated
`blink_9promoteclosure_<Mangled>` walks it and recurses structurally, so a
closure capturing a closure capturing a list-of-records deep-copies in one
pass. See `decisions/arena-nested-closure-capture-promotion.md`.

## Arena: Early Exits (arena)


`return expr` and `expr?` inside `with arena { body }` promote `expr` into
the same target the tail would have used, then run `arena.exit(false)` (which
still destroys the inner arena), then propagate. See spec §5.2.1 pt 2.

## Arena: Diagnostics (arena)


- `E0700 ArenaValueEscapes` — value allocated in the block reaches a
  non-promotable position (closure capture, field store on an outside
  target, argument to a non-arena-local parameter, etc.). An assignment of
  what a built-in method makes in the block (`xs.map(f)`, `s.concat("b")`)
  counts too, and so does what may come out of a value the block fills, by
  `m.get(k).unwrap()`, a field, a pattern or a `for`. A put in any branch counts.
  Return the value from the block instead. E0700 prints the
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

## Language Facts, Part 1 (facts, key facts)

- `fn` keyword, `{ }` braces, no semicolons, newline-separated statements
- `"double quotes"` only, universal interpolation: `"Hello, {name}!"`
- A hole must not start with `{` (E1130): write `\{` for a literal brace, `"{({ ... })}"` for a block
- Square bracket generics: `List[T]`, `Map[K, V]`, `Result[T, E]`
- Error handling: `Result[T, E]` + `?` propagation, `Option[T]` + `??` default
- Effects: `fn foo() ! IO, DB` — tracked in signatures, provided by handlers
- A type that stores a callback with a `_` row has one row slot: `type Cleanup[! _] { action: fn() -> () ! _ }`, used as `Cleanup[! FS.Delete]`; bare `Cleanup` is the empty row. A literal takes the slot from its closures, and a call of the stored closure (or a `with` on the value) is charged the slot. A value never changes its row: a builder such as `Server.get` returns a new value. Bad slots are E0551, E0571-E0573
- A closure's effect row is charged where the closure is called, or passed to a `! _` param or a built-in that runs it (`map`, `async.spawn`), never where it is written; the row stays on the closure type. `let f = fn() { io.println("x") }` charges nothing; `f()` in a fn without `IO.Print` is E0500 at `f()` (E0539 in `main` for a user effect), with a note naming the closure binding and the op line. A pass to a `! _` param is E0500 "call to `apply` needs effect `IO.Print`, which `f` does not declare". A fn that calls its own `! _` fn param must have `_` in its row; one that only stores it (`fn job(f: fn() ! _) -> Job[! _]`) needs none
- A fn that reads or writes a module-level `let mut`, calls a fn or a fn value whose row declares `State` (such as `Stmt.new()`), or holds a `with` of a handler whose clause row has `State` has `State` in its row. A private fn, a closure, `main` and a test block get it from the compiler; a `pub fn` or a trait impl method writes it (`pub fn next_id() -> Int ! State`), or it is E0552; `blink fix` adds it. A trait method with a default body writes it too, in any trait (`fn count(self) -> Int ! State { hits }`, or `! State, _` in a `! _` method), or it is E0552 at the trait method name; `blink fix` does not add this one. A fn value passed to `async.spawn` whose row has `State` is E0651: pass the data in, return it from the task, or use a `Channel`
- `io.println(...)` not `print(...)` — IO goes through effect handles
- NO `+` or `+=` on strings (E0521) — use interpolation or `.concat()`
- `mut` goes on each name in a pattern: `let (mut x, y) = pair`, `for (k, mut v) in pairs`, `Some(mut n) =>`. `let mut (x, y)` is `E0613`; `blink fix` rewrites it
- An assignment to a parameter or to a field of one (`c.at = 5`, `self.n += 1`) is `E0612`, with or without `mut`: it changes only this function's copy. Shadow it at the top of the body, `let mut c = c`, or return a new value
- A mutating method (one that declares `mut self`, such as `push`, `insert`, `write`) needs a `let mut`, a `mut` binder or a `mut` parameter at the root of its receiver, else `E0610`. `self`, closure parameters, `with … as` names and module-level `let` are roots too. `blink fix` inserts the `mut`. An impl method may not add `mut` to a parameter that its trait declares without it: `E0614`.
- Before 1.0 a new error is an error in the first release that has it; there is no warning release. An error that has a fix keeps it, and `blink fix` applies it. The warning-first rule applies from 1.0
- The unit type is `()`. `Void` exists only in `Ptr[Void]`
- A type parameter cannot be `Void`, written or inferred. With `fn is_null_any[T](p: Ptr[T]) -> Bool` and `vp: Ptr[Void]`, `is_null_any(vp)` is E0828 at `vp`: "`T := Void` is inferred from `vp: Ptr[Void]`". So is `Box { p: vp }` for `type Box[T] { p: Ptr[T] }`. Only `null_ptr[Void]()` and `scope.take(ptr)` accept a `Void` pointee. Call the method on the pointer (`vp.is_null()`) or write the fn for `Ptr[Void]`. A C out-param that fills a `void*` is a `Ptr[Void]` cell: `scope.alloc[Ptr[Void]]()`
- No silent type defaults: an empty `[]`, a bare `None` or an unused `Map.new()` is `E0301`. Annotate it, or write `Map.new[K, V]()`, `Set.new[T]()`
- One empty form per type: `[]` for `List`, `Map.new()`, `Set.new()`, `Bytes.new()`, `StringBuilder.new()`. `Map()`, `Set()`, `Bytes()` and `List.new()` do not exist: each is an error (E0504 or E0505) with a fix
- A type-scoped fn is declared `fn T.name(...)` with no `self`, in the module that declares `T` (§2.12.3), and called `T.name(...)`: `pub fn Duration.ms(ms: Int) -> Duration` is `Duration.ms(5)`.
- A struct and an enum variant may share a name. Variants are written `Enum.Variant` in expressions; patterns resolve by the matched type. A variant named like its own enum is E0518. A file cannot rename its module: its path names it, and `@module` is E1008. A bare name that a sibling file declares gives E0504 with a help naming that file.
- Integer literals are decimal, `0x`, `0b` or `0o`; `_` goes between digits (`0xFF_00`, `1_000`); no leading zero (`0755` is `E1137`, write `0o755`). `1e5` and `1.5e-3` are `Float`; the exponent is lowercase `e` with `-` only. An integer literal must fit its type (`let x: U8 = 300` is `E0318`); a literal with no expected type, or one that meets an unsolved type variable (`id(N)`), is `Int`. `-128` and `-(128)` are one literal, so `let b: I8 = -128` is valid. A tree of only literals (`x + (2 * 3)`) takes the type of the other operand
- Type parameters are rigid in a generic body: arithmetic, `==` and `<` on `T` need a bound (`T: Add`, `T: Eq`, `T: Ord`), else `E0306` in the body. The same holds when `T` is inside the operand: `xs == ys` with `xs: List[T]` needs `[T: Eq]`, and `a < b` with `a: Rk[T]` for `@derive(Eq, Ord) type Rk[T]` needs `[T: Ord]`. A range `lo..hi` with `lo: T` needs `[T: Ord]`. A derived method named on such a type is the same: `b.debug()` with `b: Box[T]` needs `[T: Debug]`, and `b.hash()`, `b.to_json()` and `Box.from_json(j)` need `[T: Hash]`, `[T: Serialize]` and `[T: Deserialize]`, else `E0306` (the member is looked up on `Box[T]`, so it is not `E0505`). Bounds are checked at the call (`E0306`). A conversion in the body is checked once, at the definition: `Int.from(a)` with `a: T` needs `[T: Into[Int]]`, and `Int.try_from(a)` needs `[T: TryInto[Int]]`, else `E0306` in the body whether or not code calls it. `T.from(x)` needs `[T: From[S]]` with `S` the type of `x` (`E0505`). A conversion into a type parameter needs a `From` bound on that parameter. `fn h[T](a: Int) -> T { a.into() }` is error E0306 at the definition, with no caller needed. Help: write `[T: From[Int]]`; for `a.try_into()`, `[T: TryFrom[Int]]`; in an impl body, `impl[T: From[Int]]`. When the source or the target of a conversion holds a type parameter, a failed conversion is E0306. When neither does, it is E0312. When no bound can fix it (`xs.into()` from `List[Int]` into `List[T]`), E0306 says `note: no bound fixes this; a bound on a type parameter does not give this impl`. Convert each element: `xs.map(fn(x: Int) -> T { x.into() })` with `[T: From[Int]]`. An associated type `S.Out` has no bounds: `Int.from(x)` with `x: S.Out` is `E0306`, `x.into()` is `E0505`, and a `Set`/`Map` key that holds it is `E1400`, in the body. A conversion on `Self` in a trait default body is `E0305` unless a supertrait gives it (`trait Tr: Into[Str]`). A bound on a type declaration (`type S[T: Tr]`) holds wherever a program writes or infers `S[X]`. Explicit call type arguments: `f[T](x)`
- `Self` is the impl's type only in the impl body. A `Self` in an impl header (the trait, the target, their type arguments, the binders, the `where` clause) is `E0569`: write the type, `impl From[Point] for Point`. A trait header keeps `Self`
- In an impl body `Self.V(..)`, `Self { x: 1 }` and a `Self.V` or `Self { x }` pattern compile as the type name does. In a trait default body each is `E0570`: `Self` is abstract there, so declare `fn make() -> Self` in the trait and call `Self.make()`
- `E0324 InstantiationCycle`: a generic fn or type that needs a larger copy of itself, for example `fn r[T](x: T, n: Int) { r[List[T]]([x], n - 1) }` or `type P[T] { Node(p: P[(T, T)]) }`. It is an error even if unused, and `n` plays no part. Repair with a recursive type: `type Nest[T] { One(v: T), Many(items: List[Nest[T]]) }`
- An alias whose expansion reaches itself (`type A = A`, `type L = List[L]`, `type F = fn(Int) -> F`) is error E0327 CyclicTypeAlias. To make a recursive type, declare a struct: `type L { items: List[L] }`.
- `Clone` is derive-only: `impl Clone for T` is E1403 WrittenCloneImpl at the impl header; `blink fix` turns a body that copies each field (or returns `self`) into `@derive(Clone)`. `x.clone()` gives the same value as `let y = x`; for a copy that does more work, write a method with its own name (`fn dup(self) -> Pt`). A type is `Clone` only when each value it holds is: `List[NoClone]` is not `Clone` (`xs.clone()` is E0306; write `let ys = xs`), and `@derive(Clone)` on a type with a non-`Clone` field is E1401. Functions, `StringBuilder`, `()` and the other built-in types are `Clone`. Every std type is `Clone` too. A clone of a std handle (`Child`, `TcpConn`, `Stmt`) shares the resource and opens no new one. A handle type a program declares cannot derive `Clone` (E1401). A derive asks `T: Clone` only of a parameter a field holds a value of (not `fn(T) -> Int`, not a phantom `T`).
- `@derive`, `@where`, `@invariant`, `@ffi.struct`, `@ffi.opaque` on a type alias are E1110. `@src`, `@deprecated`, `@allow` are legal on an alias and describe the name. `blink fix` deletes the `@derive` line on an alias; to derive, put `@derive` on the struct or enum the alias names, or declare a newtype.
- `E0325 InstanceLimit`: the program needs more than 1,048,576 total weight of generic instances. An instance weighs 1 plus the nodes in its type arguments. No flag changes the limit.
- A call from a fn to itself follows the rule of any other call: `r([], n - 1)` in `fn r[T]` is `E0301`; write `r[T]([], n - 1)`.

## Language Facts, Part 2 (facts, key facts)

- A method may declare its own type parameters: `fn m[U](self, ...)` in a trait, impl or default method. One instance exists per (impl binders, method binders). Brackets after a method name fill only the method's own binders: `c.m[Int]()`, `Tr.m[Int](c)`. A wrong count is E0303. An impl method repeats its trait method's binder list: same count, same position, same bounds, names may differ. A mismatch is E0906. An unfixed binder at a bare call is E0301, and the help prints the receiver. W0604 on a trait method binder fires only on a `final` default. No two type binders in scope share a name (E0326).
- Ranges: `0..n` excludes `n`, `0..=n` includes it (Kotlin's `1..n` includes the end). A bound is any expression: `for i in 0..n + 1` is `0..(n + 1)`, `lo..hi` and `xs.len()..4` are legal. No open-ended range (`0..`) and no `0..<n`; `a..b..c` is `E1141`
- `Bytes.debug()` is `"Bytes(" + b.to_hex() + ")"`: `Bytes.from_str("hi").debug()` is `Bytes(6869)`, empty bytes are `Bytes()`. The text is the same in `@derive(Debug)` fields, in the `debug()` of a `List`, `Option` or `Map`, in traces, and in the `unwrap` and `assert_eq` message of a `Bytes` value. `debug()` never cuts its output (a trace cuts at 200 characters). The text is not source: `Bytes(6869)` is not a call and does not rebuild the value
- A tuple's `debug()` is each element's debug text in parentheses: `(1, "a").debug()` is `(1, "a")`, also in fields, containers and the `assert_eq` message
- `JsonValue.debug()` is the variant form: `Object([("a", Int(1))])`, `Float(NaN)`, `Null`. `"{v}"` is compact JSON, the same bytes as `json.stringify(v)` (NaN gives `null`). `JsonError` has `Eq`, `Clone` and `Debug`
- `json.parse` (and `json.decode`) accepts nesting depth 512 or less; deeper input is `Err(JsonError)` with `path: ""` and the line and column of the first `[` or `{` past 512, never a crash. `json.stringify`, `json.pretty`, `"{v}"`, `v.debug()` and `==` on `JsonValue` return at any depth; your own recursive walk of a deep value can still overflow the stack
- Keyword parameters follow `*,`: `fn f(a: Int, *, b: Str = "x")`. Defaults are constants
- A default must fit every instance of a parameter type that names a type parameter: `x: T = 3` is `E0300`, `x: Option[T] = None` and `xs: List[T] = []` fit. A default never fixes `T`. `[]` is a const only as a keyword or field default
- Scope stop (§4.13): a task panic stops the other tasks of the scope at a stop point (`await`, `send`, `recv`, `recv_timeout`, `spawn`, `time.sleep`, scope exit, the start of any foreign wait such as `fs.write` or `io.println`); `accept` and a socket read end early on a stop only while nothing has arrived, so a stop never loses a connection or bytes. A cleanup is not stopped. The default panic report of a task has the line `  in the task spawned at file:line:col`, and `await` on a stopped task names the spawn. A wait that no task can end is a deadlock panic, also in a cleanup (after `?` or `return` it fails the test; during an unwind it is an E0824 warning).
- Waits (§4.13): a task that waits never stops other tasks. There is no preemption: a loop with no wait keeps its CPU. A call of an `@ffi` fn whose row is not `! ()`, and a built-in operation that reaches the world (`fs`, `net`, `process.run`, `time.sleep`, `io.println`), is a foreign wait. At least 64 foreign waits run at once; past the limit a call waits for a place, and the first one writes one warning on stderr. `BLINK_MAX_FOREIGN_WAITS=512` sets the limit; a value below 64 or not a number exits 2 before `main`. When every task waits for another task, the program panics (exit 101) and the report names each wait
- A failed `assert` or a `skip()` in a task is the result of the test that opened the scope (`failed` or `skipped`, never `panicked`). The first failure in time is the result, in a test and in a `for_each` case; a later one is in `other_panics`. A panic of a cleanup that a stop ran is an E0824 entry; a failed assertion in it fails the test. A scope that a cleanup opens after `skip()` is not stopped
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
- Hook: `with on_panic(f)` in main's body, once, f: fn(PanicInfo) -> Never. PanicInfo { message: Str, file: Str, line: Int? }. `PanicInfo` is a type of `std.panic`: write `import std.panic.{PanicInfo}` to name it. `with on_panic(f)` and a closure hook `fn(p) {...}` need no import. A qualifier is used only in `q.y`; `panic("x")` stays the built-in after `import std.panic.{PanicInfo}`. Runs at the panic point, nothing unwinds, row charged to main. Not a catch. A panic in the hook gives the default report and exit 101. A hook elsewhere or a second hook is E0565. E0565 labels: `on_panic` is only a `with` item / outside `main` (a closure adds a note) / in a `test` block / a second `on_panic` in `main` / `with on_panic(f) as x` gives no value to bind (span `as x`, help remove `as x`). A binding named `on_panic` hides the built-in; the E0300/E0839 at the item notes the hiding binding. Under `blink test` the hook never runs; test it by calling it directly under mock_env(Map.new()) and assert_panics.
- `trace.log(channel, msg)` writes `[trace:<channel>] <msg>` to stderr when `BLINK_TRACE_CHANNELS` turns the channel on. It has no row and no handler sees it. The program reads the var once, at start: a `,` list, each item trimmed of space and tab, empty items skipped, exact case, `all` anywhere turns on every channel. `msg` is not evaluated when the channel is off. Under `--trace` it writes a `note` event in place of the line, with `channel` and `msg`, or nothing when no traced frame is on its thread; `event:note`, `fn:`, `module:` and `depth:` select it, and `effect:` and `state:` never do. `msg` is lazy and may only read state; anything else is E0566. A fn, parameter or local named `trace` hides `trace.log` in its own scope; a fn of another module does not
- `blink test` ends each test binary after a 10m timeout. `--timeout`, `--memory` and `--processes` set the limits (`30m`, `2G`, `1024`; `none` turns one off); `[test] timeout = "30m"` in blink.toml sets the timeout. A bad value exits 2 before any build
- Packages: a package name is `org/name` (`name = "blinklang/sqlite"`) or a bare name for a package that is never a dependency. Each segment matches `[a-z][a-z0-9_]*`; no hyphens. The entry file is `src/<last segment>.bl`. In blink.toml, quote each dependency key: `"blinklang/sqlite" = { git = "https://github.com/blinklang/sqlite.git", tag = "v0.1.0" }`. The key must equal the dependency's `[package].name` (E1026). Import a dependency by its name with `.` for `/`: `import blinklang.sqlite` binds `sqlite`; `import blinklang.sqlite.protocol` is `src/protocol.bl` of that package. A bare `import sqlite` finds only local `src/sqlite.bl`. The orgs `std` and `blink` are reserved.

## Standard Library Modules (standard, stdlib, modules)


`std.args` (CLI parsing), `std.db` (the DB effect interface; a driver `connect` takes `pool_timeout`, default 10 s, for each wait for a free connection, and a wait that reaches it gives `Err(DBError.PoolTimeout(msg))`; the SQLite driver is the package `blinklang/sqlite`; the `with` of a connection finalizes each open `Stmt` and closes the database when it exits, also by `?`, `return`, `break` or a caught panic; an uncaught panic skips that exit), `std.http` (HTTP client/server), `std.json` (JSON), `std.net` (TCP and Unix-domain sockets; `wait_any` waits on several Unix handles at once, and on `Os("poll", EBADF)` a loop drops the handles that `is_closed()` reports and waits again; `is_closed()` reports only a close by this program, at the time of the call), `std.channel` (`ch.recv_timeout(wait)` uses the real clock, so mock_clock has no effect; import the type only to write its name; it has no `unwrap`, `ok`, `??` or `?`; a loop that retries after `TimedOut` hides a deadlock that `recv()` reports), `std.panic` (`PanicInfo`), `std.path` (path utilities), `std.random` (`shuffle`, `choice`), `std.semver` (versions), `std.toml` (TOML).
Prelude (auto-imported): `std.str` (string ops), `std.list` (list HOFs), `std.map` (map HOFs), `std.num`, `std.sb`, `std.bytes`, `std.time`, `std.traits` (core traits).
Run `blink doc --list` to list modules, `blink doc <module>` for details.

## HTTP Messages (http, request, response, headers)

`import std.http` gives `Request`, `Response` and `Headers`. Each method returns a value or a changed copy; none changes the receiver. The traits `RequestOps`, `ResponseOps` and `HeadersOps` are not sealed.

```blink fragment
Request.new(method, url)          // no header lines, empty body
Response.new(status, body: Str)   // sets no header
Response.ok(s) / bad_request(s) / unauthorized(s) / not_found(s) / internal_error(s)
                                  // text/plain; charset=utf-8
Response.json(value)              // 200, value encoded as JSON, application/json
Headers.new()                     // no lines

req.path()                // path of url as sent: no scheme, host, query, fragment; not decoded; "" is "/"
req.param(name)           // -> Option[Str]: a route parameter, decoded; only the router sets them
req.query(name)           // -> Option[Str]: first query value, decoded (+ is a space); a bad escape skips the pair
req.query_all(name)       // -> List[Str]
req.header(name)          // -> Option[Str]: first line of this name; same as req.headers.get(name)
req.cookie(name)          // -> Option[Str]: first cookie of exactly this name, not decoded
req.json()                // -> Result[JsonValue, JsonError]: Err when the body is not UTF-8 or not JSON
req.with_body(s)          // text body
req.with_body_bytes(b)    // body of any bytes
req.with_header(name, v)  // replaces each line of this name with one line
req.with_added_header(name, v)  // adds one more line
req.with_query(name, v)   // encodes the pair and adds it to the query of url
req.with_param(name, v)   // sets a route parameter; does not change url
req.with_timeout(ms)

resp.header(name) / resp.json() / resp.with_header(name, v) / resp.with_added_header(name, v)
resp.is_ok()              // status is 2xx

headers.get(name)         // -> Option[Str]: value of the first line of this name
headers.get_all(name)     // -> List[Str]: each value of this name, in order
headers.entries()         // -> List[(Str, Str)]: each line, in order, name as written or received
```

Header names compare without ASCII case: only A-Z fold.

`path` is a method: `req.path()`, not a field. `body` is `Bytes` on both messages: read text with `body.to_str()`, which is `Err` for bytes that are not UTF-8, and JSON with `.json()`. `headers` is an opaque `Headers`: read it with `get`, `get_all` and `entries`. A header line that fails the send check (a control character in a value, or a name that is not a token) fails the send with `NetError.InvalidRequest`, and the message names the header, not its value. The server answers 400 to a bad escape in the path or the query, and to a `..` piece in the path; a `..` in the query or the body is not a 400.

`std.http_server` builds a server with methods; each returns a new `Server`, and the old value keeps its routes:

```blink fragment
import std.http_server.{Server, Route, ServerLimits}
net.listen(host, port)
    .use(mw)                         // wraps each route added after it; the first .use is outermost
    .get("/users/:id", h)            // .get and .post are short forms of .route(method, pattern, h)
    .route("PUT", "/users/:id", h)   // PUT, DELETE and others go through .route
    .add(Route.get("/x", h).on_error(eh))   // a route error handler wins over the server one
    .with_error_handler(eh)          // fn(Request, ServerError) -> Response
    .with_limits(ServerLimits { connections: 200, handler: Some(Duration.seconds(30)) })   // replaces all limits
    .stop_on(ch)                     // Channel[T]: a value on ch, or its close, stops the server
// mw: fn(next: fn(Request) -> Response ! _) -> (fn(Request) -> Response ! _)
```

No middleware runs on a 404. The row slot of the result is the slot of the receiver plus the row of the new handler or middleware. A pure `next` (`fn(Request) -> Response`) in a middleware is E0574; a fn that adds routes with an effect names it: `-> Server[! (IO.Log, _)]`. `net.serve(srv)` is charged `Net.Listen` and the slot of `srv`, and nothing else; a `handler Net.Listen` can answer `net.listen` and `net.serve`.

Each server has limits, and a field that `ServerLimits { .. }` omits keeps its default:

| Field | Default | When it ends |
|---|---|---|
| `read` | 10 s | the whole request did not arrive: 408, close |
| `idle` | 75 s | no next request on a kept connection: close |
| `write` | 10 s | the client did not take the whole answer: close |
| `handler` | `None` | the error handler gets `ServerError.Timeout`, else a plain 503; the handler runs on and its answer is dropped |
| `header_bytes` | 65536 | 431, close |
| `body_bytes` | 1048576 | 413, close |
| `connections` | 1024 | the server closes the longest-idle kept connection, or accepts no more until one ends |
| `drain` | 20 s | after a stop: a request with no started response gets `ServerError.Timeout` (503), the others lose their connection |

A 400, 408, 413 or 431 calls no error handler. A limit of zero or less makes `net.serve` return `Err(ServerError.Internal(..))`.

`net.serve` runs until SIGTERM, SIGINT or `stop_on` stops it. It then closes the listener and the idle connections, lets the open requests end with `Connection: close`, and returns `Ok(())`. If a request is still open after `drain`, it returns `Err(ServerError.Timeout(..))` once the last handler has ended. A second SIGTERM or SIGINT ends the process at once with 143 or 130. Code after `net.serve` runs, so close a database there. The server writes a line to stderr at the start of a drain, at its deadline and at its end.

A `process.trap` that is open before `net.serve` keeps its signals, so a program that traps SIGTERM has no drain on SIGTERM unless it writes `.stop_on(trap.channel())`. Give each server its own `stop_on` channel: one value stops only the server that receives it, while a close stops each server on the channel. While `net.serve` holds a signal, `process.trap` on it is `Err` EBUSY.

A panic in middleware, in a route handler or in a task of the handler ends that request only. The `with` cleanups run with `ok=false`, the error handler gets `ServerError.HandlerPanic(msg)`, and the server goes on. With no error handler the client gets a plain 500 that does not hold the panic text. A panic in the error handler gives the same plain 500. `on_panic` does not run. Each panic writes one line to stderr with the method, the route pattern (not the path), the message and the place:

```text
blink: panic in GET /lease/:id: lease table is broken at src/main.bl:10
blink: panic in GET /report: no rows at src/main.bl:7 (task spawned at src/main.bl:6)
```

## DB Sessions (db, session, savepoint, driver)

A driver handler makes a `Session` in `open_session` and ends it in `close_session` (§4.4.4). `Session.new(slot: n)` makes one and `s.slot()` reads the `Int` back; two sessions are equal when their slots are equal. Code that is not a driver uses `db.transaction()`.

```blink fragment
db.open_session(None)            // -> Result[Session, DBError] (DB.Write): BEGIN on a free connection
db.open_session(Some(p))         // a savepoint on the connection of p
db.close_session(s, commit)      // commit or roll back s; then s has ended
db.query_on(s, t"...") / db.query_one_on(s, ..) / db.prepare_on(s, ..)   // DB.Read
db.exec_on(s, t"...") / db.execute_on(s, ..)                             // DB.Write
```

Each `_on` op runs on the connection of `s`, in the session; a `Stmt` from `prepare_on` belongs to `s`. The default body of each `_on` op calls the op without `_on`, and the default `open_session` and `close_session` use `begin`, `commit`, `rollback` and `SAVEPOINT blink_sp`, so a handler that omits them still runs `transaction()`.
