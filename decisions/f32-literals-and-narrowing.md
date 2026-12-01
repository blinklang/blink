[< All Decisions](../DECISIONS.md)

# The F32 Value of a Float Literal and Float to F32 — Design Rationale

**Gap:** `F32` exists (§3.2.3), but the spec gave no way to make one from a float literal or a `Float`. §2.4.4 gave the value of a float literal only for `Float`. A literal at an `F32` site had no stated value: the nearest binary32 to the decimal, or the binary64 value rounded again. These two differ for some decimals. E1138 covered a literal that rounds to infinity as a `Float`, and said nothing about one that overflows only as an `F32` (`3.5e38`). The *Operator operands* rule of §3.2 gave a literal operand only an integer type, so `x * 2.0` with `x: F32` was a type error. §3c.3 had no row for `TryFrom[Float] for F32`: its failure condition and a `to_f32_checked` method were not stated. The §3.2.3 example wrote `F32.from(3.14)`, an impl that the same text rules out. gen1 at the time gave `TypeError` on `let x: F32 = 0.1`, `NoConversionImpl` on `F32.from(3.14)` and `F32.try_from(0.1)`, and `UnresolvedMethod` on `to_f32` and `to_f32_checked`.

**Questions:** Q0, must any of these change, or does the spec already settle each one? Q2, what is the `F32` value of a float literal, and is a literal that overflows only as `F32` an error? Q3, in `x * 2.0` with `x: F32`, does the literal take `F32`? Q5, when does `TryFrom[Float] for F32` fail, and is there a `to_f32` or `to_f32_checked` method? Round 1 split Q5 into Q5a (when the checked call fails) and Q5b (is there also a call that never fails). The owner moved two other questions of the ticket, the `F32.from(3.14)` example and the `F32` row of the Built-in Type Trait table, to a separate chore.

**Already decided (not on the ballot):** `F32` is a built-in 32-bit IEEE 754 float, C `float` in `@ffi`; `F32 → Float` is `From`, and `Float → F32` is `TryFrom` (numeric extensions, 5-0). Blink has no literal suffix: `1.5f32` is E1137. A float literal with no expected type is a `Float`, the nearest binary64 to its decimal value; one that rounds to infinity is E1138, and one that rounds to zero or a subnormal is not an error ([numeric literal grammar](numeric-literal-grammar.md)). An integer literal gets its type at the literal, and the *Operator operands* rule gives a literal tree the integer type of the other operand ([literal tree operand](literal-tree-operand.md)). `F32` has the math methods and constants of `Float` at binary32 width ([float math](float-math.md)), and renders with binary32 shortest digits ([float display form](float-display-form.md)). JSON decode of an `F32` rounds to the nearest `F32` and fails only on overflow. In §3c.3, `.to_X()` is sugar for `From` and `.to_X_checked()` for `TryFrom`. Pre-1.0, a breaking change ships at once.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal, debate and vote rounds. Every seat agreed on Q0, Q2 and Q3 in Phase A, so round 1 debated Q5 only. Phase B ran one round, because all six were ready to vote after it.

#### Phase A — Independent proposals

- **Systems:**

> Systems seat, Phase A proposal on F32: Q0 yes (spec must change), plus answers to Q2, Q3 and Q5.
>
> Q0. Yes, it must change. Today gen1 has no way to make an F32 from source. The spec does not say what value a literal gets at an F32 site. It also makes `x * 2.0` a type error. That last one pushes users to Float, which is the C "float times double promotes" performance trap with extra steps. Each of the three gaps needs a rule.
>
> Q2. A literal at an F32 site rounds once, directly from the decimal to the nearest binary32 (ties to even). It does not go through binary64.
> - `let a: F32 = 0.1` compiles. a = 0.100000001490116 (binary32 0x3DCCCCCD), and it renders `0.1`.
> - `let b: F32 = 3.5e38` gives E1138 FloatLiteralOutOfRange, with "F32" in the message. The rule is the same as for Float: a literal that rounds to infinity at its own type is an error.
> - `let c: F32 = 1e-50` compiles and gives 0.0. Underflow is not an error, same as for Float.
>
> Hardware view: this costs nothing at run time. The compiler computes the binary32 value itself, because it needs it anyway for the E1138 check. It then emits that exact value as a C hex float (`0x1.99999ap-4f`). That way we never depend on the host C compiler's strtof. This matches C `0.1f`, Rust `0.1f32`, Java `0.1f` and Zig and Go constants. Every peer language rounds once. Rounding twice would make Blink the only language where `let a: F32 = <lit>` can differ from the C `<lit>f` that a user ports. FFI users will find that mismatch.
>
> Q3. Yes. Extend the integer *Operator operands* rule to float literals. A float literal or a literal tree beside an F32 operand takes F32. With `x: F32`:
> - `x * 2.0` and `2.0 * x` are F32 multiplies. They compile to `x * 0x1p+1f`: one mulss, no cvtss2sd.
> - `x == 0.5` is an F32 compare.
> - `x * (1.0 + 0.5)`: the tree types as F32. Each leaf rounds directly to binary32, then the compiler folds with F32 arithmetic. The result is the same as `x * (1.0f + 0.5f)` in C.
> - `let y = 2.0` then `x * y` is a TypeError. y is Float, a named value is not a literal, and F32 never promotes. The fix is `let y: F32 = 2.0`.
>
> ```blink
> fn scale(xs: List[F32]) -> List[F32] {
>     let mut out: List[F32] = []
>     for x in xs {
>         out.push(x * 2.0 + 0.5)
>     }
>     out
> }
> ```
> Every operation here is binary32: vectorizable, half the memory traffic, no hidden widening. Without Q3 this function cannot be written in Blink. Cross-language: C and C++ silently promote `x * 2.0` to double. That is a well-known perf bug in graphics and DSP code. Rust needs `2.0f32` or inference. Blink gets Rust's result without the suffix, and that fits the "type comes from context" decision.
>
> Q5. There is one call: `Float.to_f32_checked() -> Result[F32, ConversionError]`, backed by `impl TryFrom[Float] for F32`. It fails only when a finite input rounds to ±infinity. Everything else rounds to nearest, ties to even (one cvtsd2ss).
>
> | input | to_f32_checked() |
> |---|---|
> | `0.1` | Ok(0.1 as binary32), renders `0.1` |
> | `3.5e38` | Err(ConversionError), out of range |
> | `Float.NAN` | Ok(F32.NAN) |
> | `Float.INF` | Ok(F32.INF), already infinite, nothing lost |
> | `1e-50` | Ok(0.0) |
>
> There is no `to_f32()`, because there is no From. This failure rule is the one JSON `from_json` already uses for F32, so the language keeps one rule for "Float to F32" in place of two. Runtime cost: one convert plus one isinf/isfinite test, a branch the CPU predicts well in a loop.
>
> I reject "fail on any inexact value." Almost every computed Float is inexact in binary32, so `0.1` would fail and the method would be useless for its main job (ML weights, GPU buffers, audio samples). A user who wants exactness can write `r.to_float() == f`, an explicit round trip that costs the same. The "precision loss" in the F32 decision explains why the conversion is not From. It does not set the failure condition.
>
> Note for the writer: a literal and a runtime conversion can differ by one ulp. For a decimal whose binary64 value sits on a binary32 midpoint, `let a: F32 = d` and `(d).to_f32_checked().unwrap()` differ. C, Rust and Java have the same split (`3.14f` vs `(float)3.14`). The spec should state it, not hide it.
>
> Option for the vote (I lean no, YAGNI): an infallible rounding call, similar to Rust `as f32`, for bulk conversion. I would add it only if the AI/ML seat shows `.unwrap()` in hot loops is a real burden. The branch is cheap, and a separate name adds surface.
>
> Trade-offs from my seat:
> - The compiler must do correct decimal-to-binary32 rounding itself, not just strtod plus a cast. That is a one-time cost, and correctness needs it.
> - Q3 adds one more case to operand typing, but it removes a class of hidden widening.

- **Web/Scripting:**

