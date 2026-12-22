[< All Decisions](../DECISIONS.md)

# Receive with a Time Limit — Design Rationale

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds. The question: can a task wait on a `Channel` with a time limit, what does the wait return when the limit ends, which effects does it need, and which limit must a database driver put on the wait for a free connection? A second question came up while the text was written: which module declares the result type.

#### Phase A — Independent proposals

- **Systems:** (an enum `Received[T]`, row `! Async, Time.Sleep`, pool limit 10 s, keyword `wait`) "Today a limit costs one extra task, one foreign-wait place, and a scope that stays open until the sleep ends. The runtime can do the same work with one timer entry per wait." ... "A wait of zero is not the `try_recv` that the panel rejected. It checks and takes in one step, so nothing races between the two." ... "I reject `Option[T]`. In `accept_timeout`, `None` means the time ran out. In `recv`, `None` means closed. One shape cannot carry both."
- **Web/Scripting:** (an enum `Received[T]`, row `! Async`, 10 s, `pool_timeout`) ""Pool full gives 503" is the common server case, and Blink cannot write it today." ... "Code that computes `limit.sub(used)` goes below zero in normal use, so a panic there would be a rare production crash." ... "With `Time.Sleep`, a pool author would add `Time.Sleep` to the handler type, and every program that installs the pool would carry it."
- **PLT:** (an enum `TimedRecv[T]`, row `! Async`, 30 s, `wait`) "With `Time.Sleep` in the row, `with mock_clock(..)` would discharge the effect, and the call would still wait in real time. The row would then promise a control that does not exist." ... "The deadlock rule says "no event can wake any task". A limit is such an event." ... "The limit is per wait, not per request. A handler with three ops can wait three times."
- **DevOps:** (an enum `Received[T]`, row `! Async`, 10 s, `pool_wait`) "Today a pool of 1 can hang in a server with no panic and no log line. A wait that ends with a named result gives the operator something to read." ... "One pattern with two opposite meanings compiles in both places, so no diagnostic can catch the mix-up."
- **AI/ML:** (`Result[T, RecvError]` with `Timeout` and `Closed`, row `! Async`, 30 s, `wait`) "Without this call, a model asked for a receive with a limit will write a task that sleeps and then sends or closes. It looks right, but the scope stays open until the sleep ends." ... "The wrong guess compiles. It either ends a worker at its first quiet period or loops for ever on a closed channel."
- **Minimalism:** (`Result[T?, ()]`, row `! Async`, 30 s, `pool_timeout`, and zero means "fail at once") "I tried to reject this, and I could not." ... "A helper task that does the `recv` can take a value after the caller has given up. That value is lost. In a pool, a lost value is a lost connection." ... "The runtime must end the wait and leave the value in the channel in one step. That is a primitive, so I vote yes."

All six proposed a new method `recv_timeout(wait: Duration)`, left `recv()` as it is, and put no limit on `send`, `h.await` or the scope exit.

#### Phase B — Debate highlights

- **Systems:** "**Q2: I change to `! Async`.** PLT's point decides it." ... "My point was that `Async` alone hides a sleep. That is true, but `recv()` with the same row can already wait for ever."
- **Systems:** "**Q3b: I change to `pool_timeout`.** At `connect(url, wait: Duration.seconds(5))`, a reader takes `wait` for the time to open the connection."
- **Systems, on a pool that closes:** "§4.7.2 already says that a driver's `exit()` does not close its channels, because a holder that gives its connection back would panic in `send`."
- **Web/Scripting:** "**Q3a: 10 s.** DevOps and Systems gave a better reason than mine: `drain` is 20 s, so a waiting request can still answer 503 before a shutdown ends."
- **Web/Scripting:** "A plain change to `let _ = free.recv_timeout(limit)` compiles, ignores `TimedOut`, and runs the op without holding the connection."
- **PLT:** "**1a: `Received[T]`.** I drop `TimedRecv`. The shorter name says the same thing."
- **PLT:** "`Async` has no handler, so its entry cannot be discharged. It already permits a wait with no end, so a limit adds no blocking power."
- **PLT:** "My 30 s had only custom behind it."
- **PLT, on a pool that closes:** "If the pool's `exit()` calls `free.close()` while a session is open, the later `free.send(i)` in `close_session` panics."
- **DevOps:** "I drop `pool_wait`. Web is right: the name matches `DBError.PoolTimeout`, so a user who sees the error can guess the argument to change."
- **AI/ML:** "**Q1: I move to option 1, the three-variant enum.**" ... "With `Result`, reflex code such as `Err(_) =>`, `.unwrap()` or `.is_err()` compiles and merges "closed" with "timed out". With the enum, that code does not compile."
- **AI/ML:** "**Q3a: 10 s. I move from 30 s.**"
- **Minimalism:** "**Q1: I move to Option 1, the enum.** `Ok(None)` means "time ran out" in `accept_timeout` and would mean "closed" here. I rejected two shapes for that kind of conflict and kept it in my own."
- **Minimalism:** "My 30 s only copied other libraries."
- **Minimalism:** "I move. A user who writes 0 to mean "no limit" would, under my rule, see errors only when the pool is full."

