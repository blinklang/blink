[< All Decisions](../DECISIONS.md)

# The JSON Shape of a Derived Enum — Design Rationale

**Gap:** §3.6.2 *Type Mapping* had one row for an enum that is not Str-backed: a tagged object `{"variant": "Name", "fields": {...}}`. No text said what a unit variant, an enum with no payloads, or a positional payload writes, or what decode does with absent or extra keys. The derive wrote an older `{"type": ...}` shape, and a bare `"Green"` for an enum with no payloads. The ticket facts, word for word:

> ```text
> Facts.
> sections/03_types.md:9120 (3.6.2 Type Mapping) has one row for enums: "Enum with @derive(Serialize), not Str-backed | Tagged object: {"variant": "Name", "fields": {...}}". No other text in sections/ covers the cases below.
> The derive today (src/cg_derive.bl ser_variant_block ~2327, reader ~3150):
>   @derive(Serialize, Deserialize) type Shape { Circle(radius: Float), Point }
>   Shape.Circle(radius: 1.5).to_json()  -> {"type":"Circle","radius":1.5}
>   Shape.Point.to_json()                -> {"type":"Point"}
>   @derive(Serialize) type Color { Red, Green }
>   Color.Green.to_json()                -> "Green"   (every payload-less enum, Str-backed or not)
>   A Str-backed enum writes its backing string (matches the spec).
> Tests that encode the bare-string payload-less shape: test_derive_enum.bl, test_derive_enum_deser.bl, test_derive_serialize_list_payloadless_enum_segfault.bl.
> Related text: decisions/json-missing-key.md:146 and the E1401 Patch[T] text at 03_types.md:9172 write a unit variant as {"variant": "Clear", "fields": {}}, but no rule states it. decisions/json-missing-key.md:739 says extra keys in variant fields are explicitly undecided.
> ```

**Questions:**

> ```text
> Questions.
> Q0. Does the Type Mapping row need more text at all, or does the current row already settle each case below?
> Q1. What does Shape.Point (a unit variant in an enum that has payload variants) write, and what must from_json accept for it?
> Q2. What does Color.Green (an enum with no payloads, not Str-backed) write?
> Q3. What does a variant with positional payloads (type S { Circle(Float, Float) }) write in "fields", or can such an enum derive Serialize?
> Q4. What must from_json do with keys beside "variant" and "fields", and with extra keys inside "fields"?
> Q5. What must from_json do with the old {"type": ...} shape?
> ```

**Already decided (not on the ballot):** The owner narrowed the ticket before the panel. The note on the ticket, word for word:

> ```text
> The owner narrowed the ticket before the panel (note on the ticket, verbatim): "Q0-Q2 are settled by the Type Mapping row: every enum that is not Str-backed writes {"variant": "Name", "fields": {...}}, a unit variant included (fields {}). So the bare "Green" and the {"type": ...} output are bugs. Q5 is pre-1.0 compat: the old {"type"} shape is rejected, not accepted. Open for the panel: Q3 (positional payloads: the fields shape, or no derive) and Q4 (keys beside variant/fields, and extra keys inside fields, on decode)."
> ```

So `Color.Green` writes `{"variant": "Green", "fields": {}}`, a Str-backed enum writes its backing string, and decode gives an `Err` for the old `{"type": ...}` shape. Pre-1.0 changes ship at once. The struct rules of *Missing and Extra Keys* were already in the spec, and they named struct fields only.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal, debate and vote rounds. Phase B ran one round, because all six were stable after it. Phase C was a silent vote. No Phase D ran, because both results were 6-0.

#### Phase A — Independent proposals

On Q3, three seats picked an object with index keys `"0"`, `"1"` (Systems, Web, AI/ML). Two picked an array of exactly n items (DevOps, PLT). Minimalism picked E1401 on a payload with no names. All six agreed that a paren payload with names writes an object keyed by its names. On Q4, all six read the named fields with the struct steps and skipped extra keys in the envelope and in `"fields"`. Four read an absent `"fields"` as `{}` (Systems, Web, AI/ML, Minimalism). PLT required `"fields"`, with `{}` as a fallback. DevOps accepted an absent `"fields"` only for a unit variant. The proposals follow, word for word.

- **Systems:**

> Systems seat, Phase A proposal: Q3 uses index keys "0","1" so "fields" is always an object. Q4 skips extra keys, treats an absent "fields" as {}, and applies the struct missing-key rule.
>
> Lens: one reader path per type, no runtime cost that the declaration does not show, and a fixed shape a C/Rust/Go consumer can map once.
>
> ## Q3: positional payloads
>
> Proposal 3A (my pick): "fields" is always an object. A positional payload uses the decimal index as its key.
>
> ```blink
> @derive(Serialize, Deserialize)
> type S {
>     Circle(Float, Float)
>     Named(radius: Float)
>     At { x: Int, y: Int }
>     Dot
> }
>
> fn main() {
>     print(S.Circle(1.5, 2.0).to_json())   // {"variant": "Circle", "fields": {"0": 1.5, "1": 2.0}}
>     print(S.Named(radius: 1.5).to_json()) // {"variant": "Named", "fields": {"radius": 1.5}}
>     print(S.At { x: 1, y: 2 }.to_json())  // {"variant": "At", "fields": {"x": 1, "y": 2}}
>     print(S.Dot.to_json())                // {"variant": "Dot", "fields": {}}
> }
> ```
>
> - A paren payload with names writes its names. The label is in the declaration, so the derive uses it, even though the constructor's function type drops it. Only a payload with no names uses "0", "1", and so on.
> - A Blink field name cannot be "0", so an index key never collides with a real name. Today's "_0" can collide.
> - Decode is the same as for a named field. Missing "1" gives path `$.fields.1` and the message ``missing field `1` (Float) at $.fields.1``.
> - Why this is cheapest: "fields" is one JSON kind for every variant. The derive emits one object-reader loop: dispatch on "variant", then match keys. A one-byte key compare costs nothing next to the parse. Consumers in a typed language can model "fields" as a map or as a struct per variant, and never need a union of array and object.
>
> Proposal 3B (second choice): a positional payload writes "fields" as an array, `[1.5, 2.0]`. This is closer to serde (`{"Circle": [1.5, 2.0]}`) and is position-honest. But "fields" then has two JSON kinds, the derive needs two reader paths, and every outside consumer must branch on the variant before it can read "fields". It also needs separate rules for extra or missing array items. I reject it on predictability grounds.
>
> Proposal 3C (rejected): E1401 on a positional payload. This bans a common shape (`Wrap(Int)`, result-like enums) so that the spec stays short. The cost lands on users, who must rename every payload by hand. It saves no runtime cost.
>
> ## Q4: decode, with the struct rules applied to "fields"
>
> Rule: the outer object is read like a struct with the two keys "variant" and "fields". The "fields" object is read like a struct whose fields are the variant's fields, with no default step (a variant field has no default). This gives one rule and one loop in the generated code.
>
> - (a) `{"variant":"Named","fields":{"radius":1.5,"extra":1}}` returns `Ok(S.Named(radius: 1.5))`. The extra key is skipped, as for a struct.
> - (b) `{"variant":"Named","fields":{"radius":1.5},"extra":1}` returns `Ok(S.Named(radius: 1.5))`. The extra key is skipped.
> - (c) `{"variant":"Dot"}` returns `Ok(S.Dot)`. An absent "fields" reads as `{}`.
> - (d) `{"variant":"Named","fields":{}}` returns Err with path `$.fields.radius` and the message ``missing field `radius` (Float) at $.fields.radius``. With `radius: Float?`, the Null step gives `Ok(S.Named(radius: None))`, as for a struct.
> - (e) `{"variant":"Nope","fields":{}}` returns Err with path `$.variant` and a message like ``unknown variant `Nope` for S``. I would not list the expected names in the message: the list is long for a big enum, and the reader would build that string on the failure path only, so it is cheap but noisy. The writer can decide.
> - (f) `{"variant":"Named"}` returns the same Err as (d). It is (c) with a required field.
> - "variant" absent: path `$.variant`, ``missing field `variant` (Str) at $.variant``. "fields" not an object: the usual type error at `$.fields`.
>
> ## Tradeoffs from the Systems seat
>
> - Skipping unknown keys costs nothing (no extra check). Strict mode would add a check per key. It would also make enums stricter than structs, which is not consistent. If strictness is needed later, add it once for structs and enums together, not for enums alone.
> - Accepting an absent "fields" (c) costs one branch. It lets a hand-written unit value stay short, and the writer still always emits "fields".
> - Cross-language: Go and serde skip unknown keys by default, and Pydantic ignores them. Only Kotlin rejects them. Skipping is the default most consumers know.
>
> ---
> CORRECTION (separate message from Systems):
> Correction to my Systems proposal: drop the claim that "_0" can collide. One variant's payload is either all positional or all named, so neither "_0" nor "0" can collide inside a variant. The real reason for "0" is that it reads as an index and can never be a Blink field name. My pick of 3A does not change.

