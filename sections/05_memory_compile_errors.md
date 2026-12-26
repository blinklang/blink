## 5. Memory Management

### 5.1 Tracing GC as Default

Blink uses a tracing garbage collector as its default memory management strategy.

The programmer does not think about memory. There are no lifetime annotations, no ownership transfers, no borrow checker. You allocate, you use, the runtime cleans up.

```blink fragment
import std.http.{Request, Response}

fn process_request(req: Request) -> Response ! DB, IO {
    let user = db.find_user(req.param("id") ?? "")?
    let items = db.get_items(user.id)?
    let summary = build_summary(items)     // the runtime frees it when it is no longer in use
    io.println("Processed {items.len()} items")
    Response.ok(summary)
}
```

No annotation on `summary`. No `Box`, `Rc`, `Arc`. No `&'a`. It just works.

**Why not ownership/borrowing (Rust-style):**

1. **AI fails the borrow checker.** LLMs produce incorrect lifetime annotations 30-40% of the time in non-trivial code. The fix loops diverge -- the AI fights the compiler, tries random lifetime permutations, and burns tokens without converging. This directly violates "optimize the generate-compile-check-fix loop."

2. **Algebraic effects and ownership interact badly.** Effect handlers capture continuations that hold references. Tracking lifetime variance across effect handler boundaries turns every effectful function into a lifetime puzzle. The effect system is more important to Blink's identity than manual memory control.

3. **Cognitive overhead destroys locality.** A function with three lifetime parameters requires understanding the lifetime relationships of its entire call graph. This is the opposite of "a function's behavior is determinable from its signature."

4. **GC is proven at scale.** Go serves millions of RPS with sub-millisecond GC pauses in its own collector; Java runs the world's financial infrastructure. That is industry evidence that GC at scale is viable -- the "GC is slow" argument died somewhere around 2015 -- not a claim about Blink's collector. Discord moved from Go to Rust for specific tail-latency reasons; most services never hit that bar.

5. **Deterministic resource cleanup is orthogonal to GC.** File handles, sockets, database connections -- these are managed through the `Closeable` trait and `with...as` scoped resource blocks, not by the GC. The GC manages memory. `Closeable` manages resources. See section 5.5.

### 5.2 Opt-in Arenas via the Arena Effect

For hot paths where GC pressure is measurable and problematic, Blink provides arena allocation as an effect:

```blink
type Item { name: Str, score: Int }
type Summary { count: Int, best: Str }

fn process_batch(items: List[Item]) -> Summary ! Arena {
    // The memory for these lists comes from the arena of the caller.
    let good = items.filter(fn(i) { i.score > 10 })
    let names = good.map(fn(i) { "{i.name}: {i.score}" })
    Summary { count: names.len(), best: names.get(0) ?? "none" }
}

fn main() {
    let items = [Item { name: "a", score: 12 }, Item { name: "b", score: 3 }]
    let summary = with arena {
        process_batch(items)
    }                                               // the lists are freed here
    io.println("{summary.count} {summary.best}")    // 1 a: 12
}
```

An arena is a choice about memory, not about meaning:

- **An arena refuses no program and changes no result.** The program gives the same values, and prints the same text, as when the `}` frees nothing. Only `--strict`, which makes each warning an error, refuses a program because of a warning about an arena. A value made in the block stays valid for as long as the program can reach it. Only the counters of `std.arena` can differ, because they report memory.
- **The block frees each value that it covers at its `}`**, except the value of the block. §5.2.1 says which values the block covers.
- **The compiler warns unless it can show that the `}` frees each of these values** (`ArenaValueKept`, W0711). The garbage collector frees the others later. No program can read freed memory. A free that comes too soon is a compiler bug.
- Arena allocation is a **local decision**. The caller of a function that holds a `with arena { }` block sees no arena in its signature.

So an arena can cost you speed, never a correct result. A value with a warning gives no speed gain. A small edit can add a warning. An edit that removes `! Arena` from a function can end the gain with no warning (§5.2.1).

#### 5.2.1 Arena Semantics

See the [Arena Arguments deliberation](../decisions/arena-argument-escape.md) for rationale.

##### What the block covers

A `with arena { }` block covers:

- each value that the text between its braces makes: with a literal, with text interpolation, or with a built-in operation. The built-in operations are the constructors and methods of the built-in types, such as `items.map(f)`, `it.collect()`, `Bytes.new(8)` and `Map()`;
- each value that a call in this text makes, when the row of the call has `Arena`. The body of the called function then counts as text of the block while it runs. The row at the call decides, also when the call goes through a parameter or a name. A function literal that is written in a block is the exception (see below).

It does not cover:

- a value that the body of a called function makes, when the row of the call has no `Arena`. A built-in operation, and a function literal that is written in the block, follow the first rule above;
- a value that an effect operation makes, such as the result of `fs.read(path)`. The body of a handler operation does not count as text of the block, also when the handler is written in the block. A value of the block that such a body returns stays covered;
- a synchronized object (§3.6), such as a channel, and the copy that `ch.send` makes for it (§4.13).

These lists say what the block frees, not which calls are legal. An `! Arena` call is legal in every place (*`! Arena` functions* below), also in the body of a handler operation.

A `Str` literal with no interpolation, such as `"done"`, and a function literal that captures nothing make no value. A module-level name is not a capture.

These are the values that a block can cover:

- a new list, map, set, `Bytes`, `StringBuilder` or `Str`, also an empty one;
- a function literal that captures;
- a value of a type that holds itself (§3.4 *Recursive Types*), such as a tree node.

A number, a `Bool`, a `Char` and `()` are never covered: the `}` has nothing to free for them. The same is true of a `Duration`, which holds only a number.

A struct, a tuple or an enum value of any other type counts as its parts: a block covers the parts that its text makes. `P { n: 3 }` and `Some(3)` have no part to cover, and `Some("r_{n}")` has one, the string.

To change a value makes no new one: `rows.push(1)` on a list from outside the block gives the block nothing to cover, also when the list gets larger.

The body of a function literal is part of the text around it, not of the text that calls it, whatever the row of the call is. It belongs to the innermost block around the literal, wherever and whenever it runs. With no block around it, it is part of the body of the function around it while a block covers that body. In each other case the row at the call decides, as for a named function. A literal with no written row has the row of its body. The body of a handler operation is different: it does not count as text of the block, so `src.rows()` in the second example below gives no warning.

```blink
let mut log: List[List[Str]] = []

fn note(n: Int) { log.push(["n_{n}"]) }

fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn main() {
    let items = [1, 2, 3]
    let k = with arena {
        note(7)                                     // not covered: `note` has no `! Arena`
        let rows = build(7)                         // covered: freed at the `}`
        let names = items.map(fn(i) { "{i}_x" })    // the strings are covered too
        rows.len() + names.len()
    }
    io.println("{k} {log.len()}")                   // 4 1
}
```

The types at the line show if a call is covered. `lens` below has the row of its callback, so the list that it makes is covered in one call and not in the other:

```blink pending
effect Src {
    effect Get {
        fn rows() -> List[Str]
    }
}

let mut hooks: List[fn() -> Int] = []
let mut groups: List[List[Str]] = []
let mut sums: List[List[Int]] = []

fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn lens(f: fn() -> List[Str] ! _) -> List[Int] ! _ { [f().len()] }

fn main() {
    let n = 7
    let f: fn() -> List[Str] ! Arena = fn() { ["a_{n}"] }
    with arena {
        let xs = ["x_{n}"]
        hooks.push(fn() { 1 })                // no warning: the literal captures nothing
        hooks.push(fn() { xs.len() })         // warning W0711: `hooks` keeps `xs`
        groups.push(f())                      // warning W0711: the row of the call has `Arena`
        sums.push(lens(fn() { build(7) }))    // warning W0711: the row of this call has `Arena`
        sums.push(lens(fn() { ["p"] }))       // no warning: the row of this call is empty
        with handler Src.Get { fn rows() -> List[Str] { ["h_{n}"] } } {
            groups.push(src.rows())           // no warning: the result of an effect operation
        }
    }
    io.println("{hooks.len()} {groups.len()} {sums.len()}")    // 2 2 2
}
```

The garbage collector frees a value that no block covers. A block whose text and calls can make no covered value gets a warning (*A block that covers nothing* below).

A block does not change the row of a literal: a literal that calls an `! Arena` function has `Arena` in its row, also when a block is around that call. A function type with no `Arena` accepts it (*`! Arena` functions* below):

```blink pending
fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn late() -> fn() -> List[Str] {
    with arena { fn() { build(7) } }    // OK: the list belongs to the value of the block, so the garbage collector frees it
}

fn own() -> fn() -> List[Str] {
    fn() { with arena { build(7) } }    // OK: each call has its own block
}

fn main() {
    io.println("{late()().len()} {own()().len()}")    // 1 1
}
```

##### A value that leaves the block

A program may keep a value made in the block in any place: module state, an older list, a closure, a handler, a task. Each line below is legal.

```blink pending
let mut groups: List[List[Str]] = []
let mut calls = 0

fn keep(xs: List[Str]) { groups.push(xs) }

fn total(xs: List[Str]) -> Int {
    calls = calls + 1
    xs.len()
}

fn size(xs: List[Str]) -> Int { xs.len() }

fn main() {
    let mut names: List[Str] = []
    let n = 7
    let k = with arena {
        let xs = ["a_{n}"]
        keep(xs)                 // warning W0711: `groups` keeps `xs`
        groups.push(xs)          // warning W0711: `groups` keeps `xs`
        names.push("b_{n}")      // no warning: `names` has its own copy of the `Str`
        io.println("c_{n}")      // no warning: a `Str`
        total(xs) + size(xs)
    }
    io.println("{k} {groups.len()} {names.get(0).unwrap()} {calls}")    // 2 2 b_7 1, after the line c_7
}
```

The warning names the value and the place that can keep it:

```
warning[ArenaValueKept]: `xs` is not freed at the end of the arena
  --> main.bl:18:9
   |
18 |         keep(xs)
   |         ^^^^^^^^ `keep` can keep `xs` in module state
   |
   = note: `xs` stays valid; the garbage collector frees it later
   = help: call `keep` after the block, with the value of the block
```

**The compiler warns unless it can show that the `}` frees each covered value, except the value of the block.** So no warning means that the `}` frees each of them. This promise also counts the warnings in the bodies of the functions that the block covers, also those that `@allow(ArenaValueKept)` hides.

- The spec does not fix which lines get the warning. The compiler may warn at a call that keeps nothing, such as `total(xs)`, when it cannot show this. A better compiler gives fewer warnings.
- The value of the block gives no warning, also when the block stores it in an older place. With a block around it, that outer block then covers it (*Nesting* below).
- A `Str`, a number, or a struct of these gives no warning, also as an argument of a call or of an effect operation: each place that keeps it after the `}` has its own copy. One that a closure or a task makes after the `}` is not such a copy, so it can give a warning.
- A warning never changes what the program does. `blink check` and `blink build` give the same warnings. With `--strict`, W0711 is an error, as each warning is (§6.7.4), so a program can pass with one compiler and fail with another.

A task can run after the `}`. Then the `}` cannot free what the task makes:

```blink
fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn main() {
    async.scope {
        with arena {
            let _ = async.spawn(fn() { io.println("{build(7).len()}") })    // warning W0711
        }
        io.println("after block")
    }
}
```

