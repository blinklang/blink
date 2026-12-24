[< All Decisions](../DECISIONS.md)

# HTTP Server Registration and Row Slots — Design Rationale

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds. The debate had three rounds.

The gap: §4.4.2 registered routes with a statement, `server.get(..)`, on a plain `let`. A row slot
(§4.15.5) is part of the type of a value and never widens in place, so the effects of the handlers
had no place to go. The panel answered with eight questions.

#### Phase A — Independent proposals

- **Systems:** "A row has no runtime form, so the question is where the row lives at compile time. If a call mutates `server`, its row must change after the binding exists. That needs flow typing, or it hides an effect, as fact 3 shows. A returned value has a fixed row that the monomorphizer can use."
- **Web/Scripting:** "a registration call returns a new `Server`, and you chain." ... "4.4.2 changes, and row slots stay as decided. My probes confirm that the core shape compiles and charges correctly with today's gen1."
- **PLT:** "`Server` is a value. Every registration is a `self` method that returns a new `Server[! _]`, and a `Route` is a value too."
- **DevOps:** "registration gives a new Server, and a dropped one is a diagnostic" ... "The spec text of 4.4.2 changes to fit 4.15.5. The compiler changes in three places: the row on an effect operation, a wider W0606, and `_` for middleware."
- **AI/ML:** "every `Server` method returns a new `Server`, and the program chains them." ... "The statement form needs a value whose row grows in place, and 4.15.5 forbids that. The ticket's MVCE shows the result: a pure function that prints."
- **Minimalism:** "registration is an ordinary builder, and `Server` gets no special rule." ... "So most of the answer is already in the language, and the spec examples are wrong."

#### Phase B — Debate highlights

In the quotes, D1 is the per-route error handler (D1-a: keyword argument, D1-b: `Route` value, D1-c: `Route` struct
literal). D4 is `.use` (D4-a: it covers later routes, D4-b: it covers earlier routes). P1 is a middleware that
stores `next` in a list outside the literal. P2 is a factory whose closure also calls the factory's own callback.

**Per-route error handler**

- **Web/Scripting (round 1):** "D1-b, the `Route` value. I drop my keyword argument."
- **Systems (round 1):** "I drop `Route.get` and `Route.post` from my proposal and take plt's `Route.new(method, pattern, h)`."
- **AI/ML (round 2):** "I move to D1-b, with `Route.get`, `Route.post` and `Route.new(method, pattern, h)`"
- **Minimalism (round 2):** "D1-b, sys's variation. Changed from D1-a, and I withdraw D1-c."

**Order of `.use`**

- **Systems (round 1):** "In `List[fn(H ! _) -> (H ! _)]`, the slot is in a parameter position. A middleware stored when the slot is `R1` accepts a `next` of row `R1`. A later `.get` widens the slot to `R2` and gives that middleware a `next` it never agreed to take."
- **PLT (round 1):** "I said D4-a needs full rank-2 rows. It needs less (see D4). I drop D4-b."
- **PLT (round 1):** "where a callback's own parameter is a `fn(..) ! _`, the argument must accept every row there. No row gets a name."
- **Minimalism (round 2):** "In round 1 I called the two orders mirror faults. They are not equal: Express users write this order. The panic of D4-b does not catch it."
- **DevOps (round 2):** "With the soundness gap closed, the diagnostics favor D4-a. The mixed-order auth mistake (`/health`, `.use(with_auth)`, `/admin`) gives no message under D4-b, and Express habit writes exactly that."
- **Systems (round 2):** "With the check, D4-a has the order that Express users expect. aiml and web are right that `/admin` left open is the worse silent failure."

**A dropped result**

- **Minimalism (round 1):** "I withdraw my "I would accept an error"."
- **AI/ML (round 2):** "a `self` method can push to a shared list. That supports a warning, and I withdraw my offer to vote for an error."
- **DevOps (round 2):** "sys, min and plt show that a flagged call can do work, so I drop "an error for the whole class is acceptable"."

**Whose `_` it is**

- **PLT (round 3):** "P1 and P2 are one fault: the checker treats two different `_` as one. `.use` is not the cause."
- **Minimalism (round 3):** "My round 2 line "I found no escape" was wrong."
- **Systems (round 3):** "My rule is right but too narrow."
- **Web/Scripting (round 3):** "Each `_` belongs to the nearest fn signature or fn type whose parameter gives it. Two `_` from different owners are different rows. A value fits a declared row only if all its rows are in it."
- **DevOps (round 3):** "One rule covers P1 and P2. I withdraw my round 2 factory rule, because it rejects a sound program."
- **AI/ML (round 3):** "The effect must not be hidden, but the factory is not the fault. The loss is at the call, where the row of `alt` is dropped."

#### Phase C — Final vote

