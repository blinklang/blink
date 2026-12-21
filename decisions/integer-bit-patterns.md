[< All Decisions](../DECISIONS.md)

# Integer Bit Patterns — Design Rationale

This deliberation decided how a program moves the bits of a `U64` to an `Int` and back, and which types the fixed-width `Bytes` methods read and write. The spec is in §3.2 (*Bytes*), §3.2.3 (*Bit patterns*) and §3c.3 (*Numeric Conversions*).

The question came from `std.digest`. Its SHA-512 code used `U64.to_int()` and `Int.to_u64()`, which §3c.3 does not have, because the spec gave no other way to load a `U64` word from `Bytes`.

It changes the value types in two older decisions. [ffi-struct-construction.md](ffi-struct-construction.md) added `set_*_le/be`, and [bytes-value-semantics.md](bytes-value-semantics.md) gave them the signature `fn(mut self, Int, Int)`. The offset stays an `Int`; the value now has the type in the method name. Their other rules (`mut self`, the bounds check against `len`, no growth) do not change.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds. Each quote below is the panelist's own text; `[…]` marks a cut.

#### Phase A — Independent proposals

- **Systems:** `U64` exists for 64-bit patterns (`Hash.hash`, `Float.to_bits`, SHA-512), and the spec gives no total way to load, store or reinterpret one. […] Both are total and never panic. The width never changes, so no bit is lost. […] Today `set_u16_be(0, 70000)` returns `Ok` and writes `1170`: silent data loss. Typed parameters remove the case, and the writer needs no range branch.
- **Web/Scripting:** One rule to learn: you get an `Int` when every value fits in one, and a `U64` when it does not. […] Blink has no mixed-type arithmetic, so typed narrow reads hurt the 90% case, which is parsing a header […] With `U16`, every length and offset needs `.to_int()`. […] `set_*` already returns a `Result`, so it uses it. `write_*` returns nothing, so it panics, as integer overflow does.
- **PLT:** `U64` and `Int` have the same number of values, but the spec gives no total map between them, and `Bytes` cannot carry a `U64`. […] With an `Int` parameter, each writer is a partial function that must panic, return `Err` or drop bits. […] With a `U16` parameter the bad value has no representation, so the spec needs no rule. The caller handles failure at the conversion, where it occurs.
- **DevOps:** The gap produces a help line that changes the sign of the data. A user who follows it gets a program that compiles and gives wrong values above 2^63 - 1. […] `u16` in the name means `U16` in the signature; `i64` means `Int`. […] Neither same-width help is machine-applicable: only the author knows which one is right.
- **AI/ML:** The rule is one sentence: the value is an `Int` when `Int` holds every value of the width, and `u64` is the one width where it does not. […] I considered typed values at every width (`read_u32_be -> U32`), as in Rust and Go. It is the more uniform rule, and it makes SHA-256 cleaner. I do not propose it, because the common call passes a length […] If the panel prefers uniformity, I can accept it.
- **Minimalism:** Fix the one wrong type in the `Bytes` table, add the U64 readers and writers it then lacks, and stop. No bit cast. No U16/U32 variants. […] The one measured user is `std.digest`, and M1 removes its need. A cast with no remaining user is YAGNI. […] A cast would be a second, silent route beside `to_int_checked`.

All six agreed on these points before the debate: the gap is real; hash code uses `U32` and `U64` words; the unchecked casts that §3c.3 does not have are errors; and no method drops bits.

#### Phase B — Debate highlights

One round. The labels are those of the ballot, plus three options that were withdrawn: **1B** (no bit conversion), **4A** (write the low bits of a value that does not fit) and **4C** (`set_*` gives `Err`, `write_*` panics).