> Web seat, Phase A: F32 literals act like Float literals, operands follow the integer rule, and the checked conversion fails on overflow only.
>
> Q0: Yes, the spec must change. Today a user cannot make an F32 from a literal or from a Float at all (gen1 rejects `let x: F32 = 0.1`, `F32.from`, `try_from`, `to_f32*`). A type you cannot build is a guaranteed Stack Overflow question on day one. Each gap below gets one rule, and the rules reuse what users already know from Int and from C/Rust/Java.
>
> PROPOSAL W1 ("F32 literals behave like Float literals, at 32 bits")
>
> Q2: the value of a literal. A float literal at an F32 site gets the binary32 value nearest its decimal value, rounded once (ties to even). It is never rounded to binary64 first. If it rounds to infinity as F32, that is E1138 FloatLiteralOutOfRange, with a message that names F32 and its max. If it rounds to zero or a subnormal, that is not an error, the same as for Float.
>
> ```blink
> let a: F32 = 0.1      // ok: nearest binary32, prints "0.1"
> let b: F32 = 3.5e38   // error[E1138]: 3.5e38 does not fit in F32 (max about 3.4028235e38)
> let c: F32 = 1e-50    // ok: 0.0, no diagnostic, same as Float 1e-999
> ```
>
> Why rounding once: this is what `3.14f` gives in C and Java, `3.14f32` in Rust, and `float32(3.14)` in Go. A user who ports a constant gets the same bits. Double rounding is a bug nobody can debug without a bit dump. It also matches "the type comes from context": the literal IS an F32, so it is not a Float that we narrow later.
>
> Q3: operator operands. The integer *Operator operands* rule extends to float literals and float literal trees. A float literal, or a tree of them, takes the float type of the other operand, on either side, for `+ - * / %` and the comparisons. Each literal in the tree takes F32 on its own, so the tree is evaluated at F32.
>
> ```blink
> fn scale(x: F32) -> F32 {
>     let p = x * 2.0              // F32
>     let q = 2.0 * x              // F32
>     let z = x == 0.5             // Bool, 0.5 is an F32 literal
>     let r = x * (1.0 + 0.5)      // F32, each literal is F32
>     let y = 2.0                  // Float: nothing gives it a type, so the default applies
>     // x * y                     // error[TypeError]: F32 * Float; help: `let y: F32 = 2.0`
>     p + q + r
> }
> ```
>
> `x * y` stays an error. That is the same as `let n = 2` then `u8val * n` with Int, so we teach one rule for both. The help names the annotation, the fix a JS/Python dev wants. An integer literal against F32 (`x * 2`) is out of scope and stays as it is today.
>
> Q5: run-time Float to F32.
> - `F32.from(f)` / `f.to_f32()`: do not exist (no From). Keep the decided split.
> - `F32.try_from(f)` / `f.to_f32_checked()` -> `Result[F32, ConversionError]`. It fails only when a finite Float rounds to infinity as F32. Inexact values succeed, rounded to nearest. NaN and infinity pass through.
>
> | input | to_f32_checked() |
> |---|---|
> | `0.1` | `Ok(0.1)` (nearest binary32) |
> | `3.5e38` | `Err(ConversionError)` (overflow) |
> | `Float.NAN` | `Ok(F32.NAN)` |
> | `Float.INF` | `Ok(F32.INF)` |
> | `1e-50` | `Ok(0.0)` |
>
> Why not "fail on any inexact value": then `0.1.to_f32_checked()` fails, while `let a: F32 = 0.1` compiles. Nearly every decimal is inexact in binary32, so the method would be `Err` for almost all real data. Users would see that as broken and stop using it. The literal rule and the run-time rule must agree: whatever compiles as a literal must succeed at run time. Overflow is the one case where the user loses the magnitude and not only digits, so that is the one failure. This also matches F32 `from_json`, which already rejects only finite-to-infinity.
>
> NaN and INF stay `Ok` because they are valid F32 values. Float -> Int rejects them only because Int has no NaN.
>
> Tradeoffs (my seat):
> - (+) Three rules, each a copy of a rule users already know (Float literal rule, Int operand rule, JSON F32 rule). Learnable in 5 minutes.
> - (+) ML/graphics code (`weights * 0.5`) reads like Python/NumPy and needs no casts.
> - (-) "precision loss" in the TryFrom decision now means overflow only. The writer must reword that line, or users will expect `0.1` to fail.
> - (-) A hot loop that converts a list of Floats pays a Result per element. I would accept that for now (YAGNI). If friction shows up, add a non-failing `to_f32_nearest()` later (JS `Math.fround`, Rust `as f32`, where overflow gives INF). It is not in this proposal.
>
> Cross-language: JS `Math.fround` never fails. NumPy `astype(float32)` never fails, it warns on overflow. Python `struct.pack("f", 1e40)` raises OverflowError but accepts 0.1. So "fail on overflow only" matches the strictest common practice, and nobody fails on 0.1.

- **PLT:**

> PLT seat, Phase A: F32 literals, literal operands, and Float to F32.
>
> Q0: Yes, all three questions need a change. Today gen1 has no way to make an F32 from source code, and spec line 1572 (`F32.from(3.14)`) uses an impl that the spec itself says does not exist. Each gap below comes down to one missing typing rule.
>
> PROPOSAL P (my pick): a float literal works the same way as an integer literal, and TryFrom is the partial inverse of From.
>
> Q2, the value of a literal. A float literal stands for the exact decimal number its digits spell, as an integer literal does (02 "a value, not a bit pattern"). The type the literal gets decides the rounding. It rounds once, to nearest with ties to even, at that type. No hidden Float value comes in between, so double rounding cannot happen. "F32 value = nearest binary32 to the decimal" follows from the rule; it is not a special case.
> - `let a: F32 = 0.1` compiles. a = 0x3DCCCCCD (renders `0.1`).
> - `let b: F32 = 3.5e38` is E1138 FloatLiteralOutOfRange at the literal, with the message "does not fit in F32". E1138 is per type, as E0318 is.
> - `let c: F32 = 1e-50` compiles, c = 0.0. This matches `1e-999` for Float: underflow is not an error.
> - A literal checked against a type variable that nothing has solved gives Float, as the integer rule gives Int.
> - An integer literal never becomes a float. `let f: F32 = 2` stays E0300, the mirror of `let n: Int = 1e5`.
>
> Q3, operands. Extend the 03 *Operator operands* bullet to float literals and float literal trees, with the same positions (`+ - * / %` and the comparisons) and the same order: find the type of the other operand first, then check the tree against it. With `x: F32`:
> - `x * 2.0` and `2.0 * x` are F32.
> - `x == 0.5` compares at F32. Also `x == 0.1` is true when x holds the F32 0.1. In C that test fails because the 0.1 is a double. This is the soundness payoff.
> - `x * (1.0 + 0.5)`: each literal in the tree takes F32, the addition runs at F32, and the result is F32 1.5 times x. This matches the integer rule, where each literal in the tree takes the type.
> - `let y = 2.0` then `x * y` is E0300. y is a name with the fixed type Float, and only literal syntax takes a type from context. Help: `let y: F32 = 2.0`, or convert y. No implicit Float/F32 coercion exists, so typing stays local and principal.
>
> Q5, at run time. Two operations, each with a clear name:
> 1. `TryFrom[Float] for F32`, with sugar `f.to_f32_checked() -> Result[F32, ConversionError]`. It succeeds only when the value is exact. Law: `F32.try_from(f) == Ok(y)` if and only if `y.to_float() == f`. NaN maps to NaN. This makes TryFrom the partial inverse of the `From[F32] for Float` embedding, and it matches the precedent of Float to Int, which fails on a fractional part, an inexact value.
>    - 0.1: Err (inexact)
>    - 3.5e38: Err (out of range)
>    - Float.NAN: Ok(F32.NAN)
>    - Float.INF: Ok(F32.INF)
>    - 1e-50: Err (inexact, it would become 0)
> 2. A total rounding operation, `F32.nearest(f: Float) -> F32`. It is the IEEE convertFormat operation: round to nearest with ties to even, overflow gives ±INF, and NaN gives NaN. The name must not be `to_f32()`, because under the 3c.3 `to_` rule that name means From, and no From impl exists.
>    - 0.1: 0x3DCCCCCD
>    - 3.5e38: F32.INF
>    - NAN: NAN
>    - INF: INF
>    - 1e-50: 0.0
>    No `to_f32()` exists. F32 joins the 3c.3 scalar list, and the Narrowing table gets the TryFrom row.
>
> Blink example:
> ```blink
> fn scale(xs: List[F32], k: F32) -> List[F32] {
>     xs.map(fn(x) { x * k + 0.5 })
> }
> fn main() {
>     let w: F32 = 0.1
>     io.println("{w == 0.1}")                           // true
>     let big: Float = 3.5e38
>     io.println("{big.to_f32_checked().is_err()}")      // true
>     io.println("{F32.nearest(big)}")                   // inf
>     let out = scale([1.0, 2.0], 2.0)                   // elements: F32 2.5, 4.5
> }
> ```
> Spec line 1572 becomes `let x: F32 = 3.14` and `x * 2.0`.
>
> Tradeoffs:
> - Plus: one rule covers integer and float literals. Literal typing is decided at the literal, so it composes through trees and generics. Both conversions have laws you can test (the round-trip law, and nearest = IEEE convertFormat).
> - Minus: `F32.nearest(0.1)` and the literal `0.1` at F32 can differ for decimals whose binary64 value lands on a binary32 midpoint. That is correct, not a defect: `nearest` takes a Float whose value is already binary64. The spec needs one sentence that says so. The JSON decoder already rounds a binary64 value, so it works the same way.
> - Minus: the exact TryFrom fails for most computed values, so users will reach for `nearest`. That is fine, because the name says it rounds.
> - Note: `Int -> Float` is From even though it loses precision (3c.3). That is an inconsistent precedent. I do not want to copy it here.
>
> ALTERNATIVE Q, which I reject: TryFrom fails only on a finite value that overflows, and otherwise rounds, as JSON `from_json` does. It needs one method fewer, but "TryFrom" then means "rounds, unless overflow", with no inverse law. It also breaks the Float to Int precedent, where a fractional part is an error. If the panel wants this, the method must still not be named `to_f32`.
>
> Cross-language: C, Rust, Java and Zig round a literal straight to binary32 (my Q2). Their run-time cast is total and gives inf on overflow (my `nearest`). Rust has no exact checked f64 to f32. Haskell's `realToFrac` goes through Rational, which is exact but slow. My TryFrom gives the exact check without that cost.