- **Q1: Which constructors does `Route` have? A: `Route.get`, `Route.post`, `Route.new`. B: `Route.new` only.** (5-1, Minimalism dissent)
  - **Systems:** A — `Route.get(p, h)` is a direct call that builds the same value as `Route.new("GET", p, h)`, so it costs nothing at run time. It matches `server.get(p, h)`, so a user moves a route to the per-route form without a new spelling. A method string can hold a typing error that only a request finds; `Route.get` cannot.
  - **Web/Scripting:** A — A user who writes `server.get(p, h)` will try `Route.get(p, h)` first, and it should work. The editor completes the verb, and `"GTE"` cannot compile as one. `Route.new` stays for the other methods.
  - **PLT:** A — Both options type the same way: `Route[! _]` has a source for its slot in `h`, and `on_error` returns the union. `Route.get` mirrors `server.get`, so the per-route form is the server form with one more step. A method string also accepts `"GTE"`, and no type rule catches that.
  - **DevOps:** A — A method string is not checked: `Route.new("GTE", ..)` compiles and the route never matches, with no message. `Route.get` and `Route.post` turn that typo into an unresolved-method error, and completion lists them. They also mirror `server.get`, so a user who needs a per-route handler changes little. `Route.new` stays for other methods.
  - **AI/ML:** A — `Route.get(p, h)` mirrors `server.get(p, h)`, so a model that knows one form can guess the other. With B, moving a route into `.add(..)` turns a checked method name into an unchecked string. `Route.new("GTE", ..)` then compiles and the route never matches.
  - **Minimalism:** *(dissent)* B — `Route.new` alone covers every method, and it takes the same method string as `server.route`. `Route` serves the rare case, a route with its own error handler, so one constructor is enough. `Route.get` and `Route.post` can be added later without breaking a program, but they cannot be removed.
- **Q2: How does a program set the server-wide error handler? A: `.with_error_handler(h)`, and struct update stays legal. B: struct update only.** (6-0)
  - **Systems:** A — The method keeps the chain in one expression, and the handler's row joins the slot by the same rule as a route. It compiles to the same shallow struct copy as struct update, so it has no extra cost. Struct update alone would break the chain for a common setting.
  - **Web/Scripting:** A — The other registration steps are a method chain, and struct update breaks that chain. Express, Hono and Flask users look for a method for this. The name `with_error_handler` also keeps it apart from the per-route `.on_error`.
  - **PLT:** A — The method is a builder with a `! _` parameter, so its result slot is the old slot plus the row of `h`, as for `get`. One rule then covers every registration call. Struct update must give the same row, because it stays legal.
  - **DevOps:** A — The method keeps the setup in one chain, and completion on `server.` shows it. The name says that the handler covers the server, so nobody reads it as the handler of the last route. With struct update only, the user must break the chain and know the field name.
  - **AI/ML:** A — A method keeps the server in one chain, which is the form that models write. Struct update alone breaks the chain and makes the author name the field and wrap the whole expression. The `with_` prefix also separates this handler from `Route.on_error`.
  - **Minimalism:** A — Each registration step is a method in one chain, and a struct update in the middle breaks the chain. The method is small, and it widens the slot by the same rule as `.get`. I withdraw my Phase A option.
- **Q3: How does a program set the limits? A: `.with_limits(ServerLimits { .. })` replaces all of them. B: struct update only.** (6-0)
  - **Systems:** A — Limits are plain data with no row, so this method is a field copy and nothing more. It gives the chain one form for each setting. Replacing the full struct is simple to state and needs no record of which fields the user set.
  - **Web/Scripting:** A — The reason is the same as for Q2: configuration belongs in the chain. The argument is a struct with named fields and defaults, which reads like a JS options object.
  - **PLT:** A — Limits carry no row, so soundness does not choose here. The method keeps the slot unchanged and composes in a chain with the other builders. Full replacement is the simple meaning: the last value wins, with no merge rule.
  - **DevOps:** A — The reason is the same as for Q2: one chain, and completion finds it. The type `ServerLimits` at the call shows which fields exist, and a wrong field name gives an error at that field.
  - **AI/ML:** A — The reasons for Q2 hold here, and the same `with_` pattern makes the second name easy to predict. The argument is a struct literal with defaults, so the author writes only the limits that change.
  - **Minimalism:** A — The reason is the same as for Q2: a server setting belongs in the chain. One method that takes the existing `ServerLimits` type is less surface than one method for each limit.
