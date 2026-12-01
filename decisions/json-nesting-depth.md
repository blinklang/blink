[< All Decisions](../DECISIONS.md)

# The Nesting Depth of JSON Values — Design Rationale

**Gap:** §3.6.3 gives no nesting limit for `json.parse`. lib/std/json.bl caps it at 512 levels and returns `Err(JsonError)` past the cap, but the spec does not say so. The laws of §3.6.2 say that `json.parse(json.stringify(v))` is `Ok` for every `v`. That is false for a value that code builds deeper than 512. The writers, `==` and `Debug` recurse, so a value 200000 levels deep that code builds ended the process in `json.stringify`.

**Questions:** Q1, is there a cap on `json.parse`, and is it a fixed number or a parameter? Q2, what do `json.stringify`, `json.pretty`, `Display` and `==` do for a value that code builds deeper than the stack can recurse? Q3, does the answer to Q2 cover `Debug` too? All six panelists agreed in Phase A that the spec must say something (Q0), that past the cap `json.parse` gives `Err(JsonError)` and not a panic, and that the writers keep `-> Str`. They also agreed to limit the two laws to depth 512 or less.

**Already decided (not on the ballot):** `JsonValue` has the derived `Debug` text, and `Display` gives exactly the bytes of `json.stringify(v)` (see [JsonValue Debug and Display rationale](json-value-debug.md)). Pre-1.0 changes ship at once. Spec examples show behavior, not how the code works.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal, debate and vote rounds. Phase B ran one round, because all six were stable after it. Phase C was a silent vote. No Phase D ran, because no result was closer than 5-1.

#### Phase A — Independent proposals

All six picked a fixed cap of 512 on `json.parse` with a `JsonError` past it. Three listed a depth parameter as a fallback (Web W2, PLT P2, DevOps B). On the writers, four picked recursive writers that end the process past the stack (Web W1, Minimalism M1, AI/ML A, DevOps A). Two picked writers that return at any depth (Systems S1, PLT P1). AI/ML listed writers that panic past 512 as a fallback. The proposals follow, word for word. The byte counts in them come from different `nest` functions, so they do not all agree.

- **Systems:**

> Systems seat, Phase A: fixed parse cap of 512 in the spec, an Err past it, writers with no cap that never crash, and both laws limited to depth <= 512.
>
> Probe (gen1, sys_probe.bl in jdepth/): a value built in code 512 deep -> stringify -> parse is Ok. At 513 and 600 deep, parse gives Err "the value nests arrays and objects deeper than 512 levels at line 1, column 513". The law at 03:9073 is broken today.
>
> PROPOSAL S1 (my pick)
> Q0: Yes. A cap the user can hit is behavior and belongs in the spec.
> Q1: A fixed cap of 512 levels of Array/Object nesting. The top-level value counts as level 1, and scalars do not count. No parameter now (YAGNI). If a real use needs more, a later `json.parse_with(input, opts)` can add one without a break.
> Q2: Going past it is `Err(JsonError)` with the usual line/column at the first bracket past the cap and `path: ""`. Same for `json.decode`, which parses first. It is not a panic and not a fatal error. Hostile input is data, so it gets a Result.
> Q3: No cap on stringify/pretty, and they keep `-> Str`. The spec says they return for a value of any depth, limited only by memory, so a 200000-deep value gives a 400002-byte string and no core dump. The writer must use a heap-held stack, not C recursion. The cost is zero for shallow values (one small Vec of indices), and the output stays predictable. Same rule for `==` on JsonValue: it must not overflow for any depth.
> Laws: "Valid output" becomes "the output is RFC 8259 text". Parse gives Ok for it when the nesting depth of v is <= 512. "Round trip" applies to every v of depth <= 512. A deeper v stringifies fine, and parse then gives the depth Err above.
>
> ```
> import std.json.{JsonValue}
> import std.json
>
> fn nest(n: Int) -> JsonValue {
>     let mut v = JsonValue.Null
>     let mut i = 0
>     while i < n {
>         v = JsonValue.Array([v])
>         i = i + 1
>     }
>     v
> }
>
> fn main() {
>     let ok = json.parse("[".repeat(512).concat("]".repeat(512)))   // Ok
>     let bad = json.parse("[".repeat(100000))                       // Err: deeper than 512 levels, line 1, column 513
>     let s = json.stringify(nest(600))                              // Ok: 1202 bytes
>     let r = json.parse(s)                                          // Err: same message, column 513
>     let big = json.stringify(nest(200000))                         // returns, 400002 bytes, no crash
> }
> ```
>
> Why the cap stays even with an iterative parser: the cap protects every recursive consumer of the parsed tree, not only the parser. That covers derived Debug, derived from_json for recursive user types, and user code that walks the tree. Network input is the hostile source, and parse is the single gate for it. A value built in code is the programmer's own choice, so the writers need no gate.
>
> Tradeoffs from my seat:
> + A fixed number is a known stack bound: 512 x (read_value + read_array frames). The runtime can prove it fits on every target.
> - That is also a contract. A spawned task's stack on the smallest target (musl's default thread stack is 128 KB) must hold 512 levels plus the caller's frames. Someone must measure the frame cost on each target before the number is locked in. If it does not fit, the cap or the task stack size must change, not the spec's promise.
> - Iterative writers and == are more code than the recursive ones. They are worth it: "no crash for any value you can build" is the only predictable rule.
> - Derived Debug on a very deep value can still overflow. That is the general recursive-type question and is out of scope here. Under §4.7.2 it is a fatal runtime error.
>
> PROPOSAL S2 (fallback)
> Same parse cap. Writers stay recursive, and a value too deep for the stack is a fatal runtime error (§4.7.2 stack overflow), which the spec names. This is cheaper to build, but whether a program crashes then depends on target and task stack size, which I do not accept as specified behavior. S1 is better.
>
> Rejected: (a) a stringify cap that returns a Result. It makes every encode call site handle an Err that almost never happens, to fix a problem the writer can solve without a limit. (b) A parameter as the only API. Every caller must then pick a number, and most will pick "unlimited", which makes the C stack the cap again.
>
> Other languages: Rust serde_json (128, opt-out) and Go (10000) cap the parser only. Their encoders do not cap. Go's encoder recurses and can overflow, and Go's growable stacks hide that. Blink has fixed C stacks, so it must not copy that.

- **Web/Scripting:**