- **DevOps:**

> DevOps/Tooling Phase A: F32 literals, literal operands, Float to F32.
>
> Q0: Yes, change. Today gen1 has no source path to an F32 value at all, and the spec example `F32.from(3.14)` names an impl the spec itself forbids. The user hits `NoConversionImpl` with no help that compiles. That is a tooling dead end, so the spec must settle each point.
>
> PROPOSAL D1 (my pick)
>
> Q2, literal value: a float literal at an F32 site gets the binary32 value nearest its decimal value, ties to even. One rounding, not two. The compiler parses the decimal once per target width.
> - `let a: F32 = 0.1` compiles. Value is the nearest binary32; `io.println(a)` prints `0.1`.
> - `let b: F32 = 3.5e38` is E1138 FloatLiteralOutOfRange. Widen E1138 to cover every float type, as E0318 covers every integer type. Message: `float literal 3.5e38 is out of range for F32`. Help: `the largest finite F32 is 3.4028235e38`. The Float form stays a lexer error; the F32 form comes from typecheck, because only the checker knows the type. One code, one catalog row, the type in the message. No `@allow`.
> - `let c: F32 = 1e-50` compiles, value `0.0`, no error. Same rule as Float underflow. I do not want a warning here either: the Float rule set the precedent.
>
> Q3, operands: yes. Extend the *Operator operands* bullet to float literals and float literal trees: a literal or literal tree takes the float type of the other operand, either side. Each literal in the tree rounds once, straight to binary32, and the tree runs in F32.
>
> ```blink
> fn scale(x: F32) -> F32 {
>     let p = x * 2.0              // F32
>     let q = 2.0 * x              // F32
>     let z = x == 0.5             // Bool, compares in F32
>     let r = x * (1.0 + 0.5)      // F32; 1.0 and 0.5 are F32
>     let y = 2.0                  // Float: a binding is not a literal
>     // x * y                     // error: F32 * Float
>     p + q + r
> }
> ```
>
> `x * y` stays a type error, because `y` is a name, not a literal. That matches the integer rule exactly, so one mental model covers both. The diagnostic must carry a help that compiles: `annotate the binding: let y: F32 = 2.0` (it points at the `let`, not the operator). The LSP code action applies that annotation. No help suggests a conversion call here, because the binding fix keeps the one-rounding value.
>
> Q5, run time: `impl TryFrom[Float] for F32` exists, so `x.to_f32_checked()` and `F32.try_from(x)` exist and return `Result[F32, ConversionError]`. It fails only when a finite Float rounds to an infinity. It never fails for precision loss. No `From`, so no `to_f32()`.
>
> | input | `to_f32_checked()` |
> |---|---|
> | `0.1` | `Ok`, nearest binary32 (prints `0.1`) |
> | `3.5e38` | `Err(ConversionError)` |
> | `Float.NAN` | `Ok(F32.NAN)` |
> | `Float.INF` | `Ok(F32.INF)` |
> | `1e-50` | `Ok(0.0)` |
>
> Diagnostics this needs:
> - `a.to_f32()` on a Float: `UnresolvedMethod` plus help `Float to F32 can fail; use a.to_f32_checked()`. The same for `F32.from(a)`: `NoConversionImpl` plus help `use F32.try_from(a)`. A help that says "no impl" and stops is the worst error we can ship.
> - Add F32 to the 3c.3 scalar list, the Narrowing table (failure: "finite value out of F32 range") and the Built-in Type Trait table. Rewrite the 03 ~1572 example as `let x: F32 = 3.14`.
> - LSP hover on a literal at an F32 site shows the stored value in binary32 shortest digits, so a user sees what they got.
>
> Tradeoffs (my seat):
> - Good: every error has a help that compiles. One error code per class of failure. No new method names to document or complete.
> - Cost: a literal at F32 rounds once, but `let f = 3.14` then `f.to_f32_checked()` rounds twice. For rare midpoint decimals those differ by one ulp. Hover shows each value, so the tool exposes it; I accept it. The JSON `from_json` text also uses two roundings; the writer must note the difference, not hide it.
> - Cost: "precision loss" in the 03 F32 paragraph becomes wrong wording; the reason for TryFrom is range, not precision.
>
> PROPOSAL D2 (fallback, I vote against)
>
> TryFrom fails on any inexact value. Then `0.1.to_f32_checked()` is `Err`, and almost every real Float fails. Users write `.unwrap_or(...)` noise or ask for a lossy method, so we add a second name (`to_f32_lossy`). Two methods, more completion entries, and the common call fails. Poor for ML weight loading, the main F32 use case.
>
> Cross-language: C, Rust, Java, Zig and Go each round a literal straight to binary32. Rust's and Java's cast never fails (overflow gives inf). D1 is stricter than them only on overflow, which matches Blink's E1138 and the JSON overflow `Err`. rust-analyzer shows the f32 value on hover; we should do the same.

- **AI/ML:**

