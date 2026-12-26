[< All Decisions](../DECISIONS.md)

# A Handler Literal at Module Level: Design Rationale

The initializer of a module-level `let` must be a static expression ([module-level-initializers.md](module-level-initializers.md)). The list of static expressions had a function literal and ended with "Nothing else is static". It did not name a handler literal, so by the text the last line below was an error:

```blink
effect Ping { effect Op { fn ping() -> Int } }
let BASE = 5
let K = fn() -> Int { BASE + 1 }
let H = handler Ping.Op { fn ping() -> Int { BASE + 1 } }
```

The first panel did not discuss a handler literal as an initializer. The compiler accepted the line. Measured before the decision: a clause that returns a constant, reads a `let`, changes a `let mut` or prints, and a handler in a struct literal, each ran and gave the expected output.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and voted. The first question was whether the spec must say anything. All six said yes.

#### Phase A: Independent proposals

- **Systems:** "A handler literal runs no code, so the list has a gap, not a decision."
- **Web/Scripting:** "A handler literal is static, as a function literal is."
- **PLT:** "The list has one idea: to build the value runs no user code."
- **DevOps:** "A closed list that leaves out a harmless form is a defect of the list."
- **AI/ML:** "\"Static\" is about the code that the initializer runs, not about the code that a body holds."
- **Minimalism:** "That is an exception by oversight; to remove it is smaller than to explain it."

The six proposals gave the same behavior, so there was no debate. The seats rejected these answers:

- An error for each handler literal. **AI/ML:** "A handler is a set of function literals with names. One would be static and the other not, with no reason to give in the help."
- A handler is legal only when its clauses are pure, or read no module binding. **DevOps:** "It makes the handler different from a function literal, and the row already tells."
- `let H = mk()` is legal when `mk` only returns a literal. **Systems:** "the compiler must read the body of `mk`, and an edit in `mk` breaks a `let` in another module."
- A warning for a clause that changes a `let mut`. **Web/Scripting:** "`State` in the row is the signal that the language has for this."

#### Phase C: Vote

- **The whole list of behavior under *Result* (6-0)**
  - **Systems:** "a handler literal at module level runs nothing and captures nothing, so it is constant data, as a function literal is"
  - **Web/Scripting:** "A handler literal is code that waits for a call, as a function literal is, so a user learns nothing new."
  - **PLT:** "to build a handler literal runs no user code, its clauses are bodies as the body of a function literal is, and their effects stay in the type, where the `with` must account for them."
  - **DevOps:** "The row in the type tells a reader and a tool all that a clause does, and no code runs before `main`, so a handler literal needs no rule that a function literal does not have."
  - **AI/ML:** "a handler literal and a function literal then have one rule, \"making it runs no code, and the row is in the type\", and the help for F is the exact edit to make."
  - **Minimalism:** "I accept the special help for a `Handler` type, because the general help offers a `const` or a `let mut`, and neither is a good repair here."

F is `let H = mk()`. The ballot said that a function with `with COUNT` and no `State` in its row gets E0500. **Web/Scripting** corrected this: "For `State` the spec (4.16.1) says that E0500 does not fire: a private fn infers `State`, and a `pub fn` with `with H { .. }` that does not declare it is E0552. E0500 is right for D." D is the handler that prints. The text has the correct code.

### Result

```blink pending
effect Ping { effect Op { fn ping() -> Int } }
fn mk() -> Handler[Ping.Op] { handler Ping.Op { fn ping() -> Int { 9 } } }
let mut n = 0

let FIXED = handler Ping.Op { fn ping() -> Int { 7 } }          // OK: Handler[Ping.Op]
let COUNT = handler Ping.Op {                                   // OK: Handler[Ping.Op ! State]
    fn ping() -> Int {
        n += 1
        n
    }
}
let ALL = [handler Ping.Op { fn ping() -> Int { 1 } }]          // OK: a static element
let H = mk()                                                    // error[NonInitExpr]: function call
```

- A handler literal is static, alone or as a part of a list, tuple, struct or variant literal (§2.12.1). A clause may read or change module bindings and may have effects.
- The effects of the clauses go in the type. The function that has the `with` needs them.
- No clause runs before `main`. The program has one value of each binding. An omitted operation goes to the handler around the `with`.
- A call or an `if` that gives a handler is E1129, with the labels that exist. The help for a call says `with mk() { .. }`. It is help and not a fix. When the initializer has a `Handler` type, no help offers a `const` or a `let mut`.
- A clause that changes a `let mut` gets no warning.
- Not in this decision: a task that calls an operation whose clause has `State`. E0651 (§4.16.6) reads the row of the spawned function, and that row has the effect of the operation. The same gap exists with `with mk()`.
- Not a vote: which other help an `if` gets, or a call inside a list or struct literal.
- AI-first review (the moderator's score, not a vote): learnability passes, because one reason covers both literals. Consistency passes: it removes an exception. Generability passes: a handler with a name at the top of a test file works at the first try. Debuggability passes: the help shows the edit. Token efficiency passes: no wrapper function.
