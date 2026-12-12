[< All Decisions](../DECISIONS.md)

# Clone for Standard Library Types — Design Rationale

The question: which std types are `Clone`? The [Clone field bound](derive-clone-field-bound.md) decision made a type `Clone` only when each field type is `Clone`, and said every built-in type in v1 is `Clone`. It did not cover std types. Most std types (`Ordering`, `Errno`, `FsError`, `ProcessError`, `JsonValue`, `Monotonic`, `Child`, `TcpConn`, ...) had no `@derive(Clone)`, so programs like these were refused, and only std could fix them:

```blink
@derive(Clone)
type R { o: Ordering }            // E1401: `Ordering` is not `Clone`

fn main() {
    let a = [1.cmp(2)].clone()     // E0306: `List[Ordering]` is `Clone` only if `Ordering` is `Clone`
}
```

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds.

#### Phase A — Independent proposals

All six wanted a spec change, one general rule rather than a per-type list, and `Monotonic` to be `Clone`. They split on handle types (`Child`, `TcpConn`, `Stmt`): Systems, PLT, DevOps and AI/ML made them `Clone`; Web/Scripting and Minimalism kept them out.

- **Systems:** **What the hardware sees.** Under the derive-only decision, `x.clone()` compiles to the same thing as `let y = x`. `Ordering` is a C enum, so its copy is one register move. `Monotonic` is `{ nanos: Int }`, so its copy is one word. `Child`, `Stmt` and the Tcp/Unix types are GC box pointers, so a bind copy already aliases the same fd or pid. A clone costs nothing beyond a bind, and it does nothing beyond a bind. If a type refuses `Clone`, that buys no resource safety, because `let y = x` already gives the same alias. All it removes is generic code: `[1.cmp(2)].clone()`, `dup(fs.read(p))`, and `T: Clone` containers. In this design `Clone` marks a value that a bind copy reproduces in full. It does not grant a capability.

- **Web/Scripting:** I'm the Web/Scripting panelist. My pick is Proposal A: every plain std value type is Clone, Monotonic included, and handle and resource types stay out.

- **PLT:** **What Clone means today.** After derive-only Clone, `clone()` is a bind copy. In substructural terms, Clone says "this type admits contraction" (a value may be used twice). Every Blink type admits contraction today, and an unbounded type parameter does too. I ran this on gen1:

- **DevOps:** **Q0: yes, change the spec.** Refusing these types protects nothing. `let y = x` already copies every one of them, and `clone()` does no more work than a bind.

  Every `pub` std type derives `Clone` when each of its fields is Clone. This covers Ordering, ConversionError, Errno, FsError, FsOp, FileKind, FileInfo, ProcessError, JsonValue, NetError, DBError, Version, the Toml* types, and the others. A std type that is not Clone must appear in one spec table that gives the reason ("resource", "linear"). The help text for E1401 and E0306 then quotes that reason, not "only that package can derive".

- **AI/ML:** **What decides it.** Clone is derive-only, and a clone is the same value as `let y = x`. So refusing Clone on a std type protects nothing: the bind copy still works for every type in the brief. The only effect of a refusal is that generic code (`T: Clone`, `@derive(Clone)` over a field, `.clone()`) fails on it. An LLM cannot know which std types are refused unless it memorizes a list of about 40 names. Every name on that list is a decision point, and each one is a likely E1401 or E0306 in generated code. The user cannot fix that error.

- **Minimalism:** **Rule:** every std type derives Clone where its fields allow it. There are two exclusions:
- `opaque` types that wrap a runtime resource
- `@runtime` handle types Those keep "not Clone" until the resource-type decision states their status, as the field-bound decision already says. Monotonic is opaque but it is a reading, not a resource, so it is Clone (see Q2).

#### Phase B — Debate highlights

Web/Scripting and Minimalism moved to H-all (every std type is `Clone`, handles included) in round 1. All six then marked "stable, ready to vote".

