[< All Decisions](../DECISIONS.md)

# What a `std.db` Row and Stmt Carry — Design Rationale

This deliberation decided what a cell of a `Row` holds, how a program reads it, and how `Stmt` binds and reads values. Before it, a cell was text: NULL and `""` were the same value, a BLOB had no form, and `row.get_int("balance") ?? 0` gave 0 for a misspelled column. The spec is in §4.4.13 (*Database Rows*), §4.4.10 (*Prepared Statements*) and §3b.5 (*Template Value Representation*).

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds. Each quote below is the panelist's own text; `[…]` marks a cut.

#### Phase A — Independent proposals

All six proposed the same carrier, `TemplateValue`. They differed on the readers.

- **Systems:** Text loses data, and a driver cannot add its own reader. […] A cell is a `TemplateValue`. `Row` is opaque and has a public constructor. […] NULL is `Ok(None)`. An absent column is `Err(ColumnError)`. No two outcomes share a result. […] Yes, through two primitive ops, `bind` and `column`, that carry a `TemplateValue`.
- **Web/Scripting:** Text loses data today, and nothing reports it. […] The rule to learn: **what you can put in a `{hole}`, you can read back with `row.get[T]`.** […] `row.get_int("balance") ?? 0` gives 0 for a typo in the column name, for NULL, and for the text `"12.5"`. That is a bank balance of 0 from a typo.
- **PLT:** The interface must change. Text is not sound as the carrier. […] The kinds a program can write are the kinds it can read. […] A side table in the driver would also tie application code to one driver, and a mock could not stand in for it.
- **DevOps:** A `Str` is always valid UTF-8, so the blob `x'ff00'` has no `Str` form. […] A driver reader on top of `Row` cannot get back what `Row` lost. […] Then `?? 0` turns a typo into a balance of 0, and no tool reports it.
- **AI/ML:** Text cannot carry NULL, and a reader that each driver adds is a new API to learn per driver. […] NULL is a value; an absent column is an `Err`. `get` refuses NULL, `get_opt` gives `None` for NULL only. […] The bound on `T` is `TryFrom[TemplateValue]`, a trait that exists.
- **Minimalism:** The typed getters give `None` for NULL only. An absent column or a wrong kind panics. […] The kinds must match, the op count must not. Two ops, `bind` and `row`, replace the four typed ops. […] **NULL is gone before a driver's reader can see it.** […] No reader on top of `Row` can get it back.

#### Phase B — Debate highlights

One round. The quotes use these labels for the typed read: **G1** `row.get[Str?]("nick")?`; **G2** `row.get("name")?` and `row.get_opt("nick")?`; **G3** ten named getters, `get_int` and `get_int_opt`; **G4** `row.get_int("n")?`, which gives an `Option`; **G5** `row.get_int("n")`, which panics on an absent column or a wrong kind. V1 to V10 are the debate points.

- **The typed read**
  - **Web/Scripting:** **V1: changed, G1 to G2 (`get` / `get_opt`).** plt and aiml measured that an impl for `Option[T]` is PolyImplUnsupported; aiml ran the pair. G2 keeps what I wanted: a NOT NULL column has no invented default.
  - **Systems:** **V1: G2. Changed from G4.** web and devops are right: most columns are NOT NULL, so G4 makes `? ?? 0` the common line, and that turns an unexpected NULL into 0. G2 makes it an `Err`.
  - **PLT:** **V1: I move from G4 to G2.** Two things changed me. web and aiml are right that G4 makes a NOT NULL read end in `? ?? 0`, which invents a value again.
  - **Minimalism:** **V1: G2. Changed from G5.** web and devops broke my panic: the schema is data from outside the program, and a renamed column must give one 500 response, not stop the server.
  - **DevOps:** *Change:* G2 moves from last to second. I ran a stand-in on the current build. A type with no impl gives a clear E0306, and a struct field supplies `T`.
- **Which types can be read**
  - **Web/Scripting:** **V2: changed, closed to open.** By the orphan rule (§3.6), a driver can write `TryFrom[TemplateValue]` only for its own types, so `get[Int]` means the same with every driver.
  - **PLT:** **V2: open, `T: TryFrom[TemplateValue]`. I move from closed.** […] An impl only decodes one of six kinds, and coherence allows one impl for each type.
