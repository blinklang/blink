[< All Decisions](../DECISIONS.md)

# `db.transaction()` as an Operation — Design Rationale

The question: every example writes `with db.transaction()? { }` in a fn that declares `DB`. There, the `db` handle hides the module `std.db`. `transaction` was a module fn, so each example was E0505.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) wrote independent proposals and then voted. All six ranked the same option first and the same option second, so there was no debate round. Their text below is verbatim. "P1" and "P2" are each panelist's own numbers.

#### Phase A — Independent proposals

**Systems:**

> Q0: yes, act. Decided examples do not compile today, and the listing contradicts the tables at lines 204 and 525.
>
> ## P1 (first choice): `transaction` is a derived op of `DB.Write`
>
> Behavior:
>
> - `transaction() -> Result[Transaction, DBError]` is an operation of `DB.Write`, with a body: call `db.open_session(None)?`, wrap the session. The body performs only `DB.Write`, so E0557 does not fire.
> - The module fn `std.db.transaction` goes away. There is one spelling, `db.transaction()`. `import std.db.{transaction}` fails as any missing export does.
> - The handle rule does not change. `rand.shuffle(xs)` stays E0505. `shuffle[T]` could not be an op anyway: an op takes no type parameters (line 7930). `transaction` has none.
> - In a fn with no `DB.Write` in its row, `db.transaction()` is the ordinary missing-effect error, with the "add `DB.Write`" fix.
> - A handler that omits `transaction` gets the body at the call site. The body calls `open_session` on the innermost handler, so old mocks still work.
> - A handler may implement it, as it may any derived op.
> - **The handler of a transaction block must omit `transaction`.** This is the one trap (evidence below).
>
> ```blink
> import std.db.{DB, DBError, Transaction}
>
> fn work() -> Result[(), DBError] ! DB {
>     with db.transaction()? {            // op call: body -> open_session(None) -> BEGIN
>         db.exec(t"INSERT INTO a VALUES (1)")?
>         with db.transaction()? {        // same op: the block's open_session answers -> SAVEPOINT
>             db.exec(t"INSERT INTO a VALUES (2)")?
>         }
>     }
>     Ok(())
> }
>
> fn no_tx() -> Handler[DB.Write ! DB.Write] {
>     handler DB.Write {
>         fn transaction() -> Result[Transaction, DBError] {
>             Err(DBError.ExecError("no transactions here"))
>         }
>     }
> }
>
> fn demo() -> Result[(), DBError] ! DB {
>     with no_tx() {
>         work()                          // Err(ExecError("no transactions here")); nothing runs
>     }
> }
> ```
>
> Under a module-fn answer, `no_tx` does not compile (`transaction` is not an op), and `work()` runs BEGIN.
>
> **Evidence.** I ran a model of this on `build/gen1` with a user effect `Dx`. It had the same op shapes, and I installed the block handler by hand, because gen1 has no `Scoped` yet.
>
> - Nested use with the op omitted printed `BEGIN`, `SAVEPOINT`, `RELEASE`, `COMMIT`.
> - A handler that returns `Err` from `transaction` stopped the work before `BEGIN`.
> - When the block handler forwarded with `default.transaction()`, the nested call printed a **second `BEGIN`**. The default body ran against the outer handler and skipped the block's `open_session`. On a pool of size 1 that means a wait until `PoolTimeout`. The block handler in §4.4.4 forwards the other derived ops one by one, so an implementer will likely add this clause by habit. It needs a test: a nested block on a pool of size 1 opens a savepoint.
> - An outer handler that logs `transaction` saw only the outermost call. The nested one stops at the block's handler. To see every session, implement `open_session`.
>
> **Cost.** In the generated C of the model, the op adds two words (function pointer, userdata pointer) to the handler struct. A transaction makes one more indirect call. `BEGIN` on any driver costs far more. No allocation comes from the op itself, and other `DB` ops do not change.
>
> **Tradeoffs.**
>
> - For: one lookup, no new resolution step, and no exception to "every handle op is in a declaration".
> - Against: two places can intercept a transaction, `transaction` and `open_session`. The second is the one that sees all of them.
> - Against: `Transaction` is a plain `pub type` in §4.4.4, so a handler can build one from any `Session`. I would accept this, or see P2.
>
> ## P2 (optional add-on to P1): make `Transaction` opaque
>
> `pub opaque type Transaction`. Outside `std.db`, `Transaction { session: s }` and `tx.session` are E1003.
>
> ```blink
> import std.db.{Session, Transaction}
>
> fn forge(s: Session) -> Transaction {
>     Transaction { session: s }          // error[E1003]
> }
> ```
>
> An override of `transaction` can then only refuse, or delegate with `default.transaction()`. So every `Transaction` comes from an `open_session` that the std body made, and `exit` closes a session that something opened. Opaque has no run-time cost. The loss: a mock cannot build its own `Transaction`. It implements `open_session` instead, which already covers that need.
>
> ## P3 (fallback): keep the module fn, change the examples
>
> `db.transaction()` in a `! DB` fn stays E0505, with the existing import fix. Programs write:
>
> ```blink
> import std.db.{DB, DBError, transaction}
>
> fn work() -> Result[(), DBError] ! DB {
>     with transaction()? {
>         db.exec(t"INSERT INTO a VALUES (1)")?
>     }
>     Ok(())
> }
> ```
>
> Cheapest codegen: a direct call and no slot. But it reopens the decided form `with db.transaction()? { }`, changes the panic text of every driver, and takes a common name in each file. One saved indirect call per transaction is not worth that.
>
> ## Rejected: the module fn wins, or lookup falls through to the module
>
> If `db.x` tries the op and then the module, then adding an op to an effect silently changes a direct call into a handler dispatch in code that did not change. The reader cannot tell from `db.x` which calls a mock intercepts.
>
> ## Cross-language note
>
> Go (`db.BeginTx`) and Rust sqlx (`pool.begin()`) put the transaction start on the database handle itself, beside `query` and `exec`. P1 gives the same shape.
>
> ## Not checked
>
> I did not run the real `std.db` with P1 applied, or the `Scoped` install path. I read the slot cost from the model's C, not from a benchmark.