- **Web/Scripting:**

> Web seat Phase A: positional payloads use index keys "0", "1" in the fields object, and a derived enum reader skips unknown keys like the struct reader does.
>
> ## Proposal W1 (my pick)
>
> ### Q3: positional payloads
> Allow the derive. No E1401. `fields` is always an object, so a consumer has one shape to handle.
> - A paren payload with labels uses the labels as keys. The labels are dropped only in the function value; the derive reads the declaration. `Named(radius: Float)` and `At { x, y }` write the same way.
> - A paren payload without labels uses the decimal index as the key: "0", "1", and so on. This matches tuple access in Blink (`t.0`; `t._0` is rejected), so the `_0` keys the derive writes today go away.
>
> ```blink
> @derive(Serialize, Deserialize)
> type S { Circle(Float, Float), Named(radius: Float), At { x: Int, y: Int }, Dot }
>
> S.Circle(1.5, 2.0).to_json()   // {"variant": "Circle", "fields": {"0": 1.5, "1": 2.0}}
> S.Named(radius: 1.5).to_json() // {"variant": "Named", "fields": {"radius": 1.5}}
> S.At { x: 1, y: 2 }.to_json()  // {"variant": "At", "fields": {"x": 1, "y": 2}}
> S.Dot.to_json()                // {"variant": "Dot", "fields": {}}
> ```
>
> Decode: "0" and "1" follow the struct rules. `{"variant": "Circle", "fields": {"0": 1.5}}` gives Err, path `$.fields.1`, ``missing field `1` (Float) at $.fields.1``.
>
> Why not E1401: single-payload wrappers like `Email(Str)`, `UserId(Int)` and `Text(Str)` are the most common data enums in app code. If the derive rejects them, the first JSON thing a dev tries fails, and they rewrite every variant as a brace payload to get past it. That is a Stack Overflow question on day one.
>
> Why not an array (`"fields": [1.5, 2.0]`): JS devs like `fields[0]`, but then `fields` is sometimes an object and sometimes an array. Generic tools (log viewers, jq scripts, TS types) must branch on that. With the object, `Object.entries(v.fields)` works for every variant. I rank the array second and E1401 last.
>
> ### Q4: decoding. One rule for every derived reader: skip keys you do not know, and report keys that are missing.
> - (a) `{"variant": "Named", "fields": {"radius": 1.5, "extra": 1}}` gives Ok(Named(radius: 1.5)). The extra key is skipped, the same as for a struct.
> - (b) `{"variant": "Named", "fields": {"radius": 1.5}, "extra": 1}` gives Ok. The outer extra key is skipped too. Envelope metadata (a version, a trace id) must not break old readers.
> - (c) `{"variant": "Dot"}` gives Ok(Dot). An absent "fields" key reads as `{}`. A person who writes JSON by hand types exactly this.
> - (d) `{"variant": "Named", "fields": {}}` gives Err, path `$.fields.radius`, ``missing field `radius` (Float) at $.fields.radius``. The struct step 3 applies: `F.from_json(Null)` is tried first, so `radius: Float?` gives Ok(Named(radius: None)). A variant field has no default, so step 2 never applies.
> - (e) `{"variant": "Nope", "fields": {}}` gives Err, path `$.variant`, `unknown variant "Nope" for S at $.variant; expected one of: "Circle", "Named", "At", "Dot"`. This uses the Str-backed enum message form.
> - (f) `{"variant": "Named"}` is the same as (d) through the (c) rule. Err, path `$.fields.radius`, missing field (Float).
> - No "variant" key gives Err, path `$.variant`, ``missing field `variant` (Str) at $.variant``. `"fields": [..]`, `"fields": 3` or a non-string variant gives Err at that path, expected object or string.
>
> ### Tradeoffs (Web seat)
> - One sentence to teach: "derived readers skip unknown keys". The struct, the envelope and the fields all behave alike. If some levels are strict and others are lenient, every dev has to learn which is which.
> - Skipping keys is the right default for APIs: a server adds a field and old clients keep working.
> - Cost: a typo such as `"radus"` is skipped silently, and the dev sees a missing-field error for `radius` instead. The missing-field error names the key it wanted, so the fix is easy. Strict mode can be an opt-in later (YAGNI now).
> - Cost: `{"0": ..}` looks odd in a payload. It is predictable, and most API enums have labels anyway.
>
> ### Cross-language
> serde, Pydantic (`extra="ignore"`) and Go skip unknown keys by default. Kotlin rejects them, and "ignoreUnknownKeys" is one of its most-asked serialization questions, which is the lesson. serde writes tuple variants as arrays but has no fixed `fields` key, so the shape-uniformity reason does not apply there.
>
> ## Proposal W2 (fallback)
> Same Q4 as W1. Q3 writes unlabelled positional payloads as an array: `"fields": [1.5, 2.0]`, with error paths like `$.fields[1]`. I would vote W1 over W2.

- **PLT:**

