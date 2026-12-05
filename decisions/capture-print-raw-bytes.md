[< All Decisions](../DECISIONS.md)

# What `capture_print` Does with `io.print_raw_bytes`, and `capture_stdout` — Design Rationale

## The Question

The raw-dispatch ruling ([escape-hatch-list-and-raw-dispatch.md](escape-hatch-list-and-raw-dispatch.md), Q2) made `print_raw_bytes` a primitive `IO.Print` operation and said that `std.testing.capture_print` must handle it, or binary output leaks to the real stdout. But `capture_print` appends to a `List[Str]`, and a `Bytes` value can hold NUL and bytes that are not UTF-8. No text said what entry a `Bytes` write becomes.

```blink
let b = Bytes.new()
b.push(0xff)
b.push(0x41)
let got: List[Str] = []
with capture_print(got) {
    io.print_raw_bytes(b)   // what is in got?
}
```

The ticket's example used `Bytes.from_list`, which does not exist; the panel found this in Phase A and used `Bytes.new()` and `push`. The moderator removed the ticket's sentence that listed candidate answers, so the answer space came from the panel.

## Result

| Question | Result | Vote |
|---|---|---|
| Q1 | `capture_print` implements `print_raw_bytes`: valid text gives one entry with no newline, the same as `print_raw`; bytes that are not valid text (not UTF-8, or a NUL) panic; it never forwards | 6-0 |
| Q1b | The panic names the first bad byte and its offset in that write, and a fix that exists (`capture_stdout`) | 6-0 |
| Q2a | Add one byte-level capture helper to `std.testing` | 6-0 |
| Q2b | The helper keeps the `\n` of `println`: it holds the bytes the default handler would write | 6-0 |
| Q2c | One `Bytes` buffer, not one entry per call | 6-0 |
| Q2d | Name: `capture_stdout` | 6-0 |

Every question passed 6-0, so the unanimous fast path applied. Phase D did not run. In round 1 sys moved C→D, web B→C, devops B→C, aiml B→D and plt D→B; in the vote min moved from no helper to a helper (citing plt), and web and devops moved from LIST to BUF (citing sys).

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds.

#### Phase A — Independent proposals

- **Systems:**

