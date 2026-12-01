[< All Decisions](../DECISIONS.md)

# The Debug and Display of a JsonValue — Design Rationale

**Gap:** §3.6.2 declares `JsonValue` and `JsonError`, and says that `JsonValue` has `Eq` and no `Hash`. It does not say which other traits they have. `v.debug()` and `"{v}"` on a `JsonValue` did not compile, so `assert_eq` on two `JsonValue` values did not compile either.

**Questions:** Q1, what is the `Debug` text of a `JsonValue`? Q2, does `JsonValue` have `Display`?

**Already decided (not on the ballot):** `JsonError` is a plain struct, and its `Eq`, `Clone` and `Debug` follow the derive defaults. The panel did not decide `Clone` for `JsonValue`, and the spec says nothing about it. A `JsonValue` in a template hole (`t"..."`) stays `error[TemplateHoleType]`.

The shared example value of the panel:

```blink
let v = JsonValue.Object(fields: [
    ("a", JsonValue.Array(items: [JsonValue.Int(value: 1), JsonValue.Float(value: 1.0)])),
    ("q", JsonValue.Str(value: "say \"hi\"")),
    ("n", JsonValue.Null),
    ("x", JsonValue.Float(value: 0.0 / 0.0)),
])
```

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal and vote rounds. Phase A gave two options per question, so the debate round was skipped. Phase C was a silent vote. No Phase D ran, because a 5-1 result does not trigger it.

#### Phase A — Independent proposals

Q1 had two options: **D**, the derived form (Systems, PLT, DevOps, AI/ML, Minimalism), and **J**, JSON-shaped text (Web). Q2 had two options: **S**, Display is `json.stringify` (Systems, Web, PLT, DevOps, AI/ML), and **N**, no Display (Minimalism). The proposals follow, word for word.

- **Systems:**

> Systems Phase A: Debug = derived variant form; Display = compact json.stringify text.
>
> Why I rule out a pure JSON-text Debug: json.stringify writes NaN and ±inf as `null`, so `Float(NaN).debug()` and `Null.debug()` would both be `null` while `Float(NaN) != Null`. That breaks fact 5 (Debug agrees with Eq). A JSON-like Debug can obey the law only if it leaves JSON for non-finite floats (`NaN`, `inf`). Then it is neither valid JSON nor the uniform derive form, and std must keep a second serializer that can drift from stringify.
>
> Probe input (I ran stringify on gen1 to get the Display line):
>
> ```blink
> import std.json
> import std.json.{JsonValue}
>
> fn main() {
>     let v = JsonValue.Object(fields: [
>         ("a", JsonValue.Array(items: [JsonValue.Int(value: 1), JsonValue.Float(value: 1.0)])),
>         ("q", JsonValue.Str(value: "say \"hi\"")),
>         ("n", JsonValue.Null),
>         ("x", JsonValue.Float(value: 0.0 / 0.0)),
>     ])
>     io.println(v.debug())
>     io.println("{v}")
> }
> ```
>
> **Proposal A (recommended)**
> - `v.debug()` gives `Object([("a", Array([Int(1), Float(1.0)])), ("q", Str("say \"hi\"")), ("n", Null), ("x", Float(NaN))])`
> - `"{v}"` gives `{"a":[1,1.0],"q":"say \"hi\"","n":null,"x":null}` (the same bytes as json.stringify(v), checked on gen1)
> - `assert_eq(JsonValue.Int(value: 1), JsonValue.Float(value: 1.0))` fails with left `Int(1)` and right `Float(1.0)`.
> - `Float(-0.0)` debugs as `Float(0.0)` and equals `Float(0.0)`. Every NaN debugs as `Float(NaN)`. Order and duplicate keys show in the list. So the law holds with no special case.
>
> Tradeoffs from my seat:
> - Cost: Debug is a plain `@derive(Debug)`, so std has no hand-written code and codegen takes the same recursive path as every other sum type. Display is one line that calls the existing writer, so std has one serializer.
> - Predictable: the rule a user already knows from `Some(42)` and `Err("io")` gives the text. A failure message names the variant they must write in the test (`Int` vs `Float`). That difference is the usual cause of a JSON assert failure.
> - Price: about 2x the bytes of JSON for a large document, so a deep diff gets noisy. I accept that. A user who wants JSON writes `"{v}"` or json.pretty(v).
> - Display loses data (NaN becomes `null`). That is acceptable because Display has no Eq contract, and it is the same text the wire gets. `"{v}"` in a log line is the common case, so making it give JSON is the useful default.
>
> **Proposal B (fallback, I vote against it)**
> - Debug is JSON text with Float Text Form for non-finite floats and `, ` / `: ` spacing: `{"a": [1, 1.0], "q": "say \"hi\"", "n": null, "x": NaN}`
> - Display is as in A.
> - It obeys the law (NaN is not null, and 1 vs 1.0 differ because a finite Float always has a `.`).
> - It has a precedent: std `Date` has `Debug` = `Display` = ISO text (lib/std/time.bl:260).
> - Costs: a hand-written impl, a second text form that is close to stringify but not equal to it, and output that looks like JSON but does not parse when a NaN is present. That last point would catch people out.
>
> Spec must also say: JsonValue has Display, and Display gives exactly json.stringify's text. Do not make it a "JSON-like" form, so that the two cannot drift.
>
> Cross-language: Rust serde_json Value Debug is the variant form (`Object {"a": Number(1)}`) and its Display is compact JSON, which is the same split as A. Python json values are plain dict/list, so repr is close to JSON. Go `%v` on interface{} is Go map syntax, not JSON. So A has precedent in a systems language.