> Web seat Phase A: json.parse gets a fixed cap of 512 in the spec, an ordinary JsonError past it, the writers stay uncapped, and the laws apply only to depth <= 512.
>
> Probe (gen1, today): 512 nested `[` -> Ok. 513 -> Err "the value nests arrays and objects deeper than 512 levels at line 1, column 513". 100000 `[` -> the same Err at column 513 (no crash).
>
> ## Proposal W1 (my pick): put the current behavior in the spec
> - Q0: Yes. A crash on 100000 `[` is a real bug class (hostile request bodies). Users need to know the number, or they lose an afternoon to "why does my valid JSON fail?".
> - Q1: A fixed cap of 512 levels. Count each array or object as one level, so the top-level `[]` is depth 1. No parameter now. 512 is far deeper than real API payloads (serde 128, .NET 64, Ruby 100) and the stack still handles it. If someone files a real need, we can add an options form later without breaking anything. That is YAGNI for the 90% case.
> - Q2: An ordinary JsonError, the same as a syntax error: `path: ""`, and a message that names the limit plus the line and column where the 513th level opens. The user's code does not change. The `match`/`?` they already write for bad JSON catches it. A new error kind, a panic, or a fatal error would surprise a JS or Python developer and would let a remote client kill the process.
> - Q3: No cap on stringify or pretty. They still return `Str`. A `Result` on stringify would put `?` or `.unwrap()` on every log line, and Display (`"{v}"`) must return a Str anyway. A value built in code deeper than the stack can hold is a fatal stack overflow (§4.7.2). That is the same for `==`, `debug()` and Drop, and the same as any deep recursion in user code. Do not single out JSON.
> - Laws: limit "Valid output" and "Round trip" to `v` whose depth is at most 512. The spec should say outright that a deeper `v` stringifies fine, but parse gives the depth Err.
>
> ```blink
> import std.json
>
> fn nest(n: Int) -> JsonValue {
>     let mut v = JsonValue.Array([])
>     for _ in 1..n { v = JsonValue.Array([v]) }
>     v
> }
>
> fn main() {
>     let s = json.stringify(nest(600))      // Ok: a 1200-char Str
>     match json.parse(s) {
>         Ok(_) => io.println("ok")
>         Err(e) => io.println(e.message)
>     }
>     // the value nests arrays and objects deeper than 512 levels at line 1, column 513
>     let t = json.stringify(nest(200000))   // fatal stack overflow: the process ends, no panic hook
> }
> ```
>
> Tradeoffs (Web view): one number, one existing error type, no new API. Easy to explain in a docs sentence and on Stack Overflow ("JSON deeper than 512 is rejected; flatten it"). The only cost: the law needs a qualifier, and a user who builds a 600-deep tree gets text that Blink cannot read back. That user is rare and gets a clear message, not a crash.
>
> ## Proposal W2 (fallback if the panel wants a knob): `json.parse` stays at 512, and add `json.parse_with(input, max_depth: Int)` with a named argument. The cap stays a hard ceiling that the stack allows. Same Err shape. I would vote for this only if another seat shows a real use case today. Two entry points means docs and LLMs pick the wrong one.
>
> Rejected: a cap on stringify that returns a Result (bad ergonomics for the 99% case, and Display breaks), and "the spec says nothing" (leaves a crash or a hidden limit). Making the cap implementation-defined is also out, because "works on my machine" JSON is the worst case for a scripting user.
>
> Cross-language: Go (10000, error), serde (128, error, opt-out), .NET (64, option), Python (RecursionError, an exception people complain about). Every one of them reports parse depth as a normal parse error, and none of them caps the writer with a Result.

- **PLT:**

> PLT seat, Phase A: json.parse nesting cap. Probe (gen1): 511 and 512 nested `[` give Ok; 513 gives Err "...deeper than 512 levels at line 1, column 513".
>
> My stance: a law the implementation breaks is not a law. Today the "Valid output" and "Round trip" laws are false for a 513-deep value built in code, and stringify of a 200000-deep value is a fatal error, which a total `-> Str` signature does not admit. Fix both by putting depth into the laws, not by changing the writers' types.
>
> PROPOSAL P1 (preferred): fixed cap on parse, depth-bounded laws, depth-total writers
> - Q0: Yes. The spec must say it, because the cap shows in behavior and the laws are wrong without it.
> - Define depth: a scalar has depth 0; an Array or Object has depth 1 + the largest depth of its members. `[]` is 1. `[[1]]` is 2.
> - Q1: Fixed spec constant: json.parse and json.decode accept depth <= 512. No parameter now (YAGNI). A later `parse_with(opts)` can add one without breaking this rule.
> - Q2: Past the cap: Err(JsonError), path "", message with line/column at the opening bracket that goes past the cap (as now). It is ordinary bad input, not a panic and not fatal. Hostile input must never end the process.
> - Q3: No cap on writers. stringify, pretty, Display, Debug, ==, and Drop are total on every JsonValue: a deep value gives a Str (or Bool) and never overflows the stack. That is an implementation duty (iterative walk or explicit stack). Only memory limits them, the same as for a long List.
> - Laws: "Valid output" and "Round trip" hold for every v with depth(v) <= 512. Add a third law: for depth(v) > 512, json.parse(json.stringify(v)) is Err with the depth message. So the result is fully specified for every v; no gap.
>
> ```blink
> import std.json
>
> fn nest(n: Int) -> json.JsonValue {
>     let mut v = json.JsonValue.Null
>     for _ in 0..n { v = json.JsonValue.Array([v]) }
>     v
> }
>
> fn main() {
>     io.println("{json.parse(json.stringify(nest(512))).is_ok()}")   // true
>     io.println("{json.parse(json.stringify(nest(513))).is_ok()}")   // false: Err "...deeper than 512 levels at line 1, column 513"
>     let s = json.stringify(nest(200000))                           // Ok: a 400004-byte Str, no crash
>     io.println("{s.len()}")
>     io.println("{nest(200000) == nest(200000)}")                    // true, no crash
> }
> ```
> (100000 `[` input: Err at column 513, read in bounded stack.)
>
> Tradeoffs (PLT): the laws become conditional, but the condition is a decidable, structural predicate, and the out-of-range case is also specified, so the spec stays total. Writers keep `-> Str`, so Display stays a total function and composes with interpolation. The cost is an implementation duty: every recursive walk over JsonValue (6 operations today) must be stack-safe. I accept that cost; the other choice is a "total" function that kills the process, which is a lie in the type.
>
> PROPOSAL P2 (alternative): the cap is a parameter, so the law is unconditional
> - `json.parse(input)` keeps the 512 default; add `json.parse_with(input, max_depth: Int)`.
> - Law: `json.parse_with(json.stringify(v), max_depth: v.depth())` is Ok for every v. This is the cleaner law, but it adds API and a `depth()` method. I prefer P1 now and P2 when a user asks for a different depth.
>
> REJECTED: stringify -> Result[Str, JsonError]. It makes Display partial, adds a Result to each encode call for a case that never happens with real data, and moves the hostile-input defense to the side that has no hostile input. Also rejected: leave writers recursive and call the overflow "fatal". §4.7.2 allows fatal errors for resource exhaustion, but a 200000-node tree is small; stack depth is an implementation artifact, not a resource the program asked for.
>
> Cross-language: OCaml Yojson and Haskell aeson have no cap and overflow on deep input (a known DoS). serde_json caps parse at 128 but its serializer recurses (and can overflow): the same law hole we have. Go caps parse at 10000; its encoder also recurses. P1 is stricter than all of them on the writer side, which is right for a language that claims total signatures.

- **DevOps:**