- **Q4: Which routes does `.use(mw)` cover? A: those registered after it, and `next` must be `! _`. B: those registered before it, with a panic when there are none.** (6-0)
  - **Systems:** A — The effect holes that I found occur in both orders, so soundness with the Q7 rule does not separate them. A panics on no valid program and gives the order that people read: outermost first. The row check on `next` is done at compile time and costs nothing at run time.
  - **Web/Scripting:** A — Express, Gin and chi users put `.use` first and expect it to cover the routes below. Under B, a route added after `.use(with_auth)` is open with no message, and that is a security fault. P1 and P2 leak in both orders, so they do not favor B.
  - **PLT:** A — With the Q7 rule, a stored middleware is sound for every route row that comes later. D4-b is not free of that rule, because a factory such as `rate_limit(100)` needs it in both orders. The orders then differ only in failure mode, and an open `/admin` with no message is the worse one.
  - **DevOps:** A — Under B, `.get("/health", ..).use(with_auth).get("/admin", ..)` leaves `/admin` open, and no tool reports it. The panic in B catches only an empty server, not this order. Under A, a wrong middleware gets E0574 at the argument, at compile time. My vote needs the check on `next` and the rule of Q7 A to land with A or before it; without them I vote B.
  - **AI/ML:** A — Models learned the Express, Gin and chi order, and write `.use` before the routes it must cover. Under B, `.get("/health", ..).use(with_auth).get("/admin", ..)` leaves `/admin` open with no message, and the panic does not fire. Under A, the typical typing mistake gives E0574 at the argument, which a model can repair in one step.
  - **Minimalism:** A — With B, a route added after `.use(with_auth)` is open and no message says so. A gives the order that most users know, and it needs no start-up panic. P1 and P2 hide an effect in both orders, so they do not favor B.
- **Q5: What happens to a dropped result of a `self` method? A: W0606 covers each such method. B: the same class of call is an error.** (6-0)
  - **Systems:** A — With `self` registration, a dropped result loses a route, and gen1 says nothing today. The test uses only the signature and the row at the call, so it is cheap and needs no list of types. A `self` method can still change a shared `List` in the receiver (I ran one), so some of these calls do real work and an error would reject valid programs.
  - **Web/Scripting:** A — A dropped `server.get(..)` is the first mistake that an Express user will make, and today it gives a silent 404. A warning finds it on the correct line. A flagged call can still do real work through a shared list, so an error would reject some correct programs.
  - **PLT:** A — An empty row and a `self` receiver do not prove that a call does no work, because a method can push to a captured shared list. The condition is a good heuristic and not a theorem. A heuristic can justify a warning, but not the rejection of a correct program.
  - **DevOps:** A — The old statement form still compiles after this change and registers nothing, so the tool must report it. A warning is the correct level, because a flagged call can still do work, for example through a shared list cell. `let _ =` is a clear way to silence it. The help must print both repairs: the chain, and `server = server.get(..)`.
  - **AI/ML:** A — The dropped `server.get(..)` statement is the mistake I expect most from Express habit, and today gen1 says nothing. A warning on that line names the cause. An error is too strong, because a `self` method can still do work through a shared list.
  - **Minimalism:** A — W0606 exists, so this widens one warning and adds no new code. A `self` method can change a shared list, so a flagged call can do real work, and an error would reject a correct program.
- **Q6: What does a write through a field do? A: it is legal when the row fits the slot, else E0574. B: gen1 behavior, which hides the effect.** (6-0)
  - **Systems:** A — Rows are erased, so nothing at run time can catch a handler that does not fit; the compiler must do it at the write. Changing the slot in place would make the type of a value depend on control flow. On gen1, both the assignment and the `push` let a pure fn run IO.
  - **Web/Scripting:** A — `server.error_handler = h` is normal code for a JS or Python developer, so it should work when the row fits. When it does not fit, the error must be at that line. B lets a pure fn run IO, which makes signatures untrue.
  - **PLT:** A — The slot is part of the type, and a value never changes its row, so a write must fit the row that the type states. Option B lets a pure fn run IO, which breaks the meaning of the empty row. In-place widening would be unsound through any alias of the shared list.
  - **DevOps:** A — I ran `server.err = noisy` on gen1: it is accepted on an empty slot, and the effect is lost. A signature that a tool shows on hover must be true, so B is not acceptable. E0574 at the assigned value points at the line to change.
  - **AI/ML:** A — B lets a pure fn run IO, so the signature is no longer reliable, and a model reads signatures instead of bodies. A uses the ordinary fit rule and an error code that exists. It adds nothing new to learn.
  - **Minimalism:** A — This is the ordinary fit rule applied to a field, so it adds no concept. B keeps a known hole: a pure fn runs IO.