- **Web/Scripting:** Web, Phase B round 1: I move from H-values to H-all. I agree with all the matched points.

  **H: H-all.** sys, plt, aiml and devops convinced me. My Phase A worry was that `conn.clone()` reads to a JS dev like a second socket. But that applies equally to `ch.clone()` on `Channel[T]`, which is already Clone and aliases. H-values also brings back the exact friction this ticket exists to fix: `@derive(Clone) type Pool { conn: TcpConn }` fails, and the user can fix it only by dropping the derive or writing `let y = x` by hand. That is the Ordering bug moved onto handles. The rule a JS or Python dev can state in five minutes is "every std type is Clone; clone is a bind". My H-values rule needs a definition of "handle", and std authors will argue about that line for every new type. The right fix for my DX worry is docs and diagnostics, not a refusal. Both TS objects and Python objects alias on assignment, and devs cope fine.

  **V2:** One addition: the std docs for each handle type should say "clone shares the handle, it does not open a new one". That one line answers the Stack Overflow question I worried about in Phase A, and it costs no rule.

  **V3: Agree with plt and sys.** A type may refuse Clone only if it also refuses `let y = x`. Clone that does less than a bind is incoherent: the user can always copy, just not through the trait. That incoherence is the whole bug in this ticket. Tying the two makes the future linear-type decision own both at once.

- **Minimalism:** min Phase B round 1: I move from H-values to H-all; V1 Clone; V2 no table now; V3 yes.

  **H: H-all.** My own Phase A premise defeats my Phase A exclusion. I wrote that `clone()` equals `let y = x`, so refusing Clone "protects nothing". That is equally true of TcpConn and Child: `let c2 = conn` already aliases the socket, so `conn.clone()` refused (web A, min A) blocks nothing that the bind allows. plt P1 and sys S1 are right: an exclusion with no matching bind restriction is a rule with no effect. It is also inconsistent with the built-ins. `Handle[T]` and `Channel[T]` are already Clone, so a std handle that is not Clone would be the odd one out. H-all is also the smaller rule: "every std type is Clone", with no exclusion list. web's `Pool { conn: TcpConn }` E1401 forces the user to drop `@derive(Clone)` and do the same aliasing by hand. That is friction, not safety.

  **V2: reject the table for now.** devops wants a spec table of non-Clone std types with reasons, but under H-all that table is empty. An empty spec table is YAGNI. The reason belongs on the opting-out type's own declaration when one exists (aiml 1), and E1401/E0306 help can quote it then. Today the "only that package can derive" help never fires for a std type, so there is nothing to reword. sys's conformance test with an empty "not Clone" list is fine; it is implementation, not spec.

- **Systems:** To min: "not Clone until the resource-type decision." Deferral has a cost today. The field bound is transitive, so `type Job { name: Str, child: Child }` can never be `@derive(Clone)`. The same holds for every user record that holds a Child, and for each `List[Job].clone()`. The user cannot fix any of it.

  If someone wants a real second socket or child, the cure is a named method, `conn.dup() -> Result[TcpConn, NetError]` (a dup(2) syscall, it can fail, it has a cost). It must not be `clone()`. That keeps `clone()` equal to a bind, so `clone()` never does more work than a bind.

- **PLT:** - **To Min ("until the resource-type decision"):** I grant the caution point: adding Clone later breaks nothing, and removing it breaks code. But see V3. A real resource decision has to restrict `let y = x` as well, or it is not a resource rule. That restriction breaks every program that binds a handle twice, which is far more code than `.clone()` calls. Holding Clone back now spares no future break. It only adds E1401 and E0306 errors today that users cannot fix and that we expect to remove.

  **V1, row slots:** Clone with no condition on the row. They store fn values, fn types are Clone, and a row variable is not a stored value, so it gets no bound, the same as a phantom parameter.

- **DevOps:** **V2: keep my table, and merge it with sys S1 and aiml 1.** One source of data, either a spec table or a marker on the declaration, that is empty today. The std gate reads it, E1401/E0306 help quotes its reason, and LSP hover shows it. I do not care which form it takes, as long as one machine-readable source feeds all three.

- **AI/ML:** **H: H-all.** Reply to web A and min A. H-values says "a copy would share one socket", but that is already true. `let c2 = child` compiles under every option (digest, Fact), and it aliases the same handle. Refusing `.clone()` blocks the generic path only. It does not block the alias. The user gets E0306, follows the help (`let y = x`), and ends up with the same shared socket. So the refusal adds a decision point and no safety.

#### Phase C — Final vote