The program prints `after block` and `1`. To free the list early, put a `with arena { }` block in the body of the task, or put the `async.scope` in the block.

A function that the block gets as a parameter can keep its argument too, and the program is legal:

```blink pending
type Req { path: Str, headers: Map[Str, Str] }

fn serve(n: Int, handle: fn(Req) -> Str) -> Str {
    with arena {
        let mut h: Map[Str, Str] = Map()
        h.insert("id", "r_{n}")
        handle(Req { path: "/a", headers: h })
    }
}

fn main() {
    io.println(serve(7, fn(r) { r.headers.get("id") ?? "none" }))    // r_7
}
```

##### The value of the block

The value of the block is the value of its last expression, the same as for each block. A value that leaves with `return` or `?` counts as the value of the block too. An arena makes no second list: a list that the value holds twice stays one list, and an older list stays that list:

```blink
fn pick(older: List[Str]) -> List[Str] {
    with arena { return older }                    // warning ArenaCoversNothing: the list is older
}

fn main() {
    let n = 7
    let twice = with arena {
        let a = ["a_{n}"]
        [a, a]
    }
    let mut first = twice.get(0).unwrap()
    first.push("b")
    io.println("{twice.get(1).unwrap().len()}")    // 2

    let older = ["a"]
    let mut same = pick(older)
    same.push("b")
    io.println("{older.len()}")                    // 2
}
```

The value can have any type. A type that holds itself is legal, and so is a type parameter, a closure and a closure that another function made:

```blink pending
type Node { v: Int, kids: List[Node] }

fn parse(n: Int) -> Node ! Arena {
    Node { v: n, kids: [Node { v: n + 1, kids: [] }] }
}

fn keep[T](mk: fn() -> T ! Arena) -> T {
    with arena { mk() }
}

fn main() {
    let tree = with arena { parse(7) }
    io.println("{tree.v} {tree.kids.len()}")    // 7 1
    io.println("{keep(fn() { parse(8) }).v}")   // 8
}
```

A closure may be the value too. What it captures, and what its body makes when it runs later, belongs to the value:

```blink
fn first(n: Int) -> List[Str] {
    with arena {
        let xs = ["a_{n}"]
        return xs
    }
}

fn main() {
    let n = 7
    let show = with arena {
        let xs = ["b_{n}"]
        fn() { xs.join(",") }
    }
    io.println("{first(n).join(",")} {show()}")    // a_7 b_7
}
```

##### `! Arena` functions

`! Arena` on a function says that a block around a call of it covers the values that its body makes. It gives a caller no duty. When no block covers the call, the values are ordinary garbage-collected values:

```blink pending
fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn quiet(n: Int) -> Int { build(n).len() }           // OK. No block around a call of `quiet` covers the list
fn loud(n: Int) -> Int ! Arena { build(n).len() }    // a block around a call of `loud` covers the list
fn own(n: Int) -> Int { with arena { build(n).len() } }

fn main() {
    let f: fn(Int) -> List[Str] = build              // OK. No block covers a call of `f`: its type has no `Arena`
    io.println("{build(1).len()} {quiet(1)} {own(1)}")            // 1 1 1, with no block here
    with arena {
        io.println("{loud(1)} {quiet(1)} {f(1).len()}")           // 1 1 1: only the list of `loud` is covered
    }
}
```

**A missing `Arena` in a row is never an error.** This holds for each comparison of two rows: at a call (E0500), where a function value or a handler meets a type (E0574, E0563), where an impl method meets its trait method (E0904), and inside a type argument (§4.15.1). It holds for `Arena` only. Every other effect keeps these errors. A rule that asks for an empty row, such as `@pure`, does not count `Arena` either (§4.16.3).

The rule holds inside a type argument too. The type that the call reads still decides coverage:

```blink pending
fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn main() {
    let marked: List[fn(Int) -> List[Str] ! Arena] = [build]
    let plain: List[fn(Int) -> List[Str]] = marked      // OK: `Arena` does not count
    with arena {
        let a = marked.get(0).unwrap()
        let b = plain.get(0).unwrap()
        io.println("{a(1).len()} {b(1).len()}")         // 1 1: only the list of `a(1)` is covered
    }
}
```

An impl method may have `! Arena` when the trait method has none. A call on a known type has the row of the impl method. A call through a bound has the row of the trait method, for every type:

```blink pending
trait Rows {
    fn rows(self) -> List[Str]
}

type P { n: Int }

impl Rows for P {
    fn rows(self) -> List[Str] ! Arena { ["r_{self.n}"] }    // OK: only `! Arena` may be added
}

fn all[T: Rows](t: T) -> Int ! Arena {
    t.rows().len()                                           // not covered, also when `T` is `P`
}

fn main() {
    let p = P { n: 1 }
    with arena {
        io.println("{p.rows().len()} {all(p)}")              // 1 1: only the list of `p.rows()` is covered
    }
}
```

To cover the call in `all` too, write `! Arena` on `rows` in the trait.

`! Arena` is a marker effect. It does not select a handler.

**The standard library.** A function of `std` that makes a new value for its caller, and keeps it nowhere, has `! Arena`. A function that keeps what it makes, such as one with a cache, has no `! Arena`. So a block around `split_path` covers its list, and the signature shows it. The other sections can leave `Arena` out of a `std` signature; `blink doc` shows the full row.

```blink pending
import std.arena
import std.http_dispatch.{split_path}    // pub fn split_path(path: Str) -> List[Str] ! Arena

fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn quiet(n: Int) -> Int { build(n).len() }

fn main() {
    let p = "/a/b/c"
    with arena {
        let a = arena.bytes_used()
        let parts = split_path(p)
        let b = arena.bytes_used()
        let n = quiet(7)
        let c = arena.bytes_used()
        io.println("{b > a} {c > b} {parts.len()} {n}")    // true false 3 1
    }
}
```

A covered value lives until the `}`. So one block around a long loop can use more memory than no block. Put the block in the body of the loop to free the values of each turn:

```blink
import std.http_dispatch.{split_path}

fn main() {
    let mut n = 0
    for i in 0..1000 {
        let p = "/a/{i}"
        with arena { n = n + split_path(p).len() }
    }
    io.println("{n}")    // 2000
}
```

An `! Arena` function may keep a value too. The warning is then at the call or in the body of the function. In the body, the author of the block does not see it. So a function from another package, or one with `@allow(ArenaValueKept)`, can take away the speed gain with no sign at the block.

```blink
fn add_row(mut rows: List[List[Str]], n: Int) ! Arena { rows.push(["r_{n}"]) }

fn main() {
    let mut older: List[List[Str]] = []
    let k = with arena {
        let mut fresh: List[List[Str]] = []
        add_row(fresh, 7)        // the list is freed at the `}`
        add_row(older, 8)        // `older` keeps the list
        fresh.len()
    }
    io.println("{k} {older.len()}")    // 1 1
}
```

The counters of `std.arena` tell a program how much memory the arena holds. They are the only way to see an arena from a program, and the numbers can change with the compiler. A counter is state that changes between two calls, so a function that reads it has `State` in its row (§4.16), not `Arena`: `pub fn bytes_used() -> Int ! State`.

`arena.bytes_used` reads the innermost arena that is open where it runs, also when no block covers the function that calls it. With no arena open it gives 0:

```blink pending
import std.arena

fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn used() -> Int { arena.bytes_used() }    // private, so `State` needs no declaration (§4.16.1)

fn main() {
    with arena {
        let xs = build(7)
        let inner = with arena { used() }    // 0: the inner arena holds nothing, and it gets the warning below
        io.println("{arena.bytes_used() > 0} {used() > 0} {inner} {xs.len()}")    // true true 0 1
    }
    io.println("{used()}")    // 0
}
```

So `used() > 0` does not say that a block covers the body of `used`. To see if a block covers a call, read the counter before and after the call, as in the `split_path` example above.

##### A block that covers nothing

A block that covers no value gives no speed gain. The compiler warns at `arena` (`ArenaCoversNothing`) when the text of the block makes no value that a block can cover, and no call in this text has `Arena`, `_` or a row parameter in its row:

```blink pending
fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn quiet(n: Int) -> Int { build(n).len() }

fn run(f: fn() -> Int ! _) -> Int ! _ {
    with arena { f() }                         // no warning: `_` can hold `Arena`
}

fn main() {
    let mut n = 0
    with arena { n = n + quiet(1) }            // warning ArenaCoversNothing
    with arena { io.println("{quiet(1)}") }    // no warning: the text interpolation makes a value
    io.println("{n} {run(fn() { quiet(1) })}")
}
```

```
warning[ArenaCoversNothing]: this block covers no value
  --> main.bl:11:10
   |
11 |     with arena { n = n + quiet(1) }
   |          ^^^^^ nothing is freed at the `}`
   |
   = note: the row of `quiet` has no `Arena`
   = help: write `! Arena` on `quiet`, or remove the block
```

*What the block covers* above says which values count. There is no warning when the text does not settle it: a part has a type parameter as its type, as in `Some(x)` with `x: T`, or the value can be old or new, as in `names.get(0)` on an older `List[Str]`. Examples:

```blink pending
type P { n: Int }

type Named { name: Str }

type Tree { Leaf, Node(left: Tree, right: Tree) }

fn left_depth(t: Tree) -> Int {
    match t {
        Leaf => 0
        Node(l, _) => 1 + left_depth(l)
    }
}

fn main() {
    let k = 3
    let s = "s_{k}"
    let mut grow: List[Int] = []
    let mut n = 0

    // Each of these blocks gets the warning ArenaCoversNothing
    with arena { n = n + P { n: k }.n }
    with arena { n = n + Some(k).unwrap() }
    with arena { n = n + Named { name: s }.name.len() }    // the text of `s` is older than the block
    with arena { n = n + grow.len() }
    with arena { grow.push(1) }

    // None of these gets it
    with arena {
        let xs: List[Int] = []                             // a list, also an empty one
        n = n + xs.len()
    }
    with arena {
        let f = fn() { k }                                 // captures `k`
        n = n + f()
    }
    with arena { n = n + Named { name: "x_{k}" }.name.len() }
    with arena { n = n + left_depth(Tree.Node(Tree.Leaf, Tree.Leaf)) }
    io.println("{n} {grow.len()}")                         // 16 1
}
```

This warning reads only the text of the block and the rows of its calls. An edit in the body of a called function cannot add it or remove it. The block of the second line covers one small string and not the list of `quiet`, and it gets no warning. So no warning here does not mean that the block covers your work. Use `arena.bytes_used` to check that.

##### Handler behavior

`with arena { body }` is a keyword item. It runs in order like a scoped value (§4.7.2) whose `Context` is `()`. `arena` is a keyword form, not a value that a program can store and enter again. The arena ends at the `}` in the same way for a commit exit and a rollback exit.

In `with h1, arena, h2 { body }`, the items enter from left to right and exit from right to left, as in each `with` (§4.7.2). `with arena, h2 { body }` means `with arena { with h2 { body } }`, so `h2` is in the text of the block. A value from `body` is valid in each `exit`. A `Closeable` item follows the rules of §5.5, with or without an arena in the list.

Arena enter and exit events appear in `--blink-trace` and `--trace` output, as for every other block-scoped construct.

##### Nesting

Each `with arena { }` block is its own arena. The inner block frees the values that it covers at its own `}`. Its value belongs to the outer block from then on, as if the outer block had made it:

