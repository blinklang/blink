## 3c. Protocols & Conversions

### 3c.1 Iterator Protocol

`for x in collection { }` is Blink's primary iteration construct. It requires a formal protocol: two compiler-known traits that define what "iterable" means and how iteration proceeds.

#### Two Iteration Worlds: Eager Collections, Lazy Iterators

Blink has two distinct worlds, and one door between them.

- A **collection** (`List`, `Set`, `Map`, `Range`, `Str`) is a value you already hold. Its adapter methods are **eager**: `list.map(f)` walks the list now and returns a new `List`. A collection method takes a collection and answers a collection.
- An **`Iterator[T]`** is a lazy, single-pass *recipe* for producing elements on demand. Its adapter methods are **lazy**: they build a pipeline description and touch no elements until something consumes them. An iterator method takes an iterator and answers an iterator.

The one rule that governs both worlds:

> **Collection method in, collection out. Iterator method in, iterator out. `.into_iter()` is the door.**

`.into_iter()` crosses from a collection into the lazy world; `.collect()` crosses back. There is no implicit conversion in either direction (§3c.2 — Blink has no implicit conversions), so the boundary is always visible in source.

**When an adapter's effect occurs.** An eager collection adapter takes `f: fn(...) -> ... ! _` (§3.2.2, §4.15.2). The effect row of the call is the row of `f`, and each effect of `f` occurs during the call. A lazy adapter defers its work, so the effect of `f` in `it.map(f)` belongs to the consuming call (`collect`, `fold`, a `for` loop) that runs `f`, not to the `.map` call. In v1 a lazy adapter closure is pure (*Effectful Iteration: Deferred to v2*), so this rule fixes the timing for the reserved effect row.

```blink
let names = ["Alice", "Bob", "Carol"]

let shouted = names.map(fn(n) { n.to_upper() })   // eager — shouted : List[Str]

let first_two = names
    .into_iter()                       // cross into the lazy world
    .filter(fn(n) { n.len() > 3 })
    .take(2)
    .collect()                    // cross back — first_two : List[Str]
```

**Why eager collection adapters.** A `List` is data you already have in memory; mapping over it should give you data you already have. Every mainstream ecosystem that a working programmer knows — JavaScript `Array.map`, Python list comprehensions, Kotlin `List.map`, Java requiring an explicit `.stream()` first — landed on *eager on the collection, lazy opt-in on a separate carrier*. Making `list.map` lazy imports the single most-asked lazy-evaluation footgun: a side-effecting map that is never consumed silently does nothing, with no diagnostic — which contradicts Blink's stance that under-determined behavior is a hard error, not a silent guess (§3.4 *Under-Determined Types*, `E0301`). Eager keeps evaluation order equal to source order (§2.22). (Vote: 5-0, Minimalism dissented — see below.)

**Why not one uniform rule.** Making *all* adapters lazy is one rule instead of two, and the Minimalism panelist held that line. The trade the majority accepted: the two-worlds cost is a *type mismatch on a named type* — `expected List[Int], found Iterator[Int]`, fixed by adding `.collect()` or dropping `.into_iter()` — which is loud, greppable, and self-correcting, whereas the uniform-lazy cost is a *silent no-op* that produces a wrong program with a green build. A benign, frequent, self-correcting error beats a fatal, frequent, silent one. (Minimalism dissent recorded: [Iterator Protocol rationale](../decisions/iterator-protocol.md).)

#### `Iterator[T]` — a Sealed, Lazy Carrier

`Iterator[T]` is a **built-in, sealed, opaque type**, not a user-implementable trait. Its representation is unspecified. Users cannot write `impl Iterator[Int] for Foo` — the type is closed, exactly as `Str` and `List` are closed. Its adapter surface is a sealed set of built-in methods, which no user program may extend or override.

An iterator is a **restartable recipe, not a stateful cursor.** This is forced by Blink's value semantics: values are copied on bind (§3.6, there is no `&mut self`), and there is no linearity checker to forbid aliasing. If an iterator were a mutable cursor, `let b = a` would give two handles to one advancing position, and advancing `b` would observably advance `a` — mutable state aliased through a value type, which the language forbids everywhere else. Modeling the carrier as a persistent recipe — conceptually `Unit -> Option[(T, Iterator[T])]`, the same shape as OCaml's `Seq.t` — removes the hazard: each node is re-entered, never mutated in place, so copying is free and re-traversal recomputes rather than resumes.

```blink
let evens = (0..10).into_iter().filter(fn(n) { n % 2 == 0 })
let a = evens.collect()   // [0, 2, 4, 6, 8]
let b = evens.collect()   // [0, 2, 4, 6, 8] — re-traversal recomputes; `a` is unaffected
```

The one exception is an iterator built from a mutable closure (`iter.from_fn`, below): its re-traversal behaviour is **unspecified** — it may resume rather than restart. Iterators derived from a collection via `.into_iter()` are always restartable.

#### Lazy Adapter Methods

The adapter methods on `Iterator[T]` are lazy: each returns a new iterator and touches no elements until a consuming method or a `for` loop pulls from the end. They are compiler-provided; the bodies are internal (the carrier layout is unspecified), so only signatures are shown.

These signatures show the shape that §3.6 *Method Type Parameters* lets a user trait declare. `Iterator` is sealed, so §3.6 gives the rule for user code, and this list does not.

```blink
// Transforming
fn map[U](self, f: fn(T) -> U) -> Iterator[U]
fn filter(self, predicate: fn(T) -> Bool) -> Iterator[T]
fn flat_map[U](self, f: fn(T) -> Iterator[U]) -> Iterator[U]

// Slicing
fn take(self, n: Int) -> Iterator[T]
fn skip(self, n: Int) -> Iterator[T]

// Combining
fn zip[U](self, other: Iterator[U]) -> Iterator[(T, U)]
fn enumerate(self) -> Iterator[(Int, T)]
fn chain(self, other: Iterator[T]) -> Iterator[T]

// Consuming (these drain the iterator)
fn collect(self) -> List[T]
fn fold[U](self, init: U, f: fn(U, T) -> U) -> U
fn count(self) -> Int
fn any(self, predicate: fn(T) -> Bool) -> Bool
fn all(self, predicate: fn(T) -> Bool) -> Bool
fn find(self, predicate: fn(T) -> Bool) -> Option[T]
fn for_each(self, f: fn(T))
```

`zip` and `enumerate` answer **tuples** — `Iterator[(T, U)]` and `Iterator[(Int, T)]` — never `List[List[...]]`, which would erase the element types (there is no type that is "`Int` or `T`"). (Vote: 6-0.)

**Lazy means no work until consumed.** `.map(f).filter(p)` builds a pipeline description — zero elements are processed. Elements flow through one at a time when a consuming method (`collect`, `fold`, `count`, `for_each`, `any`, `all`, `find`) or a `for` loop pulls from the end.

```blink
// Elements flow through the chain one at a time
let result = names
    .into_iter()
    .filter(fn(n) { n.len() > 3 })
    .map(fn(n) { n.to_upper() })
    .take(5)
    .collect()   // materialization point
```

**Why lazy in the iterator world.** Chaining `.map().filter().take(5)` on a million-element source would, under eager evaluation, process all million elements only to discard all but 5. Lazy evaluation processes only what is needed — if `.take(5)` is satisfied after examining 20 elements, the remaining 999,980 are never touched. Laziness is the whole point of crossing into the iterator world with `.into_iter()`; the collection world stays eager. (Vote: 5-0.)

#### `for` Loop Desugaring and `IntoIterator`

`for` iterates anything that produces an `Iterator`. The bridge is the compiler-known `IntoIterator` trait, whose one method `into_iter` is the crossing door — **the same call `.into_iter()` you write by hand** to move from a collection into the lazy world. There is one name for the crossing:

```blink
trait IntoIterator[T] {
    fn into_iter(self) -> Iterator[T]
}
```

The compiler desugars `for x in expr { body }` into:

```blink
let mut __iter = expr.into_iter()
loop {
    match __iter.next() {   // next() is not a public method
        Some(x) => { body }
        None => break
    }
}
```

`break` exits the loop; `continue` skips to the next internal pull. `expr.into_iter()` produces a fresh iterator each time, so two `for` loops over the same collection do not interfere:

```blink
let names = ["Alice", "Bob", "Carol"]
for n in names { io.println(n) }   // first pass — fresh iterator
for n in names { io.println(n) }   // second pass — new fresh iterator
```

Writing `.into_iter()` explicitly (the door of §3c.1) and letting `for` desugar to it are the same operation — `for n in names` and `for n in names.into_iter()` are equivalent, because `names.into_iter()` already yields an `Iterator[T]` and `Iterator`'s own `into_iter()` is the identity.

**`IntoIterator` is sealed in v1.** Only the built-in collections, `Channel[T]`, and `Iterator` itself (reflexively) implement it. A user type cannot yet implement `IntoIterator` directly — that extension point is deferred to v2 (see below). The built-in implementations:

| Type | `into_iter()` yields | Notes |
|------|---------------------|-------|
| `List[T]` | `T` | Elements in order |
| `Set[T]` | `T` | Insertion order (§3.6) |
| `Map[K, V]` | `(K, V)` | Key-value pairs, insertion order (§3.6) |
| `Range[T]` | `T` | Lazy: elements are produced on demand |
| `Str` | `Char` | Unicode scalar values |
| `Channel[T]` | `T` | Receives until the channel is closed and empty, then stops. Consumes what it receives, so a second loop sees only later values |
| `Iterator[T]` | `T` | Identity (returns self) |

The `Channel[T]` row is normative as a desugaring: `for v in ch { ... }` is exactly `for v in iter.from_fn(fn() { ch.recv() }) { ... }` — one `recv()` per iteration, and the loop ends on the first `None` (see §4.13 *Channel operations*).

#### Custom Iteration: `iter.from_fn`

Because `Iterator` is sealed, a custom source does not implement a trait — it *constructs* an iterator with the free function `iter.from_fn`, which wraps a closure that yields `Some(value)` per element and `None` at the end. The closure holds its state in ordinary `mut` captures, the same way every other closure in the language does:

```blink
fn fibonacci() -> Iterator[Int] {
    let mut a = 0
    let mut b = 1
    iter.from_fn(fn() {
        let v = a
        a = b
        b = v + b
        Some(v)
    })
}

let fibs = fibonacci()
    .take(10)
    .collect()   // [0, 1, 1, 2, 3, 5, 8, 13, 21, 34]

let sum_of_even_fibs = fibonacci()
    .filter(fn(n) { n % 2 == 0 })
    .take(5)
    .fold(0, fn(acc, n) { acc + n })
```

`iter.unfold(init, step)` is the same idea with the state passed explicitly rather than captured: `step` takes the current state and returns `Some((element, next_state))` or `None`.

An iterator built by `from_fn` is **one-shot**: its captured state advances as it is consumed, so re-traversing it is unspecified. This is the deliberate exception to the restartable-recipe rule above — collection-derived iterators restart, `from_fn` iterators may not.

**To make your own type iterable in v1**, expose a method that returns an iterator, and iterate that:

```blink
trait Walkable {
    fn walk(self) -> Iterator[Int]
}

impl Walkable for Tree {
    fn walk(self) -> Iterator[Int] {
        // ... build and return an iterator over the tree, e.g. via iter.from_fn
    }
}

for x in my_tree.walk() { io.println("{x}") }
```

`walk` is a plain user method that returns an `Iterator[T]`; the `for` loop then drives that carrier directly. This is one visible method call, not a materializing `.to_list()`. Because `IntoIterator` is sealed in v1, `walk` cannot be named `into_iter` and made implicit — writing `for x in my_tree` directly is the v2 extension below.

#### Sealed in v1, User `IntoIterator` Deferred to v2

Both `Iterator` and `IntoIterator` are **sealed** in v1: users construct iterators with `iter.from_fn`, but cannot implement either trait for their own types. The panel chose to stage the open extension point rather than ship it now (Vote: Phase B 3-3 → Phase D **4-2** for staging; DevOps and Minimalism dissented, wanting `IntoIterator` opened in v1).

The reasoning: unsealing is a *monotone*, non-breaking change — v2 can open `IntoIterator` to user types without invalidating a single v1 program — whereas shipping an open protocol whose central invariant (carrier persistence) cannot yet be stated in the type system is not reversible. v1's real `from_fn` usage becomes the evidence that shapes v2's open-world design, including the diagnostics and completion the open trait will need. In v2, `for x in my_tree` (no `.into_iter()`) becomes expressible by implementing `IntoIterator[T] for Tree` with `into_iter` returning the sealed carrier.

Only `IntoIterator` is the extension point that opens. `Iterator[T]` itself — the carrier type and its adapter surface — stays **sealed permanently**: a user type becomes iterable by *producing* an `Iterator` (via `into_iter`), never by *being* one. This keeps the carrier's layout and its persistence invariant fully under compiler control for all versions.

#### Effectful Iteration: Deferred to v2

The v1 iterator is **pure** — an adapter closure that performs effects is a v1 error, and `Iterator[T]` carries exactly one user-visible type parameter, now and permanently. This means `for line in file.lines() ! IO` is not expressible through the iterator protocol in v1.