#### Phase C — Final vote

- **Q0: add `ch.recv_timeout(wait)` with the common rules (A 6-0)**
  - **Systems:** A. "The workaround today costs a task and a foreign-wait place for each wait, and it keeps the scope open until the sleep ends. This call costs one timer entry. As a Blink wait it takes no foreign-wait place, so tasks that wait for a pool cannot block the queries that would free a connection. A call that ends at its limit takes no value, so a pool never loses a connection." Concern: "A loop that calls `recv_timeout` for ever hides a deadlock that `recv()` would report."
  - **Web/Scripting:** A. ""Pool full gives 503" is a common server need, and Blink cannot write it today. The workaround costs a second task and holds the scope open. The rules are the ones a JS or Python developer would guess: a ready value wins, a timeout loses nothing, and zero means "check now"." Concern: "A test author will expect `mc.advance` to end the wait, so the docs must show a test with a short limit."
  - **PLT:** A. "A library cannot end the wait and leave the value in the channel in one step, so this must be a primitive. The order value, closed, time limit gives each state of the channel one answer. The deadlock rule stays true as written, because the limit is an event that can wake a task." Concern: "A loop that calls `recv_timeout` for ever hides a deadlock that `recv` would report."
  - **DevOps:** A. "Today a pool of 1 can hang in a server with no panic and no log line. A user cannot build this wait without a timer task that holds the scope open. The common rules leave no unnamed outcome: each wait ends with a value, "closed", "timed out" or a stop." Concern: "A loop that calls `recv_timeout` for ever hides a deadlock that `recv()` would report, and no diagnostic points at the loop."
  - **AI/ML:** A. "Without this call, a model writes a task that sleeps and then sends or closes, and that task holds its scope open. One method with one rule for choosing ("need a limit, call `recv_timeout`") replaces that code. The rules match `recv()` wherever they can, so there is little new to learn." Concern: "A model may write a loop that retries `recv_timeout` for ever, and that loop hides a deadlock that `recv()` would report."
  - **Minimalism:** A. "A library cannot build this. A helper task costs a foreign wait and holds its scope open, and a helper that does the `recv` can lose a value. One method with these rules closes a real hang. It adds no select and no limit on `send`, `await` or scope exit." Concern: "People will cite this method to ask for a `_timeout` form of every other wait, and each request must bring its own evidence."