- **Systems:** [on Q1] That is about 26 ns per conversion, with a heap allocation each time, for an operation that is no instruction.
- **Minimalism:** [on Q1] **Q1: 1A. I withdraw 1B.** […] My case against a cast was a second silent route beside `to_int_checked`; `Int.from_bits(u)` is not silent, and it reuses a concept the reader already pays for.
- **AI/ML:** [on Q2] **Q2: I move from 2A to 2B.** My case for 2A was tokens on length writes. The count shows two such calls (`write_i32_be(body.len() + 4)`), and the literal calls do not change.
- **Web/Scripting:** [on Q2, **(dissent)**] True, but 2B moves the failure into every caller. […] Most users will write `.to_u16_checked().unwrap()` instead. That is 4B's panic, with more typing and a worse message.
- **Minimalism:** [on Q2, **(dissent)**] 2B charges the common caller. All three `libs/pg` writes pass an `Int` or a literal, and lengths and offsets are `Int` everywhere else in the language. […] What 2B does better: a literal `70000` fails at compile time. Under 2A with 4B it fails at run time. I accept that loss.
- **PLT:** [on Q2] The write is a partial function from `Int`, and the only question is where the failure shows.
- **DevOps:** [on Q2] The conversion marks the place where a length can fail to fit, and `blink check` finds it before the program runs. 2A finds it at run time (4B, 4C) or never (4A).
- **Systems:** [on Q4] **Q4: 4B. I change my position from 4A.**
- **Web/Scripting:** [on Q4] I move from 4C to 4B.
- **Minimalism:** [on Q4] **Q4: 4B. I withdraw 4A.** […] plt's law answers it: after `set_u16_be(i, v)` gives `Ok`, `read_u16_be(i)` must give `v`, and 4A breaks that.
- **AI/ML:** [amendment to 2B, which became Q5] On the current build, `Int + U16` and a `U16` argument for an `Int` give a `TypeError` with no help. 2B makes this error common, so both directions need help

#### Phase C — Final vote

- **Q1:** Bit-pattern conversion. **1A**: `to_bits()` and static `from_bits(u)` on `Int`, `I32`, `I16` and `I8` (6-0)
  - **Systems:** 1A — The conversion is a C cast and compiles to at most one register move. The route through `Bytes` cost about 26 ns and a heap allocation per call in my probe. The pair has the same meaning as on `Float` and `F32`, and the width never changes, so no cost and no bit loss is hidden.
  - **Web/Scripting:** 1A — `Float` already has `to_bits` and `from_bits`, so a developer learns no new idea. The name says "bits", so nobody gets a negative length by accident, as happens with `to_int()` today. Without it, the only route is a temporary buffer, which few people would find.
  - **PLT:** 1A — The two functions are total and are inverses, so the pair is a bijection between types of equal size. No information is lost, and the type changes exactly where `>>`, `<` and `/` change meaning. The names obey the `to_` rule, and `Float` already gives them this meaning.
  - **DevOps:** 1A — `u.to_int()` is an error in every option, so its help must name a repair for both meanings. With 1A it names `to_int_checked()` for the value and `Int.from_bits(u)` for the bits. The pair already exists on `Float` and `F32`, so hover and completion show a name the user can already know.
  - **AI/ML:** 1A — `Float.to_bits` / `from_bits` already teach the concept, so a model learns no new word and can apply one rule to every signed type. The name says "bits" in the source, where `to_int()` hides it. It also lets the `to_int` error name both meanings, so the repair takes one step.
  - **Minimalism:** 1A — It extends a pair that `Float` and `F32` already have, with the same meaning, so it adds names but no concept. sys measured the detour through `Bytes` at about 26 ns and one heap allocation per conversion, for an operation that is no instruction. A varint or an integer hash is a plausible user of that path. Leaving out the narrow types would add an exception that costs more to learn than the rule.
