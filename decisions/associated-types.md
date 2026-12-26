[< All Decisions](../DECISIONS.md)

# Associated Types: Design Rationale

`trait Scoped` has `type Context`, so a Blink program could declare an associated type, but the spec had no rules for one. The compiler accepted wrong bindings, refused correct ones, and printed the type `S.Out`, which no program could write. This program passed `blink check`:

```blink fragment
trait Has { type Out  fn get(self) -> Self.Out }
impl Has for P {
    type Out = Self.Out                 // names itself: no error
    fn get(self) -> Int { self.n }
}
```

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals, debated the points that differed, and voted on four ballots. The first question was whether the language must do anything. The numbers below are those of the ballots, because the seats use them in their answers. Questions 8 to 10 are about a name that two supertraits give, and they have [a record of their own](associated-type-from-two-supertraits.md).

#### Phase A: Independent proposals

All six seats answered that the language must act and that the feature stays.

- **Systems:** "An associated type is a compile-time name. After mono it is a concrete type: no run-time cost, no table."
- **Web/Scripting:** "One name has one meaning, so two different `Out`s in one trait are an error where the program writes `Self.Out`."
- **PLT:** "`S.Out` is looked up in the bounds of `S`, as `s.get()` is."
- **DevOps:** "A program that `check` accepts and `build` refuses is the worst result for an editor and for CI."
- **AI/ML:** "a binding `type Out = Int` is a type alias that belongs to the impl, and `Self.Out` is its name."
- **Minimalism:** "Keep the feature, and keep it as small as `Scoped` needs."

Rejected:

- Remove the feature and use `trait Has[O]`. Minimalism: "one type could have two impls of `Scoped`, so `with` could not know which one to enter".
- Do nothing. Web/Scripting: "a silent first-wins and an order-dependent type".
- `P.Out` on a concrete type, a bound `S: Has[Out = Int]`, a default binding, and `type Out[T]`. Each has another form today, and each can become legal later.

#### Phase B: Debate highlights

- **`Self.Out` in an expression.** AI/ML, DevOps and Minimalism had it legal and moved. AI/ML: "sys's `variant.bl` breaks it: a module alias has no owner with variants, and `Self` has." DevOps: "Sys and PLT are right. `Mode.Out` is a variant today, and my own probe shows it." Minimalism: "To make both legal we need a rule about which one wins. To refuse it we need none".
- **`Self.Out` in the impl of a subtrait.** Minimalism had it as an error and moved: "devops and web show the program: a user copies the default body of `Loud` and edits it."
- **A bound on an associated type.** DevOps moved to yes: "An error needs a repair, so (c) belongs with (a)." Minimalism moved from "no" to "not now".
- **The limits.** PLT gave the two programs behind them. For a second step: "`Q.Out = Box[Q]` and `Box[T].Out = T.Out.Out`. Then `Box[Q].Out` is `Q.Out.Out`, which is `Box[Q].Out`." For a type declaration: "With `P.Out = B[P]`, `B[P]` contains itself, and neither declaration shows it."
- **The names of the errors.** Minimalism: "E0900 becomes `TraitContractMissingMember` and E0905 becomes `TraitContractExtraMember`. Each keeps one meaning".

#### Phase C: Final vote

**Q1. The rule set?** A, 6-0. `Self.Out` is a type in the trait and in the impl. The impl may write `Self.Out` or `Int`. Bindings read each other in any order. A cycle is one E0327, used or not. `S.Out` is legal in a generic function, and the answer does not depend on the impls. The forms `S: Has[Out = Int]`, `P.Out`, a default and `type Out[T]` stay out.

- **Systems:** "Each line resolves at compile time, with one lookup and no search over impls."
- **Web/Scripting:** "A user who writes `type Out = Int` expects `Self.Out` to be `Int` in the impl, in any order, and that is what the set says."
- **PLT:** "Each line keeps one property: a type in a program has one meaning, and the check does not read impls to find it."
- **DevOps:** "Each line gives one error for one fault, or refuses a form that can come later without a break."
- **AI/ML:** "Each line is one that a model gets right from its knowledge of aliases and of Rust or Swift."
- **Minimalism:** "Each line reuses a rule that exists (aliases, E0327) or leaves a form out."