**Web/Scripting:**

> **Pick: P1. `transaction` is an ordinary derived op of `DB.Write`.** `db.transaction()` means what every example already says.
>
> ## P1 (rank 1): a derived op, no new resolution rule
>
> **Q0.** Yes. Today the most common DB write pattern in the spec gives E0505. The panic help also tells users to write it.
>
> **Q1.** In a fn that declares `! DB.Write` (or `! DB`), `db.transaction()` is a call of the handle.
>
> **Q2.** The op is in `effect DB { effect Write { ... } }`. Its body is the body that the module fn has now: `db.open_session(None)?`, then `Ok(Transaction { session: s })`. A handler may override it, as it may override any other op. There is no "final op" exception.
>
> **Q3.** No rule lets a module fn win over a handle. `rand.shuffle` stays E0505, and so does a user effect whose handle hides a user module.
>
> **Q4.** The examples do not change. The module fn `transaction` goes away, so there is one spelling.
>
> ```blink
> import std.db.{DBError}
>
> fn save(name: Str) -> Result[(), DBError] ! DB {
>     with db.transaction()? {                      // OK: handle op
>         db.execute(t"INSERT INTO users (name) VALUES ({name})")?
>         Ok(())
>     }
> }
>
> fn peek() -> Result[(), DBError] ! DB.Read {
>     let _ = db.transaction()?                     // error E0500: needs DB.Write
>     Ok(())
> }
>
> fn begin_fails() -> Handler[DB ! DB] {
>     handler DB {
>         fn transaction() -> Result[Transaction, DBError] {
>             Err(DBError.ConnectionError("down"))  // OK: a test may override the op
>         }
>     }
> }
> ```
>
> (`begin_fails` also needs `Transaction` in its import.)
>
> | Code | Result |
> |---|---|
> | `db.transaction()` in a `! DB` or `! DB.Write` fn | runs |
> | `db.transaction()` in a `! DB.Read` fn, or with no row | E0500, fix: add `DB.Write` |
> | `import std.db.{transaction}` | error E1023: `std.db` has no such item |
> | `rand.shuffle(xs)` in a `! Rand` fn | E0505, as today |
> | Mock with only the old ops | the derived body runs, then the mock's `begin`, `commit` and `rollback` |
> | Nested `db.transaction()` | the transaction's handler omits the op, so the body calls that handler's `open_session`: a savepoint |
>
> **What I checked.**
> - The body performs only `DB.Write` ops, so it passes E0557.
> - I ran a small user effect with this shape on gen1: a derived `transaction` op that returns a scoped value, used in `with kv.transaction()? { }`. I used `BlockHandler`, because gen1 has no `Scoped` yet. It compiles. The nested call reached the inner handler, and an override with `default.transaction()` worked. I did not test the real `std.db` types.
> - gen1 gives E0500 with the "add `DB.Write`" fix for `db.open_session(None)` in a `! DB.Read` fn.
>
> **Tradeoffs, from my seat**
> - Plus: a JS or Python user types `db.` and finds `transaction` next to `exec`. Nothing to import, nothing new to learn.
> - Plus: the tables at lines 204 and 525 become true. "Every handle op is in a declaration" holds with no exception.
> - Plus: a mis-declared row gives "add `DB.Write`", which a beginner can act on.
> - Minus: a handler author sees one more op. They can ignore it, because it is derived. A driver implements `open_session`, not `transaction`.
> - Minus: there are two places to intercept a transaction. Advice: override `open_session` to change how sessions open, and `transaction` only to observe or fail the call.
> - Minus: an outer wrapper that overrides `transaction` sees only the outermost call. In my probe the log line printed once for two nested transactions, because the nested call goes to the transaction's own handler.
>
> **Other languages.** Kotlin Exposed, Knex, Prisma (`$transaction`) and SQLAlchemy (`session.begin()`) all put this on the db object or its library entry point. This comparison is from memory.
>
> ## P2 (rank 2, fallback): a free fn, called bare
>
> `transaction` stays a module fn. The handle call stays E0505, with the machine-applicable selective-import fix.
>
> ```blink
> import std.db.{DBError, transaction}
>
> fn save() -> Result[(), DBError] ! DB {
>     with transaction()? {                // OK
>         db.exec(t"DELETE FROM users")?
>         Ok(())
>     }
> }
>
> fn save2() -> Result[(), DBError] ! DB {
>     with db.transaction()? { Ok(()) }    // error E0505, fix: import and call `transaction()`
> }
> ```
>
> It is consistent with `shuffle`, and no handler can override it. But every example, both tables and the panic text must change. Users must also learn that `begin` is on `db` and `transaction` is not. `shuffle` is a helper over `Rand`; a transaction is a core database action.
>
> ## What I oppose
>
> **Fall-through: if the handle has no such op, try the module.** It makes `db.transaction()` work today, but the meaning of `log.format(x)` then depends on which ops the effect has. Adding an op to an effect later would silently change what existing calls do. It also reverses a settled rule for one name. A special case for `std.db` alone is worse.
>
> ## Separate issue: file it, do not solve it here
>
> This exists today and is the same under P1 and P2. A wrapper that overrides only `exec` (a logging handler) also omits the derived `open_session`. The derived body then runs over the wrapper, and calls `begin`, which forwards to the driver. I confirmed that path on gen1 with a stand-in driver: its `begin` ran, not its `open_session`. By rule 5 of driver handlers, a real driver panics there. So `with pg.connect(url)?, logging_db("x"), db.transaction()? { }` would panic with "outside a transaction block". Logging wrappers are common.

