[< All Decisions](../DECISIONS.md)

# The Row of `a ?? b`: Design Rationale

The spec gave two rules for the type of `??`. One said that `a ?? b` means `match a { Some(n) => n  None => b }`. The other said that the type comes from the left operand. For a fn value whose effects differ, the two rules give different answers. This program declares no effect, passed `blink check`, and printed `say`:

```blink
fn say() -> Int ! IO.Print {
    io.println("say")
    2
}

fn go(o: Option[fn() -> Int]) {
    let l = [o ?? say]
    let m: List[fn() -> Int] = l
    for g in m { let _ = g() }
}

fn main() { go(None) }
```

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and voted. The first question was whether the language must do anything.

#### Phase A: Independent proposals

All six seats answered that the language must act. All six proposed M. Each one named L as the second choice or as rejected:

- **M:** the row of `a ?? b` is the row that the `match` gives.
- **L:** the left operand fixes the row, so `o ?? say` is E0574 at `say`.

- **Systems:** "So the left-only rule is wrong in two directions: it accepts a false row and refuses a true one."
- **Web/Scripting:** "The spec tells the user that `a ?? b` is a `match`. So the two forms must give the same type."
- **PLT:** "Reading a fn out of an `Option` gives a value, and a fn value may gain effects in its type. So the union is safe for `fn`, and only a shared container needs the exact row."
- **DevOps:** "The signature is what a reviewer reads to know what a fn can do. Here it is false, and check says nothing."
- **AI/ML:** "A model that reads the second one learns that the row of `say` goes away."
- **Minimalism:** "Drop the second as a rule of its own. No new rule, no new error code."

One program differed. Minimalism had `Some([one]) ?? [say]` as accepted, and the other seats that named it had an error. That seat withdrew the line after a procedural question. No variation was left, so there was no debate round.

#### Phase C: Vote

- **Q0: Must the language act?** (6-0, yes)
  - **Systems:** "A fn that declares no effect prints. The spec gives two answers for `??`: "means `match`" and "the type comes from the left operand". One must yield."
  - **Web/Scripting:** "A fn that declares no effect prints, so its signature is false."
  - **PLT:** "The spec has two sentences that give two answers for the row, so a change in the compiler alone has no rule to follow."
  - **DevOps:** "A reviewer and a CI gate both trust the signature, so this is a wrong answer with no sign of it."
  - **AI/ML:** "§2.11 also gives two rules that disagree: `??` means the `match`, and the type comes from the left. A model can learn either one."
  - **Minimalism:** "The result is less text to learn, not more."
- **Q1: The row of `o ?? say`** (6-0, M)
  - **Systems:** "`??` is the same load and branch as the `match`, so it must have the same row."
  - **Web/Scripting:** "A default that does more than the given function is a usual program, and it is correct when the caller declares the effect. L refuses it for no fault."
  - **PLT:** "L is sound too, but it refuses `let g: Loud = o ?? say`, or needs an exception for it."
  - **DevOps:** "One meaning has one answer: a tool or a user can change the `match` to `??` and back, and no error appears or goes away."
  - **AI/ML:** "A default hook, `hook ?? say` in a fn that declares `IO.Print`, is a correct first try, and L refuses it."
  - **Minimalism:** "The spec says in three places that `??` is the `match`, and M makes that true for rows with no new rule."
  - All six gave the same concern: the error can be many lines after the `??`, so the note that names `say` is required.
- **Q2: A container that comes out of the left `Option`** (6-0, it keeps its exact row)
  - **Systems:** "`??` copies no list; it gives the same pointer. With two types for one list, a `push` through the wide one puts `say` in a list of pure fns."
  - **Web/Scripting:** "`Some([one]) ?? [say]` could be safe, but one rule for all left sides is easier to learn, and nobody needs that program."
  - **PLT:** ""Whatever the left side looks like" is the correct limit: in the `match` form, `Some([one])` gets its type before the arms do."
  - **DevOps:** "The spelling of the left side does not change the result, so moving `Some([one])` into a `let` changes no error."
  - **AI/ML:** "One test is enough: what comes out of the left `Option` exists already."
  - **Minimalism:** "An exception there would serve only `Some(literal) ?? x`, which never uses `x`."
- **Q3: A closure literal with an effect on the right** (6-0, accepted)
  - **Systems:** "The inner type of `a` is a source of parameter types, not a type that the user wrote for the result."
  - **Web/Scripting:** "If the two differ, a user who puts a small fn inline gets an error for a change of style."
  - **PLT:** "`o ?? say` with a named fn is OK under M, so the same fn written as a closure literal must be OK also."
  - **DevOps:** "No effect is hidden, because the call is E0500 at `g()`."
  - **AI/ML:** "With Error, a model could repair the program only by giving the closure a name, and that is a rule with no reason."
  - **Minimalism:** "To make a closure does not perform its effect, and `say` by name is accepted at the same place."

### Final Spec

In these programs `type Quiet = fn() -> Int`, `type Loud = fn() -> Int ! IO.Print`, `one` is `fn() -> Int` and `say` is a `Loud`.

```blink
fn go(o: Quiet?, oo: List[Quiet]?, ll: List[Loud]?) {
    let g = o ?? say                 // OK: `g` is a `Loud`
    let _ = g()                      // error[E0500] at the call
    let l = [o ?? say]               // OK: `List[Loud]`
    let _: List[Loud] = l            // OK
    let _: List[fn() -> Int] = l     // error[E0574] at `l`
    let _: fn() -> Int = o ?? say    // error[E0574] at `say`

    let _ = oo ?? [one]              // OK
    let _ = ll ?? [one]              // OK
    let _ = oo ?? [say]              // error[E0574] at `say`
    let _ = Some([one]) ?? [say]     // error[E0574] at `say`
}
```

- The type of `a ?? b` is the type of `match a { Some(n) => n  None => b }`, rows included. `Option[Int] ?? "x"` stays an error at `"x"`.
- A row inside a parameter runs the other way, and the clause row of a handler value follows the same rule. A chain has the union of all its operands. A jump on the right adds nothing.
- A container that comes out of `a` keeps its exact row. The help shows the `match` that makes a new list.
- The inner type of `a` gives a type to a closure parameter that has none. It does not limit the row.
- The note that names the source of the effect is required, for E0574 and E0500.
- Remark from three seats, not a voted point: `??` is not the same as a call of `fn or[T](o: Option[T], d: T) -> T`. In that call `o` is a container that exists, so it fixes the row.
- Spec: §4.15.1, §2.11, §3.4.
- AI-first review (the moderator's score, not a vote): learnability, consistency, generability, debuggability and token efficiency all pass.