> DevOps seat, Phase A: json.parse nesting cap. Main proposal A, with alternative B.
>
> Probe (gen1, current lib): 512 nested `[` gives Ok. 513 gives Err "the value nests arrays and objects deeper than 512 levels at line 1, column 513". `{"a": <600 [>}` gives the same message at column 518 with path "". The error points at the exact `[` that goes past the cap. That is a good diagnostic, and the spec should guarantee it.
>
> ## Proposal A: fixed cap of 512 in the spec, JsonError, writers have no cap, laws get a depth condition
>
> Q0: Yes. Today the depth cap is behavior that users can see but the spec does not state. A test that passes on one implementation can fail on another, and an operator cannot tell a bug from a limit.
>
> Q1: A fixed number, exactly 512, the same on every platform. It is not a minimum or a "may", because a fixture must give the same result everywhere. Depth = the number of open arrays/objects around a point. A scalar is depth 0, `[]` is 1, and `[[1]]` is 2. json.decode uses the same parser and has the same cap.
>
> Q2: Going past the cap gives a JsonError, the same as now. Deep input is bad input from outside the program, so the caller must be able to handle it. A panic or a fatal error lets one HTTP request body stop the whole server. The message must state the cap number and the line/column of the first `[` or `{` past it, and path stays "". Tests may match this message (it already appears in examples like the NaN one).
>
> Q3: stringify, pretty and encode keep `-> Str` and have no depth cap. A Result on every stringify call, for a case that almost never happens, makes every caller add `?`. That is bad output for the 99.9% case. A value deeper than the C stack allows (about 200000 levels today) is a fatal runtime error under §4.7.2, like any deep recursion in user code. The same applies to ==, debug() and "{v}".
>
> Laws: Valid output and Round trip apply to every v with depth <= 512. For a deeper v, stringify still gives valid JSON text, and parse of that text gives the depth Err. The spec must say this directly in the law, not leave it for a reader to infer.
>
> ```
> import std.json
> import std.io
>
> fn nest(n: Int) -> Str {
>     let mut s = ""
>     for i in 0..n { s = "{s}[" }
>     for i in 0..n { s = "{s}]" }
>     s
> }
>
> fn main() {
>     match json.parse(nest(513)) {
>         Ok(_) => io.println("ok")
>         Err(e) => io.println(e.message)
>     }
> }
> ```
> Output: `the value nests arrays and objects deeper than 512 levels at line 1, column 513`
> - nest(512) gives Ok.
> - 100000 `[` gives the same Err at column 513. Parsing stops there, so nothing is allocated for the rest of the input.
> - A 600-deep value built in code: stringify gives a 1200-char Str, and parse of that Str gives the Err above at column 513.
> - A 200000-deep value built in code: stringify is a fatal stack overflow. There is no Err, no panic hook, and the process ends.
>
> Tradeoffs (DevOps): the diagnostic is deterministic and testable, and it names the limit and the place. The cost is that the law gets a condition. The fatal error on the writer side is the bad diagnostic in this proposal. I suggest a separate runtime ticket, not part of this spec question: a stack overflow should print "fatal: stack overflow in <fn>" and not end as a raw SIGSEGV core dump. That fixes it for all deep recursion, not only for JSON.
>
> ## Proposal B: A plus a depth option
>
> `json.parse_with(input, max_depth: 2000)` (the name is not important). It is for operators who have real deep documents, such as some GeoJSON or AST dumps, and today can only fork the library. The Err message would then say "deeper than 2000 levels" and could add "help: raise max_depth". I do not support B now (YAGNI). Adding it later breaks nothing, and no user has asked for it. If the panel wants it, the default must stay 512, and a fixed value is better than "no limit".
>
> Cross-language: serde_json gives "recursion limit exceeded at line 1 column 129". It is the same form (limit + location), and its escape is a feature flag. Go gives "exceeded max depth" with no location, which is worse. Python gives RecursionError, which depends on the interpreter's recursion limit and is the worst of these. .NET states the number and the path. 512 sits between serde's 128 and Go's 10000. That is fine. What matters more is that the number is fixed and stated in the spec.
>
> My vote: A.

- **AI/ML:**

> AI/ML seat, Phase A: json.parse nesting cap. I recommend Proposal A.
>
> Probe (gen1, scratchpad jdepth/ai1.bl): 512 nested `[` gives Ok. 513 gives Err "the value nests arrays and objects deeper than 512 levels at line 1, column 513". A 600-deep value built in code: stringify gives 1204 bytes, and parse of that text gives Err. So the current code already breaks the 03:9073 law.
>
> PROPOSAL A (recommended): a fixed cap of 512 in the spec, no parameter. Parse returns JsonError. Writers have no cap and keep returning Str. The laws apply only up to depth 512.
> - Q0: yes. The spec must say it. An LLM that reads "Ok for every v" writes code that relies on it, and the law is false today.
> - Q1: a fixed 512, stated in the spec as a number. It counts arrays plus objects, and a scalar is depth 0. No parameter and no parse_with variant.
> - Q2: `Err(JsonError)` with `path: ""` and the usual line/column message. 513 `[` gives Err at column 513. 100000 `[` gives the same Err at column 513 and does not crash. json.decode gives the same Err.
> - Q3: stringify and pretty have no cap and still return Str. A 600-deep value built in code: stringify gives Ok text, and parse of it gives Err(too deep). A 200000-deep value built in code: stringify ends in a fatal stack overflow (§4.7.2), as any deep recursion in user code does. The same applies to ==, debug() and "{v}".
> - Laws: "Valid output" and "Round trip" hold for every v whose depth is 512 or less. Above 512, parse gives Err, but stringify is still defined.
>
> ```
> import std.json.{JsonValue}
> import std.json
>
> fn nest(n: Int) -> JsonValue {
>     let mut v = JsonValue.Null
>     let mut i = 0
>     while i < n {
>         v = JsonValue.Array([v])
>         i = i + 1
>     }
>     v
> }
>
> fn main() {
>     let text = json.stringify(nest(600))
>     match json.parse(text) {
>         Ok(_) => io.println("ok")
>         Err(e) => io.println(e.message)
>     }
> }
> // prints: the value nests arrays and objects deeper than 512 levels at line 1, column 513
> ```
>
> Tradeoffs from my seat:
> - No new decision points. A model writes `json.parse(s)?` exactly as it does now, and the too-deep case goes into the Err path that callers already handle. A parameter or options record makes every generated call site pick a value, and the model would invent numbers (64? 1000?) from other languages.
> - Returning Result from stringify is the worst choice for token cost and accuracy. It adds `?` or a match to the most common JSON write, and it makes Display (decided = stringify) impossible, because Display cannot fail. Keep Str.
> - One fixed number in the spec is easy to predict and to test. If each implementation picks its own limit, an LLM cannot learn it from the spec.
> - The fatal crash at 200000 deep built in code is an edge case. Code that builds such a value in a program has other problems, and the same crash already happens in == and Drop.
>
> PROPOSAL B (fallback): the same as A, but stringify and pretty also refuse to go past 512, with a panic, not a Result. That keeps the law total ("every v that stringify returns for parses"). The cost: a panic in Display, and a new panic case for a model to know about. I prefer A, with the law limited to depth 512.
>
> Rejected: a `max_depth` parameter or `json.parse_with`. It adds an API surface and a choice to each call. If a real use case shows up later, it can be added without a break.
>
> Cross-language: Rust serde_json uses 128 with an opt-out, Go 10000, .NET 64, Ruby 100, and Python has no fixed cap (RecursionError). Models learned all of these numbers, so a stated Blink number in the spec plus llms.md is the only thing that stops them from mixing the numbers up. 512 is within the usual range and fits the C stack with room to spare.
>
> Learnability note: my first probe draft used `Str.repeat`, `sb.append`, a bare `println` and an unqualified `JsonValue`. All four failed. This is unrelated to the ballot, but it is useful data for llms.md.

- **Minimalism:**