```blink
fn main() {
    let n = 7
    let r = with arena {
        let words = ["a_{n}", "b_{n}"]
        let long = with arena {
            let scratch = words.map(fn(w) { "{w}_x" })
            scratch.filter(fn(w) { w.len() > 3 })
        }                                  // `scratch` is freed here
        long.len() + words.len()
    }                                      // `words` and `long` are freed here
    io.println("{r}")                      // 4
}
```

A literal that is written in the outer block belongs to the outer block, also when the inner block calls it:

```blink pending
fn build(n: Int) -> List[Str] ! Arena { ["r_{n}"] }

fn main() {
    with arena {
        let mut rows: List[List[Str]] = []
        let add = fn(n: Int) { rows.push(build(n)) }
        with arena { add(7) }              // the inner block covers nothing here. No warning: `add` has `Arena` in its row
        io.println("{rows.get(0).unwrap().get(0).unwrap()}")    // r_7
    }                                      // `rows` and its list are freed here
}
```

##### Warning codes

- `W0711 ArenaValueKept` — the compiler cannot show that the `}` of a `with arena { }` block frees a value that the block covers. Fix: make the value the value of the block and store it after the block. For a task, put the block in the body of the task. If you must keep the value, no change is needed: the program is correct.
- `ArenaCoversNothing` — a `with arena { }` block covers no value (*A block that covers nothing* above). Fix: write `! Arena` on the functions that the help names, or remove the block.
- `W0701 ArenaEffectRedundant` — a function declares `! Arena` and holds a `with arena { }` block, and nothing outside the block makes a value that a block can cover (*What the block covers* above) or makes a call with `Arena` in its row. The block covers all these values itself, so the declaration adds nothing. Fix: remove `! Arena` from the signature. A function that uses `! Arena` only for its own literals, such as `build` above, gets no warning.

```blink
fn width(n: Int) -> Int ! Arena {          // warning W0701: `! Arena` adds nothing
    with arena { ["a_{n}"].len() }
}

fn main() {
    io.println("{with arena { width(7) }}")    // 1
}
```

### 5.5 Deterministic Resource Cleanup: `Closeable` + `with...as`

The GC handles memory. But file handles, sockets, locks, database cursors, and temp files need deterministic cleanup — released at a specific program point, not at some later, unspecified time.

Blink solves this with two pieces: the `Closeable` trait (section 3.6) and the `with...as` syntax (section 2.18).

#### The `Closeable` trait

```blink
trait Closeable {
    fn close(self) ! _
}
```

Any type holding non-memory resources implements `Closeable`. The compiler knows this trait and uses it to power diagnostics and the `with...as` construct.

A `Closeable` type is a scoped value (§4.7.2). It also implements `Scoped`, with `type Context = Self`, an `enter` that returns `self`, and an `exit(ok)` that calls `close()`. The synthesized `exit` has the row of `close`. This impl counts for trait bounds: `T: Scoped` accepts a `Closeable` type. A type that writes both `impl Closeable` and `impl Scoped` gets the overlapping-impl error (§4.7.2).

#### `with...as` desugaring

```blink
with expr as name { body }
```

Desugars to:

```blink
{
    let name = expr
    let __result = { body }
    name.close()
    __result
}
```

`as name` only binds a name. `with expr { body }` runs the same steps, and the compiler discards the value. The call `name.close()` is charged like any call of an impl-chosen row (§4.15.3). The compiler inserts it on **every catchable unwind**: normal completion, `?` propagation, `return`, assertion failure, and `skip()` in test blocks. The catchable-unwind set is closed and runtime-defined — see §4.7.2 for the exhaustive enumeration and the soundness fence around future user-level panic recovery. Uncaught panics (process-terminating divergence) bypass `close()` entirely.

This rule is uniform with `Scoped.exit()` (§4.7.2): both run on every structured catchable exit, and both bypass on uncaught divergence. A `with db.transaction()? { assert(...) }` block rolls the transaction back on assertion failure inside a test block, because a failed assertion is a catchable unwind (§4.7.2).

#### Multiple resources

```blink
with expr1 as a, expr2 as b { body }
```

Cleanup is LIFO — `b.close()` runs before `a.close()`. If `expr2` fails (via `?`), only `a` is cleaned up. The `?` in the expression propagates **before** the scope is entered — if acquisition fails, no cleanup is needed for that binding.

#### Compiler diagnostics

**W0610 `ScopedValueWithoutWith`: scoped value that does not go into a `with`**

The lint applies to every **scoped value**: a value whose type implements `Scoped` (§4.7.2). Every `Closeable` type implements `Scoped`. A `Handler[E]` value is not a scoped value. It fires when such a value reaches anything other than a `with` item. The check follows the value, not its construction: `let tx = db.transaction()?` followed by `with tx { }` does not warn. A scoped value returned from a function is not reported in that function.

The code for this lint is W0610. Code W0600 is `UnusedVariable`, and it never refers to this lint.

```
warning[ScopedValueWithoutWith]: `Closeable` value used without `with...as`
 --> data.bl:5:9
  |
5 |     let file = fs.open("data.txt")?
  |         ^^^^ `file` implements `Closeable` but is not in a `with...as` block
  |
  = help: wrap in `with...as` to ensure cleanup:
  |
5 |     with fs.open("data.txt")? as file {
6 |         // use file here
7 |     }
  = note: if this function manages the lifetime by hand, add `@allow(ScopedValueWithoutWith)`
  = note: upgrade to error in blink.toml: [lints] W0610 = "error"
```

For a `Scoped` type that is not `Closeable`, the help names the `with` form that the type takes:

```
warning[ScopedValueWithoutWith]: `Scoped` value used without `with`
 --> app.bl:3:9
  |
3 |     let tx = db.transaction()?
  |         ^^ the value of `db.transaction()?` implements `Scoped`, but `tx` never goes into a `with`
  |
  = help: use it as a `with` item so that `exit()` runs:
  |
3 |     with db.transaction()? {
4 |         // db.* calls here run in this transaction
5 |     }
```

W0610 is a warning by default, and is upgradeable to an error with `W0610 = "error"` under `[lints]`. Framework code that manages scoped-value lifetimes by hand, such as a connection pool, suppresses it with `@allow(ScopedValueWithoutWith)` on the function. A function-level `@allow` overrides the `[lints]` setting (§4.16.8). `@trusted(audit: K)` does not suppress it (§9.1). When W0610 fires in a function that has `@trusted`, the output adds this note:

```
  = note: `@trusted` does not suppress `ScopedValueWithoutWith`; use `@allow(ScopedValueWithoutWith)`
```

The diagnostic lists the `with` fix first. It lists the `@allow` fix second, and the `applicability` of that fix is `suggestion` (§8.6).

**W0611 `ScopedValueEnteredTwice`: scoped value that goes into more than one `with`**

A scoped value must reach exactly one `with` item. W0611 counts the `with` items that one execution path takes the value into, and fires when the count is two or more. Items on paths that exclude each other (`if`/`else` branches, `match` arms) count once. A `with` in a loop body that enters a value built outside the loop counts as two, unless every path through the body after that `with` leaves the loop. A copy of a scoped value is the same value: `let copy = tx` followed by `with copy` enters `tx`. Its state was fixed when it was built, so a second `exit()` releases it again. It uses the same flow analysis as W0610, and it has the same limit: it does not follow a value into a function it is passed to. No W0611 is not a proof that a value goes into one `with` only, and W0611 is not a safety check: a type that wraps a foreign handle should make a second `exit()` safe (§4.7.2).

```
warning[ScopedValueEnteredTwice]: `Scoped` value goes into more than one `with`
 --> app.bl:4:14
  |
2 |     let tx = db.transaction()?
  |         -- `tx` is built once here
3 |     for job in jobs {
4 |         with tx {
  |              ^^ `tx` goes into this `with` on each pass of the loop
  |
  = note: `exit()` runs at the end of each `with`, on the same `tx`
  = help: build a new value in each `with` item:
  |
4 |         with db.transaction()? {
  |
  = note: if running `exit()` more than once is intended, add `@allow(ScopedValueEnteredTwice)`
  = note: upgrade to error in blink.toml: [lints] W0611 = "error"
```

When the value is a call result bound to a name, the fix moves the call into each `with` item. That fix is machine-applicable (§8.6) if the call has no other use. W0611 is a warning by default, and is upgradeable to an error with `W0611 = "error"` under `[lints]` without a change to W0610. Suppress it on a function with `@allow(ScopedValueEnteredTwice)` (§4.16.8). `@trusted(audit: K)` does not suppress it (§9.1). A type whose `exit()` is correct to run more than once, such as `std.testing`'s `Cleanup` when the action is meant to run twice, is a case for that suppression. When W0611 fires in a function that has `@trusted`, the output adds this note:

```
  = note: `@trusted` does not suppress `ScopedValueEnteredTwice`; use `@allow(ScopedValueEnteredTwice)`
```

As for W0610, the diagnostic lists the `with` fix first, and the `@allow` fix second. The `applicability` of the `@allow` fix is `suggestion` (§8.6).

**E0601: closeable escapes scope**

```
error[CloseableEscapesScope]: `Closeable` value escapes `with...as` scope
 --> handler.bl:8:12
  |
6 |     with fs.open("data.txt")? as file {
  |                                   ---- `file` is scoped here
7 |         cache.store(file)
  |                     ^^^^ `file` cannot escape this scope
  |
  = note: `file.close()` will run when this block exits
  = fix: extract the data you need instead of storing the handle:
  |
7 |         cache.store(fs.read(file)?)
  |                     ++++++++++++++
```

A `Closeable` binding cannot be returned from its `with` block or stored anywhere that outlives the block.

**E0602: closeable stored in field or collection**

```
error[CloseableStoredInCollection]: `Closeable` value stored in collection
 --> pool.bl:12:9
  |
10|     with db.open_cursor(query)? as cursor {
   |                                    ------ `cursor` is scoped here
11|         let results = []
12|         results.push(cursor)
   |                      ^^^^^^ cannot store `Closeable` in collection
   |
   = note: storing in a collection could allow the value to escape
   = fix: extract data from the cursor instead:
   |
12|         results.push(cursor.next()?)
```

These three diagnostics form a closed net: ScopedValueWithoutWith (W0610) catches forgotten `with...as`, E0601 catches escape via return or assignment, E0602 catches escape via collections. Together they ensure `Closeable` values are always scoped and always cleaned up.

---

## 6. Compilation

### 6.1 AOT Native Compilation

Blink compiles ahead-of-time to a single static binary. No VM, no runtime dependency, no "install this first."

```sh
$ blink build
# Produces: ./myapp (single static binary, ~10-20MB)

$ file ./myapp
myapp: ELF 64-bit LSB executable, x86-64, statically linked

$ ./myapp
Hello, world!
```

**Why AOT native:**

1. **Single binary deployment.** Copy one file. Run it. No JVM, no .NET runtime, no Python interpreter, no node_modules. Ops teams want `scp myapp server:` and done. Container images are a single `FROM scratch` + `COPY myapp`.

2. **Algebraic effects fit native code.** Native code gives direct control of the stack. Such control is painful on a VM that wasn't designed for delimited continuations (see: Project Loom's multi-year slog).

3. **Predictable performance.** No JIT warmup curve. The first request is as fast as the millionth. An AI agent cannot distinguish "slow because JIT is warming up" from "slow because the generated code is buggy." Nondeterminism in performance is noise that wastes AI iteration cycles.