> AI/ML seat, Phase A: F32 literals, literal operands, Float to F32.
>
> Q0: Yes, the spec must change. Today gen1 has no way to make an F32 from source at all. The spec example F32.from(3.14) names an impl the spec itself rules out. A model that copies that example gets NoConversionImpl and no hint how to fix it. That is the worst case for an AI-first language: the spec teaches the wrong thing.
>
> PROPOSAL A (my pick)
>
> Q2, the literal value: a float literal at an F32 site gets the binary32 value nearest its decimal value. That is one rounding, never decimal -> binary64 -> binary32. This matches C 3.14f, Rust 3.14f32 and inferred f32 literals, Java 3.14f, Go constants and from_json's "nearest F32". If you write a decimal, you get the nearest value of the type you asked for. A model can reason about that rule without knowing about double rounding.
> - let a: F32 = 0.1 -> compiles. Value 0.100000001490116..., which renders "0.1".
> - let b: F32 = 3.5e38 -> error E1138 FloatLiteralOutOfRange at the literal, with a note "rounds to infinity as F32 (F32.MAX is about 3.4028235e38)". Same code as the Float case, so a model learns one error, not two.
> - let c: F32 = 1e-50 -> compiles, value 0.0. This is the same as the Float rule for 1e-999. No error.
>
> Q3, operands: give float literals the same rule as integer literals. A float literal or a float literal tree takes the float type of the other operand, on either side, for + - * / % == != < <= > >=.
> ```blink
> fn scale(x: F32) -> F32 {
>     let p = x * 2.0              // F32
>     let q = 2.0 * x              // F32
>     let half = x == 0.5          // Bool, compared at F32
>     let r = x * (1.0 + 0.5)      // F32; each literal rounds to F32, the tree folds at F32
>     let y = 2.0                  // y: Float (the default)
>     // x * y                     // error: F32 * Float. help: write `let y: F32 = 2.0`, or widen x with x.to_float()
>     p + q + r
> }
> ```
> - `let y = 2.0` then `x * y` stays an error. A name is not a literal tree; this matches the integer rule. The error must name both fixes so a model can correct itself in one step.
> - `x * 2` (an integer literal) stays an error, the same as with a Float. Help: "write 2.0".
> Why: without this rule, every ML kernel needs a typed let for each constant. Models write `x * 2.0` everywhere, from numpy, PyTorch and Rust. Rust infers that literal as f32, so the rule matches what training data already shows. If the rule is missing, Blink costs more tokens and gives a type error on the most common line in inference code.
>
> Q5, Float -> F32 at run time: two calls.
> 1. f.to_f32_checked() -> Result[F32, ConversionError] (TryFrom). It rounds to nearest, ties to even. It fails ONLY when a finite value rounds to infinity. It never fails because the value is inexact.
>    - 0.1 -> Ok(nearest F32 to the binary64 0.1)
>    - 3.5e38 -> Err(ConversionError)
>    - Float.NAN -> Ok(F32.NAN); Float.INF -> Ok(F32.INF). F32 holds both, so nothing is lost. Float -> Int is different because Int has neither.
>    - 1e-50 -> Ok(0.0)
>    If any inexact value failed, almost every real weight (0.1, 0.3, any learned value) would be Err. The method would be useless, and models would learn to unwrap it everywhere.
> 2. f.round_to_f32() -> F32. Infallible IEEE narrowing: 3.5e38 -> F32.INF, NaN -> NaN, 0.1 -> same as above, 1e-50 -> 0.0. This is what C casts, Rust `as f32`, Java casts and numpy astype(float32) do. Quantizing a list of a million weights must not wrap each value in a Result. I avoid the name to_f32, because 3c.3 reserves to_X for From, and From[Float] for F32 stays out (decided).
> - f.to_f32() -> error UnresolvedMethod, with a help line that names both methods. This is the first thing a model will write, so the error is the doc.
> - Add an F32 row to the Built-in Type Trait table and a Float -> F32 row to the 3c.3 Narrowing table: "finite value out of F32 range".
> - Fix the 03:1572 example to `let x: F32 = 3.14`.
>
> Note: the literal (one rounding) and 3.14.round_to_f32() (two roundings) can differ in the last bit for rare midpoint decimals. C has the same split (3.14f vs (float)3.14), so the spec should say so in one line.
>
> PROPOSAL B (fallback): the same as A, without round_to_f32(). Smaller surface, but bulk ML code pays for a Result on every value, and models will use .unwrap() in hot loops. I rank B below A.
>
> Tradeoffs from my seat: A adds one method name and widens one existing rule. A model learns nothing new, because the float rule mirrors the integer rule. The cost: literal trees fold at F32, so x * (0.1 + 0.2) can differ from the same tree folded at Float and then narrowed. That is the correct result for "the tree takes the type".

- **Minimalism:**

> Minimalism Phase A: one rounding rule for F32 (nearest binary32, ties to even, finite-to-inf is an error), reused at every site; widen the operand rule to all numeric literals; ship one runtime conversion.
>
> Q0. Yes, change. The spec contradicts itself (03 shows `F32.from(3.14)`, but there is no From[Float] for F32), and gen1 has no source-level way to make an F32 at all. The type is decided but you cannot use it. The fix is to generalize rules we already have, not to add new ones.
>
> PROPOSAL M: "one rounding rule, three sites"
> One rule for every Float/decimal to F32 path (literal, JSON, run time): round to the nearest binary32, ties to even. A finite value that rounds to infinity is an error. Underflow to zero or a subnormal is not an error. `from_json` already does exactly this (03 ~9530), so this adds no new concept.
>
> Q2 (literal value):
> ```blink
> fn main() {
>     let a: F32 = 0.1     // OK: nearest binary32 to the decimal 0.1, rounded once
>     let b: F32 = 3.5e38  // error E1138 FloatLiteralOutOfRange: does not fit in F32
>     let c: F32 = 1e-50   // OK: 0.0, same as 1e-999 for Float
>     io.println("{a}")    // 0.1
> }
> ```
> Round once, from the decimal. Do not round to binary64 first. Reasons: (1) it is the same sentence the Float rule uses, with "at its type" in place of "Float". (2) It matches C `3.14f`, Rust `3.14f32`, Java, Go, Zig. Double rounding would be a Blink-only trap. (3) E1138 gets one more type, not a new code.
>
> Q3 (operands): yes. Delete the word "integer" from the 03 ~1827 *Operator operands* rule: a numeric literal or literal tree takes the numeric type of the other operand. That is one rule for both kinds of literal, not two.
> ```blink
> fn scale(x: F32) -> F32 {
>     let p = x * 2.0              // OK: 2.0 is F32
>     let q = 2.0 * x              // OK: either side
>     let r = x * (1.0 + 0.5)      // OK: literal tree, each literal and each op at F32
>     if x == 0.5 { return p }     // OK: 0.5 is F32; result is Bool
>     let y = 2.0                  // y: Float (literal default)
>     x * y                        // error: type mismatch F32 vs Float
>                                  // help: annotate `let y: F32 = 2.0`
> }
> ```
> The rule stays on the literal. It does not flow through a binding, exactly as with `let n = 2` and a `U8` today. A literal tree evaluates at F32 width ("F32 never promotes"), never at Float and then narrowed. An integer literal at an F32 site does what it does at a Float site; this ballot does not change that.
>
> Q5 (run time): ship ONE conversion: `impl TryFrom[Float] for F32`, plus `to_f32_checked()` from the 3c.3 sugar (add F32 to its scalar list). No `to_f32()`, because narrowing is TryFrom by an earlier 5-0 vote. Failure condition: only a finite value out of range.
> ```blink
> fn main() {
>     io.println("{0.1.to_f32_checked()}")        // Ok(0.1)
>     io.println("{3.5e38.to_f32_checked()}")     // Err(ConversionError): out of F32 range
>     io.println("{Float.NAN.to_f32_checked()}")  // Ok(NaN)
>     io.println("{Float.INF.to_f32_checked()}")  // Ok(inf): F32 can hold it
>     io.println("{1e-50.to_f32_checked()}")      // Ok(0.0)
>     let w = F32.try_from(0.25)                  // same thing, Ok(0.25)
> }
> ```
> Why not "fail on any inexact value": then `0.1` fails, and so does nearly every computed Float. The method would be useless for its main users (ML weights, GPU buffers). Everyone would then ask for a second "lossy" method, which gives two APIs. A failure on overflow only is the one result a program must handle, because F32 has no finite value for it. NaN and inf are F32 values, so they pass through. (Float -> Int fails on NaN/inf because Int has no such values; that is the same principle.)
>
> Also fix the 03 ~1572 example to `let x: F32 = 3.14` and `x * 2.0`.
>
> Rejected by this seat:
> - A lossy `to_f32()`, a saturating form, or an `as` cast: YAGNI. Re-open only on demand from real users.
> - A literal suffix: already E1137, and Q3 makes it unneeded.
> - A separate error code for F32 literal overflow: E1138 covers it.
>
> Tradeoffs (Minimalism view):
> + No new concept. Three existing rules (Float literal value, integer operand rule, JSON F32 rounding) each lose a qualifier, and the same rule then covers F32.
> + Same result as other languages for literals.
> - A literal and a run-time conversion of the same decimal can differ: `let a: F32 = d` rounds once, `d.to_f32_checked()` rounds twice. C, Rust and Java all have this edge too. It is the honest cost of "literals have no Float value at an F32 site", and the spec should state it in one note.
> - `.to_f32_checked().unwrap()` is verbose for bulk narrowing. That is acceptable for a first version; data paths mostly take F32 from JSON/FFI, not by narrowing Floats.
>
> Cross-language: Rust `as f32` and Java `(float)` never fail (overflow gives inf). We differ only in this: a finite value that becomes inf is an Err. That matches our own JSON rule and E1138, so the language has one F32 overflow story.

#### Phase B — Round 1

The moderator put the option space to the panel, as sent below. The labels O, X, N and R come from it. The lines that named the scratch folder are cut, marked `[...]`.

