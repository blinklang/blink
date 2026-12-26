[< All Decisions](../DECISIONS.md)

# A List of Callbacks as a Source of `_`: Design Rationale

`Hold` is a struct with one callback, `f`, and a row slot. A fn could take the row of one `Hold[! _]`, but not the row of a list of them. And when another parameter gave a source, the row of the list was not in the charge, so a fn with no effect in its signature printed:

```blink fragment
fn run_one(h: Hold[! _]) ! _ { (h.f)() }                             // legal
fn run_all(xs: List[Hold[! _]]) ! _ { for h in xs { (h.f)() } }      // E0551: `_` has no source

fn both(xs: List[Hold[! _]], k: fn() -> () ! _) ! _ {                // legal
    k()
    for h in xs { (h.f)() }
}

fn first(xs: List[Hold[! _]]) -> Hold[! _] { xs.get(0).unwrap() }    // legal

fn pure() {
    both([Hold { f: loud }], quiet)                                  // printed
    let h = first([Hold { f: loud }])
    (h.f)()                                                          // printed
}
```

The quotes use these names:

```blink fragment
fn both(xs: List[Hold[! _]], k: fn() -> () ! _) ! _                   // calls `k` and each callback of `xs`
fn give(ch: Channel[Hold[! _]], h: Hold[! _]) ! Async                 // sends `h` into `ch`
fn same(xs: List[Hold[! _]], h: Hold[! _]) -> List[Hold[! _]]         // returns `xs`, the list of its caller
fn s_get(s: S[! _], h: Hold[! _]) -> S[! _]                           // returns a new `S` with `h` added to its list
fn same_all(a: All[! _], _k: fn() -> () ! _) -> All[! _]              // returns `a`, which has a list in a field
```

`P1`, `1a`, `2a` and "point 3" are numbers of points in the proposals. `P1` is the rule that all six seats preferred, and `1a` is the first form of the union. `Now` in Q4 is the option that makes `s_get` and `same_all` errors in this decision.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals, debated the points that differed, and voted. The first question was whether the language must do anything.

#### Phase A: Independent proposals

All six seats answered that the language must act. All six preferred the same rule: a `! _` in the type of a parameter is a source at any depth of type arguments, for each container, and a `_` in a parameter of a callback is not. No seat wanted a list of permitted types.

- **Systems:** "A wrong row is worse than no row." On the fn literal, which had the rule already: "A named fn and a literal with the same signature must not differ."
- **Web/Scripting:** "The compiler sends the user in a circle. Ran: without `! _`, the help says "add `! _` to `run`". With `! _`, the error says that `_` has no source."
- **PLT:** "A fn with `_` is a fn for all rows `r`, and a call finds `r` from the arguments. `List[Hold[! r]]` tells `r` as exactly as `Hold[! r]` does".
- **DevOps:** "A user type and a library type get the same result, and a new container in `std` needs no change of the compiler."
- **AI/ML:** "A model that knows `run_one` writes `run_all` by analogy. That guess is wrong today and right under P1."
- **Minimalism:** "The gap is an exception ("not inside a type argument") that no text states; to remove it is smaller than to describe it."

The seats differed on one point: a list that exists already with one row, beside a source with more effects. Five seats took the union of the two rows. Minimalism took the rule for a type parameter: "A type parameter does this already: "A container that exists already .. fixes `T`, and the other values must fit it" (§4.15.2 [§4.15.1, *A container*]). `_` then acts as `T` does."

Rejected by all: no change. Rejected by each seat that named it: a table of permitted containers; a charge that depends on the body; a type around the list, `All[! _]`, as the answer.

#### Phase B: Debate highlights

- **A container that takes a value with no `mut`.** Web/Scripting, AI/ML and Minimalism each found that the reason for the union was not true for a `Channel`. This passed the check, and the pure callbacks of the channel then printed:

```blink fragment
fn give(ch: Channel[Hold[! _]], h: Hold[! _]) ! Async { ch.send(h) }

give(ch, Hold { f: loud })       // `ch` is a `Channel[Hold]`
```

- PLT moved to the rule of Minimalism: "My 1a gave each source its own row. That is sound only with extra rules: one for a result (2a), one for `mut`, one for a type that takes `T` in (point 3). Each is a case that a panel can miss."
- AI/ML moved too: "a model learns one rule for `T` and `_`, and a refusal with a repair costs less than a hidden effect."
- DevOps kept the union, for a list that is a parameter: "The author must widen the public type of `run`, which then breaks each caller that has a `List[Hold]`, or copy the list."
- Web/Scripting kept it too: "The usual program with this form is a list of pure rules and a callback that prints".
- Systems kept it, and moved the error for a list that comes back into the body: "The fault is in the body of `same`, so the error goes there".

#### Phase C: Final vote

**Q0. Must the language change anything?** Yes, 6-0, in Phase A.

**Is a `! _` inside a type argument of a parameter a source, for each container?** Yes, 6-0, in Phase A.

**Q1. A pure list that exists already, and a second source with more effects: `both(hooks, loud)`.** An error at `loud`, because the list fixes `_`, 4-2 (option B). The other option (A) was a legal call that is charged the union.