**PLT:**

> **Q0: yes, act.** The spec contradicts itself. The tables (04_effects.md:204, 525) call `transaction` an op, and line 2494 makes it a module fn. "Every handle op is in a declaration" (586) then makes every example E0505.
>
> ## P1 (my pick): `transaction` is a derived op of `DB.Write`
>
> The body of today's module fn moves into the effect declaration. The module fn goes away. The resolution rules do not change.
>
> ```blink
> // in std.db
> effect DB {
>     effect Write {
>         // exec, open_session, close_session, ... as today
>         fn transaction() -> Result[Transaction, DBError] {
>             let s = db.open_session(None)?
>             Ok(Transaction { session: s })
>         }
>     }
> }
> ```
>
> ```blink
> import std.db.{DB, DBError}
>
> fn save() -> Result[(), DBError] ! DB {
>     with db.transaction()? {            // OK: a handle op
>         db.exec(t"INSERT INTO log VALUES (1)")?
>         with db.transaction()? {        // OK: a savepoint
>             db.exec(t"INSERT INTO log VALUES (2)")?
>             Ok(())
>         }
>     }
> }
>
> fn peek() -> Result[(), DBError] ! DB.Read {
>     let _ = db.transaction()?           // error[E0500]: needs DB.Write
>     Ok(())
> }
> ```
>
> **Typing.** `db.transaction : () -> Result[Transaction, DBError] ! DB.Write`. The body performs only `open_session`, which is in the same leaf, so E0557 does not fire. `Transaction` holds only a `Session`. `Handler[DB ! DB]` appears in its `Scoped` impl, not in its fields, so the types have no cycle.
>
> **Nesting needs no new rule.** `tx_handler` (2498) omits `transaction`. The derived body therefore runs at the call site, and its `db.open_session(None)` reaches `tx_handler`, which opens the savepoint. `tx_handler` must **not** get a forwarding clause like its other derived ops have. With `fn transaction() { default.transaction() }`, the outer body would call the outer `open_session(None)`. That asks for a second connection, and on a pool of size 1 it waits until `PoolTimeout`.
>
> **Mocks do not change.** A mock with only the old ops omits `transaction`, so the body runs over its `begin`, `commit` and `rollback`.
>
> **Override (Q2): allowed, as for each derived op.** A "sealed op" would be a new concept for one name. An override can return an `Err` in a test, or log and delegate. It has one trap:
>
> ```blink
> handler DB {
>     fn open_session(parent: Session?) -> Result[Session, DBError] {
>         io.log("open")
>         default.open_session(parent)
>     }
>     fn transaction() -> Result[Transaction, DBError] {
>         io.log("tx")
>         default.transaction()      // skips the `open_session` clause above
>     }
> }
> ```
>
> `db.transaction()` logs `tx` and never `open`, because a handler does not handle its own operations. This is sound, and it follows from §4.7.1. A handler that must see every session, nested ones too, implements `open_session` and omits `transaction`.
>
> **What I ran.** I built this shape as a user effect `Kv` with gen1 (`BlockHandler`, since gen1 has no `Scoped` yet). The derived op, the nested call, the mock with only primitives, and the trap above all behave as I describe. I did not run it in `std.db`.
>
> **Tradeoffs**
> - For: go-to-definition on `db.transaction` reaches the effect declaration, as §3c.4 promises. The two tables, the examples and the panic help text (2403) all become correct as written.
> - Against: `DB` gets one more op that a handler can override, although `open_session` is already the real point to intercept.
> - Against: `effect DB` now names `Transaction`, so the interface knows its scoped wrapper.
>
> **Cross-language.** The closest match is a Haskell class method with a default body: optional to implement, open to override.
>
> ## P2 (fallback): keep the module fn, and change the examples
>
> `transaction` stays second tier, as `shuffle` is in `std.random`. The two tables drop it.
>
> ```blink
> import std.db.{DBError, transaction}
>
> fn save() -> Result[(), DBError] ! DB {
>     with transaction()? {               // OK
>         db.exec(t"INSERT INTO log VALUES (1)")?
>         Ok(())
>     }
> }
>
> fn wrong() -> Result[(), DBError] ! DB {
>     with db.transaction()? { Ok(()) }   // error[E0505]; the fix is `transaction()`
> }
> ```
>
> This is equally sound, and it keeps the effect smaller. No handler can break the link between `transaction` and `open_session`. The cost: every example and the panic text change, a bare `transaction()` does not show which effect it uses, and the most common DB form starts with an E0505.
>
> ## Rejected: the module fn wins, or is tried when the effect has no such op
>
> I would vote against either form, for std only or for all modules.
>
> - **Not stable.** With a fallback, `log.format("x")` calls the module today. When the effect author adds an op `format`, the same line calls the handler, with no error at the call. §3c.4 rejects inherent methods for this same reason.
> - **It breaks the capability reading.** `h.op()` would no longer mean "a handler answers this".
> - **It reverses** DECISIONS.md:559 and 583. A std-only version is the list of exceptions that line 586 forbids.
>
> ## Two side findings, the same under P1 and P2
>
> 1. **`! DB.Write` alone cannot use the block.** Line 2199 says that it requires `DB.Write`. But `enter` gives `Handler[DB ! DB]`, and the `with` charges that row. My `Kv` probe gave E0500: "this handler performs `Kv`... declares `Kv.Write`". The call needs `DB.Write`, and the `with` needs `DB`. `! DB.Read, DB.Write` should also do (5971); I did not run that.
> 2. **gen1 bug.** `with mock(), kv.transaction().unwrap() { }` panics with `unwrap called on Err: (null)`, although the nested form `with mock() { with ... }` works. A free fn in the second item fails the same way. §4.7 says that item 2 sees the handler of item 1. The spec's mock example has this shape. [...]

