[< All Decisions](../DECISIONS.md)

# HTTP Server Limits and Stop — Design Rationale

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds.

#### Phase A — Independent proposals

- **Systems:** "Every limit is a fact the client can see: a status code, a closed socket, a memory ceiling. Two runtimes that pick different defaults give two different programs." ... "One runtime fact must also be in the spec: **a server socket that waits for bytes does not take a foreign-wait place (§4.13).** Today the reads hold those places, so 4 idle clients stop the server, and at 64 the program stops."
- **Web/Scripting:** "My test: a Python or JS dev runs `net.serve(server)` behind a load balancer in Kubernetes with no extra code. It must not fall over when 4 idle clients connect, when one handler hits `unwrap` on `None`, or on a deploy (SIGTERM). Today all three fail."
- **PLT:** "One fact constrains the whole design. §4.13 has **no preemption**, and the runtime cannot cancel a task. So no limit can stop a running handler. Each rule below says what the *client* sees and when `serve` returns, and never promises that a handler stops." Q1: "limits as a typed record, modeled on `ChildLimits`".
- **DevOps:** "My test for each answer: what does the operator see in the log, what does the client see on the wire, and can a test drive it through a mock `Net.Listen` handler." ... "LLM-written servers will never set a limit that they do not know about, so the defaults *are* the behavior most programs get."
- **AI/ML:** "Lens: most server code that ships in Blink will be generated, and generated code sets almost nothing. So the defaults ARE the behavior for most programs."
- **Minimalism:** "My test is the same for each question: what is the smallest surface that makes today's server safe, and which parts can wait for a second user? My answer: one new field on `Server` (`limits: ServerLimits`), one new rule for `serve` and signals, and one new entry in the closed list of catch frames. There is no new effect op, no shutdown handle, no signal API and no handler timeout."

#### Phase B — Debate highlights

- **Systems (Q1-A):** "changed from A1 to A3 (one `limits: ServerLimits` record)." Reasons: "`ChildLimits` (§4.4.8) is the existing pattern. All defaults are in one type declaration."
- **Web/Scripting (Q1-A):** "changed, from A2 (builders) to A1 (flat fields, set by assignment)." (Later changed to A3; see V1.)
- **Web/Scripting (Q1-B):** "changed, from B2 (Int ms) to B1 (`Duration`)."
- **PLT (Q1-C):** "I change from C6 to C5 (read + idle + write + handler). sys is right about write: a client that reads slowly can hold a connection open for ever while the server writes, which is a slow-read attack, and no read limit covers it."
- **DevOps (Q1-C):** "changed to C4 (read + idle + handler)." Reason: "the idle keep-alive time of the server must be longer than the idle time of the load balancer".
- **Web/Scripting (Q1-D):** "changed, from D3 (default on) to D2 (exists, default `None`). sys and plt are right. The handler runs on after the deadline, so the timeout does not free the slot, the memory or the DB connection."
- **DevOps (Q1-D):** "changed to D2 (exists, default off). The reason: the handler runs on after the deadline."
- **AI/ML (Q1-D):** "changed, D3 -> D2 (exists, default off)."
- **Minimalism (Q1-D):** "hold D1 (no handler limit). Fallback D2 (default `None`). Reject D3." **(dissent)** held to the end (V3).
- **Web/Scripting (Q1-E):** "changed, now eviction first, then E1."
- **DevOps (Q1-E):** "changed to E3 (close the longest-idle keep-alive connection first; if none is idle, `503` + `Retry-After: 1`, then close)."
- **PLT (Q1-E):** "I change from E2 to E1 (stop calling `accept`, so the kernel backlog holds the client)."
- **Minimalism (Q1-E):** "hold E1 (stop calling `accept`), and count open connections." **(dissent)** held to the end (V5).
- **DevOps (Q1-F):** "changed to F1 (`serve` gives `Err(ServerError.Internal(msg))` before it binds, and msg names the field)."
- **DevOps (Q1-H):** "changed to H1 (a server socket wait does not use a foreign-wait place). H1 removes the cause of the spurious 408s that my H2 only patched."
- **Systems (Q2-A):** "changed from S2 to S1, with conditions."
- **Minimalism (Q2-A):** "changed, from S1 to S2." (Min voted S1 in the final round; see V10.)
- **Web/Scripting (Q2-B):** "changed, from P3 to P2 (`stop_when(rx)`, any element type)."
- **DevOps (Q2-B):** "changed to P2 (`stop_when[T](ch: Channel[T])`, any element type)."
- **Minimalism (Q2-B):** "changed, from P1 to P2. It is one generic method, `stop_on[T](ch)`."
- **Minimalism (Q2-D):** "changed, from T3 to T1 (the sys form)."
- **Systems (Q2-E):** "a second SIGTERM or SIGINT during the drain ends the process at once, exit 128 + signal, when `serve`'s own trap is the one that holds the signal."
- **Systems (Q2, ServerError.Bind):** "devops' `ServerError.Bind`: no. `Internal` holds the message, and the variant set was decided 3-2."
- **Systems (Q3):** "Changed from G2 to G4 (plt's scoped `process.trap`, new `Process.Trap` effect)."
- **DevOps (Q3):** "Changed to G4 (plt: `with process.trap([SIGTERM, SIGINT])? as trap`, a `Closeable`, new `Process.Trap` effect)."
- **Web/Scripting (Q3):** "Changed, from G3 to G2: `process.signals(list) -> Receiver[Signal]` under `Process.Signal`." (Later G4; see V18.)
- **Minimalism (Q3):** "Changed, from G1 to G2, with `Int` items (`SIGTERM` foreign constants, §2), under the existing `Process.Signal` effect."
- **Systems (Q4-H):** "changed to \"does not run\". The hook has type `fn(PanicInfo) -> Never` (§2.20). If it ran, each caught panic would end the process."
- **Web/Scripting (Q4-H):** "changed, to \"does not run\". devops is right: the hook has type `fn(PanicInfo) -> Never` (§2.20)."
- **Minimalism (Q4-H):** "changed to \"does not run\". §2.20 settles it: the hook \"gets each panic that no runtime catch frame takes\", and its type is `-> Never`. My Phase A text was wrong."
- **Systems (Q4-E):** "changed from exit 101 to a fixed plain-text 500, connection closed, server goes on."
- **Minimalism (Q4-E):** "changed to a fixed plain-text 500, and the server goes on."

#### Phase C — Final vote

**X1-X15.** All six seats AGREE on all fifteen points. Each point, as the ballot states it:

- X1. Q0: the spec states each limit, its default, what the client gets, and when `serve` returns.
- X2. Q4 core, plus: the request frame also covers `error_handler`, with no second catch.
- X3. A limit response before a `Request` exists does not call `error_handler`.
- X4. Q1-B: time limits have type `Duration`.
- X5. Q1-F: a bad limit value gives `Err(ServerError.Internal(msg))` from `serve` before it binds; msg names the field. No value means "no limit" for a size or count.
- X6. Q1-H: a server socket wait does not use a foreign-wait place (H1).
- X7. Check order for one request: 400, then 431, then 413.
- X8. No log line per 408/431/413.
- X9. Q1-E: the cap counts open connections; default 1024.
- X10. Body default 1 MiB.
- X11. Handler limit, when set: client gets `error_handler(req, Timeout(msg))`, default 503; the handler runs on.
- X12. Q3: SIGKILL/SIGSTOP in a trap list give `Err`; a second trap on a signal already held gives `Err` (EBUSY); a program trap on a signal turns `serve`'s own trap off for that signal.
- X13. Q4-H: an `on_panic` hook does not run for a panic the request frame catches.
- X14. Q4-E: a panic in `error_handler` gives a fixed plain-text 500, and the server goes on.
- X15. Q4-R: one stderr line per caught panic; the 500 body holds no panic text.

Conditions and notes attached by seats:

- **PLT, X12:** "The order must be stated: a trap opened before `serve` keeps the signal from `serve`. A `process.trap` on a signal that a running `serve` holds gives `EBUSY`."
- **Minimalism, X11:** "AGREE, as the behavior if the field exists. My V3 vote is still D1."
- **Minimalism, X9:** "1024 holds only because X6 holds."
- **DevOps, X3:** "the 408/431/413 count goes in the shutdown line (X8), so these responses can still be seen."
- **Systems, X13:** "The hook is `fn(PanicInfo) -> Never`, so my Phase A text was wrong on this."

**V1-V21.**

- **V1: How a program sets limits** (A3 6-0)
  - **Systems:** A3 — `ChildLimits` is the existing pattern, and `serve` reads one record once, so it costs nothing at run time. All defaults are in one declaration, which `blink doc` shows and a mock can check with `==`. Concern: a program that sets one field must write a record literal with the other fields defaulted. The spec must show that form, or users will copy every field.
  - **Web/Scripting:** A3 (one `limits: ServerLimits` record, plain values). Changed from A1 — My objection to A3 was the `Some(...)` wrappers on the common path. With plain values and field defaults, that objection is gone. ... Concern: a user writes `server.limits.body_bytes = 10485760` and expects it to work. The nested assignment must compile and do what it says, or the user sees a confusing error on the first try.
  - **PLT:** A3 — `Server` already changes in place (`server.error_handler = ...`), so a builder would give it a second update model. One record with a default for each field follows the `ChildLimits` precedent. ... Concern: a program that reads `server.limits.read` and then assigns a whole new record can lose a field it set earlier, unless the writer shows the field-assign form `server.limits.read = ...`.
  - **DevOps:** A3 — it is the pattern of §4.4.8 `ChildLimits`. One type gives one place in `blink doc` and in LSP hover that lists every limit and its default. ... Concern: a user writes `server.limits = ServerLimits { read: ... }` and thinks that the other fields keep any values set earlier. They do not; each field takes its default.
  - **AI/ML:** A3 (changed from A2) — `ChildLimits` (§4.4.8) is a pattern the spec already teaches, so a model that has seen one limits record writes the second right. plt and min are right that builders returning a new `Server` next to `server.get(...)` mutating in place gives one type two update models, which is a worse decision point than the one I tried to remove. One type also gives one hover/doc page that lists every default. Concern: a model may write `server.limits.body_bytes = n` on a non-`mut` binding or forget the `..` / default-field form; the spec example must show the literal with only the changed fields.
  - **Minimalism:** A3 — A3 adds one field and one type, with the same pattern as `ChildLimits`. A mock `serve` gets every limit in one value. ... Concern: a writer may add `Option` to plain fields "for symmetry", and that brings back "no limit".
- **V2: Which time limits exist** (4-2 for C5 in Phase C; see Phase D)
  - **Systems:** C5 (read + idle + write) — these are three different resources. Read guards against slowloris. ... Concern: the writer may define "write" as the whole response or as each write call. It must be the whole response, or a client that reads 1 byte per 9 s never ends.
  - **Web/Scripting:** C5 (read + idle + write) — Slowloris (10 s) and keep-alive idle (60-75 s) are different needs, and one clock serves at least one of them badly. Each name says what it times, so nobody needs to read the docs to know what `idle` does. ... Concern: three time knobs plus the handler and drain limits is five `Duration` fields. The spec table must say when each clock starts, or users set the wrong one.
  - **PLT:** C5 — write is a separate attack surface. A client that reads slowly holds the connection while the server writes, and no read clock sees that. ... Concern: three time knobs plus the handler limit is more surface than C2. The writer must give each clock's start and stop event exactly.
  - **DevOps:** C5 (read + idle + write) — my C4 put the write bound under the read time. A separate `write` field that names the bound is clearer in an error message and in a log, and three seats hold it. ... Concern: three clocks with three names. The docs must say which clock gives which result (408, a close with no response, a reset), or operators will tune the wrong one.
  - **AI/ML:** *(dissent)* C4 (changed from C2) — devops' load-balancer point breaks my one-number design: a 30 s idle limit is below the 60 s idle time of common load balancers, so the server closes connections the LB still reuses and the client sees 502s. That bug would ship in every generated server. ... Concern: if C5 wins, a third knob (write) is one more name models confuse with read.
  - **Minimalism:** *(dissent)* C4 (changed from C2) — devops's point about load balancers breaks my single 30 s clock. Behind an ALB with an idle time of 60 s, a server that closes idle connections at 30 s races the LB and gives 502s on reused connections. ... Concern: C5 wins and adds a third clock that nobody tunes.
- **V3: Handler time limit** (5-1 for D2, Minimalism dissent)
  - **Systems:** D2 — no preemption, so the deadline frees no CPU, memory or DB work. A default-on deadline only adds 503s and double writes on retry. Concern: users may expect `handler` to stop the work. The spec must say plainly that it does not.
  - **Web/Scripting:** D2 (exists, default `None`) — devops's double-charge case decides it. A default that answers 503 while the work commits invites retries that do the work twice. ... Concern: users will read "handler timeout" as "kills the handler". The spec must say plainly that it does not.
  - **PLT:** D2 — with no preemption, the limit cannot stop the work, so a default that is on makes work that nobody sees. The field still has a purpose: it is the only way a program can bound what the client waits for. ... Concern: users will read "handler timeout" as "the handler stops". The spec must say in plain words that the handler runs on.
  - **DevOps:** D2 — a limit that is on by default sends 503 while the work commits. The load balancer then retries, and the work runs two times. ... Concern: a program that sets the limit reads the 503 as "the handler stopped". The doc of the field must say that the handler runs on.
  - **AI/ML:** D2 — with no cancel, a default-on limit makes generated code look bounded while the work runs on, and devops' double-charge case is the exact failure an AI-written `POST` handler would hit. Opt-in keeps the decided `Timeout` variant reachable. Concern: models trained on frameworks with default request timeouts may assume one exists; the spec must say plainly "default: none".
  - **Minimalism:** *(dissent)* D1 — no limit can stop a running handler. A field named like a limit invites the user to think it cancels the work, and that gives the double charge devops describes. ... Concern: under D2, users will set it as a cancel and get duplicate side effects. The spec text must say plainly that the work goes on.