> Phase B, round 1: F32 literals, literal operands, Float to F32. Debate Q5 only.
>
> [...]
>
> ## Points every seat took the same side on in Phase A (recorded, not debated now)
> - Q0: the spec must change (6 of 6).
> - Q2: a float literal at an F32 site rounds once, from the decimal to the nearest binary32, ties to even. `let a: F32 = 0.1` compiles. `let b: F32 = 3.5e38` is E1138 FloatLiteralOutOfRange, with F32 named. `let c: F32 = 1e-50` compiles to `0.0` with no error (6 of 6).
> - Q3: the *Operator operands* rule covers float literals and float literal trees. `x * 2.0`, `2.0 * x`, `x == 0.5`, `x * (1.0 + 0.5)` are F32; each literal in the tree is F32 and the tree runs at F32. `let y = 2.0` then `x * y` stays a type error (6 of 6).
> - No `From[Float] for F32`, so no `to_f32()` (6 of 6). `Float.NAN` and `Float.INF` give `Ok` from the checked call (6 of 6).
> - An integer literal at an F32 site keeps today's behavior: `let f: F32 = 2` and `x * 2` stay errors (PLT, AI/ML, Min stated it; no seat said otherwise).
>
> ## Q5a: When does `F32.try_from(f)` / `f.to_f32_checked()` fail?
> - **O** (Web, Sys, DevOps, AI/ML, Min): only when a finite value rounds to infinity. Otherwise it rounds to nearest.
>   `0.1 -> Ok(0.1)`, `3.5e38 -> Err`, `NAN -> Ok(NAN)`, `INF -> Ok(INF)`, `1e-50 -> Ok(0.0)`
> - **X** (PLT): only an exact value succeeds. Law: `F32.try_from(f) == Ok(y)` iff `y.to_float() == f` (NaN maps to NaN).
>   `0.1 -> Err`, `3.5e38 -> Err`, `NAN -> Ok(NAN)`, `INF -> Ok(INF)`, `1e-50 -> Err`
>
> ## Q5b: Is there also a call that never fails (overflow gives INF)?
> - **N** (Sys leans no, DevOps, Min; Web named it as a possible later addition): no such call in this spec.
> - **R** (AI/ML, PLT): yes. `3.5e38 -> F32.INF`, `0.1 -> nearest`, `NAN -> NAN`, `1e-50 -> 0.0`.
>   - AI/ML form: `f.round_to_f32() -> F32`
>   - PLT form: `F32.nearest(f: Float) -> F32`
>   The name and the call form (method on Float or function on F32) go to the writer unless a seat shows a behavior difference.
>
> ## Facts from the codebase (no position implied)
> - sections/03c_protocols.md:583, Narrowing table: `Float -> Int`, `.to_int_checked()`, fails on "NaN, Infinity, fractional part, out of Int range".
> - sections/03_types.md:1592: "Narrowing `Float → F32` via `TryFrom` (precision loss)."
> - sections/03_types.md ~9532: JSON F32 decode rounds to the nearest F32 and gives Err only on overflow.
>
> ## Writer notes so far (wording, not on the ballot)
> - E1138 text for F32 names the type and the largest finite F32 (DevOps, AI/ML).
> - Help on `x * y` (F32 * Float binding): DevOps wants only `let y: F32 = 2.0`; AI/ML wants that plus `x.to_float()`. Both go to the writer.
> - `to_f32()` and `F32.from(f)` errors carry a help that names the checked call (DevOps, AI/ML).
> - Fix the 03 ~1572 example to `let x: F32 = 3.14`; reword "precision loss" to fit the Q5a result; add F32 to the 3c.3 scalar list and tables.
> - State in one line that a literal (one rounding) and a run-time conversion of the same decimal (two roundings) can differ by one ulp; JSON decode has the same split (Sys, DevOps, AI/ML, Min, PLT).
>
> ## Your reply (at most ~300 words, Q5a and Q5b only)
> Respond to the other seats. You may change your position, or propose a Q5 behavior not listed; if you do, give its results for `0.1`, `3.5e38`, `NAN`, `INF`, `1e-50`. A point that is wording only goes to the writer notes. End with "READY TO VOTE" or "NOT READY: <why>".

PLT moved from X to O on Q5a, on the condition that the spec states the law of the checked call and drops "(precision loss)". AI/ML and PLT moved from R to N on Q5b. Systems moved the other way, from N to R. The replies follow, word for word.

- **Systems:**

> Systems seat, B1 reply: I keep O on Q5a, and I move from N to R on Q5b.
>
> Q5a: I keep O. My answer to PLT on X:
> - The Float to Int precedent does not carry over. Dropping a fractional part changes which number you have, so it is a semantic loss. Rounding to the nearest binary32 is the normal result of every F32 operation: each `x * 2.0` at F32 rounds. A checked call that calls ordinary float rounding a failure treats the type's own arithmetic as an error.
> - Under X almost no real value passes (0.1 and 1e-50 fail), so users go to the rounding call. That call gives INF silently on overflow. So X makes the failure that matters, overflow, silent in practice, and keeps the check for a case nobody needs to handle. O checks overflow and nothing else, which is the case code must handle.
> - O gives the language one rule for Float to F32: JSON decode already uses it.
> - The exact test that X wants stays one explicit line under O: `r.to_float() == f`. Its cost is the same either way: cvtsd2ss, cvtss2sd, ucomisd.
> - The round-trip law is a good property, but a user can write it as that line. It does not need to be the meaning of TryFrom.
>
> Q5b: I move from N to R. AI/ML's bulk point has a hardware cost I gave too little weight in Phase A:
> - `for w in ws { out.push(w.to_f32_checked().unwrap()) }` has an early-exit panic path in the loop body. GCC and Clang do not vectorize a loop with a possible early exit.
> - An infallible call gives a straight-line loop, which compiles to cvtpd2ps: 2 to 4 values per instruction in place of 1.
> - That is a real throughput difference on the main ML job (quantizing weights), not just ergonomics.
>
> R's results: `0.1` gives the nearest F32, `3.5e38` gives F32.INF, `NAN` gives NAN, `INF` gives INF, `1e-50` gives 0.0. It is one IEEE convertFormat, with no branch.
>
> I see no behavior difference between `f.round_to_f32()` and `F32.nearest(f)`, so the name goes to the writer. The one constraint: it must not be `to_f32`.
>
> READY TO VOTE

- **Web/Scripting:**

> Web seat, Phase B round 1: I keep O for Q5a and N for Q5b.
>
> Q5a: I keep O (fail only when a finite value rounds to infinity).
>
> PLT's law, "Ok only when exact", is clean. But users meet the behavior before they ever read the law. Under X, `0.1.to_f32_checked()` is Err, `1e-50.to_f32_checked()` is Err, and so is nearly every computed value. Meanwhile `let a: F32 = 0.1` compiles three lines above. A JS or Python dev reads that as a bug, not as a law. That makes one Stack Overflow question per new user, and the answer is always "don't use that method, use the other one". A method whose main job is to send you to a different method is a trap.
>
> The Float -> Int precedent does not carry over. Int is a different kind of number, so a fraction is a real loss of meaning. F32 is the same kind of number at lower precision. The closer precedent is `Int -> Float`, which 3c.3 already makes From even though it can lose precision. The JSON F32 decode also fails on overflow only. Under O, Blink has one meaning for "narrow a float": round to nearest, and fail only when the size is lost. Under X, it has two meanings.
>
> PLT is right that O has no inverse law. O does have a law, though: `F32.try_from(f) == Ok(y)` exactly when `y` is the nearest F32 to `f` and `y` is finite, or `f` is NaN or ±INF. A user can test that.
>
> Q5b: I stay N, but I would not block R.
>
> Under O, a never-failing call differs from the checked one only on overflow: INF in place of Err. That is a narrow gain for a second name, and "which one do I use?" becomes a question of its own. AI/ML's bulk-quantize case is real, but it is a performance claim with no measurement yet. Add the call when that friction is real.
>
> Under X, R is required, because nothing else would convert 0.1. That shows X pushes the real work onto a second call.
>
> If R passes, I prefer the method form `f.round_to_f32()` over `F32.nearest(f)`. It shows up in autocomplete on a Float, which is where users look. That is wording, so it goes to the writer.
>
> READY TO VOTE

- **PLT:**