**DevOps:**

> **Q0:** yes, close it. Every example, a panic text and the W0610 text tell users to write `db.transaction()`, and the compiler rejects it.
>
> ## P1 (recommended): `transaction` is a derived op of `DB.Write`
>
> - `db.transaction()` in a fn that holds `DB.Write` is a handle call. The result type, `Transaction` and its `Scoped` impl do not change.
> - The body moves unchanged from the module fn into `effect Write`. It calls only `db.open_session`, which is in the same leaf, so E0557 does not fire.
> - The module fn `std.db.transaction` goes away. There is one spelling.
> - No resolution rule changes. The handle still wins, and `rand.shuffle` stays E0505.
>
> ```blink
> import std.db.{DB, DBError, Transaction}
>
> // in std.db, inside `effect DB { effect Write { ... } }`:
> //     fn transaction() -> Result[Transaction, DBError] {
> //         let s = db.open_session(None)?
> //         Ok(Transaction { session: s })
> //     }
>
> fn add(name: Str) -> Result[(), DBError] ! DB {
>     with db.transaction()? {              // OK: a handle op
>         db.exec(t"INSERT INTO users (name) VALUES ({name})")?
>         Ok(())
>     }
> }
>
> fn report() -> Result[(), DBError] ! DB.Read {
>     with db.transaction()? {              // error[E0500]: needs `DB.Write`
>         Ok(())
>     }
> }
>
> fn no_tx() -> Handler[DB] {
>     handler DB {
>         fn transaction() -> Result[Transaction, DBError] {   // OK: a clause for a derived op
>             Err(DBError.ExecError("no transactions here"))
>         }
>     }
> }
> ```
>
> `with no_tx() { add("ada") }` gives `Err(ExecError("no transactions here"))` at the `with` line of `add`. `import std.db.{transaction}` is an error, because the module has no such item.
>
> **Q2, may a handler override it?** Yes, by the rule for every derived op (§4.7.1). I add no "sealed op". Two behaviors follow:
>
> 1. A handler that omits `transaction` gets the body, which calls the innermost handler's `open_session`. A driver, a mock and the transaction's own handler therefore need no `transaction` clause. The transaction's handler must **not** forward one: `default.transaction()` there would ask the outer driver for a second top session, not a savepoint.
> 2. A wrapper that implements `transaction` with `default.transaction()` skips its own `open_session` clause but still gets the `close_session` call. It also sees only the outer transaction, not the nested ones. A handler that logs or counts sessions should implement `open_session` and `close_session`.
>
> **What I ran.** I built the same shape with a user effect on `build/gen1` (`Store.Write.transaction()` derived, returning a type with a `BlockHandler` impl, the current name of `Scoped`).
>
> - It compiles and runs today: the outer block prints `BEGIN`, and a nested block prints `SAVEPOINT`.
> - The wrapper in item 2 printed `wrap transaction` once and `wrap close` twice, and never printed `wrap open`.
> - A handler that returns `Err` from `transaction` works.
>
> I did not run it on `std.db` itself. The shape needs no new compiler feature.
>
> **Tradeoffs from my seat**
>
> - Errors: a `! DB.Read` fn gets E0500 with the fix "add effect `DB.Write`". Today it gets E0505, "not an operation of effect `DB`", which sends the user the wrong way.
> - LSP: `db.` completes `transaction` from the effect declaration, and go-to-definition reaches that declaration, as §3c.4 promises.
> - Mocks: a misspelled clause is E0549 and a wrong header is E0548. Both exist.
> - `blink fmt`: no change.
> - Docs: the tables at lines 204 and 525 become true. The listing of `effect DB` gains one op.
> - Cost: `DB` has one more op that a handler can override, with the uneven open/close of item 2.
> - Cost: `import std.db.{transaction}` breaks. It is not on main yet, so no user code breaks.
>
> ## P2 (fallback): keep the module fn, and write `transaction()`
>
> ```blink
> import std.db.{DB, DBError, transaction}
>
> fn add(name: Str) -> Result[(), DBError] ! DB {
>     with transaction()? {                 // OK: the module fn
>         db.exec(t"INSERT INTO users (name) VALUES ({name})")?
>         Ok(())
>     }
> }
>
> fn wrong() -> Result[(), DBError] ! DB {
>     with db.transaction()? {              // error[E0505]
>         Ok(())
>     }
> }
> ```
>
> - This matches `shuffle`, and no handler can replace `transaction`. A handler can still replace `open_session`, so that protects little.
> - The E0505 must carry the §4.4.7 help and its fix: add `transaction` by selective import and call `transaction()`. In my probe, gen1 printed the E0505 with no help and no fix.
> - Every example, both tables, the panic text, the W0610 text and `llms-full.md` change.
> - Users type `db.` and look for `transaction`. They will hit this error often.
> - `db.begin()` is on the handle and panics on a driver with "use `with db.transaction()? { }`". Under P2 the bad call completes in the editor and the good one does not.
>
> ## Rejected: the handle falls back to the module
>
> A rule such as "if the effect has no op of that name, try the module" makes `db.transaction()` compile with no new op. I vote against it, for `std.db` alone or for all modules.
>
> - `db.x` would then be a handle op or a module fn, and the reader cannot see which. A mock would silently not intercept the second kind.
> - It reverses the decided rule (DECISIONS.md:559), and `rand` would still fail, because its module is `random`.
> - For a user effect, a new op would silently take over calls that went to a module fn.
> - A misspelled op would search two places, so E0505 would have to list two sets of names.
>
> ## Cross-language
>
> Go `db.Begin()` and JDBC `conn.setAutoCommit(false)` put the transaction on the database object. P1 keeps that habit.
>
> **Ranking:** P1, then P2.

