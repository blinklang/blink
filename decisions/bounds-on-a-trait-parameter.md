[< All Decisions](../DECISIONS.md)

# Bounds on a Trait Parameter: Design Rationale

A type parameter that is the key of a `Map` needs a `Hash` bound (§3.6). For a type parameter of a trait, no syntax could write that bound, so the fix that the compiler offered did not parse. And the bare form passed `blink check`, also for a key that has no `Hash`:

```blink fragment
trait Store[K] { fn all(self) -> Map[K, Int] { Map.new() } }      // passed
trait Store[K: Hash] { fn all(self) -> Map[K, Int] }              // parse error

type F { n: Int }
impl Store[Float] for F { }                                       // passed

fn main() {
    let mut m = F { n: 1 }.all()
    m.insert(0.0, 1)                                              // passed `blink check`, and did not build
}
```

In the quotes, `S[T: Tr]` and `Bag[T: Hash]` are types with a bound on the parameter, and `Tr` is a trait of the program. `size` is a generic fn over `S: Store[K]` that only takes the length of the map.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and voted. The first question was whether the language must do anything.

#### Phase A: Independent proposals

All six seats answered that the language must act, and all six preferred the same proposal: the binder of a trait takes a bound, with the rules that the binder of a type has.

- **Systems:** "Also, a default body that fills a `Map[K, Int]` cannot be written at all: it is E1400, and no program repairs it (ran, `dflt.bl`)." "The error is at the header or the signature, and not deep in a copy of a default body made for `Float`."
- **Web/Scripting:** "Bounds go in brackets on a `fn`, a `type`, an `impl`, an alias and a trait method. The trait is the one place where they do not, and nobody expects that."
- **PLT:** "A signature must be a well-formed type for each argument that the binder accepts. `Map[K, Int]` is well formed only for a hashable `K`. So the trait must limit `K`, and each `Store[X]` must meet the limit."
- **DevOps:** "The error is at the declaration, one time, in the package that has the fault. The author gets it before any impl or caller exists."
- **AI/ML:** "A model writes what the help says, gets three parse errors with no help for the bound (ran, `m/bound_syntax.bl`), and has no next step."
- **Minimalism:** "The rules that exist then answer Q1 and Q2. There is no new error code, no new kind of clause and no exception."

Second choices: PLT, DevOps, AI/ML and Minimalism named E1400 at the trait with no new syntax and a help that shows `List[(K, Int)]`. Web/Scripting named the new syntax with a bound that the caller gets from `S: Store[K]`.

#### Phase B: Debate

Phase B did not run, because all six seats preferred the same proposal. The points that only some seats named, `Self` as a key and a `where` clause on a trait, went on the ballot as questions of their own.

#### Phase C: Final vote

**Q0. Must the language change anything?** Yes, 6-0.

- **Systems:** "The help of E1400 and E0306 writes `[K: Hash]` on a trait, and the parser refuses it."
- **Web/Scripting:** "A help that cannot be followed is the worst result for a new user"
- **PLT:** "A checked program must build. The help also names a bound that no syntax can write."
- **DevOps:** "And a signature that §3.6 refuses for a fn, a type and an impl passes for a trait."
- **AI/ML:** "The compiler prints `[K: Hash]` as the repair, and the parser refuses that text."
- **Minimalism:** "An error with a fix that cannot compile is a defect, so "do nothing" keeps a defect."

**Q1. The trait's own `K` as a key.** Legal with a bound on the binder of the trait, 6-0. The other option was E1400 at the trait with no new syntax.

- **Systems:** "`Refuse` makes the author return `List[(K, Int)]`, so each lookup is a scan, O(n), or the caller builds the map again."
- **Web/Scripting:** "With `Bound`, `Store[Float]` is an error in the header, where the mistake is."
- **PLT:** "It covers each bound, so `trait Foo[X: Tr] { fn g(self) -> S[X] }` gets a repair too."
- **DevOps:** "§3.6 already speaks of a bound that the binder of a trait writes, so this gives a syntax to a rule that exists."
- **AI/ML:** "A model writes `trait Store[K: Hash]` with no example, because the form is the same."
- **Minimalism:** "To let a trait binder take one removes an exception and adds no rule"

**Q2. A caller that holds `S: Store[K]`.** The caller writes `K: Hash` too, 6-0. The other option was that the bound comes with `S: Store[K]`.

