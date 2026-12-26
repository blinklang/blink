## 3. Type System

### 3.1 Overview

Blink's type system exists to serve a single goal: **make incorrect programs unrepresentable**. Not aspirationally, not eventually -- at compile time, before a single byte of machine code is emitted.

The foundation is Hindley-Milner type inference extended with algebraic data types, traits, and targeted verification features. This is not a novel combination. ML, Haskell, Rust, and OCaml have proven these ideas over decades. What Blink adds is a pragmatic verification layer -- refinement types and contracts backed by an SMT solver -- that captures the 90% of dependent-type value that matters in practice, without the 90% of dependent-type complexity that makes languages unusable.

**Design philosophy:**

1. **Types are documentation the compiler enforces.** A function signature in Blink tells you its inputs, outputs, effects, failure modes, and value constraints. An AI agent (or a human) can understand a function's contract from its signature alone, without reading the body. This is locality of reasoning applied to types.

2. **Prove, don't test.** Testing checks examples. Types check universals. A test says "this worked for these 5 inputs." A type says "this works for all inputs, forever." The type system is the primary correctness mechanism; tests are the fallback for properties that can't be expressed as types.

3. **Progressive verification.** Not every function needs SMT-backed contracts. Simple functions get simple types. Critical functions get refinement types and contracts. The type system scales from "just annotate the signature" to "formally verify this precondition" without forcing the heavy machinery on code that doesn't need it.

4. **Inference is a token budget.** Every type annotation an AI writes costs tokens. Every annotation a human writes costs keystrokes. The inference engine should eliminate redundant annotations everywhere it can -- but never at function boundaries, where types serve as API documentation.

#### Diagnostic Discipline (normative)

Three rules govern every diagnostic the type system emits. They constrain diagnostics not yet written, and each is checkable one diagnostic at a time.

1. **Never emit a diagnostic whose prescribed repair does not exist.** If a rule rejects a program, some edit the diagnostic names must make the program legal. A `help:` that cannot be followed is worse than silence, because both a human and a tool will follow it — and a machine-applicable fix that compiles while deleting the construct the user needed is the worst outcome of all.

2. **Every typing rule must be visible to `blink check`.** No rule is enforced only at codegen. A rule the front end cannot see is a rule no editor, no formatter, no fixer, and no agent in a loop can act on, and it turns a user error into an internal compiler error.

3. **Diagnostics at one program point must converge.** When more than one diagnostic fires at the same point, at least one prescribed repair, applied, must discharge all of them — and it must be the repair the diagnostic names *first*. Two diagnostics that each demand the opposite of the other leave the user with no terminating edit; a converging repair that is offered second is a guarantee a mechanical fixer never reaches.

---

### 3.2 Built-in Types

```blink
// Numeric
Int             // 64-bit signed integer. The default. Use this.
I8, I16, I32    // Sized signed integers (when you actually need them)
U8, U16, U32, U64  // Unsigned integers
Float           // 64-bit IEEE 754 floating point

// Text
Str             // UTF-8 string
Char            // Unicode scalar value

// Logic
Bool            // true, false

// Unit
()              // The unit type. One value. No information.

// Bottom
Never           // The bottom type. No values. The type of code that cannot finish.

// Collections
List[T]         // Growable ordered sequence
Map[K, V]       // Hash map
Set[T]          // Hash set

// Core ADTs (defined in stdlib, special compiler support)
Option[T]       // Some(value) | None. Written T? in a type
Result[T, E]    // Ok(value) | Err(error)
```

**`Never` is the bottom type.** `Never` has no values. It is the type of a construct that cannot finish normally: a call to `panic(...)`, `todo()` or `unreachable()` (§2.20), a call to a function declared `-> Never`, a jump (§2.11 *Jumps*), or a `loop` that no `break` targets. §3.3 *Divergence and Body Completeness* lists every such construct. No literal, constructor or conversion makes a `Never`. Only a construct that diverges (§3.3) has this type. A program may write `Never` in any type position: a return type, a parameter, a field, a `let` annotation, or a type argument such as `Result[Int, Never]`. `Never` is a subtype of every type. Inference never chooses `Never` for a slot that the program left open (§3.4 *Under-Determined Types*). `Never` is not `()`: `()` has one value, and `Never` has none.

Because `Never` is a subtype of every type (§3.3), a value of type `Never` fits wherever any type is expected. This does not go through a type constructor: `List[Never]` is not a `List[Int]`, `Result[Int, Never]` is not a `Result[Int, Str]`, and `fn() -> Never` is not a `fn() -> Int`. To widen such a value, take it apart and build it again:

```blink
fn load() -> Result[Int, Str] {
    let r: Result[Int, Never] = Ok(3)
    match r {
        Ok(v) => Ok(v),
        Err(e) => e,
    }
}
```

The `Err(e)` arm is required (§3.5 *Exhaustiveness*). Its body `e` has type `Never`, so it fits the declared return type `Result[Int, Str]`. A type mismatch (E0300) between a type that has `Never` as a type argument and a wider type names this `match` rewrite as its repair. It may also name a `map_err` call with the target error type written out.

`Never` implements no trait unless the prelude declares an impl of that trait for `Never`. No rule derives an impl for `Never` from the fact that it has no values.

The prelude declares seven impls for `Never`: `Eq`, `Ord`, `Hash`, `Clone`, `Debug`, `Display` and `Serialize`. This list is closed. **Each prelude impl for `Never` holds only methods that take a `Never` argument.** That sentence limits the list. It does not give `Never` an impl of each trait that meets it. So `Never` has no `Deserialize` (`from_json` is static), no `Default`, no `From` or `TryFrom` in either direction, and none of the numeric operator traits. No method of these impls can run, because no value of type `Never` exists. The spec states no `debug()` or `display()` text for `Never`, and the laws that tie `Ord`, `Hash` and `Debug` to `Eq` (§3.6) hold with nothing to check.

These impls let the conditional container impls (§3.6 *Container Equality*, *Debug vs Display*) and user derives reach a type argument that is `Never`:

```blink
@derive(Eq, Hash, Debug)
type Key[E] { id: Int, tag: E }

fn first(r: Result[Int, Never]) -> Int {
    assert_eq(r, r)              // Eq and Debug on Result[Int, Never]
    let shown = "{r.debug()}"    // "Ok(3)" when r is Ok(3)
    r.unwrap()                   // unwrap needs Debug on the Err arm
}
```

`"{r}"` is still an error (E0523) for every `Result`, because `Result` has no `Display` (§3.6 *Debug vs Display*). `Key[Never]` is a valid type: it is `Eq`, `Hash` and `Debug`, but it has no values.

When a trait bound fails because `Never` has no impl of the trait (E0306), the error adds a `note:` that lists the seven impls above and a `help:`. When the `Never` is a type argument of a value's type, and the type that the `match` rewrite above gives meets the bound, the help names that rewrite. Otherwise the help names the bound that failed. The error never suggests deriving or implementing the trait for `Never`.

`-> Never` does not remove the effect row. `fn exit(code: Int) -> Never` in `Env.Exit` (§4.4.3) still needs `! Env.Exit` at each call.

**Why short names.** `Str` not `String`. `Int` not `Integer`. `Bool` not `Boolean`. These are the most-written types in any codebase. Over thousands of occurrences, 3 characters vs 6 saves real token budget. All types are PascalCase -- no special casing rules, no distinction between "primitive" and "user-defined." `Str` and `UserProfile` follow the same convention.

**Why one default `Int`.** Rust's numeric type matrix (`i8`/`i16`/`i32`/`i64`/`u8`/.../`usize`/`isize`) is a decision tree that produces wrong answers. LLMs pick `i32` when they mean `i64`, `usize` when they mean `u64`, and `u32` for values that go negative. Blink has `Int`. It's 64-bit. It's signed. It handles every integer you'll encounter in application code. The sized variants (`I8`, `U16`, etc.) exist for interop, binary protocols, and performance-critical paths where you've measured and know you need them.

**Why `Float` not `F32`/`F64`.** Same reasoning. 64-bit is correct for virtually all floating-point work. If you need 32-bit floats (GPU interop, large arrays where memory matters), that's a future extension, not a v1 concern.

**One Spelling for List and Option Types.** Each of these types has one spelling in a type position (Principle 2):

| Type | Spelling | Not a spelling |
|------|----------|----------------|
| List of `T` | `List[T]` | `[T]` |
| Option of `T` | `T?` | `Option[T]` |

A type position is a parameter, return, field, `let` or type alias annotation, a type argument inside another type, and an explicit type-argument list at a call.

- **`[T]` in a type** is `ListTypeBrackets` (E1131). A generic binder list (`fn f[T]`, `impl[T]`) is not a type. The machine-applicable fix writes `List[T]`. In an expression, square brackets keep their meaning: `[1, 2]` is a list literal and `[..a, ..b]` is a spread.
- **`Option[T]` in a type** is `OptionTypeLongForm` (E1132). The machine-applicable fix writes `T?`, also inside other types: `List[Option[Int]]` becomes `List[Int?]`, and `f[Option[Int]](x)` becomes `f[Int?](x)`.
- **`Option` stays a name.** A path (`Option.Some`), the self type of an `impl` header, a trait bound and prose keep the name `Option`. Only the type positions above take `T?`.
- **`?` is a type suffix.** It applies to the type before it: `List[Int]?` is an optional list, `List[Int?]` is a list of optional values, and `(Int, Str)?` is an optional tuple.
- **Nested Option.** The type parser reads a `??` token as two `?` suffixes, so `Int??` is `Option[Option[Int]]`. In an expression, `??` stays the defaulting operator.
- **Identity.** `T?` names the compiler-known `Option` by identity, so a user type named `Option` does not change it (§10.6 *Shadowing Rules*).
- **No warning release.** E1131 and E1132 are errors at once. Each keeps its machine-applicable fix.

`blink fmt` writes `List[T]` and `T?`. No setting picks another spelling. Diagnostics and their fixes print types the same way: `expected Str?, found Int`, and the E0301 fix `: List[T]`.

```blink
type Profile {
    name: Str
    tags: List[Str]
    bio: Str?
    scores: List[Int?]
}

fn first_tag(p: Profile) -> Str? {
    p.tags.get(0)
}

fn lookup(cache: Map[Str, Int?], key: Str) -> Int?? {
    cache.get(key)
}
```

**Why one spelling.** Two spellings of one type is a choice with no effect on the program, and Principle 2 removes such choices. `T?` is the short form of the most common wrapper and the §2.2 locked spelling. `[T]` saved four characters, but it is the same text as a list literal and a generic binder, so `List[T]` stays the one list spelling. Making the long Option form a diagnostic, and not only a formatter rewrite, keeps one spelling in code that never goes through `blink fmt`. (Panel vote: see [Single Type Spellings rationale](../decisions/type-sugar-single-spelling.md).)

**Why `Option` and `Result` are built-in.** These aren't library types bolted on after the fact. The compiler understands them: `T?` is the type-position spelling of `Option[T]`, the `?` operator desugars to a match on `Result`, `??` desugars to a match on `Option`. Special syntax demands special compiler support.

**Stdlib API surface: methods only.** Built-in types expose their API exclusively through trait methods — `.len()`, `.split()`, `.push()`, `.write()`, etc. No function form of a built-in method exists. There is one way to call an operation on a built-in type: method syntax. Constructors use static method syntax on the type name (`Bytes.new()`, `StringBuilder.with_capacity(1024)`, `Duration.ms(100)`). This follows Principle 2 — no decision point between `s.len()` and `str_len(s)`. (Panel vote: 4-1. See [Stdlib API Surface rationale](../decisions/stdlib-api-surface.md).)

**The rule binds the standard library.** No `std` module exports a function form of a built-in method. A `std` function that a method or the compiler lowers to is not exported, so user code cannot name it. Derived code (§3.6.1, §3.6.2) calls such functions after name resolution, so no visibility rule applies to those calls.

**Removed function forms.** Earlier versions of the standard library exported function forms of built-in methods, and a handle API of `json_*` functions in `std.json` that worked on node indexes. A call to one of these names gives the usual undefined-function error (E0504), with a fix that names the replacement. An import that names one of them (`import std.list.{list_map}`) gets the same error and fix at the import. The compiler keeps the table below for good. It looks in the table only when name lookup fails, so a program that declares its own `fn parse_int` still compiles and calls that function. The third column says when the replacement does not give the same result type or value. Then the fix must change more than the call.

| Removed name | Replacement | Result changes |
|---|---|---|
| `list_map(xs, f)`, `list_filter(xs, p)`, `list_flat_map(xs, f)` | `xs.map(f)`, `xs.filter(p)`, `xs.flat_map(f)` (§3.2.2) | no |
| `list_fold(xs, init, f)` | `xs.fold(init, f)` | no |
| `list_any(xs, p)`, `list_all(xs, p)`, `list_find(xs, p)` | `xs.any(p)`, `xs.all(p)`, `xs.find(p)` | no |
| `list_for_each(xs, f)` | `for x in xs { f(x) }` | no |
| `list_enumerate(xs)`, `list_zip(a, b)`, `list_skip(xs, n)` | `xs.enumerate()`, `a.zip(b)`, `xs.skip(n)` | no |
| `list_slice(xs, a, b)` | `xs.slice(a, b)` | no |
| `list_sort(xs)`, `list_sort_by(xs, cmp)` | `xs.sort()`, `xs.sort_by(cmp)` | no |
| `map_filter(m, p)`, `map_map_values(m, f)` | `m.filter(p)`, `m.map_values(f)` (§3.2.2) | no |
| `map_fold(m, init, f)` | `m.fold(init, f)` | no |
| `map_merge(a, b)` | `a.merge(b)` | no |
| `map_for_each(m, f)` | `for (k, v) in m { f(k, v) }` | no |
| `str_split(s, d)`, `str_lines(s)`, `str_replace(s, a, b)` | `s.split(d)`, `s.lines()`, `s.replace(a, b)` (§3.2.1) | no |
| `str_trim(s)`, `str_trim_left(s)`, `str_trim_right(s)` | `s.trim()`, `s.trim_start()`, `s.trim_end()` | no |
| `str_to_upper(s)`, `str_to_lower(s)` | `s.to_upper()`, `s.to_lower()` | no |
| `str_join(parts, d)` | `parts.join(d)` | no |
| `str_char_at_opt(s, i)` | `s.char_at(i)` | no |
| `str_cp_index_of(s, n)`, `str_byte_index_of(s, n, from)` | `s.index_of(n)`, `s.byte_index_of(n, from)` | no |
| `str_from_code_point(n)` | `Char.from_code_point(n)?`, then `"{c}"` (§3c.3) | yes: `Str` becomes `Result[Char, ConversionError]` |
| `int_to_str(n)`, `float_to_str(x)` | `"{n}"`, `"{x}"` | no |
| `parse_int(s)` | `s.parse_int()` (§3.2.1 *Parsing*) | yes: `Int` becomes `Result[Int, ConversionError]`, and text such as `"12x"` or `""` gives `Err` |
| `parse_float(s)` | `s.parse_float()` | yes: `Float` becomes `Result[Float, ConversionError]`, and text such as `"1.5x"` or `""` gives `Err` |
| `json_escape_str(s)` | `json.stringify(JsonValue.Str(s))` (§3.6.2) | yes: the result has the surrounding quotes |
| `json_parse(s)` | `json.parse(s)` (§3.6.3) | yes: the node index `Int` (`-1` on error) becomes `Result[JsonValue, JsonError]` |
| `json_encode(v)`, `json_serialize(v)` | `json.stringify(v)` | yes: `v` is a `JsonValue`, not a node index |
| `json_encode_pretty(v)`, `json_encode_indent(v, n)` | `json.pretty(v)` | yes: `v` is a `JsonValue`, and `json.pretty` takes no indent width |
| `json_get(v, k)`, `json_at(v, i)` | `v.get(k)`, `v.at(i)` (§3.6.3 *Dynamic Navigation*) | yes: the node index `Int` (`-1` when missing) becomes `Option[JsonValue]` |
| `json_len(v)` | `v.len()` | yes: `v` is a `JsonValue`; the result is the same `Int` |
| `json_key_at(v, i)` | `v.keys().get(i)` | yes: `Str` (`""` when `i` is out of range) becomes `Option[Str]` |
| `json_obj_child_at(v, i)` | a `match` on `JsonValue.Object(fields)`, then `fields.get(i)` | yes: the node index `Int` (`-1` when missing) becomes `Option[(Str, JsonValue)]` |
| `json_type(v)` | `v.is_null()`, `v.is_str()`, `v.is_int()` and the other `is_*` tests, or a `match` on `v` | yes: the `Int` code becomes a `Bool` per test |
| `json_as_str(v)`, `json_as_int(v)`, `json_as_float(v)`, `json_as_bool(v)` | `v.as_str()`, `v.as_int()`, `v.as_float()`, `v.as_bool()` | yes: the result becomes `Option` of the same type (`json_as_bool` gave an `Int`) |
| `json_as_char(v)`, `json_char_fits(v)`, `json_char_error(v, s)` | `v.as_str()`, then a test that the `Str` holds one character | yes: the result becomes `Option[Str]` |
| `json_int_fits(v, lo, hi)`, `json_int_range_error(v, lo, hi, ty, s)` | `v.as_int()`, then a range test | yes: the result becomes `Option[Int]` |
| `json_new_object()`, `json_new_array()` | `JsonValue.Object([])`, `JsonValue.Array([])` | yes: the node index `Int` becomes a `JsonValue` |
| `json_new_str(s)`, `json_new_int(n)`, `json_new_float(x)`, `json_new_bool(b)`, `json_new_null()` | `JsonValue.Str(s)`, `JsonValue.Int(n)`, `JsonValue.Float(x)`, `JsonValue.Bool(b)`, `JsonValue.Null` | yes: the node index `Int` becomes a `JsonValue`, and `json_new_bool` took an `Int` where `JsonValue.Bool` takes a `Bool` |
| `json_set(o, k, v)`, `json_push(a, v)`, `json_remove(o, k)` | build the `fields` or `items` list, then make the value with `JsonValue.Object(fields)` or `JsonValue.Array(items)` | yes: a `JsonValue` has no mutator, so the code makes a new value in place of a change to a node |
| `json_clear()` | none: delete the call | no: a `JsonValue` is an ordinary value, and no shared state needs a reset (§3.6.3) |
| `list_concat(a, b)` | `a.append(b)` (§3.2.2 *Concatenation*) | no |
| `Map()`, `Map[K, V]()` | `Map.new()`, `Map.new[K, V]()` (§3.2.2 *Construction and Mutability*) | no |
| `Set()`, `Set[T]()` | `Set.new()`, `Set.new[T]()` | no |
| `Bytes()` | `Bytes.new()` | no |
| `List.new()`, `List.new[T]()` | `[]`, with the element type from an annotation (`let xs: List[T] = []`), from the expected type or from a later use | no |
| `xs.chain(ys)` on `List` | `xs.append(ys)`; for a lazy sequence, `xs.into_iter().chain(ys.into_iter())` (§3c.1) | no |
| `m.contains_key(k)` on `Map` | `m.contains(k)` (§3.2.2 *The `Contains` Trait*) | no |

```
error[UndefinedFunction]: undefined function `parse_int`
 --> main.bl:3:15
  |
3 |     let n = num.parse_int(text)
  |                 ^^^^^^^^^ not found in module `std.num`
  |
  = note: `parse_int` is a method on `Str`
  = fix: text.parse_int()
  = help: `.parse_int()` returns `Result[Int, ConversionError]`; add `?` or match on the result
```

**Removed methods.** A row that names a method call also names the receiver type. The compiler looks at such a row only when method lookup fails for a receiver of that type, so `Iterator.chain` and a `chain` method from a user trait on `List` still resolve as usual. The failed call is the usual unresolved-method error (E0505), and it carries the fix from the row. The third column and the `blink fix` rules apply to a method row as they do to a function row. The table holds only names that a released version of Blink or its standard library accepted. A released type is replaced when a decision names a successor type for it. A row for a method of a replaced type is keyed by the successor type, because a program that has moved to the new API holds a value of that type. The key does not give the successor type the old method: the call stays an error, and the row gives the fix.

```
error[UnresolvedMethod]: no method `contains_key` on `Map[Str, Int]`
 --> main.bl:4:12
  |
4 |     if ages.contains_key("ann") {
  |             ^^^^^^^^^^^^ not found
  |
  = note: `contains_key` was removed; `contains` tests key presence on a `Map`
  = fix: ages.contains("ann")
```

**Removed empty forms.** Each type has one empty form (§3.2.2 *Construction and Mutability*). The older forms are errors. Each error carries the fix from its table row:

- **`Map()`, `Map[K, V]()`, `Set()`, `Set[T]()` and `Bytes()`** name a function that does not exist, so each is `error[UndefinedFunction]` (E0504). The machine-applicable fix keeps the type arguments that the code wrote: `Map()` becomes `Map.new()`, `Map[K, V]()` becomes `Map.new[K, V]()`, `Set()` becomes `Set.new()`, `Set[T]()` becomes `Set.new[T]()`, and `Bytes()` becomes `Bytes.new()`.
- **`List.new()`** names a missing function in the scope of `List`, so it is `error[UnresolvedMethod]` (E0505). The machine-applicable fix writes `[]`. Both forms take their element type from the same sources, so the edit does not change the type.
- **`List.new[T]()`** is `error[UnresolvedMethod]` (E0505). The fix writes `[]` and the type `List[T]`. It is machine-applicable only when the call is the whole initializer of a `let` whose pattern is a plain name with no annotation. Then one edit writes the annotation and `[]` together: `let xs = List.new[Int]()` becomes `let xs: List[Int] = []`. In any other place the fix is a suggestion only, because the call does not own a place for the annotation. When the `let` has an annotation that disagrees with `[T]`, there is no fix, and the type error stands.
- **A kept form has no diagnostic.** `let s: Set[Str] = Set.new[Str]()` is correct.
- **The fix text comes from the table rows above.** There is one source for it.

`List()`, `List[T]()` and `StringBuilder()` have no row. No released version of Blink accepted them, and the table holds only names that a released version accepted. Each is E0504. The help of that error names the one empty form of the type (§6.3.5 *Error Recovery*).

```
error[UndefinedFunction]: undefined function `Map`
 --> main.bl:3:15
  |
3 |     let ages = Map[Str, Int]()
  |                ^^^ `Map` is a type, not a function
  |
  = fix: Map.new[Str, Int]()
```

Some names have no method twin, because a different form is the one way. A loop over a collection is a `for` loop: there is no `for_each` method on `List` or `Map`. A method-not-found error for `xs.for_each(f)` or `m.for_each(f)` gives help that shows the `for` loop. A `Str` from a codepoint goes through `Char`. A JSON string goes through the JSON encoder.

(Panel vote: 6-0 on the table. See [Removed Function Forms rationale](../decisions/removed-function-forms.md). The `list_concat`, `List.chain` and `Map.contains_key` rows and the method rows: 6-0. See [Duplicate APIs rationale](../decisions/duplicate-apis.md). The empty-form rows: 6-0; the owner removed the warning release. See [Empty Collection Constructors rationale](../decisions/empty-collection-constructors.md).)

#### §3.2.1 String Methods

Strings are not bare character arrays. They are UTF-8 encoded, immutable values with a method surface designed to be complete enough that 90% of programs never need a string utility library. Methods are organized into two traits: `Sized` (generic, shared with collections) and `StrOps` (string-specific).

**Every `Str` is valid UTF-8.** Every safe way to make a `Str` gives valid UTF-8: literals, interpolation, the `Str` methods, `StringBuilder`, and `Bytes.to_str`, which returns `Err` on input that is not valid UTF-8 or that holds a NUL byte (a `Str` cannot hold NUL). A `Str` that comes in through `@ffi` or `@trusted` code (§9) must also be valid UTF-8. The compiler cannot check that, so the author of that boundary must make sure of it. The codepoint methods and the `byte_slice` boundary check depend on this invariant.

##### The `Sized` Trait

`Sized` provides length-awareness to any container type. `Str`, `List[T]`, `Map[K, V]`, and `Set[T]` all implement it.

```blink
trait Sized {
    fn len(self) -> Int
    final fn is_empty(self) -> Bool {
        self.len() == 0
    }
}
```

`is_empty` is `final` (§3.6 *The `final` Modifier*): it is a fixed derived view of `len`. No `impl Sized` may override it — implementors provide `len` only, and `is_empty` is mechanically derived from `len() == 0`. This guarantees that `x.is_empty()` and `x.len() == 0` always agree.

For `Str`, `.len()` returns the **codepoint count** — the number of Unicode scalar values, not the number of bytes. This is O(n) for general UTF-8, but it gives the semantically correct answer: `"café".len()` is `4`, not `5`.

##### The `StrOps` Trait

All string-specific methods live in a single `StrOps` trait. `Str` is the only type that implements it.

```blink
trait StrOps {
    // Character access
    fn char_at(self, index: Int) -> Option[Char]
    fn byte_len(self) -> Int
    fn byte_at(self, index: Int) -> U8
    fn byte_slice(self, start: Int, end: Int) -> Str

    // Search
    fn contains(self, needle: Str) -> Bool
    fn starts_with(self, prefix: Str) -> Bool
    fn ends_with(self, suffix: Str) -> Bool
    fn index_of(self, needle: Str) -> Option[Int]
    fn byte_index_of(self, needle: Str, from: Int) -> Option[Int]

    // Extraction and transformation
    fn substring(self, start: Int, end: Int) -> Str
    fn concat(self, other: Str) -> Str
    fn split(self, separator: Str) -> List[Str]
    fn lines(self) -> List[Str]
    fn to_upper(self) -> Str
    fn to_lower(self) -> Str
    fn trim(self) -> Str
    fn trim_start(self) -> Str
    fn trim_end(self) -> Str
    fn trim_by(self, pred: fn(Char) -> Bool ! _) -> Str ! _
    fn trim_start_by(self, pred: fn(Char) -> Bool ! _) -> Str ! _
    fn trim_end_by(self, pred: fn(Char) -> Bool ! _) -> Str ! _
    fn strip_prefix(self, prefix: Str) -> Option[Str]
    fn strip_suffix(self, suffix: Str) -> Option[Str]
    fn pad_start(self, width: Int, fill: Char) -> Str
    fn pad_end(self, width: Int, fill: Char) -> Str
    fn repeat(self, n: Int) -> Str
    fn replace(self, needle: Str, replacement: Str) -> Str

    // Parsing
    fn parse_int(self) -> Result[Int, ConversionError]
    fn parse_float(self) -> Result[Float, ConversionError]
}
```

The full method surface (`Sized` + `StrOps`):

| Method | Signature | Returns |
|--------|-----------|---------|
| `len` | `fn(self) -> Int` | Codepoint count (O(n)) |
| `is_empty` | `fn(self) -> Bool` | `self.len() == 0` |
| `char_at` | `fn(self, Int) -> Option[Char]` | Codepoint at logical index; `None` when out of bounds |
| `contains` | `fn(self, Str) -> Bool` | Substring presence |
| `starts_with` | `fn(self, Str) -> Bool` | Prefix check |
| `ends_with` | `fn(self, Str) -> Bool` | Suffix check |
| `substring` | `fn(self, Int, Int) -> Str` | Codepoint-indexed slice `[start, end)`; clamps |
| `concat` | `fn(self, Str) -> Str` | Concatenation |
| `split` | `fn(self, Str) -> List[Str]` | Split by separator |
| `to_upper` | `fn(self) -> Str` | Uppercase (Unicode-aware) |
| `to_lower` | `fn(self) -> Str` | Lowercase (Unicode-aware) |
| `trim` | `fn(self) -> Str` | Strip leading and trailing whitespace (`Char.is_whitespace`) |
| `trim_start` | `fn(self) -> Str` | Strip leading whitespace only |
| `trim_end` | `fn(self) -> Str` | Strip trailing whitespace only |
| `trim_by` | `fn(self, fn(Char) -> Bool ! _) -> Str ! _` | Strip leading and trailing codepoints that match the predicate |
| `trim_start_by` | `fn(self, fn(Char) -> Bool ! _) -> Str ! _` | Strip leading codepoints that match the predicate |
| `trim_end_by` | `fn(self, fn(Char) -> Bool ! _) -> Str ! _` | Strip trailing codepoints that match the predicate |
| `strip_prefix` | `fn(self, Str) -> Option[Str]` | The rest after the prefix; `None` when `self` does not start with it |
| `strip_suffix` | `fn(self, Str) -> Option[Str]` | The rest before the suffix; `None` when `self` does not end with it |
| `pad_start` | `fn(self, Int, Char) -> Str` | Fill before the text up to `width` codepoints; never truncates |
| `pad_end` | `fn(self, Int, Char) -> Str` | Fill after the text up to `width` codepoints; never truncates |
| `repeat` | `fn(self, Int) -> Str` | `n` copies of `self`; panics when `n < 0` |
| `replace` | `fn(self, Str, Str) -> Str` | Replace all occurrences |
| `index_of` | `fn(self, Str) -> Option[Int]` | Codepoint index of first match |
| `lines` | `fn(self) -> List[Str]` | Split by line endings |
| `parse_int` | `fn(self) -> Result[Int, ConversionError]` | Parse as integer |
| `parse_float` | `fn(self) -> Result[Float, ConversionError]` | Parse as float |
| `byte_len` | `fn(self) -> Int` | Byte count (O(1)) |
| `byte_at` | `fn(self, Int) -> U8` | Raw byte at offset; panics when out of bounds |
| `byte_slice` | `fn(self, Int, Int) -> Str` | Byte-range slice `[start, end)`; clamps; panics when a bound falls inside a codepoint |
| `byte_index_of` | `fn(self, Str, Int) -> Option[Int]` | Byte offset of first match at or after `from` |

The `byte_` methods are exactly the four in this table: `byte_len`, `byte_at`, `byte_slice` and `byte_index_of`. The prefix does not extend to other methods; there is no `byte_split` or `byte_starts_with`.

**Line splitting.** `lines` splits at `\n` and at `\r\n`, and removes the terminators. A terminator at the end of the string does not make an empty last item, and a string with no terminator is one line. So `"a\nb\n".lines()` and `"a\r\nb".lines()` give `["a", "b"]`, `"\n".lines()` gives `[""]`, and `"".lines()` gives `[]`. These are the rules of `io.read_line()` (§4.4.9), so `io.read_all().lines()` gives the same lines as repeated `io.read_line()` calls.

##### Unicode Semantics

Blink strings are codepoint-oriented by default. All index-based methods operate on codepoint positions, not byte offsets.

```blink
let s = "café"
s.len()              // 4 (codepoints)
s.char_at(3)         // Some('é')
s.byte_len()         // 5 (UTF-8 bytes — 'é' is 2 bytes)
s.substring(0, 4)    // "café"
s.index_of("fé")     // Some(2)
```

Byte-access methods use the `byte_` prefix. These exist for interop, binary protocols, and performance-sensitive code that operates on raw UTF-8.

```blink
let s = "héllo"
s.byte_len()                // 6
s.byte_at(0)                // 104 (ASCII 'h')
s.byte_at(1)                // 195 (first byte of 'é')
s.byte_slice(0, 3)          // "hé" (bytes 0..3; 'é' is 2 bytes)
s.byte_index_of("l", 0)     // Some(3)
s.byte_index_of("l", 4)     // Some(4)
```

Byte code pairs `byte_index_of` with `byte_slice`. Both use byte offsets into the same string, so a scanner never adds offsets back by hand:

```blink
fn fields(line: Str) -> List[Str] {
    let mut out: List[Str] = []
    let mut start = 0
    loop {
        match line.byte_index_of(",", start) {
            Some(i) => {
                out.push(line.byte_slice(start, i))
                start = i + 1
            }
            None => {
                out.push(line.byte_slice(start, line.byte_len()))
                return out
            }
        }
    }
}
```

A non-empty needle that is valid UTF-8 can only match at a codepoint boundary. So every `Some(i)` from `byte_index_of` is a valid `byte_slice` bound, and so is `i + needle.byte_len()`.

Do not mix the two units. `index_of`, `char_at`, `substring` and `len` use codepoint indices; `byte_index_of`, `byte_at`, `byte_slice` and `byte_len` use byte offsets. Both are `Int`, so the type checker does not catch a codepoint index passed to a `byte_` method. On ASCII text the two units agree, so the mistake shows only on non-ASCII input.

##### Out-of-range indices

A **point read** reads one element at an index: `char_at`, `byte_at`, `List.get`, `Bytes.get`. A point read never makes up a value. It returns `Option` when its return type can say "absent", and otherwise panics:

- `char_at` returns `Option[Char]`, so an index out of bounds gives `None`.
- `byte_at` returns a bare `U8`, so an index `< 0` or `>= byte_len()` panics. The panic message names the method, the index and `byte_len`. Byte loops already prove the bound with `i < s.byte_len()`. Code that wants an `Option[U8]` uses `Bytes.get`.

A **range read** returns the part of a sequence in the half-open range `[start, end)`: `substring`, `byte_slice`, `List.slice` and `Bytes.slice`. All four use the same rule. A range read clamps its bounds and never panics on an out-of-range index:

- `start < 0` is read as `0`.
- `end` past the length is read as the length (`len()` for `substring`, `byte_len()` for `byte_slice`, `len()` for `List` and `Bytes`).
- `start >= end` gives an empty result. The bounds are not swapped.
- A negative index does not count from the end.

```blink
"abc".substring(0, 99)      // "abc"
"abc".substring(-5, 2)      // "ab"
"hello".substring(5, 2)     // "" (no swap)
[1, 2, 3].slice(1, 99)      // [2, 3]
```

A clamped result is a real value of the type, so the rule keeps this law for every `a <= b <= c`, in range or not: `s.substring(a, b).concat(s.substring(b, c)) == s.substring(a, c)`.

`byte_slice` adds one rule: after clamping, it panics when `start` or `end` falls inside a multi-byte codepoint. The result would not be valid UTF-8, and the method does not move the bound to a boundary for you.

```blink
"café".byte_slice(0, 4)     // panics: byte 4 is inside 'é' (bytes 3..5)
"café".byte_slice(0, 5)     // "café"
```

`byte_index_of(needle, from)` searches from byte offset `from`. A `from < 0` is read as `0`. A `from` past `byte_len()` gives `None`. A `from` inside a multi-byte codepoint panics, so `None` always means "not found" and never "bad offset". Use `from = 0` to search the whole string.

**Why codepoint-default.** The choice is between three levels of abstraction: bytes (Go, C), codepoints (Python 3, Java), and grapheme clusters (Swift). Bytes are too low-level — indexing into the middle of a multibyte character is a bug factory. Grapheme clusters are linguistically correct but expensive and complex (cluster boundaries depend on Unicode version and locale). Codepoints hit the pragmatic middle: they correspond to what most programmers mean by "character," they are well-defined by Unicode, and they avoid the worst class of string bugs. The `byte_` prefix makes raw access available but intentionally inconvenient (panel vote: 3-2, Systems and PLT dissented wanting byte-default).

`Str` also implements `IntoIterator[Char]`, so `for c in str` iterates codepoints:

```blink
for c in "hello" {
    io.println("{c}")
}

// Or explicitly via .into_iter()
let vowels = "hello".into_iter().filter(fn(c) { "aeiou".contains("{c}") }).collect()
```

##### Trim, Strip, Pad and Repeat

Methods that work on one side of a string name the side `start` (the first codepoint) and `end` (the last codepoint): `trim_start`, `trim_end`, `trim_start_by`, `trim_end_by`, `pad_start`, `pad_end`. The names do not say `left` or `right`. There is no `trim_left` or `trim_right` method; a call to either is `UnresolvedMethod` (E0505) with a help line that names `trim_start` or `trim_end`. (Panel vote: 6-0.)

**Whitespace.** `trim`, `trim_start` and `trim_end` strip exactly the codepoints for which `Char.is_whitespace` is true: the 25 codepoints of the Unicode `White_Space` property (§3.2.4). That set includes `\t`, `\n`, `\r`, U+000B, U+000C, U+0085 and U+00A0 as well as space. For every `s`:

- `s.trim() == s.trim_by(fn(c) { c.is_whitespace() })`
- `s.trim_start() == s.trim_start_by(fn(c) { c.is_whitespace() })`
- `s.trim_end() == s.trim_end_by(fn(c) { c.is_whitespace() })`

**Trim by predicate.** `trim_start_by(pred)` removes codepoints from the start while `pred` returns `true`, and stops at the first codepoint for which it returns `false`. `trim_end_by` does the same from the end. `trim_by` does both. The predicate sees each codepoint as a `Char`. To strip a fixed set of codepoints, test membership in the predicate:

```blink
let path = "//usr/lib//".trim_by(fn(c) { c == '/' })      // "usr/lib"
let n = "0042".trim_start_by(fn(c) { c == '0' })          // "42"
let word = "--a-b--".trim_by(fn(c) { "-_".contains("{c}") }) // "a-b"
```

**Strip a prefix or suffix.** `strip_prefix(p)` returns `Some(rest)` when `self` starts with `p`, where `rest` is `self` without that one leading `p`. It returns `None` when `self` does not start with `p`. `strip_suffix` is the same at the end. An empty argument gives `Some(self)`. For every `s` and `p`: `s.strip_prefix(p)` is `Some(r)` exactly when `s.starts_with(p)`, and then `p.concat(r) == s`.

```blink
"v1.2.0".strip_prefix("v")       // Some("1.2.0")
"1.2.0".strip_prefix("v")        // None
"main.bl".strip_suffix(".bl")    // Some("main")
"aaa".strip_prefix("a")          // Some("aa") (one copy only)
```

**Pad.** `pad_start(width, fill)` puts copies of `fill` before `self` until the result has `width` codepoints. `pad_end` puts them after `self`. The `fill` argument is a required `Char`. `width` counts codepoints, the same unit as `len()`. A pad never truncates: when `width <= self.len()`, a negative `width` included, the result is `self`. For every `s`, `w` and `c`: `s.pad_start(w, c).len() == w.max(s.len())`.

```blink
"7".pad_start(3, '0')      // "007"
"ab".pad_end(5, '.')       // "ab..."
"hello".pad_start(3, ' ')  // "hello" (never truncates)
```

`width` counts codepoints, not terminal columns. A wide CJK character or an emoji takes two columns in most terminals but counts as one codepoint, so a padded table that holds them does not line up on screen.

`pad_start` with `'0'` does not know about a sign: `"-7".pad_start(3, '0')` is `"0-7"`. To zero-pad an `Int`, use `Int.display_zero_padded` (§3.6.1 *Fixed-Decimal and Zero-Padded Forms*), which puts the zeros after the sign.

**Repeat.** `s.repeat(n)` returns `n` copies of `s`, one after the other. `n == 0` gives `""`. `n < 0` panics: the panic message names the count, and its help names `pad_start` and `pad_end`, because a negative count most often comes from `" ".repeat(width - s.len())` on text wider than `width`. When `self.byte_len() * n` overflows `Int`, the call panics. For every `s` and `n >= 0`: `s.repeat(n).len() == s.len() * n`. (Panel vote: 4-2 after Phase D, Web and AI/ML dissented wanting `n <= 0` to give `""`.)

```blink
"ab".repeat(3)        // "ababab"
"-".repeat(0)         // ""
"-".repeat(-1)        // panics: repeat count -1 is negative
```

##### Parsing

`parse_int` and `parse_float` are methods on `Str` rather than standalone functions. They give a discoverable, grep-able API surface. No silently lossy parse function exists in the standard library: every parse of text gives `Err` on text it does not fully accept.

The whole text must match one of these grammars, with nothing before or after it:

```
int      = sign? digits
float    = sign? ( numeric | special )
sign     = "+" | "-"
numeric  = digits ( "." digits )? exponent?
exponent = ( "e" | "E" ) sign? digits
special  = "nan" | "inf" | "infinity"
digits   = one or more ASCII "0" to "9"
```

- `parse_int` accepts `int`. `parse_float` accepts `float`. Both use the same `sign`.
- `special` ignores letter case, for the ASCII letters A to Z only: `NaN`, `INF` and `Infinity` match. No other case mapping applies.
- A sign on `nan` has no effect under `==`: every NaN is `==` every other NaN (*Float Total Ordering*).
- These are `Err`: whitespace before or after the text (call `s.trim()` first), `_`, hex forms, `nan(...)`, a decimal mark other than `.`, and `.5` or `1.` (a digit must be on each side of `.`). The result does not depend on the locale.
- `parse_float` rounds to nearest, ties to even, for any count of digits and any exponent length.
- A `numeric` text whose rounded value is ±infinity gives `Err`. A value that rounds to a subnormal or to zero gives `Ok`, with the sign kept: `"-1e-400"` gives `Ok(-0.0)`.
- `parse_int` gives `Err` for a value outside the `Int` range.
- A parse does not check for canonical text: `"+007".parse_int()` gives `Ok(7)`. To check that `s` is canonical, compare `n.display() == s`.

**Why `.5` and `1.` are `Err`.** No common writer produces these forms by default. A later change to accept them breaks no program, but a later change to refuse them would. (Vote: 4-2, Web/Scripting and AI/ML dissented.)

**Errors.** On failure the result is `Err(ConversionError)`. Its `message` names one cause class from this list:

1. surrounding whitespace, with a hint to call `.trim()`;
2. an unexpected character;
3. missing digits (empty text, no digit on one side of `.`, or no digit after the exponent mark);
4. a value out of range.

The cause class is part of the contract. The wording of `message` is not, so programs must not compare it. The message may also give a position. The size of the message does not grow with the size of the input. If it quotes the input, it quotes a bounded excerpt.

**Laws.** For every text `t`:

- **Round trip.** `x.display().parse_float() == Ok(x)` for every `Float` `x` (§3.6 *Float Text Form*).
- **Int text is Float text.** When `t.parse_int()` gives `Ok`, `t.parse_float()` gives `Ok` with that value, rounded to nearest, ties to even.
- **One number reader.** `json.parse` first matches its own RFC 8259 number grammar (§3.6.2 *Numbers*). For a JSON number `t` that becomes a `JsonValue.Float`, the value is `t.parse_float()`, and when that gives `Err`, `json.parse` gives `Err`. `parse_float` does not decide what JSON accepts.
- **Literals.** The text of every Blink `Float` literal, with its `_` separators removed, parses with `parse_float` to the value of that literal. This law does not require the literal grammar to accept every text that `parse_float` accepts (§2.4.4).
- **Finite in, finite out.** A `numeric` text never gives NaN or ±infinity.

```blink
let port = "8080".parse_int()?                      // Ok(8080)
let rate = "3.14".parse_float()?                     // Ok(3.14)
let bad = "not_a_number".parse_int()                 // Err(ConversionError)
let big = "1E5".parse_float()                        // Ok(100000.0)
let pos = "+1.5e+3".parse_float()                    // Ok(1500.0)
let inf = "-Infinity".parse_float()                  // Ok(-inf)
let half = ".5".parse_float()                        // Err: digit required before "."
let huge = "1e999".parse_float()                     // Err: value out of Float range
let padded = " 2.5".parse_float()                    // Err: surrounding whitespace, call .trim()

match padded {
    Ok(v) => io.println("{v}")
    Err(e) => io.println(e.message)
}

// Common pattern: parse with default
let timeout = config.get("timeout") ?? "30"
let seconds = match timeout.parse_int() {
    Ok(n) => n
    Err(_) => 30
}
```

##### String Building

For assembling strings from parts, Blink provides four mechanisms:

1. **String interpolation** — for inline composition: `"Hello, {name}!"`
2. **`concat`** — for joining two strings: `greeting.concat(name)`
3. **`join`** — for assembling a list of strings with a separator:

```blink
let parts = ["Hello", "world"]
let sentence = parts.join(", ")          // "Hello, world"

let csv_line = values.join(",")          // "1,Alice,30"
let path = segments.join("/")            // "usr/local/bin"

// Building up dynamically
let mut lines: List[Str] = []
for user in users {
    lines.push("{user.name}: {user.email}")
}
let report = lines.join("\n")
```

`join` is defined on `List[Str]` via the `Joinable` trait:

```blink
trait Joinable {
    fn join(self, separator: Str) -> Str
}

impl Joinable for List[Str] {
    fn join(self, separator: Str) -> Str {
        // built-in implementation
    }
}
```

4. **`StringBuilder`** — for efficient incremental string building in loops and codegen:

```blink
fn build_json(fields: List[(Str, Str)]) -> Str {
    let mut sb = StringBuilder.new()
    sb.write("{")
    for entry in fields.enumerate() {
        let (i, (key, value)) = entry
        if i > 0 { sb.write(", ") }
        sb.write("{key}: {value}")
    }
    sb.write("}")
    sb.to_str()
}
```

`StringBuilder` is a mutable buffer with amortized O(1) append. It is a compiler-known built-in type: like `Str`/`List`/`Map`/`Set`, both the type name (including `StringBuilder.new()` / `StringBuilder.with_capacity(n)`) and its methods are in the prelude and require no import. Methods are on the compiler-known `StringBuildOps` trait:

```blink
trait StringBuildOps {
    fn write[T: Display](self, x: T)
    fn write_char(self, c: Char)
    fn to_str(self) -> Str
    fn len(self) -> Int
    fn capacity(self) -> Int
    fn clear(self)
}
```

`StringBuilder` also implements `Sized` (via `len`/`is_empty`).

| Method | Signature | Notes |
|--------|-----------|-------|
| `new` | `fn() -> StringBuilder` | Empty buffer, default capacity |
| `with_capacity` | `fn(n: Int) -> StringBuilder` | Empty buffer with `capacity() >= n` (§3.2.2 *Capacity*) |
| `write` | `fn[T: Display](self, x: T)` | Append `x` rendered by `Display`; same as `x.fmt(sb)`. Requires `let mut` |
| `write_char` | `fn(self, c: Char)` | Append single character. Not generic; does not go through `Display` |
| `to_str` | `fn(self) -> Str` | Produce immutable `Str` (copies buffer) |
| `len` | `fn(self) -> Int` | Current content length in codepoints |
| `capacity` | `fn(self) -> Int` | Current buffer capacity (§3.2.2 *Capacity*) |
| `clear` | `fn(self)` | Reset to empty, retains capacity for reuse |

**`to_str()` always copies.** The returned `Str` is an independent immutable value. Subsequent `write()` or `clear()` calls on the builder do not affect previously returned strings. This is the only safe semantics given immutable `Str`.

**When to use which:**
- **Interpolation** — inline composition, the 80% case
- **`concat`/`join`** — combining known pieces or a list of strings
- **`StringBuilder`** — loops building strings incrementally, codegen, or any case where `concat` in a loop would be O(N²)

(Panel vote: 3-1-1 for Option D. See [StringBuilder rationale](../decisions/string-builder.md).)

#### §3.2.2 Collection Methods

`List[T]`, `Map[K, V]`, and `Set[T]` are built-in collection types with method surfaces organized across four traits: `Sized` (shared, §3.2.1), `Contains[T]` (shared), and per-type operation traits (`ListOps[T]`, `MapOps[K: Hash, V]`, `SetOps[T: Hash]`). The lazy adapters on `Iterator` (`.map()`, `.filter()`, `.collect()`, etc.) are default methods there (§3c.1). `ListOps` and `MapOps` have their own eager adapters, listed below.

##### Construction and Mutability

Each type has one form for an empty value (Principle 2). A type that has an empty literal uses it, as `""` is the empty `Str`. Every other type uses `Type.new()`.

| Type | Empty form |
|------|------------|
| `List[T]` | `[]` |
| `Map[K, V]` | `Map.new()` |
| `Set[T]` | `Set.new()` |
| `Bytes` | `Bytes.new()` |
| `StringBuilder` | `StringBuilder.new()` |

The type arguments of an empty value come from the annotation, from the expected type, or from a later use (§3.4 *Under-Determined Types*). Where none of these gives them, write them in a bracket list after the callee, as for any generic function (§3.4 *Explicit Type Application*): `Map.new[Str, Int]()`. No rule is specific to constructors. The standard library declares these constructors with the type's own parameters as their binders, in the type's order: `Map.new[K, V]()`, `Set.new[T]()` and `List.with_capacity[T](n)`. A list of the wrong count is `error[TypeArgArity]` (E0303) on `new`, so `Map.new[Str]()` is an error. A user type's `fn Registry.new[T]()` is an ordinary function (§2.12.3), and the language does not check the order of its binders.

`Map()`, `Map[K, V]()`, `Set()`, `Set[T]()`, `Bytes()`, `List.new()` and `List.new[T]()` are not forms of an empty value (§3.2 *Removed empty forms*). `List.with_capacity(n)` also makes an empty list (see *Capacity* below).

A **mutating method** is a method that declares `mut self` (§3.6 *Mutable Parameters*): `push`, `pop`, `insert`, `remove`, `set` and `clear` on collections, every `write` method on `StringBuilder`, and every writer on `Bytes` (§3.2.3 *Bytes*). A mutation needs a mutable **root**: the first name of the receiver path or of the place must be a `let mut` binding, a `mut` pattern binder (§3.5 *Mutable Binders*) or a `mut` parameter. A mutation is a call to a mutating method, or an assignment `=` or `op=` (§2.22 *Assignment places*). `p.xs.push(x)` needs `p` to be mutable. An immutable root can only call non-mutating methods (`get`, `contains`, `len`, `keys`, `values`, etc.). A violation is `error[E0610] MutationRequiresMut`. A `mut` parameter other than `self` is a mutable root only for a call. An assignment to it, or to a field of it, is `error[E0612] ParamAssign` with or without `mut` (§3.6 *Mutable Parameters*), and the compiler reports it in place of E0610 (§2.22 *Writes that are not to a place*). `self` in a `mut self` method is a root for both: `self.n = 1` is legal there and changes the caller's value (§3.6 *Writes Through `mut self`*).

The fix for E0610 depends on how the root is declared:

- **A local `let` with a plain name:** a machine-applicable fix inserts `mut` (`let mut names`). When several mutations have the same root, they get the same edit, and `blink fix` applies it once (§8.6).
- **A local pattern binder** (a name in a destructuring `let`, a `for` pattern or a `match` arm): a machine-applicable fix inserts `mut` before the binder where it is declared (§3.5 *Mutable Binders*). The help shows the user's own pattern after the edit, for example `for (k, mut v) in pairs` or `Point { x: mut px, .. }`. In an OR-pattern, the fix edits every alternative.
- **A binder in a parameter pattern:** it is a parameter (§3.6 *Mutable Parameters*). An assignment to it is E0612, not E0610.
- **The name after `as` in `with expr as name { }`:** help only. That name is never `mut` (§2.18). The help says to bind a new `let mut` name inside the block.
- **A module-level `let`:** help only. The help says why in one clause: `mut` adds `State` to the row of each function that reads or writes the binding (§4.16), which can cause errors far from the edit.
- **A `pub let` from another module:** help only. The help says that `pub let mut` is not allowed (E1013, §2.12.1).

```blink
// Empty collections
let mut list = []
let mut map = Map.new()
let mut set = Set.new()
let mut typed = Map.new[Str, Int]()             // type arguments written at the call

// Literal syntax (List only)
let names = ["Alice", "Bob", "Carol"]          // List[Str], immutable
let mut scores = [100, 95, 87]                 // List[Int], mutable

// Mutation requires let mut
list.push("hello")                              // OK — list is mut
names.push("Dave")                              // COMPILE ERROR — names is not mut

// The root of a field path decides (type Form { tags: List[Str] })
let mut form = Form { tags: [] }
form.tags.push("new")                           // OK — root `form` is mut
```

**Why `Type.new()` + `let mut`.** Mutability is a property of the *binding*, not the *type*. `List[T]` is one type regardless of whether the binding is mutable — no `MutList`/`ImmutableList` split, no doubled API surface, no coercion rules at function boundaries. `mut` marks every place where a mutation starts: each mutating call and each assignment names a `let mut` binding, a `mut` pattern binder or a `mut` parameter. It does not mark every value that changes. Collections are shared cells (§3.6 *Shared cells*), so an immutable name can observe a change made through a `mut` alias:

```blink
let a = [1, 2]
let mut b = a          // warning[MutAliasOfImmutable] — `b` shares `a`'s list
b.push(3)              // `a` now holds 3 as well
```

(Vote: 5-0. Rationale text revised by the parameter-mutation panel, 6-0 — see [Parameter Mutation rationale](../decisions/parameter-mutation.md).)

##### Capacity

`List.with_capacity(n)` makes an empty list that can hold `n` elements before it grows. Use it only when you know the final size before the first `push`. The list is empty: `len()` is 0 and no element is set. A `push` past `n` grows the list as usual. Apart from `capacity()`, `n` changes no result.

```blink
fn squares(n: Int) -> List[Int] {
    let mut out = List.with_capacity(n)
    for i in 0..n {
        out.push(i * i)
    }
    out
}
```

`capacity()` returns how many elements the list can hold before it grows. The language promises only these three rules:

- `xs.capacity() >= xs.len()` at all times.
- `capacity() >= n` right after `List.with_capacity(n)`.
- `clear()` does not lower `capacity()`.

The growth factor and all exact values are unspecified, and a release can change them. Use `capacity()` in tests and diagnostics. Do not branch on it.

Every `with_capacity` constructor (`List`, `StringBuilder`) follows the same rules:

- `n <= 0` gives the same result as `new()`. It does not panic.
- `len()` is 0 after construction.
- When a large `n` cannot be allocated, the program takes the same out-of-memory path as any other allocation.

`Map` and `Set` have no `with_capacity` and no `capacity()`.

(Panel vote: 6-0 on `with_capacity`; 6-0 on `capacity()` in round 2 after 3-3 in round 1; 4-2 on `n <= 0`. See [List Capacity rationale](../decisions/list-capacity.md).)

##### The `Contains` Trait

`Contains` provides membership testing across all collection types. It is the one membership name on lists (linear scan), maps (key lookup), and sets (hash lookup).

```blink
trait Contains[T] {
    fn contains(self, value: T) -> Bool
}
```

| Type | `contains` semantics |
|------|---------------------|
| `Set[T]` | Hash-based membership test |
| `List[T]` | Linear scan for element equality; needs `T: Eq` |
| `Map[K, V]` | Key presence check |

**Why a shared trait.** Containment is a universal set-theoretic predicate — "is X in this collection?" Every collection answers it, and generic code benefits: `fn has_item[C: Contains[T], T](c: C, item: T) -> Bool { c.contains(item) }`. The alternative — putting `contains` in each per-type trait — prevents writing functions generic over "any collection that can test membership." (Vote: 5-0.)

`Set`, `Map`, and `List` all implement `Contains`. `Map.contains(k)` tests whether `k` is a key; it does not look at values. Each impl states what `contains` means for its type. The trait states no general rule that ties `contains` to iteration: a `Map` iterates `(K, V)` pairs, but its `contains` takes a key. `List[T].contains` needs `T: Eq` and compares elements with `==` (§3.6 *Container Equality*) in a linear scan, so it applies to lists of `Eq` structs, enums and nested containers as well as primitives. An element type that does not implement `Eq` is a compile error (`UnresolvedMethod`).

**Note on `Str`.** `Str` exposes substring search as `"hello".contains("ell")` — semantically "contains substring," not "contains element." This routes through `StrOps` (§3.2.1); `Str` is not a meaningful `Contains[Char]` element-membership type. For character search use `someStr.contains("{c}")`.

##### The `ListOps` Trait

```blink
trait ListOps[T] {
    // Access
    fn get(self, index: Int) -> Option[T]
    fn last(self) -> Option[T]
    fn index_of(self, value: T) -> Option[Int]

    // Capacity (§3.2.2 Capacity)
    fn capacity(self) -> Int

    // Mutation (requires let mut)
    fn push(self, value: T)
    fn pop(self) -> Option[T]
    fn set(self, index: Int, value: T)
    fn insert(self, index: Int, value: T)
    fn remove(self, index: Int) -> T
    fn clear(self)

    // Transformation (returns new list)
    fn append(self, other: List[T]) -> List[T]
    fn slice(self, start: Int, end: Int) -> List[T]
    fn reverse(self) -> List[T]
    fn sort(self) -> List[T]
    fn sort_by(self, cmp: fn(T, T) -> Ordering ! _) -> List[T] ! _

    // Eager adapters (§3c.1: collection method in, collection out)
    fn map[U](self, f: fn(T) -> U ! _) -> List[U] ! _
    fn filter(self, pred: fn(T) -> Bool ! _) -> List[T] ! _
    fn flat_map[U](self, f: fn(T) -> List[U] ! _) -> List[U] ! _
    fn fold[U](self, init: U, f: fn(U, T) -> U ! _) -> U ! _
    fn any(self, pred: fn(T) -> Bool ! _) -> Bool ! _
    fn all(self, pred: fn(T) -> Bool ! _) -> Bool ! _
    fn find(self, pred: fn(T) -> Bool ! _) -> Option[T] ! _
    fn enumerate(self) -> List[(Int, T)]
    fn zip[U](self, other: List[U]) -> List[(T, U)]
    fn skip(self, n: Int) -> List[T]
}
```

The full `List[T]` method surface (25 methods from `ListOps` + 2 from `Sized` + 1 from `Contains`, plus `join` from `Joinable`):

| Method | Signature | Mutates | Notes |
|--------|-----------|---------|-------|
| `len` | `fn(self) -> Int` | no | Via `Sized` |
| `is_empty` | `fn(self) -> Bool` | no | Via `Sized` |
| `contains` | `fn(self, T) -> Bool` | no | Via `Contains`, linear scan by `==`; needs `T: Eq` (see §3.2.2 *The `Contains` Trait*) |
| `get` | `fn(self, Int) -> Option[T]` | no | Safe indexed access |
| `last` | `fn(self) -> Option[T]` | no | Last element |
| `index_of` | `fn(self, T) -> Option[Int]` | no | First occurrence |
| `capacity` | `fn(self) -> Int` | no | Elements the list holds before it grows (§3.2.2 *Capacity*) |
| `push` | `fn(self, T)` | yes | Append to end |
| `pop` | `fn(self) -> Option[T]` | yes | Remove from end |
| `set` | `fn(self, Int, T)` | yes | Replace at index; panics when the index is out of bounds |
| `insert` | `fn(self, Int, T)` | yes | Insert at index, shift right |
| `remove` | `fn(self, Int) -> T` | yes | Remove at index, shift left |
| `clear` | `fn(self)` | yes | Reset to empty, retains capacity |
| `append` | `fn(self, List[T]) -> List[T]` | no | Concatenate, returns new list |
| `slice` | `fn(self, Int, Int) -> List[T]` | no | Sub-list `[start, end)`, returns new list; clamps (§3.2.1 *Out-of-range indices*) |
| `join` | `fn(self, Str) -> Str` | no | Join with a separator — `List[Str]` only, via `Joinable` (§3.2.1) |
| `reverse` | `fn(self) -> List[T]` | no | Reversed copy |
| `sort` | `fn(self) -> List[T]` | no | Stable sorted copy (requires `T: Ord`) |
| `sort_by` | `fn(self, fn(T, T) -> Ordering ! _) -> List[T] ! _` | no | Stable sorted copy by a comparator (no bound on `T`) |
| `map` | `fn(self, fn(T) -> U ! _) -> List[U] ! _` | no | New list of `f(x)` for each element, in order |
| `filter` | `fn(self, fn(T) -> Bool ! _) -> List[T] ! _` | no | New list of the elements for which `pred` is `true`, in order |
| `flat_map` | `fn(self, fn(T) -> List[U] ! _) -> List[U] ! _` | no | The lists `f(x)` joined end to end, in order |
| `fold` | `fn(self, U, fn(U, T) -> U ! _) -> U ! _` | no | `f(acc, x)` from the first element to the last, starting with `init` |
| `any` | `fn(self, fn(T) -> Bool ! _) -> Bool ! _` | no | `true` if `pred` is `true` for one element; stops at the first; `false` on an empty list |
| `all` | `fn(self, fn(T) -> Bool ! _) -> Bool ! _` | no | `true` if `pred` is `true` for every element; stops at the first `false`; `true` on an empty list |
| `find` | `fn(self, fn(T) -> Bool ! _) -> Option[T] ! _` | no | First element for which `pred` is `true`; stops there |
| `enumerate` | `fn(self) -> List[(Int, T)]` | no | Each element with its index, from 0 |
| `zip` | `fn(self, List[U]) -> List[(T, U)]` | no | Pairs by position; the length is that of the shorter list |
| `skip` | `fn(self, Int) -> List[T]` | no | All but the first `n` elements; `n <= 0` gives a copy, `n >= len()` gives `[]` |

```blink
let mut items = [3, 1, 4, 1, 5]
items.push(9)                        // [3, 1, 4, 1, 5, 9]
let last = items.pop()               // Some(9), items is [3, 1, 4, 1, 5]
let val = items.get(2)               // Some(4)
items.set(0, 99)                     // [99, 1, 4, 1, 5]
items.insert(1, 42)                  // [99, 42, 1, 4, 1, 5]
let removed = items.remove(1)        // 42, items is [99, 1, 4, 1, 5]

let sorted = items.sort()            // [1, 1, 4, 5, 99] — new list
let rev = items.reverse()            // [5, 1, 4, 1, 99] — new list
let combined = items.append([6, 7])  // [99, 1, 4, 1, 5, 6, 7] — new list

items.contains(4)                    // true — linear scan (§3.2.2)
items.index_of(1)                    // Some(1) — first occurrence
items.last()                         // Some(5)
items.clear()                        // items is now [], capacity retained
```

**Concatenation.** Each concatenation has one form:

- Two lists of the same type, effect rows included: `a.append(b)`.
- A list literal with extra elements, three or more sources, or two lists that differ in an effect row: spread, `[..a, x, ..b]` (§2.16 *List Literal Spread*).

Both forms make a new list in O(`a.len() + b.len()`) time, and neither operand changes. There is no `+` on lists, no `List.chain` and no `list_concat` (§3.2 *Removed function forms*). For a lazy sequence that does not copy, use `Iterator.chain` (§3c.1).

```blink
let all = evens.append(odds)              // two lists
let framed = [header, ..rows, footer]     // literal with extra elements
let merged = [..a, ..b, ..c]              // three sources
```

A list literal of exactly two spreads and nothing else gets the warning `BareSpreadConcat` (W0709), unless one of the two sources is itself a list literal, or an effect row differs (below). `blink fix` rewrites the literal to `a.append(b)`. It only suggests the edit when a comment sits inside the literal. A first source that is not a primary or postfix expression goes in parentheses in the edit. ERROR_CATALOG.md has the full rule.

```blink
let bad = [..a, ..b]                      // W0709: write a.append(b)
let kept = [..a, ..[2, 3]]                // OK: a source is a list literal
let also_kept = [..[], ..a]               // OK: a source is a list literal
let framed = [..a, 0, ..b]                // OK: a plain element
let from_option = [..x ?? y, ..z]         // W0709: the edit is (x ?? y).append(z)
```

```
warning[W0709]: two lists join with `append`, not a spread
 --> m.bl:3:13
  |
3 |     let z = [..x, ..y]
  |             ^^^^^^^^^^ two spreads and no other element
  |
  = help: write `x.append(y)`
```

The warning comes only when the two lists and the new list have the same type, effect rows included. If a row differs, `append` is E0574 (§4.15.5, *A builder returns a new value*), so the spread is the correct form and has no warning:

```blink pending
fn quiet() {}

fn loud() ! IO.Print {
    io.println("loud")
}

fn main() {
    let calm = [quiet]
    let noisy = [loud]
    let all = [..calm, ..noisy]                                // OK: a List[fn() -> () ! IO.Print]
    let wide: List[fn() -> () ! IO.Print] = [..calm, ..calm]   // OK: `calm.append(calm)` does not have this type
    let twice = [..calm, ..calm]                               // W0709: write calm.append(calm)
}
```

(Panel vote: 5-1, Minimalism dissenting for spread only; 6-0 on the cost text. See [Duplicate APIs rationale](../decisions/duplicate-apis.md).)

**Sorting.** `sort` and `sort_by` return a sorted copy. The receiver keeps its order. Both sorts are **stable**: elements that compare `Equal` keep their input order. There is no unstable sort. `sort` needs `T: Ord`. `sort_by` takes a comparator that returns `Ordering` (§3.6) and needs no bound on `T`. `xs.sort()` gives the same result as `xs.sort_by(fn(a, b) { a.cmp(b) })`. Because `sort` returns a copy, `xs.sort()` as a bare statement does nothing, and it draws warning W0606 (*Discarded copies* below).

```blink
type Person { name: Str, age: Int }

let people = [
    Person { name: "Bo", age: 30 },
    Person { name: "Al", age: 25 },
    Person { name: "Cy", age: 30 },
]
let by_age = people.sort_by(fn(a, b) { a.age.cmp(b.age) })
// Al 25, Bo 30, Cy 30: Bo and Cy compare Equal and keep their input order

let oldest_first = people.sort_by(fn(a, b) { b.age.cmp(a.age) })
// Bo 30, Cy 30, Al 25: swap the arguments to sort in descending order

let by_age_then_name = people.sort_by(fn(a, b) {
    match a.age.cmp(b.age) {
        Equal => a.name.cmp(b.name)
        other => other
    }
})
```

To sort in descending order, swap the comparator's arguments. Do not call `.reverse()` on the result: `reverse` also reverses the order of equal elements.

The comparator may have effects. `sort_by` carries them through `! _`, as `map` does (§4.15.2). The number and the order of comparator calls are not specified. If the comparator does not return (a panic, or an effect that does not resume), the receiver is unchanged. The comparator need only be a total preorder; *Ord laws* (§3.6) gives the rules and what happens when a comparator breaks them.

There is no `sorted` method: `sort` already returns a new list. A call to `.sorted()` is `UnresolvedMethod`, and its help line says so.

**Eager adapters.** `map`, `filter`, `flat_map`, `fold`, `any`, `all`, `find`, `enumerate`, `zip` and `skip` walk the list when they are called and return a new value (§3c.1 *Two Iteration Worlds*). The receiver does not change. The effect row of the call is the row of `f` or `pred` (§4.15.2), and each effect occurs during the call, in element order. `any`, `all` and `find` stop at the first element that decides the result, so `pred` is not called on the elements after it.

```blink
let nums = [3, 1, 4, 1, 5]
let doubled = nums.map(fn(n) { n * 2 })              // [6, 2, 8, 2, 10]
let big = nums.filter(fn(n) { n > 2 })               // [3, 4, 5]
let total = nums.fold(0, fn(acc, n) { acc + n })     // 14
let has_four = nums.any(fn(n) { n == 4 })            // true
let first_even = nums.find(fn(n) { n % 2 == 0 })     // Some(4)
let pairs = ["a", "b"].zip([1, 2, 3])                // [("a", 1), ("b", 2)]
let rest = nums.skip(2)                              // [4, 1, 5]
```

There is no `for_each` method on `List`. A `for` loop is the one way to run code for each element. A call to `xs.for_each(f)` is `UnresolvedMethod`, and its help shows `for x in xs { f(x) }`. For lazy work, cross into the iterator world with `.into_iter()` (§3c.1).

**Why `.get()` returns `Option[T]`.** Out-of-bounds access is a runtime error in most languages. Returning `Option[T]` forces the caller to handle the absence case, and there are no null pointer exceptions. The general rule (§3.2.1 *Out-of-range indices*): a point read never makes up a value. It returns `Option` when its return type can say "absent", and otherwise panics. So `List.get` and `char_at` give `None` out of bounds, and `Str.byte_at`, which returns a bare `U8`, panics. A write through `set` panics on an index that is out of bounds. A range read such as `slice` clamps. Use `??` for default values: `list.get(i) ?? 0`.

**Why the first 13 methods (vote: 3-2).** The ten eager adapters came later (vote 6-0; see [Removed Function Forms rationale](../decisions/removed-function-forms.md)). Systems and PLT argued for 8, excluding `insert`, `remove`, `index_of`, and `last` as O(n) operations better served by iterator methods. Web/Scripting, DevOps, and AI/ML argued these are bread-and-butter operations in every major language (Python `list`, JS `Array`, Java `ArrayList`), and their absence would cause every user to write the same helpers on day one. The expanded surface won on developer experience grounds — performance characteristics should be documented, not hidden.

##### The `MapOps` Trait

```blink pending
trait MapOps[K: Hash, V] {
    // Access
    fn get(self, key: K) -> Option[V]
    fn keys(self) -> List[K]
    fn values(self) -> List[V]
    fn entries(self) -> List[(K, V)]
    fn get_or_default(self, key: K, default: V) -> V

    // Mutation (requires let mut)
    fn insert(self, key: K, value: V)
    fn remove(self, key: K) -> Option[V]
    fn clear(self)

    // Eager adapters (§3c.1: collection method in, collection out)
    fn filter(self, pred: fn(K, V) -> Bool ! _) -> Map[K, V] ! _
    fn map_values[U](self, f: fn(K, V) -> U ! _) -> Map[K, U] ! _
    fn fold[U](self, init: U, f: fn(U, K, V) -> U ! _) -> U ! _
    fn merge(self, other: Map[K, V]) -> Map[K, V]
}
```

The full `Map[K, V]` method surface (12 methods from `MapOps` + 2 from `Sized` + 1 from `Contains`):

| Method | Signature | Mutates | Notes |
|--------|-----------|---------|-------|
| `len` | `fn(self) -> Int` | no | Via `Sized` |
| `is_empty` | `fn(self) -> Bool` | no | Via `Sized` |
| `contains` | `fn(self, K) -> Bool` | no | Via `Contains`, key presence (see §3.2.2 *The `Contains` Trait*) |
| `get` | `fn(self, K) -> Option[V]` | no | Lookup by key |
| `get_or_default` | `fn(self, K, V) -> V` | no | Lookup with fallback |
| `keys` | `fn(self) -> List[K]` | no | All keys, in iteration order |
| `values` | `fn(self) -> List[V]` | no | All values, in iteration order |
| `entries` | `fn(self) -> List[(K, V)]` | no | All key-value pairs, in iteration order |
| `insert` | `fn(self, K, V)` | yes | Insert or update |
| `remove` | `fn(self, K) -> Option[V]` | yes | Remove by key |
| `clear` | `fn(self)` | yes | Reset to empty, retains capacity |
| `filter` | `fn(self, fn(K, V) -> Bool ! _) -> Map[K, V] ! _` | no | New map of the entries for which `pred` is `true`, in `self`'s order |
| `map_values` | `fn(self, fn(K, V) -> U ! _) -> Map[K, U] ! _` | no | New map with the same keys, in the same order; each value is `f(k, v)` |
| `fold` | `fn(self, U, fn(U, K, V) -> U ! _) -> U ! _` | no | `f(acc, k, v)` for each entry in iteration order, starting with `init` |
| `merge` | `fn(self, Map[K, V]) -> Map[K, V]` | no | Shallow merge into a new map: on a key in both maps, the argument's value wins. Order: `self`'s keys, then the new keys of the argument (*Hash Contract and Seeding*) |

```blink
let mut config = Map.new()
config.insert("host", "localhost")
config.insert("port", "8080")

let host = config.get("host")              // Some("localhost")
let timeout = config.get_or_default("timeout", "30")  // "30"
config.contains("port")                    // true (key presence)

let ks = config.keys()                     // ["host", "port"] (insertion order)
let vs = config.values()                   // ["localhost", "8080"] (insertion order)
let es = config.entries()                  // [("host", "localhost"), ("port", "8080")]

let removed = config.remove("port")        // Some("8080")
config.clear()                             // config is now empty, capacity retained

let mut ages = Map.new()
ages.insert("ann", 31)
ages.insert("bo", 17)
ages.insert("cy", 45)
let adults = ages.filter(fn(k, v) { v >= 18 })            // {"ann": 31, "cy": 45}
let labels = ages.map_values(fn(k, v) { "{k}:{v}" })      // {"ann": "ann:31", "bo": "bo:17", "cy": "cy:45"}
let sum = ages.fold(0, fn(acc, k, v) { acc + v })         // 93
let mut base = Map.new()
base.insert("host", "localhost")
base.insert("port", "80")
let mut overrides = Map.new()
overrides.insert("port", "8080")
overrides.insert("tls", "on")
let merged = base.merge(overrides)
// host: "localhost", port: "8080", tls: "on" (base's keys first; overrides wins on port)
```

**Map adapters.** `filter`, `map_values`, `fold` and `merge` walk the map when they are called, in iteration order, and return a new value. The receiver does not change. The effect row of the call is the row of `f` or `pred` (§4.15.2), and each effect occurs during the call. `merge` is shallow: a value that is itself a `Map` is replaced, not merged. The merge is not symmetric. In `a.merge(b)`, `b`'s value wins for a key in both maps, and that key keeps its position from `a`. There is no `for_each` method on `Map`: use `for (k, v) in m { }`, as for `List`.

**Why no `contains_key`.** `Contains[K]` on `Map[K, V]` already tests key presence, so a second name for the same test is a choice with no difference (Principle 2). `contains` is the name that generic code uses, and it is the name that Python's `k in d` and JavaScript's `Map.has` lead users to. `m.contains_key(k)` is a removed method (§3.2 *Removed methods*). (Panel vote: 6-0. See [Duplicate APIs rationale](../decisions/duplicate-apis.md).)

**Why 9 methods (vote: 3-2).** Systems and PLT argued for 6, noting that `entries` duplicates `IntoIterator` (which yields `(K, V)` tuples) and `get_or_default` duplicates `get(k) ?? default`. Web/Scripting, DevOps, and AI/ML argued that `entries` is the standard "dump the map" operation every developer expects (Python's `dict.items()`, JS's `Map.entries()`), and `get_or_default` eliminates the most common map boilerplate pattern. Discoverability and training data representation won.

##### The `SetOps` Trait

```blink pending
trait SetOps[T: Hash] {
    // Mutation (requires let mut)
    fn insert(self, value: T) -> Bool
    fn remove(self, value: T) -> Bool

    // Set algebra
    fn union(self, other: Set[T]) -> Set[T]
}
```

The full `Set[T]` method surface (3 methods from `SetOps` + 2 from `Sized` + 1 from `Contains`):

| Method | Signature | Mutates | Notes |
|--------|-----------|---------|-------|
| `len` | `fn(self) -> Int` | no | Via `Sized` |
| `is_empty` | `fn(self) -> Bool` | no | Via `Sized` |
| `contains` | `fn(self, T) -> Bool` | no | Via `Contains`, hash lookup |
| `insert` | `fn(self, T) -> Bool` | yes | Returns `true` if new |
| `remove` | `fn(self, T) -> Bool` | yes | Returns `true` if present |
| `union` | `fn(self, Set[T]) -> Set[T]` | no | Returns new set; `self`'s order, then new elements of the argument (*Hash Contract and Seeding*) |

```blink
let mut seen = Set.new()
seen.insert("Alice")                       // true (new)
seen.insert("Alice")                       // false (already present)
seen.contains("Alice")                     // true
seen.remove("Alice")                       // true (was present)

let a: Set[Int] = Set.new()
let b: Set[Int] = Set.new()
// ... insert elements ...
let combined = a.union(b)                  // all elements from both
```

**Why core 4 + remove/contains (vote: 3-2).** PLT and DevOps argued for full set algebra (7 methods including `intersection`, `difference`, `symmetric_difference`), noting that sets without set algebra are "just deduplicated lists." Systems, Web/Scripting, and AI/ML argued that `intersection`/`difference` appear rarely in application code and are expressible via iterator filter chains: `a.into_iter().filter(fn(x) { b.contains(x) }).collect()`. The minimal surface won on YAGNI grounds — set algebra can be added later via trait extension without breaking changes.

##### Trait Summary

These are the **built-in method-surface traits** — the traits that host the method API of the built-in types. Like every compiler-known trait, they are in the prelude (§10.6): the trait names are in scope without import, and method dispatch on a built-in receiver (`"x".len()`, `sb.write(...)`) resolves without the trait name being imported.

| Trait | Applies to | Methods | In prelude |
|-------|-----------|---------|------------|
| `Sized` | Str, List, Map, Set, Bytes, StringBuilder | `len`, `is_empty` | Yes |
| `Contains[T]` | Set, List, Map | `contains` (element/key membership) | Yes |
| `StrOps` | Str | string methods (`char_at`, `byte_at`, `contains`, `split`, `to_upper`, `trim`, `replace`, …) | Yes |
| `BytesOps` | Bytes | byte methods (`push`, `get`, `slice`, `to_str`, `to_hex`, `read_u32_be`, …) | Yes |
| `ListOps[T]` | List | 25 methods | Yes |
| `MapOps[K: Hash, V]` | Map | 12 methods | Yes |
| `SetOps[T: Hash]` | Set | 3 methods | Yes |
| `IntoIterator[T]` | List, Map, Set, Str, Range, Channel | `into_iter` | Yes (§3c.1) |
| `Joinable` | List[Str] | `join` | Yes (§3.2.1) |
| `StringBuildOps` | StringBuilder | `write`, `write_char`, `to_str`, `len`, `capacity`, `clear` | Yes |

> **`Contains` membership covers `Set`, `Map`, and `List`.** `Set.contains` is a hash lookup, `Map.contains` is key presence, and `List.contains` is a linear scan that compares elements with `==`, so it needs `T: Eq`. Substring search on `Str` (`"hello".contains("ell")`) is a separate operation hosted by `StrOps` (§3.2.1), not element membership.

All built-in method-surface traits are in the prelude — no import required. This matches the rationale from §10.6: operators like `for` desugar through `IntoIterator`, method calls resolve through traits, and requiring imports for built-in collection methods would add ceremony with no information value.

**These traits are sealed.** Their implementations are compiler-provided for the built-in types listed above; user code may not implement them (`impl StrOps for MyType`) or redefine them (`trait StrOps { … }`). Both are compile errors — the trait names are reserved by the prelude (§10.6), and a user implementation would create a second meaning for a method the compiler dispatches intrinsically. To add string-like or collection-like behavior to your own type, define your own trait with a different name.

Sealing forbids an impl of the sealed trait itself. It does not forbid a user trait that gives a built-in type a method with a name a sealed trait already uses, such as `impl Tidy for Str { fn trim(self) -> Str { … } }`. The sealed trait and the user trait are then two owners of the name, so an unqualified call is E0522 and a qualified call picks one; the impl draws warning W0734 (§3c.4 *Built-in Type Method Dispatch*).

A sealed trait may still be named in a generic bound — e.g. `fn f[T: Sized](x: T) -> Int { x.len() }`. `Sized` spans several built-in types, so a bound on it is genuinely polymorphic. A bound on a single-implementor trait (`StrOps`, `BytesOps`, `StringBuildOps`) is legal but degenerate: it is satisfiable only by the one built-in type that implements it (e.g. `[T: StrOps]` admits only `Str`), so it carries no more abstraction than naming that type directly.

**Discarded copies.** Some methods return a new value and leave the receiver as it was. The warning `W0606 DiscardedCollectionCopy` fires when a statement calls such a method and drops the result. A method draws the warning, for a built-in type and for a user type, when all four of these hold:

- It takes `self`, not `mut self`.
- It has no `mut` parameter.
- It has an empty row at this call. `Arena` does not count (§4.16.3).
- It returns the receiver's own type. A row slot (§4.15.5) does not count: a method on `Server` that returns `Server[! IO]` returns the receiver's own type.

Such a call can change nothing that the program sees, except through a shared cell that `self` holds. In the `ListOps`, `MapOps` and `SetOps` tables above, these are `append`, `slice`, `reverse`, `sort`, `sort_by`, `filter` and `skip` on `List`, `filter` and `merge` on `Map`, and `union` on `Set`. A mutating method such as `push`, `pop`, `insert`, `remove` or `clear` never draws W0606: it does its work on the receiver, so a statement that drops its result is correct code.

```blink
let mut xs = [1, 2]
xs.append([3])                 // W0606: xs is still [1, 2]
xs = xs.append([3])            // OK: xs is [1, 2, 3]
let longer = xs.append([4])    // OK
let _ = xs.append([5])         // OK: `let _ =` drops the result on purpose
xs.pop()                       // OK: pop changes xs
```

A statement drops its result when it comes before the last statement of a block, when it is the last statement of a function that returns nothing, when it is the body of a loop, and when it is a branch of an `if` or `match` that itself drops its result. The operand of `return` is not a statement result, so it is never dropped (§3.3 *Divergence and Body Completeness*). The warning covers methods only, not a call of a plain function. `@allow(DiscardedCollectionCopy)` on the enclosing function silences it, as does `W0606 = "off"` under `[lints]`.

```blink
type Query {
    table: Str
    max: Int
}

trait QueryOps {
    fn limit(self, n: Int) -> Self
    fn show(self) -> Self ! IO.Print
    fn copy_to(self, mut out: List[Str]) -> Self
    fn size(self) -> Int
}

impl QueryOps for Query {
    fn limit(self, n: Int) -> Query {
        Query { max: n, ..self }
    }
    fn show(self) -> Query ! IO.Print {
        io.println(self.table)
        self
    }
    fn copy_to(self, mut out: List[Str]) -> Query {
        out.push(self.table)
        self
    }
    fn size(self) -> Int {
        self.max
    }
}

fn main() ! IO.Print {
    let q = Query { table: "users", max: 10 }
    let mut names: List[Str] = []
    q.limit(5)                 // W0606: q.max is still 10
    let small = q.limit(5)     // OK
    let _ = q.limit(5)         // OK: dropped on purpose
    q.show()                   // OK: the call prints
    q.copy_to(names)           // OK: the call changes `names`
    q.size()                   // OK: the result is not a `Query`
    io.println("{small.max}")
}
```

---

#### §3.2.3 Additional Standard Library Types

Beyond the built-in primitives (§3.2) and collections (§3.2.2), Blink's standard library provides typed value types for domains where raw primitives lose semantic meaning. Except for the types listed in §10.6 *Compiler-Known Type Names* (`Bytes`, `F32`), these types are not compiler-known and not in the prelude — they live in stdlib modules and require explicit import. The compiler's built-in effect handles reference these types for their operation signatures.

##### Instant and Duration (`std.time`, Tier 2)

`time.read()` reads the wall clock and returns `Instant` — an opaque, nanosecond-precision point in time. `time.monotonic()` reads the monotonic clock and returns `Monotonic`. `time.sleep()` accepts `Duration` — a typed time span with named constructors that encode units.

**Two clocks.** The wall clock gives the time of day. Another program or an administrator can set it, so it can jump forward or back. The monotonic clock never goes back and does not follow such changes, but its readings have no relation to the date. Use `time.read()` for a timestamp, and `time.monotonic()` to measure elapsed time. Both need `Time.Read`.

```blink
import std.time.{Instant, Duration}

fn measure_latency() -> Duration ! Time.Read {
    let start = time.monotonic()    // returns Monotonic
    do_work()
    time.monotonic().since(start)   // returns Duration
}

fn retry_with_backoff(attempt: Int) ! Time.Sleep {
    let delay = Duration.ms(1000 * (2 ** attempt))
    time.sleep(delay)
}

fn format_log() -> Str ! Time.Read {
    let now = time.read()
    now.to_rfc3339()    // "2026-02-14T12:00:00Z"
}
```

**Instant** is an opaque type (§2.12.2), declared `pub opaque type Instant` in `std.time`. It has nanosecond precision. Code builds an `Instant` only through `time.read()` and its type-scoped functions, such as `Instant.from_epoch_secs` and `Instant.parse` (§2.12.3).

**The std.time range.** An `Instant` lies in the std.time range 1677-09-22T00:00:00Z ..= 2262-04-11T23:47:16.854775807Z. Every Instant constructor checks this range: `Instant.parse` returns `Err` outside it; `Instant.add` and `Instant.from_epoch_secs` panic outside it, as `Int` overflow does. The range starts on a whole day, so every `Instant` has a `Date`, which `instant.date()` returns (*Date and Weekday* below). Calendar fields use the proleptic Gregorian calendar in UTC, with no leap seconds.

| Method | Signature | Notes |
|--------|-----------|-------|
| `elapsed` | `fn(self) -> Duration ! Time.Read` | Time since this instant |
| `since` | `fn(self, other: Instant) -> Duration` | Duration between two instants |
| `add` | `fn(self, d: Duration) -> Instant` | This instant moved by `d` (`d` may be negative); panics outside the std.time range |
| `date` | `fn(self) -> Date` | The UTC calendar day of this instant; total |
| `hour` | `fn(self) -> Int` | UTC hour, 0..=23 |
| `minute` | `fn(self) -> Int` | UTC minute, 0..=59 |
| `second` | `fn(self) -> Int` | UTC second, 0..=59; the fraction is dropped |
| `to_rfc3339` | `fn(self) -> Str` | RFC 3339 string in UTC, whole seconds only |
| `to_unix_ms` | `fn(self) -> Int` | Milliseconds since epoch |
| `to_unix_secs` | `fn(self) -> Int` | Seconds since epoch |

| Function | Signature | Notes |
|----------|-----------|-------|
| `Instant.from_epoch_secs` | `fn(s: Int) -> Instant` | Panics outside the std.time range |
| `Instant.parse` | `fn(s: Str) -> Result[Instant, ConversionError]` | Closed RFC 3339 grammar below; normalizes the offset to UTC |

The calendar fields round down, as `Display` does: for 500 ms before the epoch, `date()` is 1969-12-31, `hour()` is 23 and `second()` is 59.

**`Instant.parse` grammar.** `Instant.parse` accepts exactly this production, in ABNF (RFC 5234), and the whole text must match it:

```
date-time   = full-date ("T" / " ") full-time
full-date   = year "-" month "-" day        ; 4DIGIT "-" 2DIGIT "-" 2DIGIT
full-time   = hour ":" minute ":" second [fraction] time-offset
hour        = 2DIGIT                        ; 00..23
minute      = 2DIGIT                        ; 00..59
second      = 2DIGIT                        ; 00..59
fraction    = "." 1*9DIGIT
time-offset = "Z" / ("+" / "-") hh ":" mm   ; hh 00..23, mm 00..59
```

The separator is an uppercase `T` or exactly one U+0020 SPACE. The offset is `Z` (uppercase) or a numeric offset, and the result is the same instant in UTC. Seconds are required. The fraction uses `.` and has 1 to 9 digits. Nothing outside this grammar is accepted: no lowercase `t` or `z`, no comma fraction, no missing seconds, no second `60`, no space before the offset, no text before or after. Widening it is a spec change. Text with no offset is an error that says how to fix it (*Errors* below), because a time with no offset does not name one instant.

Instant implements: `Eq`, `Ord`, `Hash`, `Display`, `Clone`, `Debug`. Does NOT implement arithmetic traits (sealed to built-in numerics). Use `.since()` and `.add()` named methods.

Instant's `Display` writes RFC 9557 in UTC with a `Z` offset: `2026-02-14T12:00:00Z`. A zero fraction of a second is left out. Any other fraction is written without trailing zeros: `2026-02-14T12:00:00.5Z`, `2026-02-14T12:00:00.000000001Z`. An instant before the epoch rounds down to the earlier second: 500 ms before the epoch is `1969-12-31T23:59:59.5Z`. `to_rfc3339` does not change: it always drops the fraction.

**Monotonic** is an opaque type, declared `pub opaque type Monotonic` in `std.time`. Code reads the clock through `time.monotonic()`. A `Time` handler builds the reading it returns with the type-scoped function `Monotonic.from_offset`, and any other code can call it too. `Monotonic` has no `Display` and no conversion to or from `Instant`, so a monotonic reading cannot be mixed with a wall-clock time. `Monotonic` is `Clone`, as every standard library type is (§3.6.1 *Which types are `Clone`*). A clone copies the reading and does not read the clock again, so `m.clone().since(m)` is a zero `Duration`. The clock has no epoch: the origin of the built-in clock is unspecified and can change from one run to the next. Code must not depend on its value.

| Function | Signature | Notes |
|----------|-----------|-------|
| `Monotonic.from_offset` | `fn(d: Duration) -> Monotonic` | The reading `d` after the origin of a clock; pure; panics when `d` is negative |

| Method | Signature | Notes |
|--------|-----------|-------|
| `since` | `fn(self, earlier: Monotonic) -> Duration` | Time from `earlier` to this reading; never negative when `earlier` was read first from the same clock |

`Monotonic.from_offset` panics when `d` is negative, because a monotonic reading is never before its origin. The panic message contains the offset, for example `Monotonic.from_offset: negative offset -5ns; a monotonic reading is never before its origin`.

`since` is the exact signed difference of the two offsets. It is negative when `earlier` is the later reading. It never panics, except on `Int` overflow. Two readings from different clocks, for example one from the built-in clock and one from a handler's `from_offset`, give a `Duration` with no meaning, and no error. `since` is the only way to observe a reading: there is no `to_offset`, no `add`, no comparison and no `Display`.

Where code has no reading yet, it holds a `Monotonic?`. A zero offset is a real reading, not a mark for "not started".

**Why `from_offset` is public.** A `Time` handler can live in any module, and §2.12 has no friend visibility. So a handler outside `std.time` can build a reading only through a `pub` function. Building a value observes no clock, so `Time.Read` still tracks every read of the clock. The type still cannot mix with `Instant`: `from_offset` takes a `Duration`, and no function converts between the two types.

A handler builds each reading from its own state:

```blink
fn stepping(step: Duration) -> Handler[Time] {
    let mut elapsed = Duration.nanos(0)
    handler Time {
        fn read() -> Instant { Instant.from_epoch_secs(0) }
        fn monotonic() -> Monotonic {
            elapsed = elapsed.add(step)
            Monotonic.from_offset(elapsed)
        }
        fn sleep(d: Duration) { }
    }
}
```

A `Time` handler that omits `monotonic` gets W0545, and its help names `Monotonic.from_offset` (§4.7.1).

##### Date and Weekday

**Date** is an opaque type, declared `pub opaque type Date` in `std.time`. It is one day of the proleptic Gregorian calendar, with no time of day and no time zone. Its range is 0001-01-01 ..= 9999-12-31, wider than the std.time range: every `Instant` has a `Date`, but a `Date` before 1677-09-22 or after 2262-04-11 has no `Instant` at its midnight. A `Date` holds a day count, so it needs no nanoseconds, and its range has no link to the `Instant` range. Code builds a `Date` only through `Date.from_ymd`, `Date.parse`, `instant.date()` and `add_days`.

| Function | Signature | Notes |
|----------|-----------|-------|
| `Date.from_ymd` | `fn(y: Int, m: Int, d: Int) -> Result[Date, ConversionError]` | `m` is 1..=12; `d` is 1 to the last day of that month |
| `Date.parse` | `fn(s: Str) -> Result[Date, ConversionError]` | `YYYY-MM-DD` only: 4 digits, `-`, 2 digits, `-`, 2 digits, nothing else. A 5-digit or negative year is a syntax error; year `0000` has the right syntax and is a range error |

| Method | Signature | Notes |
|--------|-----------|-------|
| `year` | `fn(self) -> Int` | 1..=9999 |
| `month` | `fn(self) -> Int` | 1..=12 |
| `day` | `fn(self) -> Int` | 1..=31 |
| `weekday` | `fn(self) -> Weekday` | Day of the week |
| `add_days` | `fn(self, n: Int) -> Date` | `n` may be negative; panics outside the Date range |
| `days_since` | `fn(self, earlier: Date) -> Int` | Days from `earlier` to `self`; negative when `earlier` is later |
| `to_instant` | `fn(self) -> Result[Instant, ConversionError]` | `Ok` of 00:00:00Z on this day; `Err` when that midnight is outside the std.time range, that is, for a `Date` before 1677-09-22 or after 2262-04-11 |

**Weekday** is a fieldless enum in `std.time`:

```blink
pub type Weekday { Monday, Tuesday, Wednesday, Thursday, Friday, Saturday, Sunday }
```

`Weekday.Monday.to_int()` is 0 and `Weekday.Sunday.to_int()` is 6 (§3.4 *Tag Operations*). The ISO 8601 day number is `to_int() + 1`. `Display` writes the English name: `Monday`.

Date and Weekday implement: `Eq`, `Ord`, `Hash`, `Display`, `Clone`, `Debug`. `Debug` writes the same text as `Display`. `Date`'s `Display` writes `YYYY-MM-DD` with a 4-digit year: `2026-10-17`, `0001-01-01`. Dates order by time, and weekdays order from Monday to Sunday.

**Errors.** Each parse and constructor failure is `Err(ConversionError)`. Its `message` starts with `invalid date: ` (from `Date.from_ymd` and `Date.parse`) or `invalid timestamp: ` (from `Instant.parse` and `Date.to_instant`), then gives exactly one of these texts. The texts are fixed, and tests check them word for word.

- **Syntax errors** give the byte offset, counted from 0, of the first byte that does not match the grammar:
  - `expected X at byte N (found 'c')`, where `X` is one of `digit`, `'-'`, `':'`, `'T' or ' '`, `'Z', '+' or '-'`, and `c` is the character that starts at byte `N`. At the end of the text, `(found end of input)` replaces `(found 'c')`.
  - `unexpected text at byte N (found 'c')`, for text after a complete value.
  - `more than 9 fraction digits at byte N`, where `N` is the offset of the tenth digit.
  - `no UTC offset at byte N; append Z if the time is UTC`, for `Instant.parse` text that ends where the offset starts.
- **Field errors** name the field's range and give no offset:
  - `month M out of range 1..12`
  - `day D out of range 1..L for YYYY-MM`, where `L` is the last day of that month
  - `hour H out of range 0..23`, `minute M out of range 0..59`, `second S out of range 0..59`
  - `offset hour H out of range 0..23`, `offset minute M out of range 0..59`
- **Range errors** name the std.time range and give no offset:
  - `YYYY-MM-DD outside 0001-01-01..9999-12-31`, from `Date.from_ymd` and `Date.parse`
  - `S outside 1677-09-22T00:00:00Z..2262-04-11T23:47:16.854775807Z`, from `Instant.parse` and `Date.to_instant`, where `S` is the input text. For `Date.to_instant`, `S` is the midnight of that day, written as an `Instant` is written

A check stops at the first error. Syntax comes first, then the fields from left to right, then the range, which `Instant.parse` checks after it applies the offset. In a `Date.from_ymd` message, the year is written as `y.display_zero_padded(4)` and the month and day with two digits. The panics use the same range texts: `Date.add_days` panics with `date out of range: result outside 0001-01-01..9999-12-31`, and `Instant.add` and `Instant.from_epoch_secs` panic with `instant out of range: result outside 1677-09-22T00:00:00Z..2262-04-11T23:47:16.854775807Z`.

```blink
Date.parse("2026-1-07")          // Err: "invalid date: expected digit at byte 6 (found '-')"
Date.parse("2026-02-30")         // Err: "invalid date: day 30 out of range 1..28 for 2026-02"
Date.parse("0000-01-01")         // Err: "invalid date: 0000-01-01 outside 0001-01-01..9999-12-31"
Date.parse("0000-02-29")         // Err: same range text, with 0000-02-29 (year 0 is a leap year)
Date.parse("0000-12-31")         // Err: same range text, with 0000-12-31
Date.from_ymd(0, 2, 29)          // Err: same range text, with 0000-02-29
Date.from_ymd(10000, 1, 1)       // Err: "invalid date: 10000-01-01 outside 0001-01-01..9999-12-31"
Date.parse("10000-01-01")        // Err: "invalid date: expected '-' at byte 4 (found '0')"
Instant.parse("2026-02-14t12:00:00Z")
// Err: "invalid timestamp: expected 'T' or ' ' at byte 10 (found 't')"
Instant.parse("2026-02-14 12:00:00")
// Err: "invalid timestamp: no UTC offset at byte 19; append Z if the time is UTC"
```

The `Date` range is not exactly the set of texts that `YYYY-MM-DD` can write: year `0000` has valid syntax and is outside the range. Fields are checked before the range, and year 0 is a leap year, so `0000-02-29` passes the field check and then fails the range check. `Date.add_days` panics at both ends of the range:

```blink
let first = Date.from_ymd(1, 1, 1).unwrap()
first.add_days(-1)    // panic: "date out of range: result outside 0001-01-01..9999-12-31"
```

**Laws.** For every `d: Date`, every `i: Instant` and every `n: Int` where `d.add_days(n)` is in range:

- `Date.parse("{d}") == Ok(d)` and `Instant.parse("{i}") == Ok(i)`
- `d.to_instant()` is `Ok(j)` with `j.date() == d` exactly when `d` is in 1677-09-22 ..= 2262-04-11, and `Err` for every other `d`
- `i.date().to_instant()` is always `Ok`
- `d.to_instant() <= i` exactly when `d <= i.date()`, whenever `d.to_instant()` is `Ok`
- `d.add_days(n).days_since(d) == n`

The laws are on values. Text with an offset other than `Z`, a space separator or a fraction with trailing zeros does not round-trip as text: `Instant.parse("2026-02-14 12:00:00+01:00")` gives the instant whose `Display` is `2026-02-14T11:00:00Z`.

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
    // 2026-10-17 is a Saturday, 245 days after launch
}
```

Cut the stamp with `substring`, not `split(" ")`: a space separator splits the stamp in two.

**Dates and instants.** To compare a `Date` with an `Instant`, compare on the `Date` side: `instant.date()` has a result for every `Instant`, so the comparison never fails, whatever `Date` it meets. Use `to_instant` only when the program needs a point in time.

```blink
import std.time.{Instant, Date}

// 9999-12-31 is a common "valid until" value for a record with no end
fn active_at(valid_until: Str, at: Instant) -> Result[Bool, ConversionError] {
    let until = Date.parse(valid_until)?
    Ok(at.date() <= until)
}

fn expiry_instant(valid_until: Str) -> Result[Instant, ConversionError] {
    Date.parse(valid_until)?.to_instant()
}

// active_at("9999-12-31", now)     ->  Ok(true)
// expiry_instant("2027-01-01")    ->  Ok(2027-01-01T00:00:00Z)
// expiry_instant("9999-12-31")
//   ->  Err: "invalid timestamp: 9999-12-31T00:00:00Z outside 1677-09-22T00:00:00Z..2262-04-11T23:47:16.854775807Z"
```

`Date.parse("9999-12-31")` is `Ok`, because the `Date` range allows it. Only the step to an `Instant` fails.

**Out of v1.** Each item below needs its own panel decision.

- Time zones and zone names. `Instant` is UTC; an offset in parsed text is applied and then dropped.
- `add_months` and `add_years`. Month ends have no single right answer (January 31 plus one month).
- Format strings. Interpolate the accessors: `"{d.year()}/{d.month()}"`.
- `today()`. Write `time.read().date()`, which shows the `Time.Read` effect at the call.
- `day_of_year`.
- Leap seconds. A second of `60` is a field error.
- `and_time` or `at` to join a `Date` and a time of day. Write `d.to_instant()?.add(...)`, or handle the `Err`.

**Duration** is a typed time span. Named constructors enforce units at construction — no ambiguity between seconds and milliseconds.

| Constructor | Signature | Example |
|-------------|-----------|---------|
| `Duration.nanos` | `fn(Int) -> Duration` | `Duration.nanos(1000)` |
| `Duration.ms` | `fn(Int) -> Duration` | `Duration.ms(500)` |
| `Duration.seconds` | `fn(Int) -> Duration` | `Duration.seconds(5)` |
| `Duration.minutes` | `fn(Int) -> Duration` | `Duration.minutes(1)` |
| `Duration.hours` | `fn(Int) -> Duration` | `Duration.hours(24)` |

| Method | Signature | Notes |
|--------|-----------|-------|
| `to_ms` | `fn(self) -> Int` | Total milliseconds |
| `to_seconds` | `fn(self) -> Int` | Total seconds (truncated) |
| `to_nanos` | `fn(self) -> Int` | Total nanoseconds |
| `add` | `fn(self, Duration) -> Duration` | Sum of durations |
| `sub` | `fn(self, Duration) -> Duration` | Difference |
| `scale` | `fn(self, Int) -> Duration` | Multiply by scalar |
| `is_zero` | `fn(self) -> Bool` | Zero-length check |
| `to_iso8601` | `fn(self) -> Str` | ISO 8601 duration: `PT1H2M3.5S` |

Duration implements: `Eq`, `Ord`, `Display`, `Clone`, `Debug`. Arithmetic via named methods (`.add()`, `.scale()`), not operators.

Duration's `Display` writes the same text as Go's `time.Duration.String`. A duration of one second or more uses `h`, `m` and `s`, with a fraction of a second on `s`: `1h2m3.5s`, `1m30s`, `1m0s`, `1h0m0s`. Once a larger unit is written, each smaller unit is written too, as `0` if needed. A shorter duration uses the largest of `ms`, `µs` (U+00B5) and `ns` that fits: `500ms`, `1.5µs`, `1ns`. Zero is `0s`. A negative duration starts with `-`: `-1.5s`. A fraction never has trailing zeros.

`to_iso8601` writes `PT`, then each of `H`, `M` and `S` that is not zero: `PT1H2M3.5S`, `PT1M`, `PT0.5S`. Zero is `PT0S`. It never writes a `D` unit, so 48 hours is `PT48H`. A negative duration starts with `-`: `-PT1.5S`.

**Why Instant/Duration instead of raw Int.** Time points form an affine space over durations: `Instant - Instant → Duration`, `Instant + Duration → Instant`, but `Instant + Instant` is nonsensical. Raw `Int` allows all three operations — a type error that the type system should catch. Duration carries dimensional information; `Int` is dimensionless. `time.sleep(port_number)` type-checks with raw Int but is a bug. `time.sleep(Duration.seconds(5))` makes units explicit at every call site. (Panel vote: 5-0.)

**Why stdlib Tier 2, not prelude.** Instant and Duration require no special syntax, no special desugaring, and no special inference rules. They are nominal types with named methods. The effect system's `Time.Read` and `Time.Sleep` operations reference these types, creating a coupling between compiler effects and stdlib, so the spec fixes these types as part of the effect specification. Not every program uses time operations. (Panel vote: 5-0.)

**Why Date and no DateTime.** An `Instant` is already a point in UTC, so a UTC `DateTime` would hold the same value under a second name, and each signature would have to choose one. `Instant` gets the time-of-day accessors, and `Date` is the one new value: a calendar day with no time. A zone-aware type needs time-zone data and its own panel; v1 has no zone support and reserves no name for it. (Panel vote: 6-0.)

**Why the std.time range starts at 1677-09-22.** An `Int64` count of nanoseconds reaches back to 1677-09-21T00:12:43.145224192Z, part way through a day. If the `Instant` range started there, `instant.date()` could give 1677-09-21, and that date would have no midnight in the range. Starting the `Instant` range at the next whole day keeps `instant.date()` total and gives every `Date` that is in the `Instant` range a midnight. The cost is one range check in `Instant.add` and `Instant.from_epoch_secs`, which panic on overflow anyway. (Panel vote: 5-1; Web/Scripting dissented, to keep the full `Int64` domain for `Instant` and reject only in the parsers.)

**Why Date has its own range, 0001-01-01 to 9999-12-31.** A `Date` is a day count. It needs no nanoseconds, so the `Int64` limit of `Instant` has no cause in `Date`. Real data holds dates outside 1677..2262: the open-ended value 9999-12-31 in contracts and SQL tables, and birth dates before 1677. Python `date`, SQL `DATE` and .NET `DateOnly` all cover 0001..9999, so data from those systems fits a `Date` in both directions. The range stops at 9999 because `Date.parse` reads a 4-digit year and `Display` writes one, so `Date.parse("{d}") == Ok(d)` holds for every `Date` with no new syntax. It starts at 0001, not 0000, so that Blink never writes a date that those systems reject. Every `Instant` still has a `Date`, so `instant.date()` stays total. (Panel vote: 6-0 after a second round; the first round was 4-2. This reopens the Date half of the 5-1 vote above.)

**Why `to_instant` returns a `Result`.** A `Date` outside the `Instant` range has no `Instant` at its midnight. The panic rule is: a panic means arithmetic left the type's own range (`add_days`, `Instant.add`). An `Err` means a valid value has no image in the other type (`to_instant`, as `Date.parse` and `Date.from_ymd` return `Err` for text that names no `Date`). The failing input of `to_instant` is a valid `Date`, often read from data, so a panic would give a program that passes every test with recent dates and stops on the first 9999-12-31 row. The type shows the failure, and the compiler finds each call. Rust's chrono met the same limit: `timestamp_nanos()` panicked outside the `Int64` nanosecond range and was replaced by `timestamp_nanos_opt()`. (Panel vote: 6-0.)

**Why Monday is 0.** `Weekday` is a fieldless enum, and §3.4 gives the first variant the tag 0. Monday is first, as in ISO 8601. A second numbering method would give two numbers for one day; the ISO number is `to_int() + 1`. (Panel vote: 6-0.)

##### Bytes (compiler-known, §10.6)

`Bytes` is a contiguous byte buffer — the binary counterpart to `Str`. Where `Str` guarantees UTF-8 validity, `Bytes` carries no encoding invariant.

```blink
import std.digest.{Sha256}

fn first_four(data: Bytes) -> Bytes {
    data.slice(0, 4)            // a copy
}

fn compute_hash(data: Bytes) -> Sha256 {
    Sha256.of(data)             // pure; see Sha256 below
}

fn encode(s: Str) -> Bytes {
    Bytes.from_str(s)           // UTF-8 bytes
}

fn decode(b: Bytes) -> Result[Str, ConversionError] {
    b.to_str()                  // Err unless valid UTF-8 with no NUL
}
```

`Bytes` is a contiguous buffer. `with_ptr` and `with_mut_ptr` give FFI a `Ptr[U8]` to it. `List[U8]` is a different type and makes no such promise.

| Method | Signature | Notes |
|--------|-----------|-------|
| `len` | `fn(self) -> Int` | Via `Sized` |
| `is_empty` | `fn(self) -> Bool` | Via `Sized` |
| `get` | `fn(self, Int) -> Option[U8]` | Byte at index |
| `slice` | `fn(self, Int, Int) -> Bytes` | Sub-buffer `[start, end)` (copy); clamps (§3.2.1 *Out-of-range indices*) |
| `concat` | `fn(self, Bytes) -> Bytes` | Concatenation |
| `to_str` | `fn(self) -> Result[Str, ConversionError]` | UTF-8 decode; `Err` on bad UTF-8 or a NUL byte |
| `to_hex` | `fn(self) -> Str` | Hex string: lower case, two digits per byte |
| `to_list` | `fn(self) -> List[U8]` | Convert to list |
| `from_str` | `fn(Str) -> Bytes` | UTF-8 encode |
| `from_list` | `fn(List[U8]) -> Bytes` | From list |
| `new` | `fn() -> Bytes` | Empty buffer, `len == 0` |
| `zeroed` | `fn(Int) -> Bytes` | Pre-sized buffer with `len == n`, all zero |
| `read_i16_le` / `read_i16_be` | `fn(self, Int) -> Result[I16, Str]` | Decode 2-byte little/big-endian signed at offset |
| `read_u16_le` / `read_u16_be` | `fn(self, Int) -> Result[U16, Str]` | Decode 2-byte little/big-endian unsigned at offset |
| `read_i32_le` / `read_i32_be` | `fn(self, Int) -> Result[I32, Str]` | Decode 4-byte little/big-endian signed at offset |
| `read_u32_le` / `read_u32_be` | `fn(self, Int) -> Result[U32, Str]` | Decode 4-byte little/big-endian unsigned at offset |
| `read_i64_le` / `read_i64_be` | `fn(self, Int) -> Result[Int, Str]` | Decode 8-byte little/big-endian signed at offset |
| `read_u64_le` / `read_u64_be` | `fn(self, Int) -> Result[U64, Str]` | Decode 8-byte little/big-endian unsigned at offset |
| `set_i16_le` / `set_i16_be` | `fn(mut self, Int, I16) -> Result[(), Str]` | Write 2-byte signed at offset (bounds vs `len`) |
| `set_u16_le` / `set_u16_be` | `fn(mut self, Int, U16) -> Result[(), Str]` | Write 2-byte unsigned at offset (bounds vs `len`) |
| `set_i32_le` / `set_i32_be` | `fn(mut self, Int, I32) -> Result[(), Str]` | Write 4-byte signed at offset (bounds vs `len`) |
| `set_u32_le` / `set_u32_be` | `fn(mut self, Int, U32) -> Result[(), Str]` | Write 4-byte unsigned at offset (bounds vs `len`) |
| `set_i64_le` / `set_i64_be` | `fn(mut self, Int, Int) -> Result[(), Str]` | Write 8-byte signed at offset (bounds vs `len`) |
| `set_u64_le` / `set_u64_be` | `fn(mut self, Int, U64) -> Result[(), Str]` | Write 8-byte unsigned at offset (bounds vs `len`) |
| `set` | `fn(mut self, Int, Int)` | Write the low 8 bits of the value at index; panics when the index is not in `[0, len)` |
| `push` | `fn(mut self, Int)` | Append the low 8 bits of the value as one byte; *grows* |
| `write_i16_le` / `write_i16_be` | `fn(mut self, I16)` | Append 2-byte little/big-endian signed; *grows* |
| `write_u16_le` / `write_u16_be` | `fn(mut self, U16)` | Append 2-byte little/big-endian unsigned; *grows* |
| `write_i32_le` / `write_i32_be` | `fn(mut self, I32)` | Append 4-byte little/big-endian signed; *grows* |
| `write_u32_le` / `write_u32_be` | `fn(mut self, U32)` | Append 4-byte little/big-endian unsigned; *grows* |
| `write_i64_le` / `write_i64_be` | `fn(mut self, Int)` | Append 8-byte little/big-endian signed; *grows* |
| `write_u64_le` / `write_u64_be` | `fn(mut self, U64)` | Append 8-byte little/big-endian unsigned; *grows* |
| `with_ptr` | `fn[R](self, fn(Ptr[U8]) -> R ! _) -> R ! _` | Read-only closure-scoped FFI pin, legal only inside an FFI region (§9.1.1); C must not write through the pointer; forwards the closure's effect row (see §9.1.3) |
| `with_mut_ptr` | `fn[R](mut self, fn(Ptr[U8]) -> R ! _) -> R ! _` | Closure-scoped FFI pin that C may write through, legal only inside an FFI region (§9.1.1); forwards the closure's effect row (see §9.1.3) |

The `set_*_le/be(off, v)` family is the symmetric counterpart of the existing `read_*_le/be(off)` family: it writes at a given offset, requires `off + width <= len` (returns `Err` otherwise — does not grow), and complements the append-only `write_*_le/be(v)` writers. `set_*` and `write_*` are deliberately distinct verbs: `set` writes at a known offset, `write` appends. (Panel decision: [`ffi-struct-construction`](../decisions/ffi-struct-construction.md), Q-α-bytes-offset-API.)

**The name gives the type.** In a `read_*`, `set_*` or `write_*` method, the value has the type that the name states: `u16` is `U16`, `i32` is `I32`, `u64` is `U64`, and `i64` is `Int`. An offset is always an `Int`. So a value that does not fit the width is a compile error, and `Err` from `read_*` or `set_*` has one meaning: the bytes at that offset are not all in the buffer.

```blink
fn put(n: Int) -> Result[(), Str] {
    let mut b = Bytes.zeroed(8)
    b.set_u16_be(0, 65535)?     // OK: the literal is a U16
    b.set_u16_be(7, 1)?         // Err: offset 7 has only one byte left
    b.write_u16_be(70000)       // error[IntLiteralOutOfRange]: 70000 does not fit in U16 (0 to 65535)
    b.set_u64_be(0, -1)?        // error[IntLiteralOutOfRange]: -1 does not fit in U64
    b.set_i64_be(0, -1)?        // OK: eight bytes of ff
    b.write_u16_be(n)           // error[TypeError]: expects U16, got Int
                                //   help: n.to_u16_checked()
    Ok(())
}
```

A length is usually an `Int`. Convert it where it enters or leaves the buffer:

```blink pending
// A 2-byte version, a 2-byte length, then the body.
fn frame(body: Bytes) -> Result[Bytes, Str] {
    let len = body.len().to_u16_checked().map_err(fn(e) { e.message })?   // Err above 65535
    let mut b = Bytes.zeroed(4)
    b.set_u16_be(0, 1)?
    b.set_u16_be(2, len)?
    Ok(b.concat(body))
}

fn body_of(b: Bytes) -> Result[Bytes, Str] {
    let len = b.read_u16_be(2)?.to_int()    // U16 widened to Int, because slice takes Int
    Ok(b.slice(4, 4 + len))
}
```

If the length comes from outside the program, do not write `.to_u16_checked().unwrap()`: a long length then stops the program.

**Laws.** `X` stands for a width and byte order, such as `u16_be`:

- **Round trip.** After `b.set_X(i, v)` gives `Ok`, `b.read_X(i)` is `Ok(v)`, for every `v` of the value type. After `b.write_X(v)`, `b.read_X(n)` is `Ok(v)`, where `n` is the `len` before the write.
- **Signed and unsigned.** `b.read_i64_be(i)` is `b.read_u64_be(i)` with `Int.from_bits` applied to the value (§3.2.3 *Bit patterns*). The same holds for `i32` with `I32.from_bits`, for `i16` with `I16.from_bits`, and for `_le`.

```blink
fn main() {
    let mut b = Bytes.new()
    b.write_i16_be(-2)
    io.println(b.to_hex())                          // fffe
    io.println("{b.read_i16_be(0).unwrap()}")       // -2
    io.println("{b.read_u16_be(0).unwrap()}")       // 65534: the same bytes, read as unsigned
    io.println("{b.read_u16_le(0).unwrap()}")       // 65279: the other byte order
}
```

A did-you-mean help never offers a method that differs from the written name only in sign, width or byte order. Such a method compiles and gives a different number:

```blink
fn first(b: Bytes) -> Result[Int, Str] {
    b.read_i8_be(0)     // error[UnresolvedMethod]: no `did you mean .read_i16_be`, which reads two bytes
}
```

(Panel vote: 4-2, Web and Minimalism dissented: only the `u64` methods use a sized type, and the others keep `Int`. See [integer bit patterns rationale](../decisions/integer-bit-patterns.md).)

**`Bytes` is a value.** `Bytes` is not a shared cell (§3.6 *Shared cells*). A write through one name never shows through another name. This holds for every copy: bind, pass, return, `clone()`, a struct field and a template hole. Every writer (`set`, `set_*`, `push`, `write_*` and `with_mut_ptr`) declares `mut self`, so a call to one needs a mutable root (§3.2.2 *Construction and Mutability*). A call on an immutable root is `error[E0610] MutationRequiresMut`. A `mut self` method on a user type changes its receiver in the same way (§3.6 *Writes Through `mut self`*).

```blink
fn main() ! IO {
    let a = Bytes.zeroed(2)
    let mut b = a
    b.push(5)                           // OK — root `b` is mut
    io.println("{a.len()} {b.len()}")   // 2 3 — `a` is unchanged
    a.push(5)                           // error[E0610] — `a` is not mut
}
```

A method marked *grows* in the table above can change `len` and move the storage of the buffer. §9.1.3.1 forbids a call to such a method inside a pin closure. A new `Bytes` method that can move the storage carries the mark. (Panel vote: 6-0. See [Bytes value semantics rationale](../decisions/bytes-value-semantics.md).)

Bytes implements: `Sized`, `Eq`, `Clone`, `Debug`, `IntoIterator[U8]`.

`==` on two `Bytes`, and on two `Str`, is not constant-time: it can stop at the first byte that differs. To compare a secret, such as a token or a key, use `mac.equal(a, b)` (§3.2.3 *HMAC*).

The `Debug` text of a `Bytes` is the `Bytes` row of *Container Debug Rendering* (§3.6.1): `Bytes.from_str("hi").debug()` is `Bytes(6869)`.

**Why a separate type from `List[U8]`.** `Bytes` is the type for I/O, FFI, and crypto. `List[U8]` makes no contiguous-memory guarantee, so it cannot give FFI a `Ptr[U8]` view. (Panel vote: 5-0.)

**Why Tier 1, not prelude.** `Bytes` is needed by core effects (`FS.Read`, `Net.Connect`, `Crypto.Random`) but not every program does binary I/O. Tier 1 means it ships with the compiler and is version-locked. The API surface should remain minimal in Tier 1; richer operations (base64, compression) belong in higher tiers. (Panel vote: 5-0.)

##### Sha256, Sha512 and Their Hashers (`std.digest`)

`Sha256` is the SHA-256 digest of a byte sequence. It is always 32 bytes. `Sha256State` is a hasher that takes the input in parts. `Sha512` and `Sha512State` are the same for SHA-512, with 64 bytes. The four types are `opaque` (§2.12.2). The output is equal to SHA-256 and SHA-512 as FIPS 180-4 defines them, and `to_hex` writes the same text that `sha256sum` and `sha512sum` print. A digest is a pure function of its input: no function in this subsection has an effect row.

```blink
import std.digest.{Sha256, Sha256State}

fn digest_of(data: Bytes) -> Sha256 {
    Sha256.of(data)
}

fn digest_in_parts(a: Bytes, b: Bytes) -> Str {
    let mut h = Sha256State.new()
    h.update(a)
    h.update(b)
    h.finish().to_hex()
}

fn main() ! IO.Print {
    let d = Sha256.of(Bytes.from_str("abc"))
    io.println(d.to_hex())
    // ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
    let back = Sha256.from_hex(d.to_hex())
    io.println("{back == Some(d)}")     // true
}
```

```blink
import std.digest.{Sha512}

fn main() ! IO.Print {
    let d = Sha512.of(Bytes.from_str("abc"))
    io.println(d.to_hex())
    // ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f
    io.println("{d.to_bytes().len()}")  // 64
}
```

The impls of `Digest` and `DigestWriter[D]` are in the package that defines the types, so `to_hex`, `to_bytes`, `update` and `finish` need no trait import (§3.6 *Impl visibility*). `import std.digest` or the selective import above is enough.

| Function | Signature | Notes |
|----------|-----------|-------|
| `Sha256.of` | `fn(Bytes) -> Sha256` | Digest of the bytes |
| `Sha256.from_hex` | `fn(Str) -> Option[Sha256]` | Exactly 64 lower-case hex digits; else `None` |
| `to_hex` | `fn(self) -> Str` | 64 lower-case hex digits (`Digest`) |
| `to_bytes` | `fn(self) -> Bytes` | A new 32-byte buffer (`Digest`) |
| `Sha256State.new` | `fn() -> Sha256State` | A hasher that has read no input |
| `update` | `fn(mut self, Bytes)` | Add bytes to the input (`DigestWriter`) |
| `finish` | `fn(self) -> Sha256` | Digest of all input so far (`DigestWriter[Sha256]`) |

`Sha512.of`, `Sha512.from_hex` and `Sha512State.new` are the same for `Sha512`. `Sha512.from_hex` takes exactly 128 lower-case hex digits, `to_bytes` gives 64 bytes, and `finish` on a `Sha512State` gives a `Sha512`. The rules and laws below hold for `Sha512`, with 64 bytes and 128 digits in place of 32 and 64.

`DigestWriter[D]` has a type parameter, the digest that `finish` gives. `Sha256State` implements `DigestWriter[Sha256]` and `Sha512State` implements `DigestWriter[Sha512]`; the MAC hashers of `std.mac` implement it too (§3.2.3 *HMAC*). So one generic function feeds each hasher:

```blink
import std.digest.{DigestWriter, Sha256, Sha256State, Sha512, Sha512State}

fn feed_all[D, W: DigestWriter[D]](mut w: W, parts: List[Bytes]) -> D {
    for p in parts { w.update(p) }
    w.finish()
}

fn main() ! IO.Print {
    let parts = [Bytes.from_str("a"), Bytes.from_str("bc")]
    let d256: Sha256 = feed_all(Sha256State.new(), parts)
    let d512: Sha512 = feed_all(Sha512State.new(), parts)
    io.println("{d256 == Sha256.of(Bytes.from_str("abc"))}")    // true
    io.println("{d512 == Sha512.of(Bytes.from_str("abc"))}")    // true
}
```

The list of `Digest` methods is closed: it has no `len`, no `algorithm` and no `Display`. `Sha256.of`, `Sha256.from_hex` and `finish` are the only ways to make a `Sha256`; there is no `from_bytes`. Every `Sha256.<fn>` returns a `Sha256`, or an `Option[Sha256]`. `Sha256` implements `Eq`, `Clone` and `Debug`. It does not implement `Display`, `Hash` or `Ord`. `==` on a `Sha256` is not constant-time: use it only where timing does not matter.

**Laws.** For every `d: Sha256`, every `s: Str` that `Sha256.from_hex` accepts and all `a: Bytes` and `b: Bytes`:

- `d.to_bytes().len() == 32`
- `d.to_hex()` is 64 lower-case hex digits
- `Sha256.from_hex(d.to_hex())` gives `Some(d)`
- `Sha256.from_hex(s)` gives `Some(x)` with `x.to_hex() == s`
- `Sha256.from_hex` gives `None` for a `Str` with an upper-case digit
- `Sha256State.new()`, then `update(a)`, then `update(b)`, then `finish()` gives `Sha256.of(a.concat(b))`

`finish` does not consume the hasher and does not reset it. A second call gives the same digest, and a later `update` adds to the same input. The cost of one `update` and the size of the hasher do not depend on the total input length.

`Sha256State` is a value, not a shared cell (§3.6 *Shared cells*). `let h2 = h` makes an independent copy:

```blink
fn copy_demo() ! IO.Print {
    let mut h = Sha256State.new()
    h.update(Bytes.from_str("ab"))
    let h2 = h                          // copy
    h.update(Bytes.from_str("c"))
    let abc = Sha256.of(Bytes.from_str("abc"))
    let ab = Sha256.of(Bytes.from_str("ab"))
    io.println("{h.finish() == abc}")   // true
    io.println("{h2.finish() == ab}")   // true
}
```

An argument is a copy too. `feed_all` above feeds its own hasher, and the caller's hasher stays as it was before the call:

```blink
import std.digest.{DigestWriter, Sha256, Sha256State}

fn feed_all[D, W: DigestWriter[D]](mut w: W, parts: List[Bytes]) -> D {
    for p in parts { w.update(p) }
    w.finish()
}

fn main() ! IO.Print {
    let mut h = Sha256State.new()
    h.update(Bytes.from_str("ab"))
    let d: Sha256 = feed_all(h, [Bytes.from_str("c")])
    io.println("{d == Sha256.of(Bytes.from_str("abc"))}")             // true
    io.println("{h.finish() == Sha256.of(Bytes.from_str("ab"))}")     // true
}
```

`Hash` is for container keys and has a seed for each process (§3.6 *Hash Contract and Seeding*). A `Sha256` is not a `Hash` key; it is a stable digest.

**Help texts.** A wrong name or type gets a fix that names the right form. The codes are the existing ones.

| Wrote | Code | Help |
|-------|------|------|
| `Sha256.new()` | E0504 | `Sha256State.new()` makes a hasher; `Sha256.of(data)` hashes in one call |
| `digest.sha256(data)` | E0504 | `Sha256.of(data)` |
| `import std.sha256` | E1200 | `import std.digest` |
| a `Sha256` where `Bytes` is expected | type mismatch | `.to_bytes()` |
| `h.update(x)` with `let h = Sha256State.new()` | E0610 | declare the hasher with `let mut` |
| `crypto.hash(data)` | E0505 | `Sha256.of(data)` in `std.digest`; a digest needs no effect |
| `Sha512.new()` | E0504 | `Sha512State.new()` makes a hasher; `Sha512.of(data)` hashes in one call |

**Why one module with named algorithms.** The module is `std.digest`. There is no `std.crypto`, no `std.hash` and no algorithm named by a string, so a wrong algorithm name cannot compile. `Crypto.Hash` (§4.3) stays in the effect list with no operations; plain digests do not use it. (Panel vote: 6-0.) `Sha512` and `Sha512State` came later, for HMAC-SHA-512 and for protocols that name SHA-512. (Panel vote: 5-1; Minimalism dissented, for SHA-256 only.)

**Why an opaque `Sha256` and not `Bytes`.** A `Bytes` value has any length and any content. A `Sha256` has 32 bytes by construction, so a signature that takes one needs no length check. A `Sha256` cannot be built from arbitrary bytes, so a function that returns one has computed it or parsed it. (Panel vote: 5-1; Minimalism dissented, for `Bytes`.)

**Why `Sha256State` is a value.** A hasher that copies on bind has the same rule as `Bytes`, and a copy can fork a running hash. (Panel vote: 5-1; Minimalism dissented, for no hasher now.)

**Why `Sha256.of`.** One call form for the one-shot case, type-scoped and without a trait or an import beyond the type. (Panel vote: 5-1; Minimalism voted for a free function and asked that the vote count for this form once the opaque type won. The type names `Sha256` and `Sha256State`: 6-0.)

**Why `update` and `finish` are `DigestWriter` methods.** The panel did not vote on trait names. The names `Digest` and `DigestWriter` come from the PLT and DevOps proposals. See [SHA-256 in std rationale](../decisions/sha256-std.md).

**Why `DigestWriter[D]`.** With the digest as a type parameter, `finish` gives `Sha256`, `Sha512` or a MAC tag, and one generic function serves each hasher. (Panel vote: 6-0.) See [crypto MAC and password hashing rationale](../decisions/crypto-mac-password.md).

##### HMAC (`std.mac`)

`std.mac` computes and checks message authentication codes: HMAC with SHA-256 or SHA-512, as RFC 2104 defines it. A tag proves that the sender of a message holds the key. `HmacKey`, `HmacSha256`, `HmacSha512`, `HmacSha256State` and `HmacSha512State` are `opaque` (§2.12.2). A MAC is a pure function of the key and the input; only `HmacKey.generate` has an effect.

```blink
import std.mac.{HmacKey, HmacSha256}

fn sign(key: HmacKey, body: Bytes) -> Str {
    HmacSha256.of(key, body).to_hex()
}

fn check_webhook(key: HmacKey, body: Bytes, header: Str) -> Bool {
    match HmacSha256.from_hex(header) {
        Some(got) => HmacSha256.of(key, body).verify(got)
        None => false
    }
}

fn main() ! IO.Print {
    let key = HmacKey.from_bytes(Bytes.from_str("key"))
    let body = Bytes.from_str("The quick brown fox jumps over the lazy dog")
    io.println(sign(key, body))
    // f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8
    io.println("{check_webhook(key, body, sign(key, body))}")    // true
    io.println("{check_webhook(key, body, "f7bc")}")             // false
    io.println("{HmacSha256.of(key, body).debug()}")             // HmacSha256(..)
}
```

To check a tag that comes in as text, parse it with `from_hex` or `from_bytes`, then call `verify`. This is the only form of the check.

| Function | Signature | Notes |
|----------|-----------|-------|
| `HmacKey.from_bytes` | `fn(Bytes) -> HmacKey` | A key of any length, 0 included |
| `HmacKey.generate` | `fn() -> HmacKey ! Crypto.Random` | 32 bytes from `crypto.random_bytes` (§4.4.12) |
| `HmacSha256.of` | `fn(HmacKey, Bytes) -> HmacSha256` | Tag of the bytes under the key |
| `HmacSha256.from_hex` | `fn(Str) -> Option[HmacSha256]` | Exactly 64 lower-case hex digits; else `None` |
| `HmacSha256.from_bytes` | `fn(Bytes) -> Option[HmacSha256]` | Exactly 32 bytes; else `None` |
| `verify` | `fn(self, HmacSha256) -> Bool` | `true` when the two tags are equal; constant-time |
| `to_hex` | `fn(self) -> Str` | 64 lower-case hex digits (`Digest`) |
| `to_bytes` | `fn(self) -> Bytes` | A new 32-byte buffer (`Digest`) |
| `HmacSha256State.new` | `fn(HmacKey) -> HmacSha256State` | A hasher under the key that has read no input |
| `update` | `fn(mut self, Bytes)` | Add bytes to the input (`DigestWriter[HmacSha256]`) |
| `finish` | `fn(self) -> HmacSha256` | Tag of all input so far (`DigestWriter[HmacSha256]`) |
| `mac.equal` | `fn(Bytes, Bytes) -> Bool` | `true` when the two buffers are equal; its time depends only on the two lengths |

`HmacSha512`, `HmacSha512.of`, `HmacSha512.from_hex`, `HmacSha512.from_bytes` and `HmacSha512State` are the same with SHA-512: a tag has 64 bytes and 128 hex digits.

`verify` reads every byte of both tags, so its time does not tell an attacker how many leading bytes match. A tag has no `Eq`, so `==` on two tags does not compile:

```blink
import std.mac.{HmacKey, HmacSha256}

fn same(a: HmacSha256, b: HmacSha256) -> Bool {
    a == b      // error[TypeError]
}
```

```
error[TypeError]: `==` needs `Eq`, and `HmacSha256` does not implement it
 --> src/main.bl:4:5
  |
4 |     a == b
  |     ^^^^^^
  |
  = help: compare a MAC with `.verify(other)`, which runs in constant time: `a.verify(b)`
```

`HmacKey` implements `Clone` and `Debug`; its `Debug` text is `HmacKey(..)`, so a log line does not show the key. It has no `Eq`, no `to_bytes` and no `Display`. The tags implement `Digest`, `Clone` and `Debug`, with `Debug` text `HmacSha256(..)` and `HmacSha512(..)`. A tag does not implement `Eq`, `Display`, `Hash` or `Ord`. `HmacSha256State` and `HmacSha512State` are values with the rules of `Sha256State`: `let s2 = s` makes a copy, and `finish` does not consume the hasher.

A `Bytes` where an `HmacKey` is expected is a type mismatch: `HmacSha256.of(Bytes.from_str("k"), body)` does not compile, and the help is `HmacKey.from_bytes(b)`.

`HmacKey` is the only key type of std in v1, and it is the only type with a `generate`. A key type of std gets a `generate` only by its own line in this spec. No trait gives one to a user type.

`mac.equal` is for secrets that are not tags, such as a session token or an API key:

```blink
import std.mac

fn token_ok(stored: Bytes, sent: Bytes) -> Bool {
    mac.equal(stored, sent)
}

fn main() ! IO.Print {
    let t = Bytes.from_str("s3cr3t")
    io.println("{token_ok(t, Bytes.from_str("s3cr3t"))}")    // true
    io.println("{token_ok(t, Bytes.from_str("s3cr3"))}")     // false
    io.println("{mac.equal(Bytes.new(), Bytes.new())}")      // true
}
```

When the lengths differ, `mac.equal` gives `false`. Its time can tell the two lengths, but not the content.

**Laws.** For every `k: HmacKey`, every tag `t: HmacSha256`, and all `a: Bytes` and `b: Bytes`:

- `HmacSha256.of(k, a)` is HMAC-SHA-256 of `a` under the bytes of `k`, as RFC 2104 defines it; the test cases of RFC 4231 hold
- `t.to_bytes().len() == 32`
- `HmacSha256.from_hex(t.to_hex())` gives `Some(x)`, and `x.verify(t)` is `true`
- `HmacSha256.from_bytes(t.to_bytes())` gives `Some(x)`, and `x.verify(t)` is `true`
- `t.verify(t)` is `true`
- `HmacSha256State.new(k)`, then `update(a)`, then `update(b)`, then `finish()`, gives a tag `x` with `x.verify(HmacSha256.of(k, a.concat(b)))`

The same laws hold for `HmacSha512`, with 64 bytes and RFC 4231 for SHA-512.

**Tag text compare (`MacTagCompare`, W0311).** A tag compared as text skips `verify`, and so loses the constant-time check. W0311 fires on such a compare:

```blink
import std.mac.{HmacKey, HmacSha256}

fn check_webhook(key: HmacKey, body: Bytes, header: Str) -> Bool {
    let expected = HmacSha256.of(key, body).to_hex()
    expected == header      // warning[MacTagCompare]
}
```

```
warning[MacTagCompare]: a MAC tag compared with `==` as text
 --> src/main.bl:5:5
  |
5 |     expected == header
  |     ^^^^^^^^^^^^^^^^^^ `==` can stop at the first byte that differs, and the time it takes tells an attacker how much of a forged tag is correct
  |
  = help: parse the header and use `verify`: `HmacSha256.from_hex(header)`, then `HmacSha256.of(key, body).verify(got)`
```

The warning sees only these forms, in one function body:

- An operand of `==` or `!=` is a call `t.to_hex()` or `t.to_bytes()`, with `t` an `HmacSha256` or an `HmacSha512`. Parentheses around the call do not change this.
- An operand of `==` or `!=` is a name that an immutable `let` binds directly to such a call, as `expected` above.

It does not follow the value through other forms. None of these warns:

```blink
import std.mac.{HmacKey, HmacSha256}

fn hex_of(key: HmacKey, body: Bytes) -> Str {
    HmacSha256.of(key, body).to_hex()
}

fn not_caught(key: HmacKey, body: Bytes, header: Str) -> Bool {
    let t = HmacSha256.of(key, body)
    let a = t.to_hex()
    let b = a                               // a copy of a marked name is not marked
    let d = t.to_hex().to_lower()           // a further method call is not marked
    let e = if header.len() > 0 { t.to_hex() } else { "" }    // an if or match is not marked
    b == header || d == header || e == header || hex_of(key, body) == header
}
```

A name that `let mut` binds is not marked, and a later `let` of the same name binds a new, unmarked name. A value that goes through a call or a return, a field, a collection, a closure body or a pattern of a `match` arm is not marked. So the absence of the warning does not prove a compare safe; the safe form is `verify`. `@allow(MacTagCompare)` on the function silences W0311, as does `W0311 = "off"` under `[lints]` (§4.16.8).

**Help texts.** The codes are the existing ones.

| Wrote | Code | Help |
|-------|------|------|
| `a == b` on two `HmacSha256` | E0300 | compare a MAC with `.verify(other)`, which runs in constant time |
| `a.ct_eq(b)` on two `Bytes` | E0505 | `mac.equal(a, b)` |
| `import std.hmac` | E1200 | `import std.mac` |
| `import std.digest.{HmacSha256}` | E1023 | `import std.mac.{HmacSha256}` |
| a `Bytes` where an `HmacKey` is expected | type mismatch | `HmacKey.from_bytes(b)` |

**Why `verify` and no `Eq` on a tag.** With no `Eq`, the short form `a == b` cannot compile, and the error names the constant-time form. (Panel vote: 6-0.) The help text: 5-1; Minimalism dissented. There is no `verify_hex`: `from_hex` and then `verify` is one form for each input, text or bytes. (Panel vote: 5-1; Web/Scripting dissented, for a one-call check of a header.)

**Why W0311.** A tag that goes out as text is often checked as text, and the type rule does not see a compare of two `Str` values. The warning catches the direct forms. Its scope is small so that it is exact: it has no false positive, and the spec lists what it does not catch. (Panel vote: 5-1; Minimalism dissented, for no warning.)

**Why an opaque `HmacKey`.** A key is not a `Bytes`, so a key and a message cannot change places in a call, and a key does not show in a log. (Panel vote: 6-0.) `HmacKey.generate`: 5-1; Minimalism dissented, for `HmacKey.from_bytes(crypto.random_bytes(32))` only.

**Why `std.mac`.** The module holds the MAC types and `mac.equal`, and no other crypto. (Panel vote: 6-0.) The hashers: 5-1; HMAC-SHA-512: 5-1. `mac.equal`: 6-0. See [crypto MAC and password hashing rationale](../decisions/crypto-mac-password.md).

##### Password Hashes (`std.password`)

`std.password` stores and checks passwords with Argon2id, as RFC 9106 defines it. `PasswordHash` is `opaque` (§2.12.2). Its text form is a PHC string, the format that other stacks store and read.

```blink
import std.password.{PasswordHash}

fn register(pwd: Str) -> Str ! Crypto.Random {
    PasswordHash.new(pwd).to_str()      // store this text
}

fn login(stored: Str, pwd: Str) -> Bool {
    match PasswordHash.parse(stored) {
        Some(h) => h.verify(pwd)
        None => false
    }
}

fn main() ! IO.Print, Crypto.Random {
    let stored = register("hunter2")
    io.println("{login(stored, "hunter2")}")    // true
    io.println("{login(stored, "hunter3")}")    // false
    io.println("{login("not a hash", "hunter2")}")    // false
    io.println("{PasswordHash.parse(stored).unwrap().debug()}")    // PasswordHash(..)
}
```

| Function | Signature | Notes |
|----------|-----------|-------|
| `PasswordHash.new` | `fn(Str) -> PasswordHash ! Crypto.Random` | Hash of the password with a new salt |
| `PasswordHash.parse` | `fn(Str) -> Option[PasswordHash]` | A stored PHC string; else `None` |
| `to_str` | `fn(self) -> Str` | The PHC string to store |
| `verify` | `fn(self, Str) -> Bool` | `true` when the password made this hash |

`PasswordHash.new` takes a 16-byte salt from `crypto.random_bytes` (§4.4.12) and makes a 32-byte hash with `m=19456` (KiB), `t=2` and `p=1`. Two calls with the same password give two different strings. `to_str` gives the form `$argon2id$v=19$m=19456,t=2,p=1$<salt>$<hash>`, with the salt and the hash in base64 with no `=` padding. `verify` is pure. It uses the parameters and the salt in the hash, and it compares the result in constant time.

`parse` accepts each canonical `argon2id` PHC string with `v=19` and with parameters in the ranges of RFC 9106, with three limits: `m` is at most `262144` (256 MiB), `t` is at most `16` and `p` is at most `16`. The limits stop a stored string from making `verify` use a very large amount of memory or time. So a hash that another stack made verifies, also with other parameters:

```blink
import std.password.{PasswordHash}

test "a stored hash from another stack verifies" {
    let s = "$argon2id$v=19$m=19456,t=2,p=1$MDEyMzQ1Njc4OWFiY2RlZg$nUxirfVK2I/vOT6f2ly2wSgjwZ1oqwTLCmrcpDyjicA"
    match PasswordHash.parse(s) {
        Some(h) => {
            assert(h.verify("hunter2"))
            assert(!h.verify("Hunter2"))
            assert_eq(h.to_str(), s)
        }
        None => assert(false)
    }
}

test "other algorithms and forms do not parse" {
    assert(PasswordHash.parse("$argon2i$v=19$m=19456,t=2,p=1$MDEyMzQ1Njc4OWFiY2RlZg$nUxirfVK2I/vOT6f2ly2wSgjwZ1oqwTLCmrcpDyjicA").is_none())
    assert(PasswordHash.parse("$2b$12$abcdefghijklmnopqrstuu5Wb0rG2I0Kp7hW4n9nJ1b7HqL3Qy2e").is_none())
    assert(PasswordHash.parse("$argon2id$v=16$m=19456,t=2,p=1$MDEyMzQ1Njc4OWFiY2RlZg$nUxirfVK2I/vOT6f2ly2wSgjwZ1oqwTLCmrcpDyjicA").is_none())
    assert(PasswordHash.parse("").is_none())
    assert(PasswordHash.parse("$argon2id$v=19$m=262145,t=2,p=1$MDEyMzQ1Njc4OWFiY2RlZg$nUxirfVK2I/vOT6f2ly2wSgjwZ1oqwTLCmrcpDyjicA").is_none())
}
```

`parse` gives `None` for another algorithm (`argon2i`, `argon2d`, bcrypt, scrypt), for another version, for a `keyid` or `data` field, for parameters out of range or above the limits, and for a string that is not canonical: padding, an upper-case name, or parameters in another order.

`PasswordHash` implements `Clone` and `Debug`; its `Debug` text is `PasswordHash(..)`. It does not implement `Eq`, `Display`, `Hash` or `Ord`. To check a password, call `verify`; two hashes of one password are not equal.

There is no way to choose the parameters of a new hash, and there is no `needs_rehash`. A later version of std can raise the parameters of `new`. A stored hash with the old parameters still verifies, because `verify` reads them from the string.

Each call of `new` or `verify` with the parameters of `new` uses 19 MiB of work memory and frees it before it returns. `std.password` needs no system library: a program that imports it builds with no extra package.

**Laws.** For every `pwd: Str`, every `h: PasswordHash` and every `s: Str` that `parse` accepts:

- `PasswordHash.parse(h.to_str())` gives `Some(x)` with `x.to_str() == h.to_str()`
- `PasswordHash.parse(s)` gives `Some(x)` with `x.to_str() == s`
- `PasswordHash.new(pwd).verify(pwd)` is `true`
- The hash in `h.to_str()` equals Argon2id of RFC 9106 for the password, the salt and the parameters in the string

**Help texts.** The codes are the existing ones.

| Wrote | Code | Help |
|-------|------|------|
| `a == b` on two `PasswordHash` | E0300 | check a password with `h.verify(pwd)`; two hashes of one password differ |
| `crypto.argon2(pwd)` | E0505 | `PasswordHash.new(pwd)` in `std.password` |
| `crypto.verify(pwd, stored)` | E0505 | `PasswordHash.parse(stored)`, then `h.verify(pwd)` |
| `import std.argon2` | E1200 | `import std.password` |

**Why Argon2id with these parameters.** Argon2id is the first choice of RFC 9106, and `m=19456`, `t=2`, `p=1` is the minimum that OWASP gives for it. (Panel vote: 5-0; PLT cast no vote on the algorithm.) The salt from `Crypto.Random`: 6-0. The opaque `PasswordHash` with no `Eq`: 6-0.

**Why `parse` returns `Option`.** A stored string is checked once, at the boundary, and `None` has one meaning: this is not a hash that std can verify. (Panel vote: 5-1; DevOps dissented, for a `Result` with a reason.)

**Why no parameter choice and no `needs_rehash`.** One call form makes a hash, so code cannot choose weak parameters. (Panel vote: 6-0.) `needs_rehash`: 5-1; Web/Scripting dissented, for a way to find old hashes. No system library: 6-0; the work memory: 5-1. See [crypto MAC and password hashing rationale](../decisions/crypto-mac-password.md).

##### Numeric Extensions

**F32** (built-in, sized numeric family):

```blink
let x: F32 = 3.14           // the literal is an F32
let y = x * 2.0             // y is an F32
let back: Float = y.to_float()     // widening via From, infallible
```

`F32` is a 32-bit IEEE 754 float. In `@ffi` signatures it maps to C `float`. It joins the existing sized numeric family (`I8`, `I16`, `I32`, `U8`, `U16`, `U32`, `U64`). Widening `F32 → Float` via `From` (infallible). Narrowing `Float → F32` via `TryFrom`: it rounds to the nearest `F32`, and it fails only when the value is out of the `F32` range (§3c.3 *Narrowing Conversions*). A float literal at an `F32` site is an `F32` (§3.2 *Float literal value*). F32 is relevant for GPU interop, ML inference weights, and memory-constrained numerical arrays. (Panel vote: 5-0.)

**Decimal** (`std.decimal`, Tier 2):

```blink
import std.decimal.Decimal

fn calculate_tax(price: Decimal, rate: Decimal) -> Decimal {
    price.mul(rate)
}

let price = Decimal.from_str("19.99")?
let tax_rate = Decimal.from_str("0.0825")?
let tax = calculate_tax(price, tax_rate)    // exact: "1.649175"
```

`Decimal` holds up to 38 decimal digits. It covers financial use cases. Arithmetic via named methods (`.add()`, `.sub()`, `.mul()`, `.div()`) — sealed arithmetic traits are not extended. `Decimal` implements `Eq`, `Ord`, `Display`, `Clone`. Construction: `Decimal.from_str(Str)`, `Decimal.from_int(Int)`, `Decimal.zero()`.

**BigInt** (`std.math`, Tier 2):

```blink
import std.math.BigInt

fn factorial(n: Int) -> BigInt {
    let mut result = BigInt.one()
    let mut i = 2
    while i <= n {
        result = result.mul(BigInt.from(i))
        i = i + 1
    }
    result
}
```

Arbitrary-precision integer. Arithmetic via named methods. `From[Int]` for widening. Needed for cryptography, combinatorics, and scientific computing. Not the default `Int`: `Int` is 64-bit. (Panel vote: 5-0.)

**Why sealed arithmetic is not extended.** The 4-1 sealed decision applies uniformly. `Decimal` and `BigInt` are library types with library implementations, not hardware-mapped primitives. If `Decimal` gets `+`, users rightfully ask why their `Money` newtype cannot. Named methods `.add()`, `.mul()` are usable and maintain the bright-line boundary. (Panel vote: 5-0.)

##### UUID (`std.uuid`, Tier 2)

```blink
import std.uuid.UUID

fn create_user(name: Str) -> User ! DB.Write, Rand {
    let id = UUID.random()      // requires ! Rand
    db.write(t"INSERT INTO users (id, name) VALUES ({id}, {name})")
    User { id: id, name: name }
}

fn lookup(raw_id: Str) -> Result[User, AppError] ! DB.Read {
    let id = UUID.parse(raw_id)?    // validates format
    db.read(t"SELECT * FROM users WHERE id = {id}")
}
```

`to_bytes` returns 16 bytes.

| Method | Signature | Notes |
|--------|-----------|-------|
| `random` | `fn() -> UUID ! Rand` | Random v4 UUID |
| `parse` | `fn(Str) -> Result[UUID, ConversionError]` | Parse canonical format |
| `to_str` | `fn(self) -> Str` | Canonical "8-4-4-4-12" |
| `to_bytes` | `fn(self) -> Bytes` | 16-byte binary |
| `is_nil` | `fn(self) -> Bool` | All zeros check |

UUID implements: `Eq`, `Ord`, `Hash`, `Display`, `Clone`, `Debug`, `Serialize`, `Deserialize`.

**Why a nominal type, not Str.** UUID is 128 bits, not 36 characters. A `Str` has no binary form. A distinct type prevents confusion: `fn get_user(id: UUID)` is self-documenting; `fn get_user(id: Str)` is ambiguous. `UUID.parse()` validates once and carries the proof in the type. (Panel vote: 5-0.)

**Why `UUID.random()` requires `! Rand`.** UUID v4 generation needs entropy. This integrates naturally with the effect system — in tests, `with mock_rand(42).as_handler() { UUID.random() }` gives deterministic UUIDs. Parsing is pure: `UUID.parse(str)` returns `Result[UUID, ConversionError]` with no effect. (Panel vote: 5-0.)

##### Type Classification Summary

| Type | Location | Tier | Prelude | Rationale |
|------|----------|------|---------|-----------|
| `Instant` | `std.time` | 2 | No | Effect return type, opaque, nanosecond precision |
| `Duration` | `std.time` | 2 | No | Effect parameter type, named constructors eliminate unit confusion |
| `Date`, `Weekday` | `std.time` | 2 | No | Calendar day with no time or zone; day of the week as a fieldless enum |
| `Bytes` | `std.bytes` | 1 | No | Contiguous binary buffer for I/O, FFI, crypto |
| `F32` | built-in | — | Yes | Sized numeric alongside I8–U64; `@ffi` maps it to C `float` |
| `Decimal` | `std.decimal` | 2 | No | Exact decimal (38 digits) for financial arithmetic |
| `BigInt` | `std.math` | 2 | No | Arbitrary-precision integer for crypto/scientific |
| `UUID` | `std.uuid` | 2 | No | 128-bit identity type, Rand effect integration |

##### Sized Integer Types

Blink provides a family of fixed-width integer types alongside the default `Int`. These are first-class nominal types -- not refinements of `Int`, not aliases, not newtypes. A `U8` has a different value range than an `Int`: 8 bits instead of 64 bits. Different widths have different overflow boundaries and different bitwise semantics.

**Type table:**

| Type | Width | Range | C Type (`@ffi` mapping) | Signed |
|------|-------|-------|--------|--------|
| `I8` | 8-bit | -128 to 127 | `int8_t` | Yes |
| `I16` | 16-bit | -32,768 to 32,767 | `int16_t` | Yes |
| `I32` | 32-bit | -2,147,483,648 to 2,147,483,647 | `int32_t` | Yes |
| `Int` | 64-bit | -2^63 to 2^63-1 | `int64_t` | Yes |
| `U8` | 8-bit | 0 to 255 | `uint8_t` | No |
| `U16` | 16-bit | 0 to 65,535 | `uint16_t` | No |
| `U32` | 32-bit | 0 to 4,294,967,295 | `uint32_t` | No |
| `U64` | 64-bit | 0 to 2^64-1 | `uint64_t` | No |

In `@ffi` signatures, each sized type maps to the C type in the table. (Panel vote: 5-0.)

**Why not just `Int` everywhere.** `Int` (64-bit) is the default and covers most use cases. Sized types exist for two reasons: (1) C FFI -- matching the exact width the foreign function expects; (2) domain semantics -- a byte is 0-255, not -2^63 to 2^63-1. Use `Int` unless you have a specific reason not to. (Panel vote: 3-1-1, Web dissented wanting refinement types, AI/ML dissented wanting FFI-only.)

**Overflow behavior:**

Arithmetic overflow is checked by default. An operation that exceeds the type's range panics at runtime with a descriptive message. In a const context (§2.21), an overflow is `ConstEvalPanic` (E0546), because the compiler evaluates the expression. Anywhere else, the program panics at run time; when the operands are only literals and the result always overflows, the compiler also gives the warning `LiteralArithmeticOverflow` (W0708, §3.6, *Literal arithmetic overflow*). A zero divisor is not overflow: in a const context it is a compile error (§2.21, *Const Evaluation Must Succeed*), and elsewhere it panics at run time (§3.6, *Integer Division*). The remainder `%` never exceeds the range, so for a signed type `MIN % -1` is 0 and does not panic (§3.6, *Integer Division*).

```blink
let x: U8 = 255
let y = x + 1               // RUNTIME PANIC: U8 overflow in addition (255 + 1)

let bad: I8 = 127 + 1       // RUNTIME PANIC: I8 overflow in addition (127 + 1 = 128, max 127); warning[LiteralArithmeticOverflow]
```

For intentional modular arithmetic, use the explicit wrapping methods:

```blink
let x: U8 = 255
let y = x.wrapping_add(1)   // y == 0 (wraps around)

let a: I8 = 127
let b = a.wrapping_add(1)   // b == -128 (wraps around)
```

**Why checked by default.** Silent overflow is the source of countless security vulnerabilities and subtle bugs. The wrapping methods make modular arithmetic opt-in and visible -- the intent is clear in the source code. Performance-sensitive inner loops can use wrapping methods where profiling shows the checks matter; everywhere else, the safety net catches bugs. (Panel vote: 3-2, Web/AI dissented wanting panic-always with no wrapping escape hatch.)

**Bitwise operations:**

Bitwise operators are available on all integer types (`Int`, `I8`, `I16`, `I32`, `U8`, `U16`, `U32`, `U64`). They are *not* available on `Float`, `Bool`, or `Str`.

| Expression | Desugars to | Trait | Description |
|------------|-------------|-------|-------------|
| `a & b` | `BitAnd.bit_and(a, b)` | `BitAnd` | Bitwise AND |
| `a \| b` | `BitOr.bit_or(a, b)` | `BitOr` | Bitwise OR |
| `a ^ b` | `BitXor.bit_xor(a, b)` | `BitXor` | Bitwise XOR |
| `a << b` | `Shl.shl(a, b)` | `Shl` | Left shift |
| `a >> b` | `Shr.shr(a, b)` | `Shr` | Right shift (arithmetic for signed, logical for unsigned) |
| `~a` | `BitNot.bit_not(a)` | `BitNot` | Bitwise NOT (complement) |

Bitwise traits are **sealed** to integer types, following the same pattern as arithmetic traits (§3.6). Shift amounts are `U32` (matching the underlying C shift semantics). Shifting by more than the bit width is a runtime panic.

```blink
trait BitAnd {
    fn bit_and(self, other: Self) -> Self
}

trait BitOr {
    fn bit_or(self, other: Self) -> Self
}

trait BitXor {
    fn bit_xor(self, other: Self) -> Self
}

trait Shl {
    fn shl(self, amount: U32) -> Self
}

trait Shr {
    fn shr(self, amount: U32) -> Self
}

trait BitNot {
    fn bit_not(self) -> Self
}
```

The decision to use operators, not named methods, had a panel vote of 4-1. AI/ML dissented and wanted named methods.

**Precedence:** Bitwise operators and shifts bind *tighter* than comparison operators, so `flags & 0x0F == 0` means `(flags & 0x0F) == 0`. A shift and each bitwise operator form a separate group. Mixing two groups, or a group with arithmetic, needs parentheses (§2.19 *Integer Operator Groups*):

```blink
let low_clear = flags & 0x0F == 0    // OK: (flags & 0x0F) == 0; fmt prints the parentheses
let word = (hi << 8) | lo            // OK
let bad = hi << 8 | lo               // error[MixedOperatorPrecedence] (E1127)
```

**`Bool` operands.** `&`, `|` and `^` take integer operands only. `(a == 0) & (b == 0)` is a type error, and its `help:` line names `&&` (or `||` for `|`).

**Standard methods on sized integer types:**

All sized integer types support the following methods (in addition to arithmetic trait impls and conversion methods documented in §3c.3):

| Method | Signature | Notes |
|--------|-----------|-------|
| `abs` | `fn(self) -> Self` | Panics on min value for signed types (e.g., `I8(-128).abs()`). No-op on unsigned types |
| `min` | `fn(self, Self) -> Self` | Returns the smaller of two values |
| `max` | `fn(self, Self) -> Self` | Returns the larger of two values |
| `pow` | `fn(self, U32) -> Self` | Integer exponentiation. Panics on overflow |
| `clamp` | `fn(self, Self, Self) -> Self` | Clamp value to `[min, max]` range. Panics if `min > max` |

Wrapping arithmetic methods for intentional modular arithmetic:

| Method | Signature | Notes |
|--------|-----------|-------|
| `wrapping_add` | `fn(self, Self) -> Self` | Modular addition (wraps on overflow) |
| `wrapping_sub` | `fn(self, Self) -> Self` | Modular subtraction (wraps on underflow) |
| `wrapping_mul` | `fn(self, Self) -> Self` | Modular multiplication (wraps on overflow) |

```blink
let x: I32 = -42
let a = x.abs()              // 42
let b = x.min(0)             // -42
let c = x.max(0)             // 0
let d = x.clamp(-10, 10)     // -10
let e: U8 = 2
let f = e.pow(8)             // RUNTIME PANIC: U8 overflow (256 > 255)
let g = e.pow(7)             // 128
```

**Bit patterns:**

Each signed integer type has a pair of methods that keep the bits and change the type to the unsigned type of the same width, and back. They need no import.

| Type | `to_bits` | `from_bits` (static) |
|------|-----------|----------------------|
| `Int` | `fn(self) -> U64` | `fn(U64) -> Int` |
| `I32` | `fn(self) -> U32` | `fn(U32) -> I32` |
| `I16` | `fn(self) -> U16` | `fn(U16) -> I16` |
| `I8` | `fn(self) -> U8` | `fn(U8) -> I8` |

Both are total: they never fail and never panic. The unsigned types have neither, because an unsigned value is already its bit pattern. `Float` and `F32` have the same pair (§3.6 *Built-in Float Methods*).

```blink
fn main() {
    let u = (-1).to_bits()                      // U64: 18446744073709551615
    assert(u == 0xFFFF_FFFF_FFFF_FFFF)
    assert(Int.from_bits(u) == -1)
    assert(u.to_int_checked().is_err())         // the value does not fit in Int
    assert((5).to_bits() == 5)                  // zero and above: the same number

    let i: I32 = -1
    assert(i.to_bits() == 0xFFFF_FFFF)          // U32: 32 bits set
    assert(i.to_int().to_bits() == u)           // U64: widened first, so 64 bits set
}
```

```blink
fn f(u: U64) {
    let c = u.to_bits()     // error[UnresolvedMethod]: a U64 is already its bit pattern
}
```

`to_bits` is not a conversion and has no `From` impl. To convert the value, use the checked method, such as `u.to_int_checked()` (§3c.3).

**Laws.** For every `x: Int` and `u: U64` (and the same for the other three pairs):

- **Round trip.** `Int.from_bits(x.to_bits()) == x`, and `Int.from_bits(u).to_bits() == u`.
- **Same bits, same result.** `to_bits` gives the same answer before or after `wrapping_add`, `wrapping_sub`, `wrapping_mul`, `&`, `|`, `^`, `~` and `<<`. For example, `x.wrapping_add(y).to_bits() == x.to_bits().wrapping_add(y.to_bits())`.
- **Different number, different result.** That is not true of `>>`, `<`, `/` and `%`, which read the sign. `-1 >> 1` is `-1`, but `(-1).to_bits() >> 1` is `9223372036854775807`. `-1 < 0` is `true`, but no `U64` is below 0.

**Low bits.** No method drops bits to make a value fit. Mask the value, then convert it. The mask makes the `unwrap` safe:

```blink
fn main() {
    let n = 300
    let low = (n & 0xFF).to_u8_checked().unwrap()   // U8: 44
    let bad = n.to_u8_checked()                     // Err: 300 does not fit in U8
}
```

**Hash and cipher words.** Hold them as `U32` or `U64`, not as `Int`. On an unsigned type `>>` shifts in zeros, and `wrapping_add` adds modulo 2^32 or 2^64. The `Bytes` methods read and write these types, so the code needs no conversion:

```blink
fn rotr(x: U64, n: U32) -> U64 { (x >> n) | (x << (64 - n)) }

fn mix(block: Bytes, off: Int) -> Result[Bytes, Str] {
    let x = block.read_u64_be(off)?                 // U64
    let s = rotr(x, 1) ^ rotr(x, 8) ^ (x >> 7)
    let mut out = Bytes.new()
    out.write_u64_be(x.wrapping_add(s))
    Ok(out)
}
```

(Panel vote: 6-0. See [integer bit patterns rationale](../decisions/integer-bit-patterns.md).)

**Literal syntax:**

The text of a literal (`0xFF`, `1_000`, `1e-7`) follows the grammar in §2.4.4. Integer literals have no suffix syntax. The type is determined by context: the expected type from a variable annotation, function parameter, or surrounding expression. When no context is available, an unadorned integer literal defaults to `Int`.

```blink
let byte: U8 = 255       // OK: 255 fits in U8
let bad: U8 = 300        // error[IntLiteralOutOfRange]: 300 does not fit in U8 (0 to 255)
let x = 42               // type is Int (default)

fn process(val: U8) { }
process(200)              // OK: literal 200 fits in U8
process(300)              // error[IntLiteralOutOfRange]: 300 does not fit in U8 (0 to 255)
```

**Integer literal range.** An integer literal stands for the exact integer that its digits spell, in every base that the literal grammar allows (decimal, `0x`, `0b` and `0o`; §2.4.4). A literal in any base is a value, never a bit pattern. The literal gets its type at the literal: the expected type at that point, or `Int` when there is none. The expected type of the call reaches the type variables of its result type before the arguments are checked. When the literal is checked against a type variable that nothing has solved yet, that variable becomes `Int`. The value must be in the range of the literal's type (*Type table* above). If it is not, the compiler gives `error[IntLiteralOutOfRange]` (E0318) at the literal. E0318 is the same for every integer type, and no `@allow` or `[lints]` setting turns it off.

- **No expected type.** The message says that the literal has the default type `Int`. When the value fits in `U64`, a `help:` offers an annotation, such as `let x: U64 = ...`. When the value is above the `U64` maximum (2^64-1), the message says that no integer type holds the value, and there is no `help:`. A literal that is checked against a type variable that nothing has solved has no expected type. It gets this message, in a generic call (`id(n)`), a constructor (`Some(n)`), a list literal (`[1, n]`) and a push to a list whose element type is open. A message with a range, such as `does not fit in U8 (0 to 255)`, is only for a type that the program wrote. The `help:` names the repair that reaches the variable (§3.4). For every generic call, that is an explicit type-argument list (§3.4 *Explicit Type Application*). For a constructor, a list literal or a push, it is an annotation on the binding. When the callee has more type parameters than the literal reaches, there is no `help:`. After E0318, the compiler gives no other error for the same literal.
- **Negative literals.** One unary `-` directly before an integer literal, with optional parentheses, makes one *negative literal*. Its value is the negated value of the literal. The check reads the expression as written, as W0704 and W0706 do (§3.6):
  ```
  N ::= "-" L | "(" N ")"
  L ::= INT_LIT | "(" L ")"
  ```
  `-128`, `(-128)` and `-(128)` match. `-(-5)`, `-(1 + 2)` and `-x` do not match: each is a call to `Neg` (§3.6). Under a signed type, the range check uses the negative value, so `let b: I8 = -128` is valid, and `-9223372036854775808` is the `Int` minimum. Under an unsigned type, every negative literal is E0318, whatever its value, `-0` included. The error has the note `unsigned types hold no negative values`. `-x` on an unsigned value keeps the `Neg` error.
- **Operator operands.** For `+ - * / % & | ^ == != < <= > >=`, a literal operand (a negative literal included), or a *literal tree*, takes the type of the other operand, on either side. An integer literal takes an integer type, and a float literal takes `Float` or `F32` (*Float literal value* below). A literal tree is `K` in §3.6 *Literal arithmetic overflow*: literals, parentheses, unary `-`, and the operators `+ - * / % & | ^ << >>`. A float literal can stand in `K` where an integer literal stands. `& | ^ << >>` take integer operands only (*Bitwise operations* above), so a float tree uses `+ - * / %`. A tree with a name or a call in it is not a literal tree. The checker finds the type of the other operand first, then checks the whole tree against that type, so each literal in the tree takes it. Unary `-` over a tree passes the type to the tree. A comparison passes the type of the other operand to the tree, but it gives `Bool`, so an expected type does not reach its operands. When an expected numeric type `T` reaches one of `+ - * / % & | ^`, whose type is `T`×`T`→`T`, both operands are checked against `T`. When both operands are literals or literal trees and no type reaches them, both are `Int` when every literal is an integer literal, and `Float` when every literal is a float literal. A tree with both kinds, such as `1 + 0.5`, stays the `Int` + `Float` type error. An integer literal never takes a float type, and a float literal never takes an integer type: each mismatch is `error[TypeError]` (E0300) at that literal, so `x * 2` and `x * (1 + 0.5)` with `x: F32` are errors at `2` and at `1`. When the type is a type variable that nothing has solved yet and the literal or tree is an integer one, the variable becomes `Int`. The right operand of `<<` and `>>`, a literal or a literal tree, is `U32`, and the left operand gets the expected type, if there is one; inside a literal tree, the left operand of a shift gets the type of the tree. Only a literal or a literal tree takes the type of the other operand. A name never does: after `let y = 2.0`, `y` is a `Float`, and `x * y` with `x: F32` is `error[TypeError]` (E0300). When the name is a binding `let y = <float literal>` with no annotation, the error has a help that names the annotation, `let y: F32 = 2.0`. This list is the only statement of operator positions for a literal or a literal tree; other sections refer to it.
- **A literal tree that does not fit.** The range check applies to each literal in the tree, at the type the tree takes. A literal that does not fit is E0318 at that literal. When every literal fits but an operation overflows, the program compiles, gives W0708 (§3.6), and panics at run time, as `let bad: I8 = 127 + 1` does. In a float tree, a literal that rounds to an infinity at the tree's type is E1138 at that literal (*Float literal value* below).
- **Patterns.** A literal pattern and a literal bound of a range pattern take the type of the scrutinee and follow the same rule. A negative bound under an unsigned scrutinee is E0318.
- **Const contexts.** A literal out of range in a const context (§2.21) is E0318, not `ConstEvalPanic` (E0546), because nothing is evaluated. E0546 is for evaluation that would panic, such as overflow in an operation.

```blink
fn id[T](x: T) -> T { x }
fn show[T](x: T) { }

fn is_sign_negative_bits(x: Float) -> Bool {
    (x.to_bits() & 9223372036854775808) != 0   // OK: both literals are U64
}

fn main() {
    let mask: U64 = 9223372036854775808     // OK: 2^63 fits in U64
    let top: U64 = 1 << 63                  // OK: 1 is U64, 63 is U32
    let sum: U64 = 1 + 2                    // OK: both literals are U64
    let low = -9223372036854775808          // OK: the Int minimum, one negative literal
    let b: I8 = -(128)                      // OK: the same literal as -128

    let big = 9223372036854775808           // error[IntLiteralOutOfRange]: 9223372036854775808 does not fit in Int, the default type
                                            //   help: let big: U64 = 9223372036854775808
    let huge: U64 = 18446744073709551616    // error[IntLiteralOutOfRange]: no integer type holds 18446744073709551616
    let n: U64 = -1                         // error[IntLiteralOutOfRange]: -1 does not fit in U64
                                            //   note: unsigned types hold no negative values
    let z: U8 = -0                          // error[IntLiteralOutOfRange]: -0 is a negative literal
                                            //   note: unsigned types hold no negative values

    let mut xs = []
    xs.push(9223372036854775808)            // error[IntLiteralOutOfRange]: the element type is not known here, so the literal is Int
                                            //   help: let mut xs: List[U64] = []

    let w: U64 = id(9223372036854775808)    // OK: U64 reaches T before the argument is checked
    let y = id(9223372036854775808)         // error[IntLiteralOutOfRange]: 9223372036854775808 does not fit in Int, the default type
                                            //   help: let y = id[U64](9223372036854775808)
    let o = Some(9223372036854775808)       // error[IntLiteralOutOfRange]: 9223372036854775808 does not fit in Int, the default type
                                            //   help: let o: Option[U64] = Some(9223372036854775808)
    show(9223372036854775808)               // error[IntLiteralOutOfRange]: 9223372036854775808 does not fit in Int, the default type
                                            //   help: show[U64](9223372036854775808)

    match mask {
        18446744073709551615 => io.println("max")   // OK: the pattern is U64
        _ => io.println("other")
    }
}
```

```blink
fn trees(x: I8, u: U8, m: U64) -> U64 {
    let a = x + (2 * 3)         // OK: the tree is I8
    let b = x + 2 * 3           // OK: precedence makes 2 * 3 a tree, and it is I8
    let c = (127 + 1) + x       // OK: the tree is I8 on the left side too
                                //   warning[LiteralArithmeticOverflow]; RUNTIME PANIC: I8 overflow in addition
    let d = x + -(2 * 3)        // OK: unary - passes I8 to the tree
    let e = u < (100 + 100)     // OK: the comparison passes U8 to the tree; 200 fits
    let f = u << (1 + 1)        // OK: the amount is a tree of type U32
    let g = m & (1 << 63)       // OK: the tree is U64; 63 is the U32 shift amount
    let h = u + (200 + 100)     // OK: 200 and 100 fit in U8
                                //   warning[LiteralArithmeticOverflow]; RUNTIME PANIC: U8 overflow in addition
    let k = u + (300 - 100)     // error[IntLiteralOutOfRange]: 300 does not fit in U8 (0 to 255)
    let n = 1 + (2 * 3)         // OK: both operands are literal trees and no type reaches them, so Int
    let p = x + (n * 3)         // error[TypeError]: `n` is a name, so (n * 3) is not a literal tree; it is Int
    m
}
```

```blink
fn scale(x: F32) -> F32 {
    let p = x * 2.0             // OK: 2.0 is F32
    let q = 2.0 * x             // OK: 2.0 is F32 on the left side too
    let r = x * (1.0 + 0.5)     // OK: 1.0 and 0.5 are F32, and the sum runs at F32
    let s = x * -2.0            // OK: unary - passes F32 to the literal
    let z = x == 0.5            // OK: Bool; the comparison is at F32
    let t = x == 0.1            // OK: true when x holds the F32 nearest to 0.1
    let y = 2.0                 // OK: Float, the default; a name never takes the type of an operand
    let u = x * y               // error[TypeError]: F32 * Float
                                //   help: let y: F32 = 2.0
    let v = x * 2               // error[TypeError]: 2 is an integer literal, and F32 is not an integer type
    let w = x * (1 + 0.5)       // error[TypeError]: 1 is an integer literal, and F32 is not an integer type
    let b = x * (1.0 + 3.5e38)  // error[FloatLiteralOutOfRange]: `3.5e38` is too large for `F32`
    p + q + r + s
}
```

Each literal in a float tree at `F32` is an `F32`, and each operation in it runs at `F32`. So the tree can give a different value from the same tree at `Float`, narrowed after. In `x * (1.1 + 2.2)` with `x: F32`, the tree is the `F32` sum of the `F32` values nearest to 1.1 and 2.2. That sum is one unit in the last place above `(1.1 + 2.2).to_f32_checked()`.

A literal, or a literal tree, does not wait for a later line to fix its type, as Rust's `{integer}` does. Its type is known at the operation that holds it. For a literal tree in operand position, that operation is the enclosing operator, which has the tree as an operand, and not the root operator of the tree. So the type never leaves a type variable that would need a default (§3.4 *Under-Determined Types*).

The compiler checks the range of each literal at the literal (E0318, *Integer literal range*). It evaluates an expression only in a const context (§2.21), where an overflow is E0546. Other arithmetic is checked at run time by the overflow machinery described above; for arithmetic on literals only, the warning W0708 reports an overflow that always happens (§3.6, *Literal arithmetic overflow*).

**Float literal value.** A float literal gets its type at the literal, as an integer literal does: the expected type at that point, or `Float` when there is none. The type of a float literal is `Float` or `F32`. Its value is the value of that type nearest to the decimal value of its digits, ties to even. This is one rounding, straight from the decimal value to the type: a literal at `F32` is not rounded to `Float` first. A unary `-` before a float literal passes the expected type to the literal. A literal whose value rounds to an infinity at its type is `error[FloatLiteralOutOfRange]` (E1138) at the literal. The message names the type, and the help names the largest finite value of the type (§2.4.4 *Out of range*). A literal whose value rounds to zero or to a subnormal number is not an error. An integer literal never takes a float type.

```blink
let a: F32 = 0.1            // OK: the F32 nearest to 0.1; it renders as 0.1
let b: F32 = 3.5e38         // error[FloatLiteralOutOfRange]: `3.5e38` is too large for `F32`
                            //   help: the largest finite `F32` is 3.4028235e38
let c: F32 = -3.5e38        // error[FloatLiteralOutOfRange]: `3.5e38` is too large for `F32`
let d: F32 = 3.4028235e38   // OK: it rounds to the largest finite F32, not to an infinity
let e: F32 = 1e-50          // OK: 0.0; a value that rounds to zero is not an error
let f: F32 = -0.5           // OK: unary - passes F32 to the literal
let g: F32 = 2              // error[TypeError]: 2 is an integer literal, and F32 is not an integer type
let h = 0.1                 // OK: Float, the default
let k: Float = 0.1          // OK: the Float nearest to 0.1
```

**One rounding or two.** A run-time conversion of the same decimal rounds two times: the literal to `Float`, then the `Float` to `F32` (§3c.3 *Narrowing Conversions*). For a small number of decimals, the two results are one unit in the last place apart: `let a: F32 = 1.000000536441803` and `(1.000000536441803).to_f32_checked()` hold different `F32` values. An `F32` from JSON also rounds two times (§3.6.2 *Built-in Types in JSON*), so it agrees with `to_f32_checked`, not with the literal.

**Why no literal suffixes.** Languages like Rust use `42u8`, `100i32`, etc. Blink omits suffixes because (1) function signatures already provide the context -- `fn process(val: U8)` makes `process(200)` unambiguous; (2) suffixes add visual noise to a language designed for readability; (3) the rare case where disambiguation is needed can use a type annotation: `let x: U8 = 42`. (Panel vote: 4-1, Systems expert preferred constructor syntax `U8(42)`.)

**Why not refinement types.** Sized integers are not `Int @where(self >= 0 && self <= 255)`. A refined `Int` is still an `Int`: it has the 64-bit range and overflow of `Int`. `U8` has an 8-bit range and maps to C `uint8_t` in `@ffi` signatures. The overflow and bitwise semantics also differ by width: `U8(255) + U8(1)` wraps to 0 (with `wrapping_add`), while a refined `Int` would just be 256. These are fundamentally different kinds of types serving different purposes. (Panel vote: 5-0.)

#### §3.2.4 Char Methods

`Char` classifies and converts a codepoint through methods on `Char`. There is no `std.char` module and no free-function form (§3.2, *Stdlib API surface: methods only*). Conversions between `Char`, `Int` and `Str` are in §3c.3 *Char Conversions*.

| Method | Signature | True for |
|--------|-----------|----------|
| `is_ascii` | `fn(self) -> Bool` | Codepoints 0 to 127 (`0..=127`) |
| `is_ascii_digit` | `fn(self) -> Bool` | `'0'..='9'` |
| `is_ascii_alpha` | `fn(self) -> Bool` | `'A'..='Z'` and `'a'..='z'` |
| `is_ascii_alphanumeric` | `fn(self) -> Bool` | `is_ascii_digit` or `is_ascii_alpha` |
| `is_ascii_upper` | `fn(self) -> Bool` | `'A'..='Z'` |
| `is_ascii_lower` | `fn(self) -> Bool` | `'a'..='z'` |
| `is_whitespace` | `fn(self) -> Bool` | The 25 codepoints of the Unicode `White_Space` property (below) |
| `to_digit` | `fn(self, Int) -> Option[Int]` | — (returns the digit value in a radix; see below) |

An `is_ascii_*` method is false for every codepoint above 127. The name says so, because a letter outside ASCII is still a letter: `'É'.is_ascii_upper()` is `false`, and `'é'.is_ascii_alpha()` is `false`.

`is_whitespace` is true for exactly these codepoints, and these are the codepoints that `trim`, `trim_start` and `trim_end` strip (§3.2.1 *Trim, Strip, Pad and Repeat*):

| Codepoints | Names |
|------------|-------|
| U+0009–U+000D | tab, line feed, vertical tab, form feed, carriage return |
| U+0020 | space |
| U+0085 | next line |
| U+00A0 | no-break space |
| U+1680 | Ogham space mark |
| U+2000–U+200A | en quad to hair space (11 codepoints) |
| U+2028 | line separator |
| U+2029 | paragraph separator |
| U+202F | narrow no-break space |
| U+205F | medium mathematical space |
| U+3000 | ideographic space |

There is no `is_ascii_whitespace`.

`c.to_digit(radix)` returns the value of `c` as one digit in base `radix`. `'0'..='9'` have the values 0 to 9, and `'a'..='z'` and `'A'..='Z'` have the values 10 to 35. The result is `Some(value)` when that value is less than `radix`, and `None` otherwise, including for every codepoint outside ASCII. A `radix` outside `2..=36` panics.

```blink
'7'.to_digit(10)     // Some(7)
'f'.to_digit(16)     // Some(15)
'F'.to_digit(16)     // Some(15)
'9'.to_digit(8)      // None
'x'.to_digit(10)     // None
'1'.to_digit(37)     // panics: radix 37 is outside 2..=36
```

```blink
fn digit_sum(s: Str) -> Int {
    let mut total = 0
    for c in s {
        total += c.to_digit(10) ?? 0
    }
    total
}
```

(Panel votes: names and the whitespace set 6-0; `is_ascii_upper`/`is_ascii_lower` 5-1 and `is_ascii` 5-1, Minimalism dissented both times; `to_digit` 6-0.)

#### §3.2.5 Float Rounding

`Float` has three rounding methods. Each takes no argument and returns a `Float`, so the result keeps NaN and the infinities. To get an `Int`, call `.truncate()` on the result (§3c.3).

| Method | Signature | Result |
|--------|-----------|--------|
| `round` | `fn(self) -> Float` | The nearest integer value; a tie goes away from zero (IEEE 754 `roundToIntegralTiesToAway`) |
| `floor` | `fn(self) -> Float` | The largest integer value `<= self` (IEEE 754 `roundToIntegralTowardNegative`) |
| `ceil` | `fn(self) -> Float` | The smallest integer value `>= self` (IEEE 754 `roundToIntegralTowardPositive`) |

NaN, `inf`, `-inf`, `0.0` and `-0.0` come back unchanged.

```blink
2.5.round()          // 3.0
(-2.5).round()       // -3.0
2.4.round()          // 2.0
(-2.1).floor()       // -3.0
2.1.ceil()           // 3.0
let n = 7.6.round().truncate()   // 8 (Int)
```

`round` takes no digit count. To show a `Float` with a fixed number of decimal places, use `display_fixed` (§3.6.1 *Fixed-Decimal and Zero-Padded Forms*), which returns a `Str`. There is no `round_even`, `trunc` or `round(digits)`. (Panel vote: 6-0.)

#### §3.2.6 Float Math

`Float` and `F32` have built-in math methods and constants. They need no import. There are no free math functions: `std.math` holds `BigInt` only, and `std.num` holds no math. Each row covers both types. On `F32`, `Self` is `F32`, each row runs at binary32 width, and no step promotes to `Float`.

| Method | Signature | Result | Exact |
|--------|-----------|--------|-------|
| `abs` | `fn(self) -> Self` | The value with the sign bit cleared, so `(-0.0).abs()` is `0.0` | yes |
| `sqrt` | `fn(self) -> Self` | The square root; `(-0.0).sqrt()` is `-0.0`; a negative value other than `-0.0` gives NaN | yes |
| `min` | `fn(self, Self) -> Self` | The smaller value in the total order (*Float Total Ordering*); a tie returns `self` | yes |
| `max` | `fn(self, Self) -> Self` | The larger value in the total order; a tie returns `self` | yes |
| `clamp` | `fn(self, Self, Self) -> Self` | `self` limited to `[lo, hi]`; a NaN receiver gives NaN; panics if `lo` or `hi` is NaN, or if `lo > hi` | yes |
| `pow` | `fn(self, Self) -> Self` | `self` to the power of the argument, as C99 `pow` | no |
| `exp` | `fn(self) -> Self` | e to the power of `self` | no |
| `ln` | `fn(self) -> Self` | The natural logarithm | no |
| `log2` | `fn(self) -> Self` | The base-2 logarithm | no |
| `log10` | `fn(self) -> Self` | The base-10 logarithm | no |
| `sin`, `cos`, `tan` | `fn(self) -> Self` | The sine, cosine and tangent of an angle in radians | no |
| `asin`, `acos`, `atan` | `fn(self) -> Self` | The inverse sine, cosine and tangent, in radians | no |
| `atan2` | `fn(self, Self) -> Self` | The angle in radians of the point (x, y), where `self` is y and the argument is x | no |
| `is_finite` | `fn(self) -> Bool` | `true` exactly when the value is neither NaN nor infinite | yes |
| `is_infinite` | `fn(self) -> Bool` | `true` exactly when the value is `inf` or `-inf` | yes |

**No panic.** No method in the table panics on a value outside its domain. Each gives the IEEE 754 result: `(-1.0).sqrt()` is NaN, `0.0.ln()` is `-inf`, and `2.0.asin()` is NaN. The only panics are the `clamp` cases in the row above.

**Exact rows and library rows.** The rows marked "yes" give the one correct result, the same on every target. The other rows use the C math library at the width of the type. Their last bit can differ between targets, and between a call that the compiler evaluates at compile time and the same call at run time. `blink build` never changes an IEEE 754 result of a `Float` operation (§7 *CPU Baseline and Accelerated Code*), so the rules for NaN, infinity and `-0.0` hold.

**`min` and `max`.** The two methods use the total order, not the C functions `fmin` and `fmax`. `Float.NAN.max(x)` is NaN, where `fmax(NaN, x)` is `x`. `Float.NAN.min(x)` is `x`, as with `fmin`.

**`clamp`.** `x.clamp(lo, hi)` is not the same as `x.max(lo).min(hi)`. The chain does not panic on bad bounds, and for a NaN receiver it gives `hi`; `clamp` gives NaN.

```blink
let a = 9.0.sqrt()                       // 3.0
let b = (-0.0).sqrt().is_sign_negative() // true: the sign of zero stays
let c = (-1.0).sqrt().is_nan()           // true: no panic
let d = Float.NAN.max(1.0).is_nan()      // true
let e = Float.NAN.min(1.0)               // 1.0
let f = 5.0.clamp(0.0, 1.0)              // 1.0
let g = Float.NAN.clamp(0.0, 1.0).is_nan() // true
let h = 1.0.clamp(2.0, 0.0)              // RUNTIME PANIC: lo > hi
let angle = 1.0.atan2(1.0)               // y.atan2(x)
```

**Classes.** `is_nan`, `is_finite` and `is_infinite` split the value set into three parts: NaN, infinite and finite. Each value is in exactly one part. There is no `is_normal` and no `is_subnormal`: they would split the finite part.

**No `log`, no `Int.sqrt`.** `log` is not a name in the table, because it can mean any of three bases. A call `x.log()` is E0505 `UnresolvedMethod`. The help names `ln`, `log2` and `log10`. `Int` has no math method: `5.sqrt()` is an error, and the code is `5.to_float().sqrt()`.

```
error[UnresolvedMethod]: no method `log` on `Float`
 --> src/main.bl:3:15
   |
 3 |     let y = x.log()
   |               ^^^ `Float` has no method `log`
   |
   = help: use `ln` for the natural logarithm, `log2` for base 2, or `log10` for base 10
```

**Math as a function.** A call `math.sqrt(x)` with no `math` in scope is E0506 `UndefinedVariable`. The help says that `sqrt` is a method and shows `x.sqrt()`. The rule covers each name in the table. The wording of both helps is not fixed; the content is.

```
error[UndefinedVariable]: cannot find `math` in this scope
 --> src/main.bl:3:13
   |
 3 |     let y = math.sqrt(x)
   |             ^^^^ not found in this scope
   |
   = help: `sqrt` is a method on `Float`: write `x.sqrt()`
```

`std.float.fabs` does not exist. It returned `-0.0` for `-0.0`; use `x.abs()`.

**Constants.** `Float` and `F32` have these constants (§2.12.3 *Type-Scoped Declarations*). Each is a `const T.NAME` of the prelude, with no import.

| Name | Value |
|------|-------|
| `PI` | The nearest value to pi (binary64 on `Float`, binary32 on `F32`) |
| `E` | The nearest value to e, in the same way |
| `INF` | Positive infinity |
| `NAN` | A NaN. `Float.NAN == Float.NAN` is `true` in the total order |
| `MAX` | The largest finite value |
| `EPSILON` | The gap between `1.0` and the next larger value: 2^-52 on `Float`, 2^-23 on `F32` |
| `MIN_POSITIVE` | The smallest positive *normal* value (C `DBL_MIN`, `FLT_MIN`); a subnormal value is smaller |

There is no `MIN` and no `NEG_INF`. Write `-Float.MAX` and `-Float.INF`. Constants for `Int` and the sized integers are a separate spec question.

```blink
let big = -Float.MAX
let none = -Float.INF
let tau = 2.0 * Float.PI
let step = 1.0 + Float.EPSILON
```

A comparison `x == Float.NAN` has no lint: in the total order it is `true` for a NaN. To test for NaN, use `x.is_nan()`.

There is no `hypot`. (Panel vote on the method set: 5-1; on `MIN_POSITIVE`: 5-1; on `hypot`: 5-1; on `is_infinite`: 6-0; on `clamp`: 3-3, owner broke tie; on a NaN receiver of `clamp`: 4-2; on a NaN or inverted bound of `clamp`: 5-1; on the `Int` constants: 6-0; on a lint for `x == Float.NAN`: 5-1; on the content of the two helps: 4-2.)

---

### 3.3 Type Inference

Blink uses Hindley-Milner type inference with the following rule: **annotations are required on function signatures, inferred everywhere else.**

```blink
// Function signatures: fully annotated
fn add(a: Int, b: Int) -> Int {
    a + b
}

fn find_user(id: Int) -> Option[User] ! DB {
    db.query_one(t"SELECT * FROM users WHERE id = {id}")
}

// Everything inside a function body: inferred
let x = 42                        // Int
let name = "Alice"                // Str
let names = ["Alice", "Bob"]      // List[Str]
let result = add(1, 2)            // Int
let maybe = names.get(0)          // Option[Str]
let doubled = names.map(fn(n) {   // List[Str]
    "{n}{n}"
})
```

**Why require annotations at function boundaries.** A function signature is a contract. It tells callers what to provide and what to expect. If the signature is inferred from the body, understanding the contract requires reading the implementation -- the exact opposite of locality of reasoning. An AI agent browsing an API surface gets complete type information from signatures alone. A human reviewing a PR reads signatures to understand the change. Inference at the boundary would save a few tokens per function at the cost of making every function opaque.

**A signature parameter with no type.** A parameter of a function signature with no type is `error[E0328] MissingParamType`, at the name of the parameter. The rule covers a fn, a generic fn, a method in an impl or a trait, an `@ffi` fn, an effect operation and a handler clause (§4.7 *Clause signatures*). A closure is an expression, so its parameter may leave the type out. The receiver `self` of a method may leave its type out.

```blink
fn bad(x) -> Int { 1 }                      // error[E0328]: `x` has no type
fn good(x: Int) -> Int { 1 }                // OK
let f: fn(Int) -> Int = fn(x) { x }         // OK: a closure takes the type from its context
effect Ee { effect Op { fn op(x) -> Int } } // error[E0328]: an operation is a signature
```

**Why infer everything else.** Inside a function body, types are implementation detail. `let x: Int = 42` carries no information that the compiler doesn't already know from `42`. Every redundant annotation is a token the AI had to generate and the human has to read. Inference reclaims those tokens for code that matters.

**Bidirectional inference.** Type information flows both forward (from definitions to uses) and backward (from uses to definitions). This handles common patterns without annotation:

```blink fragment
// Forward: type of map's output inferred from closure body
let lengths = names.map(fn(n) { n.len() })   // List[Int]

// Backward: closure param type inferred from map's expected input
let upper = names.map(fn(n) { n.to_upper() }) // n is Str, inferred from List[Str]
```

**Keyword labels are not part of the type.** Declaration-site keyword parameters (see [2.13](02_syntax.md#213-declaration-site-keyword-arguments)) use the `*` marker to separate positional from keyword params, but labels are call-site enforcement only. The function type ignores labels entirely:

```blink
// This function:
fn transfer(amount: Int, *, from: Account, to: Account) -> Result[Transaction, BankError]

// Has type: fn(Int, Account, Account) -> Result[Transaction, BankError]
// The -- and labels are invisible to the type system
```

This means closures, trait implementations, and higher-order functions work without label awareness:

```blink
// A closure assigned to a variable with compatible type
let f: fn(Int, Account, Account) -> Result[Transaction, BankError] = transfer

// Passing as a higher-order function argument
fn apply(op: fn(Int, Account, Account) -> Result[Transaction, BankError]) { ... }
apply(transfer)  // works — labels are erased at the type level
```

Direct call sites enforce labels (the compiler errors if you call `transfer` without `from:` and `to:`). But when a function is passed as a value, labels are erased. This keeps the type system simple — 99% of same-typed-param bugs occur at direct call sites, where labels are enforced.

**Numeric literals.** Unadorned integer literals default to `Int`. Unadorned float literals default to `Float`. If context demands a specific size (e.g., assigning to a `U8` field), the literal is checked against the target type's range at compile time (§3.2 *Integer literal range*, *Float literal value*):

```blink
let port: U16 = 8080        // OK: 8080 fits in U16
let bad: U8 = 300           // error[IntLiteralOutOfRange]: 300 does not fit in U8 (0 to 255)
let w: F32 = 0.25           // OK: the literal is F32
```

#### Divergence and Body Completeness

A block that stands in a **value position** — a function body, an `if`/`match` arm
whose result is used, the tail of a `with`-block, or a block bound by `let` — has a
*tail type*: the type of the value control produces when it reaches the end of the
block. A value-returning `fn(...) -> R` type-checks only when its body's tail type is a
subtype of `R`. This is the ordinary subtyping check; there is no loop-specific rule.

Two facts about the type lattice decide every case:

- **`Never` is a subtype of every type.** `Never` (§3.2) has no values, so a construct
  of type `Never` produces no value and satisfies any expected type.
- **`()` is a subtype only of `()`.** The unit type is ordinary; a block whose tail type
  is `()` satisfies `-> ()` and nothing else.

A construct has type `Never` when it **provably diverges** — control cannot leave it
normally:

- A call whose result type is `Never` — untracked divergence. This covers built-ins such
  as `panic(msg)`, `todo()`, `unreachable()` (§2.20) and `env.exit(code)` (§4.6), and a
  user function declared `-> Never`. The rule reads the callee's declared result type,
  never its name.
- A jump (§2.11 *Jumps* lists where one may stand) or `?`-propagation on the error path,
  in tail position — control leaves the block by another edge.
- A `loop { }` that **no `break` targets** — it runs forever. The search for a targeting
  `break` does not descend into a nested loop (whose `break` targets the inner loop) or
  into a closure body. See §2.11.
- An `if`/`match` all of whose reachable arms diverge.

Every other construct can complete normally and carries its ordinary type. In particular
a `while` or `for` loop always has type `()` — the condition may be false on entry, or
the iterable may be empty or exhaust — and an `if` with no `else` has type `()`. When `R`
is not `()`, such a tail fails the subtype check.

```blink
// Rejected: the loop can finish (n may be <= 0 on entry, or fall through),
// so the body's tail type is (), which is not a subtype of Int.
fn first_hit(n: Int) -> Int {
    while n > 0 {
        if lucky(n) { return 7 }
    }
}   // error[MissingReturn] (E0311)

// Accepted: the tail diverges, so its type is Never <: Int.
fn serve() -> Int {
    loop {
        let req = next_request()
        if req.is_stop() { return req.code() }
    }
}

// Accepted: a trailing value makes the tail an Int.
fn scan(n: Int) -> Int {
    let mut i = n
    while i > 0 {
        if lucky(i) { return i }
        i = i - 1
    }
    0
}

// Accepted: the honest type when "not found" is a real outcome.
fn find(n: Int) -> Option[Int] {
    let mut i = n
    while i > 0 {
        if lucky(i) { return Some(i) }
        i = i - 1
    }
    None
}
```

**Why reject rather than complete the value for you.** The alternatives — accept the
program and return a zero value, or accept it and panic at run time — both make the
program *do something* the author never wrote. That is the pattern already forbidden for
inference (§3.4, *Under-Determined Types*): the compiler does not fabricate a value for a
slot the program left open. Falling off the end of a value-returning function is the same
open slot, reached along a control path instead of through an inference variable, and it
gets the same answer — a compile-time error, not a fabricated value. See
[DECISIONS.md](../DECISIONS.md).

`Never` here is not inference choosing the bottom type for an open slot — which §3.4
forbids. A loop's type is fixed by its own structure (whether a `break` targets it),
decided before it is compared against `R`; the check never *picks* `Never` to make a
program type-check. The same holds for a call: its type is `Never` only when the callee
declares `-> Never`. A call whose result type is still open is not taken to diverge.

```blink
fn fail(msg: Str) -> Never {
    panic("config: {msg}")
}

// Accepted: `fail` returns Never, so the tail diverges and Never <: Int.
fn port(raw: Str) -> Int {
    if raw == "" { return 8080 }
    fail("bad port")
}
```

**error[MissingReturn] (E0311).** Fires when control can reach the end of a block that
must produce a value of type `R` along a path that yields `()` — a fall-through function
body, a value-position `if` without `else`, an arm that completes where a value was
required. The primary line names the cause ("this function can finish without returning a
value of type `R`"); the tail kind (loop, `if`-without-`else`, …) is carried as
diagnostic data, not as a separate error code, so an editor or agent can offer the right
repair from one stable key. The repair named first is the one that always compiles: add a
trailing `return <value>` (or a tail value expression), or — when "no value" is a real
outcome — change the return type to `Option[R]` (§3.7) and yield `None`. When `R` is
`Never`, no value of type `R` exists, so the help names only a diverging tail: a call to
`panic(...)` or `unreachable()`, or a call to a function declared `-> Never`. It does not
offer `Option[R]`. A diverging tail
(a call that returns `Never` such as `panic(...)` or `todo()`, or a `loop` no `break`
targets) is accepted and needs no repair. This
satisfies the Diagnostic Discipline of §3.1: every rejection names a repair that exists.

**`return` with a value.** `return e` checks `e` against the return type of the nearest
enclosing function or closure. This holds for every return type, `()` included. A
mismatch is `TypeError` (E0300), the same fault as for any other return type. In a
function that returns `()`, these stay legal: `return`, `return ()`, `return e` where
`e` has type `()`, and `return e` where `e` has type `Never`. The tail drop (§3.2.2,
*Discarded copies*) applies to the result of the last statement. The operand of
`return` is not a statement result, so the drop never applies to it.

```blink
fn lg() {
    io.println("hi")
}

fn tail() { 5 }                  // OK: the last statement drops its result
fn early() { return 5 }          // error[TypeError] (E0300): Int does not match return type ()
fn typed() -> () { return "s" }  // error[TypeError] (E0300): Str does not match return type ()

fn forward(b: Bool) {
    if b { return lg() }         // OK: lg() has type ()
    if b { return () }           // OK
    if b { return panic("x") }   // OK: the operand has type Never
    return                       // OK
}
```

The help of this E0300 names two repairs, in this order: add `-> T` to the signature, or
drop the value. Dropping the value keeps a call as its own statement: `return save(x)`
becomes `save(x)` and then `return`. When `()` comes from an omitted `-> R` or from an
expected parameter type, the error also points to that place.

A test body has the return type `()` for `return`, with `?` and without `?`
(§2.20 *Error Propagation: `?` in Test Bodies*). So `return`, `return ()` and
`return e` with `e` of type `Never` are legal in a test body, and `return 5` is E0300.
A test body has no signature, so the help of this E0300 does not say to add `-> T`. It
says to drop the value, and to use `assert` or `panic` to make the test fail. The
message says "test body" and `()`.

**Closures.** A closure with an expected function type takes its return type from that
type. A closure with no expected type has the one type on which every `return e` and a
tail that can complete agree, and `()` when there is none.

```blink
fn h(cb: fn(Int) -> ()) { cb(1) }

h(fn(i: Int) { return i })                  // error[TypeError] (E0300): the expected type gives ()
h(fn(i: Int) { i })                         // OK: the tail is dropped

let k = fn() { return 5 }                   // fn() -> Int
let m = fn(b: Bool) { if b { return 5 } }   // error[MissingReturn] (E0311)
let q = fn() { return panic("x") }          // fn() -> ()
```

A `return e` whose operand has type `Never` adds no constraint. A tail that can complete
with `()` after a valued `return` is `MissingReturn` (E0311), as for a named function
with `-> R`. Exits that disagree are `TypeError` (E0300).

---

### 3.4 Algebraic Data Types

Blink uses a single `type` keyword for all user-defined types. The compiler distinguishes sum types (variants) from product types (fields) by structure, not by separate keywords.

#### Product Types (Structs)

A type with only named fields is a product type:

```blink
type User {
    name: Str
    email: Str
    age: Int
}

// Construction
let user = User { name: "Alice", email: "alice@example.com", age: 30 }

// Field access
let name = user.name
```

#### Newtypes

A **newtype** is a struct with exactly one field. It is a new type, distinct from the type of its field:

```blink
type Errno { code: Int }

fn open_failed(rc: Int) -> Result[Int, Errno] {
    Err(Errno { code: rc })
}

fn describe(r: Result[Int, Errno]) -> Str {
    match r {
        Ok(n) => "opened {n}"
        Err(Errno { code }) => "failed with errno {code}"
    }
}

fn main() {
    let e = Errno { code: 5 }
    let n: Int = e.code           // read the field
    let bad: Int = e              // error[TypeError]: declared type Int but got Errno
}
```

A newtype follows the rules of every other struct. Build it with a struct literal (`Errno { code: 5 }`), read it with `e.code`, and take it apart with a struct pattern. `@derive`, JSON and generics work as for any struct. The JSON form of `Errno { code: 2 }` is `{"code":2}`.

There is no implicit conversion between a newtype and its field type, in either direction. A newtype has no operators of its field type. To use the inner value, read the field.

Name the field for what it holds. Use `value` when nothing better fits.

A type alias is not a newtype. `type Errno = Int` gives a second name to `Int`: both names are the same type.

An alias creates no type, so `@derive`, `@where`, `@invariant`, `@ffi.struct` and `@ffi.opaque` are E1110 on it, and `@src`, `@deprecated` and `@allow` stay legal (§11.1 *Annotations on a Type Alias*).

**A cycle of aliases (E0327).** An alias creates no type, so the compiler replaces an alias with its right-hand side until no alias is left. That replacement must end. An alias whose expansion reaches itself is `error[CyclicTypeAlias]` (E0327). The path can go through other aliases, type arguments, tuples, fn types and generic aliases. A struct or enum name stops the walk, because a struct or enum is a type with its own name. To make a type that holds itself, declare a struct or an enum.

```blink
type A = A                       // error[CyclicTypeAlias] (E0327): `A` names `A`
type B = C                       // error[CyclicTypeAlias] (E0327): `B` names `C`
type C = B
type L = List[L]                 // error[CyclicTypeAlias] (E0327): `L` names `L`, inside `List[...]`
type F = fn(Int) -> F            // error[CyclicTypeAlias] (E0327): `F` names `F`
type Pair[T] = (T, T)
type PP = Pair[PP]               // error[CyclicTypeAlias] (E0327): `PP` names `PP`, through the generic alias `Pair`
type G[T] = G[List[T]]           // error[CyclicTypeAlias] (E0327), not E0324 (*Limit on Generic Instances*)
type H[T] = List[H[T]]           // error[CyclicTypeAlias] (E0327), not E0324
```

The check reads the declarations of the aliases. It does not read the type arguments of a use. `type P[X] = List[X]` has no cycle, so `P[P[Int]]` is legal. A struct or enum stops the walk, so a recursive type that goes through one is legal:

```blink
type P[X] = List[X]
let grid: P[P[Int]] = [[1, 2], [3]]   // legal: `P[P[Int]]` is `List[List[Int]]`

type Node { kids: Kids }              // legal: the walk stops at the struct `Node`
type Kids = List[Node]
```

The compiler checks each alias declaration, used or not. `blink check` reports the error.

**One error for each cycle.** The compiler reports one error for each strongly connected component of aliases, not one for each alias. With `type A = (B, C)`, `type B = A` and `type C = A`, the three aliases are one component and give one error. The first alias of the component, in a fixed order, holds the error: the path of its file, then its position in the file. The order does not change between runs, machines or the CLI and the LSP.

**The span.** The primary span is the reference in the right-hand side of that first alias that leads round the cycle. Its label reads "`A` names `B`". For `type A = A`, it reads "`A` names `A`". The other aliases of the cycle get no label. A note lists the chain. It gives every link in a fixed order that starts at the alias with the primary span. It writes the `path:line` of each link. It names each alias by the rule of §10.6 *Names in Diagnostics*, so an alias in another module prints with its module:

```text
error[CyclicTypeAlias] (E0327): type alias `A` expands to itself
 --> a.bl:1:10
1 | type A = geo.B
  |          ^ `A` names `B (geo)`
  = note: the chain is `A` (a.bl:1) -> `B (geo)` (geo.bl:4) -> `A`
```

The `--json` form holds the edge list (`alias`, `names`, `span`), with a span for each edge. An editor can use these spans to mark each alias of the cycle.

**The help.** The help is text only. It has no fix that a tool can apply, because each repair changes what the program means. It has two shapes. The compiler picks the shape from the edges of the cycle. An edge goes through a type constructor when the name it follows sits inside a list, an option, a tuple, a fn type, a generic type or a generic alias. If no edge of the cycle goes through a type constructor, the user did not ask for a recursive type, so the help does not offer a struct. It does not name a type to use, because the compiler does not know which one is right:

```text
error[CyclicTypeAlias] (E0327): type alias `B` expands to itself
 --> b.bl:1:10
1 | type B = C
  |          ^ `B` names `C`
  = note: the chain is `B` (b.bl:1) -> `C` (b.bl:2) -> `B`
  = help: an alias gives a second name to a type; point one alias in the chain at a type that is not in the chain
```

If any edge goes through a type constructor, the user asked for a recursive type. The help writes the struct form whole, with a field name:

```text
error[CyclicTypeAlias] (E0327): type alias `L` expands to itself
 --> l.bl:1:15
1 | type L = List[L]
  |               ^ `L` names `L`, inside `List[...]`
  = note: the chain is `L` (l.bl:1) -> `L`
  = help: an alias creates no type, so it cannot hold itself; to make a recursive type, declare a struct: `type L { items: List[L] }`
```

**Poison.** One rule covers every alias whose right-hand side does not resolve to a type: the alias has the poison type (§6.3.5). A use of the alias gets no second error. This covers:

- each alias in a cycle;
- each alias that leads into a cycle: with `type C = A` and the cycle `A`, `B`, the alias `C` gets no error of its own, because the repair is in the cycle;
- an alias whose right-hand side has another error.

```blink
type A = Nope                 // error[UnknownType] (E0507): at `Nope`, once
fn f(x: A) -> Int { x.len() } // no second error: `x` has the poison type
```

The poison covers only the errors that the alias causes. It does not hide an unrelated error at a use: a wrong argument count in a call that takes `x: A` is still reported. An `impl` on an alias that has the poison type is dropped with no error, and its methods leave method lookup. So this program gives exactly one error, E0327, and it does not reach the C compiler:

```blink
trait Sh { fn n(self) -> Int }
type A = A2
type A2 = A                   // the one error: error[CyclicTypeAlias] (E0327)
impl Sh for A { fn n(self) -> Int { 1 } }   // dropped, no error

fn main() { io.println("x") }
```

A use that misses the dropped impl gets no error either (§3.6 *After an Error in an Impl Header*).

Blink has no tuple structs and no `newtype` keyword. A single-variant enum is an ordinary enum, not a newtype. To wrap a foreign type so that you can write an impl for it, see *Orphan Rule* (§3.6). For why `(T)` is not a 1-tuple, see *No 1-Tuples* (§3.8).

A form from another language gets an error that names the Blink form. No help line offers an enum form:

```blink
type Errno { code: Int }
let e = Errno { code: 5 }

let a = Errno(5)
// error[UndefinedFunction]: `Errno` has no constructor call
//   help: build a value with a struct literal: `Errno { code: 5 }`

let b = e == 2
// error[TypeError]: expected Errno, got Int
//   help: read the field: `e.code == 2`

let c = e.0
// error[NoSuchField]: `Errno` has no field `0`
//   help: the field is `code`: `e.code`
```

```blink
type Errno(Int)
// error[UnexpectedToken]: Blink has no tuple structs
//   help: write `type Errno { code: Int }`
```

When the type has more than one field, the help for the first error writes every field with a placeholder.

#### Sum Types (Enums)

A type with variants is a sum type. Variants can carry data or be unit-like:

```blink
type Color {
    Red
    Green
    Blue
    Custom(r: U8, g: U8, b: U8)
}

type Shape {
    Circle(radius: Float)
    Rectangle(width: Float, height: Float)
    Point
}
```

**Variant names.** A variant name must start with an uppercase letter: a Unicode `Lu` or `Lt` character. Any other first character is `error[LowercaseVariant]` (E0555) at the variant: a lowercase letter (`circle`), `_` (`_x`, `_X`), or a letter that has no case (`東`). A name in a script that has no case starts with an uppercase letter of another script, such as `V東`.

```blink
type Shape {
    circle(Float)      // error[LowercaseVariant]
    Square(Float)
}
```

```
error[LowercaseVariant]: variant name must start with an uppercase letter
  help: rename the variant to `Circle`
```

The rename is machine-applicable only when both of these are true: the first character maps to exactly one `Lu` or `Lt` character, and `K` has no variant and no other `T.` member (§2.12.3) with the new name. The fix renames the declaration and every use. For a `pub` type, it renames the uses in every module of the package. In all other cases the help only says to start the name with an uppercase letter. The compiler keeps the variant under the name as written, so a use of it reports nothing more: one mistake gives one diagnostic.

The first character tells a variant from a binding in a pattern (§3.5 *Bare names: variant or binding*) and from a function in a type path (*Member case*, below). No variant has a lowercase name, so neither needs the declarations of a type to decide what a name means.

**Fields of a paren variant.** A paren variant names every field or none. A variant that declares both an unnamed field and a named field, in either order, is `error[MixedVariantFields]` (E0320) at the variant. A label could not name the unnamed field, so no label rule would be complete for it.

```blink
type Shape {
    Circle(radius: Float, tag: Int)    // ok: every field has a name
    Pair(Int, Int)                     // ok: no field has a name
    Both(Int, b: Int)                  // error[MixedVariantFields]
    Rev(a: Int, Int)                   // error[MixedVariantFields]
}
```

```
error[MixedVariantFields]: variant `Both` declares both named and unnamed fields
  help: name every field or none
```

#### Why One Keyword

Most languages split these: `struct` + `enum` (Rust), `data class` + `sealed class` (Kotlin), `type` + `datatype` (SML). Two keywords means two mental models, two sets of rules, and an AI that has to decide which one to use.

In Blink, `type` is `type`. If it has variants, it's a sum. If it has fields, it's a product. If it has variants where some carry fields, it's a sum of products. The compiler doesn't care about the taxonomy; it cares about the structure.

#### Variant Construction

Enum variants are constructed by naming the variant and supplying its payload. In an expression, a variant carries its enum: write `Enum.Variant`, `Enum.Variant(...)` or `Enum.Variant { ... }`. The four variants of `Option` and `Result` are the only exception: write `Some`, `None`, `Ok` and `Err` bare.

```blink
type QueryError {
    NotFound { msg: Str }
    Timeout { ms: Int }
}

let a = QueryError.NotFound { msg: "id 0" }   // a user variant: qualified
let b = QueryError.Timeout { ms: 30 }
let c = Some(a)                               // a prelude variant: bare
```

**The rule.** In an expression, a bare user variant is an error (*Unqualified variant*, below). The rule covers all three forms: `X`, `X(...)` and `X { ... }`. A *user variant* here is every variant except `Some`, `None`, `Ok` and `Err`: a variant of an enum of the module, of the package, of a dependency, or of the standard library. So write `Ordering.Less` and `JsonValue.Str("a")`, as for an enum that you declare.

Patterns do not change. In a pattern, a bare uppercase name names a variant of the type of the matched value (§3.5 *Pattern Forms*), and the qualified pattern stays legal. So `match c { Red => 1, Green => 2 }` is legal, but `let x = Red` is not.

Construction and pattern matching follow one rule: the declared form of a variant, braces or parens, decides which payload form each accepts (*The payload form of a construction*, below).

**The bare list.** The list of bare variants is exactly `Some`, `None`, `Ok` and `Err`. These are the variants of `Option` and `Result`, and no others. Their qualified forms (`Option.Some(1)`, `Option.None`, `Result.Ok(x)`, `Result.Err(e)`) stay legal. The list is closed: no other prelude or standard-library enum joins it, and only a new panel vote can change it. `Ordering` (`Less`, `Equal`, `Greater`) and `JsonValue` are qualified like any other enum.

A bare `Some`, `None`, `Ok` or `Err` in an expression always names the prelude variant. This holds also when a user enum declares a variant of that name: write that variant qualified, as any other user variant. A type named `Some`, `None`, `Ok` or `Err` is a declaration error (E1016, §2.12.1).

**Resolving a bare name.** In an expression, a bare uppercase `Name`, `Name(...)` or `Name { ... }` never selects a user variant:

- `Name { ... }` reads the type namespace. It is a literal of the struct `Name` (§2.14), when the module declares that struct or binds it by an import entry. A hint never changes this. When no struct `Name` is in scope and a candidate enum (below) has a variant `Name`, the site is E0554. Otherwise the name is undefined.
- `Name` and `Name(...)` follow *Values come first* (below).

**Candidates for the help.** When a site is E0554, the compiler finds the variants that the bare name can mean. It uses them only to write the `help:` line. They never give the site a meaning. The *candidate* enums are:

- the enums of the site's module;
- the `pub` enums of the other modules of the site's package;
- the prelude enums;
- each enum of another package that the module binds by an import entry that names the type (`import palette.{Shade}`). A whole-module import (`import palette`) adds none of its enums.

A non-`pub` enum of another module is never a candidate.

A bare name that matches no candidate, but matches a `pub` enum of another package that the module does not import by name, is an undefined-name error at the name: `UndefinedVariable` (E0506) for `Name`, `UndefinedFunction` (E0504) for `Name(...)`. Its `help:` names that enum and gives the import entry and the qualified form as the fix. The binding has the poison type (§6.3.5), so no follow-on error appears.

**Expected type at a site.** A site has the expected type `T` at the positions below, and at no other. The list has a job only where a value needs a type from its context: it types a literal (§3.2), and it infers the type argument `T` of `None`, `Some(e)`, `Ok(e)` or `Err(e)`. It does no name resolution. A user variant is always qualified, and a bare `Some`, `None`, `Ok` or `Err` always names the prelude variant, so an expected type never selects a variant.

1. the value of `let x: T = e`;
2. the value of an assignment to a place of type `T` (`x = e`, `p.f = e`);
3. the tail of a function body, and the operand of `return`, where the function declares the return type `T`;
4. a call or method argument, where the declared parameter type is `T`. A parameter whose type is a type parameter of the callee gives no expected type, unless explicit type arguments fix it: `id[Option[Int]](None)` has the expected type `Option[Int]`, and `id(None)` has none. A call from a fn to itself follows the same rule (§3.4 *Explicit Type Application*);
5. a field value in a struct or variant brace literal, and the payload of a call-form variant constructor, where the declared field type is `T`. When the expected type of the literal is an instance `G[A1, .., An]` of the literal's own generic type `G`, or the head of the literal writes type arguments, each type parameter of `G` in the declared field or payload type first takes the matching argument. This holds for any generic struct or enum, and for a field type that contains a type parameter, such as `Option[T]` or `List[T]`: items 6 and 7 then apply to the result. If the expected type has a different head, or an unsolved variable at an argument position, that position gives no expected type. A type parameter of a callee still gives no expected type (item 4). A type parameter of the type being built does, when an instance fixes it;
6. the payload of `Some(e)`, `Ok(e)` or `Err(e)` under an expected `Option[T]` or `Result[T, E]`: `T`, or `E` for `Err`;
7. each element of a list literal under an expected `List[T]`; element `i` of a tuple literal under an expected tuple type;
8. the right operand of `a ?? e`: the inner type of `a`. When `e` is a fn value, this type does not limit its effects (§4.15.1 *Fn values with different rows for one type parameter*);
9. an operand of `==`, `!=`, `<`, `<=`, `>` or `>=`. If exactly one operand is `None`, `Some(e)`, `Ok(e)` or `Err(e)` (or an `if`, `match` or block whose result values all have one of these forms), the other operand has a type of its own, and that type is the expected type of the first. A literal operand follows §3.2 *Operator operands*.

An expected type at a position reaches each branch value of an `if`, each arm value of a `match`, and the tail of a block. It does not reach a condition, a guard, a scrutinee, or a statement that is not the tail.

An expected instance of the literal's own type fixes the type parameters of the literal (item 5). A callee type parameter does not (item 4):

```blink
type GBox[T] { v: T }
type G[T] { o: Option[T], x: List[T] }
type Box[T] { Val(T)  Empty }

fn id[T](x: T) -> T {
    x
}

fn take8(g: GBox[U8]) { }

fn mk() -> GBox[U64] {
    GBox { v: 5 }                              // 5 : U64
}

fn main() {
    let gs: GBox[U64] = GBox { v: 5 }          // 5 : U64
    let g: G[U8] = G { o: Some(3), x: [1] }    // 3 : U8, 1 : U8
    let b: Box[U8] = Box.Val(5)                // the payload 5 : U8
    let l: List[GBox[U8]] = [GBox { v: 3 }]    // item 7, then item 5
    take8(GBox { v: 3 })                       // 3 : U8
    let w = GBox[U64] { v: 5 }                 // the head fixes T := U64
    let n = GBox { v: 5 }                      // no instance: GBox[Int]
    let h: GBox[U8] = GBox[U64] { v: 5 }       // error[TypeError]: declared type GBox[U8] but got GBox[U64]
    let a: U8 = id(5)                          // error[TypeError]: declared type U8 but got Int
}
```

A struct has no bare form and no call form, so `Name` and `Name(...)` never find a struct. The brace form reads the type namespace, so a local `let` never changes what `Name { ... }` means.

Resolution is static. A bare name at a site denotes exactly one entity, and the compiler determines it statically.

**Values come first.** At a bare use of `Name` in an expression, or in a call `Name(...)`, the compiler looks in this order, and the first step that finds `Name` decides:

1. a local binding (a `let`, a parameter, a closure parameter or a pattern binder);
2. a module-scope value: a `let`, `let mut`, `const` or `fn` of the module, or an imported value;
3. a prelude variant: `Some`, `None`, `Ok` or `Err`.

If no step finds `Name`, and a candidate enum has a variant `Name`, the site is E0554 (*Unqualified variant*, below). Otherwise the name is undefined: E0506 for `Name`, E0504 for `Name(...)`. The head of a dotted path `Name.x` follows *Dotted heads*, below.

Step 2 never finds one of the four names, because a module-scope value with such a name is E1016 (§2.12.1). This holds for an imported value too: an import entry that binds such a value is E1016 at the import entry. A local can have one of the four names. It hides the prelude variant, and gets W1011 (§10.6 *Shadowing Rules*).

A value never hides a user variant, because a bare name never reaches a user variant. A value `Warm` and the variant `Tone.Warm` can both exist, and each spelling names one of them:

```blink
type Tone { Warm, Cool }

const Warm = 1                    // legal: the variant is always `Tone.Warm`

fn main() {
    let n = Warm                  // the const, 1
    let t = Tone.Warm             // the variant
    let u: Tone = Warm            // error[TypeError]: declared type Tone but got Int
                                  // help: write `Tone.Warm` for the variant
}
```

When a value gives a type error at a site whose expected type is an enum with a variant of that name, the error gets a `help:` line that names the qualified variant, for example `Tone.Warm`.

**Dotted heads.** At `Name.x` and `Name.x(...)`, `Name` can be a value, a name in the type namespace, or one of the four prelude variants. The compiler looks in this order, and the first step that finds `Name` decides:

1. a local binding, or a module-scope value, named `Name` (steps 1 and 2 of *Values come first*). Then `Name.x` is a field access or a method call on that value;
2. a name in the type namespace: a struct, enum, alias, trait or effect. Then `Name.x` is a *type path*: `x` is a member of the `T.` namespace of that type (§2.12.3). A member is a variant, a `fn T.name`, a `const T.X`, or an associated function of a trait;
3. the prelude variant `None`, or a `Some(...)`, `Ok(...)` or `Err(...)` form. Then `Name.x` is a field access or a method call on the variant value: `None.is_none()` and `Some(x).map(f)` read as the variant.

Step 3 covers these four names only. A user variant never heads a dotted path bare: `Red.x` is always the type or the value `Red`. When steps 1 and 2 find no `Name`, and a candidate enum has a variant `Name`, the site is E0554. So `Green.label()` is an error, and `Color.Green.label()` calls the method on the variant.

The compiler picks the reading from scope and namespaces only, never from the members of the type. If `x` is not a member of the type in step 2, the site is an error. The compiler does not read `Name.x` again as a value or as a variant value. So an `impl` that another module adds never changes what an existing site means.

**Member case.** In a type path `K.x`, the first character of `x` decides which members it can name:

- An uppercase first character (Unicode `Lu` or `Lt`) never names a function. `K.X` names a variant of `K` or a type-scoped constant `const K.X` (§2.12.3). When `K` has neither, the site is `NoSuchVariant` (E0547). `K` is an enum for this rule, or a type that is not an enum (*A variant the enum does not declare*, below).
- Any other first character never names a variant. `K.x` names a type-scoped function `fn K.x`, an associated function that a trait impl gives `K` (§3c.4), or a type-scoped constant. When `K` has none of these, and no other rule of this specification gives the site its own code, the site is `UnresolvedMethod` (E0505), never E0547. One other rule does give a site its own code: when `x` is exactly the name of a method that takes `self` and that some trait gives `K`, the site is `MethodThroughTypeName` (E0567), never E0505 (*A method called through its type name*, below). It is E0505 for a read (`K.zed`) and for a call (`K.zed(1)`). The name says "method", but the code covers a read of a member too. The first character of the member picks the code: uppercase is E0547, any other character is E0505. The candidates of its nearest-name suggestion (ERROR_CATALOG *Conventions*) include the variants of `K`, so `K.zed` suggests the variant `K.Zed` (*An unknown member of a type path*, below).

No function in a `T.` namespace has an uppercase name (§2.12.3 *Function names*), so each case looks in one set of members, with no order between them.

```blink
type Level { Low, High }

fn Level.parse(s: Str) -> Level? { /* ... */ }

fn main() {
    let a = Level.High        // a variant
    let b = Level.parse("hi") // a type-scoped function
    let c = Level.Hihg        // error[NoSuchVariant]
    let d = Level.high        // error[UnresolvedMethod]: no member `high` on type `Level`; the help suggests `Level.High`
}
```

```
error[UnresolvedMethod]: no member `high` on type `Level`
 --> level.bl:9:19
  |
9 |     let d = Level.high
  |                   ^^^^ `Level` has no member `high`
  |
  = help: did you mean the variant `Level.High`?
  = fix: Level.High
```

**An unknown member of a type path.** These rules cover a lowercase member that `K` does not declare, as a read (`K.zed`) and as a call (`K.zed(1)`, `K.zed()`), when `zed` is not the name of a method that takes `self` and that a trait gives `K` (that name is E0567, *A method called through its type name*, below). Both give one code, E0505, and one head.

- **Head and span.** The head is "no member `x` on type `K`". A member of a module that the module does not declare has the same shape: "no member `x` on module `m`" (§10.5 *Import Errors*). The span is the member name `x`, never `K` or `m`, for a type path and for a module path alike. The binding that holds the value of the site has the poison type (§6.3.5), so a later use of it reports nothing more.
- **Candidates.** The candidates for the nearest-name suggestion are the type-scoped functions, the associated functions, the type-scoped constants and the variants of `K`. A field of a struct is never a candidate, and neither is a method that takes `self`: the name of such a method is E0567, and no name search runs for it. With one nearest candidate, the help names it. With two or more equally near candidates, or none near enough, there is no suggestion, and the help lists the members of `K` by kind.
- **The fix.** The help for a candidate of any kind carries a machine-applicable fix only when all of these hold:
  1. the rewritten site passes the checker and adds no diagnostic;
  2. for a variant candidate, the payload form of the site agrees with the payload form of the variant, the rule of E0547;
  3. the candidate is the one nearest candidate across the functions, the constants and the variants together.

  When one condition fails, the help names the candidate and there is no fix. The rule is on the result: the compiler offers a fix only for a site that it has checked after the edit.
- **A field.** When `x` is a field of the struct `K`, the error adds a `note:` that says so. The note has no fix, because the compiler cannot choose the value to read the field on.

```blink
type Level { Low, High }

fn main() {
    let a = Level.high                   // error[UnresolvedMethod], fix: Level.High
    let f: fn() -> Level = Level.high    // error[UnresolvedMethod], help names Level.High, no fix: it does not type-check
    let b = Level.high(1)                // error[UnresolvedMethod], help names Level.High, no fix: High takes no payload
}
```

In the second line the rewrite `Level.High` has the type `Level`, and the site wants `fn() -> Level`, so the rewrite is not accepted. In the third line `High` has no payload, so the call form does not fit it. 
```blink
type Dir { Left, Lift }

fn main() {
    let a = Dir.lxft     // error[UnresolvedMethod]: `Left` and `Lift` are equally near, so no suggestion and no fix
}
```

```
error[UnresolvedMethod]: no member `lxft` on type `Dir`
 --> dir.bl:4:17
  |
4 |     let a = Dir.lxft
  |                 ^^^^ `Dir` has no member `lxft`
  |
  = help: `Dir` declares: variants Left, Lift
```

```blink
type Point { x: Int, y: Int }

fn main() {
    let v = Point.x
}
```

```
error[UnresolvedMethod]: no member `x` on type `Point`
 --> point.bl:4:19
  |
4 |     let v = Point.x
  |                   ^ `Point` has no member `x`
  |
  = note: `x` is a field of `Point`; read it on a value, such as `p.x`
```

A call and a read of the same name give the same diagnostic, so adding `()` while fixing a site does not change the code. The rule for a module path is in §10.5 (*Import Errors*), and the code row is in ERROR_CATALOG (UnresolvedMethod).

**A method called through its type name.** A method that takes `self` is not in the `T.` namespace (§2.12.3 *One `T.` namespace*). It belongs to a trait (§3c.4). A call reaches it in one of two ways: on a value (`x.m(...)`), or through its trait (`Trait.m(x, ...)`, §3c.4 *Qualified Method Calls*). The form `T.m(x, ...)` puts the type name before the dot and the receiver in the first place. The language has no such form, for any type. The site is `error[MethodThroughTypeName]` (E0567) when all of these are true:

1. `T` names a type: a built-in type, a type that the program declares, or a type parameter.
2. `m` is not a member of the `T.` namespace of `T`. When it is, the site names that member, and this rule does not apply.
3. `m` is exactly the name of a method that takes `self` and that at least one owner gives `T`. An owner is a trait that `x.m()` searches for a value `x` of type `T` at the site (§3c.4 *Trait Method Lookup*). A sealed trait is an owner. One owner and two or more owners are the same case for this rule.

The rule covers a call (`Int.abs(-3)`, `T.clone(a)`) and a read with no call (`Str.len`). A trait-qualified call stays legal: `Sized.len("abc")` and `Clone.clone(a)` name an owner (§3c.4 *Qualified Method Calls*).

**One code for each failed site.** A lowercase `T.name` that names no member of the `T.` namespace gets E0567 or E0505. It never gets both codes, and it never gets neither:

- E0567, when `name` is exactly a method with `self` that some owner gives `T` (point 3 above).
- E0505, for every other name. Only then does the nearest-name search run (*An unknown member of a type path*, above).

An exact method name wins over a near name. When `T` has the method `shout` and also the type-scoped function `shouts`, the site `T.shout(u)` is E0567, and its help does not suggest `T.shouts`.

```blink
type Level { n: Int }

trait Shout {
    fn shout(self) -> Str
}

impl Shout for Level {
    fn shout(self) -> Str { "LEVEL {self.n}" }
}

fn Level.parse(s: Str) -> Level { Level { n: s.len() } }
fn Level.shouts() -> Level { Level { n: 0 } }

fn main() ! IO {
    let u = Level.parse("hi")
    let a = Level.shout(u)     // error[MethodThroughTypeName]: `shout` is a method of `Level`; fix `u.shout()`
    let b = Level.parsr("hi")  // error[UnresolvedMethod]: no member `parsr` on type `Level`; the help names `Level.parse`
    io.println(a)
}
```

`shout` is a method of `Level` and a near name of `shouts`. The site gets E0567 only. `parsr` is no method of `Level`, so the site gets E0505 and the nearest-name search.

**The message.** The head names the method and the type, and says that the method takes a receiver: "`abs` is a method of `Int`, not a function of the type". The head never says "unresolved", "no member" or any other word that says the method does not exist, because it exists. The span is the method name, as for an unknown member.

```blink
fn main() {
    let n = Int.abs(-3)   // error[MethodThroughTypeName], fix: (-3).abs()
}
```

```
error[MethodThroughTypeName]: `abs` is a method of `Int`, not a function of the type
 --> abs.bl:2:17
  |
2 |     let n = Int.abs(-3)
  |                 ^^^ `abs` takes its receiver before the dot
  |
  = help: call the method on the value: `(-3).abs()`
  = fix: (-3).abs()
```

**The fix.** The fix writes `recv.m(rest)`: the first argument becomes the receiver, and the other arguments stay in the call. A receiver that is not a primary or postfix expression gets parentheses: `Int.abs(-3)` becomes `(-3).abs()`, and `Int.max(a + b, c)` becomes `(a + b).max(c)`. The fix is machine-applicable only when all of these are true:

1. the call has a first argument;
2. the type of the first argument is `T`: any instance of `T` when `T` is generic, or that parameter when `T` is a type parameter;
3. `recv.m(rest)` finds one owner, so it is not E0522.

When one condition is false, the help shows the form and there is no fix. When the first argument has a type other than `T`, a `note:` names both types. The fix would change what the program means: `Str.len(xs)` with `xs: List[Int]` would become `xs.len()`, which compiles and calls the `len` of `List`.

```blink
fn main() ! IO {
    let xs = [1, 2, 3]
    let n = Str.len(xs)   // error[MethodThroughTypeName]: note names `List[Int]` and `Str`; help `s.len()`, no fix
    io.println("{n}")
}
```

```
error[MethodThroughTypeName]: `len` is a method of `Str`, not a function of the type
 --> len.bl:3:17
  |
3 |     let n = Str.len(xs)
  |                 ^^^ `len` takes its receiver before the dot
  |
  = note: the first argument `xs` has type `List[Int]`, not `Str`
  = help: call the method on a `Str` value, as `s.len()`
```

A call with no argument (`Int.abs()`) has no receiver to move. Its help shows `x.abs()` and it has no fix.

**The help lines.** The help depends on the number of owners.

| Owners of `m` for `T` | Help | Fix |
|---|---|---|
| One | The fix line (`recv.m(rest)`). One more line, `Trait.m(recv, rest)`, only when the owner is a trait that a program can write and that is not sealed (a user trait). Never a sealed trait (`Sized.len(...)`, `StrOps.trim(...)`) and never `Clone`, which no program can write (§3.6.1 *Clone Semantics*). | When the three conditions above hold |
| Two or more (the E0522 case) | One `Trait.m(recv, rest)` line for each owner, sealed owners too, as E0522 lists them (§3c.4). | None |

With one owner, `recv.m(rest)` finds the same method as the trait form, so a sealed trait name tells the user nothing. With two or more owners, the trait name is the only way to choose, so the help lists every owner.

```blink
@derive(Clone)
type P { v: Int }

trait Measure {
    fn len(self) -> Int
}

impl Measure for Str {                // warning[SealedMethodNameCollision]
    fn len(self) -> Int { 0 }
}

fn main() ! IO {
    let a = P { v: 1 }
    let b = P.clone(a)                // one owner (Clone): fix `a.clone()`, no trait line
    let c = Int.abs(-3)               // one owner: fix `(-3).abs()`, no trait line
    let n = Str.len("abc")            // two owners (Sized, Measure): no fix; help `Sized.len("abc")` and `Measure.len("abc")`
    io.println("{b.v} {c} {n}")
}
```

```
error[MethodThroughTypeName]: `len` is a method of `Str`, not a function of the type
  --> len.bl:16:17
   |
16 |     let n = Str.len("abc")
   |                 ^^^ `len` takes its receiver before the dot
   |
   = note: `len` is a built-in `Sized` method of `Str` and is also defined by `Measure`
   = help: use qualified syntax to choose an owner:
   |   Sized.len("abc")
   |   Measure.len("abc")
```

**A type parameter.** `T.m(x)` on a type parameter is the same error. The first argument has the type `T`, so the fix applies when one owner gives `T` the method:

```blink
fn dup[T: Clone](x: T) -> T {
    T.clone(x)   // error[MethodThroughTypeName], fix: x.clone(); no trait line
}
```

**A read with no call.** A `T.m` with no argument list, where `m` meets points 1 to 3, is the same code and the same head. A method with `self` is not a function value through its type. The help writes a closure and there is no machine fix, because the fix would have to choose a parameter name. The closure in the help compiles where the user pastes it. When `T` is not generic, the parameter carries the annotation `T`, because a closure with no context cannot type its parameter. When `T` is generic and an expected function type reaches the reference, as the argument of `map` does, the closure has no annotation, and the expected type gives the parameter its type.

The trait-qualified name is a function value (*A trait-qualified method named as a value*, below), so the help adds one more line, `Trait.m`, next to the closure. It follows the owner rule of the call help: one owner, a trait that a program can write, and not sealed. The line is a help and not a fix. A sealed owner gets no such line, so `words.map(Str.len)` gets no `Sized.len`.

```blink
@derive(Clone)
type U { n: Int }

fn main() ! IO {
    let words = ["a", "bcd"]
    let f = Str.len               // error[MethodThroughTypeName], help: `fn(s: Str) { s.len() }`, no fix
    let ns = words.map(Str.len)   // error[MethodThroughTypeName], help: `fn(s: Str) { s.len() }`, no fix, no `Sized.len` line
    let lens = [[1, 2], [3]].map(List.len)   // error[MethodThroughTypeName], help: `fn(xs) { xs.len() }`, no fix
    let us = [U { n: 1 }]
    let cs = us.map(U.clone)      // error[MethodThroughTypeName], help: `fn(u: U) { u.clone() }`, no fix, no `Clone.clone` line
    io.println("{ns.len()} {lens.len()} {cs.len()} {f("abc")}")
}
```

**Rollout.** The rule of §8.16.1 *Rollout of a new error* applies to this rule. A released compiler accepted `Str.len("abc")`, `List.len(xs)` and a call of a user trait method through the type, such as `Level.shout(u)`, and refused `Int.abs(-3)`. Before 1.0 the error is an error at once, with the same message, help and fix that it keeps from 1.0 on. The code keeps its name and its number.

A bare `Name` and `Name(...)` stay under *Values come first*: a type name is never a bare value. A variant with the name of its own enum is E0518 (*Name collisions*, below). A struct with the name of a variant is legal; `Name { ... }` then reads as the struct literal (*Name collisions*, below).

When a site reads a type path and fails (an unknown member or a wrong number of arguments), and a candidate enum has a variant of that name, the error gets a `help:` line that names the qualified variant.

**Unqualified variant.** A bare user variant in an expression is `error[UnqualifiedVariant]` (E0554). The rule covers `X`, `X(...)` and `X { ... }`. It holds in every expression, also at a position with an expected type (*Expected type at a site*, above): an expected type never makes the bare form legal. A type named `X` in scope does not change it for `X` and `X(...)`. For `X { ... }`, a struct `X` in scope makes the form a struct literal, not an error (*Name collisions*, below). It does not reach patterns: a pattern finds its variant from the type of the matched value (§3.5). The help writes the qualified form. When one candidate enum has a variant `X`, the help is machine-applicable. When two or more have it, the help lists each qualified form.

```
error[E0554]: variant `Green` needs its enum in an expression
  help: write `Color.Green`
```

```blink
type Color { Red, Green }
type Red { A, B }                 // legal: the type `Red` and the variant `Color.Red` do not collide

fn paint(c: Color) -> Str {
    match c {
        Red => "red"              // a pattern: the variant `Color.Red`, from the type of `c`
        Green => "green"
    }
}

fn main() ! IO {
    let a = Red                   // error[UnqualifiedVariant]: variant `Red` needs its enum in an expression
                                  // help: write `Color.Red`
    let b: Color = Green          // error[UnqualifiedVariant]: an expected type does not make it legal
                                  // help: write `Color.Green`
    let c = Color.Red             // the variant
    let r = Red.A                 // a type path: variant `A` of the type `Red`
    io.println(paint(c))
}
```

The brace form follows the same rule. With no struct `NotFound` in scope, a bare `NotFound { ... }` is E0554, also inside a carrier whose expected type names the enum:

```blink
type QueryError {
    NotFound { msg: Str }
    Timeout { ms: Int }
}

fn lookup(id: Int) -> Result[Str, QueryError] {
    if id == 0 {
        return Err(NotFound { msg: "id 0" })              // error[UnqualifiedVariant]
                                                          // help: write `QueryError.NotFound { ... }`
    }
    if id < 0 {
        return Err(QueryError.NotFound { msg: "id < 0" })  // the variant
    }
    Ok("found")
}
```

**Name collisions.** A name and a variant name meet in three ways:

- **A variant with the name of its own enum** is a **compile error at declaration time** (`error[NameCollision]`, E0518). The rule covers every such variant, with or without a payload: `type Unit { Unit }`, `type Token { Token(Str), End }` and `type Errno { Errno(Int) }` are all E0518. The error is at the variant, once, and not at each use. A sum type is never one of its own injections: the name `Token` would be both the type and one of its variants.

  ```
  error[NameCollision]: variant `Unit` has the name of its enum `Unit`
    help: rename the variant: `type Unit { Only }`

  error[NameCollision]: variant `Token` has the name of its enum `Token`
    help: rename the variant: `type Token { Word(Str), End }`

  error[NameCollision]: variant `Errno` has the name of its enum `Errno`
    help: rename the variant: `type Errno { Code(Int) }`
    help: to wrap one value, use a one-field struct (*Newtypes*, above): `type Errno { code: Int }`
  ```

  The one-field-struct help appears only for an enum with exactly one variant, and that variant has exactly one payload. `type Unit { Unit }` and `type Token { Token(Str), End }` get the rename help only. Neither help is machine-applicable. This case is the whole rule of E0518. It does not require all constructible names to be unique.

- **A struct and a variant may have one name.** This is legal at every reach: in one module, in two modules of one package, and through an import. The variant of a prelude enum is the exception for the four bare names `Some`, `None`, `Ok` and `Err`: a type with one of these names is E1016 (§2.12.1). Each use names one thing:

  - A struct literal `Lit { v: 1 }` names the struct `Lit` when a struct `Lit` is in scope.
  - A variant carries its enum in an expression: `Hid.Lit { v: 1 }`. A bare `Lit(3)` or `Lit { ... }` that names no struct is E0554 (*Unqualified variant*, above).
  - A pattern finds its variant from the type of the matched value (§3.5 *Brace patterns*), so a struct of the same name in scope does not change an arm.

  ```blink
  // src/other.bl
  type Hid { Lit(Int), Other }       // private
  pub fn n() -> Int { 1 }

  // src/main.bl
  import other

  type Lit { v: Int }                // legal: `other.Hid` has a variant `Lit`

  fn main() ! IO {
      io.println("{other.n()}")      // prints 1
  }
  ```

  A struct and a variant of one name in one program is legal also when both are in the same module:

  ```blink
  type Lit { v: Int }
  type Hid { Lit { v: Int }, Other }

  fn f() -> Hid { Lit { v: 1 } }     // error[TypeError]: expected `Hid`, found `Lit`
                                     // help: for the variant, write `Hid.Lit { v: 1 }`
  ```

  When a struct literal has the wrong type at a place that expects an enum, and that enum has a variant of the same name declared with `{ }`, the `TypeError` (E0300) has a `help:` that writes the qualified brace literal with the same fields. The help is machine-applicable only when the literal's field names are the fields of that variant; otherwise it is a suggestion. Without such a variant the error has no help.

  A bare `Click(3)` where a struct `Click` is in scope is E0554, not a call of the struct, because a struct has no paren form. The help writes the qualified variant:

  ```blink
  type Click { x: Int }
  type Event { Click(Int), Other }

  fn main() {
      let e = Click(3)               // error[UnqualifiedVariant]: variant `Click` needs its enum in an expression
                                     // help: write `Event.Click(3)`
  }
  ```

  A variant may have the name of a struct that is not its enum. `type Shape { Circle(Circle), Dot }` with `type Circle { r: Int }` is legal: the variant `Shape.Circle` is an injection of `Shape`, and the struct `Circle` is a different type, so no sum type is one of its own injections.

  ```blink
  type Circle { r: Int }
  type Shape { Circle(Circle), Dot }

  fn count(s: Shape) -> Int {
      match s {
          Circle(c) => c.r           // the variant `Shape.Circle`, found from the type of `s`
          Dot => 0
      }
  }

  fn main() ! IO {
      io.println("{count(Shape.Circle(Circle { r: 2 }))}")    // prints 2
  }
  ```

- **The same variant name in two different enums is legal.** For example, `Pending` may appear in both `JobState` and `NetState`. Each use in an expression names its enum. A bare `Pending` is E0554, and its help lists both qualified forms:

  ```blink
  type JobState { Pending, Running, Done }
  type NetState { Pending, Connected }

  fn main() {
      let s = JobState.Pending    // the variant of JobState
      let x = Pending             // error[UnqualifiedVariant]
                                  // help: write `JobState.Pending` or `NetState.Pending`
  }
  ```

No path silently picks a winner between two constructible names: a variant carries its enum in an expression, so a bare `Name { ... }` is the struct, and a bare variant is E0554. A value with the name of a user variant does not collide with it, because a bare name never reaches a user variant. A local named `Some`, `None`, `Ok` or `Err` hides the prelude variant. That is a shadow between scopes, by the order in *Values come first*, and W1011 marks it (§10.6 *Shadowing Rules*).

**A variant the enum does not declare.** A qualified construction `K.Zed`, `K.Zed(1)` or `K.Zed { .. }` where the enum `K` declares no variant `Zed` is `NoSuchVariant` (E0547). The span, the candidates, the machine-applicable rename and the variant list follow the pattern rule (§3.5 *Pattern Forms*); the payload form is that of the construction. The order of checks is also the same: resolve `K` (`UnknownType`, E0507), look up the variant (E0547), then compare with the expected type (`TypeError`, E0300). A name after `K.` that does not start with an uppercase letter is never a variant, so it never gets E0547 (*Member case*, above). A `Q` that is not an enum is E0547 in an expression too (`Int.Zed`, `Point.Zed(1)`). The message says what `Q` is, as in a pattern. In an expression, the candidates are the variants of `Q` and its type-scoped constants (§2.12.3), because an uppercase member names one of the two (*Member case*, above). So a struct that declares `const Config.MAX` gets a help for `Config.MAXX`; the code and the head stay as they are. A bare `Zedd(1)` that names no variant and no value stays `UndefinedFunction` (E0504). A binding whose value has the error, such as `x` in `let x = K.Zed`, has the poison type (§6.3.5), so a later use of `x` reports nothing more.

```blink
type Level { Low, High }

fn main() {
    let x = Level.Hihg     // error[NoSuchVariant]
    let y = x              // no further error: `x` has the poison type
}
```

```blink
type Config { port: Int }

const Config.MAX = 10

fn main() {
    let m = Config.MAXX   // error[NoSuchVariant]: `Config` is a struct; it has no variants
}                         // help: did you mean the constant `Config.MAX`?
```

```
error[NoSuchVariant]: `Level` has no variant `Hihg`
  help: did you mean `High`?
```

```blink
type Point { x: Int, y: Int }

fn main() {
    let a = Int.Zed          // error[NoSuchVariant]
    let b = Point.Zed(1)     // error[NoSuchVariant]
}
```

```
error[NoSuchVariant]: `Int` is not an enum; it has no variants
error[NoSuchVariant]: `Point` is a struct; it has no variants
```

Variant construction does not accept `..source`; copy-update (§2.16) applies to struct literals only. Every variant field must be supplied.

```blink
type Figure {
    Rect { width: Float, height: Float }
    Circle(radius: Float, tag: Int)
    Dot
}

fn widen(s: Figure) -> Figure {
    Figure.Rect { width: 2.0, ..s }
}
```

```
error[VariantSpread]: a variant literal cannot copy fields with `..s`
  help: write every field, or match on `s` to bind its fields (copy-update is for struct literals, §2.16)
```

**The payload form of a construction.** A paren payload constructs only a variant declared with `( )`. A brace literal constructs a variant declared with `{ }`, and a variant declared with `( )` whose fields all have names. So the declared form decides which payload forms a variant accepts:

| Payload | Variant declared with `{ }` | Variant declared with `( )` and named fields | Variant declared with `( )` and no names | Unit variant |
|---------|-----------------------------|----------------------------------------------|------------------------------------------|--------------|
| brace literal, `V { x: 1, y: 2 }` | ok | ok | `NoSuchField` (E0525) | `TypeError` (E0300) |
| paren payload, positional, `V(1, 2)` | `TypeError` (E0300) | ok | ok | `VariantArgumentCount` (E0321) |
| paren payload, all labelled, `V(x: 1, y: 2)` | `TypeError` (E0300) | ok | `NoSuchField` (E0525) | `NoSuchField` (E0525) |

A brace literal on a unit variant (`K.A { }`, `K.A { x: 1 }`) is `TypeError` (E0300) on the braces, and a label in them gets no other error. It has no `note:`, and the help writes the variant with no braces (`K.A`).

```blink
type Shape {
    At { x: Int, y: Int }
    Circle(radius: Float, tag: Int)
    Pair(Int, Int)
}

fn main() {
    let a = Shape.At { x: 1, y: 2 }
    let b = Shape.Circle(1.0, 3)
    let c = Shape.Circle(radius: 1.0, tag: 3)
    let d = Shape.Circle { radius: 1.0, tag: 3 }
    let e = Shape.Pair(1, 2)
}
```

A paren payload on a variant declared with `{ }` is `TypeError` (E0300), whether its arguments are all positional (`Shape.At(1, 2)`), all labelled (`Shape.At(x: 1, y: 2)`, in any order) or mixed (`Shape.At(x: 1, 2)`). The payload gets this one error and no other. The message names the declared form, and the `note:` lists the fields of the variant in order. The help writes the brace literal from the arguments: an argument by position fills the field at its index, and a label fills the field it names. The fix is machine-applicable when each argument fills exactly one field; otherwise the help is not machine-applicable. `blink fix` applies it.

A brace literal on a variant declared with `( )` and no names is `NoSuchField` (E0525), as before. Its help does not offer a nearest name, because the variant has no field name to offer. The help says that the variant has positional fields and writes the paren payload.

```blink
type Shape {
    At { x: Int, y: Int }
    Circle(radius: Float, tag: Int)
    Pair(Int, Int)
}

fn main() {
    let a = Shape.At(1, 2)                  // error[TypeError]
    let b = Shape.At(x: 1, y: 2)            // error[TypeError]
    let c = Shape.At(x: 1, 2)               // error[TypeError]: the form only
    let d = Shape.Circle(radius: 1.0, 3)    // error[PositionalAfterKeyword]: a mixed payload
    let e = Shape.Pair { a: 1, b: 2 }       // error[NoSuchField]
}
```

```
error[TypeError]: variant `At` is declared with braces, and the payload uses parentheses
  note: fields of `Shape.At`, in order: x (Int), y (Int)
  help: write `Shape.At { x: 1, y: 2 }`
error[PositionalAfterKeyword]: a payload cannot write a positional argument after a labelled one
  note: `radius:` is the first label
  help: label every argument, or write the positional arguments first
error[NoSuchField]: `Shape.Pair` has no field `a`
  help: `Pair` has positional fields; write `Shape.Pair(1, 2)`
```

A variant brace literal, and a variant paren payload that writes a label, follow the field rules of §2.14 *Checking a Literal's Fields*: `NoSuchField`, `DuplicateField` and `MissingField`. For a paren payload with a label these take the place of the argument-count error, so `Figure.Circle(radius: 1.0, radius: 2.0)` reports `DuplicateField` at the second `radius` and `MissingField` for `tag`, not a count. These rules apply to a payload whose form the variant accepts.

A call may write any field by position or, if the variant names it, by label; a position fills the field at its index. In a paren payload on a variant declared with `( )`, positional arguments come first. A positional argument after a labelled one is `PositionalAfterKeyword` (E0527), as in any call, with a message that says the payload mixes the two. The `note:` names the first label. The field rules then run on what the arguments fill: argument *i* fills field *i*, and a label fills the field it names. A label for a field that an earlier argument filled is `DuplicateField`, with a `note:` at the argument that filled it.

A wrong number of arguments in a variant paren payload is `VariantArgumentCount` (E0321). It applies to a payload that has no label, and to a payload that has more positional arguments than the variant has fields. It applies to `Some`, `Ok`, `Err`, `None` and to user variants alike. `TypeError` (E0300) stays for an argument of the wrong type. The error has a `note:` that lists the variant's fields in order, for every variant that has fields, `Some`, `Ok` and `Err` too. `MissingField` has the same `note:`. In the `note:`, each field that an argument filled, by position or by label, carries the mark `(given)`.

```blink
type Figure { Circle(radius: Float, tag: Int) }

fn main() {
    let a = Figure.Circle(1.0, 2)                 // ok
    let b = Figure.Circle(1.5, tag: 2)            // ok
    let c = Figure.Circle(tag: 2, radius: 1.5)    // ok
}
```

```blink
type Figure { Circle(radius: Float, tag: Int) }

fn main() {
    let d = Figure.Circle(1.0, radius: 2.0)       // error[DuplicateField], error[MissingField]
    let e = Figure.Circle(tag: 2, 1.0)            // error[PositionalAfterKeyword]: a mixed payload
    let f = Figure.Circle(1.0)                    // error[VariantArgumentCount]
}
```

```
error[DuplicateField]: field `radius` is given twice
  note: argument 1 filled `radius`
error[MissingField]: `Figure.Circle` is missing field `tag` (Int)
  note: fields of `Figure.Circle`, in order: radius (Float) (given), tag (Int)
  help: add `tag: ` and a value
error[PositionalAfterKeyword]: a payload cannot write a positional argument after a labelled one
  note: `tag:` is the first label
  help: label every argument, or write the positional arguments first
error[VariantArgumentCount]: variant `Circle` takes 2 arguments, got 1
  note: fields of `Figure.Circle`, in order: radius (Float) (given), tag (Int)
```

A variant with no payload that gets arguments (`None(1)`, `Shape.Dot(1.0)`) is `VariantArgumentCount` too. The message says that the variant takes no arguments, and it has no `note:`. The help gives the one repair: remove the parentheses. The spec fixes that repair, not the exact words of the help.

**`Ok` takes one argument.** `Ok` has one field, as `Some` and `Err` do. The unit success is `Ok(())`, so `Ok()` is `VariantArgumentCount`:

- Where the success type is `()`, `Ok()` is an error at once, with a machine-applicable fix to `Ok(())`. Before 1.0 a new error has no warning release (§8.16.1 *Rollout of a new error*).
- Where the success type is not `()`, `Ok()` is an error at once, with no fix. That program has no meaning, and `Ok(())` would be the wrong value there.
- Every other wrong count is an error at once.

In `let r = Ok()` the success type is not known. The compiler reports the arity error and not `CannotInferType` (E0301): a rejected term gives no type to infer from.

```blink
fn done() -> Result[(), Str] { Ok(()) }       // ok: the unit success
fn one() -> Option[Int] { Some(1) }           // ok
```

```blink
type Shape { Sq(Float, Float), Dot }

fn a() -> Result[(), Str] { Ok() }            // error[VariantArgumentCount]: at once, fix is Ok(())
fn b() -> Result[Int, Str] { Ok() }           // error[VariantArgumentCount]: at once, no fix
fn c() -> Option[Int] { Some() }              // error[VariantArgumentCount]
fn d() -> Shape { Shape.Dot(1.0) }            // error[VariantArgumentCount]
```

```
error[VariantArgumentCount]: variant `Ok` takes 1 argument, got 0
  note: fields of `Ok`, in order: T
  help: write `Ok(())`
error[VariantArgumentCount]: variant `Ok` takes 1 argument, got 0
  note: fields of `Ok`, in order: T
error[VariantArgumentCount]: variant `Some` takes 1 argument, got 0
  note: fields of `Some`, in order: T
error[VariantArgumentCount]: variant `Dot` takes no arguments, got 1
  help: remove the parentheses
```

```blink
fn main() {
    let r = Ok()    // error[VariantArgumentCount] only, not CannotInferType
}
```

A variant with a positional payload, written with no argument list, is a function value (§3.4 *A payload variant named as a value*).

`blink fmt` does not canonicalize between the bare and qualified forms in either direction — a formatter must never change which entity a name resolves to.

#### Enums Are Nominally Distinct from `Int`

An enum is a distinct type from `Int`. Although each variant of a fieldless enum has an integer tag (see *Tag Operations* below), the tag does not make the enum *assignable* to `Int`, exactly as a `U8`'s 8-bit range does not make it assignable to `Int` (see *Sized Integer Types*). An enum value is not assignable to an `Int` target, and an `Int` is not assignable to an enum target — at let-bindings, function arguments, and function returns:

```blink
type State { Idle, Running, Done }

fn step(s: State) -> State { s }

fn main() {
    let n: Int = State.Idle   // error[TypeError]: declared type Int but got State
    let bad = step(2)         // error[TypeError]: argument 1 expects State, got Int
    let s: State = 7          // error[TypeError]: declared type State but got Int
}
```

The same holds for every nominal type, including a newtype (*Newtypes*, above): `type Errno { code: Int }` used as the error arm of `Result[Int, Errno]` cannot be confused with a plain `Int` count, which is the entire reason to prefer it over `Result[Int, Int]`.

**Tag Operations.** Three operations use an enum's integer tag: comparison with an `Int`, `Enum.to_int()` and `Enum.from_int()`. They are defined only on a **fieldless enum**, an enum whose variants all have no payload. The first variant in the declaration has the tag 0, and each next variant has the tag one greater.

- **Comparison with `Int`.** The comparison operators (`==`, `!=`, `<`, `<=`, `>`, `>=`) are defined between a fieldless enum and `Int`. They compare the enum's tag with the `Int` and yield `Bool`. This is a comparison, not an assignability claim, so it does not weaken the nominal distinctness above. A comparison of two values of the same fieldless enum is not a tag operation: it is the enum's `Ord` (§3.6 *Container Equality*, *Enum Ord*).
- **Crossing the boundary is explicit.** To get the tag as an `Int`, use `Enum.to_int()` (total). To go the other way, use `Enum.from_int(n) -> Option[Enum]`. It is fallible, because an arbitrary `Int` may not be a valid tag. There is no implicit coercion and no cast operator.

```blink
let s = State.Running
if s == State.Running { }   // OK: comparison, not assignment
let n = s.to_int()          // OK: State is fieldless
```

**Payload enums have no tag operations.** An enum with at least one payload variant has no comparison with `Int`, no `to_int()` and no `from_int()`. Each use is a compile error, `error[TypeError]`. A tag does not identify a payload value, and `from_int` cannot make one. To compare the payload, match on it:

```blink
type Reply { Code(Int), Silent }

let r = Reply.Code(5)
let a = r == 5         // error[TypeError]: Reply has a payload variant and does not compare with Int
                       //   help: match on the payload: match r { Reply.Code(n) => n == 5, _ => false }
let b = r.to_int()     // error[TypeError]: to_int() is defined only on fieldless enums
let ok = match r {
    Reply.Code(n) => n == 5
    Reply.Silent => false
}
```

This rule applies to every enum with a payload. A newtype is a struct and is not an enum, so this rule does not touch it; the stdlib `Errno` (§9.1.3.3) is a newtype.

> Pattern matching an `Int` scrutinee against enum-variant patterns (`match someInt { State.Idle => ... }`) is the pattern-side dual of the assignability rule and is likewise ill-typed.

#### Str-Backed Enums

An enum can give each variant a string literal. The literal is the variant's backing value:

```blink
type Status {
    Open = "open"
    InProgress = "in_progress"
    Done = "done"
}

let s = Status.InProgress
let wire = s.to_str()                  // "in_progress"
let back = Status.from_str("done")     // Some(Status.Done)
let bad = Status.from_str("Done")      // None: the match is case-sensitive
```

**Declaration rules.** Each rule below is a compile error when a declaration breaks it:

- Every variant has a backing literal, or no variant has one. An enum that mixes the two is an error.
- A variant with a backing literal has no payload. `Custom(code: Int) = "custom"` is an error.
- The backing value is a plain string literal: no interpolation and no `const` name. This is `error[InvalidStringBackedEnum]` (E1201).
- No two variants have the same backing literal. The error should point at both variants.

**Conversion methods.** The compiler gives every Str-backed enum two methods:

| Method | Signature | Result |
|--------|-----------|--------|
| `to_str` | `fn to_str(self) -> Str` | The variant's backing literal. Total |
| `from_str` | `fn from_str(s: Str) -> Option[Self]` | `Some(v)` for the variant whose literal equals `s`, else `None` |

`from_str` compares bytes. The match is exact and case-sensitive, and it applies no Unicode normalization: `"café"` in NFC and `"café"` in NFD are different inputs, and at most one of them matches.

**Laws.** For every Str-backed enum `T`, every `x: T` and every `s: Str`:

1. `T.from_str(x.to_str()) == Some(x)`.
2. `from_str` never returns a variant whose literal differs from its input:

   ```blink
   match T.from_str(s) {
       Some(v) => v.to_str() == s   // always true
       None => true
   }
   ```

3. With `@derive(Deserialize)`, `T.from_json(JsonValue.Str(s))` is `Ok(v)` exactly when `T.from_str(s) == Some(v)` (§3.6.2).

**`from_str` returns `Option` on purpose.** This is the same choice as `Enum.from_int(n) -> Option[Enum]` above: an arbitrary `Str` may not name a variant, and there is only one way to fail, so there is nothing for an error value to say. It is not a `Result` in the way of Rust's `FromStr`.

**Display.** A Str-backed enum has no `Display` unless it implements one; `Display` is not derivable (§3.6.1). An `impl Display` can write `self.to_str()`, so that `"{Status.InProgress}"` is `in_progress`.

**JSON.** With `@derive(Serialize)`, a Str-backed enum serializes as a JSON string of its backing literal, not as a tagged object (§3.6.2 *Type Mapping*).

**Backing literals rename variants, not fields.** A backing literal gives an enum value its wire spelling. It is not a precedent for renaming struct fields in JSON: `@json("name")` field renaming stays out of v1 (§3.6.2).

> **Reference implementation:** `to_str` does not allocate; it returns a static string. `from_str` compares lengths, then bytes, and does not allocate or hash. This note describes one compiler. It is not a language rule, and other implementations may differ.

#### `Bool` Is Distinct from `Int`

`Bool` and `Int` are different types. A `Bool` is not assignable to an `Int` target, and an `Int` is not assignable to a `Bool` target. This holds at let-bindings, assignments, function arguments, function returns, struct fields and collection elements, and in both directions:

```blink
fn takes_bool(b: Bool) -> Bool { b }

fn main() {
    let a: Bool = 1           // error[TypeError]: declared type Bool but got Int
    let n: Int = true         // error[TypeError]: declared type Int but got Bool
    let r = takes_bool(7)     // error[TypeError]: argument 1 expects Bool, got Int
}
```

**Conditions take only `Bool`.** The condition of `if` and `while`, a match guard, and each operand of `&&`, `||` and `!` must have type `Bool`. An `Int` is never a condition, and an integer literal is no exception: `if n { }`, `while 1 { }` and `!n` on an `Int` are compile errors (§2.19 *No Truthiness*).

**`Bool` does not compare with `Int`.** `==` and `!=` between a `Bool` and an `Int` are compile errors. This differs from enums, which compare with `Int` through their tag. An enum has a documented numeric identity (`Enum.to_int()`), and a `Bool` has none: `==` is `Eq.eq(self, other: Self)`, and a `Bool` never reads as 0 or 1 (§3.6 *Arithmetic Traits*). Write the test directly:

| Rejected | Write |
|---|---|
| `flag != 0`, `flag == 1` | `flag` |
| `flag == 0`, `flag != 1` | `!flag` |
| `if n { }` where `n: Int` | `if n != 0 { }` |
| `let b: Bool = 1` / `0` | `true` / `false` |
| `let n: Int = flag` | `let n = if flag { 1 } else { 0 }` |

A function that answers a yes/no question returns `Bool`, not `Int`: `fn is_digit(c: Int) -> Bool`, never `-> Int` with 0 and 1.

**Patterns follow the same rule.** A literal pattern must have the scrutinee's type. An integer pattern against a `Bool` scrutinee, or a `true`/`false` pattern against an `Int` scrutinee, is a compile error:

```blink
fn main() {
    let b = true
    let s = match b {
        1 => "one"        // error[TypeError]: pattern of type Int cannot match a value of type Bool
        _ => "other"
    }
}
```

An exhaustive `match` on a `Bool` needs only `true` and `false` arms (§3.5 *Exhaustiveness*). This is sound because every `Bool` value is `true` or `false`.

**No conversion methods.** `Bool` has no `to_int()`, and `Int` has no `to_bool()`; there is no `Bool.from_int`. The conversions are one expression each: `if b { 1 } else { 0 }` for `Bool` to `Int`, and `n != 0` for `Int` to `Bool`. There is no cast operator.

**Every `Bool` is `true` or `false`.** No program can make a `Bool` hold any other value. The type rules above close the paths inside Blink, and values that come in from C are made canonical at the FFI boundary (§9.1.3 *`Bool` at the FFI boundary*).

**Diagnostics.** Each rejected form reports `error[TypeError]` (E0300) with the caret under the offending operand, the fixed note `Blink has no truthiness`, and a machine-applicable `help:` that gives the rewrite from the table above:

```
error[TypeError]: if condition must be Bool, got Int
  --> a.bl:3:8
  |
3 |     if n { io.println("x") }
  |        ^ Int
  note: Blink has no truthiness
  help: compare explicitly: `n != 0`
```

A call to `.to_int()` on a `Bool` reports the missing method, with a `help:` line that gives `if b { 1 } else { 0 }`.

#### Generic Types

Type parameters use square brackets:

```blink
type Pair[A, B] {
    first: A
    second: B
}

type Tree[T] {
    Leaf(value: T)
    Branch(left: Tree[T], right: Tree[T])
}

type Either[L, R] {
    Left(L)
    Right(R)
}
```

Type parameters are inferred at construction sites when possible:

```blink
let pair = Pair { first: "hello", second: 42 }  // Pair[Str, Int]
let tree = Tree.Branch(Tree.Leaf(1), Tree.Leaf(2))              // Tree[Int]
```

#### Explicit Type Application

A generic function's type parameters may also be supplied **explicitly**, in square brackets written directly after the callee:

```blink
let forecast = json.decode[Forecast](body)?
let buf = alloc_ptr[U8]()
```

Explicit type application is a third supply mechanism alongside inference at a construction site and a type annotation on the binding. All three name the same type parameters and differ only in where the program writes them. Brackets in this position can never be confused with indexing or comparison — Blink has no index operator, and element access is `.get()` (§2.6).

**No erasure.** Every type parameter a declaration binds is part of that declaration's instantiation, whether or not a parameter type or the return type mentions it. `probe[Int]()` and `probe[Str]()` are distinct instantiations. A type parameter is never dropped, never defaulted, and never merged with another instantiation's — the guarantee §3.4 *Under-Determined Types* makes at a binding, applied to a declaration. A method is a declaration: its own binders join the binders of its impl in its instantiation (§3.6 *Method Type Parameters*).

**When brackets are mandatory.** A type parameter is **supplied by the signature** when it occurs in a parameter type or in the return type: inference solves it from the call's arguments, or from the annotation on the binding the call feeds. A type parameter the signature does not supply has no other source, so every call must write it:

```blink
fn probe[T]() -> Int { 1 }       // T occurs in no parameter type and not in the return type

fn main() {
    let n = probe[Int]()         // OK -- the call supplies T
    let m = probe()              // error[CannotInferType]: type parameter `T` of `probe` has
                                 //   no source -- it is bound by the declaration but supplied
                                 //   by neither a parameter nor the return type
}
```

Whether a type parameter is supplied by the signature is decidable from the signature alone — no call site, and no function body, is consulted.

**A generic function named as a value.** A generic function's name may be written wherever a function value is expected, with no arguments and no brackets. The expected type is a source of type information exactly as a parameter type is, and the declaration's binders are solved by unifying its type against it:

```blink
fn identity[T](x: T) -> T { x }

fn apply(f: fn(Int) -> Int, n: Int) -> Int { f(n) }

fn main() {
    let r = apply(identity, 3)            // OK -- the parameter type `fn(Int) -> Int` fixes T = Int
    let g: fn(Str) -> Str = identity      // OK -- the annotation fixes T = Str
    io.println("{r}")
    io.println(g("ok"))
}
```

No separate rule governs the bare form. A reference whose binders the expected type does not fix is under-determined, and that is `error[CannotInferType]` (E0301) like every other under-determination — reported at the reference, where its repair attaches:

```blink
fn identity[T](x: T) -> T { x }

fn main() {
    let f = identity                      // error[CannotInferType] -- intentional-error example
                                          //   `T` is unbound at this reference and nothing supplies it
                                          // help: annotate the binding:
                                          //   `let f: fn(Int) -> Int = identity`
}
```

The first `help:` names the **annotation**, not a bracket form. Brackets on a callee supply type arguments to a *call*; this position has no call, so there is nothing for them to attach to. Writing them anyway — `let f = identity[Int]` — is `error[TypeArgsWithoutCall]` (E0314, §3.4 *Postfix Brackets That Are Not a Type Application*).

*Rationale.* The rule this replaces refused `apply(identity, 3)` and accepted `let f = identity` followed by `apply(f, 3)` — the same value, one line apart, separated by where it was written rather than by anything about its type. A rule that distinguishes a term from its own η-expansion is a syntactic filter standing in a typing rule's position, and its prescribed repair — wrapping the name in a closure — means the same program. It refused one spelling of an identical program, it was defeated by one `let`, and it has been deleted rather than restated.

**A call from a fn to itself.** A call in the body of a generic fn to that same fn follows the rule of any other call. The call has its own type parameters, and the compiler solves them from the arguments, from the expected type and from a written list. They are not the type parameters of the enclosing fn. So the type arguments of a self-call can differ from the type parameters of the fn, and moving a body into a helper fn does not change whether it compiles. A redundant list is not required here either.

```blink
fn swap[A, B](a: A, b: B, n: Int) -> Int {
    if n == 0 { return 0 }
    swap(b, a, n - 1)            // ok: A becomes B, and B becomes A
}

fn swap2[A, B](a: A, b: B, n: Int) -> Int {
    if n == 0 { return 0 }
    swap2[B, A](b, a, n - 1)     // ok: the same call with a written list
}
```

A self-call that gives a type parameter back to itself in a larger type is E0324 (§3.4 *Limit on Generic Instances*). No type parameter is fixed to the one of the enclosing fn.

A self-call has no special source for a type parameter. If no argument, no expected type and no written list fixes a type parameter, the call is `error[CannotInferType]` (E0301), as a call to another fn is. The help writes the list with the exact count, and that list is a repair that compiles:

```blink
fn e[T](xs: List[T], n: Int) -> Int {
    if n == 0 { return xs.len() }
    e([], n - 1)                 // error[CannotInferType] (E0301): type parameter `T` of `e` is unbound at this call
                                 //   and nothing supplies it
                                 //   help: write the type arguments at this call: `e[T]([], n - 1)`
}
```

A self-call of this kind compiled before, because the compiler held its type parameters fixed to those of the enclosing fn. The new rejection follows §8.16.1 *Rollout of a new error*.

The same holds for each value with no type of its own:

```blink
fn c[T](xs: List[T], n: Int) -> Int {
    if n <= 0 { return xs.len() }
    let f = fn(k: Int) -> Int { c([], k) }   // error[CannotInferType] (E0301) at `c([], k)`: write `c[T]([], k)`
    f(n - 1)
}

fn d[T](xs: List[T], n: Int) -> Int {
    if n <= 0 { return xs.len() }
    let ys = []                  // error[CannotInferType] (E0301) at the `let`: write `let ys: List[T] = []`
    d(ys, n - 1)
}

fn m[K: Hash, V](mp: Map[K, V], n: Int) -> Int {
    if n <= 0 { return mp.len() }
    m(Map.new(), n - 1)          // error[CannotInferType] (E0301): write `m[K, V](Map.new(), n - 1)`
}

fn o[T](xs: Option[T], n: Int) -> Int {
    if n <= 0 { return 0 }
    o(None, n - 1)               // error[CannotInferType] (E0301): write `o[T](None, n - 1)`
}
```

An expected type or an annotation still fixes the type parameter, as at a call to another fn:

```blink
fn t[T](xs: List[T], n: Int) -> List[T] {
    if n <= 0 { return xs }
    t([], n - 1)                 // ok: the return type `List[T]` is the expected type of the tail
}

fn u[T](xs: List[T], n: Int) -> Int {
    if n <= 0 { return xs.len() }
    let e: List[T] = []
    u(e, n - 1)                  // ok: the annotation fixes the element type
}
```

A method's own type parameter follows the same rule. A type parameter of the impl, which the receiver fixes, does not:

```blink
trait Tm { fn m[U](self, xs: List[U], n: Int) -> Int }
type Holder[T] { v: T }
impl[T] Tm for Holder[T] {
    fn m[U](self, xs: List[U], n: Int) -> Int {
        if n <= 0 { return xs.len() }
        self.m([], n - 1)        // error[CannotInferType] (E0301): type parameter `U` of `m` is unbound at this call
                                 //   help: write `self.m[U]([], n - 1)`
    }
}

trait Tn[T] { fn m(self, xs: List[T], n: Int) -> Int }
type Cell[T] { v: List[T] }
impl[T] Tn[T] for Cell[T] {
    fn m(self, xs: List[T], n: Int) -> Int {
        if n <= 0 { return xs.len() }
        self.m([], n - 1)        // ok: the receiver fixes `T` of the impl
    }
}
```

**A payload variant named as a value.** A variant with a positional payload, written with no argument list, is a function value. It may stand wherever a function value is expected, as a generic function's name may. A variant `V(P1, ..., Pn)` of the enum `E[ᾱ]` has the type `fn(P1, ..., Pn) -> E[ᾱ]`: one parameter for each payload type, in declaration order, and an empty effect row. A payload of two or more types gives that many parameters, not one tuple parameter. The binders `ᾱ` are the type parameters of the enum, and the rule above solves them: the expected type fixes them, and a reference whose binders nothing fixes is `error[CannotInferType]` (E0301) at the reference.

The rule covers the prelude variants and user variants alike. `Some` is `fn(T) -> Option[T]`, `Ok` is `fn(T) -> Result[T, E]`, and `Err` is `fn(E) -> Result[T, E]`. `Option.Some`, `Result.Ok` and `Result.Err` are the same values. A user variant is qualified, as in every expression: a bare `Leaf` is still `error[UnqualifiedVariant]` (E0554, *Variant Construction*), and this rule does not apply to it.

```blink
type Tree {
    Leaf(Int)
    Node(Tree, Tree)
    Empty
}

fn main() {
    let xs = [1, 2, 3]
    let opts = xs.map(Some)                         // OK -- fn(Int) -> Option[Int]; map's parameter fixes T = Int
    let leaves = xs.map(Tree.Leaf)                  // OK -- fn(Int) -> Tree
    let tree = leaves.fold(Tree.Empty, Tree.Node)   // OK -- fn(Tree, Tree) -> Tree: two parameters
    let f: fn(Int) -> Option[Int] = Some            // OK -- the annotation fixes T = Int
    let rs: List[Result[Int, Str]] = xs.map(Ok)     // OK -- the annotation fixes E = Str
}
```

`let f = Some` has no expected type, so nothing fixes `T`. In `xs.map(Ok)`, the parameter of `map` fixes `T`, but nothing fixes `E`. Each is E0301 at the reference, and the help names an annotation that fixes the binders:

```blink
fn main() {
    let xs = [1, 2, 3]
    let f = Some                  // error[CannotInferType] -- intentional-error example
                                  //   `T` of `Some` is unbound at this reference and nothing supplies it
                                  // help: annotate the binding:
                                  //   `let f: fn(Int) -> Option[Int] = Some`
    let rs = xs.map(Ok)           // error[CannotInferType] -- intentional-error example
                                  //   `E` of `Ok` is unbound at this reference and nothing supplies it
                                  // help: annotate the binding:
                                  //   `let rs: List[Result[Int, Str]] = xs.map(Ok)`
}
```

A labelled positional payload drops its labels, as every function value does (§2.13 *Limit of the guard*). For `Circle(radius: Float, tag: Int)` of `Figure`, `Figure.Circle` is `fn(Float, Int) -> Figure`.

Three forms are not this function value:

- **A variant with named fields** (a brace payload) is not a function value. It has no positional form, so it names no function. Naming it with no brace literal is `error[TypeError]` (E0300), and the help writes a closure.
- **A variant with no payload** is a value of its enum, never `fn() -> E`. Where a function is expected, it is a type mismatch (E0300), and the help writes a closure that returns the variant.
- **`Ok` as a value** is only the one-parameter function `fn(T) -> Result[T, E]`. Where `fn() -> Result[(), E]` is expected, it is a type mismatch (E0300), and the help writes `fn() { Ok(()) }`.

A wrong number of parameters is also a type mismatch (E0300): `Tree.Node` has two parameters, so it does not fit `fn(Tree) -> Tree`, and it does not fit a function of one tuple parameter.

```blink
type Tree {
    Leaf(Int)
    Node(Tree, Tree)
    Empty
}

type Shape {
    Circle { radius: Float }
    Point
}

type Color { Red, Green }

fn later(f: fn() -> Color) -> Color { f() }

fn main() {
    let ss = [1.0, 2.0].map(Shape.Circle)       // error[TypeError] -- intentional-error example
                                                // help: write `fn(r) { Shape.Circle { radius: r } }`
    let c = later(Color.Red)                    // error[TypeError]: a type mismatch -- intentional-error example
                                                // help: write `fn() { Color.Red }`
    let k: fn() -> Result[(), Str] = Ok         // error[TypeError]: a type mismatch -- intentional-error example
                                                // help: write `fn() { Ok(()) }`
    let g: fn(Tree) -> Tree = Tree.Node         // error[TypeError]: a type mismatch -- intentional-error example
    let pairs = [(Tree.Empty, Tree.Empty)]
    let ts = pairs.map(Tree.Node)               // error[TypeError]: a type mismatch -- intentional-error example
                                                //   `map` expects a function of one `(Tree, Tree)` parameter
}
```

```
error[TypeError]: variant `Shape.Circle` has named fields and is not a function value
  help: write `fn(r) { Shape.Circle { radius: r } }`
```

*Rationale.* `Some` and `fn(x) { Some(x) }` are the same term, so the rationale above applies word for word: a rule that refused `xs.map(Some)` would refuse one spelling of an identical program. A brace payload has no call form, so no one closure is equal to it. A variant with no payload is a value, not a function: `Color.Red` and `fn() { Color.Red }` are different terms.

**A type-scoped or associated function named as a value.** `T.name`, written with no argument list, is a function value when `name` is a function in the `T.` namespace (§2.12.3). It may stand wherever a function value is expected, as a generic function's name may. The rule covers four forms: a type-scoped function (`Duration.ms`), a type-scoped function on a generic type (`Stack.empty`), an associated function that a trait impl gives `T` (`W.make`, `Int.default`), and an associated function reached through a type parameter (`T.from`). Method syntax does not reach it (§2.12.3). A method that takes `self` is not a function value through its type: `Str.len` is E0567 (*A method called through its type name*, above). It is a function value through its trait (*A trait-qualified method named as a value*, below).

The type is the declaration's type, `fn(P1, ..., Pn) -> R`. A trait associated function reads `Self` as the head type: `W.make` is `fn(Int) -> W`. Through a type parameter `T`, the name `T` is the parameter itself, not a binder: `T.from` in a function with the bound `T: From[U8]` is `fn(U8) -> T`, and nothing is left to solve. The binders of a function are its own list after the name (§2.12.3 *Functions on a generic type declare their own binders*) and no other: `fn Stack.empty[T]()` has the binder `T`, and the type head gives none. The rule above solves them. The expected type fixes them, and a reference whose binders nothing fixes is `error[CannotInferType]` (E0301) at the reference. The note names the reference and the binder. Brackets with no call, as in `Stack.empty[Int]`, are `error[TypeArgsWithoutCall]` (E0314).

```blink
type Stack[T] {
    items: List[T]
}

pub fn Stack.empty[T]() -> Stack[T] {
    Stack { items: [] }
}

pub fn Stack.one[T](x: T) -> Stack[T] {
    Stack { items: [x] }
}

trait Make {
    fn make(n: Int) -> Self
}

type W {
    v: Int
}

impl Make for W {
    fn make(n: Int) -> W { W { v: n } }
}

fn widen_all[T: From[U8]](bs: List[U8]) -> List[T] {
    bs.map(T.from)                                 // OK -- fn(U8) -> T; T is the parameter, so nothing is left to solve
}

fn main() {
    let f = Duration.ms                            // OK -- fn(Int) -> Duration; it has no binders, so it needs no expected type
    let ds = [1, 2].map(Duration.ms)               // OK -- List[Duration]
    let ss = [1, 2].map(Stack.one)                 // OK -- fn(Int) -> Stack[Int]; map's parameter fixes T = Int
    let e: fn() -> Stack[Int] = Stack.empty        // OK -- the annotation fixes T = Int
    let g: fn(Int) -> W = W.make                   // OK -- Self is W
    let h: fn() -> Int = Int.default               // OK -- Self is Int
}
```

A reference whose binders nothing fixes, and a bracket list with no call, are errors. The first is E0301 at the reference, and its help names an annotation that fixes the binder:

```blink
fn main() {
    let e = Stack.empty                  // error[CannotInferType] -- intentional-error example
                                         //   `T` of `Stack.empty` is unbound at this reference and nothing supplies it
                                         // help: annotate the binding:
                                         //   `let e: fn() -> Stack[Int] = Stack.empty`
    let b = Stack.empty[Int]             // error[TypeArgsWithoutCall] -- intentional-error example
}
```

**A name that two impls give.** When two trait impls give `T` the same name, a bare `T.name` is `error[AmbiguousMethodCall]` (E0522) at the reference, as the call is. `(Trait for T).name` with no call is not a value (§3c.4 *Impl-Qualified Calls*), so the help does not print it. The help prints a closure that calls the impl-qualified function: `fn(n) { (Alpha for Widget).make(n) }`.

**The call and the value.** `T.name` and `T.name(...)` are different terms. `let s: Stack[Int] = Stack.empty` is `error[TypeError]` (E0300), a type mismatch: a function value is not a `Stack[Int]`. The help says to call it: `Stack.empty()`.

```blink
fn main() {
    let s: Stack[Int] = Stack.empty      // error[TypeError]: a type mismatch -- intentional-error example
                                         // help: call it: `Stack.empty()`
    let w = [1, 2].map(Widget.make)      // error[AmbiguousMethodCall] -- intentional-error example
                                         //   `make` is in `Alpha` and `Beta` for `Widget`
                                         // help: write a closure that names one impl:
                                         //   `fn(n) { (Alpha for Widget).make(n) }`
                                         //   `fn(n) { (Beta for Widget).make(n) }`
}
```

*Rationale.* `Duration.ms` and `fn(n) { Duration.ms(n) }` are the same term, so the rationale above applies word for word: a rule that refused `xs.map(Duration.ms)` would refuse one spelling of an identical program, and the repair it prescribed would be a closure. No new rule is needed: the §3.4 rule that types a top-level function's name types `T.name`.

**A trait-qualified method named as a value.** `Trait.m`, written with no argument list, depends on the method. The rule is the one for `Some` above: the name is legal exactly when its closure form is legal at that place, and it then has the type of that closure.

- **A method that takes plain `self` is a function value.** Its type is the declared type of the method with the receiver as the first parameter: `fn(Self, P2, ..., Pn) -> R`, with the effect row of the method. `Same.same` is `fn(Self, Self) -> Bool`, `Display.display` is `fn(Self) -> Str`, and `Clone.clone` is `fn(Self) -> Self`. `Self`, the type parameters of the trait and the type parameters of the method are the binders of the reference. The expected type fixes them. `Self` comes from the receiver parameter of the expected function type, which is the place that the receiver argument fills in the call `Same.same(x, y)`. The value never takes more type information than the call takes.
- **A method that declares `mut self` is not a value.** `Append.add` with no argument list is `error[MutationRequiresMut]` (E0610) at the reference, for each `Self`, also a type that holds a `List`. The closure form `fn(p, x) { p.add(x) }` is the same error at `p`, because `p` is not `mut`. A function type has no `mut`, so a call through the value could not show that its first argument changes. The second example below shows the help.
- **Nothing fixes a binder.** The error is `error[CannotInferType]` (E0301) at the reference. The help names an annotation.
- **The fixed `Self` has no impl of the trait.** The error is `error[TraitBoundNotSatisfied]` (E0306) at the reference.
- **An associated function has no `self`.** `From.from` and `Alpha.make`, named with no call, are `error[AssociatedFnThroughTrait]` (E0568) at the reference. It is the code of the call `From.from(3)` (§3c.4 *Impl-Qualified Calls*). The trait names no type whose impl to run, and `Self` never comes from a return slot or from an expected type. The closure `fn(n) { From.from(n) }` is the same error, so the name is not a value.

```blink
trait Same {
    fn same(self, o: Self) -> Bool
}

impl Same for Int {
    fn same(self, o: Self) -> Bool { self == o }
}

@derive(Clone)
type U { n: Int }

impl Display for U {
    fn fmt(self, mut sb: StringBuilder) { sb.write("U({self.n})") }
}

type W { v: Int }

impl From[Int] for W {
    fn from(x: Int) -> W { W { v: x } }
}

fn main() ! IO {
    let f: fn(Int, Int) -> Bool = Same.same   // OK -- Self = Int
    let xs = [U { n: 1 }, U { n: 2 }]
    let ys = xs.map(Clone.clone)              // OK -- map's fn(U) -> R fixes Self = U, so R = U
    let ss = xs.map(Display.display)          // OK -- ss: List[Str]
    let ok = [1, 2].map(W.from)               // OK -- a type-scoped value, as above
    io.println("{f(1, 1)} {ys.len()} {ss.len()} {ok.len()}")   // prints: true 2 2 2
}
```

```blink pending
type Page { b: Bytes }

trait Append {
    fn add(mut self, x: Int)
}

impl Append for Page {
    fn add(mut self, x: Int) { self.b.push(x) }
}

fn main() {
    let mut s = Page { b: Bytes.new() }
    let f: fn(Page, Int) = Append.add       // error[MutationRequiresMut] at `Append.add`
                                            // help: name the receiver in a closure:
                                            //   `fn(x) { s.add(x) }`
    let g = fn(x: Int) { s.add(x) }         // OK: a call to `g` changes `s`
    let h = fn(mut p: Page, x: Int) -> Page {
        p.add(x)                            // OK: changes the copy `p`
        p
    }
    g(1)
    s = h(s, 2)
    io.println("{s.b.len()}")
}
```

```blink
fn main() {
    let g = Same.same                           // error[CannotInferType] -- intentional-error example
                                                //   `Self` of `Same.same` is unbound at this reference and nothing supplies it
                                                // help: annotate the binding:
                                                //   `let g: fn(Int, Int) -> Bool = Same.same`
    let h: fn(Str, Str) -> Bool = Same.same     // error[TraitBoundNotSatisfied] -- `Str` does not implement `Same`
    let ws: List[W] = [1, 2].map(From.from)     // error[AssociatedFnThroughTrait]
                                                // help: name it through the type: `W.from`
}
```

The help of E0568 names the type-scoped value when the expected type fixes `Self`: `W.from` is a legal value that names its own type, so the fixed program takes its meaning from its text and not from inference. The help is a machine-applicable fix only when all of these are true:

1. the expected type fixes `Self` to one type;
2. that type has one impl that gives the name, so the site is not E0522;
3. the rewritten site passes the checker and adds no diagnostic (the rule of E0505).

When one condition is false, the help writes `Type.from` with `Type` as a placeholder, and there is no fix. No help names the form `(Trait for T).m`.

*Rationale.* `Same.same` and `fn(a, b) { Same.same(a, b) }` are the same term, as `Some` and `fn(x) { Some(x) }` are. A rule that refused `xs.map(Clone.clone)` would refuse one spelling of a program that compiles, as the rule for a generic function would. Each shape follows the call: `Clone.clone(a)` is legal, so `Clone.clone` is a value. `Str.len` is E0567 as a call and as a read (*A method called through its type name*, above), so it stays an error. `From.from(3)` is an error, so `From.from` is an error. `(Alpha for Widget).make` with no call stays "not a value" (§3c.4 *Impl-Qualified Calls*), and this rule does not change it.

**Where the error is reported.** `error[CannotInferType]` (E0301) is reported **where its repair attaches**. For an under-determined *binding* that is the `let` (§3.4 *Under-Determined Types*). For a type parameter with no source it is the call's type-argument position, because that is where the brackets go — including when the call stands alone as a statement and there is no binding to annotate:

```blink
fn main() {
    probe()                      // error[CannotInferType] reported at the call, not at a binding
}
```

**Two repairs, in a fixed order.** When a call is under-determined *and* the declaration binds a type parameter nothing supplies, two repairs exist: write the type argument at this call, or delete the binder from the declaration. The order in which a diagnostic offers them is **normative, not presentational** — a tool, or a reader, applies the first `help:` and stops.

**Deleting the binder is offered first** whenever the lint below reports it as removable. Both repairs make the program compile, but only the deletion discharges both diagnostics at once, and it discharges them for every other call of that declaration rather than for this one. Offering the type argument first would make the path of least resistance "write `[Int]` and leave a meaningless binder in place" — one keystroke in an editor, applied unread, at every call site of a declaration whose signature is the actual defect. Where the binder is *not* removable, the type argument is the only repair and is offered alone.

**All type-argument lists obey one discipline.** Wherever a program may write a type expression, it may write its type arguments explicitly, and the rules are the same in every position — a callee, a parameter type, a return type, a field type, a nested type argument, or a struct-literal head:

```blink
let r = Registry[User] { entries: [] }      // OK -- brackets on a struct-literal head
```

- **All or none.** A type-argument list supplies every one of the declaration's type parameters or none of them. There is no partial application and no placeholder for "infer this one."
- **Arity is exact.** Supplying the wrong count is `error[TypeArgArity]` (E0303) in every position — at a callee exactly as in a type position (§3.4 *Kind-Correctness*) — not a prompt to infer the remainder.
- **Bounds are checked against the arguments as written.** An explicit type argument satisfies the binder's bounds or the program is rejected; explicitness never bypasses a bound. This holds for a bound written on a function and for a bound written on a type declaration (§3.6 *Bounds on a Type Declaration*). The error is E0306, or E0523 for a `Display` bound (§3.6 *Trait Bounds*).

**A redundant type-argument list is permitted and carries no diagnostic.** When inference would have reached the same answer, writing the arguments anyway is neither an error nor a warning nor a lint — exactly as `let x: Int = 1` is permitted where `let x = 1` would do. A diagnostic here would be non-monotonic: adding an annotation elsewhere in the program could make an untouched line retroactively noisy.

**Phantom type parameters are legal in user code.** Because no binder is erased, a type parameter mentioned by no field is supplied by the type annotation and keeps its instantiations distinct:

```blink
type Meters {}
type Feet {}

type Tagged[C] {
    source: Str
}

let m: Tagged[Meters] = Tagged { source: "12.5" }
let f: Tagged[Feet] = Tagged { source: "41.0" }     // a distinct type from Tagged[Meters]
```

`Tagged[Meters]` and `Tagged[Feet]` are different types, and neither is assignable to the other. This pattern is not reserved to compiler-known types — it is the same mechanism the compiler-known `Template[C]` uses (§3b.5), available to user code on the same terms. A phantom parameter that has a bound is checked at the annotation, although no value holds the argument (§3.6 *Bounds on a Type Declaration*).

**Lint: a type parameter that occurs nowhere.** `W0604 UnusedTypeParamBinder` fires when **the type parameter occurs nowhere in the declaration or its body.** That is the whole gate, and it is decided by inspection of one declaration:

```blink
fn tag[T]() -> Int { 1 }                       // W0604 -- T occurs nowhere; the binder is removable

fn assert_serializable[T: Serialize]() { }     // no warning -- T occurs in its own bound
fn probe[T]() -> Int { let xs: List[T] = [] xs.len() }  // no warning -- T occurs in the body
fn cell[T]() -> Ptr[T] { alloc_ptr[T]() }      // no warning -- T occurs in the return type
```

A **bound is an occurrence.** `T: Serialize` partitions the instantiations into well-typed and ill-typed, so the binder decides which programs exist: `assert_serializable[NotSerializable]()` is rejected and `assert_serializable[User]()` is accepted. Deleting that binder would accept both. A declaration whose only mention of `T` is its bound is a compile-time assertion, and warning that `T` is unused would assert something untrue about the code.

*Rationale.* The gate is drawn where it is because **W0604 fires exactly when deleting the binder is a safe edit** — when the declaration still compiles afterwards and means the same thing, so the fix the lint prescribes cannot break working code. Occurrence is what makes that property checkable: any mention of `T` anywhere in the declaration or its body is a way the declaration could depend on `T`, and a mention in a body form the language has not been given yet is still a mention. Stated as a predicate the counterfactual needs machinery the gate does not — the comparison is between programs modulo the mechanical erasure of type-argument lists at call sites, since deleting any binder turns `tag[Int]()` into an arity error on its own. The occurrence clause is the rule; safety of the prescribed edit is the reason the rule is drawn there. If a future type position lets a body depend on `T` without naming it, this rationale is the criterion for amending the clause.

**A method binder.** For a function, and for an inherent method, the gate above is the whole rule. For a method of a trait, it is the same gate, applied to the one declaration that can be the whole method. A required method and an open default method have more than one body: an impl may provide or override the method in another file or package, and that body may use the binder. Deleting the binder is then not a safe edit, because every impl that repeats it (§3.6 *Method Type Parameters*) would stop compiling. So W0604 does not fire on a required method or an open default method. A `final` default method (§3.6 *Trait Declaration*) has one body and no impl can override it, so the declaration is the whole method, and W0604 fires on it by the gate above. An impl method of a trait never gets W0604, because the trait forces the impl to repeat the binder.

```blink
trait Odd {
    fn odd[U](self) -> Int                        // no W0604: an impl body may use U
}

trait Odd3 {
    fn odd3[U](self) -> Int { 1 }                 // no W0604: an override may use U
}

trait Odd2 {
    final fn tag[U](self) -> Int { 1 }            // W0604: U occurs nowhere, and no impl can override this method
}

type A { n: Int }

impl Odd for A {
    fn odd[U](self) -> Int { let xs: List[U] = []  xs.len() }   // no W0604: E0906 forces this binder
}
```

The `help:` of W0604 on a `final` method says that no impl can override the method. The bare call `a.odd()` is still `error[CannotInferType]` (E0301) at the call, and the brackets are the repair (§3.6 *Method Type Parameters*).

W0604 is a warning and not an error: a binder nothing supplies is still callable, because the brackets reach it. Nothing about such a declaration is unsound — it is merely a declaration whose every call must carry a type argument that changes nothing, and the lint is what keeps those out of a codebase.

#### Kind-Correctness of Type Expressions

Every type expression written in a **type position** — a parameter type, a return type, a field type, a binding annotation, or a nested type argument — must denote a complete type. A type constructor of arity *n* denotes a complete type only when it is applied to exactly *n* type arguments. Writing a constructor with the wrong number of arguments — including **none** — does not denote a type; it is `error[TypeArgArity]` (E0303).

```blink
fn relay(src: Channel, dst: Channel) { }   // error[TypeArgArity]: `Channel` takes 1 type argument, 0 were given
```

`Channel` is a type constructor of arity 1, so `Channel` standing alone is not a type — it is a constructor with its argument missing. The same rule rejects a partially applied constructor and an over-applied one:

```blink
fn f(m: Map[Str]) { }          // error[TypeArgArity]: `Map` takes 2 type arguments, 1 was given
fn g(xs: List[Int, Str]) { }   // error[TypeArgArity]: `List` takes 1 type argument, 2 were given
```

This is one rule, not three cases. Under-application (too few arguments, of which the bare name is the *k* = 0 extreme) and over-application (too many) are the same failure — a type expression whose applied arity does not match the constructor's declared arity — and carry the same code in both directions.

**The rule is uniform across builtins and user generics.** `Channel`, `List`, `Map`, `Set`, and `Option` are type constructors on exactly the terms a user's `type Registry[T]` is; none is a special case. A bare `Registry` in a type position is `error[TypeArgArity]` for the same reason a bare `Channel` is.

```blink
type Registry[T] {
    entries: List[T]
}

fn lookup(r: Registry) { }      // error[TypeArgArity]: `Registry` takes 1 type argument, 0 were given
```

**A callee and a struct-literal head are term positions, and the rule covers every list written there.** In a type position an absent list counts as zero arguments. In a term position an absent list is not an application: inference supplies the binders, and a binder it cannot fix is `error[CannotInferType]` (E0301, §3.4 *Explicit Type Application*). That is why `Pair { first: "hi", second: 1 }` and `probe()` are judged by inference and not by this rule. A list that *is* written in a term position must supply exactly as many arguments as the declaration binds, and the wrong count is `error[TypeArgArity]` (E0303) — the same code as in a type position, because it is the same failure:

- At a callee, the count is the called declaration's **own** binders. The binders of an impl come from the receiver, since impl selection admits no type-argument list (§3.6).
- A non-generic declaration binds zero, and so does a local value. A list on either is always the wrong count.

```blink
fn decode[T](s: Str) -> T { ... }
fn plain(n: Int) -> Int { n }

type Registry[T] {
    entries: List[T]
}

fn main() {
    let a = decode[Forecast, Str](body)          // error[TypeArgArity]: `decode` takes 1 type argument, 2 were given
    let b = plain[Int](3)                        // error[TypeArgArity]: `plain` takes 0 type arguments, 1 was given
                                                 // help: delete the list: `plain(3)`
    let r = Registry[User, Int] { entries: [] }  // error[TypeArgArity]: `Registry` takes 1 type argument, 2 were given
    let p = Pair { first: "hi", second: 1 }      // OK -- term position, no list, inference supplies the binders
}
```

**A rejected list supplies nothing.** When E0303 fires on a list, the list binds none of the declaration's type parameters. Neither `error[CannotInferType]` (E0301) nor `error[TraitBoundNotSatisfied]` (E0306) is reported for the binders of that call: an ill-arity list has no argument *i* for binder *i*, so "unbound" and "bound not met" have no meaning there. Fixing the count is the converging repair (§3.1 rule 3).

**E0303 is decided when the head resolves, from the declaration's binder count and the written list alone.** For a method callee (`x.decode[A, B]()`), the receiver's type selects the method, so the count is checked once that type is known. The call's own arguments play no part in the check. E0303 is reported instead of E0301 and E0306. A constructor's arity is a property of its declaration alone, so the mismatch is known the moment the head is resolved. This is what distinguishes E0303 from `error[CannotInferType]` (E0301, §3.4 *Under-Determined Types*): E0301 fires when inference *terminates* with a type variable no use ever fixed; E0303 fires when a type expression was never well-formed to begin with. A bare `Channel` annotation is not an unsolved variable that a later use might constrain — it names a slot the program neglected to fill, and no downstream use can fill an argument the annotation did not open. The two never co-fire on the same type expression: a well-formed constructor application may leave a variable under-determined (E0301), but an ill-formed one is rejected first (E0303).

**The repair depends on the case, and the first `help:` offered is normative** (§3.4 *Explicit Type Application*):

| Case | Example | Repair offered first |
| --- | --- | --- |
| Bare constructor, a type parameter is in scope | `fn relay[T](src: Channel)` | apply the parameter in scope — `Channel[T]` |
| Bare constructor, no type parameter is in scope | `fn relay(src: Channel)` | declare a binder on the enclosing declaration and apply it — `fn relay[T](src: Channel[T], dst: Channel[T])` |
| Under-applied (some, too few) | `Map[Str]` | supply the missing argument — `Map[Str, V]` |
| Over-applied (too many) | `List[Int, Str]` | remove the extra argument — `List[Int]` |
| Term position, and inference fixes every binder once the list is gone | `pair[Int, Str, Bool](1, "a")` | delete the list — `pair(1, "a")` |
| Term position, and inference does not fix every binder | `probe[Int, Str]()` | write the list with the exact count, naming the binders — `probe[T]()` |

The binder-declaring repair is offered **only** when the constructor is bare *and* no type parameter already in scope can fill the slot. Where a parameter is in scope, applying it is the whole repair; suggesting a fresh binder there would shadow an available one.

In a term position, deleting the list is offered first whenever inference then fixes every binder. That edit always compiles, because a redundant list is never required (§3.4 *Explicit Type Application*), and it needs no guess about which of the written arguments the author meant. The exact-count list is offered only when deletion would leave a binder with no source.

**Trait references are not type expressions and are outside this rule.** A trait name in a bound (`T: Ord`) or an impl header does not occupy a type position — it constrains a type parameter rather than denoting a type (§3.6). Its arguments are governed by `error[TraitArgArity]` (E0910), the impl-header specialization of the same arity principle. So a generic signature that mentions a trait only in a bound is well-formed under E0303:

```blink
fn sort[T: Ord](xs: List[T]) -> List[T] { xs }   // OK -- `Ord` is a bound, not a type expression;
                                                  //       `List[T]` is a complete type
```

One principle — a constructor is applied to its exact arity — surfaces as E0303 in type and term positions and E0910 in trait positions, because the repair and the surrounding grammar differ between the two.

#### Postfix Brackets That Are Not a Type Application

Blink has no index operator (§2.6). A postfix `[...]` after an expression is legal only as a type-argument list written directly before `(` (a call) or `{` (a struct-literal head). Every other bracket suffix is an error. The **contents of the brackets** decide which error, checked in this order:

1. **Any item is a value:** `error[NoIndexOperator]` (E0313), whether or not a call follows.
2. **Every item is a type:** the brackets are a type-argument list, and their count is checked against the head (§3.4 *Kind-Correctness*). The wrong count is `error[TypeArgArity]` (E0303). A value head, or a non-generic declaration, binds zero.
3. **The list is well-formed, and no `(` or `{` follows:** `error[TypeArgsWithoutCall]` (E0314).

An item is a **type** when it parses as a type expression and every name in it resolves in the type namespace (§2.12.1): to a type, a type alias, or a type parameter in scope. Every other item is a **value**: a literal, a local, a constant, or any other expression. Name resolution decides this in every case, so the code never depends on the receiver's type. `xs[i]` and `self.items[i]` get the same code at the same stage.

**A name in both namespaces.** A bracket item is in type position, so each name in it resolves the same way as in a type annotation: only the type namespace is searched. A value of the same name, at module scope or as a local, does not change the result. A `let` binds in the value namespace and cannot hide a type (§10.6 *Shadowing Rules*). So `make[MAX]()` and `let d: List[MAX]` always read `MAX` as the same type. Names in the arguments of a type application, such as the `MAX` in `xs[List[MAX]]`, are in type position too.

**A name that does not resolve.** When a name in an item resolves in neither namespace, only the name-resolution error is reported for that bracket suffix. E0313, E0303 and E0314 are not reported for it, because the correct code depends on what the name turns out to be: a type gives E0303, a value gives E0313 (§3.1 rule 3). This also applies to a name inside a compound item, such as `Foo` in `xs[List[Foo]]`. Other bracket suffixes in the same expression are checked as usual.

E0303 is checked before E0314 because deleting the list discharges both. A value head with type contents, such as `xs[Int]`, is therefore E0303 (`xs` takes 0 type arguments), and its repair, deleting the list, exists.

When the head is a value and the item is a bare name that also has a value binding, the author most likely meant to read an element. The first `help:` is then the element read, chosen from the receiver's type as for E0313 below: `.get()` where the type has it, and a field access for a tuple. Deleting the list is the second `help:`. When the receiver has neither, deleting the list is the only `help:`. Any bracket diagnostic on a bare-name item that also has a value binding carries a `note:` that names both declarations and says that the name is read as a type:

```blink
type MAX { n: Int }
const MAX = 2

fn make[T]() -> List[T] { [] }

fn main() {
    let xs = [10, 20, 30]
    let a = make[MAX]()        // OK -- `MAX` is the type
    let b: List[MAX] = a       // OK -- the same type
    let c = xs[MAX]            // error[TypeArgArity]: `xs` takes 0 type arguments
                               // note: `MAX` is read as a type here (line 1); it is also a value (line 2)
                               // help: `xs.get(MAX)` returns `Option[Int]`
                               // help: delete the list -- `xs`
    let d = xs[List[MAX]]      // error[TypeArgArity]: `xs` takes 0 type arguments
                               // help: delete the list -- `xs`
}
```

**NoIndexOperator (E0313).** Element access is a method call. The first `help:` depends on the receiver's type: `.get()` where the type has it, and a field access for a tuple:

```blink
fn main() {
    let xs = [10, 20, 30]
    let pair = (1, "a")
    let mut ages: Map[Str, Int] = Map.new()
    ages.insert("bob", 41)

    let x = xs[1]          // error[NoIndexOperator]: Blink has no index operator
                           // help: `xs.get(1)` returns `Option[Int]`
    let t = pair[0]        // error[NoIndexOperator]: Blink has no index operator
                           // help: a tuple field is `pair.0`
    let a = ages["bob"]    // error[NoIndexOperator]: Blink has no index operator
                           // help: `ages.get("bob")` returns `Option[Int]`
}
```

When a call follows the brackets, as in `handlers[0](req)`, the element is an `Option` that must be unwrapped before the call. No single edit is correct in every enclosing function: `?` compiles only in a function that returns `Option`, and `.unwrap()` panics when the element is missing. So the diagnostic carries a `note:` saying that `handlers.get(0)` returns an `Option` to `match` on before calling, and it offers no machine-applicable fix. A receiver whose type has neither `.get()` nor tuple fields also gets no machine-applicable fix (§3.1 rule 1).

**A store through brackets.** An index is not an assignment place (§2.22 *Assignment places*), so `xs[i] = v` and `xs[i] op= v` are E0313 by the same rule. The first `help:` names one write method, chosen from the receiver's type: `.set(i, v)` for a `List` or `Bytes`, and `.insert(k, v)` for a `Map`. It never names `.insert` for a `List`. `List.insert` compiles, but it shifts the elements and changes the length, so it changes the meaning of the program. When the receiver's type is not known, the help names both methods, each with its receiver type, and offers no machine-applicable fix.

Every store diagnostic, plain or compound, also carries a one-line `note:` that gives the reason: brackets hold types, and a program reads and writes elements with methods. The spec fixes what the note says, not its words. The reason must be true for every receiver type and every position, so the note never gives a reason that holds for one container only, such as an allocation. The headline stays `Blink has no index operator`.

For `xs[i] op= v` on a `List` or `Bytes`, the machine-applicable fix is `xs.set(i, xs.get(i).unwrap() op v)`. The fix writes `i` twice, so it keeps the meaning only when `i` is a literal, a local binding or a `const`, as name resolution sees it. A module-level `let mut` or a call does not qualify. The help says that the fix panics when `i` is out of bounds, because `set` does. For any other index, and for a nested place, the diagnostic carries a `note:` to bind the index with `let` first, and offers no machine-applicable fix.

For `m[k] op= v` on a `Map`, a missing key has no value to apply `op` to, and only the author knows what that case means. So the diagnostic offers no machine-applicable fix. Its `note:` names two forms, the default form first:

- `m.insert(k, (m.get(k) ?? 0) op v)` when a missing key starts at a default value.
- `m.insert(k, m.get(k).unwrap() op v)` when a missing key is a bug. This form panics on a missing key.

The note writes the literal default (`0` or `0.0`) only for `+=` and `-=` on an `Int` or `Float` value. For any other operator or value type, a default of zero is wrong or does not type-check, so the note writes a placeholder such as `<default>` in its place. The placeholder must not parse as a Blink expression, so that a copied note fails to compile and never runs with a wrong default. Both forms write `k` twice, so when `k` is not a literal, a local binding or a `const`, the note also says to bind the key with `let` first.

The example below shows the reason note on the plain stores only. The compound stores carry it too.

```blink
fn main() {
    let mut xs = [10, 20, 30]
    let mut ages: Map[Str, Int] = Map.new()
    let i = 1

    xs[0] = 5              // error[NoIndexOperator]: Blink has no index operator
                           // help: `xs.set(0, 5)`
                           // note: brackets hold types (`List[Int]`); elements use methods
    ages["bob"] = 41       // error[NoIndexOperator]: Blink has no index operator
                           // help: `ages.insert("bob", 41)`
                           // note: brackets hold types (`List[Int]`); elements use methods
    xs[i] += 1             // error[NoIndexOperator]: Blink has no index operator
                           // help: `xs.set(i, xs.get(i).unwrap() + 1)` (panics when `i` is out of bounds)
    ages["bob"] += 1       // error[NoIndexOperator]: Blink has no index operator
                           // note: `ages.insert("bob", (ages.get("bob") ?? 0) + 1)` when a missing key starts at 0,
                           //       or `ages.insert("bob", ages.get("bob").unwrap() + 1)` when it is a bug
    ages["bob"] *= 2       // error[NoIndexOperator]: Blink has no index operator
                           // note: `ages.insert("bob", (ages.get("bob") ?? <default>) * 2)` when a missing key
                           //       starts at a default, or `ages.insert("bob", ages.get("bob").unwrap() * 2)`
}
```

**TypeArgsWithoutCall (E0314).** A type-argument list supplies type arguments to a call or a literal. With neither after it, nothing uses it. E0301 does not apply, because the brackets bind the type parameters. The first `help:` depends on the context:

| Context | Example | First `help:` |
| --- | --- | --- |
| An expected type fixes the same type arguments that were written | `apply(identity[Int], 3)` | remove the brackets — `apply(identity, 3)` |
| A binding, and no expected type | `let f = identity[Int]` | annotate and remove the brackets, as one edit — `let f: fn(Int) -> Int = identity` |
| An expected type fixes different type arguments | `apply(identity[Str], 3)` | none that can be applied by machine; the diagnostic names both types |
| The list follows a type and a type-scoped function follows the list | `Map[Str, Int].new()` | move the list after the function name — `Map.new[Str, Int]()` |

Removing the brackets is offered first only when the expected type gives the same arguments that were written. Where they differ, removing the brackets would still compile, but it would silently change the instantiation the program asked for. That is a change of meaning, not a repair. The conflict between the written and the expected type is the real defect, and only the author can say which one is correct.

**A list after a type, then a type-scoped function.** `Map[Str, Int].new()` is E0314. The type head takes no list in a term position; a type-scoped function declares its own binders and takes the list after its name (§2.12.3, §3.4 *Explicit Type Application*). For a standard library type the fix is machine-applicable: `Map[Str, Int].new()` becomes `Map.new[Str, Int]()`. For a user type the fix is a suggestion only, because the language does not check that the binders of the function follow the order of the type's parameters. `Registry[Int].new()` may mean `Registry.new[Int]()` or another order of binders.

A binding whose initializer is E0313 or E0314 gets no further E0300 or E0301 from that initializer (§3.1 rule 3).

#### Under-Determined Types

Inference at a binding is a two-state judgment: either every type variable is resolved to a concrete type, or the ones that cannot be resolved are **reported**. There is no third state — Blink never *defaults* an unresolved type variable to a concrete type, and there is no user-facing "unknown" or "any" type that inference can fall into.

When Hindley-Milner inference finishes a binding with a type variable still unbound — not fixed by an annotation and not fixed by any later use — that binding is `error[CannotInferType]`. The repair for a binding is a type annotation.

> **The repair is whatever reaches the open type variable, and E0301 is reported where that repair attaches.** For the bindings below, an annotation on the `let` reaches it, so the diagnostic points at the `let`. For a type parameter that the callee's signature does not supply, the annotation cannot reach it and the repair is an explicit type-argument list at the call — so the diagnostic points there instead, including when the call is a bare statement with no binding at all (§3.4 *Explicit Type Application*). One rule, one diagnostic, reported at the edit that fixes it.

```blink
fn f() {
    let x = []          // error[CannotInferType]: element type of `x` is undetermined
    let n = None        // error[CannotInferType]: the inner type of `n` is undetermined
    let m = Map.new()   // error[CannotInferType]: key/value types of `m` are undetermined
}
```

The fix in every case is to annotate the binding:

```blink
fn f() {
    let x: List[Int] = []
    let n: Int? = None
    let m: Map[Str, Int] = Map.new()
}
```

This is one rule applied uniformly: an empty `[]`, a bare `None`, an empty `Map.new()`/`Set.new()`, and an under-constrained generic construction are not four cases — they are one case, "inference left a type variable unbound," reported by one diagnostic.

**Later use still determines the type — there is no error when it does.** The error fires only when inference *terminates* with the variable unbound, so a binding constrained by a subsequent use is inferred normally with no annotation:

```blink
fn g() {
    let mut xs = []   // element type inferred from the push below
    xs.push(1)        // xs : List[Int] — no annotation, no error
}
```

**A late fill is checked as if its type were written at the binding.** When a later use fixes the type of `[]`, `None` or `Map.new()`, every earlier use of the value is checked as if that type had been written on the `let`. An error in an earlier use goes where the written type would put it, at the expression that does not fit. The error has a `note:` at the use that fixed the type, which gives the type and the line (`l` is `List[S]` because of `l.push(...)` at line N). The note is required: without it the message does not say why the type is `S`.

```blink
trait Dbg { fn debug(self) -> Int }
type S { a: Int }
impl Dbg for S { fn debug(self) -> Int { self.a } }
fn takes(x: Str) {}

// intentional-error example
fn early() {
    let mut l = []
    if l.len() > 0 {
        let s = l.get(0).unwrap().debug()
        takes(s)             // error[TypeError] (E0300): `takes` expects Str, got Int
                             // note: `l` is List[S] because of `l.push(S { a: 1 })` at line N
    }
    l.push(S { a: 1 })
}
```

Each edge case has the same answer:

```blink
// intentional-error example
fn push_first() {
    let mut l = []
    l.push(S { a: 1 })       // fixes `l` as List[S]
    let s = l.get(0).unwrap().debug()
    takes(s)                 // error[E0300] at `takes(s)`, with the same note: the line order does not move it
}

// intentional-error example
fn written() {
    let mut l: List[S] = []
    let s = l.get(0).unwrap().debug()
    takes(s)                 // error[E0300] at `takes(s)`: a written type does not move the site
                             //   (there is no later use that fixes the type, so there is no note)
}

// intentional-error example
fn two_fills() {
    let mut l = []
    l.push(S { a: 1 })       // fixes `l` as List[S]
    l.push("x")              // error[E0300] at this push: expects S, got Str
                             // note: `l` is List[S] because of `l.push(S { a: 1 })` at line N
}
```

The error is at the use that consumes the value (`takes(s)`), never at the call whose result type was not known yet (`.debug()`). That call is correct for the type that the later use fixes. The compiler may choose how it finds this site. Only the site and the note are part of the rule.

When two later uses fix the type itself to different types, the error is at the second use and its note names the first. This is the rule for a template literal (§3b.5 *The Context Parameter `C`*: "If two uses need different contexts, the error is at the second use, and a `note:` names the use that set `C`"), and it is the same rule for every late fill.

A use that does *not* constrain the type parameter does not rescue the binding. `.len()`, `.is_empty()`, and `.is_none()` observe the container, not its element, so a binding used only through them stays under-determined and is an error:

```blink
fn h() {
    let x = []      // error[CannotInferType]: element type is undetermined
    x.len()         // observes the list, not the element type — does not constrain `x`
}
```

There is no exception for a value that is "never used in a way that would expose the missing type." Whether the under-determined value is later observed is a whole-function property; making the binding's legality depend on it would break locality of reasoning (§1) — you could no longer tell whether `let x = []` is valid without reading the rest of the body, and a later edit adding `x.push(y)` could retroactively change the binding's status. The binding is judged at the binding, once.

**A later use does not choose an impl.** `xs.push(1)` fixes the type that `xs` holds. It does not reopen the choice of an impl. A call through a generic type's qualifier that matches two impls, such as `Box.from(xs)`, is E0301 at the call, whatever a later statement does with the result (§3c.2 *A Generic Qualifier That Matches Two Impls*). In a generic body, a `where` item or a bound can fix the type arguments of a call, by the same rule (§3.6 *A Bound Fixes the Types of a Call*).

**Under-determination flows through construction.** An under-constrained generic construction is the same error, reported at the binding, with the enclosing constructor's parameters named:

```blink
type GKV[K: Hash, V] {
    m: Map[K, V]
}

fn f() {
    let b = GKV { m: Map.new() }   // error[CannotInferType]: type parameters K, V of `GKV`
                                   //   are undetermined — no use constrains them
    // fix: let b: GKV[Int, Str] = GKV { m: Map.new() }
}
```

The diagnostic points at the binding — where the annotation fix applies — and carries a secondary span at the empty constructor (`Map.new()` / `[]`) explaining why the parameter is open (`error[CannotInferType]`, E0301 — see [ERROR_CATALOG.md](../ERROR_CATALOG.md)). This mirrors the variant rules (§3.4): no path ever silently picks a winner.

**A type parameter named by no field is reported too.** The rule is the same one: every type parameter the declaration binds must be determined, and a phantom parameter is determined only by an annotation on the binding or by a type-argument list on the literal head. So `let w = W { n: 1 }` for `type W[T] { n: Int }` is `error[CannotInferType]` on `T` — repaired by `let w: W[Int] = W { n: 1 }` or by `let w = W[Int] { n: 1 }`. This follows from *no erasure* (§3.4 *Explicit Type Application*): a phantom parameter is part of the type's identity, so leaving it open leaves the type open. It is also the Hindley-Milner discipline Blink's ancestry (§1.3) shares with OCaml, SML, Haskell, and Rust — an unconstrained type variable is resolved by unification or reported, never assigned a type the program did not ask for.

> There is no surface `unknown` / `any` / `?` type in Blink. The concept "a type not yet known" exists only inside the compiler as a transient inference state; it is never a type a program can name, hold, or produce. A value's type is always fully determined or the program does not type-check.

**The judgment is a property of the type, not of the syntactic position.** An unsolved type variable is `error[CannotInferType]` wherever a value's type is finalized — a `let`, a tuple element, a match scrutinee, a struct field, a call argument, a return — never only at a `let`. The same value receives the same answer in every position: a position that silently completes an open variable is a bug, not a second rule.

This governs a sum-type constructor that pins some of its type parameters and leaves the rest open. `Ok(3)` has type `Result[Int, E]` — the argument pins the `Ok` payload, but nothing constrains the error type `E`, so `E` is an unsolved variable exactly as the inner type of a bare `None` is. It is `error[CannotInferType]`, and it is that error in every position, including inside a tuple that is the scrutinee of a `match`:

```blink
fn f() -> Int {
    match (Ok(3), 9) {            // error[CannotInferType]: the error type of `Ok(3)` is undetermined
        (a, n) => {                //   — nothing pins the `Err` type of this `Result`
            match a {
                Ok(v) => v + n
                Err(e) => n        // binds `e` but discards it — observes the container, not `E`
            }
        }
    }
}
```

The `Err(e) => n` arm does not rescue the scrutinee. It binds `e` but discards it without observing its type, so — like `.len()` on a list of undetermined element type — it constrains the container's shape, not the open parameter. A fully-determined variant is unaffected: `match (Some(5), 9)` compiles, because `Some(5)` pins `Option`'s only parameter and leaves nothing open.

**What pins `E`.** The error type of a `Result` is determined by any one of four things: a type annotation on the binding (`let r: Result[Int, Str] = Ok(3)`), a `?` in a context whose error type it must match, a `match` arm that reads the `Err` payload's type, or an enclosing return type that names it. When none is present, `E` is under-determined and the constructor must state it. The repair is an explicit type-argument list on the constructor — `Ok[Int, Str](3)` (§3.4 *Explicit Type Application*) — placed where the open parameter lives. As with every under-determined binding, E0301 is reported where its repair attaches (§3.4, as amended): the `let` when a binding dominates the value, otherwise the constructor's type-argument position, with the dual-span blame at the open constructor.

There is no "an Ok-only value proves the error type is uninhabited, so resolve it to a bottom type" rule. Inferring a type the program never wrote — whether the erased unit `Void` or a bottom `Never` — into an unconstrained slot is the same unlicensed substitution the two-state model forbids; a `Never` error type is reached only when a program *writes* `Result[Int, Never]`, never chosen by inference for an open slot. A genuine `Result[(), Str]` or an explicitly-written `Result[Int, Never]` is unaffected.

#### Where a Type Mismatch Is Reported

A written type gives an expression its expected type: the annotation of a `let` for its value, a parameter type for an argument, a return type for a returned value, and a field type for a field of a literal. When the type of the expression does not fit, the error is `error[TypeError]` (E0300). The primary span is the expression. A label marks the written type: "expected because of this". The rule is the same for each kind of written type, and for each kind of expression: a call, a literal or a name.

```blink
type P { name: Str }
fn take(s: Str) -> Str { s }

// intentional-error example
fn f(xs: List[Int]) -> Str {
    let s: Str = xs.len()     // error[TypeError] (E0300) at `xs.len()`: expected Str, got Int
                              //   label at `Str`: expected because of this
    let n: Int = true         // error[TypeError] (E0300) at `true`, label at `Int`
    let t = take(xs.len())    // error[TypeError] (E0300) at `xs.len()`, label at the `Str` of the parameter of `take`
    let p = P { name: 1 }     // error[TypeError] (E0300) at `1`, label at the `Str` of the field `name`
    xs.len()                  // error[TypeError] (E0300) at `xs.len()`, label at the return type `Str`
}
```

The error is never at the `let`. A call on a `let` line can also be `error[TraitBoundNotSatisfied]` (E0306) or `error[CannotInferType]` (E0301) when it selects a candidate (§3.6 *A Bound Fixes the Types of a Call*). Those errors are at the call too, so an edit that changes the code of the error does not move it. When a candidate fixed a type argument of the call, the E0300 also has a `note:` that names the candidate (§3.6 *A Bound Fixes the Types of a Call*). A late fill follows this rule too (*Under-Determined Types*).

#### Type Name Resolution (normative)

A type name denotes **one declaration identity**.

- A name that resolves to no declaration is `error[UnknownType]` (E0507).
- Only an explicit `[T]` binder on the enclosing declaration creates a type variable. A type name is never turned into a type variable because it is unresolved, special, or compiler-known.
- An `effect` name used as a type resolves to the nominal type that the effect declaration gives. That type has no values and is written only as a type argument (§3b.5 *The Context Parameter `C`*).
- A `type` declaration the compiler accepts is a declaration that code in the same module can name, construct, and use as a type. There is no declaration that is accepted and then unusable.

```blink
type Handler {    // warning[W1010]: shadows compiler-known type Handler
    n: Int
}

fn use_it(h: Handler) -> Int { h.n }

fn main() {
    io.println("{use_it(5)}")    // error[TypeError]: expected `Handler (main)`, found `Int`
}
```

```
error[TypeError]: mismatched types
 --> main.bl:6:25
  |
6 |     io.println("{use_it(5)}")
  |                         ^ expected `Handler (main)`, found `Int`
  |
  = note: `Handler` here is `type Handler` (main.bl:1), which shadows the compiler-known `Handler[E]` (blink.core)
  = help: to name the compiler-known type, import it under another name: import blink.core.{Handler as EffectHandler}
```

`Handler` in `use_it` is the module's own struct (it shadows the compiler-known `Handler[E]`, §10.6 *Shadowing Rules*), so `use_it(5)` is an ordinary type mismatch. It is never a type variable that accepts `5`.

**Hygiene.** Syntax that the compiler expands, and types the compiler inserts, refer to the compiler-known type **by identity**, never by the name that is in scope at the use site. This covers `T?` and `??` (`Option`), `?` (`Result`/`Option`), `for` (`IntoIterator`/`Iterator`), `..`/`..=` (`Range`), `==`/`<` and the other operators (their traits), `with` (`Handler`, `Scoped`, `Closeable`), `async.spawn` (`Handle`), template literals (`Template[C]`), literals (`Int`, `Float`, `Str`, `Char`, `Bool`), and every other desugaring in this spec. A trait name that the user writes (a bound, an `impl`, a supertrait clause, a `@derive` argument) is not a desugaring and resolves by scope (§10.6 *Shadowing a Prelude Trait*). A module that declares its own `Option` still gets the builtin `Option` from `x?`:

```blink
type Option {
    label: Str
}                                 // warning[W1010]: shadows compiler-known type `Option`

fn first(xs: List[Int]) -> Int? {  // `Int?` is the builtin Option[Int], by identity
    let x = xs.get(0)?
    Some(x)
}
```

**Identity, not spelling, selects behavior.** Behavior depends on a type's declaration identity, not on its spelling. Two types with the same name and different identities are different types everywhere.

The set of names that may not be declared at all, and the rule for a declaration that takes any other compiler-known name, are in §10.6 *Shadowing Rules*.

#### Recursive Types

Types can reference themselves. A recursive field is a value like any other, and a copy of it follows §3.6.1 *Clone Semantics*.

```blink
type Tree {
    Leaf
    Node(value: Int, children: List[Tree])
    Named(labels: Map[Str, Tree])
}
```

The JSON data model is `JsonValue` in `std.json` (§3.6.2), not a user declaration.

A recursive type holds itself at its own type arguments. A type that gives its own type parameter back to itself in a larger type, such as `type P[T] { Leaf(v: T), Node(p: P[(T, T)]) }`, is E0324 (§3.4 *Limit on Generic Instances*).

#### Limit on Generic Instances

The compiler builds one copy of a generic function, method or type for each list of type arguments that the program uses. A generic that gives its own type parameter back to itself in a larger type needs a larger copy each time, and the copies have no end. Two rules stop this. A check of the declarations rejects a cycle in which a type parameter comes back to itself in a larger type: `error[InstantiationCycle]` (E0324). A fixed budget stops each other program that needs too many copies: `error[InstanceLimit]` (E0325). `blink check`, the LSP and the daemon report both errors, and none of them hangs or runs out of memory (§6.7).

Both errors follow §8.16.1 *Rollout of a new error*.

**Growth in a cycle (E0324).** The check follows each type parameter. A use of a generic declaration `G` inside a declaration `D` gives each type parameter of `G` a type argument, written or inferred. When the type argument for `U` of `G` holds the type parameter `T` of `D`, the use makes an **edge** from `T` to `U`. A method has the type parameters of its impl as its own. These uses make edges:

- a call of a generic fn, with a written or an inferred type-argument list;
- a generic fn named as a value (§3.4 *Explicit Type Application*);
- a field type or a variant payload type of a generic type;
- a method call whose impl the receiver type fixes.

A method call on a value whose type is a type parameter, through a bound (`x.m()` with `x: T`), makes no edge. The impl is not known until `T` has a type, and a declaration check does not look there. Growth of copies through a bound is stopped by the budget below. A proof of a bound that does not end makes no copy, and it is E0306 (§3.6 *Trait Bounds*).

An edge **grows** when the type argument holds `T` inside a type constructor, as in `List[T]`, `(T, T)`, `Option[T]` or `Box[T]`. When the type argument is `T` itself, the edge does not grow. A cycle of edges with at least one growing edge is E0324: a type parameter comes back to itself in a larger type, so the copies have no end.

A type argument that holds no type parameter makes no edge. `Int` and `List[Int]` are the same type in each copy. `S.Out` and `Box[S.Out]` make no edge either: the type behind `S.Out` is not known until `S` has a type, and it can be smaller than `S`. `(S, S.Out)` holds `S` itself, so it makes an edge, and the edge grows.

A cycle that goes through type aliases only, such as `type G[T] = G[List[T]]`, is not a cycle of edges: an alias creates no type, and it is E0327 (§3.4 *Newtypes*).

The check reads declarations only:

- The value of `n` plays no part. `if false { r[List[T]](...) }` gives the same verdict as the code without the `if`.
- A declaration that nothing uses is checked in the same way. A library with no `main` gets the error.
- A type that gives its own type parameter back to itself in a larger type is the same case, also behind a `List`. No boxed form makes it legal.

```blink
fn r[T](x: T, n: Int) -> Int {
    if n == 0 { return 0 }
    r[List[T]]([x], n - 1)       // error[InstantiationCycle] (E0324): `T` of `r` becomes `List[T]`
}                                //   no code calls `r`; the verdict is the same

fn k4[T](x: T, n: Int) -> Int {
    if n == 0 { return 0 }
    k4([x], n - 1)               // error[InstantiationCycle] (E0324): `T` of `k4` becomes `List[T]`
}

fn a[T](x: T, n: Int) -> Int { b((x, x), n - 1) }   // error[InstantiationCycle] (E0324):
fn b[U](y: U, n: Int) -> Int { a(y, n - 1) }        //   `T` of `a` becomes `(T, T)`, then `U` of `b` becomes `U`

type P[T] { Leaf(v: T), Node(p: P[(T, T)]) }        // error[InstantiationCycle] (E0324): `T` of `P` becomes `(T, T)`
type Q[T] { v: T, next: List[Q[List[T]]] }          // error[InstantiationCycle] (E0324): `T` of `Q` becomes `List[T]`

fn v[T](x: T, n: Int) -> Int {
    let f: fn(List[T], Int) -> Int = v    // error[InstantiationCycle] (E0324): `T` of `v` becomes `List[T]`
    if n == 0 { 0 } else { f([x], n - 1) }
}

trait Deep { fn deep(self, n: Int) -> Int }
type Box[T] { v: T }
impl[T] Deep for Box[T] {
    fn deep(self, n: Int) -> Int {
        if n == 0 { 0 } else { Box { v: self }.deep(n - 1) }   // error[InstantiationCycle] (E0324):
    }                                                          //   `T` of `Deep for Box[T]` becomes `Box[T]`; the receiver fixes the impl
}

fn swap[A, B](a: A, b: B, n: Int) -> Int {
    if n == 0 { return 0 }
    swap(b, a, n - 1)            // ok: `A` goes to `B` and `B` goes to `A`; no type grows
}

fn turn[A, B](a: A, b: B, n: Int) -> Int {
    if n == 0 { return 0 }
    turn(b, [a], n - 1)          // error[InstantiationCycle] (E0324): `A` goes to `B` in `List[A]`, and `B` goes to `A`
}
```

Two functions that call each other are legal when no type parameter comes back to itself in a larger type:

```blink pending
fn c[T](x: T, n: Int) -> Int { if n == 0 { 0 } else { d(1, n - 1) } }      // ok: `Int` holds no type parameter
fn d[U](y: U, n: Int) -> Int { if n == 0 { 0 } else { c([y], n - 1) } }    // ok: `U` goes to `T`, and `T` goes nowhere

fn e[A, B](a: A, b: B, n: Int) -> Int {
    if n == 0 { 0 } else { e(1, [a], n - 1) }                              // ok: `A` goes to `B`, and `B` goes nowhere
}

type F[T] { v: T, next: List[G[Int]] }                                     // ok: `F[Str]` needs `G[Int]`, `F[List[Int]]`
type G[U] { w: U, back: List[F[List[U]]] }                                 //   and no more

fn main() {
    io.println("{c(true, 5)}")                                             // 0: copies `c[Bool]`, `d[Int]`, `c[List[Int]]`
    io.println("{e(true, "s", 5)}")                                        // 0
    let f = F { v: "s", next: [] }
    io.println(f.v)                                                        // s
}
```

E0324 and E0325 run only when the front end finds no error. A file with a type error shows that error first, and the cycle error shows after the type errors are fixed.

One error is reported for each cycle. Cycles that share a declaration, directly or through another cycle, give one error together: `f([a], [b], n - 1)` in `fn f[A, B]` is one error, and so is `a` with one cycle through `b` and one through `c`. The span is one growing edge of one of the cycles. The note lists the whole chain of that cycle, one line for each edge, with the declaration, the parameter, what it becomes, and the parameter that it goes to. For `turn` above, the lines are "`A` of `turn` becomes `List[A]` for `B`" and "`B` of `turn` becomes `B` for `A`". Each other growing edge has a line that starts with "also", with its place in the source. A test of the compiler fixes which edge the span shows. The `--json` form of the error carries the edge list: for each edge, `decl`, `param`, `becomes`, `to` and `span`. `param` is the parameter of `decl` that the edge starts at, and `to` is the parameter that it goes to. The first edge of `turn` has `"param":"A","becomes":"List[A]","to":"B"`.

The help gives a repair, as text only. No repair is machine-applicable. A type argument that must grow needs a recursive type in its place:

```
error[InstantiationCycle] (E0324): `P` needs `P[(T, T)]` inside `P[T]`, without end
  --> a.bl:1:33
  |
1 | type P[T] { Leaf(v: T), Node(p: P[(T, T)]) }
  |                                 ^^^^^^^^^ `T` of `P` becomes `(T, T)` here
  help: write a recursive type: `type P[T] { Leaf(v: T), Node(l: P[T], r: P[T]) }`.
        This gives up the guarantee of `P[(T, T)]` that both sides have the same depth
```

For a fn, the help says to take a recursive type in place of `T`, as in `type Nest[T] { One(v: T), Many(items: List[Nest[T]]) }` with `fn r[T](x: Nest[T], n: Int)`. Then `r(Nest.Many([x]), n - 1)` has a type argument that does not grow.

**The budget (E0325).** The compiler counts each instance it builds. A type's **size** is its number of nodes. A type name counts 1. A type constructor with arguments counts 1 plus the sizes of its arguments. `Int` has size 1, `List[Int]` has size 2, `(Int, Int)` has size 3 and `Map[Str, List[Int]]` has size 4. An instance weighs 1 plus the sizes of its type arguments added together. `f[Int]` weighs 2, `f[List[Int]]` weighs 3 and `f[Int, Str]` weighs 3.

The total weight of all instances of the program may not pass 2^20, which is 1,048,576. A program over the total is E0325. The rule has these parts:

- One budget covers all generic functions, methods and types. There is no second limit on them for time, memory or depth. The proof of a bound has a limit of its own (§3.6 *The limit of a proof*).
- No flag, annotation or configuration key changes the budget, and every host gives the same verdict. A later release can raise the number.
- The compiler adds the size of a type to the total before it builds the text or the C name of the type. A program over the budget stops with E0325. It does not run out of memory.
- The total is for the whole program. A change in one function can reach the limit through an instance that another function needs.
- The value of `n` plays no part. The compiler builds one copy for each type, and it does not read the code that ends the recursion at run time.
- A cycle that grows and comes back only through a bound (`x.m()` with `x: T`), an associated type (`S.Out`) or both is E0325, because E0324 does not see it.
- A finite program that has many instances is legal when its total is under the budget. The first two programs below use a call on a bound, and both compile and print `7`. The third program has no end, and it is E0325.

```blink
trait Foo { fn foo(self) -> Int }
type Box[T] { v: T }
type Wrap[T] { v: T }
fn f[T: Foo](x: T) -> Int { x.foo() }
impl[U] Foo for Box[U] { fn foo(self) -> Int { f(Wrap { v: self }) } }
impl[U] Foo for Wrap[U] { fn foo(self) -> Int { 7 } }
fn main() { io.println("{f(Box { v: 1 })}") }   // ok: prints 7; the call `x.foo()` on a bound makes no edge
```

```blink
trait M { fn m(self) -> Int }
impl M for Int { fn m(self) -> Int { self } }
type W[T] { v: T }
impl[U: M] M for List[U] { fn m(self) -> Int { g(W { v: W { v: self.get(0).unwrap() } }) } }
impl[U: M] M for W[U] { fn m(self) -> Int { self.v.m() } }
fn g[T: M](x: T) -> Int { x.m() }
fn main() { io.println("{[[7]].m()}") }       // ok: prints 7; the chain of instances ends at `Int`
```

```blink
trait Grow { fn g(self, n: Int) -> Int }
type Box[T] { v: T }
impl Grow for Int { fn g(self, n: Int) -> Int { n } }
fn h[T: Grow](x: T, n: Int) -> Int { x.g(n) }
impl[U: Grow] Grow for Box[U] {
    fn g(self, n: Int) -> Int {
        if n == 0 { 0 } else { h(Box { v: self }, n - 1) }   // error[InstanceLimit] (E0325)
    }
}
fn main() { io.println("{h(Box { v: 1 }, 2)}") }
```

The third program ends at run time, but the compiler does not read `n`. `h` is called at `Box[Int]`, then at `Box[Box[Int]]`, and so on without end.

With an associated type, the impls decide whether the types grow. `w` below is legal alone, and this program needs two copies of it, `w[P]` and `w[Box[P]]`. `half` and `rest` are `w` in two parts, and the answer is the same. `half2` and `rest2` also pass a value on, and that changes nothing:

```blink pending
trait Has {
    type Out: Has
    fn get(self) -> Self.Out
}
type Box[T] { v: T }
fn w[S: Has](s: S, n: Int) -> Int {
    if n == 0 { 7 } else { w(Box { v: s.get() }, n - 1) }   // ok: `Box[S.Out]` makes no edge
}

fn half[S: Has](s: S, n: Int) -> Int {
    if n == 0 { 7 } else { rest(s.get(), n - 1) }           // ok: `S.Out` makes no edge
}
fn rest[U: Has](u: U, n: Int) -> Int { half(Box { v: u }, n) }   // ok: `U` goes to `S`, and `S` goes nowhere

fn half2[S: Has, T](s: S, t: T, n: Int) -> Int {
    if n == 0 { 7 } else { rest2(s.get(), t, n - 1) }       // ok: `T` goes to `T`, and does not grow
}
fn rest2[U: Has, T](u: U, t: T, n: Int) -> Int { half2(Box { v: u }, t, n) }   // ok

type P { n: Int }
impl Has for P {
    type Out = P
    fn get(self) -> P { P { n: self.n } }
}
impl[T: Has] Has for Box[T] {
    type Out = T
    fn get(self) -> T { self.v }
}
fn main() {
    io.println("{w(P { n: 3 }, 5)}")                        // ok: prints 7
    io.println("{half(P { n: 3 }, 5)}")                     // ok: prints 7
    io.println("{half2(P { n: 3 }, "s", 5)}")               // ok: prints 7
}
```

A type parameter that grows by itself is still E0324, also beside an associated type:

```blink pending
trait Has {
    type Out: Has
    fn get(self) -> Self.Out
}
type Box[T] { v: T }
type Pair[A, B] { a: A, b: B }
impl[A: Has, B: Has] Has for Pair[A, B] {
    type Out = B
    fn get(self) -> B { self.b }
}
fn g[S: Has](s: S, n: Int) -> Int {
    if n == 0 { 0 } else { g(Pair { a: s, b: s.get() }, n - 1) }   // error[InstantiationCycle] (E0324): `S` becomes `Pair[S, S.Out]`
}
fn k[S: Has, T](s: S, t: T, n: Int) -> Int {
    if n == 0 { 0 } else { k(s.get(), Box { v: t }, n - 1) }       // error[InstantiationCycle] (E0324): `T` becomes `Box[T]`
}
```

`f` below is legal alone too, and so is the impl. The call in `main` makes the types grow:

```blink pending
trait Has {
    type Out: Has
    fn get(self) -> Self.Out
}
fn f[S: Has](s: S, n: Int) -> Int {
    if n == 0 { 0 } else { f(s.get(), n - 1) }              // error[InstanceLimit] (E0325)
}

type Box[T] { v: T }
impl[T] Has for Box[T] {
    type Out = Box[Box[T]]                                  // a note points here
    fn get(self) -> Box[Box[T]] { Box { v: self } }
}
fn main() { io.println("{f(Box { v: 3 }, 2)}") }            // the root note points here
```

**Where E0325 points.** Each instance is made by a call in another instance. The **chain** of the instance that crosses the budget is the list of instances from a call in the code of the package that you build, to the crossing instance. A type argument list is **larger** than another when the sum of the sizes of its type arguments is larger.

The compiler walks the chain from the crossing instance toward the root. It looks for the nearest declaration on the chain that appears again with a larger type-argument list. The part of the chain between the two instances of that declaration is the **stretch**. The span of the error is the call in the stretch where the type argument grew. The type-argument list of the later instance is larger than the list of the earlier instance, not the reverse. A declaration that appears twice with no growth, such as a helper used at two types, is not a repeat. When the stretch has two growing calls, the span shows one of them. A test of the compiler fixes the order of the walk and so fixes which call the span shows.

The error always has these notes:

- The **root note** names the call at the root of the chain, in the code of the package that you build. It prints also when the span is in your code, and it prints when the span is in a library that you cannot edit.
- A note that says the compiler builds one copy for each type and does not read `n`.
- A note with the name of the declaration that repeated, and how many instances it has.
- One note for each other call of the stretch, so that you see each call of the cycle. When these notes do not fit in the length of a message (below), the first ones print, and the last line says how many are left out.
- When a call in the stretch has a type argument that holds an associated type, a note at the binding (`type Out = ..`) that the call used.

When no declaration repeats with a larger list, the span is the call that made the crossing instance. The note names the declaration with the most instances, gives the count, and says what to change: a recursive type, or a named type for the part that repeats. A test of the compiler fixes the choice when two declarations have the same count.

A diagnostic never prints a type in full. A type prints to depth 3, then `...`, as `Box[Box[Box[...]]]`. A message holds at most about 20 lines of declared forms. The `--json` form carries the chain in `edges`: for each call of the chain, `decl`, `param`, `becomes` and `span`. Here `decl` is the called declaration, `param` is its type parameter, and `becomes` is the type argument that the call gives it. The labels and notes of E0325 read in the same way: "`U` of `rest` becomes `S.Out`" says what a call gives to `U`. In E0324, `param` is the parameter that the edge starts at. An E0325 entry has no `to`.

```
error[InstanceLimit] (E0325): the generic instances of this program weigh more than 1,048,576
  --> a.bl:7:32
  |
7 |         if n == 0 { 0 } else { h(Box { v: self }, n - 1) }
  |                                ^^^^^^^^^^^^^^^^^^^^^^^^^ `T` of `h` becomes `Box[Box[U]]` here
  note: the chain starts at the call `h(Box { v: 1 }, 2)` at a.bl:10:26
  note: `h` calls `x.g(n)` at a.bl:4:38, and that runs `g` of `Grow for Box[U]`
  note: `h` appears again with a larger type: `h[Box[Int]]`, then `h[Box[Box[Int]]]`, then
        `h[Box[Box[Box[...]]]]`; it has 1,447 instances
  note: the compiler builds one copy for each type. It does not read `n`, so `n == 0` does not end the chain
  help: write the growing part as a recursive type, such as
        `type Nest[T] { One(v: T), Wrap(inner: Nest[T]) }`
```

In this program the cycle has two functions, and one of the calls goes through an associated type:

```blink pending
trait Has {
    type Out: Has
    fn get(self) -> Self.Out
}
type Box[T] { v: T }
fn half[S: Has](s: S, n: Int) -> Int {
    if n == 0 { 7 } else { rest(s.get(), n - 1) }
}
fn rest[U: Has](u: U, n: Int) -> Int { half(Box { v: u }, n) }   // error[InstanceLimit] (E0325)

impl[T] Has for Box[T] {
    type Out = Box[T]
    fn get(self) -> Box[T] { Box { v: self.v } }
}
fn main() { io.println("{half(Box { v: 3 }, 5)}") }
```

```
error[InstanceLimit] (E0325): the generic instances of this program weigh more than 1,048,576
  --> b.bl:9:40
  |
9 | fn rest[U: Has](u: U, n: Int) -> Int { half(Box { v: u }, n) }
  |                                        ^^^^^^^^^^^^^^^^^^^^^ `S` of `half` becomes `Box[U]` here
  note: the chain starts at the call `half(Box { v: 3 }, 5)` at b.bl:15:26
  note: `half` calls `rest` at b.bl:7:28, and `U` of `rest` becomes `S.Out`
  note: `S.Out` is `Box[T]` for `S` = `Box[T]`, by `type Out = Box[T]` at b.bl:12:5
  note: `half` appears again with a larger type: `half[Box[Int]]`, then `half[Box[Box[Int]]]`, then
        `half[Box[Box[Box[...]]]]`; it has 1,022 instances
  note: the compiler builds one copy for each type. It does not read `n`, so `n == 0` does not end the chain
  help: write the growing part as a recursive type, such as
        `type Nest[T] { One(v: T), Wrap(inner: Nest[T]) }`
```

The counts in these messages show their form. The exact counts depend on the compiler.

The help gives repairs that compile. Three tests ran: a chain of 24 fns, each of which calls the next one with `(x, x)`, becomes 24 fns that take `Tree[T]` with `type Tree[T] { Leaf(v: T), Pair(l: Tree[T], r: Tree[T]) }`; it builds and prints 8388608. A `Box[T]` that wraps itself becomes `type Nest[T] { One(v: T), Wrap(inner: Nest[T]) }`, and it builds. A chain of 26 tuple levels becomes 26 named types, one for each level (`type N1 { a: N0, b: N0 }`), and it builds. The help says "a recursive type" or "a named type" and never says to raise the budget.

---

### 3.5 Pattern Matching

Pattern matching is Blink's primary mechanism for branching on data shape. Every `match` expression must exhaustively cover all possible values of the scrutinee type. The compiler rejects non-exhaustive matches at compile time.

```blink
match value {
    pattern => expression
    pattern if guard => expression
}
```

#### Pattern Grammar

```
pattern       ::= or_pattern

or_pattern    ::= bind_pattern ( "|" bind_pattern )*

bind_pattern  ::= binder "as" atomic_pattern
               |  atomic_pattern

binder        ::= "mut"? IDENT                                // a name the pattern binds

atomic_pattern ::= "_"                                        // wildcard
               |   binder                                     // variable binding
               |   INT_LIT                                    // integer literal
               |   "-" INT_LIT                                // negative integer literal
               |   BOOL_LIT                                   // true | false
               |   STR_LIT                                    // string literal
               |   CHAR_LIT                                   // char literal
               |   range_bound ".." range_bound               // exclusive range
               |   range_bound "..=" range_bound              // inclusive range
               |   TYPE_NAME                                  // unit variant
               |   TYPE_NAME "." IDENT                        // qualified unit variant
               |   TYPE_NAME "(" pattern_list ")"             // constructor
               |   TYPE_NAME "." IDENT "(" pattern_list ")"   // qualified constructor
               |   "(" pattern_list ")"                       // tuple
               |   TYPE_NAME "{" field_patterns "}"           // struct, or variant with named fields
               |   TYPE_NAME "." IDENT "{" field_patterns "}" // qualified variant with named fields
               |   IDENT "." TYPE_NAME "{" field_patterns "}" // module-qualified struct

range_bound   ::= INT_LIT | "-" INT_LIT | CHAR_LIT
               |   IDENT | IDENT "." IDENT                    // a const item, bare or qualified (*Range Patterns*)

pattern_list  ::= pattern ( "," pattern )*

field_patterns ::= field_pattern ( "," field_pattern )* ( "," ".." )?
               |   ".."

field_pattern  ::= MEMBER_NAME ":" pattern                    // field with sub-pattern; a keyword is legal (§2.23)
               |   binder                                     // field punning; the name is never a keyword

guard         ::= "if" expression

match_arm     ::= pattern guard? "=>" expression
```

`TYPE_NAME` and `IDENT` are both identifiers. The two lines `TYPE_NAME "." IDENT "{" ... "}"` and `IDENT "." TYPE_NAME "{" ... "}"` have the shape `A.B { ... }`. The parser reads both as one form. Letter case does not choose between them: resolution does (*Qualified names and the wrong type*, below). In the second line, `IDENT` is a name that resolves to an imported module. In a refutable pattern, the first character of a bare name decides whether it is a variant or a binding (*Bare names: variant or binding*, below). A name before `{` never binds, so the first character does not decide it (*Brace patterns*, below). A `mut` before a name that is a variant is not a binder (*Mutable Binders*, below).

#### Pattern Forms

**Wildcard.** `_` matches any value and discards it.

**Variable binding.** An identifier binds the matched value to a new variable in the arm body.

**Literal patterns.** An integer, `Bool`, `Str` or `Char` literal is a pattern. It matches the value that is equal to it. A negative integer literal is `-` followed directly by an integer literal. `(-1)` and `-(1)` are not patterns: a `(` opens a tuple pattern, and `-` takes digits only. A literal pattern takes the type of the scrutinee (§3.2 *Integer literal range*), so under an unsigned scrutinee `-1` is `IntLiteralOutOfRange` (E0318).

```blink
fn sign(x: I8) -> Int {
    match x {
        -128..=-1 => -1
        0 => 0
        _ => 1
    }
}

fn is_minus_one(x: Int) -> Bool {
    match x {
        -1 => true
        _ => false
    }
}

fn is_a(c: Char) -> Bool {
    match c {
        'a' => true
        _ => false
    }
}

fn unsigned(x: U8) -> Int {
    match x {
        -1 => 1           // error[IntLiteralOutOfRange]: -1 does not fit in U8 (0 to 255)
        _ => 0
    }
}
```

A `Float` literal is not a pattern, and neither is a negative one. It is `FloatLiteralPattern` (E0322). The same holds for a `Float` literal as a range bound. The error is at the literal, and the help names a guard. A guard compares with `==`, so W0706 (§3.6 *Negative Zero Comparison*) covers `-0.0` there.

```blink
fn half(x: Float) -> Str {
    match x {
        0.5 => "half"          // error[FloatLiteralPattern]
        _ => "other"
    }
}
```

```
error[FloatLiteralPattern]: a Float literal is not a pattern
  help: to compare with the value `0.5`, write a guard: `x if x == 0.5 =>`
```

```blink
fn half(val: Float) -> Str {
    match val {
        x if x == 0.5 => "half"   // OK: a guard compares with `==`
        _ => "other"
    }
}
```

**Bare names: variant or binding.** The first character of a bare name, and the kind of pattern it is in, decide what the name means.

A pattern is *refutable* when it can fail to match (*Refutable vs Irrefutable Patterns*, below). The rule applies at every refutable pattern position. Today these are the pattern of a `match` arm, at any depth, and the pattern operand of `assert_matches` (§2.20). A future form that takes a refutable pattern uses this rule. In a refutable pattern:

- A bare name whose first character is an uppercase letter (Unicode `Lu` or `Lt`) names a variant of the type at that position, with or without a paren payload (`Red`, `Red(x)`). The pattern must have the payload form that the variant declares (*The payload form of a variant pattern*, below). A type with that name in scope does not change this: E0554 (§3.4 *Unqualified variant*) covers expressions only. If that type is not an enum, it is `EnumPatternNeedsEnumScrutinee` (E0308). If the enum has no variant of that name, it is `NoSuchVariant` (E0547). A name with a brace payload (`Red { .. }`) follows *Brace patterns*, below.
- A bare name whose first character is not an uppercase letter (a lowercase letter, `_`, or a letter that has no case) never names a variant, because no variant has such a name (§3.4 *Variant names*). With no payload, it is a new binding. With a paren payload (`x(1)`), it is `NoSuchVariant` (E0547) when the type at that position is an enum, and `EnumPatternNeedsEnumScrutinee` (E0308) when it is not. A brace payload (`x { .. }`) follows *Brace patterns*, below.
- The name before `as` (`name as pattern`, *Pattern Binding (`as`)*) is a binder, never a variant. If its first character is an uppercase letter, it is `UppercaseBinder` (E0560), whatever the type at that position and whatever the name means in scope. The checker does not look the name up as a variant or as a constant. It binds the name as written, so the arm body has no `UndefinedVariable` (E0506) from it. The pattern after `as` is checked as usual. The arm is a bad arm (*Exhaustiveness*, below).

The first character decides, so a reader and the compiler know which names an arm binds before they know the type of the scrutinee. The rule has this reason: without it, a typo (`Dott`) or the name of a constant (`MAX`) would be a new binding that matches every value. That binding hides every later arm and turns off the exhaustiveness check. Every variant name starts with an uppercase letter, so the protection covers every variant.

In an irrefutable pattern (`let`, a parameter, a closure parameter, `for`), any bare name with no payload is a new binding, and W1011 applies as §10.6 *Shadowing Rules* says. A bare name with a paren payload must name a variant. A name with a brace payload follows *Brace patterns*, below: `let User { name, .. } = u` is a struct pattern. The payload-form rule (*The payload form of a variant pattern*, below) applies in these patterns too; a bare name with no payload still binds, as this paragraph says.

```blink
type Span { Range(Int, Int) }

fn width(s: Span) -> Int {
    let Range(lo, hi) = s          // one sub-pattern for each field
    hi - lo
}

fn start(s: Span) -> Int {
    let Range(lo) = s              // error[TypeError]: `Range` has 2 fields, the pattern has 1
    lo
}
```

No value binding, local or module-scope, changes what a pattern means, except a `const` item named as a range bound (*Range Patterns*). A local never does.

```blink
type Color { Red, Green }

fn name(c: Color) -> Str {
    let Red = 5                    // a local: the variant stays `Color.Red`
    match c {
        Red => "red"               // still `Color.Red`: the scrutinee is a Color
        Green => "green, not {Red}"  // an expression: `Red` is the local, 5
    }
}

fn show(n: Int) -> Str {
    match n {
        Red => "n is red"          // error[EnumPatternNeedsEnumScrutinee]: Int has no variant `Red`
        _ => "other"
    }
}
```

An uppercase name on a type that is not an enum gets E0308. To bind the value, write a lowercase name:

```blink
fn bind(n: Int) -> Str {
    match n {
        red => "n is {red}"        // OK: a lowercase name is a new binding
    }
}
```

A constant is not a pattern. It gets the same error. When a value with that name is in scope, the help also shows a second repair: bind the value and compare it in a guard:

```blink
const MAX = 10

fn check(n: Int) -> Str {
    match n {
        MAX => "at the limit"      // error[EnumPatternNeedsEnumScrutinee]
        _ => "below"
    }
}
```

```
error[EnumPatternNeedsEnumScrutinee]: match arm names variant `MAX`, but the value being matched has type `Int` -- a scalar has no variants
  help: to bind the value, write a lowercase name
  help: to compare with the value `MAX`, write a guard: `n if n == MAX =>`
```

```blink
fn check(n: Int) -> Str {
    match n {
        n if n == MAX => "at the limit"  // OK: a guard compares with the value
        _ => "below"
    }
}
```

A binder in a refutable pattern cannot have the name of an uppercase variant, because that name is the variant. W1011 (§10.6 *Shadowing Rules*) covers only a binder named `Some`, `None`, `Ok` or `Err`, so a pattern binder gets W1011 only in an irrefutable pattern.

**An uppercase binder before `as`.** In a refutable pattern, the name before `as` does not start with an uppercase letter. The rule has the same reason as the rule for a bare name: a binder named `MAX` or `Red` would hide a constant or a variant, and a binder is not a pattern, so it never tests a value. The error is `UppercaseBinder` (E0560). The span is the binder. One code covers a name that is a variant (`Red`), a name that is a constant (`MAX`) and a name that is neither (`Whole`). The compiler does not use E0308 or E0547 here, because the user wrote a binder and not a variant. An irrefutable pattern does not change: a bare name with no payload binds there, as the rule above says.

```blink
type Color { Red, Green }
type Shape { Circle(Float), Square(Float) }
const MAX = 10

fn f(c: Color) -> Int {
    match c {
        Red as Green => 1               // error[UppercaseBinder]
        _ => 0
    }
}

fn g(n: Int) -> Int {
    match n {
        MAX as m => m + 1               // error[UppercaseBinder]
        _ => 0
    }
}

fn h(s: Shape) -> Float {
    match s {
        Whole as Shape.Circle(r) => r   // error[UppercaseBinder]
        _ => 0.0
    }
}
```

```
error[UppercaseBinder]: binder `Red` starts with an uppercase letter
  help: to bind the value, write `red as Green`
  help: to match the variant, write `Red`
error[UppercaseBinder]: binder `MAX` starts with an uppercase letter
  help: to bind the value, write `max as m`
  help: to compare with the constant `MAX`, write a guard: `m if m == MAX`
error[UppercaseBinder]: binder `Whole` starts with an uppercase letter
  help: to bind the value, write `whole as Shape.Circle(r)`
```

The first `help:` of each error is the lowercase rename. It is the only machine-applicable fix, and only when the new name is the name of no other binder in the arm. The help "to match the variant, write `Red`" is plain text, never a fix: it drops the pattern after `as`, so it changes the arm. The compiler prints it only when the type at that position has a variant of that name. The guard help is plain text too. The compiler prints it only when a constant of that name is in scope.

The correct forms:

```blink
fn size(s: Shape) -> Float {
    match s {
        Shape.Circle(r) => r
        Shape.Square(w) => w
    }
}

fn f(c: Color) -> Int {
    match c {
        red as Green => red.to_int() + 1   // OK: `red` is a new name for the value
        _ => 0
    }
}

fn g(n: Int) -> Int {
    match n {
        m if m == MAX => m + 1             // OK: a guard compares with the constant
        _ => 0
    }
}

fn h(s: Shape) -> Float {
    match s {
        whole as Shape.Circle(_) => size(whole)
        _ => 0.0
    }
}
```

**Brace patterns.** In `Name { field_patterns }`, `Name` is never a new binding. So the first-character rule of *Bare names: variant or binding* does not apply to it, and the case of `Name` does not decide the pattern. The type at the pattern position decides, and the compiler does not look in scope first. The rule is the same at every pattern position: `match` arms at any depth, each alternative of an OR-pattern, `assert_matches`, `let`, `for`, and parameters. So `let User { name, .. } = u` is a struct pattern.

| The type at the position is | `Name` is | Result |
|---|---|---|
| an enum | a variant of that enum | that variant |
| an enum | a struct in scope, and not a variant | `TypeError` (E0300); the help lists the variants |
| an enum | neither | `NoSuchVariant` (E0547) |
| a struct | that struct | a struct pattern |
| a struct, a builtin type, a tuple or a type parameter | another type in scope | `TypeError` (E0300) |
| a struct, a builtin type, a tuple or a type parameter | no type, and a variant of a visible enum | `EnumPatternNeedsEnumScrutinee` (E0308) |
| a struct, a builtin type, a tuple or a type parameter | no type, and no variant of a visible enum | `UnknownType` (E0507); the help gives the nearest type name |

When the position is an enum that declares a variant `Name`, a struct `Name` in scope does not change the result. So a new `import` cannot change the meaning of an arm. If an error occurs inside such an arm (a wrong field label, for example), the diagnostic has a `note:` that says a struct `Name` is also in scope. It has no `help:`, because the arm is valid. To name the variant in a way that scope cannot change, write `Enum.Name { .. }`: a qualified name resolves by its path (*Qualified names and the wrong type*, below).

**A value whose type is not known.** A pattern finds its variant from the type of the matched value. When an unannotated closure parameter has no known type yet, a brace head means a struct and sets the type. A variant head has no enum to search, so it is `error[CannotInferType]` (E0301), and the help annotates the parameter:

```blink
type Lit { v: Int }
type Tok { Word(Int), End }

fn main() ! IO {
    let f = fn(x) {
        match x {
            Lit { v } => v           // `x` is the struct `Lit`
        }
    }
    io.println("{f(Lit { v: 3 })}")  // prints 3

    let g = fn(y) {
        match y {
            Word(n) => n             // error[CannotInferType] (E0301): the type of `y` is not known here,
            End => 0                 //   so `Word` names no variant
        }                            //   help: annotate the parameter: `fn(y: Tok)`
    }
    io.println("{g(Tok.Word(3))}")
}
```

The search for a visible enum with a variant `Name` runs only after the name has failed to resolve. It can change the code of an error. It never changes the meaning of a valid pattern. A bare name or a paren payload on a struct (`Point(x)`) stays E0308, as *Bare names: variant or binding* says.

```blink
type Point { x: Int, y: Int }
type point3 { x: Int }
type Shape { At { x: Int, y: Int }, Dot }

fn px(p: Point) -> Int {
    match p {
        Point { x, .. } => x           // the struct at this position
    }
}

fn sx(s: Shape) -> Int {
    match s {
        At { x, .. } => x              // a variant of Shape
        Dot => 0
    }
}

fn qx(s: Shape) -> Int {
    match s {
        Shape.At { x, .. } => x        // the variant, by path
        Shape.Dot => 0
    }
}

fn lx(p: point3) -> Int {
    match p {
        point3 { x } => x              // a struct name need not start with an uppercase letter
    }
}
```

A name that is no type, on a struct, is E0507. It is not E0308 (`Point` has no variants) and not E0300 (no second type exists):

```blink
fn bad(p: Point) -> Int {
    match p {
        Pointt { x, .. } => x          // error[UnknownType]
    }
}
```

```
error[UnknownType]: unknown type `Pointt`
  help: did you mean `Point`?
```

A name that is a variant of a visible enum, on a type that is not an enum, gets E0308 with the help of *Bare names: variant or binding*:

```blink
type Color { Red, Green }

fn f(n: Int) -> Int {
    match n {
        Red { x } => x                 // error[EnumPatternNeedsEnumScrutinee]: Int has no variant `Red`
        _ => 0
    }
}
```

A struct that is not a variant of the enum at the position is E0300, with the variants in the help:

```blink
fn g(s: Shape) -> Int {
    match s {
        Point { x, .. } => x           // error[TypeError]: pattern of type `Point` used on a value of type `Shape`
        _ => 0
    }
}
```

**A variant the enum does not declare.** A variant pattern must name a variant that its enum declares. The compiler reports `error[NoSuchVariant]` (E0547) for:

- a bare name with a paren payload (`Somee(v)`) when the type at that pattern position is an enum that has no variant of that name;
- a name with a brace payload (`Zed { .. }`) when the type at that pattern position is an enum that has no variant of that name and no struct of that name is in scope (*Brace patterns*);
- a bare name with no payload and an uppercase first character (`Dott`) when the type at that pattern position is an enum that has no variant of that name;
- a qualified name `K.Zed`, with or without a payload, when the enum `K` declares no variant `Zed`.

A variant pattern needs an enum. When the type at the pattern position is not an enum, a bare name with a paren payload, and a bare name with an uppercase first character and no payload, is `EnumPatternNeedsEnumScrutinee` (E0308), as *Bare names: variant or binding* says. A name with a brace payload follows *Brace patterns*. The rule is "not an enum". These types are examples, not a full list: a builtin scalar, a struct, a tuple, a `List` or a `Map`, and a type parameter. A type alias is resolved first, so an alias of an enum is an enum. For a struct, the message says that the type has no variants: "`Point` is a struct; it has no variants". For a scalar or a builtin generic type, the message says: "`Int` is not an enum; it has no variants". For a type parameter, the help suggests no variant. The compiler reports E0308 for a type parameter where the generic function is defined, not at a call.

```blink
fn total(xs: List[Int]) -> Int {
    match xs {
        Empty => 0         // error[EnumPatternNeedsEnumScrutinee]
        _ => 1
    }
}
```

```
error[EnumPatternNeedsEnumScrutinee]: `List[Int]` is not an enum; it has no variants
  help: to bind the value, write a lowercase name
```

When the type at the pattern position is not known yet, the compiler reports `CannotInferType` (E0301, §3.4 *Under-Determined Types*), not E0547 or E0308. A variant pattern on a builtin scalar, bare or qualified, is `EnumPatternNeedsEnumScrutinee` (E0308, §3.4 *Enums Nominally Distinct from Int*). A qualified pattern `Q.V` where `Q` is not an enum is a different error: it is E0547 (*Qualified names and the wrong type*, below). A bare name with no payload whose first character is not an uppercase letter is a binding, so it never gets E0547.

The rule applies at every depth. In `Some(Somee(v))` on an `Option[Option[Int]]`, the inner pattern is checked against the payload type of `Some`, so `Somee` gets E0547.

The span is the variant name: `Somee` in `Somee(v)`, `Zed` in `K.Zed`. The help uses the nearest-name suggestion (ERROR_CATALOG *Conventions*). Its candidates are the variants of the enum at that pattern position that are visible at the site. A variant that another arm already matches stays a candidate. Outside the module of a `pub opaque type`, the help lists and suggests no variant of that type. With one suggestion, the rename is machine-applicable only when the payload forms agree: a pattern with no payload and a unit variant, a `( )` payload and a variant declared with `( )`, or a `{ }` payload and a variant declared with `{ }`. Otherwise the help names the variant but the fix is not machine-applicable. With no suggestion, the help lists the declared variants. The terminal text may shorten a long list and give a count of the rest; the count line names `--format json` and `blink explain NoSuchVariant`. Structured output (`--format json`, the language server) lists every variant.

```blink
type Shape { Circle(Float), Square(Float), Dot }

fn area(s: Shape) -> Float {
    match s {
        Circel(r) => 3.14159 * r * r   // error[NoSuchVariant]
        Square(w) => w * w
        Dott => 0.0                    // error[NoSuchVariant]: not a new binding
    }
}
```

```
error[NoSuchVariant]: `Shape` has no variant `Circel`
  help: did you mean `Circle`?
error[NoSuchVariant]: `Shape` has no variant `Dott`
  help: did you mean `Dot`?
```

The qualified form `Shape.Dott` gets the same error.

When a bare name with a payload is not a variant of the type at the position, and exactly one enum visible at the site declares that name, the error gets a `note:` that names the enum. The compiler finds that enum only to write the note; the note never changes what the pattern means:

```blink
type Token { Num(Int), Plus }
type Expr { Lit(Int), Add }

fn value(t: Token) -> Int {
    match t {
        Lit(n) => n        // error[NoSuchVariant]
        Plus => 0
    }
}
```

```
error[NoSuchVariant]: `Token` has no variant `Lit`
  note: `Lit` is a variant of `Expr`, not of `Token`; a pattern for `t` can name only variants of `Token`
  help: `Token` declares: Num, Plus
```

**Qualified names and the wrong type.** The parser reads `A.B { ... }` as one dotted-brace form, and `A.B` the same way. The compiler checks a qualified pattern in this order, and the first failure is the only error for that pattern:

0. Resolve `A`. If `A` names a type in scope, the pattern is `Q.V` with `Q` = `A` and `V` = `B`, and steps 1 to 3 run for it. Otherwise, if `A` names an imported module (§10.1 *Qualified Access*), `A.B { ... }` is a module-qualified struct pattern (*Module-qualified struct patterns*, below). If `A` names neither, `Q` = `A` and step 1 reports it.
1. Resolve `Q`. A name that is not a type is `UnknownType` (E0507).
2. Look up `V` in `Q`. A variant that `Q` does not declare is E0547, and the message names `Q`. If `Q` is a type that is not an enum, `Q` declares no variant, and the error is E0547. The message says what `Q` is. The scrutinee type does not change this.
3. Compare `Q` with the type at the pattern position. A different type is `TypeError` (E0300).

So `Other.Zed` on a `T` scrutinee gives one E0547 for `Other`, and no E0300. `Point.Zed` on a `Color` scrutinee, where `Point` is a struct, gives one E0547 too. A qualified variant of a different enum, such as `Other.Q(v)` on a `T` scrutinee, is E0300, the same error as `let t: T = Other.Q(1)`. A struct pattern of a different struct type, such as `Q { y }` on a `P` scrutinee, is also E0300 (*Brace patterns*, above, gives the other cases of a brace head). The header names both types, and the span is the whole path (`Other.Q`) or type name (`Q`). The help lists the variants of the expected type. When that type declares a variant with the same name and the same payload form, the help gives the fix `T.Q`, and the fix is machine-applicable.

```blink
type T { A(Int), Q(Int) }
type Other { Q(Int) }

fn f(x: T) -> Int {
    match x {
        Other.Q(v) => v    // error[TypeError]
        T.A(v) => v
    }
}
```

```
error[TypeError]: pattern of type `Other` used on a value of type `T`
  help: write `T.Q`; `T` declares: A, Q
```

A type parameter is equal only to itself. A qualified enum pattern or a struct pattern on a scrutinee of a type parameter is E0300, with or without bounds. The compiler reports it where the generic function is defined, not at a call.

```blink
type Color { Red, Green }

fn name[T](t: T) -> Str {
    match t {
        Color.Red => "red"     // error[TypeError]
        _ => "other"
    }
}
```

```
error[TypeError]: pattern of type `Color` used on a value of type `T`
```

A qualified pattern `Q.V` where `Q` is not an enum is E0547, whatever the scrutinee type. The header names what `Q` is. For a struct it says: "`Point` is a struct; it has no variants". For a scalar or a builtin generic type it says: "`Int` is not an enum; it has no variants". The span is the variant name.

```blink
type Point { x: Int, y: Int }
type Color { Red, Green }

fn f(c: Color) -> Int {
    match c {
        Point.Zed => 1     // error[NoSuchVariant]
        _ => 0
    }
}

fn g(xs: List[Int]) -> Int {
    match xs {
        List.Zed(v) => v   // error[NoSuchVariant]
        _ => 0
    }
}
```

```
error[NoSuchVariant]: `Point` is a struct; it has no variants
error[NoSuchVariant]: `List[Int]` is not an enum; it has no variants
```

Step 3 has one exception. On an `Int` (or another builtin number type), a qualified variant of an enum is `EnumPatternNeedsEnumScrutinee` (E0308), and the help suggests a conversion. The exception is for a builtin scalar position only. On a struct, a `List`, a tuple or a type parameter, the same pattern is E0300. These types are examples, not a full list.

```blink
type Color { Red, Green }
type Point { x: Int, y: Int }

fn from_int(n: Int) -> Str {
    match n {
        Color.Red => "red"   // error[EnumPatternNeedsEnumScrutinee]
        _ => "other"
    }
}

fn from_point(p: Point) -> Str {
    match p {
        Color.Red => "red"   // error[TypeError]
        _ => "other"
    }
}

fn from_list(xs: List[Int]) -> Int {
    match xs {
        Option.Some(v) => v  // error[TypeError]
        _ => 0
    }
}
```

```
error[EnumPatternNeedsEnumScrutinee]: match arm names variant `Color.Red`, but the value being matched has type `Int` -- a scalar has no variants
  help: match the enum itself, or cross the boundary explicitly with Color.from_int(...), which answers Option[Color]
error[TypeError]: pattern of type `Color` used on a value of type `Point`
error[TypeError]: pattern of type `Option` used on a value of type `List[Int]`
```

A type alias resolves at step 1. A qualified pattern through an alias of an enum is legal.

**Module-qualified struct patterns.** `mod.Type { field_patterns }` is a struct pattern for the struct `Type` that module `mod` declares. It is valid at each place where the bare `Type { ... }` is valid: a match arm, a nested pattern, an alternative of an OR pattern, `let`, `for`, and a parameter. The label checks E0525, E0316 and E0319 (*Struct patterns* below) apply to it without change. The qualified spelling of a struct is `mod.Type`. The qualified spelling of a variant is `Type.Variant`. The two spellings are different forms, and step 0 above chooses between them by resolution.

```blink
import geo

fn px(p: geo.Point) -> Int {
    match p {
        geo.Point { x, .. } => x
    }
}

fn py(geo.Point { y, .. }: geo.Point) -> Int {
    y
}
```

For `mod.Type { ... }` the steps run as follows:

- Step 1: a type that module `mod` does not declare is `UnknownType` (E0507). A name `mod` that is neither a type nor an imported module gets the same error as any other unknown qualifier.
- Step 2 does not run. The pattern names a struct, so the compiler looks up no variant, and E0547 does not apply.
- Step 3: a struct of a different type than the scrutinee is E0300.
- `geo.Shape { .. }`, where `Shape` is an enum, gets the same diagnostic as the bare `Shape { .. }`. The message names each type by the rule of §10.6 *Names in Diagnostics*: `Shape (geo)`, or `Shape` when the bare name `Shape` resolves to that type at the pattern. The caret shows the source as written.

```blink
import geo

fn bad(p: geo.Point) -> Int {
    match p {
        geo.Point { x, z, .. } => x    // error[NoSuchField]: `Point (geo)` has no field `z`
    }
}
```

```blink
import geo

fn bad(p: geo.Point) -> Int {
    match p {
        geo.Shape { .. } => 0    // error[TypeError]: see below
    }
}
```

```
error[TypeError]: pattern of type `Shape (geo)` used on a value of type `Point (geo)`
 --> main.bl:5:9
  |
5 |         geo.Shape { .. } => 0
  |         ^^^^^^^^^^^^^^^^
```

**A name that is a type and a module.** When `A` names a type in scope and also names an imported module, the type wins (step 0). The pattern `A.B { ... }` is then `Q.V` with `Q` = `A`, and the error is about the type, not the module. The compiler adds a `note:` that names the module and the fix: give the module an alias (§10.5 *Import Aliases*) and write the alias as the qualifier. The note appears only when `A` also names an imported module. When `A` is only a type, the compiler gives no note.

```blink
import Option

fn f(p: Option.Point) -> Int {
    match p {
        Option.Point { x, .. } => x    // error[NoSuchVariant]
    }
}
```

```
error[NoSuchVariant]: `Option` has no variant `Point`
  note: `Option` is also an imported module; to use its type `Point`, give the module an alias with `import Option as opt` and write `opt.Point { x, .. }`
```

**A type qualified twice.** `mod.Type.Variant` and `mod.Type.Variant { ... }` in a pattern are `ModuleQualifiedType` (E1007), as in every other position (§10.1 *Qualified Access*). A variant is reached through its type, so the help tells the user to import the type and to write `Type.Variant`.

```blink
import geo

fn area(s: geo.Shape) -> Int {
    match s {
        geo.Shape.Circle { r } => r    // error[E1007]
        _ => 0
    }
}
```

```
error[E1007]: a type member or variant is reached through a module qualifier (`geo.Shape.Circle`) instead of an imported type
  help: import the type and write `Shape.Circle`: add `import geo.{Shape}`
```

The fix is machine-applicable only when module `geo` is imported and the new import line is a pure addition. An import line is a pure addition when all three of these hold:

- No binding in the module is named `Shape`.
- No alias in the module names the type `geo.Shape`.
- No selective import of `geo` exists in the module that the new name could join instead.

When one of them fails, the help is text only.

**The payload form of a variant pattern.** A variant pattern has the payload form that its variant declares. The compiler checks the form after it finds the variant, so the checks of *A variant the enum does not declare* and *Qualified names and the wrong type* come first. The rule applies at every depth and in every pattern position.

- A unit variant takes a bare name or a qualified name: `Dot`, `Shape.Dot`.
- A variant declared with `( )` takes a paren pattern with one sub-pattern for each field, in declaration order: `Circle(r)`, `Rect(w, h)`. A paren pattern has no `..`. Write `_` for a field that the arm does not use.
- A variant declared with `{ }` takes a brace pattern (*Struct patterns*, below): `At { x, y }`.
- `V { .. }` is legal on every variant that has a payload, declared with `( )` or with `{ }`. It binds no field and matches every value of the variant.

A pattern that does not have the declared form is `TypeError` (E0300). These are the four cases:

- a bare name or a qualified name with no payload, on a variant that has a payload (`Circle =>` on `Circle(Int)`, or on a variant declared with `{ }`);
- a paren pattern with fewer or more sub-patterns than the variant has fields;
- a paren pattern on a variant declared with `{ }`, with any number of sub-patterns;
- a payload on a unit variant (`Dot(x)`).

Each error has a `note:` that lists the fields of the variant in order. For a unit variant the list is empty. The help gives two fixes, in this order: `V { .. }`, and then, for a variant declared with `( )`, `V(_, _)` with one `_` for each field.

```blink
type Shape {
    Circle(Int)
    Rect(w: Int, h: Int)
    At { x: Int, y: Int }
    Dot
}

fn size(s: Shape) -> Int {
    match s {
        Circle => 1           // error[TypeError]: no payload, and `Circle` has one
        Rect(w) => w          // error[TypeError]: 1 sub-pattern, and `Rect` has 2 fields
        At(a, b) => a         // error[TypeError]: a paren pattern, and `At` is declared with `{ }`
        Dot(x) => x           // error[TypeError]: a payload, and `Dot` has none
    }
}
```

```
error[TypeError]: variant `Circle` has a payload, and the pattern has none
  note: fields of `Shape.Circle`, in order: Int
  help: to match every `Circle`, write `Circle { .. }`
  help: to name each field, write `Circle(_)`
error[TypeError]: variant `Rect` has 2 fields, and the pattern has 1
  note: fields of `Shape.Rect`, in order: w (Int), h (Int)
  help: to match every `Rect`, write `Rect { .. }`
  help: to name each field, write `Rect(_, _)`
```

To match every value of a variant that has a payload, write the brace form. Every other arm of `size` above uses a form that fits:

```blink
fn size(s: Shape) -> Int {
    match s {
        Circle { .. } => 1         // every Circle
        Rect(w, h) => w * h
        At { x, y } => x + y
        Dot => 0
    }
}
```

Each of these errors makes a bad arm (*An arm with a bad pattern covers nothing*, below). The compiler cannot know which values the user meant the arm to match, so it does not guess a repair. An unguarded bad arm turns off E0004 for the match, and E0004 comes back when the user fixes the pattern.

**After the error.** Each binder under a pattern with one of these errors has the poison type (§6.3.5). The compiler still checks the arm body and suppresses each diagnostic that only the poison type causes. *Exhaustiveness* below says how such an arm counts for coverage. These rules apply to `blink check` and to `blink build` alike: each variant pattern resolves to its enum and variant before code generation, or the compiler reports an error, so the two commands report the same diagnostics for one program.

**After a field error.** `NoSuchField` (E0525) and `DuplicateField` (E0316) in a struct pattern or a variant brace pattern (*Struct patterns* below) also leave the arm checked, but the poison is narrower. Only a binder under an unknown label has the poison type. A binder under a label that the type declares keeps the type of its field, and so does a binder under the second of two equal labels. `PatternMissingRest` (E0319) poisons nothing, and an arm with only this error is not a bad arm: the compiler checks it as if the pattern had `..`.

**Literal.** Integer, float, boolean, and string literals match by value equality.

```blink
match status {
    200 => "ok"
    404 => "not found"
    _ => "other"
}
```

**Constructor.** Matches enum variants, destructuring their fields. A constructor pattern has one sub-pattern for each field of its variant, and a bare name does not match a variant that has a payload (*The payload form of a variant pattern*, above).

```blink
fn area(shape: Shape) -> Float {
    match shape {
        Circle(r) => 3.14159 * r * r
        Rectangle(w, h) => w * h
        Point => 0.0
    }
}
```

A paren pattern that writes labels follows the rule for a paren payload (§3.4 *The payload form of a construction*). So `At(x: a, y: b)` on a variant declared with `{ }` is `TypeError` (E0300), as `At(x: 1, y: 2)` is in an expression. The brace pattern `At { x, y }` is the form that variant takes.

**Nested patterns.** Patterns compose — any sub-position accepts a full pattern.

```blink
fn describe(val: JsonValue) -> Str {
    match val {
        JsonValue.Null => "null"
        JsonValue.Bool(true) => "yes"
        JsonValue.Bool(false) => "no"
        JsonValue.Int(n) => "int: {n}"
        JsonValue.Float(f) => "float: {f}"
        JsonValue.Str(s) => "string: {s}"
        JsonValue.Array(items) => "array of {items.len()}"
        JsonValue.Object(fields) => "object with {fields.len()} fields"
    }
}
```

**Tuple patterns.** Match and destructure tuple values (see also §3.8).

```blink
fn classify(pair: (Int, Int)) -> Str {
    match pair {
        (0, 0) => "origin"
        (0, _) => "y-axis"
        (_, 0) => "x-axis"
        _ => "other"
    }
}
```

**List patterns.** Match list values by length and element values. Square brackets in pattern position.

```blink
fn dispatch(command_path: List[Str]) -> Str {
    match command_path {
        [] => "help"
        ["build"] => "building"
        ["daemon", "start"] => "starting daemon"
        ["daemon", "stop"] => "stopping daemon"
        ["daemon", sub] => "unknown daemon subcommand: {sub}"
        [cmd] => "unknown command: {cmd}"
        _ => "too many segments"
    }
}
```

Rest wildcard `..` matches zero or more trailing elements (tail position only, no binding):

```blink
fn process(tokens: List[Str]) -> Str {
    match tokens {
        [] => "done"
        [first, ..] => "processing: {first}"
    }
}
```

`..` in list patterns cannot bind a variable. Use `.slice()` or loops for tail access.

The `..` rest sigil is unified across struct and list patterns — same concept ("remaining elements I didn't name"), same sigil. See §2.16 for the full spread/rest operator specification, including the construction-side dual (`..source` in struct literals).

**Exhaustiveness**: list patterns are length-checked. The compiler tracks which concrete lengths are covered. A wildcard `_` or `..` arm is **always required** — lists are unbounded, so finite length patterns cannot be exhaustive. `[]` + `[_, ..]` IS exhaustive (covers empty + non-empty).

```
error[NonExhaustiveMatch]: non-exhaustive match on List[Str]
 --> cli.bl:15:5
  |
15|     match path {
  |     ^^^^^ patterns cover lengths 0, 1, 2 — no catch-all for longer lists
  = help: add a `_` wildcard arm or `[_, _, ..] rest pattern
```

**Struct patterns.** Match struct types by field values. Type name is required (nominal matching). The name is a struct type, or a variant of the enum at that position (*Brace patterns*, above); a different struct type is E0300 (*Qualified names and the wrong type*, above). Field punning binds a field to a variable of the same name, so a field named by a keyword cannot use the short form: write `Event { type: t, .. }` (§2.23 *Members and Bindings*). `..` is required when not all fields are listed.

The compiler checks the labels of a struct pattern and of a variant brace pattern (`Rect { w, .. }`, `geo.Rect { w, .. }` and `Shape.Rect { w, .. }`) in the same way. It checks them at every depth and in every pattern position: `match` arms, nested patterns, `let`, `for`, and each alternative of an OR-pattern. The labels form a set, as the labels of a literal do (§2.14 *Checking a Literal's Fields*). The checks run after the type-name checks (E0507, E0547, E0300) of *Qualified names and the wrong type*, in this order:

1. **A label twice** is `DuplicateField` (E0316). The error is at the second label, with a `note:` at the first.
2. **A label that the type or variant does not declare** is `NoSuchField` (E0525). The candidates for the nearest-name suggestion (Error Catalog, *Conventions*) are the declared fields that the pattern does not already label. With one suggestion, the rename is machine-applicable. With none, the help lists the declared fields and marks those the pattern already labels. For a punned label, as in `Point { x, yy }`, the fix writes `y: yy`. The binder and the arm body stay as they are, so the fix cannot change which name a use in the arm refers to. The help never says "or add the field to `T`" for a pattern label.
3. **Fields left out with no `..`** is `PatternMissingRest` (E0319). One error for each pattern, at the type or variant name. It lists each missing field and its type, in declaration order. A field that is the one suggestion for an unknown label in the same pattern is not missing. If the list is then empty, the compiler reports nothing. A field default (§2.14) does not count as naming the field: a pattern that leaves out a field with a default still needs `..`. The error gives two fixes, always in this order:
    1. Add `..`. The `applicability` of this fix is `machine-applicable`, and it is the preferred fix.
    2. Write `f: _` for each left-out field `f`. The `applicability` of this fix is `suggestion`. It keeps the pattern closed: a field that the type gains later is an error again.

`PatternMissingRest` is a different code from `MissingField` (E0315). A literal gives the missing fields values. A pattern only names or skips them.

```blink
type Point { x: Int, y: Int }

fn sum(p: Point) -> Int {
    match p {
        Point { x, y } => x + y                // field punning
    }
}

fn sum_long(p: Point) -> Int {
    match p {
        Point { x: px, y: py } => px + py      // the same pattern, with a binder for each label
    }
}
```

```blink
type Point3 { x: Int, y: Int, z: Int }

fn get_x(p: Point3) -> Int {
    match p {
        Point3 { x, y } => x        // error[PatternMissingRest]: `z` is left out
        Point3 { x, yy, .. } => x   // error[NoSuchField]: `yy`
    }
}
```

```
error[PatternMissingRest]: `Point3` pattern leaves out field `z` (Int) and has no `..`
  = help: add `..`:
          Point3 { x, y, .. }
  = help: write `z: _` for the left-out field (not machine-applicable):
          Point3 { x, y, z: _ }
error[NoSuchField]: `Point3` has no field `yy`
  = help: rename the label to `y` and keep the binder `yy`:
          y: yy
```

The first `PatternMissingRest` fix is machine-applicable. The second is a suggestion, and the terminal marks it (§8.6).

```blink
match user {
    User { name: "admin", .. } => grant_admin_access()
    User { name, age, .. } if age >= 18 => allow_access(name)
    User { name, .. } => deny_access(name)
}

// Nested: struct inside enum
match response {
    Ok(User { name, email, .. }) => send_welcome(name, email)
    Err(ApiError.NotFound(msg)) => log_error(msg)
    Err(_) => log_error("unknown error")
}

// Field punning: { name } is short for { name: name }
match config {
    ServerConfig { port, debug: true, .. } => start_debug(port)
    ServerConfig { port, .. } => start(port)
}
```

#### OR-Patterns

Multiple patterns separated by `|` share a single arm body. All alternatives must bind the same set of variable names with the same types and the same mutability (*Mutable Binders*, below). `|` binds looser than constructor application, tighter than `=>`. No nested OR inside constructors — use `Some(1) | Some(2)`, not `Some(1 | 2)`.

```blink
match status_code {
    200 | 201 | 204 => handle_success(response)
    400 | 422 => handle_client_error(response)
    500 | 502 | 503 => handle_server_error(response)
    code => handle_unknown(code)
}

match event {
    Event.Click(x, y) | Event.Touch(x, y) => handle_input(x, y)
    Event.Quit => break
    _ => {}
}
```

```
error[InconsistentPatternBindings]: inconsistent bindings in OR-pattern
 --> input.bl:5:5
  |
5 |     Some(x) | None => use(x)
  |     ^^^^^^^   ^^^^ `None` does not bind `x`
  |
  = help: all alternatives must bind the same variables
```

A binder that is `mut` in one alternative and not in another gets the same error. The fix puts `mut` on the binder in every alternative. `blink fix` can apply it, because the alternatives share one arm body:

```
error[InconsistentPatternBindings]: inconsistent bindings in OR-pattern
 --> input.bl:5:5
  |
5 |     Event.Click(mut x, y) | Event.Touch(x, y) => step(x, y)
  |                 -----                  ^ `x` is not `mut` here
  |                 |
  |                 `x` is `mut` here
  |
  = help: write `mut x` in every alternative, or in none
```

#### Range Patterns

Integer and character ranges match contiguous value sets. Both `..` (exclusive end) and `..=` (inclusive end) are supported, consistent with range expression syntax (§2.9). Only `Int`, sized integers (`I8`, `U8`, etc.), and `Char` types are allowed — not `Float` or `Str`. The exhaustiveness checker tracks covered ranges.

A bound is one of these, and nothing else:

- An integer literal, with an optional `-` (`-128`). A `Char` literal (`'a'`).
- The name of a `const` item (§2.21), bare (`MAX`) or qualified by its module (`limits.MAX`). The `const` has type `Int`, a sized integer or `Char`. The compiler resolves the name in the normal way (§3.4 *Resolution order*), and a local binding of the same name does not change the result. The compiler evaluates the `const` at type check, so the `const` must have a value that it can compute. The value of the bound must fit the type of the scrutinee, as a literal bound does, so `E0318` applies to it.

A foreign constant (§9.1, *`@ffi let` — Foreign Constants*) is not a `const` item. The target's C compiler sets its value, so the compiler cannot read it at type check. A foreign constant as a bound is `RangeBoundNotConst` (E0323), and the help names the foreign constant as the cause and offers a guard.

A bound is never an expression. `0..=K + 1` is `RangeBoundNotConst` (E0323). So is a name that is not a `const` item of those types, and so is a `const` that depends on itself. It is one error for all of these, and its help names a guard.

```blink
fn describe(end: ExitKind) -> Str {
    match end {
        Signaled(SIGBUS..=SIGSEGV) => "range"    // error[RangeBoundNotConst]: `SIGBUS` is a foreign constant: the target's C headers set its value
                                                 // help: use a guard: `Signaled(n) if n >= SIGBUS && n <= SIGSEGV`
        Signaled(n) if n == SIGBUS => "bus"      // OK: a guard is run-time code
        _ => "other"
    }
}
```

A `const` name is a bound only next to `..` or `..=`. A lone `K =>` is still `EnumPatternNeedsEnumScrutinee` (*Bare names: variant or binding*, above).

```blink
fn classify_http(code: Int) -> Str {
    match code {
        100..=199 => "informational"
        200..=299 => "success"
        300..=399 => "redirect"
        400..=499 => "client error"
        500..=599 => "server error"
        _ => "unknown"
    }
}

// Combined with OR-patterns
match score {
    0 => "zero"
    1..=59 => "failing"
    60..=100 => "passing"
    _ => "invalid"
}
```

Bounds with a negative literal and with a `const` name:

```blink
const MAX_RETRIES: Int = 5

fn retry_class(n: Int) -> Str {
    match n {
        -1 => "unset"
        0..=MAX_RETRIES => "retry"        // OK: a const named as a bound
        _ => "too many"
    }
}
```

A guard is the repair for a bound that is not a literal or a `const` name. A guard does not count toward exhaustiveness, so the `match` needs a `_` arm.

```blink
const MAX_RETRIES: Int = 5

fn retry_class(n: Int) -> Str {
    match n {
        0..=MAX_RETRIES + 1 => "retry"    // error[RangeBoundNotConst]
        _ => "too many"
    }
}
```

```
error[RangeBoundNotConst]: a range bound must be a literal or the name of a const
  help: to use a computed bound, write a guard: `n if n >= 0 && n <= MAX_RETRIES + 1 =>`
```

```blink
fn retry_class(code: Int) -> Str {
    match code {
        n if n >= 0 && n <= MAX_RETRIES + 1 => "retry"   // OK: a guard takes any expression
        _ => "too many"
    }
}
```

#### Pattern Binding (`as`)

Bind the matched value to a name while simultaneously destructuring it. The bound name gets the pre-destructured value (scrutinee type). Syntax: `name as pattern`. In a refutable pattern, `name` starts with a lowercase letter or `_`.

```blink
match get_config() {
    config as ServerConfig { port, .. } if port > 1024 =>
        start_with_config(config, port)
    _ => start_with_defaults()
}

match event {
    original as Event.Request(req) => {
        log_event(original)
        handle(req)
    }
    _ => {}
}
```

#### Mutable Binders (`mut`)

A **binder** is a name that a pattern binds: a variable binding, a punned field name, or the name before `as`. In a refutable pattern, a binder does not start with an uppercase letter (*Bare names: variant or binding*). A binder is immutable, like a `let` binding (§2.2). To make a binder mutable, write `mut` directly before it. `let mut x = v` is the one-binder case of this rule. The rule is the same in `let`, `for`, `match` arms and parameter patterns.

```blink
fn widen(pair: (Int, Int), pts: List[(Str, Int)], o: Int?) {
    let (mut lo, mut hi) = pair         // two mutable binders
    lo -= 1
    hi += 1

    let (mut count, total) = (0, 10)    // `total` is not mut
    count += total
    io.println("{lo} {hi} {count}")

    for (name, mut score) in pts {      // only `score` is mut
        score += 1
        io.println("{name}: {score}")
    }

    match o {
        Some(mut n) => {
            n *= 2
            io.println("{n}")
        }
        None => {}
    }
}
```

**`mut` marks one name.** `mut` applies to the binder right after it and to nothing else. In `let mut whole as (a, b) = pair`, only `whole` is mutable; `a` and `b` are not. To make each of them mutable, write `let mut whole as (mut a, mut b) = pair`.

**Struct fields.** In a punned field, `mut` goes before the field name: `Point { mut x, .. }` is short for `Point { x: mut x, .. }`. In a renamed field, `mut` goes before the binder after the colon: `Point { x: mut px, .. }`. A field label is not a binder, so `Point { mut x: px }` is an error (below).

**`mut` before a pattern that is not a binder.** `mut` before a tuple, a struct, a constructor, a variant, `_`, a literal or a range binds no name. This is `error[E0613] MutOnPattern`. `blink fix` can apply each fix:

| Code | Fix |
|---|---|
| `let mut (x, y) = pair` | `let (mut x, mut y) = pair` |
| `for mut (k, v) in pairs` | `for (mut k, mut v) in pairs` |
| `Some(mut Point { x, y })` | `Some(Point { mut x, mut y })` |
| `Point { mut x: px }` | `Point { x: mut px }` |
| `mut _`, `mut 5`, `mut None` | remove `mut` |

For a tuple, struct or constructor, the fix puts `mut` on every binder inside it. This keeps the meaning of the old form. `for mut i in xs` is legal: `i` is a binder.

```
error[MutOnPattern]: `mut` must come before a name, not a tuple pattern
 --> pair.bl:2:9
  |
2 |     let mut (x, y) = pair
  |         ^^^ this `mut` marks no name
  |
  = help: put `mut` on each name in the pattern: `let (mut x, mut y) = pair`
```

**A `mut` binder is a mutable root.** A `mut` binder follows every rule for a `let mut` binding. It can be the root of an assignment or a mutating method call (§3.2.2 *Construction and Mutability*). `async.spawn` cannot capture it (E0650, §2.8). This holds for a `mut` parameter, a `mut` binder in a parameter pattern and `mut self` as well: E0650 fires for every mutable root. `warning[UnusedMut]` fires on each `mut` binder that the body never mutates (§3.6 *Lints*). A mutation whose root is a binder with no `mut` is `error[E0610] MutationRequiresMut`, and the fix inserts `mut` before that binder.

**A binder is a new local.** Binding copies the matched value into the binder, as `let` does. An assignment to a `mut` binder changes the binder only, never the matched value. A shared cell in the value stays shared (§3.6 *Shared cells*), so a mutating call on it shows through both names:

```blink
type User { name: Str, visits: Int, tags: List[Str] }

fn visit(u: User?) {
    match u {
        Some(mut v) => {
            v.visits += 1               // changes `v` only; `u` keeps the old count
            v.tags.push("seen")         // `tags` is a shared cell: `u` sees "seen" too
        }
        None => {}
    }
}
```

**Parameter patterns.** Each binder in a parameter pattern is a parameter (§3.6 *Mutable Parameters*). `mut` makes it a mutable root for a mutating method call only. An assignment to it is `error[E0612] ParamAssign`, with or without `mut`.

**`with ... as`.** The name after `as` in `with expr as name { }` is not a pattern binder. It is never `mut` (§2.18 *Rules*).

#### Guard Clauses

A guard is a boolean expression attached to a match arm with `if`. The arm matches only when the pattern matches AND the guard evaluates to `true`. Guards must be pure expressions — no effect operations in guard position. Guards are opaque to the exhaustiveness checker; a match with guards always requires a wildcard or otherwise complete coverage.

```blink
fn classify(n: Int) -> Str {
    match n {
        0 => "zero"
        n if n > 0 => "positive"
        _ => "negative"
    }
}
```

Guards apply to the entire OR-pattern group: `Some(x) | Some(y) if x > 0` means `(Some(x) | Some(y)) if x > 0`.

#### Exhaustiveness

Every `match` must cover all possible values. The compiler performs exhaustiveness analysis and rejects incomplete matches.

```
error[NonExhaustiveMatch]: non-exhaustive match
 --> geometry.bl:15:5
  |
15|     match shape {
  |     ^^^^^ missing pattern: `Triangle`
  |
  = fix: add arm `Triangle(base, height) => <expr>`
```

The exhaustiveness checker handles:
- **Enum variants** — tracks which variants are covered
- **Boolean** — `true` and `false` must both appear (or wildcard)
- **Integer/char ranges** — tracks covered intervals, reports uncovered ranges
- **Nested patterns** — recursive analysis through constructors, tuples, and structs
- **Guards** — treated as opaque (may be false), so guarded arms do not contribute to exhaustiveness
- **OR-patterns** — union of covered patterns per alternative
- **`Never` payloads** — a variant whose payload type is `Never` still needs an arm. The checker does not remove the arm because no value can reach it. The arm body may be the payload itself, which has type `Never` and fits any expected type. §3.2 shows the `Err(e) => e` form.
- **Unreachable arms** — an arm, or one OR-alternative, that earlier unguarded arms already cover is `UnreachableArm` (W0710), a warning. The check never reports a live arm. It may miss a dead one. It reports at least the shapes listed in *Unreachable arms* below. It never reports an arm for a variant whose payload type is `Never`.

**An arm with a bad pattern covers nothing.** A *bad arm* is an arm whose pattern, at any depth, has a `NoSuchVariant` (E0547) error, an `EnumPatternNeedsEnumScrutinee` (E0308) error (a variant name on a type that is not an enum, in any form), an `UppercaseBinder` (E0560) error, one of the pattern `TypeError` (E0300) errors of *Pattern Forms* above, or a `NoSuchField` (E0525) or `DuplicateField` (E0316) error in a struct pattern or a variant brace pattern (*Struct patterns* above). `PatternMissingRest` (E0319) alone does not make a bad arm: the checker treats the pattern as if it had `..`. This list governs. The next sentence is a guide for a new pattern error, not a second rule. An error is a bad-arm error when the user cannot repair it without changing which values the arm matches. The checker treats a bad arm as an arm that matches no value. It never treats it as `_`. Then:

- When a match has an unguarded bad arm, the compiler reports no `NonExhaustiveMatch` (E0004) for that match. The missing coverage is probably the variant that the bad arm tried to name.
- A guarded bad arm does not turn off E0004. A guarded arm never adds coverage, so an E0004 next to it stays true after the user corrects the name.
- The compiler reports no `UnreachableArm` (W0710) for the bad arm itself. Each other check runs as usual, E0005 included. Because the bad arm covers nothing, it never makes a later arm look unreachable, and each such report stays true whatever repair the user makes.

```blink
fn get(x: Option[Int]) -> Int {
    match x {
        Somee(v) => v      // error[NoSuchVariant]; no E0004 for `Some`
        None => 0          // checked as usual; not unreachable
    }
}

fn get_pos(x: Option[Int]) -> Int {
    match x {
        Somee(v) if v > 0 => v   // error[NoSuchVariant]
        None => 0
    }                            // error[NonExhaustiveMatch]: missing `Some`
}

fn pick(n: Int) -> Int {
    match n {
        Some(y) => y       // error[EnumPatternNeedsEnumScrutinee]; no E0004
    }
}

fn pick_guarded[T](x: T) -> Int {
    match x {
        None if true => 0        // error[EnumPatternNeedsEnumScrutinee]
    }                            // error[NonExhaustiveMatch]
}

type Color { Red, Green }

fn pick(c: Color) -> Int {
    match c {
        Red as x => x.to_int()   // error[UppercaseBinder]; no E0004 for `Green`
        Green => 2               // checked as usual; not unreachable
    }
}
```

**Unreachable arms.** Arms run from top to bottom: the first arm that matches runs. An arm is *unreachable* when the unguarded arms above it already match every value that its pattern matches. It never runs. This does not change what the program does, so it is a warning, not an error: `UnreachableArm` (W0710), with the header "unreachable match arm". The primary span is the pattern, not the body.

- **Never a live arm.** The check never reports an arm that some value can reach. It may miss an arm that no value can reach. A pattern with a refutable payload does not cover its variant: `Some(5)` above `Some(v)` is a live arm and gets no report. Range, tuple, struct and `Str` patterns may be missed.
- **Guards.** A guarded arm above covers nothing, because its guard may be false (the *Guards* rule of the list above). A guarded arm below gets a report when the unguarded arms above cover its pattern: the guard does not change that.
- **The reports that the check must give.** The check reports at least these arms: an arm after an unguarded `_` or bare binding; and an arm whose pattern is a variant, `true`, `false` or a literal that an earlier unguarded arm already names, when that variant's payload patterns are all irrefutable. It also always reports a pattern that is identical to an earlier unguarded pattern, in the same arm (an OR-alternative) or in an earlier arm. The test for this is equality of the two patterns, not a cover of refutable payloads. The check may miss any other dead arm.
- **OR-patterns.** Each dead alternative gets its own report, at the span of that alternative. When every alternative is dead, the arm gets one report.
- **More than one arm covers.** When no one earlier arm covers the pattern but the earlier arms cover it together, each earlier arm that is needed gets a label. A label never points at an arm that the cover does not need.
- **`Never` payloads.** The check never reports an arm for a variant whose payload type is `Never`. It does not reason about types with no values.
- **Bad arms.** A bad arm covers nothing and gets no report (above).

```blink
fn after_catch_all(x: Option[Int]) -> Int {
    match x {
        _ => 0
        Some(v) => v          // warning[UnreachableArm]
        None => 1             // warning[UnreachableArm]
    }
}

fn repeated_variant(x: Option[Int]) -> Int {
    match x {
        None => 0
        None => 1             // warning[UnreachableArm]
        Some(v) => v
    }
}

fn repeated_bool(b: Bool) -> Int {
    match b {
        true => 1
        false => 0
        true => 2             // warning[UnreachableArm]
    }
}

fn repeated_literal(n: Int) -> Int {
    match n {
        1 => 10
        1 => 11               // warning[UnreachableArm]
        _ => 0
    }
}

fn repeated_pattern(x: Option[Int]) -> Int {
    match x {
        Some(1) | Some(1) => 1    // warning[UnreachableArm] on the second alternative
        Some(1) => 2              // warning[UnreachableArm]
        Some(_) => 3
        None => 0
    }
}
```

The next functions show the other rules:

```blink
fn live_arm(x: Option[Int]) -> Int {
    match x {
        Some(5) => 1          // not reported
        Some(v) => v          // not reported: `Some(5)` does not cover `Some(v)`
        None => 0
    }
}

fn may_miss(n: Int) -> Int {
    match n {
        0..=10 => 1
        5 => 2                // dead, and the check may miss it
        _ => 0
    }
}

fn joint_cover(x: Option[Int]) -> Int {
    match x {
        None => 0
        Some(v) => v
        None | Some(_) => 9   // warning[UnreachableArm]: both arms above are needed
    }
}

fn guarded(x: Option[Int]) -> Int {
    match x {
        Some(v) if v > 0 => v     // covers nothing
        Some(v) => 0 - v          // not reported
        Some(_) => 5              // warning[UnreachableArm]: `Some(v)` covers it
        None => 0
    }
}
```

```
warning[UnreachableArm]: unreachable match arm
 --> src/shape.bl:5:9
  |
3 |         other => 0
  |         ----- this arm matches every value
5 |         Circle(r) => r * r
  |         ^^^^^^^^^ no value reaches this arm
  |
  = help: remove the arm, or move it above `other`
```

For `joint_cover`, the report puts a label on each of the two arms above (`None` and `Some(v)`) and the primary span on `None | Some(_)`.

The help is text only. No fix is machine-applicable, because the mistake may be in the earlier arm, so `blink fix` never changes the arms. Suppress the warning on a function with `@allow(UnreachableArm)`, or set its level with `W0710 = "off"` or `W0710 = "error"` under `[lints]` (§4.16.8).

**Why exhaustiveness matters for AI.** The single most common bug AI-generated code produces is the forgotten case. A missing `None` handler, an unhandled error variant, an enum value added without updating all consumers. Exhaustive matching makes this class of bug structurally impossible. The compiler mechanically identifies what's missing and suggests the fix. An AI agent can apply the fix automatically — this is the generate-compile-fix loop working as designed.

#### Refutable vs Irrefutable Patterns

Patterns are classified as **irrefutable** (always match) or **refutable** (may fail to match).

`let` bindings and `for` loops require **irrefutable** patterns. A refutable pattern in `let` position is a compile error. `match` arms accept refutable patterns.

**Irrefutable patterns** (allowed in `let` and `for`):
- Variable binding: `let x = ...`
- Wildcard: `let _ = ...`
- Tuple of irrefutable patterns: `let (a, b) = ...`
- Struct with all irrefutable field patterns + `..`: `let User { name, .. } = ...`
- Single-variant enum: if an enum has exactly one variant, that variant's pattern is irrefutable
- Nested irrefutable: `let ((x, y), label) = ...`

**Refutable patterns** (only in `match` arms):
- Literals: `0`, `true`, `"hello"`
- Specific enum variants when the enum has multiple variants: `Some(x)`, `None`, `Ok(v)`
- Range patterns: `1..=5`
- OR-patterns: `Some(x) | None`
- Struct patterns with literal field values: `User { name: "admin", .. }`

```blink
// OK: irrefutable — tuple always has 2 elements
let (x, y) = get_point()

// OK: irrefutable — struct destructuring with rest
let User { name, email, .. } = get_user()

// OK: irrefutable in for loop
for (key, value) in map {
    io.println("{key}: {value}")
}
```

```
error[RefutableLetPattern]: refutable pattern in `let` binding
 --> auth.bl:3:5
  |
3 |     let Some(x) = maybe_value
  |         ^^^^^^^ pattern `None` not covered
  |
  = help: use `match` or `??` instead:
  |   let x = maybe_value ?? default_value
  |   match maybe_value { Some(x) => ..., None => ... }
```

#### Destructuring Summary

Destructuring is the irrefutable subset of pattern matching. It works uniformly in `let` bindings, `for` loops, and function parameters (§3.8 for tuples).

```blink
// Tuple destructuring
let (name, age) = get_user_info()
let (status, body) = parse_response(data)?

// Nested tuple destructuring
let ((x, y), label) = get_labeled_point()

// Struct destructuring
let User { name, email, .. } = get_current_user()

// Ignoring elements
let (_, count) = tally(items)

// Mutable names: `mut` goes before each name that changes
let (mut lo, hi) = bounds(xs)

// In for loops
for (key, value) in map {
    io.println("{key}: {value}")
}
```

---

### 3.6 Traits

Traits define shared behavior. They are the sole polymorphism mechanism in Blink. There is no inheritance, no subtyping, no implicit conversions.

#### Trait Declaration

```blink
trait Display {
    fn fmt(self, mut sb: StringBuilder)
    final fn display(self) -> Str {
        let sb = StringBuilder.new()
        self.fmt(sb)
        sb.to_str()
    }
}

trait Eq {
    fn eq(self, other: Self) -> Bool
    final fn ne(self, other: Self) -> Bool {
        !self.eq(other)
    }
}

trait Hash: Eq {
    fn hash(self) -> U64
}

trait Ord: Eq {
    fn cmp(self, other: Self) -> Ordering
}

trait Clone {
    fn clone(self) -> Self
}

trait Debug {
    fn debug(self) -> Str
}
```

The `Ordering` type used by `Ord.cmp` is compiler-known and auto-imported in the module prelude (vote: 5-0):

```blink
type Ordering {
    Less
    Equal
    Greater
}
```

`Clone` is the one trait in this list that a program cannot implement. A written `impl Clone` is `WrittenCloneImpl` (E1403). A type gets `Clone` from `@derive(Clone)` (§3.6.1 *Clone Semantics*).

#### Hash Contract and Seeding

`Hash` is for container keys and its value has a seed for each process. For a cryptographic digest, see `Sha256` in §3.2.3 (`std.digest`).

`hash(self) -> U64` returns a hash of the value. Implementations must satisfy the coherence law with `Eq`: for any `a` and `b`, `a == b` implies `a.hash() == b.hash()`. Coherence is a property of `hash` against `eq`.

**Iteration order.** A `Map` or `Set` iterates in insertion order (vote: 6-0; see [Map/Set Insertion Order rationale](../decisions/map-insertion-order-reaudit.md)):

- `insert` adds a new key at the end. `insert` on a key that is already present replaces the value and keeps the key's position.
- `remove` keeps the relative order of the remaining keys. A key inserted again after `remove` goes at the end.
- `keys()`, `values()`, `entries()` and `for` give the same order.

```blink
let mut scores: Map[Str, Int] = Map.new()
scores.insert("carol", 3)
scores.insert("alice", 1)
scores.insert("carol", 4)
for (name, score) in scores {
    io.println("{name}: {score}")
}
// carol: 4
// alice: 1
```

A `Map` or `Set` made from other values is built by inserts in this order:

- `clone()` keeps the order.
- `a.union(b)` gives the elements of `a` in `a`'s order, then the elements of `b` that are not in `a`, in `b`'s order.
- `a.merge(b)` on a `Map` gives the keys of `a` in `a`'s order, then the keys of `b` that are not in `a`, in `b`'s order. A key in both takes `b`'s value.
- `filter` and `map_values` on a `Map` keep the receiver's order.
- `collect()`, and any build from a list, inserts in the order of the input. For a duplicate key, the key keeps its first position and takes the last value.
- A std deserializer inserts in document order, but keeps the first entry for a duplicate key (§3.6.2 *Map and Set Order*).

**Hash seed.** The runtime picks a random hash seed for each process. The random seed protects a `Map` or `Set` that holds untrusted keys from hash-flooding attacks. The seed controls only how keys go into buckets. It has no effect on iteration order, on `debug()` text, or on serializer output. The language has no API that reads or sets the seed.

**Equality and reuse.** Iteration order is **not** part of a `Map`/`Set` value's identity — two maps with equal entry sets are `==`-equal regardless of insertion history (§3.6 *Container Equality*). A compiler may reuse the result of a pure call only for arguments that are identical in representation. `==` does not license reuse: two `==` values can give different results (two equal maps can iterate in different orders).

**Float keys.** `F32`/`F64` do not implement `Hash`, and a `Float` (or any type transitively containing one) used as a `Map`/`Set` key is rejected at type-check as `E1400 MapKeyNotHashable`. This is a permanent contract, not a missing impl: float equality cannot satisfy the `Eq`/`Hash` coherence law — `-0.0 == 0.0` holds while the two have distinct bit patterns, so a bitwise hash would give equal values different hashes. Round to an integer key instead.

**Non-hashable keys and elements in general.** Only builtin scalars (`Int`, sized ints, `Bool`, `Char`, `Str`), `Never` (§3.2), a tuple whose elements are all hashable, the std handle types `Child` (§4.4.8) and `Stmt` (§4.4.10), and a user `struct`/`enum` that implements `Hash` and `Eq` implement `Hash`. `Never` is the only type outside these groups on the list; it gives no container a way in. A program cannot add an `impl Hash` to a std type (*Trait Coherence*), so the list stays closed. A `Stmt` is a `Map` key in the driver of §4.7.2 (`stmts: Map[Stmt, Entry]`). A user type gets the two impls from `@derive(Hash, Eq)` or from a written `impl` (§3.6, *Trait Coherence*). A fieldless enum is `Eq` already (*Container Equality*), so it needs only `@derive(Hash)` or an `impl Hash`. Every other type — every container (`List`, `Map`, `Set`, `Option`, `Result`), `Range`, `Bytes`, `StringBuilder`, and any `fn`/closure type — has no `Hash` impl and cannot gain one, so using one as a `Map` key or `Set` element is rejected at type-check as `E1400 MapKeyNotHashable`, the same code as the Float case above. A tuple is hashable **if and only if** every one of its elements is; `(Int, Option[Int])` is rejected because its second element is not, even though `(Int, Str)` is accepted.

**A type parameter as a key or element.** A generic body is checked once, from its written bounds (*No implied bounds*, §3.6). A type parameter with no `Hash` bound is not known to be hashable. So a body that uses such a parameter, or a type that contains it, as a `Map` key or a `Set` element is `error[E1400] MapKeyNotHashable` at that use, in `blink check`, whatever the caller passes. The help and the fix add `T: Hash` (`Hash: Eq`, so no `Eq` bound is needed). The compiler never adds the bound itself.

- **A fn or an impl:** the bound goes on the binder of the parameter, on the fn (`fn f[T: Hash]`) or on the impl (`impl[T: Hash] Cnt for Box[T]`).
- **A trait method:** the bound goes on the trait method (`fn m[U: Hash](self, u: U) -> Int`). An impl method repeats it (§3.6 *Method Type Parameters*). A caller that holds only `X: Tr` then sees the bound in the trait signature, so a call through the trait is checked against it.
- **A trait:** a key that uses the trait's own parameter needs the bound on the trait (`trait Store[K: Hash]`, *Bounds on a Trait Declaration*). A key that uses `Self` needs `Hash` as a supertrait (`trait Foo: Hash`).
- **A call:** a caller that passes a type with no `Hash` impl for a `T: Hash` parameter gets the unmet-bound error at the call (E0306), not E1400.

```blink
type Pt { x: Int }

fn count[T](xs: List[T]) -> Int {
    let mut s = Set.new()
    for x in xs { s.insert(x) }        // error[MapKeyNotHashable] (E1400) at `x`
    s.len()                            // help: add `T: Hash`
}

fn count_ok[T: Hash](xs: List[T]) -> Int {
    let mut s = Set.new()
    for x in xs { s.insert(x) }        // OK: `T: Hash`
    s.len()
}

fn pairs[K](k: K) -> Int {
    let mut m: Map[(K, Int), Int] = Map.new()   // error[MapKeyNotHashable] (E1400): `(K, Int)` holds `K`
    m.len()
}

trait Tr {
    fn m[U: Hash](self, u: U) -> Int   // the bound is on the trait method
}

type Foo { a: Int }

impl Tr for Foo {
    fn m[U: Hash](self, u: U) -> Int { // the impl repeats the bound
        let mut s = Set.new()
        s.insert(u)                    // OK
        s.len()
    }
}

fn outer[X: Tr](x: X) -> Int { x.m(Pt { x: 1 }) }   // error[E0306] at the call: `Pt` has no `Hash`
```

An impl whose method keys a parameter that its trait signature leaves unbounded gets E1400 at the key, in the impl body, with the help to put the bound on the trait method. The impl cannot add the bound alone: the type parameters of an impl method must match those of its trait method, bounds included (E0906, §3.6 *Method Type Parameters*).

```blink
trait Cnt { fn cnt[U](self, u: U) -> Int }

impl Cnt for Foo {
    fn cnt[U](self, u: U) -> Int {
        let mut s = Set.new()
        s.insert(u)                    // error[MapKeyNotHashable] (E1400): put `U: Hash` on the trait method `Cnt.cnt`
        s.len()
    }
}
```

**A type parameter as a key or element in a written type.** `Map` and `Set` act as if their declarations were `type Map[K: Hash, V]` and `type Set[T: Hash]`. A written type is under that bound as a written type is under any bound on a type declaration (§3.6 *Bounds on a Type Declaration*). The compiler never adds a bound for the user (*No implied bounds*). So a `Map` key or a `Set` element that a program writes in a type must be hashable under the `Hash` bounds that the program writes. `blink check` reports it at the type, and no body or call is needed.

- **Where.** A parameter type, a return type, a field type, an enum payload, the target of a type alias, a type inside a `fn` type, a local annotation, an `impl` header, a parameter or return type of a trait method, a type argument in a supertrait clause, in a bound or in a `where` clause (`trait S1[K]: Base[Map[K, Int]]`), and a type argument nested in any of these.
- **A concrete key.** A key with no `Hash` impl (`Map[Float, Int]`, `Set[List[Int]]`) is E1400 at the key in each of these places (*Float keys*, *Non-hashable keys and elements in general*).
- **A type parameter.** A type parameter with no `Hash` bound, or a key that holds one, is E1400 at the key. The help is a machine-applicable fix that adds `: Hash` to the exact binder of that parameter: the fn, the impl, the trait, the trait method, the type declaration or the alias.
- **`Self`.** In a trait, `Self` is a type parameter whose bounds are the trait itself and its supertraits. `Set[Self]` in a trait with no `Hash` supertrait is E1400 at `Self`, in a signature and in a default body, and the fix adds the supertrait: `trait Foo: Hash`.
- **The count of reports.** One declaration gives one E1400 for each binder, and `Self` counts as one binder. The error is at the first keyed use of the binder in source order. Each other keyed use of that binder in the same declaration is a label on that error.
- **A type that holds the key.** It writes the bound: `type Bag[T: Hash] { s: Set[T] }`. A type that does not write it is E1400 at the field, and the compiler does not give its `T` a `Hash` bound from the field. The bound of `Bag` is a bound that the declaration wrote, so `Bag[Float]` is E0306 at `Float`, and `fn f[U](b: Bag[U])` is E0306 at `U` until `f` writes `U: Hash`.

```blink
type Bag[T: Hash] { s: Set[T] }                           // OK
type Bad[T] { s: Set[T] }                                 // error[MapKeyNotHashable] (E1400) at `T`: write `type Bad[T: Hash]`
type Tagged[T] { One(Set[T]), Two }                       // E1400 at `T` in the payload
type M[K] = Map[K, Int]                                   // E1400 at `K` in the alias target
type M2[K: Hash] = Map[K, Int]                            // OK

fn size[K, V](m: Map[K, V]) -> Int { m.len() }            // E1400 at `K`; help: add `K: Hash`
fn size_ok[K: Hash, V](m: Map[K, V]) -> Int { m.len() }   // OK: `V` needs no bound
fn mk[T]() -> Set[T] { Set.new() }                        // E1400 at `T` in the return type
fn app[T](f: fn(Set[T]) -> Int) -> Int { 0 }              // E1400 at `T` in the `fn` type
fn loc[T](x: T) -> Int {
    let s: Set[T] = Set.new()                             // E1400 at `T` in the local annotation
    s.len()
}
fn pk[T](m: Map[(T, Int), Int]) -> Int { m.len() }        // E1400 at the key `(T, Int)`: it holds `T`
fn two[K](a: Map[K, Int], b: Set[K]) -> Map[K, Int] { a } // one E1400, at `K` in `a`; labels at `Set[K]` and at the return type
fn flt(m: Map[Float, Int], s: Set[Float]) -> Int { 0 }    // E1400 at each `Float`

fn use_bag(b: Bag[Float]) -> Int { 0 }                    // error[TraitBoundNotSatisfied] (E0306) at `Float`
fn pass[U](b: Bag[U]) -> Int { 0 }                        // E0306 at `U`: write `U: Hash`
fn pass_ok[U: Hash](b: Bag[U]) -> Int { b.s.len() }       // OK

trait Pk { fn pk[U](self, s: Set[U]) -> Int }             // E1400 at `U`: put `U: Hash` on the trait method
trait Pk2 { fn pk[U: Hash](self, s: Set[U]) -> Int }      // OK
type Holder[X] { x: X }
impl[T] Pk2 for Holder[Set[T]] { fn pk[U: Hash](self, s: Set[U]) -> Int { 0 } }       // E1400 at `T` in the header
impl[T: Hash] Pk2 for Holder[Set[T]] { fn pk[U: Hash](self, s: Set[U]) -> Int { 0 } } // OK
```

#### The `final` Modifier

A trait may declare a default method as `final` to seal it against override. The `final` keyword is a method-level modifier on trait default methods only — it appears nowhere else in the language.

```blink
trait Eq {
    fn eq(self, other: Self) -> Bool
    final fn ne(self, other: Self) -> Bool {
        !self.eq(other)
    }
}
```

**Default policy: overridable.** A trait default method without `final` is overridable. Any `impl` block may shadow the trait's default with an impl-site body of the same signature. The impl's body fully replaces the default at every call site for that implementing type.

**Opt-in sealing.** A trait author writes `final fn name(...) { body }` to forbid override. Sealed methods route to the trait's body at every call site, regardless of which type implements the trait. Use `final` for defaults that are *definitional derivations* from required methods — bodies whose correctness depends on matching the required methods exactly. Leave defaults open when the body is a *performance-overridable adapter* (e.g., Iterator adapter defaults, §3c.1) where a concrete impl can supply a faster specialization without changing observable behavior.

**Sealing requires a body.** `final` on a body-less (required) method is a parse error:

```
error[FinalRequiresBody]: `final` cannot apply to a required method
 --> shapes.bl:3:5
  |
3 |     final fn area(self) -> Float
  |     ^^^^^ `final` may only modify a default method (one with a body)
  |
  = help: either provide a body, or remove `final`
```

**Override semantics: replace-only.** When an open default is overridden in an `impl`, the impl's body fully replaces the default. There is no super-call mechanism to reach the original default from inside an override — Blink has no inheritance and no method-resolution-order chain to walk. To reuse the default's body, factor it into a free helper function and call that from both the default and the override.

```blink
trait Numeric {
    fn value(self) -> Float
    fn double(self) -> Float {           // open default
        self.value() * 2.0
    }
}

impl Numeric for Distance {
    fn value(self) -> Float { self.meters }
    fn double(self) -> Float {           // OK: replaces the default
        self.meters * 2.0
    }
}
```

**Monotonic sealing: one legal direction.** A method's sealed-ness is fixed at the trait that first declares its body, and no subtrait may flip it in either direction. Concretely, where `SubTrait : SuperTrait`:

- **Down the chain (un-sealing forbidden).** If `SuperTrait` seals method `m`, then `SubTrait` cannot un-seal `m`, and no `impl SubTrait` may override `m`. Sealing is preserved down the supertrait chain.
- **Up the chain (strengthening forbidden).** If `SuperTrait` declares `m` as an *open* default, a subtrait may not re-declare `m` to seal it. Writing `final fn m { body }` (or any redeclaration of `m`) in `SubTrait` is rejected with `E0733 SubtraitMethodRedeclaration`.

Strengthening is forbidden because Blink resolves trait methods statically against the trait the bound names, with no method-resolution order (§3.6 *Why Traits Over Inheritance*). If a subtrait could re-seal `m` with a different body, the same receiver would dispatch to two different bodies depending on whether it is viewed through the `SuperTrait` bound or the `SubTrait` bound — `via_super[T: SuperTrait](x).m()` and `via_sub[T: SubTrait](x).m()` would disagree for the same `x`, breaking the `SubTrait <: SuperTrait` coherence the seal exists to protect. This is the symmetric closure of the down-the-chain rule: the seal lives where the method is born.

```
error[SealedMethodOverride]: cannot override sealed method `ne`
  --> ord_ext.bl:8:5
   |
8 |     fn ne(self, other: Self) -> Bool { ... }
   |     ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ `Eq.ne` is `final` and `Ord : Eq`
   |
   = help: `final` defaults on supertraits remain sealed on subtraits and their impls
```

A subtrait that tries to strengthen an open supertrait default is rejected at the declaration site:

```blink
trait Greeter {
    fn greet(self) -> Str { "hello" }          // open default
}

trait LoudGreeter : Greeter {
    final fn greet(self) -> Str { "HELLO" }    // E0733 — rejected at this declaration
}
```

```
error[SubtraitMethodRedeclaration]: cannot seal inherited open default `greet`
  --> greet.bl:6:5
   |
6 |     final fn greet(self) -> Str { "HELLO" }
   |     ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ `Greeter.greet` is an open default; `LoudGreeter : Greeter` may not re-seal it
   |
   = note: sealing is monotonic — a subtrait cannot strengthen a supertrait's open
           default, because `x.greet()` would resolve differently through the
           `Greeter` view than the `LoudGreeter` view
   = help: to seal `greet` for every implementor, mark it `final` on `Greeter` itself
   = help: to specialize behavior for one type, override `greet` normally in its `impl`
```

`E0733` fires at the subtrait's redeclaration site, not at any call site, and applies to two cases: redeclaring a method a supertrait already provides as an open default, and redeclaring any supertrait method to add or change its contract (§3b.2 *Contracts on Trait Methods*). A normal `impl`-block override of that open default (without `final`) is unaffected — that is the ordinary replace-only override of §3.6 *The `final` Modifier*.

**Effect-row subtype for trait impls.** Every method an `impl` provides for a trait, whether it implements a required method or overrides an open default, must declare an effect row `R_i` with `R_i ⊆ R_t`, where `R_t` is the row the trait declares for that method. An impl may *narrow* the row (drop effects it does not use) but may not *widen* it (add effects the trait does not declare). A trait method with no `!` has the empty row, so every impl of it must also have no `!`. `Arena` is the exception: an impl method may have `! Arena` when the trait method has none (§5.2.1 *`! Arena` functions*). For a method whose row has no `_`, this rule is what lets a bound `T: Trait` stand as an upper bound on the effects of a call through it: a generic function with no `!` that calls `x.m()` for `x: T` performs no effects for any `T`. The rule covers fixed and empty rows. A trait method whose row has `_` and no callback source lets each impl choose its row (§4.15.2): only a row with no `_` bounds the impls, and effects beside that `_` limit no impl. A widening impl is rejected at the impl method with `error[TraitContractEffectMismatch]` (E0904). The check uses the impl method's effective row, so an impl that touches module state widens a row that lacks `State` (§4.16.1). See §4.5 *Effect Composition Rules* for the subtyping lattice. `final` defaults have no override site, so their row is fixed at the declaration. The compiler checks each default body, open or `final`, once, at the trait, against the row the trait method declares. A default body that touches module state, when that row does not name `State`, is E0552 at the method name (§4.16.1 *A trait default body*). A type that keeps a default has no impl method for it, so E0904 never fires on the body it keeps. An open default whose method has an impl-chosen `_` keeps the same meaning for a type that does not override it: that type's row for the method is the fixed part of the trait row, and the default body may perform no more than the fixed part (§4.15.2, *Default bodies under an impl-chosen `_`*). A `final` method may not have a `_` with no source (E0551).

Contracts on trait methods follow the same narrow-only shape: an impl inherits the trait method's `@requires` and `@ensures`, may add `@ensures`, and may not add `@requires` (E0912). See §3b.2 *Contracts on Trait Methods*.

```blink
trait Shout {
    fn shout(self) -> Int
}

type Box { v: Int }

impl Shout for Box {
    fn shout(self) -> Int ! IO {    // E0904 -- `Shout.shout` declares no effects
        io.print("{self.v}")
        self.v
    }
}
```

```
error[TraitContractEffectMismatch]: `shout` declares effects its trait method does not
  --> shout.bl:8:29
   |
8 |     fn shout(self) -> Int ! IO {
   |                            ^^ `IO` is not in the row of `Shout.shout`, which is empty
   |
   = help: remove `! IO` and do the IO at the call site, or add `IO` to `Shout.shout` in the trait
```

**Migration: `@deprecate_override` warning hop.** Flipping a stdlib default from open to sealed is a breaking change for downstream impls. The transition path is a two-step deprecate-then-seal:

1. The trait author marks the open default with `@deprecate_override`. Existing impls that override it still compile, but the compiler emits `W0731 OverrideOfDeprecatedDefault` at the override site.
2. In the next release, `@deprecate_override` is removed and `final` is added. Override sites that ignored the warning now hit `E0731 SealedMethodOverride`.

Flipping a sealed default to open is non-breaking and requires no migration.

#### The `Self` Type

`Self` is a built-in type alias that refers to the implementing type. It is valid in exactly two contexts:

1. **Trait declarations** — `Self` refers to whichever type will implement the trait. The whole declaration is in scope, header included: a supertrait clause and a bound on a type parameter can write `Self`.
2. **`impl` bodies** — `Self` refers to the type being implemented. The `Self` of an impl binds at the `{` of its body. The impl header is outside the body (see *`Self` in an impl header* below). In an impl body, `Self` names the target type in every position, a value path and a pattern too (see *`Self` as the head of a value path or a pattern* below).

Outside these contexts, `Self` is a compile error.

```blink
trait Eq {
    fn eq(self, other: Self) -> Bool       // Self = the implementing type
    final fn ne(self, other: Self) -> Bool {
        !self.eq(other)
    }
}

impl Eq for Color {
    fn eq(self, other: Self) -> Bool {     // Self = Color
        // ...
    }
}
```

```
error[SelfOutsideTraitOrImpl]: `Self` outside trait or impl
 --> utils.bl:3:18
  |
3 |     fn clone() -> Self {
  |                    ^^^^ `Self` is only valid inside trait declarations and impl blocks
```

**`Self` in an impl header.** The header of an impl names the type that the impl is for. `Self` cannot name that type before the header names it. So the `Self` of an impl binds at the `{` of the body, and every `Self` in the header is an error. The header holds the trait, the target type, the type arguments of both, the binders with their bounds, and the `where` clause. No header position is an exception.

```blink
trait Tr { fn m(self) -> Int }
type Point { x: Int }
type Box[T] { v: T }

impl Tr for Point {
    fn m(self) -> Int { self.x }                       // OK: Self is Point in the body
}

impl Tr for Self { fn m(self) -> Int { 1 } }           // E0569: write `impl Tr for Point`
impl Tr for Box[Self] { fn m(self) -> Int { 1 } }      // E0569: write `Box[Point]`
impl Self for Point { fn m(self) -> Int { 1 } }        // E0569 at `Self`; no other error
impl From[Self] for Point { /* ... */ }                // E0569: write `From[Point]`
impl Tr for Point where Self: Eq { /* ... */ }         // E0569: write `where Point: Eq`
impl[T: Tr[Self]] Tr for Box[T] { /* ... */ }          // E0569: a bound on a binder cannot write `Self`
impl[T] Tr for Box[T] where Self: Eq { /* ... */ }     // E0569: write `where T: Eq` or `where Box[T]: Eq`
```

Each refused `Self` is one E0569 error at the `Self` token. The refused `Self` gets no second error. So `impl Self for Point` is E0569 only, and not also E0740 (E0740 is for a name that is not a trait). A use that misses the impl gets no error either (*After an Error in an Impl Header*).

The error at a header site has a header-specific label and help. The label says that the header names the type. The help says what to write:

```
error[SelfOutsideTraitOrImpl]: `Self` in an impl header
 --> shapes.bl:5:13
  |
5 | impl Tr for Self {
  |             ^^^^ an impl header names its type, so `Self` is not bound here
  |
  = help: write the type: `impl Tr for Point`
```

For a type argument the help writes the type argument (`From[Point]`). For a `where` clause the help writes the clause again: `where Point: Eq`, or a bound on a binder such as `where T: Eq`. The spec fixes this content, not the wording.

The rule is for impl headers only. A trait declaration binds `Self` itself, so its own header keeps `Self`. A supertrait clause can write it:

```blink
trait Same[T] { fn same(self, o: T) -> Bool }
trait Pair: Same[Self] { fn left(self) -> Int }        // OK: each type that implements `Pair` implements `Same` for itself

type P { a: Int }
impl Same[P] for P { fn same(self, o: P) -> Bool { self.a == o.a } }
impl Pair for P { fn left(self) -> Int { self.a } }
```

A bound on a type parameter of the trait can write it too (*Bounds on a Trait Declaration*):

```blink pending
trait Conv[X: From[Self]] { fn conv(self) -> X }       // OK: `X` has a conversion from the type that implements `Conv`
```

**`self` is sugar for `self: Self`.** The first parameter of a trait method can be written as bare `self`, which desugars to `self: Self`. Method-call syntax (`x.method()`) requires the first parameter to be literally `self` — a method with `self` renamed (e.g., `this: Self`) is callable only via qualified syntax `Trait.method(this)`.

```blink
trait Display {
    fn fmt(self, mut sb: StringBuilder)                        // self: Self, enables x.fmt(sb)
    final fn display(self) -> Str {                        // sealed default, enables x.display()
        let sb = StringBuilder.new()
        self.fmt(sb)
        sb.to_str()
    }
}

trait Combiner {
    fn combine(a: Self, b: Self) -> Self   // no `self` param — not a method
}

// Combiner must be called with qualified syntax:
let merged = Combiner.combine(left, right)
```

**`Self` as the head of a value path or a pattern.** In an impl body, `Self` is the target type in every position. A value path or a pattern that `Self` heads compiles exactly as the same text with the type name does. In a trait default body, `Self` is abstract, and a build form or a pattern that `Self` heads is `SelfShapeInDefaultBody` (E0570).

```blink
type Color {
    Red
    Rgb(Int)
}

type Point {
    x: Int
    y: Int
}

fn Color.parse(s: Str) -> Color { if s == "red" { Color.Red } else { Color.Rgb(0) } }

trait Mk {
    fn make(n: Int) -> Self
    fn bump(self) -> Self
}

impl Mk for Color {
    fn make(n: Int) -> Self {
        if n == 0 { Self.parse("red") } else { Self.Rgb(n) }   // OK: a type-scoped fn of Color, and Color.Rgb(n)
    }
    fn bump(self) -> Self {
        match self {
            Self.Rgb(k) => Self.make(k + 1)                    // OK: a pattern and a static call
            Self.Red => Self.Red                               // OK: the same as Color.Red, as a pattern and as a value
        }
    }
}

impl Mk for Point {
    fn make(n: Int) -> Self { Self { x: n, y: n } }            // OK: the same as Point { x: n, y: n }
    fn bump(self) -> Self {
        let Self { x, y } = self                               // OK: the same as Point { x, y }
        Self { x: y, y: x }
    }
}
```

These are the rules for an impl body. Each rule has its own line:

- `Self.V` and `Self.V(..)` build a variant of the target enum, as `Color.V` and `Color.V(..)` do.
- `Self { x: 1, y: 2 }` builds the target struct, as `Point { x: 1, y: 2 }` does. A struct literal with no labels follows the same rule as the type name.
- `Self(..)` is a call. It compiles when `Point(..)` compiles, and it gives the code that `Point(..)` gives when that fails.
- `Self.f(..)` calls a type-scoped fn of the target type, as `Color.f(..)` does. It needs no trait.
- The patterns `Self.V`, `Self.V(..)` and `Self { x, y }` match as `Color.V`, `Color.V(..)` and `Point { x, y }` do.
- A form that the type name refuses gets the code that the type name gets. `Self.Blue` on `Color`, which has no `Blue`, is E0547, as `Color.Blue` is. `Self { z: 1 }` on `Point` is E0525, as `Point { z: 1 }` is.
- The impl of a trait and the plain impl of a type follow the same rules.
- Where `Self` names the type, the type name names it too. Neither spelling is an error.

```blink
impl Mk for Color {
    fn make(n: Int) -> Self { Self.Blue }                      // E0547: `Color` has no variant `Blue`, the same as `Color.Blue`
    fn bump(self) -> Self { self }
}

impl Mk for Point {
    fn make(n: Int) -> Self { Self { x: n, y: n, z: n } }      // E0525: `Point` has no field `z`, the same as `Point { x: n, y: n, z: n }`
    fn bump(self) -> Self { self }
}
```

In a trait default body, `Self` is abstract: the trait does not know the fields or the variants of the type that implements it. So every one of these forms is `SelfShapeInDefaultBody` (E0570), one error at the `Self` token:

- a variant build, `Self.V` and `Self.V(..)`;
- a struct build, `Self { .. }`, with labels or with none;
- a call `Self(..)`;
- a pattern `Self.V`, `Self.V(..)` and `Self { x }`.

The label says that `Self` is abstract in a trait default body, and that it has no fields or variants to build or match. The label also says that the same form compiles in an impl body. The help says to declare a trait fn that returns `Self` and to call it as `Self.make()`.

```blink
type Level {
    Low
    High
}

trait Mk {
    fn make() -> Self
    fn twice() -> List[Self] { [Self.make(), Self.make()] }   // OK: `make` is in the guarantee set
    fn origin() -> Self { Self.Low }                           // E0570
    fn pair() -> Self { Self { x: 0 } }                        // E0570
    fn blank() -> Self { Self {} }                             // E0570
    fn wrap() -> Self { Self(1) }                              // E0570
    fn is_low(self) -> Bool {
        match self {
            Self.Low => true                                   // E0570
            _ => false
        }
    }
    fn has_x(self) -> Bool {
        match self {
            Self { x } => x == 0                               // E0570
        }
    }
}

impl Mk for Level {
    fn make() -> Self { Self.Low }                             // OK: in an impl body `Self` is Level
}
```

```
error[SelfShapeInDefaultBody]: `Self` is abstract in a trait default body
 --> mk.bl:9:27
  |
9 |     fn origin() -> Self { Self.Low }
  |                           ^^^^ `Self` is abstract in a trait default body; it has no fields or variants to build or match
  |
  = note: the same form compiles in an impl body, where `Self` is the target type
  = help: declare `fn make() -> Self` in the trait and call `Self.make()`
```

A static call through `Self` in a default body follows the guarantee set of *Operations on `Self` in a Default Body*. `Self.f()` is legal when `f` is a function in the guarantee set, as `T.zero()` is for a type parameter with that bound. Any other `f` is E0305 `UnlicensedSelfOperation`. `Self.make()` above is legal because the trait declares `make`.

`Self` outside a trait declaration and an impl body is E0569, with no change: `Self.x`, `Self(..)`, `Self { .. }` and a `Self.V` pattern in a free fn are `SelfOutsideTraitOrImpl`.

**Plain `self` is a value.** The `self` of a method that declares plain `self` is a value like any other parameter: the method has its own copy. An assignment to it, or to a field of it, is a compile error (*Mutable Parameters* below).

**`mut self` is the place of the receiver.** In a method that declares `mut self`, `self` is the place that the call has as its receiver: `s` in `s.add(2)`. A write to `self` is a write to that place, and it happens at once. The rule is the same for each type: a user type, `Bytes`, and the hashers of `std.digest` (§3.2.3). A copy is another place, so it does not change:

```blink pending
type Page { b: Bytes, n: Int }

trait Append {
    fn add(mut self, x: Int)
}

impl Append for Page {
    fn add(mut self, x: Int) {
        self.b.push(x)
        self.n = self.n + 1
    }
}

fn main() {
    let mut s = Page { b: Bytes.new(), n: 0 }
    let t = s
    s.add(2)
    io.println("{s.b.len()} {s.n} {t.b.len()} {t.n}")    // 1 1 0 0
}
```

The receiver needs a mutable root (§3.2.2 *Construction and Mutability*): `t.add(2)` is `error[MutationRequiresMut]` (E0610).

`mut` on `self` says more than `mut` on another parameter. Each other parameter is a copy, with or without `mut`, and only a shared cell in it is common with the caller. *Writes Through `mut self`* below gives the cases.

`self` is not a reference that a program can keep. The forms `&self`, `&mut self` and `self: Box[Self]` do not exist. `let p = self`, `return self` and a struct field that gets `self` copy the value. State that two holders must share, such as a handler and the test that reads it, lives in a `let mut` binding that a closure or handler captured (§2.8, §4.7).

**Shared cells.** Passing or binding a struct copies its fields. A field whose value is a shared cell refers to the same cell after the copy. After `let mut b = a` and `b.x = 2`, `a.x` is unchanged; after `b.xs.push(5)`, `a.xs` holds the new element too. The shared cells are:

- `List`, `Map` and `Set`
- `StringBuilder`
- a closure or handler that captured a `let mut` binding (§2.8, §4.7)

This list is the only one; other sections refer to it. `Bytes` is not on it: a `Bytes` is a value (§3.2.3 *Bytes*).

Across tasks, `async.spawn` freezes each shared cell its captures reach until the task is joined (§2.8 *Shared cells in a spawned task*), and `ch.send` copies each shared cell the sent value reaches (§4.13 *Channel operations*). A shared cell that a module-level `let` reaches is read-only for the whole run (§2.12.1).

**Synchronized objects.** A synchronized object is a value whose state any task may use at the same time, with no freeze and no copy. The runtime makes each of its operations safe from any task. A copy of a synchronized object refers to the same state. The synchronized objects are:

- `Channel[T]`: a copy names the same queue (§4.13 *Channel operations*)
- `Handle[T]`: a copy names the same task (§4.13 *Handle[T]*)

A type joins this list only if each operation on it is safe from any task, and a value it hands from one task to another stays reachable from one task only. A `Channel` copies the value at send; a `Handle` gives its result only after its task has ended. Only the queue of a `Channel` and the join state of a `Handle` are synchronized. The values they carry are not: `ch.send` copies the shared cells a value reaches, so a value in a channel's buffer was copied when it was sent, and no other name reaches it. For this reason `async.spawn` and `ch.send` need not look inside a synchronized object: the freeze does not cover it, and the send does not copy it.

An effect handle name such as `io` or `db` is not on either list. It is not a value and cannot be bound, passed or sent (§3c.4 *Effect Handle Operations*). A `Handler[E]` value is a shared cell when its captures reach a `let mut` binding, as listed above.

Only a shared cell or a synchronized object can change through a second name. A value of any other type, at any depth, cannot. This holds for every copy: bind, pass, return and `clone()` (§3.6.1 *Clone Semantics*). `self` in a `mut self` method is not a copy: it is the receiver's place under another name, for the time of the call (*Writes Through `mut self`* below).

#### Mutable Parameters

A parameter is a binding and follows the binding rule (§3.2.2 *Construction and Mutability*). A parameter is immutable unless it is declared `mut`. A `mut` parameter, `self` included, may be the root of a mutating method call. The caller shares every collection it passes, so a `mut` parameter tells the caller: **this function may change the shared cells you pass.** `mut self` tells the caller more: this method may change the receiver itself (*Writes Through `mut self`* below).

```blink
fn add_route(mut srv: Server, r: Route) {
    srv.routes.push(r)                  // OK — root `srv` is mut
}

fn count(xs: List[Int]) -> Int {
    xs.push(0)                          // error[E0610] — `xs` is not mut
    xs.len()
}

trait Push {
    fn push(mut self, x: Int)
}

impl Push for Stack {
    fn push(mut self, x: Int) {
        self.items.push(x)              // OK — `mut self`
    }
}
```

**Parameter patterns.** Each binder in a parameter pattern is a parameter and follows the rules of this subsection. `mut` on it allows a mutating method call. An assignment to it is E0612 (below), with or without `mut`:

```blink
fn fill((mut xs, n): (List[Int], Int)) -> Int {
    xs.push(n)                          // OK — `xs` is a mut parameter
    xs.len()
}
```

**A parameter is never assigned.** An assignment to a parameter, or to a field of one, is a compile error, `error[E0612] ParamAssign`, with or without `mut`. Plain `self` is such a parameter. The one exception is `self` in a `mut self` method, which is the caller's place; a closure or handler in that method still cannot write it (*Writes Through `mut self`* below). A write to any other parameter changes only the callee's copy of the value, so the caller never sees it. To change a value locally, copy it to a `let mut` name. The copy can keep the parameter's name, and each later use names the copy:

```blink
fn gcd(a: Int, b: Int) -> Int {
    let mut a = a
    let mut b = b
    while b != 0 {
        let t = b
        b = a % b
        a = t
    }
    a
}

trait WithX {
    fn with_x(self, x: Int) -> Point
}

impl WithX for Point {
    fn with_x(self, x: Int) -> Point {
        Point { x: x, y: self.y }       // build a new value; `self.x = x` is an error
    }
}
```

```
error[ParamAssign]: cannot assign to parameter `a`
 --> gcd.bl:3:9
  |
3 |         a = b
  |         ^ `a` is a parameter
  |
  = note: a write to a parameter changes only this function's copy
  = help: shadow it at the top of the body: `let mut a = a`
```

The help shows the real name of the parameter and the exact line. The line is correct only at the start of the body. A `let mut a = a` after the first write leaves the error in place.

**The fix.** `blink fix` repairs a write to a parameter `p` with one line: `let mut p = p`, a top-level statement at the start of the body that owns `p`. The line keeps the name, so it adds no name and no later use changes. Each use after the line, in a nested block or a closure too, names the copy. The write already changed only a copy, so the fix keeps the meaning of the program. The fix covers:

- an assignment to the parameter (`a = b`);
- a write to a field of the parameter (`c.at = 5`);
- a binder in a parameter pattern;
- a write in a nested block, or in a closure, to a parameter of an outer function: the line goes at the start of that function's body;
- a write to a closure's own parameter: the line goes at the start of the closure body.

```blink
fn clamp(n: Int) -> Int {
    let mut n = n                       // `blink fix` inserts this line
    if n > 9 {
        n = 9
    }
    n
}

fn run(base: Int) -> Int {
    let add = fn(step: Int) -> Int {
        let mut step = step             // a closure's own parameter: start of the closure body
        step = step + base
        step
    }
    add(1)
}
```

Several writes to one parameter give one line. A function that writes two parameters gets one line for each, in parameter order: `gcd` above gets `let mut a = a`, then `let mut b = b`. Each diagnostic carries only the line for its own parameter (§8.6). The line raises no `warning[W0603] ShadowedVariable` (§2.12.1 *Function-local shadowing*).

A write to a field of a parameter changes only the copy, so the fix does not make the write visible to the caller. The note of the diagnostic says so:

```
error[ParamAssign]: cannot assign to parameter `c`
 --> bump.bl:4:5
  |
4 |     c.at = 5
  |     ^^^^ `c` is a parameter
  |
  = note: a write to a parameter changes only this function's copy; to give the caller the new value, return it
  = help: shadow it at the top of the body: `let mut c = c`
```

Three cases have help only and no fix. The first is a write to plain `self`, or to a field of it: `self` is not a legal `let` name (§2.23), and `mut self` changes the signature. The help gives the two repairs. When a trait declares the method, the help names the trait's signature, because an impl alone cannot add the `mut` (*Traits and impls* below):

```
error[ParamAssign]: cannot assign to parameter `self`
 --> counter.bl:9:9
  |
9 |         self.n = self.n + 1
  |         ^^^^^^ `self` is not `mut`
  |
  = help: to change the caller's value, declare `fn inc(mut self)` in the trait `Inc` (counter.bl:4) and in this impl
  = help: or build a new value and return it
```

The second is a write to `self` in a closure or handler of a `mut self` method, which has two repairs (*Writes Through `mut self`* below). The third is a write in `Scoped.enter()`, as the next diagnostic shows.

Inside `enter()` of a `Scoped` impl, which declares plain `self`, a write to a field of `self` gets a different help line. The usual cause is an attempt to keep state for `exit()`, and a local copy does not reach `exit()`:

```
error[ParamAssign]: cannot assign to parameter `self`
 --> timer.bl:9:9
  |
9 |         self.start = time.read()
  |         ^^^^^^^^^^ `self` is a parameter
  |
  = note: `exit()` receives the value the `with` item built, not this copy
  = help: set `start` when the value is built, and build it in the `with` item (§4.7.2)
```

This help text appears only in `Scoped.enter()`. A write to a parameter other than `self` gets the `shadow it` help above, with a fix.

**What `mut self` covers.** A method is mutating if and only if it declares `mut self`. The standard library declares `mut self` on methods that change state Blink holds as a value: the contents of a `List`, `Map`, `Set`, `StringBuilder` or `Bytes`, and the state of a hasher (§3.2.3). A change to state outside the language — memory behind a `Ptr`, a socket, a file, a database — is an effect, tracked by the effect row (§4) and the `@trusted` boundary (§9), not by `mut`. So `Ptr.write` (§9 *Pointer Operations*) and `TcpConn.write` take plain `self`, and a plain `let` pointer can write through.

**Traits and impls.** A trait method's `mut` markers are part of its contract. An impl may drop a `mut` that the trait declares, because an implementation that does not mutate satisfies a contract that allows mutation. An impl may not add a `mut` that the trait does not declare: `error[ImplAddsMut]`, with a related span on the trait's signature.

```blink
trait Display {
    fn fmt(self, mut sb: StringBuilder)
}

type Marker { id: Int }

impl Display for Marker {
    fn fmt(self, sb: StringBuilder) { }    // OK — drops `mut`, never mutates `sb`
}
```

**Function types erase `mut`.** A function type such as `fn(List[Int]) -> Int` carries no `mut` marker. A closure's `mut` parameter is local to that closure. A higher-order function can therefore change a collection through a closure argument with no `mut` at its own call site; `mut` marks where a mutation starts, not every path that reaches it. A closure cannot use such a path to add a callback whose effects the list type does not name (§4.15.5, *A slot inside a type argument*).

**Foreign functions.** An `@ffi` or `@runtime` function has no Blink body to check. Its author declares `mut` on each parameter whose Blink value the foreign code changes (for example the `@runtime` binding `sb_write(mut sb: StringBuilder, s: Str)`). The compiler trusts this declaration and cannot verify it; it is part of the audited premise of the `@ffi` boundary (§9). `mut` marks a param of a Blink value type (`List`, `Set`, `Map`, `Bytes`, `StringBuilder`). It is not used on a `Ptr` or an `@ffi.opaque` handle param, because the state behind those is outside the language. A missing `mut` is an audit defect, not a compile error (§9.1 *Handle Operations and `mut` on an `@ffi` Param*).

**Lints.** Three warnings support the rule. None is a guarantee:

| Warning | Fires on | Help |
|---|---|---|
| `MutAliasOfImmutable` | An argument to a `mut` parameter, or the right side of `let mut b = a`, when it is a place with a non-`mut` root | "`b` shares `a`'s collections; a change through `b` is visible through `a`" |
| `UnusedMut` | A `let mut` binding, `mut` pattern binder or `mut` parameter whose body never uses the mutability. It fires on each binder alone | Remove `mut` from that name. Does not fire on a `mut` an impl keeps from its trait, or on `@ffi` parameters |
| `LostWrite` | A write that no name can see: a `mut self` call that returns `()` on a temporary, or a `mut` parameter that the body only writes (*Writes Through `mut self`* below) | For a temporary: bind the value with `let mut`, call the method, and store the value back. For a parameter: return the new value |

`MutAliasOfImmutable` checks direct aliases only. An alias made through a call result (`id(a)`) or a struct literal (`W { xs: a }`) passes it. A local immutable `let` is not a promise that the value behind it never changes (§3.2.2). A module-level `let` is (§2.12.1).

When the root is a module-level `let`, a change through the alias panics, and the warning says so. Its help says to declare the binding `let mut`, or to change a new list. For a `pub let` it gives only the new list. It never names `.clone()`, because a clone shares the list:

```blink
let groups: List[Str] = []

fn keep(s: Str) {
    let mut g = groups     // warning[MutAliasOfImmutable]: a change through `g` panics
                           // help: declare `let mut groups`, or change a new list
    g.push(s)              // PANIC
}
```

**Rollout.** Each new error in this subsection follows the rule of §8.16.1 *Rollout of a new error*. That rule also says when a fix is machine-applicable and when the error carries help only. Before 1.0, `ParamAssign` (E0612) is an error in the first release that has it, with the fix of *A parameter is never assigned*; a program that assigns to a parameter gets the error, not a warning:

```blink
fn dec(n: Int) -> Int {
    n = n - 1                   // error[ParamAssign] at once; blink fix inserts `let mut n = n` at the start of the body
    n
}
```

#### Writes Through `mut self`

This subsection gives the cases of the rule *`mut self` is the place of the receiver* above. The examples use `Page` and `Append` from that rule, and write them again.

**One rule for each type.** A generic function does not need to know what the type holds:

```blink
type Page { b: Bytes }

type Stack { items: List[Int] }

trait Append {
    fn add(mut self, x: Int)
}

impl Append for Page {
    fn add(mut self, x: Int) { self.b.push(x) }
}

impl Append for Stack {
    fn add(mut self, x: Int) { self.items.push(x) }
}

fn twice[A: Append](mut a: A) -> A {
    a.add(1)
    a.add(2)
    a
}

fn main() {
    let p = twice(Page { b: Bytes.new() })
    let s = twice(Stack { items: [] })
    io.println("{p.b.len()} {s.items.len()}")     // 2 2
}
```

**The receiver can be a field path.** The write goes to the field that the path names. In a `mut self` method the path can start at `self`, so a call on a field of `self` changes the caller's value too:

```blink
type Page { b: Bytes }

type Book { cover: Page }

trait Append {
    fn add(mut self, x: Int)
}

impl Append for Page {
    fn add(mut self, x: Int) { self.b.push(x) }
}

impl Append for Book {
    fn add(mut self, x: Int) { self.cover.add(x) }
}

fn main() {
    let mut k = Book { cover: Page { b: Bytes.new() } }
    let old = k
    k.add(1)                                // changes `k.cover.b`
    k.cover.add(2)                          // the same place
    io.println("{k.cover.b.len()} {old.cover.b.len()}")    // 2 0
}
```

**`self = v` replaces the value.** It is legal in a `mut self` method, and the caller's place gets the value. An enum has no field to assign, so this is its form:

```blink pending
type Light { Red, Green }

trait Flip {
    fn flip(mut self)
}

impl Flip for Light {
    fn flip(mut self) {
        self = match self {
            Red => Light.Green
            Green => Light.Red
        }
    }
}

fn main() {
    let mut a = Light.Red
    a.flip()
    match a {
        Red => io.println("red")
        Green => io.println("green")        // prints: green
    }
}
```

**A write stays when the method ends early.** The method can end with `return`, with `?` or with a panic. Each write that ran before that stays. Code that goes on after a panic can thus see a change that is only half done: a test after `assert_panics` (§2.20), or a server after a request that panics (§4.4 *A panic in a request*):

```blink
type Page { b: Bytes }

trait Append {
    fn add_two(mut self, x: Int)
}

impl Append for Page {
    fn add_two(mut self, x: Int) {
        self.b.push(x)
        if x > 9 { panic("too large") }
        self.b.push(x)
    }
}

test "the first write stays" {
    let mut s = Page { b: Bytes.new() }
    assert_panics { s.add_two(10) }
    assert_eq(s.b.len(), 1)
}
```

**The place, then the arguments, then the body.** The call finds the place, runs the arguments, and then runs the body on the value that the place holds at that time. So a write that an argument makes to the same place stays:

```blink pending
type Page { b: Bytes, n: Int }

trait Append {
    fn add(mut self, x: Int)
}

impl Append for Page {
    fn add(mut self, x: Int) {
        self.b.push(x)
        self.n = self.n + 1
    }
}

fn main() {
    let mut b = Bytes.new()
    b.push(b.len())                         // pushes 0, the old length

    let mut s = Page { b: Bytes.new(), n: 0 }
    s.add({
        s.add(9)
        1
    })
    io.println("{s.b.len()} {s.n}")         // 2 2: both calls stay
    s.add({
        s.n = 5
        7
    })
    io.println("{s.n}")                     // 6: the body starts from 5
}
```

A method with plain `self` reads its receiver before the arguments run (§2.22 *What each form evaluates*).

**A closure argument can write the same place.** The place has one value. Each write goes to it in the order in which the writes run, and none is lost. There is no diagnostic:

```blink
type Page { b: Bytes }

trait Each {
    fn each(mut self, f: fn())
}

impl Each for Page {
    fn each(mut self, f: fn()) {
        self.b.push(1)
        f()
        self.b.push(2)
    }
}

fn main() {
    let mut s = Page { b: Bytes.new() }
    s.each(fn() { s.b.push(9) })
    io.println("{s.b.len()}")               // 3: the bytes 1, 9, 2
}
```

**A closure or handler in the method cannot write `self`.** The closure can live longer than the call, and then the place can be gone. An assignment to `self` or to a field of it, and a `mut self` call on `self` or on a field path of it, is `error[ParamAssign]` (E0612) in a closure or a handler. One call stays legal: a call on a field path whose type is itself a `List`, `Map`, `Set` or `StringBuilder`, because the closure holds the same cell. The error is the same when the closure does not leave the method, as with `visit` here:

```blink
type Tally { n: Int, b: Bytes, seen: List[Int] }

fn visit(xs: List[Int], f: fn(Int)) {
    for x in xs { f(x) }
}

trait Sum {
    fn sum(mut self, xs: List[Int]) ! IO.Print
}

impl Sum for Tally {
    fn sum(mut self, xs: List[Int]) ! IO.Print {
        visit(xs, fn(x) { self.seen.push(x) })          // OK: `seen` is a `List`
        visit(xs, fn(x) { self.n = self.n + x })        // error[ParamAssign] at `self.n`
        let f = fn() { self.b.push(1) }                 // error[ParamAssign] at `self.b`
        let h = handler IO.Print {
            fn print(msg: Str) { self.n = msg.len() }   // error[ParamAssign] at `self.n`
        }
        with h { f() }
    }
}
```

The help shows the two repairs, a `for` loop, or a `let mut` copy that the method assigns back:

```blink pending
type Tally { n: Int }

fn visit(xs: List[Int], f: fn(Int)) {
    for x in xs { f(x) }
}

trait Sum {
    fn sum(mut self, xs: List[Int])
    fn sum_copy(mut self, xs: List[Int])
}

impl Sum for Tally {
    fn sum(mut self, xs: List[Int]) {
        for x in xs { self.n = self.n + x }
    }

    fn sum_copy(mut self, xs: List[Int]) {
        let mut n = self.n
        visit(xs, fn(x) { n = n + x })
        self.n = n
    }
}
```

A closure that only reads `self` is legal. It holds the value that `self` had when the closure was made (§2.8 *`self` in a `mut self` method*).

**The call through the trait name.** `Append.add(s, 1)` is the call `s.add(1)`. The first argument is the receiver, so the call changes `s`, and an immutable root is the same error:

```blink pending
type Page { b: Bytes }

trait Append {
    fn add(mut self, x: Int)
}

impl Append for Page {
    fn add(mut self, x: Int) { self.b.push(x) }
}

fn main() {
    let mut s = Page { b: Bytes.new() }
    Append.add(s, 1)                        // `s.b.len()` is 1
    let t = Page { b: Bytes.new() }
    Append.add(t, 1)                        // error[MutationRequiresMut] at `t`
}
```

`Append.add` with no argument list is not a value (§3.4 *A trait-qualified method named as a value*).

**A write that no name can see.** `warning[LostWrite]` reports two shapes in which a write to a value is lost. In both, the type reaches no shared cell (*Shared cells* above):

1. **The receiver is a temporary, and the method returns `()`.** The caret is at the receiver. A method that returns a value gets no report, because the result can be the purpose of the call.
2. **The body only writes a `mut` parameter other than `self`.** Each use of the parameter is the root of the receiver of a `mut self` call that returns `()`: `b.push(1)`, or `p.b.push(1)` for a parameter `p`. The caret is at the first write, and there is one report for each parameter. A body that reads the parameter at any place gets no report, also when the read is before the last write.

A type that is, or contains, a type parameter gets no report, because the write can reach the caller for some types. The program compiles and runs in each case.

```blink
type Page { b: Bytes }

trait Append {
    fn add(mut self, x: Int)
    fn bump(mut self) -> Int
}

impl Append for Page {
    fn add(mut self, x: Int) { self.b.push(x) }

    fn bump(mut self) -> Int {
        self.b.push(0)
        self.b.len()
    }
}

fn mk() -> Page { Page { b: Bytes.new() } }

fn put(mut b: Bytes) {
    b.push(1)                               // warning[LostWrite]: the caller's value does not change
    b.push(2)                               // no second report for `b`
}

fn put_page(mut p: Page) {
    p.b.push(1)                             // warning[LostWrite]: `p.b` is a part of the copy
}

fn drop_len(mut p: Page) {
    let _ = p.bump()                        // no report: `bump` returns a value
}

fn put_any[A: Append](mut a: A) {
    a.add(1)                                // no report: `A` can hold a `List`
}

fn put_and_read(mut b: Bytes) ! IO.Print {
    b.push(1)
    io.println("{b.len()}")
    b.push(2)                               // no report: the body reads `b`
}

fn with_one(mut b: Bytes) -> Bytes {
    b.push(1)                               // no report: the body returns `b`
    b
}

fn main() {
    mk().add(1)                             // warning[LostWrite] at `mk()`
    let n = mk().bump()                     // no report: `bump` returns a value

    let mut xs = [mk()]
    xs.get(0).unwrap().add(1)               // warning[LostWrite] at `xs.get(0).unwrap()`
    let mut p = xs.get(0).unwrap()          // the repair in the help
    p.add(1)
    xs.set(0, p)

    let rows = [[1]]
    rows.get(0).unwrap().push(2)            // no report: a `List` is a shared cell

    put(Bytes.new())
    put_page(mk())
    drop_len(mk())
    put_any(mk())
    put_and_read(Bytes.new())
    io.println("{n} {with_one(Bytes.new()).len()} {xs.len()}")
}
```

**Panel vote: 6-0** that the place changes at once, that `self = v` is legal, on both closure rules, on a closure argument that writes the place, on the order, and on the call through the trait name. A warning for a temporary receiver: 4-1-1 (AI/ML and Minimalism voted for an error). A warning for the lost write to a `mut` parameter: 5-1 (Minimalism voted for E0612); a field path counts as a write to the parameter and a type parameter gets no report: 6-0; a call that returns a value gets no report: 5-1 (DevOps dissents). The caret at the write: 4-2 (Systems and DevOps voted for the parameter). The method is not a value: 5-1 (Systems dissents). See [decisions/mut-self-write.md](../decisions/mut-self-write.md).

#### Operations on `Self` in a Default Body

Inside a trait's default method body, `self` has the abstract type `Self`. `Self`
is treated as an implicit type parameter of the trait, bounded by the trait's
**guarantee set**: the methods the trait itself declares, plus every method of each
trait named in its supertrait clause, transitively. An operator (which desugars to
a trait method — see *Operator Desugaring*) or a plain method call on a value of
type `Self` is well-formed **only when its backing trait is in the guarantee set**.
Any other operation on `Self` is rejected at the **trait definition**, before any
implementor exists.

This is the parametricity rule of *Polymorphic Trait Implementations* applied to
`Self`: a default body may vary behavior only through bounds the trait declares.
Because every `impl` must satisfy the trait's supertraits, also under its own bounds
when it is polymorphic (*Polymorphic Trait Implementations*), a default body that
type-checks under the guarantee set is valid for every implementor — the check is
complete at the definition.

```blink
trait Eq {
    fn eq(self, other: Self) -> Bool
    fn ne(self, other: Self) -> Bool { !self.eq(other) }   // OK: eq is Eq's own method
}

trait Ranked: Ord {
    fn rank(self) -> Int
    fn before(self, other: Self) -> Bool { self < other }  // OK: `<` -> Ord.cmp, Ord is a declared supertrait
}
```

A body that uses an operator or method `Self` is not guaranteed to have is rejected
where it is written:

```
error[UnlicensedSelfOperation]: `<` on `Self` is not licensed by `Ranked`
 --> rank.bl:3:44
  |
3 |     fn before(self, other: Self) -> Bool { self < other }
  |                                            ^^^^^^^^^^^ `<` desugars to `Ord.cmp`, but `Ranked` does not require `Ord`
  |
  = note: in a default body `self` has the abstract type `Self`; an operator or method
          on `Self` is licensed only when the trait declares the backing trait as a supertrait
  = help: declare the supertrait so every implementor provides `<`:
              trait Ranked: Ord { ... }
```

**Effects in a default body.** A default body is also checked against the effect row of its method. `Self` is not a source of `_` there, so a default body may perform only the effects written in the row beside `_`, and a call of a `_` method on `self` is E0500 (§4.15.2, *Default bodies under an impl-chosen `_`*). Write a default that forwards to a `_` method as a free function with its own type parameter.

```blink
trait Res {
    fn close(self) ! _
    fn flush(self) ! _ { }                  // OK: an empty default, charged nothing
    fn shut(self) ! _ {
        self.close()                        // ERROR E0500: `_` holds no effect in a default body
    }
}
```

**Arithmetic on `Self`.** The arithmetic traits (`Add`, `Sub`, `Mul`, `Div`, `Rem`,
`Neg`) are sealed to built-in numeric types (see *Arithmetic Traits*). A trait may
still name one as a supertrait — `trait Doubler: Add` is legal — but that restricts
its implementors to the built-in numerics, the only types that satisfy `Add`. So
`self + self` in a default body is licensed only for numeric-restricted traits and
can never be satisfied by a user-defined type. The diagnostic for a sealed backing
trait does **not** suggest adding the supertrait (an unsatisfiable repair); it states
the seal and offers the real alternatives:

```
error[UnlicensedSelfOperation]: `+` on `Self` is not licensed by `Doubler`
 --> num.bl:1:41
  |
1 | trait Doubler { fn double(self) -> Self { self + self } }
  |                                           ^^^^^^^^^^^ `+` desugars to `Add.add`, but `Doubler` does not require `Add`
  |
  = note: `Add` is a sealed arithmetic trait — only built-in numeric types implement it,
          so `trait Doubler: Add` would be satisfiable by no user type
  = help: make `double` a required method and let each implementor define it:
              fn double(self) -> Self
  = help: if the operation is numeric, use a concrete numeric type instead of `Self`
```

The rule is uniform across every operator family (`Add`–`Neg`, `Eq`, `Ord`) and
every plain method call on `self`. A call to one of the trait's own methods is always
licensed — that is what lets `Eq.ne` call `self.eq()` and `Display.display` call
`self.fmt()`.

#### Arithmetic Traits

```blink
trait Add {
    fn add(self, other: Self) -> Self
}

trait Sub {
    fn sub(self, other: Self) -> Self
}

trait Mul {
    fn mul(self, other: Self) -> Self
}

trait Div {
    fn div(self, other: Self) -> Self
}

trait Rem {
    fn rem(self, other: Self) -> Self
}

trait Neg {
    fn neg(self) -> Self
}
```

Arithmetic traits are **sealed** -- the compiler restricts implementations to built-in numeric types only. User-defined types cannot implement them. This prevents operator soup where `+` means something different on every type (vote: 4-1, Systems expert dissented wanting open impls).

```
error[SealedTraitImpl]: sealed trait
 --> vector.bl:8:1
  |
8 | impl Add for Vector2 {
  | ^^^^^^^^ `Add` is sealed -- only built-in numeric types may implement it
  |
  = note: arithmetic traits (Add, Sub, Mul, Div, Rem, Neg) are compiler-restricted
  = help: define a named method instead: `fn add(self, other: Vector2) -> Vector2`
```

**`Add` is commutative.** For every type that implements `Add`, `a + b == b + a`, or both panic. For Float, `==` is the total order (*Float Total Ordering*), so every NaN is equal to every other NaN, whatever its sign or payload. Blink states no associativity law for `Add`: Int `+` is checked (overflow panics), and Float `+` rounds. A type whose `+` would not be commutative does not implement `Add`. `Str`, `Bytes` and `List` joining are such operations (§2.19 *String Concatenation*).

`Bool` is not a numeric type, so `+ - * / %` reject a `Bool` operand -- the same rule the bitwise operators follow. Blink has no truthiness, so a `Bool` never reads as 0 or 1 (§3.4 *`Bool` Is Distinct from `Int`*). Count with an explicit conditional:

```blink
let hits = (if a { 1 } else { 0 }) + (if b { 1 } else { 0 })
```

If you need vector/matrix math, use named methods: `v1.add(v2)` -- clear and grep-able.

#### Operator Desugaring

Operators desugar to trait method calls. The full mapping:

| Expression | Desugars to | Trait |
|------------|-------------|-------|
| `a + b` | `Add.add(a, b)` | `Add` |
| `a - b` | `Sub.sub(a, b)` | `Sub` |
| `a * b` | `Mul.mul(a, b)` | `Mul` |
| `a / b` | `Div.div(a, b)` | `Div` |
| `a % b` | `Rem.rem(a, b)` | `Rem` |
| `-a` | `Neg.neg(a)` | `Neg` |
| `a == b` | `a.eq(b)` | `Eq` |
| `a != b` | `a.ne(b)` | `Eq` |
| `a < b` | `a.cmp(b) == Ordering.Less` | `Ord` |
| `a > b` | `a.cmp(b) == Ordering.Greater` | `Ord` |
| `a <= b` | `a.cmp(b) != Ordering.Greater` | `Ord` |
| `a >= b` | `a.cmp(b) != Ordering.Less` | `Ord` |

Operands must be the same type. Mixed-type arithmetic (`Int + Float`) is a compile error -- use explicit conversion.

#### Float Total Ordering

`Float` implements `Eq` and `Ord` with **total ordering** semantics (vote: 5-0; re-audit kept it, 6-0):

- `NaN == NaN` is `true` (restores reflexivity)
- `NaN` sorts greater than all other values
- `-0.0 == 0.0` is `true`
- `Float` does **not** implement `Hash` — bitwise hashing cannot stay coherent with `Eq` (e.g. `-0.0 == 0.0` with distinct bit patterns), so `Float` keys are rejected as `E1400` (see Hash Contract and Seeding, §3.6)

For IEEE 754 equality, use the method `x.ieee_eq(y)`. It is the IEEE 754 equality predicate (C's `==`): `NaN` is unequal to every value, itself included, and `(-0.0).ieee_eq(0.0)` is `true`. `x == y` is `true` exactly when `x.ieee_eq(y)` is `true` or both operands are `NaN`. No `Float` equality tells `-0.0` from `0.0`. To test the sign, use `x.is_sign_negative()` (*Built-in Float Methods*).

`F32` has the same total order and the same `ieee_eq`, with the signature `fn(self, F32) -> Bool`. Each type compares at its own width: an `F32` comparison is a binary32 comparison.

```blink
let nan = 0.0 / 0.0
assert(nan == nan)              // total order
assert(!nan.ieee_eq(nan))       // IEEE: NaN is unequal to itself
assert(nan.is_nan())            // the NaN test
assert(-0.0 == 0.0)             // warning[NegativeZeroComparison]: the zeros are equal
assert((-0.0).ieee_eq(0.0))     // warning[NegativeZeroComparison]
assert((-0.0).is_sign_negative()) // the sign of zero
```

##### Differences from IEEE 754

IEEE 754, and C, Rust, Python and JavaScript with it, make every comparison with NaN false except `!=`. Blink's `==`, `!=`, `<`, `<=`, `>` and `>=` use the total order, so code that relies on the IEEE results gives different answers. The differences are:

- `NaN == NaN` is true.
- `NaN != NaN` is false.
- When `y` is not NaN, `NaN > y` and `NaN >= y` are true, and `NaN < y` and `NaN <= y` are false.
- `NaN <= NaN` and `NaN >= NaN` are true.

An upper-bound check catches NaN. A lone lower-bound check lets it through:

```blink
fn clamp(x: Float, lo: Float, hi: Float) -> Float {
    if x > hi { return hi }    // Blink: NaN -> hi. C/Rust/Python: NaN passes through
    if x < lo { return lo }
    x
}
```

`x > max` is true for NaN, so it rejects NaN; under IEEE 754 it is false, and NaN passes. `x >= min` is also true for NaN, so it accepts NaN, where IEEE code would reject it. A guard such as `!(x >= 0.0)` does not reject NaN in Blink.

- To test for NaN, use `x.is_nan()` (*Built-in Float Methods*).
- To test for a finite value, use `x.is_finite()` (*Built-in Float Methods*).
- For IEEE equality, use `x.ieee_eq(y)`.
- `x != x` is always false in Blink. The compiler gives the warning `FloatSelfComparison` (W0707) for it and for the other comparisons of a value with itself (*Float Self Comparison*).

#### Built-in Float Methods

`Float` and `F32` have these built-in methods that work on the IEEE 754 form of a value. They need no import. Each row covers both types. The math methods (`sqrt`, `min`, `max`, `is_finite`, `is_infinite` and the others) and the constants are in §3.2.6 *Float Math*.

| Method | Signature on `Float` | Signature on `F32` | Returns |
|--------|----------------------|--------------------|---------|
| `to_bits` | `fn(self) -> U64` | `fn(self) -> U32` | The IEEE 754 binary64 (binary32) bit pattern |
| `from_bits` | `fn(U64) -> Float` (static) | `fn(U32) -> F32` (static) | The value with that bit pattern |
| `is_sign_negative` | `fn(self) -> Bool` | `fn(self) -> Bool` | The sign bit |
| `is_nan` | `fn(self) -> Bool` | `fn(self) -> Bool` | `true` exactly when the value is a NaN, of any sign or payload |

A NaN is neither finite nor infinite. `0.0`, `-0.0` and every subnormal value are finite.

`from_bits` is total: every bit pattern is a value, so it returns `Float` (`F32`), not an `Option`. `to_bits` is not a conversion and has no `From` impl (§3c.3 *The `to_` rule for scalars*). The signed integer types have the same pair (§3.2.3 *Bit patterns*). A bitwise operator on a `Float` is a type error (§3.2.3 *Sized Integer Types*); its help names `to_bits()`.

**Laws.** For every `b: U64` and all `x`, `y` of type `Float` (and the same for `F32` over `U32`):

- **Round trip.** `Float.from_bits(b).to_bits() == b`. This holds for every NaN payload, signaling NaNs included.
- **Bits are finer than `==`.** If `x.to_bits() == y.to_bits()`, then `x == y`. The converse is false: `-0.0 == 0.0`, and two NaNs with a different sign or payload are `==`, but their bits differ.
- **Arithmetic.** An operation that gives a NaN does not fix the sign or payload of that NaN.
- **Sign.** `x.is_sign_negative()` is `true` exactly when the sign bit of `x` is set. That includes `-0.0` and a NaN with the sign bit set. `1.0 / x < 0.0` is `false` for every NaN, so it is not a sign test. To test for negative zero, use `x == 0.0 && x.is_sign_negative()`.
- **NaN test.** `x.is_nan() == !x.ieee_eq(x)`. `x != x` is not a NaN test, because it is always false (*Differences from IEEE 754*).
- **Infinity test.** `x.is_infinite() == (x == Float.INF || x == -Float.INF)`; for `F32`, with `F32.INF`. A NaN is not `==` to either infinity.
- **Finite test.** `x.is_finite()` is `true` exactly when the exponent field of `x.to_bits()` is not all ones.
- **Copies keep every bit.** Copy, move, storage, and passing to or from an `@ffi` function keep every bit of a `Float` or `F32`. This law does not cover what C code does with the value.

```blink
fn main() {
    let z = -0.0
    assert(z == 0.0)                         // == does not see the sign
    assert(z.is_sign_negative())
    assert(!0.0.is_sign_negative())
    assert(z.to_bits() != 0.0.to_bits())     // the bits do
    let nan = Float.from_bits(9221120237041090561) // a quiet NaN, payload 1
    assert(nan == 0.0 / 0.0)                 // every NaN is == every NaN
    assert(nan.is_nan())                     // any payload is a NaN
    assert(nan.to_bits() == 9221120237041090561) // the payload is kept
    io.println(z.to_bits().display())        // 9223372036854775808
}
```

**Constants.** `INF` and `NAN` on `Float` and `F32` are in §3.2.6 *Float Math*. Negative infinity is `-Float.INF`. The spec does not fix the sign or the payload of `NAN`. `x == Float.NAN` is `true` for every NaN in Blink (*Float Total Ordering*). The preferred test is `x.is_nan()`.

```blink
fn main() {
    let inf = Float.INF
    assert(inf.is_infinite() && (-inf).is_infinite())
    assert(!inf.is_finite())
    assert(Float.NAN.is_nan())
    assert(!Float.NAN.is_finite())           // a NaN is neither finite
    assert(!Float.NAN.is_infinite())         // nor infinite
    assert(1.5.is_finite() && (-0.0).is_finite())
    assert(0.0 / 0.0 == Float.NAN)           // every NaN is == every NaN; prefer is_nan()
}
```

#### Negative Zero Comparison

`-0.0` and `0.0` are equal in the total order (*Float Total Ordering*). So in a `Float` comparison, a `-` in front of a zero literal cannot change the result. Code that writes `x == -0.0` usually means a sign test, but the test is also `true` for `0.0`. The compiler gives the warning `NegativeZeroComparison` (W0706) when an operand of a `Float` or `F32` comparison is a *written negative zero*.

- **Written negative zero.** The check reads the operand as written. The operand is one unary `-` over a float literal with the value zero, with optional parentheses:
  ```
  N ::= "-" Z | "(" N ")"
  Z ::= FLOAT_LIT whose mantissa digits are all zero, with any exponent | "(" Z ")"
  ```
  `-0.0`, `(-0.0)`, `-(0.0)`, `-0e0` and `-0.0e5` match. `-(-0.0)` has two `-` and does not match. A `const` reference or a `let` binding that holds -0.0 does not trigger the warning, and neither do `0.0 * -1.0`, `-x` or `Float.from_bits(...)`. The check does no flow analysis, so it also fires in a branch that never runs.
- **Comparisons.** The warning fires when an argument is N and the call resolves to the `Float` or `F32` impl of one of these:
  - `Eq`: `==`, `!=`, `x.eq(y)`, `x.ne(y)`
  - `Ord`: `<`, `<=`, `>`, `>=`, `x.cmp(y)`
  - `ieee_eq`, with N as the receiver or the argument
  - the built-in `assert_eq` and `assert_ne`, when `T` is `Float` or `F32`

  Either operand can be N, also when the other operand is a literal. The check runs in typecheck on the resolved callee, not on the method name, so a method `eq` on another type that takes a `Float` argument does not fire. It fires only where the impl is concretely `Float` or `F32`: a generic body never warns because of one of its instantiations. A call that compares values inside its own body is not a comparison here, so `xs.contains(-0.0)` does not fire. `min` and `max` do not fire either: when the two values are equal, the sign of the result can depend on which one comes back.
- **Where.** It fires in test blocks and in the body of an `assert_panics` block (§2.20). The `assert_panics` rule of `DivisionByLiteralZero` does not apply here.
- **Patterns.** No pattern form can write a Float, so `-0.0` cannot be a pattern. A change that adds Float patterns must bring them under W0706 or make them an error.

```blink
fn classify(x: Float) -> Str {
    if x == -0.0 { return "negative zero" }   // warning[NegativeZeroComparison]
    if x <= -0.0 { return "not positive" }    // warning[NegativeZeroComparison]
    "positive"
}

fn negate(x: Float) -> Float { -x }

test "negate keeps the sign" {
    assert_eq(negate(0.0), -0.0)              // warning[NegativeZeroComparison]
}
```

```
warning[NegativeZeroComparison]: `-0.0` compares the same as `0.0`
 --> src/main.bl:2:13
  |
2 |     if x == -0.0 { return "negative zero" }
  |             ^^^^ this comparison is true for 0.0 and -0.0
  |
  = help: to test the sign, use `x.is_sign_negative()`
  = help: to test for negative zero, use `x == 0.0 && x.is_sign_negative()`
  = note: to test for zero, write `0.0`; it means the same and does not warn
```

- **Span and label.** The primary span is the N operand, not the whole comparison. The label for `==`, `ieee_eq` and `assert_eq` is "this comparison is true for 0.0 and -0.0". For `!=` and `assert_ne` it is "this comparison is false for 0.0 and -0.0". For `<`, `<=`, `>`, `>=` and `cmp` it is "this comparison gives the same result for 0.0 and -0.0".
- **Help.** The `help:` lines name `is_sign_negative()`. For `!=` and `assert_ne`, the negative-zero help is `x != 0.0 || !x.is_sign_negative()`. The help writes the other operand's text in place of `x` when that operand is a *simple path*: a name, or a field access on a simple path (`x`, `p.y`), with no call and no index. For any other operand, the help says to bind it first (`let v = negate(0.0)`, then `v == 0.0 && v.is_sign_negative()`). The help never repeats a call.
- **No machine-applicable fix.** The compiler cannot tell whether the code means the sign, negative zero, or zero, so `blink fix` changes nothing. An editor can offer the rewrites as code actions that a person selects.
- **`blink explain W0706`** shows `x == -0.0`, `x.ieee_eq(-0.0)`, `x.is_sign_negative()` and `x.to_bits() == (-0.0).to_bits()` side by side for `x = 0.0` and `x = -0.0`. It says that a `const` or `let` that holds -0.0 is not checked, and that moving `-0.0` into one does not make a sign test correct. It names `xs.contains(-0.0)` as a form the check does not see.

Suppress the warning on a function with `@allow(NegativeZeroComparison)`, or set its level with `W0706 = "off"` or `W0706 = "error"` under `[lints]` (§4.16.8). A function-level `@allow` overrides `[lints]`. A module-scope `let` or `const` has no enclosing function, so only `[lints]` controls W0706 there.

#### Float Self Comparison

In the total order (*Float Total Ordering*), a `Float` compared with itself always gives the same result: `x == x`, `x <= x` and `x >= x` are always true, and `x != x`, `x < x` and `x > x` are always false. Code ported from C, Rust or Python often writes `x != x` as a NaN test, and in Blink that test never passes. The compiler gives the warning `FloatSelfComparison` (W0707) when the two operands of a `Float` or `F32` comparison are the same place, written the same way.

- **Operators.** `==`, `!=`, `<`, `<=`, `>` and `>=`, when the operator resolves to the `Float` or `F32` impl of `Eq` or `Ord`. As for W0706, the check runs in typecheck on the resolved operator, only where the impl is concretely `Float` or `F32`.
- **Operands.** Both operands are the same local, parameter, or field path on one of those (`x`, `p.y`, `a.b.c`), written with the same tokens. An operand with a call or an index does not match: `f() != f()` and `xs.get(i) != xs.get(i)` do not fire. The check does no flow analysis: `let y = x` then `y != x` does not fire, and it fires in a branch that never runs.
- **Where.** It fires in test blocks and in the body of an `assert_panics` block (§2.20).

```blink
fn check(x: Float) -> Result[Float, Str] {
    if x != x { return Err("nan") }       // warning[FloatSelfComparison]
    if !(x >= 0.0) { return Err("negative") } // no warning, and NaN gets through
    Ok(x)
}
```

```
warning[FloatSelfComparison]: `x != x` is always false for a Float
 --> src/main.bl:2:8
  |
2 |     if x != x { return Err("nan") }
  |        ^^^^^^ NaN == NaN in Blink, so this is false for every value
  |
  = help: to test for NaN, use `x.is_nan()`
```

- **Span and label.** The primary span is the whole comparison. The message and label depend on the operator:

  | Operator | Message | Label | Help |
  |----------|---------|-------|------|
  | `!=` | `` `x != x` is always false for a Float `` | NaN == NaN in Blink, so this is false for every value | to test for NaN, use `x.is_nan()` |
  | `==`, `<=`, `>=` | `` `x == x` is always true for a Float `` (with the operator as written) | NaN == NaN in Blink, so this is true for every value | to test that the value is not NaN, use `!x.is_nan()` |
  | `<`, `>` | `` `x < x` is always false `` (with the operator as written) | this is false for every value | the comparison is always false; remove it or compare with a different value |

  The `<` and `>` rows give no NaN reason, because those comparisons are also always false under IEEE 754. The help writes the operand's text in place of `x`.
- **Suggested fix only.** For `!=`, the replacement is `x.is_nan()`. For `==`, `<=` and `>=`, it is `!x.is_nan()`. `<` and `>` have no replacement. The `help:` line and the JSON diagnostic (§8.6) carry the exact replacement text, and an editor can offer it as a code action that a person selects. The `applicability` of the fix is `suggestion`: it turns a branch that never runs into one that can run, so `blink fix` never applies it.
- **`blink explain W0707`** gives the results of the six comparisons for a NaN, in Blink and under IEEE 754 (*Differences from IEEE 754*). It names `!(x >= 0.0)` as a NaN guard that the check does not see and that lets NaN through in Blink.
- **Index operands.** Blink has no index operator today. A change that adds one must decide whether an indexed operand such as `xs[i]` matches.

Suppress the warning on a function with `@allow(FloatSelfComparison)`, or set its level with `W0707 = "off"` or `W0707 = "error"` under `[lints]` (§4.16.8). A function-level `@allow` overrides `[lints]`. A module-scope `let` or `const` has no enclosing function, so only `[lints]` controls W0707 there.

#### Built-in Type Trait Implementations

| Type | Add | Sub | Mul | Div | Rem | Neg | Eq | Ord | Hash | Display | Clone | Debug |
|------|-----|-----|-----|-----|-----|-----|----|----|------|---------|-------|-------|
| Int | Y | Y | Y | Y | Y | Y | Y | Y | Y | Y | Y | Y |
| I8/I16/I32 | Y | Y | Y | Y | Y | Y | Y | Y | Y | Y | Y | Y |
| U8/U16/U32/U64 | Y | Y | Y | Y | Y | -- | Y | Y | Y | Y | Y | Y |
| Float | Y | Y | Y | Y | Y | Y | Y* | Y* | -- | Y | Y | Y |
| F32 | Y | Y | Y | Y | Y | Y | Y* | Y* | -- | -- | Y | Y |
| Bool | -- | -- | -- | -- | -- | -- | Y | -- | Y | Y | Y | Y |
| Str | -- | -- | -- | -- | -- | -- | Y | Y | Y | Y | Y | Y |
| Char | -- | -- | -- | -- | -- | -- | Y | Y | Y | Y | Y | Y |
| Bytes | -- | -- | -- | -- | -- | -- | Y | -- | -- | -- | Y | Y |
| Never | -- | -- | -- | -- | -- | -- | Y | Y | Y | Y | Y | Y |

Y* = total ordering semantics. Unsigned types don't impl `Neg`. `Float` and `F32` don't impl `Hash`. `F32` has no built-in `Display` (§3.6 *Float Text Form*, rule **F32**). `Bytes` equality is byte-wise; `Bytes` has no `Ord`. `Never` has no values, so no method of its impls can run (§3.2).

`Option`, `Result`, `List`, `Set`, `Map` and tuples implement `Eq` when their parts do — see *Container Equality* below. `Range[T]` is always `Eq`; the same section gives its rule. They implement `Clone` when their parts do, and `Range[T]` is `Clone` when `T` is. Every other built-in type is `Clone`; *Which types are `Clone`* (§3.6.1) lists each one with its condition.

**`Option` and `Result` instances.** `Option[T]` and `Result[T, E]` have the instances that `@derive` gives a user sum type with the same variants, for `Eq`, `Ord`, `Clone` and `Debug`. The bounds are the ones that *Generic Type Bound Inference* (§3.6.1) infers: `Option[T]` has the instance when `T` does, and `Result[T, E]` has it when `T` and `E` both do. *Container Equality*, *Ord for `Option` and `Result`* (below), *Clone Semantics* (§3.6.1) and *Debug vs Display* (§3.6.1) state each instance. `Hash` is not one of them: no container has a `Hash` impl (*Hash Contract and Seeding*). This rule does not cover JSON. The JSON instances of `Option` and `Result` are in *Option and Result in JSON* (§3.6.2).

#### Container Equality

The built-in containers implement `Eq` **conditionally**: a container is `Eq` when its parts are `Eq` (vote: 6-0; see [Container Equality rationale](../decisions/container-equality.md)). The compiler provides these impls. The orphan rule (*Trait Coherence*) stops user code from writing them.

| Type | `Eq` when | `a == b` is `true` when |
|------|-----------|-------------------------|
| `Option[T]` | `T: Eq` | both are `None`, or both are `Some` and the payloads are `==` |
| `Result[T, E]` | `T: Eq` and `E: Eq` | both are `Ok` with `==` payloads, or both are `Err` with `==` payloads |
| `List[T]` | `T: Eq` | the lengths are equal and the elements at each index are `==` |
| `Set[T]` | always (`Set` requires `T: Hash`, and `Hash: Eq`) | the sizes are equal and each element of `a` is a member of `b` |
| `Map[K, V]` | `V: Eq` (`K: Hash` gives `K: Eq`) | the key sets are equal and, for each key, the values are `==` |
| `Bytes` | always | the lengths are equal and the bytes are equal |
| `Range[T]` | always (`Range` requires `T: Ord`, and `Ord: Eq`) | the starts are `==`, the ends are `==`, and both are `..` or both are `..=` |
| tuple | every element is `Eq` | element-wise `==` (§3.8 *Auto-Derived Trait Implementations*) |

`Option` and `Result` are `Eq` as `@derive(Eq)` makes a user sum type with the same variants: the variants must match, and then the payloads must be `==`.

The check recurses through the type. `Option[List[Int]]` is `Eq` because `List[Int]` is `Eq`, because `Int` is `Eq`. `List[Widget]` is `Eq` only when `Widget` has an `Eq` impl or `@derive(Eq)`.

```blink
@derive(Eq)
type Point { x: Int, y: Int }

type Widget { id: Int }

fn main() {
    let a = [1, 2, 3]
    let b = [1, 2, 3]
    let same = a == b
    io.println("{same}")                            // true: same elements, same order

    let p: Option[List[Point]] = Some([Point { x: 1, y: 2 }])
    let q: Option[List[Point]] = Some([Point { x: 1, y: 2 }])
    let pq = p == q
    io.println("{pq}")                              // true

    let mut s1: Set[Int] = Set.new()
    s1.insert(1)
    s1.insert(2)
    let mut s2: Set[Int] = Set.new()
    s2.insert(2)
    s2.insert(1)
    let ss = s1 == s2
    io.println("{ss}")                              // true: insertion order is not part of the value

    let ws = [Widget { id: 1 }]
    // ws == ws                                     // error: `Widget` does not implement `Eq`
}
```

**Values, never identity.** `==` never compares identity. Two lists with equal elements are `==` when they are different cells, and wrapping a value in `Option` or `Result` does not change what `==` compares. `Set` and `Map` compare by membership: iteration order is not part of the value (*Hash Contract and Seeding*).

**Generic code.** `==` on a container of a type parameter needs the bound that the table gives. `fn same[T](a: Option[T], b: Option[T]) -> Bool { a == b }` is `error[TraitBoundNotSatisfied]` (E0306) at `==`, with the help `[T: Eq]` (§3.6 *Trait Bounds*). Write `fn same[T: Eq](a: Option[T], b: Option[T]) -> Bool { a == b }`.

**Range equality.** `==` on two ranges compares the start, the end and the kind (`..` or `..=`). It compares nothing else: it does not walk the elements and it does not test for an empty range. It costs the same for every length of range, and its rule is the same for every `T`, `Float` included. Each bound is compared with the `==` of `T`.

```blink
fn main() {
    let r = 0..3
    let a = r == 0..3                 // true: same start, same end, same kind
    let b = (0..3) == (0..=2)         // false: different kind
    let c = (5..3) == (0..0)          // false: both are empty, but the bounds differ
    let d = (5..5) == (5..5)          // true
    let e = (5..=5) == (5..6)         // false: both hold only 5, but the kind differs
    let f = 0.0..1.0
    let g = f == 0.0..=1.0            // false: different kind, as for every `T`
}
```

**`==` on ranges is not equality of elements.** A reader from Python or Kotlin may expect `(0..3) == (0..=2)` to be `true`, because both ranges hold 0, 1 and 2. In Blink it is `false`: `==` compares the kind. To compare the elements, collect both sides into lists and compare the lists:

```blink
fn main() {
    let a: List[Int] = (0..3).into_iter().collect()
    let b: List[Int] = (0..=2).into_iter().collect()
    let same_elements = a == b        // true: [0, 1, 2] == [0, 1, 2]
    let same_range = (0..3) == (0..=2)    // false
}
```

The reason is *Debug agrees with Eq* (§3.6.1): two ranges that are `==` print the same text, and `debug()` prints the range as it was written (*Debug vs Display*, §3.6.1). A `==` that equates `5..3` and `0..0` would force `debug()` to hide what the author wrote. Element equality is not part of `==`. If the language needs it, it comes as a separate method. A later change of `==` to compare elements would change the result of programs that run today, so it is a breaking change.

**Traits of `Range[T]`.** Every `Range[T]` is `Eq`. `Range[T: Ord]` and `Ord: Eq`, so generic code needs no bound beyond `Ord`. The other traits are:

| Trait | `Range[T]` has it | Else |
|-------|-------------------|------|
| `Eq` | always | |
| `Debug` | when `T: Debug`; prints the source form (`0..3`, `1..=4`) | |
| `Clone` | when `T: Clone` | |
| `Hash` | never | a range as a `Map` key or a `Set` element is `E1400 MapKeyNotHashable` |
| `Ord` | never | `r < 1..3` is an error: `Range[Int]` does not implement `Ord` |
| `Display` | never | `"{r}"` is `E0523 MissingDisplayImpl` |

```blink
@derive(Eq, Clone, Debug)
type Window { span: Range[Int] }

fn same[T: Ord](a: Range[T], b: Range[T]) -> Bool {
    a == b                            // compiles: T: Ord gives T: Eq
}

fn main() {
    let r = 0..3
    io.println(r.debug())             // 0..3
    io.println((1..=4).debug())       // 1..=4
    assert_eq(r, 0..=2)               // panics: the message shows 0..3 and 0..=2
    let m: Map[Range[Int], Str] = Map.new()   // error[MapKeyNotHashable] (E1400)
    let lt = r < 1..3                 // error[TypeError]: `Range[Int]` does not implement `Ord`
    io.println("{r}")                 // error[MissingDisplayImpl] (E0523)
}
```

(Vote: 6-0; see [Range Equality rationale](../decisions/range-equality.md).)

**Enums.** A **fieldless enum** (§3.4 *Tag Operations*: no variant has a payload, as the declaration is written) is `Eq` with no derive and no impl. Two of its values are `==` when they are the same variant. An enum with at least one payload is `Eq` only through `@derive(Eq)` or a written `impl Eq`, the same as a struct (vote: 6-0; see [Enum Equality rationale](../decisions/enum-equality.md)). The payload types alone never make an enum `Eq`. So `Option[Color]` is `Eq` for a fieldless `Color`, and `Option[Shape]` is not `Eq` until `Shape` has `@derive(Eq)` or an `impl Eq`.

```blink
type Color { Red  Green  Blue }

@derive(Eq)
type Shape { Circle(r: Int)  Sq(s: Int) }

fn main() {
    let c = Color.Red == Color.Green            // OK: fieldless, compares the variant
    let s = Shape.Circle(1) == Shape.Circle(1)              // OK: derived
    let o = Some(Color.Red) == Some(Color.Red)  // OK: `Option[Color]` is `Eq`
    io.println("{c} {s} {o}")                   // false true true
}
```

A derive on a data enum checks each payload by the rule above, and fails at the declaration when a payload type is not `Eq`:

```blink
type Widget { id: Int }

@derive(Eq)
type Bag { Items(xs: List[Widget])  Empty }     // error[NonDerivableTrait] (E1401): `Widget` does not implement `Eq`
```

- **No `impl Eq` on a fieldless enum.** A written `impl Eq for E`, where `E` is a fieldless enum, is a compile error. `E` already compares by variant. A second `Eq` could make two values `==` that are different variants. Then `==` would disagree with the tag comparison with `Int`, and a derived `Hash` would break the `Hash`/`Eq` coherence law (*Hash Contract and Seeding*). To compare in a different way, write a named method.
- **A redundant derive is legal.** `@derive(Eq)` on a fieldless enum is allowed, with no error and no warning. The compiler checks it as it checks any `@derive`.
- **The first payload.** When a fieldless enum gets its first payload variant, `==` on it is an error until the declaration has `@derive(Eq)` or an `impl Eq`.
- **Recursive types.** `@derive(Eq)` and `impl Eq` on a recursive type resolve coinductively: while the compiler checks the payloads, it assumes that the type is `Eq`. This applies to a type that contains itself (`type Tree { Leaf  Node(kids: List[Tree]) }`), to two or more types that contain each other, also across modules, and to a generic type such as `Tree[T]`, where the derive adds the bound `T: Eq` (§3.6.1 *Generic Type Bound Inference*).

**Enum Ord.** A fieldless enum is also `Ord` with no derive and no impl. Its order is declaration order: a variant declared earlier is less than a variant declared later (vote: 6-0; see [Enum Ord rationale](../decisions/enum-ord.md)). This is the real `Ord` instance, so `.cmp()` works, a `T: Ord` bound accepts the enum, a tuple that holds it is `Ord`, and `@derive(Ord)` accepts a field of its type. An enum with at least one payload is `Ord` only through `@derive(Ord)` or a written `impl Ord`, the same as a struct. The payload types alone never make an enum `Ord`. `<`, `<=`, `>`, `>=` or `.cmp()` on an enum that is not `Ord` is a compile error that names the missing `Ord`.

```blink
type Priority { Low  Medium  High }

@derive(Ord)
type Task { p: Priority  id: Int }                     // OK: `Priority` is `Ord`

type Shape { Circle(r: Int)  Sq(s: Int) }

fn biggest[T: Ord](a: T, b: T) -> T {
    if a > b { a } else { b }
}

fn main() {
    let top = biggest(Priority.Low, Priority.High)     // Priority.High
    let o = Priority.Medium.cmp(Priority.Low)          // Ordering.Greater
    let t = (Priority.Low, 9) < (Priority.High, 0)     // true
    let bad = Shape.Circle(1) < Shape.Circle(2)                    // error: `Shape` does not implement `Ord`
                                                       //   help: add `@derive(Ord)` to `Shape`
}
```

- **Two traits, from the declaration.** The declaration of a fieldless enum gives it `Eq` and `Ord`, as an implicit derive, while the enum is fieldless as written. It gives no other trait: `Hash`, `Display`, `Debug` and `Serialize` each still need a `@derive` or an `impl`, and `Clone` needs a `@derive`. So `Set[Priority]` needs `@derive(Hash)` on `Priority`. An explicit `@derive(Eq)` or `@derive(Ord)` names the same instance. It is legal, with no error and no warning.
- **No `impl Ord` on a fieldless enum.** A written `impl Ord for E`, where `E` is a fieldless enum, is a compile error, as a written `impl Eq` is. A second order would make `<` on `E` disagree with the comparison with `Int` and with `to_int()`. One diagnostic code covers a written `impl Eq` and a written `impl Ord` on a fieldless enum. The message names the trait that the user wrote and gives the reason. A second label points at the `type` line, where the built-in instance comes from. The help gives the fix in one line: for a different `Eq`, a named method; for a different order, a named key method used with `sort_by` (*The `ListOps` Trait*, §3.2.2). The `blink explain` page for the code also gives the second fix: when a `T: Ord` bound must hold with a different order, wrap the enum in a struct that has its own `impl Ord`.
- **The order agrees with the tag.** For a fieldless enum `E` and any `a: E`, `b: E`: `a < b` exactly when `a.to_int() < b.to_int()`, and the same holds for `<=`, `>`, `>=` and for `a.cmp(b)` against `a.to_int().cmp(b.to_int())`. The compiler gives this guarantee, and no user code can break it, because no second order on `E` can be written. It does not apply to an enum with a payload, which has no `to_int()`.
- **Str-backed enums.** A Str-backed enum (§3.4 *Str-Backed Enums*) is fieldless, so its order is declaration order, not the order of its backing strings. To compare by the strings, compare `a.to_str()` and `b.to_str()`.
- **Generic fieldless enums.** `type Tag[T] { A  B }` is fieldless as written, so it is `Eq` and `Ord` with no bound on `T`.
- **The first payload.** When a fieldless enum gets its first payload variant, it loses the implicit `Eq` and `Ord` together. `==`, `<` and `.cmp()` on it are errors until the declaration has the derives or impls.

##### Ord for `Option` and `Result`

`Option[T]` is `Ord` when `T: Ord`. `Result[T, E]` is `Ord` when `T: Ord` and `E: Ord`. The order is the one that `@derive(Ord)` gives a user sum type with the same variants: compare the variant first, then the payload (*Sum Type Codegen (Enums)*, §3.6.1). In words:

- `None` is less than every `Some(_)`. Two `Some` values compare by their payloads.
- Every `Ok(_)` is less than every `Err(_)`. Two `Ok` values compare by their `T` payloads, and two `Err` values compare by their `E` payloads.

The declarations of `Result` and `Option` (§7.2, §7.3) list the variants in this order, so the declaration-order rule for fieldless enums (*Enum Ord* above) and the words above give the same result. `Result[T, E]` needs `E: Ord` also when a program compares only `Ok` values: the bound is on the types, not on the values. The order agrees with the `Eq` of *Container Equality*, so the *Ord laws* below hold.

A tuple, or a type with `@derive(Ord)`, that holds an `Option` or a `Result` is `Ord` when its other parts are. `List[T].sort()` accepts a `T` of `Int?` or `Result[Int, Str]`.

```blink
@derive(Ord)
type Row { id: Int, score: Int? }                  // OK: `Int?` is `Ord`

fn main() {
    let xs = [Some(3), None, Some(1)].sort()       // [None, Some(1), Some(3)]
    let a = None < Some(0)                         // true
    let b = Ok(9) < Err("x")                       // true
    let c = Err("a") < Err("b")                    // true: same variant, compare payloads
    let d = (Some(1), 0) < (Some(1), 5)            // true: a tuple of `Ord` parts is `Ord`
}
```

**Ord.** `Set` and `Map` never implement `Ord`: no order over them is canonical and agrees with membership equality. `Option` and `Result` are `Ord` as stated above, and are not part of this exclusion.

**Eq laws.** An `Eq` impl must be reflexive (`a == a`), symmetric (`a == b` implies `b == a`) and transitive (`a == b` and `b == c` imply `a == c`). The compiler and the container impls may rely on these laws, as `Map` and `Set` rely on the Hash coherence law. Every built-in `Eq` obeys the laws; `Float` obeys them because `NaN == NaN` (*Float Total Ordering*). If a user impl breaks a law, `==` on a container that holds that type returns an unspecified `Bool`. It stays memory-safe.

**Ord laws.** An `Ord` impl must be a total order that agrees with `Eq`:

- `a.cmp(b) == Ordering.Equal` exactly when `a == b`.
- `a.cmp(b) == Ordering.Less` exactly when `b.cmp(a) == Ordering.Greater`.
- If `a.cmp(b) == Ordering.Less` and `b.cmp(c) == Ordering.Less`, then `a.cmp(c) == Ordering.Less`.

A `sort_by` comparator need only be a **total preorder**. It obeys the second and third laws, and `cmp(a, a)` is `Ordering.Equal`, but it may return `Ordering.Equal` for two values that are not `==`. A comparator on one field, such as `fn(a, b) { a.age.cmp(b.age) }`, does this, and stability (*The `ListOps` Trait*, §3.2.2) keeps such elements in their input order. Every built-in `Ord` obeys the laws; `Float` obeys them because `NaN` sorts last (*Float Total Ordering*). If a user `Ord` impl or a comparator breaks a law, `sort` and `sort_by` still terminate. They return a permutation of the input, in which each element occurs exactly once, in an unspecified order. They stay memory-safe and do not panic.

**Cyclic data.** `List`, `Map` and `Set` are shared cells, so a value can contain itself (for example, through a struct field that holds the list that holds the struct). `==` on cyclic data may not terminate. The compiler adds no cycle guard.

**Diagnostic for a failed `Eq` check.** When `==`, `!=`, an `Eq` bound (for example `assert_eq`, E0306) or `@derive(Eq)` (E1401) fails on a type that has no `Eq`, the error names the **innermost** type argument that has no `Eq`, and the chain from the operand type to it. It offers **at least** these machine-applicable fixes (§8.6):

- `@derive(Eq)` on that type, when it is a user-declared `struct` or `enum`. For an enum with a payload, the error also notes that only fieldless enums are `Eq` with no `@derive(Eq)`, and the fix edits the enum's declaration.
- `x.is_none()` in place of `x == None` (and `x.is_some()` in place of `x != None`), when one operand is a bare `None` literal. `is_none()` and `is_some()` need no `Eq`.

The exact wording is not normative, and tools may offer more fixes.

```
error[TypeError]: `Option[List[Widget]]` does not implement `Eq`
 --> app.bl:9:8
  |
9 |     if found == None {
  |        ^^^^^^^^^^^^^ `==` needs `Eq`
  |
  = note: `Option[List[Widget]]` is `Eq` only if `List[Widget]` is `Eq`,
          and `List[Widget]` is `Eq` only if `Widget` is `Eq`
  = help: add `@derive(Eq)` to `type Widget`
  = help: to test for `None`, write `found.is_none()`
```

#### Integer Division

`Int / Int` performs integer division (truncates toward zero). `Float / Float` performs IEEE 754 division. On every integer type, `a / b` and `a % b` panic when `b` is 0. The panic message contains `division by zero`. The rest of the message and the source location are not specified.

On every integer type, for a non-zero `b` (a zero `b` panics, as above), `a % b` is `a - b * q`, where `q` is the exact quotient of `a` and `b` truncated toward zero, and the arithmetic is on the mathematical integers. The remainder has the sign of `a`, or is 0, and its magnitude is less than the magnitude of `b`. So the remainder is always in the type's range, and `%` never overflows (§3.2, *Overflow behavior*). Where `a / b` does not panic, `a == (a / b) * b + a % b`.

For a signed type, `MIN / -1` panics, because the quotient `-MIN` is out of range. `MIN % -1` is 0.

```blink
let a: I32 = -2147483648
let b: I32 = -1
let r = a % b       // 0
let q = a / b       // RUNTIME PANIC: I32 overflow in division (-2147483648 / -1)
let s = -7 % 3      // -1: the sign of the dividend (Python gives 2)
let t = 7 % -3      // 1
let z = 0
let m = 7 % z       // RUNTIME PANIC: Int division by zero
```

`%` is not the floored modulo of Python. Code that needs a result in `0..n` for a negative `a` must adjust the remainder itself.

**A literal zero divisor.** Outside a const context (§2.21), a divisor that is known to be 0 is not a compile error: the expression compiles and panics at run time. In a const context it is `ConstEvalPanic` (§2.21, *Const Evaluation Must Succeed*).

When the divisor of an integer `/` or `%` is an integer literal with the value 0, the compiler gives the warning `DivisionByLiteralZero` (W0704). The literal can have parentheses around it and a unary `-` before it. The check reads only the divisor as written:

- A `const` reference or a `let` binding with the value 0 does not trigger it.
- It does no flow analysis, so it also fires in a branch that never runs.
- It does not fire inside the body of an `assert_panics` block (§2.20). This rule belongs to this warning and to `LiteralArithmeticOverflow` (W0708) only; other warnings fire in an `assert_panics` body as they do elsewhere.

```blink
let a = 10 / 0          // warning[DivisionByLiteralZero]; RUNTIME PANIC: Int division by zero
let b = 10 % (-0)       // warning[DivisionByLiteralZero]

const PER_PAGE = 0

fn pages(total: Int) -> Int {
    if PER_PAGE == 0 { return 0 }
    total / PER_PAGE    // no warning: the divisor is a const reference
}
```

Suppress the warning on a function with `@allow(DivisionByLiteralZero)`, or set its level with `W0704` under `[lints]` (§4.16.8).

**Literal arithmetic overflow.** Outside a const context (§2.21), an integer operation that always overflows is not a compile error, when its operands are only literals. The expression compiles and panics at run time, as every overflow does (§3.2, *Overflow behavior*). In a const context it is `ConstEvalPanic` (§2.21, *Const Evaluation Must Succeed*). The compiler gives the warning `LiteralArithmeticOverflow` (W0708) for the largest tree of integer literals, defined by `K`. A negative literal `N` (§3.2, *Integer literal range*) is matched first:

```
K ::= N | L | "(" K ")" | "-" K | K op K        op in { + - * / % & | ^ << >> }
```

This grammar is wider than the negative-literal rule in §3.2. There, `-(-5)` is a call to `Neg` and is not a negative literal. Here, a unary `-` over a tree is a node of the tree, so `-(-128)` at `I8` warns because `-MIN` is out of range. `-128` is a negative literal, a leaf, and E0318 governs it.

`K` is the one definition of a literal tree for this section and for §3.2 *Operator operands*. §3.2 also lets a float literal stand in `K` where an integer literal stands. A tree at `Float` or `F32` never gives this warning. The operators `& | ^` never give this warning. A shift `<<` or `>>` gives it by the shift rule in §3.2 *Bitwise operations*, which this section does not restate.

The warning reads the tree as written. It checks each operation at the type that the checker gives it. A literal tree in operand position takes its type by §3.2 *Operator operands*.

- A `const` reference or a `let` binding stops the tree, whatever its value.
- It does no flow analysis, so it also fires in a branch that never runs.
- It does not fire inside the body of an `assert_panics` block (§2.20). This rule belongs to this warning and to `DivisionByLiteralZero` only.
- It does not fire in a const context (§2.21). `ConstEvalPanic` reports the fault there.
- It gives one warning for each tree, at the first operation that fails, in evaluation order: the left operand, then the right operand, then the operator.
- A literal 0 divisor is `DivisionByLiteralZero` (W0704) only. `LiteralArithmeticOverflow` never reports it, and W0704 still fires when W0708 fires on the same tree.

```blink
let bad: I8 = 127 + 1           // warning[LiteralArithmeticOverflow]; RUNTIME PANIC: I8 overflow in addition
let c: U8 = 200 * 2             // warning[LiteralArithmeticOverflow]; RUNTIME PANIC: U8 overflow in multiplication
let n: I8 = -128                // ok: a negative literal, in range
let m: I8 = -(-128)             // warning[LiteralArithmeticOverflow]; RUNTIME PANIC: I8 overflow in negation
let d: I8 = (127 + 1) / 0       // warning[LiteralArithmeticOverflow] at 127 + 1; warning[DivisionByLiteralZero] at 0
let b: U8 = 300                 // error[IntLiteralOutOfRange] (E0318): the literal does not fit
let k: U8 = 255 & (15 | 240)    // ok: `& | ^` never give the warning
let s: U8 = 1 << 3              // ok: a shift by 3 does not panic

fn tree_in_operand(x: I8) -> I8 {
    x + (127 + 1)               // warning[LiteralArithmeticOverflow]; RUNTIME PANIC: I8 overflow in addition
}

const LIMIT: I8 = 127

fn next() -> I8 {
    LIMIT + 1                   // no warning: a const reference stops the tree
}

test "overflow panics" {
    assert_panics {
        let _: I8 = 127 + 1     // no warning inside assert_panics
    }
}
```

Suppress the warning on a function with `@allow(LiteralArithmeticOverflow)`, or set its level with `W0708` under `[lints]` (§4.16.8). To make it a build error, write `W0708 = "error"`.

Traits can have default method implementations (`ne` above). Traits can require other traits (`Hash: Eq` means implementing `Hash` requires implementing `Eq`).

#### Trait Implementation

```blink
impl Display for Color {
    fn display(self) -> Str {
        match self {
            Red => "Red"
            Green => "Green"
            Blue => "Blue"
            Custom(r, g, b) => "rgb({r}, {g}, {b})"
        }
    }
}

impl Eq for Color {
    fn eq(self, other: Color) -> Bool {
        match (self, other) {
            (Red, Red) => true
            (Green, Green) => true
            (Blue, Blue) => true
            (Custom(r1, g1, b1), Custom(r2, g2, b2)) =>
                r1 == r2 && g1 == g2 && b1 == b2
            _ => false
        }
    }
}
```

#### Keyword Parameters in Impls

The trait method's declaration governs every call to the method. A call on a concrete receiver (`b.k(1)`), a call through a bound (`t.k(1)` with `T: Kw`) and a qualified call (`Kw.k(b, 1)`) all read the trait method's `*` marker, keyword names and defaults. One method has one call surface. Function types stay free of labels (§2.13): the rules below are a check on the impl's declaration, not on types.

An impl method repeats the marker position and the keyword names of the trait method:

- The impl has the same number of positional parameters before `*` as the trait. Positional parameter names are free, and only their types are checked.
- The keyword parameters after `*` have the same names in the same order as in the trait. The order is part of the rule because the function type has full arity: a different order gives a different function type.
- The impl writes no default on a keyword parameter. It inherits the trait's default on every call path, as it inherits the trait's `@requires` (E0912), even when its default has the same value as the trait's. A default that only the impl writes is the same error. To change a default, change the trait, or pass the argument at the call.

```blink
trait Kw {
    fn k(self, a: Int, *, d: Int = 1) -> Int
}

type Box { v: Int }
type Crate { v: Int }
type Jar { v: Int }
type Tin { v: Int }

impl Kw for Box {
    fn k(self, n: Int, *, d: Int) -> Int { n * d }   // OK: `n` may differ, `d` inherits `= 1`
}

impl Kw for Crate {
    fn k(self, a: Int, *, d: Int = 5) -> Int { a * d }   // E0915 -- `d` inherits `= 1` from `Kw.k`
}

impl Kw for Jar {
    fn k(self, *, a: Int, d: Int) -> Int { a * d }   // E0914 -- the trait puts `*` after `a`
}

impl Kw for Tin {
    fn k(self, a: Int, *, e: Int) -> Int { a * e }   // E0914 -- the trait names the keyword `d`
}

fn g[T: Kw](t: T) -> Int { t.k(1) }

fn main() {
    let b = Box { v: 0 }
    io.println("{b.k(1)} {g(b)} {Kw.k(b, 1)}")   // 1 1 1: the trait's default fills `d` on every path
}
```

`E0914 TraitContractKeywordMismatch` reports a marker that is missing, added or in another place, a keyword name that differs, and a keyword order that differs. Its `note:` points at the trait declaration and names the first part that differs. Its `help:` prints the expected impl header: the trait's parameter list, with no defaults. `E0915 TraitImplWritesDefault` reports a default written on a keyword parameter of a trait method. Its `note:` says that the impl inherits the trait's default, and names the value. Its `help:` says to delete the default, or to change the default in the trait. Each code owns a different part of the header, so one fault never gives two errors. When one impl method breaks both rules, E0914 comes first. The header that it prints has no defaults, so that one edit clears both errors (§3.1 rule 3).

A fix for a marker that is missing, added or moved is machine-applicable. So is a fix for keyword order. A fix for a renamed keyword is machine-applicable only when each impl name matches one trait name by position and the new name is free in the body. That fix renames the uses in the body too. Otherwise a rename gets a `help:` only. A fix for E0915 that deletes a default is machine-applicable when the default has the same value as the trait's. A default with another value, or a default that only the impl writes, gets a `help:` only, because the deletion changes the value that a call passes (§3.1 rule 1).

Hover and `blink query` on an impl method show the defaults that it inherits from the trait.

#### Method Type Parameters

A method may declare type parameters of its own, in brackets after its name, as a generic function does (§3.4 *Explicit Type Application*). A trait method, an impl method and a trait default method may each do so. A method is a declaration, so *no erasure* (§3.4) applies to it: every binder that it declares is part of its instantiation.

```blink
trait Comb {
    fn combine[U](self, a: U, b: U) -> U
}

type C { n: Int }

impl Comb for C {
    fn combine[U](self, a: U, b: U) -> U { a }
}

fn use_it[T: Comb](t: T) -> Str { t.combine("x", "y") }

fn main() {
    let c = C { n: 1 }
    io.println("{c.combine(2, 3)}")             // 2: the arguments fix U = Int
    io.println("{c.combine[Int](4, 5)}")        // 4
    io.println("{Comb.combine[Int](c, 4, 5)}")  // 4
    io.println(use_it(c))                       // x
}
```

**One instance for each pair of lists.** The instantiation of a method is keyed by the binders of its impl, then the binders of the method. The receiver fixes the impl binders, through impl selection. The arguments, the expected type or a written list fix the method binders. A trait default method is keyed in the same way, for each impl that inherits it: each impl has its own instances of the default. The compiler checks the default body once, with `Self` and the method binders abstract (*Parametricity*, §3.6 *Polymorphic Trait Implementations*).

```blink
trait Wrap {
    fn wrap[U](self, u: U) -> (Int, U)
}

impl[T] Wrap for List[T] {
    fn wrap[U](self, u: U) -> (Int, U) { (self.len(), u) }
}

trait Tagged {
    fn sh[U](self, u: U) -> Int { 7 }
}

type A { n: Int }

impl Tagged for A {}
impl[T] Tagged for List[T] {}

fn main() {
    let (a, b) = [1, 2].wrap("s")    // instance T = Int, U = Str
    let (c, d) = ["x"].wrap(1)       // instance T = Str, U = Int: a second instance
    let (e, f) = [9].wrap("t")       // the instance of the first call
    io.println("{a} {b} {c} {d} {e} {f}")   // 2 s 1 1 1 t
    io.println("{A { n: 1 }.sh(1)} {[1].sh("x")}")   // 7 7: one instance of the default for each impl
}
```

**Brackets after a method name fill the method's own binders, and only those.** The list fills them in declaration order. It never names `Self` or an impl binder: impl selection admits no type-argument list (E0909). The same rule holds for a call on a receiver (`c.combine[Int](4, 5)`), for a trait-qualified call (`Comb.combine[Int](c, 4, 5)`) and for a call through a bound (`t.combine[Int](4, 5)` with `T: Comb`). A list that has the wrong count is `error[TypeArgArity]` (E0303) once the receiver type is known. The count does not include the impl binders.

```blink
fn main() {
    let c = C { n: 1 }
    io.println("{c.combine[Int, Str](4, 5)}")   // error[TypeArgArity] (E0303): `combine` takes 1 type argument, 2 given
    io.println("{[1].wrap[Int, Str]("s")}")     // error[TypeArgArity] (E0303): `wrap` takes 1 type argument, 2 given
                                                //   `T` of the impl comes from the receiver and is not written
    io.println("{[1].wrap[Str]("s")}")          // 1 s
}
```

**A binder that no argument fixes.** When no argument, no expected type and no written list fixes a binder of a user trait method, a bare call is `error[CannotInferType]` (E0301) at the call, as it is for a function (§3.4 *Explicit Type Application*). The brackets are the repair. The `help:` prints the call as the program wrote it, with the receiver, so that the user can use it as it is:

```blink
trait Mk {
    fn mk[U](self) -> Int
}

impl Mk for C {
    fn mk[U](self) -> Int { let xs: List[U] = []  xs.len() }
}

fn main() {
    let c = C { n: 1 }
    io.println("{c.mk[Int]()}")   // 0
    io.println("{c.mk()}")        // error[CannotInferType] (E0301): type parameter `U` of `mk` is unbound at this call
                                  //   and nothing supplies it
                                  //   help: write the type arguments at this call: `c.mk[U]()`
}
```

For a trait-qualified call, the `help:` prints `Mk.mk[U](c)`.

An operator, a `with` block, a `for` loop and a string interpolation call only compiler-known trait methods that declare no binder (`Eq.eq` and `Display.fmt` are two). An impl cannot add a binder to such a method (below). So no call that has no place for brackets can reach an open binder. An impl that adds a binder to one of these methods is E0906 at the impl, and the use site gets no second error.

**An impl method repeats the binder list of its trait method.** The impl method has the same number of binders. A binder in the impl matches the binder of the trait method at the same position, and its bounds are the same bounds. The names may differ, as positional parameter names may. A bound that names a parameter of the trait is read after the impl's trait arguments replace that parameter: for `trait Tr[A] { fn m[U: Into[A]](self, u: U) -> Int }`, the impl `impl Tr[Int] for B` writes `fn m[U: Into[Int]]`. A binder list that does not match is `error[TraitContractGenericMismatch]` (E0906). The span is the impl method's binder list. When the impl method has no list, the span is the method name. There is one error for each method. The same fault gives no E0902 and no E0903 for that method: a renamed binder, or a missing one, would give those errors for the wrong cause.

```blink
trait Conv {
    fn conv[U: Display](self, u: U) -> Str
}

type A { n: Int }
type B { n: Int }
type D { n: Int }

impl Conv for A {
    fn conv[V: Display](self, v: V) -> Str { "a" }    // OK: the name differs, the position and the bound match
}

impl Conv for B {
    fn conv[U](self, u: U) -> Str { "b" }             // error[TraitContractGenericMismatch] (E0906)
                                                      //   `Conv.conv` declares `U: Display`, this method declares `U` with no bound
}

impl Conv for D {
    fn conv(self, u: Int) -> Str { "d" }              // error[TraitContractGenericMismatch] (E0906)
                                                      //   `Conv.conv` declares 1 type parameter, this method declares 0
                                                      //   help: the trait method is `fn conv[U: Display](self, u: U) -> Str`
}
```

An impl method that adds a binder to a trait method that has none is the case that the operator and `with` rows raise. The error is at the impl:

```blink
type P { n: Int }

impl Eq for P {
    fn eq[U](self, o: P) -> Bool { self.n == o.n }
    // error[TraitContractGenericMismatch] (E0906): method `eq` declares 1 type parameter, but `Eq.eq` declares 0
    //   `Eq.eq` is declared as `fn eq(self, other: Self) -> Bool`
    //   a call through `Eq`, such as `a == b`, has no place to write `U`
    //   help: remove `[U]`: `fn eq(self, o: P) -> Bool`      (machine-applicable: `U` occurs nowhere else in the method)
}

type Q { n: Int }

impl Eq for Q {
    fn eq[U](self, o: Q) -> Bool { let xs: List[U] = []  xs.len() == 0 }
    // error[TraitContractGenericMismatch] (E0906): the same message
    //   help: remove `[U]`, and the use of `U` in the body       (a `help:` only: `U` occurs in the body)
}
```

A fix that deletes `[U]` is machine-applicable only when `U` occurs nowhere else in the impl method. When `U` occurs in the body or in another signature position, the deletion alone would make the method fail, so the `help:` says what to change and the compiler does not apply it (§3.1 rule 1). When the trait method declares binders and the impl method has none, the `help:` prints the trait method's binder list, and the fix is not machine-applicable.

*Rationale.* One method has one call surface (§3.6 *Keyword Parameters in Impls*). A call through a bound, a call on a concrete receiver and a trait-qualified call all read the binder list of the trait method, and each binder needs a value at each call (§3.4 *No erasure*). An impl that adds a binder has no call that could supply it. An impl that drops a binder is less general than its contract. The error is at the impl, by the argument of E0909: no use site can repair the declaration. The rule demands the same bounds, not weaker ones. This may refuse an impl that would be sound with a weaker bound. A later decision may relax the rule, and that change breaks no program that compiles under this rule.

**A type-parameter name is unique in its scope.** At a declaration, the binders in scope are the binders of its own list and the binders of the declarations that enclose it: for an impl method, the binders of its impl; for a trait method, including a default method, the binders of its trait. No two of these binders have the same name. The rule covers a repeated name in one list, a method binder that repeats an impl binder, and a method binder that repeats a trait binder. It is `error[DuplicateTypeParam]` (E0326) at the second binder, with a `note:` at the first binder and the `help:` "rename it". The rule is about the binder lists of a function, a method, an impl and a trait. It says nothing about any other place that may declare a type parameter.

```blink
fn f[T, T](a: T) -> Int { 1 }
// error[DuplicateTypeParam] (E0326): `T` is already a type parameter here
//   note: `T` is first declared here
//   help: rename it

trait Wrap {
    fn wrap[U](self, u: U) -> (Int, U)
}

impl[T] Wrap for List[T] {
    fn wrap[T](self, u: T) -> (Int, T) { (self.len(), u) }
    // error[DuplicateTypeParam] (E0326): `T` is already a type parameter of this impl
    //   note: `T` is declared by `impl[T]` here
    //   help: rename it, as in `fn wrap[U](self, u: U) -> (Int, U)`
}

trait Tr[T] {
    fn m[T](self, a: T) -> Int
    // error[DuplicateTypeParam] (E0326): `T` is already a type parameter of this trait
}
```

The fix is a `help:` only. A rename must follow every use of the name in the body, so the compiler does not apply it. A rename never breaks the matching rule above, because E0906 matches binders by position and not by name. The rule makes one name stand for one type variable in a body, and it gives one slot for each name in the key of an instance.

#### Trait Bounds

Generics are constrained by trait bounds:

```blink
fn max[T: Ord](a: T, b: T) -> T {
    match a.cmp(b) {
        Greater => a
        _ => b
    }
}

fn print_all[T: Display](items: List[T]) ! IO {
    for item in items {
        io.println(item)
    }
}

// Multiple bounds
fn dedup[T: Eq + Hash](items: List[T]) -> List[T] {
    let mut seen = Set.new()
    items.filter(fn(item) {
        seen.insert(item)
    })
}
```

An argument whose type does not implement the bound's trait is `error[TraitBoundNotSatisfied]` (E0306), with one exception: a failed `Display` bound is `error[E0523]` (`MissingDisplayImpl`) at every call, so a missing `Display` impl reads the same whether the call is `"{x}"`, `sb.write(x)`, `io.println(x)` or `print_all(xs)` (§3.6 *Display Format Protocol*).

The E0306 of a call carries a `note:` that names the declaration which wrote the bound and gives its location, as `` `max` declares `T: Ord` at a.bl:1:8 ``. The `--json` form carries the note too. The same note is part of the error for a bound written on a type declaration (§3.6 *Bounds on a Type Declaration*), where the bound is checked at each place a program writes or infers the type, not only at a call.

**A type parameter has only the bounds it declares.** The compiler types a generic body once, at its definition. The body does not get a bound from a call site or from an instance. This holds whether or not any code calls the function. `blink check` and `blink build` give the same verdict (§6.7).

**Each trait obligation in the body is solved at the definition.** An obligation is a fact "this type implements this trait" that the body needs. A method call, a static call through a type head, a call to a function with a bound, an operator, `==`, an interpolation, `a.into()` and a `Map` key each need one. Two lookups solve them. Neither is an exception to the other:

1. **A member looked up on `T` comes from the bounds of `T` only.** This covers `T.from(x)`, `T.default()` and `a.m()` with `a: T`. No impl gives `T` a member. So the reflexive `impl From[T] for T` (§3c.2) never makes `T.from(a)` legal. A member that no bound gives is `error[UnresolvedMethod]` (E0505) (§6.3.3).
2. **Each other obligation is proved by a bound on `T`, or by an impl that holds for every `T`.** This covers a static call through a concrete head (`Int.from(a)`, `Str.from(xs)`), `a.into()` and `a.try_into()` when the type of `a` holds no type parameter (`3.into()` into `T`), a call to a function with a bound (`h(x)`), an operator, `==` and an interpolation. A blanket impl, such as `impl[U] From[List[U]] for Str`, holds for every `T`. The reflexive impl does not prove `From[T] for Int`: it holds only when `T` is `Int`, and the body does not know that. An obligation that nothing proves is `error[TraitBoundNotSatisfied]` (E0306) at the expression that needs it.

Both lookups are parametric (*Parametricity*, §3.6 *Polymorphic Trait Implementations*): neither uses the type that `T` stands for. The verdict holds for each instance, because impls do not overlap and Blink does not specialize (`error[OverlappingImpls]` (E0526), §3.6 *No Impl Overlap*). So the impl that proves an obligation in the body is the impl that each instance uses.

Three obligations keep the code that this spec gives them: a failed `Display` obligation is E0523 (*Display Format Protocol*), a type parameter as a `Map` key or a `Set` element with no `Hash` bound is E1400 (*Hash Contract and Seeding*), and an operation on `Self` in a trait default body is E0305. A conversion obligation is `From[S] for U` or `TryFrom[S] for U`, with the source `S` and the target `U`. When the source or the target of a conversion obligation holds a type parameter of the body, the code is E0306, or E0505 under lookup 1. When neither holds one, the code is `error[NoConversionImpl]` (E0312) (§3c.2), as for `Int.from("x")`. The compiler tests "holds a type parameter" after it expands each type alias, and at each depth of a type argument: with `type Row[A] = List[A]`, the target `Row[T]` holds `T`, and so does `List[Option[T]]`.

```blink
trait Sh { fn sh(self) -> Int }
impl Sh for Int { fn sh(self) -> Int { 2 } }

fn h[U: Sh](x: U) -> Int { x.sh() }

fn g[T](x: T) -> Int { h(x) }               // error[TraitBoundNotSatisfied] (E0306) at `h(x)`: `T` does not implement `Sh`
                                            //   help: write `[T: Sh]`
fn g2[T: Sh](x: T) -> Int { h(x) }          // ok

fn k[T: Sized](x: T) -> Int { x.len() }     // ok: `Sized` gives `len`
fn main() { io.println("{k(1)}") }          // error[TraitBoundNotSatisfied] (E0306) at `k(1)`: `Int` does not implement `Sized`
```

`g` is E0306 although no code calls it, and although `g(1)` would run and give `2` if the compiler let it through. The compiler does not type `g` again for `T := Int`.

**Conversions.** Each case below has its own line. The two lookups give each verdict:

```blink
fn f[T](a: T) -> Int { Int.from(a) }                     // error[TraitBoundNotSatisfied] (E0306) at `Int.from(a)`
                                                         //   help: write `[T: Into[Int]]`
fn f2[T: Into[Int]](a: T) -> Int { Int.from(a) }         // ok
fn f3[T](a: T) -> Str { Str.from(a) }                    // E0306 at `Str.from(a)`, help: write `[T: Into[Str]]`
fn f4[T](a: T) -> Int { a.into() }                       // error[UnresolvedMethod] (E0505) at `into`
                                                         //   help: write `[T: Into[Int]]`

fn g[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }                // E0306 at `Int.try_from(a)`
                                                                                 //   help: write `[T: TryInto[Int]]`
fn g2[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) } // ok

fn r[T](a: T) -> T { T.from(a) }                         // error[UnresolvedMethod] (E0505) at `T.from`
                                                         //   help: `a` already has type `T`; use `a`
fn r2[T](x: Int) -> T { T.from(x) }                      // E0505 at `T.from`, help: write `[T: From[Int]]`
fn r3[T: From[Int]](x: Int) -> T { T.from(x) }           // ok

fn main() {
    io.println("{f2(3)}")                                // 3: the reflexive `From[Int] for Int` proves `Int: Into[Int]`
    io.println("{f2("x")}")                              // E0306 at `f2("x")`: `Str` does not implement `Into[Int]`
    io.println("{g2(3)}")                                // Ok(3)
}
```

`f` is one error, in the body. A call `f(3)` or `f("x")` adds no error, and no instance of `f` reports one.

**Conversions into a type parameter.** The target of a conversion can hold `T` when the source does not. `a.into()` with `a: Int` and the result type `T` needs `From[Int] for T`. This is lookup 2: the member `into` is looked up on `Int`, not on `T`. A bound on `T` states the obligation with no mirror trait, because `T` is on its left:

```blink
fn h[T](a: Int) -> T { a.into() }                        // error[TraitBoundNotSatisfied] (E0306) at `a.into()`
                                                         //   help: write `[T: From[Int]]`
fn h2[T: From[Int]](a: Int) -> T { a.into() }            // ok

fn t[T](a: Int) -> Result[T, ConversionError] { a.try_into() }                  // E0306 at `a.try_into()`
                                                                                // help: write `[T: TryFrom[Int]]`
fn t2[T: TryFrom[Int]](a: Int) -> Result[T, ConversionError] { a.try_into() }   // ok

fn d[T: Display](a: Int) -> Str {                        // E0306 at `a.into()`
    let v: T = a.into()                                  //   help: write `[T: Display + From[Int]]`
    "{v}"
}

fn w[T](a: Int) -> Str { 3.5.into() }                    // error[NoConversionImpl] (E0312): neither `Float` nor `Str` holds `T`

fn main() {
    let x: Float = h2(3)
    io.println("{x}")                                    // 3.0
}
```

`h` is one error, in the body, although no code calls it. The message names `T` and the bound that it lacks: `` `T` does not implement `From[Int]` ``. The compiler does not wait for an instance such as `T := Str`, and no instance of `h` reports E0312.

The help on `T.from(a)` says "use `a`" only when the type of the argument is exactly `T`. For each other argument, the help writes the full bound with its type argument, as for `r2`.

**Why a `from` call needs an `Into` bound.** `Int.from(a)` needs `From[T] for Int`. `Int` is on the left of that fact, and a bound on a binder always has `T` on its left. `Into` is the mirror of `From`: users never implement `Into`, so `T: Into[Int]` holds exactly when `From[T] for Int` holds (§3c.2 *The `Into` Trait*). The bound on `T` proves the obligation. `TryInto` is the mirror of `TryFrom` in the same way. The help gives these pairs:

| The body calls | The help writes |
|---|---|
| `Int.from(a)` or `a.into()`, with `a: T` | `[T: Into[Int]]` |
| `Int.try_from(a)` or `a.try_into()`, with `a: T` | `[T: TryInto[Int]]` |
| `T.from(x)`, with `x: Int` | `[T: From[Int]]` |
| `a.into()` into `T`, with `a: Int` | `[T: From[Int]]` |
| `a.try_into()` into `T`, with `a: Int` | `[T: TryFrom[Int]]` |
| `a.into()` into `T`, in the body of `impl[T]` | `impl[T: From[Int]]` |
| `a == b`, with `a: T` | `[T: Eq]` |

When the binder already has bounds, the help adds to them. For `[T: Debug]` it writes `[T: Debug + Into[Int]]`. It never writes a second `[T: ...]`.

**The bound help is a fix.** The bound help for a conversion into a type parameter (`[T: From[Int]]`, `[T: TryFrom[Int]]`, `impl[T: From[Int]]`) is machine-applicable: `blink fix` applies it, and `--json` carries it. The guard is the guard of E1400 and E0505. The fix is machine-applicable only when all of these are true:

- The fix edits one exact binder of `T`, in the same file: the binder of the fn, or the binder of the impl in an impl body.
- When the binder already has bounds, the fix appends to them (`[T: Display]` becomes `[T: Display + From[Int]]`).
- The edited item passes the checker and adds no diagnostic. The checker reads the whole item, its body too, not only the signature.

When one of these is false, the help stays and there is no fix. The fix gives help only in these cases too:

- The item already states a fact about `T` in a `where` clause (such as `where Int: Into[T]`). The fix edits only the binder, and does not merge with that clause.
- `T` comes from a binder that the fix would not find from the error: the binder of an outer impl, seen from a method that has binders of its own, or the binder of a trait method.

A fix on the signature of a `pub` fn can move new E0306 errors to the callers in other modules, at each call whose type argument does not meet the new bound.

**Operators and impls that hold for every `T`.** An operator and `==` follow lookup 2. A concrete head with a blanket impl is proved by that impl, plus any bound that the impl writes:

```blink
fn eq[T](a: T, b: T) -> Bool { a == b }                  // E0306 at `==`, help: write `[T: Eq]`
fn eq2[T: Eq](a: T, b: T) -> Bool { a == b }             // ok

type Bag { n: Int }
impl[U] From[List[U]] for Bag {
    fn from(xs: List[U]) -> Bag { Bag { n: xs.len() } }
}
fn bag[T](xs: List[T]) -> Bag { Bag.from(xs) }           // ok: the impl holds for every `T`

type Line { s: Str }
impl[U: Display] From[List[U]] for Line {
    fn from(xs: List[U]) -> Line { Line { s: xs.map(fn(x) { "{x}" }).join(" ") } }
}
fn line[T](xs: List[T]) -> Line { Line.from(xs) }        // E0306 at `Line.from(xs)`, help: write `[T: Display]`
fn line2[T: Display](xs: List[T]) -> Line { Line.from(xs) } // ok

fn s[T](xs: List[T]) -> Str { Str.from(xs) }             // E0306 at `Str.from(xs)`: no impl `From[List[T]] for Str`
```

When no impl can prove the obligation for any bound on `T`, the E0306 names the missing impl, as for `s`. It gives no bound help, because no bound fixes it. It gives this note in its place, with the same text in each case:

```
note: no bound fixes this; a bound on a type parameter does not give this impl
```

```blink
fn k2[T](xs: List[Int]) -> List[T] { xs.into() }        // E0306 at `xs.into()`: no impl `From[List[Int]] for List[T]`
                                                         //   note: no bound fixes this; a bound on a type parameter does not give this impl
```

One search gives the bound help and the note. For each obligation, the compiler searches for a bound that proves it: a bound on `T`, through a mirror trait, or through the bound that a blanket impl writes (`[T: Display]` for `line`). When the search finds a bound, the E0306 gives the bound help and no note. When it finds none, the E0306 gives the note and no bound help. No other test adds or drops the note. The note is on `s` and on `k2`. It is never on an E0306 that gives a bound help or a `where` help. The E0306 gives no rewrite help. A conversion of each element of a list is a `.map` call (§3c.2 *The `Into` Trait*).

**The limit of a bound on a binder.** A bound on a binder states `T: Tr`. It states an obligation of the form `Tr[T] for Concrete` only through a mirror trait. `Into` and `TryInto` are the only mirror traits. For a user trait, the user puts the bound on `T` in another shape:

```blink
trait Load[S] { fn load(s: S) -> Self }
type Cfg { name: Str }

fn read[T](a: T) -> Cfg { Cfg.load(a) }                  // E0306 at `Cfg.load(a)`: no bound on `T` states `Load[T] for Cfg`

trait ToCfg { fn to_cfg(self) -> Cfg }
fn read2[T: ToCfg](a: T) -> Cfg { a.to_cfg() }           // ok: the bound is on `T`
```

**In an impl body.** The same rules hold. The help writes the binder form too:

```blink
type Box[T] { v: T }
trait Show { fn n(self) -> Int }
impl[T] Show for Box[T] { fn n(self) -> Int { Int.from(self.v) } }   // E0306 at `Int.from(self.v)`
                                                                     //   help: write `impl[T: Into[Int]]`

trait Mk[R] { fn mk(self) -> R }
impl[T] Mk[T] for Box[T] { fn mk(self) -> T { 3.into() } }           // E0306 at `3.into()`
                                                                     //   help: write `impl[T: From[Int]]`
impl[T: From[Int]] Mk[T] for Box[T] { fn mk(self) -> T { 3.into() } } // ok, in place of the impl above
```

An impl has a `where` clause (*Bounds on a Type Declaration*). `where T: Into[Int]` and `where Int: From[T]` are both valid on this impl, and they state the same fact. The help shows only the binder form. A `where` clause can state any obligation, also one with no mirror trait: `impl[T] Show for Wrap[T] where Cfg: Load[T]`. The help writes a `where` item only when no mirror trait exists.

**A proof that does not end.** The `where` item of an impl can ask for the same trait again. When the proof of a bound comes back to the same question, or asks for a larger type each time, nothing proves the bound. It is E0306 at the call that needs it. `blink check` reports it and does not hang:

```blink
trait Show { fn show(self) -> Str }
type Box[T] { v: T }
impl[T] Show for Box[T] where List[Box[T]]: Show { fn show(self) -> Str { "box" } }
impl[T] Show for List[T] where T: Show { fn show(self) -> Str { "list" } }

fn main() {
    io.println(Box { v: 1 }.show())        // error[TraitBoundNotSatisfied] (E0306) at the call:
}                                          //   `Box[Int]` needs `List[Box[Int]]`, which needs `Box[Int]`
```

With `where Box[Box[T]]: Show` on the first impl, the types grow, and the call has the same error. The error does not say to add an impl. A note shows the first steps and points at the `where` item:

```
error[TraitBoundNotSatisfied]: cannot prove that `Box[Int]` implements `Show`: the compiler did not find the end of the proof
  --> a.bl:7:16
  |
7 |     io.println(Box { v: 1 }.show())
  |                ^^^^^^^^^^^^^^^^^^^
  |
  = note: `Box[Int]` needs `Box[Box[Int]]`, which needs `Box[Box[Box[Int]]]`, and so on
  = note: the impl at a.bl:3:1 asks for `Box[Box[T]]: Show`
  = note: the proof weighs more than 1,048,576, the limit for one proof; no setting changes it
  = help: change the `where` item of the impl
```

This is not E0325: the budget of §3.4 *Limit on Generic Instances* counts copies, and a proof makes no copy.

**The limit of a proof.** The compiler proves a bound by asking questions. A question is "does this type implement this trait?". The weight of a question is 1, plus the size of its type, plus the size of each type argument of the trait. The size of a type is the one of §3.4 *Limit on Generic Instances*. So `Int: Tr` weighs 2, `Box[Int]: Tr` weighs 3 and `Cfg: Load[Int]` weighs 3. Each different question of one proof counts once. The total of one proof may not pass 2^20, which is 1,048,576. A proof over the limit fails as above, also when the proof is finite: the compiler did not find the end.

There is no limit on the number of steps. In this table, `Int` implements `Tr`, and `Box` has `impl[T] Tr for Box[T] where T: Tr`:

| Proof | Total | Result |
|---|---|---|
| a chain of 40 types, `impl[X] Tr for T0[X] where T1[X]: Tr` and so on | about 120 | the bound holds |
| `Box` in `Box`, 33 deep | 629 | the bound holds |
| `Box` in `Box`, 1,000 deep | 502,502 | the bound holds; the copies of a fn at this type still count for E0325 |
| `impl[T] Tr for B[T] where B[List[T]]: Tr` | over the limit after about 1,445 steps | error |
| `impl[T] Tr for B[T] where B[(T, T)]: Tr` | over the limit after about 20 steps | error |

The rule has these parts:

- One proof is one bound at one place in the program. A new call in another function never makes this bound fail.
- No flag, annotation or configuration key changes the limit, and every host gives the same verdict. A later release can raise the number.
- A question that needs its own answer stops the proof at once, with no count: `Box[Int]` needs `List[Box[Int]]`, which needs `Box[Int]`. Two `where` items that ask the same question are legal, and the question counts once. The check of a recursive type still assumes the instance that it makes (*Recursive types*, above).
- The order of the calls and of the files never changes a verdict. When the compiler uses the answer of an earlier proof, the questions behind that answer count too. With `x900` for `Box` in `Box` 900 deep and `x1500` for 1,500 deep, `need(x1500)` is an error, with or without `need(x900)` on the line before.
- The limit is the same for each place that needs a proof, such as a bound at a call, an operator, an interpolation, a method call or `@derive`. The code of the error is the one that an unmet bound has at that place. The notes about the proof and the help are the same. A bound at a call also has the note that names its declaration, and E1401 keeps its own header and its label for each field (*Error Reporting*, below):

```
trait Tr { fn t(self) -> Int }
type B[T] { n: Int }
impl[T] Tr for B[T] where B[List[T]]: Tr { fn t(self) -> Int { self.n } }
impl[T] Eq for B[T] where B[List[T]]: Eq { fn eq(self, other: Self) -> Bool { self.n == other.n } }
impl[T] Display for B[T] where B[List[T]]: Display {
    fn fmt(self, mut sb: StringBuilder) { sb.write("b") }
}
fn need[X: Tr](x: X) -> Int { x.t() }

fn bound(b: B[Int]) -> Int { need(b) }                 // error[TraitBoundNotSatisfied] (E0306)
fn method(b: B[Int]) -> Int { b.t() }                  // error[TraitBoundNotSatisfied] (E0306)
fn equal(a: B[Int], b: B[Int]) -> Bool { a == b }      // error[TypeError] (E0300)
fn text(b: B[Int]) -> Str { "{b}" }                    // error[MissingDisplayImpl] (E0523)

@derive(Eq)                                            // error[NonDerivableTrait] (E1401)
type Holder { b: B[Int] }
```

The compiler does not say that the types grow without end. It cannot know that for each program: a proof can grow at one step and shrink at the next. So a finite proof over the limit gets the same error, and "did not find the end" is true for it too. When the limit stopped the proof, one more note says so, and `--json` has the field `proof_limit`. A proof that came back to its question has neither:

```
error[TraitBoundNotSatisfied]: cannot prove that `B[Int]` implements `Tr`: the compiler did not find the end of the proof
  --> a.bl:10:30
   |
10 | fn bound(b: B[Int]) -> Int { need(b) }
   |                              ^^^^^^^
   |
   = note: `need` declares `X: Tr` at a.bl:8:9
   = note: `B[Int]` needs `B[List[Int]]`, which needs `B[List[List[Int]]]`, and so on
   = note: the impl at a.bl:3:1 asks for `B[List[T]]: Tr`
   = note: the proof weighs more than 1,048,576, the limit for one proof; no setting changes it
   = help: change the `where` item of the impl
```

```json
{"severity": "error", "name": "TraitBoundNotSatisfied", "code": "E0306", "proof_limit": 1048576}
```

The JSON line shows only the fields that matter here. The notes show the first steps, at most three. The help never says to pass another type or to write an impl, because `B` has one.

**A proof that fails.** A proof that comes to a type with no impl is not a proof without end. The error names that type, at any depth that the limit permits, because it is the one to repair:

```blink
trait Tr { fn t(self) -> Int }
type Box[T] { v: T }
impl[T] Tr for Box[T] where T: Tr { fn t(self) -> Int { 1 + self.v.t() } }
fn need[X: Tr](x: X) -> Int { x.t() }

fn go(b: Box[Box[Int]]) -> Int { need(b) }    // error[TraitBoundNotSatisfied] (E0306): `Int` has no impl of `Tr`
```

```
error[TraitBoundNotSatisfied]: `Box[Box[Int]]` does not satisfy the `Tr` bound
  --> a.bl:6:34
  |
6 | fn go(b: Box[Box[Int]]) -> Int { need(b) }
  |                                  ^^^^^^^
  |
  = note: `Int` does not implement `Tr`
  = note: `need` declares `X: Tr` at a.bl:4:9
```

The compiler asks the `where` items of an impl in the order of the source, and it follows each one to its end before it asks the next. The first item that stops the proof gives the error. One proof gives one error:

```blink
trait Tr { fn t(self) -> Int }
trait Name { fn name(self) -> Str }
trait Size { fn size(self) -> Int }
type B[T] { n: T }
impl[T] Tr for B[T] where T: Name, T: Size { fn t(self) -> Int { 1 } }
fn need[X: Tr](x: X) -> Int { x.t() }

fn go(b: B[Int]) -> Int { need(b) }           // error[TraitBoundNotSatisfied] (E0306): `Int` has no impl of `Name`
```

The rule is the same when one item has no end and another really fails:

```
trait Tr { fn t(self) -> Int }
trait Name { fn name(self) -> Str }
type B[T] { n: T }
type C[T] { n: T }
impl[T] Tr for B[T] where B[List[T]]: Tr, T: Name { fn t(self) -> Int { 1 } }
impl[T] Tr for C[T] where T: Name, C[List[T]]: Tr { fn t(self) -> Int { 1 } }
fn need[X: Tr](x: X) -> Int { x.t() }

fn grows(b: B[Int]) -> Int { need(b) }     // error[TraitBoundNotSatisfied] (E0306): did not find the end of the proof
fn fails(c: C[Int]) -> Int { need(c) }     // error[TraitBoundNotSatisfied] (E0306): `Int` has no impl of `Name`
```

**Rules judged on each instance.** A bound cannot state every fact about the type that `T` stands for. Each rule on this list is judged on each instance of the function that exists in the program. The list has one entry:

1. The type argument of `Ptr[T]` is one that `Ptr` accepts: `error[InvalidPtrTypeParam]` (E0810), §9.1.1 *The `Ptr[T]` Type*.

The list is closed. A new entry is a change to this spec. Each entry is a fact about how a type is laid out, which no bound states. An entry is never about what a type can do: that is a trait, and a bound states it. `T := Void` is not on the list: a type parameter cannot be `Void`, written or inferred, and the signature alone decides it (E0828, §9.1.1). So `.deref()` on a `Ptr[T]` in a body never gives E0825. Each other rule about the type that `T` stands for is judged once, in the body. The list never covers trait or impl resolution: methods, static calls, conversions, operators, `==`, interpolation and `Hash` for a `Map` key. A generic function with no instance gets no judgment from the list.

**A conversion that fails in an instance is a compiler bug.** The body proves each conversion obligation at its definition, so no instance of a body that passes the check can fail one. When monomorphization finds a conversion obligation that fails in an instance, the compiler stops with an internal compiler error (exit code `101`), never a user diagnostic. Its text says "compiler bug" and names the obligation, such as `From[Int] for Str`. So `blink check` and `blink build` give the same verdict (§6.7). This rule does not change the list above: E0810 for `Ptr[T]` stays a user error on each instance.

```blink
fn q[T](a: T) -> Str { Str.from(a) }    // error[TraitBoundNotSatisfied] (E0306): trait resolution is judged once, in the body
```

```blink fragment
@trusted(audit: "RAW-1")
fn p[T](x: Ptr[T]) -> Bool { x.is_null() }    // the `Ptr[T]` rule is judged on each instance of `p`
```

**Where a per-instance error points.** The primary location is the first call whose type arguments hold no type parameter. That is the call that the user wrote with concrete types. The error adds one note for each generic call between that call and the body, and one note at the line of the body that holds the rule. The compiler may fold a long chain of notes.

`lib.bl`:

```blink
@trusted(audit: "RAW-1")
fn inner[T](n: Int) -> Bool {
    with ffi.scope() as scope {
        let p: Ptr[T] = scope.alloc_n[T](n)
        p.is_null()
    }
}

pub fn outer[T](n: Int) -> Bool {
    inner[T](n)
}
```

`main.bl`:

```blink
import lib
fn main() {
    io.println("{lib.outer[Str](4)}")
}
```

```
error[InvalidPtrTypeParam]: `Str` is not FFI-compatible as the pointee of `Ptr[T]`
  --> main.bl:3:18
  note: required by `inner[T]`, called at lib.bl:10:5
  note: required by `Ptr[T]` in `inner`, at lib.bl:4:16
```

**A per-instance error stops the build.** `blink check` and `blink build` both judge the list, so both print the same errors and exit `1` (§6.7). The compiler judges every instance first, then stops before it makes code. No internal error follows a per-instance error, and its exit code is never `101`.

#### A Bound Fixes the Types of a Call

A call in a generic body can have type arguments that nothing else fixes. Here no argument, annotation or later use gives `A` in `Cfg.load(self.v)`. In the body of an impl, a `where` item is a candidate for a call, the same as a global impl. A bound on a type parameter is a candidate too, as in `[T: Conv[U]]`. The rule of §3c.2 *A Generic Qualifier That Matches Two Impls* then decides the call, in two stages:

1. The receiver and the arguments select the candidates that fit them. The expected type takes no part in this stage. No candidate fits: `error[TraitBoundNotSatisfied]` (E0306) at the call.
2. The expected type of the call (an annotation, or a parameter, return or field type) removes each candidate that does not give that type. A type argument that a candidate leaves open can take its type from the expected type. A call with no expected type keeps every candidate from stage 1.

The candidates that are left decide the call:

- One candidate is left: it fixes the open type arguments of the call.
- Candidates that are left give different types: `error[CannotInferType]` (E0301) at the call.
- Stage 2 removed every candidate: `error[TypeError]` (E0300) at the call (*The expected type fits no candidate*, below).

A later use never picks a candidate. The same rule holds for a call through a type head (`Cfg.load(x)`), for a call on a receiver (`self.c.get()`) and for a bound on a binder (`a.conv()`).

```blink
trait Load[S] { fn load(s: S) -> Self }
type Cfg[A] { name: Str, a: List[A] }
type W[T] { v: T }
trait Sh { fn n(self) -> Str }

impl[T] Sh for W[T] where Cfg[T]: Load[T] {
    fn n(self) -> Str { Cfg.load(self.v).name }      // OK: the `where` item fixes `A` as `T`
}
```

**Two candidates that give different types.** The call is E0301. The expected type picks one, as in §3c.2:

```blink
// intentional-error example
impl[T] Sh for W[T] where Cfg[T]: Load[T], Cfg[Int]: Load[T] {
    fn n(self) -> Str {
        let c = Cfg.load(self.v)                     // error[CannotInferType] (E0301) at `Cfg.load`: two `where` items fit
        let d: Cfg[T] = Cfg.load(self.v)             // OK: the annotation leaves one candidate
        d.name
    }
}

// intentional-error example
impl[T] Sh for W[T] where Cfg[T]: Load[T], Cfg[Int]: Load[T] {
    fn n(self) -> Str {
        let c = Cfg.load(self.v)                     // error[CannotInferType] (E0301) at `Cfg.load`
        let a: List[T] = c.a                         //   this later use does not pick
        c.name
    }
}
```

A `where` item and a global impl count as one candidate when they give the same type to each open type argument of the call. Impls do not overlap (*No Impl Overlap*), so the global impl proves the `where` item at each instance, and the same body runs. A candidate that leaves a type argument open does not give the same type as a candidate that fixes it. The compiler compares the types after it expands each type alias and resolves its own inference variables.

```blink
impl[A] Load[A] for Cfg[A] { fn load(s: A) -> Cfg[A] { Cfg { name: "g", a: [s] } } }

impl[T] Sh for W[T] where Cfg[T]: Load[T] {
    fn n(self) -> Str { Cfg.load(self.v).name }      // OK: the impl and the `where` item both give `A` as `T`
}

// intentional-error example
impl[T] Sh for W[T] where Cfg[Str]: Load[T] {
    fn n(self) -> Str {
        let x = Cfg.load(self.v)                     // error[CannotInferType] (E0301) at `Cfg.load`:
                                                     //   the impl gives Cfg[T], the `where` item gives Cfg[Str]
        let c: Cfg[Str] = Cfg.load(self.v)           // OK: the annotation leaves one candidate
        c.name
    }
}
```

```blink
trait Load2[S] { fn load2(s: S) -> Self }
impl[A, X] Load2[X] for Cfg[A] { fn load2(s: X) -> Cfg[A] { Cfg { name: "g", a: [] } } }

// intentional-error example
impl[T] Sh for W[T] where Cfg[T]: Load2[T] {
    fn n(self) -> Str { Cfg.load2(self.v).name }     // error[CannotInferType] (E0301) at `Cfg.load2`:
                                                     //   the impl leaves `A` open, the `where` item gives `A` as `T`
}
```

**A later line that does not fit the fixed type.** The candidate fixes the type at the call. A later line that needs another type is `error[TypeError]` (E0300) at that line. The error has a `note:` that names the call and the candidate that fixed the type. The note is required, for the same reason as in §3.4 *Under-Determined Types*: without it the message does not say where the type came from.

```blink
// intentional-error example
impl[T] Sh for W[T] where Cfg[Int]: Load[T] {
    fn n(self) -> Str {
        let c = Cfg.load(self.v)                     // OK: `c` is Cfg[Int]
        let a: List[T] = c.a                         // error[TypeError] (E0300) at `c.a`: expected List[T], got List[Int]
                                                     //   note: `c` is Cfg[Int] because the `where` item
                                                     //   `Cfg[Int]: Load[T]` at line N is the one candidate at `Cfg.load`
        c.name
    }
}
```

**A call on a receiver.** The rule is the same when the head of the receiver type is concrete:

```blink
trait Get[R] { fn get(self) -> R }
type H[T] { c: Cfg[T] }

impl[T] Sh for H[T] where Cfg[T]: Get[T] {
    fn n(self) -> Str {
        let s = self.c.get()                         // OK: `s` is T
        let t: T = Get.get(self.c)                   // OK
        self.c.name
    }
}
```

**A bound on a binder.** A function has no `where` clause, so its bounds are on its binders. Each bound is a candidate:

```blink
trait Conv[X] { fn conv(self) -> X }

fn f[T: Conv[U], U: Display](a: T) -> Str {
    let u = a.conv()                                 // OK: one bound fits, so `u` is U
    "{u}"
}

// intentional-error example
fn g[T: Conv[Int] + Conv[Str]](a: T) -> Str {
    let x = a.conv()                                 // error[CannotInferType] (E0301) at `a.conv`: two bounds fit
    let y: Str = a.conv()                            // OK: the annotation leaves one candidate
    y
}
```

**The expected type fits no candidate.** The call is `error[TypeError]` (E0300), and not E0306: a candidate fits the receiver and the arguments, so the written type is what does not fit. The site is the rule of §3.4 *Where a Type Mismatch Is Reported*: the primary span is the call, and a label marks the written type. The error has one `note:` for each candidate, with its line or impl and the type it gives. The note is required when a candidate fixed an open type argument of the call. A call whose result type has no open type argument, such as `xs.len()`, has no candidate note.

```blink
// intentional-error example
impl[T] Sh for H[T] where Cfg[T]: Get[T] {
    fn n(self) -> Str {
        let s: Int = self.c.get()                    // error[TypeError] (E0300) at `self.c.get()`: expected Int, got T
                                                     //   label at `Int`: expected because of this
                                                     //   note: the `where` item `Cfg[T]: Get[T]` at line N gives T
                                                     //   help: change the annotation to `T`
                                                     //   help: if the impl should also give Int, write `where Cfg[T]: Get[Int]`;
                                                     //         every user of the impl must then meet it
        self.c.name
    }
}
```

When two or more candidates are left after stage 1 and the expected type removes all of them, the error is the same. It has one note for each candidate. The message says that no candidate gives the expected type, and it does not name one type that the call gives. The first help names each type that a candidate gives, in one line:

```blink
// intentional-error example
impl[T] Sh for H[T] where Cfg[T]: Get[T], Cfg[T]: Get[Str] {
    fn n(self) -> Str {
        let s: Int = self.c.get()                    // error[TypeError] (E0300) at `self.c.get()`: expected Int, and no candidate gives Int
                                                     //   label at `Int`: expected because of this
                                                     //   note: the `where` item `Cfg[T]: Get[T]` at line N gives T
                                                     //   note: the `where` item `Cfg[T]: Get[Str]` at line M gives Str
                                                     //   help: change the annotation to `T` or `Str`
                                                     //   help: if the impl should also give Int, write `where Cfg[T]: Get[Int]`;
                                                     //         every user of the impl must then meet it
        self.c.name
    }
}
```

The rule is the same for a global impl, a bound on a binder, and each kind of expected type. Two bounds on a binder are not `AmbiguousMethodCall` (E0522): with an expected type that removes both, the call is E0300, and with no expected type it is E0301.

```blink
impl[A] Get[A] for Cfg[A] { fn get(self) -> A { self.a.get(0).unwrap() } }
fn take(i: Str) -> Str { i }

// intentional-error example
fn main() {
    let c = Cfg { name: "x", a: [1] }
    let s: Str = c.get()                             // error[TypeError] (E0300) at `c.get()`: expected Str, got Int
                                                     //   label at `Str`: expected because of this
                                                     //   note: `impl Get[A] for Cfg[A]` gives Int
                                                     //   help: change the annotation to `Int`
    let t = take(c.get())                            // error[TypeError] (E0300) at `c.get()`, label at the parameter type of `take`
}

// intentional-error example
fn one[T: Conv[Int]](a: T) -> Str {
    a.conv()                                         // error[TypeError] (E0300) at `a.conv()`: expected Str, got Int
                                                     //   label at the return type `Str`
                                                     //   note: the bound `T: Conv[Int]` at line N gives Int
                                                     //   help: change the return type to `Int`
                                                     //   help: if `T` should also give Str, write the bound `T: Conv[Str]`;
                                                     //         every caller of `one` must then meet it
}

// intentional-error example
fn two[T: Conv[Int] + Conv[Str]](a: T) -> Str {
    let y: Bool = a.conv()                           // error[TypeError] (E0300) at `a.conv()`: expected Bool, and no candidate gives Bool
                                                     //   one note for each bound
    "x"
}
```

**One edit can show the next error.** Stage 1 comes before stage 2. So when the arguments fit no candidate and the written type is also wrong, the first error is E0306. When the arguments are fixed, the call reaches stage 2, and the error is E0300 at the same call:

```blink
// intentional-error example
impl[T] Sh for W[T] where Cfg[T]: Load[T] {
    fn n(self) -> Str {
        let d: Cfg[Str] = Cfg.load(1)                // error[TraitBoundNotSatisfied] (E0306) at `Cfg.load`: the argument Int fits no candidate
        let e: Cfg[Str] = Cfg.load(self.v)           // error[TypeError] (E0300) at `Cfg.load(self.v)`: expected Cfg[Str], got Cfg[T]
                                                     //   note: the `where` item `Cfg[T]: Load[T]` at line N gives Cfg[T]
        e.name
    }
}
```

**The help.** The order of the `help:` lines is part of the rule:

1. The first help changes the written type that the label marks to the type that a candidate gives. With two or more candidates, it is one line that names each type.
2. In a generic body only, a second help gives the `where` item or the bound that would make a candidate give the expected type. It says that each user of the impl, or each caller of the function, must then meet it.

The error never has a help that adds an annotation to a binding that already has one.

**The diagnostic.** The E0301 has the content that §3c.2 gives it. It has one `note:` at each candidate, a `where` item or a bound with its line, or an impl. It has a note that a later use does not choose, and the same `help:` lines: an annotation when a `let` receives the result, otherwise one impl-qualified head for each candidate, as in `(Load[T] for Cfg[Int]).load(self.v)`.

This rule is about the types of a call in a body. It does not change how the compiler selects an impl: a `where` item still does not fill an impl binder that the header does not name (E0909, *Polymorphic Trait Implementations*).

#### Bounds on a Type Declaration

A bound written on a type declaration restricts the type. In `type S[T: Tr] { v: T }`, `S[X]` is a type only when `X` implements `Tr`. The compiler checks the bound at each place where a program writes `S[X]` and at each place where inference gives `S` an argument. A failed bound is `error[TraitBoundNotSatisfied]` (E0306), or `error[MissingDisplayImpl]` (E0523) for a `Display` bound, the same as at a call. The bound causes no run-time check and changes no layout.

The rule is for a bound that a declaration writes. It adds no bound that nobody wrote.

`Map` and `Set` are two type declarations that write a bound: they act as `Map[K: Hash, V]` and `Set[T: Hash]`. A key or element that a program writes in a type is checked against the `Hash` bounds in scope, and a failed bound there is `error[MapKeyNotHashable]` (E1400), not E0306 (§3.6 *Hash Contract and Seeding*).

**Where the compiler checks.** Two kinds of place count:

- **A written type.** An annotation, a parameter type, a return type, a field type, an alias target, an `impl` header, a type argument written at a call, and a type argument nested in another type (`List[S[Bad]]`). The check does not need a value or a call: a function that nobody calls, and a phantom parameter that no field holds, are checked too.
- **An inferred argument.** A struct literal or a variant constructor whose argument comes from inference, as in `S { v: Bad { x: 1 } }` and `E.L(Bad { x: 1 })`. The check runs when inference for the item ends. A type argument that inference never fixes gets no E0306; it is `error[CannotInferType]` (E0301). The order of items and files does not matter: an `impl` counts wherever it is.

```blink
trait Tr { fn m(self) -> Int }
type Good { x: Int }
impl Tr for Good { fn m(self) -> Int { self.x } }
type Bad { x: Int }

type S[T: Tr] { v: T }
type E[T: Tr] { L(T), N }
type Ph[T: Tr] { n: Int }

let a = S { v: Good { x: 1 } }           // OK
let b = S { v: Bad { x: 1 } }            // error[TraitBoundNotSatisfied] (E0306) at `S`; note: T := Bad
let c = E.L(Bad { x: 1 })                // E0306 at `E.L`
let d: S[Bad] = S { v: Bad { x: 1 } }    // E0306, one report, at `Bad` in the annotation
let e: E[Bad] = E.N                      // E0306 at `Bad`: no value holds a `Bad`
let p: Ph[Bad] = Ph { n: 1 }             // E0306 at `Bad`: a phantom parameter has the bound too

fn f1(s: S[Bad]) -> Int { s.v.x }        // E0306 at `Bad`, although nothing calls f1
type W { s: S[Bad] }                     // E0306 at `Bad`
type A = S[Bad]                          // E0306 at `Bad`
fn f2(s: S[Good]) -> Int { s.v.m() }     // OK: `Good` has its own impl of `Tr`

fn f3() {
    let mut xs = []
    xs.push(S { v: Good { x: 1 } })      // OK: inference fixes T := Good
}
```

A `Display` bound gives E0523 in the same places:

```blink
type Label[T: Display] { v: T }
let l: Label[Bad] = Label { v: Bad { x: 1 } }    // error[MissingDisplayImpl] (E0523), one report, at `Bad`
```

**When a literal does not report.** Each written type reports on its own. A value that must agree with a written type that reports does not report the same failure again. A failing literal does not report when both of these are true:

- **Inference links the literal to a written type.** Any path that inference follows makes a link: a variable or a field with a written type, an assignment, a binder that a written type argument or a written receiver fixes, the return of a generic call, `??`, the start value of a fold, a closure checked against a written function type, `push` or `insert` on a written `List` or `Map`, or a late fill (§3.4 *Under-Determined Types*). These are examples, not a full list. A type that has only the same spelling is not a link.
- **That written type reports the same failure.** The same failure is the same missing impl `X: Tr`: the same type `X` and the same trait `Tr`. It is not the same spelling, and it is not the same declaration. Two types named `Bad` from two modules are two types, so a report for one never covers a literal of the other. A written type that reports nothing, such as `Bad` in `let b: Bad`, covers nothing.

The compiler applies this test when inference for the item ends. So the count does not change with the order of lines, or when a literal moves into a `let`. Every failed bound gets at least one report: a literal is silent only when a report for the same failure is at a written type.

A call puts the signature of the function that it calls into the inference of the caller. So a parameter type or a return type of that function can link a literal, at that call. This is the same rule, not a second one. The body of another item gives no link, and a function that the item does not call gives no link.

In `d`, the annotation is the one cause, so there is one report. For the call `f1(S { v: Bad { x: 1 } })`, the call links the literal to the parameter type of `f1`, and the one report is there. For `g(S { v: Bad { x: 1 } })` with `fn g[V: Tr](s: S[V])`, the written `S[V]` reports nothing, because `g` writes `V: Tr`. The literal and the failed bound on `V` at the call have one cause, so there is one report, at the literal.

```blink
type P[A] { a: A, b: A }
fn k[T](a: T, b: T) -> Int { 0 }
fn id[T](a: T) -> T { a }

fn linked() {
    let mut l: List[S[Bad]] = []                  // E0306 at `Bad`
    l.push(S { v: Bad { x: 1 } })                 // no report: `push` links it to the annotation of `l`
    let n = k[S[Bad]](S { v: Bad { x: 1 } }, S { v: Bad { x: 2 } })
                                                  // one E0306, at `Bad` in `k[S[Bad]]`
    let p: P[S[Bad]] = P { a: S { v: Bad { x: 1 } }, b: S { v: Bad { x: 2 } } }
                                                  // one E0306, at `Bad` in the annotation
    let d2: S[Bad] = id(S { v: Bad { x: 1 } })    // one E0306, at `Bad` in the annotation
    let r = f1(S { v: Bad { x: 1 } })             // no report here: the one report is at `Bad` in `f1`
}

fn late_fill() {
    let mut m = []
    m.push(S { v: Bad { x: 1 } })                 // no report: the late fill links it to `z`
    let z: List[S[Bad]] = m                       // E0306 at `Bad`
}

fn not_linked() {
    let mut l = [S { v: Bad { x: 1 } }]           // E0306 at `S`
    l.push(S { v: Bad { x: 2 } })                 // E0306 at `S`: nobody wrote the type, so each literal reports
    let b: Bad = Bad { x: 1 }                     // OK: `Bad` alone breaks no bound
    let s = S { v: b }                            // E0306 at `S`: `let b: Bad` reports nothing, so it covers nothing
}
```

A written type that inference does not link covers nothing, even when it has the same spelling. `main` does not call `take`, so `take` hides no report, and this program gets five:

```blink
fn take(s: S[Bad]) -> Int { s.v.x }               // E0306 at `Bad`

fn main() {
    let n = k(S { v: Bad { x: 1 } }, S { v: Bad { x: 2 } })   // E0306 at each `S`
    let mut l = [S { v: Bad { x: 1 } }]           // E0306 at `S`
    l.push(S { v: Bad { x: 3 } })                 // E0306 at `S`
}
```

A literal inside a written outer type links through the field type. Nobody writes `S[Bad]` below, but the inner literal of `o` links to `Bad` in `O[Bad]`, and that site reports the same missing impl `Bad: Tr`. In `o2` the written site reports `Bad: Tr2`, which is a different failure, so the inner literal reports too. The report on `S[T]` in `O2` is for `T: Tr`, not `Bad: Tr`, so it does not cover the literal either.

```blink
trait Tr2 { fn n(self) -> Int }
type O[T: Tr] { s: S[T] }                         // OK
type O2[T: Tr2] { s: S[T] }                       // E0306 at `T` in `S[T]` (no implied bounds)

fn nested() {
    let o: O[Bad] = O { s: S { v: Bad { x: 1 } } }       // one E0306, at `Bad` in `O[Bad]`
    let o2: O2[Bad] = O2 { s: S { v: Bad { x: 1 } } }    // E0306 at `Bad` in `O2[Bad]` (no `Bad: Tr2`)
                                                         // and E0306 at the inner `S` (no `Bad: Tr`)
}
```

Two types with the same name are not one type. Below, `take` and the literal both spell `S[Bad]`, but each `Bad` is a different type, and each site reports. Inference never links the two, because they never unify: a call `take(s)` in `main` is a type mismatch (E0300), not a link:

`lib.bl`:

```blink
pub trait Tr { fn m(self) -> Int }
pub type S[T: Tr] { v: T }
pub type Bad { x: Int }
pub fn take(s: S[Bad]) -> Int { s.v.x }     // E0306 at `Bad`: no `lib.Bad: Tr`
```

`main.bl`:

```blink
import lib.{S}
type Bad { x: Int }

fn main() {
    let s = S { v: Bad { x: 1 } }           // E0306 at `S`: no `Bad: Tr` for this `Bad`
}
```

The same rule holds for a `Display` bound and E0523.

A field default is not on this rule. A default is a const expression (§2.14), so it cannot call a method of `Tr`.

**No implied bounds.** A type parameter of a function, an impl, a type or a trait meets the bound of `S` only through a bound that its own binder writes (*No implied bounds*, below). A body gets no method of `Tr` from `S` either:

```blink
fn k1[U](s: S[U]) -> Int { 1 }           // error[TraitBoundNotSatisfied] (E0306) at `U` in `S[U]`
fn k2[U: Tr](s: S[U]) -> Int { 1 }       // OK
type W2[T] { s: S[T] }                   // E0306 at `T`
type W3[T: Tr] { s: S[T] }               // OK
type A2[X: Tr] = S[X]                    // OK
type R[T: Tr] { next: Option[R[T]] }     // OK: R writes T: Tr itself
trait Foo { fn g(self) -> S[Self] }      // E0306 at `Self` until the trait is `trait Foo: Tr`
```

Only code inside the declaration of `S` is under the bound of `S`. The `@invariant` of `type SortedList[T: Ord]` (§3b.2 *Type Invariants with `@invariant`*) may use methods of `Ord` on `T` for this reason. A function that names `SortedList[U]` writes `U: Ord` itself. Whether an `@invariant` body type-checks is a separate matter from this rule, and no example here depends on it.

A function writes the bound on its own binder. The help for a type parameter of the item is a machine-applicable fix (§8.6). It inserts `: Tr` after a bare parameter, or ` + Tr` on a bound list. A function has no `where` clause, so the help offers no `where` item. The binder edit is the first help. A bound on a type should be rare: write it on a type only when the declaration itself needs it, and write it on the function or the `impl` in all other cases.

**An impl header is a written type.**

```blink
trait Q { fn q(self) -> Int }
impl[T] Q for S[T] { fn q(self) -> Int { 1 } }       // E0306 at `T` in `S[T]`, whatever the body does
impl[T: Tr] Q for S[T] { fn q(self) -> Int { 1 } }   // OK
impl Q for S[Bad] { fn q(self) -> Int { 1 } }        // E0306 at `Bad`
```

`@derive` copies the declared bounds. For `@derive(Eq) type D[T: Tr] { v: T }`, the generated impl is `impl[T: Tr + Eq] Eq for D[T]`, so no E0306 points at generated code. This is a bound that the declaration wrote, not an implied bound.

**The diagnostic.** The primary span is the type argument, as written, when the program writes the type. When inference gives the argument, the primary span is the head: `S` in `S { v: Bad { x: 1 } }`, and `E.L` for a variant. The head always exists, also where no single argument has the type (two fields share `T`, or `T` is phantom). Then a `note:` says `T := Bad`. When one field fixed `T`, a secondary label marks that field. Every E0306 on a declared bound carries a `note:` that names the declaration and gives the place of its bound; the `--json` form carries the note too (§8.6). For a type parameter of the enclosing item, the first help is the machine-applicable binder edit. For a concrete type there is no machine-applicable fix, because the compiler cannot write an impl body; the help is to use a type that has the impl, or to write it.

```
error[TraitBoundNotSatisfied]: `U` does not satisfy the Tr bound on type parameter T of S: `U` has no Tr bound
  --> a.bl:7:14
  |
7 | fn f[U](s: S[U]) -> Int { 1 }
  |              ^
  |
  = note: `S` declares `T: Tr` at a.bl:5:8
  = help: write the bound on the binder: `fn f[U: Tr]`
```

```
error[TraitBoundNotSatisfied]: `Bad` does not satisfy the Tr bound on type parameter T of S: it has no impl of Tr
  --> a.bl:9:9
  |
9 | let s = S { v: Bad { x: 1 } }
  |         ^   --------------- `T` is fixed by this field
  |
  = note: T := Bad
  = note: `S` declares `T: Tr` at a.bl:5:8
  = help: use a type that implements Tr, or write `impl Tr for Bad`
```

**The count of reports.** A concrete argument reports at each site, because each site has its own repair: change the type, or write one impl. A literal that inference links to a written type with the same failure is not a site of its own (*When a literal does not report*, above). A type parameter of the enclosing item reports once for each binder and trait, at the first occurrence in source order. One edit to that binder clears every occurrence, and one report states the one fault.

After the compiler reports E0306 for a binder `U` and a trait `Tr`, it checks the rest of that item as if `U: Tr` were written. This is error recovery in a program that is already rejected: the program still fails, no code is generated, and no program becomes valid. The assumption comes only after the error is reported, and it holds only in the item that owns the binder. It shows what the program has left after the repair. An error that the repair does not clear still reports. A concrete argument gets no such recovery, because `impl Tr for Bad` would be a new fact and the repair is not unique.

```blink
fn f[U](a: S[U], b: S[U]) -> S[U] { S { v: a.v } }   // one E0306, at the first `S[U]`
fn d[U](s: S[U]) -> Int { s.v.m() }                  // E0306 at `U`; one error
fn e[U](u: U) -> S[U] { S { v: u } }                 // E0306 at `U`; one error
fn g[U](s: S[U]) -> Int { s.v.nope() }               // E0306, and also the error for `nope`
fn h(s: S[Bad]) -> Int { s.v.m() }                   // E0306 at `Bad`, then UnresolvedMethod (E0505)
```

The count rule is for one compile. It does not promise how many compiles a program needs, and a different repair can show a report that was not visible before. If a repair changes the first `S[U]` to a type with no `U`, the next `S[U]` reports on the next compile. One shape has two reports. The signature has no `S[U]`, so the first error comes from `u.m()`. The E0306 comes later, at the literal, and the recovery starts after that report, so it removes nothing that came before it:

```blink
fn j[U](u: U) -> Int {
    let n = u.m()               // error: `U` has no bound that gives it `m` (a rule outside this section)
    let s = S { v: u }          // error[TraitBoundNotSatisfied] (E0306) at `S`; note: T := U
    n
}
```

#### Bounds on a Trait Declaration

A type parameter of a trait takes bounds in its binder, as a type parameter of a type does: `trait Store[K: Hash]`. The rules there on a failed bound and on implied bounds hold for `Store[X]` as they hold for `S[X]`.

- **In the trait.** Each signature and each default body has the bound. A trait that needs the bound and does not write it is an error in the trait, with no impl and no call: E1400 for a key, E0306 for a type with a bound (E0523 for a `Display` bound).
- **At each use.** The compiler checks the bound at each place where a program writes `Store[X]`: an `impl` header, a bound on a binder, a supertrait clause, the `where` clause of an impl and the head of a qualified call (`(Store[Float] for F).all()`). A failed bound is E0306 at `X`, or E0523 for a `Display` bound.
- **No implied bounds.** `S: Store[K]` does not give `K` the `Hash` bound. The function, impl, type or trait that writes `Store[K]` writes `K: Hash` itself. The fix is machine-applicable at each of these binders.
- **One missing bound, one error.** When a declaration has an E0306 for a missing `Hash` bound on `K`, a key that holds `K` in the same declaration gets no E1400.

```blink pending
trait Bad[K] { fn all(self) -> Map[K, Int] }                 // error[MapKeyNotHashable] (E1400) at `K`: write `trait Bad[K: Hash]`

trait Store[K: Hash] {
    fn all(self) -> Map[K, Int]                              // OK
    fn one(self, k: K) -> Map[K, Int] {                      // OK: the default body has `K: Hash`
        let mut m: Map[K, Int] = Map.new()
        m.insert(k, 1)
        m
    }
}

type Mem[K: Hash] { m: Map[K, Int] }
type Plain[K] { k: K }
type F { x: Int }

impl[K: Hash] Store[K] for Mem[K] { fn all(self) -> Map[K, Int] { self.m } }   // OK
impl[K] Store[K] for Plain[K] { fn all(self) -> Map[K, Int] { Map.new() } }    // error[TraitBoundNotSatisfied] (E0306) at `K` in `Store[K]`, and no E1400: write `impl[K: Hash]`
impl Store[Float] for F { fn all(self) -> Map[Float, Int] { Map.new() } }          // E0306 at `Float` in the header, and E1400 at the key `Float`

fn size[K, S: Store[K]](s: S) -> Int { s.all().len() }            // E0306 at `K` in `Store[K]`, although `size` uses no key
fn size_ok[K: Hash, S: Store[K]](s: S) -> Int { s.all().len() }   // OK
fn flt[S: Store[Float]](s: S) -> Int { 0 }                        // E0306 at `Float`

trait SubStore[K]: Store[K] { }                              // E0306 at `K` in `Store[K]`
trait SubStoreOk[K: Hash]: Store[K] { }                      // OK
trait FltStore: Store[Float] { }                             // E0306 at `Float`
type Cache[K, S: Store[K]] { k: K, s: S }                    // E0306 at `K` in `Store[K]`

trait Len { fn len_of(self) -> Int }
type Box2[S] { s: S }
impl[S] Len for Box2[S] where S: Store[Float] { fn len_of(self) -> Int { 0 } }   // E0306 at `Float`
```

The header check does not depend on what the impl writes. An impl that writes no method, and takes each default body, gets the same error:

```blink pending
trait Keep[K: Hash] {
    fn keep(self, k: K) -> Int {
        let mut m: Map[K, Int] = Map.new()
        m.insert(k, 1)
        m.len()
    }
}

type F { x: Int }
impl Keep[Str] for F { }                // OK
impl Keep[Float] for F { }              // error[TraitBoundNotSatisfied] (E0306) at `Float`
```

The bound can be any trait. `Self` has no binder: its bounds are the trait itself and its supertraits:

```blink pending
trait Tr { fn m(self) -> Int }
type S[T: Tr] { v: T }

trait Foo[X] { fn g(self) -> S[X] }           // error[TraitBoundNotSatisfied] (E0306) at `X`: write `trait Foo[X: Tr]`
trait FooOk[X: Tr] { fn g(self) -> S[X] }     // OK

trait Same { fn m2(self) -> SameBox[Self] }   // OK: in `Same`, `Self` implements `Same`
type SameBox[T: Same] { v: T }

type NoText { x: Int }
trait Show2[X: Display] { fn show2(self, x: X) -> Str { "{x}" } }
impl Show2[NoText] for NoText { }             // error[MissingDisplayImpl] (E0523) at `NoText` in `Show2[NoText]`

trait Group { fn all(self) -> Set[Self] }           // error[MapKeyNotHashable] (E1400) at `Self`: write `trait Group: Hash`
trait GroupOk: Hash { fn all(self) -> Set[Self] }   // OK
trait Two { fn a(self) -> Set[Self]                 // E1400 at `Self`: one error, and the other use is a label
    fn b(self) -> Set[Self] }
trait Own { fn n(self) -> Int {                     // E1400 at `Self` in `Set[Self]`: a default body is under the rule too
    let mut s: Set[Self] = Set.new()
    s.insert(self)
    s.len()
} }
```

A bound on a trait is a duty for each impl and each generic caller, also for those that use no key. Each type that implements `GroupOk` must also have an impl of `Hash` (E0911). So write the bound only when the trait itself needs it. When one method needs it, put that method in a second trait:

```blink pending
trait Items[K] {
    fn count(self) -> Int
    fn first(self) -> Option[K]
}

trait Index[K: Hash]: Items[K] {              // OK: `Items` has no bound
    fn all(self) -> Map[K, Int]
}

type F { x: Float }
impl Items[Float] for F {                     // OK: `Float` needs no `Hash` here
    fn count(self) -> Int { 1 }
    fn first(self) -> Option[Float] { Some(self.x) }
}
```

**The diagnostic.** The E0306 has the `note:` that names the trait and the place of its bound:

```
error[TraitBoundNotSatisfied]: `K` does not satisfy the Hash bound on type parameter K of Store: `K` has no Hash bound
  --> a.bl:3:21
  |
3 | fn size[K, S: Store[K]](s: S) -> Int { s.all().len() }
  |                     ^
  |
  = note: `Store` declares `K: Hash` at a.bl:1:13
  = help: write the bound on the binder: `fn size[K: Hash, S: Store[K]]`
```

**No `where` clause.** A trait has no `where` clause. A bound on `Self` is a supertrait, and a bound on a type parameter goes on its binder. The clause gives one error, at `where`, and its help shows the form to write:

```
error[UnexpectedToken]: a trait has no `where` clause
  --> a.bl:1:11
  |
1 | trait Foo where Self: Hash { fn g(self) -> Int }
  |           ^^^^^
  |
  = help: write the bound as a supertrait: `trait Foo: Hash`
```

For `trait Store[K] where K: Hash`, the help shows `trait Store[K: Hash]`. A condition on another type, such as `where List[K]: Tr`, has no form on a trait, and the help shows the two forms above.

```blink
trait Foo where Self: Hash { fn g(self) -> Int }     // error[UnexpectedToken] at `where`: write `trait Foo: Hash`
```

```blink
trait Store[K] where K: Hash { fn g(self) -> Int }   // error[UnexpectedToken] at `where`: write `trait Store[K: Hash]`
```

#### Associated Types

A trait can declare a type that each impl chooses. `type Out` in the trait is an **associated type**. `type Out = Int` in the impl is its **binding**:

```blink
trait Has {
    type Out
    fn get(self) -> Self.Out
}

type P { n: Int }

impl Has for P {
    type Out = Int
    fn get(self) -> Self.Out { self.n }        // `-> Int` is the same signature
}

fn main() {
    io.println("{P { n: 1 }.get()}")           // prints: 1
}
```

Use an associated type when the impl alone chooses the type: `P` has one impl of `Has`, so it has one `Out`. Use a type parameter of the trait when one type needs the trait at two types (`impl From[Int] for W` and `impl From[Str] for W`), or when a caller must ask for one type (`S: From[Int]`).

**The names.** `Self.Out` and `S.Out` are types. Each is legal in a type position: a signature, an annotation, a type argument. *Where an associated type is not legal* (below) lists the exceptions.

| Written in | Form | The type |
|---|---|---|
| the trait, or a trait that has it as a supertrait | `Self.Out` | abstract: each impl binds it |
| an impl of either trait | `Self.Out` | the binding for the target type, here `Int` |
| a generic function or impl with `S: Has` | `S.Out` | abstract in the body; at a call, the binding of the type that `S` stands for |

```blink pending
trait Has {
    type Out
    fn get(self) -> Self.Out
}

trait Loud: Has {
    fn loud(self) -> Self.Out { self.get() }   // `Out` of the supertrait `Has`
}

type P { n: Int }

impl Has for P {
    type Out = Int
    fn get(self) -> Int { self.n }
}

impl Loud for P {
    fn loud(self) -> Self.Out {                // the binding of `impl Has for P`: `Int`
        let x: Self.Out = self.get()
        x + 1
    }
}

fn take[S: Has](s: S) -> S.Out { s.get() }
fn all[S: Has](xs: List[S]) -> List[S.Out] { xs.map(fn(x) { x.get() }) }

fn main() {
    let n = take(P { n: 1 })                   // `n` is an `Int`
    io.println("{n + 1} {P { n: 1 }.loud()}")  // prints: 2 2
}
```

`S.Out` is found by name: it is the `Out` that a trait in the bounds of `S` declares, or a supertrait of one. The impls of the program do not change the answer. A name that no such trait declares is `error[UnknownType]` (E0507) at the name after the dot:

```blink
trait Has {
    type Out
    fn get(self) -> Self.Out
    fn bad(self) -> Self.Nope                  // error[UnknownType] (E0507) at `Nope`: `Has` declares `Out`
}

fn one[S](s: S) -> S.Out { panic("") }         // error[UnknownType] (E0507) at `Out`: write `[S: Has]`
```

**In a value position.** An associated type is not legal in an expression or a pattern. In an impl body, `Self.Out` there is the same as `P.Out`: a variant of the target type, or a type-scoped constant (§2.12.3). When the target type has neither, it is E0547. In a default body, `Self.Out` in a value position is E0570 (*The `Self` Type*). So a variant that has the name of the associated type has one meaning in each position:

```blink
trait Has {
    type Out
    fn get(self) -> Self.Out
}

type E { Out, Other }

impl Has for E {
    type Out = Int
    fn get(self) -> Self.Out {                 // the type `Int`
        match self {
            Self.Out => 1                      // the variant `E.Out`
            Self.Other => 2
        }
    }
}
```

```blink
trait Has {
    type Out
    fn get(self) -> Self.Out
    fn again(self) -> Self.Out
}

type P { n: Int }
type Q { w: Int }
fn Q.make() -> Q { Q { w: 1 } }

impl Has for P {
    type Out = Q
    fn get(self) -> Self.Out {
        Self.Out { w: 2 }                      // error[NoSuchVariant] (E0547): write `Q { w: 2 }`
    }
    fn again(self) -> Self.Out { Self.Out.make() }   // E0547 at `Self.Out`: write `Q.make()`
}
```

The message says that `Out` is an associated type and not a variant. A constant `P.Out` is a value, so this program has no error:

```blink pending
trait Has {
    type Out
    fn get(self) -> Self.Out
}

type P { n: Int }
const P.Out = 5

impl Has for P {
    type Out = Int
    fn get(self) -> Self.Out { Self.Out }      // the type `Int`, then the constant 5
}
```

**Bindings.** The right side of a binding is any type. It can name another binding of the impl, in any order. It is an alias, so a cycle is `error[CyclicTypeAlias]` (E0327), with the span, the note and the one-error rule of §3.4 *Newtypes*. The error does not need a use, and no method of the impl gets a second error because of it:

```blink pending
trait Two {
    type A
    type B
    fn a(self) -> Self.A
}

type P { n: Int }
type Q { n: Int }
type R { n: Int }

impl Two for P {
    type A = List[Self.B]                      // OK: `List[Int]`
    type B = Int
    fn a(self) -> Self.A { [self.n] }
}

impl Two for Q {
    type A = List[Self.B]                      // error[CyclicTypeAlias] (E0327) at `Self.B`: `A` names `B`
    type B = List[Self.A]
    fn a(self) -> Self.A { [] }                // no second error
}

impl Two for R {
    type A = Self.A                            // E0327 at `Self.A`: `A` names `A`
    type B = Nope                              // error[UnknownType] (E0507) at `Nope`, once
    fn a(self) -> Self.A { self.a() }
}
```

**The impl binds each name once.** A type and a method are both members of a trait, and the same three errors cover both. The message says which kind it is.

- The impl leaves out a member: `error[TraitContractMissingMember]` (E0900) at the trait name in the header. One error lists every missing name. When the signature of a method shows the type, the help writes the binding. A method gets no second error because a binding is missing.
- The impl has a member that the trait does not declare: `error[TraitContractExtraMember]` (E0905) at the name.
- An impl or a trait has one name twice: `error[DuplicateMember]` at the second one.

```blink pending
trait Has {
    type Out
    fn get(self) -> Self.Out
}
trait Loud: Has { fn loud(self) -> Str { "loud" } }

type A { n: Int }
type B { n: Int }
type C { n: Int }

impl Has for A {                               // error[TraitContractMissingMember] (E0900) at `Has`:
    fn get(self) -> Int { self.n }             //   associated type `Out`; help: add `type Out = Int`
}

impl Has for B {
    type Out = Int
    type Extra = Str                           // error[TraitContractExtraMember] (E0905) at `Extra`
    fn get(self) -> Int { self.n }
}
impl Loud for B {
    type Out = Int                             // E0905 at `Out`: help: bind it in `impl Has for B`
}

impl Has for C {
    type Out = Int
    type Out = Str                             // error[DuplicateMember] at the second `Out`
    fn get(self) -> Int { self.n }
    fn get(self) -> Int { 0 }                  // error[DuplicateMember] at the second `get`
}

trait Pair {
    type K
    type V
}
impl Pair for A { }                            // one E0900 at `Pair`: `K` and `V`
trait Twice {
    type K
    type K                                     // error[DuplicateMember] at the second `K`
}
```

**A bound on an associated type.** `type Out: Display` in the trait puts a duty on each impl. The compiler checks it once, at the bound type of the binding. A failed bound is E0523 for `Display` and E0306 for every other trait. That includes `Hash`: a binding is not a key, so it is E0306 and not E1400. A generic body can then use the bound, and its caller writes nothing:

```blink pending
trait Has {
    type Out: Display
    fn get(self) -> Self.Out
}

type P { n: Int }
type Secret { n: Int }

impl Has for P {
    type Out = Int                             // OK: `Int` has `Display`
    fn get(self) -> Int { self.n }
}

impl Has for Secret {
    type Out = Secret                          // error[MissingDisplayImpl] (E0523) at `Secret`
    fn get(self) -> Secret { self }
}

fn show[S: Has](s: S) -> Str { "{s.get()}" }   // OK: `S.Out` has `Display`

trait Keyed {
    type K: Hash
    fn key(self) -> Self.K
}
impl Keyed for P {
    type K = Float                             // error[TraitBoundNotSatisfied] (E0306) at `Float`
    fn key(self) -> Float { 1.0 }
}

trait Table {
    type K: Hash
    type V
    fn all(self) -> Map[Self.K, Self.V]        // OK: `K` has `Hash`
    fn back(self) -> Map[Self.V, Self.K]       // error[MapKeyNotHashable] (E1400) at `Self.V`: write `type V: Hash`
}
```

A bound is a duty for every impl, so write it only when the trait needs it. When one impl needs it, put it in the `where` clause of that impl. This also works for a trait of another package:

```blink pending
trait Has {
    type Out
    fn get(self) -> Self.Out
}

type Box[T] { v: T }

impl[T: Has] Display for Box[T] where T.Out: Display {
    fn fmt(self, mut sb: StringBuilder) { sb.write("[{self.v.get()}]") }
}
```

**In a bound and in a trait header.** `S.Out` is legal inside a bound of the same signature, on another type parameter or on `S`. It is also legal in a trait with a bounded type parameter, and in a supertrait clause:

```blink pending
trait Has {
    type Out
    fn get(self) -> Self.Out
}
trait Sink[T] { fn put(self, t: T) -> Int }

fn conv[S: Has, T: From[S.Out]](s: S) -> T { T.from(s.get()) }   // OK
fn both[S: Has + Sink[S.Out]](s: S) -> Int { s.put(s.get()) }    // OK: `Has` declares `Out`

trait Reads[S: Has] { fn read(self, s: S) -> S.Out }             // OK
trait Fed[S: Has]: Sink[S.Out] { }                               // OK
trait Echo: Has + Sink[Self.Out] { }                             // OK: `Has` declares `Out`
trait Cell: Sink[Self.Item] { type Item }                        // OK: `Cell` declares `Item`

type P { n: Int }
impl Cell for P { type Item = Int }                              // error[MissingSupertraitImpl] (E0911): `P` has no `Sink[Int]`
```

The message of the last error shows the bound type, `Sink[Int]`, with a note at the binding.

The compiler must find the binding of `Out` before it knows `S.Out`. When the only trait that declares `Out` takes `S.Out` as its argument, the type reads itself. That is an error, also when it goes through a second type parameter. One cycle gives one error, at its first associated type in the source, and a note names the rest:

```blink pending
trait Loop[T] {
    type Out
    fn next(self, t: T) -> Int
}

fn own[S: Loop[S.Out]](s: S) -> Int { 1 }                        // error[AssociatedTypeNotAllowed] at `S.Out`
fn two[S: Loop[T.Out], T: Loop[S.Out]](s: S, t: T) -> Int { 1 }  // error[AssociatedTypeNotAllowed] at `T.Out`; note: `S.Out`
```

**One name from two traits.** When two traits of a header or of a bound each declare `Out`, the header is legal, but the name has two sources. To write it is `error[AmbiguousAssociatedType]` at that place, with a note at each declaration. The order of the traits does not matter. A value needs no written type, so `let x = self.src()` stays legal:

```blink pending
trait Src {
    type Out
    fn src(self) -> Self.Out
}
trait Dst {
    type Out
    fn dst(self) -> Self.Out
}

trait B: Src + Dst {                           // OK
    fn d(self) -> Self.Out { self.src() }      // error[AmbiguousAssociatedType] at `Self.Out`: of `Src` or of `Dst`
    fn e(self) -> Int {
        let x = self.src()                     // OK: the `Out` of `Src`
        1
    }
}

fn f[S: Src + Dst](s: S) -> S.Out { s.src() }  // error[AmbiguousAssociatedType] at `S.Out`

type A { n: Int }
impl Src for A {
    type Out = Int
    fn src(self) -> Self.Out { 7 }
}
impl Dst for A {
    type Out = Str
    fn dst(self) -> Self.Out { "q" }
}
impl B for A {
    fn e(self) -> Self.Out { 2 }               // error[AmbiguousAssociatedType] at `Self.Out`: write `Int`
}
```

The repair is a trait in the middle that has only one of the two as its supertrait. The help prints it with the names of the program:

```blink
trait Src {
    type Out
    fn src(self) -> Self.Out
}
trait Dst {
    type Out
    fn dst(self) -> Self.Out
}

trait SrcD: Src { fn d(self) -> Self.Out { self.src() } }  // one source: `Src`
trait B: SrcD + Dst { }

type A { n: Int }
impl Src for A {
    type Out = Int
    fn src(self) -> Self.Out { 7 }
}
impl Dst for A {
    type Out = Str
    fn dst(self) -> Self.Out { "q" }
}
impl SrcD for A { }
impl B for A { }

fn main() {
    io.println("{A { n: 1 }.d()}")                         // prints: 7
}
```

There is no form that names one of two sources. `(Src for Self).Out` is not a type: a parenthesized head is legal only before a call (§3c.4 *Impl-Qualified Calls*). So one signature cannot name both types.

One trait with two argument lists is two sources, because the impl of `C[Int]` and the impl of `C[Str]` each bind `Out`. One declaration that arrives by two paths is one source:

```blink pending
trait C[T] {
    type Out
    fn c(self, t: T) -> Self.Out
}
trait Both: C[Int] + C[Str] {
    fn d(self) -> Self.Out { self.c(1) }   // error[AmbiguousAssociatedType] at `Self.Out`: of `C[Int]` or of `C[Str]`
}

trait Has {
    type Out
    fn get(self) -> Self.Out
}
trait L: Has { }
trait R: Has { }
trait Join: L + R {
    fn d(self) -> Self.Out { self.get() }  // OK: `Has` declares `Out`, once
}
```

A trait cannot declare again an associated type that a supertrait has. That is `error[DuplicateMember]`, with a note at the supertrait, as a second method is E0733. With the new line, `Self.Out` would have two sources, and no signature could name either one. The name `Self.Out` gives no second error:

```blink pending
trait Has {
    type Out
    fn get(self) -> Self.Out
}
trait Sub1: Has {
    type Out                // error[DuplicateMember] at `Out`: delete this line; `Sub1` has the `Out` of `Has`
    fn b(self) -> Self.Out  // no second error
}
```

When a message prints one of two types with the same name, it also gives the source:

```blink
trait Src {
    type Out
    fn src(self) -> Self.Out
}
trait Dst {
    type Out
    fn dst(self) -> Self.Out
}

fn g[S: Src + Dst](s: S) -> Int {
    let mut x = s.src()
    x = s.dst()  // error[TypeError]: expected the `Out` of `Src`, found the `Out` of `Dst`
    1
}
```

**Where an associated type is not legal.** `error[AssociatedTypeNotAllowed]` says that the associated type exists and that the place does not take one. These limits make each expansion of a type end. The bound that reads itself (above) is one such place. The others are here, each with the form that the help gives:

| Place | Error at | Write |
|---|---|---|
| a second step, `S.Out.Out` | the second `Out` | a second function that has a type parameter for the inner type |
| a type declaration, `type B[S: Has] { x: S.Out }` | `S.Out` | `type B[O] { x: O }`, and `B[S.Out]` in a function |
| a type alias, `type O[S: Has] = S.Out` | `S.Out` | `S.Out` at each place that needs it |
| a binding, when the target is the type parameter alone | `T.Out` | a target that holds the parameter, such as `Box[T]` |
| an impl header, `impl[T: Has] Sink[T.Out] for Box[T]` | `T.Out` | one impl for each type, such as `impl Sink[Int] for Box[P]` |

```blink pending
trait Has {
    type Out
    fn get(self) -> Self.Out
}
trait Conv[T] {
    type O
    fn conv(self) -> Int
}
trait Sink[T] { fn put(self, t: T) -> Int }

type Box[T] { v: T }

impl[T: Has] Has for Box[T] {
    type Out = List[T.Out]                     // OK: `T` is a part of the target `Box[T]`
    fn get(self) -> Self.Out { [self.v.get()] }
}

impl[T: Has] Conv[T] for T {
    type O = T.Out                             // error[AssociatedTypeNotAllowed] at `T.Out`: the target is `T`
    fn conv(self) -> Int { 1 }
}

impl[T: Has] Sink[T.Out] for Box[T] {          // error[AssociatedTypeNotAllowed] at `T.Out`
    fn put(self, t: T.Out) -> Int { 1 }
}

type Pair[S: Has] { s: S, x: S.Out }           // error[AssociatedTypeNotAllowed] at `S.Out`: write `type Pair[S, O] { s: S, x: O }`
type O[S: Has] = S.Out                         // error[AssociatedTypeNotAllowed] at `S.Out`
```

Only a written second step is an error. A value can have such a type by inference, and a message prints it as `S.Out.Out`:

```blink pending
trait Has {
    type Out: Has
    fn get(self) -> Self.Out
}

fn deep[S: Has](s: S) -> Int {
    let y = s.get().get()                      // OK: no annotation
    1
}

fn wrong[S: Has](s: S) -> S.Out.Out {          // error[AssociatedTypeNotAllowed] at the second `Out`
    s.get().get()
}
```

**`S.Out` does not fix `S`.** Many types can bind `Out = Int`, so a value of type `S.Out` does not tell what `S` is. The caller writes the type argument:

```blink pending
trait Has {
    type Out
    fn get(self) -> Self.Out
}

type P { n: Int }
impl Has for P {
    type Out = Int
    fn get(self) -> Int { self.n }
}

fn mk[S: Has](x: S.Out) -> Int { 1 }

fn main() {
    let a = mk[P](3)                           // OK
    let b = mk(3)                              // error[CannotInferType] (E0301): write `mk[P](3)`
}
```

**Forms that Blink does not have.** Each is an error, and its help gives the form to write:

| Form | Error | Write |
|---|---|---|
| a bound that fixes the type, `S: Has[Out = Int]` | `UnexpectedToken` (E1100) at `=` | a type parameter of the trait: `trait Has[O]`, `S: Has[Int]` |
| the associated type of a concrete type, `P.Out` | `UnknownType` (E0507) at `Out` | the type: `Int` |
| a default, `type Out = Int` in a trait | E1100 at `=` | the binding in each impl |
| type parameters on it, `type Out[T]` | E1100 at `[` | a type parameter of the trait |

```blink
trait Dflt { type Out = Int }                    // error[UnexpectedToken] at `=`
trait Many { type Out[T] }                       // error[UnexpectedToken] at `[`
```

```blink pending
trait Has {
    type Out
    fn get(self) -> Self.Out
}
fn f[S: Has[Out = Int]](s: S) -> Int { 1 }       // error[UnexpectedToken] at `=`, and no other error
```

```blink
trait Has {
    type Out
    fn get(self) -> Self.Out
}
type P { n: Int }
impl Has for P {
    type Out = Int
    fn get(self) -> Int { self.n }
}
fn g(p: P) -> P.Out { p.get() }                  // error[UnknownType] (E0507) at `Out`: write `Int`
```

**An unknown trait name.** A name in a trait position that nothing declares is `error[UnknownTrait]`, once, at the name. This covers an impl header, a bound, a supertrait clause and a `where` item. The help offers a near trait name or an import, and never a type:

```blink pending
trait Has { fn get(self) -> Int }
type P { n: Int }

impl Hass for P { fn get(self) -> Int { self.n } }   // error[UnknownTrait] at `Hass`: write `Has`
fn f[T: Nope](x: T) -> Int { 1 }                     // error[UnknownTrait] at `Nope`
trait Wide: Nope { }                                 // error[UnknownTrait] at `Nope`

type Box[T] { v: T }
impl[T] Has for Box[T] where T: Nope { fn get(self) -> Int { 1 } }   // error[UnknownTrait] at `Nope`
```

Other places keep their errors: a type name in a trait position is E0740, an unknown name in a type position or at the head of a qualified call `(Nope for P).m()` is E0507, and an unknown name in `@derive(..)` is E1402.

#### After an Error in an Impl Header

An impl header can have an error that hides a part of its trait or its target from the compiler. Examples are a refused `Self` (*The `Self` Type*), a name that does not resolve, a name of the wrong kind and an alias that has the poison type (§3.4). The compiler then drops the impl, and a use can miss it. One rule covers each such header, whatever its error is:

**A missing impl or a missing method gets no error when a dropped impl could be the one that is missing.** The compiler does not guess which name the author wanted. It looks only at the parts of the header that it knows. The code of the error at the use plays no role: a missing `Display` impl in `"{p}"` (E0523) and a missing supertrait impl (E0911) are missing impls, as E0306 is.

| Header | Known | No error for |
|---|---|---|
| `impl Tr for Pont` | the trait | a missing impl of `Tr`, for each type; a missing method that `Tr` declares, on each type |
| `impl Tr for List[Pont]` | the trait, and that the target is a list | the same, for lists only |
| `impl From[Pont] for Point` | the trait, except its argument, and the target | a missing impl of `From`, with any argument, for `Point` |
| `impl Trr for Point` | the target | a missing impl of any trait, for `Point`; a missing method on `Point` that the body of the impl or a trait of the program declares |
| `impl Self for Self` | nothing | a missing impl of any trait, for each type; a missing method that the body of the impl or a trait of the program declares, on each type |
| `impl gone.Tr for Point`, where the import of `gone` failed | the target | a missing impl of any trait, for `Point`; each missing method on `Point`, because the methods of `gone.Tr` are not known |

A trait of the program is a trait in a file that the build loads, the prelude included. A trait declares its default methods too, so a missing default method gets no error either.

An error in a bound or in the `where` clause of an impl hides neither the trait nor the target. The compiler keeps such an impl, so a use does not miss it.

These examples use the trait `Tr`, the type `Point` and the function `f`. Here the trait is known, and the target is not:

```blink pending
trait Tr { fn m(self) -> Int }
trait Named: Tr { fn name(self) -> Str }
type Point { x: Int }
fn f[U: Tr](u: U) -> Int { u.m() }

impl Tr for Self { fn m(self) -> Int { 1 } }           // error[SelfOutsideTraitOrImpl] (E0569): write `impl Tr for Point`
impl Named for Point { fn name(self) -> Str { "p" } }  // no E0911: the missing impl of `Tr` can be the dropped one

fn main() {
    let a = Point { x: 1 }.m()                         // no error
    let b = f(Point { x: 1 })                          // no error
    let c = Tr.m(Point { x: 1 })                       // no error
    let d = f(3)                                       // no error in this run: the target can be `Int`
    let e = Point { x: 1 }.name()                      // OK: the impl of `Named` stays
    let g = Tr.m(Point { x: 1 }, 1)                    // error[TypeError] (E0300): `m` takes no argument after `self`
}
```

The impl causes only the header error. The second error is a fault of the call, and it stays when the header is right. The author writes `impl Tr for Point`, and the next run reports `f(3)` as E0306, because `Int` has no impl of `Tr`.

Here the target is known, and the trait is not. A miss on another type is an error now:

```blink pending
trait Tr {
    fn m(self) -> Int
    fn twice(self) -> Int { self.m() * 2 }
}
type Point { x: Int }
fn f[U: Tr](u: U) -> Int { u.m() }

impl Trr for Point { fn m(self) -> Int { 1 } }         // error[UnknownTrait]: write `Tr`

fn main() {
    let a = Point { x: 1 }.m()                         // no error: the body of the impl has `m`
    let b = Point { x: 1 }.twice()                     // no error: `Tr` declares `twice`
    let c = f(Point { x: 1 })                          // no error
    let d = f(3)                                       // error[TraitBoundNotSatisfied] (E0306): the impl is for `Point`
}
```

A header can hide a part of the target. The rest of the target still counts:

```blink pending
trait Tr { fn m(self) -> Int }
type Point { x: Int }
fn f[U: Tr](u: U) -> Int { u.m() }

impl Tr for List[Pont] { fn m(self) -> Int { 1 } }     // error[UnknownType] (E0507): write `Point`

fn main() {
    let a = f([Point { x: 1 }])                        // no error
    let b = f(3)                                       // error[TraitBoundNotSatisfied] (E0306): the impl is for a list
}
```

**Other errors stay.** The rule covers only a missing impl and a missing method. An undefined name, a wrong argument count, a missing effect and a missing field are errors in the same run. So is a method that no trait of the program and no body of a dropped impl declares, because no repair of the header gives it. The one exception is a trait of a failed import, as in the table:

```blink
trait Tr { fn m(self) -> Int }
type Point { x: Int }

impl Tr for Self { fn m(self) -> Int { 1 } }           // error[SelfOutsideTraitOrImpl] (E0569)

fn main() {
    let a = Point { x: 1 }.m() + nope                  // error[UndefinedVariable] (E0506) at `nope` only
    let b = Point { x: 1 }.zzz()                       // error[UnresolvedMethod] (E0505): no trait has `zzz`
}
```

A wrong argument count is an error also when the trait is not known. The body of the impl shows a count, and an impl method has the count of its trait method. So a call that the body and each trait refuse is wrong for every name in the header:

```blink pending
trait Pair { fn both(self, a: Int) -> Int }
type Point { x: Int }

impl Trr for Point {                                   // error[UnknownTrait]
    fn m(self) -> Int { 1 }
    fn both(self) -> Int { 2 }
}

fn main() {
    let a = Point { x: 1 }.m(1, 2)                     // error[TypeError] (E0300): `m` takes no argument after `self`
    let b = Point { x: 1 }.both()                      // no error: the body has this count
    let c = Point { x: 1 }.both(1)                     // no error: the trait `Pair` has this count
}
```

The compiler reports the count only when the body of the impl and each trait of the program with that method refuse it. The error points at the method in the body as the source of the count. If the body does not have the method, the call is held back.

**The type of the use.** An expression whose error is held back has the poison type (§6.3.5), also when the trait or the called function declares the result:

```blink pending
trait Tr { fn m(self) -> Int }
type Point { x: Int }
fn f[U: Tr](u: U) -> Int { u.m() }

impl Tr for Self { fn m(self) -> Int { 1 } }           // error[SelfOutsideTraitOrImpl] (E0569)

fn main() {
    let s: Str = Point { x: 1 }.m()                    // no error in this run; E0300 after the repair of the header
    let t: Str = f(Point { x: 1 })                     // the same
}
```

**The note.** The compiler holds an error back only when it prints the error that made it drop the impl. That error then has a note, because the use can be in another file and does not name the impl:

```
error[SelfOutsideTraitOrImpl]: `Self` in an impl header
 --> shapes.bl:5:13
  |
5 | impl Tr for Self {
  |             ^^^^ an impl header names its type, so `Self` is not bound here
  |
  = help: write the type: `impl Tr for Point`
  = note: uses that may need this impl were not checked; the first is main.bl:12
```

- The note says "may need", and it gives no count.
- It names the first use whose error was held back, in the byte order of the package-relative path and then by the position in the file.
- If a use can miss two dropped impls, the error of each header has the note.
- If no error was held back, there is no note.
- If the header has no error of its own, the note is on the error that made the compiler drop the impl. Here that is the error at `Missing`:

```blink pending
trait Show { fn show(self) -> Int }
type Pt = Missing                                      // error[UnknownType] (E0507), with the note
impl Show for Pt { fn show(self) -> Int { 1 } }        // no error here: `Pt` has the poison type

fn main() {
    let n = 3.show()                                   // no error in this run
}
```

- The note comes after the help, because the repair of the header comes first. In `--json` it is a note of the same diagnostic, not a second one.

#### Why Traits Over Inheritance

Inheritance creates vertical hierarchies. Understanding a method call requires traversing the class tree upward through potentially dozens of files. This is anti-locality at its worst -- a single method dispatch can depend on code scattered across an entire codebase.

Traits are horizontal. Each `impl` block is self-contained. To understand what `Display` does for `Color`, you read one block. No parent classes, no `super` calls, no method resolution order, no fragile base class problem, no diamond inheritance.

For AI, this is critical. An AI generating a trait impl needs context from two places: the trait declaration and the type definition. Not the entire class hierarchy. Two files, not fifteen.

Traits also support retroactive implementation -- you can implement a trait for a type you didn't define (subject to coherence rules). This enables extending types with new behavior without modifying their source, which is impossible with class inheritance.

#### Trait Coherence

Coherence guarantees that for any (Trait, Type) pair, at most one implementation exists in the entire program. This invariant is essential -- trait dispatch must be deterministic.

Three rules enforce coherence: the orphan rule, the overlap rule, and the impl placement rule.

#### Orphan Rule

`impl Trait for Type` is allowed in module M if and only if **M's package defines Trait or M's package defines Type** (or both). A third-party package cannot implement a trait from package X for a type from package Y.

```blink
// OK: auth package defines AuthError, From is from prelude (compiler-known)
impl From[IOError] for AuthError {
    fn from(e: IOError) -> AuthError { AuthError.IO(e) }
}

// OK: json package defines Serializable and provides impls for built-in types
impl Serializable for Str {
    fn serialize(self) -> JsonValue { JsonValue.Str(self) }
}

// COMPILE ERROR: neither Display nor HttpResponse belong to this package
impl Display for HttpResponse {
    fn display(self) -> Str { "{self.status}" }
}
```

```
error[OrphanImpl]: orphan impl
 --> myapp/formatting.bl:3:1
  |
3 | impl Display for HttpResponse {
  | ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ neither `Display` nor `HttpResponse` is defined in this package
  |
  = note: impl must be in the package that defines the trait or the type
  = help: define a newtype wrapper, or add this impl to the `http` package
```

The workaround for the orphan restriction is the **newtype pattern** (§3.4 *Newtypes*) -- wrap the foreign type in a local struct:

```blink
type MyResponse {
    inner: HttpResponse
}

impl Display for MyResponse {
    fn display(self) -> Str { "{self.inner.status}" }
}
```

**Why strict orphan rules.** Without them, two packages could independently define `impl Display for HttpResponse`, and any program importing both would have two conflicting impls with no way to choose. This is Haskell's orphan instance problem -- widely considered a design mistake. Strict orphan rules make coherence a syntactic property (package ownership) rather than a whole-program analysis, keeping compilation fast and errors local.

For compiler-known traits (`Eq`, `Hash`, `Display`, `From[T]`, etc.), the compiler is considered the "defining package." Any user package can implement compiler-known traits for its own types. `@derive` generates impls in the type's defining module, which trivially satisfies the orphan rule. A type alias is not a defining declaration, so `@derive` on an alias is E1110 (§11.1 *Annotations on a Type Alias*).

#### No Impl Overlap

If two impls could both match a given type, the compiler rejects the program. There is no specialization -- no "more specific impl wins" rule.

```blink
trait Render {
    fn render(self) -> Str
}

// OK: impl for any List[T] where T has Display
impl Render for List[T] where T: Display {
    fn render(self) -> Str {
        self.into_iter().map(fn(x) { x.display() }).collect()
    }
}

// COMPILE ERROR: overlaps with List[T] where T: Display
// (Int implements Display, so List[Int] matches both)
impl Render for List[Int] {
    fn render(self) -> Str {
        "int list of {self.len()}"
    }
}
```

```
error[OverlappingImpls]: overlapping impls
 --> render.bl:12:1
  |
5 | impl Render for List[T] where T: Display {
  | ------------------------------------------ first impl
  ...
12| impl Render for List[Int] {
  | ^^^^^^^^^^^^^^^^^^^^^^^^^^ overlaps: `List[Int]` matches both impls
  |
  = note: Blink does not support specialization
  = help: use a newtype wrapper or restructure with a helper trait
```

**Why no specialization.** Specialization requires a partial ordering on impls and interacts with type inference in subtle, unsound ways. Rust has kept specialization unstable for over a decade due to repeated soundness holes. Without specialization, adding a new impl to a library can never silently change which impl is selected for existing code -- it can only cause a new overlap error, which is loud and fixable. Each (Trait, Type) pair has exactly one impl.

**Workarounds for specialized behavior:** Use a helper trait to dispatch on the element type, or use the newtype pattern to create a distinct type with its own impl.

#### Impl Placement

The impl placement rule follows from the orphan rule: `impl Trait for Type` must live in a module belonging to the package that defines `Trait` or the package that defines `Type`. Within that package, any module is acceptable -- the impl does not need to be in the same file as the type or trait declaration.

```blink
// Package: myapp

// src/models.bl — defines User
pub type User {
    name: Str
    email: Str
    age: Int
}

// src/formatting.bl — impl in same package as User, different file
import models.{User}

impl Display for User {
    fn display(self) -> Str {
        "{self.name} ({self.email})"
    }
}
```

This is valid because `User` is defined in `myapp` and the impl is also in `myapp`. Intra-package module references are allowed (§10.5).

A header may name the type or the trait with a module qualifier (§10.1 *Qualified Access*). This impl is the same impl, and the orphan rule tests the same type:

```blink
// src/formatting.bl
import models

impl Display for models.User {
    fn display(self) -> Str {
        "{self.name} ({self.email})"
    }
}
```

**Impl visibility.** No syntax imports an impl. For a method call `x.foo()` where `x: T`, two rules give the candidate impls:

1. **An impl in `T`'s package goes with the value.** An impl that lives in the package that defines `T` is a candidate at every call site where its trait is visible. The file does not import `T`, the trait, or any module for it. How the code got the value does not matter: a factory call, a field, a closure parameter and a generic return all give the same methods.
2. **Any other impl needs its trait in scope.** An impl that lives only in the trait's package is a candidate when the trait is in scope at the call site. A trait is in scope when the module declares it, when a selective import binds its name (`import ext.{Extra}`), when the prelude gives it (§10.6), or when it bounds the receiver's type parameter. A whole-module import (`import ext`) does not put the traits of `ext` in scope for method calls. The call `x.zap()` uses `zap` as a bare name, and only a selection binds a bare name (§10.1 *Qualified Access*). The qualified call `ext.Extra.zap(x)` works with `import ext`.

A trait is **visible** at a call site when the file can name it: the module declares it, or it is `pub` in a module the file can import (§10.2). Rule 1 applies only to a visible trait, so a private helper trait in `T`'s package gives `T` no methods outside the module that declares it. A bound counts as a trait in scope, so a generic body calls the methods of its bounds (§3c.4 *Resolution is fixed where the call is checked*).

```blink
// Package clockm, src/clockm.bl
pub type Ctl { ms: Int }

pub trait CtlOps {
    fn advance(self, ms: Int) -> Ctl
}

impl CtlOps for Ctl {
    fn advance(self, ms: Int) -> Ctl { Ctl { ms: self.ms + ms } }
}

pub fn make() -> Ctl { Ctl { ms: 0 } }

// Package ext, src/ext.bl. It depends on clockm.
import clockm.{Ctl}

pub trait Extra {
    fn zap(self) -> Int
}

impl Extra for Ctl {
    fn zap(self) -> Int { self.ms * 2 }
}

// Package app. It depends on clockm and ext.
import clockm.{make}
import ext.{Extra}

fn run() -> Int {
    let c = make().advance(10)    // OK: the CtlOps impl lives in Ctl's package
    c.zap()                       // OK: the selective import puts Extra in scope
}
```

With `import ext` in place of `import ext.{Extra}`, `c.zap()` is E0505. The error says that `import ext` does not bring trait methods into method-call scope, and its fix changes the line to `import ext.{Extra}` (§3c.4 *Trait Method Lookup*).

**An impl header does not put its trait in scope.** Naming a trait in an impl header, bare or qualified, does not put it in scope. An impl body gets no special treatment (§3c.4 *Built-in Type Method Dispatch*). In `impl lib.Tr for ext.Pt` with `import lib`, a call `self.other()` to another method of `Tr` is E0505, the same as in any other function. To repair it, select the trait with `import lib.{Tr}`, or write the qualified call `lib.Tr.other(self)`.

The impls in `T`'s package are fixed by the contents of that package, at the version the build uses. They never depend on which modules the build loaded. An import in another file, or a module that some dependency loads, adds no candidates to this file. The same holds for rule 2: only this file's own declarations and imports put a trait in scope.

**A type's package may grow.** A release of `T`'s package can add an impl whose method name is the same as a method of a trait that a caller imports. The caller's unqualified calls with that name then become E0522, with no change to the caller's file. This is a breaking change for the package that adds the impl, and the E0522 help gives the qualified call for each owner. The program never changes what it does without a diagnostic.

**Why the type's package.** The code that a reader expects to work does work: a value from `udp_bind(addr)?` has the socket methods, and the file imports only `udp_bind`. A call's methods depend on two things: the receiver's type and this file's text. The package is also the unit of the orphan rule, so a library can move an impl from one of its files to another and no caller changes. An impl from another package is an extension, and the file opts in to it by name, as with extension methods in Kotlin and C#. Because a whole-module import does not enable method calls, each import shows its effect in the file text: a file that has `import ext` and no `ext.` does not use that import.

---

#### Polymorphic Trait Implementations

A polymorphic impl is parameterized over one or more type variables and may apply to a generic builtin type or to a user-defined generic type. The canonical form:

```blink
trait Render {
    fn render(self, mut sb: StringBuilder)
}

impl[T] Render for List[T] where T: Display {
    fn render(self, mut sb: StringBuilder) {
        sb.write("[")
        let mut first = true
        for item in self {
            if !first { sb.write(", ") }
            item.fmt(sb)
            first = false
        }
        sb.write("]")
    }
}
```

The `[T]` after `impl` introduces the type parameter; the `where` clause states the bounds it must satisfy.

**An impl binder must occur in the impl header's type positions.** A type parameter declared after `impl` must appear in the trait's type arguments, in the receiver's type arguments, or both. A binder appearing in neither is rejected at the declaration with `error[ImplBinderUnused]` (E0909):

```blink
impl[T] Show for IntBox { ... }          // E0909 -- T appears in neither the trait nor the receiver
impl[T] Convert[T] for IntBox { ... }    // OK -- T binds the trait's type argument
impl[T] Show for Box[T] { ... }          // OK -- T binds the receiver's type argument
```

**A `where`-clause bound does not rescue an impl binder.** `impl[T] Show for IntBox where T: Display` is still E0909. A bound *constrains* a type parameter; it does not *determine* one. An impl is selected by matching the trait and the receiver, so the header's type positions are the only places a selection could ever fix what `T` stands for — a binder absent from both is unfillable no matter how it is bounded.

This is the mirror image of the W0604 gate (§3.4 *Explicit Type Application*), and the two are consistent rather than contradictory. There, a bound *is* an occurrence, because a generic function's binder can be supplied by an explicit type argument and the bound decides which arguments are accepted. Here there is no supply site at all: impl selection admits no type-argument list, so no use site could ever repair the declaration. That distinction — between *constraining* a type parameter and *determining* it — is what makes a declaration-site **error** the right severity for an impl binder and a **warning** the right severity for a function binder. A declaration is rejected outright only when no use site could ever repair it; where a use site can, the diagnostic goes to the use site and the declaration gets a lint.

**An impl proves each supertrait under its own bounds.** An impl of a trait with supertraits (`Ord: Eq`, `Hash: Eq`) must show that its receiver type implements each supertrait. The impl may use only the bounds it writes, in the binder or in a `where` clause, and the supertraits of those bounds: `T: Ord` gives `T: Eq`. An impl that cannot show a supertrait is `error[MissingSupertraitImpl]` (E0911) at the impl header. A concrete impl is the case with no binder. The check runs once, at the impl. No use site checks it again. If the missing supertrait impl can be one that the compiler dropped, there is no E0911 (*After an Error in an Impl Header*).

```blink
type H[T] { v: T }

impl[T: Eq] Eq for H[T] { fn eq(self, o: H[T]) -> Bool { self.v == o.v } }

impl[T] Ord for H[T] { ... }         // E0911 -- H[T] is Eq only where T: Eq
impl[T: Eq] Ord for H[T] { ... }     // OK
impl[T: Ord] Ord for H[T] { ... }    // OK -- T: Ord gives T: Eq
```

(The three `Ord` impls are alternatives. A program has one.)

```
error[MissingSupertraitImpl]: impl Ord for H[T] requires H[T] to also implement supertrait `Eq` (trait Ord: Eq)
 --> h.bl:5:6
  |
5 | impl[T] Ord for H[T] { ... }
  |      ^ `H[T]` is `Eq` only where `T: Eq`
  |
  = help: add the bound: `impl[T: Eq] Ord for H[T]`
```

The help is machine-applicable. It adds only the bounds that the impl's own bounds do not already give, in the form the impl already uses: `: Eq` after a bare parameter, ` + Eq` on a bound list, or an item in the `where` clause. If the receiver type has no impl of the supertrait at all, the help is to derive it or to write it (`@derive(Eq)` on the type, or a hand-written `impl Eq`).

**No implied bounds.** The compiler never adds a bound that the user did not write. `impl[T] Ord for H[T]` does not mean `impl[T: Eq] Ord for H[T]`. A polymorphic impl varies behavior only through the bounds it writes. The same holds for a bound written on a type declaration: `fn f[U](s: S[U])` with `type S[T: Tr]` is E0306 until the function writes `fn f[U: Tr]`, and `s.v.m()` gets no method from the bound of `S` (*Bounds on a Type Declaration*). The same holds for a key: `type Bag[T] { s: Set[T] }` does not mean `type Bag[T: Hash]`. It is E1400 at the field until `Bag` writes `T: Hash` (*Hash Contract and Seeding*). The same holds for a trait: `fn f[K, S: Store[K]]` with `trait Store[K: Hash]` is E0306 until `f` writes `K: Hash` (*Bounds on a Trait Declaration*).

**A derived supertrait impl.** The supertrait impl can come from `@derive`. The rule, the code, the message and the help are the same as for a hand-written pair, and a label or note points at the `@derive(...)` attribute. With `@derive(Eq)` on `H[T]`, the hand-written `impl[T] Ord for H[T]` is E0911, and the help is `impl[T: Eq] Ord for H[T]`. For the bounds of a derived impl, see *Supertrait Auto-Derivation*.

This rule makes the claim in *Operations on `Self` in a Default Body* true for a polymorphic impl. A generic function with `T: Loud` can call a method of `Named` on `T` (`trait Loud: Named`), because every impl of `Loud` proved `Named` under its own bounds.

**Instantiations.** Each distinct instantiation (`List[Int]`, `List[Str]`, `List[User]`, etc.) is a distinct type.

**No runtime type information.** Blink exposes no `size_of[T]`, `is_pointer_kind[T]`, `TypeRepr[T]`, `align_of[T]`, or `TypeId[T]` forms — neither to user code nor as `@compiler_internal` primitives.

**Parametricity (normative).** Any generic body (a generic function, a polymorphic impl, or a trait default body) must be **parametric in its type parameters**. The body may not:

- **Dispatch on `T`'s identity.** `if T == Int { ... }`, `match T { ... }`, and equivalent constructs are compile errors.
- **Inspect `T`'s runtime layout, size, alignment, or pointer-kind.** No `sizeof`-like form exists in the source language for type parameters.
- **Call any function that exposes `T`'s runtime shape.** This rules out reading `T` from any reflective API.
- **Read or write a field of `T`.** A type parameter declares no fields, and a bound adds only methods: `error[NoSuchField]` (E0525).

The **only legal way** for a polymorphic impl body to vary behavior based on `T` is to introduce a trait bound and call a method on that bound. `(x: T).display()` is permitted when `T: Display` — it resolves to the bound type's `Display` impl.

```blink
trait Zero { fn zero() -> Self }
trait Total[T] { fn total(self) -> T }

// Allowed: behavior varies via trait bound, not via T's identity
impl[T] Total[T] for List[T] where T: Add + Zero {
    fn total(self) -> T {
        let mut acc = T.zero()
        for item in self {
            acc = acc + item
        }
        acc
    }
}
```

```blink fragment
// Compile error: body inspects T's identity
impl[T] Render for List[T] where T: Display {
    fn render(self, mut sb: StringBuilder) {
        if T == Int { sb.write("(ints)") }  // ERROR: cannot dispatch on T
        // ...
    }
}
```

The diagnostic for a parametricity violation reads:

```
error[E0701]: cannot inspect type parameter T
  --> mymod.bl:3:9
   |
3  |         if T == Int { ... }
   |         ^^^^^^^^^^^ T's identity is not available at runtime
   |
   = note: user impl bodies must be parametric in T (§3.6 Polymorphic Trait
     Implementations)
   = help: to vary behavior based on T's properties, add a trait bound:
     `where T: Eq` and call `(t: T).eq(other)` instead
```

**Why parametricity is normative.** Parametricity is the *language guarantee* user code is allowed to assume about `T`. User code may rely on the bounds of `T` and on nothing else. Without the rule, the first `@trusted` block or FFI shim that peeks at `T` has no principled rejection.

**Interaction with coherence.** Polymorphic impls follow the same orphan, overlap, and placement rules as concrete impls. `impl[T] Trait for BuiltinGeneric[T] where T: Bound` and `impl Trait for BuiltinGeneric[Int]` overlap (because `Int` satisfies any reasonable `Bound`), and the program is rejected with `error[OverlappingImpls]` — Blink does not specialize. See [Trait Coherence](#trait-coherence) above for the full rules. See [polymorphic-builtin-generic-impls](../decisions/polymorphic-builtin-generic-impls.md) for the panel rationale.

---

#### Compiler-Known Traits

Certain traits have special meaning to the compiler. They are defined in the standard library but the compiler understands their semantics and can generate or enforce behavior based on them.

| Trait | Compiler behavior |
|-------|------------------|
| `Eq` | Enables `==` and `!=` operators. `@derive(Eq)` auto-generates structural equality. |
| `Ord` | Enables `<`, `>`, `<=`, `>=` and `cmp`. Requires `Eq`. |
| `Hash` | Enables use as `Map` key or `Set` element. Requires `Eq`. |
| `Clone` | Logical copy. Only `@derive(Clone)` gives a user type `Clone`, and it gives the same value as a copy on bind (§3.6.1 *Clone Semantics*). |
| `Debug` | Developer-facing structural representation. `@derive(Debug)` auto-generates `"TypeName { field: {field.debug()} }"` format. |
| `Display` | Enables string interpolation (`"{value}"`). |
| `Add` | Enables `+` operator. Sealed to numeric types. |
| `Sub` | Enables `-` operator. Sealed to numeric types. |
| `Mul` | Enables `*` operator. Sealed to numeric types. |
| `Div` | Enables `/` operator. Sealed to numeric types. |
| `Rem` | Enables `%` operator. Sealed to numeric types. |
| `Neg` | Enables unary `-` operator. Sealed to signed numeric types. |
| `BitAnd` | Enables `&` operator. Sealed to integer types. |
| `BitOr` | Enables `\|` operator. Sealed to integer types. |
| `BitXor` | Enables `^` operator. Sealed to integer types. |
| `Shl` | Enables `<<` operator. Sealed to integer types. |
| `Shr` | Enables `>>` operator. Sealed to integer types. |
| `BitNot` | Enables unary `~` operator. Sealed to integer types. |
| `From[T]` | Infallible type conversion. Enables `Into[T]` auto-derivation. User-implemented. |
| `Into[T]` | Auto-derived mirror of `From`. Provides `.into()` method syntax. Never user-implemented. |
| `TryFrom[T]` | Fallible conversion returning `Result[Self, ConversionError]`. Enables `TryInto[T]` auto-derivation. Auto-generated for refinement types. |
| `TryInto[T]` | Auto-derived mirror of `TryFrom`. Provides `.try_into()` method syntax. Never user-implemented. |
| `Closeable` | Signals non-memory resources needing deterministic cleanup. Enables `with...as` scoped resource blocks. A `Closeable` type also implements `Scoped` (§4.7.2). |
| `Scoped` | Enter and exit around a block. Enables `with` on a scoped value (§4.7.2). Every `Closeable` type implements it, with `Context = Self`. |
| `Iterator` | Enables `for`-loop iteration, lazy adapter methods (`.map()`, `.filter()`, etc.), and `.collect()` materialization. |
| `IntoIterator` | Enables a type to be used in `for x in expr`. Collections implement this to produce an `Iterator`. |

The `Closeable` trait is the simplest:

```blink
trait Closeable {
    fn close(self) ! _
}
```

The row `! _` means that each impl declares the effects of its own `close` (§4.15.2).

A type implementing `Closeable` holds resources (file handles, sockets, locks, database cursors) that must be released deterministically — not at some later, unspecified time, but at a specific point in the program. The `with...as` construct (section 2.18, section 5.5) guarantees `close()` is called on all exit paths.

```blink
type FileHandle {
    fd: Int
    path: Str
}

impl Closeable for FileHandle {
    fn close(self) ! FS {
        fs.close_fd(self.fd)
    }
}
```

The compiler uses `Closeable` to power the ScopedValueWithoutWith lint (warn when a `Scoped` value, `Closeable` types included, does not go into a `with`) and errors E0601/E0602 (closeable escapes scope). See section 5.5 for the full mechanism.

#### §3.6.1 Derive Mechanics

The `@derive` annotation (§11.1) instructs the compiler to auto-generate trait implementations. Seven traits are derivable in v1: `Eq`, `Ord`, `Hash`, `Clone`, `Debug`, `Serialize`, `Deserialize`. `Display` is not derivable: a type's user-facing text is a design choice, not a function of its structure. Write an `impl Display`, or use `Debug` for the structural form. `@derive(Display)` is E1402 `NotDerivable`.

The argument of `@derive` is a name that the user writes, so it resolves by scope. When it does not denote one of these seven compiler-known traits by identity, the compiler reports E1402 `NotDerivable`. In a module that shadows `Eq`, `@derive(Eq)` names the local trait and is E1402. `import blink.core.{Eq as CoreEq}` and `@derive(CoreEq)` derive the compiler-known trait (§10.6 *Shadowing a Prelude Trait*).

##### Derivable Trait Declarations

For reference, the seven derivable traits and their required methods:

| Trait | Method | Supertrait |
|-------|--------|------------|
| `Eq` | `fn eq(self, other: Self) -> Bool` | — |
| `Ord` | `fn cmp(self, other: Self) -> Ordering` | `Eq` |
| `Hash` | `fn hash(self) -> U64` | `Eq` |
| `Clone` | `fn clone(self) -> Self` | — |
| `Debug` | `fn debug(self) -> Str` | — |
| `Serialize` | `fn to_json(self) -> JsonValue` | — |
| `Deserialize` | `fn from_json(json: JsonValue) -> Result[Self, JsonError]` | — |

##### Clone Semantics

`x.clone()` gives the same value as `let y = x`, for every type that has `Clone`. This holds for a built-in type, for a derived type, and for every part inside them. A clone runs no user code and is one value copy. Shared cells (§3.6 *Shared cells*) stay shared; a clone does not copy their contents. `Clone` exists so generic code with a `T: Clone` bound can copy a value.

- **Value types** (`Int`, `Float`, `Bool`, `Char`, `Str`): a copy of the value. A `Str` cannot change, so no program can see whether a copy shares its bytes.
- **`Bytes`**: a copy of the value. A write through the clone does not show in the original.
- **`List`, `Map`, `Set` and other shared cells** (§3.6 *Shared cells*): the clone refers to the same cell. A change made through the clone **does** show in the original — the same as JS spread (`{...obj}`) or Python `copy.copy()`. `List[T]` and `Set[T]` are `Clone` when `T: Clone`, and `Map[K, V]` is `Clone` when `K: Clone` and `V: Clone` (*Which types are `Clone`*, below).
- **`Range`**: `Range[T]` is `Clone` when `T: Clone`. The clone has the same start, end and kind. A `@derive(Clone)` struct can hold a `Range[Int]` field.
- **`Option` and `Result`**: `Option[T]` is `Clone` when `T: Clone`, and `Result[T, E]` is `Clone` when `T: Clone` and `E: Clone`. The clone has the same variant and the same payload as the original. A shared cell inside stays shared (the bullet above). It is not a deep copy.
- **Tuples**: a tuple is `Clone` when all its elements are. The clone has the same elements.
- **User structs and enums**: `x.clone()` gives the same value as `let y = x`. A field whose declared type is a struct or enum is a value, and its copy is a value too (for example, a payload of the enum's own type, §3.4 *Recursive Types*). A user type is `Clone` only through `@derive(Clone)`, and the derive needs each field type to be `Clone` (*Which types are `Clone`*, below).

**A write to a place stays in its value.** A write to a place (§2.22) changes only the value that owns that place, even when that value is a copy of another value. Only a shared cell (§3.6 *Shared cells*) or a synchronized object (§3.6 *Synchronized objects*) can change through a second name.

```blink
@derive(Clone)
type Tree {
    Leaf
    Node(value: Int, next: Tree)
}

let a = Tree.Node(value: 1, next: Tree.Leaf)
let b = a.clone()          // same value as `let b = a`
```

```blink
fn keep(r: Result[List[Int], Str]) -> (Result[List[Int], Str], Result[List[Int], Str]) {
    let c = r.clone()      // same value as `let c = r`; the `List` cell stays shared
    (r, c)
}
```

**Which types are `Clone`.** A type is `Clone` when every value its type says it holds is `Clone`. A user type holds the values of its fields. A built-in generic type holds values of the type arguments that it stores. A type argument that a type does not store adds no condition. So a type is not `Clone` only when it is a user type (a type declared outside `std`) with no `@derive(Clone)`, or when it holds a value of such a type, at any depth.

Every built-in type in v1 is `Clone` under this rule. The table gives the condition for each one:

| Type | `Clone` when | What its type says it holds |
|------|--------------|-----------------------------|
| `Int`, `I8`, `I16`, `I32`, `U8`, `U16`, `U32`, `U64`, `Float`, `F32`, `Bool`, `Char`, `Str`, `Bytes`, `()`, `Never` | always | no value of another type |
| `StringBuilder` | always | text. A clone shares the builder (§3.6 *Shared cells*) |
| `fn(A) -> R` | always | no value of `A` or of `R`. What a closure captures is not part of its type |
| `Handler[E]` | always | no value of `E`: an effect is not a value |
| `Ptr[T]` | always | an address, not a value of `T`. A clone of a `Ptr` has the same scope rules as a bind copy (§9.1.1) |
| `Template[C]` | always | no value of `C`: `C` names a context (§3b.5) |
| `List[T]`, `Set[T]` | `T: Clone` | values of `T` |
| `Map[K, V]` | `K: Clone` and `V: Clone` | keys of `K` and values of `V` |
| `Option[T]`, `Range[T]` | `T: Clone` | values of `T` |
| `Result[T, E]` | `T: Clone` and `E: Clone` | a value of `T` or of `E` |
| tuples | each element type is `Clone` | one value of each element type |
| `Channel[T]` | `T: Clone` | values of `T` that were sent and are not yet received |
| `Handle[T]` | `T: Clone` | the `T` result of its task |
| `Iterator[T]` | `T: Clone` | values of `T` that it gives |
| `Buf[T]` | `T: Clone` | elements of `T` (§9.1.3.2) |

**Every standard library type in v1 is `Clone`.** This holds for each type that a `std` module declares, whether or not its declaration in this spec shows `@derive(Clone)`. It covers a plain type such as `Ordering`, `Errno`, `FsError` or `JsonValue`, an opaque type such as `Monotonic` or `Child`, and a type that holds a runtime resource such as `TcpConn` or `Stmt`. A generic standard library type gets the fewest conditions under the rule above: a type parameter that a field stores adds a `Clone` condition, and a type parameter that no field stores adds none. A row slot, such as the `_` in `Route[! _]`, is an effect row and not a stored value, so `Route[! _]` and `Cleanup[! _]` are `Clone` with no condition. A standard library type states its other traits itself (§3.2.3).

A clone of a type that holds a runtime resource gives the same resource, as `let y = x` does. `conn.clone()` opens no second socket, and `child.clone()` starts no second process. The two names refer to one socket or one process, the same as a clone of a `Channel[T]` or a `Handle[T]`.

```blink
import std.fs.{FsError}
import std.json.{JsonValue}
import std.process.{Child}
import std.time.{Monotonic}

@derive(Clone)
type Job { name: Str, child: Child, last: Ordering, started: Monotonic }    // OK

@derive(Clone)
type Report { body: Result[JsonValue, FsError] }                              // OK

fn dup[T: Clone](x: T) -> T { x.clone() }

fn main() {
    let orders = dup([1.cmp(2), 2.cmp(2)])    // OK: `Ordering` is `Clone`
    let start = time.monotonic()
    let again = start.clone()                 // copies the reading; it does not read the clock
    print(again.since(start))                 // 0s
}
```

**A built-in or standard library type that is not `Clone` also refuses the bind copy.** A later version can add a type with other copy rules, such as a linear or resource type. Such a type can lack `Clone` where the rules above give it `Clone` only if the same declaration also refuses `let y = x` for it. So no built-in or standard library type has a `let y = x` that compiles while `x.clone()` is E0306. A user type with no `@derive(Clone)` is not covered by this paragraph: its author chose not to derive `Clone`, and `let y = x` still copies it. The table and the rules in this section cover v1 only.

```blink
type NoClone { y: Int }

fn dup[T: Clone](x: T) -> T { x.clone() }

fn main() {
    let f = dup(fn(n: NoClone) { n.y })          // OK: a fn type holds no `NoClone`
    let s = dup(StringBuilder.new())               // OK: `s` shares the builder
    let ns = dup([1, 2, 3])                        // OK: `Int` is `Clone`
    let bad = dup([NoClone { y: 1 }])              // error[TraitBoundNotSatisfied] (E0306)
}
```

`List`, `Set` and `Map` need their type arguments to be `Clone`, although a clone of one shares the cell and copies no element. This gives `Clone` the same shape as `Eq` (*Container Equality*, §3.6). A later version can remove the condition and no program that compiles now breaks. To add the condition later would break programs. A list of a type that is not `Clone` still copies: `let ys = xs` shares the list and needs no bound.

**`@derive(Clone)` needs each field type to be `Clone`.** This is the rule of every other derive (*Generic Type Bound Inference*, *Error Reporting*). A field type that is not `Clone` is `NonDerivableTrait` (E1401) at the declaration. On a generic type, a field that holds a value of a type parameter adds a `Clone` bound to that parameter. A call of `clone` on a type that is not `Clone` is `TraitBoundNotSatisfied` (E0306). In a generic body, `B[T]` with no `T: Clone` bound is not `Clone`, so the call is E0306 at the definition, before any instance exists.

```blink
type NoClone { y: Int }

@derive(Clone)
type W { a: NoClone }                 // error[NonDerivableTrait] (E1401): `NoClone` is not `Clone`

@derive(Clone)
type L { items: List[NoClone] }       // error[NonDerivableTrait] (E1401): names `NoClone`

@derive(Clone)
type B[T] { v: T }                    // impl[T: Clone] Clone for B[T]

@derive(Clone)
type Ls[T] { xs: List[T] }            // impl[T: Clone] Clone for Ls[T]

@derive(Clone)
type H { f: fn(Int) -> Int, sb: StringBuilder, g: fn(NoClone) -> Int }   // OK

fn dup[T: Clone](x: T) -> T { x.clone() }

fn f[T](b: B[T]) -> B[T] {
    b.clone()                         // error[TraitBoundNotSatisfied] (E0306): `B[T]` is `Clone` only if `T` is
}

fn g[T: Clone](b: B[T]) -> B[T] {
    b.clone()                         // OK
}

fn main() {
    let b = B { v: NoClone { y: 1 } }
    let c = b.clone()                 // E0306: `B[NoClone]` is `Clone` only if `NoClone` is `Clone`
    let d = dup(b)                    // E0306, with the same note
    let e = b                         // OK: a bind copy needs no `Clone`
}
```

**Diagnostic for a failed `Clone` check.** `@derive(Clone)` (E1401), a `clone` call and a `Clone` bound (E0306) report a failure in the same way as for `Eq` (*Diagnostic for a failed `Eq` check*, §3.6):

- E1401 lists every field whose type is not `Clone` in one diagnostic. Each label names the field. When the field type is a built-in generic type, the label names the innermost user type that is not `Clone` and the chain to it.
- When that user type is declared in the same package, the diagnostic has the machine-applicable fix `@derive(Clone)` on it (§8.6). When the type is from another package, the help says that only that package can derive `Clone` for it. No fix edits a type of another package.
- The help also says to remove `Clone` from the `@derive`, because `let y = x` copies the value with no `Clone`.
- When the failing type is a `List`, `Set` or `Map`, a note says that a bind such as `let ys = xs` shares it and needs no `Clone`.
- No help offers a written `impl Clone` (that is E1403), and no help offers to put the value in another type. A type that holds a value that is not `Clone` is not `Clone` either.

The exact wording is not normative, and tools may offer more fixes.

```blink
import vendor.shapes.{Circle}                 // `Circle` has no `Clone`

type NoClone { y: Int }

@derive(Clone)
type Order {
    id: Int
    item: NoClone
    lines: List[NoClone]
    shape: Option[Circle]
}
```

```
error[NonDerivableTrait]: cannot derive `Clone` for `Order`
 --> app.bl:5:9
   |
 5 | @derive(Clone)
   |         ^^^^^ cannot derive `Clone`
   |
 --> app.bl:8:5
   |
 8 |     item: NoClone
   |     ^^^^^^^^^^^^^ `NoClone` is not `Clone`
   |
 --> app.bl:9:5
   |
 9 |     lines: List[NoClone]
   |     ^^^^^^^^^^^^^^^^^^^^ `List[NoClone]` is `Clone` only if `NoClone` is `Clone`
   |
 --> app.bl:10:5
   |
10 |     shape: Option[Circle]
   |     ^^^^^^^^^^^^^^^^^^^^^ `Option[Circle]` is `Clone` only if `Circle` is `Clone`
   |
   = fix: add `@derive(Clone)` above `type NoClone`
   = help: `Circle` is declared in `vendor.shapes`; only that package can derive `Clone` for it
   = help: or remove `Clone` from this `@derive`; `let y = x` copies an `Order` with no `Clone`
```

```blink
type NoClone { y: Int }

fn dup[T: Clone](x: T) -> T { x.clone() }

fn main() {
    let xs = [NoClone { y: 1 }]
    let ys = dup(xs)
}
```

```
error[TraitBoundNotSatisfied]: `List[NoClone]` does not implement `Clone`
 --> app.bl:7:14
  |
7 |     let ys = dup(xs)
  |              ^^^^^^^ `dup` needs `T: Clone`, and `T` is `List[NoClone]`
  |
  = note: `List[NoClone]` is `Clone` only if `NoClone` is `Clone`
  = note: `let ys = xs` shares the list and needs no `Clone`
  = fix: add `@derive(Clone)` above `type NoClone`
```

**Only `@derive(Clone)` gives a type `Clone`.** A program cannot write `impl Clone`. A written `impl Clone for T`, or a generic `impl[T] Clone for Bx[T]`, is `WrittenCloneImpl` (E1403), reported at the `impl` header. A type has `Clone` in two ways only: a built-in type has it, and `@derive(Clone)` gives it to a user type. A bind (`let y = x`), an argument pass and a return each copy a value and call no `clone`, so a written `clone` that does other work could run on some copies and not on others. The rule removes that split: every copy of a value is the same value.

With `@derive(Clone)` on `Pt`, each clone below gives the same value as the bind copy:

```blink
@derive(Clone, Eq, Ord, Debug)
type Pt { x: Int }

@derive(Clone, Debug)
type W { p: Pt, r: Range[Pt], o: Option[Pt] }

fn main() ! IO {
    let p = Pt { x: 1 }
    let w = W { p: p, r: Pt { x: 1 }..Pt { x: 5 }, o: Some(p) }
    io.println(w.clone().p.x.debug())    // 1, as `let c = w` gives
    io.println(w.r.clone().debug())      // Pt { x: 1 }..Pt { x: 5 }, as `let c = w.r` gives
    io.println(Some(p).clone().debug())  // Some(Pt { x: 1 })
    io.println((p, 2).clone().debug())   // (Pt { x: 1 }, 2)
}
```

A copy that does more work than a value copy is an ordinary method with its own name, such as `fn dup(self) -> Pt`. Its name tells the reader that it is not `clone`. Generic code cannot reach it through a `T: Clone` bound.

```blink
type Pt { x: Int }

impl Clone for Pt {                           // error[WrittenCloneImpl]
    fn clone(self) -> Self { Pt { x: self.x + 100 } }
}
```

```
error[WrittenCloneImpl]: `Clone` cannot be written
 --> pt.bl:3:1
  |
3 | impl Clone for Pt {
  | ^^^^^^^^^^^^^^^^^ `clone` gives the same value as `let y = x`, so a written body cannot add work
  |
  = note: every `let`, argument pass and return copies a value without a call to `clone`, so a written `clone` could not run there
  = help: for a copy that does more work, write a method with its own name: `fn dup(self) -> Pt`
  = help: for a plain copy, derive it: `@derive(Clone)` on `Pt`
```

When the type of the impl is declared in the same package and the body copies each field (`Pt { x: self.x }` or `self.x.clone()` for each field) or is `self`, the diagnostic has a machine-applicable fix. The fix removes the impl and adds `Clone` to the `@derive` of the type, or adds `@derive(Clone)` when the type has none (§8.6):

```blink
type Pt { x: Int }

impl Clone for Pt {                           // error[WrittenCloneImpl], with a fix
    fn clone(self) -> Self { Pt { x: self.x } }
}
```

```
error[WrittenCloneImpl]: `Clone` cannot be written
 --> pt.bl:3:1
  |
3 | impl Clone for Pt {
  | ^^^^^^^^^^^^^^^^^ `clone` gives the same value as `let y = x`, so a written body cannot add work
  |
  = fix: remove this impl and add `@derive(Clone)` above `type Pt`
```

A generic impl gets the same fix. `@derive(Clone)` on `type Bx[T]` gives `Bx[T]` the bound `T: Clone` (*Generic Type Bound Inference*), as a written `impl[T: Clone] Clone for Bx[T]` would:

```blink
type Bx[T] { v: T }

impl[T: Clone] Clone for Bx[T] {              // error[WrittenCloneImpl], with a fix
    fn clone(self) -> Self { Bx { v: self.v.clone() } }
}
```

```
error[WrittenCloneImpl]: `Clone` cannot be written
 --> bx.bl:3:1
  |
3 | impl[T: Clone] Clone for Bx[T] {
  | ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^ `clone` gives the same value as `let y = x`, so a written body cannot add work
  |
  = fix: remove this impl and add `@derive(Clone)` above `type Bx[T]`
```

When the type is from another package, the user cannot add `@derive` to it. Such a type has `Clone` only when its owner derives it. A type of the program that holds it is not `Clone` either, because `@derive(Clone)` needs each field type to be `Clone` (*Which types are `Clone`*, above). The help says so, and gives two ways out: copy the value with `let y = x`, which needs no `Clone`, or ask the owner of the type to derive `Clone`:

```blink
import vendor.shapes.{Circle}                 // `Circle` has no `Clone`

impl Clone for Circle {                       // error[WrittenCloneImpl], no fix
    fn clone(self) -> Self { Circle { r: self.r } }
}

fn copy_of(c: Circle) -> Circle {
    let d = c                                 // OK: a bind copy needs no `Clone`
    d
}
```

```
error[WrittenCloneImpl]: `Clone` cannot be written
 --> app.bl:3:1
  |
3 | impl Clone for Circle {
  | ^^^^^^^^^^^^^^^^^^^^^ `Circle` is declared in `vendor.shapes`, and only its owner can give it `Clone`
  |
  = help: `Circle` has `Clone` only when `vendor.shapes` derives it: ask the owner to add `@derive(Clone)`
  = help: `let d = c` copies a `Circle` with no `Clone`
```

Deep clone is not provided in v1: no function or method makes a deep copy. `ch.send` copies the shared cells a value reaches, but only as part of the send (§4.13 *Shared cells cross a channel as copies*). A `DeepClone` trait can be added post-v1 for use cases requiring full structural independence.

##### Debug vs Display

`Debug` and `Display` are separate traits with no supertrait relationship.

- **`Debug`** = structural developer representation: `"TypeName { field: value }"`
- **`Display`** = user-facing string (often hand-written): `"Alice (alice@example.com)"`

Key differences:

| Type | `debug()` | `display()` |
|------|-----------|-------------|
| `Str` | `"\"Alice\""` (quoted) | `"Alice"` (unquoted) |
| `Int` | `"42"` | `"42"` |
| `Bool` | `"true"` | `"true"` |
| `Char` | `"'a'"` (single-quoted) | `"a"` (bare) |
| Struct | `"User { name: \"Alice\", age: 30 }"` | User-defined |
| `List[T]` (iff `T: Debug`) | `"[1, 2, 3]"` | — |
| `Option[T]` (iff `T: Debug`) | `"Some(42)"` / `"None"` | — |
| `Map[K,V]` (iff `K: Debug`, `V: Debug`) | `"{\"a\": 1}"` | — |
| `Set[T]` (iff `T: Debug`) | `"{1, 2}"` | — |
| `Result[T,E]` (iff `T: Debug`, `E: Debug`) | `"Ok(42)"` / `"Err(\"io\")"` | — |
| tuple (iff every element is `Debug`) | `"(1, \"a\")"` | `"(1, a)"` |
| `Range[T]` (iff `T: Debug`) | `"0..3"` / `"1..=4"` | — |

String interpolation (`"{value}"`) invokes `Display`. Explicit `value.debug()` is required for the structural form.

`List`, `Option`, `Map`, `Set`, `Result`, `Range` and tuples implement `Debug` **conditionally** — a
`List[T]`, `Option[T]` or `Set[T]` is `Debug` iff `T` is `Debug`; a `Map[K,V]` iff **both** `K` and
`V` are `Debug`; a `Result[T,E]` iff **both** `T` and `E` are `Debug`; a tuple iff every element is
`Debug`; a `Range[T]` iff `T` is `Debug`. These are the only conditional (constrained) built-in `Debug` instances. They cover the same
types as the conditional `Eq` instances (*Container Equality*), so a value that can be compared can
also be shown, which the assertion built-ins need (§2.20 *Built-in Assertions*). Their element-wise
rendering and the one remaining exclusion (container map keys) are specified in *Container Debug
Rendering* below. `Option` and `Result` have the `Debug` that `@derive(Debug)` gives a user sum type
with the same variants (*Option and Result instances*, §3.6): `Some(42)`, `None`, `Ok(42)`,
`Err("io")`.

**Debug agrees with Eq.** For a type that is both `Eq` and `Debug`, `a == b` must give
`a.debug() == b.debug()`. This is a contract of the same kind as `Hash` agreeing with `Eq` (*Hash
Contract and Seeding*); the compiler does not check it. A derived `Debug` obeys it when the type's
`Eq` is also derived. A hand-written `impl` of either trait must keep the two in agreement. This type
breaks the law, because its `Eq` ignores case but its derived `Debug` does not:

```blink
@derive(Debug)
type Tag { name: Str }

impl Eq for Tag {
    fn eq(self, other: Self) -> Bool {
        self.name.to_lower() == other.name.to_lower()
    }
}

// Tag { name: "Bob" } == Tag { name: "bob" } is true,
// but their debug() texts differ
```

`Range[T]` obeys the law because its `Eq` compares the start, the end and the kind, and its `debug()`
prints exactly those three (*Container Debug Rendering*). `(0..3) == (0..=2)` is `false`, and the two
print different text, `0..3` and `0..=2`. `(5..3)` and `(0..0)` are empty, are not `==`, and print
`5..3` and `0..0`.

`Bytes` obeys the law: `Bytes.from_str("hi") == Bytes.from_list([104, 105])` is `true`, and both
print `Bytes(6869)`. A `Bytes` that differs in one byte prints different text (*Container Debug
Rendering*).

The `Set` and `Map` debug order (*Container Debug Rendering*) depends on this law: when it holds for
the elements, keys and values, equal containers render the same text. Every built-in type obeys the
law. `Float` renders `-0.0` as `0.0` and every NaN as `NaN` (§3.6 *Float Text Form*), so two
`Float` values that `==` calls equal render the same text.

`Result.unwrap` and `Result.unwrap_err` also require `Debug` on the arm they panic on, and their
panic text ends with that payload's `debug()` (§7.5). A change to a type's `Debug` format therefore
also changes that panic text.

**Scalar debug-forms.** The scalar leaf forms split by whether the type is textual or not. `Int`,
`Float`, `Bool`, and the sized integers render **bare** — their `debug()` equals their `display()`.
The textual scalars render **quoted and escaped** in their own source-literal syntax, so a debug
string is re-readable and unambiguous about its type: `Str.debug()` is double-quoted (`"a".debug()`
is `"\"a\""`), and `Char.debug()` is single-quoted (`'a'.debug()` is `"'a'"`). The single-quote
delimiter keeps a `Char` distinct from a one-character `Str` in debug output, and — because it treats
the character as text rather than its integer code point — keeps `Debug` consistent with `Char` not
being a numeric type (§3c). A `Char` is **never** rendered as its bare code point: `'a'.debug()` is
`'a'`, not `97`.

`Char.debug()` and `Str.debug()` use one escape rule. For each scalar, in order:

1. **Named escape.** If the literal's escape table (§2.4) has a named escape for the scalar, emit
   it. Both types use `\n`, `\r`, `\t`, `\\`, `\b` and `\f`. `Char` also uses `\0` and `\'`.
   `Str` also uses `\"`, `\{` and `\}`.
2. **`\u{h}`.** Else, if the scalar is in the escape class below, emit `\u{h}`, with lowercase hex
   and no leading zeros: `'\u{7}'`, `"\u{1b}"`, `'\u{202e}'`.
3. **Raw.** Else emit the scalar as its UTF-8 character. This covers all other printable ASCII
   and every other non-ASCII scalar.

The escape class is this closed list:

| Range | Scalars |
|---|---|
| U+0000–U+001F | C0 controls (Unicode category Cc) |
| U+007F | DEL (Cc) |
| U+0080–U+009F | C1 controls (Cc) |
| U+200B–U+200F | zero-width space, zero-width non-joiner and joiner, left-to-right and right-to-left marks |
| U+2028–U+2029 | line separator, paragraph separator |
| U+202A–U+202E | bidi embeddings and overrides |
| U+2060–U+2064 | word joiner, invisible operators |
| U+2066–U+2069 | bidi isolates |
| U+FEFF | zero-width no-break space (byte order mark) |

These scalars are controls, or they hide or reorder the text around them on a terminal. A raw
U+202E can reorder a CI log line (Trojan Source, CVE-2021-42574). A raw U+200B makes two strings
that differ look equal in an `assert_eq` diff. **The list is frozen.** It does not follow Unicode
updates, and only a new spec decision can change it: each change alters `debug()` output, and so
golden files, for programs whose source did not change.

The rule gives the invariant that **debug output uses only escapes the lexer accepts**. For every
`Char` `c`, `c.debug()` is a valid char literal that reconstructs `c`. For every `Str` `s`,
`s.debug()` is a valid string literal that reconstructs `s` (round-trip). A `Str` cannot hold NUL,
so `Str.debug()` never needs `\u{0}`.

| `Char` value | `debug()` | | `Char` value | `debug()` |
|---|---|---|---|---|
| `'a'` | `'a'` | | `'\n'` | `'\n'` |
| `'1'` | `'1'` (≠ `Int` `1` → `1`) | | `'\''` | `'\''` |
| `' '` | `' '` | | `'\\'` | `'\\'` |
| `'😀'` | `'😀'` (raw UTF-8) | | `'\0'`, `'\u{0}'` | `'\0'` |
| `'\u{7}'` (BEL) | `'\u{7}'` | | `'\u{8}'` | `'\b'` |
| `'\u{202E}'` | `'\u{202e}'` | | `'\u{41}'` | `'A'` |

| `Str` value | `debug()` |
|---|---|
| `"tab\there"` | `"tab\there"` |
| `"\u{1b}[31m"` | `"\u{1b}[31m"` |
| `"a\u{200B}b"` | `"a\u{200b}b"` |
| `"é\u{1F600}"` | `"é😀"` |

The `Char` debug-form flows unchanged into every container position — a `Char` struct field, a
`List[Char]` element, an `Option[Char]` inner value, and a `Map[Char, V]` key all render via the same
`Char.debug()`, so they agree by construction. A `Map[Char, Int]` with the entry `'a' -> 1` renders
`{'a': 1}`; a `List[Char]` of `['h', 'i']` renders `['h', 'i']`.

##### Display Trait Shape

`Display` has two surfaces, exactly one of which is user-implementable. Implementors write `fmt`; the trait derives `display` from it.

```blink
trait Display {
    fn fmt(self, mut sb: StringBuilder)
    final fn display(self) -> Str {
        let sb = StringBuilder.new()
        self.fmt(sb)
        sb.to_str()
    }
}
```

**`fmt` (push, required).** Pushes the rendered representation into a caller-provided `StringBuilder`. Recursive impls call `child.fmt(sb)` into the *same* builder, giving O(n) composition:

```blink
type Point { x: Int, y: Int }

impl Display for Point {
    fn fmt(self, mut sb: StringBuilder) {
        sb.write("(")
        sb.write(self.x)
        sb.write(", ")
        sb.write(self.y)
        sb.write(")")
    }
}
```

`sb.write` takes any `Display` value (§3.2 *String Building*), so `sb.write(self.x)` writes the `Int` field with no `.display()` call. The `io` print functions take the same bound (§4.4):

```blink
fn main() ! IO {
    let p = Point{ x: 3, y: 4 }
    io.println(p)          // "(3, 4)"
    io.println(42)         // "42"
    io.println("at {p}")   // "at (3, 4)"
}
```

**`display` (pull, sealed default).** Marked `final` — it cannot be overridden in any `impl` block. Provides Str-producing ergonomics for sites where no builder is in scope (error paths, test assertions, match arms):

```blink
let p = Point{ x: 3, y: 4 }
let s: Str = p.display()       // "(3, 4)"
```

**Diagnostic: general form.** `E0731 SealedMethodOverride` is the canonical error for any attempt to override a `final` trait default — `Display.display` is the running example here, but the diagnostic shape is the same for every sealed method (`Eq.ne`, `Sized.is_empty`, and user-authored `final` defaults). The span points at the offending `fn` declaration in the `impl` block; the message names the trait and method; the help line points the reader at the method whose body the sealed default derives from (`fmt` for `Display.display`, `eq` for `Eq.ne`, `len` for `Sized.is_empty`).

```
error[SealedMethodOverride]: cannot override sealed method `display`
  --> graphics.bl:18:5
   |
18 |     fn display(self) -> Str { "<custom>" }
   |     ^^^^^^^^^^^^^^^^^^^^^^^ `Display.display` is `final`; only `fmt` is implementable
   |
   = help: implement `fmt(self, sb)` instead — `display` is derived from it
```

**Sealing rationale.** A sealed default makes drift mechanically impossible: `value.display()` and any push-style consumption (interpolation, `sb.write(value)`) are guaranteed to produce identical output, because both route through the same `fmt`. Without sealing, a user `impl` could provide a `display` that diverges from `fmt` — different string for the same value depending on call site.

**Three call shapes, one impl.** Every `T: Display` is consumable three ways, all routing through `fmt`:

| Shape | When to use |
|-------|-------------|
| `"{x}"` interpolation | Building a Str literal |
| `x.display()` | Need a Str directly |
| `sb.write(x)` | Building into a builder you already own |

All three call `x.fmt(sb)`. They cannot disagree.

**`fmt` has no effect row.** `Display.fmt` declares no `!`, and that empty row is its contract. A function with no `!` performs no side effects (§4.1), and no impl may widen a trait method's row, except with `Arena`, which is not a side effect (§3.6 *Effect-row subtype for trait impls*). So no `fmt` impl can perform IO or use any other capability, and `"{x}"`, `x.display()` and `sb.write(x)` never need an effect or a handler in scope. An impl whose `fmt` declares any effect but `Arena` is rejected with `TraitContractEffectMismatch` (E0904). Writing into the supplied `sb` is not an effect: it mutates a parameter, which neither the effect row nor mutation analysis tracks (§4.16.2). Module state is in the effect row too: a `fmt` that reads or writes a module-level `let mut` binding has `State` in its effective row, so it is also E0904 (§4.16.6). There is no `StringBuilderPure` effect; `fmt(self, sb: StringBuilder) ! StringBuilderPure` names an undeclared effect.

##### Display Format Protocol

String interpolation `"hello {name}"` desugars to a string concatenation where each `{expr}` requires `T: Display` at compile time. The protocol has three aspects: requirement enforcement, desugaring mechanism, and context-sensitive behavior.

**Requirement: strict compile error.** Every `{expr}` in a string literal requires the expression's type to satisfy `T: Display`. If the type does not implement `Display`, the compiler emits an error:

```
error[E0523]: type `Matrix` does not implement `Display`
  --> app.bl:12:34
   |
12 |     let s = "result: {matrix}"
   |                       ^^^^^^ `Matrix` does not implement `Display`
   |
   = help: implement `Display` for `Matrix` with an `impl Display for Matrix` block
   = note: use `matrix.debug()` for structural representation
```

Built-in types (`Int`, `Float`, `Bool`, `Str`, `Char`) have compiler-provided `Display` implementations. User types require an `impl Display for T` block; `Display` is not derivable (§3.6.1). There is no fallback to `Debug` and no auto-synthesis — the trait bound is checked like any other.

**Built-in `Display` impls.** The five impls for `Str`, `Int`, `Float`, `Bool` and `Char` are built in, and the list is closed: every other `Display` impl, including every derived one, writes through `sb.write`, `sb.write_char` or a child's `fmt`. `Str.fmt` appends the receiver's bytes to the builder. `Str.display()` returns a `Str` equal to the receiver.

**A scalar renders to `Str` only through `Display`.** To get a `Str` from an `Int`, `Float` or `Bool`, write `"{x}"` when the value is part of a larger string, and `x.display()` when you need the `Str` value alone. These types have no `to_str` and no `to_string` method. Rendering is not a conversion: a scalar has a `to_` method only as sugar over a `From` or `TryFrom` impl (§3c.3), and no `From[Int] for Str`, `From[Float] for Str` or `From[Bool] for Str` exists. `Char` has `to_str` because `From[Char] for Str` exists (§3c.3 *Char → Str*). Two methods give a different text form of a number: `Float.display_fixed` and `Int.display_zero_padded` (*Fixed-Decimal and Zero-Padded Forms*).

```blink
let n = 42
let s = n.display()                         // "42"
let line = "port {n}"                       // "port 42"
let names = [80, 443].map(fn(p) { p.display() })
```

A call to `to_str`, `to_string` or `toString` on one of these types is `UnresolvedMethod` (E0505). The help line names `display()` and interpolation, and the diagnostic carries a machine-applicable fix that replaces the method name with `display`. The type and the output stay the same:

```
error[E0505]: unresolved method `.to_string` on type Int
  --> src/server.bl:41:22
   |
41 |     let s = port.to_string()
   |                  ^^^^^^^^^
   = help: a number becomes a `Str` with `.display()`, or with `"{port}"` inside a larger string
   = fix: replace `.to_string()` with `.display()`
```

**Foreign spellings of the text helpers.** Where a common spelling from another language differs from the Blink method, the compiler gives a help line that names the Blink method. It is a hint only: the foreign name is never an alias, and the call stays an error. An unknown method name is `UnresolvedMethod` (E0505); a call that resolves but has the wrong arguments or result type is a type mismatch. (Panel vote: 5-1, Minimalism dissented.)

| Written | Help names |
|---------|------------|
| `x.to_fixed(n)`, `x.toFixed(n)`, `x.fixed(n)` on `Float` | `x.display_fixed(n)` |
| `x.round(n)` on `Float` | `x.display_fixed(n)` for text, or `x.round()` |
| `x.round()` where an `Int` is expected | `x.round().truncate()` |
| `c.is_digit(10)`, `c.is_digit()` on `Char` | `c.is_ascii_digit()`, or `c.to_digit(10)` |
| `c.is_alpha()`, `c.is_alphanumeric()`, `c.is_upper()`, `c.is_lower()` on `Char` | the `is_ascii_*` method of the same class |
| `s.is_ascii()` on `Str` | `c.is_ascii()` on each `Char` |
| `s.strip()`, `s.lstrip()`, `s.rstrip()` | `s.trim()`, `s.trim_start()`, `s.trim_end()` |
| `s.trim_left()`, `s.trim_right()` | `s.trim_start()`, `s.trim_end()` |
| `s.trim_matches(..)`, `s.trim_start_matches(..)`, `s.trim_end_matches(..)` | `s.trim_by(..)`, `s.trim_start_by(..)`, `s.trim_end_by(..)` with a `fn(Char) -> Bool` |
| `s.rjust(w)`, `s.padStart(w)`, `s.pad_left(w, c)` | `s.pad_start(w, ' ')` (or the given fill) |
| `s.ljust(w)`, `s.padEnd(w)`, `s.pad_right(w, c)` | `s.pad_end(w, ' ')` (or the given fill) |

**Every Display sink uses the same bound.** `"{x}"`, `x.display()`, `sb.write(x)` (§3.2 *String Building*) and the `io` print functions (§4.4) each require `T: Display` and nothing else. A `Str` argument is one `Display` type among five; it takes no separate path in the type system. A value that fails the bound at any of these sinks, or at any other call whose type parameter is bounded by `Display`, gets the same `MissingDisplayImpl` (E0523) error. A `Display` bound that a type declaration writes (`type Label[T: Display]`) gives the same error where a program writes or infers `Label[X]` (*Bounds on a Type Declaration*). The message names the sink and the span covers the argument:

```
error[E0523]: type `Matrix` does not implement `Display`
  --> app.bl:14:14
   |
14 |     sb.write(matrix)
   |              ^^^^^^ `Matrix` does not implement `Display`, which `StringBuilder.write` requires
   |
   = help: implement `Display` for `Matrix` with an `impl Display for Matrix` block
   = note: use `matrix.debug()` for structural representation
```

A `Raw[Str]` argument is the one exception: it reports `RawOutsideTemplate` (§3b.5 *`Raw(expr)` — The Escape Hatch*), not E0523.

**Typing rule.** The compiler checks `T: Display` for every `{expr}`. This is a standard trait bound check — identical to requiring `T: Eq` for equality comparison.

Example:

```blink
let name = "Alice"
let age = 30
let msg = "hello {name}, you are {age} years old"

// Type check: Str: Display ✓, Int: Display ✓
```

```blink
type Point { x: Float, y: Float }

impl Display for Point {
    fn fmt(self, mut sb: StringBuilder) {
        sb.write("(")
        sb.write(self.x)
        sb.write(", ")
        sb.write(self.y)
        sb.write(")")
    }
}

let p = Point { x: 1.0, y: 2.5 }
let msg = "at {p}"

// Type check: Point: Display ✓ (via impl)
// msg is "at (1.0, 2.5)"
```

**Template literals: Display not invoked.** In a template literal `t"..."` (§2.4.3, §3b.5), interpolation has different semantics — `{expr}` is decomposed into the `values` list as a typed value, not concatenated via Display. Display is **not** invoked in a template literal:

```blink
let id = 42
let name = "Alice"

// Plain literal, a Str — Display invoked:
let msg = "user {id}: {name}"           // "user 42: Alice"

// Template literal — Display NOT invoked:
let q: Template[DB] = t"SELECT * FROM users WHERE id = {id} AND name = {name}"
// q.parts()  == ["SELECT * FROM users WHERE id = ", " AND name = ", ""]
// q.values() == [TemplateValue.Int(42), TemplateValue.Str("Alice")]   ← typed values, not strings
```

The set of types valid as Template values is compiler-known: `Int` and the narrower integers `I8`, `I16`, `I32`, `U8`, `U16`, `U32` (widened to `Int`), `Float` and `F32` (widened to `Float`), `Bool`, `Str`, `Bytes`, and `Option[T]` where `T` is one of these (`None` becomes `TemplateValue.Null`). `Option[Option[T]]` is not valid. Any other type in a Template interpolation is `error[TemplateHoleType]` at typecheck, with repairs that keep the value a parameter (§3b.5 *Template Values*). The `Raw(s)` marker type, which wraps only a `Str`, bypasses decomposition for a specific interpolation (see §3b.5).

This separation is critical: calling `Display.display()` first and then decomposing the resulting `Str` would defeat `Template[C]`'s injection safety by losing type information and forcing all values through string round-tripping.

##### Float Text Form

`Float.display()` returns the text below, and `Float.debug()` returns the same text (§3.6.1 *Scalar debug-forms*). The spec fixes the output, not the algorithm. Ryu, Schubfach and Dragonbox all compute these digits.

1. **NaN.** Every NaN renders as `NaN`. The text does not show the sign or the payload bits.
2. **Infinity.** Positive infinity renders as `inf`, and negative infinity renders as `-inf`.
3. **Zero.** `0.0` and `-0.0` both render as `0.0`.
4. **Digits.** For any other finite `x`, choose digits d₁…dₙ (d₁ ≠ 0, dₙ ≠ 0) and an integer k so that the decimal value is d₁.d₂…dₙ × 10ᵏ:
   - n is the smallest count for which an n-digit decimal converts back to `x` under IEEE 754 binary64 round-to-nearest, ties-to-even.
   - If more than one n-digit decimal converts back to `x`, take the one nearest the exact value of `x`.
   - If two are equally near, take the one whose last digit is even.
5. **Layout.** Write `-` first when `x < 0`. Then:
   - When −4 ≤ k < 16, write the digits in plain form, with the decimal point placed by k. Add zeros so there is at least one digit on each side of `.`. Write no trailing zeros after `.`, except the one `0` that an integer value needs (`1.0`, `100.0`).
   - When k < −4 or k ≥ 16, write d₁, then `.`, then d₂…dₙ (or `0` when n is 1), then `e`, then `-` when k < 0, then the magnitude of k in decimal. The exponent has no `+` and no leading zeros (`1.0e16`, `1.5e-7`, `5.0e-324`).
6. **Fixed characters.** The decimal mark is always `.`, and the text has no digit grouping. The output depends on neither the locale nor the C library.

Every finite output matches `-? DIGITS '.' DIGITS ('e' '-'? DIGITS)?`. After the optional `-`, every such text is a valid `FLOAT_LIT` (§2.4.4). It always contains `.`, so a `Float` never renders as text that reads as an `Int`. This keeps `[1.0, 2.0].debug()` apart from `[1, 2].debug()`, and keeps a `Float` written as a JSON number a `JsonValue.Float` when `json.parse` reads it back (§3.6.2).

```blink
fn main() {
    let big = 10000000000000000.0
    let tiny = 0.00001
    io.println(0.1.display())                // 0.1
    io.println((0.1 + 0.2).display())        // 0.30000000000000004
    io.println(1.0.display())                // 1.0
    io.println((1.0 / 3.0).display())        // 0.3333333333333333
    io.println(123456789.0.display())        // 123456789.0
    io.println(9007199254740993.0.display()) // 9007199254740992.0
    io.println(big.display())                // 1.0e16
    io.println(0.0001.display())             // 0.0001
    io.println(tiny.display())               // 1.0e-5
    io.println((-0.0).display())             // 0.0
    io.println((0.0 / 0.0).display())        // NaN
    io.println((-1.0 / 0.0).display())       // -inf
    io.println([1.0, 2.5].debug())           // [1.0, 2.5]
}
```

**Laws.** For all `x` and `y` of type `Float`:

- **Round trip.** `x.display().parse_float() == Ok(x)`, with `==` as in *Float Total Ordering*. This holds for NaN and for `-0.0` too.
- **One text per value.** `x == y` exactly when `x.display() == y.display()`.

The text does not show the sign of zero or the bits of a NaN, because no `Float` equality tells those values apart. To read them, use `x.is_sign_negative()` and `x.to_bits()` (*Built-in Float Methods*).

**One form everywhere.** Every place that Blink, its standard library or the `blink` toolchain writes a finite `Float` as decimal text uses this form, unless this spec names a different form for that place. Such places include `display()`, `debug()`, string interpolation, power-assert values (§2.20), JSON number output (§3.6.2) and test-runner output (§8.10). `Float.display_fixed` is a named different form (*Fixed-Decimal and Zero-Padded Forms*). A form that is not decimal text, such as a bit pattern, is outside this rule. JSON writes NaN and the infinities as `null` (§3.6.2 *NaN and Infinity*), so this rule covers only its finite numbers.

**F32.** Whenever an `F32` renders as text, it uses the same rules, with the digits chosen for IEEE 754 binary32 in place of binary64. An `F32` that holds `0.1` renders as `0.1`. The same value widened to `Float` renders as `0.10000000149011612`, because it is a different `Float`. This rule does not add `F32` to the built-in `Display` impls.

##### Fixed-Decimal and Zero-Padded Forms

Two methods render a number in a form other than `display()`. Each is a named form in the sense of *One form everywhere*. Neither is a `Display` impl, and string interpolation never uses them; interpolation has no format specs. Write the call inside the hole: `"{price.display_fixed(2)}"`.

**`Float.display_fixed(self, digits: Int) -> Str`** writes `self` with exactly `digits` digits after the decimal point. The output does not depend on the locale or the C library (Rule 6 of *Float Text Form*), so an implementation computes the digits exactly and does not call the host `printf`.

1. **NaN and infinity.** NaN, `inf` and `-inf` render as `display()` renders them (Rules 1 and 2), whatever `digits` is.
2. **Rounding.** For a finite `x`, take the exact value of the binary64 `x` and round it to `digits` places after the decimal point. When the exact value is exactly halfway between two candidates, take the one whose last digit is even. The rounding acts on the stored value, not on the literal: `2.675` is stored as 2.67499999999999982236431605997495353221893310546875, so it renders as `"2.67"` with 2 digits.
3. **Sign.** Write `-` first only when `x < 0` and the rounded text has at least one non-zero digit. `-0.0`, and a negative value that rounds to all zeros, render with no sign.
4. **Layout.** Write the integer part in decimal with no leading zeros (a single `0` when it is zero) and no digit grouping. When `digits > 0`, write `.` and then exactly `digits` digits, trailing zeros included. When `digits == 0`, write no `.`. The output never uses exponent form.
5. **Range of `digits`.** `digits < 0` panics. There is no upper bound: a large `digits` writes the exact decimal expansion of the stored value, then zeros.

```blink
fn main() {
    let big = 1000000000000000000000.0
    io.println(3.14159.display_fixed(2))     // 3.14
    io.println(2.675.display_fixed(2))       // 2.67
    io.println(0.125.display_fixed(2))       // 0.12 (exact tie, to even)
    io.println(0.375.display_fixed(2))       // 0.38 (exact tie, to even)
    io.println(2.5.display_fixed(0))         // 2
    io.println(1.0.display_fixed(3))         // 1.000
    io.println((-0.001).display_fixed(2))    // 0.00
    io.println((-0.006).display_fixed(2))    // -0.01
    io.println(big.display())                // 1.0e21
    io.println(big.display_fixed(0))         // 1000000000000000000000
    io.println(0.1.display_fixed(20))        // 0.10000000000000000555
    io.println((0.0 / 0.0).display_fixed(2)) // NaN
}
```

`display_fixed` breaks a tie toward the even digit, and `Float.round` (§3.2.5) breaks a tie away from zero, so the two can differ on an exact tie: `2.5.display_fixed(0)` is `"2"`, while `2.5.round()` is `3.0`. `display_fixed` uses the same tie rule as C `%.*f`, Rust `{:.N}` and Python `f"{x:.Nf}"`, so it gives the same digits as those for every value; only Rule 3 (no sign on an all-zero result) differs from them. (Panel votes: name 6-0; tie rule 5-1, PLT dissented wanting ties away from zero; sign rule 6-0; `digits` rules 6-0.)

**`Int.display_zero_padded(self, width: Int) -> Str`** writes `self` in decimal with zeros between the sign and the digits, so the result has `width` characters. `width` counts the sign. The method never truncates: when `self.display().len() >= width`, a negative `width` included, the result is `self.display()`.

```blink
42.display_zero_padded(5)       // "00042"
(-7).display_zero_padded(3)     // "-07"
12345.display_zero_padded(3)    // "12345"
0.display_zero_padded(2)        // "00"
```

Compare `"-7".pad_start(3, '0')`, which gives `"0-7"` (§3.2.1 *Trim, Strip, Pad and Repeat*). (Panel vote: method 4-2, Web/Scripting and Minimalism dissented wanting no method; name 6-0.)

##### Product Type Codegen (Structs)

For a product type, derived traits operate field-by-field in declaration order:

```blink
@derive(Eq, Clone, Debug)
type User { name: Str, email: Str, age: Int }

// Eq: field-wise equality
// generates:
impl Eq for User {
    fn eq(self, other: Self) -> Bool {
        self.name.eq(other.name) && self.email.eq(other.email) && self.age.eq(other.age)
    }
}

// Clone: the same value as a copy on bind
// `clone` is `User { name: self.name, email: self.email, age: self.age }`.
// The derive gives this meaning. A program cannot write `impl Clone` (§3.6.1 *Clone Semantics*, E1403).

// Debug: structural representation
// generates:
impl Debug for User {
    fn debug(self) -> Str {
        "User { name: {self.name.debug()}, email: {self.email.debug()}, age: {self.age.debug()} }"
    }
}
```

Per-trait product type rules:

| Trait | Generated body |
|-------|---------------|
| `Eq` | `self.f1.eq(other.f1) && self.f2.eq(other.f2) && ...` |
| `Ord` | Lexicographic: compare `f1`, if `Equal` compare `f2`, ... |
| `Hash` | Hash of all fields; equal values give equal hashes |
| `Clone` | The same value as a copy on bind: `Type { f1: self.f1, f2: self.f2, ... }` (§3.6.1 *Clone Semantics*) |
| `Debug` | `"TypeName { f1: {f1.debug()}, f2: {f2.debug()}, ... }"` |

##### Sum Type Codegen (Enums)

For a sum type, derived traits match on variant pairs:

```blink
@derive(Eq, Debug)
type Color { Red, Green, Blue, Custom(r: U8, g: U8, b: U8) }

// Eq: match variant pairs, field-wise comparison
// generates:
impl Eq for Color {
    fn eq(self, other: Self) -> Bool {
        match (self, other) {
            (Red, Red) => true
            (Green, Green) => true
            (Blue, Blue) => true
            (Custom(r1, g1, b1), Custom(r2, g2, b2)) =>
                r1.eq(r2) && g1.eq(g2) && b1.eq(b2)
            _ => false
        }
    }
}

// Debug: variant name + fields
// generates:
impl Debug for Color {
    fn debug(self) -> Str {
        match self {
            Red => "Red"
            Green => "Green"
            Blue => "Blue"
            Custom(r, g, b) => "Custom({r.debug()}, {g.debug()}, {b.debug()})"
        }
    }
}
```

Per-trait sum type rules:

| Trait | Generated body |
|-------|---------------|
| `Eq` | Match variant pairs; field-wise eq within same variant; `_ => false` for mismatched variants |
| `Ord` | Compare variant index first; if same variant, field-wise lexicographic comparison |
| `Hash` | Hash of the variant and the fields of data-carrying variants; equal values give equal hashes |
| `Clone` | The same value as a copy on bind (§3.6.1 *Clone Semantics*) |
| `Debug` | `"Variant"` for unit variants; `"Variant({f1.debug()}, {f2.debug()})"` for data-carrying |

##### Container Debug Rendering

A field of a `@derive(Debug)` type may be a container — `List[T]`, `Option[T]`, `Map[K,V]`,
`Set[T]`, `Result[T,E]`, `Range[T]` or a tuple. `Bytes` is not a container, but it has a row in the
table below, and a field of type `Bytes` renders by that row. The
uniform per-field model (each field renders via `{field.debug()}`) holds: the container's own
`debug()` renders its contents, with every element, key, and value rendered in **debug-form** (so a
`Str` element is quoted and escaped, matching `Str.debug()`). The compiler provides these `debug()`
implementations as **conditional (constrained) built-in instances** — a container is
Debug-renderable iff its type argument(s) are themselves `Debug`.

**Format.** Each container renders as follows. Separators are `, ` between elements/entries and `: `
between a map key and its value; there is no inner padding.

| Type | `debug()` format | Empty |
|------|------------------|-------|
| `List[T]` | `"[" + elems.join(", ") + "]"`, each elem via its own `.debug()` | `"[]"` |
| `Option[T]` | `"Some(" + inner.debug() + ")"` when present | `"None"` (bare, no parens) |
| `Map[K,V]` | `"{" + entries.join(", ") + "}"`, each entry `key.debug() + ": " + value.debug()`, in sorted order (below) | `"{}"` |
| `Set[T]` | `"{" + elems.join(", ") + "}"`, each elem via its own `.debug()`, in sorted order (below) | `"{}"` |
| `Result[T,E]` | `"Ok(" + value.debug() + ")"` or `"Err(" + error.debug() + ")"` | — |
| tuple | `"(" + elems.join(", ") + ")"`, each elem via its own `.debug()` | — |
| `Range[T]` | `start.debug() + ".." + end.debug()`, or `start.debug() + "..=" + end.debug()` for an inclusive range | — |
| `Bytes` | `"Bytes(" + b.to_hex() + ")"` | `"Bytes()"` |

**Set and Map order.** `Set[T].debug()` sorts the rendered element strings by their UTF-8 bytes
before it joins them. `Map[K,V].debug()` sorts its entries by the UTF-8 bytes of `key.debug()`; when
two keys render the same text, it sorts those entries by the UTF-8 bytes of `value.debug()`.
`debug()` sorts so that `==` maps print the same text; their iteration order can differ (see
*Container Equality* and *Hash Contract and Seeding*, §3.6; *Debug agrees with Eq*, §3.6.1). Sorting by the debug string needs no `Ord` bound. The order is by
text, not by value: a `Set[Int]` of 1, 2 and 10 renders `{1, 10, 2}`, and a `Map[Int, Str]` that
maps 1 to `"a"`, 2 to `"b"` and 10 to `"c"` renders `{1: "a", 10: "c", 2: "b"}`. Only `debug()` sorts; `keys()`,
`values()` and `for` loops keep iteration order. An empty `Set` renders `{}`, the same text as an
empty `Map`; the static type tells them apart.

```blink
@derive(Debug)
type Inventory { items: List[Str], count: Option[Int], tags: Map[Str, Int] }

let mut tags: Map[Str, Int] = Map.new()
tags.insert("rare", 1)
let inv = Inventory { items: ["sword", "shield"], count: Some(2), tags: tags }
inv.debug()
// => "Inventory { items: [\"sword\", \"shield\"], count: Some(2), tags: {\"rare\": 1} }"
```

`Str` elements render quoted because the elements use debug-form: `List[Str]` of `["a", "b"]`
renders `["a", "b"]` (with the inner quotes), and a `Map[Str, Int]` with the entry `"a" -> 1`
renders `{"a": 1}`. `Char` elements likewise render single-quoted (`List[Char]` of `['a', 'b']`
renders `['a', 'b']`), per the scalar debug-forms rule above. Numeric scalar elements render bare:
`List[Int]` of `[1, 2, 3]` renders `[1, 2, 3]`.

**Bytes.** The debug text of a `Bytes` value `b` is `"Bytes("`, then `b.to_hex()` (lower case, two
digits per byte, no separator; §3.2), then `")"`. The text has no quote and no escape, so every byte
value has a text, also NUL and a byte that is not part of valid UTF-8.

- `debug()` never cuts its output. A long value gives a long text. A sink that needs a short text
  cuts it: a trace cuts a value string at 200 characters (§8.15.9).
- The text is the same on every path: `b.debug()`, a `@derive(Debug)` field, the payload of `Some`,
  `Ok` and `Err`, an element of a `List`, a value of a `Map`, an element of a tuple, the value text
  in the failure message of `unwrap`, `unwrap_err` and the assertions (§2.20), and a trace value
  string.
- The text is not source. `Bytes(6869)` is not a call and does not rebuild the value: no
  `Bytes(...)` function exists (`Bytes()` is E0504, §3.2), and `Bytes` has no literal. The rule that
  the debug text of a `Str` or a `Char` is a valid literal (*Scalar debug-forms*, §3.6.1) does not
  extend to `Bytes`.
- The text agrees with `Eq` (*Debug agrees with Eq*, §3.6.1). `to_hex` writes two digits for each
  byte, so two `Bytes` values have the same text exactly when they have the same bytes.

```blink
@derive(Debug)
type W { b: Bytes }

fn main() ! IO {
    io.println(Bytes.new().debug())                             // Bytes()
    io.println(Bytes.from_str("hi").debug())                    // Bytes(6869)
    io.println(Bytes.from_list([0, 255, 10]).debug())           // Bytes(00ff0a)
    io.println(W { b: Bytes.from_list([0, 255, 10]) }.debug())  // W { b: Bytes(00ff0a) }
    io.println([Bytes.from_str("a")].debug())                   // [Bytes(61)]
    io.println(Some(Bytes.from_str("a")).debug())               // Some(Bytes(61))

    let big = Bytes.zeroed(1000)
    io.println("{big.debug().len()}")                           // 2007: "Bytes(", 2000 digits, ")"
    let rule = "Bytes({big.to_hex()})"
    io.println("{big.debug() == rule}")                         // true: nothing is cut
}
```

A trace of a function that takes `big` as an argument writes the first 200 characters of the text
and sets `"truncated":true` on the event (§8.15.9). The text that `big.debug()` returns is whole.

**Conditional Debug — non-Debug element, key, or value.** A container field is Debug-renderable
only when its type argument(s) are `Debug`. If an element type, a map key type, or a map value type
does not itself implement `Debug`, the derive is rejected with **`E0520`** (`DeriveDebugFieldNoDebug`,
the same code raised for a direct non-Debug field in *Error Reporting* below) naming the offending
inner type. The check peels the container and recurses on the element type — and on **both** `K` and
`V` for a `Map`. There is no placeholder for the
non-Debug case: rendering `<?>` (or any silent stand-in) is forbidden, because it would relocate the
banned silent fallback (the panel's 5-0 rule against `[object Object]`-style fallbacks, *Display
Format Protocol*) one level down.

One container shape stays rejected with `E0520` at **every** level of nesting (not just the top
field): a `Map` whose **key** type is itself a container (`Map[List[Int], V]`, `Map[(Str, Int), V]`,
etc.), and for the same reason a `Set` whose **element** type is a container. Map keys and set
elements must be a scalar (`Str` / `Char` / `Int` / `Bool` / sized-int) or a struct that implements
`Debug`, `Hash` and `Eq`. (Container-typed map *values* render fine; only container keys and set
elements are excluded.) Outside a derive, the same shape fails a `T: Debug` bound
with `E0306`, and the note names the container key type.

`Set` and `Result` were excluded from `Debug` until the assertion bound changed from `Display` to
`Debug`. The record gave no reason for that exclusion other than scope, and assertions need every
`Eq` container to be `Debug`, so the panel extended this decision to `Set`, `Result` and tuples
(vote: 6-0; see [assert_eq Debug bound](../decisions/assert-eq-debug-bound.md)).

```blink
type Plain { a: Int }              // does NOT derive Debug

@derive(Debug)
type Bad { items: List[Plain] }    // E0520 — element type `Plain` does not derive Debug
```

**Nested containers.** Container Debug is **fully recursive** by composition: a container whose
element, key, or value type is itself a (renderable) container renders through the composed
`debug()` of each level. `Debug` has no depth cap of its own.

```blink
@derive(Debug)
type Nested { grid: List[List[Int]] }
Nested { grid: [[1, 2], [3]] }.debug()   // => "Nested { grid: [[1, 2], [3]] }"

@derive(Debug)
type Deep { m: Map[Str, List[Int]] }     // => "Deep { m: {\"a\": [1, 2]} }"

@derive(Debug)
type Maybe { xs: Option[List[Int]] }     // Some([1, 2]) => "Maybe { xs: Some([1, 2]) }"
```

The rule is fully inductive. The typechecker recurses to prove every nested element / key / value
type is `Debug` (rejecting non-Debug types and container map keys or set elements at any level).
`Debug` has no depth cap of its own, and no silent fallback at any level. The limit that each proof has
(§3.6 *The limit of a proof*) still applies. See
[Container Debug rendering](../decisions/debug-container-rendering.md) for the full deliberation.

**Enum-variant fields.** Container Debug applies to struct fields **and** enum-variant fields alike;
both routes share the same generated recursive `debug()` functions.

```blink
@derive(Debug)
type E { V(items: List[Int]) }
E.V([1, 2]).debug()                      // => "V([1, 2])"
```

##### Generic Type Bound Inference

When deriving for a generic type, the compiler **infers** trait bounds on type parameters from field usage:

```blink
@derive(Eq)
type Pair[A, B] { first: A, second: B }

// generates with inferred bounds:
impl Eq for Pair[A, B] where A: Eq, B: Eq {
    fn eq(self, other: Self) -> Bool {
        self.first.eq(other.first) && self.second.eq(other.second)
    }
}
```

The compiler inspects each field's type. If a field has type `A`, the derived trait needs `A` to have that trait, and `A: Eq` (for `@derive(Eq)`) is added as a bound. The bound comes from the field type, not from the code that the derive makes: a derived `clone` is a bind copy and calls no method on a field, but a field `A` still adds `A: Clone`. Concrete types (e.g., `Int`) are checked at derive time — if `Int` doesn't implement the trait, it's an error (see Error Reporting below).

For `@derive(Eq)`, a container or tuple field is checked by the rule in *Container Equality* (§3.6): `items: List[Item]` derives when `Item` is `Eq`, and `E1401 NonDerivableTrait` names `Item` when it is not. A field `List[A]` adds the bound `A: Eq`. `@derive(Clone)` uses the conditions in *Which types are `Clone`* (§3.6.1) in the same way: `items: List[Item]` derives when `Item` is `Clone`, and a field `List[A]` adds the bound `A: Clone`.

The inferred bounds are the fewest that make each field type have the trait. A bound is added only when a field type needs it, so a type parameter that the fields hold no value of gets no bound. While the compiler checks the fields of a type, it assumes the instance that it is making, so a field of the type's own type needs no more bound. An implementation that puts the bound on every type parameter does not meet this rule:

```blink
@derive(Clone)
type Tag[T] { n: Int }                            // impl[T] Clone for Tag[T]: no field holds a `T`

@derive(Clone)
type Cb[T] { f: fn(T) -> Int }                    // impl[T] Clone for Cb[T]: a fn type holds no `T`

@derive(Clone)
type Tree[T] { Leaf  Node(v: T, kids: List[Tree[T]]) }   // impl[T: Clone] Clone for Tree[T]
```

`Tree[T]` needs `T: Clone` for the field `v`. The field `kids` needs `Tree[T]: Clone`, and the instance that the compiler makes gives it.

##### Supertrait Auto-Derivation

Some traits have supertraits: `Ord` requires `Eq`, `Hash` requires `Eq`. When deriving a trait with a supertrait requirement:

1. If the supertrait is derived (in the same or an earlier `@derive`), use that derived implementation
2. If the supertrait is not implemented, the compiler auto-derives it
3. If the type has a hand-written `impl Eq`, deriving `Ord` or `Hash` is an error, `DeriveOverHandWrittenEq`

This means `@derive(Ord)` implicitly derives `Eq` if not already present. Rule 3 exists because a hand-written `Eq` is usually coarser than the structure, so a structural `Hash` or `Ord` would break the laws in *Derive Laws* below, and a `Map` or `Set` keyed on the type would give wrong results with no error. The diagnostic gives two fixes: derive `Eq` in place of the hand-written impl, or write `Hash` (or `Ord`) by hand so that it agrees with the hand-written `Eq`. The supertrait is the compiler-known `Eq` by identity, also in a module that shadows `Eq` (§10.6 *Shadowing a Prelude Trait*). Redundant listing like `@derive(Eq, Ord)` is allowed — no error, no warning. The `Eq` derivation happens once regardless.

The `Eq` that `@derive(Ord)` or `@derive(Hash)` adds carries the bounds that `@derive(Eq)` would carry (*Generic Type Bound Inference*), whether the derives are in one `@derive` attribute or in more than one. For `type H[T] { v: T }`, the added `Eq` is `impl[T: Eq] Eq for H[T]`, and `@derive(Ord)` gives `impl[T: Ord] Ord for H[T]`. The bound `T: Ord` gives `T: Eq`, so the pair meets the supertrait rule in *Polymorphic Trait Implementations* (E0911).

##### Derive Laws

A derived implementation satisfies these laws. A hand-written implementation of `Eq`, `Ord`, `Hash`, `Serialize` or `Deserialize` must satisfy them too; the compiler does not check a hand-written one. `Clone` has no hand-written implementation (§3.6.1 *Clone Semantics*).

- **`Eq`**: `==` is reflexive, symmetric and transitive.
- **`Hash` agrees with `Eq`**: if `a == b`, then `a.hash() == b.hash()`.
- **`Ord` is total and agrees with `Eq`**: for each `a` and `b`, exactly one of `a < b`, `a == b` and `a > b` holds, and `a.cmp(b)` is `Equal` exactly when `a == b`.
- **`Clone` is the bind copy**: `x.clone()` gives the same value as `let y = x`. A cell that `x` shares stays shared. The law holds by construction: no program can write `impl Clone`, so each `Clone` is a built-in one or a derived one, and each is a value copy.
- **`Serialize` and `Deserialize` round-trip**: for a value `x` of type `T` that holds no NaN or infinite `Float` or `F32`, and no `Some(v)` where `v.to_json()` is `JsonValue.Null`, `T.from_json(x.to_json())` is `Ok` of a value equal to `x`. A non-finite `Float` does not survive the round trip (§3.6.2 *NaN and Infinity*). A `Some(v)` where `v.to_json()` is `JsonValue.Null` does not survive it either: that position decodes as `None` (§3.6.2 *Option and Result in JSON*).

##### Error Reporting

An argument that is not a derivable compiler-known trait is E1402 `NotDerivable` (see *Derive Mechanics* above). When `@derive` fails because a field's type doesn't implement the required trait, the compiler reports **all** non-derivable fields in a single diagnostic (not just the first):

```
error[NonDerivableTrait]: cannot derive `Hash` for `Measurement`
 --> myfile.bl:1:9
  |
1 | @derive(Hash)
  |         ^^^^ cannot derive `Hash`
  |
 --> myfile.bl:3:5
  |
3 |     temperature: Float
  |     ^^^^^^^^^^^^^^^^^^ `Float` does not implement `Hash`
  |
 --> myfile.bl:4:5
  |
4 |     weight: Float
  |     ^^^^^^^^^^^^^ `Float` does not implement `Hash`
  |
  = help: remove `Hash` from @derive, or implement `Hash` manually
```

All failing fields are reported in one pass so the developer can fix everything at once. For `@derive(Clone)` the help never offers to implement `Clone` manually, because no program can write `impl Clone` (E1403). It offers `@derive(Clone)` on the field type and the removal of `Clone` from the `@derive` (*Diagnostic for a failed `Clone` check*, §3.6.1).

For `@derive(Debug)` specifically, the per-field check fires **`E0520 DeriveDebugFieldNoDebug`** when
a field's type has no `debug()` to call. For a **container** field (`List[T]` / `Option[T]` /
`Set[T]` / `Map[K,V]` / `Result[T,E]` / tuple), the check peels the container and recurses on each
type argument — **both** `K` and `V` for a `Map`, **both** `T` and `E` for a `Result`, every element
of a tuple — so `E0520` also names a non-Debug *element/key/value* type at any depth. See *Container
Debug Rendering* above.

#### §3.6.2 Serialization Traits

Blink provides compiler-known `Serialize` and `Deserialize` traits for JSON serialization. These are Tier 1 (ship with the compiler) and derivable via `@derive`.

##### Trait Declarations

```blink
trait Serialize {
    fn to_json(self) -> JsonValue
}

trait Deserialize {
    fn from_json(json: JsonValue) -> Result[Self, JsonError]
}
```

`JsonValue` is an enum in `std.json` that represents the JSON data model. Code reaches it through `import std.json` (§3.6.3), as it reaches `JsonError` below:

```blink
type JsonValue {
    Null
    Bool(value: Bool)
    Int(value: Int)
    Float(value: Float)
    Str(value: Str)
    Array(items: List[JsonValue])
    Object(fields: List[(Str, JsonValue)])
}
```

`Object` keeps its entries in input order and keeps duplicate keys, so `json.stringify(json.parse(s)?)` does not drop or reorder them. Where a key occurs more than once, a lookup takes the **first** entry with that key. This holds for `JsonValue.get` (§3.6.3) and for derived `from_json`.

`JsonError` is a single error type covering both serialization and deserialization failures:

```blink
type JsonError {
    message: Str
    path: Str
}
```

**`path`** tells where in the value a decode error happened. It starts with `$`, the whole value. Each step adds `.name` for an object key or `[i]` for an array index: `$.items[2].age`. A key that is not an identifier is written as `["key"]`, in JSON string syntax: `$.headers["content-type"]`. A `path` of `""` means the location is not known. A parse error has `path: ""`, and so does an error that a hand-written `from_json` builds without a path.

When a derived `from_json` calls `from_json` for a field and gets `Err(e)`, it returns `e` with its own step put in `e.path` just after the `$`. A nested error from `$.age` in field `owner` becomes `$.owner.age`. A nested error with `path: ""` becomes `$.owner`. So a hand-written impl deep in the value still gets a path up to its own position.

**`message`** is text for people. The spec fixes its location content:

- A parse error's `message` contains `line L, column C`. Both count from 1. Lines are split at `\n` (U+000A). The column counts bytes from the start of the line, the same unit as `Str.len()`.
- A decode error whose `path` is not `""` has a `message` that contains `at <path>`, for example `at $.items[2].age`.
- A *missing field* error (§3.6.2 *Missing and Extra Keys*) has a `message` of the form ``missing field `name` (Str) at $.name``.

*NaN and Infinity*, *Nesting Depth*, *Str-Backed Enums* and *Enums in JSON* below add content rules for some errors. The rest of the wording is not fixed, except that `json.decode[T]` and its two-step form give the same text (§3.6.3 *Typed Decoding and Encoding*).

##### Derive Behavior

`@derive(Serialize)` generates a `to_json` implementation that converts each field to a `JsonValue` and wraps them in `JsonValue.Object`. Field names in JSON match struct field names exactly — no renaming in v1.

```blink
@derive(Serialize, Deserialize)
type Forecast {
    city: Str
    temp_c: Float
    summary: Str
}

// Generated Serialize impl (conceptual):
impl Serialize for Forecast {
    fn to_json(self) -> JsonValue {
        JsonValue.Object([
            ("city", JsonValue.Str(self.city)),
            ("temp_c", JsonValue.Float(self.temp_c)),
            ("summary", JsonValue.Str(self.summary))
        ])
    }
}

// Generated Deserialize impl (conceptual):
impl Deserialize for Forecast {
    fn from_json(json: JsonValue) -> Result[Forecast, JsonError] {
        // Extract fields from JsonValue.Object, type-check each
    }
}
```

A derived `from_json` reads each field from the first object entry with that field's name. It fills in the `path` of every error it returns.

**Derived code names `JsonValue` and `JsonError` by identity**, as other code that the compiler inserts does (§3.4 *Hygiene*), not by the names that are in scope in the file. So `@derive(Serialize)` and `@derive(Deserialize)` need no `import std.json`. The file needs the import only where its own code writes the name `JsonValue`, `JsonError` or `json`:

```blink
@derive(Serialize, Deserialize)     // no import std.json in this file
type Point { x: Int, y: Int }

fn roundtrip(p: Point) -> Bool {
    Point.from_json(p.to_json()).is_ok()   // the file names neither JsonValue nor JsonError
}
```

##### Missing and Extra Keys

For each field of a struct, a derived `from_json` takes the first of these steps that fits. `F` is the type of the field.

1. **The key is present.** The object has an entry with the field's name. The reader calls `F.from_json(value)`. This holds when the value is `JsonValue.Null`: a key with `null` is present, and a field default does not apply to it.
2. **The key is absent and the field has a default** (§2.14). The field takes the default. Each decode builds a new value for it.
3. **The key is absent and the field has no default.** The reader calls `F.from_json(JsonValue.Null)`. When the result is `Ok(v)`, the field is `v`. When the result is `Err`, the reader drops that `Err` and returns the *missing field* error.

An object entry whose key names no field is skipped. It gives no error and no warning. The fields of an enum variant with a named payload follow the same steps (*Enums in JSON*). Encode does not change: `None` still encodes as `null` (*Option and Result in JSON*), and `to_json` writes every field.

The *missing field* error is a `JsonError` with `path` set to `$.name`, where `name` is the field, and a `message` of the form ``missing field `name` (Str) at $.name``. The text in the parentheses is the type of the field as the declaration writes it, before generic substitution. A derived reader of an outer type adds its own step to `path` as usual (`$.owner.name`).

```blink
@derive(Serialize, Deserialize)
type UserUpdate {
    id: Int
    name: Str?
    nickname: Str? = Some("anon")
    tags: List[Str] = []
}

let a = json.decode[UserUpdate]("{\"id\": 1}")
// Ok(UserUpdate { id: 1, name: None, nickname: Some("anon"), tags: [] })
//   `name` has no default and no key: Option[Str].from_json(null) is Ok(None)
//   `nickname` and `tags` take their defaults

let b = json.decode[UserUpdate]("{\"id\": 1, \"nickname\": null}")
// Ok(UserUpdate { id: 1, name: None, nickname: None, tags: [] })
//   the key `nickname` is present, so the default does not apply and `null` reads as None

let c = json.decode[UserUpdate]("{\"id\": 1, \"emial\": \"x\"}")
// Ok(UserUpdate { id: 1, name: None, nickname: Some("anon"), tags: [] })
//   `emial` names no field: it is skipped, and `name` stays None

let d = json.decode[UserUpdate]("{\"name\": \"Ann\"}")
// Err: missing field `id` (Int) at $.id      (path "$.id")
```

The rule goes through `F.from_json`, not through the written type, so each case below has the answer that its line gives:

```blink
@derive(Deserialize)
type Box[T] { v: T }

@derive(Deserialize)
type Score { score: Int? = Some(0) }

@derive(Deserialize)
type Raw { body: JsonValue }

json.decode[Box[Int?]]("{}")          // Ok(Box { v: None }): Int?.from_json(null) is Ok(None), the same as a plain `v: Int?`
json.decode[Box[Int]]("{}")           // Err: missing field `v` (T) at $.v
json.decode[Raw]("{}")                // Ok(Raw { body: JsonValue.Null })
json.decode[Score]("{}")              // Ok(Score { score: Some(0) }): the default fills an absent key
json.decode[Score]("{\"score\": null}")   // Ok(Score { score: None }): `null` is present, so the default does not apply
```

A hand-written `from_json` that accepts `JsonValue.Null` also accepts an absent key, when a derived reader reads a field of that type and the field has no default. The reader does not tell the two cases apart:

```blink
type Flag { on: Bool }

impl Deserialize for Flag {
    fn from_json(json: JsonValue) -> Result[Flag, JsonError] {
        match json {
            JsonValue.Null => Ok(Flag { on: false })
            JsonValue.Bool(b) => Ok(Flag { on: b })
            _ => Err(JsonError { message: "expected Bool or null", path: "" })
        }
    }
}

@derive(Deserialize)
type Opts { flag: Flag }

json.decode[Opts]("{}")               // Ok(Opts { flag: Flag { on: false } })
```

A type with a key that must be present but may hold `null` has no derived form. Its author writes `from_json` by hand and looks at the key with `JsonValue.get` (§3.6.3), which tells an absent key (`None`) from a present `null` (`Some(JsonValue.Null)`):

```blink
type Rename { name: Str? }    // the key `name` must be sent; `null` is allowed

impl Deserialize for Rename {
    fn from_json(j: JsonValue) -> Result[Rename, JsonError] {
        match j.get("name") {
            None => Err(JsonError { message: "missing field `name` (Str?) at $.name", path: "$.name" })
            Some(JsonValue.Null) => Ok(Rename { name: None })
            Some(JsonValue.Str(s)) => Ok(Rename { name: Some(s) })
            Some(_) => Err(JsonError { message: "expected Str or null at $.name", path: "$.name" })
        }
    }
}
```

A key that is spelled wrong is an absent key and an extra key at once. For an `Option` field it decodes as `None` with no error. v1 has no strict mode that refuses extra keys.

##### Numbers

JSON has one number type. `JsonValue` has two, and these rules decide between them:

- `json.parse` gives `JsonValue.Int` when the number has no fraction and no exponent and its value fits in `Int` (64-bit signed). It gives `JsonValue.Float` in every other case: `20` is `Int`, `20.0` and `2e1` are `Float`.
- The value of a `JsonValue.Float` is `t.parse_float()` of the number text `t` (§3.2.1 *Parsing*, law *One number reader*). A number whose value rounds to ±infinity, such as `1e999`, makes `json.parse` give `Err`. Some JSON libraries give infinity for it.
- **An integer outside the `Int` range becomes a `Float` and loses precision.** `json.parse("18446744073709551615")` gives `Ok(JsonValue.Float(18446744073709551616.0))`, not an error. To keep a large ID exact, send it as a JSON string and give the field the type `Str`.
- A derived `from_json` for a `Float` field accepts `JsonValue.Int` and converts it, so `{"temp_c": 20}` decodes into `temp_c: Float`.
- A derived `from_json` for an `Int` field accepts only `JsonValue.Int`. It never narrows a `Float`, not even `3.0`.
- `as_float()` on a `JsonValue.Int` gives `Some`. `as_int()` on a `JsonValue.Float` gives `None`.

##### NaN and Infinity

JSON has no NaN and no infinity. A `JsonValue.Float` can hold either, so these rules decide what happens in each direction:

- **Encode.** `json.stringify`, `json.pretty` and `json.encode` write a `JsonValue.Float` that holds NaN, `inf` or `-inf` as `null`. They stay infallible. A finite `Float` uses the Float Text Form (§3.6).
- **Parse.** RFC 8259 has no `NaN`, `Infinity` or `-Infinity` token. Input that has one of these, in any ASCII case, makes `json.parse` give `Err`, although `parse_float` accepts the same text (§3.2.1 *Parsing*). The error `message` names the rejected token.
- **Decode.** A derived `from_json` for a `Float` field rejects `JsonValue.Null`. The error `message` says that the value was `null` and that the field expects `Float`. An `Option[Float]` field reads `null` as `None`.

The location rules for `message` still apply, and the rest of the wording is not fixed. For example:

```
NaN is not valid JSON: JSON has no NaN or Infinity, at line 1, column 7
expected Float, got null at $.temp_c
```

The first message is for `json.parse("\{\"a\": NaN}")`. The second is for a derived `from_json` that reads `{"temp_c": null}` into `temp_c: Float`.

**Laws.** The first two laws hold for every `v` of type `JsonValue` whose depth is 512 or less (*Nesting Depth* below):

- **Valid output.** `json.parse(json.stringify(v))` and `json.parse(json.pretty(v))` are `Ok`. So when `x.to_json()` has depth 512 or less, `json.encode(x)` returns text that `json.parse` accepts.
- **Round trip.** `json.parse(json.stringify(v)) == Ok(w)`, where `w` is `v` with each `JsonValue.Float` that holds NaN, `inf` or `-inf` replaced by `JsonValue.Null`.

The third law holds for every other `v`:

- **Deep value.** When the depth of `v` is more than 512, `json.stringify(v)` and `json.pretty(v)` return a `Str`, and `json.parse` of that `Str` gives the depth `Err` of *Nesting Depth*.

So `json.parse(json.stringify(v))` has a stated result for every `v`.

`JsonValue` implements `Eq` with structural `==`: two values are equal when they are the same variant and their payloads are equal. A `Float` payload compares as in *Float Total Ordering*, so `JsonValue.Float(0.0)` equals `JsonValue.Float(-0.0)`. `Object` compares its `fields` as a list, so entry order and duplicate keys count. `JsonValue.Int(1)` does not equal `JsonValue.Float(1.0)`. `JsonValue` does not implement `Hash`, because `Float` does not.

`JsonValue` implements `Debug`. Its text is the text that `@derive(Debug)` gives a sum type with the same variants (§3.6.1): no type name before the variant, no field names, a `Str` quoted and escaped, and a `Float` in the Float Text Form (§3.6). The `List` and tuple parts follow *Container Debug Rendering* (§3.6.1). There is no special case for JSON.

`JsonValue` implements `Display`. `v.display()` gives exactly the bytes of `json.stringify(v)`, so `"{v}"` is the compact JSON text of `v`. A `Float` that holds NaN, `inf` or `-inf` writes `null`, as in *NaN and Infinity* above. `Display` loses that value, and `Debug` keeps it.

```blink
import std.json
import std.json.{JsonValue}

let v = JsonValue.Object(fields: [
    ("a", JsonValue.Array(items: [JsonValue.Int(value: 1), JsonValue.Float(value: 1.0)])),
    ("q", JsonValue.Str(value: "say \"hi\"")),
    ("n", JsonValue.Null),
    ("x", JsonValue.Float(value: 0.0 / 0.0)),
])

v.debug()
// => Object([("a", Array([Int(1), Float(1.0)])), ("q", Str("say \"hi\"")), ("n", Null), ("x", Float(NaN))])
"{v}"
// => {"a":[1,1.0],"q":"say \"hi\"","n":null,"x":null}
"{v}" == json.stringify(v)
// => true
```

In the `Display` text, the NaN at `"x"` reads `null`, the same as `JsonValue.Null` at `"n"`. In the `Debug` text, `Null` and `Float(NaN)` are different. So `assert_eq` shows the difference, and it shows `Int` against `Float` too (§2.20):

```blink
test "null is not NaN" {
    assert_eq(JsonValue.Null, JsonValue.Float(value: 0.0 / 0.0))
}
// assertion failed: assert_eq(JsonValue.Null, JsonValue.Float(value: 0.0 / 0.0))
//   left:  Null
//   right: Float(NaN)

test "one is not 1.0" {
    assert_eq(JsonValue.Int(value: 1), JsonValue.Float(value: 1.0))
}
// assertion failed: assert_eq(JsonValue.Int(value: 1), JsonValue.Float(value: 1.0))
//   left:  Int(1)
//   right: Float(1.0)
```

The `Debug` text of a large document is one long line. To read it, give the `msg` argument of `assert_eq` the pretty text (§2.20):

```blink
test "decode keeps the shape" {
    let got = json.parse(input)?
    assert_eq(got, want, json.pretty(got))
}
```

*Debug agrees with Eq* (§3.6.1) holds for `JsonValue`. `Float(0.0)` and `Float(-0.0)` are `==`, and both give `Float(0.0)`. Every NaN gives `Float(NaN)`. `Int(1)` and `Float(1.0)` are not `==`, and they give `Int(1)` and `Float(1.0)`.

`JsonError` is a plain struct. Its `Eq`, `Clone` and `Debug` are the ones that `@derive` gives a struct, so `JsonError { message: "expected Float, got null at $.a", path: "$.a" }` is the `Debug` text of an error with that `message` and `path`.

A non-finite `Float` does not survive the round trip. A `Float` field that holds one encodes as `null`, and decoding that `null` into the field gives `Err`. An `Option[Float]` field that holds `Some` of a non-finite `Float` decodes as `None`.

To write a different value for a non-finite `Float`, test it with `x.is_finite()` before the encode:

```blink
import std.json

fn reading_json(x: Float) -> Str {
    if x.is_finite() {
        json.encode(x)
    } else {
        json.encode(0.0)    // not null, so the reader can decode it as a Float
    }
}
```

##### Nesting Depth

The depth of a value tells how far its arrays and objects nest. A scalar (`null`, a `Bool`, a number or a string) has depth 0. An empty array or object has depth 1. Any other array or object has depth 1 more than the deepest value in it. In JSON text, the outer `[` or `{` gives depth 1, and each `[` or `{` that opens inside another one adds 1:

| Text | Depth |
|------|-------|
| `1` | 0 |
| `[]` | 1 |
| `[[1]]` | 2 |
| `{"a": [1]}` | 2 |

`json.parse` accepts a value of depth 512 or less. For deeper input it gives `Err(JsonError)` with `path: ""`. The `message` names the cap, 512, and gives the location of the first `[` or `{` past the cap. `json.parse` never crashes on deep input, whatever the length of the input. `json.decode[T]` parses first (§3.6.3), so it gives the same `Err`. No parameter changes the cap.

```blink
import std.json

json.parse("[".repeat(512).concat("]".repeat(512))).is_ok()
// => true
json.parse("[".repeat(513).concat("]".repeat(513)))
// => Err(JsonError { message: "the value nests arrays and objects deeper than 512 levels at line 1, column 513", path: "" })
json.parse("[".repeat(100000))
// => the same Err, at line 1, column 513
```

The rest of the wording of the `message` is not fixed.

Code can build a value deeper than 512. The writers return for it, but `json.parse` does not accept their text (law *Deep value* above):

```blink
import std.json
import std.json.{JsonValue}

fn nest(n: Int) -> JsonValue {
    let mut v = JsonValue.Null
    for _ in 0..n {
        v = JsonValue.Array(items: [v])
    }
    v
}

json.parse(json.stringify(nest(512))).is_ok()
// => true
let s = json.stringify(nest(600))
s.len()
// => 1204
json.parse(s)
// => Err(JsonError { message: "the value nests arrays and objects deeper than 512 levels at line 1, column 513", path: "" })
```

`json.parse(json.pretty(nest(600)))` gives the same `Err`. Its location is that of the 513th `[` in the pretty text.

**Any depth.** `json.stringify`, `json.pretty`, `Display`, `Debug` and `==` on `JsonValue` return for a value of any depth. Only memory limits them. They never end the process with a stack overflow. `Debug` gives the same derived text as for a shallow value. With `nest` from above:

```blink
json.stringify(nest(200000)).len()
// => 400004
"{nest(200000)}" == json.stringify(nest(200000))
// => true
nest(200000) == nest(200000)
// => true
nest(2).debug()
// => Array([Array([Null])])
nest(200000).debug() == "Array([".repeat(200000).concat("Null").concat("])".repeat(200000))
// => true
```

This promise covers only these five operations of std on `JsonValue`. A recursive function that you write over a deep value follows §4.7.2, and so does a derived impl on a recursive type of your own: when the stack runs out, that is a fatal runtime error. It is not a panic, and the process ends.

```blink
fn array_depth(v: JsonValue) -> Int {
    match v {
        JsonValue.Array(items) => {
            let mut d = 0
            for x in items {
                d = d.max(array_depth(x))
            }
            d + 1
        }
        _ => 0
    }
}

array_depth(nest(600))
// => 600
array_depth(nest(200000))
// can run out of stack: a fatal runtime error (§4.7.2)
```

##### Str-Backed Enums

With `@derive(Serialize)`, a Str-backed enum (§3.4) serializes as `JsonValue.Str(x.to_str())`. With `@derive(Deserialize)`, `from_json` accepts `JsonValue.Str(s)` and returns `Ok(v)` exactly when `T.from_str(s) == Some(v)`. Every other value is an error.

When the input is a string that is not a backing literal, the `JsonError` message names the rejected value, the enum type, and every valid literal in declaration order. For a long enum, the message may list the first N literals and give the count of the rest. For example (the wording is not fixed):

```
unknown value "closed" for Status at $.status; expected one of: "open", "in_progress", "done"
```

##### Enums in JSON

An enum with `@derive(Serialize)` that is not Str-backed writes each value as an object with two keys. `"variant"` holds the variant name as Blink spells it. `"fields"` holds the payload. The declaration of the variant sets the JSON kind of `"fields"`. In this subsection, a *named* payload has a name for each value, and a *positional* payload has no names:

- **Named payload.** A brace payload, and a paren payload with names, write an object keyed by the field names. The derive reads the names from the declaration, so a paren payload keeps its names in JSON, although the variant as a function value drops them (§3.4 *A payload variant named as a value*).
- **Positional payload.** A paren payload with no names writes an array of its values in declaration order. A payload with one value writes an array of one item, never the bare value.
- **No payload.** A unit variant writes an empty object, `{}`.

Every value writes `"fields"`: a unit variant does, and so does an enum that has no payload at all. Only a Str-backed enum writes a bare string (*Str-Backed Enums*).

```blink
import std.json

@derive(Serialize, Deserialize)
type S { Circle(Float, Float), Named(radius: Float), At { x: Int, y: Int }, Wrap(Int), Dot }

@derive(Serialize, Deserialize)
type Color { Red, Green }

json.encode(S.Circle(1.5, 2.0))     // {"variant":"Circle","fields":[1.5,2.0]}
json.encode(S.Named(radius: 1.5))   // {"variant":"Named","fields":{"radius":1.5}}
json.encode(S.At { x: 1, y: 2 })    // {"variant":"At","fields":{"x":1,"y":2}}
json.encode(S.Wrap(7))              // {"variant":"Wrap","fields":[7]}, not {"variant":"Wrap","fields":7}
json.encode(S.Dot)                  // {"variant":"Dot","fields":{}}
json.encode(Color.Green)            // {"variant":"Green","fields":{}}, not "Green"
```

A derived `from_json` for such an enum reads the value in these steps:

1. **The envelope.** The value must be an object. Any other value is an `Err` at the position of the enum value. The object must have a `"variant"` key whose value is a `Str` that names a variant of the enum. Each fault in `"variant"` is an `Err` at `$.variant`. The order of the keys does not matter. A key other than `"variant"` and `"fields"` is skipped, with no error and no warning, as a struct skips a key that names no field.
2. **An absent `"fields"`** reads as the empty payload of the variant's kind: `{}` for a named or unit variant, `[]` for a positional one. The writer always writes `"fields"`, so the round-trip law (§3.6.1 *Derive Laws*) holds.
3. **The payload.** A `"fields"` value of the wrong JSON kind for the variant is an `Err` at `$.fields`. A `null` is a wrong kind, because a key that holds `null` is present (*Missing and Extra Keys*).
   - A named variant reads its fields with the struct steps of *Missing and Extra Keys*, with `.fields` before each field step in the `path`. A variant field has no default (§3.4), so the default step never applies. A `T?` field with no key reads as `None` through the `Null` step, as in a struct. A key that names no field is skipped.
   - A positional variant needs an array of exactly as many items as the declaration has values. Any other count is an `Err` at `$.fields`. Each item reads with the `from_json` of its type, and an `Err` from item `i` gets the step `[i]`: `$.fields[1]`. An item has no name, so no item is skipped and no item reads as absent.
   - A unit variant needs an object. Its keys are skipped.

For `S` above, `json.decode[S]` of each JSON text gives the result in its row:

| JSON text | Result |
|-----------|--------|
| `{"variant":"Named","fields":{"radius":1.5,"extra":1}}` | `Ok(S.Named(radius: 1.5))`: the extra key in `"fields"` is skipped |
| `{"variant":"Named","fields":{"radius":1.5},"extra":1}` | `Ok(S.Named(radius: 1.5))`: the extra key in the envelope is skipped |
| `{"fields":{"radius":1.5},"variant":"Named"}` | `Ok(S.Named(radius: 1.5))`: key order does not matter |
| `{"variant":"Dot"}` | `Ok(S.Dot)`: an absent `"fields"` reads as `{}` |
| `{"variant":"Dot","fields":{"x":1}}` | `Ok(S.Dot)`: the key `x` is skipped |
| `{"variant":"Dot","fields":[]}` | `Err` at `$.fields`: a unit variant needs an object |
| `{"variant":"Named","fields":{}}` | `Err` at `$.fields.radius`: ``missing field `radius` (Float) at $.fields.radius`` |
| `{"variant":"Named"}` | the same `Err` at `$.fields.radius`: an absent `"fields"` reads as `{}` |
| `{"variant":"Named","fields":null}` | `Err` at `$.fields`: `null` is not an object |
| `{"variant":"Circle","fields":[1.5,2.0]}` | `Ok(S.Circle(1.5, 2.0))` |
| `{"variant":"Circle","fields":[1.5]}` | `Err` at `$.fields`: 2 items expected, 1 found |
| `{"variant":"Circle","fields":[1.5,2.0,3.0]}` | `Err` at `$.fields`: 2 items expected, 3 found |
| `{"variant":"Circle"}` | `Err` at `$.fields`: 2 items expected, 0 found, because `"fields"` is absent |
| `{"variant":"Circle","fields":[1.5,"x"]}` | `Err` at `$.fields[1]`: `"x"` is not a `Float` |
| `{"variant":"Circle","fields":{"0":1.5,"1":2.0}}` | `Err` at `$.fields`: a positional variant needs an array |
| `{"variant":"Named","fields":[1.5]}` | `Err` at `$.fields`: a named variant needs an object |
| `{"variant":"Wrap","fields":7}` | `Err` at `$.fields`: a positional variant needs an array, also for one value |
| `{"variant":"Nope","fields":{}}` | `Err` at `$.variant`: unknown variant |
| `{"variant":3,"fields":{}}` | `Err` at `$.variant`: the variant is not a `Str` |
| `{"fields":{}}` | `Err` at `$.variant`: no `"variant"` key |
| `{"type":"Circle","_0":1.5,"_1":2.0}` | `Err` at `$.variant`: no `"variant"` key. Decode does not accept the old `"type"` shape |

`json.decode[Color]("\"Green\"")` is an `Err` at `$`: a value that is not an object is not an enum value, although the text names a variant.

A variant whose fields are all `T?` decodes from an envelope with no `"fields"`, as a struct whose fields are all `T?` decodes from `{}`:

```blink
@derive(Deserialize)
type Mark { Tagged(label: Str?, rank: Int?), Plain }
```

`json.decode[Mark]` of `{"variant":"Tagged"}` gives `Ok(Mark.Tagged(label: None, rank: None))`.

A derived reader of an outer type adds its own step to the `path` as usual. For `type Drawing { shape: S }` with `@derive(Deserialize)`, the text `{"shape":{"variant":"Circle","fields":[1.5,"x"]}}` gives an `Err` at `$.shape.fields[1]`.

**Messages.** The location rules for `message` (*JsonError*) apply. Two errors also have fixed content:

- **Unknown variant.** The `message` names the rejected value, the enum type, and every variant name in declaration order, in the form of the *Str-Backed Enums* message. For a long enum, the message may list the first N names and give the count of the rest.
- **Item count.** The `message` gives the expected count and the count found. When the count is 0 because the key `"fields"` is absent, the `message` also says that `"fields"` is absent.

The rest of the wording is not fixed. For example:

```
unknown variant "Nope" for S at $.variant; expected one of: "Circle", "Named", "At", "Wrap", "Dot"
expected 2 items for S.Circle, found 1 at $.fields
expected 2 items for S.Circle, found 0 (no "fields" key) at $.fields
```

**The envelope skips extra keys on purpose.** A producer can add a key beside `"variant"` and `"fields"`, for example a version, and an older reader still decodes the value. `Result` is different: its decode needs an object with exactly one entry (*Option and Result in JSON*).

**Order is the only identity of a positional value.** Decode checks the count of items, so it finds an added or a removed value. It cannot find two values of the same type that change places:

```blink
@derive(Serialize, Deserialize)
type Cmd { Resize(Int, Int) }
```

Version 1 writes `Cmd.Resize(width, height)` and sends `{"variant":"Resize","fields":[800,600]}`. Version 2 changes the meaning to `Resize(height, width)`. It decodes the same text with `Ok`, and each value goes to the wrong place. Give a payload names when its order can change: `Resize(width: Int, height: Int)` writes `{"variant":"Resize","fields":{"width":800,"height":600}}`.

##### Type Mapping

| Blink Type | JSON Representation |
|-----------|-------------------|
| `Int` | `JsonValue.Int` |
| `Float` | `JsonValue.Float` |
| `Bool` | `JsonValue.Bool` |
| `Str` | `JsonValue.Str` |
| `Option[T]` | `JsonValue.Null` for `None`, `T.to_json()` for `Some(v)`. Decode: `JsonValue.Null` is `None`, any other value is `T.from_json(j)` wrapped in `Some` |
| `Result[T, E]` | `{"Ok": v}` for `Ok(v)` and `{"Err": e}` for `Err(e)`. Decode: an object with exactly one entry, with the key `"Ok"` or `"Err"` |
| `List[T]` | `JsonValue.Array` |
| `Char` | `JsonValue.Str` of one scalar value. Decode: a `JsonValue.Str` of exactly one scalar value (*Built-in Types in JSON*) |
| `I8`, `I16`, `I32`, `U8`, `U16`, `U32` | `JsonValue.Int`. Decode: a `JsonValue.Int` in the range of the type (*Built-in Types in JSON*) |
| `F32` | `JsonValue.Float` that holds the shortest text form of the `F32`. Decode: `JsonValue.Int` or `JsonValue.Float`, rounded to the nearest `F32` (*Built-in Types in JSON*) |
| `U64`, `Bytes`, `Range[T]` | No `Serialize` and no `Deserialize` impl: E1401 at a derive field, E0306 at a bound (*Built-in Types in JSON*) |
| Struct with `@derive(Serialize)` | `JsonValue.Object` |
| Enum with `@derive(Serialize)`, not Str-backed | Tagged object `{"variant": "Name", "fields": f}`. `f` is an object for a brace payload or a paren payload with names, `{"radius": 1.5}`; an array for a paren payload with no names, `[1.5, 2.0]`; and `{}` for a unit variant (*Enums in JSON*) |
| Str-backed enum with `@derive(Serialize)` | `JsonValue.Str` of its backing literal: `"in_progress"` |

##### Option and Result in JSON

The *Type Mapping* rows and the text below are the whole JSON rule for these two types. The rule of *Option and Result instances* (§3.6) does not apply to `Serialize` and `Deserialize`.

**`Option[T]`.** `Option[T]` is `Serialize` when `T: Serialize`, and `Deserialize` when `T: Deserialize`. `to_json` gives `JsonValue.Null` for `None` and `T.to_json()` for `Some(v)`. `from_json` gives `Ok(None)` for `JsonValue.Null`. For any other value `j`, it gives `T.from_json(j)` with `Ok(v)` changed to `Ok(Some(v))`. An `Err` from `T.from_json` is the result as it is; `Option` adds no step to its `path`. A derived `from_json` that finds no key for an `Option` field with no default reaches this rule through `JsonValue.Null`, so the field is `None` (*Missing and Extra Keys*). An `Option[Float]` field that reads `null` as `None` (*NaN and Infinity*) is one case of this rule.

**`Option[Option[T]]`.** The instance stays parametric: `Option[T]` is `Serialize` for every `T: Serialize`, and `T` may be an `Option`. So `fn send[T: Serialize](x: T?) -> JsonValue { x.to_json() }` compiles for every `T`. `Some(None)` and `None` of type `Int??` both give `JsonValue.Null`, and `null` decodes as `None`. The round-trip law (§3.6.1 *Derive Laws*) states this loss. The same loss occurs for `Some(JsonValue.Null)` in an `Option[JsonValue]`, and for any `Some(v)` where a written `to_json` returns `JsonValue.Null`.

A derive stops the common case. `@derive(Serialize)` or `@derive(Deserialize)` on a type with a field whose declared type is `Option[Option[T]]` (written `T??`) is E1401 `NonDerivableTrait`. The check reads the declared type of the field **after alias expansion and before generic substitution**:

- `type MaybeName = Str??`, used as a field type, is an error: the alias is the same type.
- A field `v: T?` in `type Box[T]` is not an error, and `Box[Int?]` is not an error. The field is not written `T??`. The round-trip law covers `Box[Int?]`: `Some(None)` decodes as `None`.

The check is a front-end check on a written type, like the template-hole rule (§3.6 *Display Format Protocol*, §3b.5), which rejects `Option[Option[T]]` for the same reason. It does not change what `Option[T]` implements.

The error has a `note:` and a `help:`. The `note:` says that the check covers only a field whose declared type is `T??`, and that a generic field (for example `Box[Int?]`), an `Option[JsonValue]` that holds `Some(JsonValue.Null)`, and a written `to_json` that returns `null` still collapse under the round-trip law. The `help:` writes an enum that names each case, with the field's own type for `T`:

```blink
@derive(Serialize)
type UserUpdate {
    name: Str??
}
```

```
error[NonDerivableTrait]: cannot derive `Serialize` for `UserUpdate`
 --> update.bl:1:9
  |
1 | @derive(Serialize)
  |         ^^^^^^^^^ cannot derive `Serialize`
  |
 --> update.bl:3:5
  |
3 |     name: Str??
  |     ^^^^^^^^^^^ `None` and `Some(None)` both encode as `null`
  |
  = note: this check covers only a field whose declared type is `T??`. A generic field such as `Box[Int?]`,
          an `Option[JsonValue]` that holds `Some(JsonValue.Null)`, and a `to_json` that returns `null`
          still collapse under the round-trip law (§3.6.1 Derive Laws)
  = help: replace the field type with an enum that names each case:
            @derive(Serialize, Deserialize)
            type Patch[T] {
                Keep
                Clear
                Replace(value: T)
            }
          and write the field as `name: Patch[Str] = Patch.Keep`, so that a body with no `name` key gives `Keep`
```

`Patch[T]` derives with no error, and its JSON follows *Enums in JSON*: `Patch.Clear` writes `{"variant":"Clear","fields":{}}`, and `Patch.Replace(value: "Ann")` writes `{"variant":"Replace","fields":{"value":"Ann"}}`. A PATCH body that must tell "absent" from "set to null" needs this enum, and the field needs the default `= Patch.Keep`. With that default an absent key gives `Keep` (*Missing and Extra Keys*). A key that is present, `null` included, goes to `Patch[T].from_json`, which reads it by *Enums in JSON*. Without the default, an absent key is the *missing field* error.

**`Result[T, E]`.** `Result[T, E]` is `Serialize` when `T: Serialize` and `E: Serialize`, and `Deserialize` when `T: Deserialize` and `E: Deserialize`. `to_json` gives a `JsonValue.Object` with one entry: the key `"Ok"` and the value `v.to_json()` for `Ok(v)`, or the key `"Err"` and the value `e.to_json()` for `Err(e)`. The keys are the variant names as Blink spells them; case matters.

`from_json` accepts a `JsonValue.Object` that has exactly one entry, with the key `"Ok"` or `"Err"`. For `"Ok"` it gives `T.from_json(j)` with `Ok(v)` changed to `Ok(Ok(v))`. For `"Err"` it gives `E.from_json(j)` with `Ok(e)` changed to `Ok(Err(e))`. An `Err` from the payload decode is the result as it is, and `Result` adds no step to its `path`. The first-entry rule for duplicate keys does not apply to `Result`: an object with two entries is an error, even when the keys are equal. Each of these inputs is a `JsonError`:

- an object with no entry, with two or more entries, or with one entry whose key is not exactly `"Ok"` or `"Err"` (for example `"ok"`);
- a value that is not an object.

The `message` of that error names both keys `"Ok"` and `"Err"`, says that case matters, and contains `at <path>` (*JsonError*). The `path` is the position of the `Result` value.

```blink
import std.json

@derive(Serialize, Deserialize)
type Reply {
    outcome: Result[Int, Str]
}

fn main() ! IO {
    io.println(json.encode(Reply { outcome: Ok(7) }))        // {"outcome":{"Ok":7}}
    io.println(json.encode(Reply { outcome: Err("busy") }))  // {"outcome":{"Err":"busy"}}

    match json.decode[Reply]("{\"outcome\": {\"ok\": 1}}") {
        Ok(_) => io.println("decoded")
        Err(e) => io.println(e.message)
    }
}
```

The last call fails. The wording of the message is not fixed, but it has this content:

```
expected an object with exactly one key, "Ok" or "Err" (case matters), at $.outcome
```

A consumer that reads this JSON from another language checks the `"Ok"` key first: if `outcome` has the key `"Ok"`, the call succeeded and the value is the payload; otherwise it has the key `"Err"`.

##### Built-in Types in JSON

**One list.** The built-in `Serialize` and `Deserialize` impls are the rows of *Type Mapping* and the rows in this subsection. The list is closed. Four parts of the compiler read this one list: the bound check (E0306), the derive field check (E1401), method lookup and code generation. A built-in type with no row has no impl. The compiler refuses it at check: E0306 at a bound, E1401 at a derive field. A missing impl never shows up as a build failure. `Never` keeps its prelude impls: `Serialize` yes, `Deserialize` no (§3.2). This subsection gives no row to `Map`, `Set` or a tuple.

**`Char`.** `to_json` gives `JsonValue.Str` of a string that holds the one scalar value. `from_json` accepts a `JsonValue.Str` `s` when `s.len() == 1` (§3.2.1: `len` counts scalar values). It gives `Err(JsonError)` for any other `Str`, and for every other variant.

```blink
let a = 'é'.to_json()                          // JsonValue.Str("é")
let b = Char.from_json(JsonValue.Str("é"))     // Ok('é')
let c = Char.from_json(JsonValue.Str("ab"))    // Err(JsonError): two scalar values
let d = Char.from_json(JsonValue.Str(""))      // Err(JsonError): no scalar value
let e = Char.from_json(JsonValue.Int(107))     // Err(JsonError): a number is not a Str, although 107 is 'k'
```

**Sized integers.** `I8`, `I16`, `I32`, `U8`, `U16` and `U32` write `JsonValue.Int` of their value. `from_json` accepts only a `JsonValue.Int` in the range of the type:

| Type | Range |
|------|-------|
| `I8` | -128 to 127 |
| `I16` | -32768 to 32767 |
| `I32` | -2147483648 to 2147483647 |
| `U8` | 0 to 255 |
| `U16` | 0 to 65535 |
| `U32` | 0 to 4294967295 |

An `Int` outside the range is `Err(JsonError)`. The `message` names the type, its range, the value and the `path` (*JsonError*). Every `JsonValue.Float` is `Err(JsonError)`, also one that holds a whole number such as `3.0`, as for an `Int` field (*Numbers*). `JsonValue.Str`, `JsonValue.Bool` and `JsonValue.Null` are `Err(JsonError)` too. No input wraps or truncates.

```blink
@derive(Serialize, Deserialize)
type Person {
    age: U8
}

let a: U8 = 200
let b = a.to_json()                                // JsonValue.Int(200)
let c = json.decode[Person]("{\"age\": 200}")      // Ok(Person { age: 200 })
let d = json.decode[Person]("{\"age\": 300}")      // Err: expected U8 (0 to 255), got 300 at $.age
let e = json.decode[Person]("{\"age\": -1}")       // Err: expected U8 (0 to 255), got -1 at $.age
let f = json.decode[Person]("{\"age\": 3.0}")      // Err: expected U8 (0 to 255), got 3.0 at $.age
```

The wording of the `message` is not fixed. Its content is: the type, the range and the path.

**`F32`.** `to_json` gives `JsonValue.Float(d)`. The `Float` `d` is the nearest `Float` to a decimal `s`, and `s` is the shortest decimal that gives back `x` through both of these steps: round `s` to binary64, then round that value to binary32 (each step rounds to nearest, ties to even). When more than one decimal of that length gives `x`, take the one nearest the exact value of `x`. When two are equally near, take the one whose last digit is even. Both steps belong to the definition: a decimal that rounds in binary64 onto the midpoint of two `F32` values, and from there to the other neighbor of `x`, does not give `x`, so it is not `s`.

These are the digits of the `F32` text form (§3.6 *Float Text Form*, rule **F32**) that `"{x}"` writes. The two rules choose different digits only when a decimal of the length in question rounds in binary64 onto the exact midpoint of two `F32` values. A NaN or an infinite `F32` gives a `JsonValue.Float` that holds NaN or an infinity, and the rules of *NaN and Infinity* apply.

`x.to_json()` is not `JsonValue.Float(x.to_float())`. For an `F32` `x` that holds 0.1, the widened `Float` is `0.10000000149011612`, and `x.to_json()` holds `0.1`.

`from_json` accepts `JsonValue.Int` and `JsonValue.Float`. It rounds the value to the nearest `F32`, ties to even. A finite value that would round to an infinity is `Err(JsonError)`. A `JsonValue.Float` holds a `Float`, so a decoded `F32` comes from two roundings, as `to_f32_checked` gives (§3.2 *Float literal value*). `JsonValue.Null` is `Err(JsonError)`, and so is every other variant. `JsonValue` does not change.

```blink
@derive(Serialize, Deserialize)
type Layer {
    scale: F32
}

let a = Layer { scale: 0.1 }
let b = json.encode(a)                            // {"scale":0.1}
let c = a.scale.to_float().display()              // "0.10000000149011612"
let d = json.decode[Layer]("{\"scale\": 1}")      // Ok(Layer { scale: 1.0 })
let e = json.decode[Layer]("{\"scale\": 1e39}")   // Err: expected F32, got 1.0e39 (too large) at $.scale
let f = json.decode[Layer]("{\"scale\": null}")   // Err: expected F32, got null at $.scale
```

**Types with no impl.** Three built-in types have no `Serialize` and no `Deserialize` impl. Each refusal has a help that names the repair for that type. The help is not the generic text.

- **`U64`.** A JSON number holds the `Int` range, and `U64` has values above it. The compiler picks no string form for a `U64`.
- **`Bytes`.** `Bytes` is raw data, and JSON holds text. Hex, base64 and an array of numbers are all in use, and the program chooses.
- **`Range[T]`.** A `Range[T]` has no JSON form.

```blink
@derive(Serialize)
type Cached {
    h: U64
}
```

```
error[NonDerivableTrait]: cannot derive `Serialize` for `Cached`
 --> cache.bl:3:5
  |
3 |     h: U64
  |     ^^^^^^ `U64` does not implement `Serialize`
  |
  = help: write the value as text: make the field `h: Str` and store `"{h}"`
  = help: or make the field an `Int` and store `h.to_int_checked()`. That call fails when `h` is above 2^63 - 1, which is true of half of all `U64` values
  = note: `Hash.hash` gives a `U64`, and the hash seed is different in each process (§3.6 *Hash Contract and Seeding*). A `hash()` value is not stable between processes. For a stable digest use `Sha256`
```

The bound check gives the same help at the call:

```blink
fn store[T: Serialize](x: T) -> JsonValue {
    x.to_json()
}

fn keep(h: U64) -> JsonValue {
    store(h)    // error[TraitBoundNotSatisfied] (E0306): `U64` does not implement `Serialize`, with the same help
}
```

`Deserialize` on a `U64` field is refused the same way, with the same help lines.

```blink
@derive(Serialize)
type Blob {
    data: Bytes
}
```

```
error[NonDerivableTrait]: cannot derive `Serialize` for `Blob`
 --> blob.bl:3:5
  |
3 |     data: Bytes
  |     ^^^^^^^^^^^ `Bytes` does not implement `Serialize`
  |
  = help: make the field a `Str` and store `data.to_hex()`, which writes the bytes as lower-case hex text
```

The help for `Bytes` names no way back to `Bytes`. It names no base64 method either.

```blink
@derive(Serialize)
type Window {
    span: Range[Int]
}
```

```
error[NonDerivableTrait]: cannot derive `Serialize` for `Window`
 --> window.bl:3:5
  |
3 |     span: Range[Int]
  |     ^^^^^^^^^^^^^^^^ `Range[Int]` does not implement `Serialize`
  |
  = help: write a struct with `start` and `end` fields:
            @derive(Serialize, Deserialize)
            type Span {
                start: Int
                end: Int
            }
          and write the field as `span: Span`
```

A later row for `U64` is a change that cannot alter a program that checks today. This holds while code cannot observe that an impl is absent: Blink has no negative bound, and a derive that fails is an error and never a silent skip. If either rule changes, the refusal of `U64` needs a new look.

##### Map and Set Order

When a std serializer (JSON or another format) encodes a `Map` or `Set`, it writes the entries in iteration order (*Hash Contract and Seeding*, §3.6). When a std deserializer builds a `Map` or `Set`, it adds the entries in document order. Where a key occurs more than once, the **first** entry gives both the position and the value, and the deserializer ignores each later entry with that key. This is the rule that `JsonValue.get` (§3.6.3) and derived `from_json` use. A round trip of a document with no duplicate keys keeps the key order.

A document `{"b": 1, "a": 2, "b": 3}` decodes into a `Map[Str, Int]` that iterates `b: 1`, then `a: 2`. The deserializer ignores `"b": 3`.

##### Purity

Serialization is pure — `to_json()` returns a `JsonValue` with no effects. IO effects (writing to network, file) belong exclusively to the call site:

```blink
let json_val = forecast.to_json()       // pure: data → data
let json_str = json.stringify(json_val)  // pure: JsonValue → Str
fs.write(file, json_str)?               // effectful: ! FS.Write
```

##### Usage

```blink fragment
import std.http.{Response}

@derive(Serialize, Deserialize)
type User { id: Int, name: Str, email: Str }

// Serialize
let user = User { id: 1, name: "Alice", email: "alice@example.com" }
let json_val = user.to_json()

// Deserialize
let parsed = User.from_json(json_val)?

// With the Response helper (§4.4.2)
let response = Response.json(user)  // calls user.to_json() internally
```

##### Derive Bounds

Like other derived traits, `@derive(Serialize)` on a generic type infers bounds:

```blink
@derive(Serialize)
type Pair[A, B] { first: A, second: B }

// generates with inferred bounds:
impl Serialize for Pair[A, B] where A: Serialize, B: Serialize {
    fn to_json(self) -> JsonValue { ... }
}
```

##### JSON Text Is Not a `JsonValue`

Many languages name the method that returns JSON text `to_json`. In Blink, `to_json` returns a `JsonValue` and `from_json` takes one, so code written the other way is a type error. The compiler reports it as `error[JsonTextForValue]` (E0537) when:

- a `Str` is the argument to a `from_json` that takes a `JsonValue`, or
- the result of `to_json()` is used where a `Str` is required.

The diagnostic names `json.decode[T]` or `json.encode` as the replacement, and it carries a machine-applicable fix:

```blink
let u = User.from_json(body)?     // error[JsonTextForValue]: body is Str
let u = json.decode[User](body)?  // fix

let text: Str = u.to_json()       // error[JsonTextForValue]: to_json gives JsonValue
let text = json.encode(u)         // fix
```

The code, the trigger, the named replacements and the fix are part of the language. The message text is not.

#### §3.6.3 JSON Codec Module

The `std.json` module provides the public API for JSON parsing, serialization, and typed deserialization. All functions are pure — IO effects belong to the caller.

`std.json` keeps no global shared mutable state. A `JsonValue` is an ordinary value, and no call changes or frees a value that another caller holds.

##### Module API

```blink
import std.json

// Parse JSON string into dynamic JsonValue tree
json.parse(input: Str) -> Result[JsonValue, JsonError]

// Convert JsonValue tree to compact JSON string
json.stringify(value: JsonValue) -> Str

// Pretty-print JsonValue with indentation
json.pretty(value: JsonValue) -> Str

// Typed deserialization: parse string directly into T
json.decode[T: Deserialize](input: Str) -> Result[T, JsonError]

// Typed serialization shortcut: T → JSON string
json.encode[T: Serialize](value: T) -> Str
```

`json.decode[T]` is sugar for two steps: `json.parse(s)`, then `T.from_json` on the value of its `Ok`. In a function that returns `Result[T, JsonError]`, that is `T.from_json(json.parse(s)?)`. The `Deserialize` trait's `from_json` method (§3.6.2) takes `JsonValue` — this is the canonical deserialization interface. `json.decode[T]` composes parse and from_json for convenience.

`json.encode[T]` is sugar for `json.stringify(value.to_json())`.

`json.parse` accepts nesting up to depth 512 and gives `Err` past it. The writers return for a value of any depth (§3.6.2 *Nesting Depth*).

##### Typed Decoding and Encoding

The spec defines `json.encode` and `json.decode[T]` by their results, not by how they compute them:

- `json.encode(x)` returns the same `Str` as `json.stringify(x.to_json())`.
- `json.decode[T](s)` returns a `Result` equal to the result of this two-step form:

  ```blink
  match json.parse(s) {
      Ok(v) => T.from_json(v)
      Err(e) => Err(e)
  }
  ```

"Equal" includes every `JsonError` field: the same `path` and the same `message` text. Both paths accept the same inputs, give the same `Ok` values, and follow the number rules and the first-match key rule of §3.6.2.

##### Dynamic Navigation (JsonValue Methods)

`JsonValue` provides navigation methods returning `Option` for partial access into the JSON tree. Blink has no inherent methods (§3c), so these methods are the methods of the trait `JsonValueOps`. The trait is `pub` in `std.json`, and `std.json` has one impl of it, for `JsonValue`. A call such as `v.get("a")` needs no import of the trait (§3.6 *Impl Placement*, rule 1). `JsonValueOps` is not sealed: it is an ordinary trait, so the orphan rule (§3.6 *Orphan Rule*) says who may implement it. Navigation is inherently partial — a key may not exist, an index may be out of bounds, a value may not be the expected type. `Option` is the canonical encoding of partiality in Blink, composing naturally with `?` (early return) and `??` (default value).

```blink
pub trait JsonValueOps {
    // Structural navigation
    fn get(self, key: Str) -> Option[JsonValue]    // object field lookup; first entry with the key
    fn at(self, index: Int) -> Option[JsonValue]   // array index access
    fn len(self) -> Int                            // array/object child count
    fn keys(self) -> List[Str]                     // object keys (empty for non-objects)

    // Type projection
    fn as_str(self) -> Option[Str]
    fn as_int(self) -> Option[Int]
    fn as_float(self) -> Option[Float]
    fn as_bool(self) -> Option[Bool]

    // Type testing
    fn is_null(self) -> Bool
    fn is_str(self) -> Bool
    fn is_int(self) -> Bool
    fn is_float(self) -> Bool
    fn is_bool(self) -> Bool
    fn is_array(self) -> Bool
    fn is_object(self) -> Bool
}
```

##### Usage: Dynamic Path (unknown or polymorphic JSON)

```blink
fn parse_forecast(city: Str, body: Str) -> Result[Forecast, WeatherError] {
    let json = json.parse(body).map_err(fn(e) { WeatherError.ParseFailed(e.message) })?
    Ok(Forecast {
        city: city
        temp_c: json.get("temp_c")?.as_float() ?? 0.0
        summary: json.get("summary")?.as_str() ?? "Unknown"
    })
}
```

##### Usage: Typed Path (known struct shape)

```blink
@derive(Serialize, Deserialize)
type Forecast {
    city: Str
    temp_c: Float
    summary: Str
}

// One-step: string → typed struct
let forecast = json.decode[Forecast](body)?

// Two-step: string → JsonValue → typed struct
let val = json.parse(body)?
let forecast = Forecast.from_json(val)?

// Serialize: typed struct → string
let output = json.encode(forecast)

// Pretty-print for debugging
io.println(json.pretty(forecast.to_json()))
```

##### Usage: Mixed (partially typed)

When JSON contains a known envelope with dynamic payload:

```blink
@derive(Deserialize)
type ApiResponse {
    status: Int
    data: JsonValue
}

let response = json.decode[ApiResponse](body)?
if response.status == 200 {
    let name = response.data.get("user")?.get("name")?.as_str() ?? "anonymous"
    io.println("Hello, {name}")
}
```

##### Pattern Matching on JsonValue

Since `JsonValue` is an enum, pattern matching works directly:

```blink
fn describe(val: JsonValue) -> Str {
    match val {
        JsonValue.Null => "null"
        JsonValue.Bool(b) => "bool: {b}"
        JsonValue.Int(n) => "int: {n}"
        JsonValue.Float(f) => "float: {f}"
        JsonValue.Str(s) => "string: {s}"
        JsonValue.Array(items) => "array of {items.len()}"
        JsonValue.Object(fields) => "object with {fields.len()} fields"
    }
}
```

---

### 3.7 No Null, No Exceptions

These are not restrictions. They are the elimination of two categories of bugs that account for more production incidents than any other.

#### No Null

There is no `null`, `nil`, or `None`-as-implicit-value: no value belongs to every type. `Never` (§3.2) is the bottom type, but it has no values. It marks code that cannot finish, not a value that might be missing. A `Str` is always a string. An `Int` is always an integer. If a value might be absent, the type says so:

```blink
// This function might not find a user. The type says so.
fn find_user(id: Int) -> Option[User] ! DB {
    db.query_one(t"SELECT * FROM users WHERE id = {id}")
}

// The caller MUST handle the absence. The compiler enforces this.
let user = find_user(42)
// user is Option[User] -- you cannot call .name on it directly

// Option 1: Default value with ??
let name = find_user(42)?.name ?? "Unknown"

// Option 2: Pattern match
match find_user(42) {
    Some(u) => io.println("Found: {u.name}")
    None => io.println("User not found")
}

// Option 3: Early return with ?
fn get_user_name(id: Int) -> Option[Str] ! DB {
    let user = find_user(id)?   // returns None if not found
    Some(user.name)
}
```

The `T?` sugar makes optional types concise in signatures:

```blink
fn find_user(id: Int) -> User? ! DB      // same as Option[User]
fn get_config(key: Str) -> Str?           // same as Option[Str]
```

#### No Exceptions

There is no `throw`, no `try/catch`, no unchecked exceptions, no exception hierarchy. Operations that can fail return `Result[T, E]`:

```blink fragment
fn parse_port(s: Str) -> Result[Int, ParseError] {
    let n = s.parse_int().map_err(fn(e) { ParseError { message: e.message } })?
    if n < 1 || n > 65535 {
        Err(ParseError { message: "port out of range: {n}" })
    } else {
        Ok(n)
    }
}

fn read_config(path: Str) -> Result[Config, ConfigError] ! FS.Read {
    let text = fs.read(path).map_err(fn(e) { ConfigError.from(e) })?
    let parsed = parse_toml(text).map_err(fn(e) { ConfigError.from(e) })?
    validate_config(parsed).map_err(fn(e) { ConfigError.from(e) })?
    Ok(parsed)
}
```

The `?` operator is the error propagation mechanism. It unwraps `Ok` or returns early with `Err`. Every error path is visible in the return type. Every propagation point is visible in the body (the `?` character). There is no invisible control flow.

#### Why This Is Right for an AI-First Language

**Null**: AI models produce null-related bugs at a rate proportional to how easy the language makes it to forget null checks. In languages with null, every reference is implicitly `T | null`, and every dereference is an implicit null check that the programmer (or AI) might forget. In Blink, if a value can be absent, the type says `Option[T]`, and the compiler refuses to let you use it as a `T` without handling the `None` case. The bug category is structurally eliminated.

**Exceptions**: Exceptions create invisible control flow. A function signature says `fn process(data: Str) -> Report`, but the function might throw `IOException`, `ParseException`, `ValidationException`, or anything its callees throw. The signature lies. An AI reading the signature gets incomplete information. In Blink, the same function says `fn process(data: Str) -> Result[Report, ProcessError] ! IO` -- complete, honest, compiler-checked.

The `?` operator is one character with unambiguous semantics. Compare to try/catch blocks where AI commonly generates: wrong catch order, overly broad catches (`catch (Exception e)`), missing finally clauses, and incorrect resource cleanup. The `?` operator has one behavior. There's nothing to get wrong.

---

### 3.8 Tuple Types

Tuples are anonymous product types — fixed-size, heterogeneous, ordered collections of values. They serve as lightweight grouping for returning multiple values, iterating over key-value pairs, and passing small bundles of data without defining a named struct.

#### Syntax

```blink
// Type position
(Int, Str)
(Bool, Int, Float)
(T, Stack[T])

// Value construction
let pair = (42, "hello")
let triple = (true, 1, 3.14)

// Element access — positional, zero-indexed
pair.0          // 42
pair.1          // "hello"
triple.2        // 3.14

// Destructuring
let (code, message) = get_status()
let (key, value) = entry

// In function signatures
fn pop[T](stack: Stack[T]) -> (T, Stack[T]) {
    // ...
}

// As generic parameters
fn zip[T, U](a: Iterator[T], b: Iterator[U]) -> Iterator[(T, U)] {
    // ...
}
```

#### Unit Type

The unit type `()` is the 0-tuple — the type with exactly one value, carrying no information. It is the canonical "no meaningful value" type: the implicit return type of functions and blocks that produce no value, and the success payload of a fallible operation that returns nothing (`Result[(), E]`). `()` is an ordinary inhabited, encodable type — it has a value and a representation, so it can be returned, stored in a field, and used as a generic argument.

```blink
fn log(msg: Str) ! IO {
    io.println(msg)
}
// return type is (), omitted by convention
```

`()` is **not** `Void`. `Void` (§9.1.1) is the FFI-only marker for C's incomplete `void` pointee type; it has no value representation and is well-formed only as the argument of `Ptr[_]` (`Ptr[Void]` = `void*`) and of the few built-in operations that §9.1.1 lists, such as `null_ptr[Void]()`. A type parameter of a fn or a type cannot be `Void`. Wherever a value, parameter, or return type carries "no information," write `()`, never `Void` — using `Void` outside `Ptr` is a compile error (E0828).

#### No 1-Tuples

`(T)` in type or expression position is always parenthesization, never a 1-tuple. The 1-ary product is isomorphic to `T` and adds no expressiveness. For newtype wrapping, use a one-field struct (§3.4 *Newtypes*):

```blink
// Not a 1-tuple — just parenthesized
let x: (Int) = 42        // same as: let x: Int = 42
let y = (some_expr)       // same as: let y = some_expr

// For newtype wrapping, use a one-field struct
type UserId {
    value: Int
}
```

#### Arity Limit

Tuples support arity 0 (unit) through 6. A tuple with more than 6 elements is a compile error — use a named struct instead.

```blink
let ok = (1, 2, 3, 4, 5, 6)           // OK: arity 6
let bad = (1, 2, 3, 4, 5, 6, 7)       // COMPILE ERROR
```

```
error[TupleArityExceeded]: tuple arity exceeds maximum
 --> data.bl:3:11
  |
3 |     let x = (1, 2, 3, 4, 5, 6, 7)
  |             ^^^^^^^^^^^^^^^^^^^^^^^ tuple has 7 elements, maximum is 6
  |
  = help: use a named struct for data with more than 6 fields
```

**Why cap at 6.** Tuples are anonymous — elements have no names, only positions. Beyond 3-4 elements, positional access (`.4`, `.5`) becomes unreadable and error-prone. A cap at 6 provides headroom for real use cases (coordinate triples, tagged pairs, iterator adapters) while pushing complex data toward named structs where field names carry semantic information.

#### Element Access

Tuple elements are accessed by zero-indexed numeric fields: `.0`, `.1`, `.2`, etc. These are compile-time resolved field accesses, not method calls.

```blink
let point = (10.0, 20.0, 30.0)
let x = point.0    // 10.0
let y = point.1    // 20.0
let z = point.2    // 30.0
```

Out-of-bounds access is a compile error:

```blink
let pair = (1, 2)
pair.2              // COMPILE ERROR: tuple (Int, Int) has no field `2`
```

#### Destructuring

Tuples support irrefutable destructuring in `let` bindings (see also §3.5):

```blink
let (name, age) = get_user_info()
let (status, body) = parse_response(data)?

// Nested destructuring
let ((x, y), label) = get_labeled_point()

// Ignore elements with _
let (_, count) = tally(items)

// In for loops
for (key, value) in map {
    io.println("{key}: {value}")
}
```

Pattern matching on tuples works in `match` expressions:

```blink
fn classify(pair: (Int, Int)) -> Str {
    match pair {
        (0, 0) => "origin"
        (0, _) => "y-axis"
        (_, 0) => "x-axis"
        (x, y) if x == y => "diagonal"
        _ => "other"
    }
}
```

#### Auto-Derived Trait Implementations

The compiler automatically implements traits for tuple types when all element types satisfy the trait. No `@derive` annotation needed — tuples are anonymous, so derivation is structural and implicit.

| Trait | Behavior | Derived when |
|-------|----------|-------------|
| `Eq` | Element-wise `==`. `(a0, a1) == (b0, b1)` iff `a0 == b0 && a1 == b1` | All elements: `Eq` |
| `Ord` | Lexicographic. Compare `.0` first; if equal, compare `.1`; etc. | All elements: `Ord` |
| `Hash` | Hash of all elements; equal tuples give equal hashes | All elements: `Hash` |
| `Display` | `"(a, b, c)"` format | All elements: `Display` |
| `Debug` | `"(a, b, c)"` format, each element via its own `.debug()` | All elements: `Debug` |
| `Clone` | The same value as a copy on bind | All elements: `Clone` |

```blink
// Eq — works because Int and Str both implement Eq
let a = (1, "hello")
let b = (1, "hello")
assert_eq(a, b)

// Ord — lexicographic comparison
let pairs = [(3, "c"), (1, "b"), (1, "a")]
let sorted = pairs.sort()
// [(1, "a"), (1, "b"), (3, "c")]

// Hash — tuples as Map keys
let mut cache: Map[(Str, Int), Result] = Map.new()
cache.insert(("users", 42), result)

// Display — string interpolation
let point = (10, 20)
io.println("Point: {point}")   // "Point: (10, 20)"
```

When an element type lacks a trait, the tuple type also lacks it, and the compiler identifies the specific element:

```
error[TraitBoundNotSatisfied]: trait bound not satisfied
 --> render.bl:5:12
  |
5 |     let sorted = shapes.sort()
  |                         ^^^^ `(Int, Canvas)` does not implement `Ord`
  |
  = note: `Canvas` does not implement `Ord` (element .1 of tuple)
  = help: implement `Ord` for `Canvas`, or sort with a comparator: `shapes.sort_by(fn(a, b) { a.0.cmp(b.0) })`
```

#### Tuples vs Structs

Tuples and structs are both product types. Use tuples for ephemeral grouping; use structs when the data has identity or the fields need names.

| Use tuples for | Use structs for |
|----------------|-----------------|
| Multiple return values: `fn pop() -> (T, Stack[T])` | Domain types: `type User { name: Str, age: Int }` |
| Iterator adapters: `enumerate() -> Iterator[(Int, T)]` | Config: `type ServerConfig { host: Str, port: Int }` |
| Map iteration: `for (k, v) in map` | Public API types |
| Temporary grouping in local scope | Anything with more than 6 fields |
| Pattern matching on pairs | Anything that needs trait impls beyond the auto-derived set |
