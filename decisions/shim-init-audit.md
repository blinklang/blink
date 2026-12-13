[< All Decisions](../DECISIONS.md)

# What `blink shim init` writes about the audit — Design Rationale

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds. The question: what does `blink shim init` write about the audit of its new `@ffi` binding? The command wrote `@trusted(audit: "TODO")` with no record in `audits.toml`, so a new scaffold failed `blink check` with E0829. Quotes are the panelists' own words.

The snippets in the quotes do not approve a `blink_` symbol, or a C `int` bound as `-> Int`, in user code. §9.1 already rules on both.

#### Phase A — Independent proposals

All six ranked the same design first: no `@trusted`, and no change to `audits.toml`. All six rejected a generated record with non-empty text in `claim`.

**Systems:**

> There is nothing to audit yet, because the author replaces the C body, symbol and signature first.
>
> The pin does not cover the C source. A pin made on the stub stays valid after a rewrite of `vendor/mylib.c` if the Blink declaration does not change. The scaffold must not push the audit early.
>
> The cost is one more edit at review time. W0800 already prints it, and the release gate still fails.

**Web/Scripting:**

> I prefer W1: the scaffold writes no `@trusted` and no `audits.toml`. Nothing is audited yet, so the tool should not say that it is. The fresh scaffold passes `check` with a warning.
>
> The user cannot run the stub until they write a claim about code that does not exist. They will type `claim = "todo"`, which passes E0829. That trains people to lie in the audit file.

**PLT:**

> `@trusted(audit: K)` introduces an axiom, and `K` names its justification. A fresh scaffold has no justification, because the C is a stub and the signature and row are provisional. The scaffold should therefore leave the obligation open and visible, not assert an axiom or cite a missing one.
>
> Agda separates a hole (`?`), which is open and reported, from a `postulate`, which is asserted. Agda's `--safe` rejects both. P1 is the hole, and `--require-all` plays the part of `--safe`. Today's `"TODO"` is a postulate that cites a missing proof.

**DevOps:**

> A fresh stub has had no review, so W0800 ("unaudited foreign function") is the correct diagnostic. It shows the remaining work in the editor, in CI and in `blink audit`.
>
> The diagnostic tells the truth. E0829 "no audit record `TODO`" reports a fault that our own tool made.

**AI/ML:**

> An agent treats exit 1 as "make this go away". The only ways to clear E0829 are to delete `@trusted` or to write a claim. Today's scaffold asks for a claim about a C stub that nobody has written yet, so it invites an invented one. A warning does not block, so the agent implements the C first.
>
> The scaffold is an example that models copy. `"TODO"` teaches that `K` is free text, which the spec denies.

**Minimalism:**

> A fresh C stub has had no review, and W0800 already means exactly that. `@trusted` on code that nobody has checked is false, whatever K says.
>
> this removes a line and adds no concept, placeholder rule, special K or new file. The scaffold compiles, so the author can work on the C side first.

The other proposals:

- **B:** the same, with a comment in `src/mylib.bl` that holds the audit steps (Web/Scripting, DevOps, AI/ML, as a second choice).
- **C:** `@trusted(audit: "MYLIB-1")` with no record. `blink check` gives E0829 and exits 1 (Web/Scripting, PLT, Minimalism, as a fallback).
- **D:** as C, with a record that has `claim = ""`. `blink check` gives E0829 and exits 1 (Systems, DevOps, AI/ML, as a last choice).
- **R1:** a C stub that returns `int64_t`, and a binding that names `header:` (Systems).

#### Phase B — Debate highlights

One round. The open points were the `K` in the printed steps (K1 `MYLIB-1`, K2 `AUDIT-ID`), the printed pin command (N1 `blink audit pin MYLIB-1`, N2 `blink audit pin MYLIB-1 mylib.raw_mylib_hello`) and whether the C return type of the stub (Q4) belongs here. All six said that Q4 does not, and Systems withdrew R1.

**Systems:**

> I change my position from K2. `AUDIT-ID` is a legal K, so an author who pastes it gets a real record named `AUDIT-ID`, and a second shim would reuse it. That is the same fault as `"TODO"`.
>
> **Q4: not part of this decision.** I withdraw R1.

**Web/Scripting:**

> W0800 gives the same help on every check, and a comment goes stale without any report. I drop my W2.
>
> W0800 does not know the shim name; this command does.

**PLT:**

> **Q3: N2.** A pin asserts that the author reviewed an item. The command should name the item that was reviewed, and no more. N1 pins every item that carries `K`, so if the author reuses `K`, it also blesses items that this step did not review.

**DevOps:**