- **An absent or shared name**
  - **Web/Scripting:** **V3: changed, `None` to `Err`.** My `Option` contradicted my V4: it cannot report a duplicate name.
  - **Minimalism:** **V3: Err. Changed.** My `None` made sense when the typed getters panicked. Now an absent column should have one result in every reader. […] **V4: Err. Changed.** "First" silently reads `u.id` where the author wanted `o.id`.
  - **Systems:** **V4: `Err`. Changed from "first".** My reason was the cost of a full scan. That is a few more string compares for each read, against silently returning the wrong table's `id`.
- **How a `Row` is made, and its error**
  - **Minimalism:** **V5: opaque. Changed.** I kept the fields public to avoid a constructor. sys is right that this fixes `List[TemplateValue]` as the layout for good. […] **V10: new variant `ColumnError`. Changed.** I wanted reuse. But a caller may retry a failed query, and must not retry a wrong column name.
- **A `Float` read of an `Int` cell**
  - **DevOps:** **V6: any. Changed from exact.** […] §3c.3 makes `Int` to `Float` a conversion that cannot fail. `JsonValue.as_float` accepts an `Int` too.
  - **AI/ML:** **V6: changed from exact to any.** Exact is my second choice. […] Another rule for `Row` is one more exception to learn.
  - **Minimalism:** **V6: exact. Changed.** `JsonValue.as_float` is a precedent, but a silent loss breaks the reason for this ticket.
- **Binding a value**
  - **Systems:** *Bind:* one `s.bind(i, v)` for any hole type. I drop my typed names.
  - **DevOps:** **V8: `s.bind(i, v)` takes any hole type. Changed from seven named methods.**
  - **Minimalism:** **V8, binding: one method that takes any hole type. Changed.** `s.bind(2, u.nickname)?` is one name, uses the existing `Into`, and `None` binds NULL.

#### Phase C — Final vote

Part 1 had nine points that all six replies shared. Each passed 6-0:

- **C1:** a cell is a `TemplateValue`.
- **C2:** one operation, `bind`, carries a `TemplateValue`. The method `s.bind(i, v)` takes any hole type.
- **C3:** a type can be read if it implements `TryFrom[TemplateValue]`.
- **C4:** the typed read tests NULL before it calls `try_from`, and a `ConversionError` becomes a `ColumnError`.
- **C5:** an absent column is `Err` from every reader by name.
- **C6:** a name that two columns share is `Err` from every reader by name.
- **C7:** `Row` is opaque. `Row.new` panics on unequal lengths and acts as if it copies both lists.
- **C8:** the error is a new variant, `DBError.ColumnError(msg)`.
- **C9:** no std type parses text. `Bool` accepts `Int` 0 and 1.

Part 2 had seven questions. Minimalism opened its ballot with: "I changed Q2 (from exact), Q3 (from `row`) and Q6 (from `values()`)."

