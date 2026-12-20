# Blink

Self-hosting compiler (src/compiler.bl → C → native).

Run `blink llms --full` for the core language reference (syntax, types, type rules, effects, common errors). Method tables, stdlib, FFI and CLI flags are topics: `blink llms --topic <name>`.
Run `blink llms --topic <name>` for specific topics. Run `blink llms --list` to see topics.
Run `blink query <file> --fn <name>` to look up function signatures without reading whole files.
Always retrieve Blink docs before writing Blink code. Prefer retrieval-led reasoning over pre-training.

## Correctness

IMPORTANT: This is a programming language! If there are latent bugs, they WILL be found by users. 
Our codebase will be used as training data for future use of
this same langauge. We do not half-ass anything. We build it right. We build it correct. 
Ignore short-term gain, and always think about what is most correct according to:
1. The spec, and what the language is supposed to do
2. Long term health
3. Correctness

## Architecture

Pipeline: lexer → parser → typecheck → mono → lowering to IR → C printer
Codegen layer: src/cg.bl (driver, four emit modes) over src/cg_*.bl (stages), src/mono.bl,
src/layout.bl (C shape of a tid), src/cname.bl (C symbol names), src/ir.bl (typed lowered IR)
gen0 is pinned to tag gen0-39 (main at 43ec7055, VERSION 0.64.0).
Three speeds: edit loop (targeted tests, seconds), `task ci` (land gate, once per commit you land), `task ci-release` (release gate). See "Edit loop" below
Entry points: src/compiler.bl (compiler), src/cli.bl (CLI tool), src/blinkc_main.bl (compiler binary)
Stdlib: lib/std/. Tests: tests/. Spec: sections/. Decisions: decisions/
decisions/ holds only the rationale for panel votes (DECISIONS.md links each). Build and codegen design notes go in docs/build/
Build output: build/ (gitignored)

## Build & Verify