The reserved design fixes one point now: when effectful lazy adapters exist, an effect of an adapter closure occurs at the consuming call, not at the adapter call (*When an adapter's effect occurs*, above). The effect row is **reserved** rather than surfaced: it never appears in v1 surface syntax or diagnostics. Because `Iterator[T]` stays a one-parameter type, v2 can widen the family to effectful iteration as a **conservative extension** — every v1 program keeps its exact typing — instead of a breaking change that would rewrite the effect signature of every function that touches an iterator. (The PLT panelist argued for threading a live effect-row variable through the v1 checker immediately; the panel reserved the design without building the checker plumbing yet.)

**Workaround for v1:** Use explicit loops with effect-performing calls:

```blink
fn process_lines(path: Str) -> Result[(), AppError] ! FS.Read, IO.Log {
    with fs.open(path)? as file {
        loop {
            match fs.read_line(file) {
                Some(line) => io.log("Line: {line}")
                None => break
            }
        }
    }
}
```

**Why defer.** Effectful iterators interact with lazy evaluation in subtle ways: when does the effect fire? Does `.map()` over an effectful iterator inherit the effect? How does effect polymorphism compose with iterator type parameters? The effect system is powerful but young. Shipping pure iterators now and designing effectful iteration once real Blink codebases reveal the right patterns avoids baking in a wrong abstraction. (Vote: 3-2, Systems and PLT dissented wanting effects in v1.)

---

### 3c.2 Type Conversions: From, Into, TryFrom, TryInto

Blink has no implicit conversions. Every type conversion is explicit, visible in source, and compiler-checked. Four compiler-known traits provide the conversion protocol.

#### The `From` Trait

```blink
trait From[T] {
    fn from(value: T) -> Self
}
```

`From[T]` is the single canonical conversion trait. To convert a value of type `T` into type `U`, implement `From[T] for U`. The conversion is infallible — it always succeeds.

```blink
type ConfigError {
    Fs(FsError)
    Parse(ParseError)
    Validation(ValidationError)
}

impl From[FsError] for ConfigError {
    fn from(e: FsError) -> ConfigError { ConfigError.Fs(e) }
}

impl From[ParseError] for ConfigError {
    fn from(e: ParseError) -> ConfigError { ConfigError.Parse(e) }
}
```

Calling convention: `TargetType.from(value)`.

```blink
let err: ConfigError = ConfigError.from(fs_error)
```

**Every type has a reflexive From impl:** `impl From[T] for T { fn from(value: T) -> T { value } }` is compiler-provided for all types.

#### The `Into` Trait (Auto-Derived, Never User-Implemented)

```blink
trait Into[T] {
    fn into(self) -> T
}
```

`Into[T]` is the mirror of `From[T]`, providing method-call syntax: `value.into()`. The compiler auto-derives `Into[U] for T` whenever `From[T] for U` exists. Users **never** implement `Into` directly — implementing `From` is the only way.

```blink
// These are equivalent:
let err: ConfigError = ConfigError.from(fs_error)
let err: ConfigError = fs_error.into()   // works because From[FsError] for ConfigError exists
```

**Why auto-derive only.** If users could implement `Into` directly, you could create incoherent pairs (`A: Into[B]` without `B: From[A]`), breaking the bidirectional guarantee. One source of truth: implement `From`, get `Into` for free. (Vote: 4-1, AI/ML dissented wanting no Into at all — but method-call syntax is important for chaining.)

**`Into` is the bound for a conversion in a generic body.** Because users never implement `Into`, `T: Into[U]` holds exactly when `From[T] for U` holds. So the bound `[T: Into[Int]]` lets a generic body call `Int.from(a)` as well as `a.into()`. With no bound, `Int.from(a)` is E0306 in the body, at its definition (§3.6 *Trait Bounds*):

```blink
fn f[T](a: T) -> Int { Int.from(a) }               // E0306, help: write `[T: Into[Int]]`
fn f2[T: Into[Int]](a: T) -> Int { Int.from(a) }   // ok: f2(3) gives 3, f2("x") is E0306 at the call
```

**A conversion into a type parameter needs a `From` bound.** When the target holds `T`, the bound is `From` on `T` itself. `a.into()` with `a: Int` and the result type `T` needs `From[Int] for T`, so the bound is `[T: From[Int]]`. When the source or the target of a conversion obligation holds a type parameter of the body, a failed conversion is E0306, in the body, at its definition. With no type parameter on either side, it is E0312:

```blink
fn h[T](a: Int) -> T { a.into() }                  // E0306, help: write `[T: From[Int]]`
fn h2[T: From[Int]](a: Int) -> T { a.into() }      // ok: `let x: Float = h2(3)` gives 3.0
```

**Convert each element with `.map`.** No impl converts `List[Int]` to `List[T]`, and no bound adds one. So `xs.into()` into `List[T]` is E0306, and no bound fixes it (§3.6 *Trait Bounds*). Convert each element with `.map`, and put the bound on `T`. The cost: `.map` builds a second list.

```blink
fn k2[T](xs: List[Int]) -> List[T] { xs.into() }   // E0306: no impl `From[List[Int]] for List[T]`

fn k3[T: From[Int]](xs: List[Int]) -> List[T] {
    xs.map(fn(x: Int) -> T { x.into() })            // ok: one conversion for each element
}

fn main() {
    let ys: List[Float] = k3([1, 2])
    io.println(ys.debug())                          // [1.0, 2.0]
}
```

#### A Generic Qualifier That Matches Two Impls

`Box.from(x)` names the type `Box` and leaves its type parameters open. The compiler finds them from the argument and from the expected type. Sometimes the argument matches more than one impl of the trait. The two impls below do not overlap: `List[T]` and `List[List[T]]` never describe one type for the same `T`, so `Box[Int]` and `Box[List[Int]]` each have one `From` impl (§3.6 *No Impl Overlap*). But the argument `[[1, 2], [3]]` matches both impls, and each gives a different type: `Box[List[Int]]` by the first, `Box[Int]` by the second.

```blink
type Box[T] { v: List[T] }

impl[T] From[List[T]] for Box[T] {
    fn from(x: List[T]) -> Box[T] { Box { v: x } }
}

impl[T] From[List[List[T]]] for Box[T] {
    fn from(x: List[List[T]]) -> Box[T] {
        let mut out: List[T] = []
        for xs in x {
            for e in xs { out.push(e) }
        }
        Box { v: out }
    }
}
```

**Refusal is the rule.** A call that matches more than one impl is `error[CannotInferType]` (E0301). The compiler reports it at the call. No impl wins because it is more specific. Blink has no specialization (§3.6 *No Impl Overlap*), so a new impl in a library can make a call an error, but it never changes which impl an existing call runs. The rule covers every trait method that a program calls through a generic type's qualifier, not only `from`. It also covers `x.into()`: the compiler derives `Into` from `From`, so the candidates are the `From` impls.

**Two things pick the impl:**

- **The expected type of the call.** An annotation on a binding, a parameter type, a return type and a field type all fix the type parameters, and then one impl matches. When the argument matches impls but the expected type fits none of them, the call is `error[TypeError]` (E0300) at the call, not E0301 or E0306 (§3.6 *A Bound Fixes the Types of a Call*).
- **The impl-qualified head** (*Impl-Qualified Calls* below). It names one impl by its full instance and needs no expected type.

Nothing else picks. A type list on the callee, as in `Box.from[Int](xs)`, binds the type parameters of `from`. `from` has none, so the call stays E0301. A type list on the type head, as in `Box[Int].from(xs)`, is an error (§3.4 *Postfix Brackets That Are Not a Type Application*).

**A later use does not pick.** In §3.4 *Under-Determined Types*, a later use can fix the type of a binding: `xs.push(1)` fixes `let mut xs = []`. An impl is not a type variable. The call chooses which function body runs, and the choice is complete at the call. A later statement does not reopen it, so a distant edit never changes which body a call runs.

**In a generic body, a `where` item and a bound are candidates too.** They have the same rank as an impl, and this rule decides between them. A `where` item and an impl that give the same types count as one candidate (§3.6 *A Bound Fixes the Types of a Call*).

```blink
fn count(b: Box[Int]) -> Int { b.v.len() }

fn flat(xs: List[List[Int]]) -> Box[Int] { Box.from(xs) }

fn main() {
    let one = Box.from([1, 2])                        // OK: only the first impl matches
    let a: Box[Int] = Box.from([[1, 2], [3]])         // OK: the annotation picks the second impl
    let b: Box[List[Int]] = Box.from([[1, 2], [3]])   // OK: the annotation picks the first impl
    let c = count(Box.from([[1, 2], [3]]))            // OK: the parameter type picks the second impl
    let d: Box[Int] = [[1, 2], [3]].into()            // OK: `into` follows the same rule
    let e = (From[List[List[Int]]] for Box[Int]).from([[1, 2], [3]])   // OK: the head names one impl
}
```

```blink
fn main() {
    let a = Box.from([[1, 2], [3]])        // COMPILE ERROR E0301: two impls match, and nothing picks
    let f = Box.from([[1, 2], [3]])        // COMPILE ERROR E0301: a later use does not pick
    let n: Int = f.v.get(0).unwrap()
    let g = Box.from[Int]([[1, 2], [3]])   // COMPILE ERROR E0301: `from` has no type parameter for `[Int]`
    let h = Box[Int].from([[1, 2], [3]])   // COMPILE ERROR: a type head takes no type list in a term position
    let i: Box[Str] = Box.from([[1, 2], [3]])   // COMPILE ERROR E0300 at `Box.from(...)`: no impl gives Box[Str]
    let j: Box[Str] = Box.from([1, 2])          // COMPILE ERROR E0300 at `Box.from([1, 2])`: the one impl gives Box[Int]
}
```

```blink
type Wrap[T] { v: T }

impl[T] From[Wrap[List[T]]] for Wrap[T] {
    fn from(w: Wrap[List[T]]) -> Wrap[T] { Wrap { v: w.v.get(0).unwrap() } }
}

fn main() {
    let w: Wrap[Int] = Wrap { v: 1 }
    let x = Wrap.from(w)                   // OK: only `From[T] for T` matches, so `x` is Wrap[Int]

    let ws: Wrap[List[Int]] = Wrap { v: [1] }
    let y = Wrap.from(ws)                  // COMPILE ERROR E0301: `From[T] for T` gives Wrap[List[Int]], the impl above gives Wrap[Int]
}
```

**The diagnostic.** The spec fixes this content, not the wording:

- Each candidate impl, with the type it gives.
- A note that a later use does not choose between them.
- One `help:`. When a `let` receives the result of the call directly, the help is an annotation, and it names each type that a candidate gives, as in `let a: Box[Int] = ...`. When no `let` receives the result (a statement, or a call that a method chain continues, as in `Box.from(xs).v.len()`), the help is one impl-qualified head for each candidate.
- For `x.into()`, the diagnostic points at `.into()` and names the `From` impls, not `Into`.

A binding that already has an annotation never gets the annotation help: when the annotation fits none of the impls, the error is E0300, with the notes and the help order of §3.6 *A Bound Fixes the Types of a Call*.

```
error[CannotInferType]: `Box.from` on `List[List[Int]]` matches more than one impl
  --> main.bl:15:13
   |
15 |     let a = Box.from([[1, 2], [3]])
   |             ^^^^^^^^ matches two impls
   |
   = note: `impl From[List[T]] for Box[T]` gives `Box[List[Int]]`
   = note: `impl From[List[List[T]]] for Box[T]` gives `Box[Int]`
   = note: a later use of `a` does not choose between them
   = help: annotate the binding with the type you want: `let a: Box[Int] = ...` or `let a: Box[List[Int]] = ...`
```

```
error[CannotInferType]: `Box.from` on `List[List[Int]]` matches more than one impl
  --> main.bl:15:13
   |
15 |     let n = Box.from([[1, 2], [3]]).v.len()
   |             ^^^^^^^^ matches two impls
   |
   = note: `impl From[List[T]] for Box[T]` gives `Box[List[Int]]`
   = note: `impl From[List[List[T]]] for Box[T]` gives `Box[Int]`
   = note: a later use does not choose between them
   = help: name the impl to use:
   |   (From[List[List[Int]]] for Box[List[Int]]).from(...)
   |   (From[List[List[Int]]] for Box[Int]).from(...)
```

#### The `TryFrom` Trait

```blink
type ConversionError {
    message: Str
    source_type: Str
    target_type: Str
}

trait TryFrom[T] {
    fn try_from(value: T) -> Result[Self, ConversionError]
}
```

`TryFrom[T]` is for fallible conversions — conversions that may fail at runtime. The error type is a fixed `ConversionError` struct carrying a human-readable message and the source/target type names.

```blink
let port = Port.try_from(user_input)?
let small: I8 = I8.try_from(big_number)?
```

**Why fixed `ConversionError`, not per-impl error types.** A generic `TryFrom[T, E]` would be more precise but creates cascading boilerplate: every TryFrom impl needs a custom error type, every call site needs a From impl to propagate that error into the caller's error type. A fixed ConversionError keeps the diagnostic story simple and eliminates trait-impl boilerplate explosion. (Vote: 3-2, Systems/PLT dissented wanting generic `TryFrom[T, E]`.)

**Refinement type integration.** Refinement types (§3b.1) auto-generate `TryFrom` impls. `type Port = Int @where(self > 0 && self <= 65535)` generates:

```blink
impl TryFrom[Int] for Port {
    fn try_from(value: Int) -> Result[Port, ConversionError] {
        if value > 0 && value <= 65535 {
            Ok(value)  // value is now Port
        } else {
            Err(ConversionError {
                message: "value {value} does not satisfy: self > 0 && self <= 65535"
                source_type: "Int"
                target_type: "Port"
            })
        }
    }
}
```

#### The `TryInto` Trait (Auto-Derived, Never User-Implemented)

```blink
trait TryInto[T] {
    fn try_into(self) -> Result[T, ConversionError]
}
```

`TryInto[T]` is the mirror of `TryFrom[T]`, as `Into` is the mirror of `From`. The compiler auto-derives `TryInto[U] for T` whenever `TryFrom[T] for U` exists. This includes each `TryFrom` impl that a refinement type gets, so `Int` implements `TryInto[Port]`. Users never implement `TryInto`. A hand-written `impl TryInto[...] for ...` is a compile error, the same as a hand-written `Into` impl. The help says to implement `TryFrom` instead.

```blink
let port: Result[Port, ConversionError] = 8080.try_into()   // the same as Port.try_from(8080)
```

`T: TryInto[U]` holds exactly when `TryFrom[T] for U` holds. So the bound `[T: TryInto[Int]]` lets a generic body call `Int.try_from(a)`. With no bound, the call is E0306 in the body (§3.6 *Trait Bounds*):

```blink
fn g[T](a: T) -> Result[Int, ConversionError] { Int.try_from(a) }                // E0306, help: write `[T: TryInto[Int]]`
fn g2[T: TryInto[Int]](a: T) -> Result[Int, ConversionError] { Int.try_from(a) } // ok: g2(3) gives Ok(3)

fn t[T](a: Int) -> Result[T, ConversionError] { a.try_into() }                  // E0306, help: write `[T: TryFrom[Int]]`
fn t2[T: TryFrom[Int]](a: Int) -> Result[T, ConversionError] { a.try_into() }   // ok: the target `T` has the bound

impl TryInto[Int] for Str { ... }   // compile error: users never implement `TryInto`
                                    //   help: write `impl TryFrom[Str] for Int` instead
```

This section does not decide whether `From[T] for U` also gives `TryFrom[T] for U`.

#### Compiler-Known Conversion Traits

| Trait | Compiler behavior |
|-------|------------------|
| `From[T]` | Infallible conversion. User-implemented. Enables `Into` auto-derivation. |
| `Into[T]` | Auto-derived from `From`. Provides `.into()` method-call syntax. Never user-implemented. |
| `TryFrom[T]` | Fallible conversion returning `Result[Self, ConversionError]`. User-implemented. Auto-generated for refinement types. Enables `TryInto` auto-derivation. |
| `TryInto[T]` | Auto-derived from `TryFrom`. Provides `.try_into()` method-call syntax. Never user-implemented. |

#### The `?` Operator and Error Types

The `?` operator is early-return sugar for unwrapping `Result[T, E]` and `Option[T]`. A misused `?` is a compile error. Four rules govern its behavior:

**Rule 1: Operand must be `Result[T, E]` or `Option[T]`.** Using `?` on any other type is a compile error (E0502).

**Rule 2: `?` on `Result[T, E]` requires the enclosing function to return `Result[U, E2]`.** The function's return type must be a `Result`. If not, it is a compile error (E0508). Desugaring:

```blink
// expr? where expr : Result[T, E] desugars to:
match expr {
    Ok(val) => val
    Err(e) => return Err(e)   // e must match the function's error type exactly
}
```

In a `main` with no result type, the help of E0508 gives the full repair: the result type `Result[(), E]` with the real error type, and the last line `Ok(())` (§2.1 *The result of `main`*):

```blink
fn load() -> Result[Int, Str] {
    Err("no config")
}

fn main() {
    let n = load()?      // error[QuestionMarkResultInNonResult]
                         //   help: write `fn main() -> Result[(), Str]`, and add `Ok(())` as the last line
    io.println("{n}")
}
```

With the result type and no `Ok(())`, the body has the wrong type. The help names the missing line:

```blink
fn load() -> Result[Int, Str] {
    Err("no config")
}

fn main() -> Result[(), Str] {
    let n = load()?
    io.println("{n}")    // error[TypeError]: help: add `Ok(())` as the last line
}
```

**Rule 3: `?` on `Option[T]` requires the enclosing function to return `Option[U]`.** The function's return type must be an `Option`. If not, it is a compile error (E0509). Desugaring:

```blink
// expr? where expr : Option[T] desugars to:
match expr {
    Some(val) => val
    None => return None
}
```

```blink
fn find_user_email(id: Int) -> Option[Str] ! DB {
    let user = db.find_user(id)?    // returns None if user not found
    let profile = db.get_profile(user.id)?  // returns None if no profile
    Some(profile.email)
}
```

`main` cannot return an `Option` (§2.1), so in a `main` the help of E0509 does not name that result type. It names `.ok_or(...)`, which makes a `Result`, and `match`:

```blink
fn first_arg() -> Option[Str] {
    None
}

fn main() {
    let name = first_arg()?     // error[QuestionMarkOptionInNonOption]
                                //   help: write `first_arg().ok_or("...")?` in a `fn main() -> Result[(), Str]`
                                //         that ends with `Ok(())`, or use `match`
    io.println(name)
}
```

**Rule 4: For `Result[T, E1]`, the error type must exactly match the function's `Result[U, E2]` — `E1 == E2`.** There is no automatic `.into()` call on the error variant. Mismatched error types produce E0512.

```blink
fn read_config(path: Str) -> Result[Config, ConfigError] ! FS.Read {
    // COMPILE ERROR E0512: ? error type mismatch —
    //   inner type `FsError` does not match function return error type `ConfigError`
    let text = fs.read(path)?

    // Fix: explicit conversion with .map_err()
    let text = fs.read(path)
        .map_err(fn(e) { ConfigError.from(e) })?
    let parsed = toml.parse(text)
        .map_err(fn(e) { ConfigError.from(e) })?
    validate(parsed)
        .map_err(fn(e) { ConfigError.from(e) })?
    Ok(parsed)
}
```

**No cross-type `?`.** Using `?` on `Option[T]` in a function returning `Result[U, E]` — or vice versa — is a compile error. There is no implicit wrapping of `None` into `Err(NoneError)`. If you need to convert between Option and Result, use explicit methods:

```blink
fn load_user(id: Int) -> Result[User, AppError] ! DB {
    // Option → Result: use .ok_or() or match
    let user = db.find_user(id)
        .ok_or(AppError.NotFound("user {id}"))?
    Ok(user)
}
```

**Why no auto-conversion.** Blink explicitly rejected implicit conversions. Auto-calling `.into()` on `?` is implicit conversion — the error type changes without visible syntax at the call site. Explicit `.map_err()` makes every conversion visible, greppable, and unambiguous. Start strict, can relax later; can never tighten without breaking code. (Vote: 4-1, DevOps dissented wanting auto-conversion with strong diagnostics. Reaffirmed 5-0 during `?` operator validation deliberation.)

**Why both Result and Option.** `?` is fundamentally early-return sugar on the "failure" branch of a sum type. For `Result` that branch is `Err(e)`, for `Option` it is `None`. The same control flow pattern applies to both — forcing different syntax for structurally identical operations would be an arbitrary distinction. (Vote: 5-0.)

**`?` inside test bodies.** A `test "..." { body }` block has no written return type, but `?` is permitted inside its body. The compiler implicitly elaborates the body to `Result[(), TestError]` whenever any `?` appears, and rewrites each `Err`/`None` arm to render via `Display[E]` into a sealed `TestError` carrier. `Display[E]` is required at every `?` site (E0514 if missing). The same elaboration rule applies in `blink check` and in every build. See §2.20 *Error Propagation: `?` in Test Bodies* for the full lowering. Closures passed to ordinary higher-order functions (`for_each` and any user-callable HOF) do **not** inherit this elaboration and continue to obey Rules 2 and 3 against their own return types. The one exception is the property closure given as the **direct syntactic argument** of the `prop_check` intrinsic: it is a closed test-grammar surface (the runner is its sole caller, like the test body) and receives the same `Result[(), TestError]` elaboration on its own account — see §2.20 *Property-Based Testing*. A `prop_check` argument bound to a `let` first is a value, not a closed surface, and obeys Rules 2/3 normally. (Vote: 6-0 implicit elaboration, 6-0 `TestError` carrier shape, 5-1 explicit reject of annotation form; `prop_check` direct-argument elaboration follow-up 6-0.)

---

### 3c.3 Numeric Conversions

Numeric types support both named conversion methods (for discoverability) and From/TryFrom impls (for generic programming). Named methods are sugar over the trait impls — one source of truth.

**The `to_` rule for scalars.** On the built-in scalar types (`Int`, `Float`, `F32`, `Bool`, `Char` and the sized integers), every `to_` conversion method is sugar over a `From` or `TryFrom` impl. `.to_X()` stands for `From` and returns `X`. `.to_X_checked()` stands for `TryFrom` and returns `Result[X, ConversionError]`. A scalar has no `to_` method without such an impl. The rule covers a method `to_X` or `to_X_checked` where `X` names a type (`to_int`, `to_u64`). A `to_` method whose suffix names no type, such as `Float.to_bits`, `Int.to_bits` or `Char.to_digit`, is not a conversion and has no `From` impl behind it. Rendering a scalar as text is not a conversion: it goes through `Display` (`x.display()` or `"{x}"`, §3.6 *Display Format Protocol*), not through a `to_str` method.

#### Widening Conversions (Infallible — `From`)

Widening conversions never lose information. They are implemented via `From` and also available as named methods.

| From | To | Method | Notes |
|------|----|--------|-------|
| `I8` | `I16`, `I32`, `Int` | `.to_i16()`, `.to_i32()`, `.to_int()` | Sign-extends |
| `I16` | `I32`, `Int` | `.to_i32()`, `.to_int()` | Sign-extends |
| `I32` | `Int` | `.to_int()` | Sign-extends |
| `U8` | `U16`, `U32`, `U64`, `I16`, `I32`, `Int` | `.to_u16()`, `.to_u32()`, `.to_u64()`, `.to_i16()`, `.to_i32()`, `.to_int()` | Zero-extends |
| `U16` | `U32`, `U64`, `I32`, `Int` | `.to_u32()`, `.to_u64()`, `.to_i32()`, `.to_int()` | Zero-extends |
| `U32` | `U64`, `Int` | `.to_u64()`, `.to_int()` | Zero-extends |
| `U64` | — | — | No infallible widening (would need U128 or Int is 64-bit signed) |
| `Int` | `Float` | `.to_float()` | Loses precision for \|n\| > 2^53 |
| `F32` | `Float` | `.to_float()` | Exact: every `F32` value is a `Float` value |
| `Float` | — | — | No infallible widening target |

```blink
// Via named method
let f = my_int.to_float()

// Via From trait (equivalent)
let f = Float.from(my_int)

// In generic code
fn widen[T: From[U8]](byte: U8) -> T { T.from(byte) }
```

**Int -> Float precision note.** `Int` (64-bit signed) to `Float` (64-bit IEEE 754) is classified as widening because no integer value causes a runtime failure. However, integers with absolute value greater than 2^53 lose precision. The compiler emits warning W0350 when a literal integer outside the exact-float range is converted:

```
warning[W0350]: lossy conversion
 --> math.bl:12:15
  |
12|     let f = (9007199254740993).to_float()
  |             ^^^^^^^^^^^^^^^^^^^^^^^^^^^ Int value exceeds Float's exact integer range (2^53)
  |
  = note: value will be rounded to nearest representable Float
```

#### Narrowing Conversions (Fallible — `TryFrom`)

Narrowing conversions may fail at runtime. They return `Result[T, ConversionError]`.

| From | To | Method | Fails when |
|------|----|--------|-----------|
| `Float` | `Int` | `.to_int_checked()` | NaN, Infinity, fractional part, out of Int range |
| `Float` | `I8`..`I32`, `U8`..`U64` | `.to_i8_checked()` etc. | Same + out of target range |
| `Float` | `F32` | `.to_f32_checked()` | A finite value rounds to an infinity (out of `F32` range) |
| `Int` | `I8`, `I16`, `I32` | `.to_i8_checked()` etc. | Value outside target range |
| `Int` | `U8`, `U16`, `U32`, `U64` | `.to_u8_checked()` etc. | Negative, or exceeds target max |
| `U64` | `Int` | `.to_int_checked()` | Value > Int max (2^63 - 1) |
| larger unsigned | smaller unsigned | `.to_u8_checked()` etc. | Exceeds target max |
| signed | unsigned (same/smaller) | `.to_u8_checked()` etc. | Negative |
| unsigned | signed (same width) | `.to_i8_checked()` etc. | Exceeds signed max |

```blink
// Via named method
let n = my_float.to_int_checked()?

// Via TryFrom trait (equivalent)
let n = Int.try_from(my_float)?

// Truncating (non-checked) — explicit intent
let n = my_float.truncate()  // rounds toward zero, panics on NaN/Inf
```

**When a narrowing fails.** A `TryFrom` conversion fails only when the target type has no value for the result. `F32` has a value near every finite `Float` in its range, so the conversion rounds, and only a value out of range fails. `Int` has no value for a fractional part, so `Float` to `Int` fails on a fraction. This one rule gives both rows of the table.

**`Float` to `F32`.** `f.to_f32_checked()` and `F32.try_from(f)` round `f` to the nearest `F32`, ties to even. They do not check that the result is exact: `0.1` gives `Ok`, and the `F32` it holds is not equal to the `Float` 0.1. They fail only when a finite value rounds to an infinity. A NaN gives a NaN, and an infinity gives the infinity with the same sign.

```blink
let a = (0.1).to_f32_checked()       // Ok(0.1): the F32 nearest to 0.1
let b = (3.5e38).to_f32_checked()    // Err(ConversionError): out of F32 range
let c = (-3.5e38).to_f32_checked()   // Err(ConversionError): out of F32 range
let d = Float.NAN.to_f32_checked()   // Ok(F32.NAN)
let e = Float.INF.to_f32_checked()   // Ok(F32.INF)
let g = (1e-50).to_f32_checked()     // Ok(0.0): it rounds to zero, and that is not a failure
let h = F32.try_from(0.1)            // Ok(0.1): the same call as a
let k = (3.5e38).to_f32_checked().unwrap()   // RUNTIME PANIC: out of F32 range
```

There is no `From[Float] for F32`, so there is no `F32.from(f)` and no `f.to_f32()`. There is no call that converts every `Float` to an `F32` without a `Result`. A float literal needs no conversion: at an `F32` site it is an `F32` (§3.2 *Float literal value*). The help of each error names `to_f32_checked()`:

```blink
let f = 2.5
let a = F32.from(f)         // error[NoConversionImpl]: no impl From[Float] for F32
                            //   help: f.to_f32_checked() or F32.try_from(f)
let b = f.to_f32()          // error[UnresolvedMethod]: Float has no method to_f32
                            //   help: f.to_f32_checked()
let c: F32 = 2.5            // OK: the literal is F32
```

A literal rounds one time, and a run-time conversion of the same decimal rounds two times. For a small number of decimals the two `F32` values are one unit in the last place apart (§3.2 *Float literal value*).

**Integers with no `From` impl.** `U64` to `Int`, and `Int` to an unsigned type, have only the checked methods in the table above. The unchecked name is an error. Between `Int` and `U64` the author can want the value or the bits (§3.2.3 *Bit patterns*). So the help lists both, the value first, and neither fix is machine-applicable:

```blink
fn f(u: U64, n: Int) {
    let a = u.to_int()      // error[UnresolvedMethod]: U64 has no method to_int
                            //   help: u.to_int_checked() keeps the value, and is Err above Int max
                            //   help: Int.from_bits(u) keeps the bits, and a large value becomes negative
    let b = n.to_u64()      // error[UnresolvedMethod]: Int has no method to_u64
                            //   help: n.to_u64_checked() keeps the value, and is Err below 0
                            //   help: n.to_bits() keeps the bits
    let c = n.to_u32()      // error[UnresolvedMethod]: Int has no method to_u32
                            //   help: n.to_u32_checked()
    let d = n.to_u8()       // error[UnresolvedMethod]: Int has no method to_u8
                            //   help: n.to_u8_checked()
}
```

**Why both methods and trait impls.** Named methods (`.to_float()`, `.to_int_checked()`) are discoverable via LSP autocomplete — type `my_int.to_` and see available conversions. From/TryFrom impls enable generic conversion-bounded functions. Different use cases: methods for explicit call sites, traits for generic programming. (Vote: 4-1, AI/ML dissented wanting traits only.)

#### No Mixed-Type Arithmetic

Operands to arithmetic operators must be the same type. There is no implicit numeric promotion.

```blink
let x: Int = 42
let y: Float = 3.14
let z = x + y   // COMPILE ERROR: Int + Float not defined

// Fix: explicit conversion
let z = x.to_float() + y   // OK
```

This is unchanged from §2.19 and §3.6 — stated here for completeness.

**The help names the conversion.** When a sized integer meets an `Int`, as an operand or as an argument, the `TypeError` names the method that converts it. It is `.to_int()` where that widening exists, and the checked method where the value may not fit. `U64` and `Int` have no widening in either direction, so the help is the pair of lines from *Narrowing Conversions*:

```blink
fn takes_int(n: Int) {}
fn takes_u16(n: U16) {}
fn takes_u64(n: U64) {}

fn g(n: Int, small: U16, big: U64) {
    let a = n + small       // error[TypeError]: Int + U16
                            //   help: small.to_int()
    takes_int(small)        // error[TypeError]: expects Int, got U16
                            //   help: small.to_int()
    takes_u16(n)            // error[TypeError]: expects U16, got Int
                            //   help: n.to_u16_checked()
    takes_int(big)          // error[TypeError]: expects Int, got U64
                            //   help: big.to_int_checked() keeps the value
                            //   help: Int.from_bits(big) keeps the bits
    takes_u64(n)            // error[TypeError]: expects U64, got Int
                            //   help: n.to_u64_checked() keeps the value
                            //   help: n.to_bits() keeps the bits
}
```

(Panel vote: 6-0. See [integer bit patterns rationale](../decisions/integer-bit-patterns.md).)

#### Char Conversions

`Char` (Unicode scalar value) participates in the conversion system via `From`/`TryFrom` traits and named methods, following the same dual-API pattern as numeric types (§3c.3). `Char` is not a numeric type — it does not implement arithmetic traits — but its codepoint representation is an integer, so conversions between `Char` and `Int` are well-defined.

##### Char → Int (Infallible — `From`)

Every `Char` is a Unicode scalar value in the range 0x0000–0x10FFFF (excluding surrogates). This always fits in `Int` (i64), so the conversion is infallible.

| From | To | Method | Trait | Notes |
|------|----|--------|-------|-------|
| `Char` | `Int` | `.to_int()` | `From[Char] for Int` | Returns Unicode codepoint value |

```blink
let c = 'A'
let n = c.to_int()         // 65
let n = Int.from(c)        // 65 (equivalent, via From trait)

// In generic code
fn to_number[T: From[Char]](c: Char) -> T { T.from(c) }
```

To read a digit character as its numeric value, use `c.to_digit(radix)` (§3.2.4), not `c.to_int() - '0'.to_int()`: `'7'.to_digit(10)` is `Some(7)`, and a non-digit gives `None`.

**Note.** `.to_int()` returns the Unicode codepoint value, not an ASCII code. For ASCII characters the values coincide, but `'é'.to_int()` returns `233`, not an error. `Char` does not implement `Add`, `Sub`, or other arithmetic traits — use `.to_int()` to perform arithmetic on codepoint values, then convert back.

##### Int → Char (Fallible — `TryFrom`)

Not all integers are valid Unicode scalar values. Surrogate codepoints (0xD800–0xDFFF) and values above 0x10FFFF are rejected at runtime.

| From | To | Method | Trait | Fails when |
|------|----|--------|-------|-----------|
| `Int` | `Char` | `Char.from_code_point(n)` | `TryFrom[Int] for Char` | Surrogate (0xD800–0xDFFF) or > 0x10FFFF or negative |

```blink
let c = Char.from_code_point(65)?      // Ok('A')
let c = Char.from_code_point(0xD800)?  // Err(ConversionError)
let c = Char.from_code_point(-1)?      // Err(ConversionError)

// Via TryFrom trait (equivalent)
let c = Char.try_from(0x1F600)?        // Ok('😀')

// Round-trip
let n = 'Z'.to_int()                   // 90
let c = Char.from_code_point(n)?       // Ok('Z')
```

The named method `Char.from_code_point(n)` is the idiomatic form. It is sugar over `TryFrom[Int] for Char` and returns `Result[Char, ConversionError]`. The `ConversionError` message includes the invalid value (e.g., `"55296 is not a valid Unicode scalar value"`).

##### Char → Str (Infallible — `From`)

Every `Char` can be encoded as a single-codepoint UTF-8 string. This conversion is total.

| From | To | Method | Trait |
|------|----|--------|-------|
| `Char` | `Str` | `.to_str()` | `From[Char] for Str` |

```blink
let s = 'A'.to_str()      // "A"
let s = Str.from('é')     // "é" (via From trait)

// Useful in method chains
let vowels = "hello"
    .into_iter()
    .filter(fn(c) { "aeiou".contains(c.to_str()) })
    .map(fn(c) { c.to_str() })
    .collect()
```

**When to use `.to_str()` vs interpolation.** Use `"{c}"` when embedding a `Char` in a larger string. Use `c.to_str()` when a standalone `Str` value is needed — function arguments, map/collect chains, struct fields. Both produce identical output; the choice is contextual, not semantic.

##### Summary Table

| Conversion | Direction | Method | Trait | Fallible? |
|------------|-----------|--------|-------|-----------|
| Char → Int | widening | `.to_int()` | `From[Char] for Int` | No |
| Int → Char | narrowing | `Char.from_code_point(n)` | `TryFrom[Int] for Char` | Yes |
| Char → Str | encoding | `.to_str()` | `From[Char] for Str` | No |

(Vote: Q1 4-1, Q2 4-1, Q3 5-0. See [Char Conversions rationale](../decisions/char-conversions.md).)

##### Int, Float, Bool → Str (Rendering — `Display`)

`Int`, `Float` and `Bool` have no `From` impl into `Str`, so by the `to_` rule above they have no `to_str` method. They render through `Display`:

```blink
let s = 42.display()          // "42"
let t = "{2.5} and {true}"    // "2.5 and true"
```

`'a'.to_str()` compiles and `5.to_str()` does not, because `From[Char] for Str` exists and `From[Int] for Str` does not. A `Char` is one Unicode scalar value, and `to_str` encodes it as a one-character `Str` without loss. An `Int` has no single `Str` encoding that the type fixes; its text is how `Display` renders it. A call to `to_str` or `to_string` on `Int`, `Float` or `Bool` is `UnresolvedMethod` (E0505), with a fix that rewrites it to `display()` (§3.6 *Display Format Protocol*).

(Vote: Q1 5-1, Q2 5-1. See [Scalar → Str rationale](../decisions/scalar-to-str.md).)

---

### 3c.4 Method Resolution

When the compiler encounters `x.foo(args)`, it must determine what `foo` means. Blink has three kinds of entities reachable via dot syntax: struct fields, trait methods, and effect handle operations. This section specifies the resolution algorithm.

#### The Rule: Dot Means Method

`x.foo(args)` is **always** a method call — the compiler searches for a trait method named `foo` on the type of `x`. It is never a field access followed by a call.

To call a function stored in a struct field, use explicit parenthesized field access:

```blink
type Button {
    on_click: fn() -> ()
    label: Str
}

let b = Button { on_click: fn() { io.println("clicked") }, label: "OK" }
b.on_click()       // COMPILE ERROR: no method `on_click` found for type `Button`
(b.on_click)()     // OK: field access, then call the fn() value
```

**Why not auto-call fields.** If `x.foo()` could mean both "call method foo" and "access field foo (which is callable), then call it," the compiler needs a priority rule, and adding a trait impl to a type could silently change which code runs at existing call sites. Separating the two syntactically — `.foo()` for methods, `(x.foo)(args)` for field-calls — makes every call site unambiguous. The `(x.foo)(args)` form is explicit: it says "I know this is a field, I want to call it."

#### Field Access (No Parens)

Plain `x.foo` without parentheses is always field access. It is valid only when `foo` is a field of x's type.

```blink
type User {
    name: Str
    age: Int
}

let u = User { name: "Alice", age: 30 }
u.name      // "Alice" — field access
u.age       // 30 — field access
u.name()    // method call: searches traits for `name(self) -> ?` on User
```

This means field access and method calls occupy distinct syntactic positions: `x.foo` is a field, `x.foo()` is a method. No ambiguity.

#### Trait Method Lookup

When the compiler sees `x.foo(args)`, it searches the candidate impls for x's type, looking for a method named `foo` with a compatible signature. §3.6 *Impl visibility* gives the candidates: each impl in the type's own package whose trait is visible, and each other impl whose trait is in scope at the call site. The search follows these rules:

1. **Single match.** Exactly one candidate trait has `foo` for this type → call it.
2. **No match.** No candidate trait has `foo` for this type → compile error E0505 (`UnresolvedMethod`).
3. **Multiple matches.** Two or more candidate traits have `foo` for this type → compile error E0522 (`AmbiguousMethodCall`) with a disambiguation hint.

**E0505 help for a trait not in scope.** Suppose an impl for the receiver's type, of a trait that has `foo`, lives in the type's package or in a package that the current package declares as a dependency, and the trait is visible at the call site. Then E0505 names that trait by the rule of §10.6 *Names in Diagnostics* and gives the import line as a machine-applicable fix (§8.6). When the file already has a whole-module import of the trait's module, the note says that this import does not bring trait methods into method-call scope, and the fix changes that line in place to a selective import. When several traits match, the help may rank them and stop the list with "and N more". The spec fixes this content, not the wording and not how the compiler finds the impls. A tool may also search more widely, for example the whole workspace in the language server.

```
error[UnresolvedMethod]: no method `zap` in scope for type `Ctl`
 --> app.bl:6:7
  |
6 |     c.zap()
  |       ^^^ `Extra (ext)` has `zap` for `Ctl`, but `Extra` is not in scope
  |
  = note: `import ext` does not bring trait methods into method-call scope
  = help: change `import ext` to `import ext.{Extra}`
```

```blink
trait Serializable {
    fn serialize(self) -> Str
}

trait Debuggable {
    fn serialize(self) -> Str
}

impl Serializable for Config {
    fn serialize(self) -> Str { /* JSON */ }
}

impl Debuggable for Config {
    fn serialize(self) -> Str { /* debug format */ }
}

let c = Config { /* ... */ }
c.serialize()                // COMPILE ERROR: ambiguous — found in Serializable and Debuggable
Serializable.serialize(c)    // OK: qualified call, JSON format
Debuggable.serialize(c)      // OK: qualified call, debug format
```

```
error[AmbiguousMethodCall]: ambiguous method call
 --> config.bl:20:1
  |
20| c.serialize()
  |   ^^^^^^^^^ method `serialize` found in multiple traits
  |
  = note: `serialize` is defined in both `Serializable` and `Debuggable`
  = help: use qualified syntax to disambiguate:
  |   Serializable.serialize(c)
  |   Debuggable.serialize(c)
```

#### Qualified Method Calls

Any trait method can be called using qualified syntax: `TraitName.method(receiver, args)`. The receiver is passed explicitly as the first argument (the `self` parameter). When the method declares `mut self`, the call changes that first argument, as `receiver.method(args)` does, and it needs a mutable root (§3.6 *Writes Through `mut self`*). A method without `self` (an associated function) has no receiver to pass; *Impl-Qualified Calls* below gives its form.

The call resolves on the receiver's type, as `receiver.method(args)` does. When that type has no impl of the trait, the call is `UnresolvedMethod` (E0505). `Never` has only the impls that §3.2 *Built-in Types* lists for it, so `Clone.clone(panic("x"))` is valid, and `Sized.len(panic("x"))` is E0505, as `panic("x").len()` is.

```blink
// Unqualified — works when unambiguous
user.display()

// Qualified — always works, required when ambiguous
Display.display(user)

// Qualified with trait bound
fn show[T: Display](val: T) -> Str {
    Display.display(val)   // equivalent to val.display()
}
```

Qualified syntax is also useful for calling a specific trait's default method, or a `final` (sealed) default whose body is fixed by the trait — like `Display.display`, which is always defined as `let sb = StringBuilder.new(); self.fmt(sb); sb.to_str()` regardless of which type implements `Display`.

Qualified call is a *call-site* mechanism, not a *super-call* mechanism. Inside an `impl` block overriding an open trait default, writing `Trait.method(self, ...)` does not reach the trait's default body — it resolves to the same method the call site sees, which is the impl's override. Blink has no method-resolution-order chain to walk back through. If an override needs the default's body, factor that body into a free helper function and call the helper from both sites. See §3.6 *The `final` Modifier* for the replace-only override rule.

**A type name does not qualify a method.** The qualifier of a method call is a trait (`Display.display(user)`) or an impl (`(Display for User).display(u)`). It is never a type. `User.display(user)` and `Int.abs(-3)` are `MethodThroughTypeName` (E0567): `display` and `abs` take `self`, and the `T.` namespace holds no method that takes `self` (§3.4 *A method called through its type name*). The fix is `user.display()`. With one owner, a trait that a program can write and that is not sealed also gets a help line (`Display.display(user)`).

```blink
@derive(Display)
type User { name: Str }

fn main() ! IO {
    let user = User { name: "Ada" }
    let a = Display.display(user)   // OK: names the trait
    let b = user.display()          // OK
    let c = User.display(user)      // COMPILE ERROR E0567: fix `user.display()`; help also `Display.display(user)`
    io.println("{a} {b} {c}")
}
```

**The trait-qualified name with no call.** `Display.display` with no argument list is a function value. A method that declares `mut self` is not a value (E0610). A method that takes plain `self` has the type `fn(Self, ..) -> R`, and the expected type fixes `Self` through the receiver parameter. With nothing to fix it, the name is E0301, and with a fixed `Self` that has no impl of the trait, it is E0306. A name that is an associated function is an error (*Impl-Qualified Calls* below). The rule and its examples are in §3.4 *A trait-qualified method named as a value*.

```blink
type User { name: Str }

impl Display for User {
    fn fmt(self, mut sb: StringBuilder) { sb.write(self.name) }
}

fn main() ! IO {
    let users = [User { name: "Ada" }]
    let names = users.map(Display.display)   // OK: Self = User, names: List[Str]
    let show = Display.display               // COMPILE ERROR E0301: nothing fixes `Self`
    io.println("{names.len()}")
}
```

#### Impl-Qualified Calls

`Trait.method(receiver, args)` gets `Self` from its receiver. An associated function has no receiver, so that form cannot say which type's impl to call. When two traits give one type an associated function with the same name, the unqualified call `Type.fn()` is E0522, and the program needs a form that names both the trait and the type. That form is the **impl-qualified call**:

```blink
trait Alpha { fn make() -> Self }
trait Beta { fn make() -> Self }

type Widget { v: Int }

impl Alpha for Widget { fn make() -> Self { Widget { v: 1 } } }
impl Beta for Widget { fn make() -> Self { Widget { v: 2 } } }

fn main() {
    let a = Widget.make()                // COMPILE ERROR E0522: `make` is in Alpha and Beta
    let b = Alpha.make()                 // COMPILE ERROR E0568: no receiver, so no `Self`
    let c = (Alpha for Widget).make()    // OK: Widget { v: 1 }
    let d = (Beta for Widget).make()     // OK: Widget { v: 2 }
}
```

The head `(Trait for Type)` uses the same words in the same order as the header `impl Trait for Type`. It selects that impl. The call then takes any method of the trait, with `Self` set to `Type` and with the parameters the trait declares for that method. Resolution is fixed at type check, as for every other call (*Built-in Type Method Dispatch* below), and the call runs that impl's method.

The rules:

- **A trait instance on the left, a type on the right.** A generic trait takes its full instance, so `(From[U8] for Widget)` and `(From[Char] for Widget)` select different impls. Inside a generic function the type may be a type parameter, under its own name: `(Alpha for T).make()` needs the bound `T: Alpha`.
- **Only a callee head.** `(Trait for Type)` is valid only directly before `.method(`. It is not a type and not a value: `let m = (Alpha for Widget)` and `(Alpha for Widget).make` without a call are errors. The help for the second names the repair, a closure that makes the call: `fn(n) { (Alpha for Widget).make(n) }`.
- **The type must implement the trait.** If it does not, the call is `TraitBoundNotSatisfied` (E0306), reported at the head.
- **The method must belong to the trait.** A method that the trait does not declare is a compile error, the same as `Trait.method(x)` with a method the trait does not have.
- **A method's own type parameters** follow §3.4 *Explicit Type Application*, as for any callee.
- **The left side must name a trait.** If it does not, the error is `TypeNotTrait` (E0740), reported at the name. The same error covers every other slot that expects a trait, bare or qualified: a bound, a `where` constraint, the trait of an impl header, a supertrait clause and the argument of `@derive(...)`. A module qualifier does not change it (§10.1 *Qualified Access*). The most likely cause in a call head is the order of Rust's `<Widget as Alpha>`: `(Widget for Alpha)`. When the left side resolves to a type and the right side resolves to a trait, the note says which side is the trait, and the help gives the corrected head `(Alpha for Widget)`. When either name does not resolve, or the kinds are not swapped, the help suggests no swap, and an unresolved name keeps its own error. The spec fixes this content, not the wording.

```blink
fn pair[T: Alpha + Beta]() -> (T, T) {
    ((Alpha for T).make(), (Beta for T).make())    // the type parameter, under its own name
}

let w = (From[U8] for Widget).from(b)              // a generic trait, with its full instance

let x = (Widget for Alpha).make()   // COMPILE ERROR E0740: `Alpha` is a trait; write `(Alpha for Widget)`

impl Widget for Alpha { }           // COMPILE ERROR E0740: `Widget` is a type, not a trait
fn f[U: Widget](u: U) { }           // COMPILE ERROR E0740: `Widget` is a type, not a trait
```

```
error[TypeNotTrait]: the left side of `for` must name a trait
 --> main.bl:9:10
  |
9 | let x = (Widget for Alpha).make()
  |          ^^^^^^^^^^^^^^^^ `Widget` is a type and `Alpha` is a trait
  |
  = note: the head is `(Trait for Type)`, in the same order as `impl Trait for Type`
  = help: write `(Alpha for Widget).make()`
```

**A method with a receiver.** The head also works on a method that takes `self`, and then the receiver is the first argument: `(Display for User).display(u)` is the same call as `Display.display(u)`. The rule is one rule for every method: select the impl, then call the method with its declared parameters. The shorter `Trait.method(x)` stays the normal form for a call with a receiver. Help text and documentation print that form, and `blink fmt` never rewrites either form to the other.

**An associated function through its trait.** `Alpha.make()` and `From.from(3)` are `AssociatedFnThroughTrait` (E0568). The head is "`From.from` takes no `self`, so the call names no type whose impl to run", and the span is the call. The name with no call, `Alpha.make` or `xs.map(From.from)`, is the same error at the reference (§3.4 *A trait-qualified method named as a value*). The code is not TypeError (E0300). The head `(Alpha for Widget).make` with no call is not this error: it stays "not a value", as the *Only a callee head* rule above says.

**No inference of `Self`.** `Alpha.make()` stays an error even when an expected type is present, as in `let w: Widget = Alpha.make()`. The error's help gives the impl-qualified form. Inference of `Self` from the expected type is not part of the language. A later version can add it without a change to the meaning of any program that compiles today.

**E0522 help.** The note names each owner trait by the rule of §10.6 *Names in Diagnostics*: bare when its bare name resolves to it at the call, as `Alpha` does below, and as `Trait (module)` when it does not. For an owner that is a candidate because an import puts it in scope, the note also names that import. When the ambiguous call has a receiver, the help keeps one `Trait.method(x)` line per owner, as in *Trait Method Lookup* above. When the ambiguous method is an associated function, the help gives one impl-qualified line per owner, each one a line the user can paste without edits:

```
error[AmbiguousMethodCall]: ambiguous method call
 --> main.bl:10:13
   |
10 |     let a = Widget.make()
   |                    ^^^^ method `make` found in multiple traits
   |
   = note: `make` is defined in both `Alpha` and `Beta` for `Widget`
   = help: use an impl-qualified call to choose one:
   |   (Alpha for Widget).make()
   |   (Beta for Widget).make()
```

When the reference has no call, as in `xs.map(Widget.make)`, the help gives one closure per owner instead, because `(Alpha for Widget).make` with no call is not a value: `fn(n) { (Alpha for Widget).make(n) }`. The closure has the parameters of the associated function and calls the impl-qualified function with them (§3.4 *A type-scoped or associated function named as a value*).

In a generic body the help prints the type parameter under its own name (`(Alpha for T).make()`). For a generic trait it prints the full instance as the bound spells it (`(From[U8] for Widget).from(b)`). A rename of one method is also a fix, and `blink explain E0522` gives it; the help lines give only the calls.

#### Effect Handle Operations

Effect handles (`io`, `db`, `fs`, `net`, `env`, `time`, `rand`, `crypto`, `process`, and user-defined effect handles) occupy a **reserved namespace** separate from local variables. When a function declares effects via `!`, the corresponding handle names are reserved within that function's scope. Local variables cannot shadow them.

```blink
fn example() ! IO, DB.Read {
    let io = 42          // COMPILE ERROR EffectHandleShadowed: `io` is reserved (effect handle for IO)
    let db = "hello"     // COMPILE ERROR EffectHandleShadowed: `db` is reserved (effect handle for DB)
    let fs = "ok"        // OK: no `FS` in the row, so a local may take the name, and it hides the handle
}
```

```
error[EffectHandleShadowed]: cannot shadow effect handle
 --> example.bl:2:9
  |
2 |     let io = 42
  |         ^^ `io` is reserved as the effect handle for `IO`
  |
  = note: function `example` declares effect `IO`, which reserves the name `io`
  = help: choose a different variable name
```

`main`, with or without a row, and a test hold every built-in effect (§4.4). So each of the nine built-in names below is reserved there:

```blink pending
fn main() {
    let time = 42                      // error[EffectHandleShadowed]: `time`
    io.println("{time}")
}

test "the name of the environment" {
    let env = "prod"                   // error[EffectHandleShadowed]: `env`
    assert_eq(env, "prod")
}

fn label() -> Str {
    let env = "prod"                   // OK: `label` does not declare `Env`
    env
}
```

No row on the screen shows the effect, so the note gives the reason, and the help gives a name:

```
error[EffectHandleShadowed]: cannot shadow effect handle
 --> app.bl:7:9
  |
7 |     let env = "prod"
  |         ^^^ `env` is reserved as the effect handle for `Env`
  |
  = note: a test holds every built-in effect, so `env` is reserved
  = help: choose a different variable name, such as `env_name`
```

Effect handle operations are syntactically identical to method calls (`io.println(msg)`, `db.query(q)`), but they are resolved through the effect system, not through trait lookup. The nine built-in names below are always handles, and the function's `!` declaration says which names of user effects are handles, so there is never ambiguity between `io.println()` (effect operation) and a hypothetical trait method `println` on some type — `io` is not a value of any type, it is a capability handle. A handle op has one call form, through its handle: a value is never the receiver of a handle op, and `v.op(...)` is trait lookup only (§4.4).

**The names of the built-in handles.** In an expression `name.x` where `x` does not start with an uppercase letter, each of the nine names `io`, `fs`, `net`, `db`, `env`, `time`, `rand`, `crypto` and `process` is the built-in handle, in every function of every file. The row of the function says if the call is permitted. It never changes what the name means, and the members of a module never change it. Only a local binding hides the handle, where the rule above permits the binding:

```blink
fn longest(time: List[Int]) -> Int { time.len() }    // OK: a parameter, and `longest` does not declare `Time`
```

An import that binds one of the nine names as a qualifier is legal and gives no error. The name of an operation of a built-in effect never starts with an uppercase letter (§4.4 *Every handle op is in a declaration*). So an uppercase first letter after the dot means the module, in an expression, in a pattern and in a type. The qualifier reaches each type, trait and constant of the module whose name starts with an uppercase letter:

```blink
import std.process
import std.time.{Duration}

fn stop_signal() -> Int { process.SIGTERM }                       // OK: a constant of `std.process`
fn double(d: time.Duration) -> time.Duration { d.scale(2) }       // OK: a type of `std.time`
fn short() -> Duration { time.Duration.ms(5) }                    // error[E1007]: as for every module, use `Duration.ms(5)`
```

No other name of the module is reached through the qualifier: not a function, and not a constant such as `api_version`. Import the name, or give the module another name:

```blink pending
import std.process                  // warning[W0602]: no use reaches the module through `process`
import std.process.{signal_name}
import std.process as proc

fn a(n: Int) -> Str { process.signal_name(n) }    // error[E0505]: `Process` has no operation `signal_name`; fix: `signal_name(n)`
fn b(n: Int) -> Str { signal_name(n) }            // OK
fn c(n: Int) -> Str { proc.signal_name(n) }       // OK
```

`main` and a test hold every built-in effect, so `io.println("x")` runs there with no row, also when an import alias binds `io`:

```blink
import std.json as io      // warning[W0602]: `io` is not used

fn main() {
    io.println("x")      // prints `x`: the handle, not the module `std.json`
}
```

**A module-level declaration with the name of a built-in handle.** A `fn` is legal. The name with no dot after it, as in `process(1)`, never means the handle, and `process.run(..)` never means the fn. A module-level `let`, `let mut` or `const` is `EffectHandleShadowed` (E0710) at its name, whatever the file does with it: `rand.x` could never read the value, and `rand.int(1..=6)` would run the built-in operation in `main` with no error.

```blink pending
type Dice { sides: Int }

fn process(n: Int) -> Int { n + 1 }         // OK
fn next() -> Int { process(1) }             // OK: calls the fn
fn list() ! Process.Spawn { let _ = process.run("ls", []) }    // OK: the handle

let rand = Dice { sides: 6 }                // error[E0710]: `rand` is the built-in handle, so `rand.x` could never read this `let`; help: rename it
let env = "prod"                            // error[E0710]: also when the file uses only the bare `env`
const time = 5                              // error[E0710]
```

**The handle of a user effect.** Where a user effect is available (§4.4 *The effects available at a site*), its handle hides a module qualifier of the same spelling. With `import util.log` and `! Audit.Log`, `log.format("x")` is a handle call, so it is E0505 when `Audit.Log` has no operation `format`. The fix for that error follows the candidate walk in §4.4.7 *Helpers in `std.random`*.

**Why reserved.** Effect handles are capability proofs (§4.4). Allowing `let io = something_else` would break the guarantee that `io.println()` always routes through the effect handler chain. The reserved namespace ensures go-to-definition on any effect operation always reaches the effect declaration, and LSP always shows effect operations in autocomplete.

#### No Inherent Methods

Blink does not support `impl Foo { fn bar(self) ... }` (methods defined directly on a type without a trait). All methods must belong to a trait.

For type-specific operations, define a trait:

```blink
trait Parse {
    fn parse(self) -> Result[AST, ParseError]
}

impl Parse for Str {
    fn parse(self) -> Result[AST, ParseError] { /* ... */ }
}
```

**Why no inherent methods.** Inherent methods create a silent priority over trait methods — adding an inherent method to a type can change which code runs at existing call sites without any error. Without inherent methods, adding a trait impl can only cause ambiguity errors (which are loud and fixable), never silent behavior changes. One mechanism for methods (traits) follows Principle 2. (Vote: 4-1, Systems dissented wanting inherent methods to avoid single-method traits.)

**Amendment: type-scoped functions.** A module may declare `fn T.name(...)` for a type `T` that it declares (§2.12.3). This is not an inherent method. It has no receiver, a `self` parameter is a compile error, and method syntax `x.name()` never reaches it. So it cannot take priority over a trait method. It shares one `T.` namespace with the associated functions of trait impls, and a clash is a compile error (E1016, or E0522 at the use site when the impl is in another package), never a silent priority. This is the declared form behind stdlib calls such as `Duration.ms(100)`. Its name, and the name of an associated function that a trait declares, must not start with an uppercase letter (E0556, §2.12.3 *Function names*). (Vote: 6-0, [opaque types and type-scoped declarations](../decisions/opaque-types-type-scoped-decls.md).)

#### Built-in Type Method Dispatch

Built-in types (`Str`, `List[T]`, `Map[K,V]`, `Set[T]`, `Bytes`, `StringBuilder`, `Instant`, `Duration`, `Iterator[T]`) have their methods defined by compiler-known traits (`Sized`, `StrOps`, `ListOps`, `MapOps`, `SetOps`, `StringBuildOps`, `IteratorOps`, etc.). These surfaces are **sealed** — a user program cannot implement or override them. The underlying FFI bridge functions are internal and not part of the public API. Users interact exclusively through method syntax (§3.2).

**A sealed trait is an ordinary owner in lookup.** *Trait Method Lookup* above applies to a built-in receiver without change. Each sealed trait that gives the receiver a method is one trait in the search, and it is always in scope (§3.2.2). No trait ranks above another: a sealed trait does not win over a user trait, and a user trait does not win over a sealed trait. This holds for every built-in receiver and for every method name.

A user trait may give a built-in type a method whose name a sealed trait already uses. The orphan rule (§3.6 *Trait Coherence*) permits the impl when the package owns the trait, and the impl is not an error. An unqualified call with that name then has two owners, so it is `AmbiguousMethodCall` (E0522). A qualified call names one owner and always resolves:

```blink
trait Tidy {
    fn trim(self) -> Str
}

impl Tidy for Str {               // warning W0734: see below
    fn trim(self) -> Str { "X" }
}

fn main() ! IO {
    let text = "  hi  "
    let a = text.trim()           // COMPILE ERROR E0522: `trim` is in StrOps (built-in) and Tidy
    let b = StrOps.trim(text)     // OK: "hi"
    let c = Tidy.trim(text)       // OK: "X"
    let n = text.len()            // OK: only Sized gives Str a `len`
}
```

```
error[AmbiguousMethodCall]: ambiguous method call
 --> tidy.bl:11:18
  |
11|     let a = text.trim()
  |                  ^^^^ method `trim` found in multiple traits
  |
  = note: `trim` is a built-in `StrOps` method and is also defined by `Tidy`
  = help: use qualified syntax to disambiguate:
  |   StrOps.trim(text)
  |   Tidy.trim(text)
```

When one of the owners is a sealed trait, the E0522 note names that trait and says that it is built-in, and the help lists the qualified call for each owner. The spec fixes this content, not the wording.

**Where a user meets `Sized.len`.** The sealed trait `Sized` gives `Str` and `List`, among other built-in types, their `len`, and most programs never write its name. It appears when a user trait gives the same type a method with the same name. Then `text.len()` is E0522, and the qualified call that fixes it names `Sized`. The call `Str.len(text)` has the same two owners. It is `MethodThroughTypeName` (E0567, §3.4 *A method called through its type name*) with no fix, because the type name does not choose between them. The help lists both owners, as E0522 does. With one owner, the help for `Str.len(text)` is `text.len()` only.

```blink
trait Measure {
    fn len(self) -> Int
}

impl Measure for Str {                // warning W0734: see below
    fn len(self) -> Int { 0 }
}

fn main() ! IO {
    let text = "hello"
    let a = text.len()                // COMPILE ERROR E0522: `len` is in Sized (built-in) and Measure
    let b = Sized.len(text)           // OK: 5
    let c = Measure.len(text)         // OK: 0
    let d = Str.len(text)             // COMPILE ERROR E0567: two owners, no fix; the help lists both qualified calls
    io.println("{b} {c}")
}
```

```
error[AmbiguousMethodCall]: ambiguous method call
  --> measure.bl:11:18
   |
11 |     let a = text.len()
   |                  ^^^ method `len` found in multiple traits
   |
   = note: `len` is a built-in `Sized` method and is also defined by `Measure`
   = help: use qualified syntax to disambiguate:
   |   Sized.len(text)
   |   Measure.len(text)
```

```
error[MethodThroughTypeName]: `len` is a method of `Str`, not a function of the type
  --> measure.bl:14:17
   |
14 |     let d = Str.len(text)
   |                 ^^^ `len` takes its receiver before the dot
   |
   = note: `len` is a built-in `Sized` method of `Str` and is also defined by `Measure`
   = help: use qualified syntax to choose an owner:
   |   Sized.len(text)
   |   Measure.len(text)
```

**An impl body gets no special treatment.** Inside `impl Tidy for Str`, `self` has type `Str`, and `self.trim()` follows the same lookup as any other call. It is E0522. The body does not prefer its own trait, so the call is neither a recursive call nor a silent call to the built-in. Name the owner:

```blink
trait Tidy {
    fn tidy(self) -> Str
    fn trim(self) -> Str
}

impl Tidy for Str {
    fn tidy(self) -> Str { self.trim() }                    // COMPILE ERROR E0522
    fn trim(self) -> Str { StrOps.trim(self).to_upper() }   // OK: calls the built-in (W0734 here)
}
```

**Resolution is fixed where the call is checked.** The type checker resolves each method call once, to one trait: against the bounds when the receiver's type is a type parameter, else against the candidate impls for the concrete type (§3.6 *Impl visibility*). Monomorphization keeps that trait for each instance. It never looks the method up again by name. So a bound selects its trait for every type argument, including a built-in type:

```blink
fn g[T: Tidy](x: T) -> Str {
    x.trim()                      // resolves to Tidy.trim: T has only the bound Tidy
}

g("  hi  ")                       // "X": calls Tidy.trim, never the built-in StrOps.trim
```

If the call looked `trim` up again at `T = Str`, it would run a method the bound does not name, and `g` would act differently at `Str` than at every other type. The rule above forbids that.

**A sealed surface may grow.** A release can add a method to a sealed trait. When the name is the same as a method that a user trait already gives that type, unqualified calls that compiled before become E0522, and W0734 fires at the user's impl. The program never changes what it does without a diagnostic, which is the guarantee *No Inherent Methods* gives for user traits.

**Warning W0734 `SealedMethodNameCollision`.** The compiler reports this warning at a method declaration in an `impl` block when both of these are true:

1. The type the block implements the trait for is a built-in type.
2. A sealed trait already gives that type a method with this name.

The warning fires once per method. It never fires at a call, at a qualified call, or through a generic bound. Its note names the sealed trait, and its help says to rename the method or to call it in the qualified form. The warning is on by default. `@allow(SealedMethodNameCollision)` on the method suppresses it (here, on the method's `fn`; §11.1 lists every target), and records that the author chose the name. The warning is never an error.

```
warning[SealedMethodNameCollision]: `Tidy.trim` has the same name as a built-in method on `Str`
 --> tidy.bl:6:8
  |
6 |     fn trim(self) -> Str { "X" }
  |        ^^^^ `trim` is a built-in `StrOps` method
  |
  = note: every unqualified `.trim()` call on a `Str` that has `Tidy` in scope is ambiguous (E0522)
  = help: rename the method, or call it as `Tidy.trim(x)`
```

W0734 is diagnostic only. It has no effect on which method a call runs. A release that grows a sealed surface may make W0734 fire on an impl that compiled before without it, and that is not a breaking change. A later release may remove W0734, and that is not a breaking change either.

**Why one owner and not a priority.** If the built-in method won, a user impl could be declared but never reached with dot syntax. A release that added a sealed method would also change, without a diagnostic, which code runs at existing call sites. If the impl were an error, a release that added a sealed method would break the declaration in the package that owns the trait, and every package that uses it, and only a rename could fix it. An ordinary owner turns each collision into an error at the call, which a qualified call fixes. (Vote: 6-0 one owner on every receiver; 6-0 resolution fixed at type check; 6-0 no special case in an impl body; 6-0 the note names the built-in owner; 6-0 W0734 on by default, in round 2 after 3-3 in round 1. See [Sealed Method Name Collision](../decisions/sealed-method-name-collision.md).)

#### Resolution Summary

| Syntax | Meaning | Resolved by |
|--------|---------|------------|
| `x.foo` | Field access | Type's field list |
| `x.foo(args)` | Trait method call | Trait lookup on x's type |
| `(x.foo)(args)` | Call function-typed field | Field access + function application |
| `Trait.foo(x, args)` | Qualified trait method call | Explicit trait + method |
| `Type.foo(x, args)`, where `foo` takes `self` | Error E0567 (`MethodThroughTypeName`): a method is not a function of its type | The `T.` namespace holds no method that takes `self` (§3.4 *A method called through its type name*) |
| `handle.op(args)` | Effect handle operation | Built-in handle name, or a user effect that is available at the site (§4.4) |

#### Interaction with Other Features

**Iterator adapters** (§3c.1): `.map()`, `.filter()`, `.collect()` etc. are the sealed built-in method surface of the opaque `Iterator[T]` carrier. A user program cannot override them. Collections carry their own **eager** adapter surface that answers a collection; `.into_iter()` crosses into the lazy `Iterator` surface and `.collect()` crosses back.

**Operator desugaring** (§3.6): `a + b` desugars to `Add.add(a, b)` — a qualified trait call, not dot syntax. Operators bypass method resolution entirely.

**String interpolation** (§3.6.1): `"{value}"` requires `T: Display`, checked at compile time. In a template literal `t"..."` (§2.4.3), Display is not invoked — each hole becomes a typed value instead (§3b.5). See §3.6 Display Format Protocol.

**`self` in trait methods**: Inside an `impl Trait for Foo` block, `self` has type `Foo`. Field access on `self` uses `self.field`. Method calls on `self` use `self.method()` with normal trait lookup.