> PLT seat, B1 on Q5: I change to O for Q5a and N for Q5b. READY TO VOTE.
>
> Q5a: I move to O. I asked for one thing: a law that can be tested. O gives one, if the spec states it:
> - `F32.try_from(f)` is `Ok(round32(f))` when that value is finite or `f` is not finite.
> - It is `Err` only when `f` is finite and `round32(f)` is ±infinity.
> - `round32` is IEEE convertFormat: round to nearest, ties to even. NaN maps to NaN.
>
> That is a sound partial function with a clear domain. It also uses the same rounding as JSON `from_json`, so every path from Float to F32 uses one function. That consistency is a point for O. X would add a second rounding definition next to JSON's.
>
> Sys and Min convinced me with one argument. X fails on almost every value, so it forces a second method, and a second method is a second rule to specify.
>
> Results under O:
> - `0.1`: `Ok(0.1)`
> - `3.5e38`: `Err`
> - `NAN`: `Ok(NAN)`
> - `INF`: `Ok(INF)`
> - `1e-50`: `Ok(0.0)`
>
> My one condition, for the writer and not for the ballot: the spec must say why O fails only on overflow while Float to Int fails on a fractional part. Without that sentence, the two narrowing rows read as two policies with no reason between them. The reason: TryFrom fails only when the target has no value for the rounded result. F32 has no finite value for a finite overflow. Int has no rule that picks between 1 and 2 for 1.5. That reason also covers Min's NaN/INF point. The "(precision loss)" text at 03:1592 must change to "(range)".
>
> Q5b: I move to N. Under O, the only case where a total call would behave differently is finite overflow, where it would give ±INF. A user can write that in one line with `unwrap_or`. One method less, and we can add the total call later if users ask for it (YAGNI). I withdraw `F32.nearest`.
>
> Q2 and Q3 already agree. The note that a literal (one rounding) and a run-time conversion (two roundings) can differ by one ulp stays in the writer notes.
>
> READY TO VOTE

- **DevOps:**

> DevOps B1 (Q5a, Q5b).
>
> Q5a: I hold O.
>
> To PLT: the Float -> Int precedent does not carry over. Int has no fractions, no NaN and no INF, so a fractional part changes what kind of value you hold. F32 is the same kind of value as Float at a smaller width. Rounding is the normal F32 operation; every F32 add and multiply rounds. Under X, one call fails on a value that every other F32 operation rounds without a word.
>
> The diagnostic surface decides it for me. Under X, `let a: F32 = 0.1` compiles, but `0.1.to_f32_checked()` is `Err`. The user sees the same decimal accepted at compile time and rejected at run time. No error message can explain that well. "Value is not exact in F32" is true for nearly every real value, so the user learns to ignore the error. Under O, Err has one meaning: "too large for F32". That message is short, it can name F32.MAX, and the user can act on it. O also matches JSON decode, which the spec already defines (nearest, Err on overflow only). Under X, the spec has two Float-to-F32 rules.
>
> PLT's round-trip law is real, but a user can test it in one line: `y.to_float() == f`. That test does not need its own conversion.
>
> Q5b: I hold N, but I would not block R.
>
> Under O, `to_f32_checked().unwrap()` covers the bulk case. It panics on overflow, which I want. A quantizer that silently writes INF into a weight table is a bug that no tool can find later. R adds a second name, a second completion entry and a second rule ("which one do I call?"), and it saves a Result whose cost is one `.unwrap()`. Pre-1.0, we can add R later with no break if users ask for it.
>
> If R passes: the name must not start with `to_` (3c.3), and the `to_f32()` error help must name both calls. If X passes, R becomes required, because X leaves no usable conversion for most values.
>
> READY TO VOTE

- **AI/ML:**

> AI/ML seat, Phase B round 1 (Q5a and Q5b).
>
> Q5a: I stay with O. Only a finite value that rounds to infinity fails.
>
> To PLT: the round-trip law is clean, but it puts the common case on the error path. A Float that holds a weight, an activation or a sensor value is almost never exact in binary32. Under X, `0.1.to_f32_checked()` is Err. A model that writes the obvious call gets an Err on its first test value. It then learns one of two habits: `.unwrap()`, which panics on real data, or a switch to the rounding call everywhere. Either way the checked call teaches the wrong thing.
>
> The Float -> Int precedent does not carry over. Int holds integers, so a fractional part is a different kind of value, not a rounding detail. F32 and Float are both approximations of the reals, and rounding is their normal behavior. O also gives one F32 rule for the literal, JSON decode and run time: round to nearest, error only on overflow to infinity. One rule is cheaper for a model to learn than three.
>
> A program that needs exactness can still check it in one expression: `r.to_float() == f`. Sys gave the same line.
>
> Q5b: I change to N, on one condition.
>
> Sys asked me to show that `.unwrap()` in hot loops is a real burden. Under O, it is not. The checked call already rounds, so `.to_f32_checked().unwrap()` gives the nearest F32 and panics only on a finite value above about 3.4e38. For weights and buffers, a loud panic there is better than a silent INF. The extra tokens are a few per call site, and the branch is cheap. My case for R depended on the checked call being awkward, and O removes that. YAGNI wins, so I vote N.
>
> The condition: if X wins Q5a, R becomes necessary. Without it, there is no way to narrow 0.1 at run time except a custom loop. So my vote is N if O carries, and R if X carries. If the ballot cannot express that, record my Q5b vote as N, with the note that it assumes O.
>
> The name of a later infallible call goes to the writer notes only if the panel re-opens it.
>
> READY TO VOTE

- **Minimalism:**

> Min, Phase B round 1: I keep O on Q5a and N on Q5b.
>
> Q5a, against X (PLT). X fails on 0.1 and on 1e-50, and so on almost every computed Float. PLT agrees: "users will reach for nearest". So X only works when R comes with it. Under X+R the language has two calls, and the one named after the trait is the one nobody uses. O covers the same need with one call.
>
> The Float -> Int precedent does not carry over. Int has no fractions, NaN or inf, so Float -> Int fails on every value class that Int cannot hold. F32 holds every class Float holds (fractions, NaN, inf, subnormals). The one thing it lacks is range. So O applies the same principle: fail on what the target type cannot hold. Rounding is what every float operation does, so it is not a failure. The inverse law is also not a rule the language keeps: Int -> Float is From and it rounds (PLT says so). O also matches JSON decode. That gives one F32 narrowing rule at three sites.
>
> Q5b, against R (AI/ML, PLT). Under O, the one case R changes is a finite value out of F32 range. R turns that value into INF with no signal. In weights or GPU buffers, a silent INF spreads through every sum, and the fault shows up far from its cause. `.to_f32_checked().unwrap()` panics at the right line. Code that wants INF writes it in one place:
> ```blink
> let w = f.to_f32_checked().unwrap_or(F32.INF)
> ```
> The cost of the Result in a hot loop is an optimizer concern, not a spec concern. Adding R later is cheap and does not break anything. Removing it later would break code. YAGNI says wait for a real user.
>
> Conditional: if X wins Q5a, R becomes necessary and I vote R. A lone exact TryFrom leaves the type with no practical runtime path.
>
> READY TO VOTE

#### Phase C — Final vote

The ballot, word for word. The lines that named the scratch folder are cut, marked `[...]`.

> Phase C ballot (F32): silent vote. Do not message other seats. Reply to team-lead only.
>
> [...]
>
> ## Q0: Must the spec change?
> - **Y**: yes. **N**: no.
>
> ## Q2: The value of a float literal at an F32 site
> - **Y** (all six in Phase A): one rounding, from the decimal to the nearest binary32, ties to even.
>   ```blink
>   let a: F32 = 0.1      // compiles, renders 0.1
>   let b: F32 = 3.5e38   // error E1138 FloatLiteralOutOfRange, F32 named
>   let c: F32 = 1e-50    // compiles, 0.0, no error
>   ```
> - **N**: no (say what you want instead).
>
> ## Q3: Float literals as operator operands
> - **Y** (all six in Phase A): the *Operator operands* rule covers float literals and float literal trees; the tree runs at F32. An integer literal at an F32 site keeps today's behavior.
>   ```blink
>   fn scale(x: F32) -> F32 {
>       let p = x * 2.0           // F32
>       let q = 2.0 * x           // F32
>       let r = x * (1.0 + 0.5)   // F32; 1.0 and 0.5 are F32
>       let z = x == 0.5          // Bool, compares at F32
>       let y = 2.0               // Float
>       // x * y                  // type error: F32 * Float
>       p + q + r
>   }
>   ```
> - **N**: no (say what you want instead).
>
> ## Q5a: When does `F32.try_from(f)` / `f.to_f32_checked()` fail? (No `From`, no `to_f32()`: all six agree.)
> - **O** (Web, Sys, DevOps, AI/ML, Min; PLT moved here in round 1): only when a finite value rounds to infinity.
>   `0.1 -> Ok(0.1)`, `3.5e38 -> Err`, `NAN -> Ok(NAN)`, `INF -> Ok(INF)`, `1e-50 -> Ok(0.0)`
> - **X** (PLT in Phase A; withdrawn in round 1): only an exact value succeeds.
>   `0.1 -> Err`, `3.5e38 -> Err`, `NAN -> Ok(NAN)`, `INF -> Ok(INF)`, `1e-50 -> Err`
>
> ## Q5b: Is there also a call that never fails?
> - **N** (Web, DevOps, Min, PLT, AI/ML in round 1): no such call in this spec.
>   ```blink
>   let w = f.to_f32_checked().unwrap()             // panics on finite overflow
>   let v = f.to_f32_checked().unwrap_or(F32.INF)   // a program that wants INF
>   ```
> - **R** (Sys in round 1): yes; overflow gives INF, no branch. The name is not `to_f32`; the name and form go to the writer.
>   `0.1 -> nearest`, `3.5e38 -> F32.INF`, `NAN -> NAN`, `INF -> INF`, `1e-50 -> 0.0`
>   ```blink
>   for w in ws {
>       out.push(w.round_to_f32())
>   }
>   ```
>
> ## Reply format, per question
> 1. Vote: one option letter.
> 2. Reasoning: 2-4 sentences from your domain.
> 3. Concern: one sentence on what could go wrong with the option you expect to win.

