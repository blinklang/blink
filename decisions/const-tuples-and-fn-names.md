[< All Decisions](../DECISIONS.md)

# Tuples, Projection and Fn Names as Const Expressions — Design Rationale

The question: is a tuple of consts, or the name of a fn, a const expression (§2.21)? The const table listed neither, the compiler accepted both, §2.13 said "no fn value is a const expression", and §4 used a fn name as a field default.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds.

#### Phase A — Independent proposals

All six said the spec must answer (Q0 yes), that a tuple of const elements is const, that the name of a declared fn is const with its effect row kept in its type, and that a fn literal stays `NonConstExpr`.

- **Systems:** "At the machine level a tuple is a struct with positional fields: it is a value type, it is not a shared cell, and the compiler can write it as a C aggregate initializer `{1, 2}`." On comparison: "The table says \"Comparison\", and the spec already treats `==` on a struct as an operator on a user type, so it is not const. Tuple `==` uses the same Eq dispatch (`blink_9eq_Tuple2_...`)." On fn names: "A named top-level function is a link-time address, and C accepts `&f` in a static initializer. The value is fully known at compile time, needs no folding, and reading it runs nothing."
- **Web/Scripting:** "A user who reads §4 copies the example. A user who reads §2.13 is told it is wrong. That contradiction will get Stack Overflow questions whichever way we settle it." "A tuple is a struct without names. Struct literals with const fields are already const, so leaving tuples out reads as a mistake."
- **PLT:** "§2.21 calls its table a *closed set*, and the compiler accepts forms that are not in it. So today either the compiler is wrong or the table is incomplete. A closed set has to list everything it admits." "Projection (`.0`, `.field`) on a const value is const. It is total and calls nothing." "If `f` is a top-level fn, a type-scoped or associated fn, or a trait-qualified method, and the reference has type `fn(Ā) -> B ! R` (after the expected type solves any binders), then the bare name `f` is const and has that type. The row `R` stays in the type. Naming the fn performs nothing."
- **DevOps:** "This gap is already causing harm in the tools, not just in the spec text. The E0533 help says the const set is closed and lists its members ... It leaves out tuples and fn names. The compiler accepts both." "The name of a declared function is const in all five contexts. That covers a top-level `fn`, a type-scoped `T.f` and an imported `mod.f`."
- **AI/ML:** "An AI that learns from the spec learns whichever sentence it reads last. A contradiction like this costs more than any rule we could pick." "`[]` is allowed at any depth inside a default, and nowhere in a `const`."
- **Minimalism:** "close the gap by adding as few rows as possible. Tuples come in, because they are anonymous structs and structs are already const. Bare fn items come in, because they are link-time addresses with no evaluation step and the §4 example needs them. Fn literals and field projection stay out."

#### Phase B — Debate highlights

One round. All six ended `STABLE — ready to vote`.

- **Projection.** Min conceded: "My Phase A objection was that projection worked without being written down. PLT puts it in the table as an explicit row, which takes away that objection." "Under my Phase A rule, `3000` would have to appear twice, or the struct would have to be built from a separate `const PORT`." Sys moved too: "Removing projection would break code that runs today and save nothing at runtime."
- **Tuple comparison.** Sys and PLT crossed. Sys: "My argument was \"Eq dispatch, another evaluator path\". That was about runtime codegen, not about the folder." PLT conceded to scalar-only: "`==` on a struct is already not const, so tuple `==` should not be const either." Min: "\"the operands of a comparison are built-in scalars\" is one line with no recursion into elements."
- **Which fn names.** Min dropped the Phase A carve-out: "A name that is a fn value in an ordinary expression is a const leaf." "So I drop my Phase A \"YAGNI on `Type.method`\" carve-out. It is replaced by \"whatever is a fn value\", which is shorter." Sys: "Never: `x.method` (a bound method). It captures the receiver, so its env is not empty."
- **`[]` in defaults.** No disagreement. Min: "The reason `[]` is allowed in a default is that each fill builds a new value. That reason holds at any depth."

#### Phase C — Final vote

- **Q1: the uncontested package** — tuples, fn names, fn literals not const, the §4 example, projection as its own row, `[]` at any depth in a default, delete the §2.13 sentence (6-0)
  - **Systems:** yes — "Every item listed folds to a value known at compile time with no runtime work."
  - **Web/Scripting:** yes — "Every point here is what a JS, Python or Kotlin dev would guess without reading the spec."
  - **PLT:** yes — "Tuples and projection make the set closed under both building a product and reading it back. Fn names are closed values whose effect row stays in their type, so effect checking at a call is unchanged."
  - **DevOps:** yes — "Every point matches what the compiler accepts today, except fn literals and `[]` in a `const`, which already error."
  - **AI/ML:** yes — "Removing the §2.13 sentence ends the contradiction, which is the worst case for anything that learns from the spec."
  - **Minimalism:** yes — "each item either removes an irregularity or makes explicit a row the compiler already folds."
