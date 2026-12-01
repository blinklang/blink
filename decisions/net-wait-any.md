[< All Decisions](../DECISIONS.md)

# Wait on Several Unix Handles — Design Rationale

**Gap:** `std.net` (§4.4.6) gives `UnixListener` (`accept`, `accept_timeout`, `close`), and `UnixConn` and `UnixStream` (`read_line`, `write`, `peer_uid`, `close`). No handle gives its fd, and no call waits on more than one handle. `accept_timeout` waits on one listener, and `read_line` blocks with no limit. `std.libc.poll` takes `List[Pollfd]` with a bare `Int` fd, so it cannot take a `std.net` handle. The compiler's own daemon needs two such waits, each up to 500 ms: the router waits on its listener and on one connection per worker (a worker asks for the build turn on its connection, and the close of the connection tells the router that the worker died), and a worker waits on its listener and on a pipe that reads end of file when its build child ends. With only `std.net` as it was, the daemon must change its design: `accept_timeout` in short slices plus `waitpid`, with more wake-ups, up to one slice of extra latency, and no close-as-death signal.

**Questions:** Q0, do anything at all? Q1, what does a program use to wait until one of several `std.net` handles, or an fd that is not a socket, is ready? Q2, what row does that wait carry, when a `UnixListener` and a `UnixConn` carry `Net.Listen` and a `UnixStream` carries `Net.Connect`? Q3, if a handle can give its fd to `std.libc.poll`, what happens to that fd after the handle is closed, and does that change the rule that `std` routes through ops (§9.1)? All six panelists said yes to Q0 in Phase A. Every seat that named it rejected tasks plus channels as the answer, because `recv()` has no time limit. The ballot folded the row question into Q1, and a new Q2 asked what the wait gives when the list holds a closed handle.

**Already decided (not on the ballot):** one maker row per socket type, and a later trait over both stream types takes the union row ([open-socket-rows](open-socket-rows.md)). `accept_timeout` takes a `Duration` and gives `Ok(None)` when no client comes ([unix-accept-timeout-and-peer-uid](unix-accept-timeout-and-peer-uid.md)). Unix sockets are second tier: std functions and methods with rows, not `net` handle ops. `std.libc.poll` takes the read and write unions of the fd makers plus `Time.Sleep`, and a mock clock does not shorten its wait ([libc-wrapper-rows](libc-wrapper-rows.md)). A std function routes through effect ops, except a binding that acts only on an fd that already exists, such as `poll`. The fd-table rule: an op on an existing fd takes the row of the call that made it, and `pipe`, `memfd_create` and `socketpair` are `! State`. E0504 removes the raw socket free functions. Pre-1.0 changes ship at once.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal, debate and vote rounds. Phase B ran one round, because all six were ready to vote after it. Phase C was a silent vote. Q1 passed 5-1. Q2 split 4-1-1, closer than 5-1, so Phase D ran one focused debate round on Q2 and then a re-vote. In Phase D, PLT proposed `is_closed`, and the re-vote added it as Q2b. Q2 passed 4-2 and Q2b passed 5-1. Split vote; the owner approved the tally.

#### Phase A — Independent proposals

Two seats picked an `fd()` method on each handle plus `std.libc.poll` (Systems S1, Minimalism M1). Three picked a closed enum of wait sources and one function over a list of them, with a fixed row (Web, DevOps A, AI/ML P1). PLT picked a wait set that a callback fills, with a row taken from the handles added. Every seat named a std pipe maker as a separate follow-up. The proposals follow, word for word.

- **Systems:**

> Systems seat, Phase A: give each std.net handle an `fd()` accessor and wait with std.libc.poll. Do not add a std.net multi-wait.
>
> Q0: Yes, do something. Slicing accept_timeout and calling waitpid adds periodic wake-ups and up to one slice of latency, and it removes close-as-death detection, which is the cheapest liveness signal the kernel gives. A systems language that can not poll its own sockets has a hole in it.
>
> Q1, proposal S1 (my pick): add `fd(self) -> Int?` to UnixListenerOps, UnixConnOps and UnixStreamOps. It returns `Some(fd)` while the handle is open and `None` once any copy has been closed. The runtime box already returns -1 after close (`unix_handle_fd`), so the method is one load and no syscall. The program then calls `std.libc.poll` as before. The pipe in the worker wait is already a raw fd, so it goes into the same list with no new API.
>
> Router wait (one listener plus N conns, 500 ms):
> ```blink
> import std.net.{UnixListener, UnixConn}
> import std.libc.{Pollfd, poll}
>
> fn pollin(fd: Int) -> Pollfd {
>     Pollfd { fd: fd.to_i32(), events: 1.to_i16(), revents: 0.to_i16() }
> }
>
> // Indexes into `conns` that are readable or hung up, and whether the listener has a client.
> fn route_wait(l: UnixListener, conns: List[UnixConn]) -> Result[(Bool, List[Int]), Str] ! IO.Read, IO.Print, IO.Log, IO.Eprint, FS.Read, FS.Write, Net.Connect, Net.Listen, State, Time.Sleep {
>     let lfd = match l.fd() {
>         Some(fd) => fd
>         None => return Err("listener closed")
>     }
>     let mut fds: List[Pollfd] = [pollin(lfd)]
>     let mut slot: List[Int] = []
>     let mut i = 0
>     while i < conns.len() {
>         match conns.get(i).unwrap().fd() {
>             Some(fd) => {
>                 fds.push(pollin(fd))
>                 slot.push(i)
>             }
>             None => {}
>         }
>         i = i + 1
>     }
>     let got = poll(fds, 500)?
>     let mut ready: List[Int] = []
>     let mut j = 1
>     while j < got.len() {
>         if got.get(j).unwrap().revents.to_int() != 0 { ready.push(slot.get(j - 1).unwrap()) }
>         j = j + 1
>     }
>     Ok((got.get(0).unwrap().revents.to_int() != 0, ready))
> }
> ```
> This returns `(true, [2])` when a client is waiting and conn 2 has a line or has hung up. For each ready conn, `read_line` then gives `Some(line)`, or `None` at EOF (the worker died). For the listener, `accept_timeout(Duration.ms(0))` gives the client.
>
> Worker wait: the same code with `[pollin(lfd), pollin(wake_fd)]`, where `wake_fd` comes from the daemon's own `@ffi pipe`.
>
> Q2: `fd()` carries the maker row of its type (`Net.Listen` on UnixListener and UnixConn, `Net.Connect` on UnixStream), the same as every other method under the decided per-type rule. It does no I/O, but making it pure would be the first exception to that rule and would buy nothing. The wait itself is `std.libc.poll` with the row it already has. That row is wide, but it is honest: poll can block on any fd.
>
> Q3: After close, `fd()` gives `None`. An Int the program kept is a stale number. If nothing has reused it, poll reports POLLNVAL (0x20) in `revents`, which is non-zero, so the code above sees it as ready, and the next `read_line` on the closed conn gives `Err(Os(op: "recv", EBADF))`. If the OS has reused the number, poll watches the wrong file. This is the C hazard; a bare Int can not prevent it, and Blink has no borrows to bind the Int's life to the handle. Two facts belong in the docs: (a) close in one task while another task polls does not wake the poll on Linux, and (b) take the fd again at each wait and never cache it. The rule near line 1003 does not change: the fd still came from a call that a handler saw (`unix_listen`, `accept`, `unix_connect`), which is exactly the exemption.
>
> A cost the panel must accept: `fd()` makes "std.net keeps no read buffer in user space" a promise. Today `blink_unix_read_line` peeks with MSG_PEEK and consumes only up to the newline, so kernel readiness equals `read_line` readiness. If std.net ever buffers reads, poll on the fd will miss lines that are already in the buffer. If the panel wants buffering later, `fd()` is the wrong shape and S2 is needed. Separately, a POLLIN for half a line still lets `read_line` block. That is the case today too; the daemon writes whole lines.
>
> S2 (rejected): `net.wait_any(items: List[Waitable], wait: Duration)`, with a sum type over the three handles plus `Fd(Int)`. It still needs a raw-fd arm for the pipe, so it does not remove S1's hazard. Its row is the union anyway. It allocates and hides the choice between poll and epoll. It is the right shape only if std.net buffers reads. YAGNI.
>
> Go-style tasks plus channels (rejected): there is no recv with a time limit, and it blocks one pool thread per connection.
>
> Cross-language: Rust `AsRawFd` with mio/tokio on top, Zig `Stream.handle` with `posix.poll`, and Python `fileno()` with `selectors` all chose S1. Go hides fds only because it owns a netpoller, which Blink does not.
>
> Follow-up (not on this ballot): std has no pipe maker. A `std.libc.pipe() -> Result[(Int, Int), Errno] ! State` (the fd-table rule already gives it that row) would let the daemon drop its own `@ffi`.

- **Web/Scripting:**