4. **Fast startup.** Milliseconds, not seconds. Critical for CLI tools, serverless functions, autoscaling events. A JVM-based language starts with a 2-5 second tax before your code runs.

5. **Small footprint.** 10-20MB static binary vs. 200MB+ with a bundled runtime. In a cold-start autoscaling event, container pull time is deployment latency. Smaller image = faster scale-out.

**Why not bytecode + VM:**

- The JVM and CLR were not designed for algebraic effects. Bolting delimited continuations onto an existing VM is an engineering nightmare.
- Bytecode portability is a 1990s selling point. Modern deployment is Linux containers on amd64 or arm64. Cross-compile both and ship a multi-arch image. Problem solved.
- A VM adds runtime size, startup latency, and operational complexity (GC tuning, JIT configuration, classloader debugging).

**Why not JIT:**

- Two compilation pipelines means two sets of optimization bugs and two performance profiles to reason about.
- JIT warmup introduces nondeterminism. "It's slow for the first 10 requests then fast" is not acceptable for latency-sensitive services or AI-assisted profiling.
- Julia's time-to-first-call problem is infamous. Blink's compiler-as-service architecture provides fast iteration without a JIT.

### 6.2 `blink eval` Interpreter Mode

For development and AI iteration loops, Blink includes an interpreter that runs code directly, without building a native binary:

```sh
$ blink eval 'add(2, 3)'
5

$ blink eval 'process_order(42)' --effects mock
{
  "result": "Ok(Receipt { order_id: 42, total: 99.50 })",
  "effects_observed": ["DB.read", "IO.write"],
  "effects_declared": ["DB", "IO"],
  "allocations": "1.2KB"
}
```

`blink eval` enforces the full type system and effect tracking. It is not a shortcut around safety -- it is a faster path to the same guarantees.

**Use cases:**

- **AI iteration loops.** Generate a function, eval it, check the output, fix, repeat. No waiting for full AOT compilation.
- **REPL-like exploration.** Test expressions, inspect types, experiment with APIs.
- **Test execution during development.** Run tests against the interpreter for instant feedback. CI runs them against the AOT binary for production confidence.

**What `blink eval` is not:**

- Not a production runtime. Production is always AOT-compiled native binaries.
- Not a separate language. The same code runs under both eval and AOT. If it type-checks, it runs the same either way (modulo performance).

### 6.3 Name Resolution

The compiler checks every identifier reference in the program before it produces any output.

#### 6.3.1 Resolution Before Output

Names resolve before the compiler produces output. If the program has a name error, the compiler produces no output (§6.3.5).

#### 6.3.2 What Resolution Checks

- Every identifier refers to a declaration that is in scope.
- Every function call refers to a function.
- Every method call refers to a method of the receiver type.
- Every struct literal refers to a type.

#### 6.3.3 Name Errors and Method Errors

A name error means that an identifier does not refer to anything. A method error means that the receiver type has no such method. The two kinds of error have different codes.

A name error is E0504 (UndefinedFunction) for a function, or E1003 for a name that is not visible. A call `x.foo()` with no method `foo` for the type of `x` is E0505 (UnresolvedMethod). The `?` operator checks the operand type, the return type of the enclosing function, and the error types (§3c.2). Violations give E0502, E0508, E0509, or E0512.

```blink
fn example(items: List[Str]) -> Int {
    let count = items.len()       // `items` is a parameter; `.len()` is Sized.len on List[Str]
    let x = unknown_fn()          // E0504 — `unknown_fn` not defined
    items.nonexistent()           // E0505 — no method `nonexistent` on List[Str]
    count
}
```

If the compiler cannot find the type of the receiver, it reports an error. It never accepts the call without a check. The error is E0505, or E0301 when that error fires first for the same expression. There is no warning for this case.

A receiver of a type parameter type `T` has only the methods of the bounds that `T` declares (§3.6 *Trait Bounds*). A method that no bound gives is E0505, whether or not the function is called:

```blink
fn first_len[T](x: T) -> Int {
    x.len()                   // E0505 — `T` has no bound that gives `len`; write `[T: Sized]`
}

fn first_len2[T: Sized](x: T) -> Int {
    x.len()                   // ok
}
```

A receiver that is a poison value (§6.3.5) is not an unknown receiver. It gets no diagnostic. A missing method that a dropped impl could give gets no diagnostic either (§3.6 *After an Error in an Impl Header*).

#### 6.3.4 Module Scope

Every declaration belongs to one module. This gives these rules:

- **`pub` enforcement** (§10.8): Using a non-pub item from outside its module produces E1003 (PrivateItemAccess)
- **Qualified error messages**: "cannot access `json.internal_parse`, it is private to module `std.json`"
- **Ambiguity detection**: Two imports in one file that bind one name to different items produce E1005 (AmbiguousImport)

Name lookup follows standard lexical scoping priority:

1. Local bindings (let, for-loop variable, match arm bindings)
2. Function parameters
3. Enclosing closure scope (shared reference capture, §2.8)
4. Module-level declarations (fn, type, let)
5. Imported items (filtered by `pub` for cross-module access)
6. Module prelude (§10.6) — built-in types, Option/Result, compiler-known traits

Effect handles occupy a reserved namespace separate from variables (§3c.4). In `name.x`, a built-in handle comes after items 1 to 3 and before items 4 to 6. A local binding with the name of a handle is E0710 (EffectHandleShadowed) in a function that declares the effect. `main` and a test hold every built-in effect, so there it is E0710 for each built-in handle. A module-level `let` or `const` with the name of a built-in handle is always E0710, and a module-level `fn` with such a name is legal.

#### 6.3.5 Error Recovery

The compiler reports all name errors of the program in one run. A missing impl or a missing method is the exception when an impl with an error in its header could give it (§3.6 *After an Error in an Impl Header*). If the program has a name error, the compiler produces no output.

```
error[UndefinedFunction]: undefined function `fetch_users`
 --> api.bl:12:15
   |
12 |     let users = fetch_users(db)
   |                 ^^^^^^^^^^^ not found in this scope
   |
   = help: did you mean `fetch_user` (defined in auth.bl:34)?
   = help: if this is from another module, add: `import auth.{fetch_users}`
```

**A callee that names a type.** When the callee names a type and no function of that name is in scope, the call is E0504, and the first `help:` names the one empty form of that type (§3.2.2 *Construction and Mutability*):

- For `List`, the form is `[]`.
- For a type `T` that has a type-scoped `new` with no parameters, the form is `T.new()`. A `new` that takes parameters is never named.
- For a struct that the caller can write as a literal, the form is the struct literal.
- Otherwise the help names no form. An opaque type from another module is one case.

One rule covers every type. It has no case for a name such as `List` or `StringBuilder`. A row of the §3.2 *Removed function forms* table, when it exists for the callee, gives the fix and applies first.

```
error[UndefinedFunction]: undefined function `List`
 --> main.bl:2:14
  |
2 |     let xs = List()
  |              ^^^^ `List` is a type, not a function
  |
  = help: an empty list is `[]`; the annotation or a later use gives the element type
```

**A name that another file declares.** A call `f(x)` of a bare name is E0504 when no scope binds `f`. If one or more other files of the root package (§10.5 *Project root discovery*) declare a module-scope `fn f`, the error gets one more `help:` line for each such file. The line names the file and its module, and gives the repair: add `import <module>.{f}`, and make `f` `pub` first when it is private. When `f` is already `pub` there, the repair is the import alone. The rules:

- The help is part of the error. The compiler reads no other file for it in a build that has no E0504.
- The help lists every match, in the byte order of the package-relative paths, never a part of them. When no other file declares `f`, there is no sibling help and the error is as before.
- A file that does not parse is left out of the list.
- The help adds no new diagnostic and no new code.
- The language server shows the same help for the same program, and computes it again after each edit.

```blink
// src/pg/conn.bl
pub fn run(sql: Str) -> Int {
    helper(sql)
}

// src/pg/util.bl
fn helper(sql: Str) -> Int { 1 }
```

```
error[UndefinedFunction]: undefined function `helper`
 --> src/pg/conn.bl:2:5
  |
2 |     helper(sql)
  |     ^^^^^^ not found in this scope
  |
  = help: `helper` is declared in src/pg/util.bl (module `pg.util`): make it `pub` there and add `import pg.util.{helper}`
```

The repair is `pub fn helper` in `src/pg/util.bl` and `import pg.util.{helper}` in `src/pg/conn.bl`. Two files of the package are two modules, so a name from one is not in the scope of the other.

**A type that another module declares.** A type name that no scope binds is E0507 in a type position (`r: Request`) and E0506 in a value position (`Request.new("GET", url)`). When another module declares a type of that name, the error gets a `help:` line with the import to add, one line for each match. The help is the same for both codes and for every type. The compiler looks in three places, and the help lists the matches in this order:

1. Each file under `src/` of the package that holds the file, in the byte order of the package-relative paths. A file counts whether or not the build loads it. Files in `tests/`, `examples/` and `bench/` do not count.
2. Each direct dependency in `blink.toml`.
3. The standard library, by module path. A file in no package has only this place.

One `pub` match gives a machine-applicable fix (§8.6):

```blink
fn describe(e: FsError) -> Str {      // error[UnknownType]
    "failed"
}
```

```
error[UnknownType]: unknown type `FsError`
  = help: add `import std.fs.{FsError}`
```

*More than one match.* The choice belongs to a person, so each fix is a suggestion:

`src/leave.bl`:

```blink
pub type Request {
    id: Int
    days: Int
}
```

`src/app.bl`:

```blink
fn show(r: Request) -> Str {          // error[UnknownType]
    "{r.id}"
}
```

```
error[UnknownType]: unknown type `Request`
  = help: add `import leave.{Request}` (not machine-applicable)
  = help: add `import std.http.{Request}` (not machine-applicable)
```

A direct dependency `acme/web` that exports a `Request` is a match too. With it in place of `src/leave.bl`, the help is:

```
  = help: add `import acme.web.{Request}` (not machine-applicable)
  = help: add `import std.http.{Request}` (not machine-applicable)
```

*One type with more than one path.* Two paths to one type are one match, not two. For a type of the package, the help names the module that declares it:

`src/leave.bl`:

```blink
pub type Balance {
    days: Int
}
```

`src/api.bl`:

```blink fragment
pub import leave.{Balance}
```

`src/app.bl`:

```blink
fn left(b: Balance) -> Int {          // error[UnknownType]: help: add `import leave.{Balance}`
    b.days
}
```

For a public item of the standard library, the help names its **home**: the one public module that this specification gives for the item. `Request` and `Response` have the home `std.http`. `NetError` and `TlsFailure` have the home `std.net`, and `std.http` only re-exports them (§4.4.1). The help never names an internal module of the library. A package module that re-exports a library type adds no match.

```blink
fn show(e: NetError) -> Str {         // error[UnknownType]: help: add `import std.net.{NetError}`
    "failed"
}
```

*A private match.* A private type of the package is listed, as for E0504. It stops the machine-applicable fix, because the program may need that type. If `Request` in `src/leave.bl` has no `pub`, the use in `src/app.bl` gives:

```
error[UnknownType]: unknown type `Request`
  = help: `Request` is declared in src/leave.bl (module `leave`): make it `pub` there and add `import leave.{Request}` (not machine-applicable)
  = help: add `import std.http.{Request}` (not machine-applicable)
```

*A place that the compiler cannot search.* If a file under `src/` does not parse, the help shows the matches from the other places, a `note:` names the file, and no fix is machine-applicable. If `src/leave.bl` does not parse:

```
error[UnknownType]: unknown type `Request`
  = help: add `import std.http.{Request}` (not machine-applicable)
  = note: `src/leave.bl` does not parse, so it was not searched
```

A direct dependency that is not fetched, or that does not parse, follows the same rule:

```
error[UnknownType]: unknown type `Request`
  = help: add `import std.http.{Request}` (not machine-applicable)
  = note: `acme/web` is not fetched, so it was not searched
```

As for E0504, the help adds no diagnostic and no code, and the compiler reads no other file for it in a build that has no such error. The same sources give the same help from a check of one file, a build and the language server. If a module that the file imports exports the name, the error is E1006, not E0507 or E0506 (§10.5 *Import Errors*).

When a missing import causes cascading errors (one unresolved name triggers many downstream failures), the compiler applies cascade suppression: downstream references to a poison symbol suppress their own diagnostics. A method call on a poison receiver gets no diagnostic: the first error already names the cause, and the call has no type to look the method up in.

```blink
import missing_mod                 // E1200 — poison module

fn f() {
    missing_mod.load().parse()     // no second diagnostic: the receiver of `.parse()` is poison
}
```

A pattern or a construction that names a variant its enum does not declare (`NoSuchVariant`, §3.5 *Pattern Forms*) also makes poison: each binder under the pattern, and each binding of the construction's value, has the poison type. An import that fails, with `ModuleNotFound` (E1200) or `FileReadFailed` (E1025), also makes poison: the module name binds a poison module, a use of `m.x` has the poison type, and the import gets no `UnusedImport` (W0602). An error count cap (~20 errors) prevents terminal flooding.

### 6.4 Compiler-as-Service Daemon Architecture

The Blink compiler can run as a persistent daemon process. The daemon keeps its answers current as source files change.

**Key properties:**

- **Incremental checking.** After a change to one function, the daemon checks only that function and the code that depends on it.
- **Target: a type-check of a single changed function in under 200 ms.** This is a tooling goal, not a language rule. The generate-compile-check-fix loop of an AI agent runs at the speed of the compiler.
- **Unified with LSP.** The daemon is also the language server. Completions, hover information, go-to-definition, and refactoring come from the same compiler.
- **File watching built in.** The daemon watches source files. A query never returns an answer for an old version of a file.

### 6.5 Structured Diagnostics

All compiler output is structured JSON with error codes, source spans, human-readable messages, and machine-applicable fixes.

```json
{
  "diagnostics": [
    {
      "severity": "error",
      "name": "NonExhaustiveMatch",
      "code": "E0004",
      "message": "non-exhaustive match",
      "span": {
        "file": "order.bl",
        "start": { "line": 12, "col": 5 },
        "end": { "line": 12, "col": 10 }
      },
      "labels": [
        {
          "span": { "line": 12, "col": 5, "len": 5 },
          "message": "missing pattern: `Cancelled`"
        }
      ],
      "help": "add arm: `Cancelled => <expr>`",
      "fixes": [
        {
          "description": "Add missing match arm for `Cancelled`",
          "applicability": "machine-applicable",
          "edits": [
            {
              "file": "order.bl",
              "span": { "start": { "line": 16, "col": 0 }, "end": { "line": 16, "col": 0 } },
              "insert": "        Cancelled => todo()\n"
            }
          ]
        }
      ],
      "related": [
        {
          "message": "`Cancelled` variant defined here",
          "span": { "file": "types.bl", "line": 8, "col": 5 }
        }
      ]
    }
  ]
}
```

Every diagnostic includes:

| Field | Purpose |
|-------|---------|
| `name` | Stable, searchable error name. `NonExhaustiveMatch` always means non-exhaustive match. See [ERROR_CATALOG.md](../ERROR_CATALOG.md). |
| `code` | Secondary comblink identifier. `E0004` is a shorthand alias for the error name. |
| `span` | Exact source location -- file, line, column, length. |
| `message` | Human-readable description of the problem. |
| `help` | Short suggestion text. |
| `fixes` | The fixes, preferred first. Each has `applicability` and `edits`. The AI applies the `edits` of a `machine-applicable` fix directly. No parsing, no guessing. Absent when the diagnostic has no fix (§8.6). |
| `related` | Links to the declaration or definition that caused the error. |

The AI workflow:

1. AI generates or modifies code.
2. AI calls `blink check --format json`.
3. If diagnostics come back, the AI reads `fixes` from each diagnostic.
4. AI applies the edits of the first `machine-applicable` fix.
5. Repeat until zero diagnostics.

This loop is mechanical. The AI does not need to "understand" the error -- it applies the compiler's suggested fix. When no fix is machine-applicable (`fixes` is absent, or every fix is a `suggestion`), the `help` text and `related` spans give the AI enough context to reason about a solution.

### 6.6 CLI Commands

| Command | Description | Output |
|---------|-------------|--------|
| `blink build` | AOT compile to native binary. With no `fn main` it writes no binary and exits `0` (§6.7.7) | `./myapp` static binary |
| `blink build --target arm64` | Cross-compile | `./myapp` for target arch |
| `blink run` | Compile + execute in one step. With no `fn main` it is a usage error, exit `2` (§6.7.7) | Program output |
| `blink check` | Check the program; a clean result promises the build (§6.7) | Structured diagnostics (JSON) |
| `blink check --format json` | Machine-readable type-check | JSON diagnostics with `fixes` |
| `blink fix <file>` | Apply machine-applicable fixes | One line per applied fix; the rest as `check` prints them |
| `blink eval <expr>` | Interpret expression | Result + effect/allocation report |
| `blink verify` | SMT-based contract verification | Proof results per contract |
| `blink verify --deny runtime,trust` | Fail when a contract has a named outcome | Non-zero exit; report unchanged |
| `blink test` | Run all tests | Structured test results (JSON) |
| `blink test --filter "name"` | Run matching tests | Filtered test results |
| `blink fmt` | Format to canonical style | Reformatted files (in-place) |
| `blink daemon` | Start compiler daemon | Persistent process (LSP + incremental) |

All commands that produce diagnostics support `--format json` for machine consumption. The human-readable format is the default for terminal use; the JSON format is the default when stdout is not a TTY (pipe detection).

### 6.7 What a Clean `blink check` Promises

`blink check` stops with exit code `0` when it finds no error. This section says what that result means for a later `blink build`.

#### 6.7.1 The Promise

If `blink check` exits `0`, and `blink build` gets the same inputs (§6.7.2) and the same strict flags, then `blink build` stops only for a cause outside the Blink source (§6.7.3). Any other stop is a compiler bug.

The promise holds for every supported target. `blink check` does not take a target and does not need one.

```blink
fn main() {
    let xs = [1, 2, 3]
    io.println("{xs.len()}")
}
// blink check: exit 0
// blink build: a binary, or a stop for a cause in §6.7.3. A C compiler error here (I0017) is probably a bug of the compiler.
```

The promise has three limits:

- **`blink check` need not produce code.** It reports the errors of the language rules. This specification does not list the phases that `blink check` runs, and it does not say that `blink check` skips one. A rule of the language that `blink build` enforces is also a rule of `blink check` (§3.1 *Diagnostic Discipline*). There is no `blink check --deep` and no `blink check --target`.
- **No proof about the run.** A clean check does not say that the program ends, that it does not panic, that an `Int` operation does not trap, or that its tests pass.
- **A flag that changes the rules must match.** `--strict` and `--strict-struct-layout` change which diagnostics are errors (§8.9.8; §9.1.3 *Static layout assertions*). A check without the flag promises nothing about a build with the flag. `--debug`, `--release` and `--trace` change the generated code, not the rules, so they need not match.

```blink
@ffi.struct(header: "time.h", name: "timespec")
type Timespec { tv_sec: Int, tv_nsec: Int }   // W0812 without a canonical header in [native-dependencies].headers
// blink check:                          exit 0, with the warning
// blink build:                          exit 0, with the warning
// blink build --strict-struct-layout:   exit 1, W0812 is an error. The check ran without the flag, so it promised nothing about this build.
```

#### 6.7.2 The Same Inputs

The inputs of `blink check` and of `blink build` are:

- the source files that the entry file reaches through `import`, and the files that `#embed` reads (§2.4.1 *`#embed`*);
- `blink.toml`, `audits.toml`, the dependencies they name, and the edition;
- the compiler build.

The working directory is not an input. A relative path in the source is relative to its file, and a file belongs to the package that its path walks up to (§10.5 *Package Entry Resolution*). The two commands give the same result from every working directory:

```
$ cd libs/pg/tests && blink check test_connect.bl             # ok
$ cd / && blink build /home/u/libs/pg/tests/test_connect.bl   # the same package, the same result
```

A file that the program opens at run time is not an input. `blink check` does not read it, and `blink build` does not read it.

If a file changes between the two commands, the inputs are not the same, and the promise does not apply.

#### 6.7.3 Causes Outside the Blink Source

A stop of `blink build` is outside the Blink source when the cause is in the host or in the C side of the program. The list is closed. A program with no `fn main` is not a stop: `blink build` compiles it and exits `0` (§6.7.7):

| Cause | What `blink build` reports | Exit |
|-------|----------------------------|------|
| A header that an `@ffi` declaration names is not on the host | `ForeignHeaderNotFound` (E0859), at the `@ffi` line (§9.1) | `1` |
| A header that an `@ffi` declaration names does not compile alone with the C compiler, flags and pins of the unit (§9.1, *A header that does not compile alone*) | `ForeignHeaderDidNotCompile` (E0863), at the first `@ffi` line that names it | `1` |
| An `@ffi.struct` mirror does not match its C struct on the target (§9.1.3) | `ForeignStructMismatch` (E0862), at the `@ffi.struct` line | `1` |
| The prototype of an `@ffi` declaration does not match the C call: a `Ptr` to a different named C type, a binding with no `header:` against the prototype of another header of the unit, or a named header that does not declare the symbol for the target | `ForeignPrototypeMismatch` (E0861), at the `@ffi` line (§9.1) | `1` |
| The C name of an `@ffi let` is not an integer constant on the target, or its value does not fit | `ForeignConstInvalid` (E0855), at the declaration | `1` |
| The link step fails: a native library is missing or lacks a symbol | `LinkFailed` (E0857) | `1` |
| A vendored native dependency does not compile | `NativeDependencyBuildFailed` (E0858) | `1` |
| The C compiler gave no verdict: it could not start, or a signal ended it | `CCompilerDidNotRun` (E0860), no span | `1` |
| The C compiler cannot compile a file that holds only `#include <stdio.h>` | `CCompilerCannotCompile` (E0865), no span, in place of E0855, E0858, E0859, E0861, E0862, E0863 and I0017 | `1` |
| The compile of the generated C stops on a fault of the host that the probe file (below) does not find, for example a disk that fills up during the build | `GeneratedCDidNotCompile` (I0017), whose note says that a bug of the compiler is only the *probable* cause (§6.7.4) | `101` |

An `@ffi` signature is the claim of the author about C (§9.1). `blink check` cannot test the claim. If the claim is wrong, `blink build` tests the prototype and can stop with E0861. A wrong claim that the test does not find can still make the C compiler reject the C that the compiler wrote. That stop is `GeneratedCDidNotCompile` (I0017), and a note names the `@ffi` declarations of the program (§8.10.5). A program with no `@ffi` declaration and no native dependency does not get that note. A header that does not compile alone is `ForeignHeaderDidNotCompile` (E0863), not I0017.