**Q2. `Self.Out { w: 2 }` and `Self.Out.make()` in an expression?** An error at `Self.Out` (A), 6-0. The other option (B) made them legal. A variant `Out` of the target stays legal as `Self.Out`.

- **Systems:** "`Self.Out` in a value is the text of a variant today, and that program runs."
- **Web/Scripting:** "In a value position `Self.V` is a variant. If `Self.Out.make()` is legal too, then a variant named `Out`, added later, changes what an old call means."
- **PLT:** "With B, a new variant `Out` in the target changes what `Self.Out.make()` calls."
- **DevOps:** "`Mode.Out` is a variant today. With B, a new variant changes what a line calls with no message."
- **AI/ML:** "`Self.Out` in a value is already a variant when the target is an enum."
- **Minimalism:** "`Self.Out` is the variant today when the target is an enum."

**Q3. `Self.Out` in `impl Loud for P`, where `Has` declares `Out` and `trait Loud: Has`?** Legal (A), 6-0.

- **Systems:** "The impl must be able to write the signature that the trait writes."
- **Web/Scripting:** "`trait Loud: Has` says that each `Loud` type is a `Has` type, so `Self.get()` works in the impl."
- **PLT:** "A copy of the default body of `Loud` into the impl must compile."
- **DevOps:** "A copy of the default body from the trait must compile in the impl, by hand or by an editor action."
- **AI/ML:** "An override is written by copying the signature from the trait, and the copy must compile."
- **Minimalism:** "A copy of a default body must compile in the impl."

**Q4. The errors for a missing member, an extra member and a member written twice?** E0900 and E0905 with new names for a method and a type, and one new error `DuplicateMember` (B), 5-1. The other option (A) was three new errors for associated types. Systems, PLT, DevOps and AI/ML changed to B.

- **Systems:** "my objection was one code with two opposite repairs, and B does not have that. "Missing" and "extra" each keep one repair for both kinds of member."
- **Web/Scripting:** *(dissent)* "A learner reads the message, and "missing associated type `Out`" tells more than "missing member"."
- **PLT:** "My reason was that `..ExtraMethod` is a wrong name for a type. The new names remove that reason. A trait is a list of members, and "missing", "extra" and "twice" are the same three faults for a method and for a type."
- **DevOps:** "My objection to E0900 and E0905 was that the name and the page say "method". B repairs both, so the reason is gone. It also gives an error for `fn get` written twice, which has none at the impl today, and it needs one new code in place of three."
- **AI/ML:** "My objection to E0900 and E0905 was the word "Method" in the name, and B removes it."
- **Minimalism:** "A type and a method are both members, and "the impl leaves out a member" is one meaning with one kind of repair."

**Q5. A bound in the trait, `type Out: Display`?** Yes (A), 5-1. The other option (B) was "not now".

- **Systems:** "With B each generic function has one more type parameter, and the caller must write it, because the short call is E0301."
- **Web/Scripting:** "With A the trait author writes `Display` once, the impl author gets the error at the binding, and the caller writes nothing."
- **PLT:** "The impl proves the bound once, at the binding, so a generic body may use it: there is no `S: Has` without the proof."
- **DevOps:** "Without it, `"{s.get()}"` is an E0523 that the author of the function cannot repair."
- **AI/ML:** "The first generic body that a model writes prints or compares the value."
- **Minimalism:** *(dissent)* "No program in the repo needs the bound, and a trait parameter does the work today."

**Q6. The limits.** Each 6-0:

- **6a.** A written second step `S.Out.Out` is an error at the second `Out`. PLT: "Without it, two impls that are each correct can expand for ever."
- **6b.** `impl[T: Has] Has for Box[T] { type Out = List[T.Out] }` is legal. Web/Scripting: "A wrapper that passes on the type of the value inside it is the first generic impl that a user writes."
- **6c.** `impl[T: Has] Conv[T] for T { type O = T.Out }` is an error at `T.Out`. Systems: "The target does not get smaller, so nothing proves that the expansion ends."
- **6d.** `type B[S: Has] { x: S.Out }` is an error at `S.Out`. AI/ML: "The size of the type can depend on itself across two declarations that each look correct."
- **6e.** `mk(3)` for `fn mk[S: Has](x: S.Out)` is E0301, and `mk[P](3)` is legal. PLT: "Two types can have `Out = Int`, so there is no single `S` to find."
- **6f.** One new error covers 6a, 6c and 6d, with a help for each. Minimalism: "In all three the type is known and the place is wrong, so E0507 "unknown type" is false, and E0327 is false when there is no cycle." DevOps: "The message names the limit and its repair."