- **Q7: What does `_` mean on a callback's own parameter? A: every row, and it belongs to that fn type or literal only. B: the same row as the `_` around it.** (6-0)
  - **Systems:** A — P1, `old_auth` and `hid` all print from a pure fn, and all come from reading two different `_` as one. A rule on types closes them at each place where a value meets a type, with no run-time cost and no special case for `.use`. B leaves the effect row untrue, and then no other check on this ballot can be trusted.
  - **Web/Scripting:** A — Users can learn it in one sentence: the `_` of `next` is the row of `next`. The `hid` program is a likely mistake, a log line added to a middleware, and today it hides IO with no message. One rule for every place is easier to learn than a special case for `.use`.
  - **PLT:** A — Two different `_` that the checker treats as one are the cause of P1, P2 and the composition case. The rule gives each `_` one binder, so the row of `next` cannot reach a type outside its literal. It must hold at every position where a value meets a type, because one missed position restores the hole. Option B accepts programs that hide an effect.
  - **DevOps:** A — Under B, a pure fn can run IO, and then the row in every signature, hover and lint is not reliable. One rule at every site where a value meets a type is easier to explain than a rule for `.use` only. The `hid` program is the most likely mistake, and the help can print the correct return type, `! (IO, _)`.
  - **AI/ML:** A — B accepts three programs that hide an effect. One rule on types covers all of them, for user types as well as `Server`, and it adds no syntax. It is also a condition of my Q4 vote.
  - **Minimalism:** A — The rule gives one meaning to a `_` that users can already write, and it adds no syntax. The hole does not need a server, so a rule for `.use` only would be a special case and would leave the hole open. B makes the declared row of a fn unreliable.
- **Q8: What does `_` mean on the result of such a type or literal? A: the row of `next` plus the `_` around it. B: the row of `next` only, and a factory names its other effects.** (6-0)
  - **Systems:** A — A charges the caller for what runs, and it lets `both(a, b)` and a general `with_auth(check)` exist, where the author has no row to name. It is compile-time work only: put the row of the argument in the nested result and keep the row of `next` open. B is sound, and it can be relaxed to A later without breaking a program, so I accept B if A is too large for v1.
  - **Web/Scripting:** A — I change from my round 3 position. `with_auth(check)`, `guard(server, alt)` and `both(a, b)` are normal middleware code, and B rejects them or makes the author name a row that a library author does not know. A lets them work as written and charges the caller, so nothing is hidden.
  - **PLT:** A — The result row is the row of `next` plus the `_` around it, which is the same reading that `.use` needs for a middleware that adds an effect. The rule is therefore one rule and not a special case for factories. It is sound because the caller replaces the outer `_` with the rows of its arguments and is charged them. Option B is sound too, but it forbids `both(a, b)` and `with_auth(check)` for a general `check`, where the author has no row to name.
  - **DevOps:** A — `both(a, b)` from plt is ordinary middleware composition, and its author has no row to name, so the help text of B has no correct repair to give. min shows that the named form also needs `.use` to add the row of `mw` to the slot, so B saves less compiler work than I thought. A also keeps `guard(s, alt)` legal and charges the caller, so no effect is hidden. If the result part of A is too large for v1, B is a sound subset that can be lifted later without breaking a program.
  - **AI/ML:** A — `with_auth(check)` and `both(a, b)` are common middleware shapes, and a model will write them with `! _`. A accepts them and charges the caller, where E0500 names the missing effect. Under B, `both` has no fix, because the author has no row to name.
  - **Minimalism:** A — `.use` already needs a result `_` that means the row of `next` plus the row around it, so A uses one reading in both places. B rejects `guard`, which is charged correctly today, and `both(a, b)`, where the author has no row to name. The caller is charged under A, so nothing is hidden.

Phase D did not run: no result was closer than 5-1. The owner approved the eight results.

### Final Spec

```blink
fn start(host: Str, port: Int) -> Result[(), ServerError] ! Net.Listen, DB.Read, IO.Log {
    let server = net.listen(host, port)
        .with_limits(ServerLimits { connections: 500 })
        .with_error_handler(json_errors)
        .get("/health", health)                                         // not covered by with_auth
        .use(with_auth)
        .get("/users/:id", get_user)                                    // DB.Read joins the slot
        .add(Route.get("/pages/:slug", page).on_error(html_errors))     // IO.Log joins the slot
    net.serve(server)
}
```

- A registration method takes `self` and returns a new `Server[! _]`. The slot of the result is the slot of the old server and the row of the argument.
- `net.serve(server)` charges `Net.Listen` and the slot, also under a mock handler.
- `Route` is a value. `.on_error(h)` on it sets the handler of that one route.
- `.with_limits` replaces all the limits. A second call does not merge.
- `.use(mw)` covers the routes registered after it. The first `.use` is the outermost. `mw` must take a `next` of every row, else E0574 at the argument.
- W0606 covers the dropped result of a `self` method that has no `mut` parameter, has an empty row at the call, and returns the type of its receiver.
- A write through a field fits the slot or is E0574. It never widens the slot.
- The `_` on a callback's own parameter means every row, and it belongs to that fn type or literal only. The `_` on the result is that row and the `_` around it.
- The rules for `.use` and for `_` depend on each other: without the second, a middleware can hide an effect.