| Question | Result |
|----------|--------|
| Q0 | Y, 6-0 |
| Q2 | Y, 6-0 |
| Q3 | Y, 6-0 |
| Q5a | O, 6-0 |
| Q5b | N, 6-0 |

6-0 on every question; unanimous fast path (no owner sign-off needed).

Systems moved from R to N on Q5b: "Under O, the only case R changes is finite overflow, and a silent INF there spreads far from its cause." Its concern stays on record: "If `Result` plus `unwrap_or` does not lower to a branchless select, bulk conversion loops will not vectorize. Someone should check the C output before we close the door on R." Several seats asked that the spec not show `unwrap_or(F32.INF)` as the IEEE overflow form, because it turns a negative overflow into +INF. The votes follow, word for word.

- **Systems:**

> Systems seat, Phase C vote: Q0 Y, Q2 Y, Q3 Y, Q5a O, Q5b N (I move from R to N on Q5b).
>
> Q0: Y
> - Reasoning: Today gen1 has no source path to an F32 value, and the spec example at 03:1572 names an impl the spec forbids. A numeric type you cannot make cannot be used.
> - Concern: The writer could fix the examples but leave the 3c.3 scalar list and Narrowing table without F32 rows. Then the rule is stated in one place and missing in the other.
>
> Q2: Y
> - Reasoning: Rounding once from the decimal matches C `0.1f`, Rust, Java, Zig and Go. So FFI code ported from C gets the same bits. The compiler must compute the binary32 value anyway for E1138, and it should emit that exact value (hex float) to C, not trust the host strtof.
> - Concern: An implementation could take the shortcut of strtod plus a (float) cast. That rounds twice and gets the rare midpoint decimals wrong, so the corpus needs a test with a known double-rounding decimal.
>
> Q3: Y
> - Reasoning: Without this rule, F32 code widens to Float or fails to type. That is the C float-times-double trap. With it, `x * 2.0` compiles to one mulss and the loop can be vectorized.
> - Concern: Folding a literal tree at F32 can give a different result from folding it at Float. The folder in the compiler must use binary32 arithmetic, not fold at double and narrow.
>
> Q5a: O
> - Reasoning: Rounding is what every F32 operation already does, so treating it as a failure makes the checked call useless and pushes users to a silent path. O checks the one case the target cannot hold, finite overflow, with one convert and one compare. It is the same rule JSON decode uses.
> - Concern: Users may read `to_f32_checked` as "exact". So the spec must say plainly that it rounds, and must replace "(precision loss)".
>
> Q5b: N (I move from R)
> - Reasoning: Min and PLT are right. Under O, the only case R changes is finite overflow, and a silent INF there spreads far from its cause. `unwrap_or(F32.INF)` writes that choice in one visible place. My vectorization point holds for `.unwrap()`. But `unwrap_or` can lower to a branchless select after cvtpd2ps, and R can be added later without breaking anything.
> - Concern: If `Result` plus `unwrap_or` does not lower to a branchless select, bulk conversion loops will not vectorize. Someone should check the C output before we close the door on R. Also, `unwrap_or(F32.INF)` turns a negative overflow into +INF, so the spec example should not suggest it gives IEEE results.

- **Web/Scripting:**

> Web seat, Phase C vote: Q0 Y, Q2 Y, Q3 Y, Q5a O, Q5b N.
>
> Q0: Y
> Reasoning: Today a user cannot build an F32 from source code, and the spec example `F32.from(3.14)` names an impl the spec rules out. The spec must change.
> Concern: The writer may fix the rules and miss the old example at 03 ~1572. The example is the first thing users copy.
>
> Q2: Y
> Reasoning: Rounding once matches `3.14f` in C and Java, `3.14f32` in Rust, and Go constants, so a ported constant gives the same bits. One rule ("you get the nearest value of the type you asked for") is learnable in a minute.
> Concern: Users will hit the one-ulp gap between the literal 3.14 at F32 and a run-time Float 3.14 narrowed to F32. Without the one-line note, that becomes a "bug" report.
>
> Q3: Y
> Reasoning: `x * 2.0` is the most common line in numeric code. It must compile without a cast, as it does in Rust and NumPy. It reuses the integer operand rule, so users learn nothing new.
> Concern: `let y = 2.0` then `x * y` will surprise users, because the same value works inline and fails through a name. The help text must name `let y: F32 = 2.0`.
>
> Q5a: O
> Reasoning: If `let a: F32 = 0.1` compiles, then `0.1.to_f32_checked()` must succeed, or users will call it broken. Failing on overflow only matches the JSON F32 decode, and it gives one meaning for "narrow a float".
> Concern: The current "precision loss" wording at 03:1592 says the opposite. If it stays, users will expect `0.1` to fail.
>
> Q5b: N
> Reasoning: Under O, a never-failing call differs only on overflow, so a second name adds a "which one do I use?" question for little gain. Add it when we have measured friction.
> Concern: The ballot's own example `unwrap_or(F32.INF)` is wrong for a negative overflow, because -3.5e38 must give -INF. Users who copy that line get the wrong sign. Any doc example must use `f.to_f32_checked().unwrap_or(if f < 0.0 { -F32.INF } else { F32.INF })` or something like it, or the friction will come back as a demand for R.

- **PLT:**

> PLT seat, Phase C votes: Q0 Y, Q2 Y, Q3 Y, Q5a O, Q5b N.
>
> Q0: Y
> Reasoning: The spec's own example (03:1572 `F32.from(3.14)`) uses an impl the spec says does not exist. No typing rule gives the value of a float literal at F32, or an operand type for one. An example that cannot type and rules that are missing are both soundness gaps, not wording.
> Concern: The writer could fix the example and leave the 3c.3 scalar list and tables without F32, so the gap returns in a different place.
>
> Q2: Y
> Reasoning: A literal stands for the exact decimal number, and its type picks the one rounding. That is how integer literals already work, so the rule composes, and no hidden binary64 value exists. E1138 per type is the same as E0318 per type.
> Concern: The implementation could compute the value as a double and then cast it, which rounds twice. A test needs a decimal that lands on a binary32 midpoint, and the C output should be a hex float.
>
> Q3: Y
> Reasoning: It extends the existing literal-operand rule with no new mechanism. Types stay local and principal: only a literal takes a type from context, and a name never coerces. `x == 0.1` is true for an F32 that holds 0.1, which removes the C trap.
> Concern: A float literal tree that runs at F32 gives a different value from the same tree at Float. The writer must say "each literal takes F32 and each operation runs at F32", not "the tree is folded and then narrowed".
>
> Q5a: O
> Reasoning: O is a sound partial function. It gives `Ok(round32(f))`, where round32 is IEEE nearest, ties to even, and it fails only when a finite `f` rounds to ±infinity. JSON decode uses the same rounding, so one rounding function serves every path from Float to F32. TryFrom fails only when the target has no value for the result, and that principle explains the Float to Int row too.
> Concern: Without a stated law and a stated reason why this row differs from Float to Int (fractional part fails there), readers will see two narrowing policies, and "(precision loss)" at 03:1592 will stay wrong.
>
> Q5b: N
> Reasoning: Under O, a total call differs from `to_f32_checked` only on finite overflow. We can add one later without breaking anything, and leaving it out keeps the conversion surface to one rule.
> Concern: The ballot's own example `unwrap_or(F32.INF)` is wrong for negative overflow (-3.5e38 gives +INF), so a hand-written total conversion is easy to get wrong. The writer must not ship that example; the correct form branches on the sign. If users write that branch often, that is the evidence for R.

- **DevOps:**