**Q7. An unknown name in a trait position?** A new error `UnknownTrait` (A), 5-1. The other option (B) was E0507. The writer added this question because an open report asked for the code.

- **Systems:** "The fault is in the trait position, and only a trait is a correct repair."
- **Web/Scripting:** "`Nope` stands where only a trait can stand, so the message must say "trait"."
- **PLT:** "The position needs a trait, and only a trait can repair it."
- **DevOps:** "The help must offer only traits, and a search on the code must find one fault."
- **AI/ML:** "The name of the error says which kind of name to look for."
- **Minimalism:** *(dissent)* "Traits and types share one namespace, and the repair is the same: correct the name or import it."

**Q11. The caret of a cycle in the bindings?** The rule that a type alias has (A), 6-0.

- **Systems:** "It is the rule that module aliases have, so one walk and one message serve both."
- **Web/Scripting:** "One rule for all E0327, and the caret is at the text that the user must change."
- **PLT:** "A binding is an alias inside an impl, so one rule for both is worth more than the exact place."
- **DevOps:** "One code must have one caret rule, so that tools and golden tests treat the two cases alike."
- **AI/ML:** "A binding is an alias, so the same mistake must look the same in both places."
- **Minimalism:** "The rule exists, and a binding is an alias. A second caret rule for the same code is a cost with no gain."

**Q12. `let y = s.get().get()`, whose type is a second step that nobody wrote?** Legal, 6-0.

- **Systems:** "The type is known at each step, and mono makes it concrete; the message must then print the type as `S.Out.Out`, which the user cannot write."
- **Web/Scripting:** "A value may have any type that inference gives it; to refuse `s.get().get()` would surprise a user who writes no type at all."
- **PLT:** "Each written call adds one step, so the type is finite; only a written `S.Out.Out` can enter a binding and expand."
- **DevOps:** "The body types each step from a bound that is written, and a refusal would need a special rule; a message that prints the two-step type must say "the `Out` of `S.Out`", because the user cannot write it."
- **AI/ML:** "The value has a type with no written name, and a refusal would break method calls that a bound permits."
- **Minimalism:** "To forbid it needs one more rule, and an inferred type is legal everywhere else."

**Q13. `S.Out` in a bound of the same signature, `fn conv[S: Has, T: From[S.Out]]`?** Legal, 6-0.

- **Systems:** "The compiler finds `Out` from the names of the traits in the bounds of `S`, so the order of the bounds has no effect and nothing has to be solved."
- **Web/Scripting:** "`S.Out` is legal in each other type position of the signature, and a bound is where a conversion function needs it."
- **PLT:** "At each call `S` is known first, so `S.Out` is one concrete type, and in the body it matches only itself."
- **DevOps:** "A bound is a part of the signature, and a refusal would be one more limit to explain."
- **AI/ML:** "A bound is a type position of the signature, and `T: From[S.Out]` is the plain way to ask for a conversion."
- **Minimalism:** "A bound is a type position of the signature, so "no" is the exception that needs a rule."

**Q14. `impl[T: Has] Display for Box[T] where T.Out: Display`?** First vote 3-3: legal (Web/Scripting, AI/ML, Minimalism), not now (Systems, PLT, DevOps). It went to a second round.

**Q15. `T.Out` in an impl header, `impl[T: Has] From[T.Out] for Box[T]`?** Not legal now, 6-0.