> **Q2: K1. I withdraw `<ID>`.** In a shell, `blink audit pin <ID>` is a redirect, so my printed command fails when pasted.
>
> **Q3: N1. I change from N2.** Steps 1 and 2 tell the author to replace the stub, so they will probably rename `raw_mylib_hello`. The N2 key then names no item, and the pin refuses.

**AI/ML:**

> **Q3: N1. I change my position from N2.**
>
> The record of this decision should say that its snippets do not approve `blink_mylib_hello` or `-> Int` on the raw binding. Otherwise a reader, or a model, will copy them as approved.

**Minimalism:**

> N2 protects other items that share K, but a new K has none. The E0829 help can keep the one-item form, because there the compiler knows the current name.

#### Phase C — Final vote

- **Q1: What does the scaffold write about the audit?** (6-0)
  - **Systems:** A — The binding has had no review, and W0800 with exit 0 says exactly that. The pin does not cover the C source, so the claim and the pin must come after the C is written. A also keeps the build usable while the author works on the shim. C and D put an error in front of that work, and the cheapest way past it is a junk claim. *Concern:* A project that never runs `blink audit --require-all` can ship an unaudited shim, with only a warning.
  - **Web/Scripting:** A — A generator's first `check` should pass, and W0800 with exit 0 states the true status: not reviewed yet. The user can write the C first and make a claim only when there is real code to describe. C and D fail the first check, and the quickest fix is a junk claim. B copies the W0800 help into a comment that goes stale and that no tool reports. *Concern:* A team that runs only `blink check` in CI can ship the shim with W0800 open, because the hard stop needs `blink audit --require-all`.
  - **PLT:** A — `@trusted` asserts a claim that the compiler then assumes, and a fresh stub has nothing true to assert. Leaving the tag out gives "not reviewed" one honest spelling: W0800, exit 0. C and D make the scaffold refer to a missing or empty justification, which pushes the author to write a claim before the C exists. The pin does not cover the C source, so a claim pinned that early could survive a full rewrite of the C. B adds a comment that nothing checks. *Concern:* A team that runs only `blink check` in CI can ship the shim with W0800 still open, because only `blink audit --require-all` fails on it.
  - **DevOps:** A — W0800 is the correct diagnostic for a binding that nobody has reviewed. It shows in the editor and in CI at the binding itself, and it goes away only when the claim and a current pin exist. Exit 0 keeps the edit loop open while the author writes the C, and `blink audit --require-all` is the hard gate. B adds a comment that no tool checks, and C and D make our own generator fail `blink check`. *Concern:* A team whose CI runs only `blink check` can ship the shim with W0800 still open.
  - **AI/ML:** A — "Not reviewed" then has one spelling that a model can learn: no `@trusted`, plus W0800. The fresh scaffold exits 0, so an agent can write and test the C before it makes a claim. C and D exit 1, and the cheapest way for an agent to clear that is an invented claim. B repeats the W0800 help in the file and goes stale after the audit with no report. *Concern:* An agent that looks only at the exit code can leave W0800 open and ship an unaudited binding, if the project does not run `blink audit --require-all`.
  - **Minimalism:** A — An unreviewed binding already has one spelling: no `@trusted`, plus W0800. A removes a line and adds no file, placeholder or rule. B keeps a second copy of the W0800 help in a place where nothing checks it. C and D fail the first check and push the author to write a claim about C code that does not exist yet. *Concern:* A project that never runs `blink audit --require-all` can ship the shim unaudited, with only a warning.
- **Q2: Which `K` do the printed steps show?** (6-0)
  - **Systems:** K1 — Printed text should work when pasted as it is. `AUDIT-ID` is a legal K, so two shims pasted the same way would share one record, and one claim would appear to cover unrelated C code. `MYLIB-1` gives each shim its own record. *Concern:* `audits.toml` may already hold a `[MYLIB-1]` record, for example from an earlier shim that was removed, and the author could then reuse its old claim without a new review.
  - **Web/Scripting:** K1 — People paste what a command prints, so the text must be correct as it is. `MYLIB-1` is valid when pasted and differs for each shim. `AUDIT-ID` is also a valid K, so a second shim pasted the same way shares its record, which is the `"TODO"` fault again. The command knows the shim name, so it has no need for a placeholder. *Concern:* Users may read `MYLIB-1` as a required naming format, although it is only an example in terminal text.
  - **PLT:** K1 — `AUDIT-ID` is a legal `K`, so two shims pasted from the printed steps would share one record, and one claim would appear to justify unrelated bindings. `MYLIB-1` gives each shim its own record and is correct if pasted as it is. It appears only in terminal text, so it adds no naming rule. *Concern:* The package may already have a `[MYLIB-1]` record, and an author who reuses it instead of choosing a new `K` attaches the binding to a claim written for something else.
  - **DevOps:** K1 — Text that a command prints should work when pasted, and this command knows the shim name. `AUDIT-ID` is a legal K, so a literal paste passes, and a second shim then shares the record. That is the `"TODO"` fault again. W0800 can keep its placeholder, because it has no shim name to use. *Concern:* Readers may take `MYLIB-1` for a required naming rule, or it may match a record that already exists in `audits.toml`.
  - **AI/ML:** K1 — Agents and people paste printed steps literally, so the printed text must be correct as it stands. `AUDIT-ID` is a legal `K`, so a literal paste passes every check, and a second shim would share the same record. `MYLIB-1` is distinct for each shim and needs no edit. *Concern:* Readers can take `MYLIB-1` for a required naming scheme, or paste it when the package already has a `[MYLIB-1]` record.
  - **Minimalism:** K1 — `MYLIB-1` is correct if the author pastes it as it is, and it differs for each shim. `AUDIT-ID` is also a legal K, so pasted text becomes a real record that the next shim would share. That is the `"TODO"` fault under a new name. K1 appears only in terminal text, so it adds no rule to the language. *Concern:* Readers may take `NAME-1` for a required format, or paste it when the package already has a `MYLIB-1` record for something else.
