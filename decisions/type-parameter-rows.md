[< All Decisions](../DECISIONS.md)

# Rows of a Type Parameter: Design Rationale

A generic call can bind one type parameter `T` from two arguments. When both were fn values with different effect rows, no rule said what row `T` gets. The compiler took the row of the first argument, so `pick(p, eo)` had the type of a pure fn and a fn that declares no effect could run `eo`. The same call with `pick(eo, p)` was an error.

The names in the quotes: `p` is a pure `fn() -> Int`, `eo` does `IO.Print`, `el` does `IO.Log`, `take` takes a pure `fn() -> Int`, `ig` takes a `fn() -> Int ! IO.Print` and does not call it, `W` is `fn() -> Int ! IO.Print`, and `a` and `b` are names for `[p]` and `[eo]`. The callees:

```blink
fn pick[T](_a: T, b: T) -> T { b }
fn hold[T](_a: T, _b: T) { }
fn both[T](_f: fn(T) -> Int, _g: fn(T) -> Int) { }
fn mk[T](_x: T, f: fn() -> T) -> T { f() }
fn fold2[U](init: U, f: fn(U) -> U) -> U { f(f(init)) }
fn keep[T](x: T, f: fn(T) -> Int) -> T {
    let _ = f(x)
    x
}
```

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals, debated the points that differed, and voted. One question had a second round. The first question was whether the language must do anything.

#### Phase A: Independent proposals

All six seats answered that the language must act (Q0, 6-0), and all six preferred the union.

- **Systems:** "A fn that declares no effect prints. The row is wrong, so this is a hole and not a matter of taste." On lists: "The union is sound for the fn value itself. It is not sound inside a list that two names can share."
- **Web/Scripting:** "A signature that is false is the one thing that effects must never give. Also, `if c { p } else { eo }` already joins, and a user expects `pick(p, eo)` to be the same choice in a function."
- **PLT:** "A call compiles exactly when one row for `T` fits every argument and the expected type."
- **DevOps:** "A reviewer, a policy check and an agent read the row to know what a fn can do, so a row that is too small is worse than no row: each tool passes and the program still does the IO."
- **AI/ML:** "Exchanging two arguments must not turn a checked program into an unchecked one."
- **Minimalism:** "the language needs no new concept: the union is what `if`, `match` and a list literal do today, and what §4.15.2 rule 3 does for `_`."

Five seats gave as second choice an error at the call when the rows differ, with a written type as the repair. Against it: "it refuses `hold(p, eo)` and `Two { a: p, b: eo }`, which do no harm" (Minimalism), and "an annotation that adds no safety" (AI/ML).

Four seats found that `if` had the same hole for existing lists. DevOps: "`let mut h = if true { a } else { b }`, `h.push(eo)`, `take(a.get(1).unwrap())` prints `eo ran` from a fn with no row."

#### Phase B: Debate highlights

- **Two literals in the call.** Systems first wanted an exact match, and changed: "My reason for the exact match was a list with two names. A value written in the call has no other name, so nothing can see it under the narrower type".
- **The site for two containers.** Systems, Web/Scripting and PLT moved to the argument without the union. PLT: "The comparison with `pick(1, "a")` was weak: `Int` and `Str` have no union, and rows do." Minimalism moved the other way, to the later argument **(dissent)**: "An existing container fixes the row, and the other arguments must fit it."
- **Only callbacks bind `T`.** Minimalism gave up its proposal to refuse `both(take, ig)`: "My P1 refused both, and both are correct".
- **An annotation wider than the union.** PLT held that `let h: W = keep(p, take)` compiles, and five seats changed to that. Minimalism: "A type on a `let` says what the result must fit. It does not say what `T` is. If it did, removal of the name `g` would break a correct program. Only a written type argument names `T`."
- **A callback that gives back a `T`.** AI/ML raised it, and all agreed. PLT: "I agree with aiml; I missed this case. The result of a callback gives a `T`, so its row joins the union, and its parameter is checked against the union."
- **`if`, `match` and `[a, b]`.** AI/ML: "If they keep the hole, the model learns a false pattern from the first example it sees."

#### Phase C: Final vote

**Q1. What row does `T` get?** The union, in any order, with no error at the call, 6-0. The other options were an error at the call, and no change.