> Web/Scripting seat, Phase A: a typed std.net wait_any (index-based, like Python selectors / JS Promise.race). Do not give out the fd.
>
> Q0: Yes. "Wait on a listener plus N connections with a timeout" is the second program every server author writes (chat server, job router, LSP-style daemon). If the only answer is "rewrite around accept_timeout slices plus waitpid", we teach a busy-loop as the idiom. The compiler's own daemon needs it, so users will too.
>
> Q1. One new std.net function and one enum:
>
> ```blink
> pub type Waitable {
>     Listener(UnixListener)   // ready: accept will not block
>     Conn(UnixConn)           // ready: read_line will not block (data, EOF, or hangup)
>     Stream(UnixStream)
>     Fd(Int)                  // a non-socket fd the program made (a pipe)
> }
>
> pub fn wait_any(items: List[Waitable], wait: Duration) -> Result[List[Int], NetError]
>     ! Net.Listen, Net.Connect, State, Time.Sleep
> ```
>
> - It returns the indexes of the ready items in ascending order. `Ok([])` means nothing was ready in time (the same meaning as accept_timeout's `Ok(None)`).
> - `wait` of 0 checks once. A negative wait gives `Err(Os(op: "poll", code: EINVAL))`, the same as accept_timeout.
> - EINTR: retry inside, with the wait that is left. Users never see it. (The daemon today drops EINTR as "nothing ready", which is a trap.)
> - A hangup or EOF on a Conn/Stream/Fd counts as ready. The next `read_line` returns `Ok(None)`. That is how the router still sees a worker die by the close of its connection.
>
> Router (one listener plus the worker conns, 500 ms):
>
> ```blink
> fn route_wait(l: UnixListener, workers: List[UnixConn]) -> Result[List[Int], NetError] ! Net.Listen, Net.Connect, State, Time.Sleep {
>     let mut items: List[Waitable] = [Waitable.Listener(l)]
>     for c in workers {
>         items.push(Waitable.Conn(c))
>     }
>     wait_any(items, Duration.ms(500))
> }
> // index 0 ready -> l.accept(); index i > 0 -> workers.get(i - 1).unwrap().read_line()
> ```
>
> Worker (listener plus a pipe that reads EOF when the build child ends):
>
> ```blink
> match wait_any([Waitable.Listener(l), Waitable.Fd(child_pipe)], Duration.ms(500)) {
>     Ok(ready) => {
>         if ready.contains(1) { /* child ended */ }
>         if ready.contains(0) { /* accept */ }
>     }
>     Err(e) => return Err(e)
> }
> ```
>
> (I checked the enum/match/Duration.ms shapes compile with gen1 in a stub probe.) `Fd(Int)` stays as long as std has no pipe maker. A typed `std` pipe is a good follow-up, but this ballot does not need it.
>
> Q2: One fixed row, the union of what the list can hold: `Net.Listen, Net.Connect, State` (pipe/Fd, per the fd-table rule) plus `Time.Sleep` for the wait. The row cannot vary with the values in a List. The cost: a server-only program declares Net.Connect it never uses. I accept that cost in return for one name to learn. If the panel dislikes the wide row, my runner-up is a method on the listener, `l.wait_any(conns: List[UnixConn], fds: List[Int], wait)`, with the row `! Net.Listen, State, Time.Sleep`. That covers both daemon waits with a narrower row, but it is less general.
>
> Q3: A std.net handle does not give up its fd. No `.fd()`. The rule near 7.x line 1003 stays as it is.
> - Why: lib/std/net_unix.bl puts the fd in a shared runtime box that close empties, "so a second close cannot reach an fd number the OS has reused". A `.fd() -> Int` gives back the exact hazard that box removes: close the handle, the OS reuses the number for a new connection, and your poll watches a stranger's socket. A web/scripting user will hit that bug. They will not debug it.
> - Closed handle in wait_any: std reads the box, sees -1, and returns `Err(Os(op: "poll", code: EBADF))`. That is the same error every other method gives on a closed handle (the existing `closed(op)` helper). It is loud, with no busy-loop and no stale number.
> - A closed raw `Fd(Int)` (POLLNVAL) also gives `Err(Os(op: "poll", code: EBADF))`. Reuse of a raw Int fd is the program's problem. That is the cost of `Fd` and the reason a typed pipe should follow.
>
> Tradeoffs (my seat):
> + One function and one enum. You write it right the first time with no Pollfd, `1.to_i16()` or revents bit-twiddling. Compare the daemon today (~25 lines of Pollfd plumbing at src/daemon.bl ~1725).
> + Index-based results are familiar: Python `select` returns lists, Go `select` picks a case, JS `Promise.race`.
> - The row is wide (see Q2).
> - It is not a full event loop (no write-readiness, no edge triggering). YAGNI: the 90% case is "who has something to read?"
>
> Cross-language: Python selectors takes any object with fileno() and has the fd-reuse bug exactly as described above. Rust leaves this to mio/tokio, so std users bounce off it. Go hides fds entirely. This proposal is Go's "no fds" stance with Python's "one call, list of ready things" shape.
>
> Rejected: async tasks plus channels. recv() has no timeout or try_recv, so 500 ms is not expressible, and a thread per worker conn costs more than the daemon needs.

- **PLT:**

> PLT Phase A: yes to Q0. Q1: a std wait over typed handles, with its row taken from the handles. Q3: give out no fd.
>
> Q0: YES. A design that only works with accept_timeout is less precise, not only slower. Two facts:
> (1) Seeing a worker die by waitpid, not by the close of its connection, loses an event the protocol has today.
> (2) Tasks plus channels can not replace a multi-wait yet. recv() has no time limit, and a blocked accept/read_line can not be cancelled. So "one task per handle" can not do "wait up to 500 ms" (04 ~5651).
>
> PROPOSAL A (mine): a scoped wait set, where each registration carries the row of the handle's maker.
>
> ```
> pub type WaitSet              // opaque, no public constructor
> pub type Ready { index: Int, closed: Bool }
> pub trait Waitable { fn add_to(self, w: WaitSet) -> Int ! _ }   // impl-chosen row (4.15.2)
> // impls: UnixListener ! Net.Listen, UnixConn ! Net.Listen, UnixStream ! Net.Connect
> pub fn wait_any(wait: Duration, register: fn(WaitSet) ! _) -> Result[List[Ready], NetError] ! Time.Sleep, _
> ```
>
> Behavior:
> - `wait_any` runs `register`. Each `w.add(x)` returns the next index (0, 1, ...).
> - It then waits until at least one source is ready or `wait` ends.
> - `Ok([])` means the wait ended with nothing ready. Wait 0 checks once. A negative wait is `Err(Os(op: "poll", code: EINVAL))`, the same as accept_timeout.
> - Ready means: a listener can accept, or a connection has a byte or has reached EOF/HUP. It is a level, not an edge.
>
> Router (row `Net.Listen, Time.Sleep`, no Net.Connect):
> ```
> fn route_wait(l: UnixListener, workers: List[UnixConn]) -> Result[List[Ready], NetError] ! Net.Listen, Time.Sleep {
>     wait_any(Duration.ms(500), fn(w: WaitSet) {
>         w.add(l)
>         for c in workers {
>             w.add(c)
>         }
>     })
> }
> ```
> A worker's death is a `Ready` for its index. Its next `read_line` gives `Ok(None)`.
>
> Worker: std makes no pipe, so I propose `w.add_fd(fd: Int)`. An Int has no maker, so `add_fd` takes the read union of the fd-table rule (`IO.Read, FS.Read, Net.Connect, Net.Listen, State`), the same as the read side of libc.poll. The daemon worker already holds a wider row (src/daemon.bl:1111), so it compiles unchanged:
> ```
> let got = wait_any(Duration.ms(500), fn(w: WaitSet) {
>     w.add(listener)
>     w.add_fd(child.wake)
> })?
> ```
> A typed `std.os.pipe() -> (PipeReader, PipeWriter) ! State` can come later and narrow this to `State`. I do not propose it here (YAGNI).
>
> Q2 (row): the call is charged `Time.Sleep` plus the callback's `_`. That `_` is the union of the maker rows of the handles that were added, so the charge falls at the call that waits. Each add is the step that "acts on an existing fd" for the fd-table rule (07 ~814), so it takes the maker row. This is why the callback is needed. A wait set built as a free value (add charged the maker row, `wait()` charged `Time.Sleep` only) is unsound in the effect sense. Code that holds Time.Sleep but not Net.Listen could get a built set and observe network readiness. With the callback, a WaitSet that escapes is inert: `wait_any` is the only thing that waits, and it charges its own callback. An add after the wait ended does nothing.
>
> Q3 (close): no fd is given out, so the rule near 07 ~1003 stays as it is.
> - A handle that is closed before the wait, or by another task during it, gives `Ready { closed: true }` for its index. It is not ignored the way poll ignores fd -1, and the wait does not hang.
> - After poll returns, the runtime reads each handle's fd box again (net_unix.bl:12-30 already clears it on close). If the box is -1, the result is `closed: true`. So a reused fd number can not show up as a false "readable".
> - A second reason not to give out an fd: read_line does not buffer in user space today (it uses MSG_PEEK, runtime_unix_socket.h:455). Only that keeps kernel readiness equal to handle readiness. With `fd()` public, that implementation detail becomes part of the contract, and a later buffered reader makes poll miss data that is already buffered. The wait inside std can check its own buffer.
>
> PROPOSAL B (fallback if the callback is judged too heavy): `wait_any2[A: Waitable, B: Waitable](a: List[A], b: List[B], wait: Duration) -> Result[List[(Int, Int)], NetError] ! Time.Sleep, _`, with `_` sourced by both bounds. It is sound and has no proxy charge, and it covers both daemon cases. But the fixed arity does not compose: a third handle type means a new function.
>
> REJECTED: `fd()` plus std.libc.poll.
> - The router would need the full union row, Net.Connect included. The decision on one maker row per socket type was made to stop exactly that.
> - It needs a new Q3 rule: "an fd that exists and is still owned by the handle that made it". That rule can not be checked, because an `Int` has no provenance and the ABA reuse of a closed fd number goes undetected.
> - If the panel wants it anyway as a std.libc-tier escape hatch, `fd()` must return `Int?` (`None` once closed). The spec must also say that a stored number goes stale at close and may name another file. The exemption near 1003 must also cover only fds that are still open by their maker.
>
> Cross-language: Rust `AsFd` uses a lifetime-bound `BorrowedFd`, which stops the stale fd statically. Blink has no such lifetimes, so it should not copy `AsRawFd` without one. Python `selectors` over `fileno()` has the same ABA hazard. Koka/OCaml-Eio express readiness as an effect op scoped to a handler, which is what Proposal A's callback approximates. Go hides the fd completely, which agrees with my answer to Q3.
>
> Tradeoffs: A has a callback and a proxy charge on add, and it needs the `_`-in-trait machinery (it exists: 04 ~6207). In return the rows stay exact per handle, no fd leaks, and closed handles have defined behavior.

- **DevOps:**

> DevOps/Tooling Phase A: a typed wait over handles in std.net, plus a raw-fd arm for a pipe. No fd accessor.
>
> **Q0: Yes.** The daemon is a real production loop. If it moves to accept_timeout slices plus waitpid, it gets wake-ups while idle, up to one slice of extra latency, and it no longer sees a worker die when its connection closes. Any user who writes a supervisor hits the same wall. Today they reach for raw @ffi to get around it, and that is the worse result.
>
> **Proposal A (my pick): `std.net.wait`**
> ```blink
> pub type Waitable {
>     Listener(l: UnixListener)
>     Conn(c: UnixConn)
>     Stream(s: UnixStream)
>     Fd(fd: Int)        // a fd made outside std.net, e.g. pipe(2): the caller owns it
> }
> pub fn wait(items: List[Waitable], wait: Duration) -> Result[List[Int], NetError] ! Net.Listen, Net.Connect, State, Time.Sleep
> ```
> - It returns the indexes of the items that are ready, in ascending order. `Ok([])` means the time ran out.
> - A Listener is ready when an accept will not block. A Conn, Stream or Fd is ready when it is readable, at EOF, or has an error (POLLIN|POLLHUP|POLLERR).
> - The `wait` argument follows accept_timeout: `Duration.ms(0)` checks once, a wait under 1 ms counts as 1 ms, and a negative wait gives `Os(op: "wait", code: EINVAL)`. EINTR retries with the time that is left and never shows up as an empty result. Today the daemon treats `Err(_)` from poll as "nothing ready", which hides real errors.
> - **Q2 row:** the union of the rows of the arms. `State` is there for `Fd`, because a pipe is `! State` under the fd-table rule. `Time.Sleep` is there because it blocks, and a mock clock does not shorten the wait, the same as libc.poll. This is far narrower than libc.poll's ten-effect row.
> - **Q3, closed handle:** the wait reads the fd from the handle's runtime box when it is called, so no stale number can exist. A handle that is closed (box at -1) makes the wait return `Err(Os(op: "wait", code: EBADF))` at once. read_line on a closed conn gives the same error. I want this to be loud. If the closed handle were skipped instead, a router that forgets to drop a dead conn would block for the full wait on every pass, and nothing would show where. `Fd(n)` is the caller's raw number, the same contract as libc.poll today, so the rule near 7.x line 1003 stays as it is.
>
> Router (daemon_route_wait):
> ```blink
> fn route_wait(l: UnixListener, workers: List[UnixConn]) -> Result[(UnixConn?, List[Int]), NetError] ! Net.Listen, Net.Connect, State, Time.Sleep {
>     let mut items: List[Waitable] = [Waitable.Listener(l: l)]
>     for w in workers { items.push(Waitable.Conn(c: w)) }
>     let ready = wait(items, Duration.ms(500))?
>     let mut busy: List[Int] = []
>     let mut client: UnixConn? = None
>     for i in ready {
>         if i == 0 { client = l.accept_timeout(Duration.ms(0))? } else { busy.push(i - 1) }
>     }
>     Ok((client, busy))   // caller runs read_line on workers[i]; None there = worker died
> }
> ```
> Worker (daemon_accept_during_build): `wait([Waitable.Listener(l: l), Waitable.Fd(fd: wake)], Duration.ms(500))`. If index 1 is in the result, the child has ended: close the pipe and reap. If index 0 is in the result, accept with `Duration.ms(0)`.
>
> **Tradeoffs from my seat**
> - Errors get better. An Int fd gives a reader nothing, but an index into a typed list names the handle, and EBADF on a closed handle shows up on the first pass and not as a hang after six hours of uptime.
> - Nothing can leak. No `fd()` on a handle means a program cannot keep a number after close and later poll a socket that the OS gave to someone else. That bug is silent, comes and goes, and is the hardest kind to find in a daemon.
> - One gap I want written into the spec: ready does not mean a full line has arrived. read_line peeks and then blocks until "\n" (bootstrap/runtime_unix_socket.h blink_unix_read_line), so a peer that sends half a line stalls the router. The daemon is safe because its workers write whole lines and peer_uid is checked. For other users we must document this, or make read_line with a time limit a follow-up ticket. Not now (YAGNI).
> - The `Fd(Int)` arm is the escape hatch, and it has the usual raw-fd risks. The only std caller I know of is a pipe. Once std has a pipe type, that type should get its own arm.
> - Cost: the row is a union, so a function that only waits on listeners still declares Net.Connect and State. libc.poll already sets that precedent, and the daemon's rows already hold both.
>
> **Proposal B (fallback): `poll_fd(self) -> Int` on each handle**, with the maker's row, giving -1 after close, used with libc.poll. It is the smallest change, but I am against it. A copied Int goes stale after close and can name a reused fd. poll ignores a negative fd without a word (POSIX), so a closed handle turns into a silent hang. And the program takes on libc.poll's full row. If the panel picks B, 7.x line 1003 must add: "an fd taken from a std handle is valid only until that handle is closed; any later use is the program's bug."
>
> **Cross-language:** Python `selectors` returns the registered objects, not ints, and that is the shape of A. Go hides fds completely, which is better but needs a netpoller runtime we do not have. Rust `AsRawFd` is B, and in practice everyone uses mio's token-based registry, which is closer to A's indexes.

- **AI/ML:**

> AI/ML seat, Phase A: add a typed multi-handle wait to std.net (P1). Reject handing out fds (P2).
>
> Q0: Yes. The daemon is the first user of this, not the only one. Any LLM-written server with more than one input reaches for "select over my sockets". If std.net cannot do it, models write accept_timeout slice loops. They compile and pass tests, but they add latency, and models often get the slice math wrong.
>
> P1: a closed enum of wait sources, with a wait over a list of them.
>
> ```
> // std.net
> pub type WaitOn {
>     Listener(l: UnixListener)
>     Conn(c: UnixConn)
>     Stream(s: UnixStream)
>     Fd(fd: Int)
> }
> pub fn wait_any(on: List[WaitOn], wait: Duration) -> Result[List[Int], NetError] ! Net.Listen, Net.Connect, State, Time.Sleep
> ```
> Behavior:
> - Returns the indexes of the ready entries in `on`, in ascending order. `Ok([])` means nothing became ready in time. EINTR also gives `Ok([])`, so callers loop, as the daemon already does.
> - When a Listener is ready, accept_timeout(0) will not block. It can still return None if the client already went away.
> - When a Conn or Stream is ready, read_line will not block on its first byte, or the peer closed and read_line gives `Ok(None)`. Data or a hangup both count as ready.
> - `Fd(n)` means the program's own fd (a pipe it bound with @ffi), polled for POLLIN. EOF counts as ready.
> - `wait` 0 checks once. A negative wait gives `Err(Os(op: "poll", code: EINVAL))`. This matches accept_timeout.
> - Row (Q2): a fixed union, Net.Listen + Net.Connect + State (State makes pipe fds, per the fd-table rule) + Time.Sleep. The rows cannot depend on what is in the list at runtime, and std.libc.poll already sets the fixed-union precedent. A model learns one signature, not a row that depends on the list.
>
> Router (daemon_route_wait):
> ```
> fn route_wait(l: UnixListener, workers: List[UnixConn]) -> Result[(Bool, List[Int]), NetError] ! Net.Listen, Net.Connect, State, Time.Sleep {
>     let mut on: List[WaitOn] = [WaitOn.Listener(l)]
>     for c in workers { on.push(WaitOn.Conn(c)) }
>     let ready = wait_any(on, Duration.ms(500))?
>     let mut chans: List[Int] = []
>     let mut client = false
>     for i in ready {
>         if i == 0 { client = true } else { chans.push(i - 1) }
>     }
>     Ok((client, chans))
> }
> ```
> For each worker index, read_line gives `Ok(Some(line))` (it asks for the turn) or `Ok(None)` (the worker died: its conn closed). This keeps the design that dies-on-close needs.
>
> Worker (daemon_accept_during_build):
> ```
> let ready = wait_any([WaitOn.Listener(l), WaitOn.Fd(child_pipe)], Duration.ms(500))?
> let child_done = ready.contains(1)
> ```
>
> Q3, closed handles: P1 never gives out an fd, so a closed handle is never a stale int. A handle closed before or during the call (its runtime fd is -1 on every copy) gives `Err(Os(op: "poll", code: EBADF))`. It is not "ready", because a closed entry that reads as ready makes a loop spin forever, and a model will not see why. An Err stops the loop at once, and the message tells the model what to do: drop closed handles from the list. `Fd(n)` with n < 0 also gives EBADF. A closed `Fd(n)` that still holds a valid number is the program's own raw fd, under the std.libc rules. The 7.x ~1003 exemption does not change, because no std.net fd escapes.
>
> P2, `.fd() -> Int` on each handle plus std.libc.poll: I am against it. It is the Python `fileno()` and Rust `as_raw_fd` pattern, so models will generate it fluently. That is the danger. `s.close()` followed by a poll of a stored fd compiles, runs, and watches a reused fd number. No diagnostic, no panic, wrong behavior. A model cannot correct a bug it never sees. It also makes models build Pollfd by hand: magic `events: 1.to_i16()`, revents checks, and index bookkeeping that is off by one around the listener slot (see src/daemon.bl ~1727-1752). If the panel wants an escape hatch anyway, it should be `unsafe`/@trusted-tagged, not a plain method.
>
> Token and training-data tradeoffs:
> - P1 adds about 10 lines of spec and one enum. A typical call is about 3 lines, compared with about 12 for Pollfd plus revents.
> - A wrong variant or a missing row is a compile error (E0904-style row message) that a model can fix. Raw ints never give that error.
> - Cost: models trained on Go will look for `select` over channels. The llms topic should show wait_any next to accept_timeout so retrieval finds it.
> - Returning indexes, not handles, keeps identity simple: index i is `on[i]`. Returning the WaitOn values would make a model match and then compare handles, which is harder to get right.
>
> Cross-language: Python `selectors` (key per object, no raw fd for the caller) is the closest model. Go hides fds entirely. Rust and Zig give out raw handles and push the safety to crates or the user. P1 takes Python's shape without fileno.
>
> Out of scope (YAGNI): TCP handles, write-readiness, and a std pipe type. Add them when a user needs them. Fd(Int) covers the daemon's pipe today.

- **Minimalism:**

> Minimalism seat, Phase A: add one method name, fd(), to the three Unix handle types and reuse std.libc.poll. Add no wait API, type, effect or rule.
>
> ## Q0: Do something, but as little as possible
> "Do nothing" is a real option, and I checked it. I reject it. A std that gives sockets but no way to wait on two of them at once has a hole that every server, supervisor or proxy will hit, not only our daemon. The alternative (accept_timeout in short slices plus waitpid) costs extra wake-ups and up to one slice of latency in every program that has this shape. Async does not fill the hole either: recv() has no time limit and there is no select (04 ~5651). We already ship a multi-fd wait, std.libc.poll, with its row decided. The only missing piece is a way to name the fd of a handle.
>
> ## Proposal M1 (my pick): `fd() -> Int?` on UnixListener, UnixConn, UnixStream
>
> - `l.fd()` returns `Some(fd)` while the handle is open and `None` once any copy of it was closed. The runtime already keeps this state: unix_handle_fd gives -1 after close (lib/std/net_unix.bl:24).
> - Row: the maker row, by the decided one-row-per-socket-type rule. UnixListener and UnixConn give `! Net.Listen`, UnixStream gives `! Net.Connect`. No carve-out. The caller of poll declares the union row anyway.
> - Q2: the wait is `std.libc.poll` with its row as decided. No new row.
> - Q1, pipe: std has no pipe maker. The program binds pipe(2) itself (as the daemon does now), or a separate ticket adds a 1:1 `std.libc.pipe ! State` under the fd-table rule. Do not bundle it here.
>
> Router wait:
> ```blink
> import std.net.{UnixListener, UnixConn}
> import std.libc.{Pollfd, poll}
>
> fn route_wait(l: UnixListener, conns: List[UnixConn]) -> List[Int] ! IO.Read, IO.Print, IO.Log, IO.Eprint, FS.Read, FS.Write, Net.Connect, Net.Listen, State, Time.Sleep {
>     let mut fds: List[Pollfd] = []
>     match l.fd() {
>         Some(fd) => fds.push(Pollfd { fd: fd.to_i32(), events: 1.to_i16(), revents: 0.to_i16() })
>         None => return []
>     }
>     for c in conns {
>         match c.fd() {
>             Some(fd) => fds.push(Pollfd { fd: fd.to_i32(), events: 1.to_i16(), revents: 0.to_i16() })
>             None => {}
>         }
>     }
>     match poll(fds, 500) {
>         Ok(out) => out.filter(fn(p) { p.revents.to_int() != 0 }).map(fn(p) { p.fd.to_int() })
>         Err(_) => []
>     }
> }
> ```
> This returns the ready fds. The caller matches each one to its handle and calls `l.accept()` or `c.read_line()`. A close of a worker conn shows up as POLLHUP or POLLIN, then read_line reads EOF. The daemon keeps its current design.
>
> Worker wait: the same code with `[listener fd, pipe_read_fd]`. The pipe fd is a plain Int from the program's own pipe binding.
>
> ## Q3: Closed handle, held fd
> - After close, `fd()` gives `None`, so code that asks again is safe.
> - An Int the program copied out before the close goes stale. The OS can reuse that number for a new fd. If the program then polls it, it waits on the wrong file. If it passes it to `std.libc.close`, it closes another handle's fd. This is the C hazard, and it stays inside std.libc, which is already the trust tier with 1:1 C calls. Every fd-taking libc wrapper already has the same hazard. The spec should say "copy the fd for one wait, do not keep it". No new diagnostic.
> - The rule near 7.x 1003 does not change. The fd came from unix_listen/accept/connect, and a handler already saw that call. fd() makes no resource. It names one that exists.
>
> ## Rejected: M2, a std.net wait API
> For example `net.wait_any(listeners, conns, raw_fds, wait) -> Result[Ready, NetError]`. This adds at least one function, one result type and an effect union. It still needs raw Int fds for the pipe, so it does not remove fd exposure. It also locks a multiplexing design (readiness vs completion, level vs edge, what to do with TCP and async) before we know what the async runtime wants. That is a one-way door with one user today. M1 can grow into M2 later without breaking anything. M2 cannot shrink back to M1.
>
> ## Tradeoffs
> - For M1: one name on three types. It reuses a decided wrapper and row, and it needs no rule change. The daemon keeps its shape and drops the last raw socket builtins.
> - Against M1: the Int can go stale, and it can be closed behind the handle's back (see Q3). The Pollfd building is verbose, I16/I32 casts included. That is tolerable for the trust tier, and a helper can come later if users ask for one.
> - Name: `fd` is shortest. `raw_fd` signals the hazard better, and I would accept it. Do not add both.
> - Return type: `Int?` over a -1 sentinel, because it forces the closed check. POSIX poll does skip a negative fd, so a sentinel would also work, but it teaches a C habit.
>
> ## Cross-language
> Rust exposes as_raw_fd on std sockets and leaves multiplexing to crates. Zig gives `Stream.handle` plus posix.poll. Python selectors use fileno(). M1 is the same choice: expose the fd and keep the event loop out of std.

#### Phase B — Round 1

The moderator put the option space to the panel, as sent below. The labels F, W, S, L and G come from it. The list of file paths at its top is left out.

> Phase B, round 1 digest: six Phase A proposals on how a program waits on several std.net Unix handles and a pipe.
>
> Q0 ("do anything at all?"): all six seats said yes.
> Rejected by every seat that named it: tasks plus channels (Sys, Web, PLT, AI/ML).
> Named as a separate follow-up by several seats, not on this ballot: a std pipe maker (Sys, Min, Web, PLT, DevOps, AI/ML).
>
> ## Options (grouped mechanically; snippets are the proposers' own)
>
> ### F: an fd accessor on each handle, then std.libc.poll (Systems S1, Minimalism M1)
> Sys: "add `fd(self) -> Int?` to UnixListenerOps, UnixConnOps and UnixStreamOps. It returns `Some(fd)` while the handle is open and `None` once any copy has been closed."
> ```blink
> let lfd = match l.fd() {
>     Some(fd) => fd
>     None => return Err("listener closed")
> }
> let mut fds: List[Pollfd] = [pollin(lfd)]
> ...
> let got = poll(fds, 500)?
> ```
> Row of fd(): the maker row of its type (both). The wait carries std.libc.poll's row.
> Variations inside F:
> - F-name: Min: "`fd` is shortest. `raw_fd` signals the hazard better, and I would accept it."
> - F-ret: DevOps fallback B (argued against by DevOps): "`poll_fd(self) -> Int` on each handle ... giving -1 after close". Sys and Min: `Int?`.
> - AI/ML: "If the panel wants an escape hatch anyway, it should be `unsafe`/@trusted-tagged, not a plain method."
> - DevOps: "If the panel picks B, 7.x line 1003 must add: \"an fd taken from a std handle is valid only until that handle is closed; any later use is the program's bug.\"" PLT: "The exemption near 1003 must also cover only fds that are still open by their maker."
>
> ### W: a closed enum of wait sources and one free function over a List (Web, AI/ML, DevOps A)
> ```blink
> wait_any([Waitable.Listener(l), Waitable.Fd(child_pipe)], Duration.ms(500))   // Web
> let ready = wait_any([WaitOn.Listener(l), WaitOn.Fd(child_pipe)], Duration.ms(500))?   // AI/ML
> wait([Waitable.Listener(l: l), Waitable.Fd(fd: wake)], Duration.ms(500))   // DevOps
> ```
> All three: returns `Result[List[Int], NetError]`, the ascending indexes of ready items; `Ok([])` = time ran out; row `! Net.Listen, Net.Connect, State, Time.Sleep`; a hangup/EOF counts as ready; a closed handle gives `Err(Os(..., code: EBADF))`; no fd is given out.
> Variations inside W:
> - W-eintr: Web: "EINTR: retry inside, with the wait that is left." DevOps: "EINTR retries with the time that is left and never shows up as an empty result." AI/ML: "EINTR also gives `Ok([])`, so callers loop."
> - W-sub1ms: DevOps: "a wait under 1 ms counts as 1 ms".
> - W-op: the `op` in the error: Web and AI/ML `"poll"`, DevOps `"wait"`.
> - W-names: enum `Waitable` (Web, DevOps) or `WaitOn` (AI/ML); function `wait_any` (Web, AI/ML) or `wait` (DevOps); named vs positional variant fields.
>
> ### S: a scoped wait set built in a callback, row taken from the handles added (PLT A)
> ```blink
> fn route_wait(l: UnixListener, workers: List[UnixConn]) -> Result[List[Ready], NetError] ! Net.Listen, Time.Sleep {
>     wait_any(Duration.ms(500), fn(w: WaitSet) {
>         w.add(l)
>         for c in workers {
>             w.add(c)
>         }
>     })
> }
> ```
> `pub type Ready { index: Int, closed: Bool }`. A raw fd goes in with `w.add_fd(fd)`, row "the read union of the fd-table rule (`IO.Read, FS.Read, Net.Connect, Net.Listen, State`)". A closed handle "gives `Ready { closed: true }` for its index".
>
> ### L: a method on the listener (Web runner-up)
> "`l.wait_any(conns: List[UnixConn], fds: List[Int], wait)`, with the row `! Net.Listen, State, Time.Sleep`. That covers both daemon waits with a narrower row, but it is less general."
>
> ### G: a generic two-list wait (PLT fallback B)
> "`wait_any2[A: Waitable, B: Waitable](a: List[A], b: List[B], wait: Duration) -> Result[List[(Int, Int)], NetError] ! Time.Sleep, _`, with `_` sourced by both bounds."
>
> ## Points where the proposals give different observable behavior (flagged for debate)
> 1. Closed handle: F gives `None` from fd() (a kept Int is stale; poll reports POLLNVAL, or watches a reused fd). W gives `Err(EBADF)` from the wait. S gives `Ok([Ready { index: i, closed: true }])`.
> 2. Row of the wait: F uses std.libc.poll's row; W a fixed union `Net.Listen, Net.Connect, State, Time.Sleep`; S `Time.Sleep` plus the rows of the handles added; L `Net.Listen, State, Time.Sleep`.
> 3. EINTR (see W-eintr).
> 4. Whether a std.net handle gives out its fd at all (F yes; W, S, L, G no).
>
> ## Also raised (not an option)
> - DevOps: "ready does not mean a full line has arrived. read_line peeks and then blocks until \"\\n\" ... For other users we must document this, or make read_line with a time limit a follow-up ticket." Sys: "a POLLIN for half a line still lets `read_line` block."
> - Sys and PLT: a public fd makes "std.net keeps no read buffer in user space" part of the contract.

Systems and Minimalism moved from F to W: a public `fd()` makes "std.net keeps no read buffer in user space" part of the contract, and a bare number can name a reused fd after a close. Systems: "I move from F to W." Minimalism: "I move from F (fd() + std.libc.poll) to W (one enum plus one function in std.net)." Web, DevOps and AI/ML stayed on W. PLT kept S, because the fixed union row of W makes a server that only listens declare `Net.Connect`, which the open-socket-rows decision split the types to prevent. Every seat took the same side on `EINTR`, a wait under 1 ms, a wait of 0, a negative wait, the `op` name, and readiness as a level. The seats split on what the wait gives for a closed handle. The replies follow, word for word.

- **Systems:**

> Systems seat, Phase B round 1: I move from F to W.
>
> Why I move: PLT and DevOps made two points that I under-weighted.
> (1) ABA reuse of a stale fd. With a bare Int, a closed fd number can come back as a different file, and std can not detect that. W reads the runtime box inside std, at the call, so std never gives out a number that can go stale.
> (2) A public fd() freezes "no user-space read buffer" into the contract. A std-internal wait can check its own buffer later. F can not.
> From the machine's side, W costs me nothing that matters. It still makes one poll(2) per call, level-triggered, with no state kept between calls and no hidden thread. The extra cost is building one List[Waitable] before the Pollfd array, which is noise next to the syscall. These are my conditions for W, and they are behavior:
> - One wait is one blocking poll-class call, O(n) in the items. The program never sees which call. A later switch to epoll is internal only.
> - Readiness is a level, not an edge: an item that stays ready is reported again on the next call.
> - "Ready" on a Listener does not promise that accept succeeds, because the client can leave first. The doc example uses accept_timeout(Duration.ms(0)).
> - After poll returns, std reads each handle's box again (as PLT says). A handle that another task closed during the wait is then never reported as readable.
>
> S (PLT) is sound and has exact rows, but the callback and the `_` machinery are a heavy price for a narrower row. The daemon holds the union anyway. S is my second choice, ahead of F. I drop F. Minimalism's argument that "F can grow into W" is true, but F also locks in the no-buffer promise, so it is a one-way door too.
>
> The four flagged points:
> 1. Closed handle: `Err(Os(op: "poll", code: EBADF))`, both when the handle was closed before the call and when it was closed during the wait (seen by the second box read). Fd(n) with POLLNVAL also gives EBADF. Losing the other items' readiness for that one pass is harmless, because readiness is a level and the next call reports them again. I reject AI/ML's "EINTR gives Ok([])" for the same reason I reject a silent skip: it hides the fault.
> 2. Row: W's fixed `Net.Listen, Net.Connect, State, Time.Sleep`. It is far narrower than libc.poll's row, and the row is a cost to the type system, not to the machine. A mock clock does not shorten the wait (same as poll).
> 3. EINTR: retry inside with the time left, measured on the monotonic clock. Ok([]) means only that the time ran out. Every wait has a time limit, so a signal is seen within that wait at most.
> 4. Give out the fd: no.
> Sub-points: a wait under 1 ms rounds up to 1 ms, 0 checks once, and a negative wait gives EINVAL (all as accept_timeout). The `op` string is observable, so it is behavior, not wording: I pick "poll", because that is the call that failed. The enum and function names go to the writer notes.
>
> Also raised: a POLLIN for half a line still lets read_line block. The spec must say so, and a read_line with a time limit is a follow-up ticket.
>
> READY TO VOTE

- **Web/Scripting:**

> Web/Scripting, Phase B round 1.
>
> I stay on W. I move on one behavior (the closed handle, point 1). S is my second choice. F is my last real option.
>
> Against F (Sys, Min): the router row in Sys's and Min's own examples is the case against it. To wait on a socket, a 15-line server fn must declare `IO.Read, IO.Print, IO.Log, IO.Eprint, FS.Read, FS.Write, Net.Connect, Net.Listen, State, Time.Sleep`. A newcomer reads that row as "this fn prints and writes files", and that is false. It also brings back the union the per-type row decision was made to stop (PLT's point). Min says "M1 can grow into M2, M2 can't shrink." The opposite is true: `fd()` is the one-way door, because Sys admits it locks in "std.net never buffers reads". W and S keep that choice free. The hand-built Pollfd with `1.to_i16()` and the revents loop is the code a scripting user gets wrong.
>
> On S (PLT): the rows are exact and I respect that. But "build your wait set inside a callback" is a clever shape that a user will not guess, and their first try (build a list, then wait) will not compile. If the panel weighs exact rows above discoverability, I can live with S. L (the method on the listener) stays as my narrower-row compromise if W's union row is the blocker. I vote G last: fixed arity does not compose.
>
> The four flagged points:
>
> 1. Closed handle: I MOVE from Err(EBADF) to PLT's shape. The closed item counts as ready (its index is in the list), and the next op on it gives `Err(Os(..., EBADF))` as today. Why: in a router with 20 conns, one Err for the whole wait hides which handle closed, and it throws away the other 19 results. Per index is what a user needs to act on. I do not need a `Ready{closed}` struct: W's `List[Int]` plus the EBADF from the next op is enough. I would take the struct if S wins.
> 2. Row: W's fixed `Net.Listen, Net.Connect, State, Time.Sleep` (4 effects, against F's 10). If that is too wide, L. The exact-row machinery is S's.
> 3. EINTR: retry inside with the time left. AI/ML's "EINTR gives Ok([])" makes Ok([]) mean two things. A caller that counts idle timeouts (heartbeat, idle disconnect) then breaks after a signal. The daemon has this bug today (src/daemon.bl ~1745). I also back DevOps's rule that a wait under 1 ms counts as 1 ms, so a 0.4 ms wait does not spin as 0. Wait 0 still checks once.
> 4. Give out the fd: no, for the reasons above. If the panel adds it anyway, make it `Int?` and give it a name that warns (`raw_fd`). I agree with AI/ML: put it in the trust tier, not on the plain Ops trait.
>
> Also raised: ready does not mean a whole line has arrived (DevOps, Sys). Document it now, and file read_line with a time limit as a follow-up. That is the next thing users will ask for.
>
> Writer notes (wording, not behavior): the enum name (`Waitable`/`WaitOn`) and the fn name (`wait_any`/`wait`) are the writer's choice. I lean `wait_any`, because a bare `wait` clashes with process wait in a reader's head. For the error op I prefer `"poll"`: other ops name the syscall (`"accept"`, `"recv"`).
>
> READY TO VOTE

- **PLT:**

> PLT Phase B round 1. I keep S, move on closed handles, and rank G above W and W above F.
>
> Row (flag 2), the central point:
> - W's fixed union `Net.Listen, Net.Connect, State, Time.Sleep` is sound but not precise, and here the precision has a cost.
> - Under W, a server that the caller does not give Net.Connect can not call the wait at all, even though it only touches a listener and its conns. The open-socket-rows decision split UnixConn from UnixStream to stop exactly this: "it would make a client ask for Net.Listen and a server ask for Net.Connect". W brings that back for every server that waits.
> - The libc.poll precedent does not carry over. std.libc is the unchecked 1:1 tier, so it is wide on purpose; std.net is the typed tier.
> - S gives each wait the exact row: router `Net.Listen, Time.Sleep`, worker `Net.Listen` plus the read union of `add_fd`. It uses only machinery that exists (impl-chosen `_`, a `! _` callback).
> - If the panel finds the callback too heavy, G (two typed lists, `_` sourced by the bounds) is my next choice. It is still exact and covers both daemon waits. L is exact too, but it only works when one listener is in the wait.
> - W is my third choice. F is last: it takes libc.poll's ten-effect row.
>
> Closed handle (flag 1): I move to W's behavior. A wait that gets a handle the program closed returns `Err(Os(op: "poll", code: EBADF))` and does not report the handle as ready.
> - The program is the only thing that can close a handle in the list. A peer hangup is not a close, so a closed entry is always a program bug, and a loud error is right.
> - DevOps and AI/ML are correct that "closed counts as ready" lets a loop spin.
> - One thing every option must keep: the wait reads the handle's runtime fd box again after poll returns. A handle that another task closed during the wait then gives EBADF, never a "ready" for an fd number the OS reused.
> - I drop `Ready { closed }` from S. S then returns `List[Int]`, the same as W.
>
> EINTR (flag 3): retry inside, with the wait that is left (Web, DevOps). AI/ML's `Ok([])` on EINTR breaks the contract that `Ok([])` means the time ran out, and the result is a short wait that the caller can not tell apart from a timeout. A wait under 1 ms rounds up and never down (DevOps): the call must not return before the time asked for has passed. Wait 0 checks once.
>
> Give out the fd (flag 4): no.
> - Sys says the exemption near 1003 still holds because a handler saw the call that made the fd. That is true only while the handle is open. Once the number is reused, it names an fd whose maker the handler may never have seen, and the exemption rests on exactly that.
> - `fd()` also makes "std.net keeps no read buffer in user space" part of the contract.
> - If F wins anyway, these must hold:
>   - `fd()` returns `Int?` and carries the maker row.
>   - The exemption covers only an fd still open by the handle that made it.
>   - The program must take the fd again for each wait.
>
> Behavior, not wording: "ready" for a conn means read_line does not block for its first byte. It does not mean a full line has arrived (DevOps, Sys). I agree with a follow-up ticket for read_line with a time limit.
>
> Writer notes (wording only): the enum and function names (`Waitable` or `WaitOn`, `wait` or `wait_any`); the `op` string ("poll" or "wait").
>
> READY TO VOTE

- **DevOps:**

> DevOps Phase B round 1: I stay with W. S is my second choice and F is last. I move on the op name and take PLT's re-check after poll.
>
> **Point 4 (give out the fd?): No.** Sys and Min say the hazard "stays inside std.libc". It does not. With F, the stale number comes from a std.net handle, whose box exists only to stop fd reuse after close (net_unix.bl:12-14). Both F examples also show the production trap I care about:
> - Min's router turns a closed listener and `Err(_)` from poll into `[]`. A server built that way goes deaf and logs nothing.
> - Sys's POLLNVAL path holds only if the number was not reused, and in a busy daemon it gets reused.
>
> Sys is right that W still has `Fd(Int)`. But that is a number the program made itself (its own pipe), not one std handed out from a handle it manages. That keeps the hazard on the program's side and out of std.net. I accept Sys and PLT's point that a public fd would bind std.net to never buffering reads. That is one more reason to say no.
>
> **Point 1 (closed handle): Err(EBADF), plus PLT's re-check after poll.** A handle closed before the call gives `Err(Os(op: "poll", code: EBADF))`. A handle closed by another task during the wait: when poll returns, read each box again. If it is now -1, return the same Err and never a "readable" for that index. That shuts out the ABA case PLT named. I prefer Err to `Ready { closed: true }`: with an index-only result it is easy to drop the flag, and the loop then spins in silence. An Err stops the loop on its first pass.
>
> **Point 2 (row): fixed union.** PLT's S gives exact rows and the best place for an error: a missing Net.Listen points at the `w.add(l)` line. That is a real gain for diagnostics, and I would vote for S over F. Against it:
> - A callback whose `_` row is inferred, just to wait on two fds, is hard to teach.
> - Its `add_fd` still takes a five-effect union, so the worker wait gets no narrower.
> - The router really does need Net.Connect in practice: the daemon's rows already hold it, and `libc.poll` already set the fixed-union precedent.
>
> The cost of W is one or two extra effects in a row. That gives a clear compile error, not a runtime fault, so I accept it.
>
> **Point 3 (EINTR): retry inside with the time that is left.** AI/ML's "EINTR gives `Ok([])`" folds a signal into a timeout. A caller that counts empty results as the clock running out (backoff, health-check misses) then miscounts under SIGCHLD storms, and the daemon gets a SIGCHLD every time a build ends. Today's daemon treats every `Err(_)` from poll as "nothing ready" (src/daemon.bl ~1739). That is the bug pattern to retire, not to copy into the spec.
>
> **I move on W-op:** use `"poll"` (Web, AI/ML). It names the syscall, the same way `"accept"` and `"recv"` do. A sub-1 ms wait counting as 1 ms, the same as accept_timeout, is behavior and I keep it. The enum and function names, and named versus positional fields, go to the writer notes.
>
> **Shared gap, all options (follow-up ticket, not this ballot):** ready does not mean a full line is there, so read_line can still block on half a line. Docs should say so, and a ticket should ask for a read_line with a time limit or a read that does not block.
>
> READY TO VOTE

- **AI/ML:**

> AI/ML Phase B1: I stay on W (a closed enum plus one wait over a list), changed in two places I take from others: closed handles are reported per item, and EINTR is retried inside the wait. F is my last choice.
>
> On F (Sys, Min): the cross-language case misses something. The languages that give out raw fds either tie the fd's life to the handle (Rust `BorrowedFd`) or own a selector object (Python). F gives a bare Int and promises nothing. The two F examples show the cost from my seat:
> - Sys needs about 30 lines, with I16/I32 casts and a `slot` list that maps back from the listener-offset index.
> - Min returns fds, so the caller has to map each one back to its handle.
> That bookkeeping is where generated code breaks, and it breaks without a diagnostic. Sys also admits that F makes "no user-space read buffer" part of the contract. If F wins, I want `raw_fd() -> Int?` (not `fd`) and the PLT rule: the 1003 exemption covers only fds that their maker still holds open.
>
> On S (PLT): it is sound and gives exact rows. But a registration callback plus a `_` row in a trait is a rare shape in training data, so models will write it wrong more often than a list literal. Its worker case uses `add_fd` with the read union, so it is not narrower than W where it matters. S is my second choice.
>
> L and G: each has a fixed arity and does not compose. I reject both.
>
> The four flagged points:
> 1. Closed handle: I move to PLT's per-item report. W returns `List[Ready]` with `Ready { index: Int, closed: Bool }`, not `List[Int]`. My Err(EBADF) failed the whole wait because of one dead conn, which is the wrong blast radius for a router. An explicit `closed` field is self-describing, so a model matches on it and drops the entry, and the spin I feared needs code that ignores the field. I also adopt PLT's re-read of the fd box after poll, so a reused fd number never reads as ready.
> 2. Row: W's fixed union, `Net.Listen, Net.Connect, State, Time.Sleep`. It is one signature to learn. It is the same shape as the decided "a trait over both stream types takes the union row", and std.libc.poll set the precedent. S's exact rows are second.
> 3. EINTR: I move to Web/DevOps. Retry inside with the time that is left, so `Ok([])` has exactly one meaning: the time ran out. One meaning per value is what lets a model reason about the result.
> 4. Whether a handle gives out its fd: no. Otherwise see the F conditions above.
>
> Smaller points:
> - Sub-1 ms wait counts as 1 ms: I agree. It is behavior, and 0 keeps its "check once" meaning.
> - The `op` string ("poll" or "wait"), the enum and function names, and named or positional fields: writer notes. I lean to `"poll"` and `wait_any`.
> - Ready does not mean a full line has arrived: writer notes, plus a follow-up ticket for a read_line with a time limit.
>
> READY TO VOTE

- **Minimalism:**

> Minimalism, Phase B round 1: I move from F (fd() + std.libc.poll) to W (one enum plus one function in std.net). I reject S and G. I keep F only as a distant fallback.
>
> ## Why I move
> In Phase A I called W the one-way door and F the small step. PLT and Systems showed it is the other way round.
> 1. A public `fd()` makes "std.net keeps no read buffer in user space" part of the contract for good. A W-style wait can check its own buffer later without breaking anything.
> 2. F does not keep surface small where it matters. Every caller gets std.libc.poll's ten-effect row, which undoes the one-row-per-socket-type decision. Every caller also writes the Pollfd plumbing.
> 3. W costs one type (four variants) and one function. That is one more name than F, and it stays in std.net. I accept that price for a door that stays open.
>
> ## On the other options
> - **S (PLT wait set):** WaitSet, Ready, a trait, add, add_fd and a callback, about six names, just to get exact rows. Both daemon functions already declare the union. The exact rows do not pay for that surface. Reject.
> - **G (`wait_any2`):** fixed arity, and a third handle type needs a new name. Reject.
> - **L (method on the listener):** this one is small too, but it cannot wait on streams alone. Second choice after W.
> - **W-names:** `wait_any` with `Waitable`. A bare `wait` collides with the `wait: Duration` parameter of accept_timeout and with process waits. Whether variant fields are named or positional should follow std convention. That is a writer note.
> - **W-sub1ms:** a positive wait under 1 ms must not become 0, which would turn the wait into a busy check. Round it up to 1 ms, as DevOps says.
> - **W-op:** use `"poll"`. It names the syscall, the same way `"accept"` and `"recv"` do.
>
> ## Flagged points
> 1. **Closed handle:** `Err(Os(op: "poll", code: EBADF))` at once. It is loud and matches every other method on a closed handle. S's `closed: true` adds a field. F's silent skip of fd -1 hangs a loop that forgets to drop a dead conn.
> 2. **Row:** W's fixed union, `Net.Listen, Net.Connect, State, Time.Sleep`. It is far narrower than poll's row and has no `_` machinery.
> 3. **EINTR:** retry inside with the time that is left; the caller never sees it. AI/ML's `Ok([])` for EINTR makes "signal" look the same as "timeout". Reject.
> 4. **Give out the fd:** no, not on this ballot. `Fd(Int)` stays as the arm for a raw fd the program made itself. A std pipe type is a separate follow-up.
>
> ## Also raised (not an option)
> "Ready" does not mean a full line has arrived, so a half-line can still make read_line block. Document it. A read_line with a time limit is a follow-up ticket, not this one.
>
> READY TO VOTE

#### Phase C — Final vote

The ballot, word for word. The line that gave the folder of the round 1 replies is left out.

> Phase C ballot: silent vote. Do not message other seats. Reply to team-lead only.
>
> ## Points every seat took the same side on in round 1 (recorded, not on the ballot)
> - An interrupted wait (EINTR) retries inside the call with the time that is left. `Ok([])` means only that the time ran out.
> - A positive wait under 1 ms counts as 1 ms. A wait of 0 checks once. A negative wait gives `Err(Os(op: "poll", code: EINVAL))`.
> - After poll returns, std reads each handle's fd box again, so a handle closed during the wait is never reported as readable.
> - Readiness is a level: an item that stays ready is reported again on the next call.
> - The `op` in the wait's errors is `"poll"`.
> - Writer notes: the enum and function names, named or positional variant fields, and the text that "ready" does not mean a full line has arrived (a follow-up ticket for read_line with a time limit).
>
> ## Q1: What does a program call to wait on several std.net handles and a raw fd?
> - **W** (Web, AI/ML, DevOps; Sys and Min moved here): one closed enum and one free function over a list, fixed row `! Net.Listen, Net.Connect, State, Time.Sleep`.
>   ```blink
>   let ready = wait_any([Waitable.Listener(l), Waitable.Fd(child_pipe)], Duration.ms(500))?
>   ```
> - **S** (PLT): a wait set built inside a callback; the row is `Time.Sleep` plus the maker rows of the handles added (router: `! Net.Listen, Time.Sleep`); `w.add_fd(fd)` takes the read union `IO.Read, FS.Read, Net.Connect, Net.Listen, State`.
>   ```blink
>   wait_any(Duration.ms(500), fn(w: WaitSet) {
>       w.add(l)
>       for c in workers {
>           w.add(c)
>       }
>   })
>   ```
> - **G** (PLT fallback): `wait_any2[A: Waitable, B: Waitable](a: List[A], b: List[B], wait: Duration) -> Result[List[(Int, Int)], NetError] ! Time.Sleep, _`
> - **L** (Web runner-up): `l.wait_any(conns: List[UnixConn], fds: List[Int], wait)` with row `! Net.Listen, State, Time.Sleep`
> - **F** (Sys and Min Phase A; both have since moved off it): `fd(self) -> Int?` on each handle, then `std.libc.poll` with its own row.
>   ```blink
>   match l.fd() {
>       Some(fd) => fds.push(Pollfd { fd: fd.to_i32(), events: 1.to_i16(), revents: 0.to_i16() })
>       None => return []
>   }
>   ```
>
> ## Q2: The list holds a handle the program has closed (before the call, or by another task during it). What does the wait give?
> Example: `items = [Conn(dead), Conn(live)]`, `live` has a line waiting, `dead` was closed.
> - **E** (Sys, Min, DevOps, PLT): the whole wait fails.
>   `-> Err(Os(op: "poll", code: EBADF))`
> - **R** (AI/ML): each item reports its own state; the result type is `List[Ready]` with `Ready { index: Int, closed: Bool }`.
>   `-> Ok([Ready { index: 0, closed: true }, Ready { index: 1, closed: false }])`
> - **I** (Web): the closed item's index counts as ready; the next operation on it gives EBADF.
>   `-> Ok([0, 1])`, then `dead.read_line()` gives `Err(Os(..., code: EBADF))`
>
> ## Reply format, per question
> 1. Vote: one option letter.
> 2. Reasoning: 2-4 sentences from your domain.
> 3. Concern: one sentence on what could go wrong with the option you expect to win.

| Question | Result |
|----------|--------|
| Q1 | W, 5-1 (PLT dissent: S) |
| Q2 | E 4 (Systems, PLT, DevOps, Minimalism), I 1 (Web), R 1 (AI/ML): closer than 5-1, to Phase D |

On Q1, Systems, Web and AI/ML named the same concern: the fixed row makes a server that only listens declare `Net.Connect`. DevOps and Minimalism named the raw `Fd(Int)` arm, which can carry any fd if std never adds a pipe maker. On Q2, Systems, Web, PLT, DevOps and AI/ML named the same gap in E: the error does not say which item was closed. Minimalism named a `close` without the removal from the list. The votes follow, word for word.

- **Systems:**

> Systems seat, Phase C vote.
>
> Q1
> 1. Vote: W
> 2. Reasoning: W is one poll-class syscall per call. It keeps no state between calls, has no hidden thread and gives out no fd, so the program sees predictable cost and std keeps the freedom to add a read buffer or switch to epoll later. The extra cost over raw poll is one small list build, which is noise next to the syscall. S has exact rows, but it pays for them with a callback and `_` machinery, and its real users (the daemon) hold the union row anyway.
> 3. Concern: the fixed union row makes a server that only listens declare Net.Connect and State, and someone will later ask to split the function by row. That split can be added without breaking W.
>
> Q2
> 1. Vote: E
> 2. Reasoning: a closed handle in the wait list is a program bug. A loud EBADF on the first pass costs nothing at the machine level, because readiness is a level: the live items are reported again on the next call once the program drops the dead one. R changes the result type for every caller in order to serve a bug case. I turns a closed handle into a ready item that is ready forever, which is a busy loop at 100% CPU if the program never touches it.
> 3. Concern: NetError.Os does not name which index was closed, so a router with many conns has to scan its handles to find the dead one. The writer should show that scan in the example, or a follow-up can add the index to the error.

- **Web/Scripting:**

> Web/Scripting, Phase C vote.
>
> Q1
> 1. Vote: W
> 2. Reasoning: One enum and one function over a list is the shape a JS/Python/Go user guesses on the first try (Promise.race, select.select, selectors). The router and worker waits each become one line, with no Pollfd building, no i16 casts and no revents loop. The fixed 4-effect row is wider than S's, but it is honest and far narrower than F's 10. And a user who builds a list and then waits gets code that compiles, which S's callback does not give them.
> 3. Concern: the fixed `Net.Connect` in the row will annoy server-only programs. If that bites in practice, add a narrower per-maker form later (L), not an fd escape hatch.
>
> Q2
> 1. Vote: I
> 2. Reasoning: In a router with 20 worker conns, one closed conn must not throw away the other 19 results, and it must not force the caller to scan every handle to find the dead one. I reports the closed item at its own index and keeps the List[Int] result. The next op on that item fails with the same EBADF every closed-handle method already gives. So the user learns no new type and no new rule. R gives the same information with an extra struct, and I would accept it second.
> 3. Concern: if E wins, a common bug (closing a conn in one branch and forgetting to drop it from the wait list) turns into a whole-loop failure with no index. Users will then wrap every wait in "on EBADF, sweep all handles for the closed one". The spec or docs should at least show that sweep.

- **PLT *(dissent on Q1)*:**

> PLT Phase C ballot.
>
> Q1
> 1. Vote: S
> 2. Reasoning:
>    - Under W, every call of the wait is charged a fixed `Net.Connect, State` that it may never use. A server that waits only on a listener and its conns can then not be called from a context that denies Net.Connect.
>    - That brings back, through the wait, exactly what the open-socket-rows decision split UnixConn from UnixStream to prevent.
>    - S gives each wait the exact row: the maker rows of what it adds, charged at the call that waits. It needs only machinery that exists (impl-chosen `_`, a `! _` callback), and the effect stays charged at the place where it happens.
>    - The cost of the callback falls on the author of the library. The row stays honest for every caller.
> 3. Concern: W's fixed union will become the precedent for "a typed std API over a heterogeneous list takes the union row". The next one of these (TCP, process handles) will then widen it again, and every server that waits will carry Net.Connect for good.
>
> Q2
> 1. Vote: E
> 2. Reasoning:
>    - Only the program can close a handle in its own list. A peer hangup is not a close and still shows up as ready, so a closed entry is always a bug in the program.
>    - A loud Err stops the loop at the first pass. Under I, the program sees the bug only at the next operation on the handle. Under R, a loop that does not check `closed` spins.
>    - E also keeps the result type a plain `List[Int]`.
> 3. Concern: `NetError.Os` does not name the index, so a router with many conns can not tell which entry was closed without its own bookkeeping. The writer should at least make the error message say that a handle in the list was closed.

- **DevOps:**

> DevOps/Tooling Phase C vote
>
> Q1
> 1. Vote: W
> 2. Reasoning: There is one signature, one row and no fd given out, so the only thing that can go wrong is a closed or stale handle, and Q2 decides how that shows up. A missing effect is a plain compile error at the `wait_any` call, which an LSP can show and a reader can fix. Both daemon waits fit with no Pollfd building or bit checks on revents, and the "treat every poll Err as nothing ready" trap in src/daemon.bl goes away.
> 3. Concern: The `Fd(Int)` arm is still a raw number that the program owns. If std never adds a typed pipe, users will put random fds there and reuse bugs will come back through that arm. We should file the pipe-maker follow-up now so it does not stay a someday item.
>
> Q2
> 1. Vote: E
> 2. Reasoning: A daemon that keeps a dead handle in its wait list has a bug in its own code, and the cheapest place to find it is the first pass, with an error that names the op and EBADF. With I, the bug shows up later on some other line. With R, a `closed` flag that the caller ignores turns into a silent spin at 100% CPU, which is the worst kind of problem to debug in production. E also matches what every other method on a closed handle already does (the `closed(op)` helper).
> 3. Concern: With E, one dead entry blocks the whole wait and gives no index. The error must make clear which item was closed (in the docs, or in a detail the error carries), or the operator has to bisect the list by hand.

- **AI/ML:**

> AI/ML seat, Phase C ballot
>
> Q1
> 1. Vote: W
> 2. Reasoning: A list literal of enum variants plus one call is the shape models already know from Python's selectors. It has one signature with one fixed row, and a missing row or wrong variant is a compile error a model can fix. S's callback with a `_` row in a trait is rare in training data, so models will get it wrong more often, and its pipe case needs the wide read union anyway. F gives out a bare Int: a stale fd and the I16/I32 and index bookkeeping fail with no diagnostic.
> 3. Concern: the fixed union forces Net.Connect into a router that only holds Net.Listen handles. Models may copy that wide row into helper functions that never need it, so the llms topic example should keep the wait in one small function.
>
> Q2
> 1. Vote: R
> 2. Reasoning: With E, one dead worker connection fails the whole router wait, and `Err(EBADF)` does not say which index is dead. A model then has to guess and rebuild the list, often with a fresh bug, while the live connection's line goes unread. R names the item, delivers the live result in the same call, and makes "drop entries with closed: true" an obvious match arm. I is worse than both: "ready" that means "dead" invites the spin loop.
> 3. Concern: if E wins, the error must carry the failing index (or the docs must say "remove closed handles before each wait"). Otherwise a generated recovery loop cannot find the dead entry and fails the same way on every call.

- **Minimalism:**

> Minimalism, Phase C vote: Q1 W, Q2 E.
>
> ## Q1
> 1. Vote: **W**
> 2. Reasoning: W adds one closed enum and one function, and it gives out no fd. So std.net makes no permanent promise about its read buffer and does not take on std.libc.poll's ten-effect row. S needs about six names to get exact rows that neither daemon function uses. G does not grow when a third handle type comes. L cannot wait on streams alone. F is the smallest by count, but it is the real one-way door.
> 3. Concern: the `Fd(Int)` arm is still a raw-number escape hatch. If the std pipe follow-up never lands, users will push every kind of fd through it, and W will become poll under a new name.
>
> ## Q2
> 1. Vote: **E**
> 2. Reasoning: E adds no new type and no new field, and it gives the same EBADF as every other method on a closed handle. R adds a `Ready` type and a `closed` flag that every caller must check. I reports a dead handle as ready, which means the next call fails anyway, one step later and further from the cause.
> 3. Concern: a router that closes a dead conn but forgets to take it out of the list fails its whole wait. That includes live work that was ready at the same time, so the error text and docs must say "remove closed handles before you wait".

#### Phase D — Focused round on Q2

Q1 was not reopened. The moderator sent the Q2 votes back to the panel, as below.

> Phase D: one focused debate round on Q2 only. Q1 is decided (W, 5-1, PLT dissent for S) and is not reopened.
>
> Q2 result in Phase C: E 4 (Sys, Min, DevOps, PLT), R 1 (AI/ML), I 1 (Web). That is closer than 5-1, so Q2 gets one focused round and then a re-vote.
>
> Q2 recap: the list holds a handle the program has closed (before the call, or by another task during it). Example `items = [Conn(dead), Conn(live)]`, `live` has a line waiting.
> - E: `-> Err(Os(op: "poll", code: EBADF))`
> - R: `-> Ok([Ready { index: 0, closed: true }, Ready { index: 1, closed: false }])`
> - I: `-> Ok([0, 1])`, then `dead.read_line()` gives `Err(Os(..., code: EBADF))`
>
> ## Q2 votes, verbatim
>
> **Minimalism:** "1. Vote: **E** 2. Reasoning: E adds no new type and no new field, and it gives the same EBADF as every other method on a closed handle. R adds a `Ready` type and a `closed` flag that every caller must check. I reports a dead handle as ready, which means the next call fails anyway, one step later and further from the cause. 3. Concern: a router that closes a dead conn but forgets to take it out of the list fails its whole wait. That includes live work that was ready at the same time, so the error text and docs must say \"remove closed handles before you wait\"."
>
> **Systems:** "1. Vote: E 2. Reasoning: a closed handle in the wait list is a program bug. A loud EBADF on the first pass costs nothing at the machine level, because readiness is a level: the live items are reported again on the next call once the program drops the dead one. R changes the result type for every caller in order to serve a bug case. I turns a closed handle into a ready item that is ready forever, which is a busy loop at 100% CPU if the program never touches it. 3. Concern: NetError.Os does not name which index was closed, so a router with many conns has to scan its handles to find the dead one. The writer should show that scan in the example, or a follow-up can add the index to the error."
>
> **DevOps:** "1. Vote: E 2. Reasoning: A daemon that keeps a dead handle in its wait list has a bug in its own code, and the cheapest place to find it is the first pass, with an error that names the op and EBADF. With I, the bug shows up later on some other line. With R, a `closed` flag that the caller ignores turns into a silent spin at 100% CPU, which is the worst kind of problem to debug in production. E also matches what every other method on a closed handle already does (the `closed(op)` helper). 3. Concern: With E, one dead entry blocks the whole wait and gives no index. The error must make clear which item was closed (in the docs, or in a detail the error carries), or the operator has to bisect the list by hand."
>
> **PLT:** "1. Vote: E 2. Reasoning: - Only the program can close a handle in its own list. A peer hangup is not a close and still shows up as ready, so a closed entry is always a bug in the program. - A loud Err stops the loop at the first pass. Under I, the program sees the bug only at the next operation on the handle. Under R, a loop that does not check `closed` spins. - E also keeps the result type a plain `List[Int]`. 3. Concern: `NetError.Os` does not name the index, so a router with many conns can not tell which entry was closed without its own bookkeeping. The writer should at least make the error message say that a handle in the list was closed."
>
> **AI/ML:** "1. Vote: R 2. Reasoning: With E, one dead worker connection fails the whole router wait, and `Err(EBADF)` does not say which index is dead. A model then has to guess and rebuild the list, often with a fresh bug, while the live connection's line goes unread. R names the item, delivers the live result in the same call, and makes \"drop entries with closed: true\" an obvious match arm. I is worse than both: \"ready\" that means \"dead\" invites the spin loop. 3. Concern: if E wins, the error must carry the failing index (or the docs must say \"remove closed handles before each wait\"). Otherwise a generated recovery loop cannot find the dead entry and fails the same way on every call."
>
> **Web/Scripting:** "1. Vote: I 2. Reasoning: In a router with 20 worker conns, one closed conn must not throw away the other 19 results, and it must not force the caller to scan every handle to find the dead one. I reports the closed item at its own index and keeps the List[Int] result. The next op on that item fails with the same EBADF every closed-handle method already gives. So the user learns no new type and no new rule. R gives the same information with an extra struct, and I would accept it second. 3. Concern: if E wins, a common bug (closing a conn in one branch and forgetting to drop it from the wait list) turns into a whole-loop failure with no index. Users will then wrap every wait in \"on EBADF, sweep all handles for the closed one\". The spec or docs should at least show that sweep."
>
> ## Fact from the codebase (no position implied)
> NetError today (sections/04_effects.md:926, lib/std/net_error.bl:4) has these variants: `Timeout(msg: Str)`, `ConnectionRefused(msg: Str)`, `DnsFailure(msg: Str)`, `TlsError(msg: Str)`, `InvalidUrl(msg: Str)`, `BindError(msg: Str)`, `ProtocolError(msg: Str)`, `IoError(msg: Str)`, `Os(op: Str, code: Errno)`, `InvalidAddr(input: Str)`. No variant has an index field.
>
> ## Your reply (at most ~300 words, Q2 only)
> Respond to the other votes. You may change your vote, or propose a Q2 behavior not listed above; if you do, give its result for the `[dead, live]` example in the same form as E/R/I. A point that is wording only goes to the writer notes. End with "READY TO VOTE" or "NOT READY: <why>".

Web moved from I to E: under I, a dead handle that the program never touches is ready on every call, which spins at full CPU with no error. AI/ML moved from R to a new option, E-idx: the wait fails as in E, and a new `NetError` variant names the lowest closed index. DevOps also proposed E-idx. Systems moved from E to I, because under E the program had no way to find the closed item without a call that blocks. PLT stayed on E and proposed `is_closed`, a method that does no I/O, so that E has a recovery ("E+"). Minimalism stayed on E with no index, and asked that each `close` sit next to the removal from the list. The replies follow, word for word.

- **Systems:**

> Systems seat, Phase D on Q2: I move from E to I. R is my second choice.
>
> Two facts break E:
> 1. Under E, the program can not find the dead entry without blocking. Every seat on E asked for "scan the handles", but std.net has no is_closed(). read_line and accept on a live handle block. peer_uid fails with ENOTSUP on hosts that do not support it (see unix_peer_uid_supported). So the scan that the docs would show either blocks on the first live conn or depends on the host. Fixing E needs a new is_closed() method or an index field in NetError, and nothing in the error type has one (see the digest). That is more new surface than I needs.
> 2. My own busy-loop argument against I was wrong. Readiness is a level, so any ready index that the program ignores spins, a live one included. A closed entry under I spins only if the program ignores ready items, and that loop is broken for live items too. A program that acts on its ready indexes calls read_line, accept or write on the dead handle and gets EBADF at once. That error comes from the exact handle, which is closer to the cause than E's error, which names no handle.
>
> I also matches the kernel: poll reports a bad fd per item (POLLNVAL in revents) and does not fail the whole call. It matches how a peer hangup is already shown (ready, then the next op tells you what happened), and it keeps the result a `List[Int]`, with no new type or field. The other 19 results are delivered in the same call.
>
> Result for the `[dead, live]` example: `Ok([0, 1])`. Then `dead.read_line()` gives `Err(Os(op: "recv", code: EBADF))` with no wait, because the box check comes before any syscall, and `live.read_line()` gives `Ok(Some(line))`. A closed `Fd(n)` that poll reports as POLLNVAL is handled the same way: its index is ready.
>
> Writer note: say that "ready" includes "closed by this program", and that the next op on it gives EBADF.
>
> READY TO VOTE

- **Web/Scripting:**

> Web/Scripting, Phase D on Q2: I move from I to E.
>
> What moved me:
> - Systems' and DevOps' busy-loop point is right, and I under-weighted it. Under I, a dead handle the program never touches is "ready" on every call. The wait returns at once, forever, and the router burns 100% CPU with no error anywhere. For my seat that is the worst failure: a silent one, found in production. E fails loud on the first pass, at the line that holds the bug.
> - PLT's point settles it: only the program can close a handle in its own list. A peer hangup is still "ready", so the daemon's "worker died" signal is not touched. A closed entry is always the caller's bug, and the 90% case should not pay a result-type cost to serve a bug. That also rules out R for me. Its `closed` flag is one more thing to check, and a caller that ignores it spins the same way I does.
> - My worry about losing the other 19 results goes away because readiness is a level. Drop the dead entry, call again, and the live items come back.
>
> What I still want, and it is behavior: the caller must be able to find the dead entry without guessing. Every seat named this concern. I do not want a new NetError variant on this ballot. So: E as written, plus a follow-up ticket to carry the failing index (for example a `Closed(index: Int)` variant, or an index field). That way recovery code, human or generated, can drop the entry directly.
>
> Writer notes (wording): the error text should say "a handle in the wait list was closed". The example should show the recovery: on EBADF, drop the closed handles (each one's next op gives EBADF), then wait again. The docs should say "remove a handle from the list when you close it".
>
> Result for `[dead, live]` under my vote: `Err(Os(op: "poll", code: EBADF))`. The next call with `[live]` gives `Ok([0])`.
>
> READY TO VOTE

- **PLT:**

> PLT Phase D, Q2: I stay on E.
>
> To Web (I): "one closed conn throws away the other 19 results" is not true, because readiness is a level (recorded, all seats). Once the program drops the dead entry, the next call reports the 19 again, and no line is lost. Under I, the meaning of index 0 in `Ok([0, 1])` depends on state that the result does not carry. "Ready" then means one of two things, and only a later call tells them apart. A caller that skips that later call (for example, it only accepts on index 0 of a listener and never reads) spins at 100% CPU, as Sys said.
>
> To AI/ML (R): R makes every caller handle the closed state through a changed result type, only to serve a case that is always a bug. A program never closes a handle on purpose and then waits on it. A `closed` flag that the program does not check is the same spin as I.
>
> Where E is weak, and AI/ML, Web and DevOps are right: the error does not name the dead entry. I would fix that inside E, not by moving to R or I. I propose E+, as a strengthening of E, not a separate option on the ballot:
>
> `[dead, live]` -> `Err(Os(op: "poll", code: EBADF))` stays as it is, and every handle type also gets `is_closed(self) -> Bool` with its maker row. That turns the recovery into one filter: `conns.filter(fn(c) { !c.is_closed() })`.
>
> The method does no I/O: it is the box load that already exists (unix_handle_fd == -1). The error stays the same EBADF that every other closed-handle method gives. A new NetError variant that carries an index would add an error shape for one function, and the index would go stale as soon as the caller edits the list. If the panel prefers, the index or `is_closed` can be a follow-up ticket. E stands on its own.
>
> Writer notes (wording): the wait's docs say "remove closed handles before you wait", and the example shows the recovery filter.
>
> READY TO VOTE

- **DevOps:**

> DevOps Phase D, Q2: I keep the loud failure of E, and I propose E-idx so the error says which item was closed.
>
> All six seats named the same gap: E gives no index. Under today's std it is worse than "scan your handles", because the scan does not exist. No method on UnixListener, UnixConn or UnixStream says whether a handle is closed without side effects:
> - `read_line` on an open conn blocks.
> - `accept_timeout(0)` takes a client.
> - `peer_uid` happens to give EBADF only when the handle is closed, but that is a trick and not an API.
>
> So the sweep that Web, Sys and AI/ML ask the writer to show can't be written cleanly. That makes plain E an error the program can't act on. A program that can't act on an error has to crash or retry blindly.
>
> **E-idx (new option):** the wait still fails as a whole, but the error carries the position of the item.
> - `[dead, live]` gives `Err(NetError.Closed(op: "poll", index: 0))`.
> - If several items are closed, it gives the lowest index.
> - Other methods on a closed handle keep `Os(op, EBADF)` as they are today. Only the wait has an index to report.
> - Cost: one variant on NetError. Pre-1.0, adding a variant is allowed, and a match that is exhaustive over NetError gets a compile error that points at the new arm. The new variant is not a new type the caller must learn for every wait, the way R's `Ready` is.
>
> Recovery is one line, and both a person and a model can write it:
> ```blink
> match wait_any(items, Duration.ms(500)) {
>     Ok(ready) => handle(ready)
>     Err(NetError.Closed(index: i, ..)) => items.remove(i)
>     Err(e) => return Err(e)
> }
> ```
>
> Why not R or I: each reports the closed entry again on every call. A loop that ignores it spins at 100% CPU and never logs anything. That is the failure I least want in a daemon. Under E-idx the loop gets an error with an index, and the program must handle it.
>
> Readiness is a level, so the live item's line is not lost: it shows up again on the next call. That answers Web's "throw away 19 results".
>
> Ranking: E-idx > E > R > I. If the panel will not add a variant, then plain E needs a follow-up ticket for a method that says whether a handle is closed (for example `is_closed()`). That method has to come first, or the scan the writer is asked to show can't be written.
>
> Writer notes: the name of the variant (`Closed` versus `HandleClosed`), and whether it holds `op` at all.
>
> READY TO VOTE

- **AI/ML:**

> AI/ML Phase D on Q2: I move off R to a new option, E-idx. It is E, but the error names the dead entry.
>
> The five other votes agree on more than the tally shows. Sys, Min, DevOps, PLT and Web all wrote the same concern: E gives no index. Sys, PLT and DevOps convinced me of one thing. A closed entry is always a program bug, because a peer hangup is not a close, and a loud first-pass failure beats a `closed` flag that a model may never check. So I drop R.
>
> But E as voted fails my seat's test. An error a model cannot act on is not self-correcting. `Os(op: "poll", code: EBADF)` with 20 conns makes generated code sweep every handle, and some models will rebuild the whole list or retry forever instead. Docs that say "show the sweep" ask every caller to write recovery code for missing data that std already has.
>
> **E-idx**: the wait fails as in E, and the error carries the position of the first closed entry.
> `[dead, live] -> Err(NetError.Closed(op: "poll", index: 0))`
> - It is still loud and still on the first pass.
> - The result type stays a plain `List[Int]`, so R's extra type goes away.
> - Recovery is one obvious line, `items.remove(index)`, and there is no sweep.
> - Only the wait would produce the new `Closed` variant. Other methods on a closed handle keep `Os(op, EBADF)`, so nothing else changes.
> - Pre-1.0, adding a NetError variant is allowed. Exhaustive matches on NetError will need an arm, and E0xxx exhaustiveness tells the model where.
>
> The Sys/PLT fallback ("a follow-up adds the index") reaches the same end state, with one more breaking change later. Doing it now is cheaper.
>
> I rank E-idx > E > R > I. If E-idx is not on the ballot, I vote E and ask the writer to put "remove closed handles before each wait" and the sweep example in the docs.
>
> Writer notes: the variant name (`Closed` vs `HandleClosed`), and whether `op` is kept in the variant.
>
> READY TO VOTE

- **Minimalism:**

> Minimalism, Phase D (Q2 only): I hold E, with no index field. For `[dead, live]` the wait gives `Err(Os(op: "poll", code: EBADF))`.
>
> ## The missing-index concern (Sys, DevOps, PLT, AI/ML, Web)
> I take it seriously, but it points at the wrong place.
> - As PLT says, only the program can close a handle in its own list. A peer hangup is not a close; it still shows up as ready.
> - So the program already knows the index at the moment it calls `close()`, whichever of its own tasks does the close. The fix is one line at the close site: close the handle and remove it from the list.
> - An index in the error would invite a different shape: a "catch EBADF, drop that index, retry" loop. That loop hides the real bug, which is a close without the removal, and the same bug runs again on the next pass. That is AI/ML's failure mode turned around.
>
> ## The "sweep" the other seats ask the docs to show
> That sweep cannot be written today. No handle has an `is_closed()`. The only way to probe one is to call `read_line` on it, which blocks on a live conn. So the docs should not show a sweep. They should show close and removal side by side. That is a writer note.
>
> If the panel wants a sweep anyway, the smallest addition is a separate `is_closed() -> Bool` on each handle, as a follow-up. It should not be a new `NetError` variant with an index. A variant adds a field to a type that every Net caller matches on, to serve one bug case.
>
> ## R and I
> - **R:** a new `Ready` type and a `closed` flag that every caller must branch on, in every correct program, to serve the buggy one. If the flag is ignored, the loop spins (DevOps).
> - **I:** the dead index is ready forever, which is a 100% CPU loop if nothing touches it (Sys). Web's point is that the other 19 results are lost under E. But readiness is a level, so they come back on the next call once the program fixes its list. Nothing is lost except one pass.
>
> Writer notes: the EBADF message for the wait should say "a handle in the list was closed". The example should show the close together with the removal from the list.
>
> READY TO VOTE

The re-vote ballot, word for word:

> Phase D re-vote: silent vote on Q2 only. Do not message other seats. Reply to team-lead only. This is the last round on Q2.
>
> Phase D replies, verbatim (all six said READY TO VOTE), same folder:
> D_sys.md, D_web.md, D_plt.md, D_devops.md, D_aiml.md, D_min.md
>
> Q1 is decided: W, 5-1.
>
> ## Q2: The list holds a handle the program has closed. What does the wait give?
> Example: `items = [Conn(dead), Conn(live)]`, `live` has a line waiting, `dead` was closed.
>
> - **E** (Min, Web, PLT in Phase D): the whole wait fails.
>   `-> Err(Os(op: "poll", code: EBADF))`
> - **E-idx** (AI/ML, DevOps in Phase D): the whole wait fails, and a new NetError variant names the lowest closed index. Other methods on a closed handle keep `Os(op, EBADF)`.
>   `-> Err(NetError.Closed(op: "poll", index: 0))`
>   ```blink
>   match wait_any(items, Duration.ms(500)) {
>       Ok(ready) => handle(ready)
>       Err(NetError.Closed(index: i, ..)) => items.remove(i)
>       Err(e) => return Err(e)
>   }
>   ```
> - **I** (Sys in Phase D): the closed item's index counts as ready; the next op on it gives EBADF with no wait.
>   `-> Ok([0, 1])`, then `dead.read_line()` gives `Err(Os(op: "recv", code: EBADF))`
> - **R** (no seat holds it as first choice in Phase D): `-> Ok([Ready { index: 0, closed: true }, Ready { index: 1, closed: false }])`
>
> ## Q2b: Does this spec add `is_closed(self) -> Bool` to UnixListener, UnixConn and UnixStream?
> Proposed by PLT (Phase D, "E+"); named as a follow-up by Min and DevOps. PLT: "The method does no I/O: it is the box load that already exists." Row: its maker row (PLT).
> ```blink
> conns = conns.filter(fn(c) { !c.is_closed() })
> ```
> - **Y**: yes, this spec adds it.
> - **N**: no, not in this spec (a follow-up ticket may add it).
>
> ## Reply format, per question
> 1. Vote: one option letter.
> 2. Reasoning: 2-4 sentences from your domain.
> 3. Concern: one sentence on what could go wrong with the option you expect to win.

| Question | Result |
|----------|--------|
| Q2 | E, 4-2 (Systems, Web/Scripting, PLT, Minimalism; DevOps and AI/ML dissent: E-idx) |
| Q2b | Y, 5-1 (Minimalism dissent: leave it to a follow-up) |

Systems moved back from I to E, because `is_closed` removes its reason for I. The five seats that voted Y on Q2b named two concerns about `is_closed`. Systems, PLT and DevOps: it is a snapshot, and another task can close the handle before the wait. Web and AI/ML: it reports only a close by this program, not a peer hangup. Minimalism voted N: a program that closes a handle where it removes it from the list never needs `is_closed`. The votes follow, word for word.

- **Systems:**

> Systems seat, Phase D re-vote.
>
> Q2
> 1. Vote: E
> 2. Reasoning: My main reason for I was that under E the program had no way to find the dead entry without blocking. If is_closed() ships (Q2b), that reason is gone. PLT's point then decides it: under I, "ready" carries two meanings that the result does not tell apart, while E keeps one meaning and the same EBADF that every closed-handle method gives. A fault that costs one lost pass of a level-triggered wait is cheap at the machine level.
> 3. Concern: if Q2b fails, E ships with no non-blocking way to find the dead entry, and the only correct recovery is "remove at the close site", which a program with several tasks closing handles will get wrong.
>
> Q2b
> 1. Vote: Y
> 2. Reasoning: is_closed() is one load from the runtime box that already exists (unix_handle_fd == -1). It makes no syscall and allocates nothing, so it adds no hidden cost. It is the piece that makes E recoverable without blocking, and it returns a Bool, not an fd number, so none of the stale-fd risk that sank F comes back. Its row is the maker row, by the decided per-type rule.
> 3. Concern: a Bool read from is_closed() is a snapshot, so another task can close the handle between the filter and the wait. E then fires again on the next pass, which is correct but can surprise people, and the docs should say so.

- **Web/Scripting:**

> Web/Scripting, Phase D re-vote.
>
> Q2
> 1. Vote: E
> 2. Reasoning: With is_closed (Q2b), the recovery from E is one familiar line: `conns = conns.filter(fn(c) { !c.is_closed() })`, then wait again. That drops every dead entry at once. E-idx drops one per failed call, so with two dead conns the loop fails twice, and it adds a NetError variant that only this function returns. E keeps the same EBADF every other closed-handle method gives, so there is no new error shape to learn.
> 3. Concern: users will still write the wait loop without the filter, so the error text and the main example must show "on EBADF, drop closed handles, then wait again".
>
> Q2b
> 1. Vote: Y
> 2. Reasoning: E without is_closed sends the user to probe each handle with a real op (read_line, accept) just to find the dead one. That is the guessing every seat called out as E's weak point. is_closed does no I/O, has a name everyone guesses (Python `sock._closed`/`file.closed`, Node `socket.destroyed`), and it turns E's recovery into one filter. It belongs in this spec because it is what makes E usable.
> 3. Concern: users may use is_closed as a liveness check for the peer, but it reports only a local close; the docs must say a peer hangup shows up as ready plus `read_line` -> `Ok(None)`, not as is_closed.

- **PLT:**

> PLT Phase D re-vote.
>
> Q2
> 1. Vote: E
> 2. Reasoning:
>    - A closed handle in the list is always a bug in the program. E reports it with the same `Os(op, EBADF)` that every other closed-handle method gives, so "closed" keeps one error shape.
>    - E-idx adds a NetError variant that one function uses. It names only the lowest dead index, so with k dead entries the program needs k failed waits to recover.
>    - I lets a "ready" index mean "closed", and only a later call shows which. That breaks what "ready" means, and a caller that never makes that later call spins.
> 3. Concern: under E, a program with many conns has no way to find the dead one, unless Q2b gives it `is_closed` or the docs show a recovery sweep.
>
> Q2b
> 1. Vote: Y
> 2. Reasoning:
>    - E is complete only when the program can act on the error. `is_closed` gives an exact witness for every dead entry in one filter, with no new error shape.
>    - It does no I/O: it loads the runtime box that already exists. Its row is the maker row, so it adds no exception to the open-socket-rows rule.
>    - It also removes the case for E-idx and I, because the index is no longer missing.
> 3. Concern: a program may test `is_closed` and then wait, while another task closes the handle between the two calls. The wait must still return EBADF there, so the docs must not present `is_closed` as a guard that makes the wait safe.

- **DevOps *(dissent on Q2)*:**

> DevOps/Tooling Phase D re-vote
>
> Q2
> 1. Vote: E-idx
> 2. Reasoning: Like plain E, the failure is loud on the first pass, and the error also says which item was closed. That turns an error you can't act on into a one-line recovery for a person or a model. It costs one NetError variant, and pre-1.0 we can add one: a match that is exhaustive over NetError will fail to compile until it has the new arm, so nothing breaks silently. I still rank I last, because a closed item reported as "ready" can spin at full CPU if the caller does nothing with it.
> 3. Concern: If plain E wins without Q2b=Y, a router gets EBADF and has no clean way to find the dead entry. Operators will then see a daemon that fails every wait until it restarts.
>
> Q2b
> 1. Vote: Y
> 2. Reasoning: Under plain E, `is_closed` is the only clean way to find the dead entry. Under E-idx it still helps: a program can filter the list before it waits and never take the error at all. It does no I/O (it reads the runtime box that already exists), so it costs nothing in production and adds nothing to the rows. Pushing it to a follow-up would ship E with a gap that every seat has already named.
> 3. Concern: A program can call `is_closed()`, then another task closes the handle before the wait runs. The wait must still give its loud error in that case, and the docs should say that `is_closed` is a cheap first filter and not a guarantee.

- **AI/ML *(dissent on Q2)*:**

> AI/ML seat, Phase D re-vote
>
> Q2
> 1. Vote: E-idx
> 2. Reasoning: It keeps E's loud failure on the first pass, and it gives a model an error it can act on with one match arm and `items.remove(i)`, so it never has to sweep the list or guess. Plain E makes every generated caller write recovery code to rebuild data std already has. Weaker models often get that wrong by retrying the same list forever. I reports a dead handle as ready, so "ready" means two things, which models handle badly.
> 3. Concern: if plain E wins with no Q2b, the error names no index, and generated routers will loop on the same EBADF because nothing in the error tells the model which entry to drop.
>
> Q2b
> 1. Vote: Y
> 2. Reasoning: `conns.filter(fn(c) { !c.is_closed() })` is a one-line idiom that models produce reliably, and it costs one box load the runtime already has. Under E it is the only clean recovery path, and under E-idx it lets a program drop closed handles before it waits rather than after an error. A follow-up ticket means the first version of the docs teaches a hand-written sweep, which then lives on in training data.
> 3. Concern: models may use `is_closed()` as a liveness check ("the peer is still there"). It only reports a local close, not a peer hangup, so the docs must say that.

- **Minimalism *(dissent on Q2b)*:**

> Minimalism, Phase D re-vote: Q2 E, Q2b N.
>
> ## Q2
> 1. Vote: **E**
> 2. Reasoning: E adds no type, no variant and no field, and it matches the EBADF every other method gives on a closed handle. E-idx adds a NetError variant that every Net caller can now meet, to serve one bug case. Its sample code is the "catch, drop index, retry" loop that hides the missing removal at the close site. I makes a dead entry ready forever, which risks a spin loop.
> 3. Concern: a program whose close and wait sit far apart (separate tasks or modules) will find the error hard to trace without an index. The docs example must pair each close with the removal from the list.
>
> ## Q2b
> 1. Vote: **N**
> 2. Reasoning: under E, a correct program never needs `is_closed()`. It removes the handle where it closes it. Adding the method now puts a name on three types to support the sweep pattern I argued against. If users show a real need, a follow-up ticket can add it cheaply, because it is a box load with no new rule.
> 3. Concern: without `is_closed()`, a program that got its handles from code it does not control has no way to find the dead one. That is the case a follow-up should be judged on.

### Final Spec

- **Q0:** yes. `std.net` gets a wait on several handles.
- **Q1 (W, 5-1, PLT dissent: S):** `std.net` adds `pub type Waitable { Listener(UnixListener), Conn(UnixConn), Stream(UnixStream), Fd(Int) }` and `pub fn wait_any(items: List[Waitable], wait: Duration) -> Result[List[Int], NetError] ! Net.Listen, Net.Connect, State, Time.Sleep`. The writer picked the names `Waitable` and `wait_any` and positional payloads. The result holds the indexes of the ready items, in ascending order. `Ok([])` means only that the time ran out. The row is fixed for every list. A mock clock does not shorten the wait, as for `std.libc.poll`.
- **Ready:** a listener is ready when a client waits for `accept`. A connection, a stream or an fd is ready when data waits to be read, or at a peer hangup or end of file. After a hangup, `read_line` gives `Ok(None)`. Ready does not mean that a full line came, and a ready listener does not promise that the accept succeeds.
- **Settled by every seat in round 1:** `EINTR` waits again for the time that is left, and never gives `Ok([])` or an `Err`. A wait over zero and under 1 ms is 1 ms. A wait of 0 checks once. A negative wait gives `Err(Os(op: "poll", code: EINVAL))`. A handle closed during the wait is never reported as ready. Readiness is a level. One call waits one time. The `op` of every error is `"poll"`.
- **Q2 (E, 4-2 after Phase D, DevOps and AI/ML dissent: E-idx):** a handle in the list that this program closed, before the call or from another task during it, fails the whole wait with `Err(Os(op: "poll", code: EBADF))`. There is no new `NetError` variant. Other methods on a closed handle keep their `Os(op, EBADF)`. A `Waitable.Fd(n)` where `n` names no open fd gives `EBADF` by the same rule.
- **Q2b (Y, 5-1, Minimalism dissent: follow-up):** `UnixListenerOps`, `UnixConnOps` and `UnixStreamOps` add `fn is_closed(self) -> Bool`, with the maker row of the type (`Net.Listen` for a listener and a connection, `Net.Connect` for a stream). It does no I/O. It reports whether this program closed the handle. It is a snapshot, and it does not see a peer hangup. The recovery from `EBADF` is `conns = conns.filter(fn(c) { !c.is_closed() })`, then a new wait.
- **Q3:** no `std.net` handle gives out its fd, so there is no stale fd to rule on. The rule that `std` routes through ops (§9.1 *What the Standard Library Routes Through Ops*) does not change. Its exemption already names `poll` as a binding that acts only on an fd that already exists, and that reads correctly for `wait_any`: each handle came from a `std.net` maker call that a handler could see, a `Waitable.Fd(n)` came from a call that the program made with its own row, and `wait_any` makes no resource.
- **Writer notes (from the panel concerns):** show the router and the worker waits in full, with the map from an index back to its handle. Show each `close` next to the removal from the list. Show the `EBADF` recovery with `is_closed`. Say that `is_closed` is a snapshot and that it does not see a peer hangup.
- **Not decided:** what `wait_any` gives for an empty list. What it gives when the same handle is in the list twice. Which error comes first when the wait is negative and the list also holds a closed handle. Whether `is_closed` on a copy of a handle sees a close through another copy. Which row covers a `Waitable.Fd(n)` whose fd came from a maker other than `pipe`, `memfd_create` or `socketpair`, such as a file or fd 0: the fixed row has `State` and no `FS.Read` or `IO.Read`.
- **Out of scope:** a std pipe maker, `read_line` with a time limit, and a wait split by row. Several seats asked for separate tickets for each.
