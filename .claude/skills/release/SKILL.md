---
description: Release: Prepare and Ship a Blink Version
---

# Release: Prepare and Ship a Blink Version

Codify the full release process: version bump, docs update, CI, cross-compile, tag, GitHub release.

**Usage:** `/release` (auto-detects version bump) or `/release $ARGUMENTS` (force specific version like `0.7.0`)

---

## Step 1: Classify commits

Run `git log --no-merges $(git describe --tags --abbrev=0 --match 'v*')..HEAD --oneline` to list commits since the last release tag. The `--match 'v*'` matters: the repo also carries `gen0-*` pin tags, and without it `describe` picks the newest pin, not the release.

A range of a few hundred commits is too big to read in this session. Hand the read to one subagent, read-only: it reads every body, writes a per-commit classification file (sha, kind, user-facing, reason) and a draft section, and checks each claim against the tree. Check its draft before you edit anything.

**Read each commit body** with `git show --format=%B --no-patch <sha>` before classifying. Do not classify from subject alone — internal refactors routinely have user-sounding subjects. Past examples:

- "Resolve arena allocation semantics" — was spec-only, no user-visible change
- "Fix with-block leak" — was a `__blink_ev` codegen detail, invisible to users
- "Remove dead `__blink_ue_*` globals" — internal symbol cleanup

Classify each commit as **breaking**, **feature**, **fix**, or **chore** — then apply the filter in Step 1b.

## Step 1b: Filter for user-facing changes

Apply this filter before drafting notes. A commit is **internal** (drop from notes) if any of these apply:

- **Codegen plumbing.** Changes only in the codegen layer (`src/cg*.bl`, `src/ir.bl`, `src/mono.bl`, `src/layout.bl`, `src/cname.bl`) that don't add builtins/methods or alter emitted user-observable behavior. A fix that makes a program build or run right where it failed cc or gave wrong output is user-facing: keep one line per class of fix, not one per commit. Telltales: "Replace parallel arrays with struct pools", "Remove dead `__blink_*` globals", "Erase `tp_get_kind`", "Switch X dispatch from globals to evidence parameter".
- **Compiler-internal symbols.** Anything mentioning `__blink_ctx`, `__blink_ev`, `__blink_ue_*`, `tp_get_kind`, parallel arrays, struct pools, evidence passing, vtable plumbing. These names never appear in user code.
- **Spec / decisions only.** Commit body says "task ci is a no-op" or only touches `sections/`, `decisions/`, `OPEN_QUESTIONS.md`, `DECISIONS.md`.
- **Compiler-internal tooling.** ICE infra, fuzzer harness, negative test scaffolding, test-only helpers. Mention only if user-visible diagnostics changed.
- **External tooling adjacent to compiler.** GitHub Linguist entries, TextMate grammar, editor integrations — these don't ship with the binary and don't affect language behavior. Drop entirely.
- **Compiler perf.** Hash-map indexes, `#embed` lookup tables, scope cleanup. Aggregate into a single "Perf" line *only* if collectively significant; otherwise drop.
- **Stale comments / dead-code cleanup.** Drop.

A commit is **user-facing** (keep) if it:

- Adds/removes/changes a language construct, builtin, method, annotation, CLI flag, env var, or stdlib function the user can call.
- Changes a diagnostic the user will see (new error code, error becoming a warning or vice versa).
- Changes runtime behavior the user can observe in their program output, performance, or memory footprint without instrumenting the compiler.
- Fixes a bug whose symptom the user could reproduce in their own code (e.g. `Map.get_opt` losing inner type → real type errors in user code).

**When in doubt, ask:** *"Could a user write a program that behaves differently because of this commit?"* If no, drop it.

## Step 1c: Reframe before writing

For each kept commit, restate the change in terms of what the user does or sees, not what the compiler does internally.

- "Switch effect dispatch from globals to evidence parameter" → drop (internal codegen)
- "Fix with-block `__blink_ev` leak" → drop (internal symbol)
- "Add `NO_COLOR` env var support" → "`std.term` honors `NO_COLOR` per no-color.org" (names the user-visible surface, not the env var parser)

The output of Step 1c is the changelog content.

## Step 2: Recommend a version bump

Based on the filtered commits:

- Any breaking change → minor bump (pre-1.0) or major bump (post-1.0)
- New features → minor bump
- Only fixes/chores → patch bump

If `$ARGUMENTS` is provided, use that as the target version instead.

## Step 3: Confirm Version

Show the user:
- Current version (from `VERSION` file)
- Recommended version + rationale
- List of **user-facing** changes by category (i.e. the output of Step 1c)

Ask to confirm or override the version.

Warn if `VERSION` already matches the last tag (nothing to release).

## Step 4: Bump VERSION

Update the `VERSION` file to the confirmed version.

## Step 5: Update CHANGELOG.md

Prepend a new section to `CHANGELOG.md` (at repo root). Format matches prior entries — `## Breaking Changes (vX.Y.Z)` or `## What's New (vX.Y.Z)` with bullet-list body from Step 1c. If CHANGELOG.md has a `## Changes (unreleased)` section, fold its entries into the new section and remove that heading.

End every CHANGELOG heading for the release with `(vX.Y.Z)`. `task release` prints those sections as the GitHub release notes (`scripts/release_notes.sh`) and refuses to start when it finds none.