- **Q1: Typed read on a `Row`. A: `get` and `get_opt`** (6-0)
  - **Systems:** A — Mono gives a direct call for each `T`, so A costs the same as B at run time. A driver type gets the same call as an `Int`. An unexpected NULL is an `Err`, not an invented 0. *Concern:* `let x = row.get("id")?` with no use that gives `T` is E0301, and its help must show `row.get[Int]("id")`.
  - **Web/Scripting:** A — Most columns are NOT NULL, and `row.get("name")?` reads one with no invented default. The struct field supplies the type. A driver type such as `Uuid` uses the same call, while B needs a second path for it. *Concern:* `let x = row.get("id")?` gives E0301, so its help must show `row.get[Int]("id")`.
  - **PLT:** A — One pair of methods covers every `T`, user types too. The method alone fixes what NULL does, also when `T` is inferred. A stand-in ran on gen1: a field supplied `T`, and `get[Option[Int]]` gave E0306. *Concern:* `let x = row.get("id")?` with no later use that fixes `T` is E0301, and the help must show `row.get[Int]("id")`.
  - **DevOps:** A — B gives better completion, and that was my reason to prefer it. C3 and C4 decide it for A: a `Uuid` read through `get` gets the NULL test and an error that names the column, while B sends it to `Uuid.try_from`, which gives neither. The narrow types in Q7 would also add more pairs of getters to B. *Concern:* `let x = row.get("id")?` with no later type reports the error at `x`, so the help must show `row.get[Int]("id")`.
  - **AI/ML:** A — One decision for each column: can it be NULL? The struct field already gives the answer. Two names replace ten, and a driver type uses the same two. The old habit `row.get("x") ?? 0` is a compile error (E0513), so it cannot hide a typo. *Concern:* models will write `get_int` first, and an untyped `let x = row.get("id")?` fails on inference; both errors must name `row.get[Int]("id")`.
  - **Minimalism:** A — Two methods cover every readable type, user types included. B needs ten methods and a second path for `Uuid`. Most columns are NOT NULL, so the short name must make an unexpected NULL an `Err`. *Concern:* `let n = row.get("id")?` with no other use of `n` is an inference error, and its help must name `row.get[Int]("id")`.
- **Q2: A `Float` read of an `Int` cell that holds 2^53 + 1. A: exact, so `Err`. B: `Ok`, the nearest `Float`** (B, 5-1, Web/Scripting dissent)
  - **Systems:** B — I change from exact. My B1 reply did not weigh §3c.3: "A `TryFrom` conversion fails only when the target type has no value for the result", and `Float` to `F32` rounds there. `Int` to `Float` is already a conversion that cannot fail and rounds above 2^53. Under A, `get[F32]` on 0.1 rounds with `Ok`, but `get[Float]` on 2^53 + 1 is an `Err`, so one reader has two rules. *Concern:* A large integer key read as `Float` loses its low bits with no report.
  - **Web/Scripting:** *(dissent)* A — A large id that changes silently is a bug every JavaScript developer has met. `.to_float()` also rounds, but there the author wrote the conversion; here the stored kind is not visible at the call. Code that wants rounding reads an `Int` and calls `.to_float()`. *Concern:* A column can work for months and then fail on the first large odd value, so the message must name the column and suggest the `Int` read.
  - **PLT:** B — Under C3 this read is `Float.try_from(TemplateValue.Int(n))`, so the rule for `TryFrom` decides it. §3c.3 says a `TryFrom` conversion "fails only when the target type has no value for the result", and that `F32` rounds because it has a value near every finite `Float` in its range. `Int` to `Float` is the same case, and there it is an infallible conversion that rounds. Exact would make one impl follow a different law from the rest of the language. *Concern:* a large id read as `Float` changes with no signal; `row.get[Int]` or `row.value` gives the exact number.
  - **DevOps:** B — `Int.to_float()` and `JsonValue.as_float` already accept this loss, so B adds no new rule. The caller names `Float`, and `get[Int]` gives the exact integer. Under A, a column of large integers passes for some values and fails for others, so tests with small data do not find the error. *Concern:* If A wins, 2^53 passes and 2^53 + 1 fails, so the message must say that `Float` cannot hold the integer exactly and name `get[Int]`.
  - **AI/ML:** B — §3c.3 has one rule: a `TryFrom` conversion "fails only when the target type has no value for the result". `Float` has a value near every `Int`, and `Int` to `Float` is an infallible `From`. `JsonValue.as_float` agrees. Under exact, `Float.from(n)` works and `Float.try_from(TemplateValue.Int(n))` fails for the same `n`, which is an exception that a model must memorize. *Concern:* in `row.get("total")?` the target type can come from a struct field, so the call does not show the rounding.
  - **Minimalism:** B — §3c.3 has the rule: "A `TryFrom` conversion fails only when the target type has no value for the result." `Float` to `F32` rounds under it, and `Int` to `Float` is a `From` that cannot fail. Exact would make `Row` the one place where rounding is a failure. *Concern:* an id above 2^53 read as `Float` changes with no report; the exact read is `row.get[Int]("id")?`.