> Min Phase A proposal for the json.parse nesting cap: put the 512 cap that already ships into the spec, add no knob, and leave the writers alone.
>
> Seat view: what is the smallest change that keeps the laws true? The cap already ships and the code paths already exist. The open item is the spec text, not new machinery. I probed gen1 to check the current behavior (scratchpad jdepth/min_probe.bl).
>
> ## M1 (my pick): fixed cap in the spec, no parameter, writers unchanged
>
> - **Q0, should the spec say anything:** Yes. The "Valid output" law is false today for any value deeper than 512, and a law that is false is a bug. The cap is behavior a user can see, so the spec must give its value.
> - **Q1, fixed number or parameter:** A fixed 512. No `max_depth` parameter or options type. Nobody has asked for one, and adding it later is a non-breaking change. A parameter now means a new options surface plus questions about what 0 or -1 means. 512 is far above real JSON and safe on the stack.
> - **Q2, what happens past the cap:** `Err(JsonError)`, as now, with `path: ""` and a message that gives the line and column. Deep input from the network is bad input, and `Result` is how parse already reports bad input. A panic would make every service take care of hostile input twice.
> - **Q3, do the writers get the same cap:** No. `stringify` and `pretty` stay `-> Str` with no cap. Turning them into a `Result` would make every caller handle an `Err` that does not occur in real code, all for a value that the program built itself. A very deep value built in code (200000 levels) makes `stringify`, `==`, `debug()` and Drop recurse until the stack runs out. That is a *fatal runtime error* (§4.7.2), the same as any unbounded recursion in user code. It is not a JSON rule, so the spec adds nothing for it.
> - **Laws:** Limit both laws to values `v` that nest at most 512 deep. Values past that depth fall under the cap rule above.
>
> ```blink
> import std.json.{JsonValue}
> import std.json
>
> fn nest(n: Int) -> JsonValue {
>     let mut v = JsonValue.Null
>     for _ in 0..n {
>         v = JsonValue.Array([v])
>     }
>     v
> }
>
> fn main() {
>     for n in [512, 513, 600] {
>         let s = json.stringify(nest(n))
>         match json.parse(s) {
>             Ok(_) => io.println("{n}: Ok")
>             Err(e) => io.println("{n}: Err {e.message}")
>         }
>     }
> }
> ```
>
> gen1 output today:
>
> ```
> 512: Ok
> 513: Err the value nests arrays and objects deeper than 512 levels at line 1, column 513
> 600: Err the value nests arrays and objects deeper than 512 levels at line 1, column 513
> ```
>
> An input of 100000 `[` gives the same `Err` at column 513 and does not overflow the stack. `json.stringify(nest(200000))` is a fatal runtime error: the process ends, no unwind, no panic hook.
>
> **Tradeoffs:**
> - One number and one sentence on each law. No new API.
> - The cost: the round trip has an edge. A value built in code that is deeper than 512 stringifies, and parsing that string gives `Err`.
> - I accept that cost. The other choices are worse: a `Result` on every writer, or a parse with no cap that crashes on a 100 KB hostile body.
>
> ## M0 (rejected): the implementation picks the limit
>
> The spec would say "an implementation may set a limit", as RFC 8259 does. This is less text, but it makes the "Valid output" law impossible to test and lets programs behave differently on different implementations. A single fixed number costs one more word than "a limit", so fix it.
>
> ## M2 (oppose): writers also capped, returning a Result
>
> This makes the laws symmetric, but it breaks every `stringify` call site and Display. Display must be infallible, and that is already decided: Display is exactly the `stringify` output. Rejected.
>
> **Cross-language:**
> - Go has a fixed cap (10000) and no knob. That is closest to M1, and Go users get by.
> - serde_json, .NET and Ruby added knobs because users asked for them. Add a knob in Blink only when someone asks.
> - Python ties the limit to the recursion limit, which is the same as M0, and users find that surprising.
>
> Vote preference: M1 > M0 >> M2.

#### Phase B — Round 1

The moderator put the option space to the panel, as sent below. The labels F, K, R, T and P come from it.

> Phase B, round 1: the deduped option space for the json.parse nesting cap.
>
> All six Phase A proposals are in this folder, verbatim: A_sys.md, A_web.md, A_plt.md, A_devops.md, A_aiml.md, A_min.md. Read them before you reply.
>
> ## Q1: the parse cap
>
> - **F (fixed cap, no parameter)**: picked by all six seats as their main proposal. `json.parse` and `json.decode` accept depth <= 512, where `[]` is depth 1 and a scalar is depth 0. Past the cap: `Err(JsonError)`, `path: ""`, message names the cap plus line/column of the first `[` or `{` past it. Both laws hold for every `v` of depth <= 512; for a deeper `v`, stringify gives text and parse of it gives the depth Err.
>   - `json.parse(<513 [ ... ]>)` -> `Err` "the value nests arrays and objects deeper than 512 levels at line 1, column 513"
>   - `json.parse(<100000 [>)` -> the same Err at column 513, no crash
> - **K (F plus a depth parameter)**: listed as a fallback by Web (W2), PLT (P2) and DevOps (B); no seat picks it now. `json.parse_with(input, max_depth: Int)`; `json.parse` keeps 512. PLT's P2 adds `v.depth()` so the law reads `json.parse_with(json.stringify(v), max_depth: v.depth())` is Ok for every `v`.
>   - `json.parse_with(s, max_depth: 2000)` -> Ok for a 600-deep `s`
>
> ## Q2: the writers and other walks on a value built in code deeper than the stack can recurse
>
> The probe facts the seats agree on: a 600-deep value built in code stringifies (about 1200 bytes) and parse of it gives the depth Err. Today a 200000-deep value built in code ends the process in `stringify`.
>
> - **R (recursive; fatal past the stack)**: Web (W1), Min (M1), AI/ML (A), DevOps (A); Systems S2 as fallback. `stringify` and `pretty` keep `-> Str`, no cap. A value too deep for the stack is a fatal runtime error (§4.7.2): the process ends, no panic hook. Same for `==`, `debug()`, `"{v}"`, Drop. No JSON rule for it.
>   - `json.stringify(nest(200000))` -> fatal stack overflow, process ends
> - **T (total; no stack overflow at any depth)**: Systems (S1), PLT (P1). `stringify` and `pretty` keep `-> Str`, no cap, and return for a value of any depth, limited only by memory.
>   - `json.stringify(nest(200000))` -> a 400002-byte Str, no crash
>   - `nest(200000) == nest(200000)` -> `true`, no crash
>   - **Variation (flagged):** which operations T covers. Systems: `stringify`, `pretty`, `==`; derived Debug on a very deep value may still be a fatal error. PLT: `stringify`, `pretty`, `Display`, `Debug`, `==` and Drop.
> - **P (writers panic past 512)**: AI/ML fallback (B); no seat picks it now. `stringify`/`pretty` panic on a value deeper than 512, so every string stringify returns parses back. Display can then panic.
>   - `json.stringify(nest(600))` -> panic
>
> Rejected by every seat that addressed it: `stringify -> Result[Str, JsonError]`, and "the implementation picks the limit".
>
> ## Facts raised in Phase A (relayed, not votes)
>
> - Systems: a fixed cap is a stack contract; musl's default thread stack is 128 KB, and a spawned task must hold 512 parse levels plus the caller's frames.
> - Systems: the parse cap protects every recursive consumer of a parsed tree (derived Debug, derived from_json of recursive user types, user walks), so it stays even with an iterative parser.
> - DevOps: a raw stack overflow ends as SIGSEGV with a core dump and no message today; DevOps proposes a separate runtime ticket for a "fatal: stack overflow" message for all deep recursion.
>
> ## Your reply
>
> Respond to the options and the flagged variation from your seat: where you stand now and why, and any point another seat must answer. If you are ready to vote, end with "stable, ready to vote". Send to team-lead. Do not message other panelists.

All six were stable after round 1. Systems added that the default task stack depends on the libc: "That is 8 MB on glibc and 128 KB on musl." So under R, the crash depth "depends on the libc, on main thread vs worker, and on how deep the caller already is." PLT replied to the R seats that R "brings back the same defect on the writer side": an implementation-defined limit, which every seat rejected for parse. DevOps ("I move from R to T") and AI/ML ("I now pick T, not R") moved to T. Web kept R but said "I will not block T if T is scoped tight". Minimalism kept R: "T singles out one type", and "R does not forbid iterative writers." On the scope of T, Systems accepted `Debug` because "The panel decided Debug's output (the derived variant form), not that its code must be the derived code." DevOps asked for `Debug` in T. PLT and AI/ML left it out in this round. AI/ML withdrew P. The replies follow, word for word.

- **Systems:**