- **V4: Parsed `Request.timeout_ms` equals the handler limit when one is set** (5-1 for No, Web/Scripting dissent)
  - **Systems:** No — `timeout_ms` is client config. Copying the server limit into it gives the field two meanings and a value that drifts from the true remaining time.
  - **Web/Scripting:** *(dissent)* Yes (hold) — A parsed request already holds `timeout_ms: 30000`, which has no meaning on the server side today. Making it the real deadline when a limit is set gives the field a use: `http.send(upstream.with_timeout(req.timeout_ms))` then ends near the deadline, with no extra API. ... Concern: sys's point stands. One field with two meanings (client config and server deadline) can confuse, and I expect this to lose.
  - **PLT:** No — `timeout_ms` is client config. To copy a server value into it gives one field two meanings, which depend on where the `Request` came from. ...
  - **DevOps:** No — that field is client config. If the server copies its own value into it, `req.timeout_ms` means two things, and a log of it misleads. Concern: a handler that forwards a request with `timeout_ms` 30000 calls its upstream past its own deadline. A writer note can show how to pass the deadline on.
  - **AI/ML:** No — one field with two meanings, set by config in another type, is a hidden link no model infers from the spec.
  - **Minimalism:** No — `timeout_ms` is client config. If the server writes its handler limit into it, the field gets two meanings.
- **V5: At the connection cap** (5-1 for E1 with eviction first, Minimalism dissent)
  - **Systems:** E1 with eviction first (web) — web's case is correct. 1024 idle keep-alive connections would lock out new clients for up to the idle time. Closing the longest-idle connection is O(1) with an LRU list and costs no new fd. ... Concern: a load balancer sees a slow connect, not a 503, under real overload. The operator needs the drain-end counts (V17) to see that it happened.
  - **Web/Scripting:** E1 with eviction first (hold) — Under plain E1, 1024 idle keep-alive clients (browsers keep them open by default) lock out every new client for up to `idle`. That is today's 4-idle-clients bug with a bigger number. ... Concern: if plain E1 wins, a server behind a large pool of keep-alive clients will look hung under load. The spec then needs at least an example that shows that `idle` bounds the lockout.
  - **PLT:** E1 with eviction first (web) — I accept web's case. Under plain E1, a full table of idle keep-alive connections locks out each new client for up to the idle time, which is the ticket's bug at a larger size. ... Concern: the keep-alive close race. A client that sends on the evicted connection at that instant sees a reset, so a non-idempotent request can fail. This race also exists at the idle timeout.
  - **DevOps:** E1 with eviction first (web). I move from E3 — eviction is the part that matters to operators. Without it, 1024 idle keep-alive connections lock new clients out for the full idle time, and health checks fail with nothing in the log. sys's fd case against the 503 holds, so I give up the 503. Concern: if plain E1 wins, the "4 idle clients" bug comes back at 1024 clients, with a 60-75 s lockout.
  - **AI/ML:** E1 with eviction first (web) (changed from E2) — sys and min are right that E2 accepts a socket only to refuse it, so a connect flood costs fds with no bound, which defeats the cap. I give up the visible 503. ... Concern: under E1 an overload shows up as slow connects, with no status code and no log line, so the operator and a test cannot see it; X8 and V17 must give at least the count at drain end.
  - **Minimalism:** *(dissent)* E1 — E1 adds no policy, costs no fd per refused client, and keeps the cap exact. Eviction and a 503 are each a policy plus a header choice. Concern: 1024 idle keep-alive clients can lock out new clients until the idle time ends. A long idle time from V7 makes that window longer.
- **V6: Header bytes default** (5-1 for 64 KiB, DevOps dissent)
  - **Systems:** 64 KiB (changed from 16 KiB) — my memory case was about the body. 1024 × 64 KiB is 64 MiB, which is small next to 1024 × 1 MiB of body. An unexpected 431 on a large cookie or JWT is a real failure, and this limit saves little memory.
  - **Web/Scripting:** 64 KiB — Cookie-heavy apps and JWT stacks reach 16 KiB, and a 431 there is a "works locally, breaks in prod" question. sys's memory figure assumes every one of 1024 connections sends maximum headers at once. The memory ceiling (V9) bounds that case anyway. Concern: at 64 KiB × 1024 the head buffers can reach 64 MiB under attack. That is small next to the 1 GiB body figure, so I accept it.
  - **PLT:** 64 KiB (changed from 16 KiB) — with a 1 MiB body limit, the head limit is not the factor that sets the memory bound (1024 × 64 KiB is 64 MiB). A 431 on a large cookie or JWT is a false failure that the user does not expect. Concern: a little more memory for each slow-loris connection, which the read clock bounds.
  - **DevOps:** *(dissent)* 16 KiB — Node and nginx use about this size. With a 1 MiB body it keeps the bound per connection small. ... Concern: a site with a large JWT cookie gets a 431 on its first deploy. The 431 body must name the limit field so that the fix is clear.
  - **AI/ML:** 64 KiB — at 1024 connections the ceiling moves from about 1.02 GiB to 1.06 GiB, which is noise next to the body limit. A surprise 431 from a large cookie or JWT is hard to trace back to a header limit, and AI-built apps often carry large tokens. Concern: if 16 KiB wins, the 431 body must name the limit so the fix is findable.
  - **Minimalism:** 64 KiB — the header limit barely moves the memory bound: 1024 × (64 KiB + 1 MiB) is about 1.06 GiB, against about 1.02 GiB at 16 KiB. The body limit drives that number. ... Concern: at 16 KiB, users meet 431s that they cannot explain.
