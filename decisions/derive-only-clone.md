[< All Decisions](../DECISIONS.md)

# Derive-Only Clone — Design Rationale

The question: what does a clone of a derived type do with the `clone` of a field type? Two earlier rulings did not agree. The `Option` and `Result` rows said the payload's own `clone` runs, so a written `impl Clone` on the payload runs. The row for a struct or enum said `x.clone()` gives the same value as `let y = x`, and the compiler's derived `clone` was one value copy that never called a field's `clone`. For `Range[Pt]`, `Option[Pt]` and `(Pt, Int)` the compiler either ran the written body or refused the code.

The panel used one program, where `Pt` has a written clone that adds 100:

```blink
@derive(Eq, Ord, Debug)
type Pt { x: Int }
impl Clone for Pt { fn clone(self) -> Self { Pt { x: self.x + 100 } } }

@derive(Clone, Debug)
type W { p: Pt, r: Range[Pt], o: Option[Pt] }
```

Panelist text below is verbatim. Local tracker IDs are replaced by bracketed descriptions.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds. Three options reached the ballot:

- **D**: `Clone` cannot be written by hand. A written `impl Clone` is a compile error. Every clone, derived or built in, gives the same value as `let y = x`.
- **F**: `impl Clone` stays legal. A derived clone, and the clone of `Range`, `Option`, `Result` and tuple, calls the `clone` of each part.
- **B**: `impl Clone` stays legal. Every composite clone is a bind copy. Only a direct call runs the written body.

#### Phase A — Independent proposals

Systems and Minimalism proposed D. Web/Scripting, PLT, DevOps and AI/ML proposed F, and Web/Scripting and AI/ML named D as their fallback.

- **Systems (D):** "in Blink, every bind, argument pass, return and `List.push` is a bitwise value copy, and none of them calls `clone`. A written `clone` that differs from a bind copy can't be relied on, because the program makes copies everywhere without it. In Rust terms every Blink type is `Copy`, and Rust expects `Clone` on a `Copy` type to equal `*self`; `#[derive(Clone)]` on a `Copy` type emits exactly that." Against F: "Under (b), `Pt.clone` would run inside `Range` and `Option` but never inside `List` or a plain `let`. That rule is arbitrary and users would hit it."
- **Minimalism (D):** "The root cause is the written `impl Clone`, not the derive" "If we remove the feature, all three go away." "Blink's `Clone` already has the semantics of `Copy`, so it should follow `Copy`'s rule as well."
- **Web/Scripting (F):** "One rule covers derived structs, enums, `Option`, `Result`, `Range` and tuples: \"to clone a container, clone each part.\"" Fallback: "`Clone` is derive-only (plus the built-in impls). A written `impl Clone for T` is an error with a fix hint".
- **PLT (F, with a law that a clone equals a bind):** "Clone becomes a structural fold, the same shape as derived Eq, Ord, Hash and Debug: each calls the field's trait method. Clone is the only derive whose body today ignores the field's instance." PLT listed sealing `Clone` and rejected it: "It is sound and small, but it removes the one real use of a written clone: an FFI handle wrapper whose clone must call a C `dup` or refcount increment."
- **DevOps (F):** "It keeps the codegen as it is, but the same `.clone()` gives different values depending on whether the call is direct, generic or nested. Tools cannot show or explain that".
- **AI/ML (F):** "\"The clone of a value is made from the clones of its parts\" is the rule an LLM will assume anyway." Fallback: "this has the fewest decision points of any option, and an AI never has to ask whose clone runs. But it removes a capability (a custom copy of a List field), and models will often write `impl Clone` from Rust habit. The diagnostic would have to be very clear."

#### Phase B — Debate highlights

One round. Systems' point about implicit copies decided it. DevOps, AI/ML and PLT moved from F to D. Web/Scripting kept F in Phase B. Minimalism withdrew B as its fallback.