> Systems, Phase B round 1: I still pick F for parse and T for the writers. Under R, the depth that crashes depends on the target and on the thread, so the spec cannot test it. On the T variation I would also cover Debug. Drop is moot today.
>
> Q1: F. All six seats agree. K stays a later, non-breaking addition. No change.
>
> Q2: T over R, for a systems reason that the R seats (Web, Min, AI/ML, DevOps) must answer.
> - I checked the code. bootstrap/runtime_thread.h:97 creates the worker threads with `pthread_create(..., NULL, ...)`, which takes the libc default stack size. That is 8 MB on glibc and 128 KB on musl. Grep found no `setstacksize` anywhere in the runtime.
> - So under R, the depth at which `json.stringify` ends the process is not "about 200000". It depends on the libc, on main thread vs worker, and on how deep the caller already is. On a musl worker it can be a few thousand levels, which is close to the parse cap.
> - R's "fatal like any deep recursion" has the same problem. The same program passes on a glibc dev box and dumps core in a musl container. No test in the corpus can fix that point, because there is none. A crash that the spec cannot predict is not specified behavior.
> - What T costs: one heap-held Vec of (node, index) pairs in the writer, plus the same in `==`. At depth < 64 the cost is nothing you can measure. The Vec reuses one allocation and the inner loop does the same work. No signature changes and no new API. We pay for it once, in std code, not at each call site.
> - R's argument is "do not single out JSON". I agree that general deep recursion is a separate runtime question (DevOps's ticket for a "fatal: stack overflow" message). But JsonValue is the one std type that holds data from outside at a depth the user does not control, and `"{v}"` sits on every log line. A total writer here is the most useful place to pay for it.
>
> On the T variation (which operations):
> - stringify, pretty and Display: yes. Display is stringify, so it comes free.
> - `==`: yes. It is structural and recursive, and tests compare parsed trees.
> - Debug: I now accept PLT's broader set. The panel decided Debug's output (the derived variant form), not that its code must be the derived code. A hand-written, iterative Debug in std that prints the same bytes satisfies "Debug = derived form", because spec examples show behavior, not implementation. If the panel reads "derived" as "must be the derive's code", I would drop Debug from T rather than reopen that decision.
> - Drop: moot today. lib/std/json.bl has no Drop impl, and the runtime uses a GC, so nothing walks the tree to free it. If the spec lists Drop as total, that costs nothing now and binds a later non-GC runtime, which is correct. I am neutral on naming it.
>
> P: oppose. It turns Display into a possible panic for a value the program built itself.
>
> A point for PLT: P1 states the stringify of 200000 deep as 400004 bytes, and S1 states 400002. That is `nest` from Null vs from `[]`. Both are right for their own example. The writer must not copy either number without the matching `nest`.
>
> Fallback order: F+T > F+R > F+P. Stable, ready to vote.

- **Web/Scripting:**

> Web seat, Phase B round 1: I back F for Q1, prefer R for Q2, and can accept the narrow form of T. I am stable and ready to vote.
>
> Q1: F, as all six seats pick. I drop W2/K for now. No seat has shown a real user who needs more than 512 levels, and a second entry point splits docs and LLM output. It can come later with no break.
>
> Q2: I prefer R, but I will not block T if T is scoped tight.
> - For R: the user's own code sets the rule. A user who writes `fn count(v: JsonValue) -> Int` as a recursive match will overflow on a 200000-deep tree under either R or T. If stringify and `==` survive that tree but the user's own walk on it crashes, the user sees two different rules for the same value. Under R there is one rule: very deep recursion is fatal (§4.7.2), and it is the same for JSON and everything else. I find that easier to explain on Stack Overflow than "the std walks are safe, yours are not".
> - For T: no crash is always the better user experience, and it costs the user nothing in the API, since the signatures stay `-> Str`. If Systems will build it, I accept it.
> - On the flagged variation: if T wins, take the Systems scope (`stringify`, `pretty`, `==`). Display comes along at no cost because it equals stringify. I oppose the PLT scope for Debug and Drop. Debug was already decided as the *derived* form (fact 6). To make it total, JsonValue would need a hand-written Debug, so a "derived" Debug would behave differently on this one type. PLT must answer this: does P1 reopen the derived-Debug decision, or does it require derive itself to be stack-safe for every recursive type? The second is a language-wide change and outside this ticket. I also want PLT to show that Drop recursion happens at all on a GC'd runtime before the spec makes a promise about it.
>
> P (writers panic past 512): no. That makes `"{v}"` panic in a log line, which is the worst surprise a scripting user can get.
>
> DevOps's runtime ticket for a "fatal: stack overflow" message in place of a raw SIGSEGV: +1. Under R, that message is the whole user experience for this edge case, so it matters more under R than under T.
>
> Ballot preference: F + R > F + T(Systems scope) >> F + T(PLT scope) > anything with P or a Result on stringify.
>
> stable, ready to vote

- **PLT:**

> PLT seat, Phase B round 1: I support F for Q1, and I support T for Q2, but I narrow T to match Systems.
>
> Q1: F, and K stays a later addition. All six seats use the same depth definition (scalar 0, `[]` 1) and the same Err shape, so this is settled. K's cleaner law does not justify a second entry point now.
>
> Q2: I still support T over R. I accept the Systems scope for the flagged variation.
> - T covers `stringify`, `pretty`, Display (it is exactly `stringify`, so it is covered automatically), and `==`. These are the walks JSON code calls on every value, and the spec promises each one a plain total result (`Str`, `Bool`).
> - I drop Debug and Drop from my P1. Derived Debug is the general rule for every recursive derived type, not a JSON rule. Making it total only for JsonValue would make JsonValue a special case, which conflicts with "std types get behavior from ordinary std code". Drop is the runtime's concern (memory is collected), not a JSON rule. Both go to a separate ticket on deep recursion in derived impls. That ticket fits with the DevOps runtime ticket for a "fatal: stack overflow" message.
>
> A point the R seats (Web, Min, AI/ML, DevOps) must answer:
> Under R, the depth where `stringify` crashes depends on the target, the task stack size and the frame size. That is an implementation-defined limit. Min (M0), Web and DevOps each rejected an implementation-defined limit for parse because it makes a law untestable and gives "works on my machine" behavior. R brings back the same defect on the writer side. Also, all four R proposals say that "a deeper v stringifies fine, and parse gives the depth Err". Under R that is false above some unstated depth, so the third law the R seats want cannot be written as an unconditional sentence. R must give one of two answers. (a) State the crash depth as a number, which makes it a second spec cap that the writers must enforce, with no way to report it. (b) Admit that the law has a hole whose size the spec does not give. T has neither problem: "for every v, stringify returns" is a law you can test.
>
> On "the same as any user recursion": no, it is not. User recursion is code the user wrote and can rewrite. `stringify` is a std function with a total signature, and the user cannot make it stack-safe. The only workaround is "do not build deep values", but nothing in the type system or the spec tells them where "deep" starts.
>
> On cost (Systems already showed this): one heap-held index stack, and no cost for shallow values. This is the normal way to write tree walks in a language with fixed C stacks.
>
> A point Systems must answer before the number 512 is locked: please confirm that 512 levels of parse frames plus the caller's frames fit in the smallest default task stack (musl 128 KB). If they do not, the panel must lower the number, not weaken "Err, never a crash".
>
> If T loses, I rank R above P. P adds a panic to Display, which is worse than a fatal error at a depth nobody reaches by accident.
>
> stable, ready to vote

- **DevOps:**