**AI/ML:**

> ## P1 (recommended): `transaction` is a derived op of `DB.Write`; the module fn goes away
>
> **Behavior**
>
> - `effect DB.Write` declares `transaction() -> Result[Transaction, DBError]` with a body: call `db.open_session(None)?`, wrap the session in a `Transaction`. This is the body of today's module fn, moved.
> - `db.transaction()` is a normal handle call. It compiles wherever `db.exec(...)` compiles: a fn with `! DB` or `! DB.Write`, `main`, a test block, a `with` that installs a `DB` handler.
> - In a fn with only `! DB.Read`, it is the same error that `db.exec` gives there: `UndeclaredEffect`, with the fix "add effect `DB.Write`".
> - `std.db` has no free fn `transaction`. `import std.db.{transaction}` and a bare `transaction()` are the usual unknown-name errors. There is one spelling.
> - A handler may implement `transaction`, as it may implement any derived op.
> - The handler that a `Transaction` installs must **omit** `transaction`. The derived body then runs at the call site, its `open_session` reaches that handler, and the nested block is a savepoint. A clause that forwards with `default.transaction()` would skip the savepoint and ask the driver for a second connection.
> - E0505 for `rand.shuffle` and `log.format` does not change. No resolution rule changes.
>
> ```blink
> import std.db.{DBError, Transaction}
>
> fn save(name: Str) -> Result[(), DBError] ! DB.Write {
>     with db.transaction()? {                     // OK: op of DB.Write, no extra import
>         db.exec(t"INSERT INTO users (name) VALUES ({name})")?
>         with db.transaction()? {                 // OK: savepoint, through the outer block's handler
>             db.exec(t"INSERT INTO log (msg) VALUES ({name})")?
>         }
>     }
>     Ok(())
> }
>
> fn peek() -> Result[(), DBError] ! DB.Read {
>     let _ = db.transaction()?                    // error[UndeclaredEffect]: needs DB.Write
>     Ok(())
> }
>
> // A test can make BEGIN fail with one clause.
> fn no_begin() -> Handler[DB ! DB] {
>     handler DB {
>         fn transaction() -> Result[Transaction, DBError] {
>             Err(DBError.ConnectionError("down"))
>         }
>     }
> }
>
> test "save reports a failed begin" {
>     with no_begin() {
>         assert(save("ann").is_err())             // P1 only: under P2 or P3 this clause is not an op
>     }
> }
> ```
>
> **Answers.** Q0: yes. Q1: a handle call. Q2: an op of `DB.Write`; a handler may override it. Q3 and Q4: they do not arise.
>
> **Checked**
>
> - The derived body performs only `DB.Write`, so E0557 does not fire.
> - I ran a user effect of the same shape on the gen1 build: a derived op that returns a struct made from another op. The nested call reached the inner handler. A handler that overrode the op answered with its own `Err`. The probe installed the inner handler by hand, because gen1 has no `Scoped` yet. I did not test `std.db` itself.
> - gen1 gives `UndeclaredEffect` for `db.exec` in a `! DB.Read` fn. I did not run the examples above.
>
> **Tradeoffs from my seat**
>
> - *Learnability:* zero new rules. The model already needs "`db.x` in a `! DB` fn is an op of `DB`". The tables at lines 204 and 525 already say that `transaction` is one. Only the listing and line 2494 change.
> - *Generability:* every example, the driver panic text and the W0610 text write `db.transaction()?`. A model copies what it sees. P1 keeps that text true, and the two tables too (P3 keeps the examples but not the tables).
> - *Tokens:* no import and no alias at the call site.
> - *Debuggability:* completion and the op list of `DB` show `transaction`.
> - *Cost:* `effect DB` and `Transaction` now refer to each other, in one module.
> - *Risk:* a wrapper handler can override `transaction` and forward it badly. The session ops have the same risk today: a wrapper that omits `open_session` runs its body, whose `db.begin()` panics on a driver. P1 adds no new kind of failure.
>
> **Also fix:** `llms-full.md:487` and `llms-topics.md:583` write `with db.transaction() {` with no `?`. That does not match the decided `Result` return. Models read these files first.
>
> ## P2 (fallback): it stays a module fn, and the examples call it bare
>
> `db.transaction()` in a `! DB` fn stays E0505. The error must have the machine-applicable fix from §4.4.7. My gen1 probe printed E0505 with no help and no fix.
>
> ```blink
> import std.db.{DBError, transaction}
>
> fn save(name: Str) -> Result[(), DBError] ! DB.Write {
>     with transaction()? {                        // the only spelling
>         db.exec(t"INSERT INTO users (name) VALUES ({name})")?
>     }
>     Ok(())
> }
> ```
>
> - *For:* no resolution rule changes, and `rand.shuffle` is the precedent.
> - *Against:* `db.begin()`, `db.commit()` and `db.open_session()` are ops, but the one that users should prefer is not. A model will write `db.transaction()` first, and then pay for an error and a repair. The wrong neighbor, `db.begin()`, compiles and panics on a driver. All examples and the panic text must change.
> - The precedent is weak. `shuffle` is a pure algorithm over `rand.int`. `transaction` acquires a session from the handler.
>
> ## P3 (I oppose): the module fn wins over the handle when the effect has no such op
>
> - It reverses "the handle hides the qualifier" (§4.12, §3c.4).
> - If it is general, `log.format("x")` compiles too, and a new op in an effect silently takes over a call that used to reach a module fn. If it is only for std, it is an exception that a model must memorize.
> - Its meaning would also depend on the file's imports: the MVCE imports `std.db.{DB}`, which binds the qualifier `db` only as a side effect.
>
> ## Cross-language note
>
> From memory, not checked: Go `db.Begin()`, SQLAlchemy `session.begin()` and Ecto `Repo.transaction` hang the transaction on the database object, so a model's prior is `db.transaction()`.