`CHANGELOG.md` is the single source of truth for release history. `blink llms` and `blink llms --full` do not print it. `blink llms --topic breaking` and `blink llms --topic new` print it. `llms.md`, `llms-full.md` and `llms-topics.md` hold no release history, so do not copy any into them.

Also bump the version in the header of `llms-full.md` (line 3, `**Compiler vX.Y.Z**`).

Also bump the Docker tag list in `llms.md` and `llms-topics.md` (the `Tags: \`latest\`, \`X.Y\`, \`X.Y.Z\`` line in the Install section).

## Step 6: Refresh the reference

The method tables, the builtin and namespace tables, the standard library, the CLI and the Docker tags are in `llms-topics.md`. The core `llms-full.md` holds syntax, types, rules and common errors. Check what changed since the last release tag (`git diff v<last>..HEAD -- <path>`):
1. **Builtin functions** — `is_builtin_fn` and `get_builtin_fn_ret` in `src/typecheck.bl` against the Builtin Functions topic.
2. **Builtin namespaces** — `is_builtin_namespace` in `src/typecheck.bl` against the Namespace Methods topic.
3. **Methods** — `is_builtin_method` in `src/typecheck.bl`, and the sealed ops traits (`StrOps`, `BytesOps`, `StringBuildOps`) in `lib/std/traits.bl`, against the per-type method tables (the `* Methods` topics).
4. **Stdlib** — `pub fn` in `lib/std/*.bl` against the Standard Library topic.
5. **CLI** — new flags and env vars (`src/cli.bl`, `build/gen1/bin/blink --help`) against the Build & Run topic.
6. **Diagnostics** — new codes in `ERROR_CATALOG.md` that a user can hit.

Add what is missing. Remove what no longer exists. Keep each file under its size cap (`task llms-caps`, spec 8.17): put new method text in `llms-topics.md`, not in the core. `src/codegen.bl` and `src/codegen_methods.bl` are gone since the codegen rewrite; do not look for `reg_fn`.

## Step 7: Review CLAUDE.md

Check that the Architecture and Build & Verify sections still name files and tasks that exist (`rg` each path and `task --list`). Update if needed.

## Step 8: Commit Prep

Stage all changes and commit with: `Prepare vX.Y.Z release`

## Step 8b: Scan for br IDs

br is local-only, so a ticket ID in pushed text means nothing to a reader. Before the push, collect every ID (`scripts/br_ids.sh list`, bare IDs of tickets and projects) and `rg -wf` them against the commit messages, the added lines and the added file names in `origin/main..HEAD`. Fix new hits in docs and changelog text. Report hits in `decisions/` and in existing test names to the user; never rename tests.

## Step 9: Push

Ask the user before the push: it is public. Then `git push origin main`.

## Step 10: Execute Release

Run `task release -- vX.Y.Z` from main once Step 9 pushed it.

It checks that the version is vX.Y.Z and equals `VERSION`, that CHANGELOG.md has its section, that HEAD is origin/main, and that origin has no tag vX.Y.Z. Then it dispatches `.github/workflows/release.yml` on main with that version and prints the run. It builds nothing on this machine.

The workflow runs `task ci-release` in parallel jobs and cross-compiles the four binaries. Only when every job passes does it create the tag vX.Y.Z on the commit it tested, create the GitHub release (binaries, `install.sh`, `llms-full.md`, notes from the CHANGELOG.md sections), and build the Docker image.

Watch the run with `gh run watch <run id>`. A red run leaves no tag and no release: fix the fault, push, and run `task release -- vX.Y.Z` again. "Re-run failed jobs" on the run is enough when the fault was in the runner, not the tree.

Run `task ci-release` on HEAD early, while Step 1 runs, so a failure shows before the release commit. A dispatch with no version (`gh workflow run release.yml --ref main`) runs the same gate on GitHub and releases nothing.

## Step 11: Verify

After the run is green, run `gh release view vX.Y.Z` and show the user the release URL. Then install the release on this machine with:

`curl -sSL https://github.com/blinklang/blink/releases/download/vX.Y.Z/install.sh | sh -s -- --version vX.Y.Z`

---

## Checklist

- [ ] VERSION bumped
- [ ] `CHANGELOG.md` updated with new release section (the unreleased section folded in)
- [ ] `llms-full.md` header `**Compiler vX.Y.Z**` bumped
- [ ] Docker tag list bumped in `llms.md` and `llms-topics.md`
- [ ] `llms-topics.md` builtins, namespaces and method tables match `src/typecheck.bl` and `lib/std/traits.bl`
- [ ] `llms-topics.md` stdlib docs match `lib/std/*.bl` pub functions
- [ ] `task llms-caps` passes
- [ ] New CLI flags, env vars and user diagnostics documented
- [ ] CLAUDE.md paths and tasks current
- [ ] No new br IDs in the pushed range
- [ ] `task ci-release` passes
- [ ] `task release -- vX.Y.Z` run is green (`gh run watch`)
- [ ] `gh release view vX.Y.Z` shows the release with binaries
- [ ] Installed with `install.sh --version vX.Y.Z`

### Anti-pattern check (reject the draft if any hit)

- [ ] No commit referencing `__blink_*` symbols in notes
- [ ] No "parallel arrays", "struct pools", "tp_get_kind", "evidence passing" in notes
- [ ] No external tooling (Linguist, TextMate, editor plugins) in notes
- [ ] Each line answers "what does the user do/see differently?"