> DevOps seat, Phase B round 1: I keep F for parse, I move from R to T for the writers, and T must include Debug.
>
> Q1: F. No change. K: still no. Adding it later breaks nothing, and two entry points means docs, LSP completion and LLMs pick the wrong one.
>
> Q2: I move from R to T. The reason is the same one I gave for Q0. My case for a fixed parse cap was that a fixture must give the same result on every target. R breaks that rule on the writer side. The depth at which stringify dies depends on the target and on the task's stack size. Systems' musl fact shows this: a spawned task has a much smaller stack than main. So the same `json.stringify(v)` can work in a unit test on main and core-dump in a worker task in production, with no message. An operator cannot debug that from a log. T removes this whole class of failure, so there is nothing left to diagnose. Two of the six seats already called R a lie in a `-> Str` signature. From my seat, R is worse than a lie: it is a silent, target-dependent SIGSEGV.
>
> The flagged variation: T must include Debug, so I take PLT's scope (stringify, pretty, Display, Debug, ==). Systems leaves Debug out, and that is the worst choice for an operator. `debug(v)` is the call people make in an error handler or a log line, at the moment they are trying to understand a bad value. If `"{v}"` returns but `debug(v)` kills the process, the diagnostic tool is the thing that crashes, and nothing tells the user why the two differ. The Debug output is already decided (the derived form). T only says that the call must return at any depth. JsonValue's Debug can be written by hand in std to give exactly the derived bytes. That is implementation, not spec.
>
> P (writers panic past 512): I am strongly against it. A Display that panics inside a log interpolation turns a logging call into an outage.
>
> R as a fallback: I accept it only together with the runtime ticket I raised, so that a stack overflow prints "fatal: stack overflow" plus the function name, and not a bare core dump. That ticket is worth filing whichever option wins, because user recursion has the same problem.
>
> Points other seats must answer:
> - Systems: why leave Debug out of T? Is there a cost reason I do not see, or is it only scope? Also, you asked that the 512 parse frames be measured on musl's 128 KB task stack before the number is locked. Who owns that, and is it a blocker for F? If 512 does not fit in a spawned task, then hostile input on a worker task core-dumps, which is the bug this ticket exists to fix.
> - PLT: you list Drop. Is there a recursive Drop walk on JsonValue under this GC runtime that a user can observe? If there is none, take Drop off the list so that the claim stays testable.
>
> Ranking: F + T (with Debug) > F + R (only with the fatal-message ticket) >> P. Stable, ready to vote.

- **AI/ML:**

> AI/ML seat, Phase B round 1: I keep F, I move from R to T, I withdraw P, and I oppose K.
>
> Q1 parse cap: F. All six seats agree on it. I oppose K for now. Two entry points means a model must choose between parse and parse_with at every call site, and it will bring in numbers it learned from other libraries. K can be added later without a break.
>
> Q2 writers: I now pick T, not R. I withdraw my fallback P (writers panic past 512).
> - Why I changed: under R, the depth at which stringify crashes depends on the target and the task stack size (Systems: musl gives a 128 KB thread stack). The spec cannot state that number, so a model cannot learn it, and a test that passes on glibc can crash on musl. T has one rule with no number in it: "the writers return for any value you can build". That rule is easier to learn and to test than R's "fatal at an unspecified depth".
> - T adds no API, no new decision points and no tokens at a call site. Its cost is only work in the implementation. From my seat, that is the best trade on the table.
> - My Phase A reason for R ("an edge case, and the same crash already happens in == and Drop") is weaker than I thought. T removes that crash for == too.
>
> The flagged variation (which operations T covers): make the rule uniform for every walk that std provides on JsonValue: stringify, pretty, Display (which is stringify, so it costs nothing more), and ==. If stringify is safe and == is not, a model must learn one more exception, and that is a decision point.
> - Derived Debug: I agree with Systems that it is out of scope here. It is the general question for every recursive type that gets a derived Debug, and it belongs in its own ticket. It is not a JsonValue rule. Until then, a very deep debug() is a fatal error under §4.7.2.
> - Drop: a question for Systems or PLT. Under the GC runtime, does JsonValue have a recursive Drop at all? If it does not, take Drop off the list so the spec does not promise something that cannot happen.
>
> Questions other seats must answer:
> 1. Web, Min, DevOps (who pick R): T has no user-facing cost. What does R give a user that T does not, other than less implementation work? If nothing, I ask you to move to T.
> 2. Systems: is the iterative writer and == cost truly about zero for shallow values? Today's json.bl walks the value with recursive calls, so please confirm this in a measurement, not only in an estimate.
>
> Laws (no change from Phase A, and it matches every seat): both laws hold for depth <= 512. I support PLT's third law: for depth > 512, parse of the stringify output is the depth Err. That way, every v has a stated result.
>
> stable, ready to vote

- **Minimalism:**

> Min, Phase B round 1: I vote F for the parse cap and R for the writers. I am against T as a spec promise, against K for now, and against P.
>
> **F (fixed cap of 512 on parse):** Yes. All six seats agree. The depth definition should be the one most seats used: a scalar is 0, `[]` is 1, `[[1]]` is 2. Systems wants the frame cost measured on musl before the number is locked in. That is a task for the implementer before landing, not a vote item. If 512 does not fit, the panel changes the number later.
>
> **K (F plus a depth parameter):** No, for now. No seat picked it and nobody has shown a use for it. Adding it later breaks nothing.
>
> **P (writers panic past 512):** No. It makes Display panic, and Display = stringify is already decided.
>
> **R vs T, the real split:**
>
> 1. **T singles out one type.** The principle PLT gives is "a `-> Str` that can kill the process is a lie in the type." But that applies to every recursive function and every recursive user type in Blink: a user's own `Tree` enum with derived `==` or Debug, or any recursive `fn walk`. §4.7.2 already says how the language handles running out of stack. T makes JsonValue the one std type that is exempt. A reader then learns two rules, and the general one still bites the moment they write their own walk over the tree. PLT must answer: why JsonValue and not every recursive enum? If the answer is "all of them", that is a language-wide question for its own ticket, not a clause in json.
> 2. **T does not deliver its own promise.** Systems' S1 leaves out derived Debug, so `debug(nest(200000))` still overflows. That means "no crash for any value you can build" is not true even under T. PLT's version covers Debug and Drop, but then the duty grows into the derive machinery. The two T versions do not match, and both leave a gap. A rule with holes is worse than R's one consistent rule: deep recursion is a fatal error everywhere.
> 3. **R does not forbid iterative writers.** Under R, the implementation can still make stringify and == iterative as a quality choice, and nothing in the spec changes. T turns that choice into a duty on every implementation forever, for a value that only the program's own code can build. Hostile input cannot reach the writers, because F gates parse. Neither seat has shown a real program that builds 200000 levels.
> 4. **R's real weak spot is the message, not the crash.** DevOps' separate runtime ticket (a "fatal: stack overflow" message in place of a bare SIGSEGV) fixes that for all recursion, JSON included. I support filing it outside this ballot.
>
> **Laws:** Limit Valid output and Round trip to depth <= 512, and say directly that a deeper `v` stringifies but parse of it gives the depth Err. I accept PLT's third law ("depth > 512: parse of stringify is Err with the depth message"), because it states known behavior and adds no API. Under R it holds for any value that stringify returns.
>
> Stable, ready to vote: F + R, with the laws limited to depth <= 512 plus the third law.

#### Phase C — Final vote

The ballot, word for word:

> Phase C: silent vote on the json.parse nesting cap.
>
> All six seats said "stable, ready to vote" after Phase B round 1. Before you vote, read the Phase A files (A_*.md) and the Phase B round 1 replies (B1_sys.md, B1_web.md, B1_plt.md, B1_devops.md, B1_aiml.md, B1_min.md) in this folder, verbatim.
>
> Facts checked by the moderator (relayed, not votes):
> - `lib/std/json.bl` has no Drop impl for JsonValue, and the runtime frees memory with a GC. Dropping a value walks nothing.
> - `bootstrap/runtime_thread.h` starts tasks with `pthread_create` and no stack size, so a task gets the libc default stack (glibc 8 MB, musl 128 KB). No one has measured whether 512 parse levels fit in 128 KB.
>
> For each question: 1. Vote (option label). 2. Reasoning, 2-4 sentences from your seat. 3. Concern: one sentence on what could go wrong with the option that wins, from your seat. Send to team-lead. Do not message other panelists.
>
> Shared with every option (all six seats agree): depth of a scalar is 0, `[]` is 1, `[[1]]` is 2. Past the cap, `json.parse` and `json.decode` give `Err(JsonError)` with `path: ""` and a message that names the cap and the line/column of the first `[` or `{` past it. Both laws hold for every `v` of depth <= 512; for a deeper `v`, parse of the stringify text gives the depth Err. The writers keep `-> Str`.
>
> ## Q1: the parse cap
>
> - **F**: a fixed cap of 512, no parameter.
>   - `json.parse(<513 [ ... ]>)` -> `Err` "the value nests arrays and objects deeper than 512 levels at line 1, column 513"
> - **K**: F, plus `json.parse_with(input, max_depth: Int)`.
>   - `json.parse_with(s, max_depth: 2000)` -> Ok for a 600-deep `s`
>
> ## Q2: a value built in code deeper than the stack can recurse
>
> - **R (recursive; fatal past the stack)**: the writers and `==` may recurse. A value too deep for the stack is a fatal runtime error (§4.7.2); the depth is not stated.
>   - `json.stringify(nest(200000))` -> the process ends (fatal stack overflow), at a depth that depends on the target and thread
> - **T (total)**: `stringify`, `pretty`, Display (= stringify) and `==` return for a value of any depth, limited only by memory.
>   - `json.stringify(nest(200000))` -> a Str of about 400000 bytes, no crash
>   - `nest(200000) == nest(200000)` -> `true`, no crash
>
> (P, "writers panic past 512", has no supporter after round 1 and is off the ballot.)
>
> ## Q3: only if T wins Q2 (vote anyway): is `debug()` in T?
>
> - **T-D (Debug in T)**: `v.debug()` also returns for any depth, with exactly the bytes of the derived form already decided.
>   - `nest(200000).debug()` -> a Str, no crash
> - **T-N (Debug not in T)**: `debug()` follows the general rule for derived Debug on recursive types; a value too deep for the stack is a fatal runtime error.
>   - `nest(200000).debug()` -> the process ends (fatal stack overflow)
>
> Writer notes (wording, not on the ballot): the spec does not promise anything about Drop (it is not observable today); a byte count in an example must match the `nest` shown with it (Systems).

| Question | Result |
|----------|--------|
| Q1 | F, 6-0 |
| Q2 | T, 5-1 (Minimalism dissent) |
| Q3 | T-D, 5-1 (Minimalism dissent) |

Web moved from R to T on Q2. Web and PLT moved to T-D on Q3, after Systems' point that the panel fixed the bytes of `Debug`, not its code. Every seat raised the same concern on Q1: no one has measured 512 parse levels on the smallest default task stack. The votes follow, word for word.

- **Systems:**

> Systems, Phase C vote: Q1 F, Q2 T, Q3 T-D.
>
> Q1: F
> Reasoning: A fixed number is a known stack bound that we can measure and prove on every target. A parameter gives callers a way to set it above what the stack can hold. K can come later with no break once a real user needs it.
> Concern: No one has measured whether 512 parse levels plus the caller's frames fit in a musl worker's 128 KB default stack. If they do not, hostile input on a worker task still dumps core. That measurement must block the land. The fix is to lower the number or give tasks a larger stack, not to weaken "Err, never a crash".
>
> Q2: T
> Reasoning: Under R, the depth that crashes depends on the libc (glibc 8 MB vs musl 128 KB), on main vs worker thread, and on the caller's depth. That is an implementation-defined limit on the writer side, the same defect all six seats rejected for parse. T costs one heap-held index stack in std code, adds no API and no signature change, and the cost for shallow values cannot be measured. Min's "R allows iterative writers too" is true, but it gives users no rule they can rely on, and a spec exists to give one.
> Concern: An iterative writer is more code than the recursive one. A bug in it (wrong comma or indent on the way back up) breaks the round-trip law for normal shallow values, the common case. So the writer needs property tests of the laws at depths 0-600 next to the deep no-crash tests.
>
> Q3: T-D
> Reasoning: The same target-dependent crash I used against R applies to `debug()`. It is the call people make in an error handler on a bad value, so it is the worst place for a silent SIGSEGV. A hand-written Debug in std that prints exactly the derived bytes is ordinary std code. It keeps the decided output and costs the same small index stack. The general derived-Debug question for user recursive types still belongs in its own ticket, and T-D does not block it.
> Concern: A hand-written Debug can drift from the derived form when derive output changes later. So a test must compare `debug()` on shallow JsonValues with what the derive gives for an equal user enum, or the "exactly the derived bytes" promise breaks silently.
>
> Also: +1 to filing DevOps's "fatal: stack overflow" runtime ticket whatever wins. User recursion still needs it.

- **Web/Scripting:**

> Web seat, Phase C vote: Q1 F, Q2 T, Q3 T-D.
>
> Q1: F
> Reasoning: One fixed number and the existing JsonError means the user's code does not change, and docs explain it in one sentence. K adds a second entry point that docs, completion and LLMs will mix up, and nobody has shown a user who needs it. It can come later with no break.
> Concern: No one has measured whether 512 parse levels fit in a musl 128 KB task stack. If they do not, a hostile body on a worker task still core-dumps, so someone must measure that before the code lands.
>
> Q2: T (I move from R)
> Reasoning: PLT's point holds. I rejected an implementation-defined limit for parse because it gives "works on my machine" behavior, and R brings that same defect back on the writer side, at a depth that is different on glibc main and a musl worker. AI/ML asked what R gives the user that T does not. My answer is nothing: T changes no signature and adds no call-site cost. Only the std code gets more work. "It just works at any depth" is the rule a JS or Python dev expects from a `-> Str` function.
> Concern: A user's own recursive walk over the same deep value still crashes. Without DevOps's "fatal: stack overflow" message ticket, that crash stays a silent SIGSEGV that the user will blame on JSON.
>
> Q3: T-D (Debug in T)
> Reasoning: My round 1 objection was that T-D might reopen the derived-Debug decision. Systems answered it: the decision fixed Debug's bytes, not its code, so an iterative Debug in std that prints the same bytes is within it. From my seat the worst outcome is `"{v}"` working while `debug(v)` crashes. That is a confusing gotcha, and it hits in the error handler, the one place a user is trying to look at a bad value.
> Concern: Under T-D, JsonValue is the one recursive type whose debug() is safe at any depth, while a user's own derived `Tree` is not. The spec or docs must say that once, or users will expect it everywhere.

- **PLT:**

> PLT seat, Phase C vote on the json.parse nesting cap: Q1 F, Q2 T, Q3 T-D.
>
> Q1: F
> Reasoning: one fixed number makes both laws testable on every target. Depth is a structural predicate (scalar 0, `[]` 1), so the laws stay precise. K gives a cleaner unconditional law, but it costs a second entry point, and we can add it later without a break.
> Concern: the number 512 is a promise that parse returns Err and never crashes, and nobody has measured it against a 128 KB musl task stack. If it does not fit, the panel must lower the number, not weaken the promise.
>
> Q2: T
> Reasoning: under R, `stringify` has a total `-> Str` type, but it ends the process at a depth that depends on the libc, the thread and the caller. That is an implementation-defined limit, and the panel rejected exactly that for parse. It also makes the "deeper v stringifies" clause of the third law false above a depth the spec does not state. T makes "for every v, stringify, pretty, Display and == return" a law we can test, and costs one heap-held stack in std. Web's point is fair: a user's own recursive walk still overflows. But that is the user's code, which they can rewrite. The std walks are code they cannot change.
> Concern: future std walks on JsonValue (a new method or a new derive) can bring back recursion without anyone noticing. The suite needs a deep-value test for each covered operation, not just stringify.
>
> Q3: T-D (I changed from my round 1 T-N)
> Reasoning: Systems settled my objection. The decision fixed Debug's bytes, not the code that makes them. A hand-written, iterative Debug in std that gives the derived bytes changes nothing anyone can observe except that it does not crash. So it does not reopen the decision, and it does not make JsonValue a special case in meaning. With T-D the law is uniform: every walk std gives you on JsonValue returns at any depth. That rule composes better than an exception list, and DevOps is right that `debug()` in an error handler is the worst place to crash.
> Concern: if derive changes the derived Debug format later, the hand-written JsonValue Debug can drift from it without anyone noticing. A test must compare its output with the derived form on a shallow value, so the two stay identical.
>
> Separate from the ballot: I support the DevOps runtime ticket for a "fatal: stack overflow" message, and a separate ticket on stack-safety of derived impls on recursive types in general.