```blink
@ffi("no_such_header_fn", header: "no_such_header.h")
fn missing() -> Int ! ()
// blink check: exit 0
// blink build: error[ForeignHeaderNotFound] (E0859) at the @ffi line, exit 1
//   `no_such_header.h` was not found by the C compiler on this host
```

**A struct mirror that does not match its C struct.** `blink build` and `blink test` test each `@ffi.struct` mirror against the C struct that its `header:` and `name:` name, on the target of the build. A mirror that fails is `ForeignStructMismatch` (E0862) at the `@ffi.struct` line, and the command exits `1`. No unit compiles. `blink check` reads no header and reports nothing. The five kinds, the span, the message and the order of the C tests are in §9.1.3 *Static layout assertions*. The test runs after the header test (E0859) and the header-alone compile (E0863), and before the prototype test (E0861).

```blink
@ffi.struct(header: "time.h", name: "timespec")
type Ts { tv_sec: I64, tv_nsec: I32 }
// blink check: exit 0
// blink build: error[ForeignStructMismatch] (E0862) at the @ffi.struct line, exit 1
//   `@ffi.struct` `Ts` does not match C struct `timespec` on x86_64-linux-gnu:
//   field `tv_nsec` has a different size (`I32` is 4 bytes)
```

An `@ffi.struct` mirror is a claim about C too, and it has its own test. A mirror that does not match its C struct is `ForeignStructMismatch` (E0862), never I0017. I0017 keeps only a stop that no test explains.

**The C compiler that gave no verdict.** `blink build` runs a C compiler: `cc` for a host build, and `zig cc` for a build with `--target`. If that tool gives no verdict on the generated C, the cause is the host, not the source. The tool gives no verdict in two cases:

- It could not start: it is not on `PATH`, or it is not executable.
- It started, and a signal ended it, for example `SIGKILL` from the out-of-memory killer, or `SIGSEGV`.

Both cases are one code, `CCompilerDidNotRun` (E0860), with exit `1`. A C compiler that runs and exits with a non-zero status, whatever the status, gave a verdict, and that stop is never E0860. For the generated C it is `GeneratedCDidNotCompile` (I0017), exit `101`, or, if the C compiler cannot compile the probe file either, `CCompilerCannotCompile` (E0865), exit `1` (*The C compiler that cannot compile*, below). The compiler decides from "the tool could not start" or "a signal ended it". It never decides from the number of an exit status.

The message names the tool as it ran (`cc`, or `zig cc` for `--target`) and begins with a fixed text, so a script can tell the two cases apart without a second code:

| Case | Message | Help |
|------|---------|------|
| It could not start | ``could not start the C compiler `cc`: `` and the reason, `not found on PATH` or `not executable` | `install a C compiler or put it on PATH`; for `--target`, the help names `zig` |
| A signal ended it | ``the C compiler `cc` ended on signal 9 (SIGKILL)``; the message gives the number and the name of the signal. If the platform has no name for the signal, it gives the number only | `the host stopped the C compiler; check memory and run again` |

E0860 has no span. It never carries the note of I0017 that says the source passes `blink check` and that the probable cause is a bug of the compiler. The cause is not a bug of the compiler.

**One report, before any unit compiles.** Before `blink build` compiles a unit, it runs the C compiler once to learn which compiler it is. A tool that is missing is reported once, at this step, and no unit compile starts. If the tool cannot start at this step, or a signal ends it, the stop is E0860. A non-zero exit at this step is not a stop: the build continues, and a compile that fails later decides the report.

**An interrupt is not a cause.** If the compiler itself receives SIGINT or SIGTERM, it stops, prints no diagnostic and exits `1`. A terminal sends Ctrl-C to the whole process group, so the C compiler gets the signal too; the rule looks only at the signal that the compiler itself received. If a signal ends only the C compiler, the result is E0860 and the message names the signal. This is true for every signal, SIGINT included. The promise of §6.7.1 does not apply to a stop that the compiler itself receives as an interrupt.

`blink check` runs no C compiler. E0860 does not change it, and it never reports E0860.

```
$ blink build hi.bl                  # no `cc` on PATH
error[E0860] (CCompilerDidNotRun): could not start the C compiler `cc`: not found on PATH
  help: install a C compiler or put it on PATH
$ echo $?
1

$ blink build --target aarch64-linux-gnu hi.bl      # no `zig` on PATH
error[E0860] (CCompilerDidNotRun): could not start the C compiler `zig cc`: not found on PATH
  help: install `zig` or put it on PATH
$ echo $?
1

$ blink build big.bl                 # the out-of-memory killer ends `cc`
error[E0860] (CCompilerDidNotRun): the C compiler `cc` ended on signal 9 (SIGKILL)
  help: the host stopped the C compiler; check memory and run again
$ echo $?
1

$ blink build big.bl                 # the user presses Ctrl-C
$ echo $?
1
```

In the last example the compiler itself got SIGINT, so it prints no diagnostic. If `kill -INT` goes to the process of `cc` only, the compiler does not get the signal, and the result is ``error[E0860] ...: the C compiler `cc` ended on signal 2 (SIGINT)``, exit `1`.

**The C compiler that cannot compile.** A C compiler can start, run to its end, and still compile nothing: the host has no C library headers, `cc` is a wrapper that passes a flag that the real compiler does not know, or the disk is full. Then a failed compile says nothing about the program or about the Blink compiler. So a C compile that fails is not enough for a report. The C compiler must also compile the **probe file**, a C file that holds one line:

```c
#include <stdio.h>
```

| The probe file | Report |
|----------------|--------|
| compiles | the report for the compile that failed: E0855, E0858, E0859, E0861, E0862, E0863 or I0017 |
| does not compile | `CCompilerCannotCompile` (E0865), no span, exit `1`. It is the only error of the build |
| the C compiler cannot start on it, or a signal ends it | `CCompilerDidNotRun` (E0860) |

The compiler compiles the probe file only when it would report one of the seven codes in the first row. A compile that a signal ended is E0860 at once, and a build with no failed compile never compiles the probe file.

The probe file compiles to an object file, with the C compiler, the target and the flags that Blink gives to every unit, the pins of §9.1 too. It gets no include path, no vendored directory and no flag that the program or its packages bring. A flag that a `cc` wrapper adds is a part of that C compiler, so a wrapper with an unknown flag is E0865. Only pass or fail counts. The compiler copies the text of the C compiler and does not read it.

A program with an `@ffi` header and a program without one get the same report:

```blink
@ffi("cos", header: "math.h")
fn c_cos(x: Float) -> Float ! ()

fn main() ! IO.Print {
    io.println("{c_cos(0.0)}")
}
// blink check: exit 0
// blink build, on a host with no C library headers: error[CCompilerCannotCompile] (E0865), no span, exit 1
//   not E0859 at the @ffi line: `math.h` is not the cause
```

```
$ blink build hello.bl               # the host has no C library headers
error[E0865] (CCompilerCannotCompile): the C compiler `cc` cannot compile a file that holds only `#include <stdio.h>`
  note: the cause is this C compiler or its host, not your Blink source
  note: the C compiler said (first 10 lines):
        <stdin>:1:10: fatal error: stdio.h: No such file or directory
  help: repair or replace this C compiler; this command shows the fault without Blink:
        echo '#include <stdio.h>' | cc -O1 -x c -c - -o build/stdio_probe.o -Werror=incompatible-pointer-types -Werror=int-conversion
$ echo $?
1

$ blink build hello.bl               # `cc` prints `cc: broken` and exits 1 for every file
error[E0865] (CCompilerCannotCompile): the C compiler `cc` cannot compile a file that holds only `#include <stdio.h>`
  note: the cause is this C compiler or its host, not your Blink source
  note: the C compiler said (first 10 lines):
        cc: broken
  help: (the same)
$ echo $?
1

$ blink build --target aarch64-linux-gnu hello.bl      # `zig cc` cannot compile the probe file
error[E0865] (CCompilerCannotCompile): the C compiler `zig cc` cannot compile a file that holds only `#include <stdio.h>`
```

The first line is the same for each kind of fault; the copied text shows which kind it is. If the C compiler printed nothing, the note says so: `the C compiler printed nothing`. The command in the help has the tool, the target and the flags of the compile that failed on the probe file, and it writes its object file in the directory where the build writes, so it also fails on a full disk. If the command passes, the C compiler can compile the probe file again; that does not prove that the build passes. The help names no package: the compiler does not know which repair the host needs.

`blink run` gives the same report and exits `1`, and the program does not start. `blink test` marks each file that needed a C compile as `BUILD FAILED`, with this report below it (§8.10.5). `blink check` runs no C compiler and never reports E0865.

```
$ blink test hello_test.bl           # the host has no C library headers
BUILD FAILED hello_test.bl
  error[E0865]: the C compiler `cc` cannot compile a file that holds only `#include <stdio.h>`
    note: ...

0 passed, 0 failed (of 0); 1 file did not build
$ echo $?
1
```

These cases are not E0865:

| Case | Result |
|------|--------|
| Every object file is in the cache, no C test has to run, and the C compiler can still link | The build passes, exit `0`: no C compile failed. If the link fails, it is `LinkFailed` (E0857) |
| The C compiler compiles, but cannot link | `LinkFailed` (E0857): the probe file is compiled and not linked |
| The host has `stdio.h`, and does not have `math.h` | `ForeignHeaderNotFound` (E0859) at the `@ffi` line |
| A package vendors a directory with a bad `stdio.h`, and `cc` is good | The probe file does not see that directory, so it compiles. The report is E0858 if the vendored C does not compile; else E0863 if an `@ffi` header includes the bad `stdio.h`; else I0017 with the note that names the native dependency |
| The disk has space for the object of the probe file, and not for the object of a unit | The report of the compile that failed. For the generated C it is I0017, and the copied text of the C compiler names the disk |

#### 6.7.4 Exit Codes

`blink check` and `blink build` exit with one of three codes:

| Exit | Meaning |
|------|---------|
| `0` | No error. Warnings do not change this, except under `--strict`, where a warning is an error. |
| `1` | At least one error: an error in the program, or a cause outside the Blink source that has its own error code (§6.7.3). Also a stop on SIGINT or SIGTERM that the compiler itself received, which prints no diagnostic (§6.7.3). |
| `101` | An internal compiler error, an `I` code of the catalog (`ERROR_CATALOG.md`, *Internal Compiler Errors*). This is a bug of the compiler; for I0017 it is the probable cause (below). |

No other code exists for these commands. Exit `101` means a compiler bug only for `blink check` and `blink build`. A program that panics under `blink run` also exits `101`; there, the code is the code of the program (§2.20 *Panic Hook*).

When the front end finds no error and a later step of `blink build` stops with an internal error, the diagnostic carries a note: this source passes `blink check`. The diagnostic does not tell the user to use another compiler build.

The note of I0017 says that a bug of the compiler is the *probable* cause. The probe file of §6.7.3 compiled, so the C compiler works, but the build cannot prove that no other fault of the host stopped the larger compile. The exit code stays `101`. Every I0017 has this note. If the program has an `@ffi` declaration or a native dependency, a second note names them (§8.10.5).

```
$ blink build app.bl
ice[GeneratedCDidNotCompile] (I0017): the generated C did not compile
  note: this source passes `blink check`, and the C compiler compiles a file that holds only `#include <stdio.h>`; the probable cause is a bug of the compiler
  note: the C compiler said (first 10 lines):
        ...