- **Systems:** "Not now: the overlap check (E0526) compares headers, and it cannot know if `From[T.Out] for Box[T]` and `From[Int] for Box[T]` are the same impl for some `T`."
- **Web/Scripting:** "Not now: `T.Out` can be any type, also `Box[T]`, so the compiler cannot tell from the header if this impl overlaps `From[Int] for Box[P]`"
- **PLT:** "Not now: this impl overlaps `impl From[Int] for Box[P]` or not, and only the binding in `impl Has for P` decides it; a change of one binding would then break an impl elsewhere."
- **DevOps:** "The overlap check (E0526) would depend on the bindings of other impls: `From[T.Out] for Box[T]` meets `From[Int] for Box[P]` only when `P` binds `Int`, so an edit of one binding could break an impl in another file."
- **AI/ML:** "The compiler must know if `impl From[T.Out] for Box[T]` overlaps `impl From[Int] for Box[P]` (E0526), and that then depends on another impl; it is the new error of 6f, and can become legal later."
- **Minimalism:** "The overlap check (E0526) cannot compare `From[T.Out]` with `From[Int]` when it does not know `T.Out`, and no program needs it now."

#### Phase D: Second round on Q14, and a new case

**Q14.** Legal, 6-0. The three seats against it had said that the proof can fail to end. All six seats then found that this occurs today with no associated type: with `impl[T] Show for Box[T] where Box[Box[T]]: Show`, `blink check` does not end. That is a bug, and it has its own ticket.

- **Systems:** "The danger comes from the `where` item, which is legal with any type on its left side, and not from the projection."
- **Web/Scripting:** "The user learns one rule: `T.Out` is a type, and a `where` item takes a type."
- **PLT:** "This is right, and it defeats my reason."
- **DevOps:** "Min is right, and my reason was wrong: a `where` item of an impl takes any type on its left today, so `T.Out` is no new left side."
- **AI/ML:** "To refuse `T.Out` does not remove the hang."
- **Minimalism:** "The rule for a `where` item stays as it is, and `T.Out` is legal as in each other type position of the impl."

**Q16. `fn f[S: Has + C[S.Out]]`, where `Has` declares `Out`?** Legal (B), 4-2. When only `C` declares `Out`, the type reads itself, and that is the error of 6f.

- **Systems:** "To find `S.Out`, the compiler reads only the names of the traits in the bounds of `S`, and `Has` declares `Out`."
- **Web/Scripting:** "The compiler finds `Out` from the names of the traits in the bound, and `Has` gives it without a look at the argument of `C`."
- **PLT:** "It is the same as `fn f[S: Has, T: C[S.Out]]`, which question 13 makes legal, with `S` in the place of `T`."
- **AI/ML:** "A function has no `where`, so an error here has no repair in the signature."
- **DevOps:** *(dissent)* "To know what `S.Out` is, the compiler reads the bounds of `S`, and this bound is one of them. The repair is short: a second type parameter with its own bound, or a trait that has the bound."
- **Minimalism:** *(dissent)* "To accept the harmless form (`Has` declares `Out`, `C` does not) we need a check that tells the two apart; to refuse both we need none."

#### Phase C, second ballot: places that the first one did not cover

**Q17. A type alias, `type O[S: Has] = S.Out`?** The error of 6d at `S.Out` (A), 6-0.

- **Systems:** "An alias in `type B[S: Has] { x: O[S] }` would hide the case that 6d refuses, and `O[O[S]]` would hide the second step of 6a."
- **Web/Scripting:** "The alias would make `O[P]` a way to write `P.Out`, and `O[O[S]]` a way to write the second step; both are refused."
- **PLT:** "An alias expands at its use, so `O[O[S]]` is the second step of 6a with another spelling, and `O[P]` is the `P.Out` that the panel refused."
- **DevOps:** "An alias is a type declaration, and a user expects one rule for `type B[S: Has]`, struct or alias."
- **AI/ML:** "An alias with a parameter is a `type` declaration, and 6d gives the rule: no `S.Out` in the right side of a generic `type`."
- **Minimalism:** "An alias would open a second step by another road (`O[O[S]]`), and it is a type declaration as in 6d, so one limit covers both."

**Q18. A trait with a bounded parameter, `trait Reads[S: Has] { fn read(self, s: S) -> S.Out }`?** Legal, 6-0.

- **Systems:** "The method signature is a function signature, and `S` is a type parameter with a bound that declares `Out`."
- **Web/Scripting:** "`S` is a plain type parameter with a bound, and the method signature reads as a generic function does."
- **PLT:** "In `impl Reads[P] for X`, `S` is `P` and `S.Out` is `Int`, so the impl writes `fn read(self, s: P) -> Int`."
- **DevOps:** "`S` is a type parameter in a method signature, the same case as a generic function."
- **AI/ML:** "It is a type position in the signature of a method, and `S` is known at each use."
- **Minimalism:** "`S` is a type parameter with a bound, and this is a type position in a signature."