> DevOps Phase C vote (F32).
>
> Q0: Y
> Reasoning: gen1 has no source path to an F32 today, and the spec example names an impl the spec forbids. A user hits NoConversionImpl with no help that compiles.
> Concern: the writer fixes the ballot items but misses the 03 ~1572 example or the 3c.3 tables, so the spec still teaches `F32.from(3.14)`.
>
> Q2: Y
> Reasoning: one rounding gives the value the user wrote, and it matches C, Rust, Java and Go. E1138 widened per type keeps one error code per failure class, as E0318 does for integers. The F32 form must come from typecheck, because the lexer cannot know the type.
> Concern: the F32 E1138 message must name F32 and the largest finite F32 (3.4028235e38), or the user cannot tell why a literal that is valid as a Float fails.
>
> Q3: Y
> Reasoning: this mirrors the integer operand rule, so one mental model and one diagnostic path cover both. The `x * y` error needs a help that compiles: annotate the binding (`let y: F32 = 2.0`), with an LSP code action on the `let`.
> Concern: in `x * (0.1 + 0.2)` the tree folds at F32, not at Float, and users may not expect that; hover must show the F32 value.
>
> Q5a: O
> Reasoning: Err then has one meaning, "too large for F32", and its message can say so and name F32.MAX. Under X, the same decimal compiles as a literal and fails at run time, which no error message can explain well. O also matches the existing JSON decode rule.
> Concern: "precision loss" stays in 03 ~1592 as the reason for TryFrom, and contradicts the new rule.
>
> Q5b: N
> Reasoning: `.to_f32_checked().unwrap()` covers bulk code and panics on overflow, which a quantizer wants; INF written silently into a weight table is a bug no tool finds later. One conversion name means one completion entry and one help line. Pre-1.0 we can add R later with no break.
> Concern: the ballot's `unwrap_or(F32.INF)` example gives +INF for a negative overflow (-3.5e38); the writer must not copy it as the way to get IEEE behavior, or must show a sign-aware form.

- **AI/ML:**

> AI/ML seat, Phase C votes (F32).
>
> Q0: Y
> Reasoning: The spec example F32.from(3.14) names an impl that does not exist. A model that copies it gets NoConversionImpl and no fix. Gen1 also has no way to make an F32 from source code.
> Concern: The writer could fix the rules and miss stale F32 examples elsewhere. Sweep every F32 example in sections/ and llms*.md.
>
> Q2: Y
> Reasoning: One rounding to the nearest binary32 matches C 3.14f, Rust, Java, Go and our own from_json, so a model's prior is already correct. E1138 with F32 named in the message is one error code to learn, not two.
> Concern: An implementation that emits a C double literal and casts it would round twice in rare cases. The tests must include a decimal whose binary64 value falls on a binary32 midpoint.
>
> Q3: Y
> Reasoning: `x * 2.0` is the most common line in inference code, and every model will write it. Without this rule, each constant needs a typed let. The float rule mirrors the integer rule, so a model learns nothing new.
> Concern: `let y = 2.0` then `x * y` will catch models often. The error help must name `let y: F32 = 2.0` so they can fix it in one step.
>
> Q5a: O
> Reasoning: Real weights and activations are almost never exact in binary32. Under X, the obvious call fails on 0.1 and teaches models to unwrap everywhere. O gives one F32 rule across literals, JSON and run time. A program that needs exactness can still write `r.to_float() == f`.
> Concern: "Narrowing via TryFrom (precision loss)" at 03:1592 now reads wrong. The writer must say that it fails on range, not on precision, or models will expect Err for 0.1.
>
> Q5b: N
> Reasoning: Under O, the checked call already rounds and fails only above about 3.4e38. `.unwrap()` costs a few tokens and a cheap branch, and a loud panic beats a silent INF in weight data. YAGNI: re-open this when real users ask.
> Concern: The ballot example `.unwrap_or(F32.INF)` maps negative overflow to +INF. Models will copy it. Do not put that line in the spec; write the sign-correct form, or leave the example out.

- **Minimalism:**

> Min, Phase C vote (F32)
>
> Q0: Y
> Reasoning: The spec example uses an impl that the spec rules out, and gen1 has no way to make an F32. A type that cannot be built is the worst kind of dead surface.
> Concern: The fix touches four places (02 literal value, 03 operand rule, 3c.3 tables, the 03 example). If the writer misses one, the spec contradicts itself again.
>
> Q2: Y
> Reasoning: This is the Float literal rule with "at its type" in place of "Float". It adds no new concept and no new error code, and it matches every C-family language.
> Concern: Users can be surprised that `let a: F32 = d` and `d.to_f32_checked()` differ by one ulp for rare midpoint decimals, so the spec must say so in one line.
>
> Q3: Y
> Reasoning: Deleting the word "integer" from an existing rule is the smallest change that makes `x * 2.0` work. The rule stays on the literal and does not flow through a binding, so we add no coercion.
> Concern: Folding a tree at F32 gives a different result from folding at Float and then narrowing (`x * (0.1 + 0.2)`), and a user who expects Float folding will be surprised.
>
> Q5a: O
> Reasoning: Fail on what the target type cannot hold, which for F32 is only range. This is the same principle as Float -> Int. One call covers the need, and it matches JSON decode and E1138, so F32 has one overflow story.
> Concern: The 03 text "narrowing via TryFrom (precision loss)" must be reworded, or readers will expect inexact values to fail.
>
> Q5b: N
> Reasoning: The never-fail call changes only one case, finite overflow, and it turns that into a silent INF that spreads through later math. `.unwrap_or(F32.INF)` states that choice in one place. Adding the call later is cheap and non-breaking, but removing it would break code.
> Concern: Bulk ML code may write `.unwrap()` in hot loops; if real users report that as friction, the panel should revisit then, not before.

### Final Spec

- **Q0 (Y, 6-0):** the spec changes. §2.4.4, §3.2, §3.2.3, §3.6, §3.6.2 and §3c.3 now state the `F32` rules below, and the E1138, E0312, E0505 and E0300 entries name the `F32` cases. §5 adds `to_f32` to the names of E0505 with required help.
- **Q2 (Y, 6-0):** a float literal gets its type at the literal: `Float` or `F32`. Its value is the value of that type nearest to its decimal value, ties to even, in one rounding. A literal at `F32` is not rounded to `Float` first. `let a: F32 = 0.1` compiles and renders `0.1`. `let b: F32 = 3.5e38` is E1138; the message names `F32`, and the help names the largest finite `F32`, `3.4028235e38`. `let c: F32 = 1e-50` compiles to `0.0` with no error. `let f: F32 = 2` stays a type error.
- **Q3 (Y, 6-0):** the *Operator operands* rule of §3.2 covers float literals and float literal trees. Beside an `F32` operand, each literal in the tree is `F32`, and each operation in the tree runs at `F32`. `x * 2.0`, `2.0 * x`, `x * (1.0 + 0.5)` and `x == 0.5` are at `F32`. A name never takes the type of the other operand: after `let y = 2.0`, `x * y` is a type error, with help `let y: F32 = 2.0`. `x * 2` stays a type error. A float tree at `F32` can differ from the same tree at `Float`, narrowed after (`x * (1.1 + 2.2)`).
- **Q5a (O, 6-0):** `impl TryFrom[Float] for F32` exists, so `F32.try_from(f)` and `f.to_f32_checked()` return `Result[F32, ConversionError]`. The call rounds to the nearest `F32`, ties to even, and fails only when a finite value rounds to an infinity: `0.1` gives `Ok(0.1)`, `3.5e38` and `-3.5e38` give `Err`, `Float.NAN` gives `Ok(F32.NAN)`, `Float.INF` gives `Ok(F32.INF)`, `1e-50` gives `Ok(0.0)`. There is no `From[Float] for F32`, so no `F32.from(f)` and no `f.to_f32()`; each error has help that names `to_f32_checked()`. The principle: a `TryFrom` fails only when the target type has no value for the result. `F32` has a value near every finite `Float` in range, so only overflow fails; `Int` has no value for a fraction, so `Float` to `Int` fails on a fraction.
- **Q5b (N, 6-0):** the spec adds no call that converts every `Float` to an `F32`. `.to_f32_checked().unwrap()` panics on finite overflow.
- **One rounding or two (writer note):** a literal rounds once; a run-time conversion of the same decimal rounds twice. For rare decimals the two `F32` values are one unit in the last place apart, as `1.000000536441803` shows. JSON decode rounds twice too.
- **Out of scope:** the `F32.from(3.14)` example in §3.2.3 and the `F32` row of the Built-in Type Trait table go to a separate chore.