**Minimalism:**

> **Q0: do something.** The spec contradicts itself: two tables call `db.transaction()` a handle op, and the listing
> declares a module fn. One must change. The smallest change adds no rule.
>
> ## Proposal 1 (preferred): `transaction` is a derived op of `DB.Write`. The module fn goes away.
>
> One declaration moves; its body stays the same. Every example, the panic text and both tables become true as written.
>
> ```blink
> import std.db.{DB, DBError}
>
> // in std.db:
> //   effect DB { effect Write {
> //       fn transaction() -> Result[Transaction, DBError] {
> //           let s = db.open_session(None)?
> //           Ok(Transaction { session: s })
> //       }
> //   } }
>
> fn save() -> Result[(), DBError] ! DB {
>     with db.transaction()? {              // OK: the op of the handle (E0505 today)
>         db.exec(t"INSERT INTO t VALUES (1)")?
>         with db.transaction()? {          // OK: a savepoint
>             db.exec(t"INSERT INTO t VALUES (2)")?
>         }
>         Ok(())
>     }
> }
>
> fn no_row() {
>     let _ = db.transaction()              // an error, as `db.exec(...)` is here: no `DB` in the row
> }
> ```
>
> **Q1.** A handle call. Handle-wins has no exception.
>
> **Q2.** An op of `DB.Write`: its body performs only `DB.Write`, so E0557 does not fire.
> - A handler may override it, as it may any derived op. I would not add a "cannot override" kind of op: that is a new
>   concept for one name. A mock can use the override to test a failure:
>
> ```blink
> fn full_pool() -> Handler[DB ! DB] {
>     handler DB {
>         fn transaction() -> Result[Transaction, DBError] { Err(DBError.PoolTimeout("test")) }
>     }
> }
> ```
>
> - Handlers that omit it need no change. Its body calls `db.open_session(None)`, which reaches the innermost handler.
>   So drivers, and mocks with only the old ops, work as decided.
> - The handler inside a transaction (`tx_handler`) must **omit** `transaction`. Then the body runs at the call site,
>   reaches the `open_session` clause of `tx_handler`, and opens a savepoint. If it forwarded with
>   `default.transaction()`, the body would run against the outer handler and ask for a second connection. With a pool of
>   size 1 that ends in `PoolTimeout`. (Read from §4.7.1, not run.) `tx_handler` must forward the session forms, so the copied pattern is wrong here. A nested test must
>   cover it.
>
> **Q3, Q4.** Do not arise. User effects can already do the same thing with a derived op.
>
> **What I checked.** With gen1, I ran a user effect whose derived op `tx` calls the primitive `open` and returns a
> struct. The inner handler overrides `open` and omits `tx`. Output: `BEGIN`, then `SAVEPOINT under 0`. So the
> mechanism works today. I did not test it in `std.db`, and I
> installed the handlers by hand, because this gen1 has no `Scoped`.
>
> **Tradeoffs**
> - For: no new rule, name or error code. One `pub fn` becomes one op, so the surface stays level.
> - For: one spelling. `import std.db.{transaction}` stops working, so there is no second way to write it.
> - Against: `DB` gets one more op, and it is sugar over `open_session`. I usually prefer a
>   free fn for sugar. Here the free fn costs more: see Proposal 2.
> - Against: an override can return a `Transaction` that does not match its session. That risk is not new:
>   `Transaction` is a plain `pub type` with a public field, so any code can build one today. Whether it should be
>   `pub opaque type` is a separate question.
>
> **Why this is not `rand.shuffle`.** I would keep `shuffle` a free fn. It is a generic algorithm over a list that
> happens to draw numbers. `transaction` acts on the resource behind the handle, and its result works only with the
> handler that made its session. It is a DB operation as `db.begin()` is.
>
> ## Proposal 2 (acceptable fallback): keep the module fn and rewrite the examples
>
> No compiler change and no new op. `db.transaction()` in a `! DB` fn stays E0505, with the fix of §4.4.7.
>
> ```blink
> import std.db.{DB, DBError, transaction}
>
> fn save() -> Result[(), DBError] ! DB {
>     with transaction()? {                 // OK
>         db.exec(t"INSERT INTO t VALUES (1)")?
>         Ok(())
>     }
> }
>
> fn wrong() -> Result[(), DBError] ! DB {
>     with db.transaction()? { Ok(()) }     // error[E0505], fix: import std.db.{transaction}, call transaction()
> }
> ```
>
> **Tradeoffs**
> - For: the smallest effect declaration, and `transaction` can never be overridden.
> - Against: every function that can use a transaction must hold `DB`, so the handle hides the qualifier exactly where the
>   call is legal. `db.transaction()`, the natural spelling, would always be an error.
> - Against: it changes dozens of spec lines, the panic text, both tables and the spelling decided 6-0.
> - Against: `begin`, `commit` and `rollback` are on the handle and the recommended form is not. That steers users to
>   the wrong one.
>
> ## Rejected
>
> - **A module fn wins, or is a fallback when the handle has no such op.** This makes `db.x` mean two things in one function,
>   and adding an op to an effect would silently change what existing calls mean. It also reopens
>   `rand.shuffle`.
> - **A special case for `std.db`.** The spec says "no list of exceptions". Keep it so.
> - **Both an op and a `pub fn`.** Two spellings for one thing.
>
> ## Cross-language note
>
> Go has `db.Begin()` as a method on the same object as `db.Exec()`, and Python's `sqlite3` puts `commit` on the connection.
> Proposal 1 matches that with a mechanism Blink already has.