> # Systems (sys) — Phase A
>
> The question is what the hardware would have seen. Under the root handler, `io.print_raw_bytes(b)` puts exactly `b.len()` bytes on fd 1. A capture helper is a test oracle for that stream. An oracle that changes the bytes (hex, U+FFFD, escapes) is a false oracle: a test can pass while the real output is wrong. So no proposal below decodes with loss.
>
> ## Proposal 1 (PREFERRED): strict text capture + a separate byte-exact capture
>
> **1a. `capture_print` implements `print_raw_bytes` strictly.** It decodes with `b.to_str()`. On `Ok(s)` it pushes `s`, the same as `print_raw(s)`. On `Err` it panics. This is the IO.Read precedent (§4.4.9): a Str API that meets bytes it cannot hold panics and names the bytes API. No byte reaches the real stdout.
>
> ```blink
> test "text through raw bytes" {
>     let got: List[Str] = []
>     with capture_print(got) {
>         io.print_raw_bytes(Bytes.from_str("hi"))
>     }
>     assert_eq(got, ["hi"])
> }
>
> test "ticket example" {
>     let got: List[Str] = []
>     with capture_print(got) {
>         io.print_raw_bytes(Bytes.from_list([0xff, 0x41]))
>     }
>     // not reached
> }
> // panic: capture_print: io.print_raw_bytes got bytes that are not valid UTF-8 or that hold NUL; capture them with capture_print_bytes
> ```
>
> `got` is never written for the ticket example; the test fails on the panic. A NUL byte gives the same panic, as `to_str` rejects NUL.
>
> **1b. New `std.testing.capture_print_bytes(chunks: List[Bytes]) -> Handler[IO.Print]`.** It implements all four IO.Print operations. Each call appends one `Bytes` element: exactly the bytes that the root handler writes for that call (`print` appends `msg` plus `\n`; `print_no_nl` and `print_raw` append the text's UTF-8 bytes; `print_raw_bytes` appends `b` as it is). The concatenation of `chunks` is byte-for-byte what stdout would hold, in call order.
>
> ```blink
> test "binary frame" {
>     let chunks: List[Bytes] = []
>     with capture_print_bytes(chunks) {
>         io.println("hdr")
>         io.print_raw_bytes(Bytes.from_list([0xff, 0x41]))
>     }
>     assert_eq(chunks.len(), 2)
>     assert_eq(chunks.get(0).unwrap(), Bytes.from_list([104, 100, 114, 10]))
>     assert_eq(chunks.get(1).unwrap(), Bytes.from_list([0xff, 0x41]))
> }
> ```
>
> One element per call keeps the "free-fn factory over a List sink" pattern (decisions/mocking-helpers-beyond-io.md) and needs no mutable `Bytes` out-parameter. The newline in `print` differs from `capture_print` on purpose: this helper models the fd, not the message.
>
> No change to `capture_eprint` or `capture_log`: IO.Eprint and IO.Log have no bytes operation.
>
> **Tradeoffs.**
> - Cost: `to_str` is one O(n) validation pass plus a copy per call, in test code only. The bytes helper copies each message once. Nothing changes in the production path; the root handler stays a direct `write(2)`.
> - Predictable: no hidden encoding choice. A Str in `got` always came from bytes that equal its UTF-8 form, so `got` round-trips to the real output.
> - Loud: binary in a text capture is a test bug that shows at once, with a fix line, not a silent pass.
> - Cost of surface: one new stdlib function. That is the price of a byte-exact oracle, and I accept it.
>
> **Cross-language.** Python `capsys` gives `str`, and `capsysbinary` gives `bytes`: two fixtures, the same split. Rust `String::from_utf8` returns `Err` and only `from_utf8_lossy` is lossy, by name. Go's `bytes.Buffer` as `os.Stdout` is the byte-exact model 1b copies.
>
> ## Proposal 2: strict text capture only (1a without 1b)
>
> Same panic. A user who must test binary output writes a handler of their own (§4.7). Less surface, but every binary-output test re-implements the same eight lines, and the panic message has no stdlib name to point at. I vote for it only if the panel rejects new surface.
>
> ## Proposal 3 (REJECT): a lossy rendering into Str
>
> For example `"\u{fffd}A"`, `"ff41"`, or `"\xffA"`. Each one maps two different outputs to one Str: real stdout text `"ff41"` and bytes `[0xff, 0x41]` compare equal. That breaks the oracle and §3 ("No silently lossy parse function exists in the standard library"). It also picks an encoding the spec then must freeze. Reject.
>
> ## Proposal 4 (REJECT): leave `print_raw_bytes` out of `capture_print`
>
> The call forwards to the root handler and the bytes go to the real fd 1 under a capture, which corrupts the test runner's own output stream. The Q2 panel already named this as the bug to avoid.
>
> ## Note for the writer
>
> §4.4 says a handler that intercepts decides where its output goes. That stays true for user handlers. This ticket only fixes what the two stdlib helpers do.

- **Web/Scripting:**

> # Seat: web (developer experience) — Phase A
>
> The 90% case: a dev writes a CLI, calls `io.write_bytes`/`io.print_raw_bytes` for output that is *mostly text* (it came from a file, a subprocess, a template rendered to Bytes), wraps the test in `capture_print(got)`, and expects `got` to hold that text. Today the call forwards past `capture_print` and lands on the real stdout. That is the worst outcome for a test helper: the test passes, `got` is empty, and garbage shows in the runner output. Whatever we pick, "leaks past the capture" must go.
>
> ## Proposal 1 (PREFERRED): decode if it is text, panic loudly if it is not, and ship a bytes twin
>
> **Behavior.**
> - `capture_print` handles `print_raw_bytes(b)`. It runs `b.to_str()`. On `Ok(s)` it appends `s` as one entry, the same as a `print_raw(s)` call (no newline, one entry per call).
> - On `Err`, it panics: `capture_print: io.print_raw_bytes wrote bytes that are not valid UTF-8 text (or hold a NUL); capture them with capture_print_bytes`. This copies the `io.read_all` precedent word for word in spirit: strict decode, panic, name the bytes-level alternative.
> - New `std.testing.capture_print_bytes(chunks: List[Bytes]) -> Handler[IO.Print]`. It appends every `IO.Print` operation as one `Bytes` entry: `print`/`print_no_nl`/`print_raw` as the UTF-8 bytes of the text (same newline rule as `capture_print`), `print_raw_bytes` as the bytes as they are. Nothing forwards.
> - `capture_eprint` and `capture_log` do not change: `IO.Eprint` and `IO.Log` have no bytes operation.
>
> ```blink
> import std.testing.{capture_print, capture_print_bytes}
>
> test "text bytes land in the Str list" {
>     let got: List[Str] = []
>     with capture_print(got) {
>         io.print_raw_bytes(Bytes.from_str("hi"))
>     }
>     assert_eq(got, ["hi"])
> }
>
> test "binary bytes panic in capture_print" {
>     let got: List[Str] = []
>     with capture_print(got) {
>         io.print_raw_bytes(Bytes.from_list([0xff, 0x41]))
>         // panic: capture_print: io.print_raw_bytes wrote bytes that are not valid
>         // UTF-8 text (or hold a NUL); capture them with capture_print_bytes
>     }
> }
>
> test "binary bytes land in the Bytes list" {
>     let got: List[Bytes] = []
>     with capture_print_bytes(got) {
>         io.print("a")
>         io.print_raw_bytes(Bytes.from_list([0xff, 0x41]))
>     }
>     assert_eq(got.len(), 2)
>     assert_eq(got[1].to_hex(), "ff41")
> }
> ```
>
> For the ticket's example, `got` holds nothing: the test fails at the call with that message.
>
> **Tradeoffs.**
> - A JS/Python dev gets it in 5 minutes: text in a text list, bytes in a bytes list. The panic text tells them the fix, so it makes one Stack Overflow question at most, not a recurring one.
> - No lossy path. `�` replacement would make `assert_eq(got, [...])` fail with a diff full of invisible chars, or worse pass on data that was corrupt. That breaks the §3 "no silently lossy" rule too.
> - A panic in a test helper is a test failure, not a crash in prod. Loud and local is right here.
> - Cost: one new stdlib fn. It fits the existing "free-fn factory for stateless sinks" rule, so no new shape to learn.
>
> **Cross-language.** pytest has exactly this split: `capsys` (str) and `capsysbinary` (bytes). Go tests use a `bytes.Buffer` and call `.String()` only when they know it is text. Node mocks of `process.stdout.write` get a `Buffer` or a string, and every user writes the same `Buffer.isBuffer(x) ? x.toString() : x` line; we should not make Blink users write that.
>
> ## Proposal 2: capture_print decodes or panics, no twin
>
> Same as Proposal 1 minus `capture_print_bytes`. The panic message says "write a custom IO.Print handler (§4.7)". Smaller stdlib, but every user who tests binary output writes the same 10-line handler. That is the boilerplate a stdlib exists to kill. I vote against it unless the panel wants the smallest change.
>
> ## Proposal 3 (reject): lossy decode, hex, or `\xff` escapes
>
> - U+FFFD replacement: silent data loss, banned by §3.
> - Hex (`"ff41"`) or escape text (`"\\xff A"`): the Str in `got` now depends on whether the bytes were valid text, so `"hi"` and `"6869"` are both possible for the same visible output. Guaranteed confusion.
>
> ## Proposal 4 (reject): keep forwarding
>
> The spec already allows it (omitted op forwards). But the escape-hatch decision named this exact leak as a bug. A capture that does not capture fails the "just works" test.
>
> ## Spec text for user handlers
>
> No new rule. §4.4 already says an intercepting handler decides where output goes. Add one example line in §8.10.1 showing `capture_print_bytes`, so a reader finds it next to `capture_print`.

- **PLT:**

> # PLT seat — Phase A
>
> ## Frame
>
> `capture_print` interprets `IO.Print` into a `List[Str]`. To handle `print_raw_bytes` it needs some
> function `f : Bytes -> Str`. `Str` is valid UTF-8 with no NUL, so `Bytes` has more values than `Str`.
> So `f` is one of three things: partial (fails off the UTF-8 image), lossy (two inputs give one
> output), or an escape code. A capture is an observation. An observation that loses data or makes up
> data lets a test pass on wrong output. So I judge each option by one law, which the root handler
> already obeys (it writes the same stdout bytes for both calls):
>
>     capture of io.print_raw(s)  ==  capture of io.print_raw_bytes(Bytes.from_str(s))     (for every s)
>
> and by one rule: the handler never puts a value in `got` that the program did not write.
>
> Facts I checked with gen1: `Bytes.to_str` on `[0xff, 0x41]` gives `Err("invalid UTF-8: invalid byte")`.
> `Bytes` is a shared buffer (`push` through a parameter changes the caller's value), so a `Bytes` sink
> works. `Bytes.from_list` does not exist today (`new`, `from_str`, `zeroed`); the examples below use
> `push`.
>
> ## Proposal 1 (PREFERRED): decode or panic
>
> `capture_print` implements `print_raw_bytes`. If `b.to_str()` is `Ok(s)`, it pushes `s`. If it is
> `Err`, it panics. This is the `IO.Read` rule (§4.4.9) turned around: a text interface over a byte op
> decodes strictly and fails loudly.
>
> ```blink
> pub fn capture_print(messages: List[Str]) -> Handler[IO.Print ! IO.Print] {
>     handler IO.Print {
>         fn print(msg: Str) { messages.push(msg) }
>         fn print_no_nl(msg: Str) { messages.push(msg) }
>         fn print_raw_bytes(b: Bytes) {
>             match b.to_str() {
>                 Ok(s) => messages.push(s)
>                 Err(_) => panic("capture_print: io.print_raw_bytes wrote bytes that are not valid UTF-8 or hold NUL")
>             }
>         }
>     }
> }
>
> test "binary under capture_print" {
>     let got: List[Str] = []
>     let b = Bytes.new()
>     b.push(0xff)
>     b.push(0x41)
>     with capture_print(got) {
>         io.print_raw_bytes(b)   // panics here; the test fails with the message above
>     }
> }
>
> test "text bytes under capture_print" {
>     let got: List[Str] = []
>     with capture_print(got) {
>         io.print_raw_bytes(Bytes.from_str("hi"))
>     }
>     assert_eq(got, ["hi"])     // same as io.print_raw("hi")
> }
> ```
>
> - Sound: every element of `got` is exactly what the program wrote. The law holds for every `s`.
> - Total on the valid domain. Off it, the failure is a test failure at the call that wrote the
>   bytes, never a leak to the real stdout and never a wrong value.
> - No new type, no new name, no change to the `List[Str]` pattern of §8.10.1.
> - The panic message must say what to do. That needs a byte capture (Proposal 2) to point to. If the
>   panel takes 1 without 2, the message says to write a custom `IO.Print` handler (§4.7).
> - Cost: a test of a binary writer cannot use `capture_print`. That is correct: a `List[Str]` cannot
>   hold its output.
>
> ## Proposal 2 (add-on, my second choice to ship with 1): `capture_stdout(buf: Bytes)`
>
> A byte-level capture in `std.testing`: `pub fn capture_stdout(buf: Bytes) -> Handler[IO.Print]`. It
> appends to `buf` the exact bytes the root handler would write: `print(msg)` adds the UTF-8 of `msg`
> and `"\n"`; `print_no_nl` and `print_raw` add the UTF-8 of the text; `print_raw_bytes(b)` adds `b`.
>
> ```blink
> test "binary under capture_stdout" {
>     let buf = Bytes.new()
>     let b = Bytes.new()
>     b.push(0xff)
>     b.push(0x41)
>     with capture_stdout(buf) {
>         io.println("x")
>         io.print_raw_bytes(b)
>     }
>     assert_eq(buf.to_hex(), "780aff41")
> }
> ```
>
> This is the denotation of stdout, a byte stream, so it is total and loses nothing. The cost is one
> more name. I would ship it only with Proposal 1, so the panic message has a target. If the panel
> wants the smallest change, 1 alone is sound; 2 can wait for a real user (YAGNI).
>
> ## Rejected
>
> - **Lossy decode (U+FFFD).** Breaks injectivity: `[0xff]` and `[0xfe]` both become `"\u{FFFD}"`. A
>   test of the wrong bytes passes. It also needs a lossy decode in std, which §3 forbids.
> - **Escape into Str (`"\xffA"` or hex).** Injective on bytes alone, but not on the union with text
>   ops: `io.print_raw("\\xff")` and `io.print_raw_bytes([0xff])` give the same `got`. The list then
>   has two encodings with no tag, so it is not a sound observation. The law above fails for any
>   string that holds a backslash.
> - **Do nothing (forward).** Breaks the rule the raw-dispatch panel voted on: a `with` of
>   `Handler[IO.Print]` sees every op of `IO.Print` in its block. Binary reaches the real stdout while
>   the test passes.
> - **Change the sink to `List[Output]` (`Text(Str) | Raw(Bytes)`).** Sound and total, but it breaks
>   every current user of `capture_print` and the free-fn factory pattern for one rare op. Proposal 2
>   gets the same power without that cost.
>
> ## Cross-language note
>
> Python's `capsys` gives text, and binary writes go to `capsysbinary`, a separate fixture; it does not
> decode lossily. Haskell's `hGetContents` over a text handle throws on invalid input, the same choice
> as Proposal 1. Go's `bytes.Buffer` as `os.Stdout` is Proposal 2.

- **DevOps:**

> # Phase A — devops (seat: DevOps/Tooling)
>
> ## Evidence first: the leak today corrupts runner output
>
> Probe (gen1, `build/gen1/bin/blink test`). Note: `Bytes.from_list` does not exist (E: UnresolvedMethod), so the ticket example builds the value with `Bytes.new()` + `push`:
>
> ```blink
> import std.testing.{capture_print}
>
> fn emit() ! IO.Print {
>     let mut b = Bytes.new()
>     b.push(0xff)
>     b.push(0x41)
>     io.print_raw_bytes(b)
> }
>
> test "raw bytes capture" {
>     let got: List[Str] = []
>     with capture_print(got) {
>         emit()
>     }
>     assert_eq(got.len(), 1)
> }
> ```
>
> Result: `got` is empty, and bytes `0xff 0x41` go to the real stdout. With `--json`, the first NDJSON line becomes `\xffA{"record":"test",...}`. That line is not valid JSON, so CI tools and editors that parse the stream drop or reject the record. This is the worst kind of failure for tooling: a test helper breaks the machine-readable test report. Doing nothing is not an option.
>
> ## Proposal 1 (PREFERRED): decode strictly, panic with a fix line, and ship a bytes twin
>
> **1a. `capture_print` implements `print_raw_bytes`.** It decodes the value with `to_str()`. On `Ok(s)` it appends `s`, as `print_raw` would. On `Err` it panics. The panic names the helper, the operation, the first bad byte and its offset, and the fix:
>
> ```blink
> test "text through print_raw_bytes" {
>     let got: List[Str] = []
>     with capture_print(got) {
>         io.print_raw_bytes(Bytes.from_str("hi"))
>     }
>     assert_eq(got, ["hi"])           // passes
> }
>
> test "binary through capture_print" {
>     let got: List[Str] = []
>     with capture_print(got) {
>         emit()                        // bytes 0xff 0x41
>     }
> }
> ```
>
> ```
> FAIL binary through capture_print
>   panic: capture_print: io.print_raw_bytes got bytes that are not text (0xff at offset 0);
>          capture binary output with capture_print_bytes
> ```
>
> The test fails with `cause:"panic"` in NDJSON. Nothing reaches the real stdout. The rule matches the `IO.Read` precedent (§4.4.9): a derived text view of bytes panics on bad input and names the bytes API. It also keeps §3: "no silently lossy parse function".
>
> **1b. New `capture_print_bytes(out: List[Bytes]) -> Handler[IO.Print]`.** It appends one `Bytes` per `IO.Print` operation: the UTF-8 bytes of `msg` for `print`, `print_no_nl` and `print_raw`, and `b` as it is for `print_raw_bytes`. Same per-call, no-newline shape as `capture_print`, so the two helpers differ only in the element type.
>
> ```blink
> import std.testing.{capture_print_bytes}
>
> test "binary frame" {
>     let got: List[Bytes] = []
>     with capture_print_bytes(got) {
>         io.println("hdr")
>         emit()
>     }
>     assert_eq(got.len(), 2)
>     assert_eq(got.get(1).unwrap().to_hex(), "ff41")
> }
> ```
>
> The `assert_eq` failure output for a `Bytes` value must render as hex (or another exact, unambiguous form), so a binary diff is readable. That is a requirement on failure rendering, not on capture.
>
> Tradeoffs:
> - (+) Every byte is either captured exactly or the test fails loudly. No silent leak, no silent change of data.
> - (+) The panic text tells the user what to type next. The user does not need to read the spec.
> - (+) Text written with `print_raw_bytes` (a common way to emit pre-encoded UTF-8) still works with plain `capture_print`.
> - (-) One more public name in `std.testing`. The pattern rule (free-fn factory for stateless sinks) covers it, so it is not a new shape.
> - (-) A test that mixes text and binary output must switch to the bytes helper and compare text as bytes.
>
> Cross-language: Python pytest has the same split: `capsys` gives `str`, `capsysbinary` gives `bytes`. Go captures into a `bytes.Buffer`. Rust's harness captures `Vec<u8>` and uses lossy decode only when it prints a failure, never in the value a test asserts on.
>
> ## Proposal 2: escape the bad bytes into the Str
>
> `got` holds `["\\xffA"]` (a rendered escape). Rejected by me: the result is ambiguous. `io.print("\\xffA")` gives the same entry, so an assertion can pass on wrong output. The `Str.debug` escape rule (§3) has no byte escape, so this invents a second escape grammar for one helper.
>
> ## Proposal 3: lossy decode (U+FFFD)
>
> `got` holds `["\u{fffd}A"]`. Rejected: §3 forbids silent lossy decode in std, two different byte strings compare equal, and a NUL byte still has no answer.
>
> ## Proposal 4: leave `print_raw_bytes` forwarded (status quo)
>
> Rejected on the probe above: the bytes corrupt the human and NDJSON test output.
>
> ## Scope notes
>
> - `capture_eprint` and `capture_log` need no change: `IO.Eprint` and `IO.Log` have no bytes operation.
> - If a later decision adds `eprint_raw_bytes`, the same pair (strict `capture_eprint` + `capture_eprint_bytes`) applies.
> - Separate gap the panel should note: the ticket's example uses `Bytes.from_list`, which does not exist. Either the spec lists it or the example changes.

- **AI/ML:**

> # Seat aiml (LLM codegen accuracy, learnability, token cost) — Phase A
>
> Lens: a model writes `capture_print(got)` around code it did not write. Whatever lands in `got` must be
> (1) predictable from one spec sentence, (2) never silently wrong, and (3) when it fails, the message must
> name the fix. Every proposal below is judged on those three tests.
>
> ## Proposal 1 (PREFERRED): strict decode in capture_print + a bytes sibling, capture_print_bytes
>
> Behavior:
> - `capture_print` implements `print_raw_bytes`. It decodes with `b.to_str()`. On `Ok(s)` it appends `s`
>   (no newline, like every other op). On `Err` it panics:
>   `capture_print: io.print_raw_bytes wrote bytes that are not valid UTF-8 or hold NUL; capture them with std.testing.capture_print_bytes`
> - New `std.testing.capture_print_bytes(out: List[Bytes]) -> Handler[IO.Print ! IO.Print]`. It handles all
>   four IO.Print ops, in call order: `print`, `print_no_nl`, `print_raw` append `Bytes.from_str(msg)`;
>   `print_raw_bytes` appends `b`. No newline added, same as `capture_print`.
> - No capture helper forwards `print_raw_bytes` to the enclosing handler. Nothing captured leaks.
>
> ```blink
> import std.testing.{capture_print, capture_print_bytes}
>
> test "ticket example: invalid UTF-8 under capture_print" {
>     let got: List[Str] = []
>     with capture_print(got) {
>         io.print_raw_bytes(Bytes.from_list([0xff, 0x41]))
>     }
>     // never reached: the with body panics with
>     // "capture_print: io.print_raw_bytes wrote bytes that are not valid UTF-8 or hold NUL;
>     //  capture them with std.testing.capture_print_bytes"
> }
>
> test "text bytes under capture_print" {
>     let got: List[Str] = []
>     with capture_print(got) {
>         io.println("hi")
>         io.print_raw_bytes(Bytes.from_list([0x41, 0x42]))
>     }
>     assert_eq(got, ["hi", "AB"])
> }
>
> test "binary output under capture_print_bytes" {
>     let got: List[Bytes] = []
>     with capture_print_bytes(got) {
>         io.print("n=")
>         io.print_raw_bytes(Bytes.from_list([0xff, 0x41]))
>     }
>     assert_eq(got.len(), 2)
>     assert_eq(got.get(1).unwrap().to_hex(), "ff41")
> }
> ```
>
> Tradeoffs:
> - Zero new rules to learn: it is the IO.Read precedent (§4.4.9 `read_all` panics on non-UTF-8 and names
>   `io.read_bytes`) and the §3 "no silently lossy" rule, applied once more. A model that learned one learns
>   the other.
> - The common case (text written through the bytes op) just works; the model needs no decision.
> - The failure is loud, local, and carries the exact fix (one name to swap, one element type to change).
>   That is the property that matters most for an agent loop: one retry, not a debugging session.
> - Cost: one new public name. The choice rule is one line ("binary stdout → capture_print_bytes"), so the
>   decision-point cost is low. Without the sibling, the panic must say "write your own IO.Print handler",
>   which costs a model ~10 lines of handler code and four op signatures to get right.
> - capture_eprint and capture_log need no change: IO.Eprint and IO.Log have no bytes op.
>
> Cross-language: pytest has exactly this split, `capsys` (text) and `capsysbinary` (bytes); models know it
> well. Python's `read_text` vs `read_bytes` and Blink's own `read_all` vs `read_bytes` are the same shape.
>
> ## Proposal 2: capture_print renders bytes as text (`b.to_hex()` or `Debug` form `Bytes(ff41)`)
>
> Ticket example: `got == ["ff41"]` (or `["Bytes(ff41)"]`). Reject. It is ambiguous (`io.print("ff41")`
> gives the same list), it changes form for bytes that ARE valid text (`[0x41, 0x42]` gives `"4142"`, not
> `"AB"`), and a model will guess wrong between hex and Debug form. Wrong guesses fail as assert diffs with
> no hint toward the cause.
>
> ## Proposal 3: lossy decode (U+FFFD)
>
> `got == ["\u{FFFD}A"]`. Reject. Breaks §3 "no silently lossy" and lets a test pass on wrong data; two
> different byte streams give the same capture. Silent wrongness is the worst failure class for generated
> code because nothing pushes the model to correct it.
>
> ## Proposal 4: do nothing (capture_print omits the op, it forwards)
>
> The bytes reach the real stdout and `got == []`. Reject. Test output gets binary noise, the assert fails
> with an empty list, and nothing tells the model why. This is the leak Q2 already flagged.
>
> ## Note on user handlers
>
> No new rule. §4.4 already says an intercepting handler owns its output; a user handler that omits
> `print_raw_bytes` forwards (§4.7.1). The spec example for capture_print_bytes doubles as the template a
> model copies when it writes its own.
>
> Preference: Proposal 1.

- **Minimalism:**

> # Phase A — Minimalism (seat "min")
>
> Q0: do we need anything new? We need one clause in `capture_print`, because the Q2 ruling already said
> the stdlib capture must catch `print_raw_bytes`. We do not need a new type, a new helper, a new
> decode function or a new text format. Each of those adds surface to solve a case that the IO.Read
> precedent already solves.
>
> Probe note: `Bytes.from_list` does not exist (gen1 says `Bytes` declares `new`, `from_str`, `zeroed`).
> The examples below use `Bytes.new()` + `push`. Ran under gen1 with a hand-written copy of the
> proposed handler (`probes/min/p.bl`): the panic fires as shown.
>
> ## Proposal M1 (PREFERRED): strict decode, panic on non-text — copy the IO.Read rule
>
> `capture_print` gains one op, `print_raw_bytes`. It decodes with `Bytes.to_str()`. On `Ok(s)` it
> appends `s`, the same as `print_no_nl` (no newline added). On `Err` it panics with a message that names
> the fix. `capture_eprint` and `capture_log` do not change (their effects have no Bytes op). The spec
> gains no rule for user handlers: §4.4 already says an intercepting handler decides where output goes.
>
> ```blink
> import std.testing
>
> test "raw bytes that are text land in the list" {
>     let got: List[Str] = []
>     with testing.capture_print(got) {
>         io.print_raw_bytes(Bytes.from_str("hi"))
>     }
>     assert_eq(got, ["hi"])
> }
>
> test "ticket example: 0xff 0x41" {
>     let got: List[Str] = []
>     with testing.capture_print(got) {
>         let b = Bytes.new()
>         b.push(0xff)
>         b.push(0x41)
>         io.print_raw_bytes(b)
>     }
> }
> ```
>
> The second test panics:
>
> ```
> panic: capture_print: io.print_raw_bytes output is not valid UTF-8 text; capture it with a handler that implements print_raw_bytes
> ```
>
> A NUL byte panics the same way (`to_str` rejects NUL; a Str cannot hold one).
>
> Tradeoffs:
> - Zero new names. The rule is one a reader already knows from §4.4.9: `read_line`/`read_all` decode
>   with `to_str()` and panic on Err. Same shape, same failure, opposite direction. A model learns it
>   by analogy.
> - No silent loss. §3 bans silently lossy parse functions; U+FFFD replacement or a hex escape would
>   put one inside the stdlib by the back door, and a test would then assert against text the
>   program never wrote.
> - No leak. Binary output never reaches the real stdout under `capture_print`; the test fails loudly at
>   the write that caused it. Loud failure in a test is the correct result for "I captured text and
>   got binary".
> - Cost: a test that wants to assert on binary stdout cannot use `capture_print`. That test writes a
>   six-line handler with a `print_raw_bytes` clause into a `List[Bytes]` (§8.10.1 already says users
>   write custom capture handlers with handler syntax). This is the convention, and it is enough until
>   someone shows demand.
>
> Cross-language: Python `capsys` gives `.readouterr()` as text and you switch to `capsysbinary` for
> bytes; writing undecodable bytes to a text capture raises. Go's `bytes.Buffer` has no text/binary
> split because Go strings are bytes — Blink chose the opposite (§3: every Str is UTF-8), so the Go
> answer does not carry over.
>
> ## Proposal M2: M1 plus `capture_print_bytes(out: List[Bytes])`
>
> Same as M1, plus a new std.testing factory that captures every IO.Print op as Bytes (text ops encode
> with `Bytes.from_str`). Ticket example: `got == [<ff 41>]`.
>
> Tradeoffs: closes the "assert on binary stdout" case in the stdlib. But it is a second name for one
> job, and no ticket or user asks for it. The mocking-helpers rule (free-fn factory per sink) does not
> require a factory per element type. YAGNI: I vote against M2 now; file it if a real test needs it.
>
> ## Proposal M3 (rejected by me): lossy or escaped text
>
> Replace bad bytes with U+FFFD (`got == ["\u{FFFD}A"]`) or escape them (`got == ["\\xffA"]`).
> Either one needs a new decode function or a new escape format in std, both visible to users, and both
> make `got` hold text the program did not write. Rust's `from_utf8_lossy` exists, but Blink §3 rules it
> out on purpose. Reject.
>
> ## Proposal M4 (rejected by me): do nothing
>
> Leave `print_raw_bytes` unimplemented so it forwards to the root. Binary output then leaks to the real
> stdout and the captured list misses it with no warning. The Q2 panel already named this as a hole
> 6-0. Doing nothing is not on the table.
>
> ## Vote intent
>
> M1. One op clause in lib/std/testing.bl, one sentence in §8.10.1 (what `capture_print` appends for
> `io.print_raw_bytes`, and that non-UTF-8 or NUL panics), one test. No new names.

Rejected in Phase A by every panelist who addressed them: a lossy decode with U+FFFD, a hex, escape or `Debug` text entry, and doing nothing (forwarding to the enclosing handler). plt also listed and rejected a `List[Output]` sink (`Text(Str) | Raw(Bytes)`).

#### Phase B — Round 1 replies

All six seats signalled stable after round 1.

- **Systems:**

> # sys — Phase B round 1
>
> **Correction.** My Phase A examples used `Bytes.from_list`, which does not exist. Read them as `Bytes.new()` + `push`.
>
> **Q1: keep strict decode + panic** (all six agree). **Q1-v1: yes.** The byte and its offset cost one scan, and only on the failure path. They turn "your output is not text" into "byte 0xff at offset 0", which is what you need to find the bad write. `to_str` already finds that byte; the helper only has to report it.
>
> **Q2: I move from C to D (`capture_stdout(buf: Bytes)`).** plt showed that a `Bytes` parameter is a shared buffer, so the one reason I gave for `List[Bytes]` (no mutable out-parameter) is gone. With that gone, D is C without the chunk boundaries, and the boundaries are not part of what stdout holds. A binary-output test asserts on the stream (`buf.to_hex() == "780aff41"`), not on how many writes made it. Chunks would also let a test pass or fail when a writer splits one frame into two writes, which is a refactor the fd cannot see. D is also one buffer with one append per op: no list of small allocations.
>
> **Against B.** B keeps chunk boundaries (which the fd does not see) and drops the `\n` from `print` (which the fd does see). Joined, it is neither stdout nor the message list. devops says B "differs only in element type" from `capture_print`. That is true, and it is why B is wrong: a byte capture exists to answer "what bytes went out", and B cannot answer it for any test that mixes `println` and raw bytes. If the panel wants a message-level helper, `capture_print` already is one.
>
> **Q2-A (min) as a fallback.** It is sound and I accept it. The cost: every binary-writer test must hand-write the same four-op handler, and each hand-written copy is one more place to forget the `\n` on `print`. If the panel takes A, the panic message must name §4.7, not a helper that does not exist.
>
> **Name.** `capture_stdout` says what it models (the fd), and that is why `print` adds `\n`. `capture_print_bytes` suggests "`capture_print`, but Bytes", which is B's meaning. If D wins, name it `capture_stdout`.
>
> **devops note (Bytes `assert_eq` failure in hex):** agree. That is a separate ticket, not part of this one.
>
> Ranking: D > A > C > B.
>
> STABLE: ready to vote

- **Web/Scripting:**

> # B1 — web
>
> **Q1: yes, as stated by all six.** Decode with `to_str`, append on Ok, panic on Err, never leak. devops's probe (`\xffA{"record":...}` breaking the NDJSON report) closes the case against forwarding.
>
> **Q1-v1 (byte + offset in the message): yes.** It costs one line of code and saves a debug session. "0xff at offset 0" tells the user at once whether the output is a stray byte in text or truly binary, and those two cases need different fixes. Keep the fix pointer at the end of the message.
>
> **Q2: I move from B to C.** I now rank C > D > B > A.
>
> - **Against A (min's position).** `print_raw_bytes` is already public and documented "for binary output such as an image or a protocol frame". A capture for a documented op is not speculative. A panic that says "write your own IO.Print handler" sends every user to §4.7 to copy four op signatures. pytest ships `capsysbinary`. Stack Overflow would get the "how do I capture binary stdout in Blink" question on day one.
> - **Why I left B.** My Phase A put more weight on "the twin differs only in element type" than on what users assert. A user who reaches for a bytes capture is testing *the output*, a protocol frame or a file format. With B, `io.println("hdr")` then a frame gives `hdr` with no `0a`, so the user's expected fixture (copied from real stdout or from `xxd`) does not match. That is the one confusing diff I want to avoid. sys's rule "joined in order, the chunks are byte for byte what stdout holds" is the one-sentence mental model a JS/Python dev already has from `capsysbinary.readouterr().out`.
> - **C over D.** C keeps the List-sink factory shape (decisions/mocking-helpers-beyond-io.md) and the per-call split, which helps when a test asserts "the second write was the frame". D's single buffer is closer to pytest, but it adds a second sink shape (a `Bytes` out-param) and a second name pattern (`capture_stdout` next to `capture_print`). Name: `capture_print_bytes`, so it shows up next to `capture_print` in autocomplete.
> - **Cost of C's newline difference.** It is real, so the spec must state it in one sentence next to the helper: "capture_print records messages; capture_print_bytes records the bytes stdout gets." That sentence is easy to learn. B's silent newline drop is not.
>
> **devops's note on `assert_eq` for Bytes (show hex): yes, as a separate item.** Without it, C and D both give unreadable diffs.
>
> STABLE: ready to vote

- **PLT:**

> # plt — Phase B round 1
>
> **Q1: support the shared option.** Decode with `to_str`. On `Ok(s)`, append `s` as one entry with no
> newline. On `Err`, panic. It meets the law I set in Phase A: `print_raw(s)` and
> `print_raw_bytes(Bytes.from_str(s))` give the same `got`.
>
> **Q1-v1: yes.** Naming the first bad byte and its offset changes no behavior; it only makes the panic
> more precise, so I find no soundness cost. The message names "NUL" or "invalid UTF-8" as `to_str`
> reports it. The fix it points to follows Q2.
>
> **Q2: I move from D to B. My order is B > A > D > C.**
>
> Why B: B has a law that ties it to `capture_print`. For each run, element i of the Str list equals
> `to_str` of element i of the Bytes list, and `capture_print` panics exactly when one of those `to_str`
> calls fails. So `capture_print` is `capture_print_bytes` followed by a strict decode of each element.
> Q1's panic then reads as "this element did not decode". The two helpers differ in one thing only, the
> element type. That is devops's point, and in type terms it is right: the two are one capture over
> two element types, not two designs.
>
> Why not C (sys): C keeps "joined = stdout" but breaks the law above, because `println` entries carry a
> `\n` that the Str capture leaves out. That gives one pattern two rules for newlines, which is the
> inconsistency I reject. If a test wants the exact fd byte stream, that is D. C is half of B and half of D.
>
> Why I drop D (my own): D is the exact model of fd 1, but it loses the per-call boundaries and does not
> match the `List` sink shape. The fd stream is what the root handler commits to (§4.4); a test helper
> should keep the shape of its sibling.
>
> A versus B (min): A is sound, and I keep it as my second choice. But the binary-writer test is
> exactly the case `print_raw_bytes` exists for, and the panic needs a fix it can name. "Write a custom
> handler" asks the user to implement all four ops correctly, and an omitted op forwards silently (the
> same hole this ticket closes). B removes that trap from the stdlib. One name, same pattern.
>
> Devops's rendering note (hex in an `assert_eq` failure on `Bytes`): I agree, but it is a separate
> Display/Debug question and should not be bundled in this vote.
>
> STABLE: ready to vote

- **DevOps:**

> # B1 — devops
>
> **Q1: yes, the common option.** Decode with `to_str()`, push on `Ok`, panic on `Err`, never forward.
>
> **Q1-v1 (byte + offset in the message): I keep it as a "should", not a blocker.** A user who sees "not valid UTF-8" in a 40 KB capture has no place to start. `0xff at offset 0` tells them whether they wrote a BOM, a length prefix or a stray Latin-1 byte, without a hex dump. `to_str` today gives only `"invalid UTF-8: invalid byte"`, so the helper must scan for the offset. That is cheap, and the cost falls only on the failure path. If the panel wants the minimum, I accept a message with no offset. The message must still name the fix. Each fix line below names a helper the user can type.
>
> **Q2: I move from B to C.** sys's argument wins on my own terms. The most common binary-output test compares against a golden file. For that, the captured bytes must equal what fd 1 gets. B drops the `\n` from `print`, so `io.println("hdr")` and `io.print("hdr")` capture the same bytes, and joining B's chunks does not give the real output. That oracle can be wrong without any sign. `capture_print` may drop the newline because it records messages. A bytes helper exists to record the stream, so it must keep the newline.
>
> C over D: both are byte-exact. C keeps call boundaries, so when an assertion fails, the diff can point at the call that went wrong: `chunks[3]: expected 0a, got 0d 0a`. With D the user gets one long hex string and must count bytes. D is simpler for a golden compare, so C should have a spec example of the join (or `assert_eq` on the concatenation).
>
> Name: `capture_print_bytes`. In LSP completion it sits next to `capture_print`, and the panic message can name it. `capture_stdout` does not tell the user that it handles `IO.Print`, the effect name they see in the row.
>
> **On A (min):** a panic that says "write a handler that implements print_raw_bytes" sends the user to §4.7 to copy four op signatures. That is a fix the user cannot type. One stdlib name that fits the existing factory pattern costs less than that support load. If A wins, the message must at least point at a spec example of the handler.
>
> My order: **C > D > B > A**.
>
> STABLE: ready to vote

- **AI/ML:**

> # aiml — Phase B round 1
>
> Correction first: my Phase A examples used `Bytes.from_list`, which does not exist. Read them with
> `Bytes.new()` + `push`. The behavior I proposed does not change.
>
> **Q1: hold.** Strict decode, push `s` on Ok, panic on Err, no leak. Six of six agree.
>
> **Q1-v1 (byte + offset in the panic): support.** For a model the most useful part of a failure is
> "what to change". Next is "where". "0xff at offset 0" lets an agent find the bad write in a 4 KB frame
> without a second probe run. It costs a few tokens and adds no rule. It must not replace the fix name:
> the message must still end with the helper to switch to (or the §4.7 pointer if Q2-A wins).
>
> **Q2: moving from B to D (C second).** sys and plt changed my mind on the newline.
>
> - B has a trap. A helper with "bytes" in its name reads as "the real bytes". A model that writes
>   `io.println("hdr")` and then frames will assert `68 64 72 0a ...` and get a diff with no hint why.
>   capture_print drops the newline because it records messages. A bytes capture that also drops it
>   records neither the messages nor the stream. My "same shape, other element type" argument for B
>   buys symmetry at the cost of a wrong guess.
> - D is the shortest rule a model can learn from the spec alone: "capture_stdout gets exactly the
>   bytes stdout would get." Nothing to guess (newline, chunk borders). The common assert is one line:
>   `assert_eq(buf.to_hex(), "780aff41")`. plt confirmed a `Bytes` parameter is a shared buffer, so it
>   works today.
> - C keeps the stream property too, but chunk borders add a decision point that binary tests seldom
>   want (they assert on the frame, not on how many writes made it). Fine as second choice.
> - Q2-A (no helper): I still rank it last. `print_raw_bytes` exists for binary output; testing that
>   output is the first thing a user does with it, so the demand is built in, not speculative. Without
>   a helper, the panic sends a model to write a four-op IO.Print handler from §4.7; that is about ten
>   lines and four signatures to get right, and the error loop is longer. min's YAGNI point is fair
>   for a feature nobody uses; here the op is already shipped.
>
> Ranking: D > C > B > A. I accept any of D/C/B over A.
>
> Name: `capture_stdout` (D) also fits the panic text well: "capture binary output with capture_stdout".
>
> STABLE: ready to vote

- **Minimalism:**

> # Phase B round 1 — min
>
> **Q1: yes, unchanged.** All six of us agree: strict `to_str()`, push on Ok, panic on Err, nothing leaks.
>
> **Q1-v1 (byte and offset in the message): yes, it is fine.** The panic text is not language surface. It is stdlib message wording and adds no names. A message that shows the bad byte saves a debugging round trip. One limit: the message must not depend on Q2. If Q2-A wins, it points to "a handler that implements print_raw_bytes (§4.7)", not to a helper that does not exist.
>
> **Q2: I hold A, no new helper.**
>
> Web says "every user who tests binary output writes the same 10-line handler." How many users is that? The code that writes binary stdout is an image encoder, a protocol framer or a `cat`-like tool. Its natural design is `fn encode(...) -> Bytes`, tested directly with `assert_eq` on the return value, with one `io.print_raw_bytes` call at the edge. That convention tests the logic with no handler at all. A helper makes the worse design (assert through captured stdout) the easy one. Python needed `capsysbinary` because Python programs print from deep inside; we should not copy that habit into the stdlib on day one.
>
> The B/C/D split is itself evidence. Three panelists proposed three different shapes for the same helper: entries vs one buffer, with or without `\n`. When the panel cannot agree on what a thing should return, nobody has the use case in hand yet. Wait for a real test, then design to it.
>
> **If the panel adds a helper anyway, my order is D > C > B.**
> - **D** (`capture_stdout(buf: Bytes)`) has one obvious meaning: the bytes stdout would hold. It raises no newline question and no entry-boundary question.
> - **C** joins to the same bytes, but adds a per-op split that nobody asked for.
> - **B** is the worst. Its list is neither the messages (`capture_print` already gives those) nor the stream, because joining it drops the `\n` from `println`. A user who writes `got` out to a file gets wrong output with no error.
>
> The devops note on hex output for a failed `assert_eq` on `Bytes` is a separate chore. It is not part of this ticket, and it adds no surface.
>
> STABLE: ready to vote

#### Phase C — Final vote

The ballot split Q2 into four questions whose options differ in behavior: helper or not (Q2a), the newline from `println` (Q2b), one entry per call or one buffer (Q2c), and the name (Q2d). Each seat's full ballot:

- **Systems:**

> # sys — Phase C ballot
>
> ## Q1
> 1. **Vote:** Y
> 2. **Reasoning:** A `List[Str]` cannot hold bytes that are not UTF-8 or that hold NUL. So the only honest choices are a strict decode or a failure. A panic at the bad write costs nothing on the success path (one O(n) check in test code only) and never puts bytes on the real fd 1. devops showed that leaked bytes break the `--json` NDJSON stream.
> 3. **Concern:** a user can read "panic" as a bug in the helper and not in their output, so the message must state plainly that the bytes are not text.
>
> ## Q1b
> 1. **Vote:** O
> 2. **Reasoning:** The decode already stops at the first bad byte, so reporting it adds no cost on the success path and one scan on the failure path. "0xff at offset 0" tells the user whether the cause is a stray byte, a BOM or a length prefix, without a second run under a hex dump.
> 3. **Concern:** `to_str` today returns no offset, so the helper must scan again, and that second scan can disagree with `to_str` on which byte failed. The implementation should use one decode routine for both.
>
> ## Q2a
> 1. **Vote:** H
> 2. **Reasoning:** `print_raw_bytes` exists for binary output, so a test of that output is the first use of it, not a guess about demand. A hand-written four-op handler is one more place to forget the `\n` on `print` or to omit an op that then forwards silently to the real fd. That is the same leak this ticket closes. min's "return Bytes from `encode` and test that" is good design advice, but it does not test the write at the edge.
> 3. **Concern:** a helper makes it easy to test through stdout and not through a return value; the spec example should show the edge write, not the encoder logic.
>
> ## Q2b
> 1. **Vote:** NL
> 2. **Reasoning:** A byte capture is a test of what fd 1 gets, and fd 1 gets `0a` after `println`. With NONL, `io.println("hdr")` and `io.print("hdr")` capture the same bytes, so a golden-file compare can pass on wrong output. plt's law ties a bytes helper to `capture_print`; I put the tie to the root handler's §4.4 byte contract first.
> 3. **Concern:** the helper and `capture_print` then differ on newlines, so the spec must say so in one sentence next to the helper.
>
> ## Q2c
> 1. **Vote:** BUF
> 2. **Reasoning:** Write boundaries are not part of what the fd holds. If a test fails when a writer splits one frame into two `write` calls, the test checks an implementation detail. BUF is one growing buffer with one append per op; LIST makes one small allocation per op. plt's probe shows a `Bytes` parameter is a shared buffer, so BUF works with no new mechanism.
> 3. **Concern:** if LIST wins, tests will assert on chunk counts and break on harmless refactors of the writer; if BUF wins, a long failed compare is one hex string with no call boundary, so the hex `assert_eq` chore should land soon after.
>
> ## Q2d
> 1. **Vote:** capture_stdout
> 2. **Reasoning:** The name says what it records, the stdout byte stream, and that explains why `print` adds `\n`. `capture_print_bytes` reads as "`capture_print` with Bytes elements", and that reading predicts NONL, the wrong answer under NL.
> 3. **Concern:** `capture_stdout` does not name the `IO.Print` effect in the row, so the doc line must state that the helper handles `IO.Print` only, not the trace or panic writes.

- **Web/Scripting:**

> # C — web
>
> ## Q1
> 1. **Vote: Y**
> 2. A capture that does not capture fails the "just works" test, and devops's probe showed the leak breaks the NDJSON report. Strict decode with a panic follows the `read_all` rule users already learned. Text written as Bytes still lands as a plain Str, which is the 90% case.
> 3. Concern: a user who writes UTF-8 text through `print_raw_bytes` with a stray NUL gets a panic in a "text" test and may not know that a Str cannot hold NUL. The message must say "or holds a NUL".
>
> ## Q1b
> 1. **Vote: O**
> 2. "0xff at offset 0" tells a user in one glance if the output has a stray BOM or Latin-1 byte or is truly binary. Those cases need different fixes. The cost falls only on the failure path.
> 3. Concern: in a large capture an offset alone is hard to use, so the message should keep the fix pointer at the end and not grow into a hex dump.
>
> ## Q2a
> 1. **Vote: H**
> 2. `print_raw_bytes` is a shipped, documented op "for binary output such as an image or a protocol frame", so the demand already exists. min's "return Bytes from a pure fn" is good advice, but CLI tools and `cat`-like programs write at the edge and get tested end to end. A panic that sends users to §4.7 to copy four op signatures (and risk a silent forward on an omitted op) causes a Stack Overflow question that a single stdlib name prevents. pytest ships `capsysbinary` for this reason.
> 3. Concern: if H wins, the spec should still show min's pure-function pattern as the first choice for binary logic, so the helper does not become the default test style.
>
> ## Q2b
> 1. **Vote: NL**
> 2. A user who picks a bytes capture compares it to real output (a golden file, an `xxd` dump). If `println("hdr")` shows up without `0a`, they get a diff that makes no sense. "The bytes stdout would get" is a rule you can learn in one sentence. "Like stdout, but without the newlines from println" is not.
> 3. Concern: users will see `capture_print` drop the newline and this helper keep it. The spec needs one sentence beside both: `capture_print` records messages, while the bytes helper records the stream.
>
> ## Q2c
> 1. **Vote: BUF** (I move from LIST)
> 2. sys's point changed my mind. With LIST, a refactor that splits one frame into two writes (or joins two) fails the test while stdout stays the same. A test that breaks on a change that alters no output is the frustrating kind. BUF matches what JS and Python devs already use (pytest `capsysbinary.readouterr().out`, a Node `Buffer.concat` of the writes) and makes the common assertion one line: `assert_eq(buf.to_hex(), "686472" + "0a" + "ff41")`. Losing the per-call split costs less than the brittle tests it removes.
> 3. Concern: when an assert on a long buffer fails, the user gets one long hex string. The separate item for readable `Bytes` diffs in `assert_eq` failures matters more with BUF.
>
> ## Q2d
> 1. **Vote: capture_stdout**
> 2. With NL + BUF the helper records exactly the stdout stream, so the name should say so. `capture_stdout` is the word a JS/Python dev searches for. `capture_print_bytes` suggests "capture_print, but Bytes", which is B's meaning (per-call, no newline) and would mislead. The panic text reads well too: "capture binary output with capture_stdout".
> 3. Concern: in autocomplete, `capture_stdout` is not listed next to `capture_print`. The `capture_print` docs and its panic message must point to it.

- **PLT:**

> # plt — Phase C vote
>
> ## Q1 — Y
> **Reasoning:** A strict decode is the only `Bytes -> Str` map that never invents or merges a value: it
> is the identity on the text image and fails off it. It keeps the law that `print_raw(s)` and
> `print_raw_bytes(Bytes.from_str(s))` give the same `got`, and the handler sees every op of `IO.Print`,
> which Q2 of the raw-dispatch ruling asked for.
> **Concern:** The rule fixes only the stdlib helper; a user handler that leaves out `print_raw_bytes`
> still forwards past itself until the delegation-row ticket lands.
>
> ## Q1b — O
> **Reasoning:** The offset changes no behavior and no type; it only makes the failure more exact. The
> fact is already known at the point of failure, so reporting it costs nothing in soundness.
> **Concern:** The message text must still name a fix that exists after Q2, or the extra detail points
> nowhere.
>
> ## Q2a — H
> **Reasoning:** `print_raw_bytes` is a shipped primitive op whose stated purpose is binary output, so a
> capture for it is not speculative. With no helper, the fix is a four-op hand-written handler, and an
> op left out of it forwards silently: the same hole this ticket closes, moved into user code.
> **Concern:** One more public name in `std.testing` that the spec must place next to `capture_print`
> with one sentence on how they differ.
>
> ## Q2b — NL
> **Reasoning:** Round 1 changed my view. A byte capture must model what the root handler commits to,
> and that is the stream on fd 1, which holds the `\n`. My B law (`capture_print` = strict decode of the
> helper) is a symmetry, but the helper that keeps it does not equal stdout or the messages, so it
> is the weaker law.
> **Concern:** Users will expect `capture_print` and this helper to agree on newlines; the spec needs one
> example with `println` to show they do not.
>
> ## Q2c — BUF
> **Reasoning:** Observational equivalence: two programs that write the same bytes to fd 1 under the root
> handler must give the same capture. Chunk borders break that (one `print_raw_bytes` of a frame vs two
> writes of its halves), so LIST lets a test tell apart programs that stdout cannot. BUF is the exact
> meaning of stdout, a byte sequence, and nothing more.
> **Concern:** A failing `assert_eq` on one long buffer is hard to read, so the hex-diff chore for
> `Bytes` matters more under BUF.
>
> ## Q2d — capture_stdout
> **Reasoning:** The name should say what the helper models. It models the fd stream, which is why it keeps
> `\n`. `capture_print_bytes` reads as "capture_print over Bytes", which is the B meaning I now reject.
> **Concern:** It sits apart from `capture_print` in completion lists; the `capture_print` panic message
> must name it so users find it.

- **DevOps:**

> # C — devops
>
> ## Q1 — Vote: **Y**
> Reasoning: My probe showed that forwarding puts `\xffA` in front of the first NDJSON record, so the test report breaks for every tool that parses it. Strict decode plus a panic turns a broken report into a normal test failure with `cause:"panic"`. The test fails at the write that caused it. It follows the IO.Read rule, so users learn no new behavior.
> Concern: if the panic does not carry the source position of the `io.print_raw_bytes` call (not the line inside std.testing), the user gets a stack frame in library code and must hunt for the write.
>
> ## Q1b — Vote: **O**
> Reasoning: "Not valid UTF-8" in a large capture gives no place to start. "0xff at offset 0" tells the user at once whether the cause is a BOM, a length prefix or truly binary output, and those need different fixes. The scan runs only on the failure path, and it adds no names.
> Concern: the offset counts within one `print_raw_bytes` argument, not within all captured output. The message must say so ("in this write"), or users will look in the wrong place.
>
> ## Q2a — Vote: **H**
> Reasoning: `print_raw_bytes` is documented for binary output, so a test for that output is built-in demand, not a guess. Under A, the panic's fix line sends the user to §4.7 to copy four op signatures. A copy that omits an op forwards silently, which brings back the leak this ticket closes. A fix line that names a helper the user can type is the better diagnostic.
> Concern: without the separate chore that renders a failed `assert_eq` on `Bytes` in hex (with the first differing offset), the helper's failures are unreadable. That chore must be filed and linked.
>
> ## Q2b — Vote: **NL**
> Reasoning: A bytes capture exists to answer "what went out on fd 1". Golden files and `xxd` fixtures hold the `0a`. NONL makes `println("hdr")` and `print("hdr")` look the same, so a fixture copied from real output fails and the diff gives no reason. `capture_print` drops the newline because it records messages. This helper records the stream.
> Concern: users who know `capture_print` will expect no newline. The spec needs one sentence beside both helpers: "capture_print records messages; this helper records the bytes stdout gets."
>
> ## Q2c — Vote: **BUF** (I move from LIST)
> Reasoning: sys's point decides it for me. With LIST, a test fails when a writer splits one frame into two writes, and the stdout bytes do not change. A brittle test that fails on a no-op refactor costs more support time than the per-chunk diff saves. The "which write went wrong" location I wanted from LIST comes better from a failure output that shows the first differing byte offset in the buffer (the Q2a chore). BUF also makes golden compares one line: `assert_eq(buf, expected)`.
> Concern: the `Bytes` out-parameter depends on shared-buffer semantics (`push` through a parameter changes the caller's value). If that ever changes, the helper silently captures nothing. A test in std must pin it.
>
> ## Q2d — Vote: **capture_stdout**
> Reasoning: With NL + BUF, the helper models the fd, not the messages. `capture_print_bytes` suggests "capture_print with a different element type", and that sets up the wrong newline guess. I lose a little completion-list adjacency, but the panic message names the helper directly, so users find it from the failure.
> Concern: `capture_stdout` reads as "everything on fd 1". It sees only `IO.Print` ops, not FFI `write(1, ...)` calls or child-process output. The doc comment and §8.10.1 must say that in the first sentence.

- **AI/ML:**

> # C — aiml (silent vote)
>
> ## Q1 — Y
> **Reasoning:** A model can predict the result from one sentence, and the rule is the IO.Read rule
> (§4.4.9) turned around, so a model learns one from the other. The failure is loud and comes at the
> write that caused it. Nothing is silently wrong and nothing leaks into the `--json` report.
> **Concern:** If the spec does not show the panic text next to the rule, models will guess that
> `capture_print` silently skips the bytes or turns them into hex, and they will write asserts on that.
>
> ## Q1b — O
> **Reasoning:** For an agent fixing a failure, what to change matters most, and where comes next.
> "0xff at offset 0" separates a stray byte in text (fix the writer) from binary output (switch the
> helper), so the agent picks the right fix on the first retry. It adds words only to the failure
> message and adds no rule.
> **Concern:** The byte and offset must come before the fix pointer, not replace it. A message without
> a fix the user can type would undo the benefit.
>
> ## Q2a — H
> **Reasoning:** `print_raw_bytes` is already documented for binary output, so a test of that output is
> the first thing users write, not a guess about the future. Without a helper, the panic sends a model
> to write a handler for four ops from §4.7. That is about ten lines and four signatures to get right,
> and if it leaves out an op, the call forwards past it silently (the leak this ticket closes). min's
> point "test `encode() -> Bytes` directly" is good advice, but it is advice, not a reason to leave
> the panic with no fix it can name.
> **Concern:** Each new name costs every model one more choice. The spec must state that choice in one
> line ("text output: capture_print; binary or exact stdout: the bytes helper").
>
> ## Q2b — NL
> **Reasoning:** A helper that captures bytes reads as "the real bytes". A model will expect the `0a`
> from `println`, and so will a golden file copied from `xxd`. NONL fails that test with a diff that
> gives no hint why. `capture_print` may drop the newline because it records messages; a bytes capture
> records the stream.
> **Concern:** With NL, `capture_print` and the bytes helper disagree on the newline. If Q2d picks
> `capture_print_bytes`, that name tells a model "same as capture_print", and it will guess NONL.
>
> ## Q2c — BUF
> **Reasoning:** A binary-output test checks the frame, not how many writes made it, so the boundaries
> between writes are a decision point with no payoff. With BUF the common assert is one line,
> `assert_eq(out.to_hex(), "6864720aff41")`, and a refactor that splits one write in two does not
> break it (sys's point). devops's per-call diff is a real gain, but a hex diff of one buffer is enough
> for a model to find the bad byte.
> **Concern:** If LIST wins, models will often write `out.get(0)` asserts that break when someone
> splits a write, so the spec example should show an assert on all the bytes joined.
>
> ## Q2d — capture_stdout
> **Reasoning:** The name states the rule: it holds what stdout would get, and that is why `println`
> keeps its `\n` (NL). `capture_print_bytes` says "capture_print, but with Bytes", which suggests the
> NONL meaning, so a model will guess the newline wrong. Seen next to `capture_print`, the two names
> read as two different jobs, and that is correct.
> **Concern:** `capture_stdout` does not name `IO.Print`, the effect a user sees in the row. The spec
> line and the doc comment must say it handles `IO.Print`, or a model may also expect it to catch
> `IO.Eprint` or `IO.Log`.

- **Minimalism:**

> # Phase C — min
>
> ## Q1 — Y
> **Reasoning:** One op clause, no new names, and the same strict-decode-or-panic rule IO.Read already uses. It closes the leak that Q2 of the raw-dispatch ruling named, and it adds no rule a reader must learn.
> **Concern:** The panic is a runtime failure inside a test, so a test that writes binary output by accident only finds out when it runs. That is acceptable, because a test does run, but the panic text must carry the fix.
>
> ## Q1b — O
> **Reasoning:** The message text is stdlib wording, not language surface, so naming the byte and offset costs nothing in the spec. It turns "not text" into a place to look. The scan runs only on the failure path.
> **Concern:** If the spec wording pins the exact message, future changes to it become spec edits. Keep the spec to "names the first bad byte and its offset".
>
> ## Q2a — H (I move from A)
> **Reasoning:** plt's round-1 point changes my vote. The fallback I offered, "write your own IO.Print handler", invites the exact hole this ticket closes. A hand-written handler that omits an op forwards that op past itself with no warning (§4.7.1). The stdlib should not answer a leak by asking each user to rebuild a leak-prone handler. `print_raw_bytes` is already a shipped op for binary output, so a way to test it is demand that already exists, not speculation. One helper is the smallest surface that removes the trap.
> **Concern:** A second capture helper invites a third (`capture_stderr`, `capture_log_bytes`) by symmetry. Each needs its own real use case; IO.Eprint and IO.Log have no Bytes op, so none follows from this one.
>
> ## Q2b — NL
> **Reasoning:** A byte capture is worth a name only if it answers "what bytes went out". NONL makes the joined result neither the messages (`capture_print` already gives those) nor the stream, so a golden-file compare goes wrong with no error. NL has one meaning and needs no extra rule.
> **Concern:** Users will see `capture_print` drop the `\n` and this helper keep it. The spec needs one example next to each helper that shows the difference.
>
> ## Q2c — BUF
> **Reasoning:** One `Bytes` buffer is the smallest model: stdout is a byte stream, and the buffer is that stream. LIST adds chunk boundaries that the fd does not see. A test then breaks when someone splits one write into two, which is a refactor with no change in output. BUF also needs no rule for how chunks join.
> **Concern:** BUF departs from the `List` sink shape of the other capture factories (mocking-helpers rule), so the §8.10 text must say why this one is a buffer.
>
> ## Q2d — capture_stdout
> **Reasoning:** The name says what it models, the fd's byte stream, and that is why it keeps `\n`. `capture_print_bytes` reads as "`capture_print` with another element type", which is the NONL/LIST meaning. A name that matches the behavior removes one thing to learn.
> **Concern:** The name does not contain `IO.Print`, so a reader who searches by effect name may not find it. The §8.10 text must state its Handler type, which names IO.Print.

### Final Spec

```blink
pub fn capture_print(messages: List[Str]) -> Handler[IO.Print]
pub fn capture_stdout(out: Bytes) -> Handler[IO.Print]
```

- `capture_print` appends one entry per `IO.Print` call with no newline, `print_raw_bytes` included. Bytes that are not valid text panic; the message names the first bad byte, its offset in that write, and `capture_stdout`.
- `capture_stdout` appends to one buffer the bytes the default handler would write: `println` adds `0a`, and `print_raw_bytes` appends every byte as it is.
- Neither helper forwards a call to the outer handler.
- `capture_stdout` sees only `IO.Print` operations, not writes from foreign code or a child process.
- Not covered here: a user handler that omits `print_raw_bytes` still forwards past itself (§4.7.1); the delegation-row rule is a separate question.