- **Q3: The `Stmt` read operation. A: `column`, which panics on a bad index or when there is no current row** (6-0)
  - **Systems:** A — `column` reads one cell. A number needs no heap memory, and a BLOB that the program does not read is not copied. `row` builds a list and copies every text and BLOB on each step, which is the work that a step loop exists to avoid. *Concern:* `bind` counts from 1 and `column` counts from 0, so an off-by-one index can read the wrong column with no error.
  - **Web/Scripting:** A — People choose `Stmt` for large results, and `row(s)` reads every cell on each step, including a BLOB the loop may skip. Code that wants a `Row` already has `db.query`. I can accept `row(s)` if it wins. *Concern:* `bind` counts from 1 and `column` from 0, so the panic must give the index and the column count.
  - **PLT:** A — `column` is the smaller primitive: it observes one cell and commits the driver to nothing else. `row` makes the driver build every cell, BLOBs included, at each step. *Concern:* `column` counts from 0 and `bind` from 1, and an index error panics.
  - **DevOps:** A — `column` reads one cell, and `row` builds every cell at each step, BLOBs included. A program that wants a `Row` has `query`. *Concern:* The error has an index and no column name, so a reordered `SELECT` can read the wrong column with no error when the kinds match.
  - **AI/ML:** A — `s.column(0)` reads one cell. `s.row()` builds every cell, BLOBs included, and generated code will call it once for each field. With Q4 A, `Stmt` and `Row` share the names `get` and `get_opt`, so most of the learning benefit of `row` remains. *Concern:* `bind` counts from 1 and `column` from 0, and a mistake inside the valid range reads the wrong column with no error.
  - **Minimalism:** A — sys gave the case that `row` cannot do: read a BLOB only when a flag cell in the same row is set. `row` builds every cell to read one, and code that wants a `Row` has `db.query`. `column` is the smaller op. *Concern:* `bind` starts at 1 and `column` at 0 in the SQLite driver, so a loop that copies cells can be off by one.
- **Q4: Typed reads on a `Stmt`. A: `s.get[T](i)` and `s.get_opt[T](i)`. B: none** (A, 5-1, Minimalism dissent)
  - **Systems:** A — The index is the only way to read a `Stmt`, so this is the normal path and not a rare one. `get` is a plain method over `column`, so it adds no op and no cost. A wrong kind is data, so it is an `Err`. A bad index is a program error, so it panics. *Concern:* `s.get(9)` panics but `row.value_at(9)` is an `Err`, and a reader must learn both.
  - **Web/Scripting:** A — The names, the NULL rule and the errors are those of `Row`. Without them, each typed read is a `match`, or `Int.try_from(s.column(0))`, whose error does not name the column. People will then write `_ => 0`. *Concern:* `s.get(9)` panics while `row.value_at(9)` is `Err`, so one mistake has two results.
  - **PLT:** A — The index is the only way to read a `Stmt`, so without these methods each nullable typed read needs a `match`. They are plain methods over `column` with the NULL rule of C4, so they add no op and no second decode rule. `Int.try_from(s.column(0))` works, but its `ConversionError` needs a map to `DBError`. *Concern:* a wrong kind is `Err` while a bad index panics, so one call has two failure paths.
  - **DevOps:** A — With B, each typed read is a `match` or a `try_from` with an error type that the caller must map to `DBError`. web is right that people will write `_ => 0`, and no diagnostic finds that. The names and the NULL rule are the same as on `Row`. *Concern:* `get` takes a name on `Row` and an index on `Stmt`, so `s.get("id")` must give a type error whose help says that a `Stmt` reads by index.
  - **AI/ML:** A — The names, NULL rule and errors are those of `Row`. Without them, a nullable read needs a `match` with a NULL arm, and generated code will write `_ => 0` there. `Int.try_from(s.column(0))` also gives a `ConversionError`, which a `DBError` function must map at each read. *Concern:* `get` takes a name on `Row` and an index on `Stmt`, so models will mix them; the type error must name the right form.
  - **Minimalism:** *(dissent)* B — `Int.try_from(s.column(0))` and `match` do the work, so `get` and `get_opt` here are a second copy of the `Row` readers. `Stmt` is the low-level path; `query` has the short typed reads. We can add the pair later and break nothing. *Concern:* I expect A to win; then a bad key to `get` is `Err` on `Row` and a panic on `Stmt`.
