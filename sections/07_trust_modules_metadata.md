## 9. Trust Boundaries & FFI

Blink's type system, effect system, and contract system form a closed verification envelope. Everything inside that envelope is compiler-checked. FFI crosses the boundary of that envelope — foreign code is unverified, untyped (from Blink's perspective), and potentially unsafe. The language treats this boundary explicitly.

### 9.1 FFI Rules and Annotations

Every foreign function binding carries `@ffi`, an explicit effect row and `@trusted`. Only `@trusted` may be omitted, and omitting it gives a warning (W0800).

#### Escape Hatches — One Closed List

An **escape hatch** is a marked construct where the compiler takes a claim on trust that it cannot check. Blink has no hidden escape hatches. Every escape hatch is marked in source at the place where it occurs, and this list names all of them:

| # | Escape hatch | What the compiler takes on trust | Where it is marked | Defined in |
|---|---|---|---|---|
| 1 | `@ffi` binding with `@trusted(audit: K)` | The foreign code matches the binding: its types, its effect row, its memory use and the CPU instructions it runs | `@ffi` and the `@trusted(audit: K)` annotation on the function | This section, *`@trusted` — Audit Trail* and *CPU Baseline and Accelerated Code*; §4.5 *Proven and assumed rows* |
| 2 | FFI region | Each `Ptr[T]` use in the region is valid: not null and not dangling | The `@ffi` or `@trusted` function body, or the `with ffi.scope()` block | §9.1.1 *Pointer Operations*, *Lifetime and Cleanup: `ffi.scope()`* |
| 3 | `Raw(s)` | The `Str` in this template hole cannot carry an injection | The `Raw(...)` call | §3b.5 *`Raw(expr)` — The Escape Hatch* |
| 4 | `@verify(fallback: "trust")` | The contract holds, with no run-time check | The `@verify(fallback: "trust")` annotation on the function | §3b.4 *`@verify` Fallback Values* |

The list is closed. A new entry needs a design-panel vote. No other construct is an escape hatch. In particular, no construct turns checks off for a whole block: an FFI region relaxes only the `Ptr[T]` rules (E0811).

#### `@ffi` — Declaring the Foreign Binding

```blink
@ffi("sodium", "crypto_secretbox_easy")
@trusted(audit: "SEC-042")
fn sodium_secretbox(
    ciphertext: Ptr[U8],
    message: Ptr[U8],
    msg_len: U64,
    nonce: Ptr[U8],
    key: Ptr[U8]
) -> Int ! ()
```

The `@ffi("library", "symbol")` annotation names the shared library and the symbol to link. The compiler does not type-check the foreign function's body — it does not have one. The signature is the developer's claim about what the foreign function expects and returns.

The library argument is a key of `[native-dependencies]` in `blink.toml`, or one of the two runtime libraries: `"c"` (the C library) and `"m"` (the math library). The runtime libraries need no manifest entry (§9.1.2, *Runtime libraries*). The argument names a key, never a name in the `libs` list of a key: a symbol from any library of an entry uses that entry's key (§9.1.2, *Keys and link names*).

**One-argument form.** `@ffi("symbol")` binds a symbol from the runtime libraries `c` and `m`. It needs no `[native-dependencies]` entry and adds no link flag. An optional `header:` argument names the C header that declares the symbol, and it has the same meaning in both forms:

```blink
@ffi("cos", header: "math.h")
@trusted(audit: "LIBM-COS")
fn c_cos(x: Float) -> Float ! ()
```

Prefer the two-argument form. It names the library that supplies the symbol, so a reader and `blink audit` can see where the symbol comes from. The one-argument form does not make a third-party symbol legal: a symbol that is not in `c` or `m` must use the two-argument form with a declared library. The one-argument form binds only `c` and `m` symbols. It does not bind a `blink_*` runtime symbol. No `@ffi` form binds one (*A `blink_` Symbol Belongs to the Runtime*); `lib/std` binds those with `@runtime` (*`@runtime` — The Runtime Bridge*). Every `@ffi` declaration, in either form, follows the rules of *Signature Types*.

**What `header:` does.** `header:` puts the named C header into the C unit that the compiler writes. The unit reads each header after the runtime prologue, in a fixed order, with one `#include` for each distinct header. The prototype test (below) reads the same includes and the same feature macros as the unit.

The rule for the C call is per symbol, not per binding:

- If any header that the unit reads declares the symbol, the call goes through the prototype of that header, and C converts the arguments. This holds whether or not the binding names that header.
- If no header that the unit reads declares the symbol, the signature of the declaration is the C prototype of the call.

The Blink signature always governs the Blink side. It is the claim of the author about C, and the prototype test checks it (E0861). The test does not check a scalar width: `blink audit` marks those (§9.1, *`blink audit` — FFI Inventory*).

Name `header:` when that header declares the symbol. Then the C compiler, not the author, gives the prototype and the link name. Two cases show why:

```blink
@ffi("cos", header: "math.h")
@trusted(audit: "LIBM-COS")
fn c_cos(x: Float) -> Float ! ()               // the call goes through `double cos(double)` of math.h

@ffi("sqrtf", header: "math.h")
@trusted(audit: "LIBM-SQRTF")
fn c_sqrtf(x: Float) -> Float ! ()             // math.h gives `float sqrtf(float)`: C converts `x` and the result

@ffi("readlink", header: "unistd.h")
@trusted(audit: "UNISTD-READLINK")
fn c_readlink(path: Ptr[U8], buf: Ptr[U8], n: Int) -> Int ! ()   // `n` becomes `size_t`, the result `ssize_t`

@ffi("vendor_frob", "vendorlib")
@trusted(audit: "VENDOR-FROB")
fn c_frob(x: I32) -> I32 ! ()                  // no header declares `vendor_frob`: this signature is the C prototype
```

On macOS a header can give the call a link name that a bare declaration would not use. `stdlib.h` declares `realpath` so that the call binds `_realpath$DARWIN_EXTSN`, and `fts.h` declares `fts_open` and its family so that they bind the `$INODE64` names. A binding that names the header gets the right symbol. The prototype of the header wins:

```blink
@ffi("realpath", header: "stdlib.h")
@trusted(audit: "STDLIB-REALPATH")
fn c_realpath(path: Ptr[U8], out: Ptr[U8]) -> Ptr[U8] ! ()   // on macOS: binds `_realpath$DARWIN_EXTSN`
```

**Feature macros.** The unit and the prototype test define the same, fixed set of feature macros before they read any header, so a header shows the same prototypes in both. The set depends on the libc of the target and not on the host:

| libc of the target | Macros |
|--------------------|--------|
| glibc | `_DEFAULT_SOURCE`, `_GNU_SOURCE` |
| macOS | `_DARWIN_C_SOURCE` |

`_GNU_SOURCE` changes some prototypes. The GNU `strerror_r` returns `char *`, where the XSI form returns `int`. With the set above, glibc gives the GNU form, and the prototype test checks a declaration against it:

```blink
@ffi("strerror_r", header: "string.h")
@trusted(audit: "STRING-STRERROR-R")
fn c_strerror_r(e: I32, buf: Ptr[U8], n: Int) -> I32 ! ()
// string.h (glibc, with the feature macros above): char *strerror_r(int errnum, char *buf, size_t n);
// blink build on glibc: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `strerror_r` does not match its prototype in `string.h`
//   result: the header returns a pointer to `char`; this declaration returns an integer
//   label on the result type: the header returns a pointer to `char`
//   help: declare the result `Ptr[U8]`
```

**The header test.** `blink check` does not look at the C headers. `blink build` and `blink test` do. Before the unit compile, each of them tests every header that an `@ffi` declaration names. The test uses the same C compiler, target, include paths and vendored native directories as the unit compile, so it gives no error for a program that builds. It reads only pass or fail, and it does not read the text of the C compiler. A header that the test cannot find is `ForeignHeaderNotFound` (E0859) at the `@ffi` line, and the command exits `1`. The unit compile does not start (§6.7.3).

```blink
@ffi("zstd_compress", header: "zstd.h")
fn c_compress(src: Ptr[U8], n: Int) -> Int ! ()
// blink check: no error
// blink build: error[ForeignHeaderNotFound] (E0859) at the @ffi line, exit 1
//   `zstd.h` was not found by the C compiler on this host
//   help: install the library that provides `zstd.h`
```

**A header that does not compile alone.** After the header test passes, `blink build`, `blink test` and `blink run` compile each header that an `@ffi` declaration names, alone, in a unit that holds only `#include` of that header. The compile uses the C compiler, the target, the include paths, the vendored native directories, the flags and the pins of the unit compile (*The prototype test*, below). It reads only the exit status. A header that fails is `ForeignHeaderDidNotCompile` (E0863), and the command exits `1`. The unit compile does not start (§6.7.3). `blink check` runs no C compiler, so it shows nothing. No `ForeignStructMismatch` (E0862) and no `ForeignPrototypeMismatch` (E0861) shows for a declaration that names that header: the header is the cause, and the probes of E0862 and E0861 would all fail for it. The compiler may run this compile first, or only after another probe fails, or as part of the header test. Each choice gives the same output.

The report holds one E0863 for each header, not for each declaration. The primary span is the first `@ffi` line, in source order, that names the header. A secondary label marks the `header:` argument of that line. A note lists the other `@ffi` lines that name the header. A second note copies the first 10 lines of the output of the C compiler, as the C compiler wrote them. The compiler copies the text and does not read it.

The two help lines offer two fixes. The second fix says that the call is then unchecked, because the compiler never says "remove `header:`" alone.

```blink
@ffi("mylib", "mylib_get", header: "mylib.h")
@trusted(audit: "MYLIB-GET")
fn c_get() -> I32 ! ()
```

```c
// mylib.h
static inline int mylib_peek(int *p) { long *q = p; return (int)*q; }
int mylib_get(void);
```

```
$ blink build main.bl
error[ForeignHeaderDidNotCompile] (E0863): header `mylib.h` does not compile with this C compiler (x86_64-linux-gnu)
  --> main.bl:1:1
  label on `header:`: this header
  note: the C compiler said (first 10 lines):
        mylib.h: In function 'mylib_peek':
        mylib.h:1:51: error: initialization of 'long int *' from incompatible pointer type 'int *' [-Wincompatible-pointer-types]
  help: point `header:` at a header of your own that declares only the symbols that you bind
  help: or remove `header:`; the call then uses the prototype of this declaration, and the compiler does not check it
$ echo $?
1
```

The text after `note: the C compiler said` is the text of the C compiler, so it differs between compilers and versions. The pins apply to the whole compile, header code included. A header fault that is only a plain warning changes nothing, and the build prints nothing for it. This header makes the C compiler print a warning, and the build passes without a word about it:

```c
// warn.h
#warning "warn.h is old"
int warn_get(int x);
```

```
$ blink build main.bl
built: build/main
$ echo $?
0
```

**The prototype test.** After the header test and the header-alone compile pass, `blink build` and `blink test` test the prototype of each `@ffi` declaration. The test compiles the C call that the declaration gives against the prototype in the header. It uses the same C compiler, target, include paths and vendored native directories as the unit compile. It reads only pass or fail, and it does not read the text of the C compiler. A declaration that fails is `ForeignPrototypeMismatch` (E0861) at the `@ffi` line, and the command exits `1`. The unit compile does not start (§6.7.3). `blink check` does not run the test.

The header-alone compile, the test and the unit compile all pass `-Werror=incompatible-pointer-types -Werror=int-conversion`, so one source gives one verdict on every host. The pins apply to the whole compile, header code included. The pins come last on the command line, after every flag that the user adds, so a user flag cannot turn a pin off by its place. The supported C compilers are gcc 13 and later, clang and `zig cc`. `tcc` ignores these two flags: under `tcc` the test and the unit compile accept a pointer type mismatch that the other compilers refuse, so E0861 does not fire for one. `tcc` still refuses a call with a wrong count of arguments, and E0861 fires for that. The build tells the user what the C compiler does not check (*A C compiler that accepts a pointer type mismatch*, below). Every probe of the test compiles with `-c` to a temporary object file. No probe uses `-fsyntax-only`: `zig cc` can report a failure for correct C under that flag, and a false failure is a false E0861.

The test finds what the C compiler rejects when the generated call meets the prototype. The usual cause is a pointer to a different named C type. *A `Ptr` at an `@ffi` Call* (§9.1.1) gives the pointee rules. The test does not find a wrong scalar width or a wrong scalar pointee (`Ptr[I32]` for a `long *`): those are the claim of the author (*Signature Types*, below), and `blink audit` marks them (§9.1, *`blink audit` — FFI Inventory*).

**A C compiler that accepts a pointer type mismatch.** Some C compilers accept a pointer type mismatch under the pins: `tcc` ignores both flags, and a flag of the user can have the same effect. The prototype test cannot find a wrong pointer type there, and a build that passes is not proof that the types are right. So the build runs one canary probe: a C call that passes a pointer of one type where the prototype takes a pointer of another type, compiled with the C compiler and the flags of the unit, pins last. A C compiler that follows the pins refuses it. The result is kept for the C compiler and its flags, so the canary does not run again for the same pair. The compiler does not look at the name of the C compiler.

If the canary compiles, and the program has any `@ffi` fn, the build prints one note, once per build. The note is not a warning: `--strict` does not fail on it, and the exit is `0`. It says "pointer type mismatch" and not more, because a C compiler that accepts one can still refuse another error, such as a wrong count of arguments.

```blink
@ffi("getpid", header: "unistd.h")
@trusted(audit: "UNISTD-GETPID")
fn c_getpid() -> I32 ! ()
```

```
$ blink build main.bl        # the C compiler is tcc
note: this C compiler accepts a pointer type mismatch, so the prototype test cannot find a wrong pointer type in an `@ffi` declaration
built: build/main
$ echo $?
0
```

"Any `@ffi` fn" means every `@ffi` fn that the build compiles, with or without `header:`, and the `@ffi` fns of the standard library too. The standard library binds C functions, so the note shows on nearly every build with `tcc`. The note is true there: the build does not check the pointer types of those bindings either. A program with no `@ffi` fn, its own or from a library, gets no note, and neither does a C compiler that refuses the canary. `blink check` runs no C compiler and prints no note.

**What E0861 prints.** A declaration that passes costs one probe. A declaration that fails gets more probes (*The probes*, below), and each fact in the message is the result of one of them. The message states two kinds of fact only: what a pass or fail proved, and what the compiler knows from the declaration. It never prints a C type that no probe proved: no struct tag, no typedef name, and no `const` that the test did not see. For this reason it says "a pointer to `int`", not "takes `int *`". The report has these parts:

- A first line that names the function and the header: `` `pipe` does not match its prototype in `unistd.h` ``.
- One line for each failing slot. A slot is a parameter, named by its position and its name, or the result. The lines are in a fixed order: the parameters from left to right, then the result. One E0861 holds every failing slot of one declaration. A line says what the header takes or returns, only when a probe proved it, and what the declaration passes or returns.
- A secondary label on each failing parameter and on a failing result type. It holds the header-side fact of its line. The JSON form (§8.6) holds each failing slot as a `related` location, as E0862 does for a field (§9.1.3).
- The help of a slot, only when a probe proves the fix. A failing slot with no help gets a note: `` note: compare `fds` with the prototype of `pipe` in `unistd.h` ``.
- The primary span is the `@ffi` line.

The declaration side needs no probe. It is the C type that the call uses (§9.1.1, *What C sees*): `struct sockaddr_in *` for a `Ptr[SockIn]`, `FILE *` for a `Ptr[CFile]`, `void *` for a `Ptr` to a scalar, and "a number" for a scalar. The result line says "returns" where a parameter line says "passes".

**The probes.** They run only after the first probe of the declaration fails. Each is one C compile that reads only pass or fail, with the compiler, target, includes, feature macros and pins of the unit compile. They can run in parallel. The output order does not depend on the order in which they finish. The steps, in order:

1. *The count.* Call the function with `k` arguments, for each `k` from `0` to one more than the declared count `n`. Each argument is `0`. A by-value `@ffi.struct` parameter keeps its declared type, because `0` cannot replace it. If `n` passes, the count is not wrong, and the slot probes run. If exactly one `k` below `n` passes, the header takes `k` parameters, and the report is one count line with no slot probe. If only `n + 1` passes, the probes cannot tell a function that takes `n + 1` parameters from a variadic function that needs one more argument (`pipe` and `printf` give the same result), so the report makes no claim on the count: it has one note, and the slot probes run with one more `0` argument. If no `k` passes, the report is the fallback text (below).
2. *Each slot.* For a parameter, the call with the declared C type in that slot and `0` in the others. For the result, the call with the arguments `0` and the result bound to the declared result type. A slot that fails is a failing slot. A result of `()` never fails.
3. *The shape of a failing slot.* The slot takes a `(void *)0`, or it does not. If it does, the header has a pointer there. If it does not, the header has a number there. For a result, the same test binds the call to a `const void *`. Every result probe binds through `const` (`const void *r`, `const T *r`), because gcc, clang and `zig cc` agree on a `const` binding and do not agree on a bare one.
4. *The scalar pointee.* For a failing slot that has a pointer in the header. Step one tries these nine families with `T *` in the slot: `char`, `short`, `int`, `long`, `long long`, `float`, `double`, `long double` and `_Bool`. Under the pins of the unit, a family passes for each of its signs. Step two runs only when exactly one family passed. It adds `-Werror=pointer-sign` and tries each type of the family: `char`, `signed char` and `unsigned char`; `short` and `unsigned short`; `int` and `unsigned int`; `long` and `unsigned long`; `long long` and `unsigned long long`; and the one type of each other family. If exactly one type passes, the line names it. If none passes or two pass, the line names the family with its signs. The flag `-Werror=pointer-sign` is in step two only. No verdict probe, count probe, slot probe or unit compile passes it, so the flag cannot make an error or move one.
5. *The mirrors of the program.* For a parameter only, and only when the declared type is a `Ptr` to an `@ffi.struct` or `@ffi.opaque` type, the slot has a pointer in the header, and no family passed in step four. For each `@ffi.struct` and `@ffi.opaque` type of the unit, the call with a pointer to its C type in the slot. The set is closed: it is the types that the program declares. E0862 runs before this step, so every mirror here has passed its layout test. The step probes at most a fixed number of mirrors, and the number does not depend on the host. A program with more mirrors than the cap gets no mirror result.
6. *Drop one.* For a count that is one too high. For each parameter `j`, the call with the declared types of all parameters except `j`. Each argument has its declared C type.

Nothing outside these sets is printed. A probe that the list does not name gives no line.

**What a slot line says.** The lines for a parameter:

| What the probes proved | The header side of the line | The help |
|------------------------|-----------------------------|----------|
| A pointer; exactly one scalar type passed | `the header takes a pointer to` that type | `declare the parameter` with `Ptr` of the Blink type (below) |
| A pointer; the family is known, the sign is not | `the header takes a pointer to` the family with its signs, for example `` `int` or `unsigned int` `` | `declare the parameter` with the one Blink type, or the other |
| A pointer; two or more families passed | `the header takes a pointer` | none |
| A pointer; no family passed; the declared type is `Ptr` to a mirror; exactly one mirror passed | `the header takes a pointer to` the C type of that mirror | `declare the parameter` with `Ptr` of that mirror |
| The same, but no mirror passed, two or more passed, or the program has more mirrors than the cap | `the header takes a pointer to a C type that is not a scalar` | the help with two fixes (below) |
| A pointer; no family passed; the declared type is not a `Ptr` to a mirror | `the header takes a pointer to a C type that is not a scalar` | none |
| A number | `the header takes a number` | none |

A result line is the same with "returns" for "takes" and `declare the result` for `declare the parameter`. A result gets the first three rows and the row for a pointer to a type that is not a scalar, with no help. A result that fails the bind to a `const void *` has no header side: a number, a struct and `void` all fail it, and no probe tells them apart. Its line says only what the declaration returns, with the note, for example ``the result: this declaration returns `void *` `` for `div` (it returns a `div_t`). The mirror probe and the `Ptr[Void]` help are for a parameter: the coercion of `Ptr[Void]` is at an argument (§9.1.1).

The Blink type in a help is the type with the size and sign of the C type on the target: `char` and `unsigned char` give `U8`, `signed char` gives `I8`, `short` gives `I16`, `unsigned short` gives `U16`, `int` gives `I32`, `unsigned int` gives `U32`, `float` gives `F32`, `double` gives `Float` and `_Bool` gives `Bool`. For `long`, `long long` and their unsigned forms, it is the Blink integer type of the same size and sign on the target. `long double` has no Blink type, and its line has no help. A scalar width is the claim of the author (*Signature Types*, below), so the help names a type and does not claim a width.

```blink
@ffi("pipe", header: "unistd.h")
@trusted(audit: "UNISTD-PIPE")
fn c_pipe(fds: Ptr[SockIn]) -> I32 ! () {}
// blink build: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `pipe` does not match its prototype in `unistd.h`
//   parameter 1 `fds`: the header takes a pointer to `int`; this declaration passes `struct sockaddr_in *`
//   label on `fds`: the header takes a pointer to `int`
//   help: declare the parameter `fds: Ptr[I32]`
```

Step four proved `int` with `-Werror=pointer-sign`: `unsigned int *` fails there, so the help names one type. A pointer to a scalar is the case that the help of `Ptr[Void]` does not cover. When the step gives no single type, the line names the family with both signs. This header takes `enum level *`, and the compilers do not agree on its sign:

```blink
@ffi("set_level", header: "h.h")
@trusted(audit: "H-SET-LEVEL")
fn c_set_level(p: Ptr[SockIn]) -> I32 ! () {}
// h.h: int set_level(enum level *p);       // no type or two types pass the sign step
// blink build: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `set_level` does not match its prototype in `h.h`
//   parameter 1 `p`: the header takes a pointer to `int` or `unsigned int`; this declaration passes `struct sockaddr_in *`
//   label on `p`: the header takes a pointer to `int` or `unsigned int`
//   help: declare the parameter `p: Ptr[I32]` or `p: Ptr[U32]`
```

A binding with three parameters reports the slot that fails and no other. Only the second parameter of `readlink` is wrong here:

```blink
@ffi("readlink", header: "unistd.h")
@trusted(audit: "UNISTD-READLINK")
fn c_readlink(path: Ptr[U8], buf: Ptr[SockIn], n: Int) -> Int ! () {}
// blink build: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `readlink` does not match its prototype in `unistd.h`
//   parameter 2 `buf`: the header takes a pointer to `char`; this declaration passes `struct sockaddr_in *`
//   label on `buf`: the header takes a pointer to `char`
//   help: declare the parameter `buf: Ptr[U8]`
```

When two parameters fail, one E0861 holds both lines. Each line has its own label and its own help or note. The slot probes put `0` in every other slot, so one wrong slot does not make another fail:

```blink
@ffi("readlink", header: "unistd.h")
@trusted(audit: "UNISTD-READLINK")
fn c_readlink(path: Ptr[SockIn], buf: Ptr[SockIn], n: Int) -> Int ! () {}
// blink build: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `readlink` does not match its prototype in `unistd.h`
//   parameter 1 `path`: the header takes a pointer to `char`; this declaration passes `struct sockaddr_in *`
//   label on `path`: the header takes a pointer to `char`
//   help: declare the parameter `path: Ptr[U8]`
//   parameter 2 `buf`: the header takes a pointer to `char`; this declaration passes `struct sockaddr_in *`
//   label on `buf`: the header takes a pointer to `char`
//   help: declare the parameter `buf: Ptr[U8]`
```

**A scalar slot that got a pointer.** When the header takes a number and the declaration passes a pointer, the line says so and gives no help. No probe can tell the width of a number (an `int` argument converts to any other number type without an error under the pins), and "the header takes a number" is the whole proved fact. The note tells the reader where to look:

```blink
@ffi.opaque(header: "stdio.h", name: "FILE")
type CFile

@ffi("fgets", header: "stdio.h")
@trusted(audit: "STDIO-FGETS")
fn c_fgets(buf: Ptr[U8], n: Ptr[CFile], f: Ptr[CFile]) -> Ptr[U8] ! () {}
// blink build: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `fgets` does not match its prototype in `stdio.h`
//   parameter 2 `n`: the header takes a number; this declaration passes `FILE *`
//   label on `n`: the header takes a number
//   note: compare `n` with the prototype of `fgets` in `stdio.h`
```

**The help of `Ptr[Void]`.** The help names `Ptr[Void]` only when three facts hold: the declared type of the parameter is a `Ptr` to an `@ffi.struct` or `@ffi.opaque` type (the declaration shows it), a probe proved that the header has a pointer in that slot (step three), and no scalar family passed (step four). Even then the probes cannot tell a function that takes any struct pointer (`connect` takes any socket address) from one that takes exactly one struct (`nanosleep` takes a `struct timespec`). For the second, `Ptr[Void]` compiles and drops the check that the header gives. So the help never offers `Ptr[Void]` alone. It offers the mirror first, and `Ptr[Void]` with its condition second. When the three facts hold, the mirror probe (step five) runs over the mirrors of the program, and the result decides the help.

*Exactly one mirror passes.* The help names that mirror only. The program mirrors `timespec` for `rem`, so the probe finds it:

```blink
@ffi.struct(header: "time.h", name: "timespec")
type TimeSpec { tv_sec: I64, tv_nsec: I64 }

@ffi.struct(header: "sys/time.h", name: "timeval")
type TimeVal { tv_sec: I64, tv_usec: I64 }

@ffi("nanosleep", header: "time.h")
@trusted(audit: "TIME-NANOSLEEP")
fn c_nanosleep(req: Ptr[TimeVal], rem: Ptr[TimeSpec]) -> I32 ! () {}
// blink build on x86_64-linux-gnu: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `nanosleep` does not match its prototype in `time.h`
//   parameter 1 `req`: the header takes a pointer to `struct timespec`; this declaration passes `struct timeval *`
//   label on `req`: the header takes a pointer to `struct timespec`
//   help: declare the parameter `req: Ptr[TimeSpec]`
```

*No mirror passes.* The program has no mirror of `timespec`. The help has two fixes, with the mirror first:

```blink
@ffi.struct(header: "sys/time.h", name: "timeval")
type TimeVal { tv_sec: I64, tv_usec: I64 }

@ffi("nanosleep", header: "time.h")
@trusted(audit: "TIME-NANOSLEEP")
fn c_nanosleep(req: Ptr[TimeVal], rem: Ptr[Void]) -> I32 ! () {}
// blink build on x86_64-linux-gnu: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `nanosleep` does not match its prototype in `time.h`
//   parameter 1 `req`: the header takes a pointer to a C type that is not a scalar; this declaration passes `struct timeval *`
//   label on `req`: the header takes a pointer to a C type that is not a scalar
//   help: declare `req: Ptr[T]` with an `@ffi.struct` that mirrors the header's type; if `nanosleep` takes more than one struct type here, declare `req: Ptr[Void]`
```

*Two mirrors pass.* Two mirrors of one C type (the same tag, or a typedef and its tag) both pass. The test never picks one by the order of the declarations. The help has two fixes, as above:

```blink
@ffi.struct(header: "time.h", name: "timespec")
type TimeSpec { tv_sec: I64, tv_nsec: I64 }

@ffi.struct(header: "time.h", name: "timespec")
type Deadline { tv_sec: I64, tv_nsec: I64 }

@ffi.struct(header: "sys/time.h", name: "timeval")
type TimeVal { tv_sec: I64, tv_usec: I64 }

@ffi("nanosleep", header: "time.h")
@trusted(audit: "TIME-NANOSLEEP")
fn c_nanosleep(req: Ptr[TimeVal], rem: Ptr[Void]) -> I32 ! () {}
// blink build on x86_64-linux-gnu: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `nanosleep` does not match its prototype in `time.h`
//   parameter 1 `req`: the header takes a pointer to a C type that is not a scalar; this declaration passes `struct timeval *`
//   label on `req`: the header takes a pointer to a C type that is not a scalar
//   help: declare `req: Ptr[T]` with an `@ffi.struct` that mirrors the header's type; if `nanosleep` takes more than one struct type here, declare `req: Ptr[Void]`
```

A program with more mirrors than the cap gets the same help as the two cases above that name no mirror.

On glibc, `connect` takes a union of every socket address pointer type, so `Ptr[SockIn]` passes the test there. On musl and on macOS it fails, with the second help above. The verdict is the verdict of the target of the build (*Feature macros*). A function that takes any struct pointer accepts `Ptr[Void]` on every target:

```blink
@ffi.struct(header: "netinet/in.h", name: "sockaddr_in")
type SockIn { sin_family: U16, sin_port: U16, sin_addr: U32, sin_zero: I64 }

@ffi.struct(header: "netinet/in.h", name: "sockaddr_in6")
type SockIn6 { sin6_family: U16, sin6_port: U16, sin6_flowinfo: U32, sin6_addr0: U32, sin6_addr1: U32, sin6_addr2: U32, sin6_addr3: U32, sin6_scope_id: U32 }

@ffi("connect", header: "sys/socket.h")
@trusted(audit: "NET-CONNECT")
fn c_connect(fd: I32, addr: Ptr[Void], len: U32) -> I32 ! () {}

fn main() {
    with ffi.scope() as scope {
        let a4: Ptr[SockIn] = scope.alloc[SockIn]()
        let a6: Ptr[SockIn6] = scope.alloc[SockIn6]()
        io.println("{c_connect(-1, a4, 16)}")    // OK: `Ptr[SockIn]` passes to `Ptr[Void]`
        io.println("{c_connect(-1, a6, 28)}")    // OK: so does `Ptr[SockIn6]`
    }
}
```

The help of E0861 is the fix for a pointer to a different named C type, and for no other cause. A pointer to the wrong struct for a function that takes a plain `int *` is a wrong claim, not a case for `Ptr[Void]`. The `pipe` example above shows it: a scalar family passed, so the help names `Ptr[I32]`.

**The count.** The message gives the exact count that the probes found. The help names a parameter to remove only when exactly one drop-one probe passes (step six). Each drop-one probe keeps the declared types, so `pipe(fds, flags)` with `fds` removed puts an `I32` in a pointer slot, and only the drop of `flags` passes:

```blink
@ffi("pipe", header: "unistd.h")
@trusted(audit: "UNISTD-PIPE")
fn c_pipe(fds: Ptr[I32], flags: I32) -> I32 ! () {}
// blink build: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `pipe` takes 1 parameter; this declaration has 2
//   help: remove the parameter `flags`
```

When the extra parameter has the same C type as a neighbor, several drops pass. The help then names no parameter, and the note tells the reader to compare. The count stays in the message. Here three drops pass, so no drop is proved:

```blink
@ffi("dup2", header: "unistd.h")
@trusted(audit: "UNISTD-DUP2")
fn c_dup2(old: I32, new: I32, extra: I32) -> I32 ! () {}
// blink build: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `dup2` takes 2 parameters; this declaration has 3
//   note: compare the parameters with the prototype of `dup2` in `unistd.h`
```

A variadic function says "at least". The count line has no label, because it is not one parameter:

```blink
@ffi("printf", header: "stdio.h")
@trusted(audit: "STDIO-PRINTF")
fn c_printf() -> I32 ! () {}
// blink build: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `printf` takes at least 1 parameter; this declaration has 0
//   note: compare the parameters with the prototype of `printf` in `stdio.h`
```

**The fallback text.** In three cases the probes prove no slot, and the report has no slot line, because a slot line would name a slot that no probe proved:

- No count passes in step one. A by-value `@ffi.struct` parameter that the header does not take fails every probe, because `0` cannot replace it.
- Every slot fails: every parameter and the result, for a declaration with a result that is not `()`.
- The first probe failed, but the count is right and every slot probe passes.

The text is the same in the three cases:

```blink
@ffi.struct(header: "netinet/in.h", name: "sockaddr_in")
type SockIn { sin_family: U16, sin_port: U16, sin_addr: U32, sin_zero: I64 }

@ffi("inet_ntoa", header: "arpa/inet.h")
@trusted(audit: "ARPA-INET-NTOA")
fn c_inet_ntoa(addr: SockIn) -> Ptr[U8] ! () {}
// blink build: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `inet_ntoa` does not match its prototype in `arpa/inet.h`
//   help: compare each `Ptr`, by-value struct, the count and the result with the header
```

`inet_ntoa` takes a `struct in_addr` by value. The declaration passes a `struct sockaddr_in`, so every call that keeps it fails, and no `k` passes in step one.

**What the prototype test covers.** The test compiles every `@ffi` wrapper that the unit compiles, with the includes of the unit. A binding with no `header:` is in the test. If another header that the unit reads declares its symbol, the call goes through that prototype (*What `header:` does*), and a wrong claim is `ForeignPrototypeMismatch` (E0861) at the `@ffi` line, exit `1`. It is never I0017. The note names the header that declares the symbol:

```blink
@ffi("getpid", header: "unistd.h")
@trusted(audit: "UNISTD-GETPID")
fn c_getpid() -> I32 ! ()

@ffi("pipe")
@trusted(audit: "UNISTD-PIPE")
fn c_pipe(fds: Ptr[SockIn]) -> I32 ! ()
// blink build: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
//   `pipe` does not match its prototype in `unistd.h`
//   parameter 1 `fds`: the header takes a pointer to `int`; this declaration passes `struct sockaddr_in *`
//   label on `fds`: the header takes a pointer to `int`
//   help: declare the parameter `fds: Ptr[I32]`
//   note: `unistd.h` declares `pipe`; this unit reads it because another declaration names it
```

A binding names a header, the header is found, but it does not declare the symbol on this target. That is E0861 at the `@ffi` line, exit `1`, from `blink build` and `blink test` only. The message says that the header does not declare the symbol for this target. It does not say that the header or the symbol is missing, and it does not name a feature macro. The help gives one fix: remove `header:`. The call then uses the prototype of this declaration, unchecked. Blink has no conditional compilation (*`@ffi let`*), so no help offers a per-target binding:

```blink
@ffi("memfd_create", header: "sys/mman.h")
@trusted(audit: "MMAN-MEMFD-CREATE")
fn c_memfd_create(name: Ptr[U8], flags: U32) -> I32 ! ()
// blink build on macOS: error[ForeignPrototypeMismatch] (E0861) at the @ffi line, exit 1
// sys/mman.h (macOS): no declaration of `memfd_create`
//   `sys/mman.h` does not declare `memfd_create` for this target (aarch64-macos)
//   help: remove `header:`; the call then uses this declaration's prototype, unchecked
//   note: if the target does not have `memfd_create`, it is not available for this target,
//         and the link step stops instead (E0857)
```

On Linux the same declaration passes, because the header declares `memfd_create` there. This case has no slot line, no label and no probe of the slots: the call does not name a prototype, so the probes of *The probes* have nothing to test. It has the one help and the note above, and no other text.

`blink build` and `blink test` run four C tests, in this order, before they compile the unit: the header test (E0859), the header-alone compile of each header (E0863), the layout test of each `@ffi.struct` mirror (E0862, §9.1.3 *Static layout assertions*), and the prototype test (E0861). `blink run` runs the same tests. A failure counts only if the C compiler can compile a file that holds only `#include <stdio.h>`. If it cannot, no `@ffi` line is at fault, and the one report is `CCompilerCannotCompile` (E0865, §6.7.3 *The C compiler that cannot compile*). The verdict comes from pass or fail only:

| Header alone | Layout test and prototype test | Unit compile | Result, with a C compiler that can compile |
|--------------|--------------------------------|--------------|--------|
| fails | not read | does not start | `ForeignHeaderDidNotCompile` (E0863), exit `1` |
| passes | a test fails | does not start | `ForeignStructMismatch` (E0862) or `ForeignPrototypeMismatch` (E0861), exit `1` |
| passes | both pass | fails | `GeneratedCDidNotCompile` (I0017), exit `101` |
| passes | both pass | passes | the build goes on, exit `0` |

If the header is there, the header compiles alone, the layout test and the prototype test pass, but the C compiler still rejects the generated C, the stop is `GeneratedCDidNotCompile` (I0017). Its note names the `@ffi` declarations of the program and says that a wrong prototype that the test did not find can also cause it (§8.10.5).

#### `@ffi` Binds a Module-Level Function

`@ffi` on a function binds a C symbol to a function that is declared at the top level of a module. The Blink signature governs the Blink side of the call (*Signature Types*). The C side follows *What `header:` does*: the prototype of a header that the unit reads governs the call, and with no such header the signature of the declaration is the C prototype. A function in an `impl` block or in a `trait` block is a method or an associated function of a type. Its first parameter can be a receiver, which has no C form, and the impl chooses its C name. So no such function is a target of `@ffi`, with or without a receiver. A type-scoped function `fn T.name(...)` (§2.12.3) is not a target either.

`@ffi` on a function in an `impl` or `trait` block, or on a type-scoped function, is `UnexpectedAnnotation` (E1110) at the `@ffi`, in `blink check`. The help says to declare a module-level `@ffi` function and to call it from the method. A wrapper with the same body costs nothing at run time after inlining.

```blink
trait Tr { fn m(self) -> Int }
type Foo { a: Int }
type Bar { a: Int }

@ffi("c", "labs")
@trusted(audit: "LIBC-LABS")
fn c_labs(x: Int) -> Int ! ()                // OK: a module-level `@ffi` fn

impl Tr for Foo {
    fn m(self) -> Int { c_labs(self.a) }     // OK: the method is a wrapper
}

impl Tr for Bar {
    @ffi("c", "labs")                        // ERROR E1110: `@ffi` on an impl method
    @trusted(audit: "LIBC-LABS")
    fn m(self) -> Int ! ()
}

trait Abs {
    @ffi("c", "labs")                        // ERROR E1110: `@ffi` on a trait method
    fn abs(x: Int) -> Int ! ()
}

impl Abs for Foo {
    @ffi("c", "labs")                        // ERROR E1110: an impl fn with no receiver is not a target
    @trusted(audit: "LIBC-LABS")
    fn abs(x: Int) -> Int ! ()
}

@ffi("c", "labs")                            // ERROR E1110: a type-scoped fn is not a target
@trusted(audit: "LIBC-LABS")
fn Foo.make(x: Int) -> Int ! ()

fn Foo.abs_of(x: Int) -> Int { c_labs(x) }   // OK: a type-scoped fn that calls the `@ffi` fn
```

```
error[E1110]: `@ffi` does not apply to a method
 --> foo.bl:9:5
  |
9 |     @ffi("c", "labs")
  |     ^^^^^^^^^^^^^^^^^ `@ffi` binds a module-level function
  |
  = help: declare a module-level `@ffi fn` and call it from the method
```

#### `@ffi let` — Foreign Constants

Some integer constants have a different value on each host. `SIGBUS` is 7 on Linux and 10 on macOS. `ENOTSUP` is 95 on Linux and 45 on macOS. No Blink source can write the right number for every target, and Blink has no conditional compilation. A **foreign constant** is a module-level `let` with no initializer. The C compiler of the build target sets its value from the target's C headers.

```blink package=nativelibs
@ffi("SIGBUS", header: "signal.h")
pub let SIGBUS: Int

@ffi("curl", "CURLE_OPERATION_TIMEDOUT", header: "curl/curl.h")
pub let CURLE_OPERATION_TIMEDOUT: Int
```

The arguments are those of `@ffi` on a function. A symbol that starts with `blink_` or `__blink_` is `InvalidRuntimeBinding` (E0849), as on a function (*A `blink_` Symbol Belongs to the Runtime*). The one-argument form names a C macro or constant of the runtime libraries `c` and `m`. The two-argument form names a library key of `[native-dependencies]`, with the native-dependency rules of §9.1.2: a missing entry is `MissingNativeDep` (E0820). The type annotation is required.

**Rules.**

- **The type is `Int` or a sized integer type** (`I8`, `U8`, `I32`, `U64` and so on). No other type is allowed.
- **A foreign constant is immutable.** `let mut` with `@ffi` is an error.
- **`header:` is required.** A C macro has no linkage and no prototype, so nothing else can tell the C compiler where the name comes from. `header:` has the meaning that it has on an `@ffi` function.
- **The declaration has no initializer.** `@ffi` with an initializer is an error.
- **The front end sees the type and never the value.** `blink check` gives the same result on every target. The C compiler of the build target sets the value (see *Where the value is checked*, below).
- **No `@trusted` is needed.** The compiler checks the declaration for each build target, so a foreign constant is not an escape hatch and adds no entry to the closed list of this section.

A wrong type, `mut` and an initializer are `ForeignConstForm` (E0853). A missing `header:` is `ForeignConstNoHeader` (E0854). The help of each one gives the fix:

```blink
@ffi("SIGBUS", header: "signal.h")
pub let SIGBUS: Str                     // error[ForeignConstForm]: a foreign constant has type `Int` or a sized integer type
                                        // help: write `pub let SIGBUS: Int`

@ffi("SIGBUS", header: "signal.h")
pub let mut last_sig: Int               // error[ForeignConstForm]: a foreign constant is not `mut`
                                        // help: remove `mut`

@ffi("SIGSEGV")
pub let SIGSEGV: Int                    // error[ForeignConstNoHeader]: `SIGSEGV` is a C macro, and a macro has no linkage
                                        // help: add `header: "signal.h"`
```

A `let` with no initializer and no `@ffi` is `MissingInitializer` (E1140). The message says the initializer is missing and names the two repairs: write `= value`, or add `@ffi(...)` to make a foreign constant.

```blink
let LIMIT: Int                          // error[MissingInitializer]: module-level `LIMIT` has no initializer
                                        // help: write `= <value>`, or add `@ffi("NAME", header: "...")` for a constant from a C header
```

**Where a foreign constant is allowed.** The front end does not know the value, so the foreign constant can appear only where the compiler never needs the number.

| Place | Result |
|-------|--------|
| Function body, guard | Allowed. It is an ordinary `Int` value. |
| Module-level `let` or `let mut` | Allowed only as a bare leaf: the name alone, or an element of a list, tuple, struct or variant literal (§2.12.1). An operator over it is `NonInitExpr` (E1129). |
| Keyword default | Allowed only as a bare leaf (§2.13). |
| `const` initializer | `NonConstExpr` (§2.21). |
| Range-pattern bound | `RangeBoundNotConst` (E0323, §3.5 *Range Patterns*). |
| Struct field default | `NonConstExpr` (§2.14). |
| Lone name in a pattern | Never a value. The name is a binder, or an error for an uppercase name on a non-enum type, as for every other name (§3.5 *Bare names: variant or binding*). |

```blink
const BAD_SIG = SIGBUS                       // error[NonConstExpr]: `SIGBUS` is a foreign constant: the target's C headers set its value
                                             // help: use `SIGBUS` in a function body, or in a module-level `let`

fn describe(end: ExitKind) -> Str {
    match end {
        Signaled(SIGBUS..=SIGSEGV) => "range"    // error[RangeBoundNotConst]: `SIGBUS` is a foreign constant: the target's C headers set its value
                                                 // help: use a guard: `Signaled(n) if n >= SIGBUS && n <= SIGSEGV`
        Signaled(n) if n == SIGBUS => "bus"      // OK: a guard is run-time code
        Signaled(SIGSEGV) => "segv"              // error[EnumPatternNeedsEnumScrutinee]: a lone name in a pattern is never a value. `Int` is not an enum.
        _ => "other"
    }
}

let FATAL = [SIGSEGV, SIGBUS]                // OK: a list of bare leaves
let WANT = POLL_EVT_IN | POLL_EVT_OUT        // error[NonInitExpr]: `POLL_EVT_IN` is a foreign constant: the target's C headers set its value, so an operator cannot fold it
                                             // help: compute it in a fn: `fn want() -> Int { POLL_EVT_IN | POLL_EVT_OUT }`
let ALIAS = FATAL                            // error[NonInitExpr]: read of module `let` `FATAL` (as for any module `let`)
```

The help of `NonConstExpr`, `RangeBoundNotConst` and `NonInitExpr` names the foreign constant as the cause. The help for an ordinary non-constant, "make it a `const`", never appears for a foreign constant, because a `const` cannot hold one.

**A keyword default is allowed. A struct field default is not.** A keyword default is filled only at a call, and a call is never a const expression. So no const context can read it. A struct field default is different. A `const` struct literal that omits a field takes the field default (§2.21), so a field default must stay a const expression.

```blink
fn stop(c: Child, *, sig: Int = SIGTERM) -> Result[(), ProcessError] ! Process {   // OK
    process.signal(c, sig)
}

type KillOpts { sig: Int = SIGTERM }         // error[NonConstExpr]: a field default must be const, because `const X = KillOpts {}` fills it.
                                             //   `SIGTERM` is a foreign constant (the target's C headers set it).
                                             // help: use a keyword default on a constructor fn: `fn kill_opts(*, sig: Int = SIGTERM) -> KillOpts`, or make the field `Option[Int]`

fn bad(*, sig: Int = SIGTERM + 1) {}         // error[NonConstExpr]: only the bare name is allowed in a keyword default
```

**Where the value is checked.** `blink check` does not look at the C headers. It checks the declaration (E0853, E0854) and the places where the name appears. `blink build` checks the declaration again for the build target. For that target, the C name must be an integer constant expression, and its value must fit the declared type. A name that fails is `ForeignConstInvalid` (E0855) at the declaration. It is never a raw C compiler error. A misspelled C name, a name that the headers of the target do not define, a name that is not constant (such as `errno`, or `SIGRTMIN` on glibc), and a value that does not fit all show up at `blink build`, not at `blink check`.

```blink
@ffi("SIGBUZ", header: "signal.h")
pub let SIGBUZ: Int
// blink check: no error
// blink build: error[ForeignConstInvalid]: `SIGBUZ` is not an integer constant on x86_64-linux-gnu
//   help: check the spelling, and that `signal.h` defines `SIGBUZ` on this target
```

This error differs from `ForeignConstNoHeader` (E0854). E0854 says the declaration has no `header:` and names the fix. E0855 says the header is there, and the target's C compiler does not give an integer constant. A header that the host lacks is `ForeignHeaderNotFound` (E0859), found by the header test before E0855 is judged (*The header test*, §9.1 *`@ffi`*). A C compiler that cannot compile a file that holds only `#include <stdio.h>` is `CCompilerCannotCompile` (E0865, §6.7.3), and not E0855.

**What tools show.** Hover and `blink doc` may show the value for the current target, for display only. The front end never uses it. `blink audit` and the link tooling treat an `@ffi let` as a value from a header and not as a linked symbol: it has no address to link and no effect row to audit.

#### The Effect Row — Declared by the Author

Because the compiler cannot analyze foreign code, the author **must** write the effect row of an `@ffi` function. It uses the same `!` syntax as every other function (§4.2). The compiler assumes this row — it cannot verify it. This is the one place in Blink where an effect row is not compiler-proven (§4.5, *Proven and assumed rows*).

```blink
@ffi("curl", "curl_easy_perform")
@trusted(audit: "NET-007")
fn curl_perform(handle: Ptr[Void]) -> Int ! Net, IO
```

**There is no `FFI` effect.** A foreign call is not an effect of its own. The row of an `@ffi` decl names the Blink effects the foreign code has: `Net`, `IO`, `FS` and so on (§4.3). It names world effects only (*Foreign Rows Inside a Built-in Effect's Handler*). Callers see that row by the usual transitivity rule (§4.5), exactly as they see the row of a Blink function. `! FFI` is not a valid row: `FFI` is not a declared effect, so it is rejected with `UnknownEffect` (E0538, §4.3).

The declared row is an **accounting** claim, not routing. It says which capabilities a caller must hold to reach the foreign code. How it relates to handlers is stated once, in §4.5 *Proven and assumed rows*. When a foreign effect must be replaceable — mocked in a test, sandboxed, swapped — the safe wrapper performs it through a Blink effect operation, and a handler then replaces that operation (§4.7):

```blink
effect Clock {
    fn cpu_ticks() -> Int
}

@ffi("c", "clock")
@trusted(audit: "TIME-001")
fn raw_clock() -> Int ! Time.Read

// The real implementation calls C; a test installs its own `handler Clock`.
pub fn real_clock() -> Handler[Clock ! Time.Read] {
    handler Clock {
        fn cpu_ticks() -> Int {
            raw_clock()
        }
    }
}
```

Omitting the row on an `@ffi` function is a compile error (`FfiNoEffects`, E0802). The compiler refuses to guess. This holds for a pure binding too: a foreign function with no effects (`strlen`, `memcmp`) states that claim with the explicit empty row `! ()`, so a missing row and a claimed-pure row never look the same:

```blink
@ffi("c", "strlen")
@trusted(audit: "LIBC-STRLEN")
fn c_strlen(s: Ptr[U8]) -> Int ! ()
```

`! ()` means "no effects". It is not a return type. It is legal only on an `@ffi` decl; everywhere else an omitted row already means pure, and `! ()` is an error (§4.2, `EmptyRowOutsideFfi`). `! ()` also claims that the call reads no hidden state (§9.1 *What `! ()` Claims on an `@ffi` Decl*). The E0802 help names the choices, `State` among them, and states this claim. Neither choice is machine-applicable, because the row is a claim about foreign code:

```
error[FfiNoEffects]: foreign function `c_strlen` has no effect row
 --> str.bl:3:1
  |
3 | fn c_strlen(s: Ptr[U8]) -> Int
  | ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
  |
  = help: write the effects the foreign code has (`IO`, `FS`, `Net`, ...)
          after the return type (`-> Int ! IO`); `State` if it changes
          process-wide C state no argument reaches (the fd table, errno, a
          C global); or `! ()` (the empty effect row) if it has none.
          `! ()` also claims no hidden state between calls
```

There is no `@effects` annotation. The row goes after `!` in the signature, on foreign and Blink functions alike. Code written for an earlier draft of this section that puts `@effects(...)` on any function gets one error (`EffectsAnnotationRemoved`) and not E0802 as well:

```
error[EffectsAnnotationRemoved]: `@effects` is not an annotation
 --> sys.bl:2:1
  |
2 | @effects(IO)
  | ^^^^^^^^^^^^ effects go in the signature, after `!`
  |
  = help: remove `@effects(IO)` and write the row after the return type:
          `-> Int ! IO`; on an `@ffi` decl with no effects, write `! ()`
```

No fix is machine-applicable: moving the row into the signature would make a tool write the claim for the author.

#### What `! ()` Claims on an `@ffi` Decl

The compiler cannot check the row of an `@ffi` decl (§4.5, *Proven and assumed rows*). The author states it, and callers and tools trust it. A row that is too large is safe: a caller holds a capability that it does not use. A row that is too small is a false claim. This is most true of `! ()`. An empty row lets a compiler reuse the result of a call, move the call, or delete the call when it does not use the result.

The examples in the next four subsections leave out `@trusted(audit: K)` to stay short. Each real decl carries it.

An `@ffi` decl may write `! ()` only if all three claims hold:

1. **Reads.** The result depends only on the argument values, on data that the arguments reach, and on facts that Blink never changes. Data that an argument reaches is the cells of a `List`, `Set` or `Map`, the bytes of a `Bytes`, the memory behind a `Ptr`, and the insides of an `@ffi.opaque` handle.
2. **Writes.** The call writes only data that its arguments reach, or a fresh result.
3. **No hidden channel.** No later call can see a change that the call makes, except a change to data that an argument reaches.

The test is one question. Does the call read state that no argument reaches, and can a later call see that state change? If yes, the row is not `! ()`. Examples of such state: `errno`, a thread-local buffer that one call fills and another call reads, the counters of the current arena, a C global. It does not matter that C owns the state. If Blink code can see the state change, the state counts.

**Order of calls.** A `! ()` call may not move across another call that can write what its arguments reach. A call with a non-empty row, a `mut` argument, or a `Ptr` or `@ffi.opaque` argument counts as writing everything that argument reaches.

```blink
@ffi("shim", "shim_tcp_handle_fd")
fn tcp_handle_fd(h: TcpHandle) -> Int ! () {}

@ffi("shim", "shim_tcp_handle_take")
fn tcp_handle_take(h: TcpHandle) -> Int ! () {}

let before = tcp_handle_fd(h)
let fd = tcp_handle_take(h)
let after = tcp_handle_fd(h)    // can differ from `before`
```

`tcp_handle_take(h)` has a handle argument, so it counts as writing everything that `h` reaches. The compiler may not use the value of `before` for `after`. It may not move a `tcp_handle_fd(h)` call across the `tcp_handle_take(h)` call.

**Facts that Blink never changes.** Blink never calls `setlocale`. The C locale of a process is `"C"` for the whole life of the process. This is a runtime invariant. A read of the locale is a read of a constant, so `strtod`, `snprintf` and a wrapper that calls `strerror_r` with a local buffer are `! ()`. A user `@ffi` decl that calls `setlocale` or `uselocale` breaks this invariant. It makes the `! ()` rows of the standard library wrong, and the author of that decl answers for it under the audit key of that decl.

**A write is not a read.** A write that no Blink code can read is not visible, so it does not disqualify `! ()`. No binding reads `errno`. A shim returns `-errno` on failure, and Blink code reads the result. So `strtod`, `cos`, `sqrt` and `atoi` are `! ()`, even though they can set `errno`:

```blink fragment
@ffi("shim", "shim_read")
fn c_read(fd: I32, p: Ptr[U8], n: U64) -> I64 ! FS.Read {}   // <0 means -errno

@trusted(audit: "LIBC-READ")
fn read_into(fd: Int, buf: Bytes, max: Int) -> Result[Int, Errno] ! FS.Read {
    let rc = buf.with_ptr(fn(p) -> I64 { c_read(fd.to_i32(), p, max.to_u64()) })
    if rc < 0 { return Err(Errno { code: (-rc).to_int() }) }
    Ok(rc.to_int())
}
```

A binding that reads `errno` in a separate call is not `! ()`. Fix it as the next subsection says.

**Other bindings that are `! ()`.** An allocator that reads the current arena only to choose where to place a value is `! ()`: placement does not change the value (§5.2). The row says nothing about which arena covers the value; §5.2.1 does. `free(p)` is `! ()`: the write goes through its argument.

**The row decides if a call is a wait.** A call of an `@ffi` fn whose row is not `! ()` is a foreign wait (§4.13 *A task that waits does not stop other tasks*): while it runs, other tasks go on running. The start of the call is a stop point, and a call that has started runs to its end (§4.13 *Where a stopped task stops*). A call with the row `! ()` is not a wait. It runs as Blink code runs, so a slow `! ()` call holds its task's place as a loop of Blink code does. A call that can block on the world reads hidden state, so it is never `! ()`:

```blink fragment
@ffi("usleep", header: "unistd.h")
@trusted(audit: "UNISTD-USLEEP")
fn c_usleep(us: U32) -> I32 ! Time.Sleep // a foreign wait

@ffi("abs", header: "stdlib.h")
@trusted(audit: "STDLIB-ABS")
fn c_abs(x: I32) -> I32 ! ()             // not a wait
```

Both tests for `! ()`, this one and the lint `ZeroArgPureForeign`, do not count `Arena` (§4.16.3). So a call of an `@ffi` fn with the row `! Arena` is not a wait, and a slow one stops the other tasks. A C function that can wait needs the effect that says so: `! Arena, Net.Connect` is a wait.

```blink fragment
@ffi("shim", "shim_slow_copy")
fn slow_copy(n: Int) -> Bytes ! Arena {}      // not a wait: other tasks stop while it runs

@ffi("shim", "shim_new_buffer")
fn new_buffer() -> Bytes ! Arena {}           // warning[ZeroArgPureForeign] (W0817), as with `! ()`
```

#### Hidden C State — Which Row

When an `@ffi` decl reads state that no argument reaches, use the first of these three fixes that applies.

**1. Make the producer return the data.** A pair of calls that talk through hidden state becomes one call. The shape is free: a `mut out: Bytes` argument, a record, or a struct. The reader goes away, and no row has to describe the protocol between two calls.

```blink
// before: the reader depends on a buffer that the previous call filled
@ffi("shim", "shim_fs_stat")
fn c_fs_stat(path: Str) -> Int ! FS.Read {}
@ffi("shim", "shim_fs_stat_size")
fn c_fs_stat_size() -> Int ! () {}            // warning[ZeroArgPureForeign], and a false claim

// after: the producer writes the data into an argument
@ffi("shim", "shim_fs_stat")
fn c_fs_stat(path: Str, mut out: Bytes) -> Int ! FS.Read {}   // out: kind, size, mtime_ns
```

**2. Use the effect that names the resource.** A built-in effect names a file (`FS.*`) and a socket (`Net.*`). `Arena` is not such an effect: it says where a value is placed, and a missing `Arena` is no error (§5.2.1). So a reader of the counters of the current arena takes `! State`, the fallback below:

```blink package=nativelibs
@ffi("shim", "shim_arena_bytes_used") fn arena_bytes_used_ffi() -> Int ! State {}
pub fn bytes_used() -> Int ! State { arena_bytes_used_ffi() }

fn f() -> Int { bytes_used() }        // OK: a private function gets `State` in its row (§4.16.1)
pub fn g() -> Int { bytes_used() }    // error[UndeclaredModuleState]: a `pub fn` declares `State`
```

**3. Use `State`.** `State` is the fallback row. It covers foreign state, such as a C global, a thread-local or a process-wide buffer, that no argument reaches and that no built-in effect names (§4.16.1). It has no handler and no run-time cost. These bindings take `! State`:

```blink
@ffi("GC_gcollect") fn gc_collect() ! State {}        // a Void `! ()` call with an unused result can be deleted
@ffi("GC_get_free_space_divisor") fn gc_get_divisor() -> Int ! State {}
@ffi("GC_set_free_space_divisor") fn gc_set_divisor(d: Int) ! State {}
@ffi("strerror") fn c_strerror(code: I32) -> Ptr[U8] ! State {}   // returns a pointer into one shared buffer
```

The GC disable count takes `! State` in the same way. A `pub` wrapper whose body calls a `! State` binding declares `State` too (`UndeclaredModuleState`, E0552, §4.16.1).

A binding in the standard library may carry the row of its producer as an interim upper bound until the producer returns the data (§4.5, *Proven and assumed rows*). This is not a pattern for user code.

**A user decl names what the call itself does.** Take a C library that fills a thread-local in `lib_open(path)`, and a `lib_last_size()` that reads it. The first fix is to return the size from the shim. If the state cannot move into the call, the reader takes `State`:

```blink
@ffi("lib_open") fn lib_open(path: Str) -> Int ! FS.Read {}
@ffi("lib_last_size") fn lib_last_size() -> Int ! State {}
```

This is guidance. The compiler cannot check a foreign body, so it cannot reject another row. A row that names the producer tells a reader that the call needs a capability that it does not use. It is also false when a second call fills the same state.

#### fd-Table and Process-Control Calls — Which Row

An `I32` file descriptor is an index into a table that the process holds. No argument reaches the object that the index names. So a call such as `close`, `dup2` or `flock` is never `! ()` (§9.1 *What `! ()` Claims on an `@ffi` Decl*). The row of the call comes from the call or calls that made the fd. This is the rule that sockets already follow, where `close` takes the row of the socket (§4.4.6). It now holds for every fd.

1. **An op on an existing fd takes the row of the call that made the fd.** An fd from `open` on a path for reading is `FS.Read`. An fd from a call that opens for writing is `FS.Read, FS.Write` or `FS.Write`, as that decl states. A socket fd is `Net.*`. Fd 0 counts as made by `IO.Read` and fd 1 by `IO.Print`. Fd 2 counts as made by `IO.Log, IO.Eprint`, because `io.log` and the `io.eprint` operations both write it.
2. **A decl whose audit lists several makers takes the union of their rows.** The author may also split the decl, one decl per fd kind. Splitting is better: each caller then holds only the row of the fd that it passes.
3. **`pipe`, `memfd_create` and `socketpair` are `! State`, not `! ()`.** They take no path and no address, so no built-in effect names what they make. A later `open` sees the fd numbers that they take.
4. **A built-in effect that names the resource of the fd replaces `State`.** `State` appears only where the fd came from `pipe`, `memfd_create` or `socketpair`.
5. **No new effect and no new leaf.** A caller that lacks a row gets the missing-effect error (`UndeclaredEffect`, E0500). A `pub fn` whose body calls a `! State` binding declares `State` (`UndeclaredModuleState`, E0552, §4.16.1).

```blink
@ffi("pipe", header: "unistd.h")
fn bfs_pipe(fds: Ptr[I32]) -> I32 ! State {}

@ffi("close", header: "unistd.h")       // fds from open_read, open_write and bfs_pipe
fn bfs_close(fd: I32) -> I32 ! FS.Read, FS.Write, State {}

@ffi("close", header: "unistd.h")       // fds from open on a path for reading
fn sha256_close(fd: I32) -> I32 ! FS.Read {}

fn release(fd: I32) -> I32 ! FS.Read {
    bfs_close(fd)    // E0500: `release` does not declare `FS.Write`, and not `State`
}

fn release_read(fd: I32) -> I32 ! FS.Read {
    sha256_close(fd)    // ok
}
```

`close` has an effect on the thing that the fd names. The close of the last write end of a pipe gives the reader end of file. The close of an fd that holds a `flock` lock releases the lock. The close of a write fd can report a write error that was deferred. So `close` carries the row of the fd, as in the examples above, and never `! ()`.

**One decl per fd kind.** A decl that takes fds of many kinds needs a wide row, and every caller of it holds that wide row. Write one decl per kind. Both `bfs_close` and `sha256_close` above bind the C symbol `close`; the symbol may have many decls with different rows. The wide row is correct, only larger.

**`dup2` takes the union of the makers of both fds.** After `dup2(logfd, 1)`, every later print writes to the log file. The function that sets this up must therefore hold the write row of the file, and not only the row of the stream.

```blink
@ffi("dup2", header: "unistd.h")        // from: open_write fds; to: 1 or 2
fn bfs_dup2(from: I32, to: I32) -> I32 ! FS.Read, FS.Write, IO.Print, IO.Log, IO.Eprint {}

@ffi("dup2", header: "unistd.h")        // old_fd: open or dup fds; new_fd: 1 or 2
fn daemon_dup2(old_fd: I32, new_fd: I32) -> I32 ! FS.Read, FS.Write, IO.Print, IO.Log, IO.Eprint {}

@ffi("dup2", header: "unistd.h")        // a memfd onto fd 0
fn t_dup2(from: I32, to: I32) -> I32 ! State, IO.Read {}
```

The same row holds for a `bfs_dup2` call in a forked child before `exec`. The `FS` rows come from the maker of the source fd, which is the `open_write` call. They do not mean that `dup2` writes files. The `IO` rows come from the fds 0, 1 and 2, which the call can replace. The caller that opened the source fd already holds the `FS` rows, so the union adds no capability to it.

**`dup` and `fcntl` take the row of the maker of the fd.** `dup` makes a second handle to the same object, and a write through it is a write to that object.

```blink
@ffi("dup", header: "unistd.h")         // fd is 1 or 2
fn daemon_dup(fd: I32) -> I32 ! IO.Print, IO.Log, IO.Eprint {}

@ffi("fcntl", header: "fcntl.h")        // F_SETFD on fds from bfs_pipe or open_read
fn bfs_fcntl(fd: I32, cmd: I32, arg: I32) -> I32 ! FS.Read, State {}
```

A `cmd` that has an effect of its own adds that leaf to the row. `F_SETLK` sets a lock that other processes see, so it adds `FS.Write` in the way that `flock` does. A decl for `fcntl` with "any cmd" takes the union for all the cmds that its audit lists. Write one decl per cmd to keep the row small.

**`flock` takes the row of the maker of the fd, and `FS.Write`.** Other processes see the lock, so the call writes shared file state, even when the fd was opened for reading.

```blink
@ffi("flock", header: "sys/file.h")     // fds from open_read
fn bfs_flock(fd: I32, op: I32) -> I32 ! FS.Read, FS.Write {}

pub fn take_lock(fd: I32) -> I32 ! FS.Read {
    bfs_flock(fd, 2)    // E0500: `take_lock` does not declare `FS.Write`
}
```

**`lseek` takes the row of the maker of the fd, not a row by name.** A path fd gives `FS.Read`, and a memfd gives `State`.

```blink
@ffi("lseek", header: "unistd.h")       // fds from open on a path for reading
fn bfs_lseek(fd: I32, offset: Int, whence: I32) -> Int ! FS.Read {}

@ffi("lseek", header: "unistd.h")       // fds from memfd_create
fn t_lseek(fd: I32, offset: Int, whence: I32) -> Int ! State {}
```

**`setpgid` takes `Process.Spawn`.** It arranges the process tree. It sends no signal, so it does not take `Process.Signal` (§4.4.8). The later `kill` of the group pays `Process.Signal`. `Process.Spawn` covers the set-up of the process tree, and this includes a call that sets the group of the calling process, `setpgid(0, 0)`. The rule names `setpgid` only. It does not move other calls, such as `setsid`, to `Process.Spawn`.

```blink
@ffi("setpgid", header: "unistd.h")
fn daemon_setpgid(pid: I32, pgid: I32) -> I32 ! Process.Spawn {}
```

The `State` row in these decls follows the rule of *Hidden C State — Which Row*: it is the fallback, and it appears only for fds that no built-in effect names. Do not add `State` to a decl out of habit. The compiler cannot check the audit text that lists the makers, so the row is a claim of the author, like every other `@ffi` row (§4.5, *Proven and assumed rows*).

#### Foreign Rows Inside a Built-in Effect's Handler

A handler for a built-in interface effect (`DB`, `Crypto`) can call foreign code. A database driver is one example: its handler for `DB` calls a C library. The row of such a binding names **what the foreign code touches**. It never names the effect that the handler implements. §4.3 divides the built-in effects into interface effects, which only a handler implements, and world effects, which the host does.

`DB` never appears in a foreign row. A foreign call does not run through a handler (§4.5, *Proven and assumed rows*), so it cannot discharge `DB`. A binding with `! DB` puts `DB` in the clause row of the handler that calls it. The type is then `Handler[DB ! DB]`: a handler that forwards to the outer handler and never discharges `DB`. `! ()` on every binding is also wrong. A C database library writes the database file, and a later call reads it through no argument (*What `! ()` Claims*).

```blink
// wrong: `DB` is what the handler implements, not what the C library touches
@ffi("pq", "PQexec")
@trusted(audit: "PG-001")
fn pq_exec(conn: Ptr[Void], sql: Ptr[U8]) -> Ptr[Void] ! DB

// right: libpq talks to a server
@ffi("pq", "PQexec")
@trusted(audit: "PG-001")
fn pq_exec(conn: Ptr[Void], sql: Ptr[U8]) -> Ptr[Void] ! Net.Connect
```

```
warning[ForeignRowNamesRoutingEffect]: foreign call `pq_exec` claims `DB`, which only a handler implements
 --> pg.bl:4:1
  |
  = note: a foreign call does not run through a handler; this row is charged to the caller's handler and never discharged by this call (§4.5)
  = help: name what the C library touches, such as `Net.Connect` or `FS.Read, FS.Write`, or write `! ()`
```

`ForeignRowNamesRoutingEffect` (W0553) fires at the decl when the row of an `@ffi` binding names `DB`, `Crypto`, a child of either, or a user-declared effect. Rows that name `FS`, `Net`, `IO`, `Env`, `Time`, `Rand`, `Process`, `State` or `Arena` do not fire it. `@allow(ForeignRowNamesRoutingEffect)` suppresses the warning. `@trusted(audit: K)` does not, because a C library can call back into Blink at a point where a `DB` operation runs. For such a binding the row can be true, and the author says so with `@allow`. A pure computation on its arguments, such as a hash that writes its result through a pointer, takes `! ()`, not `! Crypto`.

When a handler that calls such a binding does not fit its declared type, the diagnostic points at the binding. It never offers `Handler[E ! E]` as the fix:

```
error[UndeclaredEffect]: undeclared effect
 --> app.bl:9:10
  |
9 |     with pg {
  |          ^^ handler `pg` performs `DB` outside the handler
  |
  = note: `DB` comes from `pg.pq_exec`, a foreign call whose row is assumed under audit `PG-001`
  = help: the row of `pq_exec` names `DB`, which only a handler implements; name what the library touches, such as `Net.Connect` (W0553)
```

**A user driver.** A libpq driver is `Handler[DB ! Net.Connect]` (§4.7.1, *The clause row*). `with pg_connect(url)? { }` discharges `DB` and charges `Net.Connect` to the enclosing code. An enclosing fn that does not declare `Net.Connect` gets E0500 at the `with`.

**The rule for every driver.** `with <handler> { }` discharges `DB` and charges the declared row of the handler to the enclosing code. For a scoped effect handler, that row is the `R` of its `Context`, `Handler[DB ! R]`, plus the rows of `enter` and `exit` (§4.7.2). The bindings of a driver declare their rows under the rules of this section, and each `@trusted(audit: K)` key resolves against the `audits.toml` of the package that holds the binding (*Audit Records*). A driver from a package and a driver in the program follow the same rule. No driver has an exemption. A missing leaf is E0500 at the `with` (§4.7.1). A test under `with mock_db(...)` is charged no `FS`, because a mock handler performs nothing outside the handler. The `Stmt` operations are `DB` operations that the handler runs (§4.4.10), so the clause row covers the bindings that run a statement, and the `with` charges it. (Panel vote: 6-0. See [Database Driver Package rationale](../decisions/db-driver-package.md).)

In this example, a package `acme/pg` holds the libpq driver. Its bindings declare `Net.Connect`, the `Context` of its `Connection` repeats that row, and the `with` charges it:

```blink
// src/pg.bl in the package acme/pg
@ffi.opaque(header: "libpq-fe.h", name: "PGconn")
type PgConn

@ffi("pq", "PQconnectdb")
@trusted(audit: "PG-001")
fn pq_connectdb(url: Str) -> PgConn ! Net.Connect

@ffi("pq", "PQfinish")
@trusted(audit: "PG-001")
fn pq_finish(conn: PgConn) ! Net.Connect

pub type Connection {
    conn: PgConn
}

impl Scoped for Connection {
    type Context = Handler[DB ! Net.Connect]

    fn enter(self) -> Handler[DB ! Net.Connect] {
        pq_handler(self.conn)    // its operations call libpq bindings, each `! Net.Connect`
    }

    fn exit(self, ok: Bool) ! Net.Connect {
        pq_finish(self.conn)
    }
}

pub fn connect(url: Str) -> Result[Connection, DBError] ! Net.Connect { ... }
```

```blink
// the program
import std.db
import acme.pg

fn count(url: Str) -> Result[Int, DBError] ! Net.Connect {
    with pg.connect(url)? {    // discharges `DB`, charges `Net.Connect`
        count_users()
    }
}
```

If `count` declares no `Net.Connect`, the `with` is E0500, and the note names a binding of `pg` and the key `PG-001` (§4.7.1, *The note and the help*). A row of a binding that runs SQL covers every behavior that SQL text can reach. A row gets shorter only when the C code provably removes a behavior, and the audit record of the binding says so (*Audit Records*).

`blink audit` prints the clause row of each handler and the key that assumes its bindings (*`blink audit` — FFI Inventory*).

#### What the Standard Library Routes Through Ops

A handler that a program installs sees every call of the standard library that makes or names a resource. Outside `std.libc` and outside the default body of a built-in effect operation, a standard library function does not call an `@ffi` binding whose row has a source effect (`Time.*`, `Rand`, `Env`, `IO`), `FS` or `Net` directly. It calls an operation of that effect, and the default handler does the foreign call.

One kind of binding is exempt: a binding that **acts only on an fd that already exists**. `read`, `write`, `recv`, `send`, `poll` and their kin are such bindings. The fd came from a call that a handler could see (`open`, a `tcp_*` call, `pipe`), so the handler has already seen the resource.

```blink
@ffi("stat", header: "sys/stat.h")
fn c_fs_stat(p: Str) -> Int ! FS.Read {}

@ffi("read", header: "unistd.h")        // fds from open_read
fn c_read(fd: I32, buf: Ptr[U8], n: U64) -> I64 ! FS.Read {}

// not allowed in std: a direct foreign call that names a path
pub fn stat_raw(p: Str) -> Int ! FS.Read {
    c_fs_stat(p)    // a handler for `FS` cannot see this call
}

// allowed in std: the call sits in the default body of the `FS.stat` operation

// allowed in std: `c_read` acts only on an fd that already exists
pub fn read_some(fd: I32, buf: Ptr[U8], n: U64) -> I64 ! FS.Read {
    c_read(fd, buf, n)
}
```

A handler for `FS` replaces `fs.stat` for every std function that stats a path, because std reaches `stat` only through the operation. A handler reaches the real `stat` as `default.stat(p)` (§4.7.1). User code does not call the default body of a built-in effect operation, so it cannot reach the foreign call except through the operation.

**An `FS` handler does not see the I/O of foreign code.** A foreign call does not run through a handler (§4.5, *Proven and assumed rows*). A C library that makes its own system calls does its file I/O outside `fs.*`, so no handler for `FS` sees it. A database driver is one example. Its calls are not under the exemption for an fd that already exists, because SQL can open new files (`ATTACH`, `VACUUM INTO`, the journal, temp files for sorts). What a program can rely on:

- The file I/O of a foreign call does not go through `fs.*` operations, so a handler for `FS` does not see it.
- `":memory:"` still charges the row. The row bounds every path of the driver.
- The `with` still charges the row to the enclosing code (*Foreign Rows Inside a Built-in Effect's Handler*).

The SQLite driver is the package `blinklang/sqlite` (§4.7.2). An `FS` mock does not cover it:

```blink
// blink.toml  [dependencies]  "blinklang/sqlite" = { git = "https://github.com/blinklang/sqlite.git", tag = "v0.1.0" }
import std.db
import blinklang.sqlite

fn mock_fs() -> Handler[FS] { ... }   // a user handler that serves files from a map

test "an FS mock does not cover a driver's foreign I/O" {
    with mock_fs() {
        with sqlite.connect("app.db")? {   // touches the real disk
            db.exec(t"CREATE TABLE t (x INT)")?
        }
    }
}
```

To test code that uses `DB` without touching the disk, install a handler for `DB` (`with mock_db(...)`). A handler for `FS` is the wrong tool.

The `std.libc` wrappers also call C directly. They stay one call into C, and no handler intercepts them (§9.1.3.3).

**The row names the effect of the resource.** `getentropy` fills a buffer with random bytes, so its binding is `! Rand`, not `! IO`. `stat` reads file metadata, so `c_fs_stat` and the readers of stat data that take no argument are `! FS.Read`.

```blink
@ffi("getentropy", header: "unistd.h")
fn c_getentropy(buf: Ptr[U8], buflen: U64) -> I32 ! Rand {}
```

**Your own `@ffi` calls.** A handler does not intercept your `@ffi` calls. To make a binding mockable, declare your own effect, and call the binding from the body of a handler for it. The test then installs a handler of its own.

```blink
@trusted(audit: "RAND-1")
@ffi("random", header: "stdlib.h")
fn c_random() -> Int ! State {}

effect Token {
    effect Mint {
        fn next() -> Int
    }
}

fn session() -> Int ! Token.Mint {
    token.next()
}

fn main() {
    with handler Token.Mint {
        fn next() -> Int { c_random() }
    } {
        io.println("{session()}")
    }
}

test "session uses a fixed token" {
    with handler Token.Mint {
        fn next() -> Int { 7 }
    } {
        assert_eq(session(), 7)
    }
}
```

#### Handle Operations and `mut` on an `@ffi` Param

**Handle operations are `! ()`.** The insides of a handle are data that the handle argument reaches, like the cells of a `List`. An op that reads or changes them takes `! ()`, as `List.len` and `List.push` do. Copies of a handle name one object, so a change through one copy shows through the others.

```blink
@ffi("shim", "shim_tcp_handle_fd")   fn tcp_handle_fd(h: TcpHandle) -> Int ! () {}
@ffi("shim", "shim_tcp_handle_take") fn tcp_handle_take(h: TcpHandle) -> Int ! () {}   // clears the slot of `h`
```

An op that closes the OS file descriptor, or does other I/O, writes state outside the language. It keeps its effect row:

```blink package=nativelibs
@ffi("shim", "shim_close_socket") fn c_close_socket(fd: Int) -> Int ! Net.Connect {}
```

**`mut` marks a Blink value, not a handle.** `mut` is required on an `@ffi` param of a Blink value type whose data the foreign side changes: `List`, `Set`, `Map`, `Bytes` and `StringBuilder`. A caller with an immutable root gets `MutationRequiresMut` (E0610), as for a Blink function (§3.6 *Foreign functions*). `mut` is not used on a `Ptr` param or an `@ffi.opaque` handle param. These are state outside the language; the row and the audit key cover them (§3.6 *What `mut self` covers*).

```blink
@ffi("shim", "shim_bytes_push")
fn bytes_push(mut b: Bytes, byte: Int) ! () {}

fn fill(b: Bytes) { bytes_push(b, 1) }              // E0610: `b` is not mutable
fn fill_ok() { let mut b = Bytes.new(4); bytes_push(b, 1) }   // ok
```

The line is the type of the param. A `Bytes` is a Blink value. A `TcpHandle` and a `Ptr[U8]` are not. The compiler cannot see a foreign body, so a missing `mut` is an audit defect, not a compile error. It is the same class of defect as a wrong row.

#### Lint — `ZeroArgPureForeign`

An `@ffi` decl with no params, a non-Void return type and the row `! ()` or `! Arena` gets `warning[ZeroArgPureForeign]` (W0817) at the decl. A call with no arguments and an empty row returns a constant. A function that reads hidden state has this shape. The help names the fix first, then the suppression:

```
warning[ZeroArgPureForeign]: foreign function `c_fs_stat_size` has no params and the row `! ()`
 --> fs.bl:4:1
  |
4 | fn c_fs_stat_size() -> Int ! ()
  | ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
  |
  = help: add `State` to the row, or have the producer return the value
  = help: if the value is a real constant, write `@allow(ZeroArgPureForeign)` on the decl
```

```blink package=nativelibs
@ffi("shim", "shim_fs_stat_size") fn c_fs_stat_size() -> Int ! () {}   // warning

@allow(ZeroArgPureForeign)
@ffi("getpagesize") fn c_pagesize() -> Int ! () {}              // a real constant: no warning
```

`@allow(ZeroArgPureForeign)` suppresses it. `@trusted(audit: K)` does not, because every `@ffi` decl carries `@trusted` and the lint would never fire. The level is set under `[lints]` like other lints (§4.16.8). A Void return type does not trigger it. A clean run does not prove that a binding is pure: hidden state can also sit behind an argument, such as the cursor of `strtok(NULL, ...)`.

#### `@trusted` — Audit Trail

`@trusted(audit: K)` records a claim, by an author who may be human or agent, that the binding matches the foreign code: its types, its effect row, its memory use and the CPU instructions it runs (*CPU Baseline and Accelerated Code* below). The compiler assumes the claim; it does not prove it. `K` must name a record of that claim. The language promises that the record exists, not who wrote it.

`audit: K` is the only argument. Authorship, dates and ticket links go in the record's `claim` text or in version control, not in the annotation. The record lives in the package's `audits.toml` (*Audit Records* below).

```blink
@ffi("sqlite3", "sqlite3_open")
@trusted(audit: "DB-003")
fn sqlite3_open(filename: Ptr[U8], db: Ptr[Ptr[Void]]) -> Int ! FS.Read, FS.Write, FS.Delete
```

FFI without `@trusted` compiles but emits a warning:

```
warning[W0800]: unaudited foreign function
 --> db/sqlite.bl:4:1
  |
4 | fn sqlite3_open(filename: Ptr[U8], db: Ptr[Ptr[Void]]) -> Int
  | ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
  |
  = note: FFI function `sqlite3_open` has no @trusted annotation
  = help: if `std.libc` already binds this symbol, call that binding instead
  = help: after you check the binding against the C header, record the review:
          add @trusted(audit: "AUDIT-ID") and a record `AUDIT-ID` in audits.toml
```

Neither help line is machine-applicable. No tool writes a claim for the author (§9.1, *Audit Records*).

#### `-> Never` — A Foreign Function That Does Not Return

An `@ffi` fn may declare `-> Never` for a foreign function that does not return, such as `abort` or `_exit`. The effect row stays (§3.2):

```blink
@ffi("c", "abort")
@trusted(audit: "LIBC-ABORT")
fn c_abort() -> Never ! ()

@ffi("c", "_exit")
@trusted(audit: "LIBC-EXIT")
fn c_exit(code: I32) -> Never ! Env.Exit
```

The result type is a claim, as the rest of the signature is. `@trusted(audit: K)` records it, and the pin of the record covers it: a change from `-> Int` to `-> Never` makes the pin stale, so the binding needs a new review (*Audit Records*). No other gate applies.

**The compiler does not assume the claim.** A call to the binding has type `Never` (§3.3), but the claim alone never lets the compiler remove the code after the call. If the foreign function returns, the program panics at the call, in every build mode, as if `unreachable()` (§2.20) came after the call. This is a panic, not a fatal runtime error (§4.7.2): the foreign code returned normally and did not end the process. The message starts with the name `FfiNeverReturned`, and it names the binding, the C symbol, the audit key and the call site:

```
panic: FfiNeverReturned: foreign function `c_abort` is declared `-> Never` but returned
  --> src/sys.bl:9:5
   = note: audit record "LIBC-ABORT" claims that the C symbol `abort` never returns
   = help: declare the real C return type, then review the record again
```

When a `header:` that the binding names declares the function noreturn, that is a claim of the C library. Blink does not check it.

**Declare `-> Never` only when the function returns on no path.** `execv` replaces the process when it succeeds, but it returns `-1` when it fails. Bind it with its real return type. Its safe wrapper returns `Result[Never, E]`, as `process.exec` does (§4.4.8). `Result[Never, E]` fits only a function that does not return when it succeeds; a function that returns a value when it succeeds uses `Result[T, E]`.

```blink
@ffi("c", "execv")
@trusted(audit: "LIBC-EXECV")
fn c_execv(path: Ptr[U8], argv: Ptr[Ptr[U8]]) -> I32 ! Process.Spawn, Env.Exit
```

W0800 on a binding that declares `-> Never` adds a note that states the claim:

```
   = note: `-> Never` claims that `c_abort` never returns; if it returns,
           the program panics at the call (`FfiNeverReturned`)
```

**`Never` is not FFI-compatible.** It has no C type. In a foreign signature it is legal as the whole return type, as above. Every other use is an error: `Option[Never]` and a `Never` parameter are E0848 (*Signature Types*), `Ptr[Never]` is E0810 (§9.1.1), and an `@ffi.struct` field of type `Never` is E0812 (§9.1.3).

#### Signature Types — What an `@ffi` Declaration May Use

The signature of an `@ffi` declaration is the author's claim about the foreign function (above). A claim can be about a type only when the type has a C form. One closed list says which types have one. The compiler checks every parameter type and the return type against the list, at the declaration. A new entry needs a design-panel vote.

A **parameter type** is one of these:

- a sized scalar: `I8`, `I16`, `I32`, `Int`, `U8`, `U16`, `U32`, `U64`, `F32`, `Float` or `Bool`;
- `Ptr[T]`, where E0810 decides which `T` is legal (§9.1.1);
- `Buf[T]`, as §9.1.3.2 allows;
- an `@ffi.opaque` type `H`, or `Option[H]` (§9.1.4). For `Option[H]`, `None` is the C `NULL` pointer;
- an `@ffi.struct` type. It crosses by value, as in C.

A **return type** is one of those, or `()` (C `void`), or `Never` as the whole return type.

The list has four more rules:

- **Type arguments.** The only type arguments that a signature may hold are the `T` of `Ptr[T]` or `Buf[T]` and the `H` of `Option[H]`. `Option[Int]`, `Option[Str]`, `Option[Never]`, `Option[Option[H]]`, `List[H]` and `Result[T, E]` are errors.
- **No type parameters.** An `@ffi` fn has no type parameters. A C symbol has one signature, so each C type needs its own declaration.
- **Aliases expand first.** The compiler checks the type after it expands each alias. A named type that is not on the list is an error, even when it wraps a scalar.
- **One report for each type.** `Void` is E0828 (§9.1.1), a bad `Ptr` argument is E0810, and a bad `Buf` argument follows §9.1.3.2. E0848 covers every other type that is not on the list. A type never gets two reports.

The list is stated here once. A rule that needs it points here.

A type that is not on the list is the error `FfiIncompatibleType` (E0848). `Str`, `Bytes`, `List[T]`, `Map[K, V]`, `Result[T, E]`, tuples, closure types, plain structs and enums, trait types, a type parameter, and `Never` as a parameter are not on the list. `Str` is not on it in any position: no `Str` parameter form exists. The `help:` line depends on what the author wrote:

| Wrote | `help:` |
|---|---|
| `Str` parameter | take `Ptr[U8]`, and pass `scope.cstr(s)` from the safe wrapper |
| `Str` or `Option[Str]` return | return `Ptr[U8]`, and read it with `.to_str()` |
| `Bytes` or `List[U8]` | `Bytes.with_ptr`, or `Buf[U8]` |
| `Option[Int]`, or `Option` of another type that is not a handle | the bare type |
| `Option[Never]` | `-> Never` |
| `Never` parameter | remove the parameter |
| plain struct | `@ffi.struct` |
| closure type | not supported |
| type parameter | one declaration for each type |

Both errors below are E0848:

```
error[E0848]: `Str` is not FFI-compatible
 --> env.bl:3:22
  |
3 | fn raw_getenv(name: Str) -> Ptr[U8] ! Env
  |                     ^^^ a parameter of an `@ffi` fn needs a C type
  |
  = note: `@trusted` does not cover this error, and `@allow` does not suppress it
  = help: take `Ptr[U8]`, and pass `scope.cstr(name)` inside `with ffi.scope() as scope`
```

```
error[E0848]: `Option[Never]` is not FFI-compatible
  = note: `Never` is legal only as the whole return type of a foreign function
  = note: `@trusted` does not cover this error, and `@allow` does not suppress it
  = help: for a C function that does not return, write `-> Never`
```

The fix for a `Str` parameter takes `Ptr[U8]` in the `@ffi` declaration. The safe wrapper builds the C string inside an `ffi.scope()`, so the copy and its lifetime show in the source:

```blink
@ffi("c", "getenv")
@trusted(audit: "ENV-001")
fn raw_getenv(name: Ptr[U8]) -> Ptr[U8] ! Env

pub fn getenv(name: Str) -> Option[Str] ! Env {
    with ffi.scope() as scope {
        raw_getenv(scope.cstr(name)).to_str()
    }
}
```

```blink
@ffi.opaque(header: "sqlite3.h", name: "sqlite3")
type Sqlite3

@ffi.struct(header: "time.h", name: "timespec")
type Timespec {
    tv_sec: Int,
    tv_nsec: Int,
}

// Legal
@ffi("sqlite3", "sqlite3_next_stmt")
@trusted(audit: "DB-005")
fn raw_next(db: Sqlite3) -> Option[Sqlite3] ! ()

@ffi("c", "difftime")
@trusted(audit: "LIBC-DIFFTIME")
fn c_difftime(end: Int, start: Int) -> Float ! ()

@ffi("c", "abort")
@trusted(audit: "LIBC-ABORT")
fn c_abort() -> Never ! ()

// Illegal: each is E0848
@ffi("c", "getenv")
@trusted(audit: "P")
fn bad_str(name: Str) -> Ptr[U8] ! Env

@ffi("c", "getenv")
@trusted(audit: "P")
fn bad_option(name: Ptr[U8]) -> Option[Str] ! Env

@ffi("c", "abs")
@trusted(audit: "P")
fn bad_never(n: Never) -> Int ! ()

@ffi("c", "abs")
@trusted(audit: "P")
fn bad_generic[T](x: T) -> Int ! ()
```

**`@trusted` and `@allow` do not reach E0848.** `@trusted(audit: K)` records what the foreign code does. It cannot give a type a C form. `@allow(FfiIncompatibleType)` is `NotAWarningName` (E0847, §4.16.8), because E0848 is an error. The `note:` of E0848 says the same, and so does its catalog row.

#### `@runtime` — The Runtime Bridge

`lib/std` calls the Blink runtime with `@runtime("blink_symbol")`. It is not a C binding. The runtime has its own ABI, in which `Str`, `List[T]` and closures have a layout that the compiler and the runtime own. The signature of a `@runtime` declaration is part of that trusted base.

```blink
// lib/std/sb.bl
@runtime("blink_sb_write")
fn sb_write(mut sb: StringBuilder, s: Str)
```

- **Only `lib/std` may use `@runtime`.** A `@runtime` declaration in any other package is the error `InvalidRuntimeBinding` (E0849).
- **It binds only runtime symbols.** The symbol must start with `blink_`. A symbol that does not is E0849 too. A C function, in `lib/std` or elsewhere, uses `@ffi`.
- **It is not under the signature rule.** *Signature Types* applies to every `@ffi` declaration, with no exception.
- **It is the only binding of a `blink_` symbol.** *A `blink_` Symbol Belongs to the Runtime* below.
- **It declares a fn or a bodiless type.** `@runtime` on a fn binds a runtime function. `@runtime` on a type with no body declares a handle to a C type that the runtime owns (§9.1.4 *A Runtime-Owned Handle*). The same gates apply to both. `@runtime` on any other target, or on a type with a body (empty braces included), is `UnexpectedAnnotation` (E1110, §11.1; §9.1.4 *A Handle Type Has No Body*).
- **It writes its real effect row.** The row has the same meaning as on any Blink fn: no row means no effects (§4.2). A `@runtime` declaration is not an `@ffi` declaration, so `! ()` on it is `EmptyRowOutsideFfi` (E0564).
- **It has no body.** The declaration is a signature, as for an `@ffi` fn. The runtime gives the body.
- **It can be `pub`.** `FfiFunctionPublic` (E0801) applies to `@ffi` only. `lib/std` exports a runtime function directly or through a `pub` wrapper.

```
error[E0849]: `@runtime` is reserved for `lib/std`
 --> app/io.bl:3:10
  |
3 | @runtime("blink_sb_write")
  |          ^^^^^^^^^^^^^^^^ this binds the Blink runtime, not a C library
  |
  = help: for a C function, use `@ffi("library", "symbol")`
```

#### A `blink_` Symbol Belongs to the Runtime

The prologue of every compiled program declares each `blink_*` and `__blink_*` symbol of the runtime. C has one flat namespace for symbols, so a user binding to such a symbol either clashes with the prototype of the runtime or reaches an interface that is private to the runtime. So the prefixes are reserved.

A symbol that starts with `blink_` or `__blink_` is `InvalidRuntimeBinding` (E0849) when anything other than `@runtime` in `lib/std` binds it. This covers `@ffi` in the one-argument form, `@ffi` in the two-argument form (a C library that exports such a name is wrapped in C under another name; the help says so), `@ffi let`, and `@ffi.opaque` with a `name` that starts with `blink_` (§9.1.4). A runtime-owned C type is declared with `@runtime` on a bodiless type, not with `@ffi.opaque`. `@runtime` binds a `blink_` symbol only (above), so a `__blink_` symbol has no binding form at all. The compiler reports the error at the symbol string, in `blink check`, so a clean check promises the build (§6.7.1).

```blink
@ffi("blink_bytes_len")                      // ERROR E0849: one-argument form
@trusted(audit: "P")
fn plen(b: Bytes) -> Int ! ()

@ffi("sodium", "blink_randombytes_fill")     // ERROR E0849: two-argument form
@trusted(audit: "SODIUM-1")
fn randombytes(mut buf: Bytes) ! Rand {}

@ffi("blink_flags", header: "flags.h")       // ERROR E0849: `@ffi let`
pub let FLAGS: Int

@ffi("__blink_panic_dispatch")               // ERROR E0849: `__blink_` is reserved too
@trusted(audit: "P")
fn dispatch(msg: Str) ! ()

@ffi.opaque(header: "runtime_tcp.h", name: "blink_tcp_handle")   // ERROR E0849: `@ffi.opaque` names a `blink_` type
type Tcp

@ffi("shim", "shim_bytes_len")            // OK: the symbol does not start with `blink_`
@trusted(audit: "SHIM-1")
fn plen_ok(b: Bytes) -> Int ! ()
```

```
error[E0849]: `blink_bytes_len` is a runtime symbol; `@ffi` cannot bind it
 --> app/len.bl:1:6
  |
1 | @ffi("blink_bytes_len")
  |      ^^^^^^^^^^^^^^^^^ the prefix `blink_` belongs to the Blink runtime
  |
  = help: call the standard library function that wraps this symbol
  = help: for a C library that exports a name with this prefix, wrap it in C under another name and bind that name
```

The error does not depend on the form of the declaration or on the library argument. Only `@runtime` in `lib/std` binds a `blink_` symbol.

#### Audit-Gated Diagnostics — One Channel, Stated Once

A handful of diagnostics exist to force a **record**, not to report a mistake. The program they fire on is legal and may well be correct; what the language asks is that its author, human or agent, looked at it and wrote a claim in a place a reviewer can find. `@trusted(audit: K)` is that place, and this subsection states the mechanism once for every diagnostic that uses it. No other section restates it.

**`audit:` is mandatory and non-empty.** `@trusted` without an `audit:` argument, or with an empty one, is rejected. A bare `@trusted` would silence the diagnostic and record nothing, which is the one outcome the annotation exists to prevent.

```blink package=audited
@ffi("sqlite3", "sqlite3_open")
@trusted(audit: "DB-003")           // OK
fn sqlite3_open(filename: Ptr[U8], db: Ptr[Ptr[Void]]) -> Int ! FS.Read, FS.Write, FS.Delete

// intentional-error example
@ffi("sqlite3", "sqlite3_close")
@trusted                            // error[TrustedRequiresAudit]: `@trusted` requires a non-empty
                                    //   `audit:` identifier
                                    // help: `@trusted(audit: "DB-004")`
fn sqlite3_close(db: Ptr[Void]) -> Int ! FS.Read, FS.Write, FS.Delete
```

**`@trusted(audit: K)` is the sole channel.** For the diagnostics listed below, it is the only construct that suppresses them. In particular they are **not** reachable from `@allow(Name)` (§4.16.8) and **not** reachable from `[lints]` in `blink.toml`.

**Naming one of them in another channel is refused, not ignored.** Writing `@allow(RawBypassesParam)`, or `RawBypassesParam = "off"` under `[lints]`, is an error whose message names `@trusted(audit: …)`. A suppression that silently fails to apply and one that silently succeeds are equally bad — in both cases the author cannot tell which happened.

**The list.**

| Diagnostic | What the record is for |
|------------|------------------------|
| `UnauditedFfi` (W0800) | The author claims this foreign binding matches the C header: types, effect row, memory use |
| `RawBypassesParam` (W0310) | The author claims this un-parameterized interpolation cannot carry an injection |

**Membership criterion.** A diagnostic belongs on this list **only when silently suppressing it would destroy a record the language promises exists**. That is the whole gate, and only a warning can meet it: `@allow` and `[lints]` never reach an error (§4.16.8), so an error has no channel to gate. A diagnostic an author merely finds noisy does not qualify, however strongly; the list is not a place to park warnings someone wants to be unignorable.

**The list is closed.** `@trusted(audit: K)` acts only on the diagnostics in the list above (and its §9.1.1 region role). It never suppresses a diagnostic outside the list. To add a diagnostic to the channel, it must meet the membership criterion.

**Unsilenceable means no channel that records nothing** — not no channel at all. `@trusted(audit: K)` stays available for the legitimate case, so the list is a turnstile rather than a wall. A rule with no way through relocates the pressure into source: an indirection or a helper that launders the value past the trigger, leaving no record whatsoever, which is worse than the suppression it refused.

**Every position that can raise one of these can annotate.** `test` blocks are annotatable, so a diagnostic raised inside one has somewhere to attach. An audit-gated diagnostic must never fire in a position from which its own repair cannot be written (§3.1).

**This removes a capability that works today.** `@allow` currently reaches these warnings. Narrowing it is a breaking change, not a clarification, and release notes should say so in those words.

#### Audit Records — `audits.toml`

`K` in `@trusted(audit: K)` is not free text. It names a record in the package's **`audits.toml`**, a TOML file at the package root, next to `blink.toml`. Every package has its own: the standard library has one, and each dependency ships its own. A package resolves `K` only against its own file.

**Which `audits.toml` a file reads.** The package of a file is the one that §10.5 *Project root discovery* finds from the path of that file. The cwd is not an input. `src/`, `tests/`, `examples/` and `bench/` share the one `audits.toml` at the package root.

```
pkg/
  blink.toml              [package].name = "pkg"
  audits.toml             the one file for the whole package
  src/db.bl               K resolves against pkg/audits.toml
  tests/test_pid.bl       K resolves against pkg/audits.toml
  examples/demo.bl        K resolves against pkg/audits.toml
  build/probe.bl          K resolves against pkg/audits.toml
```

A file that a test writes and then compiles has no special rule. A fixture under the package tree is in that package: `pkg/build/probe.bl` is in package `pkg`, because its path walks up to `pkg/blink.toml`. The fixture reads the record of `pkg`.

```blink
// pkg/tests/test_pid.bl; pkg/audits.toml holds [TEST-PID] with a claim and a pin
@ffi("c", "getpid")
@trusted(audit: "TEST-PID")
fn getpid() -> Int ! IO
```

The record `TEST-PID` is found, so the annotation is accepted. The result is the same from every cwd.

**A file in no package has no records.** When no `blink.toml` is above a file, the file is in no package. It has no `audits.toml`, so each `@trusted(audit: K)` in it is `AuditRecordNotFound` (E0829). An `audits.toml` beside such a file does not count. Only a `blink.toml` makes a package.

```blink
// /tmp/hello.bl; /tmp/audits.toml exists with a [PUTS-1] record; no blink.toml in /tmp or above it
@ffi("c", "puts")
@trusted(audit: "PUTS-1")        // error[E0829]: no audit record `PUTS-1`
fn puts(s: Ptr[U8]) -> Int ! IO
```

```
error[E0829]: no audit record `PUTS-1`
 --> hello.bl:2:1
  |
2 | @trusted(audit: "PUTS-1")
  |                 ^^^^^^^^ file is in no package
  |
  = note: no blink.toml was found above this file, so it is in no package
  = note: an audits.toml without a blink.toml does not count
  = help: remove `@trusted`; W0800 stays a warning and the script runs
  = help: or add a blink.toml (`blink init`), then add a `[PUTS-1]` record with a `claim` to audits.toml
```

Without `@trusted`, the same declaration gives `UnauditedFfi` (W0800), which is a warning, and the script runs. `@allow(UnauditedFfi)` cannot replace `@trusted` here: it is `AuditGatedSuppression` (E0837).

A record is a TOML table keyed by `K`. It holds exactly two keys:

- `claim` — required, non-empty text. What the author claims and why it holds. Ticket links and authorship go here when a team wants them.
- `pins` — a table from the pin key of each item that carries `@trusted(audit: K)` to that item's pin. An item is a function, a method or a `test` block. *Pin Keys* below sets the spelling of a key. A pin is a TOML string. A pin of another type is a pin that the compiler cannot read (*Audit Record Faults — Layout, Values and Syntax* below).

```toml
# audits.toml
[DB-003]
claim = "Checked against sqlite3.h 3.45: two pointer params, int return, file IO only. The wrapper passes a NUL-terminated path from Str.as_cstr() and a fresh out-cell."

[DB-003.pins]
'db.sqlite.sqlite3_open' = "ast1:3f9c0a4e1b7d"

[RPT-002]
claim = "table is checked against REPORT_TABLES in the same function before Raw()."

[RPT-002.pins]
'report.fetch_table' = "ast1:c08e51aa2d90"
'"tests/db_test.bl".test "opens: 12"' = "ast1:77aa01bc9d10"
```

**The layout of `pins`.** `blink audit pin` always writes `pins` as a `[K.pins]` sub-table with one key per line, sorted by key. A re-pin then shows in review as one changed line beside an unchanged `claim`. The reader accepts both TOML layouts. This record is the same data:

```toml
[RPT-002]
claim = "table is checked against REPORT_TABLES in the same function before Raw()."
pins = { 'report.fetch_table' = "ast1:c08e51aa2d90", '"tests/db_test.bl".test "opens: 12"' = "ast1:77aa01bc9d10" }
```

An inline table is one line (TOML 1.0).

**One rule quotes every key.** The writer quotes each key. It writes a TOML literal string (`'...'`) when the key holds no `'`. When the key holds a `'`, it writes a basic string (`"..."`) with `\` as `\\` and `"` as `\"`. A key never holds a raw control character (*Pin Keys* below), so both forms are valid TOML.

**A pin covers one item.** A pin is opaque: `blink audit pin` writes it, and nobody edits it by hand. *Pins — What the Hash Covers* below says what the hash takes in. A pin never covers code outside the item (*What a pin does not cover*).

**How a suppression applies.** `@trusted(audit: K)` on a function `f` suppresses an audit-gated diagnostic in `f` only when all three hold:

1. `audits.toml` has a record `K` with a non-empty `claim`;
2. that record has a pin for `f`;
3. the pin equals the current hash of `f`.

The compiler checks this in `blink check`, `blink build` and the LSP. The rule applies to every `@trusted(audit: K)`, whatever diagnostic it is for.

**A missing record is an error.** When `audits.toml` has no record `K`, or record `K` has an empty `claim`, the annotation is rejected. A record that exists and has a fault is not this error: *Audit Record Faults — Layout, Values and Syntax* below states that case.

```
error[AuditRecordNotFound]: no audit record `DB-003`
 --> db/sqlite.bl:3:1
  |
3 | @trusted(audit: "DB-003")
  |                 ^^^^^^^^ no record `DB-003` in audits.toml
  |
  = note: looked in audits.toml (package `db`)
  = help: add this table to audits.toml:
              [DB-003]
              claim = "<why this holds>"
          then run `blink audit pin DB-003 sqlite3_open`
```

The skeleton shows a placeholder. The compiler never fills in a claim: the author writes it. An empty `claim` is the same error.

**Every audit diagnostic names the file it read.** `AuditRecordNotFound` (E0829), `AuditRecordUnknownKey` (E0830), `AuditRecordBadValue` (E0852), `TomlSyntax` (E1024) and the note on a lapsed pin each name the `audits.toml` that the compiler read, or say that the file is in no package. The path is relative to the package root, not absolute, so the output is the same on every machine.

```blink
// pkg/tests/test_pid.bl; pkg/audits.toml has no [TEST-PID] record
@ffi("c", "getpid")
@trusted(audit: "TEST-PID")      // error[E0829]
fn getpid() -> Int ! IO
```

```
error[E0829]: no audit record `TEST-PID`
 --> tests/test_pid.bl:2:1
  = note: looked in audits.toml (package `pkg`)
```

**A stale or missing pin is not an error.** When record `K` exists but has no pin for `f`, or its pin for `f` does not match, the suppression lapses: the original diagnostic fires again, with a note that names `K` and the reason. No new diagnostic code is involved.

The note prints the claim of the record, so a re-pin starts with a re-read of what the pin vouches for. It also says what the pin covers, because a stale pin after an edit to `@allow` or an import line looks like noise and invites a re-pin by reflex. The key in the help line is shell-quoted and ready to paste (*`blink audit pin` — Writing Pins* below).

```
warning[RawBypassesParam]: Raw() bypasses parameterization
 --> report.bl:5:31
  |
5 |     db.query(t"SELECT * FROM {Raw(table)}")
  |                               ^^^^^^^^^^ concatenated into the query text, not parameterized
  |
  = note: the pin of `report.fetch_table` in audit record `RPT-002` (audits.toml, package `report`) does not match
  = note: the pin covers the annotations of the item (not its `@trusted` tag), the imports it uses, its signature and its body; one of them changed
  = note: `RPT-002` claims: "table is checked against REPORT_TABLES in the same function before Raw()."
  = help: re-read the claim; if it still holds, run `blink audit pin RPT-002 report.fetch_table`
```

A pin with a hash prefix that this compiler does not write is stale in the same way. It is never an error:

```
  = note: the pin of `report.fetch_table` in audit record `RPT-002` was written with `ast0`; this compiler writes `ast1`
  = help: re-read the claim; if it still holds, run `blink audit pin RPT-002 report.fetch_table`
```

`blink audit --require-all` treats a lapsed suppression as unaudited, so CI fails on it. A pin that is not a string gets a different note, which names the type found (*Audit Record Faults — Layout, Values and Syntax* below).

**The schema is closed.** A key other than `claim` and `pins` in a record is an error, `AuditRecordUnknownKey`. It names the allowed keys and suggests the nearest one:

```
error[AuditRecordUnknownKey]: unknown key `claims` in audit record `DB-003`
 --> audits.toml:2:1
  |
2 | claims = "checked against sqlite3.h"
  | ^^^^^^ a record holds only `claim` and `pins`
  |
  = help: did you mean `claim`?
  = note: put ticket links and authorship in the `claim` text; version control records who wrote it
```

A record with this error suppresses nothing. This holds in every layout of the record (*Audit Record Faults — Layout, Values and Syntax* below).

**Who writes what.** The author writes `claim` by hand. `blink audit pin` writes pins only, and never a claim. It refuses when `audits.toml` has no record `K`, when its `claim` is empty, and in the other cases that *`blink audit pin` — Writing Pins* below lists. It prints the existing claim before it writes, so the author re-reads what the pin vouches for. It re-pins one record per run, and no autofix writes a claim. A re-pin is therefore always visible in review: the diff shows the item change and, beside it, a pin change under an unchanged claim. *`blink audit pin` — Writing Pins* below states what it does and refuses.

#### Audit Record Faults — Layout, Values and Syntax

The compiler checks the whole `audits.toml` of a package once, in source order, and reports every fault in it. It does this whether or not an annotation names the record that has the fault. The result does not depend on which `.bl` files are in the compile, or on the order the compiler loads them. The diagnostics of `audits.toml` print before the diagnostics of the `.bl` files of the package.

| Fault in `audits.toml` | Diagnostic | Span |
|------------------------|------------|------|
| The file is not valid TOML | `TomlSyntax` (E1024, §8.9.8 *TOML Syntax*) | The first syntax error |
| A table or a key is defined twice | `TomlSyntax` (E1024), in a file that has no other syntax error | The second definition |
| A key in a record other than `claim` and `pins` | `AuditRecordUnknownKey` (E0830) | The key |
| `claim` or `pins` has the wrong type | `AuditRecordBadValue` (E0852) | The value |
| A top-level key whose value is not a table | `AuditRecordBadValue` (E0852) | The key |

There is no separate code for a top-level key. A record with any fault in it suppresses nothing, and the annotation that names it gets no `AuditRecordNotFound` (E0829). That code means that no record `K` exists, or that its `claim` is empty.

**Three layouts of one record.** A record is a top-level key `K` whose value is a table. TOML has three ways to write one, and the reader takes all three. These records are the same data:

```toml
[A-1]
claim = "getpid has no side effects"
```

```toml
A-1 = { claim = "getpid has no side effects" }
```

```toml
A-1.claim = "getpid has no side effects"
```

The schema is closed in all three layouts. In the next file, `claimz` is not a key of a record, so the file has `AuditRecordUnknownKey` (E0830):

```toml
A-1.claimz = "getpid has no side effects"
```

```
error[AuditRecordUnknownKey]: unknown key `claimz` in audit record `A-1`
 --> audits.toml:1:5
  |
1 | A-1.claimz = "getpid has no side effects"
  |     ^^^^^^ a record holds only `claim` and `pins`
  |
  = help: did you mean `claim`?
```

**A top-level key that is not a table.** In the next file, line 1 is a key of the file itself, not a key of a record. A record is a table, so the compiler cannot read `claim = "x"` as a record:

```toml
claim = "x"

[A-1]
claim = "getpid has no side effects"
```

```
error[AuditRecordBadValue]: top-level key `claim` is a string, not an audit record
 --> audits.toml:1:1
  |
1 | claim = "x"
  | ^^^^^ an audit record is a table
  |
  = help: add a `[K]` header above this line, for example `[A-1]`
```

The message is the same for `pins = "x"` or any other name at the top. `[A-1]` is not changed by the fault in line 1.

**A value of the wrong type.** `claim` must be a string. `pins` must be a table. A wrong type is `AuditRecordBadValue` (E0852). The span is the value. The message names the key, the type it needs and the type found.

```toml
[A-3]
claim = 42
```

```
error[AuditRecordBadValue]: `claim` in audit record `A-3` must be a string, found an integer
 --> audits.toml:2:9
  |
2 | claim = 42
  |         ^^ not a string
  |
  = help: write the claim as text, for example `claim = "<why this holds>"`
```

A `pins` that is not a table gets the same code. The help is the one command that writes a new `pins` for the record (*`blink audit pin` — Writing Pins* below):

```toml
[A-2]
claim = "reads only"
pins = "x"
```

```
error[AuditRecordBadValue]: `pins` in audit record `A-2` must be a table, found a string
 --> audits.toml:3:8
  |
3 | pins = "x"
  |        ^^^ not a table
  |
  = help: run `blink audit pin A-2`
```

**A pin that the compiler cannot read.** A value inside a valid `pins` table that is not a string is not an error. It is a pin the compiler cannot read. Only the item with that pin loses its suppression. The gated diagnostic of that item fires again, with a note that names the TOML type found. The note never says "does not match", because the pin is damaged and the code is not changed. The other items of the record keep their suppression.

```toml
[A-1]
claim = "getpid has no side effects"
pins = { "m.f" = 3 }
```

```
warning[UnauditedFfi]: unaudited foreign function call
 --> src/m.bl:3:1
  |
  = note: the pin for `m.f` in audit record `A-1` is an integer, not a pin string (audits.toml:3:18, package `pkg`)
  = help: run `blink audit pin A-1 m.f`
```

*A stale or missing pin is not an error* above shows the note for a pin that is a string but does not match. The two notes read differently on purpose: one shows a code change, the other shows damage to the file. `blink audit --require-all` treats an unreadable pin as unaudited, so CI fails on it.

**A file that is not valid TOML.** `TomlSyntax` (E1024) is the one code for a syntax error in every TOML file that the toolchain reads: `blink.toml`, `audits.toml` and `blink.lock` (§8.9.8 *TOML Syntax*). A file that does not parse gives no records. The build fails. The `.bl` files are still checked in the same run, and the compiler reports only the first syntax error.

```toml
[A-1]
claim = "getpid has no side effects
```

```
error[TomlSyntax]: unclosed string in audits.toml
 --> audits.toml:2:9
  |
2 | claim = "getpid has no side effects
  |         ^ the string starts here and has no closing `"` on this line
```

A table or a key that the file defines twice is the same code. The compiler never merges two definitions. The span is the second definition, and a note names the first:

```toml
[A-1]
claim = "reads only"

[A-1]
claim = "writes"
```

```
error[TomlSyntax]: the table `A-1` is defined twice
 --> audits.toml:4:1
  |
4 | [A-1]
  | ^^^^^ second definition
  |
  = note: first defined at audits.toml:1:1
```

```toml
[A-1]
claim = "reads only"
claim = "writes"
```

```
error[TomlSyntax]: the key `claim` is defined twice in the table `A-1`
 --> audits.toml:3:1
  |
3 | claim = "writes"
  | ^^^^^ second definition
  |
  = note: first defined at audits.toml:2:1
```

The compiler reports duplicates only when the file has no other syntax error. When the file parses, it reports every duplicate table and every duplicate key, in source order. When the file does not parse, it reports the first syntax error and nothing else. In the next file, line 3 repeats the key `claim` and line 4 is an unclosed string, so the compiler reports line 4 only:

```toml
[A-1]
claim = "reads only"
claim = "writes"
pins = "x
```

**A record with a fault suppresses nothing.** A record with `AuditRecordBadValue` (E0852) or `AuditRecordUnknownKey` (E0830) suppresses no diagnostic, for any item. When the file does not parse, no record exists, so no record suppresses anything. The annotation gets no `AuditRecordNotFound`. The gated diagnostic of each item fires again, with one note that points at the fault:

```blink
// src/db.bl; the record A-2 of the example above has `pins = "x"`
@ffi("c", "getpid")
@trusted(audit: "A-2")
fn getpid() -> Int ! IO
```

```
error[AuditRecordBadValue]: `pins` in audit record `A-2` must be a table, found a string
 --> audits.toml:7:8
  |
7 | pins = "x"
  |        ^^^ not a table
  |
  = note: used by @trusted(audit: "A-2") at src/db.bl:3:1
  = help: run `blink audit pin A-2`

warning[UnauditedFfi]: unaudited foreign function call
 --> src/db.bl:4:1
  |
  = note: audit record `A-2` has an error (audits.toml:7:8); it suppresses nothing
```

The error of `audits.toml` prints first, then the warnings at the sites. When the file does not parse, the note at each site points at the syntax error in the same way. The note `used by` names each annotation that names the record. When the fault is a syntax error, it names every `@trusted(audit: K)` of the package. A fault in a record that no annotation names has no `used by` note. The terminal text may shorten the list of sites and count the rest (`and 4 more`), as it does for the candidates of an unknown import name (§10.5 *Import Errors*). `--json` lists every site.

#### Pins — What the Hash Covers

A pin is `ast1:` followed by a hash. The hash input is, in this order:

1. the prefix `ast1`;
2. the record name `K`;
3. the parse tree of the item: every annotation except the item's own `@trusted(audit: ...)` tag, then its signature, its effect row and its body;
4. each `import` line of the file that the item uses (*Names the item uses* below).

**Every annotation is in the hash, except the item's own `@trusted` tag.** A new annotation is in the hash from the day it exists. A pin is stale when a change could alter what the item binds, runs or reports.

```blink
@ffi("sqlite3", "sqlite3_open")      // in the hash: picks the C symbol
@trusted(audit: "DB-003")            // not in the hash: K goes in instead
@allow(UnusedParam)                  // in the hash
fn raw_open(f: Ptr[U8], db: Ptr[Ptr[Void]]) -> Int ! ()
```

- `"sqlite3_open"` to `"sqlite3_open_v2"` makes the pin stale. So does adding or editing `@allow`, `@requires` or any other annotation.
- `K` is in the input, so a pin string copied from record `K1` into record `K2` never matches. Take the `raw_open` above with the pin `ast1:3f9c0a4e1b7d` under `[DB-003.pins]`. Change the tag to `@trusted(audit: "DB-004")` and copy that string into `[DB-004.pins]`. The copy is stale: `DB-004` was not part of its input. `blink audit pin DB-004 db.sqlite.raw_open` writes the pin that matches.
- A function carries at most one `@trusted` tag (§11.1). A second tag is `DuplicateAnnotation`. A tag on another function is not part of this tree: adding `@trusted(audit: "DB-004")` to a second function leaves the pin of `raw_open` as it is.

An edit to `@allow` makes the pin stale, and the next compile shows the original diagnostic with a note (*Audit Records* above). That is the intended price. The `@allow` can silence a warning in the audited body that the claim relies on, and the reviewer must see that change. The note prints the claim and says that the pin covers the annotations, so the re-pin is a re-read.

**Annotation order.** The hash takes annotations in the row order of the §11.1 table. That is the order `blink fmt` writes (§11.1 *Canonical Ordering*). Annotations of one name keep their source order. An annotation that is not in the table comes after the table ones, sorted by name. So `blink fmt` never makes a pin stale.

```blink
// before blink fmt
@allow(UnusedParam)
@trusted(audit: "DB-003")
@ffi("sqlite3", "sqlite3_open")
fn raw_open(f: Ptr[U8], db: Ptr[Ptr[Void]]) -> Int ! ()

// after blink fmt: @ffi, @trusted, @allow. Both texts give the same pin.
```

A change to this order, for example a row of the §11.1 table that moves, changes the hash. That change bumps the prefix to `ast2`.

**What is out of the hash.** Comments and doc comments are out. So is formatting. The module name is out: it comes from the path of the file, and it changes the key (*Pin Keys* below), not the hash. After the file `src/db/sqlite.bl` moves to `src/db/sql.bl`, the key `db.sql.raw_open` has no pin, and the suppression lapses.

**The prefix.** `ast1` names the set of hashed parts and their serialization. Any change to either gives a new prefix, `ast2`. A pin with an old or unknown prefix is stale, with a note to re-pin. It is never an error.

**Names the item uses.** The hash takes in each `import` line of the file, as written, that binds a free name of the item. An `import` that the item does not use is out.

```blink
import db.{query}            // in: binds `query`
import fmt.{println}         // in: `println` would otherwise be the prelude's
import time                  // out: the fn never uses `time.`

@trusted(audit: "RPT-002")
@requires(table.len() > 0)
pub fn fetch_table(table: Str) -> Result[List[Row], DBError] ! DB.Read {
    println("fetch {table}")
    query(table)
}
```

- Replace `import db.{query}` with `import cache.{query}`: the pin is stale. The call `query(table)` now runs other code, and the text of the item did not change.
- Add `exec` to `import db.{query}`: the pin is stale, although `exec` is unused. The line is in the hash as written. Taking in too much only makes a pin stale.
- "Free names" covers the whole item: the signature, the body, and every expression inside an annotation (`@requires`, `@ensures`, the arguments of `@ffi`). It includes a name that might resolve to the prelude or to the same module. An import that binds `println` or `helper` is in the hash even if a local definition would shadow it.
- The lookup is syntactic. Blink has no glob imports. A qualifier `a.f` takes in the import whose last segment, or `as` alias, is `a`. A bare name `x` takes in the selective import of `x`, or the import with `as` alias `x`.
- The hash is a function of the parse tree alone. It needs no name resolution and no typecheck. `blink check`, the LSP and `blink audit pin` compute the same value, and a name error in an unrelated file does not stop a pin.
- If Blink adds glob imports, this rule must be revisited and the prefix bumped to `ast2`.

**What a pin does not cover.** A pin covers the item and the imports it uses, and nothing else: not the body of a function it calls or of a function that calls it, not the right-hand side of a type alias it names, not the layout of an `@ffi.struct` in its signature, not which impl a method call reaches by the type of its receiver, and not the module that an imported name is re-exported from. A guard in a **caller** is outside every pin: deleting it changes no pin, and the claim can become false with no warning. So is a callee that another file defines. Two modules show it:

```blink
// src/pg/conn.bl
import pg.util.{helper}

@trusted(audit: "PG-001")
pub fn run(sql: Str) -> Int ! DB {
    helper(sql)
}
```

```blink
// src/pg/util.bl
pub fn helper(sql: Str) -> Int ! DB {
    // an edit here leaves the pin of `pg.conn.run` fresh
    exec_unchecked(sql)
}
```

An edit of the body of `helper` leaves the pin of `pg.conn.run` fresh: the hash does not see the body of a function in another module. If `helper` moves to a third file, `conn.bl` must change the line `import pg.util.{helper}`, and the pin is stale, because that import line binds a name the item uses. Keep a guard inside the audited item, and keep that item small:

```blink
pub fn fetch_table(table: Str) -> Result[List[Row], DBError] ! DB.Read {
    if !REPORT_TABLES.contains(table) {
        return Err(DBError.PermissionDenied("unknown table {table}"))
    }
    db.query(t"SELECT * FROM {Raw(table)}")
}
```

Give `fetch_table` the annotation `@trusted(audit: "RPT-002")` and the record above. When someone later deletes the `contains` check, the pin no longer matches and `RawBypassesParam` fires again. If the guard were in the caller, the same deletion would leave the pin unchanged.

#### Pin Keys

A pin key names one item. `blink audit pin` writes it, and the compiler looks it up. Both build the key from the item with the rules below, so no one derives a key by hand.

| Item | Key form | Example |
|------|----------|---------|
| Free function | `<module>.<fn>` | `db.sqlite.raw_open` |
| Type-scoped function (§2.12.3) | `<module>.<Type>.<fn>` | `report.Thing.make` |
| Trait-impl method | `<module>.(<Trait> for <Type>).<method>` | `report.(Show for Thing).show` |
| Generic impl method | impl head as written, normalized as `blink fmt` writes it | `conv.(From[List[T]] for Box[T]).from` |
| `test` block | `<module>.test "<decoded name>"` | `report.test "fetch rejects unknown table"` |
| Item in a file with no module name | `"<package-relative path>".<item>` | `"tests/db_test.bl".raw_open` |
| `test` block in such a file | `"<package-relative path>".test "<decoded name>"` | `"tests/db_test.bl".test "opens: 12"` |

- `<module>` is the module name as `import` writes it. A function, a method and a `test` block can all carry a pin.
- Blink has no inherent methods. A method is a function in a trait impl, so its key holds the impl head.
- **Names in an impl head.** A name is bare when it is a prelude name, a builtin name, or declared in the module of the key. Any other name is qualified by the module path of the import that binds it, as written in that import. A module alias is never used. With `import x.y.{Show}` in the file, the key of `show` in `impl Show for Conn` of module `pg` is `pg.(x.y.Show for Conn).show`.
- **Names with escapes.** A `test` name and a file path use the decoded text. One escape set applies: `\"` for a quote, `\\` for a backslash, `\{` for a brace, and `\u{..}` (lowercase hex, no leading zeros) for a control character. Two names that decode to the same text are the same key, as they are the same name (E0851).

```blink
// src/report.bl, module `report`
test "says \"hi\"" {
    assert_eq(greet(), "hi")
}
```

The key of this test is `report.test "says \"hi\""`. In `audits.toml` it is `'report.test "says \"hi\""' = "ast1:..."`. A help line prints it shell-quoted: `blink audit pin RPT-002 'report.test "says \"hi\""'`. A key that holds only letters, digits and `. _ / -` is printed bare. Any other key is wrapped in single quotes, and each `'` in it is written as `'\''`. The `--json` output gives the raw key and no shell quoting.

**A file with no module name.** A file under `tests/`, `examples/` or `bench/`, and a loose file in the package, has no module name. Its items use the path of the file, relative to the package root and written as a Blink string literal, then `.` and the item:

```blink
// tests/db_test.bl (no module name)
@trusted(audit: "DB-003")
fn raw_open(f: Ptr[U8]) -> Int ! () { ... }

@trusted(audit: "DB-003")
test "opens: 12" { ... }
```

```toml
[DB-003.pins]
'"tests/db_test.bl".raw_open' = "ast1:5d02e9b7a410"
'"tests/db_test.bl".test "opens: 12"' = "ast1:77aa01bc9d10"
```

The command to pin the test alone is `blink audit pin DB-003 '"tests/db_test.bl".test "opens: 12"'`.

**No two items share a key.** A file key starts with `"`. A module key starts with a letter or `_`. So a file key never equals a module key. Within one scope, two items with one key are a duplicate (*`blink audit pin` — Writing Pins* below).

**A path that is not UTF-8.** A path that is not valid UTF-8 cannot be a Blink `Str`, so it has no key. `blink audit pin` refuses, names the file and says to rename the file:

```
error: cannot key items in `tests/caf\xe9_test.bl`: the path is not valid UTF-8
  = help: rename the file
```

This is the only file path that has no key.

#### `blink audit pin` — Writing Pins

`blink audit pin` writes the pins of one record in `audits.toml`. It never writes a claim, and it never changes another record.

```
blink audit pin K            # bulk: pin every item that carries K
blink audit pin K <key>      # pin one item
```

| Exit | Meaning |
|------|---------|
| 0 | It wrote the pins, or nothing needed a change. |
| 1 | It refused. It wrote nothing. |
| 2 | Usage error (for example, no `K`). |

A refusal always leaves the file as it was. When no pin changes, the command exits 0 and leaves the file and its modification time alone. `--json` prints one object: `record`, `claim`, `pinned`, `unchanged`, `dropped`, `kept` (lists of raw keys), and `error` on a refusal.

**Bulk pin.** `blink audit pin K` sets the pins of `K` to exactly the items that carry `@trusted(audit: K)` now. A key in `pins` that no scanned item carries is dropped, and the command prints it.

```
$ blink audit pin RPT-002
pinned   report.fetch_table
dropped  report.fetch_old      (no item carries RPT-002)
kept     "build/fix.bl".raw_open   (kept, not scanned)
```

The first line is new or changed, the second has no carrier any more, and the third is a key whose file the scan skipped (below). The command keeps that key and its pin.

**One item.** `blink audit pin K <key>` touches only that key. It notes each other key of `K` that no item carries (an orphan) and does not drop it:

```
$ blink audit pin RPT-002 report.fetch_table
pinned   report.fetch_table
note     report.fetch_old has no carrier: run `blink audit pin RPT-002` to drop it
```

A plain `blink audit` lists the orphan keys of every record too.

**What the scan reads.** Bulk pin reads every `.bl` file in the package tree. It stops at a nested `blink.toml` (that tree is another package with its own `audits.toml`), and it skips `build/` and every directory whose name starts with `.`. So `lib/std`, which has its own `blink.toml` and `audits.toml`, is pinned from inside `lib/std`, and the tool has no special case for it. An item in `build/`, for example a generated fixture, is pinned only by the explicit form with its file key: `blink audit pin K '"build/fix.bl".raw_open'`. Bulk pin keeps the pins of such an item and prints them as "kept, not scanned".

**A file that does not parse.** A scanned file that fails to parse makes bulk pin refuse. It exits 1, names the file and prints the first error. A name error or a type error in a file does not stop a pin, because the hash needs the parse tree only.

```
$ blink audit pin RPT-002
error: cannot scan `src/report/export.bl`: 12:5: expected `}` after block
  = help: fix the syntax error, then run `blink audit pin RPT-002` again
$ echo $?
1
```

**A key that names no item, and an item with another `K`.**

```
$ blink audit pin RPT-002 report.fetch_tabel
error: no item has the key `report.fetch_tabel`
  = help: did you mean `report.fetch_table`? run `blink audit pin RPT-002 report.fetch_table`
$ blink audit pin RPT-002 db.sqlite.raw_open
error: `db.sqlite.raw_open` does not carry `@trusted(audit: "RPT-002")`; it carries `DB-003`
  = help: run `blink audit pin DB-003 db.sqlite.raw_open`, or change the tag
```

Both refuse with exit 1 and write nothing. If the item carries no `@trusted` tag, the second message omits the "it carries" part.

**No item carries K.** A bulk pin of a record with no carrier refuses. It does not write an empty `pins` table.

```
$ blink audit pin RPT-009
error: no item carries `@trusted(audit: "RPT-009")` (scanned 41 files)
  = help: add the tag to the item, or delete the record `RPT-009` from audits.toml if no one needs it
```

The exit code is 1.

**A duplicate key.** Two items can have one key. For example, one file can define `fn connect` twice. A build reports that as E1016 (§2.12.1), but `blink audit pin` reads the parse tree and runs before any check, so the command meets both items. Pin refuses, exits 1 and lists both sites. It never picks one:

```blink
// src/pg/conn.bl
@trusted(audit: "PG-001")
fn connect() -> Int ! DB { 1 }

fn connect() -> Int ! DB { 2 }
```

```
$ blink audit pin PG-001
error: two items have the key `pg.conn.connect`
  --> src/pg/conn.bl:3:1
  --> src/pg/conn.bl:5:1
  = help: rename one of them
```

Two items in different files can also share a key, as `fn m` in module `a.B` and `fn B.m` in module `a` do. The rule is the same.

**A file with faults.** The command checks the file before it writes. It refuses, with exit 1 and no write, when `audits.toml` has a syntax error, when `K` has a bad or empty `claim`, or when `K` has `AuditRecordUnknownKey` (E0830). A fault in another record does not block it.

When it writes, it replaces the `pins` value of `K` in place, whatever that value is, and never adds a second `pins`. If `K` is a top-level inline table (`K = { claim = "..." }`), it writes `K` again as a `[K]` table with the same claim and a `[K.pins]` sub-table, because a `[K.pins]` header cannot extend an inline table. After the write, the file parses, every record other than `K` reads back as it was, and `K` reads back with the same claim and the new pins. This holds for every layout of `pins`: a `[K.pins]` table, an inline `pins = { ... }`, dotted keys such as `K.pins.x`, and a value that is not a table.

With the example file of *Audit Record Faults — Layout, Values and Syntax* above, `A-1` has a pin that the compiler cannot read, but `A-2` is the record to fix. The command succeeds:

```
$ blink audit pin A-2
claim    reads only
pinned   report.read_rows
$ echo $?
0
```

```toml
[A-1]
claim = "getpid has no side effects"
pins = { "m.f" = 3 }

[A-2]
claim = "reads only"

[A-2.pins]
'report.read_rows' = "ast1:5be20c7a91d4"
```

The command refuses when the fault is in `K` itself. In the next file, `claimz` is an unknown key of `A-3`:

```toml
[A-3]
claim = "reads only"
claimz = "typo"
```

```
$ blink audit pin A-3
error[AuditRecordUnknownKey]: unknown key `claimz` in audit record `A-3`
 --> audits.toml:3:1
  |
3 | claimz = "typo"
  | ^^^^^^ a record holds only `claim` and `pins`
  |
  = help: did you mean `claim`?
error: audits.toml was not changed
$ echo $?
1
```

The command also refuses on a syntax error in the file, because it cannot find the record to change. It names the syntax error (`TomlSyntax`, E1024) and exits 1.

**A pin copied to another record.** The tool never copies a pin from one record to another, and a pin written for `K1` never matches under `K2` (*Pins — What the Hash Covers* above). To move an item from `K1` to `K2`, change the tag and run `blink audit pin K2 <key>`; a later `blink audit pin K1` drops the old key, or the record `K1` goes if no item carries it any more.

#### Mandatory Safe Wrappers

FFI functions are **not callable from application code directly**. They must be wrapped in a safe Blink function that validates inputs, translates error codes, and presents a Blink-native API.

```blink
// The raw FFI binding — private, unsafe, audited
@ffi("sqlite3", "sqlite3_open")
@trusted(audit: "DB-003")
fn raw_sqlite3_open(filename: Ptr[U8], db: Ptr[Ptr[Void]]) -> Int ! FS.Read, FS.Write, FS.Delete

// The safe wrapper — this is what application code calls
pub fn open_database(path: Str) -> Result[Database, DbError] ! FS.Read, FS.Write, FS.Delete {
    with ffi.scope() as scope {
        let db_ptr = scope.alloc[Ptr[Void]]()   // a Ptr[Ptr[Void]] out-param cell
        let rc = raw_sqlite3_open(scope.cstr(path), db_ptr)
        match rc {
            0 => Ok(Database.from_ptr(scope.take(db_ptr.deref())))
            _ => Err(DbError.from_code(rc))
        }
    }
}
```

The compiler enforces this: any call to an `@ffi` function from outside the declaring module is a compile error. FFI functions are implicitly private — `pub` on an `@ffi` function is rejected.

```
error[E0801]: FFI function cannot be public
 --> db/sqlite.bl:3:1
  |
3 | pub fn sqlite3_open(...) -> Int
  | ^^^ FFI functions must be wrapped in safe Blink functions
  |
  = help: make the FFI function private and create a pub wrapper
```

#### Contract Ineligibility

FFI functions cannot carry `@requires` or `@ensures` annotations. The compiler cannot verify contracts against foreign code. The safe wrapper is where contracts belong:

```blink
@ffi("z", "compress")
@trusted(audit: "COMP-001")
fn raw_compress(dest: Ptr[U8], dest_len: Ptr[U64], src: Ptr[U8], src_len: U64) -> Int ! IO

@requires(data.len() > 0)
@ensures(result.is_ok() => result.unwrap().len() <= data.len())
pub fn compress(data: List[U8]) -> Result[List[U8], CompressError] ! IO {
    // safe wrapper with contracts
}
```

#### `blink audit` — FFI Inventory

The `blink audit` command lists every FFI call site in the project with its declared effects and audit status. It also lists the uses of `TlsVerify.Insecure` (next subsection), which this sample does not have:

```
$ blink audit

FFI Summary: 7 bindings across 3 modules

  db/sqlite.bl:
    sqlite3_open      effects: FS.Read, FS.Write, FS.Delete    audit: DB-003   OK
    sqlite3_exec      effects: FS.Read, FS.Write, FS.Delete,
                               Time.Read, Time.Sleep, Rand         audit: DB-004   OK
    sqlite3_close     effects: FS.Read, FS.Write, FS.Delete    audit: DB-005   OK

  crypto/sodium.bl:
    crypto_secretbox  effects: ()        audit: SEC-042  OK
    crypto_sign       effects: ()        audit: SEC-043  OK

  net/curl.bl:
    curl_easy_init    effects: Net       audit: NONE     WARNING
    curl_easy_perform effects: Net, IO   audit: NET-007  OK

Handlers whose clause row comes from assumed bindings:
  db.sqlite.Connection  Handler[DB ! (FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand)]  assumed via DB-003, DB-004, DB-005

Audit coverage: 6/7 (85.7%)
Unaudited: net/curl.bl:curl_easy_init

Raw Query Summary: 2 raw queries across 1 module

  db/legacy.bl:
    Raw()           line 42    UNAUDITED
  db/migration.bl:
    Raw()           line 8     audit: MIG-001  OK

Raw query audit coverage: 1/2 (50%)
```

This output is structured JSON when `--json` is passed. CI pipelines can enforce `blink audit --require-all` to block merges with unaudited FFI. Under `--require-all`, a `@trusted` function whose pin is stale or missing counts as unaudited (*Audit Records* above).

A plain `blink audit` also lists the orphan keys of each record: pin keys that no item carries now.

**Pointees that no step checks.** For each `@ffi` declaration, `blink audit` marks every `Ptr` parameter and every `Ptr` result whose pointee is `Void` or a scalar, at any depth, "pointee not checked against the header". The prototype test (§9.1, *The prototype test*) does not check these. A pointee that is an `@ffi.struct` or `@ffi.opaque` type has no mark. In the JSON form, each such parameter has `"pointee_checked": false`.

```
  net/sock.bl:
    c_connect   effects: ()   audit: NET-CONNECT   OK
      addr: Ptr[Void]   pointee not checked against the header
    c_time      effects: ()   audit: TIME-TIME     OK
      t: Ptr[Int]       pointee not checked against the header
```

`blink audit pin K [key]` writes the pins of record `K` in `audits.toml`. See *`blink audit pin` — Writing Pins* above for what it scans, writes and refuses.

#### `blink audit` — Uses of `TlsVerify.Insecure`

`blink audit` lists each place where source can make the value `TlsVerify.Insecure` (§4.4.6, *Verification*). A row does not say that a connection uses the value: which mode a connection gets can depend on data at run time, such as a connection string. The section is in every report that holds the FFI summary, also when the program has no `@ffi` function.

This is `src/main.bl` of an application. It imports `verify_for` from the dependency `acme/pg`:

```blink fragment
import acme.pg.{verify_for}
import std.net.{TlsOptions, TlsVerify}

type V = TlsVerify

const DEV_TLS = TlsOptions { verify: TlsVerify.Insecure }

fn is_open(v: TlsVerify) -> Bool {
    match v {
        TlsVerify.Insecure => true
        _ => v == V.Insecure
    }
}

fn tag_open[T](x: T) -> (T, TlsVerify) {
    (x, TlsVerify.Insecure)
}

fn stub_options() -> TlsOptions {
    TlsOptions { verify: TlsVerify.Insecure }
}

fn main() {
    let (n, a) = tag_open(1)
    let (s, b) = tag_open("one")
    io.println("{n} {s} {is_open(a)} {is_open(b)}")
    io.println("{is_open(DEV_TLS.verify)} {is_open(verify_for("verify-full"))}")
}

test "the local stub accepts any certificate" {
    let direct = TlsOptions { verify: TlsVerify.Insecure }
    assert(is_open(direct.verify))
    assert(is_open(stub_options().verify))
}
```

This is `src/pg.bl` of `acme/pg`:

```blink
import std.net.{TlsVerify}

pub fn verify_for(sslmode: Str) -> TlsVerify {
    match sslmode {
        "require" => TlsVerify.Insecure
        "verify-ca" => TlsVerify.ChainOnly
        _ => TlsVerify.Full
    }
}
```

`blink audit src/main.bl` prints this section after the others, and exits 0:

```
TlsVerify.Insecure: 5 uses (these can turn off the check of the server certificate)

  src/main.bl:6:38
  src/main.bl:11:19
  src/main.bl:16:9
  src/main.bl:20:26
  src/pg.bl:5:22      (dependency acme/pg)
```

**What is a row.** An expression that names the variant `Insecure` of `std.net.TlsVerify` is a row. The checked type decides, not the text. The table shows each case in `src/main.bl`:

| Line | Code | Row? |
|---|---|---|
| 6 | the value of a field in a `const` | yes. A `let`, an argument, a default and a return value are the same |
| 10 | the pattern `TlsVerify.Insecure =>` | no: a pattern reads a value and makes none |
| 11 | the operand of `==`, through the alias `V` | yes: it is an expression |
| 16 | an expression in a generic function that `main` calls with `Int` and with `Str` | yes, one row: a row is a place in source, not a call or an instance |
| 20 | an expression in a function that only a test calls | yes: the function is outside the `test` block |
| 27 | a read of `DEV_TLS` | no: the row is at line 6 |
| 31 | an expression in the body of a `test` block | no: only a test build holds it (§2.20) |

- The declaration of the variant is not a row. A variant `Insecure` of another enum is not a row.
- The same rule holds in a dependency and in `std`. The author of `src/main.bl` cannot edit `src/pg.bl:5`, but the row shows that the program holds a driver that can turn the check off.
- A file that the command names gets the same rule. `blink audit tests/test_tls.bl` lists the functions and the constants of that file, and not the bodies of its `test` blocks.

**`TlsVerify.from_int`.** `TlsVerify.from_int(2)` makes `Insecure` and does not name it (§3.4, *Tag Operations*). So each use of `TlsVerify.from_int` is a row, with any argument. The audit does not evaluate the argument: `from_int(0)`, which gives `Full`, is a row too. This is `src/codes.bl`:

```blink pending
import std.net.{TlsVerify}

fn verify_of(code: Int) -> TlsVerify {
    TlsVerify.from_int(code) ?? TlsVerify.Full
}

fn main() {
    io.println("{verify_of(0) == TlsVerify.Full}")
}
```

The text row names `from_int`, because line 4 does not hold the word `Insecure`:

```
TlsVerify.Insecure: 1 use (this can turn off the check of the server certificate)

  src/codes.bl:4:5    TlsVerify.from_int
```

**JSON.** `blink audit src/main.bl --json` adds the array `tls_insecure` and a count in `summary`. The other keys do not change (`...` stands for them):

```json
{...,
 "tls_insecure": [
  {"form": "variant", "file": "src/main.bl", "line": 6, "col": 38, "dependency": null},
  {"form": "variant", "file": "src/main.bl", "line": 11, "col": 19, "dependency": null},
  {"form": "variant", "file": "src/main.bl", "line": 16, "col": 9, "dependency": null},
  {"form": "variant", "file": "src/main.bl", "line": 20, "col": 26, "dependency": null},
  {"form": "variant", "file": "src/pg.bl", "line": 5, "col": 22, "dependency": "acme/pg"}],
 "summary": {..., "tls_insecure": 5}}
```

| Key | Value |
|---|---|
| `form` | `"variant"` for an expression that names the variant, `"from_int"` for a use of `TlsVerify.from_int`. The row of `src/codes.bl` is `{"form": "from_int", "file": "src/codes.bl", "line": 4, "col": 5, "dependency": null}` |
| `file` | the path from the root of the package that holds the file. For a file with no package, the path that the command gives: `blink audit a.bl` gives `a.bl` |
| `line`, `col` | the start of the expression, counted from 1. Two uses on one line are two rows |
| `dependency` | `null` for the root package and for a file with no package, the name of the package (§8.9.2) for a dependency, `"std"` for the standard library |
| `summary.tls_insecure` | the number of rows, with the rows of dependencies |

**Order.** Text and JSON have the same order: the root package, then the dependencies by name, then `std`. In each, the order is file, line, column. So two packages that both have `src/main.bl` do not mix their rows.

**No use.** Text prints no section. JSON prints `"tls_insecure": []` and the count `0`, so a script can tell "none" from "this version of the tool does not check".

**Text or JSON.** The text form always gives the number of uses. For each row it gives the file, the line, the column, the name of the dependency if there is one, and `from_int` if that is the form. Its words and layout can change between versions. A script reads the JSON.

**No approval and no gate.** A row has no audit id and no status word, and the section has no coverage ratio. `@trusted(audit: K)` on the function around a use does not change the row. `blink audit src/main.bl --require-all` also exits 0 when each `@ffi` function has its audit record. Exit code 0 does not say that the program has no use of `Insecure`. A project that wants no use in its own code tests the rows where `dependency` is `null`:

```sh
blink audit src/main.bl --json |
  jq -e '[.tls_insecure[] | select(.dependency == null)] | length == 0'
```

This exits 1 for `src/main.bl`, which has four such rows. A test of `summary.tls_insecure` also counts the rows of `acme/pg`, which the project cannot edit.

**A program with a type error.** The audit typechecks the program first, as in §9.1.4 (*Completeness*). For this program it prints the type error, prints no inventory and exits non-zero:

```blink
import std.net.{TlsOptions, TlsVerify}

fn main() {
    let o = TlsOptions { verify: TlsVerify.Insecur }   // error[NoSuchVariant]
    io.println("{o.timeout_ms}")
}
```

#### CPU Baseline and Accelerated Code

Blink has no CPU-specific surface. It has no CPU intrinsics, no inline assembly, no per-function target-feature annotation and no CPU-detection API. It has no CPU-feature effect or capability budget, no new escape hatch for a CPU instruction and no conditional compilation on the CPU. Code that needs a CPU-specific instruction is C in a native dependency (usually `type = "vendored"`, §9.1.2), bound with `@ffi` and `@trusted(audit: K)`. This is escape hatch 1. The closed list does not change.

**Baseline.** Each target triple has a CPU baseline: the default CPU of the C toolchain for that triple. `blink build` never passes a flag that raises the baseline (examples: `-march=native`, `-mcpu=native`, `-msha`). Generated code, `std.*` and vendored C are built for the baseline. A program built for a triple runs on every CPU that the baseline admits.

**Floating point.** `blink build` never passes a flag that changes an IEEE 754 result of a `Float` operation (examples: `-ffast-math`, `-ffp-contract=fast`).

**The `@trusted` claim.** The claim of an `@ffi` binding covers the CPU:

> On every CPU that the target triple's baseline admits, the foreign code runs only instructions that CPU has.

Foreign code that runs an instruction the CPU lacks breaks the claim: the process stops with SIGILL. This is the same breach as foreign code that writes out of bounds. The compiler does not check the claim. The audit record `K` states why it holds. The sentence clarifies escape hatch 1 and adds no entry to the list.

**`std.*` accelerated paths.** When a `std.*` function has a CPU-specific path, it also has a portable path, and the runtime picks the path at run time. Every path gives the same result bit for bit (including `Float`), the same effect row and the same panics. Only timing differs. A pure `std.*` function stays pure. A `std.*` call never runs an instruction that the running CPU lacks. A SIGILL from `std.*` is a bug in std or in the runtime, not a user error.

**Guidance: how to meet the claim.** This text and the example are guidance, not a rule. The usual way to meet the claim is that the C code checks the CPU at run time and keeps a portable path. C code that uses only baseline instructions needs no check. The binding's `! ()` row claims that the call is pure, so both paths must give the same result for the same input.

`blink.toml`:

```toml
[native-dependencies]
fastcrc = { type = "vendored", path = "vendor/fastcrc.c" }
```

`vendor/fastcrc.c`:

```c
#include <stdint.h>
#if defined(__x86_64__)
#include <nmmintrin.h>
#endif

static uint32_t crc32c_portable(const uint8_t *p, uint64_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (uint64_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0x82F63B78u & (0u - (c & 1u)));
        }
    }
    return ~c;
}

#if defined(__x86_64__)
__attribute__((target("sse4.2")))
static uint32_t crc32c_sse42(const uint8_t *p, uint64_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (uint64_t i = 0; i < n; i++) {
        c = _mm_crc32_u8(c, p[i]);
    }
    return ~c;
}
#endif

uint32_t fastcrc_crc32c(const uint8_t *p, uint64_t n) {
#if defined(__x86_64__)
    if (__builtin_cpu_supports("sse4.2")) {
        return crc32c_sse42(p, n);
    }
#endif
    return crc32c_portable(p, n);
}
```

`crc.bl`:

```blink
@ffi("fastcrc", "fastcrc_crc32c")
@trusted(audit: "CRC-001")
fn raw_crc32c(data: Ptr[U8], len: U64) -> U32 ! ()

@trusted(audit: "CRC-002")
pub fn crc32c(data: Bytes) -> U32 {
    // the closure inherits the region of the @trusted body
    data.with_ptr(fn(p) -> U32 { raw_crc32c(p, data.len().to_u64()) })
}
```

The C file works for every target: the preprocessor test keeps the x86-64 code out of other builds, and the build compiles the file for each cross target (§9.1.2, *Linking Strategy*). Record `CRC-001` states that the SSE4.2 path runs only after the run-time check and that both paths give equal results. Record `CRC-002` states that the length passed to C matches the buffer.

### 9.1.1 FFI Type Specification

This section formally defines the pointer types, operations, and lifetime semantics used by FFI bindings. These types exist **exclusively for C interop** — they are not general-purpose Blink types and are not available in the module prelude.

#### FFI import resolution and the real gates

The `ffi` namespace and the FFI pointer types are **compiler-known intrinsics**, not a distributable module. This has two consequences future readers must not re-derive a phantom gate from:

**Resolution.** `import blink.ffi` and `import blink.core` resolve as **recognized, inert, optional no-ops** — accepted, never required, and never `ModuleNotFound`. The `ffi` namespace works with **no import at all**, exactly like `io`/`net`/`time`. Selective forms such as `import blink.ffi.{Ptr, Void, alloc_ptr, null_ptr}` are satisfiable no-ops: the names they list are compiler-known regardless, so the import is a documentation marker (signalling "this file does FFI") and never a capability gate. An aliased form, `import blink.ffi.{Ptr as RawPtr}`, binds the alias to the compiler-known name; a module that declares its own `Ptr` uses it to reach the builtin (§10.6 *Shadowing Rules*). This follows the `blink.*` reservation in §10.7 (Standard Library Resolution).

**The two real gates.** The unsafe FFI surface is gated twice, and these are the *only* gates:

1. **`PtrOutsideFFI` (E0811)** — a `Ptr[T]` may appear only inside an **FFI region**: the body of an `@ffi`/`@trusted` function, or a `with ffi.scope() as _ { }` block (the canonical region list lives with *Pointer Operations*, E0811, below). This is a per-function capability gate on *where* pointer types are allowed, checked structurally regardless of imports.
2. **`#275` native-dependency manifest** — an `@ffi` declaration that names a library with no matching `[native-dependencies]` entry in `blink.toml` is a compile error. The runtime libraries `c` and `m` need no entry (§9.1.2).

There is **no import gate** on FFI. A per-file `import blink.ffi` requirement would be strictly weaker than `rg '@ffi'` and would make `import` a capability boundary it is nowhere else in the language. See [FFI import namespace resolution](../decisions/ffi-import-namespace-resolution.md).

#### The `Ptr[T]` Type

`Ptr[T]` is a compiler-known generic type representing a typed C pointer. It maps directly to `T*` in the generated C code.

```blink
import blink.ffi.{Ptr, Void, alloc_ptr, null_ptr}
```

This import is **optional** — a documentation marker, not a requirement. `Ptr[T]`, `Void`, and the pointer operations are compiler-known and available without it; the `ffi` namespace is a no-import intrinsic like `io`/`net`/`time`. See *FFI import resolution and the real gates* below.

**Nullability:** `Ptr[T]` is **non-null by convention, not by proof**. Nothing in the type system prevents a null value at type `Ptr[T]`: `null_ptr[T]()` constructs one, `scope.alloc` can fail, and any C function may return `NULL`. Inside the `@ffi`/`@trusted` region where a `Ptr[T]` may appear (E0811), non-nullness is an **audited premise** the author asserts — not a guarantee the compiler discharges. `.is_null()` re-validates that premise at runtime, and `.deref()`/`.write(v)` trust it (see *Pointer Operations*).

```blink
// A raw C pointer — may be null; the @trusted audit owns the invariant
fn raw_sqlite3_exec(db: Ptr[Void], sql: Ptr[U8]) -> Int

// A C function that can return NULL — test the result with .is_null()
@ffi("c", "getenv")
@trusted(audit: "ENV-001")
fn raw_getenv(name: Ptr[U8]) -> Ptr[U8] ! Env
```

`Ptr[T]?` (sugar for `Option[Ptr[T]]`) is **reserved** for a future *enforced* nullability model in which the compiler inserts a null-check at FFI return boundaries and forbids `.deref()` until the `Option` is eliminated. That model — and the boundary check — are **not yet implemented**; until they are, a possibly-null C return is spelled `Ptr[T]` and validated with `.is_null()`. When `Ptr[T]?` lands it must be revisited together with `.to_str()`, whose `Option[Str]` result is earned only because `Ptr[U8]` admits null today.

**Nesting:** `Ptr[Ptr[T]]` is allowed and maps to `T**`. This is required for C out-parameters (e.g., `sqlite3_open`'s `sqlite3**` parameter): allocate the cell with `scope.alloc[Ptr[T]]()`, pass it directly to C, then read it back with `.deref()` (which yields `Ptr[T]`).

**The `Void` type:** `Void` is the FFI-only marker for C's incomplete `void` pointee type. It is **well-formed only as the argument of `Ptr[_]`** — `Ptr[Void]` is `void*`. `Void` has no value representation (see *`.deref()` / `.write()` on `Ptr[Void]`* below): it is not a value type, and it may not appear as a standalone type, a function parameter or return type, a field type, or a type argument of a generic fn or type. The only exceptions are `Ptr[Void]` and the built-in operations marked "yes" in the *`T` may be `Void`* column of the operation tables (*Pointer Operations*, *`FfiScope` operations*). Every other use is a compile error (**E0828**) whose fix points at the unit type — the type that carries "no meaningful value" for a Blink value, parameter, or return is `()` (the unit type, §3.8), never `Void`.

**A type parameter cannot be `Void`.** This holds for the type parameters of a fn and of a type, and for `Void` that the program writes or that the compiler infers. The error is E0828 at the place that sets `T := Void`: the written `Void`, or the argument it was inferred from. The signature of the generic decides, and its body is never read. So a body that only tests the pointer is rejected the same as a body that reads through it. A generic body never has `T := Void`, so E0825 fires only on a written `Ptr[Void]`:

```blink
type Box[T] {
    p: Ptr[T]
}

@trusted(audit: "RAW-1")
fn r[T](p: Ptr[T]) -> T { p.deref() }                  // ok: `T` is never `Void`

@trusted(audit: "RAW-1")
fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }   // ok: `T` is never `Void`

@trusted(audit: "RAW-1")
fn is_null_void(p: Ptr[Void]) -> Bool { p.is_null() }  // ok: not generic

@trusted(audit: "RAW-1")
fn use_it(vp: Ptr[Void]) {
    r[Void](vp)                         // E0828 at `Void`
    r(vp)                               // E0828 at `vp`: `T := Void` is inferred from `vp`
    is_null_any(vp)                     // E0828 at `vp`: the body of `is_null_any` is not read
    vp.is_null()                        // ok: the method on `Ptr[Void]`
    is_null_void(vp)                    // ok
    let b: Box[Void] = Box { p: vp }    // E0828 at `Void`: a type's parameter follows the same rule
    let n = null_ptr[Void]()            // ok: a built-in that accepts `Void`
}
```

For a generic helper, the fix is the method on the pointer or a second fn written for `Ptr[Void]`. For a generic type such as `Box[T]`, the fix is a type with a `Ptr[Void]` field and no type parameter. The message never says "outside `Ptr`" when `T` sits under `Ptr`. It names the argument that set `T := Void` and gives the fix (*Diagnostic Integration*, below).

Only built-in operations accept `Void` as a type argument. Each operation table below has a *`T` may be `Void`* column, and the column is the full list. An operation is "yes" only when it needs no size and no value of `T`: `null_ptr[T]()` makes a `NULL`, and `scope.take(ptr)` moves the pointer off the cleanup list. An operation that needs the size of `T` (`alloc_ptr`, `scope.alloc`, `scope.alloc_n`) gives E0828 for `Void`, not E0825: it reads and stores nothing. The list is closed. A new "yes" is a change to this spec.

`()` and `Void` are two different kinds of thing, and the confinement of `Void` to `Ptr[Void]` is its definition, not a restriction bolted onto a general type. `()` is an *inhabited* value type: one value, a representation, usable as a return, a field, or a generic argument (`Result[(), E]`, `Map[Str, ()]`). `Void` mirrors C's incomplete `void` — no value representation, existing only as the thing a `void*` points at. This is exactly why `Ptr[Void].deref()` / `.write()` are rejected (E0825, below): there is no value of type `Void` to read or write.

**Valid type parameters:** `Ptr[T]` accepts only FFI-compatible types: `Void`, `U8`, `U16`, `U32`, `U64`, `I8`, `I16`, `I32`, `Int` (maps to `int64_t`), `Float` (maps to `double`), and `Ptr[T]` itself (for pointer-to-pointer). Any other type (e.g., `Ptr[Str]`, `Ptr[List[T]]`) is a compile error.

```
error[E0810]: invalid Ptr type parameter
 --> db/sqlite.bl:5:20
  |
5 | fn bad(data: Ptr[Str]) -> Int
  |                  ^^^ `Str` is not FFI-compatible and cannot be pointed to
  |
  = help: use `Ptr[U8]` for C strings, convert with `.as_cstr()`
```

#### A `Ptr` at an `@ffi` Call

A `Ptr[T]` is `T*` in the C that the compiler writes (*The `Ptr[T]` Type*, above), but C sees the pointee type only for a pointee that names a C type. These rules hold at the C call of an `@ffi` function.

**The coercion.** At an argument of a call to an `@ffi` function, and only there, a `Ptr[T]` passes to a parameter of type `Ptr[Void]`. It is one level deep: the argument's type is `Ptr[T]` for any `T`, and the parameter's type is `Ptr[Void]`. A `Ptr[Ptr[T]]` passes to `Ptr[Void]` (`T` is `Ptr[T]`), and it does not pass to `Ptr[Ptr[Void]]`. The coercion is not a subtype. `Ptr[SockIn]` is not `Ptr[Void]`: every other position keeps the types apart, and a `let`, a field, a return and a call of a fn that is not `@ffi` refuse the pass with `TypeError` (E0300). The scope check of E0601 (§9.1.1, *Scope tags*) reads the type that the argument has, `Ptr[SockIn]`, and not the type of the parameter.

```blink
@ffi("connect", header: "sys/socket.h")
@trusted(audit: "NET-CONNECT")
fn c_connect(fd: I32, addr: Ptr[Void], len: U32) -> I32 ! () {}

fn main() {
    with ffi.scope() as scope {
        let a4: Ptr[SockIn] = scope.alloc[SockIn]()
        io.println("{c_connect(-1, a4, 16)}")       // OK: an `@ffi` call argument
        let v: Ptr[Void] = a4                       // ERROR E0300: expected `Ptr[Void]`, found `Ptr[SockIn]`
    }
}
```

**What C sees.** The C call keeps the pointee type of a pointee that names a C type by its name: an `@ffi.struct` or an `@ffi.opaque` type. The C type is the `name:` of the declaration. `name:` spells the C type exactly as the header of the target spells it, and the compiler writes it as it is written. Every other pointee becomes `void *` at every depth: `Void`, each scalar (`Int`, `Float`, `U8`, `I32` and the rest), and a `Ptr` to any of these. C converts a `void *` to any object pointer type with no diagnostic. A `Ptr` result is first bound by plain conversion to its C type with `const` added one level down (`T *` is held as `const T *`, and `T **` as `T *const *`), so C checks the type that the header returns, and no cast comes before that check. Only after it does the result lose the `const` and become the `Ptr` of the signature.

| Blink parameter | C type at the call | Checked against the header |
|-----------------|--------------------|----------------------------|
| `Ptr[SockIn]` (`@ffi.struct`, `name: "sockaddr_in"`) | `struct sockaddr_in *` | yes: E0861 when the header differs |
| `Ptr[Sqlite3]` (`@ffi.opaque`, `name: "sqlite3"`) | `sqlite3 *` | yes |
| `Ptr[Ptr[Sqlite3]]` | `sqlite3 **` | yes |
| `Ptr[Void]` | `void *` | no |
| `Ptr[Int]`, `Ptr[U8]`, `Ptr[F32]` | `void *` | no |
| `Ptr[Ptr[U8]]`, `Ptr[Ptr[Void]]` | `void *` | no |

A scalar pointee is not checked against the header because its C spelling depends on the target: `Int` is `int64_t`, which is `long` on one target and `long long` on another. A pointee that is checked has one spelling on every target, so the verdict is the same on every target. One caution about the spelling: a C name can differ by target. `FILE` is `struct _IO_FILE` with glibc and `struct __sFILE` on macOS. Write `name: "FILE"`, which every target has, and not the tag of one target.

```blink
@ffi("time", header: "time.h")
@trusted(audit: "TIME-TIME")
fn c_time(t: Ptr[Int]) -> Int ! ()                  // builds on every target: the pointee is a scalar

@ffi("strtol", header: "stdlib.h")
@trusted(audit: "STDLIB-STRTOL")
fn c_strtol(s: Ptr[U8], end: Ptr[Ptr[U8]], base: I32) -> Int ! ()   // `end` is `char **`: builds
```

A scalar or `Void` pointee is the claim of the author. A wrong one builds and can corrupt memory at run time: `Ptr[I32]` for a `time_t *` writes eight bytes into a cell of four. Nothing checks it, and `blink audit` says so (§9.1, *`blink audit` — FFI Inventory*).

#### Pointer Operations

All pointer operations are methods on `Ptr[T]` and compiler-known functions in the `ffi` namespace. They are available **without any import** — `ffi` is a no-import intrinsic namespace like `io`/`net`/`time`, and `import blink.ffi[.{...}]` is an **optional documentation marker**, never a requirement. The capability gate is on *where* a `Ptr[T]` may appear — inside an **FFI region** (`PtrOutsideFFI`, E0811) — not on any import (see *FFI import resolution and the real gates* above).

**FFI regions.** A `Ptr[T]` — and every pointer operation in the table below — may appear only inside one of three lexical regions. This is the single, canonical statement of where E0811 permits a pointer; other sections point here rather than restate it:

1. the body of an `@ffi` function;
2. the body of an `@trusted` function;
3. a `with ffi.scope() as _ { }` block (§9.1.1, *`ffi.scope`* — the block that owns the pointer's lifetime).

The region is a **purely syntactic**, per-function structural property, decided without type resolution. A term that closes over its lexical environment inherits the region; an item does not:

- A closure literal written inside a region **inherits** it — the pointer operations stay legal in the closure body.
- A `fn` clause in a `handler E { }` expression written inside a region **inherits** it, the same as a closure literal. A handler clause is a member of an expression value that captures its environment the same way a closure does (§4.7, *Basic handler syntax*), not an item: you cannot call, import or refer to it by name.
- A **named** nested `fn` item does **not** inherit the enclosing region: it is its own function and needs its own `@ffi`/`@trusted` annotation or its own `ffi.scope` block. Blink does not parse named nested `fn` items today; this rule fixes their region behavior in advance, and it does not apply to handler clauses.
- A closure passed to `Bytes.with_ptr` or `Bytes.with_mut_ptr` (§9.1.3) is an ordinary closure literal. It is **not** a region of its own: it inherits the region it is written in, or it has none. Its parameter is a `Ptr[U8]`, so outside a region that parameter is an E0811 site, whether it is named or `_`. So a `with_ptr` or `with_mut_ptr` call is legal only inside a region.

```blink fragment
@trusted(audit: "LIBC-WRITE")
pub fn write_bytes(fd: Int, data: Bytes) -> Result[Int, Errno] ! IO.Print, IO.Log, IO.Eprint, FS.Write, Net.Connect, Net.Listen, State {
    // the closure inherits the region of the @trusted body
    let rc = data.with_ptr(fn(p) -> I64 { c_write(fd.to_i32(), p, data.len().to_u64()) })
    if rc < 0 {
        return Err(Errno { code: -rc })   // c_write returns the count or -errno
    }
    Ok(rc)
}

fn peek(b: Bytes) -> U8 {
    b.with_ptr(fn(p) -> U8 { p.deref() })  // E0811: `p` is a Ptr[U8] outside every region
}
```

**E0811 covers bodies, not only signatures.** E0811 rejects a `Ptr[T]` (or an `@ffi.struct` that holds a `Ptr` field) at every site outside a region: a parameter or return type, a `let` annotation, and every expression in a function body whose checked type is a `Ptr[T]`. Whether a site is in a region is syntactic; whether an expression is a `Ptr` comes from its checked type. So a `p.deref()` in an ordinary function, outside every region, does not compile.

**One report per pointer source.** E0811 reports once, at the outermost expression whose type holds a `Ptr`. A type holds a `Ptr` when it is a `Ptr[T]`, an `@ffi.struct` that holds a `Ptr` field, or a function type with a parameter or return type that holds one. *Outermost* is by the syntax tree, not by source order: when two such expressions nest, the enclosing one reports and the one inside it does not. A site that gets its pointer from a site already reported (a parameter, a `let` binding, or an enclosing expression) is not reported again. A pointer from a separate source, such as another `alloc_ptr`, `null_ptr` or `@ffi` call, is a separate site and reports on its own, so one report never hides an unrelated one. For `b.with_ptr(fn(p) { ... })` outside a region, that expression is the closure literal, because its type `fn(Ptr[U8]) -> R` holds a `Ptr`. E0811 reports once, on the closure literal, with a label that names the parameter, whether it is named or `_`. The uses of `p` in the body are not reported again.

**E0811 help lines.** The help for an E0811 report lists the fixes that need no pointer before the `@trusted` fix. For a `with_ptr` or `with_mut_ptr` closure parameter, those fixes are a curated `std.libc.*_bytes` wrapper (§9.1.3.3) and `b.get(i)`. The help offers `b.get(i)` only when a syntactic test is certain that the closure body uses `p` only as the receiver of `.deref()` or `.offset(i)` and never passes `p` as an argument to a call; when the test is not certain, the line is left out. The help never suggests `with ffi.scope()`: a scope block costs an allocation at run time and gives a pin nothing. Neither help line is machine-applicable. No tool writes a claim for the author (§9.1, *Audit Records*). This section fixes the order and these limits, not the words:

```
error[E0811]: Ptr[T] used outside FFI context
 --> app/main.bl:2:16
  |
2 |     b.with_ptr(fn(p) -> U8 { p.deref() })
  |                ^^^^^^^^^^^^^^^^^^^^^^^^^ closure takes a `Ptr[U8]`
  |                   - parameter `p` is a `Ptr[U8]`
  |
  = note: a `with_ptr` closure is not an FFI region; it inherits the region it is written in
  = help: to read a byte, use `b.get(i)`; no pointer is needed
  = help: to bind C yourself, put this call in an `@trusted(audit: "AUDIT-ID")` function
          and add a record `AUDIT-ID` in audits.toml
```

A pointer that *escapes* its region dynamically — returned, stored past it, captured by an escaping closure, passed to an effect handler, or passed beside a pointer-holding argument — is not E0811's concern; that is the scope-escape diagnostic E0601 (§9.1.1, *Scope tags*).

An `@ffi.struct` type with a `Ptr` field, directly or through a nested `@ffi.struct` field, is subject to E0811 exactly as `Ptr[T]` is (§9.1.3).

This is the **canonical** `Ptr[T]` operations table. §9.1.3 extends it with `@ffi.struct` field projection (`p.field.read()` / `p.field.write(v)`) and array regions (`scope.alloc_n`); no other section redefines these operations.

| Operation | Signature | C Mapping | `T` may be `Void` | Description |
|-----------|-----------|-----------|-------------------|-------------|
| `alloc_ptr[T]()` | `fn alloc_ptr[T]() -> Ptr[T]` | zeroed memory of `sizeof(T)` bytes | no: E0828, needs `sizeof(T)` | Allocate zero-initialized memory for one `T` (freed at an unspecified later time; prefer `scope.alloc`) |
| `null_ptr[T]()` | `fn null_ptr[T]() -> Ptr[T]` | `NULL` | yes | Construct a null pointer of type `Ptr[T]` — the only way to spell `NULL` in Blink |
| `.deref()` | `fn deref(self) -> T` | `*ptr` | no: E0825 | Read the value behind the pointer. **No null check** — the pointee is an audited premise (see *Nullability*). Rejected on `Ptr[Void]` (E0825) |
| `.write(value)` | `fn write(self, value: T)` | `*ptr = value` | no: E0825 | Write a value through the pointer. Takes plain `self`: a write through a pointer is an effect, not a `mut` mutation (§3.6 *Mutable Parameters*). Rejected on `Ptr[Void]` (E0825) |
| `.is_null()` | `fn is_null(self) -> Bool` | `ptr == NULL` | yes | Test whether the pointer is null. Defined as shorthand for `p == null_ptr()` |
| `.addr()` | `fn addr(self) -> Int` | `(intptr_t)ptr` | yes | The pointer's numeric address as an `Int`. **NOT** `&ptr` — an observation, not an out-parameter |
| `.offset(i)` | `fn offset(self, i: Int) -> Ptr[T]` | `ptr + i` | no: E0838, needs `sizeof(T)` | Pointer to element `i` of an `alloc_n` region (§9.1.3). Rejected on a singleton `alloc[T]()`/`alloc_ptr[T]()` result (E0813) |
| `.as_cstr()` | `fn as_cstr(self: Str) -> Ptr[U8]` | `strdup(s)` | n/a | Convert a Blink `Str` to a null-terminated C string copy (method on `Str`) |
| `.to_str()` | `fn to_str(self: Ptr[U8]) -> Option[Str]` | null-check + copy | n/a | Convert a null-terminated C string to a Blink `Str`. `None` if the pointer is null |

`Ptr[T]` also supports `==` / `!=`, also on `Ptr[Void]`; equality against `null_ptr()` is the primitive that `.is_null()` desugars to.

In the *`T` may be `Void`* column, "yes" means the operation needs no size and no value of `T`. For a method, `T` is the pointee of the receiver.

**`.deref()` semantics — bare `T`, `Option` is not returned.** `deref` reads the pointee and returns it **unwrapped**. It performs no null check: dereferencing a null or dangling pointer is undefined behaviour, accounted for by the `@ffi`/`@trusted` audit gate (E0811), not by the type. The reason `Option` is *not* returned follows the **"Option must be earned"** principle: an operation returns `Option[T]` only when a failure is observable as a value the operation itself produces (as `.to_str()` observes a null terminator). A load's null-partiality is not recoverable as a value, so no `Option` can honestly model it — wrapping it would advertise a check `deref` does not perform. When you need the null test, spell it: `if p.is_null() { ... }` before the read.

**`.deref()` / `.write()` on `Ptr[Void]` — rejected (E0825).** `Void` has no value representation, so there is no bare `T` for `deref` to return and no value for `write` to store (`*(void*)p` is a C constraint violation). Both ops are rejected at compile time; see *Diagnostic Integration*. `.offset(i)` is also rejected, with E0838: `Void` has no size, so there is no stride. Every other operation — `.addr()`, `==`, `.is_null()`, `null_ptr[Void]()`, `scope.take(ptr)`, and passing the pointer to C — is unaffected, so `Ptr[Void]` remains fully usable as an opaque handle.

**`.addr()` semantics — numeric address, not address-of.** `addr` returns the pointer's address as a plain `Int`, mapping to `(intptr_t)ptr` — an *observation* of the pointer's value. It is **not** `&ptr`: there is no `Ptr.from_int(Int)` and none is provided, so the integer is not a capability to reconstruct the pointer. For a C **out-parameter** (`T**`), do not take the address of a local — allocate the cell as a pointer-to-pointer and pass it directly:

```blink
with ffi.scope() as scope {
    let cell = scope.alloc[Ptr[Void]]()   // a Ptr[Ptr[Void]] cell
    let rc = raw_sqlite3_open(cstr, cell)  // pass the cell, not cell.addr()
    let db = cell.deref()                  // read the T** back out — a Ptr[Void]
}
```

**`null_ptr[T]()` semantics.** Constructs a null `Ptr[T]`. It is the sole way to spell `NULL` in Blink surface — required to pass `NULL` *into* C and to compare against a possibly-null C return (`p == null_ptr()`, or equivalently `p.is_null()`).

**`.write()` restriction:** Only FFI-compatible values (integers, floats, other pointers) can be written.

**`.as_cstr()` semantics:** Creates a null-terminated copy of the Blink string's bytes. Free the copy with `ffi.scope()` or manual cleanup. This is a method on `Str`, not on `Ptr[T]`.

**`.to_str()` semantics:** Reads bytes from a `Ptr[U8]` until a null terminator, and creates a Blink `Str`. Returns `None` if the pointer is null — an `Option` earned by the walk to the terminator, which observes nullness as a value.

#### Example: Complete FFI Wrapper

```blink
import blink.ffi.{Ptr, Void, alloc_ptr}

@ffi("sqlite3", "sqlite3_open")
@trusted(audit: "DB-003")
fn raw_sqlite3_open(filename: Ptr[U8], db: Ptr[Ptr[Void]]) -> Int ! FS.Read, FS.Write, FS.Delete

@ffi("sqlite3", "sqlite3_close")
@trusted(audit: "DB-004")
fn raw_sqlite3_close(db: Ptr[Void]) -> Int ! FS.Read, FS.Write, FS.Delete

pub fn open_database(path: Str) -> Result[Database, DbError] ! FS.Read, FS.Write, FS.Delete {
    with ffi.scope() as scope {
        let db_ptr = scope.alloc[Ptr[Void]]()   // a Ptr[Ptr[Void]] out-param cell
        let cstr = scope.cstr(path)
        let rc = raw_sqlite3_open(cstr, db_ptr)  // pass the cell directly
        match rc {
            0 => {
                let raw_db = db_ptr.deref()      // Ptr[Void] — bare, no Option
                Ok(Database.from_ptr(scope.take(raw_db)))
            }
            _ => Err(DbError.from_code(rc))
        }
    }
}
```

#### Lifetime and Cleanup: `ffi.scope()`

Pointer memory is managed through **scoped allocation** using `ffi.scope()`, which integrates with Blink's existing `Closeable` trait and `with...as` syntax (§5.5).

```blink
import blink.ffi

with ffi.scope() as scope {
    let ptr = scope.alloc[U8]()       // allocated within scope
    let cstr = scope.cstr("hello")    // C string copy within scope
    raw_process(ptr, cstr)
}
// scope.close() runs here: frees ptr, cstr, and all scope allocations
```

**`FfiScope` operations** — the receiver in every row is the `FfiScope` value `ffi.scope()` returns (see *The `FfiScope` type*, below):

| Operation | Signature | `T` may be `Void` | Description |
|-----------|-----------|-------------------|-------------|
| `scope.alloc[T]()` | `fn alloc[T](self) -> Ptr[T]` | no: E0828, needs `sizeof(T)` | Allocate zero-initialized memory, tracked by scope |
| `scope.alloc_n[T](n)` | `fn alloc_n[T](self, n: Int) -> Ptr[T]` | no: E0828, needs `sizeof(T)` | Allocate zero-initialized memory for `n` values, tracked by scope |
| `scope.cstr(s)` | `fn cstr(self, s: Str) -> Ptr[U8]` | n/a | Create scoped null-terminated C string copy |
| `scope.take(ptr)` | `fn take[T](self, ptr: Ptr[T]) -> Ptr[T]` | yes | Transfer pointer ownership out of scope (not freed at scope exit) |

**Scope rules:**
- All allocations made through a scope are freed when the `with` block exits (normal return, `?` early return, or any other exit path).
- `scope.take(ptr)` removes a pointer from the scope's cleanup list. The caller assumes responsibility for the pointer's lifetime — typically by wrapping it in a safe Blink type whose `Closeable.close()` calls the appropriate C cleanup function.
- Scope-allocated pointers that escape the scope without `.take()` trigger a compile error (reusing E0601 from `Closeable` diagnostics). The compiler finds these by inferring a scope tag for each pointer; see *Scope tags*, below.

**The `FfiScope` type.** `ffi.scope()` returns a value of type `FfiScope`. `FfiScope` is **scope-bound**: a value of this type may occur only as the resource of a `with ... as` block, **and nowhere else**. It may not be bound by a `let`, passed as an argument, returned, stored in a field, or written as a type argument.

Only a call to `ffi.scope()` may be the resource of such a block. The binder of that block (`s` in `with ffi.scope() as s`) holds the scope, and it has two limits:

- The binder may be the receiver of `alloc`, `alloc_n`, `cstr` and `take`, and no other use is allowed. That includes a use inside a closure literal that the block holds.
- The binder may not be the resource of another `with`. `with s as t` and `with (s) as t` are E0819 at `s`. One scope has one `with` block and one free; a second block on the same scope would free it twice. To get a second scope, open a new one: `with ffi.scope() as t`. Nested `with ffi.scope()` blocks are legal. Each has its own binder and its own tag.

```blink
import blink.ffi

fn read_name() ! IO {
    with ffi.scope() as scope {          // OK -- the only position an `FfiScope` may occupy
        let buf = scope.alloc[U8]()
        raw_gethostname(buf, 256)
    }
}

// intentional-error example
fn leaks() ! IO {
    let arena = ffi.scope()              // error[FfiScopeNotWithResource]: an `FfiScope` may occur
                                         //   only as a `with ... as` resource
                                         // help: bind it as a `with` resource:
                                         //   `with ffi.scope() as arena { ... }`
                                         // help: for one plain allocation with late cleanup, use
                                         //   `alloc_ptr[T]()` instead of a scope
    let buf = arena.alloc[U8]()
}
```

Each use of the binder that is not a receiver is E0819 at that use. Each case has its own example:

```blink
import blink.ffi

fn first(xs: List[Str]) ! IO {
    with ffi.scope() as s {
        let p = s.alloc[U8]()                   // OK -- `s` is the receiver of `alloc`
        let q = s.alloc_n[U8](16)               // OK
        let c = s.cstr("a")                     // OK
        let t = s.take(p)                       // OK
        let all = xs.map(fn(x) { s.cstr(x) })   // OK -- the closure uses `s` as a receiver
        with ffi.scope() as inner {             // OK -- a new scope with its own binder
            let r = inner.alloc[U8]()
        }
    }
}

// intentional-error example
fn second(xs: List[Str]) ! IO {
    with ffi.scope() as s {
        with s as t { }               // error[FfiScopeNotWithResource] (E0819) at `s`:
                                      //   `s` already belongs to the `with ffi.scope() as s` above
                                      // help: open a new scope with `with ffi.scope() as t`
        with (s) as u { }             // error[E0819] at `s`: same message and help
        let a = s                     // error[E0819] at `s`: a scope binder may be used only
                                      //   as the receiver of `alloc`, `alloc_n`, `cstr` or `take`
        keep(s)                       // error[E0819] at `s`
        id(s)                         // error[E0819] at `s`
    }
}

// intentional-error example
fn third() ! IO {
    with ffi.scope() as s {
        s                             // error[E0819] at `s`: the block would yield its own scope
    }
}
```

The rule is stated over the **type**, not over the `ffi.scope()` call, because the hazard belongs to the value. A scope owns memory whose extent must be lexical, and every position the rule excludes is a position from which that memory outlives the block that frees it — however the value arrived there. A rule stated over the call site would test how the call is *written*, so any binding or indirection walks past it while the hazard is unchanged, and it would need a fresh clause for every future function that produces a scope.

**Why this is an error where the `Closeable`-without-scope rule is a warning.** A `Closeable` value used outside `with ... as` is still reclaimed; that warning reports a resource released late and non-deterministically. An `FfiScope` used outside `with ... as` releases **nothing** — every allocation made through it leaks for the life of the process. The two rules differ in severity because they differ in outcome, not in strictness. (See §5.5, *`Closeable` values and `with ... as`*, named here rather than cited by code number.)

**Message conditions** (normative, per §3.1 *Diagnostic Discipline*):
- The shown repair carries the **author's own binder**, not a hardcoded `scope`.
- Each E0819 site has its own help. A `let` or a plain `ffi.scope()` call gets the `with ... as` rewrite. A binder used as a `with` resource names the `with` that already owns it (its line) and says "open a new scope with `with ffi.scope() as t`", where `t` is the author's name. Any other use of a binder says that the binder may be the receiver of `alloc`, `alloc_n`, `cstr` and `take` only, and that the pointer, not the scope, is what to pass on. The `let` rewrite help is never given for a binder.
- The `let` → `with ... as` rewrite is **not** machine-applicable, and must not be offered as one: no fixer can decide where the block should end.
- A second `help:` names `alloc_ptr[T]()`, so a writer who wanted one plain allocation is not taught to wrap a `with` block around the rest of the function.
- Where `.take()` is named in a repair it is explained in the same breath — it removes a pointer from the scope's cleanup list and transfers that pointer's lifetime to the caller (see *Scope rules*, above).

**Long-lived pointers:** For C handles that must outlive a lexical scope (e.g., a database connection stored in a struct field), use `scope.take()` to transfer ownership, then wrap in a `Closeable` type:

```blink
pub type Database {
    handle: Ptr[Void]
}

impl Closeable for Database {
    fn close(self) ! FS.Read, FS.Write, FS.Delete {
        raw_sqlite3_close(self.handle)
    }
}

pub fn open_database(path: Str) -> Result[Database, DbError] ! FS.Read, FS.Write, FS.Delete {
    with ffi.scope() as scope {
        let db_ptr = scope.alloc[Ptr[Void]]()   // a Ptr[Ptr[Void]] out-param cell
        let cstr = scope.cstr(path)
        let rc = raw_sqlite3_open(cstr, db_ptr)  // pass the cell directly
        match rc {
            0 => {
                let raw_db = db_ptr.deref()      // Ptr[Void]
                Ok(Database { handle: scope.take(raw_db) })
            }
            _ => Err(DbError.from_code(rc))
        }
    }
}
```

**Standalone `alloc_ptr[T]()`:** The top-level `alloc_ptr[T]()` function (not on a scope) allocates zeroed memory that the runtime frees at some later, unspecified time. This is the fallback for simple cases where scoped allocation is unnecessarily ceremonial. Prefer `ffi.scope()` for deterministic cleanup.

```blink
// Simple case: the runtime frees the memory later
let buf = alloc_ptr[U8]()  // freed at an unspecified later time
let rc = raw_gethostname(buf, 256)
let hostname = buf.to_str() ?? "unknown"
// buf freed at some later, unspecified time
```

**Guidance:** Use `ffi.scope()` when the C library requires deterministic cleanup (databases, file handles, allocated buffers). Use standalone `alloc_ptr` only for trivial, short-lived allocations where a late free is acceptable.

#### Scope tags

Decided by panel deliberation [`ffi-scope-tag-inference`](../decisions/ffi-scope-tag-inference.md).

The compiler gives each value that can carry a pointer a **scope tag**: the `ffi.scope` block whose exit frees the memory, or **unscoped** when no block frees it. The compiler infers every tag. Blink has no syntax to write a tag — not in a type, not in a signature, not anywhere. No region-variable annotations are required or accepted.

**Notation.** In this spec, `Ptr[T]^σ` and `Buf[T]^σ` are meta-notation for "a `Ptr[T]` (or `Buf[T]`) whose scope tag is σ". They are not source syntax: in source, `^` is only bitwise XOR. Hover and diagnostics print a tag as `(scope: outer)`, never as `^σ`.

**Pointer-bearing types.** A type is *pointer-bearing* when `Ptr` or `Buf` occurs anywhere in it, including through the fields of an `@ffi.struct` at any depth (`Ptr[U8]`, `Option[Ptr[T]]`, `List[Ptr[T]]`, an `@ffi.struct` with a `Ptr` field). Only values of pointer-bearing types, and closures that capture them, carry a tag. One more value carries a tag: the binder of `with ffi.scope() as s` has tag `s`, although `FfiScope` is not pointer-bearing. The binder can only be a receiver (*The `FfiScope` type*, above), so the tag matters for a closure that uses it.

**Tag identity.** A tag is the binder of one `with ffi.scope() as s` block — the syntax node, not its name. Two nested blocks that both bind `s` give two different tags. When two live binders have the same name, diagnostics and hover print the name with its line: `s (line 4)`.

**Order.** An `FfiScope` cannot be let-bound, passed, returned or stored (*The `FfiScope` type*, above), so scope blocks nest lexically and the live tags at any point form one chain. Tag `a` **encloses** tag `b` when block `a` is block `b` or contains it, so `a` is freed at the same time as `b` or later. Unscoped encloses every tag. Any set of live tags therefore has exactly one innermost member.

**Inference rules.** Each rule reads only the expression and the declared types of its callee. No rule reads the body of another function.

| Expression | Tag of the result |
|---|---|
| `s.alloc[T]()`, `s.alloc_n[T](n)`, `s.cstr(str)` | `s` |
| `libc.copy_to_buf(b)` | the innermost `ffi.scope` block around the call |
| `s.take(p)` | unscoped |
| The binder `s` of `with ffi.scope() as s`, used as a receiver | `s` |
| `alloc_ptr[T]()`, `null_ptr[T]()` | unscoped |
| `p.offset(i)`; `p.deref()` or `p.field.read()`, at any embedded depth, that gives a pointer-bearing value | the tag of `p` |
| A struct literal, tuple, `Some(v)`, `Ok(v)` or `Err(v)` | the innermost tag of its parts; unscoped if none has a tag |
| A closure literal | the innermost tag of the values it captures, and of each scope binder it uses as a receiver; unscoped if none has a tag |
| A pointer-bearing parameter of a closure literal (e.g. the `p` in `bs.with_ptr(fn(p) { ... })`) | a fresh tag whose block is the closure body: it encloses every scope block the body opens, and every tag live around the literal encloses it |
| Any other call whose result type is pointer-bearing | the innermost tag of its pointer-bearing arguments (a method receiver is an argument); unscoped if there are none |

A **cell** is a place that holds a value after the expression that puts it there ends. The cell's tag decides what it may hold:

- the pointee of a `Ptr` (including a field reached through `p.field`, at any embedded depth): the tag of the `Ptr`;
- a `let mut` binding: the innermost `ffi.scope` block around its declaration, or unscoped;
- a `List`, `Map` or `Set` value: the innermost `ffi.scope` block around the expression that creates it, or unscoped;
- an effect handler: the innermost `ffi.scope` block around the `with` that installs it, or unscoped.

**`E0601 (value-escape)`.** A value with tag `s` that leaves block `s` as its result — by `return`, by `?`, or as the block's tail expression — is an error. `s.take(p)` is the way out: its result is unscoped.

**`E0601 (tag-mismatch)`.** A value with tag `v` stored into a cell with tag `c` is an error unless `v` encloses `c`. There are exactly four ways to store a value into a cell:

1. **Write.** `c.write(v)` or `c.field.write(v)`, at any embedded depth, which stores into the pointee; or an assignment `place = v` or `place op= v` to a place (§2.22 *Assignment places*). The cell of an assignment is the place's root `let mut` binding. A store into `x.f.g` or `x.0` is a store into `x`.
2. **Capture.** A closure that captures a value with tag `s` follows the escape rules of a closure that captures a `Closeable` bound by block `s` (§2, *Closures and Scoped Resources*; §5.5): it may not be returned from block `s` or stored in a cell that `s` does not enclose. A closure that uses the binder `s` as a receiver has tag `s` and follows the same rules.
3. **Effect argument.** Passing a tagged value as an argument to an effect operation stores it into the handler that receives it. A handler installed inside block `s` may receive a value with tag `s`; a handler installed outside `s` may not.
4. **Call beside a pointer-holding argument.** At a call, a tagged value passed next to an argument whose declared parameter type is *pointer-holding* counts as stored into that argument. A parameter type is pointer-holding when a callee can store a pointer through it that the caller can reach after the call: `Ptr[P]` for a pointer-bearing `P` (`Ptr[Ptr[T]]`, or `Ptr[S]` for an `@ffi.struct S` with a `Ptr` field at any depth), or a `List`, `Map` or `Set` whose element type is pointer-bearing. For a closure that has a tag, a `List`, `Map` or `Set` whose element type is a function type is also pointer-holding. `Ptr[U8]`, `Ptr[Void]` and `Ptr[S]` for a struct with no `Ptr` field are not pointer-holding. So `memcpy(dst, src)` with `dst` and `src` from different scopes is legal, and `c_writev(fd, iov, 2)` (one pointer argument) never pairs anything.

An element write (`xs.set(i, v)`, `m.insert(k, v)`) is a method call, so rule 4 covers it. Blink has no index assignment (§2.22).

**A closure that uses a scope binder.** The closure has tag `s`, so it may not outlive block `s`. Each way out is E0601:

```blink
effect Hook {
    effect Run {
        fn run(f: fn() -> Int)
    }
}

fn inside(xs: List[Str]) ! IO {
    with ffi.scope() as s {
        let all = xs.map(fn(x) { s.cstr(x) })        // OK -- the closure ends in the block
        let f = fn() -> Int { s.alloc[Int]().deref() }   // OK
        let n = f()                                   // OK -- called inside block `s`
    }
}

// intentional-error example
fn returned() -> fn() -> Int {
    with ffi.scope() as s {
        return fn() -> Int { s.alloc[Int]().deref() }    // error[E0601] value-escape: return
    }
}

// intentional-error example
fn tail() -> fn() -> Int {
    with ffi.scope() as s {
        fn() -> Int { s.alloc[Int]().deref() }           // error[E0601] value-escape: tail expression
    }
}

// intentional-error example
fn to_cell() {
    let mut keep = fn() -> Int { 0 }
    with ffi.scope() as s {
        keep = fn() -> Int { s.alloc[Int]().deref() }    // error[E0601] tag-mismatch: assignment
    }
}

// intentional-error example
fn to_list() {
    let mut fs: List[fn() -> Int] = []
    with ffi.scope() as s {
        fs.push(fn() -> Int { s.alloc[Int]().deref() })  // error[E0601] tag-mismatch: call
    }
}

// intentional-error example
fn to_handler() {
    with handler Hook {
        fn run(_f: fn() -> Int) { }
    } {
        with ffi.scope() as s {
            hook.run(fn() -> Int { s.alloc[Int]().deref() })   // error[E0601] tag-mismatch: effect argument
        }
    }
}
```

This list is **closed and exhaustive**. A language change that adds a new way to store a value must add a row to it.

**Pointer parameters inside `@trusted` bodies.** In the body of an `@trusted` function, every pointer-bearing parameter has one shared tag: the caller's. That tag encloses every scope block the body opens. A store from one parameter into another therefore passes the check inside the body. This is sound because rule 4 already rejected, at every call site, each call that pairs a younger pointer with an older pointer-holding argument. `blink audit` lists each such parameter-into-parameter store as `ptr-store-param`.

```blink
@ffi.struct(header: "sys/uio.h", name: "iovec")
pub type IoVec {
    iov_base: Ptr[U8],
    iov_len: U64,
}

@trusted(audit: "NET-012")
fn set_iov(iov: Ptr[IoVec], buf: Ptr[U8], len: U64) {
    iov.iov_base.write(buf)   // OK here: `iov` and `buf` share the caller's tag
    iov.iov_len.write(len)
}

fn send_two(fd: Int) ! IO {
    with ffi.scope() as outer {
        let iov = outer.alloc_n[IoVec](2)
        with ffi.scope() as inner {
            let buf = inner.alloc_n[U8](64)
            set_iov(iov, buf, 64)   // error[E0601] tag-mismatch: rule 4
        }
        c_writev(fd, iov, 2)        // would read `buf` after `inner` freed it
    }
}
```

**C-side retention is out of scope.** Tag checks see only stores the Blink program makes. A C function that keeps a pointer after it returns (`aio_write`, `io_uring` submission, `setvbuf`) or stores through a `Ptr[Void]` is part of the audited trust base, the same as an `@trusted` body. Passing the tag checks does not prove the absence of a use-after-free inside C. `blink audit` lists every `@ffi` function that takes a pointer-bearing argument, so a reviewer can find these.

#### Diagnostic Integration

Pointer types integrate with Blink's existing diagnostic infrastructure:

```
error[E0810]: invalid Ptr type parameter
 --> crypto/sodium.bl:5:20
  |
5 | fn bad(data: Ptr[List[U8]]) -> Int
  |                  ^^^^^^^^ `List[U8]` is not FFI-compatible
  |
  = help: use `Ptr[U8]` and convert manually

error[E0811]: Ptr[T] used outside FFI context
 --> app/main.bl:12:5
  |
12|     let p = alloc_ptr[Int]()
  |     ^^^^^^^^^^^^^^^^^^^^^^^^ pointer allocation outside @ffi module
  |
  = note: Ptr types are for FFI interop only
  = help: use normal Blink types for application code

warning[W0810]: unscoped pointer allocation
 --> db/sqlite.bl:15:5
  |
15|     let ptr = alloc_ptr[Ptr[Void]]()
  |     ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ allocated outside `ffi.scope()`
  |
  = help: wrap in `with ffi.scope() as scope { scope.alloc[Ptr[Void]]() }`
  = note: unscoped pointers are freed at an unspecified later time (non-deterministic)

error[E0825]: cannot deref `Ptr[Void]` — the pointee type is unknown
 --> db/sqlite.bl:22:13
  |
22|     let v = handle.deref()
  |             ^^^^^^^^^^^^^^ `Void` names no value to read
  |
  = note: `Ptr[Void]` is an opaque handle: pass it to C and test it with
          `.is_null()`, but there is no value behind it to read or write
  = help: if you know the pointee type, declare it — `Ptr[Int]`, `Ptr[U8]`, …
  = help: for a C struct, use `@ffi.struct` and read fields with `p.field.read()`

error[E0828]: a type parameter cannot be `Void`
 --> db/sqlite.bl:31:17
   |
31 |     is_null_any(vp)
   |                 ^^ `T := Void` is inferred from `vp: Ptr[Void]`
   |
   = note: `Void` has no size and no value, so a generic fn or type never takes it;
           only `Ptr[Void]`, `null_ptr[Void]()` and `scope.take(ptr)` do
   = help: call the method on the pointer: `vp.is_null()`
   = help: or write the fn for `Ptr[Void]`: `fn is_null_void(p: Ptr[Void]) -> Bool`

error[E0828]: a type parameter cannot be `Void`
 --> db/sqlite.bl:35:16
   |
35 |     let b: Box[Void] = Box { p: vp }
   |                ^^^^ `Void` as the argument of `T` in `Box[T]`
   |
   = note: `Void` has no size and no value, so a generic fn or type never takes it
   = help: write a handle type with a `Ptr[Void]` field and no type parameter

error[E0601]: pointer from a shorter-lived scope passed beside a pointer container (tag-mismatch)
  --> src/net.bl:9:9
   |
 9 |         set_iov(iov, buf, 64)
   |                 ---  ^^^ `buf` belongs to scope `inner` (line 7)
   |                 |
   |                 `iov` belongs to scope `outer` (line 4)
   = note: parameter `iov: Ptr[IoVec]` can hold pointers (`IoVec.iov_base: Ptr[U8]`),
           so `set_iov` may store `buf` in it
   = help: allocate `buf` from `outer`
```

**E0601 message conditions** (normative, per §3.1 *Diagnostic Discipline*):
- Each tag prints as the author's own scope binder. When two live binders have the same name, it prints with its line: `s (line 4)`.
- A tag-mismatch error names the store form: write (`.write()`), assignment (`=` or `op=`), capture, effect argument, or call. Write and assignment are both rule 1; the two labels tell a store into a pointee from a store into a binding. For an assignment, the error names the full place (`w.0.iov_base`) and its root `let mut` binding with the scope around that binding's declaration. For a call, it names the pointer-holding parameter and, for an `@ffi.struct` pointee, the `Ptr` field that makes it pointer-holding.
- When a tag came from the call rule, the error names the argument that set it.
- The repair ("allocate from `outer`") is not machine-applicable: the allocation site may be far from the store.
- When the escaping value is a closure that uses a scope binder, the error names the use of the binder in the closure. It does not say "wrap in `s.take(...)`", because `take` moves a pointer and cannot move a scope. Its help says that the closure uses scope `s` after block `s` ends, and gives two repairs: call the closure inside block `s`, or do the work with `s` inside the block and move out only a result (`s.take(p)` for a pointer, or a plain value).
- `blink explain E0601` gives one example per store form and states the C-side retention limit.

`blink audit` includes pointer allocations alongside FFI call sites and `Raw()` query sites:

```
Pointer Allocations: 3 across 2 modules
  db/sqlite.bl:
    ffi.scope()       line 15    scoped (OK)
    ffi.scope()       line 28    scoped (OK)
  net/curl.bl:
    alloc_ptr[U8]     line 7     unscoped (WARNING)
```

### 9.1.2 Native Dependency Resolution

When Blink code uses `@ffi` to bind a C library, the compiler must *link* against that library. On the host system, dynamic linking (`-l`) works if the library is installed. Cross-compilation breaks this: the target system's libraries are not available on the build machine.

This section specifies how native C dependencies are declared, resolved, and linked — for both user `@ffi` bindings and compiler-provided built-in modules.

#### Two-Tier Model: Compiler-Managed vs User-Managed

Native C dependencies fall into two categories:

**Compiler-managed** dependencies back language-defined effect domains. The `net.*` operations (backed by POSIX sockets) are language primitives — they participate in the effect system, have compiler-known semantics, and are defined by the language, not imported from C headers. The compiler is responsible for providing these dependencies on all supported targets. Users never declare them in `blink.toml`. `DB` is an interface effect (§4.3): `std.db` holds no driver, so it has no native dependency. A driver comes from a package, and the package declares the native dependencies of its `@ffi` bindings (§4.7.2).

**User-managed** dependencies are C libraries bound via `@ffi`. The user is responsible for declaring how to resolve them. The compiler cannot know what arbitrary C libraries a project needs.

The boundary is crisp: if the API is the default handler of a built-in effect (`net.*`, `io.*`), the compiler manages its native deps. If it's raw `@ffi`, the user manages it, also when a package uses the `@ffi` binding in a handler for an interface effect such as `DB`, except for the runtime libraries `c` and `m`, which every program links (*Runtime libraries*, below).

#### `[native-dependencies]` in `blink.toml`

User `@ffi` bindings require a corresponding entry in the `[native-dependencies]` section of `blink.toml`. An `@ffi` annotation that names a library not declared in `[native-dependencies]` is a compile error (E0820). The two runtime libraries `c` and `m` are the only exception (*Runtime libraries*, below).

A program with no `blink.toml` gets the same check as a manifest with an empty `[native-dependencies]` section. It can bind `c` and `m`; any other library is E0820, and the help tells the user to create `blink.toml`.

```toml
[native-dependencies]
# System library: links -lsodium
sodium = { type = "system" }

# Vendored source: compiled with the generated C, adds no link flag
pq = { type = "vendored", path = "vendor/libpq.c" }

# pkg-config lookup: the package is "zlib", the link name is "z"
z = { type = "pkg-config", pkg-config = "zlib" }

# One dependency with two libraries, in link order
openssl = { type = "pkg-config", pkg-config = "openssl", libs = ["ssl", "crypto"] }
```

**Schema:**

| Field | Type | Description |
|-------|------|-------------|
| `type` | `"system"` \| `"vendored"` \| `"pkg-config"` | How to resolve the library |
| `path` | `Str` (optional) | Path to vendored C source file(s), relative to project root |
| `pkg-config` | `Str` | pkg-config package name. Required when `type = "pkg-config"`. It has no default (E0845) |
| `libs` | `List[Str]` (optional) | Link names (`-l` names) of the dependency, in link order. Defaults to `[key]` |
| `link` | `"static"` \| `"dynamic"` (optional) | Override default linking strategy |
| `headers` | `List[Str]` (optional) | C headers that declare the library's types, for the `@ffi.struct` layout check (§9.1.3, *Static layout assertions*) |

#### Keys and link names

The key is the library's link name (the `-l` name), unless `libs` is given. `sodium = { type = "system" }` links `-lsodium`, the same rule that makes `"c"` and `"m"` the names of libc and libm. When an entry gives `libs`, its link names are the names in `libs`, and the key only names the dependency for `@ffi`.

The link names of an entry reach the linker as follows:

| `type` | Host build | Cross-target build |
|--------|------------|--------------------|
| `"system"` | `-l<name>` for each link name | E0821, unless `link = "dynamic"` (*Linking Strategy*) |
| `"pkg-config"` | the output of the host `pkg-config` for the `pkg-config` package | static `lib<name>.a` for each name in `libs`. With no `libs`, E0821 |
| `"vendored"` | no link flag: the C source is compiled into the program | no link flag |

- A `type = "system"` entry never runs `pkg-config`. Only a `type = "pkg-config"` entry does.
- A failed `pkg-config` lookup is a compile error at the entry (E0846). That includes a missing `pkg-config` tool and an unknown package. The compiler does not fall back to `-l<key>`.
- Every declared entry links, whether or not an `@ffi` names it. The link line takes the entries in manifest order, and the names of one entry in `libs` order. A static linker reads the line once, from left to right, so list a library before the libraries it uses: `libs = ["ssl", "crypto"]`, not `["crypto", "ssl"]`.
- When two entries give the same link flag, the link line keeps only the last copy. Each library then comes after every library that uses it.

`@ffi` names the key. A symbol in any library of an entry uses that entry's key, so `EVP_MD_CTX_new` from libcrypto binds as `@ffi("openssl", "EVP_MD_CTX_new")`. `@ffi("crypto", ...)` is E0820, and the help names the key that owns `crypto`.

Write a dependency that has more than one library as one entry with `libs`, as `openssl` in the example above. Do not write one entry for each library: the entries then repeat the `pkg-config` lookup, and their link order is spread across the manifest.

A key that starts with `lib` is a compile error (E0844) when the key is a link name: the entry is not `vendored` and gives no `libs`. Library files have the `lib` prefix, and `-l` names do not, so `libsodium = { type = "system" }` would link `-llibsodium`, which does not exist. The diagnostic gives two machine-applicable fixes. The first renames the key and every `@ffi` that names it, in one edit. The second adds `libs` and keeps the key. A name in `libs` can start with `lib`, so a library whose `-l` name starts with `lib` stays possible.

**Diagnostic — missing native dependency:**

```
error[E0820]: @ffi references undeclared native dependency
 --> crypto/sodium.bl:3:1
  |
3 | @ffi("sodium", "crypto_secretbox_easy")
  | ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ library "sodium" not in [native-dependencies]
  |
  = help: add to blink.toml:
  = help:   [native-dependencies]
  = help:   sodium = { type = "system" }
```

When the program has no `blink.toml`, the help shows a complete file to create, not a section to add:

```
  = help: create blink.toml (`blink init` writes one), with:
  = help:   [package]
  = help:   name = "sodium_demo"
  = help:   version = "0.1.0"
  = help:
  = help:   [native-dependencies]
  = help:   sodium = { type = "system" }
```

**Diagnostic — `@ffi` names a library of another entry:**

```
error[E0820]: @ffi references undeclared native dependency
 --> crypto/digest.bl:1:1
  |
1 | @ffi("crypto", "EVP_MD_CTX_new")
  |      ^^^^^^^^ library "crypto" not in [native-dependencies]
  |
  = note: "crypto" is in the libs of key "openssl"; @ffi names the key
  = help: replace "crypto" with "openssl"
```

**Diagnostic — key with a `lib` prefix:**

```
error[E0844]: native dependency key is not a link name
 --> blink.toml:5:1
  |
5 | libsodium = { type = "system" }
  | ^^^^^^^^^ links -llibsodium; a link name has no "lib" prefix
  |
  = help: rename the key and every @ffi("libsodium", ...): sodium = { type = "system" }
  = help: or keep the key: libsodium = { type = "system", libs = ["sodium"] }
```

**Diagnostic — `pkg-config` entry with no package name:**

```
error[E0845]: pkg-config dependency has no package name
 --> blink.toml:6:5
  |
6 | z = { type = "pkg-config" }
  |     ^^^^^^^^^^^^^^^^^^^^^^^ no `pkg-config` field
  |
  = note: the package name often differs from the key: zlib links -lz
  = help: name the package: z = { type = "pkg-config", pkg-config = "<package>" }
  = help: `pkg-config --list-all` lists the installed packages
```

The help never uses the key as the package name: the key and the package name are often different words.

**Diagnostic — failed `pkg-config` lookup:**

```
error[E0846]: pkg-config lookup failed
 --> blink.toml:6:41
  |
6 | z = { type = "pkg-config", pkg-config = "zlib" }
  |                                         ^^^^^^ pkg-config has no package "zlib"
  |
  = help: install the package that provides zlib.pc, or set PKG_CONFIG_PATH
  = help: or declare the library directly: z = { type = "system" }
```

#### Runtime libraries

The runtime row of the *Compiler-Managed Dependency List* (below) names libc and libm. Every Blink program links them, so the compiler manages them. In `@ffi` they have exactly one name each: `"c"` for libc and `"m"` for libm. That row is the whole set: no other library is implicit (pthreads, sqlite3 and POSIX sockets are not), and the set changes only by spec revision.

- `@ffi("c", ...)` and `@ffi("m", ...)` need no `[native-dependencies]` entry, and they add no link flag. The one-argument form `@ffi("symbol")` binds from the same two libraries (§9.1).
- `@ffi("libc", ...)` and `@ffi("libm", ...)` are E0820. The library is not declared, and the fix changes only the library argument to `"c"` or `"m"`. The fix is machine-applicable, and it never changes the symbol argument.
- A `[native-dependencies]` key that names a runtime library (`c`, `m`, `libc` or `libm`) is a compile error (E0841). The compiler already links that library, so the entry can only add a second copy to the link or be ignored. The diagnostic points at the key in `blink.toml`, and its machine-applicable fix deletes the line.
- A `[native-dependencies]` key, or the library argument of a two-argument `@ffi`, that is not a plain library name is a compile error (E0864). A plain name has only ASCII letters, digits and `_ . + -`, and does not start with `-`, because the name goes into a link flag. The diagnostic points at the key or at the literal, and has no fix.

```blink
@ffi("c", "getenv")
@trusted(audit: "ENV-001")
fn raw_getenv(name: Ptr[U8]) -> Ptr[U8] ! Env

@ffi("m", "cos")
@trusted(audit: "LIBM-COS")
fn raw_cos(x: Float) -> Float ! ()
```

**Diagnostic — runtime library spelled with a `lib` prefix:**

```
error[E0820]: @ffi references undeclared native dependency
 --> env.bl:1:1
  |
1 | @ffi("libc", "getenv")
  |      ^^^^^^ library "libc" not in [native-dependencies]
  |
  = note: libc is a runtime library; @ffi names it "c"
  = help: replace "libc" with "c"
```

**Diagnostic — runtime library declared in the manifest:**

```
error[E0841]: native dependency names a runtime library
 --> blink.toml:7:1
  |
7 | m = { type = "system" }
  | ^ "m" is a runtime library; the compiler links it into every program
  |
  = note: @ffi("m", ...) needs no [native-dependencies] entry
  = help: delete this line
```

#### Linking Strategy

The compiler uses different linking strategies for host and cross-compilation targets:

**Host builds** (`blink build` with no `--target`): Dynamic linking by default. The compiler uses system-installed libraries. `pkg-config` entries are resolved via the host's `pkg-config` tool.

**Cross-compilation** (`blink build --target <triple>`): Static linking by default. The compiler compiles vendored C sources alongside the generated C output using a C cross-compiler (for example, `zig cc -target <triple>`). Dependencies declared as `type = "system"` with no vendored fallback produce a clear error:

```
error[E0821]: native dependency unavailable for cross-target
 --> blink.toml:8:1
  |
8 | sodium = { type = "system" }
  | ^^^^^^ "sodium" is system-only but target is aarch64-linux-gnu
  |
  = note: cross-compilation requires vendored source or static archive
  = help: provide source: sodium = { type = "vendored", path = "vendor/sodium.c" }
  = help: or override linking: sodium = { type = "system", link = "dynamic" }
```

The `link = "dynamic"` override forces dynamic linking for a cross-target. This is an explicit opt-in — the user accepts that the target system must have the library installed. The entry then links `-l<name>` for each of its link names.

A `type = "pkg-config"` entry links static `lib<name>.a` for each name in its `libs` on a cross target. The host `pkg-config` describes the host, not the target, so the compiler does not run it for a cross target. An entry with no `libs` is E0821, with or without `link = "dynamic"`: only the user knows which libraries the package needs, and in which order. The error comes before the link, and the help gives the `libs` line to add:

```
error[E0821]: native dependency unavailable for cross-target
 --> blink.toml:9:1
  |
9 | openssl = { type = "pkg-config", pkg-config = "openssl" }
  | ^^^^^^^ "openssl" has no libs, and pkg-config does not run for target aarch64-linux-gnu
  |
  = note: a cross-target build links static lib<name>.a for each name in libs
  = help: give the link names in link order: openssl = { type = "pkg-config", pkg-config = "openssl", libs = ["<name>", ...] }
  = help: `pkg-config --static --libs openssl` lists the -l names the package uses on the host
```

**CPU baseline.** A build for a target triple, host or cross, uses the CPU baseline of that triple (§9.1, *CPU Baseline and Accelerated Code*).

**Compiler-managed deps** follow the same strategy automatically: the toolchain provides its own dependencies for each target, from system headers or system libraries. Users never interact with this.

#### Compiler-Managed Dependency List

The following native C dependencies are compiler-managed. This list is exhaustive — additions require a spec revision:

| Module | C Dependency | Strategy |
|--------|-------------|----------|
| `net.*` | POSIX sockets | System headers (no library linkage) |
| runtime | libc, libm (`@ffi` names: `c`, `m`) | System (always available) |
| `async.*` | pthreads | System (`-pthread` flag) |

#### Interaction with `blink audit`

`blink audit` includes native dependency status alongside FFI call sites:

```
Native Dependencies:
  compiler-managed:
    pthreads          system              OK
  user-managed:
    sodium            vendored            vendor/sodium.c    OK
    z                 pkg-config          host-only          WARNING (no libs for a cross target)
```

### 9.1.3 FFI Struct Construction & Buffer Bridges

Section 9.1.1 fixes `Ptr[T]` as an opaque single-cell handle and freezes the 8-op table. That's right for SQLite handles and other named pointer types, but `Ptr[T]` alone cannot construct values whose C declaration is a multi-field `struct` or an N-element array — `pollfd[]` for `poll(2)`, `iovec[]` for `readv(2)`, `sigaction` for `sigaction(2)`. This subsection is the resolution of that gap, decided by panel deliberation [`ffi-struct-construction`](../decisions/ffi-struct-construction.md).

Three mechanisms ship together:

1. **β-minimal — `@ffi.struct` types and `Ptr[@ffi.struct T]` field access** (primary, for typed records).
2. **α-1 — `Bytes.with_ptr` closure-scoped borrow** (helper, for opaque byte payloads — `read`/`write`/`recv`/`send`/`mmap`/`iovec.iov_base`).
3. **γ-doctrine — curated `std.libc.*` wrappers** is the recommended user-facing surface; user-defined `@ffi.struct` is allowed but discouraged outside stdlib.

#### `@ffi.struct` — declaring a C-shaped record

```blink
import blink.ffi.{Ptr, I16, I32, U16}

@ffi.struct(header: "poll.h", name: "pollfd")
pub type Pollfd {
    fd: I32,
    events: I16,
    revents: I16,
}
```

`@ffi.struct(header, name)` declares that a Blink type mirrors a named C struct from a specific C header. The header is resolved against the project's `[native-dependencies].headers` list. Fields are listed in declaration order and must use sized FFI-compatible types: `I8`/`I16`/`I32`/`Int`, `U8`/`U16`/`U32`/`U64`, `F32`/`Float`, `Bool`, `Ptr[T]`, or another `@ffi.struct` type. List, Str, Bytes, Map, Result, Option, and trait types are rejected with `E0812` (the same FFI-compatible rule that `E0810` applies to `Ptr[T]`). A `Buf[T]` field is rejected with `E0822`: a `Buf` is not the C pointer the field declares, and the layout check cannot catch the difference. Use `Ptr[T]`.

**`Bool` at the FFI boundary.** In an FFI position (an `@ffi.struct` field, an `@ffi` parameter or an `@ffi` return), `Bool` is C `bool` (`_Bool`): the struct mirror and the foreign prototype spell it `bool`, with C's size and alignment. A `Bool` read from C (an `@ffi` return, or an `@ffi.struct` field read) is always `true` or `false`, as every `Bool` is (§3.4 *`Bool` Is Distinct from `Int`*). A C `int` used as a flag is not a `bool`: declare it `I32` and convert with `!= 0`.

```blink
import blink.ffi.{Ptr, Void, I32}

@ffi.struct(header: "opts.h", name: "opts_t")
pub type Opts {
    verbose: Bool,     // C: bool verbose;
    level: I32,        // C: int level;
}

@ffi("libfoo", "foo_is_open")
@trusted(audit: "FOO-1")
fn foo_is_open(h: Ptr[Void]) -> I32 ! IO // C: int foo_is_open(foo_t *h);

@trusted(audit: "FOO-1")
fn is_open(h: Ptr[Void]) -> Bool {
    foo_is_open(h) != 0
}
```

A `Bool` field that mirrors a C `int` field fails the layout check; the diagnostic says to declare the field `I32`.

**Pointer-bearing structs and E0811.** An `@ffi.struct` with a `Ptr` field, directly or through a nested `@ffi.struct` field at any depth, is subject to E0811 exactly as `Ptr[T]` is: a value of it may appear only in an FFI region (§9.1.1). The E0811 error names the field, e.g. "`IoVec` holds `Ptr` in field `iov_base` (line 3), so it may appear only in an FFI region". A pointer stored into such a field is subject to the scope-tag store rules (§9.1.1, *Scope tags*).

#### Field access on `Ptr[@ffi.struct T]`

A **field address** is a typed pointer to one field of the pointee. Three rules make it and use it:

1. **Root.** For `p: Ptr[T]` where `T` is `@ffi.struct`, `p.field` is a field address.
2. **Embedded step.** For a field address `a` whose field type is an `@ffi.struct`, `a.field` is a field address. It lies at the sum of the C offsets along the path. A path of embedded fields has any depth: `p.a.b` is one field address.
3. **Use.** A field address supports `.read()` and `.write(v)`, and nothing else.

```blink
with ffi.scope() as scope {
    let p: Ptr[Pollfd] = scope.alloc[Pollfd]()
    p.fd.write(fd)
    p.events.write(POLLIN)
    p.revents.write(0)

    let rc = c_poll(p, 1, timeout_ms)
    let revents = p.revents.read()
}
```

Rule: `p.field.read()` reads the C field at its C offset; `p.field.write(v)` writes it. For a path, `.read()` and `.write(v)` use the offset of the last field in `T`. A path of any depth is one address and one access, with no copy of an embedded struct. The layout check described below verifies that the offsets of the declaration match the C ABI.

A field address has no name in the source and is not a value. There is no first-class "pointer to field" value, so a field address cannot be bound, passed or returned. A field address outside a `read()`/`write()` call is rejected at every depth (`p.field`, `p.a` and `p.a.b` alike), with `error[BareFieldAddress]`.

A field whose type is an `@ffi.struct` has a field address of its own: `p.a.read()` copies the whole embedded struct, and `p.a.write(Inner { b: 7, c: 8 })` stores it. A field named `read` or `write` is a path step when no call parentheses follow: `p.a.read()` calls `read` on the field address `p.a`, and `p.a.read.read()` reads the field `read` of `a`.

```blink
@ffi.struct(header: "geo.h", name: "inner")
pub type Inner { b: Int, c: Int }

@ffi.struct(header: "geo.h", name: "outer")
pub type Outer { a: Inner, n: Int }

with ffi.scope() as scope {
    let p: Ptr[Outer] = scope.alloc[Outer]()
    p.a.b.write(5)                       // one store at offsetof(a) + offsetof(b)
    p.a.write(Inner { b: 7, c: 8 })      // the whole embedded struct
    let whole: Inner = p.a.read()
    io.println("{p.a.b.read()} {whole.c}")
}
```

**A path stops at a `Ptr` field.** A `Ptr` field holds a pointer value. To go on from it, the program loads that value first. So for `h: Ptr[Holder]` where `q` is a `Ptr[Inner]` field of `Holder`, `h.q` is a field address of type `Ptr[Inner]`, and `h.q.b` is not a step. Load the pointer with `.read()`, then start a new path from the result.

A `Ptr` value at the root of a path is not a step through a `Ptr` field. For a value `s: Holder`, `s.q` is a `Ptr[Inner]` value, and `s.q.b.write(9)` is legal.

```blink
@ffi.struct(header: "geo.h", name: "holder")
pub type Holder { q: Ptr[Inner], n: Int }

with ffi.scope() as scope {
    let i: Ptr[Inner] = scope.alloc[Inner]()
    let h: Ptr[Holder] = scope.alloc[Holder]()
    h.q.write(i)
    h.q.read().b.write(9)      // load `q`, then store `b`
    // h.q.b.write(9)          // error[BareFieldAddress]

    let s: Holder = h.deref()
    s.q.b.write(9)             // `s.q` is a `Ptr` value: it is the root of the path
}
```

```
error[BareFieldAddress]: a field address is not a value
 --> geo.bl:9:13
  |
9 |     let x = p.a.b
  |             ^^^^^ field address of `Int`
  |
  = note: a field address takes only `.read()` and `.write(v)`
  = help: `p.a.b.read()`
```

```
error[BareFieldAddress]: `.b` goes through the pointer in `q`
 --> link.bl:9:5
  |
9 |     h.q.b.write(9)
  |     ^^^ `h.q` is a field address of type `Ptr[Inner]`
  |
  = note: a path does not continue through a `Ptr` field
  = help: load the pointer first: `h.q.read().b.write(9)`
```

`p.field = v` and `p.field op= v`, at any depth, are `error[NotAPlace]` (E0611), with a fix that calls `write` on the same path (§2.22 *Writes that are not to a place*).

#### Array allocation: `scope.alloc_n[T](n)`

```blink
with ffi.scope() as scope {
    let pfds: Ptr[Pollfd] = scope.alloc_n[Pollfd](fds.len())
    for (i, e) in fds.enumerate() {
        let p = pfds.offset(i)
        p.fd.write(e.fd)
        p.events.write(e.events)
        p.revents.write(0)
    }
    let rc = c_poll(pfds, fds.len(), timeout_ms)
}
```

`scope.alloc_n[T](n)` allocates zeroed memory for `n` cells of `T` and returns a `Ptr[T]` aliasing the first cell. The result lives until the enclosing `ffi.scope` exits. `pfds.offset(i)` (added to the §9.1.1 op table as op #9) returns a `Ptr[T]` aliasing cell `i`; bounds are not checked at the language level — the user is responsible for staying within `n`.

`offset(i)` is permitted only on `Ptr[T]` values returned by `alloc_n` or by another `offset`; it is rejected on the singleton-cell `alloc[T]()` result with `E0813`.

#### `Bytes.with_ptr` — opaque-byte FFI helper

For libc surfaces that take `void*` / `uint8_t*` / `char*` (read, write, recv, send, mmap-region, `iovec.iov_base`, `getrandom`, `ioctl`-data), the curated `std.libc.*` wrappers use `Bytes.with_mut_ptr` when C writes into the buffer and `Bytes.with_ptr` when C only reads it:

```blink
@trusted(audit: "LIBC-READ")
fn read(fd: I32, n: Int) -> Result[Bytes, Str] ! IO {
    let mut buf = Bytes.zeroed(n)
    let got = buf.with_mut_ptr(fn(p) { c_read(fd, p, n) })
    if got < 0 {
        Err("read failed")
    } else {
        Ok(buf.slice(0, got))
    }
}
```

Signatures:

```blink
fn with_ptr[R](self: Bytes, body: fn(Ptr[U8]) -> R ! _) -> R ! _
fn with_mut_ptr[R](mut self: Bytes, body: fn(Ptr[U8]) -> R ! _) -> R ! _
```

The closure body holds a `Ptr[U8]` aliasing the data of the `Bytes`. The closure is not an FFI region of its own: its parameter is a `Ptr[U8]`, so a call to either pin is legal only inside an FFI region (§9.1.1, *FFI regions*). The two pins differ only in who may write:

- **`with_ptr` is read-only.** It takes plain `self`. C must not write through `p`. The compiler cannot check what C does, so the `byte-pin` audit category (§9.1.3.3) lists every call site for review.
- **`with_mut_ptr` lets C write.** It declares `mut self` (§3.6 *Mutable Parameters*), so its receiver needs a mutable root; a call on an immutable root is `E0610`. A write that C makes through `p` changes only the receiver's value. It never shows through another name, because `Bytes` is a value (§3.2.3 *Bytes*).

Soundness of both pins rests on three invariants:

1. **The memory of the `Bytes` does not move** while the closure runs.
2. **The closure keeps the `Bytes` alive** for the duration of the call.
3. **The closure body must not call growth-effecting methods on `self`.** This is the closure-lexical no-grow check (§9.1.3.1 below).

`Bytes.with_ptr` and `Bytes.with_mut_ptr` forward the effect row of their closure (`! _`, §4.15.2): the call has exactly the effects of the `@ffi` functions the closure calls. They ship in `std.bytes`. They are the only sanctioned forms of Bytes→Ptr aliasing. User-code Bytes→Ptr bridges are forbidden (see Bytes Bridge Doctrine below).

##### 9.1.3.1 Closure-lexical no-grow check

Inside the body of `b.with_ptr(fn(p) { ... })` or `b.with_mut_ptr(fn(p) { ... })`, the compiler rejects a call, applied syntactically to `b` (the receiver of the pin), to any method that the §3.2.3 *Bytes* table marks *grows*. Those are `push` and the `write_*_le/be` family. The table is the only list; a new method that can move the storage carries the mark there. A method that returns a new `Bytes` and leaves its receiver unchanged, such as `concat` or `slice`, does not grow.

Diagnostic: `E0814: cannot grow Bytes inside its pin closure` with a caret on the offending call and a note pointing at the enclosing `with_ptr` or `with_mut_ptr` site.

The check is **syntactic and conservative**: it does not walk into helper functions called from the closure body. Passing `b` as a `Bytes` argument to a function call inside the closure is rejected with `E0815: pinned Bytes cannot escape its pin closure as argument`. The user can pass `p` (the `Ptr[U8]`) or an integer slice instead.

The check accepts that helper-function bodies are out of scope. Documentation marks `with_ptr` as the FFI-only helper that, like Rust pinning, requires the user not to defeat the pin via reflection-style escapes; the audit category for `with_ptr` and `with_mut_ptr` calls in `blink audit` makes the call sites easy to review.

#### Bytes Bridge Doctrine

User code is **forbidden** from constructing a `Ptr[U8]` that aliases a `Bytes`'s backing storage. Specifically:

- There is no `Bytes.as_ptr()` method.
- `scope.bind(b)` / `scope.pin(b)` are not in the API.
- Casting between `Ptr[U8]` and `Bytes` raises `E0817`.

The sanctioned paths for Bytes ↔ FFI interop are:

1. `Bytes.with_ptr(fn(p) { ... })` (read-only) and `Bytes.with_mut_ptr(fn(p) { ... })` (C may write) — closure-scoped. The closure parameter is a `Ptr[U8]`, so a call is legal only inside an FFI region (§9.1.1).
2. `libc.copy_to_buf(b: Bytes) -> Buf[U8]` — copies bytes into a freshly-allocated, scope-tied `Buf[U8]`. See §9.1.3.2 for the surface and naming rules.
3. `libc.copy_from_buf(buf: Buf[U8]) -> Bytes` — copies bytes out of a `Buf[U8]` into a fresh `Bytes`. The byte count is the length of the buffer.
4. `libc.copy_from_buf_n(buf: Buf[U8], n: I64) -> Bytes` — truncating copy: copies up to `n` bytes (or fewer if the buffer is shorter) into a fresh `Bytes`. Used by syscalls whose return value reports the actual byte count (`read(2)`, `recv(2)`).

The copies are the soundness witness: bytes cross the firewall, addresses do not. High-throughput byte-payload bindings (`read`, `write`, `recv`, `send`) can avoid the copy by using `with_ptr` or `with_mut_ptr` directly.

##### Why the bridge is forbidden in user code

A `Ptr[U8]` into a `Bytes` is invalid after any call that grows that `Bytes`. The panel rejected the alias analysis that would detect such a call across helper boundaries. So user code cannot hold a `Ptr` or a `Buf` that names memory of a `Bytes`.

##### 9.1.3.2 `Buf[T]`: the scope-tied buffer

Resolves the v1 ambiguity in §9.1.3 about what `Buf` is. Decided by panel deliberation [`buf-u8-runtime-representation`](../decisions/buf-u8-runtime-representation.md).

**One generic type.** `Buf[T]` is a single generic nominal type, tagged to the enclosing `ffi.scope` by the same inferred scope tags as `Ptr[T]` (§9.1.1, *Scope tags*; `Buf[T]^σ` is meta-notation for that tag, not source syntax). The typechecker accepts any `T` at declaration sites in `@ffi.fn` signatures. There is no separate `Buf[U8]` sibling type.

**Bridge alphabet.** A spec-encoded, closed set of element types — `{U8}` in v1 — is permitted to flow through the byte-bridge primitives (`copy_to_buf`, `copy_from_buf`, `copy_from_buf_n`). Formally, `BridgeAlpha(λ)` is a function from the language version `λ` to a finite, spec-enumerated set of element types, with `BridgeAlpha(v1) = {U8}`. Membership is consulted **only** to decide whether `W0816` fires; it is *not* an instantiation gate — `Buf[T]` type-checks for every `T`, and the alphabet narrows nothing about the type, it governs only which `T` cross the byte-bridge primitives without a diagnostic.

Here "**language version**" denotes the compiler/spec revision reported by `blink --version` (the `blink 0.3.0` field of `blink 0.3.0 (stdlib 0.3.0)`), **not** the per-package `edition` (§8.16.1) and **not** package semver. The bridge alphabet is governed by three guarantees:

- **G1 — Language-version constant.** `BridgeAlpha` is a function of the language version alone. It does not depend on edition, package semver, stdlib version, compiler flag, environment variable, manifest field, or any link-time or runtime input. This is what makes `W0816` source-deterministic — a function of `(source, language version)` only (see also `W0816` below).
- **G2 — Expansion = deliberation + version bump.** Adding an element type to the bridge alphabet is a language-version change: it requires panel deliberation recorded in `DECISIONS.md` and ships only in a new compiler release that carries a language-version bump. Membership is monotonically non-shrinking across versions — once `T ∈ BridgeAlpha(λ)`, `T ∈ BridgeAlpha(λ')` for every later `λ' ≥ λ` — so every expansion is a conservative extension: an `@ffi` declaration that previously drew `W0816` only ever *loses* the warning on upgrade, never the reverse. Introducing any bridge-membership declaration form is itself such a change, never an incremental addition.
- **G3 — No third-party or link-time extension.** No third-party crate, stdlib helper, `@ffi` declaration, build script, edition, or linked object may add an element type to the alphabet. The set is closed **by construction**: Blink provides no surface syntax — no attribute, trait, keyword, manifest key, or registration API — by which membership could be declared. You cannot extend what has no extension point; this is a stronger guarantee than a rejection rule, and no diagnostic is reserved for an extension attempt (there is no construct to reject).

**Sealed user surface.** `Buf[T]` has no public methods. Specifically:

- No `.len()` (the length is read by bridge primitives only).
- No `.as_ptr()`, `.read(i)`, `.write(i, v)`.
- No public constructors. The only way to obtain a `Buf` is `libc.copy_to_buf(b)`, which returns a `Buf[U8]` tagged to the innermost enclosing `ffi.scope`. `scope.alloc_n[T](n)` returns a `Ptr[T]`, not a `Buf` (§9.1.3; see [`ffi-scope-tag-inference`](../decisions/ffi-scope-tag-inference.md), which amends this section's original decision).

**Lifetime.** A `Buf[T]` is freed when its enclosing `ffi.scope` exits. Its lifetime is lexical.

**Nameability — the V3 carve-out.** Whether `Buf` can be named in source depends on the syntactic context:

| Context | Naming `Buf[T]` |
|---|---|
| `@ffi.fn` parameter and return types | **Legal** |
| `@ffi.struct` field types | **Error `E0822`** (use `Ptr[T]`; §9.1.3) |
| Inferred `let` binding (`let b = libc.copy_to_buf(bs)`) | **Legal** (the type is computed by the typechecker, never written) |
| Annotated `let` / `var` binding (`let b: Buf[U8] = ...`) | **Error `E0822`** |
| Function parameter or return type in user Blink code | **Error `E0822`** |
| Struct field type in user Blink code | **Error `E0822`** |
| Generic parameter bound | **Error `E0822`** |

`E0822` fires on user-authored references to the name `Buf` outside `@ffi.fn` signatures. Help text directs the user to `libc.recv_bytes` / `libc.read_bytes` (for byte-payload syscalls), `rand.bytes(n)` (for random bytes) or `scope.alloc_n[T]` (for typed regions).

**Source-deterministic warning `W0816`.** When a `Buf[T]` appears in an `@ffi.fn` signature for a `T` outside the bridge alphabet, the compiler emits:

```
W0816: Buf[i32] declared in @ffi.fn signature; only Buf[U8] crosses the
       byte bridge in this version of Blink. The bridge alphabet is fixed
       by the compiler version and cannot be extended by a package, stdlib
       helper, edition, or build flag. For a typed scope-tied region use
       `scope.alloc_n[i32](n)` instead. See `blink doc bytes-bridge`.
```

`W0816` is **source-deterministic**: it depends only on `(source, language version)`, not on stdlib version, edition, or package semver. The bridge alphabet is the language-version-encoded set `BridgeAlpha(λ)` (§9.1.3.2 G1); stdlib helpers do not influence the warning. The message is self-contained and edition-invariant — it names the working path (`scope.alloc_n[T]`) inline and never says "wait for v2," because `scope.alloc_n[T]` is the answer indefinitely.

`W0816` is per-declaration suppressible with `@allow(W0816)`. Suppression at a binding-author's discretion is expected for vendored bindings that intentionally use a non-`U8` element type for typed-region work.

**Curated `libc.*_bytes` helpers — the primary user-facing API.** Most user code never names `Buf`. The recommended path is:

```blink
let bs = libc.recv_bytes(fd, 4096)?       // recv up to 4096 bytes from a socket
let entropy = rand.bytes(32)              // 32 CSPRNG bytes; mock_rand makes it fixed in a test
let chunk = libc.read_bytes(fd, 8192)?    // read up to 8192 bytes from any fd
libc.write_bytes(out_fd, chunk)?          // write raw bytes to a file/pipe/socket fd
```

These wrappers do **not** use the byte-bridge primitives. They are built on the sanctioned `Bytes → Ptr[U8]` pins (§9.1.3): a read binds `let mut buf = Bytes.zeroed(n)`, pins it with `with_mut_ptr` to receive into and returns `buf.slice(0, got)`; a write pins the caller's `Bytes` read-only with `with_ptr` and hands C a `const uint8_t*`. Each wrapper is a `@trusted(audit: K)` `pub fn`, so its pin closure is inside an FFI region (§9.1.1). Its audit record states what the compiler cannot check: C does not write through a `with_ptr` pointer, and the length passed to C matches the buffer. `copy_to_buf` / `copy_from_buf` / `copy_from_buf_n` are reserved **exclusively** for the sealed-`Buf` path (where the user can never name `Buf`); the curated wrappers never call them. The boundary is *user-owned `Bytes` (→ `with_ptr`)* vs *unnameable sealed `Buf` (→ bridge primitives)*, not reads-vs-writes.

##### 9.1.3.3 The v1 `libc.*_bytes` minimum set (A2 ship gate)

Decided by panel deliberation [`libc-bytes-wrapper-coverage`](../decisions/libc-bytes-wrapper-coverage.md). Resolves the A2 ship gate flagged in §9.1.3.2 — the `libc.*_bytes` family is the primary user-facing surface, so v1 must ship a coherent minimum set or users are stranded at the sealed bridge with no power-user fallback.

**The ratified v1 set is exactly these four wrappers** (the four base-shape direction × domain quadrants — file/socket × read/write):

```blink
fn read_bytes(fd: Int, max: Int) -> Result[Bytes, Errno] ! IO.Read, FS.Read, Net.Connect, Net.Listen, State
fn recv_bytes(fd: Int, max: Int, *, flags: MsgFlags = MsgFlags.NONE) -> Result[Bytes, Errno] ! Net.Connect, Net.Listen, State
fn write_bytes(fd: Int, data: Bytes) -> Result[Int, Errno] ! IO.Print, IO.Log, IO.Eprint, FS.Write, Net.Connect, Net.Listen, State
fn send_bytes(fd: Int, data: Bytes, *, flags: MsgFlags = MsgFlags.NONE) -> Result[Int, Errno] ! Net.Connect, Net.Listen, State
```

Each member ships at v1; the set **blocks the v1 release**.

**Random bytes are not a `libc` member.** A program that needs random bytes calls `rand.bytes(n)` (§4.4.7). `Rand` is the effect of random bytes, and a `with mock_rand(...)` handler makes the bytes fixed in a test. A `libc` wrapper for `getentropy` would be a second path to the same bytes, and a handler could not see it. For a key, a salt or a token, call `crypto.random_bytes(n)` (§4.4.12): it reads the operating system, and no handler replaces it.

```blink
let entropy = rand.bytes(32)    // 32 CSPRNG bytes; mock_rand makes it fixed in a test
```

**The rows.** `read_bytes` and `write_bytes` take any fd, so each takes the union of the rows of the calls that can make its fd (*fd-Table and Process-Control Calls — Which Row*, §9.1). A read can get its fd from standard input (`IO.Read`), from a file (`FS.Read`), from a socket (`Net.Connect`, `Net.Listen`) or from `pipe`, `memfd_create` or `socketpair` (`State`). A write can get its fd from standard output and standard error (`IO.Print`, `IO.Log`, `IO.Eprint`), from a file (`FS.Write`), from a socket or from `State`. `recv_bytes` and `send_bytes` take only socket fds, and a socketpair fd is `State`. Each row lists leaves, never the parent `Net`.

```blink
fn pump(src: Int, dst: Int) -> Result[Int, Errno] ! IO.Read, FS.Read, IO.Print, IO.Log, IO.Eprint, FS.Write, Net.Connect, Net.Listen, State {
    let chunk = libc.read_bytes(src, 4096)?
    libc.write_bytes(dst, chunk)
}

fn read_config(fd: Int) -> Result[Bytes, Errno] ! FS.Read {
    libc.read_bytes(fd, 4096)    // E0500: `read_config` does not declare `IO.Read`, `Net.Connect`, `Net.Listen`, `State`
}
```

A caller that holds only the row of its own fd kind calls a decl of its own, one decl per fd kind, as the fd-table rule allows. Splitting a binding by maker, for example `c_read_file ! FS.Read` next to `c_read_socket ! Net.Connect, Net.Listen`, stays allowed. It is not required.

The `std.io` function `read_fully` loops over `read_bytes`, so it takes the row of `read_bytes`: `pub fn read_fully(fd: Int, n: Int) -> Result[Bytes, Errno] ! IO.Read, FS.Read, Net.Connect, Net.Listen, State`.

**The wrappers call C directly.** Every `std.libc` wrapper is one call into C. It does not go through an effect operation, and no handler intercepts it (§4.5). A test that wants a path it can mock uses the effect operations: `rand.bytes(n)` for random bytes, `fs.read(path)` for a file, `tcp_read` for a socket.

**Directional return-typing rule (normative).** The actual byte count is always carried *in the return type*, never out-of-band:

- **Bytes-out** (`read_bytes`, `recv_bytes`) → `Result[Bytes, Errno]`, where the returned `Bytes.len()` *is* the syscall's reported count (`slice(0, got)`). A short read is success with a shorter `Bytes`; only a `-1`/errno return is `Err`.
- **Bytes-in** (`write_bytes`, `send_bytes`) → `Result[Int, Errno]`, where the `Int` is the count actually written. Short writes are normal and surfaced as `Ok(n < data.len())` — the caller must loop; collapsing this to `Result[(), Errno]` would be unsound for the partial-write contract.

**`recv_bytes` / `send_bytes` take `flags` as a trailing keyword argument** of type `MsgFlags` (§9.1.3.4), with the default `MsgFlags.NONE`. A call that omits `flags` behaves as `flags = 0`, so the examples above do not change. The keyword is part of the v1 signature: labels are call-site sugar, so adding the parameter after v1 would change the function-value type. No separate flagged name (such as `recv_flags_bytes`) exists or will be added.

**Error type.** Every member returns `Result[_, Errno]`, where `Errno` is a newtype over the OS errno `Int`: a one-field struct, `type Errno { code: Int }`, nominally distinct from `Int` (§3.4 *Newtypes*). The field `e.code` reads the number, and named errno constants exist, so callers match on errno meaningfully rather than on a bare `Int`, and so a `write`'s two return arms (count-written vs errno) are nominally distinct. A rich variant `IoError` hierarchy is **not** part of this gate — it is a separate post-v1 task, layered additively on `Errno` (e.g. `.kind()`) without changing any wrapper signature. `Errno` is domain-neutral; a file read's `ENOSPC` is *not* typed as a network error.

**Naming law (normative).** Every `libc` byte-moving syscall wrapper conforms to a fixed shape, so the family is name-predictable and post-v1 additions are mechanical rather than designed:

- **Name** = `libc.<posix_syscall_name>_bytes` (e.g. `recvfrom` → `recvfrom_bytes`, never `recv_from_bytes`).
- **Arguments** = POSIX C argument order. The `(void* buf, size_t len)` pair is replaced in place by `max: Int` (reads) or `data: Bytes` (writes; length is `data.len()`, never passed explicitly). `flags` is always the trailing keyword `*, flags: MsgFlags = MsgFlags.NONE`, exempt from C order.
- **Return** = `Result[Bytes, Errno]` (Bytes-out) or `Result[Int, Errno]` (Bytes-in), bound to direction — a write may not be typed `Result[Bytes, Errno]`. A non-buffer out-parameter moves into the success value as a tuple after the `Bytes` or count, in C order. A pointer-typed out-parameter that may be empty is `Option` (e.g. `recvfrom_bytes` → `Result[(Bytes, Option[SockAddr]), Errno]`).
- **Effect** = the union of the rows of the calls that can make the fd (the fd-table rule, applied to every maker). A wrapper over an fd-generic call takes that union, in leaves.
- **Mechanism** = `Bytes.with_mut_ptr` (reads) or `Bytes.with_ptr` (writes), never the byte-bridge primitives.

The law governs only the *shape* of a wrapper; it is not a license to auto-add wrappers (see growth governance below). Syscalls that cannot conform — vectored I/O (`readv`/`writev`, which need an `iovec[]` array), `recvmsg`/`sendmsg` (`msghdr`), or any surface requiring a non-`Bytes` buffer shape — are **out of scope of the law** and must not be forced into a `*_bytes` wrapper; they get their own deliberated API.

**Deferred, with the reason recorded** (so the line is defensible, not arbitrary):

- ~~`recvfrom_bytes` / `sendto_bytes`~~ — **resolved** by the UDP gate (§9.1.3.4), which adds `SockAddr` and a `std.net` datagram caller.
- `pread_bytes` / `pwrite_bytes` — positional variants add only an `off_t` argument over `read`/`write` (same buffer-fill shape, no new crossing) and have no demonstrated v1 caller. They ship under the demonstrated-demand gate.
- `readv_bytes` / `writev_bytes` — vectored I/O needs an `iovec[]` bridge that has not been designed and is excluded by the naming law.

**Growth governance.** A `libc.*_bytes` wrapper is added beyond the v1 set only on **demonstrated high-frequency Bytes-in/Bytes-out usage where the allocate-before-call asymmetry makes `scope.alloc_n[T]` ergonomically prohibitive** — never as a default for every `uint8_t*` C function, and never speculatively ahead of a real caller. Any addition must conform to the naming law above.

**`read_fully_bytes` is not a `libc` member.** Reading exactly `n` bytes (looping over `read_bytes` until `n` or EOF) is a derived combinator with no syscall and no bridge crossing of its own; it lives in `std.io` as ordinary Blink (`std.io.read_fully`), preserving the "`libc.*` is exactly one syscall, 1:1" invariant that keeps the `libc` surface auditable. It ships at v1 (a hard, gate-coupled deliverable — `read_bytes` alone is a short-read footgun), and the `read_bytes` doc/hover **must** cross-reference it: "`read_bytes` may return fewer than `max`; for read-until-`n` use `std.io.read_fully`."

**File descriptor 0 and `io`.** The `io` read operations (§4.4.9) can hold bytes that file descriptor 0 has already given. After any `io.read_*` call, the order of the bytes that `libc.read_bytes(0, ..)` or `std.io.read_fully(0, ..)` returns is not specified. A program reads standard input through `io` or through file descriptor 0, not both.

**Audit category.** `blink audit` reports a `bytes-bridge` category with three subcategories:

- `bridge-call` — call sites of `copy_to_buf` / `copy_from_buf` / `copy_from_buf_n` (the sealed-`Buf` path).
- `buf-mention` — any source mention of `Buf` (legally, inside `@ffi.fn` signatures).
- `byte-pin` — `Bytes.with_ptr` and `Bytes.with_mut_ptr` call sites (the `libc.*_bytes` family's crossings, both read-side and write-side pins).

A single `blink audit bytes-bridge` query therefore returns *every* raw-byte crossing in a module — sealed-`Buf` copies and `with_ptr` / `with_mut_ptr` pins alike — with no direction asymmetry. CI may use `blink build --no-unaudited-bridges` to require every `bytes-bridge` subcategory entry outside `lib/std/` to be approved by `blink audit approve`.

A curated `*_bytes` wrapper **must keep its `@ffi` syscall call inline inside the `with_ptr` or `with_mut_ptr` closure body** — the closure-lexical no-grow / no-escape check (§9.1.3.1) is syntactic and does not descend into helper functions, so factoring the call out would defeat the `E0814`/`E0815`/`E0817` pin guarantees.

**Doc / LSP.** `blink doc` and the LSP hover for `Buf[T]` render a fixed banner, followed by the value's tag as `(scope: name)` when hovering a value:

> **Opaque, scope-tied, bridge-only.** Bridge alphabet (v1): `{U8}`.
> `Buf[T]` is a buffer freed with its `ffi.scope`, used by FFI bridge primitives.
> User code should prefer `libc.*_bytes` helpers; for typed regions, use `scope.alloc_n[T]`.
> See `blink doc bytes-bridge`.

The `bytes-bridge` doc page (`blink doc bytes-bridge`) is the single canonical explainer for the byte bridge, and the `W0816` and `E0822` diagnostic explain-texts both deep-link it. It answers, in order: (1) most code never names `Buf` — use `libc.recv_bytes` / `read_bytes`, or `rand.bytes(n)` for random bytes; (2) `Buf` is bridge-only and `U8`-only, fixed by the compiler version; (3) for a typed region use `scope.alloc_n[T]`.

**Machine-queryable alphabet — one constant, three projections.** The bridge alphabet has exactly one normative definition: the set that `W0816` consults. Every reporting surface shows that same set, so the surfaces cannot differ:

1. **`blink --version --json`** — the normative machine surface, for CI and humans:

   ```json
   {
     "compiler": "0.3.0",
     "stdlib": "0.3.0",
     "bridge_alphabet": ["U8"],
     "bridge_alphabet_extensible": false
   }
   ```

   A CI pipeline pins the alphabet in one line — `blink --version --json | jq -e '.bridge_alphabet == ["U8"]'` — and fails the build if a toolchain upgrade ever silently widened it.

2. **`llms.txt` `language:` stanza** — a derived view for AI agents reading the offline doc bundle (§8.16.4), so a tool generating an `@ffi.fn` knows which `T` are bridge-legal without trial-and-error:

   ```
   language:
     bridge_alphabet: [U8]              # T legal in Buf[T] through byte-bridge primitives
     bridge_alphabet_extensible: false
     bridge_diag: W0816                 # fires on any other T in @ffi.fn/@ffi.struct
   ```

3. **`W0816` firing set + help text** — the at-the-caret surface for the binding author.

##### 9.1.3.4 The UDP gate: `recvfrom_bytes`, `sendto_bytes`, and `MsgFlags`

Decided by panel deliberation [`udp-gate-sockaddr-flags`](../decisions/udp-gate-sockaddr-flags.md). Resolves the UDP gate that §9.1.3.3 deferred. The `std.net` caller and the `SockAddr` type are specified in §4.4.6.

```blink
fn recvfrom_bytes(fd: Int, max: Int, *, flags: MsgFlags = MsgFlags.NONE) -> Result[(Bytes, Option[SockAddr]), Errno] ! Net.Connect, Net.Listen, State
fn sendto_bytes(fd: Int, data: Bytes, dest: SockAddr, *, flags: MsgFlags = MsgFlags.NONE) -> Result[Int, Errno] ! Net.Connect, Net.Listen, State
```

Both follow the naming law of §9.1.3.3: the peer address is a non-buffer out-parameter, so it follows the `Bytes` in the success tuple, and it is `Option` because the kernel may return no address.

**`MsgFlags` (normative).** `MsgFlags` is the type of the `flags` argument of `recv_bytes`, `send_bytes`, `recvfrom_bytes` and `sendto_bytes`. It is declared `pub opaque type MsgFlags` (§2.12.2): it has no public constructor and no public field.

- The only values are the named constants. This gate ratifies two: `MsgFlags.NONE` (no flags) and `MsgFlags.PEEK` (read a datagram without removing it from the queue). Each is a type-scoped constant (`pub const MsgFlags.NONE = ...`, §2.12.3), so it is a const expression (§2.21) and legal as a keyword default.
- The bits inside `MsgFlags` use **Blink's** numbering, not the platform's. A named constant has the same meaning on every platform.
- The wrapper checks the bits before the syscall. A bit that is not a ratified constant returns `Err(Errno { code: ERR_INVAL })` on every platform, and the syscall does not run. A native value never reaches the kernel as a native flag.
- `MsgFlags` has no `|` operator yet. The bit-or implementation ships with the second ratified constant that can combine with `PEEK`. A `|` expression is a trait call, so it is not a const expression (§2.21). A combined default is declared as its own constant.
- New constants (for example `DONTWAIT`, `WAITALL`) are added under the growth gate of §9.1.3.3. Each addition is one constant, and it does not change the meaning of any existing call.
- User code cannot write `MsgFlags(n)` or `MsgFlags { bits: n }`; either is a compile error (E1003, §2.12.2).

```blink
let head = libc.recv_bytes(fd, 16, flags: MsgFlags.PEEK)?   // peek at the header
let (pkt, peer) = libc.recvfrom_bytes(fd, 1500)?            // peer: Option[SockAddr]
libc.recv_bytes(fd, 16, flags: 0x40)                        // error: expected MsgFlags, found Int
```

**Datagram semantics (normative).**

- The returned `Bytes.len()` is `min(rc, max)`, where `rc` is the count the syscall returned. This also holds when a platform reports the full datagram length (Linux `MSG_TRUNC`).
- A 0-length result from `recvfrom_bytes` is an empty datagram, not end-of-file.
- A datagram larger than `max` is truncated without an error. Code that must detect truncation uses a larger `max`; `recvmsg` stays out of the scope of the naming law.
- The peer is `None` when the kernel returns no address, or returns an address of a family that `SockAddr` does not model (for example `AF_UNIX`). `None` is not an error.
- `SockAddr` is not a C struct in any `@ffi` signature. `sendto_bytes` takes a `SockAddr` for `dest`.
- These wrappers take the row of `recv_bytes` and `send_bytes`: `! Net.Connect, Net.Listen, State`. A UDP socket is a socket, and the fd-table rule gives a `socketpair` fd `State`. A caller must hold those leaves (§4.3). The `byte-pin` audit category reports them.

#### Static layout assertions

For every `@ffi.struct` declaration, `blink build` and `blink test` check that the size of the struct and the offset and size of each field match the named C struct in the header, on the target of the build. If they differ, the build stops with `ForeignStructMismatch` (E0862), exit `1`. No unit compiles. `blink check` reads no header and reports nothing.

One code covers five kinds. The message names the kind, the struct, the field when the kind has one, and the target triple:

| Kind | The C test finds | Message ends with |
|------|------------------|-------------------|
| NoName | the header declares no complete struct tag and no complete typedef name `name:` | the name that `name:` gives |
| NoField | the C struct has no field of that name, or the field is a bit-field | the field name |
| Offset | the field is at another offset in C | the C offset and the Blink offset |
| FieldSize | the field has another size in C | the Blink size, for example "`I32` is 4 bytes" |
| StructSize | the struct has another size in C | the C size and the Blink size |

The report has these rules:

- The primary span is the `@ffi.struct` line. For NoField, Offset and FieldSize, a secondary label marks the Blink field. The message names the field in words, so a tool that shows only the primary span still shows it. The JSON form (§8.6) holds the kind, and holds the Blink field as a `related` location.
- Each mirror gets one report: the first check that fails, in this order: NoName, then each field in declaration order (NoField, Offset or FieldSize), then StructSize. A wrong field moves the fields after it, so a later report would only repeat the first. One run reports every bad mirror.
- The target triple is in the message, because the same mirror can pass on one target and fail on another (for example under `--target aarch64-linux-gnu`).
- The test reads only pass or fail. The kind and the field are the same under gcc 13 or later, clang and `zig cc`. `tcc` is not a supported C compiler (§9.1, *The prototype test*).
- The help for NoName says to check `name:`, and that a C type with no visible fields is an `@ffi.opaque` (*`@ffi.opaque`*). The help for a field that C does not have says that it shows as an Offset or StructSize kind when the missing field moves the fields after it.

```blink
@ffi.struct(header: "time.h", name: "timespec")
type Ts { tv_sec: I64, tv_nsec: I64 }       // passes on x86_64-linux-gnu

@ffi.struct(header: "time.h", name: "timespec")
type TsSmall { tv_sec: I64, tv_nsec: I32 }
// blink build: error[ForeignStructMismatch] (E0862) at the @ffi.struct line
//   `@ffi.struct` `TsSmall` does not match C struct `timespec` on x86_64-linux-gnu:
//   FieldSize: field `tv_nsec` has another size in C (`I32` is 4 bytes)

@ffi.struct(header: "time.h", name: "timespec")
type TsExtra { tv_sec: I64, tv_nsec: I64, extra: I64 }
// blink build: error[ForeignStructMismatch] (E0862) at the @ffi.struct line
//   `@ffi.struct` `TsExtra` does not match C struct `timespec` on x86_64-linux-gnu:
//   NoField: C struct `timespec` has no field `extra`, or `extra` is a bit-field

@ffi.struct(header: "time.h", name: "timespek")
type TsTypo { tv_sec: I64, tv_nsec: I64 }
// blink build: error[ForeignStructMismatch] (E0862) at the @ffi.struct line
//   `TsTypo` names `timespek`, but `time.h` declares no complete struct tag and no
//   complete typedef name `timespek` on x86_64-linux-gnu
//   help: check the spelling of `name:`; a C type with no visible fields is an `@ffi.opaque`
```

The layout test proves size and offset only. It does not prove the sign of an integer, whether a field is a float or an integer, or the type that a pointer points to. A mirror whose fields have the right sizes and offsets but the wrong kind of type builds:

```blink
@ffi.struct(header: "time.h", name: "timespec")
type TsFloat { tv_sec: I64, tv_nsec: Float }    // builds: both fields have the C size and offset
```

An author checks those parts with `blink audit`, not with this test.

The C compiler is the authority for the C ABI. The headers used at user-build time can differ from the layout in the `@ffi.struct` declaration (libc version bump, cross-compile platform mismatch, BSD vs glibc). The layout check finds this before linking.

The layout check requires `[native-dependencies].headers` to point at the canonical headers:

```toml
[native-dependencies]
poll = { system = true, headers = ["poll.h"] }
```

When `[native-dependencies].headers` is missing, the compiler emits `W0812: @ffi.struct declared without canonical header — layout drift will not be detected`. Under `--strict-struct-layout` (default-on for `@ffi` modules), W0812 is escalated to an error.

#### γ-doctrine: curated `std.libc.*` is the recommended path

User code should reach for stdlib first:

- `std.libc.poll(fds: List[Pollfd], timeout_ms: Int) -> Result[List[Pollfd], Str] ! IO.Read, IO.Print, IO.Log, IO.Eprint, FS.Read, FS.Write, Net.Connect, Net.Listen, State, Time.Sleep`
- `std.libc.recvfrom_bytes(fd: Int, max: Int, *, flags: MsgFlags = MsgFlags.NONE) -> Result[(Bytes, Option[SockAddr]), Errno] ! Net.Connect, Net.Listen, State`
- `std.libc.sigaction(...)` — etc.

**The row of `poll`.** `poll` takes any fd, so it takes the read union and the write union of the fd-table rule. It also takes `Time.Sleep`, because `poll` blocks for up to `timeout_ms` milliseconds. A `mock_clock` handler (§8.10.3) does not shorten that wait: the wait is in the kernel, and the mock clock does not make `poll` return sooner. `poll` with `timeout_ms: 0` still takes `Time.Sleep`, because the row names what the call can do and not what one call does.

```blink
fn wait_ready(fds: List[Pollfd]) -> Result[List[Pollfd], Str] ! IO.Read, IO.Print, IO.Log, IO.Eprint, FS.Read, FS.Write, Net.Connect, Net.Listen, State, Time.Sleep {
    libc.poll(fds, 250)    // blocks up to 250 ms, with or without a mock clock
}
```

`@ffi.struct` is the implementation primitive used inside `std.libc.*`. User-defined `@ffi.struct` outside stdlib is **discouraged but not banned**. `blink audit` reports a `user-defined @ffi.struct count` metric per project. If, within 12 months of v1 ship, the registry shows >50 distinct user-defined `@ffi.struct` types across third-party projects (or 5+ projects vendoring functionally-equivalent `@ffi.struct` declarations for the same syscall family), the panel reconvenes to consider stdlib expansion of `std.libc.*` to absorb them.

For C surfaces β cannot reach (varargs, signal handlers, glibc-version-conditional dispatch, packed structs, bitfields, unions, alignment overrides), `blink shim init` scaffolds a vendored C source file, its header, the `[native-dependencies]` registration and a Blink wrapper file. This is the third tier — used after `std.libc.*` and `@ffi.struct` are both inadequate.

**The scaffold is not audited.** No one has reviewed a new stub, so `blink shim init` writes no `@trusted` on the binding, and it does not create or change `audits.toml`. The binding is an ordinary unaudited `@ffi` fn. `blink shim init mylib` writes this `src/mylib.bl`:

```blink package=nativelibs
@ffi("mylib", "mylib_hello")
fn raw_mylib_hello() -> I32 ! ()

pub fn mylib_hello() -> Int {
    raw_mylib_hello().to_int()
}
```

`blink check` reports W0800 and the `ZeroArgPureForeign` lint at the binding, and no error, so the author can build and test the C before the review. `blink audit --require-all` fails until the review is recorded:

```
$ blink check src/mylib.bl
warning[ZeroArgPureForeign]: foreign function `raw_mylib_hello` has no params and the row `! ()`
  ...
warning[W0800]: unaudited foreign function
  ...
ok: src/mylib.bl
$ echo $?
0
$ blink audit --require-all > /dev/null
$ echo $?
1
```

**The printed review steps.** The command prints how to record the review. The steps come after the steps that write the C and correct the signature and the effect row, because a pin does not cover the C source. The `K` in the steps is the shim name in upper case plus `-1`, so the author replaces only the claim text, and two shims do not share a record:

```
Next steps:
  1. Implement vendor/mylib.c and vendor/mylib.h.
  2. Make the signature and effect row in src/mylib.bl match the C code.
  3. Check the binding against the C code, then record the review:
       add to audits.toml:        [MYLIB-1]
                                  claim = "<why this holds>"
       add to raw_mylib_hello:    @trusted(audit: "MYLIB-1")
       run:                       blink audit pin MYLIB-1
```

The words of the steps are not fixed. What is fixed is that the review comes last, how `K` is made, and the bulk form of the pin command. `MYLIB-1` is an example for the author, not a required format, and the command does not check whether it is free. If `audits.toml` already has a record `MYLIB-1`, the author picks another name: a bulk pin under a shared `K` also pins items that this review did not cover. The pin step is the bulk form, so it still works after the author renames `raw_mylib_hello` or adds bindings to the shim:

```
$ blink audit pin MYLIB-1
claim    mylib_open returns a new handle or null; mylib_close frees it once
pinned   mylib.raw_mylib_close
pinned   mylib.raw_mylib_open
```

#### Diagnostic codes added by §9.1.3

| Code | Class | Meaning |
|------|-------|---------|
| `E0812` | error | `@ffi.struct` field uses a type that is not FFI-compatible |
| `E0813` | error | `offset(i)` called on singleton `alloc[T]()` result |
| `E0814` | error | call to a *grows* method (§3.2.3 *Bytes*) on `Bytes` inside its `with_ptr` or `with_mut_ptr` closure body |
| `E0815` | error | pinned `Bytes` passed as argument inside its `with_ptr` or `with_mut_ptr` closure body |
| `E0817` | error | `Bytes` ↔ `Ptr[U8]` cast or `as_ptr` use in user code (use `with_ptr`, `libc.copy_to_buf`, or `libc.copy_from_buf`) |
| `E0822` | error | `Buf` named in user Blink-typed code outside `@ffi.fn` signatures, including as an `@ffi.struct` field type (§9.1.3, §9.1.3.2) |
| `W0812` | warning | `@ffi.struct` declared without canonical header in `[native-dependencies].headers`; escalated to error under `--strict-struct-layout` (default-on for `@ffi` modules) |
| `W0816` | warning | `Buf[T]` declared in an `@ffi.fn` signature for `T` outside the v1 bridge alphabet `{U8}`; redirects to `scope.alloc_n[T]` (§9.1.3.2). Per-decl suppressible with `@allow(W0816)`. |

`E0601` (existing) gains two sub-kinds for the scope-tag interactions raised by `Ptr` aliasing across `ffi.scope` boundaries. Both are defined by the inferred scope tags of §9.1.1, *Scope tags*:

- `E0601 (value-escape)`: a `Ptr[T]` value, or a closure that uses the scope binder, escapes its allocating `ffi.scope`.
- `E0601 (tag-mismatch)`: a scope-tagged Ptr/Buf stored, by write, assignment, capture, effect argument, or a call beside a pointer-holding argument, into a cell whose scope it does not enclose. (A value of any pointer-bearing type counts as a Ptr here.)

Diagnostic codes `W0811` (init-flow analysis), `W0813` (zero-len Buf), and `E0818` (endian-tag tracking) considered during deliberation are **not** shipped — see decision rationale.

### 9.1.4 Opaque FFI handle types (`@ffi.opaque`)

Section 9.1.1 gives `Ptr[Void]` for opaque C pointers, and §9.1.3 gives `@ffi.struct` for C records whose layout is fully known. Neither models a handle whose C type is **incomplete on the Blink side** — `sqlite3*`, `sqlite3_stmt*`, a `FILE*`, an OpenSSL `SSL_CTX*` — that must also **flow through ordinary non-FFI Blink code** (struct fields, wrapper functions, bindings). `Ptr[Void]` cannot: it is E0811-gated so it may not leave an `@ffi`/`@trusted` context, and it is non-nominal — every opaque handle collapses to the one type `Ptr[Void]`, so `sqlite3*` and `sqlite3_stmt*` become interchangeable. `@ffi.struct` cannot: an incomplete C type has no layout to mirror. This subsection is the resolution of that gap, decided by panel deliberation [`opaque-ffi-handles`](../decisions/opaque-ffi-handles.md) (6-0).

#### `@ffi.opaque` — declaring an opaque C handle

```blink
@ffi.opaque(header: "sqlite3.h", name: "sqlite3")
type Sqlite3

@ffi.opaque(header: "sqlite3.h", name: "sqlite3_stmt")
type Sqlite3Stmt

@ffi.opaque(name: "sqlite3_blob")                       // ERROR E1134: `header` is missing
type Sqlite3Blob
```

```
error[E1134]: `@ffi.opaque` needs both `header` and `name`
 --> app/db.bl:7:1
  |
7 | @ffi.opaque(name: "sqlite3_blob")
  |            ^^^^^^^^^^^^^^^^^^^^^^ `header` is missing
  |
  = help: write `@ffi.opaque(header: "sqlite3.h", name: "sqlite3_blob")`
```

`@ffi.opaque(header, name)` declares a **bare nominal, arity-0** handle type that mirrors a named, possibly-incomplete C type. The type has **no body**: no fields, no variants, and no braces (*A Handle Type Has No Body*, below). `header` and `name` are both required, in every package, `lib/std` included. A missing `header` or a missing `name` is `AnnotationArguments` (E1134) at `blink check`, and the help prints the full form `@ffi.opaque(header: "h.h", name: "c_type")`. A `name` that starts with `blink_` is E0849 (§9.1, *A `blink_` Symbol Belongs to the Runtime*): the handle to a runtime-owned C type uses `@runtime` (*A Runtime-Owned Handle*, below). `header` is resolved against `[native-dependencies].headers` exactly as for `@ffi.struct` (§9.1.3). `name` is the C type the handle points at; the Blink type maps to the C pointer type `name *`. Because the pointee is incomplete, **no size or offset check applies** (the deliberate contrast with `@ffi.struct`, whose whole purpose is a known layout).

Each `@ffi.opaque` declaration is its own **nominal type**. `Sqlite3` and `Sqlite3Stmt` are distinct and never interchangeable, even though both are C pointers at the boundary — the nominal distinctness `Ptr[Void]` could not provide.

#### A Handle Type Has No Body

`@ffi.opaque` and `@runtime` apply the same rule. A handle type has no body. Braces after the name are a body, and a body is `UnexpectedAnnotation` (E1110) at the `{`. This holds for empty braces, for braces that hold only a comment, and for braces that hold fields or variants. A plain `type T {}` with neither annotation is not changed: it is a struct with no fields, and `T {}` builds one. The annotation removes that meaning. A handle type has no literal, so `A {}` is never a value of a handle type.

```blink
@ffi.opaque(header: "stdio.h", name: "FILE")
type A                                  // OK: no body

@ffi.opaque(header: "stdio.h", name: "FILE")
type B {}                               // ERROR E1110: empty braces are a body

@ffi.opaque(header: "stdio.h", name: "FILE")
type C {
    // the stream handle of libc
}                                       // ERROR E1110: a comment does not change this

@ffi.opaque(header: "stdio.h", name: "FILE")
type D { fd: Int }                      // ERROR E1110: a field is a body

@runtime("blink_x")
pub type E {}                           // ERROR E1110: the same rule for `@runtime`

type M {}                               // OK: plain type; a struct with no fields
```

```
error[E1110]: `@ffi.opaque` does not apply to a type with a body
 --> app/io.bl:4:8
  |
4 | type B {}
  |        ^ a handle type has no body
  |
  = help: write `type B`
```

The help names the exact text: `type B`. When the braces hold a comment, the help says to move the comment above the annotation and keeps its text. When the body holds a field and the C type has a layout that Blink knows, the help also points to `@ffi.struct` (§9.1.3). `blink fix` and the language server apply the help: they remove the braces, and they move a comment above the annotation with its text unchanged. `blink fmt` does not rewrite the braces. It leaves a type that has the error as it is, and does not change a plain `type M {}`.

```blink
// before `blink fix`
@ffi.opaque(header: "stdio.h", name: "FILE")
type C {
    // the stream handle of libc
}

// after `blink fix`
// the stream handle of libc
@ffi.opaque(header: "stdio.h", name: "FILE")
type C
```

A literal of a handle type is also refused, as *Construction — sealed to the FFI boundary* says below:

```blink
@ffi.opaque(header: "stdio.h", name: "FILE")
type A

fn make() -> A {
    A {}                                // ERROR: a handle type has no literal
}
```

#### Flows freely in non-FFI code — containment stays syntactic

An `@ffi.opaque` type **is not a `Ptr[T]`**, so E0811 (`PtrOutsideFFI`) never applies to it. It flows through ordinary Blink code like any nominal type — struct fields, function parameters and returns, `let` bindings — with no `@trusted` and no capability gate:

```blink
pub type Connection {
    db: Sqlite3,
}

// ordinary Blink code — no @ffi, no @trusted: `Sqlite3` is not a `Ptr`
pub fn table_count(conn: Connection) -> Int {
    count_tables(conn.db)   // holds and passes the handle freely
}
```

This does **not** relax E0811. The rule is unchanged — "a `Ptr[T]` may appear only inside an `@ffi`/`@trusted` context" — and remains statable purely syntactically. An opaque handle is simply not a `Ptr[T]`; its E0811-exemption is *by construction of a distinct declared type*, not a carve-out in the gate. (The rejected alternative — narrowing E0811 to exempt `Ptr[Void]` itself — would have kept the raw-pointer surface `.addr()`/`==` reachable from non-FFI code and left every handle collapsed to one type; see the decision rationale.)

#### Inert — no operations

An `@ffi.opaque` type has **no methods and no operations**. There is no `.deref()`, `.addr()`, `.offset()`, field access, arithmetic, or `==`. The only things you can do with a handle are hold it, pass it, return it, and store it in a field. It carries no readable value — its C type is incomplete. A method access is rejected by the ordinary "no method on `<Type>`" diagnostic; a field access is rejected by the general field-existence diagnostic E0525 (`NoSuchField`), because an opaque handle is a bodiless nominal type that declares zero fields, so every field access on it is provably absent from its declared shape. Neither diagnostic is dedicated to opaque handles — both are the ordinary nominal-type machinery applied to a type with no members. This inertness is **permanent and by construction**: the handle exposes zero raw-pointer surface to non-FFI code, which is exactly why it is safer than a `Ptr[Void]` in the wild.

#### Nullability — `Option[T]`, mapped to NULL

An `@ffi.opaque` handle is **non-null by the FFI-boundary contract**. Absence is modeled **only** by `Option[Sqlite3]`, and only where a C API makes NULL an observed outcome (a constructor or lookup that can fail) — the "Option must be earned" principle (§9.1.1, *Nullability*). Unlike `Ptr[T]`, an opaque handle has **no `.is_null()`** and **no null sentinel** (`null_opaque` / `Opaque[T]?` were considered and rejected as a second null channel). `Option` is the sole absence channel.

**`Option[Handle]` maps to a nullable C pointer.** At the FFI boundary, `None` is the C `NULL` pointer, and `Some(h)` is the non-null handle pointer. This holds for every `@ffi.opaque` type.

#### Construction — sealed to the FFI boundary

A handle value can be produced **only at the FFI boundary**: as the return value of an `@ffi` function, or by reading one out of a `Ptr` cell wherever a `Ptr[T]` may legally appear — an **FFI region** in the sense of E0811 (§9.1.1, *Pointer Operations* — an `@ffi`/`@trusted` body or a `with ffi.scope() as _ { }` block). The mint boundary is exactly that region set: it is not restated here, so the two cannot drift. There is no literal and no user-callable constructor; constructing or coercing an `@ffi.opaque` value from ordinary Blink code is rejected by the existing construction / type-mismatch diagnostics (no new error code). `Ptr[Sqlite3]` is a legal FFI inner type (it maps to `sqlite3 **`, the standard out-parameter shape), so a handle is minted by dereferencing the out-cell at the boundary:

```blink
// raw FFI binding — private, audited
@ffi("sqlite3", "sqlite3_open")
@trusted(audit: "DB-003")
fn raw_sqlite3_open(path: Ptr[U8], out: Ptr[Sqlite3]) -> Int ! FS.Read, FS.Write, FS.Delete

// safe wrapper — mints the opaque handle at the boundary
pub fn open(path: Str) -> Option[Connection] ! FS.Read, FS.Write, FS.Delete {
    with ffi.scope() as scope {
        let out = scope.alloc[Sqlite3]()          // Ptr[Sqlite3] out-cell — a sqlite3**
        let cstr = scope.cstr(path)
        let rc = raw_sqlite3_open(cstr, out)
        if rc != 0 { return None }
        Some(Connection { db: out.deref() })      // Ptr[Sqlite3].deref() -> Sqlite3, at the boundary
    }
}
```

`out.deref()` returns a bare `Sqlite3` (deref on a non-`Void` pointer is legal — E0825 rejects only `Ptr[Void]`, §9.1.1). Round-tripping a handle *back* to a raw pointer to hand to another C call is likewise confined to an FFI region (E0811, §9.1.1): you store the handle into a `Ptr` cell with `.write(h)`, and the C call takes the cell. The `.write` is the crossing. The C call that then takes the cell is an ordinary consume, which the declaration's audit record already covers. Because the handle has no `.addr()` in ordinary code, it cannot be fabricated or re-crossed outside the boundary.

#### A Runtime-Owned Handle — `@runtime` on a Bodiless Type

A handle to a C type that the Blink runtime defines, such as the TCP handle of `lib/std/net_tcp.bl`, has no header that a user can include. The compiler puts the runtime text into the C itself (§9.1, *A `blink_` Symbol Belongs to the Runtime*). So `lib/std` declares such a handle with `@runtime`, on a type with no body, and not with `@ffi.opaque`.

```blink
// lib/std/net_tcp.bl
@runtime("blink_tcp_handle")
pub type TcpHandle                                  // a runtime-owned C type, held as a pointer

@runtime("blink_tcp_handle_new")
fn tcp_handle_new(fd: Int) -> TcpHandle             // mints a `TcpHandle`

@ffi.opaque(header: "sqlite3.h", name: "sqlite3")   // a C library type: `@ffi.opaque`
pub type Sqlite3
```

A `@runtime` type has no body, and braces are a body (*A Handle Type Has No Body*, above): `@runtime("blink_x") pub type T {}` is E1110. A bodiless `@runtime` type is a pointer handle: a bare nominal type of arity 0, held as a pointer to the C type `blink_x`. These rules hold:

- **The `@runtime` gates apply.** Only `lib/std` may write it, and the symbol must start with `blink_`. Another package, or a symbol with another prefix, is `InvalidRuntimeBinding` (E0849), as for a `@runtime` fn (§9.1, *`@runtime` — The Runtime Bridge*).
- **The compiler emits no `#include` for it.** The runtime text in the C declares the type. There is no `header` argument and no header lookup, so E0859 does not apply.
- **No `@ffi` signature check applies.** The declaration is outside the signature rule, as a `@runtime` fn is (E0848 names `@ffi` declarations only).
- **Each type is its own nominal type.** Two `@runtime` handle types are never interchangeable.
- **It flows and it is inert as an `@ffi.opaque` handle is.** The rules *Flows freely in non-FFI code* and *Inert — no operations* above hold for it. It is not a `Ptr[T]`, so E0811 does not apply to it.

**Where a runtime handle value comes from.** The rule of *Construction — sealed to the FFI boundary* holds for a `@runtime` handle, with one more source. A value of a `@runtime` handle type comes only from:

- the return value of a `@runtime` fn; and
- a read from a `Ptr` cell wherever a `Ptr[T]` may legally appear, an FFI region in the sense of E0811 (§9.1.1, *Pointer Operations*), as for an `@ffi.opaque` handle.

There is no literal and no user-callable constructor. A user cannot write `@runtime`, so a user gets such a handle from a `lib/std` function that returns it. Code that builds or coerces the value anywhere else gets the existing construction and type-mismatch diagnostics. No new error code.

**`blink audit` leaves a runtime handle out.** A `@runtime` handle is not tagged `opaque-ffi-handle` (next subsection). It is part of the runtime ABI, as a `@runtime` fn is, and the runtime's own review covers it. The audit inventory lists the foreign code of the program, so it does not list the standard library internals that every program shares. This is on purpose.

#### Audit category `opaque-ffi-handle`

Every boundary crossing that produces or consumes an opaque handle is tagged with the `blink audit` category **`opaque-ffi-handle`**, so the FFI inventory (§9.1, *`blink audit`*) lists them alongside pointer allocations and `Raw()` sites. The tag covers `@ffi.opaque` handles only. A `@runtime` handle (*A Runtime-Owned Handle*, above) is not tagged. The audit records two kinds of crossing.

**Declaration records.** For each `@ffi` declaration, a parameter whose type contains `H` (defined below) is a **consume** crossing, and a return type that contains `H`, or a `Ptr` out-cell parameter whose pointee contains `H`, is a **produce** crossing. The audit records these once per declaration, not once per call. Passing a handle by value to an `@ffi` function is therefore not a body site: the handle is the C pointer, so nothing goes back to raw memory, and the call may sit in ordinary code.

**Body sites.** Inside an FFI region (§9.1.1, *Pointer Operations*), and only there:

- a **mint** (direction `produce`) is a `.deref()` or `.read()` that loads a value whose type is or contains an `@ffi.opaque` type `H`;
- a **round-trip** (direction `consume`) is a `.write(v)` that stores such a value.

A type **contains** `H` when it is `H`, `Option[H]`, or an `@ffi.struct` with a field whose type contains `H`, at any depth. Type aliases resolve first. The walk stops at `Ptr`: a `Ptr[H]` is a pointer, not a handle, so loading one is not a mint. The form of the receiver does not matter. A binder, a field projection `p.field`, an `.offset(i)` element, an index, a call result, and a `match` or `for` binder all count. A site that loads or stores more than one handle type gets one tag for each distinct `H`. (Today only the `H` case can occur: `Ptr[Option[H]]` is not a valid `Ptr` type (E0810, §9.1.1), and §9.1.3 does not allow an `@ffi.opaque` field in an `@ffi.struct`. The rule names the `Option` and struct cases so that a later change to those rules cannot open a gap in the audit.)

```blink
@ffi.opaque(header: "stdio.h", name: "FILE")
type CFile

@ffi("shim", "register_stream")
@trusted(audit: "P-2")
fn c_register(cell: Ptr[CFile]) -> Int ! IO   // declaration record: produce (out-cell)

pub fn hand_back(h: CFile) -> CFile ! IO {
    with ffi.scope() as scope {
        let cell = scope.alloc[CFile]()
        cell.write(h)             // round-trip: CFile stored into raw memory
        c_register(cell)          // no body tag: the declaration record covers it
        cell.deref()              // mint: CFile loaded from raw memory
    }
}
```

**Completeness.** The audit and E0811 share one region predicate, which is syntactic (§9.1.1). Whether a site loads or stores a handle is a type question, so the audit classifies each site from its checked type, not from the shape of the code. `blink audit` therefore typechecks the program first. If the program does not typecheck, the audit prints the type errors, says that it needs a program that typechecks, and exits non-zero; it does not print a partial inventory. The contract is exact: for every program that compiles, the audit tags every mint and round-trip site exactly once for each handle type, and tags nothing else. Because E0811 also covers function bodies (§9.1.1), no such site can compile outside a region, so none can slip the audit.

#### Choosing among the three FFI type mechanisms

| Mechanism | C shape | Flows in non-FFI code? | Nominal identity | Layout known |
|-----------|---------|------------------------|------------------|--------------|
| `Ptr[Void]` (§9.1.1) | `void *` | No — E0811-gated | No — all collapse to one type | n/a (opaque) |
| `@ffi.struct` (§9.1.3) | complete `struct` | via `Ptr[T]`, E0811-gated | Yes | Yes (size and offsets checked) |
| `@ffi.opaque` (§9.1.4) | incomplete type, held as `T *` | **Yes** — not a `Ptr` | **Yes** — one per declaration | No — incomplete by design |

Use `@ffi.opaque` for a named handle whose innards C hides from you and that your Blink code must carry around; use `@ffi.struct` when you own the layout and read fields; drop to `Ptr[Void]` only for a fully anonymous pointer that never leaves the `@ffi` region.

#### Diagnostic codes added by §9.1.4

**None.** This is a deliberate design point: an opaque handle reuses the ordinary nominal-type machinery end to end. A bad method access reuses the existing "no method on `<Type>`" and a bad field access reuses the general field-existence diagnostic E0525 (`NoSuchField`) — a bodiless handle declares zero fields — neither of which is opaque-specific; construction outside the boundary reuses the existing construction / type-mismatch diagnostics; a malformed `@ffi.opaque` declaration (a body, or a missing `header` or `name`) reuses the existing malformed-annotation diagnostics, and a missing `header` or `name` is E1134 in every package; a `@runtime` handle reuses E0849 and the same construction diagnostics. The only new artifact is the `blink audit` category `opaque-ffi-handle`. A dedicated code (`E0826`, *opaque handle constructed outside FFI*) was considered for the boundary-construction violation and deferred — the existing diagnostics carry the message, and adding a code remains available to the implementation if the reused error proves unclear in practice.

### 9.2 System Boundary — Runtime Validation

Inside Blink, contracts (`@requires`, `@ensures`) are verified statically by the SMT solver wherever possible. But at the edges of the system — HTTP handlers, CLI entry points, message consumers, gRPC endpoints — input arrives from the outside world. External input cannot satisfy `@requires` statically because the compiler has no control over what a client sends.

The compiler detects system boundary functions and **automatically inserts runtime validation** at these points. This is the one place where runtime contract checking is implicit rather than opt-in.

```blink fragment
import std.http.{Request, Response}

@requires(id > 0)
@requires(email.len() > 0)
pub fn create_user(id: Int, email: Str) -> Result[User, ValidationError] ! DB {
    // Inside here, id > 0 and email.len() > 0 are guaranteed
    // ...
}

// When called from an HTTP handler, the compiler inserts runtime checks:
pub fn handle_create_user(req: Request) -> Response ! IO, DB {
    let id = match (req.param("id") ?? "").parse_int() {
        Ok(n) => n
        Err(_) => return Response.bad_request("id must be an integer")
    }
    let email = req.query("email") ?? ""
    // Compiler inserts: runtime check that id > 0 and email.len() > 0
    // Violation returns a structured 400 error, not a panic
    let user = create_user(id, email)?
    Response.json(user)
}
```

How the compiler identifies system boundaries:

1. **HTTP handlers** — functions passed to `server.route()`, `server.get()`, `server.post()`, `Route.new()`, `Route.get()` or `Route.post()` (§4.4.2). The compiler marks these as boundary entry points at that call.
2. **`fn main()`** — the program entry point, when it processes `env.args()`
3. **Message consumers** — functions bound to queue/topic handlers via the messaging effect
4. **gRPC/RPC handlers** — functions exposed as service methods

At these boundaries, `@requires` violations are routed through the `Validation` effect (§4.4.2). The compiler generates `validation.contract_violation(param, constraint, value)` calls instead of panics. The default `Validation` handler returns a structured 400 JSON response:

```json
{
    "error": "validation_failed",
    "violations": [
        { "param": "id", "constraint": "id > 0", "value": "-1" }
    ]
}
```

Users can swap the validation handler via `with custom_handler { net.serve(server) }` to customize the response format (422, JSON:API, localized messages) without modifying handler code.

For internal function calls (Blink calling Blink), the compiler still attempts static proof. If it can prove the caller always satisfies the callee's `@requires`, no runtime check is emitted. If the outcome is Unknown, the callee gets the default runtime check at its entry (§3b.4).

### 9.3 Injection Safety — `Template[C]` Parameterized Queries

**Status: v1. Resolved by unanimous panel vote (3-0).**

Blink's universal string interpolation creates an injection risk when interpolated strings flow to databases, shells, or HTML renderers. The `Template[C]` type solves this at the type boundary without taint tracking.

**v1 mechanism:** Effect handle methods that execute interpreted strings accept `Template[C]` instead of `Str`. A template literal `t"..."` (§2.4.3) builds a `Template[C]`: the compiler decomposes it into literal parts and typed values — `{expr}` becomes a value the handler binds as a parameter, not string concatenation (§3b.5).

```blink
// Developer writes a template literal — a normal interpolated string with a `t` prefix:
fn get_user(id: Int) -> User? ! DB.Read {
    db.query_one(t"SELECT * FROM users WHERE id = {id}")
    // The handler receives parts ["SELECT * FROM users WHERE id = ", ""] and values [TemplateValue.Int(id)]
}

// Str → Template is a compile error:
let q: Str = "SELECT * FROM users WHERE id = {id}"
db.query_one(q)  // error[TemplateMismatch]: expected Template[DB], found Str
```

**Escape hatch:** `Raw(s)` with `s: Str` constructs a value of the marker type `Raw[Str]`, which bypasses parameterization for a single hole of a template literal. Folding a `Raw[Str]` into a template raises `RawBypassesParam`, an audit-gated warning: `@trusted(audit: K)` is its only suppression channel (see §9.1, *Audit-Gated Diagnostics*). See §3b.5 for the type rules.

```blink
// Auditable escape hatch for dynamic SQL:
db.query_one(t"SELECT * FROM {Raw(table)} WHERE id = {id}")
// WARNING: Raw() bypasses parameterization for {Raw(table)}
// Note: {id} is still safely parameterized
```

**Extensibility:** The phantom type `C` in `Template[C]` enables the same mechanism for shell commands (`Template[Shell]`), HTML templates (`Template[HTML]`), and other injection contexts. See §3b.5 for the full type specification.

See [DECISIONS.md](../DECISIONS.md) for the full deliberation record.

### 9.4 Information Flow Tracking (v2+ Roadmap)

**Status: v2+ roadmap. Deferred — `Template[C]` covers 95% of injection cases for v1.**

The eventual goal is taint tracking via effect provenance. Values originating from certain effects would carry their provenance through the program, and the compiler would enforce sanitization policies:

```blink fragment
import std.http.{Request, Response}

// FUTURE SYNTAX — not finalized
fn handle_query(req: Request) -> Response ! IO, DB {
    let user_input = req.query("q") ?? ""     // tainted: Net.Read
    // let results = db.query(user_input)      // ERROR: Net.Read value flows to DB.Write
    let sanitized = sql.escape(user_input)     // sanitized: taint cleared
    let results = db.query(sanitized)          // OK
    Response.json(results)
}
```

This requires tracking effect provenance on values — a significant type system extension that interacts with inference, generics, and the effect system. The design challenges:

- **Type inference interaction** — taint labels on values multiply the type space. Inference must track provenance without requiring manual annotation everywhere.
- **Performance** — provenance tracking must not impose runtime cost in production builds. It should be a compile-time-only analysis.
- **Granularity** — which effects produce tainted values? All of them? Only `Net`? Configurable per project?

This is deferred to v2+. The `Template[C]` mechanism in v1 covers the most critical injection cases (SQL, shell, HTML) at the type boundary. Full information flow tracking would catch additional categories (reflected XSS through non-handle paths, data flow between unrelated effects) but at significantly higher implementation cost.

---

## 10. Module System

This section resolves open questions 10.1 (module mapping), 10.3 (visibility), and partially 10.8 (FFI, covered in section 9).

### 10.1 File = Module, Directory = Package

A Blink source file is a module. A directory containing Blink files is a package. No ceremony required.

```
myapp/
  blink.toml           # project manifest
  src/
    myapp.bl         # module: myapp (package entry)
    auth/
      login.bl       # module: auth.login
      token.bl       # module: auth.token
      rate_limit.bl  # module: auth.rate_limit
    db/
      connection.bl  # module: db.connection
      queries.bl     # module: db.queries
```

The module name is derived from the file path relative to `src/`. The directory structure IS the package hierarchy. There is no `mod.bl` index file, no `__init__` file, no module declarations in a parent file. The path alone names a module: no annotation changes the name, and two files are never one module.

The file that declares `fn main` is an ordinary module. It takes its name by the same rule: from its path under `src/`. Any file under `src/` may declare `fn main`, and the file given to `blink build` or `blink run` keeps its path-derived name. So `src/main.bl` is the module `main`, a legal ordinary module, and the package entry is `src/<name>.bl` (§10.5 *Package Entry Resolution*). A file is one module however the build reaches it: the file given to `blink build` or `blink run` and an import of that file name the same module, with one copy of each module-level binding and one set of types.

A `fn main` takes no parameters in any module (§2.1), so the error is the same for the file alone and as an import:

```blink fragment
// src/helper.bl
pub fn main(n: Int) ! IO {        // error[MainTakesNoParameters]: rename it, for example `run`
    io.println("helper {n}")
}

// src/app.bl
import helper

fn main() {
    helper.main(3)
}
```

`blink check src/helper.bl` and `blink check src/app.bl` both report the error in `src/helper.bl`.

A sibling imports that file like any other module, selectively or by qualifier (intra-package cycles are allowed, §10.5 *Cycle Detection*):

```blink
// src/main.bl, given to `blink run src/main.bl`
import helper

pub fn shared() -> Int {
    7
}

fn secret() -> Int {
    42
}

fn main() {
    let n = helper.twice()
    io.println("{n}")
}
```

```blink
// src/helper.bl
import main

pub fn twice() -> Int {
    main.shared() * 2      // qualified access to module `main`
}

fn peek() -> Int {
    main.secret()          // error E1003 PrivateItemAccess: `secret` is private to module `main`
}
```

In `helper.bl`, `main` binds only the qualifier. The private `fn main` of module `main` is not in the scope of `helper.bl` (§10.2), so `main.shared()` is qualified access. `main.secret()` in `helper.bl` is `PrivateItemAccess` (E1003) on the item `secret` in module `main`. A bare use of a `pub` item of `main` that a selective import of `main` does not list is E1006, and its help offers the qualified form `main.x`, as for any module. If `helper.bl` also declares its own `fn main`, that declaration takes the qualifier's name: E1012 (§10.5 *Imported and Declared Names*).

A file outside `src/`, such as a script or a file under `tests/` or `examples/`, has no module name, and no file can import it. A diagnostic names such a file by its path. The file can still import its own package (§10.5 *Project root discovery*). A function in it can still carry a pin (§9.1 *Audit Records*). When an import does not resolve and its path matches a `.bl` file under the package root but outside `src/` (`import util` with only `examples/util.bl`), `ModuleNotFound` adds the help "files outside `src/` are not modules; move the file under `src/`". The help does not appear for any other unresolved import.

```blink
// src/myapp.bl; the package also has examples/util.bl and no src/util.bl
import util              // error E1200 ModuleNotFound
                         // help: files outside `src/` are not modules; move the file under `src/`
```

**Why file = module:** One file, one module, one namespace. No indirection. An AI agent looking at `auth/login.bl` knows immediately that it's the `auth.login` module. No configuration to parse, no module maps to resolve.

#### A File Cannot Rename Its Module

`@module` is removed. A file under `src/` has the module name its path gives, and nothing in the file changes it. A `@module(...)` annotation in a file is `error[InvalidModuleAnnotation]` (E1008), whatever its argument. This is the rule for removed syntax: the compiler does not read the argument. The span is the annotation. The help names the module that the file has.

```blink
// src/pg/util.bl
@module("pg")                  // error[InvalidModuleAnnotation]: `@module` is removed
                               // help: this file is module `pg.util`; delete the annotation
pub fn helper() -> Int { 1 }
```

The delete is machine-applicable only when the argument equals the last segment of the path of the file. In `src/pg.bl`, `@module("pg")` has the argument `pg`, which is the last segment, so the fix deletes it. In `src/pg/util.bl` the last segment is `util`, and the argument `pg` shows that the author wanted the items in module `pg`. The help there is not machine-applicable. It explains how to get that effect with a re-export, as below.

A directory can still have one file that stands for the whole directory. Name it as the directory and put it beside the directory, and let it re-export (`pub import`, *Re-exports*, below):

```
src/
  pg.bl           # module: pg
  pg/
    conn.bl       # module: pg.conn
    util.bl       # module: pg.util
```

```blink
// src/pg.bl
pub import pg.conn.{run}
```

```blink
// src/pg/conn.bl
import pg.util.{helper}

pub fn run() -> Int { helper() }
```

```blink
// src/pg/util.bl
pub fn helper() -> Int { 1 }       // must be `pub`: conn.bl is another module
```

```blink
// src/main.bl
import pg

fn main() {
    io.println("{pg.run()}")       // prints 1
}
```

A sibling file is another module, so `helper` must be `pub` for `pg.conn` to use it. There are two visibility levels (§10.2) and no level between them.

#### Imports

Imports are explicit. No auto-imports beyond the module prelude (§10.6), which provides all compiler-known types, constructors, and traits.

```blink
import auth                          // import the auth package
import auth.token                    // import a specific module
import auth.token.{Token, verify}    // import specific items
```

Namespace usage after import:

```blink fragment
import auth
import std.http.{Request, Response}

fn handle_login(req: Request) -> Response ! IO, DB, Crypto {
    let session = auth.login(req.email, req.password)?
    // ...
}
```

Or with specific item imports:

```blink fragment
import auth.{login, AuthError}
import std.http.{Request, Response}

fn handle_login(req: Request) -> Response ! IO, DB, Crypto {
    let session = login(req.email, req.password)?
    // ...
}
```

#### Qualified Access

After importing a module, you can access its `pub` items using `module.name` syntax:

```blink fragment
import auth
import std.http.{Request, Response}

fn handle_login(req: Request) -> Response ! IO, DB, Crypto {
    let session = auth.login(req.email, req.password)?
    let token = auth.issue_token(session)
    // ...
}
```

**Rules:**
- Qualified access works for functions (`auth.login()`), types (`auth.Token`), traits (`auth.Verifier`), and constants (`auth.MAX_RETRIES`). Enum variants use their type qualifier: `Role.Admin`, not `auth.Role.Admin`. This holds in a pattern too: `auth.Role.Admin` and `auth.Role.Admin { .. }` are E1007 (§3.5 *Module-qualified struct patterns*).
- Only the leaf module name is used as qualifier. `import std.semver` enables `semver.parse_version()`, not `std.semver.parse_version()`. For modules with the same leaf name, use aliases: `import legacy.auth as legacy_auth`. To keep bare names, put the alias between the path and the list: `import legacy.auth as legacy_auth.{Token}` (*Import Aliases*, §10.5).
- Selective imports do NOT restrict qualified access. `import auth.{login}` restricts bare `Token` but `auth.Token` still works. So a selective import binds its qualifier too: `import auth.{login}` binds `login` and `auth`, and `import auth as a.{login}` binds `login` and `a`.
- A whole-module import binds only its qualifier. If `import foo` and `import bar` both export `helper`, nothing collides: call `foo.helper()` or `bar.helper()`. Two imports that bind one name, bare name or qualifier, are E1005 (*Imported Names*, §10.5). A module-level declaration that takes a qualifier's name is E1012 (*Imported and Declared Names*, §10.5).
- A local binding hides a module qualifier for its scope. If `let auth = 5` is in scope, `auth.login()` is a method call on the integer, not a module-qualified call. Inside that scope `auth.y` resolves against the local binding only. There is no fallback to the qualifier, also when the local's type has no member `y`. Every local binding form in §2.2 *Local bindings* hides a qualifier this way. This is a shadow between nested scopes (§10.6 *Shadowing Rules*), so it is legal and gets no warning at the binding. A diagnostic that a hidden qualifier causes names the hidden module (§10.6 *Diagnostics that involve a shadowing name*).
- The name of a built-in handle (`io`, `fs`, `net`, `db`, `env`, `time`, `rand`, `crypto`, `process`) is the handle in every function, also when an import binds it as a qualifier, unless a local binding hides it. The qualifier still gives each type, trait and constant whose name starts with an uppercase letter: `time.Duration`, `process.SIGTERM`. It gives no other name: with `import std.process`, `process.signal_name(9)` is E0505. Write `import std.process.{signal_name}` or `import std.process as proc` (§3c.4 *The names of the built-in handles*).
- A listed name that equals its own qualifier hides the qualifier. In `import m.{m}`, the entry binds the name `m` to the item `m` of module `m` and binds `m` as a qualifier too. The item wins, as a local binding wins over a qualifier, so in that file `m` is the item and `m.x` is a member of the item, not an item of the module. This is not E1005, for every kind of item (fn, type, trait, const). Another entry in the file that binds the qualifier `m` is E1005 (*Imported Names*, §10.5). To reach both the item and the module, give the module an alias: `import m as k.{m}` binds `m` to the item and `k` to the module.
- A qualified trait or type name works in every slot that takes the bare name. The qualifier is the one that this section already gives: the import's leaf name or its alias. The spelling does not change scope or the orphan check. The orphan rule, impl lookup, duplicate-impl detection and bound checks test the resolved trait and the resolved type (§3.4 *Identity, not spelling, selects behavior*). These are the slots:
  - a bound (`U: lib.Tr`) and a `where` constraint (`where U: lib.Tr`)
  - both names of an impl header (`impl lib.Tr for lib.Pt`)
  - a supertrait clause (`trait Sh: lib.Tr`)
  - the argument of `@derive(...)`
  - the head of an impl-qualified call (`(lib.Mk for W).make()`, §3c.4 *Impl-Qualified Calls*)
  - the type name of a struct pattern (`lib.Pt { x, .. }`, §3.5 *Module-qualified struct patterns*)

  The receiver of an impl header is a type position, so it takes `lib.Pt` by the rule for types. The list names the slots of the language today. The general rule also covers a slot that the list does not name. Naming a trait with a qualifier puts nothing in scope (§3.6 *Impl visibility*).

```blink
import lib

trait Sh {
    fn sh(self) -> Str
}

type W {
    v: Int
}

impl lib.Tr for W {                 // the trait slot
    fn name(self) -> Str { "w{self.v}" }
}

impl Sh for lib.Pt {                // the receiver slot
    fn sh(self) -> Str { "pt{self.x}" }
}

fn show[U: lib.Tr](u: U) -> Str { u.name() }    // a bound
```

- A qualified effect name works in every slot that takes the bare effect name: an effect row, `handler`, `with handler`, `Handler[...]`, `@capabilities(...)` and `Template[...]`. The qualifier is the import's leaf name or its alias, as for a type. The qualifier does not change the handle that the effect gives. The handle is the lowercase form of the declared effect name, so `lib.Log` gives `log` and not `lib.log` (§4.12 *Qualified effect names*). Two effects from two modules, such as `a.Log` and `b.Log`, give one handle. A row may hold both. A handle use where both are available is E0562 (§4.12 *One handle for two effects*). A qualified and a bare spelling of one effect name the same effect (§4.3 *A qualified effect name*).

```blink
import lib

fn note() ! lib.Log {
    log.log("saved")
}
```

**No wildcard imports.** `import auth.*` does not exist. Every name in scope is explicitly imported. This is non-negotiable for locality of reasoning — an AI reading a file can determine every available name from the import block alone.

#### 10.1.1 No Inline Modules

Blink has no `mod name { }` syntax for creating sub-modules within a file. The `mod` keyword is reserved but unused in v1 (§2.23 *Reserved Words*).

**The rule is absolute: one file = one module.** If you need a sub-module, create a separate file in a subdirectory.

```
// WRONG — not valid Blink syntax:
mod schema {
    type SchemaRule { ... }
    pub fn validate(obj: Map) -> Result[(), Error] { ... }
}

// RIGHT — create a separate file:
//   json_validator/schema.bl
// Then import it:
import json_validator.schema.{SchemaRule, validate}
```

**Why no inline modules:** Inline modules create a second module-like entity alongside file-modules, introducing ambiguity about visibility, importability, and identity. Go demonstrated that "package = directory" scales without inline namespaces. Maintaining one kind of module keeps the import story, tooling (LSP go-to-definition, symbol search), and AI code generation maximally simple.

**Panel vote: 4-1** (Web/Scripting dissented, preferring file-scoped namespaces for lightweight grouping). See [DECISIONS.md](../DECISIONS.md).

If `mod name { }` syntax is encountered, the compiler reports:

```
error[E1015]: inline modules are not supported
 --> app.bl:10:1
  |
10| mod schema {
  | ^^^ Blink uses file-based modules
  |
  = help: create a separate file `schema.bl` in a subdirectory instead
  = note: see §10.1 — one file = one module
```

### 10.2 Visibility: `pub`, Default Private

All items (functions, types, constants, let bindings, traits) are **module-private by default**. The `pub` keyword makes an item visible to other modules.

```blink fragment
import std.password.{PasswordHash}

// Private — only this module can call it
fn password_ok(stored: Str, pwd: Str) -> Bool {
    match PasswordHash.parse(stored) {
        Some(h) => h.verify(pwd)
        None => false
    }
}

// Public — importable by other modules
pub fn login(email: Str, pwd: Str) -> Result[Session, AuthError] ! DB, Crypto.Random {
    let user = find_user(email)?
    if !password_ok(user.password_hash, pwd) {
        return Err(AuthError.BadCredentials)
    }
    Ok(new_session(user, crypto.random_bytes(32)))
}

// Public type — part of the module's API
pub type AuthError {
    BadCredentials
    AccountLocked
    RateLimited
}

// Private type — implementation detail, invisible outside this file
type LoginAttempt {
    email: Str
    at: Int
    ok: Bool
}
```

**`pub let` exports immutable module-level bindings.** A module-level `let` (without `mut`) marked `pub` is importable by other modules as a read-only value. `pub let mut` is a compile error (E1013, not yet enforced) — mutable state must be accessed through functions, which declare `! State` (§4.16). See §2.12.1 for full rules on module-level bindings.

There is no `pub(crate)`, no `protected`, no `internal`, no `friend`. Two levels: private and public. This is a deliberate constraint.

**Why only two levels:** Visibility modifiers beyond private/public create decision paralysis for both humans and AI. Rust's `pub(crate)`, `pub(super)`, `pub(in path)` are almost never used correctly on the first try. Two levels means zero ambiguity: either something is part of the API or it isn't.

**Package-level visibility:** If a module needs to expose items only to sibling modules within the same package (not to external consumers), use a convention: create an `internal.bl` module that re-exports internal items. External consumers see the package's public API; internal modules import from `internal`. This is a convention, not a language feature — keeping the language simple.

### 10.3 Module Capability Budgets

A module can declare a capability ceiling with `@capabilities`. This sets a hard upper bound on what effects any function in the module is allowed to perform.

```blink
// src/auth/login.bl
@capabilities(DB, Crypto, IO)

// OK — DB and Crypto are within budget
pub fn login(email: Str, pwd: Str) -> Result[Session, AuthError] ! DB, Crypto {
    // ...
}

// COMPILE ERROR — Net is not in the capability budget
pub fn call_external_api(url: Str) -> Str ! Net {
    // ...
}
```

```
error[E0900]: effect exceeds module capabilities
 --> auth/login.bl:15:1
  |
1 | @capabilities(DB, Crypto, IO)
  | ----------------------------- module capability budget
  ...
15| pub fn call_external_api(url: Str) -> Str ! Net {
  |                                             ^^^ effect `Net` not in budget
  |
  = note: module `auth` allows: DB, Crypto, IO
  = help: add `Net` to @capabilities or move this function to a different module
```

**Why capability budgets:** They enforce architectural boundaries at compile time. The auth module should never make network calls — that's a code smell indicating misplaced responsibility. Without capability budgets, an AI might add a "convenient" HTTP call inside an auth function, slowly eroding module boundaries. With `@capabilities`, the compiler stops it immediately.

Capability budgets compose hierarchically. A package-level `@capabilities` in the directory's primary module constrains all modules in that package:

```blink
// src/auth.bl
@capabilities(DB, Crypto, IO)
// All modules under src/auth/ inherit this ceiling
```

A child module can declare a **narrower** budget but never a wider one:

```blink
// auth/token.bl — can narrow the budget
@capabilities(Crypto)

// Only Crypto is allowed here, not DB or IO
pub fn issue_token(user: User) -> Token ! Crypto {
    // ...
}
```

`State` and `Arena` are not capabilities, so no budget limits them (§4.8).

Omitting `@capabilities` means "no restrictions" — the module can use any effect. This is the default for application code. Library authors should always set capability budgets.

### 10.4 Provenance Tracking (`@src`)

The `@src` annotation links code to external artifacts: requirements documents, design RFCs, issue trackers, compliance mandates.

```blink
@src(req: "AUTH-001")
@src(design: "RFC-2026-07")
@src(issue: "GH-1234")
@src(compliance: "SOC2-CC6.1")
pub fn login(email: Str, pwd: Str) -> Result[Session, AuthError] ! DB, Crypto {
    // ...
}
```

Provenance is metadata — it does not affect compilation, type checking, or code generation. It is tracked by the compiler and queryable through tooling.

#### `blink trace` — Requirement Traceability

```
$ blink trace AUTH-001

Requirement: AUTH-001
Linked code:

  auth/login.bl:
    pub fn login(...)           @src(req: "AUTH-001")
    fn verify_credentials(...)  @src(req: "AUTH-001")

  auth/rate_limit.bl:
    pub fn check_rate(...)      @src(req: "AUTH-001")

  auth/token.bl:
    pub fn issue_token(...)     @src(req: "AUTH-001")

Coverage: 4 functions, 2 test blocks
Last modified: 2026-01-28
```

Reverse tracing works too:

```
$ blink trace --reverse auth.login

Function: auth.login
Links:
  req: AUTH-001 (User authentication)
  design: RFC-2026-07 (Auth system redesign)
  issue: GH-1234 (Add rate limiting to login)
  compliance: SOC2-CC6.1 (Logical access controls)
```

**Why provenance in the language:** Compliance-heavy environments (healthcare, finance, government) require traceability from requirements to code. Currently this lives in spreadsheets, Jira queries, and tribal knowledge. Embedding it in the source makes it versionable, verifiable, and impossible to lose. For AI agents, provenance provides context about _why_ code exists — not just what it does.

### 10.5 Import Resolution

This section specifies how the compiler resolves `import` declarations to source files, handles dependency versions, detects cycles, and supports re-exports.

#### Resolution Algorithm

Import resolution is a deterministic function from module path to file path. No search path lists, no environment variables, no `BLINK_PATH`.

**Local modules** (project source):

```
resolve("auth.token") → <project>/src/auth/token.bl
resolve("auth")       → <project>/src/auth.bl
                        OR <project>/src/auth/ (package — exposes pub items)
```

The compiler resolves module paths relative to the project's `src/` directory. The path segment separator `.` maps to the filesystem `/`. The file extension `.bl` is implicit and must not appear in the import.

```blink
import auth.token           // resolves to src/auth/token.bl
import auth.token.{Token}   // resolves to src/auth/token.bl, imports Token
import db.connection        // resolves to src/db/connection.bl
```

**External dependencies** (from `blink.lock`):

```blink
import std.http                     // the bundled stdlib (§10.7)
import std.json.{parse}             // specific item from the stdlib
import blinklang.sqlite             // the dependency "blinklang/sqlite" in blink.toml
import blinklang.sqlite.protocol    // a module of that dependency
```

The import path of a dependency is its package name (§8.9.2) with `.` for `/`. The package `blinklang/sqlite` is `import blinklang.sqlite`, and the last segment, `sqlite`, binds the qualifier (§10.1 *Qualified Access*). A longer path names a module of the package: in `import blinklang.sqlite.protocol`, the first segment is the org, the second is the name, and the rest is the path under `src/` of the package, so it resolves to `<root>/src/protocol.bl`. The stdlib uses the same form under the reserved org `std` (§10.7). The compiler resolves dependencies from the lockfile's content-addressed store (or from the bundled stdlib for implicit deps — see §10.7). The resolution order:

1. Check local `src/` for a matching path
2. Check dependencies declared in `blink.toml` (resolved via `blink.lock`)
3. No match → compile error

Local modules shadow dependencies with the same name. This is intentional — it allows wrapping a dependency without changing consumer imports. A local file that is there but cannot be read still shadows the dependency: the result is E1025, and the dependency is not loaded (*Files That Exist but Cannot Be Read* below). The compiler emits a warning when shadowing occurs:

```
warning[W1000]: local module shadows dependency
 --> src/acme/http.bl:1:1
  |
1 | pub fn get(url: Str) -> Str ! Net {
  | ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ shadows package `acme/http` from blink.toml
  |
  = help: this is allowed but may confuse consumers expecting the library
```

A local module shadows a dependency only through the full path. `src/acme/http.bl` shadows the dependency `acme/http`, which `import acme.http` names. `src/http.bl` does not.

**Bare imports.** A bare import never finds a dependency. `import sqlite` names only a local `src/sqlite.bl`, as `import toml` never finds the stdlib (§10.7). When no local file matches, and `blink.toml` declares a dependency whose last segment is the bare name, the `ModuleNotFound` (E1200) help names that dependency. The help lists each such dependency:

```blink
// blink.toml declares "blinklang/sqlite"
import sqlite
```

```
error[ModuleNotFound]: module not found: sqlite
 --> src/main.bl:1:8
  |
1 | import sqlite
  |        ^^^^^^ no module `sqlite` in src/
  |
  = help: did you mean `import blinklang.sqlite`? blink.toml declares the dependency `blinklang/sqlite`
```

**Two dependencies with one last segment.** `acme/json` and `zed/json` are two packages, and a program can use both. Both imports bind the qualifier `json`, so the second import is `AmbiguousImport` (E1005, *Imported Names* below), and the help gives an `as` alias. There is no other code for this case:

```blink package=imports
import acme.json
import zed.json               // error[E1005]: the qualifier `json` is imported twice
```

```
error[E1005]: the qualifier `json` is imported twice in module `main`
 --> src/main.bl:2:8
  |
1 | import acme.json
  |        ^^^^^^^^^ this import binds the qualifier `json` to `acme.json`
2 | import zed.json
  |        ^^^^^^^^ this import binds `json` again, to `zed.json`
  |
  = help: import the module under another name: import zed.json as zjson
```

#### Files That Exist but Cannot Be Read

A file can be there and still not be readable: the host can refuse the read, the path can name a directory, or the disk can fail. The toolchain gives this fault its own code, `FileReadFailed` (E1025). It is not `ModuleNotFound` (E1200). The fix for E1200 is a change to an import or to the dependencies. The fix for E1025 is a change to the file, to its directory or to the disk. One code covers every file that the toolchain reads: an imported `.bl` file, the entry file, `blink.toml`, `blink.lock`, `audits.toml` and an `#embed` file (§2.4.1).

**Where the line falls between E1200 and E1025.** The result of opening the path decides. The toolchain opens each candidate path once. It does not test the path first and open it later.

- The host says that no file has this path (ENOENT), or that a part of the path before the last part is a file and not a directory (ENOTDIR). The file is not here. The search goes on with the next candidate in the order of *Resolution Algorithm*. When no candidate is left, the result is E1200 (E1108 for an `#embed` file).
- The host gives any other error when the path is opened or read (for example EACCES, EISDIR, EIO or ELOOP). The file is there. The search stops, and the result is E1025. The toolchain does not try the next candidate. A local `src/acme/m.bl` that cannot be read does not let the dependency `acme/m` load. Which module a name means depends on which files exist, not on whether the host lets the toolchain read them.
- A signal that interrupts the call (EINTR) is not an error: the toolchain repeats the call. A read that returns fewer bytes than the file holds is not an error: the toolchain reads on to the end of the file.
- A link is followed. A link whose target does not exist gives ENOENT, so the file is not here. A link that leads back to itself gives ELOOP, so the result is E1025.

A port to a host with other error numbers maps each error of that host onto this rule: "no file has this path" and "a part of the path is a file" are not here, and every other error stops the search.

**Where E1025 is reported.**

| File | Span |
|------|------|
| An imported `.bl` file | The module path of the import (`m` in `import m`) |
| An `#embed` file | The argument of `#embed` |
| The entry file, `blink.toml`, `blink.lock`, `audits.toml` | None. The diagnostic names the file that cannot be read |

The message starts `read <path>: <text from the host>`. The path has no backticks. The text from the host changes with the host and the locale, so a tool matches on the name or the code and never on that text. The diagnostic is always in structured output (`--json`), and the exit code is `1`.

**Help.** A help line is given only for an error that has one sure repair. EISDIR on an import has one: the path names a directory, and a module is one `.bl` file. The help is "a module is one `.bl` file, not a directory". It does not appear for ENOTDIR or ELOOP, and it does not appear for an `#embed` file or a TOML file. EACCES has no one repair: the cause can be the mode of the file, a directory above it that cannot be searched, or a security policy of the host. EIO has no repair. These errors, and all others, get the head line only.

An imported module that exists but cannot be read (`src/m.bl` has mode `000`):

```blink
import m

fn main() {
    m.greet()
}
```

```
error[FileReadFailed]: read src/m.bl: Permission denied
  --> src/main.bl:1:8
  |
1 | import m
  |        ^
```

The exit code is `1`. This is the only diagnostic: `UnusedImport` (W0602) does not fire, and `m.greet()` gets none (*After a failed import* below).

An imported module whose path is a directory (`src/m.bl` is a directory):

```
error[FileReadFailed]: read src/m.bl: Is a directory
  --> src/main.bl:1:8
  |
1 | import m
  |        ^
  = help: a module is one `.bl` file, not a directory
```

A local file that cannot be read, with a dependency of the same path. `blink.toml` has `"acme/m" = { path = "../m" }` in `[dependencies]`, and `src/acme/m.bl` has mode `000`. `import acme.m` gives E1025 for `src/acme/m.bl`, as in the first example. The dependency `acme/m` is not loaded. If `src/acme/m.bl` were not there, `import acme.m` would load the dependency.

**The entry file.** The entry file is the file that a command names, or the file that the language server opens. An entry file that is there but cannot be read gives E1025 with no span, in the command line tools, in the language server and in the daemon. The command line tools exit with code `1`. The language server and the daemon do not exit.

```
$ blink check src/main.bl        # src/main.bl has mode 000
error[FileReadFailed]: read src/main.bl: Permission denied
```

A command that names an entry file that does not exist has a usage error. The tool prints the error as text on standard error, with no code, and nothing goes to the `--json` stream. The exit code is `2`, as for a path that does not exist in `blink test` (§8.10.7).

```
$ blink check src/nope.bl
error: file not found: src/nope.bl
$ echo $?
2
```

**After a failed import.** An import that fails, with E1200 or with E1025, binds its module name to a poison module (§6.3.5). `UnusedImport` (W0602) does not fire on the import, and a use of `m.x` gives no diagnostic.

```blink
import zz                 // no src/zz.bl, and no dependency zz

fn main() {
    zz.greet()
}
```

```
error[ModuleNotFound]: module not found: zz
```

The output holds this one error (the head is shown, and the message may say more) and no other: not W0602 on `import zz`, and nothing at `zz.greet()`. An import that fails with E1025 gives the same result.

#### Package Entry Resolution

A package import — `import <org>.<name>` with no sub-path — resolves deterministically to a single file derived from the package name:

```
resolve("blinklang.sqlite")          → <sqlite-root>/src/sqlite.bl
resolve("blinklang.sqlite.protocol") → <sqlite-root>/src/protocol.bl
resolve("blinklang.pg")              → <pg-root>/src/pg.bl
```

The entry filename is the last segment of `[package].name` from the package's `blink.toml`, with `.bl` appended. The org is not a directory: the entry of `blinklang/sqlite` is `src/sqlite.bl`, not `src/blinklang/sqlite.bl`. In a longer import path, segment 1 is the org, segment 2 is the name, and the rest is the path under `src/`. There is no fallback. `src/lib.bl` is **not** a recognized entry-point convention; it is a regular module file like any other and the compiler does not probe for it on package imports.

```blink
// sqlite/blink.toml
// [package]
// name = "blinklang/sqlite"

// sqlite/src/sqlite.bl  -- the entry file: src/<last segment>.bl
pub fn connect(path: Str) -> Result[Connection, DBError] { ... }
```

```blink
// app/blink.toml: "blinklang/sqlite" = { path = "../sqlite" }
import blinklang.sqlite            // resolves to sqlite/src/sqlite.bl, binds `sqlite`
import blinklang.sqlite.protocol   // resolves to sqlite/src/protocol.bl, binds `protocol`
```

Inside its own package, the entry file is a local module. A file under `tests/` of `blinklang/sqlite` writes `import sqlite`, and step 1 of *Resolution Algorithm* finds `src/sqlite.bl`.

**Package name grammar.** `[package].name` is `org/name` or a bare name (§8.9.2). Each segment matches `[a-z][a-z0-9_]*`, and a name has at most two segments. Hyphens and dots are forbidden. The `[package].name` of a dependency must be `org/name`, and the orgs `std` and `blink` are reserved. A name that breaks these rules is `error[E1011]`; an empty `name`, and a `name` that is not a string, are also E1011. §8.9.8 gives each case and its span. The constraint exists so that the invariant — the last segment of `[package].name` = directory name = entry filename stem — holds character-for-character with no transformation table. For a bare name, the one segment is the last segment.

**Project root discovery.** A source file's package root is the nearest ancestor directory containing a `blink.toml`. The walk starts at the file's own path, made absolute first: a relative path and the absolute path of the same file give the same package root. The cwd is never an input. `src/` beneath the package root is the source root. Files under `tests/`, `examples/`, and `bench/` are *peers* of `src/`, not children: their imports resolve against the same package root that walking up from `src/` would find. This rule applies uniformly to first-party (self-package) and third-party imports — there is no special-case "self-import" branch.

**One package root serves imports and audit records.** The root that this rule finds is the root for import resolution. It is also the root for audit records: `@trusted(audit: K)` resolves `K` only against the `audits.toml` beside that `blink.toml` (§9.1 *Audit Records*). No file has one package for its imports and another for its records.

```
libs/pg/
  blink.toml              [package].name = "blinklang/pg"
  audits.toml             records for src/, tests/, examples/, bench/
  src/
    pg.bl                 module pg, the entry
    protocol.bl           module pg.protocol
  tests/
    test_connect.bl       walks up to libs/pg/blink.toml,
                          import pg → libs/pg/src/pg.bl
  build/
    probe.bl              a fixture a test writes: in package blinklang/pg too
```

A file that a test writes and compiles has no special rule. It is in the package its path walks up to. `libs/pg/build/probe.bl` is in package `blinklang/pg`.

A source file with no enclosing `blink.toml` is not part of any package. Bare external imports from such a file are a compile error (E1010); only stdlib imports (`std.*`) and absolute file paths from the compiler driver are allowed. Such a file has no audit records either: each `@trusted(audit: K)` in it is E0829 (§9.1 *Audit Records*). An `audits.toml` beside the file does not make it a package.

The cwd does not change the package of a file:

```blink
// libs/pg/tests/test_connect.bl
import pg                  // libs/pg/src/pg.bl, from every cwd
```

```
$ cd libs/pg/tests && blink check test_connect.bl       # package blinklang/pg
$ cd / && blink check /home/u/libs/pg/tests/test_connect.bl   # package blinklang/pg
$ cd libs/pg && blink check /tmp/hello.bl               # no package: hello.bl has no blink.toml above it
```

The third command checks a file outside `libs/pg/`. The cwd holds `libs/pg/blink.toml`, but the cwd is not an input, so `/tmp/hello.bl` is in no package. `import blinklang.pg` in it is E1010, and `@trusted(audit: "PUTS-1")` in it is E0829.

**Root package.** The *root package* is the package of the nearest `blink.toml` above the file that the tool starts from. `blink check`, `blink build`, `blink test` and the language server each start from one file, so each has one root package, and they all find the same one. The term does not name a workspace root: Blink has no workspaces. The root package owns its `src/`, `tests/`, `examples/` and `bench/`. A path, git or std dependency is not part of the root package, and how the build reaches a package does not change this (§8.9.1).

A help that edits a declaration is offered only for a declaration in the root package. For a type in any other package, that help is absent and no other line takes its place. §2.14 names the helps that this rule gates (E0315, E0525).

```blink
// app/blink.toml: "acme/geo" = { path = "../geo" }
import acme.geo.{Point}

type Local { a: Int, b: Int }

fn main() {
    let p = Point { x: 1, z: 2 }
    let q = Local { a: 1, c: 2 }
}
```

```
error[NoSuchField]: `Point` has no field `z`
  help: did you mean `y`?
error[NoSuchField]: `Local` has no field `c`
  help: did you mean `b`?
  help: or add the field to `Local`
```

`Local` is in the root package, so it gets both helps. `Point` is in `acme/geo`, so it gets the rename help only. Running the tool from the `geo/` directory makes `acme/geo` the root package, and then `Point` gets both helps.

**`@module` on the entry file.** `@module` is removed (*A File Cannot Rename Its Module*, above). A `@module(...)` on the entry file is E1008 like any other. The entry file takes its name from its path, `src/<last segment>.bl`.

**Failure mode.** When the entry file is missing, the compiler reports a single path:

```
error[E1009]: package entry not found
  --> app/src/main.bl:3:8
   |
 3 | import blinklang.pg
   |        ^^^^^^^^^^^^ package `blinklang/pg` has no entry file
   |
   = note: package root: libs/pg/ (from blink.toml)
   = note: expected:    libs/pg/src/pg.bl
   = help: create libs/pg/src/pg.bl, or check the `name` field in libs/pg/blink.toml
```

There is no second candidate to mention. The diagnostic names exactly one expected path because there is exactly one rule.

#### Cycle Detection

**Intra-package cycles are allowed.** Modules within the same package (directory) may import each other freely. The declarations of a package do not depend on the order of its modules.

```blink
// src/auth/login.bl
import auth.types.{AuthError}    // sibling — allowed

// src/auth/types.bl
import auth.login.{LoginEvent}   // sibling — allowed (intra-package cycle)
```

Within a package, every module sees the declarations (function signatures, types, traits) of every other module in the package, whatever the order of the files.

**Cross-package cycles are compile errors.** If package `auth` imports from package `billing` and `billing` imports from `auth`, the compiler rejects it:

```
error[E1002]: circular package dependency
  |
  = note: auth → billing → auth
  = help: extract shared types into a common package
```

Cross-package cycles indicate an architectural boundary violation. The fix is always to extract shared types into a third package that both depend on.

#### Diamond Dependencies

**Exactly one version per package.** If two dependencies require different versions of the same transitive dependency, the compiler reports a conflict:

```
error: dependency version conflict
  myapp depends on acme/http 0.5
  acme/auth 1.0 depends on acme/http 0.6

  resolution: only one version of `acme/http` allowed in the dependency graph

  help: run `blink update acme/http` to find a compatible version
        or pin acme/auth to a version compatible with acme/http 0.5
```

One-version-per-package is required for type identity. If `auth` produces an `http.Response` from http 0.6 and `myapp` expects `http.Response` from http 0.5, these are incompatible types. Allowing both silently would violate Blink's explicit-over-implicit philosophy.

The `blink update` command uses minimum version selection: it picks the lowest version that satisfies all constraints. This makes builds reproducible — adding a dependency never upgrades unrelated transitive deps.

#### Re-exports (`pub import`)

A module can re-export items from other modules using `pub import`. This decouples a package's public API from its internal file structure.

```blink
// src/auth.bl
pub import auth.token.{Token, verify}
pub import auth.login.{login, AuthError}
pub import auth.rate_limit.{RateLimiter}

// Consumers import from the package directly:
// import auth.{Token, login, AuthError}
// instead of knowing the internal module structure
```

`pub import` rules:
- Re-exported items must be `pub` in their source module
- Re-exports are transitive — `pub import` of a `pub import` works
- The compiler tracks the original declaration for go-to-definition (LSP lands on the source, not the re-export)
- `pub import` of an entire module re-exports all its `pub` items: `pub import auth.token` makes `auth.Token`, `auth.verify` etc. available
- Circular re-exports are detected and rejected at compile time
- Any module can use `pub import`

**Consumer-side access:** Re-exported items are indistinguishable from locally-defined `pub` items. If module A does `pub import B.{foo}`, then consumers can access `foo` via both selective import (`import A.{foo}`) and qualified access (`A.foo`). The same access rules apply as for any other pub item in A's namespace. The two spellings name the same item:

```blink
// b1.bl
pub let G: Int = 1

// facade.bl
pub import b1

// main.bl
import facade.{G}

fn main() {
    io.println("{facade.G} {G}")   // 1 1: one item under both spellings
}
```

**Export set:** the export set of a module holds its own `pub` declarations and the `pub` items of each `pub import` (transitive). It maps each name to one item, and the kind of the item (`fn`, `let`, `type`, and so on) does not matter. Only `pub` items enter it: a private `G` in `b2` does not collide with the `G` of `b1`, and a plain `import` exports nothing. The compiler checks the export set when it checks the module that re-exports, whether or not any file reads the name. This holds for a whole-module `pub import` and for a selective one.

Two `pub import` entries that give one name to different items are `AmbiguousImport` (E1005). The error is on the second entry, and it names the name and both source modules:

```blink
// b1.bl: pub let G: Int = 1
// b2.bl: pub let G: Int = 2

// facade.bl
pub import b1
pub import b2        // error[E1005]: `G` is exported by `b1` and `b2`
```

```blink
// c1.bl: pub fn G() -> Int { 1 }
// c2.bl: pub let G: Int = 2

// facade.bl
pub import c1
pub import c2        // error[E1005]: the same; the kind of the item does not matter
```

```blink package=imports
// facade.bl
pub import b1.{G}
pub import b2.{G}    // error[E1005]: the same rule for selective re-exports
```

```
error[E1005]: `G` is exported by `b1` and `b2` in module `facade`
 --> src/facade.bl:2:1
  |
1 | pub import b1
  | ------------- `G` is first exported by `b1` here
2 | pub import b2
  | ^^^^^^^^^^^^^ `G` is also exported by `b2` here
  |
  = help: re-export only the names you need from `b2`: pub import b2.{other}
```

The fix is a selective `pub import` that does not list the name. This is legal, because `b1` has no `H`:

```blink
// facade.bl
pub import b1
pub import b2.{H}    // OK
```

A consumer that wants both values does not need the facade. A whole-module `import` binds only its qualifier (§10.1 *Qualified Access*), so nothing collides:

```blink
// main.bl
import b1
import b2

fn main() {
    io.println("{b1.G} {b2.G}")   // 1 2
}
```

Two entries that reach one item through different paths give one item for the name, so they are legal:

```blink
// mid.bl
pub import b1

// facade.bl
pub import b1
pub import mid       // OK: both reach the one item `b1.G`
```

The cost: a new `pub` name in a module that a facade re-exports whole can break that facade, even when no file reads the name. A selective `pub import` prevents it.

**Name collisions:** a module that both declares and re-exports one name gets E1012, the same error as for a plain import (*Imported and Declared Names* below). The rule covers a whole-module `pub import` as well as a selective one: a `pub` declaration of a name in the export set of a `pub import` is E1012.

```blink
// facade.bl, b1 exports G
pub import b1
pub let G: Int = 3   // error[E1012]: `G` is also re-exported by `pub import b1`
```

**Unused import warnings:** `pub import` never triggers W0602 (unused import). Re-exports declare public API surface, not local usage intent. The re-exporting module does not need to use the re-exported items itself.

Re-exports enable API evolution: moving a type from `auth.token` to `auth.session` internally only requires updating the `pub import` in the package root — downstream consumers' imports don't change.

Re-exports also enable shared import modules within a project:

```blink
// src/codegen_common.bl — shared re-exports for codegen subsystem
pub import codegen_types.{emit_line, CT_INT, CT_STRING, CT_VOID}
pub import codegen_types.{c_fn_name, c_safe_name, c_type_str}

// src/codegen_expr.bl — consumes the shared re-exports
import codegen_common.{emit_line, CT_INT, CT_STRING, c_fn_name}
```

#### Imported and Declared Names

An import binds names in module scope: a selective import binds each listed name, and every import binds its qualifier (§10.1 *Qualified Access*). Module scope is one flat namespace (§2.12.1, §10.6 *Shadowing Rules*). So a module may not both import a name and declare it. A module-level declaration of a name that an import binds is a compile error, `DuplicateSymbol` (E1012). The rule covers every declaration kind in both namespaces: `type`, type alias, `trait`, `effect`, `fn`, `const`, and module-level `let` and `let mut`. A qualifier collides in both namespaces, because `X.y` can be qualified access, access through a type (§2.12.3), or a method call on a value. The rule applies to `import` and `pub import` alike, and to every visibility of the declaration. A whole-module `pub import` also takes part, for a `pub` declaration of a name that it re-exports (*Re-exports*). The primary span is the declaration, and a second label is on the `pub import` line that re-exports the name:

```
error[E1012]: `G` is both re-exported and declared in module `facade`
 --> src/facade.bl:2:12
  |
1 | pub import b1
  | ------------- `G` is re-exported from `b1` here
2 | pub let G: Int = 3
  |         ^ also declared here
```

```blink package=imports
import alpha.{Point}

type Point {    // error[E1012]: `Point` is imported from `alpha`
    b: Int
}
```

```
error[E1012]: `Point` is both imported and declared in module `main`
 --> src/main.bl:3:6
  |
1 | import alpha.{Point}
  |               ^^^^^ imported from `alpha` here
3 | type Point {
  |      ^^^^^ also declared here
  |
  = help: drop `Point` from the import list and use `alpha.Point`,
          or import it under another name: import alpha.{Point as AlphaPoint}
```

The check uses the name that the import binds, which is the name after `as` when there is one:

```blink package=imports
import alpha.{Point as P}
type P { b: Int }        // error[E1012]: `P` is both imported and declared
```

```blink
import alpha.{Point as AlphaPoint}
type Point { b: Int }    // OK: the import binds `AlphaPoint`, not `Point`
```

**Fix.** For a listed name in a plain `import`, the fix "drop the name from the import list" is machine-applicable (§8.6): every bare use of the name then means the local declaration. When the edit empties the list, the fix rewrites the line to `import alpha`, because a selective import also gives qualified access (§10.1 *Qualified Access*). It deletes the line only when no name in the file resolves through the `alpha` qualifier; the check uses name resolution, not text search. For `pub import`, the same edit changes the module's public API, so the fix is a suggestion only. On that import entry, E1012 replaces W0602 (unused import): one mistake gives one diagnostic.

A qualifier collides the same way. A whole-module import binds its qualifier, the leaf name or the name after `as`. A selective import binds its qualifier too, because it also gives qualified access (§10.1 *Qualified Access*). Its qualifier is the leaf name, or the name after an `as` that comes before the list (*Import Aliases*):

```blink package=imports
import alpha
import beta as b
import gamma.{Point}

type alpha { x: Int }    // error[E1012]: `alpha` is both a module qualifier and a declaration
fn b() -> Int { 1 }      // error[E1012]: the import binds the qualifier `b`
let gamma = 3            // error[E1012]: the selective import binds the qualifier `gamma`
```

The name after `as` has no case rule: `import alpha as Alpha` together with `type Alpha` is E1012 like any other pair.

The primary span of E1012 is on the declaration, and the import entry has a label. When the colliding entry is a selective import, the label says that the import binds the qualifier:

```
error[E1012]: `gamma` is both a module qualifier and a declaration in module `main`
 --> src/main.bl:7:5
  |
3 | import gamma.{Point}
  |        ----- this import also binds the qualifier `gamma`
7 | let gamma = 3
  |     ^^^^^ also declared here
  |
  = help: import the module under another name: import gamma as gamma_mod.{Point}
          or rename the declaration
```

When several import entries collide with one declaration, each entry gets its own E1012.

**Fix for a qualifier.** Renaming the module with `as` or renaming the declaration changes what `alpha.y` means at each use, so the fix is a suggestion only (§8.6). On the colliding entry, E1012 replaces W0602. A use of the name that fails only because of the collision is not reported either: one mistake gives one diagnostic. Which binding the compiler uses to continue after the error is not specified.

#### Imported Names

Each file has its own binding table. A selective import binds each listed name and its qualifier, and a whole-module import binds only its qualifier. The qualifier is the leaf name of the module path, or the name after the `as` that follows the path (*Import Aliases*). Bare names and qualifiers share one table, because `X.y` can be qualified access or access through a type. Two imports in one file that bind one name to different items are a compile error, `AmbiguousImport` (E1005). One entry never collides with itself: when an entry lists a name equal to its own qualifier, the listed item hides the qualifier (*A listed name that equals its own qualifier*, below). The check uses the name that each import binds, which is the name after `as` when there is one. It covers both namespaces and applies to `import` and `pub import` alike. Every check on an import entry runs when the compiler reads the import, whether or not the file uses the name. This holds for E1003 (import form), E1005 and E1023. Two `pub import` entries can also give one name to different items of the export set without binding it in this file's table. That is E1005 too, at the second entry (*Re-exports*, *Export set*).

```blink package=imports
import auth.{Error}
import db.{Error}             // error[E1005]: `Error` is imported twice
```

**A qualifier is used only in `q.y`.** A qualifier is not a value. A bare call `q(...)` or a bare value `q` never resolves to a qualifier, and this holds for every qualifier. A local binding named `q` hides the qualifier in `q.y` for its scope (§10.1 *Qualified Access*). In this example, `import std.panic.{PanicInfo}` binds the qualifier `panic`, and `panic("boom")` is still the built-in `panic`:

```blink
import std.panic.{PanicInfo}

fn main() ! IO, Env {
    with on_panic(report) { panic("boom") }   // the built-in panic, not the qualifier `panic`
}
```

A qualifier can also have the spelling of `async`, `channel`, `trace`, `ffi` or `default`. The call forms of those names, such as `channel.new`, keep their built-in meaning, and any other `q.y` uses the qualifier. The rule and its example are in §4.4 (*A module named as one of these names*). For the nine names of the built-in handles, such as `fs` and `time`, `q.y` uses the qualifier only when `y` starts with an uppercase letter (§3c.4 *The names of the built-in handles*).

```
error[E1005]: `Error` is imported twice in module `main`
 --> src/main.bl:2:12
  |
1 | import auth.{Error}
  |              ^^^^^ first imported from `auth` here
2 | import db.{Error}
  |            ^^^^^ imported again from `db` here
  |
  = help: import one under another name: import db.{Error as DbError}
          or drop it from the list and use `db.Error`
```

The same rule covers qualifiers:

```blink package=imports
import http
import http2 as http          // error[E1005]: `http` is imported twice

import db
import auth.{Token as db}     // error[E1005]: `db` is imported twice
```

A selective import takes part with its qualifier, so two modules with one leaf name collide even when the file never writes `x.y`. The import forms do not change the rule:

```blink
import a.x.{P}
import b.x.{Q}                // error[E1005]: the qualifier `x` is imported twice

import a.x
import b.x.{Q}                // error[E1005]: the qualifier `x` is imported twice
```

```
error[E1005]: the qualifier `x` is imported twice in module `main`
 --> src/main.bl:2:8
  |
1 | import a.x.{P}
  |        ^^^ this import binds the qualifier `x` to `a.x`
2 | import b.x.{Q}
  |        ^^^ this import binds `x` again, to `b.x`
  |
  = help: import the module under another name and keep `Q`: import b.x as bx.{Q}
```

The alias before the list keeps every listed name bare:

```blink
import a.x.{P}
import b.x as bx.{Q}          // OK: binds `Q` and `bx`
```

**A listed name that equals its own qualifier.** A selective entry binds each listed name and its qualifier (§10.1 *Qualified Access*). When a listed name has the spelling of the entry's own qualifier, the entry binds that name to the item and the item hides the qualifier. This holds for each kind of item: a fn, a type, a trait and a const. The comparison is case-sensitive, so `import shape.{Shape}` is not this case: `shape` and `Shape` are two names. The entry is not E1005. In the rest of the file, `m` means the item, and `m.x` is resolved against the item, as `m.x` is resolved against a local binding named `m` (§10.1 *Qualified Access*, §10.6 *Shadowing Rules*):

```blink
// src/m.bl
pub fn m() -> Int { 1 }
pub fn x() -> Int { 2 }

// src/main.bl
import m.{m}                  // OK: binds `m` to the fn `m`; the qualifier `m` is hidden

fn main() {
    let a = m()               // OK: calls the fn `m`
    let b = m.x()             // error: `m` is the fn `m`, which has no member `x`
}
```

The error for `m.x` names the hidden module and gives both repairs:

```
error: `m` has no member `x`
 --> src/main.bl:7:13
  |
1 | import m.{m}
  |           - `m` is the fn `m` of module `m`; the item hides the qualifier `m`
  |
7 |     let b = m.x()
  |             ^^^ the fn `m` has no member `x`
  |
  = help: to use `x` from module `m`, list it: import m.{m, x}
  = help: to reach the module by a qualifier, give it an alias: import m as k.{m}, then write k.x
```

The error code is the one that a member use on that kind of item gives. The note on the hidden module and the two helps are part of the diagnostic for every kind.

An entry with an alias gives the qualifier another name, so it has no hidden qualifier and no conflict:

```blink
import m as k.{m}             // OK: `m` is the fn, `k` is the module
fn main() {
    let a = m()               // OK: the fn
    let b = k.x()             // OK: the fn `x` of module `m`
}
```

Another entry in the same file that binds the qualifier `m` is E1005 at the later entry, because `m` would then name the item and the module. The error has a label at the first entry. Its help says to merge the entries or to alias the module:

```blink
import m.{m}
import m                      // error[E1005]: `m` is imported twice

import m.{m}
import m.{x}                  // error[E1005]: the qualifier `m` binds the module, and `m` is the item
                              // help: merge the entries: import m.{m, x}
                              // help: or alias the module: import m as k.{x}
```

A `pub import` of such an entry re-exports the item. The hidden qualifier is not part of the export set, which holds names of items only (*Export set*, above):

```blink
// src/auth.bl
pub import auth.login.{login, AuthError}   // OK: re-exports the fn `login` and the type `AuthError`
```

Two imports that bind one name to the **same** item are not E1005. The compiler compares the items that name resolution reaches after it follows `pub import` chains, not the import paths. The later entry gets W0602 (unused import), with a machine-applicable fix that deletes it (§8.6). One item under two names binds no name twice, so it is legal:

```blink
import auth.{Error}
import auth.{Error}                   // warning[W0602]: `Error` already imports this item
import auth.{Token, Token as AuthToken}   // OK: two names, one item
```

A selective import's qualifier is not an entry of its own, so it never gets W0602. When a later selective import binds a qualifier again to the same module, the compiler reports nothing for the qualifier. W0602 goes only to a listed name that already imports its item. A whole-module import is an entry, and it binds only its qualifier, so it gets W0602 when that qualifier already names its module:

```blink
import a.x.{P}
import a.x.{R}                // OK: binds `R`; `x` names `a.x` again
import a.x                    // warning[W0602]: `x` already imports this module
```

The order matters. A whole-module import before a selective import of the same module is legal:

```blink
import util.log
import util.log.{format}      // OK: `util.log` came first; `log` names `util.log` again
```

```blink
import b.x as bx
import b.x.{Q}                // OK: `bx` and `x` both name `b.x`
```

There `import b.x.{Q}` binds `x` too. To bind `Q` and `bx` but not `x`, write `import b.x as bx.{Q}`.

```blink
import util.log
import util.log as logging    // OK, no warning: `logging` does not name its module yet
```

**Fix.** Which import should keep the name is the author's choice, so the fix is a suggestion only: rename one import with `as`, or drop the name and use the qualified path. The help should print a concrete name that is not already bound in the file. For a qualifier, the help names the import to rename and keeps that import's bare names: `import b.x as bx.{Q}` for a selective import, `import a.x as ax` for a whole-module import. On the colliding entry, E1005 replaces W0602: one mistake gives one diagnostic. When a declaration also takes the name, every import entry that collides with it gets E1012 (*Imported and Declared Names*), and E1005 applies only between import entries that have no E1012.

#### Unused Imports

An import entry is **used** when a name in the file resolves through it, when a method call in the file resolves to a trait that the entry puts in scope (§3.6 *Impl visibility*). An entry that is not used gets W0602 (unused import), with a machine-applicable fix that deletes it (§8.6). Deleting an unused entry never changes what the file means.

A whole-module import that binds the name of a built-in handle is used only when the file reaches a type, a trait or a constant through the qualifier (§3c.4 *The names of the built-in handles*). An entry with a list is also used through each listed name:

```blink
import std.json as io        // warning[W0602]: `io` is not used; note: `io` is the built-in handle of `IO` in every function
import std.time              // OK: `time.Duration` uses it

fn show(d: time.Duration) ! IO.Print {
    io.println("{d.to_ms()}")
}
```

This warning can be the only sign that a call does not go to the module. Here `src/time.bl` declares `pub fn read() -> Instant`, with the types of the operation `time.read`. The call is the operation, and the program compiles and runs:

```blink fragment
import time                  // warning[W0602]: `time` is not used; note: `time` is the built-in handle of `Time` in every function

fn main() {
    let now = time.read()    // the operation of `Time`, not the function of `src/time.bl`
    io.println("{now.to_unix_secs()}")
}
```

A type imported only so that its methods work is unused. The impls in the type's own package go with its values, so the methods resolve without the import:

```blink
import std.testing.{mock_clock, MockClock}   // warning[W0602]: `MockClock` is not used

test "advance moves the clock" {
    let mc = mock_clock(Instant.from_epoch_secs(0))
    mc.advance(Duration.ms(5000))           // resolves with no import of MockClock
}
```

When the entry names a type whose methods the file calls, the note says that the methods of that type come with the value and that the import is not needed. A whole-module import (`import ext`) puts no trait in scope for method calls, so a method call never makes it used. `pub import` never gets W0602 (*Re-exports*).

#### Import Errors

| Code | Error | Cause |
|------|-------|-------|
| E1002 | Circular package dependency | Cross-package import cycle |
| E1003 | Private item access | Referencing or importing a function, type, trait, variant or other item that is not `pub` in its declaring module, or using the body of an opaque type outside its declaring module (§2.12.2). The import form is checked when the import is read (§10.5) |
| E1004 | Version conflict | Diamond dependency with incompatible versions |
| E1005 | Ambiguous import | Two imports in one file bind one name, bare name or qualifier, to different items. Also two `pub import` entries, whole-module or selective, that give one name to different items of the export set, whatever the kind of the item; the error is on the second entry (§10.5 *Re-exports*). Checked when the import is read (§10.5) |
| E1006 | Import not selected | A module that the file imports exports the bare name, but no import list of the file has it. If no imported module exports the name, the error is E0504, E0506 or E0507 (§6.3.5) |
| E1007 | Module-qualified type member | A type member or variant is reached through a module qualifier (`mod.Type.Member`) instead of an imported type |
| E1008 | Invalid module annotation | A file has a `@module(...)` annotation. `@module` is removed syntax; the path of a file names its module (§10.1) |
| E1009 | Package entry not found | `import <org>.<name>` resolved to a package whose `src/<last segment>.bl` does not exist |
| E1010 | Orphan file | Bare external import from a file with no enclosing `blink.toml` |
| E1011 | Invalid package name | `[package].name` is empty, is not a string, has a segment that does not match `[a-z][a-z0-9_]*`, has more than two segments, or names a reserved org (`std`, `blink`). Also a dependency key that breaks these rules, and a dependency whose own `[package].name` is bare, reported at the consumer (§8.9.2, §8.9.8) |
| E1012 | Duplicate symbol | A module-level declaration takes a name that an import (`import` or `pub import`) binds: a listed name or a qualifier. Also a `pub` declaration of a name that a `pub import` re-exports, whole-module or selective (§10.5 *Re-exports*) |
| E1013 | `pub let mut` forbidden | A module-level `let mut` is marked `pub` (§2.12.1). Not yet enforced |
| E1015 | Inline module not supported | A `mod name { ... }` block appears in source (§10.1.1) |
| E1016 | Duplicate module binding | Two module-level declarations bind one name in one namespace (§2.12.1), two members of one `T.` namespace in a package share a name (§2.12.3), or a module-level value or type, or an import entry, has the name `Some`, `None`, `Ok` or `Err` (§2.12.1) |
| E1023 | Unknown import name | A selective import (`import` or `pub import`) lists a name that its module does not declare in either namespace and does not re-export. A name that the module declares without `pub` is E1003. Checked when the import is read (§10.5) |
| E1200 | Module not found | No file at resolved path, no matching dependency |

```
error[E1003]: item `Token` is private in module `auth.internal`
 --> src/api/handler.bl:2:1
  |
2 | import auth.internal.{Token}
  |                       ^^^^^ not visible — `Token` is not `pub`
  |
  = help: import from the public API: `import auth.{Token}`
```

**Import not selected.** The help of E1006 adds the name to an import list that the file already has. If two modules that the file imports export the same item, the help uses the home of the item (§6.3.5 *A type that another module declares*) when the file imports the home, and otherwise the first such import in the file. The fix is machine-applicable.

```blink
import std.http.{Request}
import std.net.{tcp_connect}

fn log(r: Request, e: NetError) -> Str {     // error[ImportNotSelected]: help: add `NetError` to the import list of `std.net`
    r.url
}
```

Here `std.http` exports `NetError` too, but `std.net` is its home. Without the second import, the help adds `NetError` to the list of `std.http`.

A module that the file does not import has no part in E1006. This file imports no module that exports `Request`, so the error is E0507 and the help gives a new import line:

```blink
import std.net.{NetError}

fn send(r: Request, e: NetError) -> Str {    // error[UnknownType]: help: add `import std.http.{Request}`
    "sent"
}
```

**Unknown import name.** A selective import lists the names that it takes from a module. A listed name that the module does not declare is `UnknownImportName` (E1023). The compiler reports it when it reads the import, whether or not the file uses the name (§10.5 *Imported Names*), and it reports `pub import` the same way. A name that the module declares without `pub` is E1003, not E1023. Names are case-sensitive.

```blink
// other.bl declares `pub fn x` and `pub fn nothere`
import other.{x, nothre}       // error[E1023]: module `other` has no item `nothre`
```

```
error[E1023]: module `other` has no item `nothre`
 --> src/main.bl:1:18
  |
1 | import other.{x, nothre}
  |                  ^^^^^^ not declared in `other`
  |
  = help: did you mean `nothere`?
```

The primary span is on the listed name. When the entry has an alias (`nothre as n`), the span stays on `nothre`, the name to the left of `as`.

The help uses the nearest-name rule (ERROR_CATALOG.md, *Conventions*). The candidates are the `pub` items of the module in both namespaces and the names that the module re-exports with `pub import`. A name that the same list already holds is not a candidate. A private item is never a candidate. With no near candidate, the help lists the candidates. The terminal text may shorten the list and count the rest. Structured output lists every candidate. When the module has no candidate, there is no help line.

When the listed name is a public item of another module of the standard library, the help names the home of that item (§6.3.5 *A type that another module declares*) in place of a near name:

```blink
import std.net.{Request}       // error[UnknownImportName]
```

```
error[E1023]: module `std.net` has no item `Request`
 --> src/main.bl:1:17
  |
1 | import std.net.{Request}
  |                 ^^^^^^^ not declared in `std.net`
  |
  = help: `Request` is in `std.http`: `import std.http.{Request}`
```

When the module declares a private item whose name differs from the listed name only in case, a `note:` says that this private item exists. The note gives no fix: it adds no edit to structured output, no code action in an editor, and it never says to make the item `pub`.

```blink
// other.bl declares a private `fn hidden` and no `Hidden`
import other.{Hidden}          // error[E1023]: module `other` has no item `Hidden`
```

```
error[E1023]: module `other` has no item `Hidden`
 --> src/main.bl:1:15
  |
1 | import other.{Hidden}
  |               ^^^^^^ not declared in `other`
  |
  = note: a private item `hidden` exists in `other`; names are case-sensitive
```

**Fix.** This paragraph is about the nearest-name help. With one suggestion, the fix is machine-applicable (§8.6). It renames the listed name, and it renames every use in the file that resolves to the name this entry binds. The fix follows name resolution, not text: a local that shadows the name is not a use of the entry, and the fix does not change it. With an alias (`nothre as n`), the uses name the alias, so the fix renames only the listed name. When the new name is already bound in the file, or is bound at any of those uses, the fix is a suggestion only.

**Follow-on diagnostics.** The failed entry still binds its name, or its alias, but the name denotes no item. One mistake gives one diagnostic, so:

- The entry gets no W0602.
- A use of the name gets no E0504, E0507 or E1006.
- The entry takes no part in E1005 or E1012.

A qualified name that the module does not declare (`other.nothre`, `other.nothre()`) keeps its own error, E0505, as a read and as a call. The head is "no member `nothre` on module `other`", the head shape of an unknown member of a type path (§3.4 *An unknown member of a type path*). The span is the member name `nothre`, not the qualifier `other`. Its help uses the same candidates and the same nearest-name rule as E1023.

Suppose `other` declares `pub fn nothere()`:

```blink
import other

fn main() {
    let f = other.nothre
    other.nothre()
}
```

```
error[UnresolvedMethod]: no member `nothre` on module `other`
 --> main.bl:4:19
  |
4 |     let f = other.nothre
  |                   ^^^^^^ `other` has no member `nothre`
  |
  = help: did you mean `other.nothere`?
```

The call on line 5 gives the same head and the same span on `nothre`, and the same help.

#### Import Aliases

Imports can be renamed at the import site to resolve ambiguity or improve local clarity. `as` renames the thing on its left. An `as` after the module path renames the qualifier, and an `as` inside the list renames an item:

```blink
import auth.{AuthError as LoginError}   // binds `LoginError` and `auth`
import legacy.auth as legacy_auth       // binds `legacy_auth` only
import db.conn as dbc.{Connection}      // binds `Connection` and `dbc`
import http.client as hc.{Request as HttpRequest}   // binds `HttpRequest` and `hc`
```

In `import db.conn as dbc.{Connection}`, `dbc` is a new name for `db.conn`, not a module path. The alias before the list is the only way to rename a selective import's qualifier.

The `as` for a qualifier goes before the list, never after it. `import b.x.{Q} as bx` is the parse error `QualifierAliasAfterList` (E1128). Its fix is machine-applicable (§8.6): it moves `as bx` to the path, `import b.x as bx.{Q}`, and keeps the list as written, item aliases included. An `as` inside the list, as in `import b.x.{Q as R}`, is an item alias and never gets E1128. The compiler checks the import as the fix writes it, so the line gets no other diagnostic because of the wrong order: one mistake gives one diagnostic.

```
error[E1128]: `as` after the import list
 --> src/main.bl:1:16
  |
1 | import b.x.{Q} as bx
  |                ^^^^^ this renames the qualifier, so it goes between the path and the list
  |
  = help: import b.x as bx.{Q}
```

Aliases are local to the importing file. They do not affect the imported module or any other consumers. Two imports in one file that bind one alias to different items are E1005 (*Imported Names*); two files may bind one alias to different items.

An alias that is a compiler-known name (`import auth.{Error as Option}`) shadows it and gets W1010 at the alias, in the importing module. The help names another alias (§10.6 *Shadowing Rules*). A plain import of a name that another module declares as a shadow gets no W1010.

### 10.6 Module Prelude

Every Blink module has a set of names automatically in scope — the **module prelude**. These are compiler-known items whose semantics are baked into the language: operator desugaring, literal typing, `for` loop expansion, `?`/`??` expansion, `@derive`, and string interpolation all depend on them. Requiring explicit imports for items the compiler already knows about would add ceremony without information.

The prelude is fixed. It cannot be extended by users or libraries. Only compiler-known items are eligible.

#### Keywords and Literals

`true` and `false` are the two values of type `Bool`. The keywords are in the one table in §2.23 *Reserved Words*.

A keyword cannot name a binding, so a keyword cannot be shadowed or imported. A keyword can name a member: a field, or a method in an `impl` or `trait` body (§2.23 *Members and Bindings*).

#### Prelude Types

All built-in types are in the prelude. They are available in every module without import.

**Primitive types:**

| Name | Description |
|------|-------------|
| `Int` | 64-bit signed integer (the default integer type) |
| `I8`, `I16`, `I32`, `I64` | Sized signed integers |
| `U8`, `U16`, `U32`, `U64` | Unsigned integers |
| `Float` | 64-bit IEEE 754 floating point |
| `F32`, `F64` | Sized floating point (§3.2.3) |
| `Str` | UTF-8 string |
| `Char` | Unicode scalar value |
| `Bool` | Boolean (`true` / `false`) |
| `()` | Unit type |

**Parameterized collection types:**

| Name | Description |
|------|-------------|
| `List[T]` | Growable ordered sequence |
| `Map[K, V]` | Hash map |
| `Set[T]` | Hash set |

**Core ADTs and their constructors:**

| Name | Description |
|------|-------------|
| `Option[T]` | Optional value type. `T?` is its spelling in a type (§3.2 *One Spelling for List and Option Types*) |
| `Some(T)` | `Option` variant: value present |
| `None` | `Option` variant: value absent |
| `Result[T, E]` | Success-or-error type |
| `Ok(T)` | `Result` variant: success |
| `Err(E)` | `Result` variant: error |
| `Ordering` | Comparison result type |
| `Ordering.Less`, `Ordering.Equal`, `Ordering.Greater` | `Ordering` variants |

In an expression, `Some`, `None`, `Ok` and `Err` are bare in every module. Every other variant, the `Ordering` variants too, carries its enum (§3.4 *Variant Construction*). This list of four is closed: a new prelude enum does not add its variants to it. A module-scope `let`, `let mut`, `const` or `fn`, a type, or an import entry named `Some`, `None`, `Ok` or `Err` is E1016 (§2.12.1). A local binding with one of these names gets W1011 (*Shadowing Rules*).

#### Prelude Traits

All compiler-known traits are in the prelude. They are compiler-known for one of two reasons: they participate in operator desugaring, `for` loop expansion, `@derive`, string interpolation, and conversion protocols; **or** they back the method surface of a built-in type (`"x".len()`, `sb.write(...)`). Requiring imports for either would mean every file using `==`, `<`, `for`, `"{value}"`, or `.len()` needs boilerplate imports.

| Trait | Used by |
|-------|---------|
| `Eq` | `==`, `!=` operators |
| `Ord` | `<`, `>`, `<=`, `>=` operators |
| `Hash` | `Map`, `Set` key requirements |
| `Display` | String interpolation `"{value}"` |
| `Clone` | `@derive(Clone)` |
| `Debug` | `.debug()`, `@derive(Debug)`, the failure text of `assert_eq` |
| `Serialize`, `Deserialize` | `@derive(Serialize, Deserialize)`, `json.encode`, `json.decode[T]` (§3.6.2) |
| `Add`, `Sub`, `Mul`, `Div`, `Rem`, `Neg` | Arithmetic operators (sealed) |
| `BitAnd`, `BitOr`, `BitXor`, `Shl`, `Shr`, `BitNot` | Bitwise operators (sealed) |
| `From[T]` | Infallible conversion, `Into` auto-derivation |
| `Into[T]` | `.into()` method (auto-derived from `From`) |
| `TryFrom[T]` | Fallible conversion, `TryInto` auto-derivation |
| `TryInto[T]` | `.try_into()` method (auto-derived from `TryFrom`) |
| `Closeable` | `with...as` scoped resources |
| `Iterator[T]` | Lazy iteration, adapter methods |
| `IntoIterator[T]` | `for x in expr` desugaring |
| `Sized` | `.len()` / `.is_empty()` on built-in types |
| `Contains` | `.contains()` element membership (`Set`; `List`/`Map` planned) |
| `StrOps`, `BytesOps`, `StringBuildOps` | methods on `Str` / `Bytes` / `StringBuilder` |
| `ListOps`, `MapOps`, `SetOps`, `Joinable` | methods on `List` / `Map` / `Set` |

The built-in method-surface traits (`Sized`, `Contains`, `StrOps`, `BytesOps`, `StringBuildOps`, `ListOps`, `MapOps`, `SetOps`, `Joinable`) are **sealed**: their implementations are compiler-provided for the built-in types, and user code may neither implement nor redefine them (see §3.2.2 for the full method surface and the sealing rule). A method call on a built-in receiver never depends on the trait name being imported.

Because every prelude name is unconditionally in scope, **importing a prelude name is permitted and has no effect** — it binds nothing new and is not an error.

#### Test Builtins

Inside `test` blocks, the following functions are auto-available without import:

| Name | Signature |
|------|-----------|
| `assert(cond)` | `fn assert(cond: Bool)` |
| `assert_eq(a, b)` | `fn assert_eq[T: Eq + Debug](left: T, right: T)` |
| `assert_ne(a, b)` | `fn assert_ne[T: Eq + Debug](left: T, right: T)` |
| `prop_check(f)` | `fn prop_check[...](f: fn(...) -> ())` — the property closure given directly to the intrinsic may use `?`; it is elaborated to `fn(...) -> Result[(), TestError]` like a test body (§2.20) |

These are built into the language — not library functions. On failure they report the source location and a diff of the values. They are scoped to `test` blocks; using them outside a test block is a compile error.

User-defined names shadow test builtins within test blocks (standard scoping rules). The compiler warns when a test builtin is shadowed.

#### Compiler-Known Type Names (closed set)

The table below is the **complete** set of compiler-known type names a program can write. Each one is usable in every module **without import**. The set is **closed**: a name the table does not list is not compiler-known, and the compiler must not treat it as one. A new built-in type is added as an ordinary declaration in a named `std` module and is reached through `import`, as `Duration` and `Instant` are in `std.time` (§3.2.3). It is never added to this table.

| Name | Home | Specified in | Declaring it |
|------|------|--------------|--------------|
| `Int`, `I8`, `I16`, `I32`, `I64` | prelude | §3.2 | reserved |
| `U8`, `U16`, `U32`, `U64` | prelude | §3.2 | reserved |
| `Float`, `F32`, `F64` | prelude | §3.2, §3.2.3 | reserved |
| `Str`, `Char`, `Bool` | prelude | §3.2 | reserved |
| `Void` | `blink.ffi` | §9.1.1 | reserved |
| `Self` | — | §3.6 *The `Self` Type* | reserved |
| `List[T]`, `Map[K, V]`, `Set[T]` | prelude | §3.2 | shadows, W1010 |
| `Option[T]`, `Result[T, E]`, `Ordering` | prelude | §3.2, §3.6 | shadows, W1010 |
| `Iterator[T]` | prelude | §3c.1 | shadows, W1010 |
| `Never` | prelude | §3.2, §3.6 | shadows, W1010 |
| `Bytes`, `StringBuilder` | prelude | §3.2.1, §3.2.3 | shadows, W1010 |
| `Handle[T]`, `Channel[T]` | prelude | §4.13 | shadows, W1010 |
| `Template[C]`, `Raw[Str]`, `TemplateValue` | prelude | §3b.5 | shadows, W1010 |
| `ConversionError` | `blink.core` | §3c.2 | shadows, W1010 |
| `Range[T]` | `blink.core` | §2.10 | shadows, W1010 |
| `Handler[E]` | `blink.core` | §4.7.1 | shadows, W1010 |
| `Ptr[T]`, `Buf[T]` | `blink.ffi` | §9.1.1, §9.1.3 | shadows, W1010 |

The prelude trait names in *Prelude Traits* share the type namespace and follow the same shadowing rule, except the sealed method-surface traits: user code may not redefine those (§3.2.2).

Every name marked *shadows* can also be named through a pseudo-module: `Ptr` and `Buf` through `blink.ffi`, every other one through `blink.core`. No such import is needed; `import blink.core.{Handler}` is an inert documentation marker (§10.7). An **aliased** import (*Import Aliases*, §10.5) binds the alias to the compiler-known type — `import blink.core.{Handle as TaskHandle}` — and this is how a module that shadows one of these names still reaches the builtin.

`FfiScope` is not in the table. No program can write it: an `FfiScope` value occurs only as the resource of a `with ... as` block (§9.1.1), and its type is never written. The name is not reserved, and a user type named `FfiScope` is an ordinary type with no diagnostic. The same holds for the spellings of function types (`fn(A) -> B`) and tuple types (`(A, B)`): they are not names, and a user may declare `type Fn` or `type Tuple` like any other type.

#### Shadowing Rules

A **reserved** name cannot be declared. The reserved names are `Self`, the scalar types that literal syntax produces (`Int`, `I8`–`I64`, `U8`–`U64`, `Float`, `F32`, `F64`, `Str`, `Char`, `Bool`), and `Void`. Declaring one is an error:

```
error[ReservedTypeName]: `Int` is a reserved type name
 --> geo/units.bl:1:6
  |
1 | type Int {
  |      ^^^ reserved: literals produce this type in every module
  |
  = help: choose another name, for example `type IntValue`
```

The reserved set grows only when literal syntax grows.

Every **other** compiler-known type name, and every prelude trait name, may be declared. The declaration wins in its module (§3.4 *Type Name Resolution*), and the compiler emits one warning at the declaration:

```
warning[W1010]: name shadows compiler-known type
 --> app/effects.bl:3:6
  |
3 | type Handler {
  |      ^^^^^^^ shadows compiler-known type `Handler[E]` (blink.core)
  |
  = help: to use the compiler-known type in this module, import it under another name:
          import blink.core.{Handler as EffectHandler}
```

The rule covers every declaration that puts a name in the type namespace: `type` (struct or enum), type alias, `trait`, and `effect`. An import is not a declaration. A module that imports such a name gets no W1010; its uses get the note below. An import alias that is a compiler-known name gets W1010 at the alias (§10.5). Local bindings (`let`) live in the value namespace and are not type declarations. The `effect` clause does not cover the name of a built-in effect (§4.3): a top-level `effect` with such a name is `ReservedEffectName` (E0559), not a shadow.

In this example, W1010 fires at the declaration of `Handler` and at the alias `Option`. It does not fire at the import of `Handler`, used or not. A qualified-only import (`import geo.sim`, then `sim.Handler`) binds no bare name and gets no W1010 either.

```blink
// geo/sim.bl
pub type Handler {               // warning[W1010]: the declaration
    n: Int
}

pub type Error {
    code: Int
}

// main.bl
import geo.sim.{Handler, Error as Option}   // warning[W1010] at `Option` only

fn main() {
    let h = Handler { n: 1 }
    io.println("{h.n}")
}
```

The alias warning has one `help:` line, a new alias. The alias is the shadow, so the repair is a new alias:

```
warning[W1010]: name shadows compiler-known type
 --> main.bl:1:35
  |
1 | import geo.sim.{Handler, Error as Option}
  |                                   ^^^^^^ this alias shadows compiler-known type `Option[T]` (blink.core)
  |
  = help: choose another alias: import geo.sim.{Error as SimError}
```

**Shadowing happens only between nested scopes**: prelude under module, dependency under local module (W1000, §10.5), and outer under inner in a function (§2.2). Two bindings of one name in one namespace of module scope, from declarations or imports, are a duplicate, never a shadow. A module qualifier is in both namespaces. One rule covers every pair, and the code tells which pair collided: two imports are E1005 (`AmbiguousImport`), an import entry and a declaration are E1012 (`DuplicateSymbol`), and two declarations are E1016 (`DuplicateModuleBinding`, §2.12.1). So `import blink.core.{Handler}` together with `type Handler` is E1012 (*Imported and Declared Names*, §10.5), not W1010. A plain `type Handler` with no such import still gets W1010. A local binding that hides a module qualifier (`let auth = 5` makes `auth.login()` a method call, §10.1 *Qualified Access*) is a shadow between nested scopes, so it is legal.

**A binding that hides a prelude variant.** A variant is not a binding. In an expression, a user variant always carries its enum (§3.4 *Variant Construction*), so no binding and no type can hide it. Only the four bare variants `Some`, `None`, `Ok` and `Err` can be hidden. A local binding with one of these names hides the prelude variant in expressions, and only there: in a refutable pattern, the name still means the variant (§3.5). The compiler emits `ShadowedVariant` (W1011) at the binding.

W1011 covers a local binding named `Some`, `None`, `Ok` or `Err`: a `let`, a parameter, a closure parameter, or a binder in an irrefutable pattern. A binder in a refutable pattern never gets W1011, because one of these names there is the variant (§3.5). A module-scope value, a type or an import entry with one of these names is E1016, not W1011 (§2.12.1).

These are not shadows, and they give no W1011:

- a struct, enum, alias, trait or effect with the name of a user variant;
- a module-scope `let`, `let mut`, `const` or `fn` with the name of a user variant;
- a local binding with the name of a user variant.

```
warning[W1011]: `Ok` hides the prelude variant `Result.Ok`
 --> src/paint/mix.bl:4:9
  |
4 |     let Ok = 5
  |         ^^ hides the variant in expressions
  |
  = note: `Ok` in a pattern still means `Result.Ok`
  = help: rename the local, or write `Result.Ok` for the variant
```

`@allow(ShadowedVariant)` on the enclosing `fn` suppresses W1011, as for other warnings (§11.1). The `[lints]` table of `blink.toml` (§4.16.8) also controls W1011. W1011 is separate from `ShadowedVariable`, which covers one variable that hides another; a variant is not a variable.

**Diagnostics that involve a shadowing name.** The escape must be visible where the error is, not only at the declaration. So:

1. The W1010 `help:` line at a declaration names the aliased-import fix: `import blink.core.{X as Y}`, or `import blink.ffi.{X as Y}` for `Ptr` and `Buf`. The W1010 at an import alias has one `help:` line, a new alias (see the example above).
2. Every diagnostic whose subject is a name that shadows a compiler-known type — type-argument arity (E0303), type mismatch (E0300), missing method, and any other — adds a `note:` that gives the shadowing declaration's location and the builtin's home, and repeats the `help:` line from (1).
3. A type prints bare when its bare name resolves to that same type at the site of the diagnostic, and as `Name (module)` when it does not. When two different types with the same name appear in one diagnostic, each prints as `Name (module)`, at every depth. Hover in the language server uses the same rule, but the header of a hover on a declaration always shows its module. *Names in Diagnostics*, below, gives the full rule and examples.
4. When a local binding hides a module qualifier (§10.1 *Qualified Access*):
   - A diagnostic at `q.y` whose cause is that `y` does not resolve on the local `q` adds a `note:` that gives the location of the local binding and names the hidden module and its import. The note appears only when the hidden module has a `pub` item named `y`.
   - The W0602 that the import gets because every `q.y` in the file resolves to a local adds a `note:` that gives the location of the first hiding binding in source order.
   - When a `q.y` diagnostic with the note from the first point fires, the import gets no W0602: one mistake gives one diagnostic.
5. When a reserved effect handle hides a module qualifier (§3c.4 *Effect Handle Operations*), the W0602 that the import gets because every `q.y` in the file resolves to a handle adds a `note:` that names the handle and its effect. For the handle of a user effect, the note also gives the position of the `!` row that declares the effect. For a built-in handle, the note says that the name is the built-in handle in every function. An E0505 at `q.y` through the handle does not remove that W0602. The warning is in the file before the fix, so the fix for E0505 (§4.4.7) does not add it.

```blink
type Handler {
    n: Int
}

fn with_db(h: Handler[DB]) { }    // error[TypeArgArity]: see below
```

```
error[TypeArgArity]: type `Handler` takes 0 type arguments, found 1
 --> app/effects.bl:5:15
  |
5 | fn with_db(h: Handler[DB]) { }
  |               ^^^^^^^^^^^
  |
  = note: `Handler` here is `type Handler` (app/effects.bl:1), which shadows the compiler-known `Handler[E]` (blink.core)
  = help: import blink.core.{Handler as EffectHandler}
```

Shadowing never changes what the compiler inserts. `x?`, `T?`, `for`, `..`, `with`, `async.spawn` and every other desugaring use the compiler-known type by identity (§3.4 *Type Name Resolution*, *Hygiene*).

#### Shadowing a Prelude Trait

A module that declares a prelude trait name (`trait Eq`, `trait Ord`, `trait Add`) has two traits with that name. They are different traits (§3.4 *Identity, not spelling, selects behavior*). Who wrote the name selects the trait:

- **A name that the user writes resolves by scope.** In the declaring module, a bound `T: Eq`, `impl Eq for P`, a supertrait clause `trait Shape: Eq`, and the argument of `@derive(Eq)` all name the local trait.
- **A form that the compiler inserts uses the compiler-known trait by identity** (§3.4 *Hygiene*). These forms are the operators (`==`, `!=`, `<`, `>`, `<=`, `>=`, and the arithmetic operators); the bounds that prelude declarations state (`Ord: Eq`, `Hash: Eq`, `Map`/`Set` keys, `assert_eq`, `assert_ne`, *Container Equality*); and the `Eq` supertrait that `@derive(Ord)` derives (§3.6.1 *Supertrait Auto-Derivation*).

So in a module that declares `trait Eq`, `a == b` needs the compiler-known `Eq` for the type of `a`. A bound `T: Eq` names the local trait, so it does not make `==` legal on a `T`. An impl of one trait never satisfies a bound on the other. When a diagnostic names both traits, each prints as `Name (module)` (rule 3 of *Diagnostics that involve a shadowing name*): "`P` implements `Eq (blink.core)` but not `Eq (geo.sim)`".

To name the compiler-known trait in a written position, import it under another name:

```blink
import blink.core.{Eq as CoreEq}

trait Eq {
    fn eq(self, other: Int) -> Bool
}                                    // warning[W1010]

@derive(CoreEq)
type P {
    x: Int
}

fn same[T: CoreEq](a: T, b: T) -> Bool {
    a == b
}

fn main() {
    assert(P { x: 1 } == P { x: 1 })
    assert(same(P { x: 1 }, P { x: 1 }))
}
```

**A shadow has module scope.** A shadow changes name lookup only in the module that declares it and in each module that imports that declaration. Every other module resolves the name to the compiler-known trait. A `trait Eq` in one module does not change what `Eq`, `==` or `@derive(Eq)` mean in a different module.

**`@derive` takes compiler-known traits only.** The argument of `@derive` resolves by scope. When it does not denote one of the derivable compiler-known traits (§3.6.1) by identity, the compiler reports E1402 `NotDerivable`. This covers a local shadow and every other user trait. When the argument is a shadow, the error has the `note:` and `help:` lines of rule 2 of *Diagnostics that involve a shadowing name*, and the `help:` line also gives the new `@derive` argument:

```blink
trait Eq {
    fn eq(self, other: Int) -> Bool
}

@derive(Eq)                          // error[NotDerivable]: see below
type P {
    x: Int
}
```

```
error[NotDerivable]: cannot derive `Eq`: it is not a compiler-known trait
 --> geo/sim.bl:5:9
  |
5 | @derive(Eq)
  |         ^^ `Eq` here is `trait Eq` (geo/sim.bl:1), a user trait
  |
  = note: @derive takes Eq, Ord, Hash, Clone, Display, Debug, Serialize, Deserialize (§3.6.1)
  = note: `Eq` here is `trait Eq` (geo/sim.bl:1), which shadows the compiler-known `Eq` (blink.core)
  = help: import blink.core.{Eq as CoreEq}
          then write @derive(CoreEq)
```

**W1010 on a trait that a desugaring uses.** When the shadowed prelude trait is one that a desugaring uses (§3.4 *Hygiene*, and the *Used by* column of *Prelude Traits*), the W1010 warning adds one `note:` line. The note names the forms in this module that still use the compiler-known trait. The spec sets the content of the note, not its words. The list of forms comes from those two places only, so a new desugaring adds to the note with no change here. `@derive(X)` is never in the list, because its argument resolves by scope.

```
warning[W1010]: name shadows compiler-known trait
 --> geo/sim.bl:1:7
  |
1 | trait Eq {
  |       ^^ shadows compiler-known trait `Eq` (blink.core)
  |
  = note: `==`, `!=`, `assert_eq` and Map/Set keys in this module still use `Eq` (blink.core)
  = help: to use the compiler-known trait in this module, import it under another name:
          import blink.core.{Eq as CoreEq}
```

Keywords and the literals `true` and `false` cannot be shadowed, because a keyword cannot name a binding (§2.23).

#### Names in Diagnostics

A diagnostic names types, traits, effects, type aliases and functions. This section gives the one rule for how each name prints. The rule is the same in an error, a warning, a `note:` line and the language server.

**A type.** A type prints bare when its bare name, in the scope at the site of the diagnostic, resolves to that same type. Otherwise it prints as `Name (module)`, with the full path of the module that declares the type. The suffix means: "this name is not in scope here as written; it lives in module `a.deep`". Traits, effects and type aliases follow the same rule. The site is the source position that the diagnostic points at. Types with the same name in other modules do not change the result.

For an item of the standard library, the module is the home of the item (§6.3.5 *A type that another module declares*), never an internal module. In a file that does not import the name, the `Request` of §4.4.1 prints as `Request (std.http)`:

```blink
fn main() ! Net.Connect {
    let n: Int = net.get("https://example.com")     // error[TypeError]: declared type Int but got Result[Response (std.http), NetError (std.net)]
}
```

The dotted path `a.deep.Box` never prints as a name. It is not legal source, because qualified access uses the last part of the module path (`deep.Box`, §10.1 *Qualified Access*). The main file has no special case: it takes its module name from its path, as any other file does (§10.1).

**Two types with one name.** When two different types with the same name appear in one diagnostic, each prints as `Name (module)`, also the one whose bare name resolves at the site (rule 3 of *Diagnostics that involve a shadowing name*).

`src/a/deep.bl`:

```blink
pub type Box {
    v: Int
}

pub fn mk() -> Box {
    Box { v: 1 }
}

pub fn grow(b: Box, n: Int) -> Box {
    Box { v: b.v + n }
}
```

`src/b.bl`:

```blink
pub type Box {
    w: Int
}

pub fn mk() -> Box {
    Box { w: 1 }
}
```

`src/main.bl`:

```blink
import a.deep
import b

type Box {
    z: Int
}

fn apply(f: fn() -> Int) -> Int {
    f()
}

fn swap(x: deep.Box) -> b.Box {
    b.mk()
}

fn main() ! IO {
    let x = deep.mk()
    io.println("{x.zzz}")                     // error[NoSuchField]
    let q: Box = b.mk()                       // error[TypeError]
    let r = Box { z: 1 }
    io.println("{r.nope}")                    // error[NoSuchField]
    let l: List[Int] = [deep.mk()]            // error[TypeError]
    let o: Option[b.Box] = Some(deep.mk())    // error[TypeError]
    let g: Int = swap                         // error[TypeError]
    let y = deep.grow(x, "two")               // error[TypeError]
    let n = apply(deep.mk)                    // error[TypeError]
    x.frob()                                  // error[UnresolvedMethod]
}
```

```
error[NoSuchField]: `Box (a.deep)` has no field `zzz`
error[TypeError]: variable `q`: declared type Box (main) but got Box (b)
error[NoSuchField]: `Box` has no field `nope`
error[TypeError]: variable `l`: declared type List[Int] but got List[Box (a.deep)]
error[TypeError]: variable `o`: declared type Option[Box (b)] but got Option[Box (a.deep)]
error[TypeError]: variable `g`: declared type Int but got fn(Box (a.deep)) -> Box (b)
error[TypeError]: argument 2 of `deep.grow` expects Int, got Str
error[TypeError]: argument 1 of `apply` expects fn() -> Int, got fn() -> Box (a.deep)
error[UnresolvedMethod]: no method `frob` on `Box (a.deep)`
```

- `x.zzz`: in `main.bl`, the bare name `Box` resolves to the `Box` of `main`, not to the type of `x`. So the type of `x` prints as `Box (a.deep)`.
- `q`: two different types named `Box` appear in one message, so each prints with its module.
- `r.nope`: the bare name `Box` resolves to the type of `r`, so it prints bare.
- `l`, `o` and `g`: the rule applies to each name at every depth, also inside type arguments and fn types. In `o`, the two `Box` types are a pair, so each prints with its module.

**No second type with the name.** The test is resolution at the site, not a search for namesakes. Change the program so that `b.bl` declares `Crate` in place of `Box`, and `main.bl` declares no `Box`. Then `x.zzz` still prints `Box (a.deep)`, because the bare name `Box` resolves to nothing in `main.bl`. After `import a.deep.{Box}` in `main.bl`, the bare name resolves to that type, and the message prints `Box`:

```blink
import a.deep
import a.deep.{Box}

fn main() ! IO {
    let x = deep.mk()
    io.println("{x.zzz}")    // error[NoSuchField]: `Box` has no field `zzz`
}
```

**Compiler-known types.** `Int`, `Str`, `Option` and the other compiler-known types (§10.6 *Compiler-Known Type Names (closed set)*) print bare, because their bare names resolve in every module. A user type that shadows one follows the same test. In a module that declares `type Handler`, the user type prints `Handler`, and the compiler-known type prints `Handler (blink.core)`.

**A function.** At a call, a diagnostic names the function as the call spells it. Away from any call, a function follows the rule for a type.

- At a call: a direct call `deep.grow(x, "two")` prints `deep.grow`, and a method call `x.frob()` prints `frob`. Types in the same message still follow the rule for a type, as in "no method `frob` on `Box (a.deep)`".
- Away from any call: a function passed as a value, as in `apply(deep.mk)`, a duplicate declaration (E1016, §2.12.1), and a `note:` that names a function that the site does not write. Such a name prints bare when it resolves at the site, and as `mk (a.deep)` when it does not. A duplicate declaration is in the module of the function, so it prints bare: "`f` is declared twice in module `main`".

A call and a type print in two different ways for this reason: the spelling of a call resolves at the site, and it is the code that the user edits and searches for. A type in a message is often one that the user never wrote at that site, such as the type of `deep.mk()`.

**Source code in a diagnostic.** The caret snippet shows the source as written. A `help:` or `fix:` line that gives code to write uses source spelling, because it is code and not a name in prose: `alpha.Point`, `import geo.{Shape}`. The rule of this section is for the names in the text of a message and its notes. For example, a pattern `geo.Shape { .. }` on a value of type `Point (geo)` has `geo.Shape` under the caret, and the message says `Shape (geo)` (§3.5 *Qualified names and the wrong type*).

**A diagnostic with no site.** A diagnostic with no source position, such as the failure of a link step or a build summary, has no scope to test. It prints every user type with its module: `Box (a.deep)`, `Box (main)`. Compiler-known types print bare.

**A diagnostic about a generic function.** A diagnostic about a generic function at one type argument uses the scope of the site that it points at. It never uses the scope of the file that declares the generic function.

`src/a/deep.bl`:

```blink
pub type Box {
    v: Int
}

pub trait Show {
    fn show(self) -> Str
}

pub fn mk() -> Box {
    Box { v: 1 }
}

pub fn describe[T: Show](t: T) -> Str {
    t.show()
}
```

`src/main.bl`:

```blink
import a.deep
import a.deep.{Show}

fn main() ! IO {
    io.println(deep.describe(deep.mk()))
}
```

```
error[TraitBoundNotSatisfied]: `Box (a.deep)` does not satisfy the Show bound on type parameter T of describe: it has no impl of Show
```

The bare name `Box` resolves in `deep.bl`, but the site is in `main.bl`, where it does not. `Show` resolves in `main.bl` through the import, so it prints bare.

**Hover.** Hover in the language server follows the same rule, with the cursor position as the site. There is one exception: the header of a hover on a declaration always shows the module of the declaration, also when its bare name resolves at the cursor. Types in the body of the hover follow the rule.

`src/a/deep.bl`:

```blink
pub type Box {
    v: Int
    next: Option[Box]
}
```

`src/main.bl`:

```blink
import a.deep.{Box}

fn main() ! IO {
    let b: Box = Box { v: 1, next: None }
    io.println("{b.v}")
}
```

A hover on `Box` in `let b: Box` shows:

```
type Box (a.deep)
    v: Int
    next: Option[Box]
```

The header names the module, so the reader sees where the type lives. In the body, the bare name `Box` resolves at the cursor, so it prints bare.

### 10.7 Standard Library Resolution

The standard library is a set of packages that ship with the Blink compiler. They are available to every Blink program without explicit declaration in `blink.toml`. The compiler treats them as **implicit dependencies** — they participate in the same resolution algorithm as explicit deps (§10.5), with no special resolution step.

#### Stdlib as Implicit Dependencies

Tier 1 stdlib packages (§8.1, OPEN_QUESTIONS §2.2) are injected into the dependency graph as if the user had declared them in `blink.toml`. They are pinned to the compiler version and cannot be overridden.

Conceptually, the compiler prepends these implicit entries before resolving dependencies. The entries are internal to the compiler. A user never writes them: a key under the reserved org `std` in `blink.toml` is E1011 (§8.9.2).

```toml
# Implicit — injected by compiler, not written by user
[dependencies]
"std/core" = { builtin = true }       # blink.core types (ConversionError, Range, Handler)
"std/collections" = { builtin = true } # additional collection utilities
"std/io" = { builtin = true }         # io.println, io.print, etc.
"std/fs" = { builtin = true }         # fs.read, fs.write, fs.list_dir
"std/toml" = { builtin = true }       # TOML parser
"std/json" = { builtin = true }       # JSON codec — completes Serialize/Deserialize (§10.7.1)
"std/semver" = { builtin = true }     # version parsing and constraint matching
```

The exact set of Tier 1 packages is determined by the compiler version. `blink --version` reports both: `blink 0.3.0 (stdlib 0.3.0)`.

#### Import Syntax

Stdlib packages live under the reserved org `std` (§8.9.2). Their import paths follow the `org/name` → `org.name` mapping of every dependency (§10.5): `std/toml` is `import std.toml`.

```blink
import std.toml                    // TOML parser
import std.semver                  // version parsing
import std.toml.{toml_parse, toml_get}  // selective import
```

The `std` prefix is mandatory. There are no bare stdlib imports — `import toml` resolves only to local `src/toml.bl`, never to stdlib. This avoids the ambiguity that plagues Python's stdlib (is `json` local or stdlib?) and matches Rust's `std::` convention.

The `blink.*` namespace remains reserved for compiler-internal pseudo-modules (`blink.core`, `blink.ffi`) that are part of the language definition, not distributable packages. Imports from this reserved namespace resolve as **recognized no-ops** — accepted, inert, never required, and never `ModuleNotFound`. The pseudo-modules' contents (`ffi`'s pointer types and operations per §9.1.1, and the `blink.core` names per §10.6 *Compiler-Known Type Names*) are compiler-known and usable without importing them; the import is an optional documentation marker (see [FFI import namespace resolution](../decisions/ffi-import-namespace-resolution.md)). The one import from these pseudo-modules that has an effect is an aliased one, `import blink.core.{X as Y}`: it binds `Y` to the compiler-known type, which a module that declares its own `X` needs (§10.6 *Shadowing Rules*).

#### Resolution Order

The resolution algorithm from §10.5 is unchanged:

1. Check local `src/` for a matching path
2. Check dependencies declared in `blink.toml` (resolved via `blink.lock`) — **stdlib packages are included here as implicit entries**
3. No match → compile error

Local modules shadow stdlib with warning W1000 (same as any dependency shadowing). No `blink.toml` entry overrides the bundled version: a key under the reserved org `std` is E1011 (§8.9.2).

#### Physical Location

Stdlib source ships with the toolchain. The compiler finds it without environment variables and without configuration. This satisfies the existing 5-0 decision: "no env vars, no configurable roots."

When the compiler encounters `import std.toml`, it resolves to the `toml` module of the bundled stdlib through the normal dependency resolution path.

#### All Stdlib is Implicit

All standard library packages — including web-service modules like `std.http`, `std.db`, `std.term` — ship with the compiler and are available as implicit dependencies. There is no tier-2 concept; `std.*` means "ships with the compiler, always available, version-locked."

This was decided by panel vote (3-2, see `decisions/stdlib-tier-architecture.md`). The rationale: a single-tier stdlib minimizes resolution complexity, eliminates "which is tier-1 vs tier-2?" confusion, and provides the best LLM code generation accuracy. If a module doesn't belong in stdlib, it should be an ecosystem package without the `std.*` prefix.

**Stagnation mitigation:** Frequent point releases for stdlib fixes, the edition system for API evolution (§11), and intentionally small stdlib surface area. Only include modules where there's a clear single "right" design.

```toml
# All implicit — injected by compiler, not written by user
"std/core" = { builtin = true }
"std/fs" = { builtin = true }
"std/toml" = { builtin = true }
"std/semver" = { builtin = true }
"std/json" = { builtin = true }
"std/http" = { builtin = true }
"std/db" = { builtin = true }
"std/term" = { builtin = true }
```

#### 10.7.1 Web-Service Module Classification

The following modules ship with the compiler as part of the standard library. `Template[C]` and the traits `Serialize` and `Deserialize` are compiler-known (*Compiler-Known Type Names*, *Prelude Traits*). The other types of the web-service surface are not. `Request` and `Response` live in `std.http` (§4.4.1). `NetError` and `TlsFailure` live in `std.net`, and `std.http` re-exports them. `JsonValue` and `JsonError` live in `std.json`. Code reaches each of them through `import`. Convenience modules provide ergonomic layers above these primitives.

| Module | Description |
|--------|-------------|
| `std.json` | JSON codec — `parse`, `stringify`, `decode[T]`, `encode[T]`, `pretty`. Completes `@derive(Serialize)` |
| `std.http` | HTTP client convenience: builder patterns, retry, redirects, connection pooling |
| `std.http.server` | HTTP server: routing, middleware, error handling |
| `std.db` | Database effect API: `DB.Read`, `DB.Write`, `Template[DB]`, `Row` and `DBError` (§4.4.13), `Stmt` (§4.4.10). No driver: the SQLite driver is the package `blinklang/sqlite` (§4.7.2) |
| `std.term` | Terminal styling, ANSI colors, TTY detection, cursor control |

#### Stdlib Errors

| Code | Error | Cause |
|------|-------|-------|
| E1050 | Stdlib not found | Compiler installation is incomplete or corrupted |
| E1051 | Stdlib version mismatch | Lockfile records a different stdlib version than current compiler |

```
error[E1050]: stdlib module not found
 --> app.bl:2:1
  |
2 | import std.toml
  |        ^^^^^^^^ module `std.toml` not found
  |
  = help: your Blink installation may be incomplete; reinstall with `blink self update`
```

### 10.8 Visibility Enforcement

The `pub` keyword controls which items other modules can use. The compiler enforces this at compile time.

```blink
// auth/token.bl

fn validate_format(token: Str) -> Bool {
    token.len() > 0 && token.contains(".")
}

pub fn verify(token: Str) -> Result[Claims, AuthError] ! Crypto {
    if !validate_format(token) {
        return Err(AuthError { message: "invalid token format" })
    }
    // ... verification logic
}
```

When another module writes `import auth.token.{verify}`, it can call `verify`. It **cannot** call the non-`pub` helper `validate_format` in the same file. The compiler rejects the call:

```
error[E1003]: item `validate_format` is private to module `auth.token`
 --> app.bl:5:12
  |
5 |     let ok = validate_format(raw)
  |              ^^^^^^^^^^^^^^^^ not accessible from this module
  |
  = note: `validate_format` is defined in `auth.token` but not marked `pub`
  = help: if this item should be accessible, add `pub` to its declaration
```

The rules:

1. When a function call or type reference crosses a module boundary, the compiler checks the `pub` status of the item.
2. A non-`pub` item from another module produces error E1003 (*Import Errors*, §10.5).
3. Items within the same module can access all sibling items regardless of `pub`.

`pub` is a **hard guarantee**, not advisory. Code that compiles respects all module boundaries.

---

## 11. Metadata & Annotations

Annotations use the `@` prefix and are compiler-checked. They are not comments, not decorators, not optional. They participate in type checking, verification, optimization, and tooling.

### 11.1 Complete Annotation Reference

This table is the one normative list of annotations. Every other list of annotations, in this spec, in the `blink llms` docs or in the toolchain, refers to this table or is generated from it. The set is closed: there are no user-defined annotations. To add, remove or change a row needs a panel vote and an edit to this table in the same change.

The rows are in canonical order (see *Canonical Ordering* below).

In the Target column, `type` means a declaration that creates a type: a struct, an enum or a newtype. A type alias (`type X = <type>`) creates no type. It is another name for a type that exists, so it is a target of its own, `type alias`. A row lists `type alias` only where its annotation describes the name or the declaration site. Every other row that lists `type` does not apply to a type alias (rule 2).

| Annotation | Target | Repeats | Meaning | Status |
|------------|--------|---------|---------|--------|
| `@capabilities(list)` | module | no | Hard ceiling on the effects this module may perform. See §10.3. | checked |
| `@derive(Trait, ...)` | type | no | Generates trait implementations. Seven compiler-known traits only: `Eq`, `Ord`, `Hash`, `Clone`, `Debug`, `Serialize`, `Deserialize`. Each derived implementation obeys the laws in §3.6.1 *Derive Laws*. Any other argument, `Display` included, is `NotDerivable` (E1402). | checked |
| `@handle_all` | effect | no | Every handler of this effect should implement each primitive operation. Covers the sub-effects; on a nested sub-effect, covers only that sub-effect. A handler that omits one gets the warning `PartialHandler` (W0545). The stdlib marks `Rand`, `Time` and `IO.Read`. See §4.7.1. | checked |
| `@src(kind: "ID")` | fn, type, type alias, module | yes: the links add up | Provenance link to a requirement, design doc, issue or compliance mandate. See §11.3. | tool-checked (`blink trace`) |
| `@requires(expr)` | fn, trait method | yes: all must hold | Precondition. Must hold when the function is called. See §3b. | checked |
| `@ensures(expr)` | fn, trait method | yes: all must hold | Postcondition. Must hold when the function returns. `result` refers to the return value. See §3b. | checked |
| `@where(expr)` | fn, type | no | Constraint on generics, or a refinement. | checked |
| `@invariant(expr)` | type | yes: all must hold | Must hold for every value of this type at all times. Checked statically, and at run time on construction and mutation. See §3b.2. | checked |
| `@pure` | fn | no | The function's effective row is empty, or holds only `Arena`. A function with any other effect in its row is `ImpureBodyForPureAnnotation` (E1307). See §3b.2, §4.16.3. | checked |
| `@perf(constraint)` | fn | yes: all must hold | Performance contract. A benchmark assertion, not statically provable. See §11.2. | tool-checked (`blink bench --check-contracts`) |
| `@ffi("lib", "sym")` | module-level fn; module-level `let` (§9.1 *`@ffi let` — Foreign Constants*) | no | Declares a foreign function binding. A fn in an `impl` or `trait` block, and a type-scoped `fn T.name`, is not a target (E1110). See §9.1. | checked |
| `@ffi.struct(header, name)` | type | no | The type mirrors the named C struct from the named header. See §9.1.3. | checked |
| `@ffi.opaque(header, name)` | type | no | The type is an opaque handle to the named C type. See §9.1.4. | checked |
| `@runtime("symbol")` | module-level fn or bodiless type | no | `lib/std` only. Binds a function of the Blink runtime, or declares a handle to a C type that the runtime owns (§9.1.4 *A Runtime-Owned Handle*); the symbol starts with `blink_`. Any other package, or any other symbol, is `InvalidRuntimeBinding` (E0849). See §9.1 *`@runtime` — The Runtime Bridge*. | checked |
| `@trusted(audit: "ID")` | fn | no | Records a claim the compiler assumes: an FFI binding matches its foreign code, or an audit-gated diagnostic is safe to suppress. `audit:` is required, and `ID` must name a record in `audits.toml` (`AuditRecordNotFound`). Never makes an `@ffi` fn `pub` (E0801). | checked |
| `@alt("ID", "desc")` | fn | no | Marks an alternative implementation. See §8.7. | tool-checked (`blink alt`) |
| `@verify(fallback: "runtime" \| "error" \| "trust")` | fn, trait method | no | What happens when the solver cannot prove or disprove a contract: a runtime check (the default), compile error V0003, or no check. A trait method takes `"runtime"` or `"error"` only (E0913). See §3b.4. | checked |
| `@tags("tag", ...)` | test block | no | String tags for test filtering. See §2.20. | checked |
| `@skip` or `@skip("reason")` | test block | no | Static, unconditional skip: the compiler type-checks the body and the runner does not run it. For a skip that depends on run-time state, call `skip()` in the body instead. See §2.20 *Skipping Tests*. | checked |
| `@allow(WarningName, ...)` | fn, type, type alias, test block | yes: the names add up | Suppresses the named warnings inside the annotated function, or inside the type declaration and its body. On a test block it suppresses the named warnings in the whole body, including closures and `assert_panics` blocks written in it. It does not reach an `impl` block declared apart from the type. Overrides `blink.toml` `[lints]` for that scope. An argument that is not a live diagnostic name is `UnknownDiagnosticName` (E0842); a live name that is not a warning name is `NotAWarningName` (E0847). See §4.16.8. | checked |
| `@deprecated(since, removal, replacement, fix)` | fn, type, type alias, trait method | no | Deprecates **use**: a call, or a reference to the type. Each key is written `key: value`, and the keys may come in any order. Keys: `since` (edition, required), `removal` (edition, optional), `replacement` (qualified name, optional), `fix` (`"replace"`/`"inline"`/`"manual"`, optional). W2000 when the current edition is before `removal`, E2001 from `removal` on. A `fix` of `"replace"` or `"inline"` gives a machine-applicable fix. On a trait method it deprecates calls, not overrides; for overrides see `@deprecate_override`. See §8.16.2. | checked |
| `@deprecate_override` | trait method with a default body | no | Deprecates **overriding** the default: an impl that overrides it gets `OverrideOfDeprecatedDefault` (W0731) at the override. Calls are not affected. It is the first step of the move to `final` (§3.6 *The `final` Modifier*). A method may carry both `@deprecated` and `@deprecate_override`. | checked |

#### Status

The Status column says what checks a row:

- **checked**: the compiler checks the annotation.
- **tool-checked**: the compiler checks the target and the argument shape; the named tool checks the claim.

**A row works only when its checker exists.** Each annotation is a claim. A toolchain that does not check a row's claim, in the compiler for a checked row or in the named tool for a tool-checked row, rejects the annotation with `AnnotationNotSupported`. The same holds for one form of a row, such as `@verify(fallback: "error")`. The message names the annotation and the missing checker, and says that the spec allows the form. The toolchain never accepts an annotation that nothing checks.

```
error[AnnotationNotSupported]: `@perf` is not supported by this toolchain
  --> src/batch.bl:3:1
   |
 3 | @perf(p99 < 200ms)
   | ^^^^^^^^^^^^^^^^^^ `@perf` is checked by `blink bench --check-contracts`, which this toolchain does not have
   |
   = note: the annotation is valid Blink; this toolchain cannot check it yet
```

#### Rules for Every Annotation

1. **Unknown names.** A name that is not in the table is `UnknownAnnotation`. The diagnostic gives the nearest name in the table. For some names it gives a fixed hint instead:
   - `@modifies` names the `State` effect (§4.16.1), which tracks writes to module-level state.
   - Common names from other languages, such as `@inline`, `@override` and `@test`, name the Blink form, if there is one.

   `@effects` keeps its own diagnostic, `EffectsAnnotationRemoved` (§9.1). `@module` keeps its own diagnostic too, `InvalidModuleAnnotation` (E1008, §10.1): it is not `UnknownAnnotation`, because the name was once in the table.
2. **Targets.** An annotation on a target that its row does not list is `UnexpectedAnnotation` (E1110). This includes `@derive`, `@where`, `@invariant`, `@ffi.struct` and `@ffi.opaque` on a type alias. *Annotations on a Type Alias* below shows the case.
3. **Repeats.** A name may occur only once on one declaration, unless its row says it repeats. A second occurrence is `DuplicateAnnotation`. The Repeats column says how repeated occurrences combine.
4. **Arguments.** The Annotation column of a row writes the one form that row accepts. Arguments that do not match that form are `AnnotationArguments` (E1134). It is an error. It is never a warning, and the compiler never accepts it. These are the cases:
   - Arguments on a row that takes none: `@handle_all(B)`, `@pure(x)`.
   - No arguments on a row that needs them: `@requires`, `@derive`.
   - The wrong number of arguments, or an argument of the wrong kind: `@ffi("c", "abs", "extra")`, `@skip(1, 2)`.
   - A named key that the row does not list: `@trusted(why: "x")`, `@verify(mode: "error")`.

   The compiler reads any argument list in one general form and then compares it with the row. It does this before it looks up any name or scope, so a mismatch never causes a second error from name lookup. A list that does not parse at all ends at its closing `)`, and the rest of the declaration is still checked.

   An annotation gets one diagnostic. Where a row has its own code for the exact failure, that code is the diagnostic: a bare `@trusted` is `TrustedRequiresAudit` (E0836), `@derive(Foo)` is `NotDerivable` (E1402), and the `@allow` and `@verify` codes in the table keep their cases (E0842, E0847, E0913). An unknown key is always `AnnotationArguments`, `@trusted` included.

   An annotation with a mismatch is invalid. The compiler does not check its claim, but it still checks the rest of the declaration.

   The primary span is the bad argument. When there are too many arguments, it is the first extra argument. When there are too few, it is the argument list. When the annotation has no argument list, it is the annotation name. The help prints the form of the row from the Annotation column. For an unknown key that is close to a key the row lists, the help also says which key the user probably meant.

   The language server offers one quick fix, "remove arguments", on a row that takes none. It offers no other automatic fix, because a fix that wrote a new argument list would guess the value. `blink fmt` leaves an annotation with a mismatch as it is written. It does not report this error.

```
error[AnnotationArguments]: `@ffi` takes 2 arguments, found 3
  --> src/clib.bl:3:18
   |
 3 | @ffi("c", "abs", "extra")
   |                  ^^^^^^^ this argument is extra
   |
   = help: the form is `@ffi("lib", "sym")`
```

```
error[AnnotationArguments]: `@handle_all` takes no arguments
  --> src/clock.bl:1:13
   |
 1 | @handle_all(B)
   |             ^ this annotation takes no arguments
   |
   = help: the form is `@handle_all`
```

   A second `@handle_all` on the same effect is not this error. It is `DuplicateAnnotation` (rule 3).

#### Annotations on a Type Alias

An alias has the identity of the type it names (§3.4 *Newtypes*). It has no impls, fields, invariant or layout of its own. For this reason `@derive`, `@where`, `@invariant`, `@ffi.struct` and `@ffi.opaque` need a declaration that creates a type, and each is E1110 on an alias. `@src`, `@deprecated` and `@allow` describe the name or the declaration site, and they stay legal.

The rule is the same for every alias target: a struct or enum of this package, a tuple, a built-in type, a container, a type from another package, and a generic alias.

```blink
@derive(Hash, Eq)
type K = (Int, Str)
// error[E1110]: `@derive` does not apply to a type alias
//   `K` is another name for `(Int, Str)`
//   help: `(Int, Str)` already has `Hash` and `Eq` (§3.8)
//   help: for a distinct type, declare a newtype and put `@derive` on it:
//         type K { value: (Int, Str) }
//   fix: delete the attribute line

type Plain { x: Int }

@derive(Debug)
type A = Plain
// error[E1110]: `@derive` does not apply to a type alias
//   `A` is another name for `Plain`
//   help: put `@derive(Debug)` on `type Plain`
//   fix: delete the attribute line

@derive(Hash, Eq)
type L = List[Int]
// error[E1110]: `@derive` does not apply to a type alias
//   `L` is another name for `List[Int]`
//   note: `List[Int]` cannot gain `Hash`, so `L` is not a valid `Map` key or `Set` element (E1400)
//   fix: delete the attribute line

@derive(Debug)
type Pair[T] = (T, T)
// error[E1110]: `@derive` does not apply to a type alias
//   `Pair` is another name for `(T, T)`
//   fix: delete the attribute line

@src(req: "ID-7")
@deprecated(since: "2026", replacement: "AccountId")
type UserId = Int

@allow(DeprecatedUsage)
type Legacy = UserId
// both compile: each annotation describes the name, not the aliased type

@invariant(self > 0)
type Count = Int
// error[E1110]: `@invariant` does not apply to a type alias
//   `Count` is another name for `Int`
//   help: declare a newtype: `type Count { value: Int }`
```

The fix of the E1110 on `@derive` deletes the attribute line, for every alias. It never moves the derive to another declaration. Deleting does not change what the program means, because a derive on an alias grants nothing. When the alias names a struct or enum of this package, the help names that declaration, so that the author can put the derive there.

`@where` as written above a type alias is E1110. A refinement written after the aliased type, `type Port = Int @where(self > 0)` (§3b.1), is part of the type that the alias names. It is not an annotation on the alias.

#### Canonical Ordering

`blink fmt` enforces a deterministic annotation order. No style debates.

```blink
@capabilities(DB, Crypto)             // 1. capability budget
@src(req: "AUTH-001")                 // 2. provenance

@src(req: "AUTH-001")                 // 3. provenance (on function)
@requires(email.len() > 0)           // 4. preconditions
@ensures(result.is_ok() => result.unwrap().token.is_valid())  // 5. postconditions
@perf(p99 < 200ms)                   // 6. performance contracts
@deprecated(since: "2026", removal: "2028", replacement: "login_v2", fix: "replace")  // 7. deprecation
pub fn login(email: Str, pwd: Str) -> Result[Session, AuthError] ! DB, Crypto {
    // ...
}
```

The order is the row order of the table in §11.1: `@capabilities` > `@derive` > `@handle_all` > `@src` > `@requires` > `@ensures` > `@where` > `@invariant` > `@pure` > `@perf` > `@ffi` > `@ffi.struct` > `@ffi.opaque` > `@runtime` > `@trusted` > `@alt` > `@verify` > `@tags` > `@skip` > `@allow` > `@deprecated` > `@deprecate_override`.

The audit pin hash takes annotations in this order (§9.1 *Pins — What the Hash Covers*), so `blink fmt` never makes a pin stale. A change to this row order changes every hash and bumps the pin prefix.

Rationale: metadata about the container (module, capabilities) comes first. Then provenance (why does this exist?). Then contracts (what must be true?). Then operational concerns (performance, FFI). Then test metadata. Then lifecycle (alternatives, deprecation).

### 11.2 Performance Contracts (`@perf`)

Performance contracts are **benchmark assertions**. They are explicitly NOT statically provable — the SMT solver does not attempt to verify them. They exist in a separate verification domain from `@requires`/`@ensures`.

```blink
@perf(p99 < 200ms)
@perf(memory < 50mb)
@perf(throughput > 1000rps)
pub fn process_batch(items: List[Item]) -> Summary ! DB, IO {
    // ...
}
```

#### What `@perf` Is

- A **benchmark target** checked by `blink bench --check-contracts`
- A **CI gate** — the benchmark runner fails if the constraint is violated
- A **regression detector** — performance changes are caught the same way type errors are
- A **documentation signal** — developers and AI know the performance expectations from the signature

#### What `@perf` Is Not

- Not a compile-time guarantee. The compiler does not attempt to prove performance properties.
- Not a runtime enforcement mechanism. `@perf` does not insert timing checks into production code.
- Not a contract in the formal verification sense. It will never be fed to the SMT solver.

#### Supported Constraints

| Constraint | Meaning | Example |
|------------|---------|---------|
| `p50 < Xms` | 50th percentile latency | `@perf(p50 < 50ms)` |
| `p95 < Xms` | 95th percentile latency | `@perf(p95 < 150ms)` |
| `p99 < Xms` | 99th percentile latency | `@perf(p99 < 200ms)` |
| `memory < Xmb` | Peak memory usage | `@perf(memory < 50mb)` |
| `throughput > Xrps` | Requests per second | `@perf(throughput > 1000rps)` |
| `allocs < N` | Heap allocations per call | `@perf(allocs < 100)` |

#### Usage in CI

```sh
blink bench                     # run all benchmarks
blink bench --check-contracts   # run and fail if any @perf violated
blink bench --module auth       # benchmark a specific module
blink bench --json              # structured output for CI integration
```

Example CI failure:

```
$ blink bench --check-contracts

FAIL  auth.login
  @perf(p99 < 200ms) — measured p99: 342ms (exceeded by 142ms)
  Benchmark: 10000 iterations, 3 warmup rounds

PASS  auth.check_rate
  @perf(p99 < 50ms) — measured p99: 12ms

1 of 2 performance contracts violated.
```

### 11.3 Provenance (`@src`)

Provenance links code to the external artifacts that justify its existence. Four categories are supported:

| Kind | Purpose | Example |
|------|---------|---------|
| `req` | Requirement document | `@src(req: "AUTH-001")` |
| `design` | Design document or RFC | `@src(design: "RFC-2026-07")` |
| `issue` | Issue tracker reference | `@src(issue: "GH-1234")` |
| `compliance` | Regulatory or compliance mandate | `@src(compliance: "SOC2-CC6.1")` |

Multiple `@src` annotations can stack:

```blink
@src(req: "AUTH-001")
@src(design: "RFC-2026-07")
@src(issue: "GH-1234")
@src(compliance: "SOC2-CC6.1")
pub fn login(email: Str, pwd: Str) -> Result[Session, AuthError] ! DB, Crypto {
    // ...
}
```

#### Provenance on Types

Types can carry provenance too — useful when a type exists because of a specific requirement:

```blink
@src(compliance: "PCI-DSS-3.4")
@invariant(self.value.len() == 16)
pub type MaskedCardNumber {
    value: Str
}
```

An alias can carry provenance too (§11.1 *Annotations on a Type Alias*). The link is to the alias name, not to the aliased type: `@src(req: "ID-7")` on `type UserId = Int` links `UserId` and does not link `Int`.

#### Provenance on Modules

Module-level provenance applies to the entire module:

```blink
// src/auth.bl
@src(req: "AUTH-001", "AUTH-002", "AUTH-003")
@src(design: "RFC-2026-07")

// All functions in this file inherit the module-level provenance context
```

#### Tooling Integration

Provenance is queryable through the compiler-as-service API and the CLI:

```sh
blink trace AUTH-001              # find all code linked to AUTH-001
blink trace --reverse auth.login  # find all artifacts linked to auth.login
blink trace --coverage            # report which requirements have implementing code
blink trace --orphans             # find code with no provenance links
blink trace --stale               # find provenance links to closed/deleted issues
```

The `--coverage` report is designed for compliance audits:

```
$ blink trace --coverage

Requirement Coverage:
  AUTH-001  4 functions, 2 tests    COVERED
  AUTH-002  2 functions, 1 test     COVERED
  AUTH-003  0 functions, 0 tests    MISSING
  PAY-001   3 functions, 0 tests    PARTIAL (no tests)

Coverage: 2/4 fully covered (50%)
```

Provenance is metadata — it has zero runtime cost, zero impact on compilation, and zero interaction with the type system. It exists purely for traceability and tooling. But it is compiler-tracked, meaning the compiler knows about it and exposes it through the query API. It is not a comment that can silently drift.