**Q19. A supertrait clause: (a) `trait B[S: Has]: C[S.Out]`, (b) `trait B: Has + C[Self.Out]`, (c) `trait B: C[Self.Out] { type Out }`?** Each is legal, 6-0. For (a):

- **Systems:** "`impl B[P] for X` needs one more check, `X: C[P.Out]`, and that type is known at the impl."
- **Web/Scripting:** "`S` has its bound in the binder, so `S.Out` has a meaning before the reader comes to `C`."
- **PLT:** "`impl B[P] for X` needs `X: C[Int]`, one concrete obligation."
- **DevOps:** "It is a bound that reads another parameter, as in question 13."
- **AI/ML:** "`S` is known where the trait is used, so `S.Out` is one type."
- **Minimalism:** "`S` is not `Self`, so `S.Out` does not ask about `B` or its supertraits."

For (b), Web/Scripting: "Two answers for the two forms would be hard to explain." For (c), Minimalism: "The lookup finds `Out` in `B` itself and does not read `C[..]`."

**Q20. A cycle through two parameters, `fn f[S: D[T.Out], T: D[S.Out]]`?** One error, at the first reference in the source (B), 6-0.

- **Systems:** "The type `S.Out` belongs to the clause `D[T.Out]`, arguments included, and `T.Out` belongs to `D[S.Out]`, so each type contains the other."
- **Web/Scripting:** "`S.Out` comes from `D[T.Out]`, and `T.Out` comes from `D[S.Out]`, so each needs the other first."
- **PLT:** "The fact that `S` and `T` are known at the call is not enough."
- **DevOps:** "To know which `Out` `S.Out` is, the compiler needs the arguments of `D` in the bound of `S`; those need `T.Out`, and that needs `S.Out` again."
- **AI/ML:** "`S.Out` needs `T.Out`, and `T.Out` needs `S.Out`; known `S` and `T` do not help when `S` has an impl of `D[Int]` and one of `D[Str]`."
- **Minimalism:** "That both types are known at the call does not help, because the body is typed at the definition."

**Q21. The code for a proof that grows and does not end?** E0306 at the call, 4-2. PLT and AI/ML voted for E0325, the budget for copies.

- **Systems:** "The fault is that nothing proves the bound at this call, and the same `where` item with a proof that comes back to itself gives E0306 at the same place."
- **Web/Scripting:** "The user sees a call that needs `Box[Int]: Show`, and the compiler cannot show that it holds."
- **PLT:** *(dissent)* "E0325 says what occurred: the compiler stopped at a fixed limit."
- **DevOps:** "To the user, this and `where List[Box[T]]: Show` are one fault: a `where` item that no proof can satisfy, seen at the same call, with the same repair in the impl."
- **AI/ML:** *(dissent)* "E0306 says that the bound is false and leads a model to add an impl that does not help."
- **Minimalism:** "Nothing proves the bound, and that is what E0306 says; a proof that comes back to itself gives it already."

Systems and DevOps asked for a limit that is a fixed rule of the language. DevOps: "The limit must be a fixed number in the spec, so that each machine and each version gives the same answer." The ballot did not ask where the search stops, so the spec does not say it. That is a question of its own.

#### Phase C, third ballot: copies that grow through `S.Out`

**`f[S: Has]` with `type Out: Has` calls `f(s.get(), n - 1)`.** The function alone, a program with `type Out = P`, and an impl with `type Out = Box[Box[T]]` that nobody calls are accepted. A call that makes the types grow is E0325 at the recursive call. 6-0. On the first ballot (Q5) Systems and PLT had named E0324, and Minimalism had written that the compiler then does not stop. Each corrected it.