#### Phase B — Debate

Skipped: two options, no variations.

#### Phase C — Final vote

**Q1: What is `db.transaction()` in a fn that declares `DB`?** A: a derived op of `DB.Write`. B: `transaction` stays a module fn, called bare. (6-0 for A)

- **Systems:** A — "The call compiles to one indirect call through the handler struct, like every other `db.*` op, and costs two words per `DB` handler. That is nothing beside a `BEGIN`. No resolution rule changes, so a reader knows that each `db.x` is a dispatch that a handler can answer. In my gen1 model, a nested call with the op omitted opened a savepoint, as §4.4.4 requires." Concern: "If the block's handler forwards `transaction` with `default.transaction()`, a nested block runs a second `BEGIN` on a second connection, and on a pool of size 1 it waits until `PoolTimeout`; a test must cover this."
- **Web/Scripting:** A — "A user types `db.` and finds `transaction` next to `exec` and `begin`, with nothing to import. The examples, both tables and the panic text are then correct as written, and no resolution rule changes. If the row lacks `DB.Write`, the user gets E0500 with a fix they can act on. Under B, users must learn that `begin` is on `db` and `transaction` is not, and nothing in the names tells them why." Concern: "A handler can intercept both `transaction` and `open_session`, and a wrapper outside a block that overrides `transaction` does not see the nested calls, so an author who counts or logs transactions there gets too few."
- **PLT:** A — "A puts the op in the effect signature, so `db.transaction()` has one typing rule, the same as every other handle op. The body performs only `open_session`, which is in the same leaf, so it meets E0557. Nesting follows from the existing rule for an omitted derived op: the body runs at the call site and reaches the block's `open_session`. B is also sound, but it makes the main DB form the exception to "`db.` means the handle"." Concern: "If the handler of a transaction block ever gets a clause `fn transaction() { default.transaction() }`, like its other forwarding clauses, a nested call asks for a second connection instead of a savepoint, so a test must cover the nested case."
- **DevOps:** A — "The text that users type first, `db.transaction()`, compiles, and the LSP finds it on the handle beside `begin` and `exec`. A `! DB.Read` fn gets E0500 with a fix that adds `DB.Write`, not an E0505 that says the op does not exist. No resolution rule changes, and my probe of the same shape with a user effect already runs on gen1. Option B makes the most common first attempt an error and relies on a fix that gen1 does not print today." Concern: "A wrapper that implements `transaction` with `default.transaction()` skips its own `open_session` clause but still gets `close_session`, and no diagnostic tells its author."
- **AI/ML:** A — "A adds no rule: `db.x` in a `! DB` fn is an op of `DB`, and `transaction` follows that like `exec` and `begin`. The two tables, the examples and the panic text already teach `db.transaction()?`, so a model that copies the spec writes correct code on the first try. Under B, the most likely spelling is an error, and its neighbor `db.begin()` compiles but panics on a driver. A also needs no extra import at each use." Concern: "A handler that forwards with `default.transaction()` can open the session on the outer handler and skip its own `open_session`, so the spec must show that the handler of a transaction block omits the clause."
- **Minimalism:** A — "One declaration moves, and no rule, exception or error code is added. The examples, both tables and the panic text become true as they are. Option B keeps the effect one op smaller, but it makes the natural spelling an error in every fn that declares `DB`, and it puts `begin` on the handle while the recommended form is not there." Concern: "A transaction handler that forwards `transaction` with `default.transaction()`, by copying its session-form clauses, would ask for a second connection instead of a savepoint, so a nested test on a pool of size 1 must cover it."

