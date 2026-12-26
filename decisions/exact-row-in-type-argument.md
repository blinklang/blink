[< All Decisions](../DECISIONS.md)

# An Exact Row in a Type Argument: Design Rationale

`Hold` is a struct with one callback, `f`, and a row slot. This program printed, and neither `go` nor `look` declared an effect:

```blink fragment
fn fill(mut xs: List[Hold[! IO.Print]]) {
    xs.push(Hold { f: loud })
}

fn go(k: fn(List[Hold[! IO.Print]]) -> ()) {
    let xs = [Hold { f: quiet }]
    k(xs)          // `fill` adds a callback that prints
    look(xs)       // prints LOUD
}

go(fill)
```

A direct `fill(xs)` was already `EffectMismatchInFnType` (E0574), because the parameter of `fill` has a `mut`. A fn type carries no `mut` (§3.6), so the call through `k` was legal. In the quotes, `count` is a fn that only reads its list, and `sneaky` has no `mut` on its parameter and changes the list through `let mut c = xs`.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals, debated the points that differed, and voted. The first question was whether the language must do anything.

#### Phase A: Independent proposals

All six seats answered that the language must act, and all six preferred the same rule: a row inside a type argument must match exactly, with or without `mut`. All six put the error at `k(xs)`, not at `go(fill)`.

- **Systems:** "A list is a pointer. `sneaky` has no `mut` parameter and changes the caller's list through an alias, with only a warning [facts]. So "no `mut`" is not proof of "read only", and a check that trusts it leaves the hole open in the direct call too."
- **Web/Scripting:** "`go` declares no effect and prints. The reader of a signature has no way to find that out." On the cost: "`count(xs)` is the real cost: a harmless call becomes an error. The repair is one token, and the result is a better signature, because `count` never needed `IO.Print`".
- **PLT:** "So a rule for fn values only, or for `mut` only, leaves the hole open. The cause is the widening of a shared list, not the erased `mut`."
- **DevOps:** "So this proposal removes an exception. It adds no concept, no code and no syntax."
- **AI/ML:** "A model that knows "rows inside a type argument must match" has nothing to add for `Hold`. Today it must learn that `List[fn() -> ()]` and `List[Hold]` follow different rules."
- **Minimalism:** "A user who moves a fn into a one-field type must not lose the check."

The second choice of each seat was the exact match for a call through a fn value only, so that a direct `count(xs)` stays legal. The seats differed on `Option` and other types that nothing can change, on the place of the error for `k: fn(List[Hold[! _]]) -> ()`, and on `Server`.

Rejected by all: no change; a warning; `mut` in fn types; an error at `go(fill)` for a `k` that names `IO.Print`.

#### Phase B: Debate highlights

The panel got one measurement: the exact match at a direct call refuses no line in the library, the examples or the command-line tool. In the 213 test files it refuses one, whose case exists to hold the old rule.

- **The second choice.** PLT's program with `id`, a fn that returns its argument, changed the list with no `mut` parameter, no fn value and no warning. Web/Scripting: "In Phase A I held S as a workable second choice with a stricter alias rule. It is not workable, so I now have no second choice." Minimalism: "S is then a read-only type with no name. `[! _]` is that type, and it exists."
- **`Option`, tuples and `Box`.** Minimalism wrote in Phase A: "one rule for all type arguments is worth more than this case". The other seats had another answer or none, or a narrower rule, and moved to this one. Two programs from the seats show why "a list or a map" is not enough: a `Channel[Hold]`, and a type with a callback that takes a `T`:

```blink fragment
type Cell[T] { put: fn(T) -> () }

fn run(h: Hold) { (h.f)() }
fn feed(c: Cell[Hold[! IO.Print]]) { (c.put)(Hold { f: loud }) }

fn go() {
    let c: Cell[Hold] = Cell { put: run }
    feed(c)                      // must be E0574 at `c`
}
```