- **Q1: the result is `Received[T]` with `Value`, `Closed` and `TimedOut` (A 6-0)**
  - **Systems:** A. "Three outcomes get three names, and the `match` must cover each one. The result is a tag and a payload, with no allocation, so the clear shape has no extra run-time cost. Option C uses `Ok(None)` for "closed", and `accept_timeout` uses it for "time ran out", so swapped arms compile. Option B makes a normal close an error." Concern: "`let _ = free.recv_timeout(limit)` compiles and drops `TimedOut`, so a driver can go on without the connection (Web's trap)."
  - **Web/Scripting:** A. "Three outcomes get three plain names, and a `match` that forgets one does not compile. With C, `Ok(None)` means "closed" here and "time ran out" in `accept_timeout`, and swapped arms compile. With B, a normal close becomes an error, and `Err(_)` merges it with a timeout." Concern: "`?`, `??` and `.unwrap()` do not work on `Received`, so some users will ask why it is not a `Result`, and `let _ =` still hides a timeout."
  - **PLT:** A. "The call has three outcomes, and `Received[T]` has one constructor for each. A `match` that forgets one does not compile. In C, swapped `Ok(None)` and `Err(_)` arms type-check, and `accept_timeout` gives `Ok(None)` the opposite meaning. In B, a normal close becomes an `Err`, which `recv()` does not do." Concern: "A `_` arm still merges "closed" with "timed out", so the examples must name all three."
  - **DevOps:** A. "A `match` that forgets a case gets `NonExhaustiveMatch`, and the missing name says what was forgotten. Under C, `Ok(None)` means "closed" here and "time ran out" in `accept_timeout`, and swapped arms type-check. Under B, `?` passes a normal close up as a failure." Concern: "`let _ = free.recv_timeout(limit)` compiles and ignores `TimedOut`, so a driver could run an op without holding the connection; the driver example must match all three cases."
  - **AI/ML:** A. "Each ending has a name, and a match that forgets one does not compile. Reflex code such as `.unwrap()`, `?` and `Err(_)` cannot merge "closed" with "timed out". In C, `Ok(None)` means the opposite of what it means in `accept_timeout`, and swapped arms type-check." Concern: "A `_ =>` arm still merges the two endings, and `let _ = free.recv_timeout(d)` ignores a timeout, so the spec examples must match all three variants."
  - **Minimalism:** A. "I left C because its `Ok(None)` means "closed" and the `Ok(None)` of `accept_timeout` means "time ran out", and swapped arms compile. C also needs a named error type, so each option adds one type. Of the three, A is the easiest to read, and it does not turn a normal close into an error." Concern: "`Received` can grow methods such as `.unwrap()` or `.ok()` that merge "closed" and "timed out" again."

- **Q2: the row is `! Async` (A 6-0)**
  - **Systems:** A. "I proposed B and changed. With `Time.Sleep` in the row, `mock_clock` discharges the effect and the call still waits in real time. `recv()` can already wait for ever under `Async`, so a limit adds no new power to block." Concern: "A function with only `Async` in its row can now sleep for a chosen time, and `wait_any` still charges `Time.Sleep`, so the two calls disagree."
  - **Web/Scripting:** A. "`recv()` can already wait for ever under `Async`, so a limit adds nothing that the caller must be told about. `Time.Sleep` would suggest that `mock_clock` controls the wait, and it does not. It would also spread through the row of every program that installs a pool." Concern: "`wait_any` has `Time.Sleep` in its row for a similar wait, so users will ask why the two differ."
  - **PLT:** A. "No `Time` handler answers this wait. With `Time.Sleep` in the row, `with mock_clock(..)` would discharge the effect, and the call would still wait in real time. `Async` has no handler, so its entry always stays in the row. It already permits a wait with no end." Concern: "`wait_any` charges `Time.Sleep` for a similar wait, so the two rows disagree until someone looks at that one again."
  - **DevOps:** A. "`Time.Sleep` in the row would say that a `Time` handler answers the call, and none does. A test under `mock_clock` would discharge the effect and still wait in real time, with no diagnostic. `Async` already tells the reader that a call can wait, because `recv()` can wait for ever." Concern: "`wait_any` has `Time.Sleep` in its row and this call does not, so users will ask why two waits with a limit have different rows."
  - **AI/ML:** A. "`Async` already says that a call can wait, because `recv()` can wait for ever. `Time.Sleep` would teach that `mock_clock` controls this wait, and it does not. PLT's example shows the harm: the handler discharges the effect, and the call still waits in real time." Concern: "`wait_any` charges `Time.Sleep` for a similar wait, so a model that has seen it may add `Time.Sleep` here."
  - **Minimalism:** A. "`recv()` can already wait for ever under `Async`, so a limit adds no power that the row must show. With `Time.Sleep`, a `mock_clock` block would discharge the effect, and the call would still wait in real time. A also leaves the row of the pool handler as it is." Concern: "`wait_any` charges `Time.Sleep` for a similar wait, so the spec holds two patterns until someone settles that."