- **Q2:** Value types of the fixed-width `Bytes` methods. **2A**: only the `u64` methods use a sized type. **2B: each method uses the type in its name** (4-2 for 2B, Web/Scripting and Minimalism dissent)
  - **Systems:** 2B — The range check moves to the place where an `Int` becomes a narrow type, and a value that is already a `U16` or `U32` pays nothing. 2A with 4B puts that check in every writer call, even when the caller has proved the range. Typed reads also give 32-bit hash code its `U32` words directly, and GCC turned the `U32` rotate into one `ror` where the masked `Int` form took several instructions. The extra `.to_int()` on a length read is at most a zero-extension or sign-extension. **Concern:** The `map_err` line for a length is long, so many users will write `.to_u16_checked().unwrap()` on untrusted input and get a panic.
  - **Web/Scripting:** *(dissent)* 2A — Lengths, offsets and counts are `Int` everywhere else in Blink, and header code is the common use of these methods. Under 2B, one length write needs `to_u16_checked`, `map_err`, a closure and two `?`. Most people will write `.unwrap()`, which panics on the same inputs as 4B. Changing `header` to take a `U16` moves that conversion to the caller and does not remove it. The 2A rule is short: you get an `Int` unless an `Int` cannot hold the value. **Concern:** I expect 2B to win. Its risk is that users copy `.to_u16_checked().unwrap()` everywhere, so the visible check becomes noise that nobody reads.
  - **PLT:** 2B — With a parameter of the named type, each `set_*` is total on its value argument, and the round-trip law holds for every row with no side condition. Under 2A the signature says `Int` but the contract accepts a subset, so the type states less than the method requires. 2B moves that check to the conversion, where the type records that it was done. **Concern:** The `map_err` form on a write is long, so many users will write `.unwrap()` and get the panic of 4B with a less specific message.
  - **DevOps:** 2B — A value of the wrong width becomes an error at `blink check`, at the exact argument, with codes that exist today. Under 2A the same mistake compiles and shows only when a run reaches the bad value. The signature in hover then states the full contract, with no separate range rule. Web is right that many users will write `.to_u16_checked().unwrap()`, which panics on the same inputs as 4B, but there the panic is visible in the source. **Concern:** In a `Result[_, Str]` function the `map_err` form is long, and users can write `.unwrap()` on a length from untrusted input to avoid it.
  - **AI/ML:** 2B — One rule covers the whole table: the name gives the type. A model can write the signature from the name alone, and it needs no range rule. A bad literal or an unchecked `Int` fails at `blink check`, before a test must reach the bad value. The price is real: `.to_int()` on a length read, and a long `map_err` line on a length write in a `Result[_, Str]` function. I accept it, because the counted code has two such writes. **Concern:** Models will write `.to_u16_checked().unwrap()` to avoid the `map_err` line, so a length from untrusted input can still stop the program.
  - **Minimalism:** *(dissent)* 2A — `Int` is the language's working integer: lengths, offsets and arithmetic all use it, and 2A adds a second type only where `Int` cannot hold the value. The 2B write from an `Int` needs `to_u16_checked`, `map_err` and two `?`, and most people will write `.unwrap()`, which is 4B's panic with more text. 2B has a real point in its favor from my own seat: it is one rule, and it needs no answer to Q4. I weigh the cost at each call site above that, but it is close, and I can live with 2B. **Concern:** I expect 2B to win, and the `map_err` form will then create pressure for new surface, such as a `ConversionError` to `Str` conversion in `?` or shorter narrowing methods.
- **Q3:** `read_i16` and `write_i16` if 2A wins. **Yes** (5-1, Minimalism dissent; moot, because 2B includes them)
  - **Systems:** Yes — `set_i16` exists and has no matching reader. The workaround is a `u16` read, a checked narrowing, a bit cast and a widening, for what is one sign-extending load. The two methods add no run-time cost to a program that does not call them.
  - **Web/Scripting:** Yes — `set_i16` exists with no matching reader. Today a call to `read_i16_be` gets the suggestion `read_u16_be`, which turns `-1` into `65535`. The workaround through `I16.from_bits` is too long for such a basic read.
  - **PLT:** Yes — `set_i16` exists, and without `read_i16` its round-trip law cannot be stated. min's route through `read_u16_be`, `to_u16_checked` and `I16.from_bits` gives the right value, but it needs an `unwrap` that can never fail. That `unwrap` shows a missing primitive.
  - **DevOps:** Yes — `set_i16` exists with no reader. Web's probe shows the result: `read_i16_be` gets `did you mean .read_u16_be?`, and a user who accepts it reads `-1` as `65535`. A complete family removes that wrong suggestion.
  - **AI/ML:** Yes — `set_i16` exists, so a model will guess `read_i16`. Web's probe shows that the failed guess gets the help "did you mean `.read_u16_be`?", which reads `-1` as `65535`. Two regular names cost fewer tokens to learn than one hole.
  - **Minimalism:** *(dissent)* No — The count shows no caller, and nobody named one in round 1. The best argument for them is web's probe, where `read_i16_be` gets the help `read_u16_be`, which changes the sign. That is a defect in the help, and the devops writer note fixes it for every such name. `set_i16` without a reader is a hole in the table, but four more names need a user first.