- **Q3: Which pin command do the printed steps show?** (6-0)
  - **Systems:** N1 — The steps before the pin tell the author to replace the stub, which usually renames the raw function and often adds more bindings. N1 still works after both changes and pins every item the author tagged with K. The key in N2 is fixed at scaffold time and names no item after a rename, so the command refuses with exit 1. *Concern:* If the author later tags another binding with the same K and runs the bulk form again, it also pins that binding and re-pins any stale one, even if the author did not re-read them.
  - **Web/Scripting:** N1 — The earlier steps tell the author to replace the stub, and that will often rename `raw_mylib_hello`. The printed N2 command would then name an item that does not exist and fail, which is a support question we would cause ourselves. N1 survives the rename, is shorter, and also works when the shim grows to several bindings under one K. For a new K, it pins only what the author has just tagged. *Concern:* If the author later reuses `MYLIB-1` for more bindings, N1 pins all of them, including any that the author has not reviewed.
  - **PLT:** N1 (I change from N2.) — The rename argument persuades me: the steps tell the author to replace the stub, so the key printed by N2 would often name no item. My soundness objection is weak here. `blink audit pin K` pins only items that carry `@trusted(audit: K)`, and the author wrote each of those tags as an explicit assertion. With a new `K`, that set is exactly what was just reviewed. The E0829 help can keep the one-item form, because the compiler knows the current name there. *Concern:* An author who learns the bulk form here may later use it on a record with several items, and so re-pin stale items without reviewing each one again.
  - **DevOps:** N1 — The steps are printed before the author replaces the stub, and that work will probably rename `raw_mylib_hello`. The N2 key would then name no item, and the pin would exit 1. N1 still works after a rename, and also when the shim has grown to several bindings under one K. The E0829 help can keep the one-item form, because the compiler knows the current name there. *Concern:* If the author reuses a K that other items carry, the bulk pin also covers items that this review did not check. The command lists the items it pins, but only after it writes them.
  - **AI/ML:** N1 — The steps tell the author to replace the stub, which often renames `raw_mylib_hello`. The N2 key then names no item and the command refuses, which costs an agent another round to find the right key. N1 survives the rename, is shorter, and also covers a shim that grows to several bindings under one `K`. plt is right that N2 names exactly the reviewed item, but for a new `K` the only carriers are the ones the author has just tagged. *Concern:* If the author reuses an existing `K`, N1 pins every item that carries it, including items this review did not cover.
  - **Minimalism:** N1 — The steps tell the author to replace the stub, which will probably rename `raw_mylib_hello`. The N2 key then names no item and the command refuses. N1 is shorter, survives the rename, and covers a shim that has grown to several bindings under one K. plt is right that N2 is narrower, but for a new K the carriers are only the items the author has just tagged. *Concern:* If the author reuses an existing K, N1 also re-pins stale items under it that this review did not cover.

### Final Spec

`src/mylib.bl` after `blink shim init mylib`:

```blink
@ffi("mylib", "mylib_hello")
fn raw_mylib_hello() -> I32 ! ()

pub fn mylib_hello() -> Int {
    raw_mylib_hello().to_int()
}
```

- The scaffold has no `@trusted`, and the command does not create or change `audits.toml`.
- `blink check` on the scaffold reports W0800 and exits 0. `blink audit --require-all` fails until the review is recorded.
- The printed steps put the C code first and the review last. They show a `K` that is the shim name in upper case plus `-1` (`MYLIB-1`). It is an example, not a naming rule.
- The printed pin command is the bulk form, `blink audit pin MYLIB-1`.
- The help of E0829 and W0800 does not change.