- **DevOps:**

> DevOps seat, Phase C ballot: F, T, T-D.
>
> Q1: F
> Reasoning: one fixed number gives the same result on every target, and the existing message already names the cap and the exact line/column. That is the diagnostic I want an operator to see. K adds a second entry point that LSP completion, docs and LLMs will split between, and it can still come later with no break.
> Concern: no one has measured 512 parse levels on a musl 128 KB task stack. If they do not fit, hostile input on a worker task is still a core dump with no message, which is the bug this ticket exists to close. The measurement must land before the spec text does.
>
> Q2: T
> Reasoning: under R, the depth that crashes depends on the libc, on main thread versus worker, and on how deep the caller already is. So a test that passes on a glibc dev box can core-dump in a musl container with no message. An operator cannot diagnose a crash point that the spec does not state. T removes the failure, and no call site has to change.
> Concern: Web and Min are right that a user's own recursive walk over the same tree still overflows under T. If the runtime ticket for a "fatal: stack overflow in <fn>" message is not filed and done, the user's walk crashes with a bare SIGSEGV while std survives, and that looks like a std bug. File that ticket whatever the result here.
>
> Q3: T-D
> Reasoning: `debug(v)` is the call people put in an error handler or a log line while they look into a bad value. Under T-N, `"{v}"` returns but `debug(v)` kills the process on the same value, so the diagnostic tool is the thing that crashes. The panel decided Debug's bytes, not its code (spec examples show behavior), so an iterative Debug in std that prints exactly the derived bytes keeps that decision.
> Concern: under T-D, JsonValue's Debug is written by hand and must print exactly the derived bytes. If it drifts from the derive output, a user sees two Debug forms. It needs a test that compares it against the derived output for shallow values.

- **AI/ML:**

> AI/ML seat, Phase C vote: Q1 F, Q2 T, Q3 T-D.
>
> Q1: F
> Reasoning: one fixed number in the spec is something a model can learn and a test can check on every target. A depth parameter (K) puts a choice at every parse call site, and models would fill it with the limits they learned from other libraries (128, 10000, 64). K can be added later without a break if a real need comes up.
> Concern: nobody has yet shown that 512 levels fit in a 128 KB musl task stack. If they do not fit, a hostile body parsed on a worker task still crashes, so someone must measure it before the number is locked.
>
> Q2: T
> Reasoning: under R, the depth at which the process dies depends on the libc and on whether the code runs on the main thread or a worker. The spec cannot state that number, so a model cannot learn it, and a test that passes on glibc can dump core on musl. T is one rule with no number: the writers and == return for any value you can build. It costs the user nothing: no new API, no new decision points, no extra tokens at a call site.
> Concern: users may read T as a language rule and expect their own recursive walk over a deep JsonValue to be safe too. The spec and llms.md must say that T is a promise for these std functions only, and that deep user recursion is still a fatal error (§4.7.2).
>
> Q3: T-D
> Reasoning: when a model works with a JsonValue, one rule with no exception ("every std call on a JsonValue returns at any depth") is easier to learn than "every one except debug()". debug() is also the call that people and models put in error handlers to look at a bad value, so it is the worst one to crash. As Systems said, a hand-written Debug in std that prints exactly the derived bytes keeps the already-decided output and does not reopen that decision.
> Concern: a hand-written Debug can drift from the derived form as the derive changes, so a std test must compare its bytes with the derived output for a set of values.

- **Minimalism *(dissent on Q2 and Q3)*:**

> Min, Phase C votes: Q1 F, Q2 R, Q3 T-N.
>
> **Q1: F**
> 1. Vote: F.
> 2. Reasoning: One fixed number with the existing error type adds no API, and the tree that hostile input can build is capped at the one gate that input passes through. K is a second entry point that nobody has shown a need for. Adding it later breaks nothing, so YAGNI.
> 3. Concern: No one has measured whether 512 levels of parse frames fit in a 128 KB musl task stack. If they do not, hostile input on a worker task still crashes the process. That measurement must happen before the number goes into the spec.
>
> **Q2: R**
> 1. Vote: R.
> 2. Reasoning:
>    - Most of the case for T is about trees that do not occur in real code. Every parsed tree is 512 levels deep or less, so under R the writers are already safe for all input from outside, on any target where parse itself fits. R fails only for a value the program's own code builds thousands of levels deep, and I have seen no real program that does that.
>    - T is the only option that binds every future implementation to a promise for that case. It also makes JsonValue the exception to the general rule in §4.7.2, which still applies to the user's own `fn walk` and to derived Debug.
>    - PLT's point against me is fair: I rejected letting each implementation pick the parse limit, and under R the crash depth is not stated either. The difference is what each one guards. The parse limit guards hostile input. The writer limit only guards code the user wrote, and §4.7.2 already covers that for all recursion.
>    - R does not forbid an iterative writer. An implementation can still build one.
> 3. Concern: If T wins, the spec gains a "never overflows" promise that holds for some std walks on one type but not for Debug or the user's own walks. Each later recursive std type will then reopen the question "is this one total too?"
>
> **Q3: T-N**
> 1. Vote: T-N.
> 2. Reasoning: Debug was decided as the derived form, and derived Debug follows one rule for every recursive type. A hand-written iterative Debug just for JsonValue is a special case. A stack-safe derive for all types is a language-wide question that belongs in its own ticket, together with DevOps' "fatal: stack overflow" message ticket, which I support.
> 3. Concern: Under T-N, `"{v}"` returns but `debug(v)` crashes on the same deep value. An operator will see that difference with no explanation unless the spec states the general rule for derived Debug next to it.

### Final Spec

- **Depth:** a scalar has depth 0, `[]` and `{}` have depth 1, and `[[1]]` and `{"a": [1]}` have depth 2. Each `[` or `{` that opens inside another one adds 1.
- **Q1 (F, 6-0):** `json.parse`, and so `json.decode[T]`, accepts depth 512 or less. Past the cap it gives `Err(JsonError)` with `path: ""`, and the `message` names the cap and the line and column of the first `[` or `{` past it, for example `the value nests arrays and objects deeper than 512 levels at line 1, column 513`. It never crashes, at any input length: 100000 `[` gives the same `Err`. There is no depth parameter.
- **Laws:** *Valid output* and *Round trip* hold for every `v` of depth 512 or less. A third law, *Deep value*: for `v` deeper than 512, `json.stringify(v)` and `json.pretty(v)` return, and `json.parse` of that text gives the depth `Err`. So every `v` has a stated result.
- **Q2 (T, 5-1, Minimalism dissent):** `json.stringify`, `json.pretty`, `Display` and `==` on `JsonValue` return for a value of any depth, limited only by memory. They never overflow the stack. `json.stringify(nest(200000))` returns a `Str`, and `nest(200000) == nest(200000)` is `true`.
- **Q3 (T-D, 5-1, Minimalism dissent):** `v.debug()` on a `JsonValue` also returns at any depth, with exactly the bytes of the derived form already decided. The decided `Debug` text does not change.
- **Scope (writer note, from the panel concerns):** the any-depth promise covers only these std operations on `JsonValue`. A user's own recursive function over a deep value, and a derived impl on a user's own recursive type, still follow §4.7.2: running out of stack is a fatal runtime error.
- **Not decided:** anything about Drop. The spec says nothing about it.
- **Out of scope:** a "fatal: stack overflow" message for all deep recursion, and stack safety of derived impls on recursive types in general. Several seats asked for separate tickets for both.