- **Systems:** "It is also the only row that is true of a result that can be either argument."
- **Web/Scripting:** "B refuses `hold(p, eo)`, where nothing is wrong, and asks a beginner for a type with a row before any effect ran."
- **PLT:** "Rows are ordered by \"fits\", so two rows have one least common row, and that is the type that both arguments fit."
- **DevOps:** "The order of two arguments then never decides if CI passes."
- **AI/ML:** "The error comes only where an effect would be hidden. B makes a model add annotations to calls that are correct."
- **Minimalism:** "The union is what `if`, `match` and `[p, eo]` do now, so the language gets no new idea."

**Q2. Where is the error for two existing containers that differ?** At the one without the union, in both orders, 5-1. The other option was the later argument.

- **Systems:** "An error at `b` asks the user to make a list pure that holds `eo`."
- **Web/Scripting:** "The repair is always the type of `a`, so the mark belongs on `a`."
- **PLT:** "The argument without the union is the one that does not fit, and that does not depend on its place."
- **DevOps:** "The site also stays when a refactor swaps the arguments."
- **AI/ML:** "The site decides what a model edits. At `a` the help is one safe edit, \"give `a` the type `List[W]`\"; at `b` the text invites it to remove the effect from `eo`."
- **Minimalism:** *(dissent)* "One site rule covers `pick(1, "a")` (argument 2 today, ran), `put(a, eo)` at `eo`, and `pick(a, b)`: the first fixes, the later one does not fit. A needs one rule for `put` and a second one for two containers."

**Q3. And when neither container has the union?** At the first one, 5-1. The other option was the later one.

- **Systems:** "both arguments lack the union, and the first one that lacks it gets the error. One scan from left to right gives the site, with no second rule."
- **Web/Scripting:** "It is the rule of Q2 with no exception".
- **PLT:** "Neither argument has the union, so both are wrong and the first one is the first that fails the check."
- **DevOps:** "Both lists need the wide type, so no site is better than the other."
- **AI/ML:** "I change my Phase B answer. \"The first argument that does not have the union\" is one sentence for Q2 and Q3, and my B needed a second one."
- **Minimalism:** *(dissent)* "This is the case where A of Q2 has no answer of its own and must add a tie rule."

**Q4. Does the result row of a closure literal count when no parameter waits for `T`?** Yes, 6-0. The other option checked each closure literal against the row of the other arguments.

- **Systems:** "The type of `fn() { eo }` is known before `T` is, so the compiler reads the body one time, as for a named fn."
- **Web/Scripting:** "In B, to move a closure into a named fn changes whether the program compiles."
- **PLT:** "B would make a call legal or not by how the fn is written."
- **DevOps:** "a user who puts a fn inline must not get a new error."
- **AI/ML:** "No parameter waits for `T`, so nothing stops the compiler from reading the body first."
- **Minimalism:** "A closure with no parameter to fill has a type of its own, as a named fn has."

**Q5. What fills an untyped closure parameter when the call has an expected type?** The expected type, 4-2 in this round. The other option was the other arguments. See Phase D.

- **Systems:** "An untyped parameter must get its type before the body is read, and the annotation is the nearest type that the user wrote."
- **Web/Scripting:** "An accumulator with a type on the `let` is the usual form of a fold."
- **PLT:** *(dissent)* "An expected type is a limit on the result, as in `let h: W = keep(p, take)`. `keep(p, fn(k) { k() })` compiles without an annotation, and its pure result fits `W`, so the annotation must not make it an error."
- **DevOps:** "Under B that annotation does not help, and the user must find the type argument or the parameter type."
- **AI/ML:** "An annotation on the `let` is the first repair that a model tries".
- **Minimalism:** *(dissent)* "With B the other arguments fill the slot with or without a `let` type: one rule."

**Q6. The points on which all six debate texts agree, as one set.** Yes, 6-0. The set is the callback, literal, expected type and `if` cases of the examples below.

- **Systems:** "An existing container keeps its exact row, so no list gets two types, and `if`, `match` and `[a, b]` close the same hole as the call."
- **Web/Scripting:** "`if`, `match` and a list literal must have the limit of the call, or the shared-list hole stays open one line away."
- **PLT:** "All lines follow from one principle: the call compiles when one row for `T` fits each argument and the expected type, and an existing container must match exactly."
- **DevOps:** "Each line is sound, and each error has a repair at its site."
- **AI/ML:** "Each line follows from the union of the values, the common row in a parameter, and the exact match for a container that exists."
- **Minimalism:** "Each line follows from \"one row for `T` must fit every argument and the expected type\", plus the exact match that §4.15.1 has."