- **Q3a: the default pool limit is 10 s (A 6-0)**
  - **Systems:** A. "10 s is below the 20 s `drain`, so a request that waits when a drain starts can still answer 503. 30 s is not. The number is a judgment, not a measurement." Concern: "A SQLite write transaction that runs for more than 10 s now makes other tasks fail where they waited before."
  - **Web/Scripting:** A. "10 s is below the 20 s `drain`, so a request that waits when a drain starts can still answer 503. It is also more likely to end before a proxy gives up, so the user sees the real error. In development, a nested checkout on a pool of size 1 shows its error sooner." Concern: "A SQLite write transaction longer than 10 s now makes other tasks fail where they waited before."
  - **PLT:** A. "10 s is less than the 20 s `drain` of `ServerLimits`. So a request that waits when a drain starts can still answer 503. The argument for 30 s is only custom in other libraries." Concern: "The limit is for each wait, so a request with several waits can still pass the drain limit."
  - **DevOps:** A. "10 s is below the 20 s `drain` of `ServerLimits`, so a request that waits for the pool when a drain starts can still answer 503. It also reports the pool-of-1 mistake sooner. The number is a judgment, not a measurement." Concern: "A SQLite program with a write transaction longer than 10 s will see `PoolTimeout` in other tasks, where they waited before."
  - **AI/ML:** A. "10 s is under the 20 s `drain`, so a request that waits for the pool when a drain starts can still answer 503. That reason comes from the spec, and 30 s rests only on what other libraries do. One finite default in every driver matters more than the number." Concern: "A long SQLite write transaction now makes other tasks fail after 10 s, and the author may not expect it."
  - **Minimalism:** A. "10 s is less than the 20 s `drain` of `ServerLimits`, so a request that starts to wait when a drain starts can still answer 503. The 30 s default has only custom behind it." Concern: "A SQLite write transaction of more than 10 s now makes other tasks fail where they waited before."

- **Q3b: the keyword is `pool_timeout` (A 6-0)**
  - **Systems:** A. "At `connect`, `wait` reads as a limit on opening the connection, and `pool_timeout` matches `DBError.PoolTimeout`." Concern: "A reader can take `pool_timeout` for a limit on the whole query, and it limits only the wait for a connection."
  - **Web/Scripting:** A. "`connect(url, wait: d)` reads as "wait this long to connect", which is wrong, and `pool_timeout` matches the error `PoolTimeout`." Concern: "A user may read `pool_timeout` as a limit on the query or on the whole transaction."
  - **PLT:** A. "`wait` at `connect` reads as a limit on the connection to the server, and `pool_timeout` matches `PoolTimeout`." Concern: "A user may think that it also limits the query or the transaction."
  - **DevOps:** A. "The name matches `DBError.PoolTimeout`, so the error leads the user to the argument, while `wait` at `connect` reads as a limit on the connect itself." Concern: "A user of a one-connection driver such as SQLite may not think of it as a pool."
  - **AI/ML:** A. "`pool_timeout` matches `DBError.PoolTimeout`, so the error leads to the setting, and `wait` at `connect` reads as a limit on the connect itself." Concern: "No compiler check holds a driver package to this name, so a driver can drift from it."
  - **Minimalism:** A. "`connect(url, wait: d)` reads as a limit on the connect itself, and `pool_timeout` matches the error `PoolTimeout`." Concern: "For SQLite, a user may not know that one connection is a pool."

- **Q3c: zero or less is an `Err` at `connect` (A 6-0)**
  - **Systems:** A. "Zero at `connect` is a setting, and many users read it as "no limit". Under B, that mistake shows only when the pool is full, which is under load. Under A it shows at startup, and `ServerLimits` refuses zero in the same way." Concern: "A program that wants to fail at once must pass a small limit such as 1 ms, which is less direct."
  - **Web/Scripting:** A. "Some pools, such as node-postgres, use 0 for "no limit", and users will bring that habit with them. An `Err` at `connect` corrects them at startup. With B, they would see failures only under load. A program that wants to fail fast passes `Duration.ms(1)`." Concern: "Zero is legal in `recv_timeout` and an error at `connect`, so the text must name `pool_timeout` and say that there is no "off" value."
  - **PLT:** A. "In `recv_timeout`, zero comes from "time left" arithmetic, so it needs an answer. At `connect` it is a setting, and many users read a zero setting as "no limit". `ServerLimits` refuses zero for the same reason. A program that wants to fail fast can pass 1 ms." Concern: "Zero is legal in `recv_timeout` and an error at `connect`, so the text must say why."
  - **DevOps:** A. "Many tools use 0 for "no limit", and `ServerLimits` already refuses it. An error at startup that names `pool_timeout` is easy to diagnose. Under B, the same mistake shows only when the pool is full. A program that wants to fail fast can pass 1 ms." Concern: "Zero is legal in `recv_timeout` and an error at `connect`, so the error text must say that 0 does not mean "no limit"."
  - **AI/ML:** A. "Many tools use 0 for "no limit", and models will copy that habit. An `Err` at `connect` that names `pool_timeout` shows the mistake at startup. With B, the mistake shows only under load. `ServerLimits` already refuses zero." Concern: "Zero is legal in `recv_timeout` and an error at `connect`, so the text must say why the two differ."
  - **Minimalism:** A. "I proposed B, and I left it. At `connect` a zero is a setting, and many users write 0 to mean "no limit". Under B that mistake shows only when the pool is full; under A it shows at startup. A program that wants to fail fast passes 1 ms." Concern: "Zero is legal in `recv_timeout` and an error at `connect`, so users must learn two rules for zero."