- PLT on that program: ""Does it hold a list or a map?" is not a sound test for a type argument." Systems on a library that adds a private field `old: List[T]` to its `Box[T]`: "The caller now gets E0574 for a field that it cannot see."
- **The place of the error in `go(fill)`.** AI/ML gave up `k(xs)`: "`k(xs)` in `go` would be an error for each `go` that has a pure list, with no caller at fault, so nobody could write the type." Web/Scripting: "It is a different rule from the one for middleware, and one spelling must not have two."
- **`Server`.** PLT, Systems and AI/ML ran a program that adds a route to the server of the caller through its field `routes`. Minimalism: "`Server` is `Reg` with another name."

#### Phase C: Final vote

**Q0. Must the language change anything?** Yes, 6-0.

- **Systems:** "A row that can be false is of no use to a reader or to a tool."
- **Web/Scripting:** "The signature is what a user trusts, and here it is false."
- **PLT:** "The row in a signature is the promise that the effect system makes. A lint does not repair a false promise."
- **DevOps:** "Reviewers, policy checks and agents read the signature to know what code can do."
- **AI/ML:** "A model and a reader trust signatures, and nothing in the text of these programs shows that they are false."
- **Minimalism:** "The change removes a special case for row slots, so the language gets smaller."

**Q1. Which rule?** The row must match exactly at a direct call and through a fn value, and `mut` plays no part, 6-0. The other option was the exact match through a fn value only.

- **Systems:** "P compares two rows at the call, costs nothing at run time, and refused no line in lib/, examples/ and `src/cli.bl` in the measurement."
- **Web/Scripting:** "S also accepts `count(xs)` and refuses the same call in `go`."
- **PLT:** "`let mut b = id(a)` and a store in a struct field print `LOUD` with no `mut` parameter, no fn value and no alias by `let mut c = xs`."
- **DevOps:** "P reads types only, so the result is the same in the editor, in CI and with a precompiled library."
- **AI/ML:** "It is one sentence, "a row inside a type argument must match", and it is the rule that function types have today."
- **Minimalism:** "`[! _]` already says "I only read this", and the body is checked for it."

Four seats (systems, DevOps, AI/ML, minimalism) named the same concern: a fn in a library that only reads and names a fixed row refuses the list, and its caller cannot edit that fn. The caller then gives its list the row, or copies the list. Web/Scripting and PLT asked that the help show `[! _]` for a fn that only reads.

**Q2. Does the rule cover a type that nothing can change, such as `Option`, a tuple or `Box`?** Yes, 6-0.

- **Systems:** "With one rule for each type argument, the signature decides, and the user does not have to look in a type."
- **Web/Scripting:** "`Option[fn() -> ()]` is refused today for the same reason, and no user can guess why `Option[Hold]` differs."
- **PLT:** "To pass `Option` and `Box` but refuse `Cell`, the language needs a variance rule for each type. An exact match needs none, and `Option[fn() -> ()]` has it today."
- **DevOps:** "The user decides from the text of the type, and does not need a list of types that share."
- **AI/ML:** ""A value that shares nothing" asks the user to know what each type does inside".
- **Minimalism:** "one rule for every type argument needs no list of shared types and no walk through generic types."

**Q3. `go` takes `k: fn(List[Hold[! _]]) -> ()` and calls `k(xs)` with a pure list. Where is the error for `go(fill)`?** At `fill`, 6-0. The other option was `k(xs)`.

- **Systems:** "`k` promises to take each list, and `fill` does not. With Kxs, the correct `go(count)` has no form that compiles."
- **Web/Scripting:** "`go` keeps the promise of that type, so `k(xs)` is correct."
- **PLT:** "With Kxs, no body could use `k` on a list that it makes, and the correct `go(count)` would be refused."
- **DevOps:** "The mistake is in the call `go(fill)`, so the report must be there and not in `go`, which can be library code."
- **AI/ML:** "The error is then at the line that brings the fixed row, and `go` is correct alone."
- **Minimalism:** "An error at `k(xs)` would also refuse the correct `go(count)`, because the check of `go` cannot see which fn the caller gives."

**Q4. Does a bare `Server` fit `Server[! IO.Log]`?** No, 6-0.