- **Q5: Typed read by index on a `Row`. B: none** (6-0)
  - **Systems:** B — A read by name is the normal path on a `Row`, and `AS` names an expression column or a shared name. Two more methods do not earn their place yet, and we can add them later with no break. *Concern:* `Int.try_from(row.value_at(0)?)` gives a `ConversionError`, so the caller must map it to `DBError` and the error does not name the column.
  - **Web/Scripting:** B — Typed reads by position break when someone reorders the `SELECT`. The two cases that need them, a shared name and `count(*)`, both have a one-word fix in the SQL: `AS`. *Concern:* A program that does not control its SQL must convert the raw cell, and that `ConversionError` does not name the column.
  - **PLT:** B — My case was duplicate names and `count(*)`. `AS` fixes both and keeps the read by name. A typed read by position can also stay well typed and read the wrong column after someone reorders the `SELECT`. *Concern:* generic code over unknown columns must convert each raw cell and map the error by hand.
  - **DevOps:** B — `AS` gives a name to a duplicate column and to `count(*)`, and the C6 message says so. Two more methods for a rare case make the completion list longer. They can come later without a break. *Concern:* `Int.try_from(row.value_at(0)?)` gives a `ConversionError` that does not name the column.
  - **AI/ML:** B — A read by name survives a change in the `SELECT` order, and `AS` names an expression or a shared column. Two more methods add a second way to do each typed read. *Concern:* `SELECT count(*)` with no alias is common in generated code, and its column name differs between databases.
  - **Minimalism:** B — `AS` gives a name to `count(*)` and to a repeated `id`, and then `get` works. The rest is `Int.try_from(row.value_at(0)?)`. Two more methods for a rare case do not earn their place. *Concern:* that form gives a `ConversionError` that does not name the column, and the caller must map it to `DBError`.
- **Q6: Raw read by index on a `Row`. A: `row.value_at(i)`, `Err` when out of range** (6-0)
  - **Systems:** A — `value(col)` is an `Err` for an absent column, so `value_at(i)` must be one too. With B, `row.value_at(9) ?? TemplateValue.Null` turns a wrong index into NULL. C makes a list for each cell read if `values()` acts as a copy. *Concern:* `List.get` gives `None` out of range, so some users will expect an `Option` here.
  - **Web/Scripting:** A — Every reader on `Row` then reports a bad column in the same way, and `?` works on all of them. `None` would let `row.value_at(9) ?? TemplateValue.Null` turn a wrong index into NULL, the fault that C5 removes for names. *Concern:* `List.get` gives `None` out of range, so some people will expect that here.
  - **PLT:** A — Every other failed read of a `Row` is `Err(ColumnError)`, so the index read should give the same result type and work with `?`. With `None`, `row.value_at(9) ?? TemplateValue.Null` merges "no such column" with NULL, which C5 forbids for names. *Concern:* it differs from `List.get`, which gives `None` out of range.
  - **DevOps:** A — `value(col)` gives `Err` for an absent column, so `value_at(i)` must do the same for an absent index. The `Err` can state the index and the column count; `None` cannot. Under B or C, `?? TemplateValue.Null` turns a bad index into NULL, which is the fault that C5 removes. *Concern:* `List.get` gives `None` out of range, so some users will expect an `Option` and meet a type error first.
  - **AI/ML:** A — Changed from B. `value(col)` is an `Err` for a missing column, so `value_at(i)` must have the same result type. With `None`, `row.value_at(9) ?? TemplateValue.Null` compiles and turns a bad index into NULL. *Concern:* `List.get(i)` gives `None` out of range, so a model may expect an `Option` here; the type error will show it.
  - **Minimalism:** A — `values()` must copy the row on each call or expose the list that C7 hides. Every other `Row` reader gives `Err` for a cell that is not there. With `None`, `row.value_at(9) ?? TemplateValue.Null` turns a wrong index into NULL. *Concern:* `List.get` gives `None` out of range, so some users will expect an `Option`.