- **Systems:** "This changes my vote text. I wrote that E0324 must see growth through a projection. That was wrong: P2 is finite and correct, and E0324 on the declaration would reject it."
- **Web/Scripting:** "The types grow because of one impl, and the declaration check does not read impls through a bound."
- **PLT:** "E0324 reads declarations only, and it is a proof that each use of the cycle grows. The declaration of `f` holds no such proof."
- **DevOps:** "If the check read the impls, an `impl` in one package would put an error on `f` in another package."
- **AI/ML:** "With E0324 on `f`, a model gets an error in a library that has no fault, and it has no repair."
- **Minimalism:** "The impl decides if it grows, exactly as for a method call through a bound, and 3.4 already gives that growth to E0325."

**The recursive call has the type argument `Box[S.Out]`.** The function is accepted, and E0325 stops a program that grows (B), 6-0. The other option (A) was E0324 at the declaration. Systems, Web/Scripting, AI/ML and Minimalism had proposed A, and changed after the example of PLT, in which `Out` is smaller than `S`.

- **Systems:** "`Box[S]` is always larger than `S`, so a cycle with it has no end for any type, and E0324 needs no impl to know that. `Box[S.Out]` is not always larger than `S`, because `Out` can be a part of `S`."
- **Web/Scripting:** "an error that says \"the copies have no end\" would be false for a program that works."
- **PLT:** "A real growth does not escape: E0325 stops it in `check`, at the same call."
- **DevOps:** "The E0325 notes must name the root call and the binding `type Out = ...` that was used, so that this user can see which side to change."
- **AI/ML:** "A model that gets E0324 on `w` would have to change a correct function."
- **Minimalism:** "The text must say that the `S` in `S.Out` does not count, and that `(S, S.Out)` still grows, because `S` itself is in the constructor there."

#### Phase C, fourth ballot: the same function in two parts

A reader of the draft found that the text gave two answers for one function. `w(Box { v: s.get() }, n - 1)` was accepted, and the same work in two functions was E0324:

```blink fragment
fn w[S: Has](s: S, n: Int) -> Int { if n == 0 { 0 } else { put(s.get(), n - 1) } }
fn put[U: Has](u: U, n: Int) -> Int { w(Box { v: u }, n) }
```

**A use whose type argument holds `S.Out` makes no edge for that parameter, so both forms are accepted, and E0325 stops a program that grows** (B, from PLT), 6-0. The other option (A) was E0324 at `w(Box { v: u }, n)`.

- **Systems:** "To move a line into a helper function must not change a program from legal to an error."
- **Web/Scripting:** "We accepted `w` alone because only the impls can say if `S.Out` is larger or smaller than `S`; that reason is the same when the step goes through a second function."
- **PLT:** "E0324 is an error on the declaration alone, so the declaration alone must show the growth."
- **DevOps:** "With B the cycle goes through two functions, so E0325 at one call does not show how the type grows. Its notes must name each call of the cycle"
- **AI/ML:** "the text must give the reason in one sentence: the type behind `S.Out` is not known until `S` has a type, as for a method call through a bound."
- **Minimalism:** "The rule is short: the `S` inside `S.Out` is not a use of `S`."

Minimalism proposed to accept also a cycle that one edge cuts with a fixed type, such as `b(1, n - 1)`, and wrote that "it must be its own question". Systems, DevOps and AI/ML wrote that it is not part of this vote. The fifth ballot asked it.

#### Phase C, fifth ballot: declarations or type parameters

One more type parameter brought the two answers back. By declaration, `half2` and `rest2` are a cycle because of `T`, and `rest2` grows. The same work in one function was accepted:

```blink fragment
fn half2[S: Has, T](s: S, t: T, n: Int) -> Int { if n == 0 { 7 } else { rest2(s.get(), t, n - 1) } }
fn rest2[U: Has, T](u: U, t: T, n: Int) -> Int { half2(Box { v: u }, t, n) }
```

The panel had ten programs, with the answer of each rule. For five programs with no associated type (rows 3 to 7 of the ballot) the two rules differ: E0324 by declaration (measured on the compiler of that day), and accepted by type parameter. All five need a finite number of copies. No program was found that goes the other way.

**E0324 follows type parameters: a cycle is a path from a type parameter back to itself, and one edge of it grows** (P, from Minimalism), 6-0. The other option (D) was the rule until now: a path from a declaration back to itself.