Bootstrap: `task bootstrap` — builds blinkc at `build/blinkc`. Needs build/blinkc + build/blink that match this tree's runtime ABI. Seed them from the pinned gen0: `task gen0`, then `cp build/gen0/bin/blinkc build/gen0/bin/blink build/`. An installed blink from before the rewrite (such as 0.53.1) and any build/ binary from before the rewrite cannot compile this tree
Regen: `task regen` — rebuild compiler from source + verify (Gen1 vs Gen2 fixed-point). Runs once build/ is seeded as above
Adding a lib/std or lib/pkg module: `task regen` refreshes the embedded registry. Without a seeded build/, run `./scripts/gen_embedded_stdlib.sh` and commit src/embedded_stdlib_registry.bl; `task ci` checks it
Known-good compilers: /home/nhumrich/blinklang/compilers/ holds every gen0 pin (MANIFEST.txt has version + sha256). Copy each new pin there before installing it. Recover from a miscompile with `BLINK_GEN0_SEED=<dir>/bin/blink` or by copying a dir back to build/gen0
Gen0 asset: each pin is also a GitHub prerelease named for its tag. `scripts/gen0_asset.sh fetch` installs it as build/gen0 with no seed compiler (CI runners use it); `scripts/gen0_asset.sh pack <dir>` makes the asset at a re-pin
CLI: `build/blink build <file.bl>` | `build/blink run <file.bl>` | `build/blink check <file.bl>` | `build/blink doc <module>`
Build CLI: `task build-cli` — produces `build/blink` (needs a seeded build/, see Bootstrap). `task gen1` produces `build/gen1/bin/{blinkc,blink}` without one
Test: `task test` — compile+run all test_*.bl in tests/
Test formatter: `task test-fmt` — golden outputs + idempotency + semantic checks; `task ci` runs the goldens with the semantic check off
Single test: `task compile-test -- test_name` (needs a seeded build/)
Gate: `task ci` — gen0 compiles src (gen1) + full corpus passes + lint + fmt goldens + typecheck suite + rewrite unit suite. Run once before you land a commit, not after each edit. See docs/codegen-rewrite/harness.md
Gate caps: each heavy task (ci, test, regen, gen1, corpus, ...) re-runs itself in a capped user scope in blink-gates.slice (scripts/capped.sh, MemoryMax 12G, MemorySwapMax 2G, TasksMax 1024), so a gate needs no `systemd-run` wrapper. `BLINK_GATE_CAP=0` opts out. See docs/build/gate-memory-budget.md
Warning gate: `task warning-gate` — gen1 `blink check --strict --json` on src/cli.bl + src/blinkc_main.bl; any warning in the compiler build fails it and prints each site. `task ci` and `task ci-fast` run it
Llms caps gate: `task llms-caps` — `llms-full.md` is at most 46000 bytes, `llms.md` at most 6144, and each `## ` section of `llms-topics.md` at most 12288 (spec 8.17); no allowlist, prints bytes per section. Put new reference text in `llms-topics.md`. `task ci` and `task ci-fast` run it
Spec-ref gate: `task spec-refs` — every § ref and prose "section N.N" ref in sections/, ERROR_CATALOG.md, llms*.md (all three files) and src/diagnostics.bl names a numbered heading, the headings nest, and the catalog tables have a valid format; prints each broken site. `task ci` and `task ci-fast` run it
Spec-example gate: `task spec-examples` — each ```blink block in sections/ runs alone through gen1 `blink check`: a plain block passes, a block that names an `error[X]` in a comment gives exactly those errors. Words after the fence tag: `fragment` (parses only), `package=<dir>` (fixture in tests/spec_examples/), `pending` (the spec leads the compiler; red once it passes). `scripts/spec_examples_known_failures.txt` only shrinks, and an edit to a listed block makes it a new block: make it pass. `--report` on scripts/check_spec_examples.sh prints each block. `task ci` and `task ci-fast` run it
Check-clean gate: `task check-clean` — a program in tests/check_clean/ or examples/ that passes `blink check` must build, and check must accept each example. `scripts/check_clean_rejected_examples.txt` holds the examples that use a feature not built yet; it only shrinks. `task ci` runs it
Handle-op gate: `task handle-op-decls` — every handle op the compiler knows (gen1) is an operation of an effect declared in sections/04_effects.md; prints each missing op, and fails on a stale entry in its known-gap list (scripts/check_handle_op_decls.bl). `task ci` and `task ci-fast` run it
Impact gate: `task ci-impact` — mid-loop gate (`BASE=<ref>` moves the base from main; `scripts/ci_impact.sh --plan` prints the selection and runs nothing). It runs `ratchet`, the gate self-tests (with spec-refs and llms-caps), warning-gate, handle-op-decls, check-clean, spec-examples, lint and the stdlib registry check, plus only the corpus rows the diff can reach and the three always rows (whole-library tests). A `lib/std` or `lib/pkg` module selects the tests whose closure (from `blink __module-deps`) or text names it, and the tests that read a whole lib dir; `src/`, `bootstrap/`, `scripts/`, `Taskfile.yml`, a lib data file, prelude modules and an empty diff fall back to the corpus sample. It skips what `task ci-fast` runs: the fmt goldens, typecheck-suite, rewrite-suite and the blink-test caps check. Do not trust it alone for a `src/`, formatter or typecheck edit. `task ci` stays the land gate
Release gate: `task ci-release` — regen + test + test-fmt + per-module invariants. Run at release points
Corpus: `task corpus` — every tests/test_*.bl compiled+run on its own under gen1 (the current source compiled by the pinned gen0); result in build/corpus.json; `task corpus-check` fails unless every file passes
Quick run: `build/blink run <file.bl>` — compiles and runs in one step. Prefer this over manual blinkc+cc. Use `build/gen1/bin/blink` when build/ is not seeded
Low-level (dev): `build/blinkc <file.bl> <output.c>` then `cc -o <binary> <output.c> -lm`
Archive-linked (dev): `build/blinkc --link-archive build/libblink_std.h <file.bl> <out.c>` then `cc -o <bin> <out.c> -Ibuild build/libblink_std.a -lm -lgc -pthread -Wl,--gc-sections`
Edit loop: while you change code, run only what the change touches. `task gen1`, then `build/gen1/bin/blink test tests/<file>.bl` for each test file near the change (the file you edit or fold a test into, and the files that cover the changed module: `rg -l '<symbol>' tests/`). Use `build/gen1/bin/blink run /tmp/<mvce>.bl` for a probe. `task ci-fast` (fixed corpus sample in place of the full corpus) is the optional middle step before a large land
Land: `task ci` once when the change is done, before the commit lands on main. A red ci sends you back to the edit loop on the failing rows (`rg -n 'run_fail' build/logs/ci.log`), not to another full ci after each fix
After modifying compiler sources: edit loop, then `task ci` to land; `task regen` then `task ci-release` at release points
Quiet gates (Claude): run a gate as `scripts/quiet.sh <task> [-- args]` (for example `scripts/quiet.sh ci`). It prints one PASS line, or up to 40 error lines and one FAIL line, and keeps the exit code. Humans run `task <name>` as before
Gate failed: read `build/logs/<task>.log` with `rg` or `offset`/`limit`, never whole. Each run overwrites its log

## Debugging

These commands work with a seeded build/ (see Bootstrap) or with `build/gen1/bin/blink` in place
of `build/blink`.

Inspect generated C: `build/blink build --emit c <file.bl>` — output goes to `build/<name>.c`
Trace compiler phases: `build/blink run --blink-trace typecheck <file.bl>` (also: lex, parse, mono, all)
Fine-grained trace: `BLINK_TRACE_CHANNELS=blink.<ch>[,blink.<ch>...|all] build/blink build --emit c <file.bl>`
(`build/blinkc` reads it too). Each compiler channel is a `trace.log("blink.<ch>", msg)` call
(`rg 'trace.log\(' src/`); a line reads `[trace:blink.<ch>] msg`. Read the call site for what a
channel means. The `blink.` prefix keeps the compiler's channels apart from a program's, but `all`
turns on both: trace the compiler with `blink build`, and do not use `all` with
`blink run --trace` when you pipe its stderr to jq.
Runtime trace: `build/blink run --trace <file.bl>` (NDJSON to stderr; filter with `--trace=fn:name,module:mod,depth:N`)
Debug build: `build/blink run --debug <file.bl>` — enables debug_assert, compiles with `-g -O0`

## Self-Hosting Bootstrap Protocol

The compiler compiles itself. `task regen` verifies by compiling the compiler twice (Gen1 + Gen2)
and diffing the output — they must match

`task ci` builds src with the pinned gen0, not with build/blinkc, so a regen
does not lock a feature in for the gate. Step 1 of each dance below is: add the feature, `task ci`.
Before src may use it, re-pin gen0 to a build that has it (new tag, GEN0_TAG in scripts/gen0_pin.sh, copy
into the compilers dir, publish the release asset: docs/codegen-rewrite/harness.md "Re-pin gen0"). `task regen` still proves the fixed point once build/ is seeded

Adding a new feature (2-step):
1. Add the feature to the compiler (parser/codegen/etc) → `task regen`
2. Now use the feature in compiler source code → `task regen`

Refactoring/breaking existing behavior (3-step):
1. Add new syntax/behavior alongside the old → `task regen`
2. Migrate compiler source to use the new way → `task regen`
3. Remove the old way → `task regen`

NEVER skip steps or combine them. Each regen locks in the previous change so the
compiler can still compile itself

## Design Panel

Feature discussions require the 5-expert panel (systems, web/scripting, PLT, DevOps/tooling, AI/ML)
Majority vote required. Record in DECISIONS.md. See OPEN_QUESTIONS.md for archive

## Task Tags

All tasks use `repo:blink` + one type tag:
- `type:bug` - write failing test → fix → regen → ci
- `type:feature` - plan → confirm → implement
- `type:project` - break down into subtasks
- `type:friction` - triage → create bug/spec/feature tasks
- `type:spec` - panel deliberation via `/deliberate`. This task type is specically for deliberating on programming language changes. Things that change the spec of the language itself. Things that effect blink users, not just this codebase. Not feature work. Spec "discussion".
- `type:chore` - carry out task

## Friction Log

When working on the compiler, log a br task whenever you hit:
- Spec ambiguity (unclear what correct behavior should be)
- Surprising behavior (spec says X but intuition expects Y)
- Missing features (spec doesn't address something the compiler needs)

Log with: `br add "<description>" -t repo:blink -t type:friction`
For blocking issues, use `type:bug` or `type:spec` directly instead of friction.

## Logging bugs
You can log bugs you find using `br add "<description>" -t repo:blink -t type:bug`.
Make sure you always provide a MVCE in the description for reproduction steps.
If you "work-around" the bug, you also need to add a task to `br` for cleaning up the workaround
once the bug is fixed, by making it depending on the bug ticket.

## Tests
Name a test for what it proves, not for a `br` ticket ID. `br` is local-only, so a ticket ID
(e.g. `7xgbh6`) means nothing to another reader or to this repo as training data — the same
reason `br` IDs stay out of commit messages and source comments. 
Keep the test-to-ticket link in a `br note`, not in
the file name or the test body.
Keep every test file name unique. `blink test` writes a fixture to `build/<basename>`, so two
files with the same base name collide. 