- **Q3d: the `PoolTimeout` message holds the limit and the pool size, never the URL (A 6-0)**
  - **Systems:** A. "The limit and the pool size are the two numbers an operator can change, the text is built only when the limit ends, and a URL can hold a password." Concern: "The message does not say which task holds the connection, so the user must still find it."
  - **Web/Scripting:** A. "The limit and the pool size are the two settings that a user can change, "pool size 1" points at a nested checkout, and a URL can hold a password." Concern: "The compiler does not check this rule, so a driver package can miss it."
  - **PLT:** A. "The limit and the pool size are the two values that the program can change, and the URL can hold a password." Concern: "Programs may match on the message text, so only the facts in it should be fixed, not the words."
  - **DevOps:** A. "The limit and the pool size are the two numbers that an operator can change, and a URL in a log or a 503 body can leak a password." Concern: "The compiler does not check message text, so a driver can break this rule and nobody will see it until an incident."
  - **AI/ML:** A. "The limit and the pool size are the two facts that a reader or an agent needs to find the cause, and a URL can leak a password into logs." Concern: "Programs may start to parse the message for the two numbers."
  - **Minimalism:** A. "The two numbers are the ones a user can change, "pool size 1" points at a holder that waits on its own pool, and a URL can hold a password." Concern: "Programs may start to parse the message to get the numbers."

- **Q4: a driver does not close its channel when the pool closes (A 6-0)**
  - **Systems:** A. "It follows the convention that §4.7.2 already has: `exit()` leaves the channels open, so a holder that gives its connection back does not panic. Each wait still ends within its limit, and no checkout gets a usable connection of a closed pool. `PoolTimeout` is also true in the second case, because the limit did end. B needs one more rule for drivers, for a case that occurs only when a task outlives the `with` of its pool." Concern: "A waiter can wait up to the full limit on a pool that is already closed, and then get `PoolTimeout`, which a server maps to 503 as if a retry could help."
  - **Web/Scripting:** A. "It follows from what §4.7.2 already says: `exit()` does not close the channels, so a holder can give its connection back without a panic. Each waiter still ends with a named error at about its limit or sooner, and none gets a usable connection from a closed pool. B gives a clearer error, but it asks every driver author for extra shutdown code for a rare case." Concern: "A waiter can get `PoolTimeout` when the real cause is that the pool closed, which sends the user to the wrong setting."
  - **PLT:** A. "I change from B. §4.7.2 already says that `exit()` does not close the channels, and that rule removes the panic that I warned about. With the channel open, B needs a second way to wake a waiter, and no other rule needs one. Under A each wait still ends within its limit, no holder panics, and no op runs on a closed pool." Concern: "A waiter can get `PoolTimeout` when the real cause is that the pool closed, and a driver that forgets to put the connection back makes the next waiter wait for its full limit."
  - **DevOps:** A. "It follows the convention that §4.7.2 already states: `exit()` does not close the channels, so a holder that gives its connection back does not panic. Every waiter still ends within its limit, with a named error. B needs the driver to wake its waiters at close and also to guard each later `send`, which is easy to get wrong." Concern: "A waiter can get `PoolTimeout` for a pool that is already closed, and that message sends the operator to the pool size and not to the shutdown."
  - **AI/ML:** A. "I change from B. §4.7.2 already says that a driver's `exit()` does not close its channels, and A follows from that with no new rule. No holder panics, no waiter gets a closed connection, and each wait ends within its limit. A driver author, human or model, has one pattern to copy: a closed flag and an open channel." Concern: "When the holder keeps the connection past the limit, the waiter gets `PoolTimeout` for a pool that is closed, which points the reader at load and not at the shutdown."
  - **Minimalism:** A. "A follows the convention that §4.7.2 already has and adds no rule. The wait still ends within the limit, and no holder panics when it gives its connection back. B needs a wake at close and a safe return after close, which is more work in each driver for a rare case at shutdown." Concern: "A waiter that finds the pool closed must give the connection back, and a driver that forgets this makes the next waiter end in `PoolTimeout`, which names the wrong cause."