$ echo $?
101
```

#### 6.7.5 Generic Functions

A generic function body is typed once, at its definition. `blink check` gives the same verdict on it whether or not code calls it, and whether or not an instance exists. Each trait obligation in the body is solved there (§3.6 *Trait Bounds*). A member looked up on a type parameter `T` that no bound of `T` gives is E0505 (§6.3.3). Each other obligation that no bound on `T` and no impl that holds for every `T` proves is E0306 at the expression that needs it. This covers a call to a function with a bound, a conversion such as `Int.from(a)`, an operator and `==`. Only the rules on the closed list in §3.6 *Trait Bounds* are judged on each instance that exists.

```blink
trait Sh { fn sh(self) -> Int }
fn h[U: Sh](x: U) -> Int { x.sh() }

fn g[T](x: T) -> Int { h(x) }       // E0306 at `h(x)`: write `[T: Sh]`. No code calls `g`; the verdict is the same.
fn f[T](a: T) -> Int { Int.from(a) } // E0306 at `Int.from(a)`: write `[T: Into[Int]]`. A call `f(3)` adds no error.
```

A generic that needs ever larger instances of itself is not a cause outside the Blink source. `blink check` reports it as E0324 on the declaration, or as E0325 when the budget stops the program (§3.4 *Limit on Generic Instances*). It does not hang, and it does not run out of memory. The LSP and the daemon report the same errors. A file with another error shows that error first, and `blink check` and `blink build` still give the same verdict for the same file.

```blink
fn r[T](x: T, n: Int) -> Int {
    if n == 0 { return 0 }
    r[List[T]]([x], n - 1)      // blink check and blink build: error[InstantiationCycle] (E0324), exit 1
}
```

#### 6.7.6 What Keeps the Promise

The test suite of the compiler holds the promise. Each file of the check-clean corpus must build, and a generic function in it needs at least one instance, so the build types the instance as well. A file that `blink check` accepts and `blink build` rejects for a cause outside §6.7.3 fails the suite. The known failures, each with its tracker entry, are kept in the gate and in the tracker, not in this specification. A known failure is a bug of the compiler. It does not narrow the promise.

#### 6.7.7 A Program With No `fn main`

A program has an entry point when its entry file declares `fn main` (§2.2). The entry file is the file that you give to `blink build` or `blink run`, or, for a package, the entry module `src/<name>.bl` (§10.5 *Package Entry Resolution*). A `fn main` in a module that the entry file imports is not the entry point. A file whose `fn main` has a parameter or a type parameter does declare `fn main`: it gets the error `MainTakesNoParameters` (§2.1), and not the note below. Whether `fn main` exists is a fact of the source, and `blink check` has seen it. The four commands treat it as follows:

| Command | A file, an empty file or a package with no `fn main` |
|---------|------------------------------------------------------|
| `blink check` | No change. It reports the errors of the program. The missing `fn main` is not an error, so a clean check stays clean. |
| `blink test` | No change. A test file needs no `fn main` (§8.10). |
| `blink build` | It compiles every module, writes no binary, prints the note below on standard error, and exits `0`. |
| `blink run` | A usage error. It stops before any compile and exits `2`. |

**`blink build`.** The note is this line, with no code and no span:

```
note: no fn main; compiled as a library, no binary written
```

The build is not a stop. It ends with exit `0`, so the promise of §6.7.1 holds for it, and §6.7.3 does not list it. The note is not a warning, so `--strict` does not change the exit code. The rule is the same for a file, an empty file and a package. An empty file compiles no code, and it gets the same note and the same exit code. A loose file that gets this note is still never library code for `PanicInLibrary` (W0705): that lint reads the package rule of §2.20, not this note.

**The did-you-mean.** When the entry file declares a top-level fn whose name is one edit from `main`, the note has a second line. One edit is one character added, removed or changed, or two adjacent characters swapped. This covers `mian` and `Main`:

```
note: no fn main; compiled as a library, no binary written
  help: did you mean `main`? `mian` in typo.bl is one edit from `main`
```

**`blink run`.** There is nothing to run, so the command is used in a wrong way. It is the same class as `blink test` on a path with no test file (§8.10.7). The command prints the error as text on standard error and exits `2`. It does not compile anything first, and it writes no binary:

```
error: no fn main in typo.bl; nothing to run
  help: did you mean `main`? `mian` in typo.bl is one edit from `main`
```

The `help` line is there only when a did-you-mean applies. The error has no code and no catalog row.

**`--json`.** The two commands give the same information in a stable shape. Both shapes use the key `kind` with the value `"no_entry_point"`. This `kind` is not an error code, and it has no catalog entry. `help` is present only when a did-you-mean applies.

`blink build --json` writes the note as one entry of `diagnostics` (§6.5) with `severity` `"note"`, and no `code` and no `span`. The note also goes to standard error as text:

```json
{"diagnostics": [{"severity": "note", "kind": "no_entry_point", "message": "no fn main; compiled as a library, no binary written", "help": "did you mean `main`? `mian` in typo.bl is one edit from `main`"}]}
```

`blink run --json` writes one object on standard output. The text of the error also goes to standard error, and the exit code is `2`. This differs from the usage errors of §8.10.7, which leave standard output empty under `--json`. A caller can then tell this stop from a failing program without reading text:

```json
{"usage_error": {"kind": "no_entry_point", "message": "no fn main in typo.bl; nothing to run", "help": "did you mean `main`? `mian` in typo.bl is one edit from `main`"}}
```

```blink
// stats.bl
fn mean(xs: [Int]) -> Int { xs.len() }
// blink check stats.bl:  exit 0
// blink test stats.bl:   unchanged
// blink build stats.bl:  exit 0, no binary
//   note: no fn main; compiled as a library, no binary written
// blink run stats.bl:    exit 2, nothing compiled
//   error: no fn main in stats.bl; nothing to run

// typo.bl
fn mian() { io.println("hi") }
// blink build typo.bl:   exit 0, no binary, the note and the did-you-mean help
// blink run typo.bl:     exit 2, the error and the did-you-mean help

// empty.bl has no text
// blink check empty.bl:  exit 0
// blink build empty.bl:  exit 0, no binary, the note (no help)
// blink run empty.bl:    exit 2, no help

// app.bl
import stats
fn use_it() -> Int { stats.mean([1, 2]) }
// blink build app.bl:    exit 0, no binary, the note: `app.bl` has no `fn main`, and a `fn main` in an imported module does not count
// package `stats` with src/stats.bl and no `fn main`:
// blink build:           exit 0, no binary, the note
// blink run:             exit 2

// ok.bl
fn main() { io.println("hi") }
// blink build ok.bl:     a binary, exit 0, no note
// blink run ok.bl:       runs the program
```

---

## 7. Error Handling

### 7.1 No Exceptions

Blink has no exceptions, no `try`, no `catch`, no `finally`, no `throw`. All error handling uses values and types.

**Why:**

1. **Exceptions are invisible control flow.** A function signature `fn process(data: Str) -> Report` tells you nothing about whether it might throw `IOException`, `ParseException`, `ValidationError`, or any other exception. You have to read the body -- and every function it calls, transitively -- to know. This violates locality of reasoning. For an AI with a finite context window, this means loading potentially the entire call graph to understand error behavior.

2. **Exception handling is a footgun for AI.** LLMs generate incorrect `try`/`catch` blocks at high rates: catching too broadly (`catch Exception`), catching in the wrong order, forgetting cleanup in `finally`, swallowing errors silently. The `?` operator is one character with exactly one meaning.

3. **`Result[T, E]` makes errors visible in the type signature.** When you see `-> Result[Config, ParseError]`, you know this function can fail, you know how it can fail, and the compiler enforces that you handle it. No surprises.

4. **Effect handlers already replace the useful part of exceptions.** The "throw and catch at a distance" pattern that exceptions enable is handled by effect handlers in Blink -- but with the effect declared in the type signature, making it visible.

### 7.2 Result Type and `?` Operator

```blink
type Result[T, E] {
    Ok(T)
    Err(E)
}
```

Functions that can fail return `Result`:

```blink
fn read_config(path: Str) -> Result[Config, ConfigError] ! FS.Read {
    let text = fs.read(path)?             // returns Err(FsError) on failure
    let parsed = toml.parse(text)?        // returns Err(ParseError) on failure
    let config = validate(parsed)?        // returns Err(ValidationError) on failure
    Ok(config)
}
```

The `?` operator desugars to:

```blink
// `let text = fs.read(path)?` becomes:
let text = match fs.read(path) {
    Ok(val) => val
    Err(e) => return Err(e)
}
```

The `?` operator requires the error type to **match exactly** — there is no implicit conversion. When the callee's error type differs from the function's declared error type, convert explicitly with `.map_err()` and `From`:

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

impl From[ValidationError] for ConfigError {
    fn from(e: ValidationError) -> ConfigError { ConfigError.Validation(e) }
}

// Explicit error conversion at each ? site
fn read_config(path: Str) -> Result[Config, ConfigError] ! FS.Read {
    let text = fs.read(path)
        .map_err(fn(e) { ConfigError.from(e) })?
    let parsed = toml.parse(text)
        .map_err(fn(e) { ConfigError.from(e) })?
    validate(parsed)
        .map_err(fn(e) { ConfigError.from(e) })?
    Ok(parsed)
}
```

**Matching on Result:**

```blink
match read_config("app.toml") {
    Ok(config) => start_server(config)
    Err(ConfigError.Fs(e)) => io.println("Can't read config: {e}")
    Err(ConfigError.Parse(e)) => io.println("Bad config syntax: {e}")
    Err(ConfigError.Validation(e)) => io.println("Invalid config: {e}")
}
```

The match is exhaustive. Add a new variant to `ConfigError` and the compiler tells you everywhere you forgot to handle it.

### 7.3 Option Type and `??` Operator

```blink
type Option[T] {
    None
    Some(T)
}
```

`Option` is for the absence of a value -- not an error, just "nothing here."

```blink
fn find_user(id: Int) -> Option[User] ! DB {
    db.query_one(t"SELECT * FROM users WHERE id = {id}")
}
```

The `??` operator provides a default when the value is `None`:

```blink
let name = user.nickname ?? user.full_name ?? "Anonymous"
```

This desugars to nested match:

```blink
let name = match user.nickname {
    Some(n) => n
    None => match user.full_name {
        Some(f) => f
        None => "Anonymous"
    }
}
```

The right operand of `??` is the body of the `None` arm, so it may be a jump (§2.11 *Jumps*): `let user = find(id) ?? return Err(NotFound)`.

`T?` is the one spelling of `Option[T]` in a type (§3.2 *One Spelling for List and Option Types*):

```blink
type UserProfile {
    name: Str
    bio: Str?        // Option[Str]
    avatar_url: Str?  // Option[Str]
}
```

**Combining `?` and `??`:**

```blink
// `?` propagates Result errors, `??` defaults Option values
fn get_display_name(user_id: Int) -> Result[Str, DBError] ! DB {
    let user = db.find_user(user_id)?          // propagate DBError
    let name = user.nickname ?? user.email      // default if no nickname
    Ok(name)
}
```

### 7.4 Error Propagation Examples

**Simple propagation through a call chain:**