- **Systems:** "With `Given`, a new bound in a library trait changes what the bodies of its callers may do, and no caller text shows it."
- **Web/Scripting:** "One rule for both is easier to learn than one that depends on the side of the colon."
- **PLT:** "Given is sound, because each impl is checked, but it is an implied bound: the same `K` would have `Hash` through `s: S` and not through `b: Bag[K]`."
- **DevOps:** "With **Write**, each signature is complete alone, and the fix is mechanical."
- **AI/ML:** "One rule covers an impl header, a caller and a supertrait clause, and a reader sees each bound in the signature that uses it."
- **Minimalism:** "Given makes a trait differ from a type, and the reader of `size` must open `Store` to learn what `K` can do."

**Q3. `Self` as a key: `trait Foo { fn g(self) -> Set[Self] }`.** E1400 at `Self`, with the fix `trait Foo: Hash`, 6-0. The other option was to let it pass.

- **Systems:** "`Open` moves the error to an impl or an instance, far from the signature that is wrong."
- **Web/Scripting:** "`Open` would keep a trait that passes and that a type with no `Hash` cannot fill."
- **PLT:** "`Self` in a trait is a type parameter with the bounds of the supertrait clause."
- **DevOps:** "`S[Self]` with a user bound is E0306 today, with the help `trait Foo: Tr`, so `Set[Self]` that passes is the odd one."
- **AI/ML:** "If `Self` passes, a model learns from it that a key in a trait needs no bound."
- **Minimalism:** "Open would be an exception for `Map` and `Set` only."

**Q4. A `where` clause on a trait.** Blink has none, 6-0. §3.6 named the clause in two places, and no program could write it.

- **Systems:** "A second form costs a parser path and a formatter rule, and it adds no program."
- **Web/Scripting:** "The binder and the supertrait clause say each fact that this topic needs."
- **PLT:** "The words in §3.6 describe a form that no program can write."
- **DevOps:** "A second spelling gives the formatter and the fix a choice to make, with no gain."
- **AI/ML:** "A second spelling makes the output of a model vary and gives the fix a choice."
- **Minimalism:** "A `where` clause would be a second form for each, and no program has it."

**Concerns.**

- **Systems:** "one method that needs `Hash` puts the bound on each user of the trait; the repair is a second trait."
- **Web/Scripting:** "`size` uses no key and still must write `K: Hash`, so the note of E0306 must name the trait and the place of its bound, or the error looks wrong."
- **PLT:** "the new syntax alone does not close this; the compiler must also check each written `Store[X]`, in an impl header, in a bound and in a supertrait clause."
- **DevOps:** "A condition on neither `Self` nor a parameter, such as `where List[K]: Tr`, then has no form on a trait"
- **AI/ML:** "Users of Rust will write `trait Foo where Self: Hash`, so the parse error should show `trait Foo: Hash` as the form to write."
- **Minimalism:** "No trait of a user in the tree has this shape, so the change must stay small."

A condition such as `where List[K]: Tr` on a trait is not needed yet. Blink has no form for it.

### Final Spec

§3.6 *Bounds on a Trait Declaration*, with references from *Hash Contract and Seeding*, *No implied bounds* and *The `Self` Type*:

```blink fragment
trait Bad[K] { fn all(self) -> Map[K, Int] }                      // error[MapKeyNotHashable] at `K`
trait Store[K: Hash] { fn all(self) -> Map[K, Int] }              // OK

impl Store[Float] for F { .. }                                    // error[TraitBoundNotSatisfied] at `Float`
fn size[K, S: Store[K]](s: S) -> Int { s.all().len() }            // error[TraitBoundNotSatisfied] at `K` in `Store[K]`
fn size_ok[K: Hash, S: Store[K]](s: S) -> Int { s.all().len() }   // OK

trait Group { fn all(self) -> Set[Self] }                         // error[MapKeyNotHashable] at `Self`
trait GroupOk: Hash { fn all(self) -> Set[Self] }                 // OK
```

- A type parameter of a trait takes any bound in its binder. Each signature and each default body of the trait has the bound.
- Each written `Store[X]` is checked: in an impl header, in a bound, in a supertrait clause and in the `where` clause of an impl.
- `S: Store[K]` does not give `K` the bound. The caller writes it.
- `Self` has the bounds that the supertraits give.
- A trait has no `where` clause. The error at `where` shows the form to write.
- `MapOps` and `SetOps` write their bounds: `MapOps[K: Hash, V]` and `SetOps[T: Hash]`.

AI-first review (the moderator scored the five criteria after the vote; it is not a vote): learnability pass (the form is the same on each binder); consistency pass (`Store[X]` and `S[X]` have one rule); generability pass (`trait Store[K: Hash]` is the form that a model writes first); debuggability pass (the fix that the compiler offers is now legal); token efficiency pass (the bound repeats at a generic caller, and one fix writes it).