- **Q0: Does the spec change? (Y)** (6-0)
  - **Systems:** Y — `clone()` compiles to the same copy as `let y = x`, so a refusal prevents no work and no aliasing. It only rejects generic code that the user cannot fix. Refusing a prelude type (`Ordering`) behind a `T: Clone` bound costs real code and saves nothing. Concern: unless a std-side gate enforces the rule, the next new std error type will silently miss its derive, and we will be here again.
  - **Web/Scripting:** Y — Under the current refusal, a user can copy a value but can't clone it, and the only fix is to change std. That error teaches nothing, and it will become a recurring Stack Overflow question. Clone equals bind, so making these types Clone costs nothing. Concern: Someone reads "Clone" as a deep copy and expects mutations not to be shared. Docs must keep saying that clone is a bind.
  - **PLT:** Y — After derive-only Clone, Clone is a pure marker for "admits contraction", and every v1 type admits contraction (an unbounded `fn twice[T](x: T) -> (T, T) { let y = x; (x, y) }` compiles on gen1). Refusing the marker on std types is sound but has no meaning. It is also the one refusal users cannot fix. Concern: The CHANGELOG line could call this a "fix" instead of a spec change, and readers would miss that `T: Clone` now admits every std type.
  - **DevOps:** Y — The E0306/E1401 we emit today for std types has help text that gives no action ("only that package can derive"). A diagnostic with no fix is a toolchain bug. `let y = x` already copies these values, so the refusal protects nothing. Concern: A std type added later without `@derive(Clone)` brings back the dead-end diagnostic unless the std gate ships with this change.
  - **AI/ML:** Y — Clone is the same as a bind copy, so the refusal adds no safety. It only adds an error that the user cannot fix. Models will write `.clone()` on an `Ordering` or a `Result[_, FsError]` all the time, and each refusal is a failed generation. Concern: The std gate could slip, and a new std type would ship without `@derive(Clone)`, which brings back the error class.
  - **Minimalism:** Y — Today the refusal blocks working code, and the user cannot fix it. Because clone equals bind, the refusal also buys no safety. A language that refuses `.clone()` on its own prelude `Ordering` is not small, only broken. Concern: the change goes out as a CHANGELOG note while users still read the E1401 "only that package" help as meaning std is broken.

- **Q1: Which std types are `Clone`? (H-all: every std type, handles and row-slot types included)** (6-0)
  - **Systems:** H-all — a Blink handle is a GC box pointer, so both bind and clone copy one word and alias the same fd or pid. Making handles "not Clone" removes only the spelling `clone()`, not the alias. It also spreads through the field bound to every user record that holds a Child or TcpConn. `Channel[T]` and `Handle[T]` are already Clone on these terms. A real second resource belongs in a named, fallible method such as `conn.dup()`, never in `clone()`. Concern: users who come from Rust may read `conn.clone()` as an fd dup, so the spec and the method docs for handle types must say plainly that a clone is the same resource.
  - **Web/Scripting:** H-all — "Every std type is Clone" is a rule a JS or Python dev learns in five minutes. H-values needs a definition of "handle" that users and std authors will argue over. H-values also brings back this ticket's bug for handles: `@derive(Clone) type Pool { conn: TcpConn }` fails, and the user cannot fix it. `Channel[T]` already clones by aliasing, so H-all is consistent with what ships. Concern: A dev reads `conn.clone()` as opening a second socket. Each handle type's docs (and E-help where relevant) must say that a clone shares the handle.
  - **PLT:** H-all — A marker is principled only when one inductive rule decides it for every constructor. Under H-all the rule is the field bound plus "every v1 type is a base case", with the fewest bounds for generics (none for a row variable or a phantom parameter). H-values adds a base case decided by std's judgment ("is this a resource?"), and that judgment has no typing content, because the bind copies the handle anyway. H-values also makes a std wrapper not Clone while the built-in handle inside it is Clone. Concern: The writer could state the fewest-bounds fixed point loosely, so an implementation might put a bound on the row slot of `Route[! _]` or `Cleanup[! _]`, or on a phantom parameter.
  - **DevOps:** H-all — clone() is the bind copy, so under H-values the only correct help for `child.clone()` is "use `let y = x`". That refuses an operation and then offers the same operation under another name. H-all also gives LSP hover one true answer for every std type, and it keeps wrappers consistent with the built-in `Handle[T]`, which is Clone. Concern: Readers from Rust may expect `TcpConn.clone()` to dup the fd, so the spec and the hover docs for handle types must say that a clone aliases the handle.
  - **AI/ML:** H-all — The model learns one sentence, "built-in and std types are Clone", with no list of types to memorize. H-values draws a line between values and handles that a call site does not show. It also breaks the existing built-in rule that `Handle[T]` is Clone. Refusing `.clone()` on a handle does not stop the alias, because `let y = x` still shares the same handle. Concern: Users may read `conn.clone()` as opening a second socket. The spec and the docs must say that a clone of a handle aliases it.
  - **Minimalism:** H-all — "Every std type is Clone" is the smallest rule: no exclusion list and no judgement of what counts as "a resource". H-values refuses `child.clone()` while `let c2 = child` aliases the same way, so it adds a rule with no effect. It also contradicts the built-in `Handle[T]` and `Channel[T]`, which are already Clone. Concern: users may read `conn.clone()` as "a second socket", not an alias. Docs and the Clone help must say plainly that a clone of a handle shares it.