- **Q2: comparison on tuples** — A, scalar operands only (5-1, Systems dissent)
  - **Systems:** *(dissent)* B — "When both operands are const, the folder compares known scalars element by element: no Eq dispatch and no emitted code. My earlier objection was about runtime codegen, not about folding."
  - **Web/Scripting:** A — "The scalar-only rule fits in one table line, and it matches structs, where `==` is already not const. Nobody needs `(1, 2) == (1, 2)` in a const."
  - **PLT:** A — "A struct and a tuple are the same product type, and `==` on a struct is already not const. B would treat the two products differently, with no gain in what users can express."
  - **DevOps:** A — "One help line covers it: \"comparison is const on scalar operands only\"."
  - **AI/ML:** A — "\"Comparison operands are scalars\" is one test that a model can apply from the operand alone."
  - **Minimalism:** A — "Struct `==` is already E0533, and a tuple goes through the same Eq dispatch, so A keeps tuples the same as structs."
- **Q3: which fn names are const** — A, every name that is a fn value with no receiver (6-0)
  - **Systems:** A — "Option B would make \"fn value\" and \"const fn leaf\" two separate lists that can drift apart."
  - **Web/Scripting:** A — "A list (B) would get a new question for each excluded form: \"why can `P.mk` be a default but `Display.display` can't?\""
  - **PLT:** A — "If constness depends on which spelling of that value the user writes, users get an exception to learn, not a smaller set."
  - **DevOps:** A — "I said trait-qualified methods needed a separate rule. The facts show the spec already has that rule: §3.4 makes `Trait.m` a fn value and lets the expected type fix it." "if `let f = X` works, then `const F = X` works."
  - **AI/ML:** A — "B makes a fixed list that differs from the fn-value list, so `Display.display` works in a `let` but fails in a const."
  - **Minimalism:** A — "A ties const-ness to one existing definition, so §2.21 never needs editing for this again."

Concerns recorded with the votes:
- **Systems:** "Today tuple and struct consts and fn-name consts are still stored, or allocated, at startup, so the codegen chore must land." "If the expected type is weak, for example in an untyped `const`, the error must be the plain CannotInferType and not an ICE in the folder."
- **Web/Scripting:** "The E0533 message for a tuple `==` must say \"comparison is const only on scalars; compare the elements\"."
- **PLT:** "The spec needs one sentence saying that const means fixed at compile time, not effect-free." "That ruling must check that its C address is a link-time constant on every target" (for an `@ffi fn` name, if it becomes a fn value).
- **DevOps:** "The E0533 help and explain text may not be updated in the same change." "The corpus should test each kind of fn value in a `const` as well as in a `let`."
- **AI/ML:** "A spec cross-reference from §2.21 to §3.4 must make that link easy to see."
- **Minimalism:** "`DEFAULT_CONFIG.host.len()` must stay E0533, and that needs its own test."

Phase D did not run: no question was closer than 5-1.

### Final Spec

```blink
const PAIR = (1, MAX_RETRIES)                    // OK: tuple of consts
const FIRST = PAIR.0                             // OK: projection
const PORT = DEFAULT_CONFIG.port                 // OK: projection
const SAME = PAIR.0 == 1                         // OK: scalar comparison
const ON_ERROR = default_error_handler           // OK: fn name
const SHOW: fn(Int) -> Str = Display.display     // OK: trait-qualified method, type fixed
type Batch { slot: (Int, List[Int]) = (0, []) }  // OK: `[]` at any depth in a default

const BAD = PAIR == (1, 5)                       // error[NonConstExpr]: tuple comparison
const SQ = fn(x: Int) -> Int { x * x }           // error[NonConstExpr]: fn literal
const ID = identity                              // error[CannotInferType]
const SLOT = (0, [])                             // error[NonConstExpr]
```

- A tuple literal is const when every element is const.
- A field or tuple-element read on a const value is const; a method call on it is not.
- Comparison is const only on scalar operands.
- A name is const exactly when §3.4 makes it a function value with no receiver. Its effect row stays in its type; const means fixed at compile time, not effect-free.
- `[]` is allowed at any depth in a keyword or field default, never in a `const`.
- A fn-typed keyword parameter can default to a fn name; the §2.13 sentence saying otherwise is gone.