- **V7: Read and idle time defaults** (read 10 s, idle 75 s, write 10 s under C5)
  - **Systems:** read 10 s, idle 75 s, write 10 s — I accept devops' idle 75 s. The server's idle time must be longer than the idle time of a load balancer in front of it (60 s on common LBs). ... Concern: if C2 wins, one 30 s clock is too long for slowloris and too short for LB keep-alive.
  - **Web/Scripting:** C5 numbers: read 10 s, idle 75 s, write 10 s. I changed idle from 60 s to 75 s — devops is right that the server's idle time must be longer than the load balancer's (AWS ALB 60 s, nginx 75 s). If it is shorter, the server closes a connection the LB thinks is open, and users see random 502s. ... Concern: a client on a very slow mobile link that uploads a large body can hit 10 s. If the read clock covers the whole body and not progress, slow uploads fail.
  - **PLT:** Numbers for C5: read 10 s, idle 75 s, write 10 s — I accept devops's point. The idle time of the server must be more than that of the load balancer in front of it (60 s is common), or the load balancer sends on a connection that the server has just closed. 75 s is the nginx value. Concern: more idle connections stay open, and V5's eviction covers that.
  - **DevOps:** Numbers for C5: read 10 s, idle 75 s, write 10 s — idle must be more than the 60 s of AWS ALB and GCP, or the load balancer gives random 502s when the server closes a connection at the same moment the LB sends on it. 75 s is the nginx value, and it is the one number here that I will argue hard for. If C2 wins, 30 s for the one client limit is too short for an ALB in front; the default then needs to be 75 s. Concern: idle 60 s (the current number of sys, web and plt) is exactly the ALB value. A tie at the boundary gives the 502 race.
  - **AI/ML:** C4 numbers: read 10 s, idle 75 s (each write bounded by the read time). If C5 wins: read 10 s, idle 75 s, write 10 s. If C2 wins: 75 s, not 30 s, for the LB reason in V2 — idle must exceed common LB idle times (60 s); 10 s read still ends a slowloris client. Concern: 75 s idle × 1024 connections holds fds longer, which makes the V5 eviction step matter more.
  - **Minimalism:** read 10 s, idle 75 s (C4) — 75 s is longer than the common LB idle times (ALB 60 s), so the server never closes a connection first. 10 s for read is the nginx and Node value. If C5 wins: read 10 s, idle 75 s, write 10 s. ... Concern: if idle is 60 s, it equals the ALB default, and the race comes back.
- **V8: Read wait for a foreign-wait place does not use read-timeout time (H2)** (6-0 for No)
  - **Systems:** No — under H1 a server socket wait never waits for a foreign-wait place, so H2 has nothing to act on.
  - **Web/Scripting:** No. Changed from Yes — With H1, a server socket wait does not take a foreign-wait place, so a server read never queues for one. H2 then has nothing to cover.
  - **PLT:** No — under H1 the case does not occur, so H2 is a rule about a state that cannot happen.
  - **DevOps:** No — H1 takes away the cause. H2 adds a rule that no test can reach once H1 holds.
  - **AI/ML:** No — H1 removes the cause; H2 adds a second clock rule that nobody can see from Blink code.
  - **Minimalism:** No — X6 removes the cause. H2 is a second rule for a case that X6 makes impossible.
- **V9: Memory ceiling as a spec rule** (4-2 for Yes in Phase C; see Phase D)
  - **Systems:** Yes, a rule — an operator sizes a container from the ceiling. If the runtime may buffer more, the defaults do not mean anything for memory. ... Concern: the rule must count only request buffers, not handler allocations, or no runtime can meet it.
  - **Web/Scripting:** Yes, a rule — A user who sizes a container needs a number from the spec. "1024 connections × (head + body) at most" is the figure they put into a memory limit. Without the rule, one runtime may buffer more, and the pod is OOM-killed with no clue in the docs. Concern: plt is right that no Blink test can check it. It is a promise that only load tests verify.
  - **PLT:** *(dissent)* No (an implementation note at most) — no Blink program or test can see or check a bound on the runtime's buffers. A normative rule that no conformance test can check does not constrain the behavior. ... Concern: if it is only a note, a runtime can buffer more than it should, and no test catches it.
  - **DevOps:** Yes, a rule — an operator sizes a container from this number. A bound that is only a note gives no basis to set the memory limit of a pod. Concern: no Blink test can check it, so it is a promise that only the implementation can verify.
  - **AI/ML:** Yes, a rule — it is the one statement that makes the limits mean something for memory, and an outside test (RSS under load) can check it. Without it a runtime can meet every limit and still buffer without bound. Concern: plt's point stands that Blink code cannot test it; the writer must word it as a bound, not as a mechanism.
  - **Minimalism:** *(dissent)* No — no Blink program can see or test the ceiling. The header, body and connection limits already give the bound. ... Concern: if it is a rule, it constrains how the runtime buffers, and no test can show a break of it.
- **V10: Drain on SIGTERM/SIGINT with no code** (6-0 for S1)
  - **Systems:** S1 — with the conditions as stated (only the real handler, only while `serve` runs, the default action back after it returns, a program trap takes the signal), no process state leaks. The cost is one signalfd or self-pipe. Concern: a program that runs two servers at once must get one owner of SIGTERM that stops both. The spec must say that every `serve` that runs drains on the one signal.
  - **Web/Scripting:** S1 — Every deploy sends SIGTERM. The default must not drop requests for the many programs that never write trap code. ... Concern: a user with a background worker task next to `serve` will expect the drain to stop that task too. It does not, and that will be a Stack Overflow question.
  - **PLT:** S1 — under the three conditions (only while `serve` runs, the default action back when it returns, one owner for each signal), the trap is a stated, scoped part of the semantics of `serve`, and it is not hidden global state. The other default drops requests on each deploy. Concern: a program that wants SIGTERM to end the process at once during `serve` must now open a trap for it. The spec must show that path.
  - **DevOps:** S1 — every orchestrator sends SIGTERM on each deploy. Without a drain by default, each server that no one taught to trap drops requests on every deploy, and the log shows nothing. Concern: a program that wraps `serve` and also wants SIGINT to end at once is surprised. The drain-start line (V17) must say what happened and that a second signal ends the process.
  - **AI/ML:** S1 — most generated servers will never write signal code, and S2 makes each of them drop open requests on every deploy. The conditions (real handler only, only while `serve` runs, default action restored, a program trap takes the signal) keep tests and libraries clean. Concern: a program that traps SIGTERM for logging only will silently turn off the drain; the spec example must show that it must then call the stop method.
  - **Minimalism:** S1 (changed from S2) — my S2 rested on three objections, and the S1 conditions answer each one: - Two mechanisms: one owner per signal (EBUSY) gives exact precedence. - Ctrl-C in tests: the mock `serve` traps nothing. - Hidden state: the trap lasts only while `serve` runs, and the default comes back when it returns. Under those conditions, S1 removes trap code that every server would copy and often get wrong, as in Go. Concern: a program that calls `serve` from a task other than `main`'s will be surprised that Ctrl-C now drains. The spec must state the extent of the trap.