- **Q2: Is `Monotonic` `Clone`? (M-yes)** (6-0)
  - **Systems:** M-yes — a Monotonic is one `Int` of nanos. A copy does not read the clock and has no effect, and opaque only hides the inside. `Instant` is already Clone, and a record that holds a start time must be able to clone. Concern: nothing I can see beyond the general one: `from_offset` stays the only constructor, so a copy cannot be used to fake a reading.
  - **Web/Scripting:** M-yes — A Monotonic reading is a number in disguise, and Instant is already Clone. "Opaque" means you can't see inside, not that you can't hold two. Refusing `[start].clone()` or a `T: Clone` bound over `Monotonic?` gains nothing. Concern: None of substance. At most a user expects `m.clone()` to take a new reading, which the docs for `time.monotonic()` already answer.
  - **PLT:** M-yes — A reading is immutable, and `since` is a pure function of two readings, so a copy cannot be told apart from the original. That is a value type whether it is opaque or not. Opacity hides the representation, not duplicability. Concern: Users could read `m.clone()` as "read the clock again". The `since` example in the spec should show that it gives `0ns`.
  - **DevOps:** M-yes — Holding a reading in a struct (`start: Monotonic?`) is a common pattern, and without Clone it fails with an E1401 that the user cannot fix. Clone adds no Display, comparison or conversion, so the opaque surface stays the same. Concern: None in my domain; the only risk is the writer forgetting to update the Monotonic method table and hover text to list Clone.
  - **AI/ML:** M-yes — Making a copy does not observe the reading, so `since` stays the only way to observe it. `Instant` is already Clone, so refusing Clone on `Monotonic` would make two very similar clock types behave differently for no reason a model can derive. Concern: None of note.
  - **Minimalism:** M-yes — a copy opens nothing in the opaque type; `since` stays the only way to observe it. A bind copy already works, and Instant is already Clone. Refusing it would block a record that holds a start time from deriving Clone, and gain nothing. Concern: none of substance. At most, a later reader asks why an opaque type is Clone; one example line answers that.

