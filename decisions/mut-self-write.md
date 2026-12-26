[< All Decisions](../DECISIONS.md)

# A Write Through `mut self`: Design Rationale

The spec had two rules that disagree. `self` was "always passed by value", so a method could not change its caller's value. But `h.update(x)` on a hasher must change `h` and not a copy of `h`. No body written in Blink could do both. A user type lost its write with no diagnostic:

```blink
type Page { b: Bytes }

trait Append {
    fn add(mut self, x: Int)
}

impl Append for Page {
    fn add(mut self, x: Int) { self.b.push(x) }
}

fn main() {
    let mut s = Page { b: Bytes.new() }
    s.add(2)
    io.println("{s.b.len()}")       // printed 0
}
```

**This ruling changes two earlier ones.**

- [Mock Controller Expressibility](mock-controller-expressibility.md): "`self` is always passed by value" and "`self.f = x` never persists to the caller" (5-0) end for a `mut self` method. They stay true for plain `self`. A mock controller still keeps its state in captured bindings, because the handler and the test hold two values. The ruling against inherent `impl` blocks stays.
- [Parameter Mutation](parameter-mutation.md): E0612 no longer covers `self` in a `mut self` method, and `mut` on `self` now says more than `mut` on another parameter. The rest of that ruling stays.

Two rulings stay as they were, and this one makes them possible: a hasher is a value ([SHA-256 in std](sha256-std.md)), and `Bytes` is a value ([Bytes Value Semantics](bytes-value-semantics.md)).

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals, debated the points that differed, and voted. The first question was whether the spec needs a change at all. Quotes are verbatim from each panelist. "…" marks a cut.

#### Phase A: Independent proposals

All six seats answered that the spec must change. Five seats proposed that the call changes the caller's place:

- **Systems:** "`s.add(2)` means: run the body with `self` = the value in `s`; when the method returns, `s` holds the last value of `self`."
- **Web/Scripting:** "`x.m()` with `mut self` changes the place `x`. Nothing else that held a copy of `x` changes."
- **PLT:** "There is no reference that a program can store or pass on."
- **DevOps:** "a call `place.m(..)` of a `mut self` method writes the final `self` back to the place"
- **AI/ML:** "a write to `self` is a write to the receiver's place, at once. It stays after an early `return`, a `?` or a panic. This is not copy-in, copy-out."

One seat proposed that `self` stays a value and the lost write is an error:

- **Minimalism:** "Keep "`self` is always passed by value"." The hasher then returns a new hasher, `h = h.update(x)`. On the other proposal: "It is a second way to pass a value. It needs answers for `f(h, h)`, a closure that captured the place, a generic `T`, a receiver that is a call result, and it makes E0612 on `self.n = 1` wrong."

Rejected:

- Do nothing. AI/ML: "silent loss, the worst result for a model."
- The rule for std types only. DevOps: "A user who writes a hasher or a buffer copies the std code and gets a lost write."
- The hasher as a shared cell. Web/Scripting: "`let h2 = h` would change with `h`. That breaks the printed `copy_demo` and the use of a hash prefix."
- The same rule for each `mut` parameter. PLT: "`f(a, a)` then has two results for one place and needs an exclusivity rule."

#### Phase B: Debate highlights

- **At once, or at the return.** Four seats had the write at the return, and all four moved. This program decided it. It prints 3 with the write at once. With the write at the return it prints 2, and the 9 is lost with no message:

```blink
type Page { b: Bytes }

trait Each {
    fn each(mut self, f: fn())
}

impl Each for Page {
    fn each(mut self, f: fn()) {
        self.b.push(1)
        f()
        self.b.push(2)
    }
}

fn main() {
    let mut s = Page { b: Bytes.new() }
    s.each(fn() { s.b.push(9) })
    io.println("{s.b.len()}")
}
```

  DevOps: "My rule loses the write of a closure with no message, and that is the fault that we repair. It also cuts one method in two at a panic (first program)." Systems: "aiml changed my mind on point 1: `self` is the place, so I drop copy in, copy out." PLT: ""At the return" drops a write in silence, the fault we are here to end." Web/Scripting: "Under "at once" a closure sees the current value and each write stays, as a captured `let mut` does now (§2.8). No law is needed."