- **Web/Scripting:**

> Web/Scripting Phase A: JsonValue Debug = JSON-shaped text (NaN/inf written as such), Display = json.stringify.
>
> ## Proposal W1 (my pick)
>
> **Debug** gives JSON text, like `json.stringify`, with ONE change: a non-finite Float writes its Float Text Form (`NaN`, `inf`, `-inf`) and not `null`. Every other value prints byte-for-byte what `json.stringify` writes. Str escaping is JSON escaping. A finite Float uses the Float Text Form, so it always has a `.`.
>
> **Display** gives exactly `json.stringify(v)` (valid JSON, NaN becomes `null`). `"{v}"` gives text you can paste into curl or a log pipeline.
>
> ```blink
> import std.json
>
> fn main() {
>     let v = JsonValue.Object(fields: [
>         ("name", JsonValue.Str(value: "say \"hi\"")),
>         ("tags", JsonValue.Array(items: [JsonValue.Int(value: 1), JsonValue.Float(value: 1.0)])),
>         ("bad", JsonValue.Float(value: 0.0 / 0.0)),
>         ("none", JsonValue.Null),
>     ])
>     io.println(v.debug())
>     io.println("{v}")
> }
> ```
>
> Output (spacing follows whatever `stringify` uses; compact shown):
> ```
> {"name":"say \"hi\"","tags":[1,1.0],"bad":NaN,"none":null}
> {"name":"say \"hi\"","tags":[1,1.0],"bad":null,"none":null}
> ```
>
> `assert_eq(json.parse("[1]")?, JsonValue.Array(items: [JsonValue.Float(value: 1.0)]))` fails with left `[1]`, right `[1.0]`. Compare the derived form: left `Array([Int(1)])`, right `Array([Float(1.0)])`. A nested API response in derived form is `Object([("user", Object([("id", Int(7)), ("roles", Array([Str("admin")]))]))])`, which nobody wants to read in a red test.
>
> **Fact 5 (Debug agrees with Eq):** a == b must give equal debug text. My check:
> - `Float(0.0) == Float(-0.0)`: both print `0.0` (Float Text Form). OK.
> - Every NaN equals every NaN: all print `NaN`. OK.
> - Object order and duplicate keys count in Eq; Debug prints entries in order, duplicates included. OK.
> - `Int(1) != Float(1.0)`: `1` vs `1.0`. Different text, which the contract allows.
> - Note the contract runs one way only (equal values give equal text). Equal text does not have to mean equal values, but here it does too, so it is a bonus, not a need.
> This is exactly why Debug must NOT reuse `stringify` unchanged: `Float(nan).debug()` and `Null.debug()` would both be `null`. Equal text there is legal, but it hides the one bug JSON users hit most (a NaN that turns into null). An assert_eq that prints `null` vs `null` and fails is the worst message we could ship. So the NaN change is required, not optional.
>
> **Tradeoffs (my seat):**
> - A JS/Python/TS dev reads `{"a":[1,2]}` in zero seconds. Variant form needs them to know Blink's sum-type Debug rules and to read a tuple list for an object.
> - Debug text is not valid JSON when it holds NaN/inf. That is fine: the Bytes precedent says Debug text does not have to rebuild the value. And Display is the valid-JSON route.
> - Cost: the variant name is not shown. You cannot see "this is a JsonValue" from the text alone. In a test the type is known from the code, so I accept that.
> - Display on a std data type is a choice. I say yes: a JSON value has one obvious user-facing text, and `"{v}"` failing to compile is a papercut every web dev will hit in the first hour.
>
> ## Proposal W2 (fallback if the panel wants Debug to stay derived)
>
> Debug = derived variant form (`Object([("a", Int(1))])`), Display = `json.stringify`. Fact 5 holds trivially. Consistent with every other sum type, zero special rules. But assert_eq messages on nested JSON are unreadable, and that is the 90% use of this Debug. I vote against it, but it beats having no Debug at all.
>
> ## Not proposed
> No Debug at all (today's state): `assert_eq` on JsonValues does not compile, and the repo tests already want it. Spec must say something (Q0: yes).
>
> ## Cross-language
> - Python: `repr(json.loads(s))` gives `{'a': [1, 2.0]}`: the data shape, not a wrapper type. Int vs float is visible (`1` vs `1.0`), same as W1.
> - JS: `console.log` and Node's assert diffs show object literal shape.
> - Rust serde_json: `Debug` is derived variant form (`Object {"a": Number(1)}`), `Display` is compact JSON. Rust users widely print with `{}` in tests to get readable text, which tells you which form people want.
> - Kotlin kotlinx.serialization `JsonElement.toString()` gives JSON text.

- **PLT:**

> PLT Phase A: JsonValue Debug = derived variant form; Display = compact JSON text (json.stringify).
>
> ## Proposal P1 (my pick)
>
> - `JsonValue` has the Debug that `@derive(Debug)` gives (§3.6.1 sum-type row + Container Debug Rendering). No special case.
> - `JsonValue` has Display, and `v.display()` == `json.stringify(v)`. So `"{v}"` gives compact JSON.
>
> ```blink
> import std.json
>
> fn main() {
>     let v = JsonValue.Object(fields: [
>         ("a", JsonValue.Array(items: [JsonValue.Int(value: 1), JsonValue.Float(value: 1.0)])),
>         ("q", JsonValue.Str(value: "say \"hi\"")),
>         ("n", JsonValue.Null),
>         ("x", JsonValue.Float(value: 0.0 / 0.0))
>     ])
>     print(v.debug())
>     print("{v}")
> }
> ```
> Output:
> ```
> Object([("a", Array([Int(1), Float(1.0)])), ("q", Str("say \"hi\"")), ("n", Null), ("x", Float(NaN))])
> {"a":[1,1.0],"q":"say \"hi\"","n":null,"x":null}
> ```
> `assert_eq(JsonValue.Int(value: 1), JsonValue.Float(value: 1.0))` fails with both sides by debug: `Int(1)` and `Float(1.0)`.
>
> ## Why, from the PLT seat
>
> 1. **Fact 5 holds by construction.** Eq is structural over variant + payload; Float payload Eq is Total Ordering with 0.0 == -0.0 and NaN == NaN. Float Text Form maps -0.0 to `0.0` and every NaN to `NaN`. So derived Debug is a function of the Eq class: a == b gives equal debug. No hand proof per case.
> 2. **The converse matters for assert_eq.** The law is one-way, but the worst assert_eq failure is two sides that print the same. Variant form is injective on Eq classes (variant name, Int vs Float shown, NaN vs Null shown, inf vs -inf shown). JSON text is not: `stringify` writes NaN, inf and -inf as `null`, so `assert_eq(Null, Float(nan))` would print `null` vs `null`. Any JSON-text Debug must either break that or invent non-JSON tokens (`NaN`), at which point it is neither JSON nor the derived form: a third ad hoc grammar.
> 3. **Compositionality.** `Option[JsonValue]`, `List[JsonValue]`, `Result[JsonValue, JsonError]`, and user structs with a JsonValue field all render through one uniform rule. A JSON-text Debug inside `Some(...)` gives `Some({"a":1})`, a mix of two grammars, and Str escapes then follow JSON rules (`\u001f`) inside a Blink-escaped context. Uniform rules over special cases.
> 4. **The Debug/Display split matches §3.6.1 exactly.** Debug = structural developer form; Display = user-facing text. JSON text is the user-facing text of a JSON value. Display need not be injective or round-trip, so stringify's lossy NaN → null is fine there; the parse law in §3.6.2 already states that loss.
> 5. **No new mechanism.** Both are ordinary impls in std (closed compiler-known set rule). Debug is a plain `@derive(Debug)`; Display delegates to stringify.
>
> Cost: Debug of a big Object is longer than JSON and less familiar to web users. Field labels (`value:`) are dropped by the derived form, so Debug text is not source (same as the `Bytes(6869)` precedent; Debug is not a serializer). That is acceptable: users who want JSON write `"{v}"` or `json.pretty(v)`.
>
> ## Rejected alternative P2: Debug = json.stringify
>
> Fails the injectivity test above (NaN/inf/Null collapse, also `-0.0` loss is fine but NaN is not). Satisfies fact 5 one-way only. Breaks compositionality inside containers. Reject.
>
> ## P3 (acceptable fallback): no Display
>
> If the panel fears `"{v}"` hiding the NaN → null loss, omit Display and keep `json.stringify` as the only JSON-text path. I prefer P1: an explicit lossy Display on a serialization format is normal and the loss is already specified.
>
> ## Cross-language
>
> Rust `serde_json::Value`: Debug is variant form (`Object {"a": Number(1)}`), Display is JSON text. Same split as P1. Haskell aeson `Show Value` is constructor form (`Object (fromList [...])`). Python `repr(dict)` is not JSON (`'` quotes, `None`), so web users already know a dev form that differs from JSON.
>
> Spec must say: JsonValue has Debug (derived form) and Display (= `json.stringify`). Nothing else new.

- **DevOps:**

> DevOps/Tooling Phase A: JsonValue Debug = derived variant form; Display = json.stringify text. (Proposal A, my pick; B is the alternative I reject.)
>
> ## Proposal A (recommended)
> - `JsonValue` has Debug with the §3.6.1 derived sum-type form, nothing special. (The impl in std can be a plain @derive(Debug).)
> - `JsonValue` has Display, and `v.display()` == `json.stringify(v)`, the compact JSON text, with the same NaN/inf → `null` rule. One rule, not a second JSON writer.
>
> ```blink
> import std.json
>
> fn main() {
>     let v = JsonValue.Object(fields: [
>         ("tags", JsonValue.Array(items: [JsonValue.Int(value: 1), JsonValue.Float(value: 1.0), JsonValue.Null])),
>         ("q", JsonValue.Str(value: "say \"hi\"")),
>         ("bad", JsonValue.Float(value: 0.0 / 0.0)),
>     ])
>     print(v.debug())
>     print("{v}")
> }
> ```
> Output:
> ```
> Object([("tags", Array([Int(1), Float(1.0), Null])), ("q", Str("say \"hi\"")), ("bad", Float(NaN))])
> {"tags":[1,1.0,null],"q":"say \"hi\"","bad":null}
> ```
> `assert_eq(JsonValue.Null, JsonValue.Float(value: 0.0 / 0.0))` fails with left `Null`, right `Float(NaN)`.
> `assert_eq(JsonValue.Int(value: 1), JsonValue.Float(value: 1.0))` fails with left `Int(1)`, right `Float(1.0)`.
>
> Check against fact 5: Eq is structural, with Floats compared by total ordering. The derived Debug uses Float Text Form, which writes -0.0 as `0.0` and every NaN as `NaN`. So `Float(0.0) == Float(-0.0)` gives the same `Float(0.0)` text, and NaN == NaN gives the same `Float(NaN)`. Object order and duplicate keys show in the list. The contract holds with no special case.
>
> ## Proposal B (rejected): Debug = JSON text
> Debug would print `{"tags":[1,1.0,null],...}`. To keep NaN and Null apart, it would have to write NaN as `NaN`, so Debug would no longer be valid JSON. That gives two JSON-like writers that disagree on one value. If Debug kept stringify's `null`, then `assert_eq(Null, Float(nan))` would print `null` vs `null`: a failure message that shows two equal strings for unequal values. That is the worst diagnostic a test runner can give, and it is exactly the case the panel must design for. Fact 5 does not forbid it (equal ⇒ same text, not the converse), but my seat does.
>
> ## Tradeoffs from the tooling seat
> - For: a failure message must tell unequal values apart. A shows the variant at each leaf, so the cause is always visible: Int vs Float, Str("1") vs Int(1), Null vs NaN.
> - For: one Debug rule for all sum types. An LSP hover, a trace value string and an `unwrap` panic all read the same as any user enum. Tools and LLM readers learn nothing new.
> - For: the test code people write (`JsonValue.Int(value: 1)`) maps by eye to `Int(1)`. JSON text does not show the variant.
> - Against: A is longer than JSON text, and a large document on one line is hard to read. That is a problem for the test runner's diff output, not for Debug. A runner that shows a structural diff of left and right helps every type, not only JSON. I would log that as a tooling chore, not as a spec point.
> - Against: A is not source code (no `JsonValue.` prefix, no `value:` labels). That matches the derived rule and the `Bytes(6869)` precedent, so it is acceptable.
> - Display = stringify gives `"{v}"` the text a user expects to log or send, with no new rule. Its NaN → `null` loss is acceptable for user-facing text because it matches the wire form.
>
> ## Cross-language
> - Rust serde_json does the same split: `Debug` shows the variant tree (`Object {"a": Number(1)}`), and `Display` prints JSON text (`{:#}` gives the pretty form). This is the closest precedent, and it works well in `assert_eq!` output.
> - Go and Python have no JSON value type (they decode into maps and dicts), so they give no precedent.
>
> ## Spec must say
> 1. JsonValue has Debug (derived form) and Display (= `json.stringify`). Show one example of each.
> 2. An assert_eq example with Null vs Float(NaN) and Int(1) vs Float(1.0), because those two cases explain the choice.
> 3. Q: should `json.pretty` be the Display alternate form? No, YAGNI: Blink has no `{:#}`. Users call `json.pretty(v)`.

- **AI/ML:**

> AI/ML Phase A: I recommend Proposal A. Debug is the derived variant form and Display is json.stringify. Proposal B is a fallback that I rank lower.
>
> ## Proposal A (recommended)
> - `JsonValue.debug()` gives exactly the text `@derive(Debug)` would give (§3.6.1 sum-type row plus Container Debug Rendering): no type prefix, no field labels, Str quoted and escaped, Float in the Float Text Form.
> - `JsonValue` has `Display`, and it gives `json.stringify(v)`. So `"{v}"` gives compact JSON, and NaN/inf print as `null`, as stringify does.
> - `assert_eq` failures and `unwrap` panics print the Debug text.
>
> ```blink
> import std.json
>
> fn main() {
>     let v = JsonValue.Object(fields: [
>         ("name", JsonValue.Str(value: "say \"hi\"")),
>         ("tags", JsonValue.Array(items: [JsonValue.Int(value: 1), JsonValue.Float(value: 1.0), JsonValue.Null])),
>         ("x", JsonValue.Float(value: Float.NAN))
>     ])
>     print(v.debug())
>     print("{v}")
> }
> ```
> Output:
> ```
> Object([("name", Str("say \"hi\"")), ("tags", Array([Int(1), Float(1.0), Null])), ("x", Float(NaN))])
> {"name":"say \"hi\"","tags":[1,1.0,null],"x":null}
> ```
> (The second line uses whatever spacing stringify's compact form gives.)
>
> `assert_eq(JsonValue.Float(value: Float.NAN), JsonValue.Null)` fails. The two sides print `Float(NaN)` and `Null`, which are distinct. Under JSON-text Debug both sides would print `null`, so the failure message would show two equal texts. That is the worst case for a model trying to debug its own mistake.
>
> Fact 5 (Debug agrees with Eq): it holds. Eq is structural with the Float total order, and Float Debug renders every NaN as `NaN` and -0.0 as `0.0`. So equal values give equal text. Order and duplicate keys show in the list, the same way Eq counts them.
>
> Tradeoffs from the AI seat:
> - One rule and no special case. A model that knows "std enums use derived Debug" predicts the text with no lookup. JsonValue would be the only std sum type whose Debug is not its derived form, and that is a decision point a model will get wrong.
> - The text maps 1:1 to constructors. When a model reads `Float(1.0)` against `Int(1)` in a failure, it knows which constructor to fix. It can rebuild the expected value by adding `JsonValue.` and labels. That is not paste-ready, but it maps directly.
> - Cost: more tokens and harder to read for big documents, about 2x the JSON size. Display covers that: for readable JSON a model writes `"{v}"` or `json.pretty(v)`, and both are well-known shapes.
> - Display as stringify matches what models expect from serde_json and from Python/JS JSON values, where you print a value and get JSON. Without Display, `"{v}"` is a compile error that models will hit often.
> - Risk: someone may treat Display output as lossless. It is not, because NaN becomes `null`. That loss is already the stringify law, so there is nothing new to learn.
>
> ## Proposal B (fallback): JSON-like Debug
> - Debug gives the JSON text, with a space after `,` and `:` to match List/Map Debug, but non-finite Floats print `NaN`, `inf` and `-inf` so that Float(NaN) and Null stay distinct.
> - Same example: `{"name": "say \"hi\"", "tags": [1, 1.0, null], "x": NaN}`
> - Fact 5 holds. Int vs Float stays distinct, because a finite Float always has a `.`.
> - Cost: the text looks like JSON but is not valid JSON when it holds a NaN. Models will feed `v.debug()` to `json.parse` and get a parse error only sometimes. Text that is almost a known format is worse for a model than text that is plainly not that format. It also breaks the "one derived rule" property.
>
> ## Cross-language
> - Rust serde_json: Debug is the variant form (`Object {"a": Number(1)}`), and Display is compact JSON (`{:#}` gives pretty). Proposal A is the same split, and a lot of training data uses it.
> - Python dict repr and JS console.log are JSON-ish but not JSON, which is the trap that B falls into.
>
> ## Other points the spec should state
> - JsonValue implements Debug and Display by ordinary std impls (per the 6-0 decision), not by `@derive`.
> - One example that shows `debug()` and `"{v}"` side by side on the same value with a NaN, because that pair is what a model needs to tell the two apart.

- **Minimalism:**

> Minimalism Phase A: JsonValue gets the DERIVED Debug (variant form), and NO Display. No new rule.
>
> ## Proposal M1 (my pick): derived Debug, nothing else
>
> JsonValue's Debug is what `@derive(Debug)` already gives a sum type (§3.6.1 sum-type table + Container Debug Rendering). The spec only has to say "JsonValue is Debug, by the derive rule". No Display. `json.stringify` / `json.pretty` stay the one way to get JSON text.
>
> ```blink
> import std.json
>
> fn main() {
>     let v = JsonValue.Object(fields: [
>         ("tags", JsonValue.Array(items: [JsonValue.Int(value: 1), JsonValue.Float(value: 1.0), JsonValue.Null])),
>         ("q", JsonValue.Str(value: "say \"hi\"")),
>         ("bad", JsonValue.Float(value: 0.0 / 0.0)),
>     ])
>     print(v.debug())
>     assert_eq(JsonValue.Int(value: 1), JsonValue.Float(value: 1.0))
> }
> ```
>
> Line 1 prints:
> `Object([("tags", Array([Int(1), Float(1.0), Null])), ("q", Str("say \"hi\"")), ("bad", Float(NaN))])`
>
> Single values: `Null` -> `Null`; `Int(value: 1)` -> `Int(1)`; `Float(value: 1.0)` -> `Float(1.0)`; NaN -> `Float(NaN)`; `Str(value: "a\"b")` -> `Str("a\"b")`.
>
> The assert_eq panics and shows left `Int(1)`, right `Float(1.0)` (in the usual §2.20 frame).
>
> `"{v}"` is a compile error (no Display). Write `"{json.stringify(v)}"`.
>
> **Fact 5 (Debug agrees with Eq):** holds. Eq is hand-written (Float Total Ordering), but the Float Text Form maps exactly the values that Eq merges: `0.0`/`-0.0` both give `0.0`, every NaN gives `NaN`. Object compares fields as an ordered list with duplicates, and the derived List render also keeps order and duplicates. Int vs Float differ in both. So `a == b` gives equal debug text. The writer should state this one check in a note or test, not a new rule.
>
> The converse is also good: unequal values never give the same text, so an assert_eq failure never shows two identical sides.
>
> ## Why not JSON text as Debug (the alternative I reject)
>
> - It breaks the uniform rule: every other sum type in Blink renders by the derive table. A special case for one std type is surface area that users and LLMs must learn, and the "compiler-known set is frozen; std uses ordinary impls" decision points to the plain derive.
> - JSON text loses information: `Float(NaN)` and `Null` both become `null`. Fact 5 still holds in the strict direction, but assert_eq can print `left: null, right: null` for a failing test. That is the worst failure message a tool can give.
> - It duplicates `json.stringify`. Two names for one thing.
> - The repo's tests and error messages already write values as `JsonValue.Int(value: 1)`. The variant text `Int(1)` reads as the same thing; `1` does not tell you the variant.
>
> Cost of M1: big Objects give long, noisy text in a failure. Answer: the user who wants JSON text in a message calls `json.pretty(v)` in the `msg` argument. That is an opt-in, not a language feature.
>
> ## Display: no
>
> Display is "user-facing text". For JSON there are two equally good user-facing texts (compact and pretty) and two non-finite-Float policies the user might want. Picking one for `"{v}"` is a choice we do not need to make. YAGNI: no user has asked; `stringify` is one call. Adding Display later is not a breaking change; taking it away is. When in doubt, leave it out.
>
> ## Proposal M0 (fallback): spec says only the trait list
>
> If the panel thinks the derive rule is too implicit, the minimal spec change is one line in the JsonValue trait list: "Eq (as stated), Debug (derived form), Clone; no Hash, no Display" plus the example above. No new prose about rendering.
>
> ## Cross-language
>
> - Rust `serde_json::Value`: Debug is the variant form (`Object {"a": Number(1)}`); Display is JSON text. Rust has Display because `to_string` is its stringify; Blink already has `json.stringify`, so we do not need the second door.
> - Go `encoding/json` has no Stringer on its values; `%v` prints the Go structure. Python `json` returns plain dicts, so it has no separate type to argue over.
>
> Vote preference order: M1 > M0 > anything with JSON-text Debug or a Display impl.

#### Phase C — Final vote

The ballot, word for word:

> Phase C: silent vote on the Debug and Display of JsonValue.
>
> Phase A gave two options for each question, with no other variation, so Phase B (debate) is skipped. Before you vote, read all six Phase A proposals verbatim in this folder: A_sys.md, A_web.md, A_plt.md, A_devops.md, A_aiml.md, A_min.md.
>
> Vote on each question. For each: 1. Vote (option label). 2. Reasoning, 2-4 sentences from your seat. 3. Concern: one sentence on what could go wrong with the option that wins, from your seat. Send to team-lead. Do not message other panelists.
>
> Shared example value (from the proposals):
>
> ```blink
> let v = JsonValue.Object(fields: [
>     ("a", JsonValue.Array(items: [JsonValue.Int(value: 1), JsonValue.Float(value: 1.0)])),
>     ("q", JsonValue.Str(value: "say \"hi\"")),
>     ("n", JsonValue.Null),
>     ("x", JsonValue.Float(value: 0.0 / 0.0)),
> ])
> ```
>
> ## Q1: What does `v.debug()` give (and so what does a failed `assert_eq` print)?
>
> - **D (derived form)**: the text `@derive(Debug)` gives a sum type (§3.6.1). Proposed by Systems, PLT, DevOps, AI/ML, Minimalism.
>   - `v.debug()` gives `Object([("a", Array([Int(1), Float(1.0)])), ("q", Str("say \"hi\"")), ("n", Null), ("x", Float(NaN))])`
>   - `assert_eq(JsonValue.Null, JsonValue.Float(value: 0.0 / 0.0))` fails with left `Null`, right `Float(NaN)`.
> - **J (JSON-shaped text)**: the text `json.stringify` writes, except that a NaN or infinite Float writes `NaN`, `inf` or `-inf`, not `null`. Proposed by Web (W1). (Systems B and AI/ML B list it as a fallback with `, ` and `: ` spacing; Web's W1 uses stringify's spacing.)
>   - `v.debug()` gives `{"a":[1,1.0],"q":"say \"hi\"","n":null,"x":NaN}`
>   - `assert_eq(JsonValue.Null, JsonValue.Float(value: 0.0 / 0.0))` fails with left `null`, right `NaN`.
>
> ## Q2: Does `JsonValue` have `Display`?
>
> - **S (Display = stringify)**: `v.display()` is exactly `json.stringify(v)`. Proposed by Systems, Web, PLT, DevOps, AI/ML.
>   - `"{v}"` gives `{"a":[1,1.0],"q":"say \"hi\"","n":null,"x":null}`
> - **N (no Display)**: `"{v}"` is a compile error; write `"{json.stringify(v)}"`. Proposed by Minimalism (M1; PLT P3 lists it as a fallback).

| Question | Result |
|----------|--------|
| Q1 | D, 6-0 |
| Q2 | S, 5-1 (Minimalism dissent) |

Web voted D against its own Phase A proposal J. The votes follow, word for word.

- **Systems:**

> Systems Phase C vote: Q1 = D, Q2 = S.
>
> Q1: D
> Reasoning: D is a plain derive, so std has no hand-written serializer and Debug follows the same recursive codegen as every other sum type. J needs a second writer that matches stringify except at one value, so the two will drift. J also gives text that looks like JSON but does not parse when it holds a NaN. D shows Null and NaN as different text, and it renders the same way inside Option or List, so the failure text is predictable.
> Concern: A failed assert_eq on a large document prints a long line about twice the size of the JSON, so users will need a structural diff in the test runner (tooling, not spec).
>
> Q2: S
> Reasoning: Display only calls the json.stringify writer that already exists, so there is one JSON text path and no new code or behavior. `"{v}"` in a log line is the common case, and making that a compile error costs users more than it saves. Removing Display later would break code, but the cost of keeping it is near zero, because it gives exactly the bytes stringify gives. I do not accept "both are JSON-like".
> Concern: Someone will use `"{v}"` as a lossless dump and silently lose a NaN or inf to `null`. The spec example must show that loss next to debug().

- **Web/Scripting:**

> Web/Scripting Phase C vote: Q1 = D (I drop my own J), Q2 = S.
>
> Q1: D (derived form)
> Reasoning: I proposed J, but two points in the other proposals changed my mind. First, nesting: `Some(...)` and `Ok(...)` around a JsonValue, or a struct with a JsonValue field, would mix two grammars, such as `Some({"a":1})`. Second, AI/ML's point that text which is almost JSON but fails to parse only when a NaN is present is a trap. A JS dev would hit it by pasting debug output into a JSON tool. With Display = stringify, `"{v}"` and `json.pretty(v)` already give the readable form, so D costs my users one short call, not a lost feature. And `Int(1)` vs `Float(1.0)` names the constructor they have to fix in the test.
> Concern: a failed assert_eq on a large Object prints a long tuple-list line that web devs will not read. The spec examples, and later the test runner, should show `json.pretty(v)` in the `msg` argument as the readable route.
>
> Q2: S (Display = json.stringify)
> Reasoning: `"{v}"` failing to compile on a JSON value is a papercut every web or Python dev hits in the first hour, and the compiler error does not point them to stringify. Compact JSON is the one obvious user-facing text for a JSON value. The NaN-to-null loss is already a stated stringify law, so Display adds no new rule. Minimalism says we can add Display later without breaking anything. That is true, but the 90% case wants it now, and it is one line that calls the existing writer.
> Concern: users will log `"{v}"` while hunting a NaN bug and see `null`, so the spec example should put `debug()` and `"{v}"` side by side on a NaN value.

- **PLT:**

> PLT Phase C vote: Q1 = D, Q2 = S.
>
> ## Q1: D (derived form)
> Reasoning: D obeys fact 5 by construction: Debug is a function of the Eq class, because the Float Text Form merges exactly what Total Ordering merges (0.0/-0.0, every NaN). It is also injective on Eq classes, so a failed assert_eq never shows two equal sides. And it composes: inside Option, List, Result or a user struct, one grammar and one set of Str escapes apply. J also gets the law right (it does through the NaN fix), but it adds a third text grammar that is neither JSON nor the derive form, and it needs a second writer kept in step with stringify by hand.
> Concern: a large nested document gives a long one-line Debug, so the failure message is hard to scan. The right fix is a structural diff in the test runner for every type, not a special Debug for one type.
>
> ## Q2: S (Display = stringify)
> Reasoning: §3.6.1 defines Display as the user-facing text, and the user-facing text of a JSON value is its JSON. Display has no Eq contract, so stringify's lossy NaN/inf → null is sound there, and §3.6.2 already states that loss. Defining Display as exactly `json.stringify(v)` gives one writer with no second definition to drift. I note Minimalism's point that adding Display later is not breaking. But I weigh more the fact that `"{v}"` is the obvious thing to write, and the answer is not in doubt.
> Concern: users may read `"{v}"` in a log as lossless, but a NaN shows there as `null`. The spec example should put a NaN next to `debug()` so the difference is visible.

- **DevOps:**

> DevOps/Tooling Phase C vote: Q1 = D, Q2 = S.
>
> ## Q1: D (derived form)
> Reasoning: Web's J fixes the `null` vs `null` problem, so both options give different text for unequal values. The question is now only which text tools and readers handle better. D uses the one rule that every sum type uses. Hover text, trace value strings, `unwrap` panics and assert_eq all read the same way, and no tool needs a JSON special case. J makes a second JSON-like writer that differs from stringify on exactly one value (NaN/inf). A reader who sees `{"x":NaN}` in a log will think it is JSON, paste it into a parser, and get an error.
> Concern: assert_eq output for a large nested Object is one long line of `Object([("…", …)])` that is hard to scan. The fix is a structural diff in the test runner (a tooling chore for all types). Until that exists, users will complain about the readability that Web predicts.
>
> ## Q2: S (Display = stringify)
> Reasoning: `"{v}"` failing to compile on a JSON value is a papercut that users will hit early, and the compiler error only tells them to call a function they already expected. S adds no new text rule: it is exactly stringify, so one JSON writer stays the only source of JSON text. Minimalism is right that we can add Display later with no break. But the value is clear now, and the cost is one impl.
> Concern: `"{v}"` silently writes a NaN Float as `null` in user-facing text and logs, so a NaN bug looks like a null value. The spec example for Display should show this case so that nobody calls it a bug.

- **AI/ML:**

> AI/ML Phase C vote: Q1 = D, Q2 = S.
>
> Q1: D (derived form)
> Reasoning: One rule covers every std sum type, so a model predicts the text without a lookup. A special case for JsonValue would be a decision point that models get wrong. J looks like JSON but is not valid JSON when it holds a NaN, and almost-JSON is the worst shape for a model: it will pass `v.debug()` to `json.parse` and fail only some of the time. In D, the failure text maps one to one to the constructors (`Int(1)` vs `Float(1.0)`), so a model knows which constructor to fix.
> Concern: On a large nested API response, D gives long tuple-list text, so models and people will put `json.pretty(v)` into the `msg` argument as a habit. The spec example should show that pattern once.
>
> Q2: S (Display = stringify)
> Reasoning: Models trained on serde_json, Python and JS expect `"{v}"` on a JSON value to give JSON text, and N turns that expectation into a compile error on almost every first try. S also gives a clean split that is easy to learn: `debug()` is the structure and `"{v}"` is the JSON, the same split as Rust serde_json. The only loss in S (NaN becomes `null`) is the existing stringify law, so a model has nothing new to learn.
> Concern: A model may treat `"{v}"` as lossless and round-trip a NaN through it without noticing. The spec should show `debug()` and `"{v}"` side by side on one value that holds a NaN.

- **Minimalism *(dissent on Q2)*:**

> Minimalism Phase C vote: Q1 = D, Q2 = N.
>
> ## Q1: D (derived form)
> Reasoning: D adds zero rules. JsonValue renders like every other sum type, so users, tools and LLMs learn nothing new, and std has one JSON writer, not two. J makes a third grammar: it looks like JSON but is not JSON when a NaN is present. The Debug-agrees-with-Eq law holds for D as it is (Float Text Form merges exactly what Eq merges), and D never prints two identical sides for unequal values.
> Concern: when D wins, a failure on a large nested Object prints one long line that is hard to scan, and people will ask for a special JSON Debug. The fix for that is a structural diff in the test runner, which helps all types. Do not change this Debug.
>
> ## Q2: N (no Display)
> Reasoning: the burden of proof is on the addition, and the case for S is convenience, not need. `json.stringify(v)` is one call, and it names the lossy step (NaN/inf become `null`) where the user can see it. Display picks one of two equally good texts (compact vs pretty) and hides that loss behind `"{v}"`. Adding Display later breaks nothing; removing it later does, so wait until a user asks. I grant that S costs little (it calls stringify, so std still has one writer) and has a strong Rust serde_json precedent. If S wins, I accept it.
> Concern: if S wins, `"{v}"` in a log line turns a NaN into `null` with no sign of it, and Display can drift from stringify unless the spec says the two give the same bytes. The spec must say Display is exactly `json.stringify(v)`, with an example that shows NaN become `null`.

### Final Spec

- **Q1 (D, 6-0):** `JsonValue` implements `Debug`. The text is the derived sum-type form of §3.6.1: no type name, no field names, a `Str` quoted and escaped, a `Float` in the Float Text Form. There is no special case.
- **Q2 (S, 5-1, Minimalism dissent):** `JsonValue` implements `Display`. `v.display()` gives exactly the bytes of `json.stringify(v)`, so `"{v}"` is compact JSON, and NaN, `inf` and `-inf` write `null`.
- **Already decided:** `JsonError` is a plain struct, and its `Eq`, `Clone` and `Debug` follow the derive defaults.
- **Not decided:** `Clone` for `JsonValue`. The spec says nothing about it.
- **Writer notes from the panel concerns:** one example shows `v.debug()` and `"{v}"` on a value with a NaN. The spec states that `Display` and `json.stringify` give the same bytes. A failed `assert_eq` shows `Null` against `Float(NaN)` and `Int(1)` against `Float(1.0)`. The `msg` argument of `assert_eq` carries `json.pretty(got)` for a large document. *Debug agrees with Eq* is shown for `Float(0.0)`, `Float(-0.0)` and NaN.
- **Out of scope:** a structural diff in the test runner for a long `Debug` line. It helps every type and is a tooling task, not a spec rule.

The spec text is in §3.6.2, after the `Eq` paragraph of `JsonValue`.