- **Q7: Narrow types. `get[U8]` on 300 is `Err`; `get[F32]` on 0.1 is `Ok`, the nearest `F32`** (6-0)
  - **Systems:** Both results are the ones that `TryFrom` gives in §3c.3, so the reader adds no rule of its own. `U8` has no value for 300. `F32` has a value near 0.1, and an exact rule would refuse most decimal values. A finite `Float` out of the `F32` range, such as 3.5e38, is an `Err`. *Concern:* An `F32` that is read, widened and written back changes the stored value, because the `Float` 0.1 is lost.
  - **Web/Scripting:** 1. 300 does not fit in a `U8`. A wrapped 44 would be a silent wrong value, and `TryFrom` narrowing already fails there. 2. `0.1` has no exact `F32`, so an exact rule would refuse almost every ordinary decimal. §3c.3 already rounds `Float` to `F32` and fails only when the value is out of range, so `1e300` read as `F32` is `Err`. The caller named the smaller type. *Concern:* Q2 is exact and this one rounds, so the docs need an example of each; an `Int` cell read as `F32` also needs an answer, and I would use the exact rule.
  - **PLT:** Both follow the §3c.3 rule used in Q2. `U8` has no value for 300, so the read fails. `F32.try_from(0.1)` is already `Ok` in §3c.3, and only a finite value that rounds to an infinity fails, so `row.get[F32]` on `Float(3.5e38)` is `Err`. *Concern:* an `F32` read of a `Float` column written by another program can lose digits with no signal.
  - **DevOps:** Both results are those of §3c.3: a narrow integer is range-checked, and `F32.try_from` rounds and fails only out of range. A user then learns one conversion table. An exact rule for `F32` would refuse 0.1 and most decimals. *Concern:* If Q2 is A, `Int` to `Float` is exact while `Float` to `F32` rounds, and the documentation must state both rules together.
  - **AI/ML:** Both follow §3c.3, where `U8.try_from(300)` is `Err` and `F32.try_from(0.1)` is `Ok`. One rule then covers every number read. An exact rule for `F32` would reject almost every decimal fraction. An `F32` that a hole widened reads back as the same value. *Concern:* if Q2 A wins, `Float` from `Int` must be exact but `F32` from `Float` may round, so the text must state both.
  - **Minimalism:** Both follow §3c.3, with no new rule. `U8` has no value for 300, so the read fails and never wraps. The spec makes `F32.try_from(0.1)` `Ok`; only a finite value out of `F32` range is `Err`. *Concern:* if Q2 goes to exact, `Int` to `Float` must be exact while `Float` to `F32` rounds: two rules in one reader.

The user approved the tally. The approval includes one case that the ballot did not name: an `Int` cell read as `F32` rounds, as in Q2.

### Final Spec

```blink
import std.db.{Row, DBError}

type User { id: Int, name: Str, nick: Str? }

fn to_user(row: Row) -> Result[User, DBError] {
    Ok(User {
        id: row.get("id")?              // NULL, an absent column or a wrong kind: Err(ColumnError)
        name: row.get("name")?
        nick: row.get_opt("nick")?      // NULL: None
    })
}
```

- A cell is a `TemplateValue`: `Int`, `Float`, `Bool`, `Str`, `Bytes` or `Null`.
- `Row` reads by name: `get[T]`, `get_opt[T]`, `value`. `value_at(i)` reads one raw cell by index.
- `Stmt` reads by index: `column(i)`, `get[T](i)`, `get_opt[T](i)`. A bad index panics; a wrong kind is `Err`.
- `bind(i, v)` replaces `bind_int` and `bind_text`. It also does the work of the `Bytes` binder that an earlier vote promised.
- `column` replaces `column_int` and `column_text`. The `DB` effect goes from 15 operations to 13.
- Numbers follow §3c.3: a narrow integer is range-checked, and `Float` and `F32` round.
- A driver adds a type of its own with `impl TryFrom[TemplateValue]`. To bind that type, the program binds its text or its bytes.