- **Q4:** An `Int` outside the named width if 2A wins. **4B**: panic (6-0; moot, because 2B has no such value)
  - **Systems:** 4B — The check is one well-predicted branch beside a bounds or capacity check that the writer already does. Integer `+` already pays for the same kind of check. `Err` keeps one meaning, and a program that wants the low bits writes the mask.
  - **Web/Scripting:** 4B — One mistake gets one outcome in both families, and `Err` keeps one meaning. Users already know that `+` panics when a value does not fit. Python's `struct.pack` and Node's `Buffer` also raise here. `n & 0xFFFF` stays available for low bits.
  - **PLT:** 4B — If the parameter stays `Int`, the writer is a partial function, and Blink already treats an integer result outside its range as a panic. `Err` keeps one meaning, out of bounds. The law `read(set(v)) == v` holds each time `set` gives `Ok`.
  - **DevOps:** 4B — The panic names the value and the width at the line that is wrong. `Err` from `set_*` keeps one meaning, which matters because it is a `Str` and a caller cannot match on its cause. It is also the rule that checked `+` already has.
  - **AI/ML:** 4B — A panic names the value and the line; a wrong frame shows up later, in another program. The rule is the one that checked `+` already teaches, and it is the same for `set_*` and `write_*`. `Err` keeps one meaning, and `n & 0xFFFF` states low bits on purpose.
  - **Minimalism:** 4B — It reuses the rule that checked `+` already set: a value that does not fit panics, and a program that wants the low bits writes the mask. `Err` from `set_*` keeps one meaning. No new error type or method is needed.
- **Q5:** Help on the type mismatch. **Yes**: name the conversion, in both directions (6-0)
  - **Systems:** Yes — The help has no run-time cost, and 2B makes this mismatch common. It also shows which direction is free (`.to_int()` widens) and which one has a check (`.to_u16_checked()`). That keeps the cost visible at the point where the user chooses.
  - **Web/Scripting:** Yes — 2B makes this type error one of the first that a newcomer to `Bytes` meets. An error with no help sends them to a search engine, and a named conversion is a one-step repair. I want this most if 2B wins.
  - **PLT:** Yes — The help follows from the §3c.3 table: `.to_X()` where a `From` impl exists, and `.to_X_checked()` where only `TryFrom` exists. It adds no implicit conversion, so the no-mixed-arithmetic rule is unchanged. The two forms also teach which direction can fail.
  - **DevOps:** Yes — 2B makes this `TypeError` common, and today it has no help line. The conversion is known from the two types, so the help can name the exact method in both directions. Without it, 2B gives a worse first experience than 2A.
  - **AI/ML:** Yes — 2B makes the `Int` against sized-integer mismatch common, and today that error has no help line. With the conversion named, a model repairs the call from the error alone and does not have to look up the table. This removes much of the learning cost of 2B.
  - **Minimalism:** Yes — A help line adds no language surface. 2B makes this mismatch a common error, and the two directions have different answers: `.to_int()` is total and `.to_u16_checked()` can fail. If the panel buys 2B's cost at each call site, the compiler should at least name the conversion.

There was no second round on Q2. Each of the four majority votes states the dissenters' point as its own concern: the long `map_err` form can lead to `.unwrap()` on a length from outside the program. That point is a follow-up question, not a reason to vote again.

### Final Spec

```blink
let u = (-1).to_bits()                  // U64: every bit set
let n = Int.from_bits(u)                // Int: -1

let mut b = Bytes.zeroed(8)
b.set_u64_be(0, u)?                     // the value is a U64
let w = b.read_u64_be(0)?               // U64
let len = b.read_u16_be(0)?.to_int()    // U16, widened to Int
b.write_u16_be(70000)                   // error[IntLiteralOutOfRange]
```

- `to_bits()` and static `from_bits()` exist on `Int` (`U64`), `I32` (`U32`), `I16` (`U16`) and `I8` (`U8`). Both are total. The unsigned types have neither.
- `read_*`, `set_*` and `write_*` exist for `i16`, `u16`, `i32`, `u32`, `i64` and `u64`, each `_le` and `_be`. The value has the type in the name; `i64` is `Int`. `get`, `set` and `push` do not change.
- `Err` from `read_*` and `set_*` means only that the bytes are out of bounds.
- `U64.to_int()`, `Int.to_u64()`, `Int.to_u32()` and `Int.to_u8()` are `UnresolvedMethod`. The help names the checked method first. Between `Int` and `U64` it also names the bits form, and neither fix is machine-applicable.
- The `TypeError` for a sized integer against `Int` names the conversion, in both directions.
- To keep the low bits, mask the value and then use the checked method.