- **PLT withdrew its FFI case:** "In Blink, `let h2 = h` copies that handle with no hook. A refcount clone is therefore wrong whatever we pick here, so I withdraw that use case." "Every Blink type acts like a Rust `Copy` type, and for those Rust assumes `clone() == *self`: the derive emits exactly that, and clippy flags a hand-written `Clone` on a `Copy` type. D is that rule, enforced."
- **PLT on the bound:** "Under D, Clone is a marker trait and its derive rule is structural: `D[Ts]: Clone` holds when each field type is Clone." PLT states this as a dependency on the open follow-up question below, not as a vote on it.
- **DevOps:** "So two copies of the same value differ again, this time on the bind-versus-clone axis, and a bind is the most common copy in a program. No hover and no diagnostic can mark each `let` as \"skips Pt.clone\". F makes the divergence reachable everywhere. D removes it everywhere." "The LSP can show one line on every `.clone()`: \"same value as `let y = x`\"."
- **AI/ML:** "F makes the written clone run in more places, but not in every place. The user, or a model, still has to know which copies call it". "From my seat, a compile error is the best kind of failure: it costs one retry with a clear hint. A wrong answer at runtime is the worst kind. F trades the first for the second."
- **Minimalism:** "Under F the same Cart still aliases in these cases" (a bind copy `let s2 = session`, and `all.clone()` on a `List`). "A written clone that only runs on some copy paths is a trap that F makes larger. It does not remove it." "AI/ML: \"models will often write `impl Clone` from Rust habit.\" That is true, so the D diagnostic must say what to do instead, with a machine-applicable fix when the body is a field-by-field copy (replace the impl with `@derive(Clone)`), and help that suggests a named method otherwise."
- **Systems on B:** a law-breaking `Pt` under B gives "an unspecified result", and "Under D the cost is zero: `clone()` is `sizeof(T)` bytes, always."
- **Web/Scripting (held F):** "To a JS or Python developer it isn't arbitrary. It is the model they already use". "`b = a` never copies. `a.copy()` is the one place copy code runs." Web/Scripting also rejected B: "Which body runs would depend on the optimizer, and nobody can debug that."
- **PLT on B:** "With a law, B is just D with the error removed. Without one, B is incoherent."

All six ended Phase B with "stable, ready to vote". No Phase D ran: no question was closer than 6-0.

#### Phase C — Final vote

- **Q1: what a clone of a derived type, `Range`, `Option`, `Result` and tuple does with a part's clone** — D (6-0)
  - **Systems:** D — "Under D, `x.clone()` always compiles to one `sizeof(T)` copy with no calls, no allocation and no mono work for each field. The \"not built yet\" path in the compiler goes away and no code takes its place. I accept PLT's correction: F is coherent, because it stops at shared cells."
  - **Web/Scripting:** D (moved from F) — "Systems and Minimalism beat my Cart case: under F, `let s2 = session`, an argument pass and `[session].clone()` all still share the cart list. A user who writes a copying clone still gets aliasing with no diagnostic; F only moves the trap to the most common copy, the bind." "A compile error at `impl Clone` that offers a named `fresh_copy()` is far better DX than a written method that runs on some copies and not on others."
  - **PLT:** D — "Under D each type has exactly one Clone instance, the identity on values. That makes instances compose by construction: `x.clone().f == x.f.clone()` and `dup(w).p == dup(w.p)` for every type."
  - **DevOps:** D — "D is the only option where one hover text is true for every `.clone()`: \"same value as `let y = x`\"". "D also needs no unchecked law and no lint, and it deletes the \"not built yet\" error path in place of building it out."
  - **AI/ML:** D — "D leaves one rule with zero decision points: `x.clone()` gives the same value as `let y = x`, and `Clone` cannot be written by hand. A model can learn that from one sentence of the spec."
  - **Minimalism:** D — "A written `impl Clone` is the only thing that makes clone differ from a bind copy. That one feature causes the contradiction in the Range and Option bullets, the \"not built yet\" error path, and F's recursive codegen."

Concerns recorded with the votes:

- **Systems:** "D makes `Clone` a pure marker, so it proves something only if [the follow-up question] requires every field type to be `Clone`. If that ticket goes the other way, `T: Clone` holds for every type and [the open hole in bound checking] stays open."
- **Web/Scripting:** "Unless the error gives a machine-applicable fix (\"replace with `@derive(Clone)`\" when the body copies field by field) and names the method alternative, D becomes a frequent Stack Overflow question. D also depends on [the follow-up question] being yes, or `T: Clone` proves nothing."
- **PLT:** "D is sound only if [the follow-up question] requires each field type to be Clone; otherwise every type is Clone, `T: Clone` proves nothing, and [the open hole in bound checking] stays open."
- **DevOps:** "If D wins, the new error must not fire on code that has no other way to say Clone. That means a generic `impl[T] Clone for Bx[T]` and a type from another module that the user cannot annotate. The help text must name the right fix for each of these cases, or users will hit an error with no exit."
- **AI/ML:** "models trained on Rust will write `impl Clone` often. If the new error does not give a machine-applicable fix (replace a field-by-field impl with `@derive(Clone)`) and a clear hint for the rest (write a named method such as `fn dup(self) -> T`), D trades one confusion for a retry loop. The diagnostic and its `blink llms` entry must ship with the change."
- **Minimalism:** "Users and models will write `impl Clone` from Rust habit, and the new error must also guide the rare user who wants a fresh-cell copy to a named method."

### Final Spec

```blink
@derive(Clone, Eq, Ord, Debug)
type Pt { x: Int }

@derive(Clone, Debug)
type W { p: Pt, r: Range[Pt], o: Option[Pt] }

fn main() ! IO {
    let p = Pt { x: 1 }
    let w = W { p: p, r: Pt { x: 1 }..Pt { x: 5 }, o: Some(p) }
    io.println(w.clone().p.x.debug())    // 1, as `let c = w` gives
    io.println(w.r.clone().debug())      // Pt { x: 1 }..Pt { x: 5 }
    io.println(Some(p).clone().debug())  // Some(Pt { x: 1 })
    io.println((p, 2).clone().debug())   // (Pt { x: 1 }, 2)
}
```

```blink
type Pt { x: Int }

impl Clone for Pt {                           // error[WrittenCloneImpl] (E1403)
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

Locked points:

- `Clone` cannot be written. A written `impl Clone for T`, also a generic `impl[T] Clone for Bx[T]`, is `WrittenCloneImpl` (E1403), reported at the `impl` header.
- A type has `Clone` from `@derive(Clone)`, or as a built-in type.
- Every clone, derived or built in (`Range`, `Option`, `Result`, tuple, `List`, `Map`, `Set`, value types), gives the same value as `let y = x`. A shared cell stays shared. A clone runs no user code and is one value copy.
- The `Option` and `Result` rule that a written `impl Clone` on the payload runs is gone. The same holds for the `Range` rule that each bound is copied by the `clone` of `T`.
- Help, case 1: the type is in the same package and the body copies each field (`T { f: self.f, ... }` or `self.f.clone()` for each field) or is `self`. The fix is machine-applicable: remove the impl and add `Clone` to the `@derive` of the type, or add `@derive(Clone)`.
- Help, case 2: the body does other work. The help says to write a named method such as `fn dup(self) -> Pt`, and notes that every `let`, argument pass and return copies a value without a call to `clone`.
- Help, case 3: a generic `impl[T] Clone for Bx[T]` has the fix `@derive(Clone)` on `type Bx[T]`; bound inference gives `T: Clone`.
- Help, case 4: a type from another package or module has `Clone` only when its owner derives it. The help says so, and offers a wrapper type in the program or a request to the owner.
- *Derive Laws* gets the Clone law. It holds by construction, because no program can write `Clone`.
- A copy that does more work is a named method. Generic code cannot reach it through a `T: Clone` bound.

### Concerns

- `Clone` is a marker under this rule. A `T: Clone` bound proves something only when each field type of a derived type must itself be `Clone`. That question is open. This text does not settle it either way, and the *Generic Type Bound Inference* text states nothing about it.
- Models and users with Rust habit will write `impl Clone` often. The diagnostic must give the machine-applicable fix when the body copies each field, and the help for the rest. The `blink llms` entry must ship with the compiler change.
- A user who wants a fresh `List` cell on copy has a named method and no way into a `T: Clone` bound. A `DeepClone` trait stays post-v1 (§3.6.1 *Clone Semantics*).
- About a dozen test files write `impl Clone` and test behavior that this text removes. They are rewritten. The change is a breaking change before 1.0 and gets a CHANGELOG line.