```blink fragment
type AppError {
    DB(DBError)
    Net(NetError)
    Text(ConversionError)
    Parse(ParseError)
}

fn fetch_weather(city: Str) -> Result[Weather, AppError] ! Net {
    let response = net.get("https://api.weather.com/{city}")?
    let weather = json.parse[Weather](response.body.to_str()?)?
    Ok(weather)
}

fn fetch_and_store(city: Str) -> Result[(), AppError] ! Net, DB {
    let weather = fetch_weather(city)?
    db.insert("weather", weather)?
    Ok(())
}

fn update_all_cities() -> Result[Int, AppError] ! Net, DB, IO {
    let cities = db.query[Str]("SELECT name FROM cities")?
    let mut count = 0
    for city in cities {
        fetch_and_store(city)?
        count = count + 1
    }
    io.println("Updated {count} cities")
    Ok(count)
}
```

**Handling errors at the boundary:**

```blink
fn main() {
    match update_all_cities() {
        Ok(n) => io.println("Done. Updated {n} cities.")
        Err(AppError.DB(e)) => {
            io.eprintln("Database error: {e}")
            env.exit(1)
        }
        Err(AppError.Net(e)) => {
            io.eprintln("Network error: {e}")
            env.exit(2)
        }
        Err(AppError.Parse(e)) => {
            io.eprintln("Parse error: {e}")
            env.exit(3)
        }
    }
}
```

**Partial error handling (handle some, propagate others):**

```blink
fn resilient_fetch(city: Str) -> Result[Weather?, AppError] ! Net, IO {
    match fetch_weather(city) {
        Ok(w) => Ok(Some(w))
        Err(AppError.Net(_)) => {
            io.println("Network error for {city}, skipping")
            Ok(None)
        }
        Err(e) => Err(e)  // propagate DB and Parse errors
    }
}
```

Errors are values. They compose, propagate, and pattern-match like any other value. Every error path is visible in the type signature. The compiler enforces exhaustive handling. The AI never has to guess what can go wrong.

### 7.5 Panicking Accessors: `unwrap` and `unwrap_err`

`unwrap` and `unwrap_err` take the payload out of a `Result` or an `Option`. When the value holds the other arm, they panic. The panic message shows the value that was there, so the arm a method panics on must implement `Debug` (§3.6.1 *Debug vs Display*). The methods are built in and behave as if declared:

```blink
impl[T, E] Result[T, E] where E: Debug {
    fn unwrap(self) -> T        // panics on Err(e)
}

impl[T, E] Result[T, E] where T: Debug {
    fn unwrap_err(self) -> E    // panics on Ok(v)
}

impl[T] Option[T] {
    fn unwrap(self) -> T        // panics on None; no bound, None holds no value
}
```

**The rule.** A `Result` or `Option` method that panics on an arm requires `Debug` on that arm's payload type. The rule applies to every such method, including any method added in a later version. A form that never panics carries no bound: `ok`, `map`, `map_err`, `ok_or`, `?`, `??` and `match` (§7.6).

**Checked at the call.** The compiler checks the bound at each call against the receiver's type. A missing `Debug` is `error[TraitBoundNotSatisfied]` (E0306), the same code that assertions use (§2.20 *Built-in Assertions*). A generic function does not get the bound from its body. A function that calls `.unwrap()` on a `Result[T, E]` with a type parameter `E` declares `E: Debug` itself:

```blink
fn first_ok[T, E: Debug](results: List[Result[T, E]]) -> T {
    results.get(0).unwrap().unwrap()
}
```

There is no placeholder. A program that could print a value it cannot render does not compile.

**Panic message.** The text after the prefix is exactly `debug()` of the payload:

| Call | Panics on | Message |
|------|-----------|---------|
| `r.unwrap()` | `Err(e)` | `unwrap called on Err: ` followed by `e.debug()` |
| `r.unwrap_err()` | `Ok(v)` | `unwrap_err called on Ok: ` followed by `v.debug()` |
| `o.unwrap()` | `None` | `unwrap called on None` |

This text is normative, so a test can match it with `assert_panics` (§2.20):

```blink
@derive(Debug)
type ParseError {
    Empty
    BadDigit(ch: Char)
}

test "unwrap shows the error" {
    let r: Result[Int, ParseError] = Err(ParseError.BadDigit('x'))
    assert_panics(matching: "unwrap called on Err: BadDigit('x')") {
        let _ = r.unwrap()
    }
}
```

The runtime may add a lead-in such as `panic: ` and a location suffix such as ` at main.bl:12`. Those parts are not normative; do not match on them. A change to the `Debug` format of a type (§3.6.1) also changes this message.

**Diagnostic.** The primary span is the `.unwrap()` call. When the payload type is a type parameter, a secondary label points at its binder. The help lists the fixes in this order:

1. Add `@derive(Debug)` to the type, or `: Debug` to the binder. The compiler offers the `@derive(Debug)` fix only for a type the user declares. It never offers it for a stdlib type or a type from another package.
2. Use `match` and call `panic` with a message.
3. Use `??` on an `Option`, or `.ok() ??` on a `Result`, when the code must not panic. This changes behavior.

```
error[E0306]: trait bound not satisfied
 --> src/config.bl:8:16
   |
 8 |     let port = parse_port(raw).unwrap()
   |                ^^^^^^^^^^^^^^^^^^^^^^^^ `PortError` does not implement `Debug`
   |
   = note: `unwrap` panics on `Err` and shows the error with `debug()`
   = help: add `@derive(Debug)` to `PortError`
   = help: or use `match` and call `panic` with a message
   = help: or use `.ok() ??` to give a default (this does not panic)
```

The stdlib error types, such as `ConversionError`, `FsError`, `DBError` and `NetError`, implement `Debug`, so `.unwrap()` on a stdlib `Result` compiles. Their `Display` impls stay.

### 7.6 Option and Result Methods

The tables below are the full method set of `Option[T]` and `Result[T, E]`. The other forms are `?`, `??` and `match`. A name that is in no table is not a method of the type.

**`Option[T]`**

| Method | Signature | Result |
|--------|-----------|--------|
| `is_some` | `fn is_some(self) -> Bool` | `true` for `Some` |
| `is_none` | `fn is_none(self) -> Bool` | `true` for `None` |
| `unwrap` | `fn unwrap(self) -> T` | The payload of `Some`; panics on `None` (§7.5) |
| `map` | `fn map[U](self, f: fn(T) -> U ! _) -> U? ! _` | `Some(f(x))` for `Some(x)`; `None` for `None` |
| `ok_or` | `fn ok_or[E](self, e: E) -> Result[T, E]` | `Ok(x)` for `Some(x)`; `Err(e)` for `None` |

**`Result[T, E]`**

| Method | Signature | Result |
|--------|-----------|--------|
| `is_ok` | `fn is_ok(self) -> Bool` | `true` for `Ok` |
| `is_err` | `fn is_err(self) -> Bool` | `true` for `Err` |
| `unwrap` | `fn unwrap(self) -> T` | The payload of `Ok`; panics on `Err` (§7.5) |
| `unwrap_err` | `fn unwrap_err(self) -> E` | The payload of `Err`; panics on `Ok` (§7.5) |
| `map` | `fn map[U](self, f: fn(T) -> U ! _) -> Result[U, E] ! _` | `Ok(f(x))` for `Ok(x)`; the same `Err(e)` for `Err(e)` |
| `map_err` | `fn map_err[F](self, f: fn(E) -> F ! _) -> Result[T, F] ! _` | The same `Ok(x)` for `Ok(x)`; `Err(f(e))` for `Err(e)` |
| `ok` | `fn ok(self) -> T?` | `Some(x)` for `Ok(x)`; `None` for `Err(_)` |

`unwrap` and `unwrap_err` keep the `Debug` bounds of §7.5. No other method in the tables panics.

The callback of `map` and `map_err` has the effect row `! _`. The method forwards the effects of the callback to its caller, in the same way as `List.map` (§3.2.2, §4.15.2). A callback with no effects makes a call with no effects.

Each method has the meaning of this `match`:

```blink
impl[T] Option[T] {
    fn is_some(self) -> Bool { match self { Some(_) => true, None => false } }
    fn is_none(self) -> Bool { match self { Some(_) => false, None => true } }
    fn map[U](self, f: fn(T) -> U ! _) -> U? ! _ {
        match self { Some(x) => Some(f(x)), None => None }
    }
    fn ok_or[E](self, e: E) -> Result[T, E] {
        match self { Some(x) => Ok(x), None => Err(e) }
    }
}

impl[T, E] Result[T, E] {
    fn is_ok(self) -> Bool { match self { Ok(_) => true, Err(_) => false } }
    fn is_err(self) -> Bool { match self { Ok(_) => false, Err(_) => true } }
    fn map[U](self, f: fn(T) -> U ! _) -> Result[U, E] ! _ {
        match self { Ok(x) => Ok(f(x)), Err(e) => Err(e) }
    }
    fn map_err[F](self, f: fn(E) -> F ! _) -> Result[T, F] ! _ {
        match self { Ok(x) => Ok(x), Err(e) => Err(f(e)) }
    }
    fn ok(self) -> T? {
        match self { Ok(x) => Some(x), Err(_) => None }
    }
}
```

`ok_or(e)` evaluates `e` before the call, as each argument is. Use `match` when `e` is costly to build and the value is usually `Some`.

To get a default from a `Result`, drop the error with `ok` and use `??`. To change the error type before `?`, use `map_err`:

```blink
let n = s.parse_int().ok() ?? 0

fn read_config(path: Str) -> Result[Config, ConfigError] ! FS.Read {
    let text = fs.read(path).map_err(fn(e) { ConfigError.from(e) })?
    parse_config(text)
}
```

**Names not in the table.** A call to a name that is in no table is E0505 `UnresolvedMethod`. Where a Blink form does the same job, the help names that form. The list below is closed. It holds only names that this specification once used. A new row needs a panel vote. The list is not part of the §3.2 table of removed names, because no released Blink accepted these names.

| Name | Blink form |
|------|------------|
| `unwrap_or(d)` | `o ?? d` on an `Option`; `r.ok() ?? d` on a `Result` |
| `unwrap_or_else(f)` | The same, with the expression that `f` returns in place of `d`; or `match` |
| `expect(msg)` | `match` with `panic("msg")` in the arm that fails; or `unwrap` |
| `and_then(f)` | `?` in a function that returns an `Option` or a `Result`; or `match` |

The name `log` on a `Float` or `F32` is a second source of E0505 with required help. It is not a row of this table, because this specification never used it. The help names `ln`, `log2` and `log10` (§3.2.6 *Float Math*). The name `to_f32` on a `Float` is a third source. Its help names `to_f32_checked()` (§3c.3).

The edit from `unwrap_or(d)` to `??` is machine-applicable only when `d` has no effect and cannot panic: a literal, a local name, or a field read of a local name. In all other cases the diagnostic has help text and no edit. The reason: the argument of a method call runs before the call, but the default of `??` runs only when the left side is `None` (§2.22 *Evaluation Order*). A rewrite of `o.unwrap_or(load())` to `o ?? load()` would stop `load()` from running when the value is `Some`. The help says so.

```
error[UnresolvedMethod]: no method `unwrap_or` on `Int?`
 --> src/main.bl:6:15
   |
 6 |     let n = o.unwrap_or(load())
   |               ^^^^^^^^^ `Option` has no method `unwrap_or`
   |
   = help: use `o ?? load()` to give a default
   = note: `load()` does not run when the value is `Some`; as an argument of `unwrap_or`, it ran every time
```