- **Systems:** "E0324 must mean "the copies have no end". In rows 3 to 7 they do end, so D refuses correct programs."
- **Web/Scripting:** "With D the extra parameter `t`, which nothing changes, turns an accepted program into an error, and a move of code into a helper does the same."
- **PLT:** "Each cycle of parameters is also a cycle of their declarations, with the same growing use in it. So D refuses each program that P refuses."
- **DevOps:** "The error can name what grows (`T` becomes `List[T]`), which is easier to repair than a list of declarations."
- **AI/ML:** "P is one sentence with no exception for `S.Out`: follow each type parameter, and a type argument that does not hold it does not carry it on."
- **Minimalism:** "`S.Out`, `Int` and `Bool` then all send nothing, for the same reason."

The concerns: the error must name the path of the parameters (Systems, Web/Scripting, PLT), a method must count the type parameters of its impl as its own (PLT, Minimalism), and a program that grows must not lose its E0324 when the check changes (DevOps).

**E0325 has a note for each other call of the cycle** (6-0). DevOps asked for it in the fourth ballot.

- **Systems:** "The repair can be at either call, and a person who reads the terminal does not look in `--json`."
- **DevOps:** "When the cycle is too long for the limit of about 20 lines, show the first calls and say how many are left out."
- **Minimalism:** "E0324 lists the whole chain already, so the two errors then work in the same way."

### Final Spec

§3.6 *Associated Types*, with §3.6 *Trait Bounds* and §3.4 *Limit on Generic Instances*:

```blink fragment
trait Has {
    type Out                                             // `type Out: Display` puts a bound on it
    fn get(self) -> Self.Out
}

impl Has for P {
    type Out = Int                                       // one binding for each name; a cycle is E0327
    fn get(self) -> Self.Out { self.n }                  // or `-> Int`
}

fn take[S: Has](s: S) -> S.Out { s.get() }               // the `Out` of a trait in the bounds of `S`
fn conv[S: Has, T: From[S.Out]](s: S) -> T { T.from(s.get()) }

fn deep[S: Has](s: S) -> S.Out.Out { s.get().get() }     // error[AssociatedTypeNotAllowed] at the second `Out`
type B[S: Has] { x: S.Out }                              // error[AssociatedTypeNotAllowed] at `S.Out`
impl Hass for P { }                                      // error[UnknownTrait] at `Hass`
```

- `Self.Out` is a type name only. In an expression in an impl it is a variant or a constant of the target type, or E0547. In a default body it is E0570. The vote on Q2 asked for an error and named no code; E0547 and E0570 are the codes that these forms have today.
- A missing member is E0900 `TraitContractMissingMember`, an extra one is E0905 `TraitContractExtraMember`, and one written twice is `DuplicateMember`. Each covers a method and a type.
- No value fixes `S` through `S.Out`.
- Four rules are the writer's reading of a vote. Q4 showed an impl, and the spec applies `DuplicateMember` to a name that a trait writes twice also. Q5 named E0523, E0306 and E1400 by trait; a binding is not a key, so a failed `Hash` is E0306, as at an argument of a trait parameter. Q7 showed an impl header and a bound, and the spec applies `UnknownTrait` to a supertrait clause and a `where` item also. No ballot named the error for an unknown name at the head of a qualified call, `(Nope for P).m()`; the spec keeps E0507 there.
- A proof of a bound that does not end is E0306 at the call.
- E0324 follows type parameters. This replaces the cycle of declarations in [The limit on generic instances](instance-limit.md). A type argument that holds no type parameter itself, such as `Int` or `S.Out`, makes no edge. Growth through `S.Out` is E0325, and its notes name each call of the cycle.
- Three points are the writer's choice, on the exact form of a message: growing cycles that share a declaration give one error together, as in the compiler of that day; the `--json` edge of E0324 has a field `to`; and the text says that `param` in E0325 is the parameter of the called declaration.
- The panel voted for the new errors, and the writer chose the spelling `AssociatedTypeNotAllowed`. The name was not voted.

AI-first review (the score of the moderator, not a vote): learnability pass (a binding is an alias that belongs to the impl); consistency pass (E0327, E0306 and E0900 keep their meaning); generability pass (the copied signature of the trait compiles, and `S.Out` is the form that a model writes from Rust or Swift); debuggability pass (each limit has a help with the form to write); token efficiency pass (a caller writes no type argument for `Out`). 5/5.