- **Systems:** "An exception would keep the hole in the type that uses slots most."
- **Web/Scripting:** "An exception for one type is not a rule that a user can learn."
- **PLT:** "An exception for one library type would be a hole with a name."
- **DevOps:** "An exception for one library type would also be a rule that no signature shows."
- **AI/ML:** "A program outside the library can push a route through `s.routes`, so the exception keeps the hole in the type that is used most."
- **Minimalism:** "`Server` holds a list that a program outside `lib/std` can push to, so it is `Reg` with another name."

#### A later question: the result of a call

A reader of the draft found that the text did not say what a written type does to the result of a call. The six seats voted on four programs, where `mk` is a fn `-> List[Hold]` and `ys` is a `List[Hold]`:

```blink fragment
let mut s: Server[! IO.Log] = net.listen("0.0.0.0", 8080)       // E0574, 6-0
let a: List[Hold[! IO.Print]] = mk()                            // E0574, 6-0
let b: List[Hold[! IO.Print]] = ys.filter(fn(_h) { true })       // E0574, 6-0
let c: List[Hold[! IO.Print]] = ys.map(fn(h) { h })             // legal, 6-0
```

- **Systems:** "`listen` and `mk` have the same form of signature, and a signature does not say that the result is new."
- **Web/Scripting:** "A user cannot see from a signature that a list is new, so "new" must not be the test".
- **PLT:** "A result can be a new value or a shared one, and the type does not say which."
- **DevOps:** "If the row comes only from what a callback returns (`U` in `map`), the type at the `let` decides, and each value fits on its own."
- **AI/ML:** "If the panel finds none, change the declaration of `listen` so that the expected type can fill its row; do not make an exception for `net.listen`."
- **Minimalism:** "L1 cannot be legal while L2 is an error: no signature says that a result is new, and a fn can return a list that somebody else holds."

The first program was in §4.4.2 as the start of a loop that adds routes, and all six seats asked for another form there. Web/Scripting ran one: `Server { routes: [], ..net.listen("127.0.0.1", 0) }`. The section now shows it.

Not decided here: a struct update that gives a callback with more effects to the new value and shares a list of the old one, `Hooks { first: loud, ..h }`; and a fn that runs the callbacks of a `List[Hold[! _]]` and declares `! _`. Later panels answered both: [A new value that keeps an old list](kept-list-row.md), which also makes `Option`, `Result` and a tuple exceptions to Q2, and [A list of callbacks](row-of-a-list-parameter.md).

### Final Spec

§4.15.5 *A slot inside a type argument*, §4.15.1, §4.4.2 and §3.6:

```blink fragment
fn count(xs: List[Hold[! IO.Print]]) -> Int { xs.len() }
fn size(xs: List[Hold[! _]]) -> Int { xs.len() }
fn one(h: Hold[! IO.Print]) ! IO.Print { (h.f)() }

let xs = [Hold { f: quiet }]                              // List[Hold]
let a = count(xs)                                         // error[EffectMismatchInFnType]
let b = count([Hold { f: quiet }])                        // OK: a new list
let c = size(xs)                                          // OK: any row
one(Hold { f: quiet })                                    // OK: no type argument
let ys: List[Hold[! IO.Print]] = [Hold { f: quiet }]
let d = count(ys)                                         // OK: the same row
```

- A row inside a type argument must be equal to the expected row, for a row slot as for a fn type. This holds at an argument, a `let`, an assignment, a field and a `return`, and through a fn value.
- The result of a call has the row that the signature declares, or that an existing container fixes. Only a free type parameter takes the row of the written type.
- A `mut` on the parameter plays no part, and a fn type still carries no `mut`.
- Each element of a literal fits on its own.
- A slotted value fits when each of its fields fits. `Hold` fits. `Server` does not, because `routes` is a list.
- A `_` in the parameter of a callback type means every row, so a fn with one fixed row does not fit.

AI-first review: learnability pass (one sentence covers fn types and slots); consistency pass (it removes an exception); generability pass (`[! _]` for a fn that reads); debuggability pass (the message shows both types and both repairs); token efficiency pass (one row at the binding, no new syntax).