- **Systems:** *(dissent, A)* "`both` only reads, and to read a list with a wider row is safe and costs nothing."
- **Web/Scripting:** *(dissent, A)* "A list of pure hooks and one callback that prints is an everyday program: validators with `on_fail`, hooks with `on_error`."
- **PLT:** "`both` and `give` have the same shape of signature, and only one of them is harmless; a caller that reads the signature cannot tell which."
- **DevOps:** "B closes them at the call with one rule that reads only signatures, and it is the rule that `T` has already."
- **AI/ML:** "`both` and `give` have the same parameters in the same places, and a caller sees only the signature".
- **Minimalism:** "One rule serves `T` and `_`: a container that exists fixes the row."

Q2 and Q3 asked where the error goes for a list that comes back and for a `Channel`. They counted only if A won Q1, so they have no result.

**Q4. Does this decision also refuse a value that keeps a list in a field?** No, 6-0. It has its own question.

- **Systems:** "`Now` refuses `s_get(s1, Hold { f: loud })`, the builder that the spec shows as legal and that each web program uses."
- **Web/Scripting:** "`s_get` makes a new list and hides nothing."
- **PLT:** "The fault is that two values share one list, and `Hooks { first: loud, ..h }` has it with no `_` source at all, so one decision must close both."
- **DevOps:** "`same_all` is a real hole, but it is the same shared list as `Hooks { first: loud, ..h }`, so one decision must cover both."
- **AI/ML:** "A signature does not separate `s_get` (a new list) from `same_all` (the same list), so the repair needs its own design."
- **Minimalism:** "One decision must cover both."

**Q5. Is a `_` in the result of a callback parameter a source, as in `k: fn() -> List[Hold[! _]]` and `k: fn() -> Hold[! _]`?** Yes, 6-0.

- **Systems:** "The caller gives `k`, so the caller gives the row".
- **Web/Scripting:** "The caller gives the list through `k`, so the caller gives the row."
- **PLT:** "The caller gives the list through `k`, so the caller gives the row."
- **DevOps:** "The caller gives `k`, so the caller gives the row, and a list around the value changes nothing."
- **AI/ML:** "The caller gives the value through `k`, so the caller gives the row."
- **Minimalism:** "To keep E0551 would need an exception."

#### Phase D: Round 2 on Q1

The list fixes `_`, 5-1. Web/Scripting changed its vote.

- **Systems:** *(dissent, A)* "B makes `run(hooks: List[Hold])` pay O(n) and an allocation to say so, and the copy looks like dead code that the next reader removes." And: "If B wins, I accept it, on the condition that the help of E0574 shows the copy".
- **Web/Scripting:** "The failure of B is an error with a repair; the failure of A is a pure fn that prints."
- **PLT:** "B can become A later with no break only if the body checks stay as they are".
- **DevOps:** "B can be relaxed later with no broken program, and A cannot be tightened so."
- **AI/ML:** "A hidden effect under A has no error text, so nothing starts a repair."
- **Minimalism:** "One rule for `T` and `_`, read from the signature alone, closes each case we know, and a new container type needs no new case."

The text meets the condition of Systems: it shows the copy, `hooks.map(fn(h) { h })`, and a form with a type parameter that needs no copy.

Not decided here: two values that share one list through a field, such as `Hooks { first: loud, ..h }`, or a fn that returns its `All[! _]` argument with a wider row. A later panel answered both: [A new value that keeps an old list](kept-list-row.md).

### Final Spec

§4.15.2 *A list of callbacks as a source* and *A list beside another source*, with references from §4.15.1 and §4.15.5:

```blink fragment
fn run_all(xs: List[Hold[! _]]) ! _ { for h in xs { (h.f)() } }      // OK
fn run_made(make: fn() -> List[Hold[! _]]) ! _ { run_all(make()) }   // OK
fn run_with(k: fn(List[Hold[! _]]) -> ()) ! _ { k([]) }              // error[UnsourcedEffectWildcard]

fn pure() {
    run_all([Hold { f: loud }])                                      // error[UndeclaredEffect]
    both([Hold { f: loud }], quiet)                                  // error[UndeclaredEffect]
}

fn start(hooks: List[Hold]) ! IO.Print {
    both(hooks, loud)                                                // error[EffectMismatchInFnType] at `loud`
    both([Hold { f: quiet }], loud)                                  // OK: a new list
    both(hooks.map(fn(h) { h }), loud)                               // OK: a copy
}
```

- A `_` at any depth in the type arguments of a parameter is a source, for each container. So is a `_` in the result of a callback parameter.
- A `_` in a parameter of a callback is not a source.
- A call is charged the row in the type of the argument, not the row of the values at run time.
- A call has one row for `_`. A container that exists already fixes it, as for a type parameter, and each other argument must fit. A new literal fits element by element.
- A parameter `T[! _]`, such as `Server[! _]`, does not fix `_`. A builder that adds a callback stays legal.

AI-first review: learnability pass (one rule for `T` and `_`); consistency pass (a named fn and a fn literal agree); generability pass (`run_all` is the form that a model writes first); debuggability pass (the help of E0500 is now correct, and E0574 names the list and shows the repair); token efficiency pass (no type around the list, no new syntax).