**Q2: Can code outside `std.db` build a `Transaction` from a `Session`, or read its session?** A: no, `pub opaque type`. B: yes, a plain `pub type`. (6-0 for A)

- **Systems:** A — "A `Transaction` owns a duty: its `exit` closes the session. If any code can build one from any `Session`, two values can close one session, or `exit` can close a session that the block did not open. Opaque removes the struct-literal route at compile time, with no change to layout or run-time cost. A mock loses nothing it needs, because it controls the session through `open_session`." Concern: "Opaque is not full protection: a `Transaction` can still be copied and used in two `with` blocks, and code can still call `db.close_session` directly, so drivers must still reject an ended slot."
- **Web/Scripting:** A — "An application developer gets a `Transaction` from `db.transaction()` and puts it in a `with`; they need neither the field nor the constructor. With a public field, code can build a second `Transaction` on one session, and that session then gets closed twice. A mock that wants its own session implements `open_session`, and one that wants a failure returns `Err` from `transaction`, so the common test cases still work. It is also easier to open the type later than to close it after users read the field." Concern: "A mock author who writes `Transaction { session: s }` in a `transaction` clause gets E1003, and that error alone does not tell them to implement `open_session`."
- **PLT:** A — "`Transaction` has an invariant: its session came from `open_session`, and its `exit` closes that session. §2.12.2 (02_syntax.md:1545) says that a type with an invariant to protect is a `pub opaque type`. With B, `forge(s)` can make a second `Transaction` for a session that is still open, and the first block to end closes the session under the other. Q1 A lets handlers return a `Transaction`, so this matters more now, and a mock loses nothing that it cannot do in `open_session`." Concern: "Opaque stops forging, but it does not make the value single-use: code that enters one `Transaction` twice still closes its session twice, so nobody should read A as a proof of "exactly one close"."
- **DevOps:** A — "A forged `Transaction` can hold a session that has ended or that another handler owns, and the user then sees "transaction has ended" at some later `db.exec`, far from the cause. With an opaque type, the mistake is E1003 at the line that builds the value. It also keeps `session` out of completion on a `Transaction`, and the field can change later without a break. A mock loses nothing it needs, because it can implement `open_session`." Concern: "The E1003 help names a public constructor of the type (§2, *Diagnostic*), and `Transaction` has none, so without help that names `db.transaction()` and the `open_session` clause, the author of a mock is stuck."
- **AI/ML:** A — "With a plain type there are two ways to get a `Transaction`: call the op, or build the struct from a `Session`. The second compiles, but it can close one session twice or commit a session that another block owns, and no error points at the cause. With an opaque type there is one way, and a wrong guess fails at compile time. A mock loses little, because `open_session` already covers that need. Before 1.0 it is also the cheaper default: opening the type later breaks no code, but closing it later does." Concern: "A driver package that wants its own way to start a transaction, such as one with an isolation level, cannot return a `Transaction` and would have to write its own `Scoped` type and handler."
- **Minimalism:** A — "`opaque` is a feature that Blink already has, and here it makes the public surface smaller: a program needs only `with db.transaction()?`, never the `session` field. `Row` in `std.db` is opaque in the same way. No spec example that I read builds a `Transaction` outside `std.db`. Before 1.0 it is cheap to close the type now, and opening it later breaks nobody, while the reverse breaks code." Concern: "Code that opens a session by hand with `db.open_session` cannot wrap it in a `Transaction`, so it must call `db.close_session` itself on every path."

#### Writer choices

- The panel's advice was that a handler that must see each session implements `open_session` and `close_session`. A probe on gen1 with a user effect of the same shape showed that this is not enough. A wrapper that omits `exec_on` runs the derived body, and the statement reaches the driver outside the transaction. This follows from §4.7.1 *Derived operations*. The spec example therefore forwards all seven session ops.
- A selective import of `transaction` from `std.db` is E1023, the code for a name that a module does not declare.

### Final Spec

```blink pending
effect DB {
    effect Write {
        // the other ops: §4.4.4 and §4.4.10
        fn transaction() -> Result[Transaction, DBError] {
            let s = db.open_session(None)?
            Ok(Transaction { session: s })
        }
    }
}

pub opaque type Transaction {
    session: Session
}
```

- `db.transaction()` is a handle call. The module fn `std.db.transaction` is gone, so there is one spelling (Q1).
- No resolution rule changes. The handle still hides a module of the same name, and `rand.shuffle(xs)` stays E0505.
- A handler may implement `transaction`. A driver, a mock and the handler of a transaction block omit it.
- The handler of a transaction block must not forward it: a nested block is a savepoint, not a second connection.
- `Transaction` is opaque: only `std.db` builds one (Q2). This replaces the plain `pub type Transaction` in the §4.4.4 text of [DB Tasks and Transactions](db-tasks-and-transactions.md). The votes there do not change.