- **V11: Program-driven stop** (6-0 for P2)
  - **Systems:** P2 — one monomorphized method for any `T` gives the trap channel and a `Channel[()]` one path, with no adapter task to hang the scope.
  - **Web/Scripting:** P2 — The trap channel goes straight in with no adapter task, and that adapter task is a classic hang (plt's point). Any `T` costs the user nothing to learn: "send anything, or close it".
  - **PLT:** P2 — the server never uses the value, and the type parameter makes that a fact of the type, not a convention. A `Channel[Int]` from a trap and a `Channel[()]` for a stop then plug in with no adapter task, and an adapter task would hang the program's scope after `serve` returns.
  - **DevOps:** P2 — the program passes its trap channel straight in, with no adapter task, so there is one fewer place for a bug. Concern: any `T` lets a program pass a channel of work items by mistake, and the first item then stops the server. The name should say "stop".
  - **AI/ML:** P2 (changed from P3) — a trap channel plugs in with no glue code, so the "trap it, then stop the server" path from X12 is one line. One method for any `T` is no more for a model to learn than `Channel[()]`. Concern: a model may pass a channel that carries work items and stop the server on the first item; the doc must say "any value or a close stops it".
  - **Minimalism:** P2 — one generic method takes a stop channel or a signal channel, with no adapter task.
- **V12: When the drain time runs out** (5-1 for T1, Web/Scripting dissent)
  - **Systems:** T1 — under structured concurrency, `serve` cannot return while its tasks run. T1 states the result that holds for any [the open question on cancel or join at scope exit] answer that keeps "tasks cannot outlive their parent". ... Concern: a handler that never waits keeps `serve` from returning past the drain time. The spec must say that only SIGKILL or a program timer with `env.exit` ends it.
  - **Web/Scripting:** *(dissent)* devops combined (`serve` never blocks past the drain time). Changed from T2 — The operator's mental model is "drain time is the bound". Under T1 with join, one stuck handler makes `serve` hang until the orchestrator's SIGKILL, so the drain time means nothing and the shutdown log never prints. ... Concern: if T1 wins, the spec must say that the drain time does not bound how long `serve` takes, or users will set it and trust it.
  - **PLT:** T1 — §4.13 says a task cannot outlive its scope, so `serve` cannot return while a request task runs. That holds whatever [the open question on cancel or join at scope exit] decides. devops's exit inside `serve` takes away the program's cleanup after `serve`, and for a `stop_on` stop the exit code would be false. Concern: a handler that never waits keeps `serve` from returning, and only SIGKILL or a second signal ends the process. The spec must say so.
  - **DevOps:** T1. I move from my combined rule — sys and plt are right that an exit inside `serve` takes away the program's cleanup after `serve`, and §4.13 does not let `serve` return with live tasks. The hard bound comes from a second signal (V15) or from SIGKILL. Concern: a stuck handler holds the pod until SIGKILL. So the stderr line at the drain deadline (V17) must say "N requests still open after 20 s; waiting for their handlers", or the operator sees a hang with no cause.
  - **AI/ML:** T1 — under structured concurrency the handler tasks are in `serve`'s scope, so `serve` cannot honestly return while one lives. T1 states the result a test can assert, whatever [the open question on cancel or join at scope exit] decides. Concern: a stuck handler makes `serve` never return, and only the orchestrator's SIGKILL ends it; V15 is the program-side way out.
  - **Minimalism:** T1 — T1 is the only form that keeps the §4.13 rule (a task does not outlive its scope) without [the open question on cancel or join at scope exit]. T1 already reads as T2 if [the open question on cancel or join at scope exit] decides "join". Concern: a handler that never waits keeps `serve` from returning, so the process needs SIGKILL or a second signal (V15).
- **V13: At the drain deadline, each open request without a started response gets `error_handler(req, Timeout(msg))` (503) before its socket closes** (6-0 for Yes)
  - **Systems:** Yes — the server holds the socket and has sent no byte, so a fixed 503 costs one write. A client and a load balancer get a status they can retry on, not a reset. Concern: the `error_handler` here must run under the request frame too, or a panic in it at shutdown has no rule.
  - **Web/Scripting:** Yes — A 503 is a retryable signal that clients and LBs understand. A reset looks like a crash and lands in error dashboards. ... Concern: a handler that has already written side effects gets a 503, and the client may retry. This is the same tradeoff as V3, and it is limited to shutdown.
  - **PLT:** Yes — this is not a new path. It is the same `error_handler` call, with the `Timeout` variant that already exists, on a `Request` that already exists. ... Concern: a request whose response has already started gets only the close, so the "no started response" condition must be exact.
  - **DevOps:** Yes — a 503 tells the client and the load balancer to retry. A reset at shutdown looks like a network fault and pages someone. Concern: an `error_handler` that is slow or that blocks extends the shutdown. The send must use the write bound.
  - **AI/ML:** Yes — the client gets a status it can retry on, not a reset with no cause, and it goes through the same `error_handler` the program already wrote. Concern: a custom `error_handler` that is slow delays the socket close past the drain time.
  - **Minimalism:** Yes (changed) — X11 already gives the server a path for "send `error_handler(req, Timeout)` while the handler runs on". The drain deadline uses that path again, so it is not a second response path, as I said in round 1. ... Concern: two writers to one socket at the deadline. The spec must say that the server drops the handler's late `Response`.
- **V14: Default drain time** (5-1 for 20 s, AI/ML dissent)
  - **Systems:** 20 s — body reads and writes may each take up to 10 s. A 10 s drain would cut off a request that is legally in progress. 20 s still leaves 10 s of the 30 s k8s grace period for cleanup. Concern: a deploy with many pods is slower by up to 10 s per pod.
  - **Web/Scripting:** 20 s (hold) — The k8s default grace is 30 s. 20 s lets real API calls (a slow report, an upstream at its 15 s timeout) finish, and leaves about 10 s for cleanup after `serve`. At 10 s, normal slow requests are cut on every deploy. Concern: a user with a custom grace under 20 s gets SIGKILL mid-drain. The default must be easy to find and set.
  - **PLT:** 20 s (changed from 10 s) — the constraint is to end inside the k8s grace period of 30 s, with time for cleanup after `serve`. 20 s meets that and gives real API calls more room. Concern: with a shorter grace period, the default goes past it and the process gets SIGKILL, so the doc comment should name the 30 s assumption.
  - **DevOps:** 20 s. I move from 10 s — sys's point holds. Under the 30 s that k8s gives, 20 s leaves about 10 s for cleanup after `serve` (flush logs, close the pool). ... Concern: with a `preStop` sleep (common for endpoint propagation), 20 + the sleep can pass 30 s. The docs must say to raise `terminationGracePeriodSeconds`.
  - **AI/ML:** *(dissent)* 10 s — well under the 30 s k8s grace period, with room for cleanup after `serve`. Concern: a slow but valid request (an upload) is cut at 10 s on deploy; the program can raise it.
  - **Minimalism:** 20 s — Kubernetes sends SIGKILL after 30 s. 20 s leaves about 10 s for the cleanup after `serve` (flush a log, close a pool). 10 s cuts some normal slow requests short. Concern: on a platform with a grace period below 20 s, the SIGKILL comes before `serve` returns. That needs the value in the docs, not a different default.
- **V15: Second SIGTERM/SIGINT during a drain that `serve`'s own trap holds** (6-0 for Yes)
  - **Systems:** Yes, exit 128 + signal — an operator who sends a second signal wants the process to end now, and the runtime can do that with no unwind.
  - **Web/Scripting:** Yes (exit 128 + signal) — Ctrl-C twice to force-quit is muscle memory from uvicorn, Next.js and npm scripts. Without it, a developer with a stuck handler has to `kill -9` from another terminal.
  - **PLT:** Ends at once, exit 128 + signal — it gives a defined hard stop for a drain that hangs (see the V12 concern). It applies only when `serve` owns the signal, so it changes nothing for a program trap.
  - **DevOps:** ends at once, exit 128 + signal — Ctrl-C twice is the convention, and systemd sends SIGTERM again.
  - **AI/ML:** Ends the process at once, exit 128 + signal — "Ctrl-C twice to force" is the convention users and models expect, and it is the only exit from a T1 drain stuck on a handler.
  - **Minimalism:** ends the process at once, exit 128 + signal (changed) — under S1, `serve` owns the signal, so without this rule a stuck drain cannot be stopped from the terminal. Ctrl-C twice is the convention that users know.
- **V16: `ServerError.Bind(msg)` new variant for a bind failure** (5-1 for Yes, Minimalism dissent)
  - **Systems:** Yes (changed from No) — the moderator's fact shows that the 3-2 vote was on the handler mechanism, so a new variant does not reopen it. A supervisor that retries on EADDRINUSE needs a variant it can match, not a string to parse. ... Concern: `Internal` must stay for the other startup faults, so `Bind` must be defined as "listen or bind failed" only.
  - **Web/Scripting:** Yes — "Address already in use" is the most common first-run error. A variant that a program can match lets it say "port 8080 is taken, set PORT" without parsing a message. ... Concern: a `match` on `ServerError` must now handle a variant that is never an `error_handler` input. The spec must say that `Bind` reaches only `serve`'s result.
  - **PLT:** Yes — the 3-2 vote was on the mechanism. A bind failure is a different case for the program (try another port, or exit 1) than an internal fault, and a type should show that difference. Concern: an exhaustive `match` on `ServerError` breaks, and pre-1.0 accepts that.
  - **DevOps:** Yes — "port in use" is the most common first-run error, and a typed variant lets the CLI and `main` give a help line without parsing msg text. Concern: if adding a variant reopens the 3-2 vote, keep `Internal(msg)`, with a msg that names the address and the OS error.
  - **AI/ML:** Yes — "port in use" is the most common `serve` failure; a variant a model can match beats parsing an `Internal` message. Concern: it adds a variant to a decided enum; if the moderator rules that this reopens the 3-2 vote, I take `Internal`.
  - **Minimalism:** *(dissent)* No — `Internal(msg)` with the address in msg covers it. No program in the corpus matches on a bind failure. ... Concern: if it is added, each new failure kind will ask for its own variant.
- **V17: stderr lines at drain start and drain end (with counts)** (5-1 for Yes, Minimalism dissent)
  - **Systems:** Yes, a spec rule — two lines in the whole life of the process cost nothing. They are the only place an operator sees cap hits and forced closes at shutdown. Concern: the spec must give only the facts each line holds, not the words, so that runtimes can differ in format.
  - **Web/Scripting:** Yes, a spec rule — "Did my server drain, and how long did it take?" is the first question in a deploy incident. A line that is promised to exist (its words not fixed) means users and log alerts can count on it across runtimes. Concern: users may grep for the example words. The spec must say only the facts are required, as it does for the foreign-wait warning.
  - **PLT:** Yes, a rule on the facts (signal, open count, drain time), not the words — an operator can see these lines from outside the process. The spec fixed the facts of the foreign-wait warning in the same way. Concern: tests that match on the words, unless the writer says that only the facts are required.
  - **DevOps:** Yes, a spec rule (facts required, words free) — a drain is a state change of the process, and the operator must see it start, end, and how many requests it waited on, most of all under T1 (V12). Concern: the spec could fix the words by mistake. It must fix only the facts.
  - **AI/ML:** Yes, a spec rule, stating facts only (as the foreign-wait line in §4.13 does), not the words — under E1 and with no per-error lines, these lines are the only place an operator or an AI debugging agent sees open counts and limit hits. Concern: the spec must not fix the wording, or tools will parse prose.
  - **Minimalism:** *(dissent)* No — a log line is output, so the implementation can choose it. A spec rule fixes text that no program can rely on. ... Concern: if it is a rule, the format becomes a contract that log parsers depend on.
- **V18: Signal API** (6-0 for G4)
  - **Systems:** G4 — one owner per signal (EBUSY), and `close()` restores the default action on every exit. Both are needed for S1's handoff to be exact. Concern: a program that forgets the `with` and keeps the trap in a long-lived value keeps the signal from `serve`. That is intended, but it is a surprise to a reader.
  - **Web/Scripting:** G4 (`with process.trap(list)? as trap`). Changed from G2 — plt's case is sound. A bare channel leaves "when does the default action come back" and "what if I close the channel" undefined. ... Concern: a script that only wants a clean Ctrl-C now writes a `with`, a `?` and `.channel()`. The spec needs a three-line example at the top of the section.
  - **PLT:** G4 — with `close()`, the end of the trap is defined, and the runtime closes the channel itself. A bare receiver leaves two questions open: when does the default action come back, and what occurs when the program closes a channel that the runtime still sends to (§4.13: a send on a closed channel panics)? ... Concern: one more effect name, and users must remember `with` and `?`.
  - **DevOps:** G4 — the change of a process-wide signal action is scoped and put back on every catchable exit, and the row shows it. A test handler can still deliver a fake SIGTERM. Concern: a program that traps SIGTERM in a `with` shorter than its `serve` call gives the signal back in the middle of the run. The interaction with `serve`'s default trap must be one clear rule.
  - **AI/ML:** G4 — the `with` scope shows where the trap holds, and `close()` restores the default action, which is the same rule `serve` follows in V10; one model covers both. A receive permission is a different grant from send, so a new effect is right. Concern: the `?` on `process.trap(...)` and the `.channel()` step are two extra tokens a model may drop.
  - **Minimalism:** G4 (changed from G2) — plt is right. With a bare channel, the spec needs extra rules: when the default action comes back, and what occurs when the program closes a channel that the runtime still sends to (a send on a closed channel panics). ... Concern: a program that traps in `main` with no `with` cannot, so the examples must show the `with` form.
- **V19: Signal value type** (6-0 for `Int`)
  - **Systems:** `Int`, as `process.signal` takes today — one type for send and receive. An enum belongs to a separate ticket that changes both. Concern: `Int` allows a signal number the host does not know. The `EINVAL` rule must cover it.
  - **Web/Scripting:** `Int`. Changed from enum — `process.signal(child, sig: Int)` already takes `Int`, and the foreign constants `SIGTERM`/`SIGINT` read the same as in C, Python and Go. One form for sending and receiving matters more than enum tidiness. ... Concern: `process.trap([15])` with a bare number compiles. A lint toward the named constants would help, but it is not in scope here.
  - **PLT:** `Int` — `process.signal` and `signal_name` take `Int` today, and the trap should use the same type. An enum would be a good change for both ops together, in a separate ticket. ... Concern: a bad number is a runtime `Err` (EINVAL) and not a type error.
  - **DevOps:** `Int`, the same type that `process.signal` takes — one type for send and receive. Two forms in one module make a worse diagnostic surface than either form alone. Concern: `process.trap([15])` with a bare number compiles. Named constants (`SIGTERM`) should be the form in every example.
  - **AI/ML:** `Int`, the same type `process.signal` takes — one type for send and receive is the rule that matters for learnability; an enum on one side only would be two forms. X12 already makes SIGKILL/SIGSTOP an `Err`. Concern: a bare `Int` lets a model pass a wrong number; named constants (`SIGTERM`) in every example reduce that.
  - **Minimalism:** `Int` — `process.signal` takes `Int` today, and the foreign constants `SIGTERM`/`SIGINT` already exist. An enum is a second name for each signal. Concern: a number that is not a signal (e.g. `999`) needs an `Err` (EINVAL) rule.
- **V20: A `close()`/`exit(false)` that panics during the request frame's unwind** (6-0 for the §4.7.2 armed-unwind rule)
  - **Systems:** the §4.7.2 armed-unwind rule (changed from exit 101) — I was wrong. §4.7.2 already defines a cleanup panic during an armed unwind: the first panic stays the cause, and the other LIFO cleanups still run. So the runtime can do this already. ... Concern: a `close()` that panics on every call (a broken pool) gives a 500 on every request, and the stderr lines must show it.
  - **Web/Scripting:** §4.7.2 armed-unwind rule: the first panic stays the cause, the other cleanups run, fixed 500, the server goes on — The spec already defines this case for an armed unwind (`continue-drain`, 6-0, E0824 as secondary). Reusing it means no new rule. ... Concern: sys's point about unwinding from inside an unwind is a runtime cost. If the runtime cannot do it cheaply, this vote puts work on the implementation.
  - **PLT:** the §4.7.2 armed-unwind rule — the runtime must already do this for `assert_panics`. The first panic stays the cause, and the other LIFO cleanups run, so sys's "cannot unwind a second time" is false in this spec. ... Concern: a cleanup that panics can leave its own resource only partly released. The process stays up with that leak.
  - **DevOps:** the §4.7.2 armed-unwind rule — it is the rule that the runtime already has for its other catch frame. With exit 101, one bad `close()` takes the whole server down, which is the outage this ticket exists to remove. Concern: a `close()` that panics on every request now gives a line on each request, not one crash, so it can hide. The stderr line must name the cleanup site.
  - **AI/ML:** §4.7.2 armed-unwind rule — §4.7.2 already defines a panic in cleanup during an armed `assert_panics` unwind (the first panic stays the cause, the other LIFO cleanups run), so the runtime already does this inside tests. A second rule for the same event is one more thing to learn, and exit 101 turns a bug in one `close()` into a full outage. Concern: sys' runtime point may hold for some cleanup shapes; the implementation must show it can reuse the test-runner path.
  - **Minimalism:** the §4.7.2 armed-unwind rule — it reuses the existing rule for a cleanup that panics during an unwind, and it adds no new rule. "Process ends" would be a second rule just for the server frame. Concern: the writer must point to the §4.7.2 rule, not repeat it in new words.
- **V21: The per-panic stderr line must name the route pattern** (5-1 for Yes, Minimalism dissent)
  - **Systems:** Yes, required — the route pattern groups the lines and has a bounded number of values, while a raw path does not. An operator needs that to find the bad handler.
  - **Web/Scripting:** Yes, required — The route pattern (`GET /users/:id`) is how a user groups errors in logs. The raw path has user data and too many distinct values. ...
  - **PLT:** Yes — the route pattern (not the raw path) is the fact that an operator needs to group failures, and it contains no client data.
  - **DevOps:** Yes — the route pattern is what operators group by. The raw path holds user data and has too many distinct values to group. Concern: a panic in middleware before routing has no pattern. The line must then say "no route", and not an empty string.
  - **AI/ML:** Yes, required — the route pattern is what a person or an agent searches the code for; the raw path holds user data and does not map to one handler.
  - **Minimalism:** *(dissent)* No, an example only — the message and the location are enough to find the bug. The route pattern is useful, but the spec should not fix which fields the line has.

#### Phase D — Round 2

V2 and V9 had a 4-2 vote in Phase C. Each went to a second round.

- **V2: Which time limits exist** (6-0 for C5, after 4-2 in Phase C)
  - **Systems:** C5 — min says that a separate write limit has no default that the read clock cannot give. That is true for the default, because both are 10 s. It is false as soon as a program changes one of them. ... Concern: if the writer does not state each clock's start and stop event exactly, operators will tune the wrong clock.
  - **Web/Scripting:** C5 — min says a write knob "has no default that the read clock cannot give". That is true of the default. It is not true of the reason to change it. ... Concern: the 10 s write default cuts off large downloads to slow clients, so the docs must name `write` as the field to raise for big responses.
  - **PLT:** C5 — min says a write knob "has no default that the read clock cannot give". That is true of the number. It is not true of the meaning. ... Concern: the writer must state the start and stop events of each clock exactly, the write clock as the whole response in particular.
  - **DevOps:** C5 — My answer to min ("a separate write knob has no default that the read clock cannot give"): the default can be the same number, but the *tuning* goes in opposite directions. - The read clock guards against slowloris, so operators keep it short. - The write clock must cover the whole response, as sys said. Otherwise a client that reads 1 byte per 9 s holds the connection for ever. A whole-response bound of 10 s cuts off a large download or a slow mobile client. ... Concern: the writer must define the write clock as the whole response and give each clock's start event, or the 408/close/cut results cannot be told apart.
  - **AI/ML:** C5 — sys's concern settles it for me. My C4 said "each write bounded by the read time", which is a per-write bound. Under that rule a client that reads 1 byte every 9 s never trips the 10 s clock, and it holds the connection and the full `Response` buffer as long as it likes. ... Concern: if the writer defines `write` per write call and not per response, the slow-reader hole that C4 had comes back under a new name.
  - **Minimalism:** C5 — sys's concern breaks my C4. I wrote "each write bounded by the read time". A per-write bound does not stop a client that reads 1 byte every 9 s: each write ends inside the read clock, and the response never ends. ... Concern: if the writer defines `write` per write call and not per response, the slow-reader hole stays. The whole-response default must also be long enough for large downloads.
- **V9: Memory ceiling as a spec rule** (5-1 for Yes, Minimalism dissent, after 4-2 in Phase C)
  - **Systems:** Yes — plt and min are right that no Blink test can check the ceiling. But a test that runs outside the process can check it. The test opens 1024 connections, sends maximal heads and bodies slowly, and checks that the resident memory stays under the formula plus a fixed amount. ... Concern: if the rule names a mechanism and not a bound on buffered request bytes, it will lock the runtime into one buffering design.
  - **Web/Scripting:** Yes — plt and min say no Blink test can check the ceiling. sys and aiml answer this: an outside load test can check it, by measuring RSS under a flood of maximum-size requests. A spec rule does not need a test written in Blink. Users read the spec when they set a pod memory limit. "At most connections × (head + body) of request buffers" is the number they need, and with no rule there is no number. ... Concern: only an outside load test can verify it, so a runtime can break it without notice until a pod is OOM-killed.
  - **PLT:** Yes — sys and aiml are right that a test from outside the process can check this. My objection was to a rule that names runtime buffers, which no test can isolate (RSS also counts the GC heap and the handlers' allocations). The ceiling can be stated as behavior instead: - While a request on a connection is in progress, the server reads no bytes of that connection past that request's head and body. ... as the per-connection read-stop rule with the ceiling derived from it. Concern: if it is worded as a bound on runtime buffers, it is a promise that no conformance test can check. Condition: "If the writer states it as a rule about buffers, my vote is No."
  - **DevOps:** Yes — An operator sets `resources.limits.memory` from a number. If the spec gives none, the defaults (16 KiB, 1 MiB, 1024) look like a bound but do not promise one. To plt and min: a test outside the process can check the rule. ... Concern: if the scope leaks past request buffers into handler memory, no runtime can meet the rule, and it becomes dead text.
  - **AI/ML:** Yes — The rule gives the operator, and an agent that writes a deploy config, a number to size a container: `max_connections × (max_header_bytes + max_body_bytes)`. Without the rule, the defaults say nothing about memory. plt is right that no Blink test sees it. But the spec already states runtime facts that only an outside check can verify (the §4.13 foreign-wait minimum), so the form exists. sys's limit is the right wording constraint: count only the buffers the server holds for request heads and bodies, never handler allocations. Concern: if the rule is worded as a buffering mechanism and not as a bound on request buffers, it ties the runtime's design and still cannot be tested from Blink code.
  - **Minimalism:** *(dissent)* No — I accept the operator's need for a number. The number already follows from three limits a client can see: `connections × (header_bytes + body_bytes)`. The docs can print that product. ... Concern: if only a note, a runtime can buffer past the product with no test to catch it. That risk is the same under a rule that cannot be tested.

#### Moderator readings at sign-off

The moderator read these points from the existing rules, and the owner approved the tally with them.

- `ServerError.Bind`: the earlier 3-2 vote "Net.Listen: error recovery" decided the error-handler mechanism, not a closed list of variants, so adding `Bind` does not reopen it. AI/ML and DevOps made their Yes conditional on that.
- Write limit default stays 10 s as voted (6-0). The Phase D concern that 10 s cuts large downloads to slow clients is recorded, and the spec names `write` as the field to raise.

#### Writer choices

The writer fixed these points where the votes left them open. Each follows an existing pattern or a panel remark:

- The `read` clock of the first request on a connection starts at accept, so a client that sends no bytes gets 408 at 10 s. PLT's Phase A `head_read` started at "accept", and AI/ML in Phase B named a clock that "starts at accept".
- `SignalTrap.mock(ch)` lets a test send a fake signal, after the `Child.mock` pattern of §4.4.8.
- The errors of `process.trap` have `op: ProcessOp.Trap`, and `cmd` holds the name of the signal.
- `stop_on` starts a drain when a value arrives or when the channel closes.
- `json_error_handler` in §4.4.2 maps `Timeout` to 503, to match the handler limit and the drain deadline (V3, V13).
- `serve` takes SIGTERM and SIGINT only when it starts; a trap that closes while `serve` runs gives the signal back to its default action.

### Final Spec

```blink fragment
import std.time.{Duration}

pub type ServerLimits {
    read: Duration = Duration.seconds(10)
    idle: Duration = Duration.seconds(75)
    write: Duration = Duration.seconds(10)
    handler: Duration? = None
    header_bytes: Int = 65536
    body_bytes: Int = 1048576
    connections: Int = 1024
    drain: Duration = Duration.seconds(20)
}

import std.process.{SIGTERM}

fn run(server: Server) -> Result[(), ProcessError] ! Net.Listen, Process.Trap, IO.Print {
    server.limits = ServerLimits { body_bytes: 8388608 }
    with process.trap([SIGTERM])? as trap {
        server.stop_on(trap.channel())
        match net.serve(server) {
            Ok(()) => io.println("drained")
            Err(_) => io.println("serve failed")
        }
    }
    Ok(())
}
```

- One `limits: ServerLimits` record on `Server`, following `ChildLimits` (§4.4.8). Time limits have type `Duration`. A bad value gives `Err(ServerError.Internal(msg))` before bind.
- Defaults: read 10 s, idle 75 s, write 10 s, handler `None`, header 64 KiB, body 1 MiB, connections 1024, drain 20 s.
- Check order: 400, then 431, then 413. No log line per 408/431/413.
- At the cap, the server evicts the longest-idle keep-alive connection, then stops calling `accept`.
- A server socket wait does not use a foreign-wait place. There is no read-timeout rule for foreign-wait (V8 No).
- The spec states the memory ceiling as a behavior rule: the per-connection read-stop rule, with the ceiling derived from it (V9).
- `serve` drains on SIGTERM and SIGINT with no program code (S1). `server.stop_on(ch)` takes `Channel[T]` for any T.
- When the drain time runs out, `serve` returns (T1); each open request without a started response gets `error_handler(req, Timeout(msg))` before its socket closes.
- A second signal during a drain that `serve`'s own trap holds ends the process, exit 128 + signal.
- stderr lines at drain start and drain end give facts and counts.
- New `ServerError.Bind` variant for a bind failure.
- Signals: `with process.trap([SIGTERM, SIGINT])? as trap` under effect `Process.Trap`. Signals are `Int`. SIGKILL and SIGSTOP give `Err`; a second trap on a held signal gives `Err` (EBUSY).
- The runtime-owned per-request catch frame also covers `error_handler`. A panic in `error_handler` gives a fixed plain-text 500. An `on_panic` hook does not run for a caught panic.
- A `close()` or `exit(false)` that panics during the frame's unwind follows the §4.7.2 armed-unwind rule.
- One stderr line per caught panic, with method, route pattern, message and location. The 500 body holds no panic text.
- `Request.timeout_ms` is not tied to the handler limit.
- No limit stops a running handler (§4.13, no preemption).