- **`self` as a value.** Minimalism moved: "with "at once" there is no second value. My objections to write-back (overlap, lost closure writes) were objections to the second value." It kept one point: "What I still hold against W: `mut` on `self` means more than `mut` on another parameter."
- **That one point.** Systems: "`s.add(1)` shows the place and needs `let mut s`; `add(b)` does neither." Web/Scripting: "Under E, `Counter.inc()` cannot be written as a method that changes `c`. That is the first method a beginner writes."
- **A receiver with no place.** Systems and Web/Scripting had an error and moved to a warning. Systems: "a method that also writes a log line is a good call on a temporary." AI/ML moved from a warning to an error.
- **A closure in the method that writes `self`.** Systems: "It can outlive the call, and then the pointer is to a dead frame." All seats had E0612.
- **`Append.add(s, 1)`.** Systems found that this form compiled with `let s`: "It is the same call, so it must write `s`, and `let s` must be E0610."

#### Phase C: Final vote

- **Q1: what a write through `mut self` does** (6-0 for A: the caller's place changes, at once)
  - **Systems:** "`Bytes.push` already works in this way, so user types, `Bytes` and hashers get one rule."
  - **Web/Scripting:** "A JS or Python developer expects `s.add(2)` to change `s`, and `let mut s` already says so."
  - **PLT:** "I change my earlier support for "`self.f = x` never persists": its reason, that the result depends on how a field is stored, is gone."
  - **DevOps:** "A write at the return drops a closure's write with no message, and it leaves half of a method's writes after a caught panic (`pan.bl` prints `lines=1 b=0`)."
  - **AI/ML:** "I accept that this ends "`self` is always passed by value", which my seat voted for."
  - **Minimalism:** ""At once" has one place and one value, so it needs no rule for panics or for which write wins." Concern: "`mut` on `self` now means more than `mut` on another parameter, and a reader must learn that."
- **Q2: a receiver that is a temporary** (4-1-1 for A: a warning, only when the method returns `()` and the type reaches no shared cell)
  - **Systems:** "A method can also have an effect, such as a log line, so a call on a temporary is not always wrong."
  - **Web/Scripting:** "The method can also print or send, so the call can be useful, and `Rng.new(7).next_int()` must stay one line."
  - **PLT:** "an error that a new `List` field turns off is a poor rule."
  - **DevOps:** "`--strict` can turn the warning into a failure in CI."
  - *(dissent)* **AI/ML**, for an error in the same cases: "The line does the same as `mk().n = 3`, which is E0611, and the repair is one `let mut` line; line 3 is a useful call and must compile." It added: "I can accept A."
  - *(dissent)* **Minimalism**, for an error whatever the method returns: "A mutating call on a value needs a place, as `mk().n = 3` does now; the result type is not a second condition to learn."
- **Q3: a `mut` parameter that the body only writes** (5-1 for A: a warning)
  - **Systems:** "The write can be a scratch step, and the body alone does not prove a fault"
  - **Web/Scripting:** "The lost write gets a report, and a function that writes its copy and then uses it stays correct code."
  - **PLT:** "The program is sound and `feed_all` shows that a local change is useful, so only the write that nobody reads needs a report."
  - **DevOps:** "The lost write gets a message, and `feed_all`, which is correct, gets none."
  - **AI/ML:** "`feed_all` shows that a write to a local copy can be correct, so an error on each write rejects good code."
  - *(dissent)* **Minimalism**, for E0612: ""A parameter is never written, except `mut self`" is one rule with no new diagnostic and no analysis of reads."
- **Q3b: the caret of that warning** (4-2 for the write)
  - **Web/Scripting:** "The line `b.push(1)` is where the user's belief is wrong."
  - **PLT:** "The write is the statement that has no result."
  - **AI/ML:** "the write is the line where the program does not do what its author thinks."
  - **Minimalism:** "The write is what is lost, and E0612 has its caret at the write too."
  - *(dissent)* **Systems**, for the parameter: "The fault is in the signature, and one caret covers all the writes."
  - *(dissent)* **DevOps**, for the parameter: "The fault is about the whole parameter, so there is one report for each parameter, and the fix starts at its declaration."
- **Q3c: a report for a last write after a read** (6-0 for no). DevOps: ""The body only writes it" needs no flow analysis and gives the same answer in each tool; a last write that nothing reads is a lint for every `let mut`, not only for a parameter."
- **Q4: `self = v` in a `mut self` method** (6-0 for legal). Web/Scripting: "`self = Light.Red` is the only form that an enum has, and `self.n = v` is legal."
- **Q5: a closure or handler in the method that writes `self` is E0612** (6-0). PLT: "The closure can outlive the call, and then it would hold a reference to the caller's place, which the language does not have." AI/ML: "an error can be relaxed later, a silent loss cannot be found."
- **Q6: a closure that only reads `self` holds the value from when it was made** (6-0). DevOps: "`xs.filter(fn(x) { x > self.n })` must stay legal, and a closure that outlives the call can only hold a value." Minimalism: "A captured `let mut` shows later writes and `self` does not, and no message says so."
- **Q7: a closure argument that writes the place is legal, and both writes stay** (6-0). Systems: "Both writes go to one place, so neither can replace the other."
- **Q8: the place, then the arguments, then the body** (6-0). Web/Scripting: "It is the order of §2.22 and what `Bytes.push` does today, so user methods and std methods agree."
- **Q9: `Append.add(s, 1)` changes `s`, and an immutable `s` is E0610** (6-0). PLT: "`Append.add(s, 1)` and `s.add(1)` are one call, so they need one meaning and one check."
- **Q10: `Append.add` as a value** (5-1 for E0610 at `Append.add`; four seats for each `Self`)
  - **Web/Scripting:** "If the name compiled, `f(s, 1)` would print `0` with no message, which is the fault that this panel removes."
  - **PLT:** "A type `fn(Page, Int)` cannot say that the first argument changes, so the value would lose the write in silence."
  - **DevOps:** "If it compiled, it would print `0`: the lost write of Q1, with no report."
  - **AI/ML:** "I prefer one rule to one that looks into the fields of `Self`; the closure form is the repair."
  - **Minimalism**, for the error except when the type reaches a shared cell: "For a type with a shared cell the closure form is `fn(mut p, x) { p.add(x) }`, and its write reaches the caller."
  - *(dissent)* **Systems**, for a value that compiles and gives a warning: "For a type with a `List` field the value is useful and has no report."

The review of the draft found three cases of the Q3 warning that no vote covered. A second silent vote settled them:

- **Q11: `let _ = p.bump()` as the only use, where `bump` returns a value** (5-1 for no report)
  - **Systems:** "A call that gives a value also reads `p`, so it is not a use that only writes"
  - **Web/Scripting:** "`let _ =` also says that the user drops the value on purpose."
  - **PLT:** "this is the line that Q2 draws for `mk().bump()`."
  - **AI/ML:** "`let _ =` says that the drop is meant"
  - **Minimalism:** "that one test (is the result `()`?) is smaller than a second test for what the body does with the value"
  - *(dissent)* **DevOps:** "The body uses neither the new value nor the result, so the write is lost as with a method that returns `()`, and `let _ =` is visible with no flow analysis."
- **Q12: a body that only writes a field path, `p.b.push(1)`, gets the warning** (6-0). Web/Scripting: "it is the form a beginner writes most."
- **Q13: a parameter whose type is a type parameter gets no report** (6-0). PLT: "For an `A` with a `List` field the caller sees the write, so the warning would be false for some callers, and a report must not depend on the instance."

### Final Spec

```blink
type Page { b: Bytes, n: Int }

trait Append {
    fn add(mut self, x: Int)
}

impl Append for Page {
    fn add(mut self, x: Int) {
        self.b.push(x)
        self.n = self.n + 1
    }
}

fn main() {
    let mut s = Page { b: Bytes.new(), n: 0 }
    let t = s
    s.add(2)
    io.println("{s.b.len()} {s.n} {t.b.len()} {t.n}")    // 1 1 0 0
}
```

- In a `mut self` method, `self` is the place of the receiver, for each type. A write happens at once, and stays after `return`, `?` or a panic.
- `self = v` is legal there. With plain `self`, each write stays E0612.
- The call finds the place, runs the arguments, and then runs the body. A closure argument can write the same place, and no write is lost.
- A closure or handler in the method cannot write `self` (E0612). One that only reads `self` holds the value from when it was made.
- `Append.add(s, 1)` is the same call as `s.add(1)`. `Append.add` with no call is E0610.
- `warning[LostWrite]` reports a temporary receiver when the method returns `()`, and a `mut` parameter that the body only writes. Neither fires on a type that reaches a shared cell, or that is or contains a type parameter.
- Each parameter other than `self` is a copy, with or without `mut`.

The text is in §3.6 *Writes Through `mut self`*, with changes in §2.8, §2.22, §3.2, §3.4, §3c.4, §4.7 and §8.10.3.

**AI-first review** (the score of the moderator, not a vote): learnability pass, consistency pass, generability pass, debuggability pass, token efficiency pass. The weak point is consistency: `mut` on `self` and `mut` on another parameter differ for a type with no shared cell. `LostWrite` reports the usual mistake.