#### Phase D — The home of `Received[T]` (Q5)

The Phase A proposals put the name in scope with no import. The table of prelude names in §10.6 is closed, and `PanicInfo` (§2.20) followed that rule, so the moderator put a further question to the panel: where is `Received[T]` declared? All six answered that it is an ordinary `pub type` of a `std` module, that §10.6 does not change, and that a call and a `match` with bare variants need no import. They split on the module.

**Round 1 (2-2-1-1):** `std.channel` (Web, AI/ML), `std.concurrent` (PLT, DevOps), `std.concurrency` (Systems), `std.time` (Minimalism).

- **Systems:** "The rule that saves `panic("boom")` beside `std.panic` covers only a bare call, so it does not help here."
- **Web/Scripting:** "`std.channel` is the first place a JS or Python developer would look for a type that belongs to `Channel`."
- **PLT:** "I do not choose `std.channel` first because its import binds the qualifier `channel`, and `channel.new` has the form `q.y`"
- **DevOps:** "The import could then break `channel.new`, or it needs a special rule."
- **AI/ML:** "State it for each name in the list of §4.4 *Compiler-known names that are not handles*, not for `channel` only."
- **Minimalism:** "A caller that builds the limit already imports `std.time`, so this home costs no new module and no new import line."

**Debate.** A fact from the compiler went to the panel: a package can have its own `src/channel.bl` today, the spec does not say what `channel.new(..)` means in a file that imports it, and the compiler keeps the built-in form.

- **Systems:** "But a package with `src/channel.bl` raises the same question today, and no `std` name avoids it." ... "Once the rule exists, my objection is gone, and `std.channel` is the name a user tries first."
- **Web/Scripting:** "The rule is not a cost of `std.channel`. The compiler already gives the built-in form in that case, so the spec would state what happens now."
- **PLT:** "I avoided `std.channel` so that the spec would need no rule for `channel.new`. The facts show that it needs one in any case."
- **DevOps:** "`concurrent` and `concurrency` are easy to mix up, and each wrong guess is an import error."
- **AI/ML:** "`std.concurrency` and `std.concurrent` are two spellings of one idea, and this panel split between them. A model will mix them too."
- **Minimalism:** "The rule is needed whatever we choose here, so it is not a cost of `std.channel`."

**Final vote: `std.channel`, with the rule for the names of §4.4 (6-0)**