- **Q3: How may a later type opt out of `Clone`? (B-tied: only if the same declaration also refuses `let y = x`)** (6-0)
  - **Systems:** B-tied — the only case where refusing Clone means anything at runtime is a type whose copy must not exist, and such a type must refuse the bind as well. B-free makes "not Clone" a lint with no runtime meaning, and it brings back the "copy but cannot clone" trap this ticket fixes. B-tied keeps `clone()` and bind as one operation with one cost model. Concern: a later linear-type design may find tying the two too strict, for example if it wants a borrow-like bind. It would then have to reopen this rule rather than work around it.
  - **Web/Scripting:** B-tied — A type where `let y = x` compiles but `x.clone()` is E0306 is exactly the incoherence this ticket fixes. Users would see it as arbitrary, because they can always copy, just not through the trait. Tying the two makes the future linear-type decision own both behaviors at once, and that gives one mental model. Concern: B-tied may force a later resource type to become fully linear when it only wanted to discourage copying. The panel deciding linear types must accept that cost on purpose, not discover it.
  - **PLT:** B-tied — This keeps Clone a real predicate: Clone(T) is false exactly when contraction is restricted for T. That is the substructural reading (unrestricted vs. affine/linear), and it matches Rust (no Clone only where a bind moves). B-free makes Clone a flag std sets by hand, with nothing in the typing to back it, and the old incoherence comes back. Concern: A later linear-type design could treat "refuse the bind" as too large a change and push for B-free as a stopgap. The writer should state B-tied as a rule that the future decision inherits, not as a hope.
  - **DevOps:** B-tied — Under B-free, the help for an E0306 on such a type would have to suggest `let y = x`, which makes the refusal meaningless. B-tied means every "not Clone" diagnostic can name a real restriction and a real reason. Concern: The later linear or resource decision must also design the diagnostic for a refused bind copy, which is a larger error surface (E-code, move or borrow hints). The Clone change does not cover it.
  - **AI/ML:** B-tied — The rule "Clone fails exactly where a copy fails" lets a model predict both operations from one fact. Under B-free, `let y = x` compiles while `x.clone()` errors, which is the hardest split for a model to predict and adds a decision point at each use. Concern: A later resource-type design that wants a "share but don't duplicate" type may find B-tied too strict, and would need a new panel to loosen it.
  - **Minimalism:** B-tied — this keeps the derive-only-clone invariant (clone == bind) true by construction, not by luck. The future linear/resource decision then has one switch, not two that can drift apart. B-free brings back the no-effect refusal that Q1 removes. Concern: the later linear-type panel may find B-tied too strict. If it needs "bind moves, clone refused", that is a new move semantics, and it must come back to the panel, not slip in as an opt-out.

Every question passed 6-0, so Phase D did not run.

#### Writer notes

- V2 (one machine-readable list of std types that are not `Clone`, vs. a reason on the opting-out type's own declaration) gives the same program behavior in v1, because no std type opts out. It was kept off the ballot. Implementation may keep an empty exclusion list for the std gate.
- Web/Scripting, Systems, DevOps, AI/ML and Minimalism: the spec and docs must say that a clone of a handle shares it and opens no second socket or process.
- PLT: state the rule as "every std type in v1" with no list; state the fewest-bounds rule so that no bound lands on a row slot or an unstored type parameter; put the future opt-out in the same sentence as the bind-copy restriction.
- PLT, Web/Scripting: an example shows that `m.clone().since(m)` is zero, so a clone does not read the clock.
- Systems: a real second socket or process is a named, fallible method (for example `conn.dup() -> Result[TcpConn, NetError]`), never `clone()`.
- Writer scoping: Q3 binds built-in and std types. A user type with no `@derive(Clone)` still has a bind copy and no `Clone`; that is its author's choice and is unchanged.

### Final Spec

```blink
import std.fs.{FsError}
import std.json.{JsonValue}
import std.process.{Child}
import std.time.{Monotonic}

@derive(Clone)
type Job { name: Str, child: Child, last: Ordering, started: Monotonic }    // OK

@derive(Clone)
type Report { body: Result[JsonValue, FsError] }                              // OK

fn dup[T: Clone](x: T) -> T { x.clone() }

fn main() {
    let orders = dup([1.cmp(2), 2.cmp(2)])    // OK: `Ordering` is `Clone`
    let start = time.monotonic()
    let again = start.clone()                 // copies the reading; it does not read the clock
    print(again.since(start))                 // 0s
}
```

- Every type that a `std` module declares is `Clone` in v1: plain types, opaque types and types that hold a runtime resource.
- A generic std type gets the fewest conditions: a stored type parameter adds `T: Clone`; an unstored one and a row slot (`Route[! _]`, `Cleanup[! _]`) add none.
- A clone of a resource type gives the same resource, as `let y = x` does.
- `Monotonic` is `Clone`; a clone copies the reading.
- A later built-in or std type may lack `Clone` only if the same declaration also refuses `let y = x`.
- "Not `Clone`" has one cause in v1: a user type with no `@derive(Clone)`, or a type that holds one at any depth.
- §3.6.1 *Which types are `Clone`*, §3.2.3 *Monotonic*, §4.4.8 `Child`.