#### Phase D: Round 2 on Q5

The debate added a third option, from PLT: "The expected type fills the parameter only when the closure gives back a `T`". The vote was 6-0 for the expected type. The third option was the second choice of five seats.

- **Systems:** "A is the rule that the spec has for each expected type, and it needs no exception for closures."
- **Web/Scripting:** "a type on the `let` then works where a script author writes it."
- **PLT:** "C does not restore my principle, because `let h: W = fold2(p, fn(k) { k(); k })` still fails and compiles with no annotation, so its extra clause is not worth its cost."
- **DevOps:** "A follows the rule that the spec has now for the expected type of a call, and one type on `k` repairs the program that it refuses."
- **AI/ML:** "A follows from what the spec says now, so a model has nothing new to learn".
- **Minimalism:** "A reuses the rule that the expected type reaches the type variables before the arguments are checked, and its false error has a short repair." In the debate: "I voted B because I counted it as one rule and A as two. The spec text shows the opposite".

#### Concerns that the seats gave

- **The error can be far from the call.** All six seats said that a note must name the argument that brought the effect; DevOps: "the note that names the argument must also be in the `--json` output."
- **The union can be wider than what runs.** Web/Scripting: "`first(p, eo)` gives a fn with IO.Print, though it returns `p`. The signature does not say which one comes back, so nothing better is possible."
- **Two sites for one call shape.** Minimalism: "`pick(a, b)` blames `a` but `put(a, eo)` does not, and the text must say why." One container fixes `T`; two that differ do not.
- **One repair of two.** Systems: "a user who repairs only the first list gets a second error at the other one." The help names the type for both.
- **An annotation can refuse a correct call.** AI/ML: "an annotation that is true of the result makes `keep(p, fn(k) { k() })` an error, so the help must print `fn(k: fn() -> Int)`."
- **A parameter has no `let`.** DevOps: "a list that comes as a parameter has no `let` to annotate, so the help there must show how to build a new list with the wide type."

### AI-First Review

- **Learnability:** pass. One sentence covers the cases: a call compiles when one row for `T` fits every argument and the expected type.
- **Consistency:** pass. `if`, `match`, a list literal, `_` and a generic call all take the union.
- **Generability:** pass. The order of the arguments does not count, and no annotation is necessary for a correct call.
- **Debuggability:** pass. The note names the argument that brought the effect, and each help writes the type to add.
- **Token efficiency:** pass. No new syntax and no annotation at the call.

### Final Spec

```blink
let h = pick(p, eo)                  // OK: `fn() -> Int ! IO.Print`; `pick(eo, p)` gives the same type
take(h)                              // error[E0574] at `h`, note at `eo`
pick([p], [eo])                      // OK: literals
pick(a, b)                           // error[E0574] at `a`; `pick(b, a)` the same
both(take, ig)                       // OK: `T` is `fn() -> Int`
let h = mk(p, fn() { eo })           // OK: the closure adds IO.Print
fold2(p, fn(_a) { eo })              // error[E0574] at `eo`
fold2(p, fn(_a: W) { eo })           // OK
let h: W = fold2(p, fn(_a) { eo })   // OK: `_a` is `W`
let h: W = keep(p, take)             // OK: the result fits `W`
keep[W](p, take)                     // error[E0574] at `take`
let h: W = keep(p, fn(k) { k() })    // error[E0574] at the closure
```

- `T` gets the union of the rows of the arguments that give a value of type `T`. The result of a callback counts.
- A callback that takes a `T` must accept the union. When only callbacks fix `T`, the row holds the effects that all of them accept.
- An existing container keeps its exact row. The error is at the first one without the union.
- A written type argument is `T`. An expected type limits the result, and it fills an untyped closure parameter.
- `if`, `match` and a list literal with no expected type follow the same rules.
- The note that names the source of the effect is required, for E0574 and E0500.
- Not changed: a slot that later statements fill (§3.4) keeps the type of its first use. Not decided: the row of `a ?? b`, and whether a narrow slot row fits a wider one.
- Spec: §4.15.1.