- **Systems:** "`std.channel` is the module a user tries first for a type that `Channel` returns. The rule is needed in any case, because a user package with `src/channel.bl` binds the same qualifier today. The list of forms is closed, so the compiler picks the built-in form or the module at compile time, from the name alone. The type and the call have no added run-time cost under any option, so the name and the rule decide." Concern: "`channel.x` can mean the built-in form or a module item in one file, so a user module with its own `pub fn new` can get the built-in `channel.new` without a warning."
- **Web/Scripting:** "The method is on `Channel`, so `std.channel` is the module that a JS or Python developer tries first. The spec needs the rule for `channel.new` in any case, because a package can have its own `src/channel.bl` today. The rule states what the compiler does now in that case, so existing code does not change. The most common use, a `match` on the call, needs no import of `Received` at all." Concern: "A user whose own module `channel` has a `pub fn new` can call `channel.new(..)` and get the built-in form, so the docs must show the alias."
- **PLT:** "The spec needs the rule under every option, because a package can have its own module `channel` today. The rule is narrow: it fixes the meaning of a listed call form, and it leaves every other use of the qualifier alone. With the rule, `std.channel` has no conflict with `channel.new`, and it is the name that matches the type." Concern: "The example `channel.Received` in the rule must change, because a type behind a module qualifier is `ModuleQualifiedType` (E1007, §10.1), so the text should use a function of a user module, such as `channel.drain(..)`, instead."
- **DevOps:** "A user who sees `Received` on hover looks for it near `Channel`, so `std.channel` is the first guess, and a right first guess needs no diagnostic. The clash with `channel.new` exists today for a user module named `channel`, so the spec needs this rule whatever home we pick. The rule covers every name in the §4.4 list, and it matches what the compiler already does for `channel.new`. The alias gives a user module with its own `new` a clear way out." Concern: "A user module `channel` with a `pub fn new` is hidden with no message at `channel.new(..)`, so the user may get a confusing type error there unless a note names the hidden function and the alias."
- **AI/ML:** "`recv_timeout` is a method of `Channel`, so `std.channel` is the module that a model or a user guesses first. The rule for `channel.new` answers a question that a user module `channel` raises today, so it is useful whichever module holds the type. It is one rule for the whole §4.4 list, not an exception for one name. `std.concurrency` and `std.concurrent` are easy to mix up, and `std.time` and `std.task` do not tell a reader that they hold a channel result." Concern: "In a file with this import, `channel.new` is the built-in form and `channel.Received` is the module's type, so the spec needs one example that shows both."
- **Minimalism:** "The rule for `channel.new` fills a gap that a user module named `channel` has today, so it is not a cost of this home. It covers the whole closed list of §4.4 in one statement. With that settled, `std.channel` is the module a reader tries first for a type that belongs to `Channel`. The common `match` needs no import of the type in any option, so the choice is only about where a reader looks." Concern: "`channel.new` and `channel.Received` look alike but resolve in two ways, and a user module `channel` with its own `pub fn new` gets the built-in form unless it is imported with an alias."

**Writer's note on PLT's concern.** §10.1 allows a type behind a module qualifier (`auth.Token`), so `channel.Received[Int]` is legal as a type. E1007 is for a variant behind a qualifier, `channel.Received.Value(7)` (§3.5). The example in §4.4 shows both, and it also shows a function of a user module, as PLT asked.

### Final Spec

```blink fragment
// std.channel
@derive(Eq, Clone, Debug)
pub type Received[T] {
    Value(T)
    Closed
    TimedOut
}

// ch.recv_timeout(wait: Duration) -> Received[T] ! Async
match ch.recv_timeout(Duration.ms(50)) {
    Value(v) => io.println("got {v}")
    Closed => io.println("closed")
    TimedOut => io.println("timed out")
}
```

- The order of the answers is a value, then `Closed`, then `TimedOut`. A call that returns `TimedOut` took no value, and never returns early (Q0).
- A `wait` of zero or less checks once and does not wait. `ch.close()` wakes each task that waits on an empty channel. A stop ends the wait with no result and takes no value (Q0).
- The call is a Blink wait. It takes no foreign-wait place, and the runtime reports no deadlock while a task is in it. The clock is the real monotonic clock, and `mock_clock` does not change the wait (Q0).
- `recv()` does not change. `send`, `h.await` and a scope exit get no limit, and there is no select (Q0).
- `Received[T]` has no methods, so `?`, `??` and `.unwrap()` on it do not compile (Q1). The row is `! Async` (Q2).
- Every database driver has a finite limit on each wait for a free connection. The keyword of `connect` is `pool_timeout`, and the default is 10 s. Zero or less is an `Err(DBError.ConnectionError(..))` that names the keyword. No value means "no limit" (Q3a-Q3c).
- The `DBError.PoolTimeout` message holds the limit and the pool size, and never the URL (Q3d).
- A driver does not close its channel of free connections. A task that waits takes the connection when the holder gives it back, finds the pool closed, gives the connection back, and returns `Err(DBError.ConnectionError(..))`. If the holder keeps it past the limit, the task gets `PoolTimeout` (Q4).
- `Received[T]` is a `pub type` of `std.channel`. A listed form of §4.4, such as `channel.new`, keeps its built-in meaning in a file with a qualifier of the same name (Q5).
- This ends the known gap of [DB Tasks and Transactions](db-tasks-and-transactions.md) C6.