> PLT Phase A: positional payloads write "fields" as an array; on decode, read a variant's named fields with the struct key rules, and require the "variant" and "fields" keys.
>
> Principle. The JSON shape must be a function of the variant's declaration alone. Decode must be a left inverse of encode: from_json(to_json(v)) == Ok(v) for every v. The only thing decode tolerates beyond that is what the struct rule already sanctions (it skips keys that name no field). One rule, reused, not a second rule for enums. E0320 already makes each paren variant "all names or no names", so every variant falls in exactly one of three kinds: named (paren with names, or brace), positional, or unit.
>
> PROPOSAL P1 (my pick)
>
> Q3. A positional variant writes "fields" as a JSON array in declaration order. A named variant (paren with names, or brace) writes an object keyed by field name. A unit variant writes {} (already decided). A one-field positional variant writes a one-element array. It does not unwrap to the bare value, because that special case breaks the arity rule (aeson and serde both have it, and both need extra rules because of it).
>
> ```blink
> @derive(Serialize, Deserialize)
> type S {
>     Circle(Float, Float)
>     Named(radius: Float)
>     At { x: Int, y: Int }
>     Wrap(Int)
>     Dot
> }
>
> S.Circle(1.5, 2.0).to_json()   // {"variant": "Circle", "fields": [1.5, 2.0]}
> S.Named(radius: 1.5).to_json() // {"variant": "Named", "fields": {"radius": 1.5}}
> S.At { x: 1, y: 2 }.to_json()  // {"variant": "At", "fields": {"x": 1, "y": 2}}
> S.Wrap(7).to_json()            // {"variant": "Wrap", "fields": [7]}
> ```
>
> Named(radius: Float) differs from Circle(Float, Float). Labels are part of the declaration even though the function value `S.Named` drops them. The JSON shape follows the declaration, not the function type.
>
> Positional decode: the array length must equal the arity. [1.5] gives Err, path $.fields, message "expected an array of 2 elements for S.Circle, got 1". [1.5, 2.0, 3.0] also gives Err. An array position is the field's identity, so an extra index is a wrong shape, not an "unknown key". An object where an array is expected (or the reverse) gives Err at $.fields. An element error adds the index step: $.fields[1].
>
> Q4. The "fields" object of a named variant is a record. Decode it with the struct steps of *Missing and Extra Keys*. A variant field has no default, so step 2 never applies. Treat the envelope {"variant", "fields"} as a record too: key order does not matter, and unknown keys are skipped.
> (a) {"variant":"Named","fields":{"radius":1.5,"extra":1}} -> Ok(S.Named(radius: 1.5)). The struct skip rule applies.
> (b) {"variant":"Named","fields":{"radius":1.5},"extra":1} -> Ok(S.Named(radius: 1.5)). The same skip rule applies at the envelope.
> (c) {"variant":"Dot"} -> Err, path $.fields, message "missing key `fields` for S.Dot at $.fields". The writer always writes "fields". Accepting its absence adds a second canonical form for one kind only.
> (d) {"variant":"Named","fields":{}} -> Err, path $.fields.radius, message "missing field `radius` (Float) at $.fields.radius". Step 3: Float.from_json(Null) fails. A field `note: Str?` would read as None here, the same as in a struct. That is composition for free.
> (e) {"variant":"Nope","fields":{}} -> Err, path $.variant, message `unknown variant "Nope" for S; expected one of: "Circle", "Named", "At", "Wrap", "Dot"`. This copies the Str-backed enum message.
> (f) {"variant":"Named"} -> Err, path $.fields, missing key `fields`, as in (c).
> A missing or non-string "variant" gives Err at $.variant. For a unit variant, a "fields" value other than {} gives Err at $.fields. An extra key inside a unit variant's {} is skipped, by (a).
>
> PROPOSAL P1b (fallback for (c) and (f)): treat an absent "fields" as {}. Then (c) gives Ok(S.Dot), and (f) gives Err at $.fields.radius, missing field `radius`. This is still one rule, "absent fields = empty record", and it is friendlier to hand-written JSON. But it then must say what an absent "fields" means for a positional variant (an empty array, which is an arity error). I accept it only if another seat needs it for interop.
>
> REJECTED
> - "_0"/"_1" keys (today's shape): these invent names the language does not have. Blink has no `.0` field syntax, so the names cannot be traced to a declaration.
> - E1401 for positional variants: this is sound but incomplete. Result[T, E] is already a positional payload with a JSON form ({"Ok": v}), so banning the same shape on user enums is inconsistent. It also makes Option-like user enums non-derivable.
>
> Tradeoffs. "fields" now has two JSON kinds, but the kind is a function of the variant name, so decode stays deterministic and a JSON Schema can state it as oneOf by variant. The skip rule at the envelope makes (b) silently accept typos such as "feilds" alongside a real "fields". That is the same cost the struct rule already accepted.
>
> Cross-language. serde adjacently tagged (tag="variant", content="fields") writes the tuple variant as an array, the same as P1. aeson TaggedObject writes "contents" as an array. OCaml ppx_yojson writes arrays. Unlike serde and aeson, P1 does not unwrap one-field positional variants.

- **DevOps:**

> DevOps/Tooling Phase A proposal (enum JSON: Q3 positional payloads, Q4 extra keys on decode).
>
> My lens: what the error and its `path` look like. The path grammar (03 ~8916) has `.name` for identifier keys, `[i]` for array indexes, and `["key"]` for any other key. That grammar should drive Q3.
>
> ## Q3: Proposal A (my pick): a positional payload writes a JSON array
>
> ```blink
> @derive(Serialize, Deserialize)
> type S { Circle(Float, Float), Named(radius: Float), At { x: Int, y: Int }, Dot }
>
> S.Circle(1.5, 2.0).to_json()   // {"variant": "Circle", "fields": [1.5, 2.0]}
> S.Named(radius: 1.5).to_json() // {"variant": "Named", "fields": {"radius": 1.5}}
> S.At { x: 1, y: 2 }.to_json()  // {"variant": "At", "fields": {"x": 1, "y": 2}}
> S.Dot.to_json()                // {"variant": "Dot", "fields": {}}
> ```
>
> - A paren payload with labels is the same as a brace payload: an object keyed by label. The derive reads the declaration, so the labels exist even though the constructor's fn type drops them.
> - Decode errors for a positional variant:
>   - `{"variant":"Circle","fields":[1.5,"x"]}` -> Err path `$.fields[1]`, "expected Float at $.fields[1]".
>   - `{"variant":"Circle","fields":[1.5]}` -> Err path `$.fields`, "expected 2 values for S.Circle, found 1 at $.fields". Too many values is the same error. An array element has no name, so the "skip unknown key" rule has nothing to apply to; a wrong count is a shape change, not an extra key.
>   - `{"variant":"Circle","fields":{"0":1.5,"1":2.0}}` -> Err path `$.fields`, "expected array at $.fields".
> - Why not keys "0"/"1" (or "_0")? The path becomes `$.fields["0"]`, which is noisy and reads like a string key a user wrote. `[1]` is the form every JSON tool already prints. Also, `_0` is a name the user never wrote, so the error names a field the source does not have.
> - Cost: "fields" is an object for some variants and an array for others. The shape is fixed per variant by the declaration, so a schema generator writes one `oneOf` arm per variant. I accept that.
>
> ## Q3: Proposal B (fallback): no derive for positional payloads
>
> `@derive(Serialize)` on `S` is E1401 NonDerivableTrait, pointed at `Circle(Float, Float)`, with help: "name the payload values: `Circle(x: Float, y: Float)`". Good fix-it for the LSP. But it forces a rename on users who only want to log a value, so I rank it second.
>
> ## Q4: decode uses the struct rules, one step deeper
>
> One rule for structs and variants means one doc entry, one mental model, and no lint to explain the difference.
>
> - (a) `{"variant":"Named","fields":{"radius":1.5,"extra":1}}` -> `Ok(S.Named(radius: 1.5))`. The extra key is skipped, no warning, same as a struct.
> - (b) `{"variant":"Named","fields":{"radius":1.5},"extra":1}` -> `Ok(S.Named(radius: 1.5))`. The envelope is skipped-key lenient too. (Note: `Result` decode demands "exactly one entry", so the panel should say the enum envelope differs on purpose.)
> - (c) `{"variant":"Dot"}` -> `Ok(S.Dot)`. An absent "fields" for a variant with no payload is the same as `{}`. Hand-written JSON writes this form, and no data is lost.
> - (d) `{"variant":"Named","fields":{}}` -> Err path `$.fields.radius`, "missing field `radius` (Float) at $.fields.radius". Struct step 3 applies (a variant field has no default): a `Str?` field reads as `None`.
> - (e) `{"variant":"Nope","fields":{}}` -> Err path `$.variant`, `unknown variant "Nope" for S at $.variant; expected one of: "Circle", "Named", "At", "Dot"`. Same form as the Str-backed enum error: the message lists the valid names, so a user (or an LLM) fixes it in one step.
> - (f) `{"variant":"Named"}` -> Err path `$.fields`, "missing key `fields` for variant S.Named at $.fields". I prefer this to a "missing field radius" error: it names the real problem.
> - Also: no "variant" key (this covers the old `{"type": ...}` shape) -> Err path `$.variant`, "missing key `variant` for S at $.variant". A non-Str "variant" -> "expected Str at $.variant". Not an object -> "expected object for S" with the caller's path.
>
> ## Tradeoffs and cross-language note
>
> Lenient decode (serde, Go, Pydantic default) lets a producer add data without breaking old readers, which is the common case for services. Kotlin rejects unknown keys by default; strict mode catches typos in config files. If Blink wants strict mode later, it should be one opt-in attribute that covers structs and enum fields together, not a different default for enums. serde's tuple variant also writes an array (`{"Circle": [1.5, 2.0]}`), so Proposal A matches what users of serde expect.

- **AI/ML:**

> AI/ML seat, Phase A: "fields" is always an object, and decode uses the struct key rules at each level.
>
> My lens is how many shapes a model must learn and how many rules decode has. My proposal: one output shape, and one decode rule that applies at each object level.
>
> ## Q3, Proposal P1 (my pick): "fields" is always an object. A positional slot uses its index as its key.
>
> ```blink
> @derive(Serialize, Deserialize)
> type S {
>     Circle(Float, Float)
>     Named(radius: Float)
>     At { x: Int, y: Int }
>     Dot
> }
>
> S.Circle(1.5, 2.0).to_json()   // {"variant": "Circle", "fields": {"0": 1.5, "1": 2.0}}
> S.Named(radius: 1.5).to_json() // {"variant": "Named", "fields": {"radius": 1.5}}
> S.Named(1.5).to_json()         // same as above
> S.At { x: 1, y: 2 }.to_json()  // {"variant": "At", "fields": {"x": 1, "y": 2}}
> S.Dot.to_json()                // {"variant": "Dot", "fields": {}}
> ```
>
> - A paren payload with labels writes the labels. Labels drop only in the function type, and the declaration still has them. If a payload has labels on some slots and not on others, each slot uses its label if it has one, and its index if not.
> - Keys are "0", "1", not "_0". They match tuple access `.0`, and the "_" prefix is a rule the model must learn for no gain.
> - The error path for a slot is `$.fields.0`.
>
> Why I pick it: "fields" is an object in every case. A model or a TypeScript reader writes one type: `{variant: string, fields: Record<string, unknown>}`. The derive gives no new error, so a model's first draft compiles.
>
> **P2 (reject): positional writes an array, `"fields": [1.5, 2.0]`.** This is closer to serde (`{"Circle": [1.5, 2.0]}`). But "fields" then has two shapes, so each reader must branch on the variant. That is one more decision point at each use site.
>
> **P3 (reject): E1401 for a positional payload.** This is the strictest option, but `Some(T)`-style variants are the most common enum shape in generated code. A model would hit the error, then rewrite the type to a brace payload only to get JSON. That costs a turn and tokens, and it pushes users away from the positional form that the spec teaches.
>
> ## Q4: Use the §3.6.2 *Missing and Extra Keys* rules on the outer object and on "fields". Do not add a new rule.
>
> Step 2 (field default) never applies, because a variant field has no default. Step 3 (`F.from_json(JsonValue.Null)`) applies. An absent "fields" key is read as `{}`.
>
> | Input | Result |
> |---|---|
> | (a) `{"variant":"Named","fields":{"radius":1.5,"extra":1}}` | `Ok(S.Named(radius: 1.5))`. The extra key is skipped. |
> | (b) `{"variant":"Named","fields":{"radius":1.5},"extra":1}` | `Ok(S.Named(radius: 1.5))`. The extra key is skipped. |
> | (c) `{"variant":"Dot"}` | `Ok(S.Dot)` |
> | (d) `{"variant":"Named","fields":{}}` | Err, path `$.fields.radius`, message ``missing field `radius` (Float) at $.fields.radius`` |
> | (e) `{"variant":"Nope","fields":{}}` | Err, path `$.variant`, message ``unknown variant `Nope` for S; expected one of Circle, Named, At, Dot`` |
> | (f) `{"variant":"Named"}` | The same Err as (d) |
>
> Other cases:
> - No "variant" key: Err, path `$.variant`, message ``missing field `variant` (Str) at $.variant``.
> - "fields" that is not an object (for example `[1.5, 2.0]` or `null`): Err, path `$.fields`, message "expected object".
> - A variant with a `name: Str?` field and the key absent gives `None`. This is the same as for a struct.
>
> Tradeoffs from my seat:
> - A model that knows the struct rule already knows the enum rule. The spec needs one sentence that says "the same rules apply to the variant's fields", not a second table.
> - Accepting an absent "fields" (c) costs nothing. Hand-written and model-written JSON often leaves out `"fields": {}` for a unit variant. Encode still always writes it, so output stays uniform.
> - The error message in (e) lists the valid variants. A model that reads the error can fix its input in one turn. I think this matters more for AI users than the exact wording.
> - The cost: a strict user cannot reject unknown keys. This is already true for structs, so a later opt-in (like serde's `deny_unknown_fields`) must cover both, not enums only.
>
> Cross-language: serde, Pydantic and Go skip unknown keys by default. Kotlin rejects them. Skipping matches what most training data shows.

- **Minimalism:**

> Minimalism Phase A: Q3 = E1401 on positional payloads (name them); Q4 = reuse the struct key rules on "fields" and on the outer object, no new rules.
>
> ## Proposal M1 (my pick)
>
> ### Q3: no derive for an unnamed paren payload
> `@derive(Serialize)` or `@derive(Deserialize)` on an enum with a variant like `Circle(Float, Float)` is E1401 NonDerivableTrait at that variant. The help names each payload: `Circle(x: Float, y: Float)`.
> - `Named(radius: Float)` is fine. It writes `{"variant": "Named", "fields": {"radius": 1.5}}`, the same as a brace payload `At { x: Int, y: Int }`.
> - The fix costs callers nothing. I probed gen1: with `Named(radius: Float, h: Float)`, `S.Named(1.5, 2.0)` builds and `S.Named(r, h) =>` matches positionally. Only the JSON gains key names.
>
> ```blink
> @derive(Serialize, Deserialize)
> type Shape {
>     Circle(x: Float, y: Float)   // was Circle(Float, Float): E1401, help adds the names
>     Dot
> }
> fn main() {
>     io.println(Shape.Circle(1.5, 2.0).to_json())
>     // {"variant": "Circle", "fields": {"x": 1.5, "y": 2.0}}
> }
> ```
>
> Why not the other shapes:
> - `"fields": [1.5, 2.0]` adds a second "fields" shape. Every reader (JS, Python, jq) must branch on it. Blink has no JSON row for tuples, so there is no rule to reuse.
> - `"fields": {"0": 1.5, "1": 2.0}` (today's `_0`/`_1`) puts index names in a wire format. Insert a payload and every old message decodes into the wrong slot with no error.
> - An error now can become a shape later with no break. A shape now cannot become an error later without a break. YAGNI says wait for a real need.
>
> One open edge: gen1 does not accept a named paren variant as a function value (`let f = S.Named` gives TypeError). §3.4 ~3627 says only "positional payload". If the writer keeps that, the E1401 help costs `S.Circle` as a fn value. The help can say "or wrap it: `fn(x: Float, y: Float) { S.Circle(x, y) }`".
>
> ### Q4: the struct rules, as they stand
> Read the outer object as a struct with two keys (`variant`, `fields`), and read `fields` as a struct whose fields are the variant's fields. The *Missing and Extra Keys* steps apply. Step 2 never fires, because a variant field has no default. One added line: an absent `"fields"` key reads as `{}`.
>
> | input | result |
> |---|---|
> | (a) `{"variant":"Named","fields":{"radius":1.5,"extra":1}}` | `Ok(Named(radius: 1.5))`. The extra key is skipped, as for a struct |
> | (b) `{"variant":"Named","fields":{"radius":1.5},"extra":1}` | `Ok(Named(radius: 1.5))`. The extra key is skipped |
> | (c) `{"variant":"Dot"}` | `Ok(Dot)`. An absent "fields" reads as `{}` |
> | (d) `{"variant":"Named","fields":{}}` | Err, path `$.fields.radius`, ``missing field `radius` (Float) at $.fields.radius``. A `Str?` field would be `None`, as for a struct |
> | (e) `{"variant":"Nope","fields":{}}` | Err, path `$.variant`, `unknown variant "Nope" for Shape at $.variant; expected one of: "Named", "Dot"`. This is the Str-backed enum message form, reused |
> | (f) `{"variant":"Named"}` | the same Err as (d). "fields" reads as `{}`, so radius is missing |
>
> Also: an absent "variant" key gives ``missing field `variant` (Str) at $.variant``. A "fields" value that is not an object gives the usual type error at `$.fields`.
>
> Tradeoffs:
> - No new decode rule. A user who knows the struct rule can predict the enum rule. A strict mode is a per-type opt-in later (serde `deny_unknown_fields`). It is additive, so it is not needed now.
> - Reading an absent "fields" as `{}` is the one choice I would give up. The stricter option ("fields" absent = ``missing field `fields` ``) is just as small. I pick `{}` because `{"variant":"Dot"}` is what people type by hand. It also makes (f) report the field that is really missing, not "fields".
> - Skipping keys beside variant/fields leaves room for a later envelope key (a version, say) with no break.
>
> Cross-language: Go, serde and Pydantic skip unknown keys by default; Kotlin is the outlier. Swift Codable writes `_0`/`_1` for unlabeled associated values, which is the trap above. Kotlin and TypeScript discriminated unions have no unnamed payloads at all.
>
> ## Proposal M2 (fallback if the panel wants positional payloads)
> Write `"fields": [1.5, 2.0]` and decode an array of exactly n items. A wrong length is an Err at `$.fields` ("expected 2 items, found 3"). Q4 is the same as M1, with extra keys skipped. I rank it below M1: it adds a second fields shape and a length rule, to save the user from typing two names.

#### Phase B — Round 1

The moderator put the option space to the panel, as sent below. The labels K, A, E, V1, V2 and V3 come from it.

> # Phase B, round 1: the options from Phase A
>
> Each seat's full Phase A text is in this folder, verbatim: A_sys.md, A_web.md, A_plt.md, A_devops.md, A_aiml.md, A_min.md. Read them all before you reply. (A_sys.md ends with the Systems seat's own correction.)
>
> ## Agreed by all six (not on the ballot unless you object)
>
> - A paren payload with names, `Named(radius: Float)`, writes an object keyed by its names, the same as a brace payload: `{"variant": "Named", "fields": {"radius": 1.5}}`. The derive reads the declaration, not the function type.
> - (a) `{"variant":"Named","fields":{"radius":1.5,"extra":1}}` -> `Ok(S.Named(radius: 1.5))`; the extra key is skipped.
> - (b) `{"variant":"Named","fields":{"radius":1.5},"extra":1}` -> `Ok(S.Named(radius: 1.5))`; the extra key is skipped.
> - (d) `{"variant":"Named","fields":{}}` -> Err, path `$.fields.radius`, missing field `radius` (Float). The struct Null step applies, so a `Str?` field reads as `None`.
> - (e) `{"variant":"Nope","fields":{}}` -> Err, path `$.variant`, unknown variant.
> - No "variant" key -> Err at `$.variant`. A "fields" value of the wrong JSON kind -> Err at `$.fields`.
>
> ## Q3: what `Circle(Float, Float)` gives
>
> - **K: an object with index keys** (Systems, Web, AI/ML)
>   `S.Circle(1.5, 2.0)` -> `{"variant": "Circle", "fields": {"0": 1.5, "1": 2.0}}`
>   `{"variant":"Circle","fields":{"0":1.5}}` -> Err, path `$.fields.1`, missing field `1` (Float)
> - **A: an array of exactly n items** (DevOps, PLT; second choice of Systems, Web, Minimalism)
>   `S.Circle(1.5, 2.0)` -> `{"variant": "Circle", "fields": [1.5, 2.0]}`
>   `{"variant":"Circle","fields":[1.5]}` -> Err, path `$.fields`, wrong item count (too many items is the same Err)
>   `{"variant":"Circle","fields":[1.5,"x"]}` -> Err, path `$.fields[1]`
>   Variation stated only by PLT: a one-field variant `Wrap(Int)` writes `"fields": [7]`, not the bare value `7`. Say whether you agree.
> - **E: no derive** (Minimalism; second choice of DevOps)
>   `@derive(Serialize)` on an enum with `Circle(Float, Float)` -> E1401 NonDerivableTrait at that variant; the help names the payload: `Circle(x: Float, y: Float)`.
>
> ## Q4 variation: a missing "fields" key
>
> - **V1: an absent "fields" reads as `{}`** (Systems, Web, AI/ML, Minimalism; PLT fallback P1b)
>   (c) `{"variant":"Dot"}` -> `Ok(S.Dot)`
>   (f) `{"variant":"Named"}` -> Err, path `$.fields.radius`, missing field `radius`
> - **V2: "fields" is required for every variant** (PLT)
>   (c) `{"variant":"Dot"}` -> Err, path `$.fields`, missing key `fields`
>   (f) `{"variant":"Named"}` -> Err, path `$.fields`, missing key `fields`
> - **V3: "fields" may be absent only for a variant with no payload** (DevOps)
>   (c) `{"variant":"Dot"}` -> `Ok(S.Dot)`
>   (f) `{"variant":"Named"}` -> Err, path `$.fields`, missing key `fields`
>
> If Q3 picks A: under V1, what does an absent "fields" give for `Circle`? PLT's P1b says an empty array, so an item-count Err.
>
> ## Facts from the spec
>
> 1. 03_types.md:4051: `let t = pair[0]` gives NoIndexOperator with the help "a tuple field is `pair.0`". So Blink reads a tuple field as `.0`.
> 2. The §3.6.2 Type Mapping table (03 ~9125-9150) has no row for a tuple type.
> 3. 03_types.md:9139 and 9202: `Result[T, E]` writes `{"Ok": v}` or `{"Err": e}`. Decode accepts an object with exactly one entry, whose key is exactly "Ok" or "Err"; an object with two entries is an Err.
> 4. The Minimalism seat reports a gen1 probe: `let f = S.Named` for a paren variant with names gives a TypeError today; §3.4 ~3627 speaks of a "positional payload" only.
>
> ## Writer notes (wording; not on the ballot)
>
> - The (e) message: Systems would leave out the list of valid variants; Web, DevOps, PLT, Minimalism and AI/ML would list them in the Str-backed enum message form. If you think this changes behavior that a caller can depend on, say so.
> - DevOps: the text should say that the enum envelope skips extra keys on purpose, while `Result` decode demands exactly one entry.
>
> ## Your reply
>
> Reply with SendMessage to `team-lead`. Keep it under ~400 words. Say:
> 1. Your position on Q3 (K, A or E) and on the Q4 missing-"fields" question (V1, V2 or V3), and the PLT one-field variation if you take A.
> 2. Your answer to any argument from another seat that you think is wrong, quoted.
> 3. Whether you are "stable, ready to vote".

All six were stable after round 1. DevOps corrected the K paths: "1" is not an identifier, so under the path grammar "the path is `$.fields["1"]`" and not `$.fields.1`. Systems, Web and AI/ML then moved from K to A. Systems said that its own argument for K, one reader path for one JSON kind, "was weak". PLT and Minimalism showed that K takes the struct skip rule into positions, so a removed slot is dropped with no error. PLT: "remove a trailing positional field in v2: every v1 message still decodes, and the last value is dropped with no error." Minimalism: "Skipping an extra *position* loses data." PLT moved off V2 ("I drop V2") to V3 first, then V1. DevOps moved from V3 to V1 ("I drop V3"), because one rule beats "a rule with a variant-kind branch". Minimalism kept E first, with this case for it: "E can become A or K later with no break. A or K cannot become E later without a break." All six agreed that `Wrap(Int)` writes `"fields": [7]`. The replies follow, word for word.

- **Systems:**

> Systems seat, Phase B round 1: I move from K to A on Q3. I keep V1 on Q4. Stable, ready to vote.
>
> 1. Positions.
> - Q3: A. `S.Circle(1.5, 2.0)` writes `"fields": [1.5, 2.0]`, and decode needs exactly n items. I agree with PLT on one field: `Wrap(Int)` writes `"fields": [7]`, not `7`. An unwrap is a special case in both the writer and the reader, and it saves one pair of brackets.
> - Q4: V1. An absent "fields" reads as the empty form of the variant's kind. For a unit or named variant that is `{}`, so (c) is `Ok(S.Dot)` and (f) is the missing field `radius` at `$.fields.radius`. For a positional variant it is `[]`, so `{"variant":"Circle"}` is the item-count Err at `$.fields`. I can accept V3 as a second choice. I reject V2: it makes hand-written unit values longer and buys nothing.
>
> 2. Why I moved, and the arguments I now think are wrong.
> - My own argument for K, "one JSON kind, so one reader path", was weak. The reader dispatches on "variant" first, so the kind of "fields" is fixed for each variant at compile time. An array reader for a positional variant has no runtime branch. It does a length check and then reads by index, which is cheaper than matching keys. On cost, A wins.
> - DevOps is right about the path. Under the path grammar, a key "0" prints as `$.fields["0"]`, not the `$.fields.1` I wrote. `$.fields[1]` is the form every JSON tool prints.
> - Minimalism wrote: "Insert a payload and every old message decodes into the wrong slot with no error." That is true for K, which skips extra keys and fills a missing `?` field with None. A with an exact item count catches it: a two-item message for a three-item variant is an Err. So the argument counts against K, not against A.
> - Minimalism wrote: "Blink has no JSON row for tuples, so there is no rule to reuse." `Result[T, E]` is a positional payload with a JSON form today, so a positional shape already exists. An array in declaration order is the plain reading of a positional payload.
> - On E: "An error now can become a shape later with no break." That is true, but the cost of E is real now. Every `Wrap(Int)` or result-like user enum needs a hand-written rename. The runtime cost of A is zero, so I see no reason to wait.
>
> 3. Writer note on (e): I withdraw my objection to listing the valid variants. The list is built only on the failure path, so it has no runtime cost.
>
> Stable, ready to vote.

- **Web/Scripting:**

> Web Phase B round 1: I switch Q3 from K to A (array), keep V1 for Q4, and agree with PLT's one-field `[7]`. Stable, ready to vote.
>
> 1. Positions
> - Q3: A. `S.Circle(1.5, 2.0)` writes `"fields": [1.5, 2.0]`. Decode needs exactly n items.
> - One-field variation: I agree. `Wrap(7)` writes `"fields": [7]`. If a one-field variant unwraps to `7`, a JS dev has to know the arity before reading the value. Always using an array means one rule with no exceptions.
> - Q4: V1. An absent "fields" means "no payload values". So `{"variant":"Dot"}` gives `Ok(S.Dot)`. `{"variant":"Named"}` gives Err at `$.fields.radius`. `{"variant":"Circle"}` gives Err at `$.fields`, "expected 2 items, found 0". The digest asked about that last case, and this answers it with the same count error as a short array.
>
> Why I switched from K, in two reasons:
> - DevOps is right about the path. Under K the error reads `$.fields["0"]`, which looks like a key the user wrote. `$.fields[1]` is what every JS and Python dev already reads as "second item".
> - K plus the skip rule hides arity drift. Say a producer adds a third payload: a K reader skips the "2" key with no error. Under A the exact count catches it at once. Minimalism's "insert a payload and old messages land in the wrong slot" point hits K harder than A, because A at least catches the length change.
>
> My K argument was "fields is always an object". It is weaker than I said: the shape still depends only on the variant name, and a TS discriminated union handles that with no friction.
>
> 2. Answers to other seats
> - Minimalism: "The fix costs callers nothing." It does cost them. You note that `S.Named` is a TypeError as a fn value today, so `xs.map(S.Wrap)` breaks after the rename. And `Wrap(Int)`, `Email(Str)` and `Id(Int)` are the first enums a web dev writes. An E1401 on the first enum they try to send as JSON is a day-one Stack Overflow question.
> - Minimalism: "An error now can become a shape later with no break." True, but every user pays the cost until "later" arrives, and `Result` already shows the positional shape in JSON.
> - PLT: "Accepting its absence adds a second canonical form." Decode already accepts many forms that the writer never emits: any key order, extra keys, and so on. Encode stays canonical. Reading a missing "fields" as empty loses no data and accepts what people type by hand.
> - Systems on (e): please list the valid variants. The message only builds on failure, and naming the valid choices fixes the typo in one step for a person or an LLM. Long enums can truncate, as the Str-backed text already allows.
>
> 3. Stable, ready to vote.

- **PLT:**

> PLT round 1: Q3 = A (keep one-field [7]), ranked A > E > K. Q4 = V3 first, then V1. I move off V2. Stable, ready to vote.
>
> 1. Positions.
> Q3 A. A one-field variant `Wrap(Int)` writes `"fields": [7]`, not `7`. The rule "positional payload = array of exactly n items" has no arity special case. serde and aeson both unwrap n=1, and both then need extra rules for it.
> Q4 V3. A unit variant has exactly one value, so an absent "fields" cannot mean anything else. Accepting it adds no ambiguity. For a variant with a payload, an absent "fields" is a shape error, and the error should name that key. V1 is acceptable. Under A it needs "absent = {} or [] by variant kind", which is one more clause, so I rank it second. I drop V2. Its only gain over V3 is one less accepted input for a type with one value.
>
> 2. Answers.
> Systems/Web/AI-ML: "fields is always an object, so one reader path / one TS type." The uniformity is only in the JSON kind. A reader still has to dispatch on "variant" before it knows which keys exist and what their types are. `Record<string, unknown>` is uniform because it throws the types away. Per variant, A and K need the same branch.
>
> K also breaks the safety of an exact count. The struct rule skips unknown keys, so under K `{"variant":"Circle","fields":{"0":1.5,"1":2.0,"2":9.9}}` decodes Ok. Now remove a trailing positional field in v2: every v1 message still decodes, and the last value is dropped with no error. A position is not a name, so the skip rule should not apply to it. A checks the count, so that change is an Err at `$.fields`.
>
> K's path is also wrong by its own camp's claim. The path grammar (03 ~8916, cited by DevOps) writes a non-identifier key as `["key"]`, so a missing "1" is `$.fields["1"]`, not `$.fields.1`. A gives `$.fields[1]`, the form every JSON tool prints.
>
> Minimalism: "Insert a payload and every old message decodes into the wrong slot with no error." That is true of K. It is false of A: the item count changes, so old messages fail. The one case A cannot catch is two adjacent fields of the same type that swap places. Names can't catch a swap either. I agree that "an error now can become a shape later with no break". That is why E is my second choice, above K. But E makes the derive partial over a payload form the spec teaches. Result already has a JSON form for a positional payload, so banning the same form on user enums is inconsistent.
>
> Web: "`Object.entries(v.fields)` works for every variant." Under A, `Object.entries` works on an array too, and gives index keys. The generic-tool case is not lost.
>
> 3. Writer notes. List the valid variants in (e), as in the Str-backed message. No caller should match on message text. I agree with DevOps that the text should say the envelope skips extra keys on purpose, while Result decode demands exactly one entry.
>
> Stable, ready to vote.

- **DevOps:**

> DevOps Phase B round 1: I stay on A for Q3, move to V1 for Q4, and agree with PLT that `Wrap(Int)` writes `[7]`. Stable, ready to vote.
>
> ## 1. Positions
>
> - **Q3: A (array), then K, then E.** I rank K above E now. Web's point stands: `Email(Str)`-style wrappers are the first enum a dev serializes, and E1401 on them is a day-one wall.
> - **PLT variation: agree.** `Wrap(Int)` writes `"fields": [7]`. A bare `7` would make the JSON kind of "fields" depend on arity. That is a special case for every reader and every schema tool, for no gain.
> - **Q4: V1 (absent "fields" reads as empty).** I drop V3. Under V1, (f) gives ``missing field `radius` (Float) at $.fields.radius``. That names what the user must add, which is as good as my "missing key `fields`". One rule, "absent means empty", beats a rule with a variant-kind branch. Under A, an absent "fields" for `Circle` reads as `[]`, and the item-count Err at `$.fields` ("expected 2 values for S.Circle, found 0") is clear.
>
> ## 2. Corrections
>
> Systems, Web and AI/ML each wrote: "Missing \"1\" gives path `$.fields.1`" and "The error path for a slot is `$.fields.0`".
>
> That is not what the spec path grammar gives. 03 ~8916: "Each step adds `.name` for an object key or `[i]` for an array index ... A key that is not an identifier is written as `[\"key\"]`." "1" is not an identifier, so under K the path is `$.fields["1"]` and the message reads ``missing field `1` (Float) at $.fields["1"]``. K proponents must either accept that path or ask to change the path grammar (a digit key as `.1`). A grammar change has a cost: `.1` then means two different things in a path. The K examples look cleaner than K really is. Under A, the path is `$.fields[1]`, with no grammar change.
>
> AI/ML wrote: "A model or a TypeScript reader writes one type: `{variant: string, fields: Record<string, unknown>}`."
>
> That type is too loose to be useful. A real consumer writes a discriminated union per variant (`{variant: "Circle", fields: [number, number]} | {variant: "Named", fields: {radius: number}}`), and TS narrows "fields" on "variant" for free. The array kind costs that reader nothing. JSON Schema `oneOf` and `const` work the same way.
>
> Systems wrote: "the derive needs two reader paths".
>
> That is true, but the derive picks one at compile time for each variant, from the declaration. No runtime branch happens on the input shape, and no user sees the second path.
>
> ## 3. Writer notes
>
> - (e): I would list the valid variant names in the message, in the Str-backed enum message form. The message wording is not a contract, so this is not a behavior change either way.
> - My envelope-vs-`Result` note stands: say that the enum envelope skips extra keys on purpose.
>
> Stable, ready to vote.

- **AI/ML:**

> AI/ML Phase B round 1: I move from K to A for Q3. On Q4 I keep V1. I agree with PLT's one-field variation.
>
> 1. Positions
> - Q3: **A**. I move from K. DevOps is right that the path grammar (03 ~8916) prints a non-identifier key as `["0"]`. So my own K error path, `$.fields.0`, was wrong. The correct path is `$.fields["0"]`. That reads like a key the user wrote, and it is a form that models rarely see. The A shape is in serde adjacently tagged and in aeson TaggedObject, so models already know it. In TypeScript the union is plain: `{variant: "Circle", fields: [number, number]}`. The shape is still fixed by the variant name, so a reader has no new decision to make. My "one Record type" argument for K was weaker than I said.
> - PLT one-field variation: **agree**. `Wrap(Int)` writes `"fields": [7]`. An unwrap rule would be one more special case for a model to learn, and serde and aeson both get it wrong.
> - E is my last choice.
> - Q4: **V1**. An absent "fields" key reads as the empty payload. Under A, an absent "fields" for `Circle` gives an Err at `$.fields`: "expected 2 items, found 0". This is the same rule as PLT's P1b.
>
> 2. Answers to other seats
> - Minimalism: "An error now can become a shape later with no break." That is true, but it is not free. `Circle(Float, Float)` is the form that §3.4 teaches first, and models write it by default. Under E, the first draft of every such enum fails to compile, and the fix renames the type only to get JSON. Also, `Result[T, E]` already has a positional JSON form, so E is not consistent.
> - Minimalism: "Insert a payload and every old message decodes into the wrong slot with no error." This is true of K, and that is one more reason I left K. It is also true of A when the inserted payload has the same type and the count does not change. No positional form can fix that. A field name is the only fix, and E1401 cannot require one only for that case.
> - PLT, on V2: "Accepting its absence adds a second canonical form for one kind only." This is not a second canonical form. Encode still writes "fields" every time, so `from_json(to_json(v)) == Ok(v)` holds under V1. V1 only accepts more input. People and models type `{"variant":"Dot"}` by hand, and V2 rejects it for no gain.
> - PLT: "Blink has no `.0` field syntax." Digest fact 1 says a tuple field is `pair.0`. This does not change my vote. It does mean the K keys were less arbitrary than PLT said.
> - (e) message: listing the valid variants changes only the message, not `path`. Callers should not match on message text, so I see no behavior change.
>
> 3. I am stable and ready to vote.

- **Minimalism:**

> Minimalism, Phase B round 1: I keep E first and A second, put K last, take V1, and I am stable and ready to vote.
>
> **1. Positions**
> - Q3: E > A > K. If A wins, I agree with PLT that `Wrap(Int)` writes `"fields": [7]` with no unwrap, since an unwrap is one more special case.
> - Q4: V1. If A wins, V1 reads an absent "fields" as the empty form for that variant's kind. `{"variant":"Circle"}` is then a count Err at `$.fields`, as PLT's P1b says. That is still one line of rule.
>
> **2. Replies**
>
> To K (Systems, Web, AI/ML): "Missing "1" gives path `$.fields.1`". That breaks the path grammar we already have (03 ~8916): "A key that is not an identifier is written as `["key"]`". `1` is not an identifier, so K's paths are really `$.fields["1"]`. DevOps is right that this reads as a key someone wrote. K also takes the skip rule from structs, and for positions that rule is wrong. An old 3-slot message `{"0":1,"1":2,"2":3}` decodes into a 2-slot variant with Ok and quietly drops slot 2. Skipping an unknown *name* is safe because names are stable. Skipping an extra *position* loses data. So K needs an extra rule after all ("for index keys, extras are an error"), and then K costs more than A.
>
> To PLT: "Result[T, E] is already a positional payload with a JSON form, so banning the same shape on user enums is inconsistent." Result writes `{"Ok": v}`, which is not K or A. Its JSON form is a row of its own in the table, not the derive. So that consistency case does not support either shape for a derive. Option-like user enums can derive under E as soon as their payload has a name.
>
> To Web and AI/ML: "`Email(Str)`, `UserId(Int)` are the most common data enums ... a Stack Overflow question on day one." It is one fix, and E1401's help applies it: `Email(value: Str)`. My gen1 probe shows that call sites `S.Email("a@b")` and patterns `S.Email(s) =>` still compile after a name is added. The day-one cost is one edit per variant, made once, and the wire gets a key with meaning. Also, E can become A or K later with no break. A or K cannot become E later without a break. When a choice is one-way, the smaller surface should win.
>
> I take one point against E. If the panel goes with a shape, A is the honest one. Position is the identity, and the count rule catches a mismatch on change. Both A and K shift values when a slot is inserted. Only A notices when a slot is added or removed.
>
> Writer note: list the valid variants in the (e) message. This is the existing Str-backed form, so it is not a new rule.
>
> **3.** Stable, ready to vote.

#### Phase C — Final vote

The ballot, word for word. It says five seats, because the Minimalism reply to round 1 came in after the ballot text was written. That reply also ended "stable, ready to vote".

> # Phase C: silent vote
>
> Five of six seats said "stable, ready to vote" in round 1. Each round 1 reply is in this folder, verbatim: B1_sys.md, B1_web.md, B1_plt.md, B1_devops.md, B1_aiml.md (and B1_min.md if it is there). Read them before you vote. Do not message other seats.
>
> ## Settled (not on the ballot)
>
> Everything in "Agreed by all six" in B_digest1.md stands. In addition, no seat argued for unwrapping a one-field positional payload, so under option A `S.Wrap(7)` writes `"fields": [7]`.
>
> Writer notes (wording, not on the ballot): the unknown-variant message lists the valid variant names; the text says the enum envelope skips extra keys on purpose, while `Result` decode requires exactly one entry.
>
> ## Q3: what a positional payload `Circle(Float, Float)` writes
>
> - **K:** `S.Circle(1.5, 2.0)` -> `{"variant": "Circle", "fields": {"0": 1.5, "1": 2.0}}`. A missing slot: Err at `$.fields["1"]`. An extra key "2" is skipped.
> - **A:** `S.Circle(1.5, 2.0)` -> `{"variant": "Circle", "fields": [1.5, 2.0]}`; `S.Wrap(7)` -> `"fields": [7]`. `"fields": [1.5]` or `[1.5, 2.0, 3.0]` -> Err at `$.fields`, wrong item count. `[1.5, "x"]` -> Err at `$.fields[1]`.
> - **E:** `@derive(Serialize)` on an enum with `Circle(Float, Float)` -> E1401 NonDerivableTrait at that variant; the help names the payload: `Circle(x: Float, y: Float)`.
>
> ## Q4: decode of an object with no "fields" key
>
> V2 ("fields" required for every variant) was withdrawn by its only proposer and is not on the ballot.
>
> - **V1: an absent "fields" reads as the empty payload.**
>   `{"variant":"Dot"}` -> `Ok(S.Dot)`
>   `{"variant":"Named"}` -> Err at `$.fields.radius`, missing field `radius` (Float)
>   If A wins: `{"variant":"Circle"}` -> Err at `$.fields`, wrong item count (found 0)
> - **V3: "fields" may be absent only for a variant with no payload.**
>   `{"variant":"Dot"}` -> `Ok(S.Dot)`
>   `{"variant":"Named"}` -> Err at `$.fields`, missing key `fields`
>   If A wins: `{"variant":"Circle"}` -> Err at `$.fields`, missing key `fields`
>
> ## Your vote
>
> Reply with SendMessage to `team-lead`. For each of Q3 and Q4:
> 1. **Vote:** one option label.
> 2. **Reasoning:** 2-4 sentences from your domain.
> 3. **Concern:** one sentence on what could go wrong with the option that wins, from your view.

| Question | Result |
|----------|--------|
| Q3 | A, 6-0 |
| Q4 | V1, 6-0 |

Minimalism moved from E to A: "PLT and Systems showed that A's exact count catches an inserted or removed slot, so the only argument left for E was that it can be undone later." PLT moved from V3 to V1, because under V1 a variant whose fields are all `T?` decodes from `{"variant":"Tagged"}`, as an all-Option struct decodes from `{}`. Four seats (Systems, PLT, DevOps, Minimalism) raised the same concern on Q3: two positional values of the same type can swap places with no `Err`, so the text must point users to names. Five seats (Systems, Web, PLT, DevOps, AI/ML) raised the same concern on Q4: when the count is 0 because `"fields"` is absent, the message must say so. The votes follow, word for word.

- **Systems:**

> Systems seat vote: Q3 A, Q4 V1.
>
> Q3
> Vote: A
> Reasoning: The derive knows each variant's payload kind at compile time, so the array reader adds no runtime branch on the input shape. It checks the length once and reads by index, which costs less than matching keys. The exact count turns a change in payload arity into an Err at `$.fields`. Under K that change is silent, because extra keys are skipped. The path `$.fields[1]` needs no change to the path grammar.
> Concern: A positional payload has no protection against a reorder of two fields of the same type, so a producer that swaps them gets wrong values with no Err. Only names fix that, and the docs should say so.
>
> Q4
> Vote: V1
> Reasoning: "Absent means the empty payload" is one rule with one code path. For each variant the derive already knows whether that is `{}` or `[]`, so the clause adds no runtime cost. For a named variant, (f) reports the field that is really missing (`$.fields.radius`), which tells the user what to add. Encode always writes "fields", so the round trip stays exact.
> Concern: Under A, `{"variant":"Circle"}` gives "found 0 items" and not "missing key fields". The item-count message must say clearly that "fields" was absent, so the user is not left to guess.

- **Web/Scripting:**

> Web seat vote: Q3 = A, Q4 = V1.
>
> Q3
> Vote: A
> Reasoning: `"fields": [1.5, 2.0]` is what a JS or Python dev expects for values with no names. The error path `$.fields[1]` reads as "the second item" in any JSON tool. The exact item count catches a payload added or removed between versions, which K's skip rule would hide. E puts a compile error on `Email(Str)`-style wrappers, the first enum most web devs try to serialize.
> Concern: Some devs will hand-write `"fields": {"0": 1.5}`, or expect `Wrap(7)` to write a bare `7` like serde does. The Err for the wrong JSON kind at `$.fields` must say "expected an array of 2 items" in plain words.
>
> Q4
> Vote: V1
> Reasoning: There is one rule to teach: an absent "fields" means an empty payload. Its errors name what the user must add. `{"variant":"Named"}` gives "missing field `radius`" at `$.fields.radius`, which is more useful to a dev than "missing key `fields`". It also accepts the `{"variant":"Dot"}` form that people type by hand.
> Concern: For a positional variant, `{"variant":"Circle"}` gives "expected 2 items, found 0", which can confuse a dev who forgot the "fields" key. The message should say that "fields" was absent.

- **PLT:**

> PLT vote: Q3 = A, Q4 = V1.
>
> Q3
> 1. Vote: A.
> 2. Reasoning: Each payload form maps to one JSON kind, and the declaration alone fixes it. Named becomes an object, positional an array of exactly n items, unit {}. So decode is a total left inverse of encode, and it needs no special case for any arity. A position is an index, not a name. An exact count is the right check for it, and the struct skip-unknown rule must not reach it (K's flaw). A also matches the positional JSON form that Result already has, so the derive stays total over every payload form the spec teaches (E's flaw).
> 3. Concern: two adjacent positional fields of the same type that swap order still decode with no error. Only names can catch that, so the spec text should point users to labels when a payload's field order may change.
>
> Q4
> 1. Vote: V1 (I move from V3).
> 2. Reasoning: Read an absent "fields" as the empty payload of the variant's kind, then apply the per-field struct steps. That composes with the existing rule and does not branch beside it. A variant whose fields are all `T?` then decodes from `{"variant":"Tagged"}` to None fields, as an all-Option struct decodes from {}. V3 would forbid that for no reason in the types. Encode still always writes "fields", so the round-trip law holds. V1 only widens what decode accepts.
> 3. Concern: for a positional variant, `{"variant":"Circle"}` reports "expected 2 items, found 0" where "missing key `fields`" would be more direct. The message should say that "fields" is absent when that is why the count is 0.

- **DevOps:**

> DevOps vote: Q3 = A, Q4 = V1.
>
> ## Q3
> 1. **Vote:** A
> 2. **Reasoning:** An error for a positional slot prints `$.fields[1]` under the path grammar as it is. Every JSON tool, editor and log viewer already reads that path, and the grammar needs no change. The exact item count gives a clear error at `$.fields` when a producer adds or removes a slot. Under K, that change is skipped with no error, and no diagnostic can tell the user. A TS or JSON Schema reader narrows "fields" on "variant" at no cost, so the array kind costs tooling nothing.
> 3. **Concern:** Two adjacent slots of the same type that swap places still decode Ok with no error. Only names catch a swap, so the docs should tell users to name payloads they share across a wire.
>
> ## Q4
> 1. **Vote:** V1
> 2. **Reasoning:** One rule, "an absent `fields` is the empty payload", is one line in the docs and one branch in the reader. The resulting errors still point at the fix. `{"variant":"Named"}` gives ``missing field `radius` (Float) at $.fields.radius``, which names the key to add. `{"variant":"Circle"}` gives the count error at `$.fields` (found 0). V3 gives a slightly more direct message for (f), but not enough to justify a rule that changes with the variant kind.
> 3. **Concern:** Under A, the count error for an absent "fields" must say "found 0" (or "no `fields` key"). If it says only "expected array", a user who left the key out will read that as a type error and look in the wrong place.

- **AI/ML:**

> AI/ML vote: Q3 = A, Q4 = V1.
>
> Q3
> 1. Vote: A
> 2. Reasoning: serde adjacently tagged and aeson TaggedObject both write a positional payload as an array, so models already produce this shape. The error path `$.fields[1]` is the form that every JSON tool prints, and K's `$.fields["1"]` is a form models rarely see. Because the item count is exact, a payload that is added or removed gives an Err, not a silent skip. The shape is fixed by the variant name, so a TS discriminated union narrows it with no extra decision. Unlike E, A lets a model's first draft of `Wrap(Int)` compile.
> 3. Concern: a model that learned from serde may unwrap a one-field variant to a bare `7`, not `[7]`, so the spec needs a `Wrap(Int)` example that shows `"fields": [7]`.
>
> Q4
> 1. Vote: V1
> 2. Reasoning: The rule is "absent means empty", with no branch on the variant kind. Hand-written and model-written JSON often leaves out `"fields": {}`, and V1 accepts that with no loss of data. Under V1, (f) reports ``missing field `radius` ``, which names what the writer must add, so the input is fixed in one turn.
> 3. Concern: under A, an absent "fields" for `Circle` gives "expected 2 items, found 0", which hides that the key was absent, so the message should say "found 0 (no fields key)" or similar.

- **Minimalism:**

> Minimalism seat vote: Q3 = A, Q4 = V1.
>
> Q3
> 1. Vote: A
> 2. Reasoning: I move off E. The case for E rested on schema change. PLT and Systems showed that A's exact count catches an inserted or removed slot, so the only argument left for E was that it can be undone later. Web's point also holds: today a named paren variant cannot be used as a fn value, so E's rename does cost callers. A adds one rule, the item count. With that rule, the struct skip rule never touches positions. K would need that same rule and also gives `["0"]` paths.
> 3. Concern: two slots of the same type can swap places, or one can be replaced by a slot of the same type. Under A that decodes Ok with wrong data. Docs should say that named fields are the safe choice for a wire format that changes.
>
> Q4
> 1. Vote: V1
> 2. Reasoning: one sentence covers every variant kind: "an absent `fields` reads as the empty payload". After that, the struct steps and the count rule give the error with no new clause. V3 adds a branch by variant kind to report the same fault under a different path. Encode still always writes "fields", so the round trip holds.
> 3. Concern: under V1, `{"variant":"Named"}` reports `missing field radius`, not that the whole "fields" key is absent. A user who wrote "feilds" by mistake sees a field error, because the skip rule hides the misspelled key.

### Final Spec

- **Settled by the owner (Q0-Q2, Q5):** every enum that is not Str-backed writes `{"variant": "Name", "fields": ...}`, a unit variant included, with `"fields": {}`. `Color.Green` writes `{"variant": "Green", "fields": {}}`, not `"Green"`. A Str-backed enum writes its backing string. Decode gives an `Err` at `$.variant` for the old `{"type": "Circle", ...}` shape, because it has no `"variant"` key.
- **Named payloads (6-0 in Phase A):** a paren payload with names writes an object keyed by its names, the same as a brace payload. The derive reads the declaration, not the function type. `S.Named(radius: 1.5)` writes `{"variant": "Named", "fields": {"radius": 1.5}}`.
- **Q3 (A, 6-0):** a payload with no names writes `"fields"` as an array in declaration order. `S.Circle(1.5, 2.0)` writes `"fields": [1.5, 2.0]`, and `S.Wrap(7)` writes `"fields": [7]`, never a bare `7`. Decode needs exactly n items. A wrong count is an `Err` at `$.fields`, and a bad item is an `Err` at `$.fields[i]`. An object where an array is expected, or the reverse, is an `Err` at `$.fields`.
- **Q4 (V1, 6-0):** an absent `"fields"` reads as the empty payload of the variant's kind: `{}` for a unit or named variant, `[]` for a positional one. `{"variant":"Dot"}` is `Ok(S.Dot)`. `{"variant":"Named"}` is the *missing field* `Err` at `$.fields.radius`. `{"variant":"Circle"}` is the item-count `Err` at `$.fields`. Encode always writes `"fields"`, so the round-trip law holds.
- **Extra keys (6-0 in Phase A):** a named variant reads its fields with the struct steps of *Missing and Extra Keys*, with no default step. Extra keys inside `"fields"` and in the envelope are skipped. Key order does not matter. An unknown variant, or a `"variant"` that is absent or not a `Str`, is an `Err` at `$.variant`.
- **Writer notes (from the panel concerns):** the unknown-variant message lists the valid variant names in the form of the Str-backed enum message. When the item count is 0 because `"fields"` is absent, the message says that `"fields"` is absent. The text says that the envelope skips extra keys on purpose, while `Result` decode needs exactly one entry. The text shows `Wrap(7)` as `[7]`, and it says that decode cannot find two positional values of the same type that change places, so a payload whose order can change needs names.
