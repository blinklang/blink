# Codegen rewrite harness

This page tells you what the rewrite gate does, how to read its output, and
how to add a lint row. The gate is `task ci`. The old full gate is now
`task ci-release`.

## The compilers

- **gen0** is the pinned compiler, built from the tag that `GEN0_TAG` in
  `scripts/gen0_pin.sh` names, into `build/gen0/`. Run
  `task gen0` to build it, or `scripts/gen0_asset.sh fetch` to download
  it from the GitHub prerelease of that tag. It is a fixed binary per pin, so it
  is a reference, never a thing under test.
- **gen1** is the current source compiled by gen0. `task gen1` writes
  `build/gen1/bin/blinkc` and `build/gen1/bin/blink`. It fails when gen0
  exits nonzero or prints an `error[` line, because blinkc exits 0 on a
  type error. **The corpus runs under gen1**: a corpus run against gen0
  would measure gen0 and never move.

Both live in the installed layout (`bin/`, `lib/`, `share/blink/`, plus
top-level symlinks). The layout is load-bearing: `blink` resolves its
install root two directories up from `realpath(argv[0])`, so a flat
`build/gen1/blink` would resolve to `build/` and link whatever archive
sits there.

Do not export `BLINK_ROOT` when you run these binaries by hand. Each one
finds its stdlib and archive from its own path.

`build/gen1/share/blink/` holds gen1's own archive and header: `gen1.sh`
flattens this tree's `bootstrap/runtime_*.h` into `runtime.h`, then runs
gen1's own `blink __build-stdlib-archive` against the current `lib/std`
and repoints `libblink_std.{a,h}`, `skip_modules.txt`, `.archive-id` and `monolith.c`
at the result. Every gen1 compile therefore mixes gen1-emitted
user C with a gen1-built archive; the link to gen0's archive is cut.

### Re-pin gen0

1. Tag the commit `gen0-<N>` and set `GEN0_TAG` in `scripts/gen0_pin.sh`.
2. `BLINK_GEN0_FORCE=1 task gen0` builds the pin into `build/gen0/`. Copy
   it into the known-good compilers dir and add it to `MANIFEST.txt`.
3. `scripts/gen0_asset.sh pack <dir>` writes
   `blink-gen0-<N>-linux-x86_64.tar.gz` and its `.sha256`. Set
   `GEN0_ASSET_SHA256` in `scripts/gen0_pin.sh` to the value it prints.
4. Push the tag, then publish the asset as a prerelease that is never the
   latest release. Neither the tag nor the prerelease starts a workflow:
   only a dispatch starts `.github/workflows/release.yml` (`task release`),
   and only that workflow starts the Docker image build:
   `gh release create gen0-<N> --verify-tag --prerelease --latest=false --notes "Bootstrap seed, not a user release." <dir>/*`
5. Check the download: `BLINK_GEN0_FORCE=1 scripts/gen0_asset.sh fetch`.

A runner without the asset cannot build the tree, so publish it before the
commit that moves the pin reaches `main` on GitHub.

## The tasks

| Task | What it does | Fails when |
| --- | --- | --- |
| `task ci` | The rewrite gate. First `gen1`, `ratchet` and the gate self-tests (`test-ratchet`, `test-lint`, `test-corpus`, the impact-gate self-test `scripts/test_ci_impact.sh`, `test-fmt-semantic`, `commit-messages`, `test-commit-messages`, the warning gate's self-test `scripts/test_check_build_warnings.sh`, the check-clean self-test `scripts/test_check_clean.sh`, the spec-examples self-test `scripts/test_check_spec_examples.sh`, and the spec-ref gate `spec-refs` with its self-test `scripts/test_check_spec_refs.sh`, the size gate `llms-caps` with its self-test `scripts/test_check_llms_caps.sh`) and `corpus-per-module-slice-drift` run at once. Then `corpus` with the per-module slice, with formatter goldens and idempotency with gen1, `warning-gate`, `check-clean` and `spec-examples` beside it, then `corpus-check`, `corpus-per-module-slice-check`, `suites-in-corpus`. | Any step fails. |
| `task gen1` | gen0 builds `src/blinkc_main.bl` and `src/cli.bl` into `build/gen1/bin/blinkc` and `build/gen1/bin/blink`. `task gen1`, `task ci-impact` and `task ci-fast` set `BLINK_GEN1_PER_UNIT=1`: gen0's `blink build` emits one C file per module and takes each unchanged object from the object cache. `BLINK_CACHE_DIR=` turns the cache off, and an exported empty `BLINK_GEN1_PER_UNIT=` turns the form off. That form keeps the last per-unit gen1 when no input changed (`scripts/gen1_stamp.sh`); `BLINK_GEN1_STAMP=0` turns that off. Every other gate, and any run with `CI` set, builds the whole unit: gen0's `blinkc` emits each binary as one C file. `task ci` and `task ci-release` stop when the switch is exported. Self-test: `scripts/test_gen1.sh`. | Nonzero exit, an `error[` line, no output, or a link error. |
| `task warning-gate` | gen1 runs `blink check --strict --json` on `src/cli.bl` and `src/blinkc_main.bl`. It prints each distinct warning site as `file:line:col code name: message` (a site that both entry points reach counts once). It reads gen1, not gen0, because gen0's lint is older than the tree. | Any warning (exit 1), or a check that did not run clean: an exit other than 0 or 1, an error or ice row, a status line that does not match the exit, a row it cannot read, or a `--strict` exit code that disagrees with the JSON warning rows it read (exit 2). |
| `task check-clean` | Runs `scripts/check_list_shrink.sh` on both lists, then gen1 sweeps `tests/check_clean/`, `examples/*.bl` and `examples/with_deps/` with `scripts/check_clean.sh`. The sweep copies each program to a private dir and runs from there: `blink check`, then `blink build -o`. It builds a package from its root. It does not judge a program in `tests/check_clean/` that check rejects. A build that exits 0 with the no-main note and no output counts as a library. The sweep skips when its sources do not change; the shrink check always runs. The script header states what the row does not cover. | A program passes check and then gives an ICE, a stop outside the §6.7.3 list, a signal, a time limit, exit 0 with no executable output and no no-main note (§6.7.7), or the no-main note with an output, and it is not on `scripts/check_clean_known_failures.txt`. Check rejects an example that is not on `scripts/check_clean_rejected_examples.txt`, or gives other error names than its line, or accepts a listed example. A listed program builds, check rejects it, or it stops at a name other than its line names. A list gains a path since `main`, or the shrink check cannot name a range (exit 2). |
| `task spec-examples` | Runs `scripts/check_list_shrink.sh` on `scripts/spec_examples_known_failures.txt`, then runs each ` ```blink ` block of `sections/*.md` alone through gen1 `blink check --json` with `scripts/check_spec_examples.sh`. A plain block must pass. A block that names an `error[X]` in a comment must give exactly the errors it names. The words `fragment`, `package=<dir>` and `pending` after ` ```blink ` change the rule; the script header defines them and states what the row does not cover. The sweep skips when its sources do not change; the shrink check always runs. | A block breaks its rule and its text is not on the list, a listed block changes its result or its text, an ICE, a signal or a time limit that no line accepts, or the list has a new key (exit 1). The row cannot judge (exit 2). |
| `task llms-caps` | Runs `scripts/check_llms_caps.sh`: `llms-full.md` is at most 46000 bytes, `llms.md` at most 6144, and each `## ` section of `llms-topics.md` at most 12288 (spec 8.17). Counts bytes. It has no allowlist. It prints each file or section over its cap, then the bytes per section, largest first. It needs no compiler. | A file or section is over its cap (exit 1), or a file is missing (exit 2). |
| `task spec-refs` | Runs `scripts/check_spec_refs.sh` on `sections/*.md`, `ERROR_CATALOG.md`, `llms.md`, `llms-full.md`, `llms-topics.md` and `src/diagnostics.bl`. Each `§N` ref and each prose `section N.N` ref must name a numbered heading in `sections/`, the headings must nest, and the `ERROR_CATALOG.md` tables must have a valid format. It prints each broken site as `file:line ref -> reason`. It needs no compiler. | A ref or heading is wrong (exit 1), or it cannot read an input (exit 2). |
| `task bytes-table` | Runs `scripts/check_bytes_table.sh`. Each `mut self` row of the `Bytes` table in `sections/03_types.md` 3.2.3 must be a `mut b: Bytes` function in `lib/std/bytes.bl`, and each row marked *grows* must carry `@grows`, in both directions. It prints each difference. It needs no compiler. | The two sides differ (exit 1), or it cannot read a side (exit 2). |
| `task corpus` | Compiles and runs every `tests/test_*.bl` on its own under gen1. Writes `build/corpus.json`. Then runs the lint. | Never for a test result. Only when the lint fails. |
| `task corpus-check` | Reads `build/corpus.json`. Prints the known-failure count for information. | A file does not pass, or the run does not cover every `tests/test_*.bl` file. |
| `task corpus-per-module-slice-drift` | Runs `scripts/corpus_per_module_slice_select.sh` and compares its picks with `scripts/corpus_per_module_slice.txt`. | The rule picks a file the list neither runs nor excludes (the failure names it and the refresh command), the list runs a file the rule does not pick and no `# manual` marks, or an `# exclude` line names a file the rule does not pick or the list also runs. |
| `task corpus-per-module-slice-check` | Reads `build/corpus_per_module_slice.json`, which the ci corpus sweep writes, against `scripts/corpus_per_module_slice.txt` (see "The per-module slice"). | The list is gone, is empty, or names a file that does not exist; a listed file has no record or does not pass; a passing file did not build in units. |
| `task ci-fast` | The branch gate: every step of `ci`, with `corpus-sample` in place of `corpus` and `corpus-check`. | Any step fails. |
| `task ci-impact` | The mid-loop gate: `ratchet`, the gate self-tests, `warning-gate`, `handle-op-decls`, `check-clean`, `spec-examples`, `lint` and the stdlib registry check, with the corpus rows the diff from `BASE` (default `main`) can reach in place of the corpus: `scripts/ci_impact.sh`. It does not run the formatter goldens, `typecheck-suite`, `rewrite-suite`, the blink test caps check, `corpus-check`, `corpus-per-module-slice-check` or `suites-in-corpus`. It never replaces `task ci`. | Any step fails, a row it selects fails, or the resolver gives no usable answer (exit 2). |
| `task corpus-sample` | Compiles and runs the files in `scripts/corpus_sample.txt` under gen1 and holds the pass count to the `# floor:` line in that list. Writes `build/corpus_sample.json`. | Fewer files pass than the floor. It names them. |
| `task lint` | Runs `scripts/lint_codegen.sh`, the twelve rows below. | A row rises above its limit, or a row in debt rises above the previous commit or on any commit of the branch. |
| `task commit-messages` | Runs `scripts/lint_commit_messages.sh` over `main..HEAD`, or over `HEAD^..HEAD` when HEAD is on main, so the main gate checks a merge message and every commit it brought. It matches every token that `br` lists as a ticket or project id. Without `br` it checks only the forms `br <id>`, `ticket: <id>` and `#<id>`, and says so. | A message names a br id. |
| `task test-lint` | Runs `scripts/test_lint_codegen.sh`: each row goes red on a fixture. | A row does not catch its construct. |
| `task ratchet` | Debt counts over the whole compiler (see below), then the lint. | A count rises, on the tip or on any commit of the branch, or a zero-gate row is not zero. |
| `task suites-in-corpus` | Reads `build/corpus.json` and requires every file of the typecheck and rewrite suites to be there with status `pass`. The corpus runs each of them under gen1, so `task ci` uses this check in place of the suite runs; `task ci-fast`, which has no full corpus, runs the suites. | A suite file is missing or did not pass, a suite selects no file, or the JSON is not from gen1 at this commit and blinkc hash. |
| `task typecheck-suite` | Runs the files in `scripts/typecheck_suite.txt` under gen1. They assert typechecker behaviour by RUNNING: their probes compile programs in process through this tree's typechecker, against this tree's `lib/`. Writes `build/typecheck_suite.json`. | Any file does not pass. |
| `task rewrite-suite` | Runs every rewrite unit-test file under gen1: `tests/test_cg_*.bl`, `test_layout_*.bl`, `test_cname_*.bl`, `test_ir_*.bl`, minus `scripts/rewrite_suite_exclude.txt`. Writes `build/rewrite_suite.json`. | Any file does not pass, a prelude root is missing, one of the four prefixes matches no file, the exclude file is gone, or an exclude line names a file that does not exist or that the glob does not select. |
| `task ci-release` | The old full gate: self-host regen, `blink test`, per-module invariants, installed smoke, `corpus-per-module`. | Any step fails. |
| `task corpus-per-module` | Runs the corpus with `CORPUS_PER_MODULE=1`: every build is per-module and no build links the compiler archive. Writes `build/corpus_per_module.json`, then runs `scripts/corpus_per_module_check.sh`. | A file fails that `scripts/corpus_per_module_known_failures.txt` does not name, a named file passes or does not exist, a passing file did not build in units, or the run does not cover every `tests/test_*.bl` file. |

The formatter step in `task ci` runs the golden and idempotency checks
only. The semantic check compiles and runs every formatted test, and
those binaries call the relative `build/blink`, which only a release
build provides. `task test-fmt` and `task ci-release` run all three.

## The rewrite unit suite

`task rewrite-suite` runs `scripts/rewrite_suite.sh`. These files test the
rewrite layer directly: `cg_*`, `layout`, `cname` and `ir`. They test it by
RUNNING, under gen1, with this tree's `lib/` as the prelude, so the suite
measures this tree's rewrite sources and stdlib.

The file list is a glob over four prefixes, not a list file: a new test file
joins the suite by existing, and nobody can forget it. To keep a file out,
name it in `scripts/rewrite_suite_exclude.txt` with a reason above the line.
A line there must name a file that exists and that the glob selects, or the
suite stops; an exclusion that names no file hides a file instead of skipping
it. Each prefix must also match at least one file, or a whole group could
leave the suite and the other three would still report ok.

The suite runs through `corpus.sh --only`, so each file gets the same private
sandbox the corpus gives it, and the row fails unless every file passes.

Every one of these files compiles a probe program in process, which needs the
`std.*` prelude. A compiler resolves it from `<dir of argv[0]>/lib/std`, then
`$BLINK_ROOT/lib/std`, then the embedded registry — and a test binary leaves
the registry empty. So a test binary with neither directory compiles nothing,
reports no error the probe reads, and its assertions hold over an empty
program. The suite checks both roots and stops when one is missing: the
compiler's own `lib/`, which `corpus_one.sh` links beside the `blinkc` in each
sandbox, and `build/lib`, which serves the same file run straight from the
checkout root. The script removes the old `.bl` files and copies `lib/std` and
`lib/pkg` into `build/lib` on every run, so neither an edit nor a deleted
module under `lib/` can leave a stale prelude behind; it copies rather than
links because `bootstrap.sh` copies into the same place and a link to `lib/`
would make that a copy onto itself. A `build/lib` that already points at
`lib/` needs no copy and gets none. A `build/lib`, `build/lib/std` or
`build/lib/pkg` that links somewhere else stops the run, because the copy
would write into a tree the run was never asked to touch.

`corpus_one.sh` stops a file the same way when the compiler under test has no
`lib/std`, so `task corpus` and `task typecheck-suite` cannot run a probe over
an empty program either.

## How the corpus runs a file

Each file gets its own work directory under `build/corpus/work/<name>/`.
That directory holds links to `tests/`, `src/`, `lib/`, `bootstrap/` and
`blink.toml`, and a private `build/` whose `blink` and `blinkc` point at the
compiler under test. The compiler writes the objects of a native dependency to
`build/native-cache/`, so those are private too. This is why the corpus can run in parallel: no two
files share an object cache, and a test that calls the relative path
`build/blink` reaches the compiler under test.

Test scratch files are not in the work directory. Each file also gets a private
`TMPDIR` made with `mktemp -d` (inside one root that
`corpus.sh` makes under the caller's `TMPDIR`, or `/tmp`, and removes at the end
or when a signal stops the sweep). A test gets its scratch dir from
`compile_test_helpers.scratch_root()`. `blink test` names a dir
`$TMPDIR/blink-test-<runner pid>-<index>` for each test binary, passes it in
`BLINK_TEST_SCRATCH_DIR`, and removes it when the binary ends. Without that
variable, `scratch_root()` uses `$TMPDIR/blink-test-<pid>`, unique for each
test process. `corpus_one.sh` removes its private `TMPDIR` when the file ends.
A binary that you run by hand leaves its dir; delete it yourself.

Each test binary runs in a network of its own (`scripts/private_net.sh`): loopback is up,
no other host is there, and a fixed port cannot clash with another program or another
sweep. The binary keeps your uid and has no more rights than you. On a machine that
refuses user namespaces the rows run on the machine's network, and `corpus.sh` prints one
line that says so. The corpus stamp of `task ci` holds which of the two it was, so a pass in
one does not skip the sweep in the other. `CORPUS_PRIVATE_NET=0` turns the private network
off. `blink test` does not use it.

The pass rule is the same as `blink test`: make a `--debug` test build
(`blink __test-build`), then run the binary. It runs the tests and never
main. A file with a `fn main(` and no `test` blocks gets a plain build and
runs as a program. `blink test tests/` skips
such files; the corpus does not.

Logs are in `build/corpus/logs/<name>.build.log` and `<name>.run.log`. A
per-module slice row of the same file uses the key `<name>.pm` for its work
directory, logs and record.

The sweep runs `scripts/default_jobs.sh` workers unless `CORPUS_JOBS` says
otherwise: the CPUs this process may use when a quota or an affinity mask
limits them (12 under `blink-gates.slice`), else half the machine. One job is
one file, with its slice row after its own row when it has one. A lock per
file keeps its two rows apart even outside the sweep, because some tests write
fixed paths under `/tmp`. Jobs start longest first, by the seconds in the JSON
the run replaces, so no long file starts last.

A `test.failing` block is a witness for a known bug. The test binary
reports it `ok` when the witness fails and `FAIL` when it passes, so the
corpus records a file as `pass` only when every `test` block passes and
every `test.failing` block still fails. A bug fix that makes a witness
pass therefore shows as `run_fail` until the block becomes a plain `test`.

## How to read corpus.json

The file has a header and one record per test:

```json
{
  "compiler": "build/gen1",
  "blinkc_sha256_prefix": "249d975c5ad34338",
  "git_head": "9a372b49",
  "generated_utc": "2026-09-10T17:00:00Z",
  "wall_seconds": 110,
  "total": 1192, "passed": 1190, "compile_fail": 2, "run_fail": 0, "timeout": 0,
  "files": [
    {"file": "tests/test_x.bl", "status": "pass", "seconds": 1.20, "first_error_line": ""}
  ]
}
```

`status` is one of `pass`, `compile_fail`, `run_fail`, `timeout`.
`first_error_line` is the first diagnostic or failure line from the log,
cut to 300 characters. Useful queries:

```sh
jq -r '.files[] | select(.status != "pass") | "\(.status) \(.file): \(.first_error_line)"' build/corpus.json
jq -r '.files | sort_by(-.seconds) | .[:10][] | "\(.seconds)s \(.file)"' build/corpus.json
```

To rerun a subset, write the file names to a list and run
`scripts/corpus.sh --only <list>`. The result goes to
`build/corpus_subset.json` and does not touch `build/corpus.json`. A subset run
exits 1 when any listed file fails and 2 when the run itself failed. A full
run exits 0 with failing files, because corpus-check judges it.
`scripts/test_corpus.sh` proves these exit codes.

## The per-module corpus

The per-module path is blink's default, but `task corpus` exports
`BLINK_PER_MODULE=0` and `BLINK_COMPILER_ARCHIVE`, and under the archive even
`--per-module` builds one unit, so that run never takes the per-module path.
`CORPUS_PER_MODULE=1 scripts/corpus.sh` is a second mode for that path. It
builds no compiler archive and exports `BLINK_PER_MODULE=1`, so the program
each file builds is per-module, and so is each program the test builds
through `blink build`, `run` or `test`. A test that wants one unit asks for it
in its own command. `BLINK_JOBS` defaults to the CPU count over the worker
count. The lint does not run in this mode.

Each record has `"per_module": true` when the build left a
`build/<name>.units/` directory. The header has `per_module` (the mode) and
`per_module_built` (the count of such records). A subset run writes
`build/corpus_per_module_subset.json`.

The files that import the compiler modules build the compiler in units of
their own. The first full run under `blink-gates.slice` took 283 s wall
and 2442 s CPU, against 70 s and 805 s for `task corpus`. So `task ci` does
not run it, and `task ci-release` does.

A known failure in this mode goes in
`scripts/corpus_per_module_known_failures.txt`, with its cause in a comment
above the path. A `test.failing` block would change the test for both modes.
`scripts/corpus_per_module_check.sh` fails when a listed file passes, so the
fix that makes it pass also takes it off the list.

## The per-module slice

`task ci` runs a slice of the per-module corpus inside its corpus sweep:
each file in `scripts/corpus_per_module_slice.txt` runs a second time on the
per-module path (`BLINK_PER_MODULE=1`, no compiler archive, `BLINK_JOBS` the
CPU count over the worker count). The records go to
`build/corpus_per_module_slice.json`, and `task corpus-per-module-slice-check`
holds them to the same rules as `scripts/corpus_per_module_check.sh`, the
known-failures list included.

`scripts/corpus_per_module_slice_select.sh` prints the files the rule picks;
its header states the rule. In short: the rule picks every file that tests
the per-module build, its emit or unit reuse, or the obj cache, by name. It
picks every file that imports a module outside std and the compiler and does
not use the CLI to build such a program or to run `blink test`: its own row
builds several units, and costs little. Of the files that build a program of
more than one module through the CLI, and of the files that run `blink test`
through the CLI, it picks a fixed sample of each, chosen by a hash of the path,
so a new or renamed test moves no other test into or out of the sample. The
full per-module run in `task ci-release` runs every file, so ci needs only a
sample of these. A file that imports only the compiler is one program, and in
units it costs seconds a file, so ci does not run it on the per-module path at
all. The rule also reads the test body. A file whose every build names its mode,
by `--per-module` or by an env that sets or drops `BLINK_PER_MODULE`, already
builds per module in its ordinary row, so the slice leaves it out unless it
imports a helper module. A file that builds in the default mode and also with
`--no-per-module` is always in the slice, because only its slice row builds the
default half per module. A build the reader cannot tie to a mode counts as a
default-mode build, so a doubtful file stays in. A file the rule picks whose slice row adds nothing has a line `# exclude <path>: <why>` in place of its path. A file
picked by hand has `# manual` after its path. `task ci` runs
`scripts/corpus_per_module_slice_drift.sh`, which fails when the rule and the
list disagree, so a new test the rule picks cannot miss the slice unseen.

On the commit that added it, the slice was 157 files, and it added about 13 s
wall and 164 s CPU to `task ci` under `blink-gates.slice`. It grew to 356
files; the commit that cut it to the per-module tests and a sample took it to
191 files, from about 768 s of row time to about 390 s. The body rules took it
to 99 files and about 250 s.

## The corpus sample

The full corpus is too slow for a branch gate, so `ci-fast` runs a fixed
sample instead: `scripts/corpus_sample.txt`, files that pass on main, grouped
by the feature each one uses (effects, closures, stdlib imports, generics,
match, containers, and programs with none of those). The point is coverage of
producers, not of counts: a slice that breaks a working program loses a whole
program on its own branch instead of on main.

The list carries its own pass floor on a `# floor: N` line, so the files and
the number they must reach move in one commit. Every file in it passes on
main, so the floor is the length of the list.

When a slice makes more of the sample pass, the runner says so and asks for
the floor to move up. Refresh the list from a green main corpus run, keep the
groups balanced, and never drop a file to make a branch green.

## The lint rows

`scripts/lint_codegen.sh` scans `src/layout.bl`, `src/cname.bl`,
`src/mono.bl`, `src/ir.bl`, `src/cg.bl` and `src/cg_*.bl`. The driver
`cg.bl` is named on its own because `cg_*.bl` does not match it, and a
driver outside the scope escapes every row. A file that does not exist
yet counts as empty. L10 alone reads every `src/*.bl`. Tests and docs
are never scanned.

| Row | Name | Limit | Catches |
| --- | --- | --- | --- |
| L1 | `ct_or_string_types` | 0 | `CT_*`, `type_from_name`, the `tp_*` pool, `sv_tp`, `.ctype`, `.sname` |
| L2 | `sentinel_answers` | 0 | `TYPE_UNKNOWN`, the `if x >= 0 { x } else` fallback (`x` may be a field path), a tid coalesced with `??` |
| L3 | `module_let_mut` | 8 | Mutable module globals in the scanned files, pub or not |
| L3 | `pub_let_mut_unlisted` | 0 | A pub mutable global whose name is not in `scripts/lint_pub_let_mut_allow.txt` |
| L4 | `typename_compares` | 0 | A type name compared as a string |
| L5 | `no_infer` | 0 | A call to any `infer_*` function |
| L6 | `layout_outside_layer` | 0 | A C type spelled outside `layout.bl`, `cname.bl` and `cg_print.bl`; a `TyKind` test inside `cg_print.bl` |
| L7 | `single_producer` | 0 | A name producer defined twice anywhere in `src/`, or missing while its owner file exists. The `PRODUCERS` table names the producers of `cname.bl` and `layout.bl` as they are spelled today; a producer of the deleted codegen with no successor is not listed |
| L8 | `import_dag` | 0 | An import that goes the wrong way in the layer order. The `layout.bl` and `cname.bl` edges come from `scripts/lint_import_dag.sh`, the printer's from `scripts/lint_print_imports.sh` when it exists |
| L9 | `fn_length` | 0 | A function longer than 80 lines |
| L10 | `br_ids_in_source` | 0 | A br ticket or project id in any `src/*.bl`: a token in the list `scripts/br_ids.sh` gives, in any case, or a prefixed shape such as `br <id>` |
| L11 | `untested_pub_fns` | 0 | A `pub fn` in the reading layer or mono that no test names |
| L12 | `hand_match_wildcards` | 0 | A catch-all arm (`_`, a bare binder or a tuple of those, guarded or not) in a match over `BuiltinLower`, `BuiltinHand` or a by-hand payload enum, so a new row or op cannot fall through to a guess |

Each row has a threshold, a stored baseline (`scripts/lint_codegen_baseline.txt`)
and a previous-commit count. The gate is: `now` must not be above
`max(threshold, baseline)`, and a row above its threshold must not be
above the previous commit. A row under its threshold may grow up to the
threshold. The previous-commit rule also holds for every commit on the
branch (`main..HEAD`), each against its parents, so a rise that a later
commit pays back still fails. `scripts/ratchet.sh` walks the branch the same
way. A row above its threshold but not rising shows `DEBT`. This is
how `mono.bl`, which exists today with violations, can be gated without
being rewritten first. `OVER` and `UP` mean the run failed; the matching
lines print under the table.

The ratchet keeps these rows over the whole compiler in
`scripts/ratchet.sh`:

- `br_ids_in_source`: zero gate. A line in `src/*.bl` or `Taskfile.yml`
  that holds a br id, counted as L10 counts it.
- `br_ids_in_tests`: zero gate. The same count over every line of
  `tests/**/*.bl`, in the live tree only.
- `module_let_mut`: every column-0 `let mut`, pub or not, in `src/`.
- `typecheck_module_let_mut`: the same count in `typecheck.bl` alone.
- `layout_decline_unhandled`: zero gate. A `decline_reason` read outside
  `layout.bl` with no `diag_ice` within the next three lines.
- `cg_name_string_compares`: a method, trait or fn name compared with a
  string or with a named constant, on the codegen surface the lint scans.
- `fallback_idiom`: `if x >= 0 { x } else` in `src/`.
- `typecheck_str_keyed_tables`: module-scope `Map[Str, _]` tables in
  `typecheck.bl`.
- `typecheck_unguarded_body_reads`: a walk of a fn body, or a read of the
  module state a value touches, in `typecheck.bl`. One that starts inside
  another walk has no end when the body leads back to itself, so new code
  goes through `tc_er_body_row` or `tc_er_value_touches`. The row counts
  `tc_er_walk` and `tc_names_effect` with `node_body(..)` as the argument,
  and each call of `tc_er_walk_fn` or `tc_state_value_notes`. It does not
  catch a body that is held in a local first, `let b = node_body(f)` and
  then `tc_er_walk(program, b, ..)`, a new helper that does the walk, or a
  new recursive reader with another name. A reviewer must look for those.

The `module_let_mut` row scans all of `src/` on purpose. It used to name the
old codegen files, so deleting them would have driven it to 0 by
construction and it would then have gated nothing. Over the whole surface
it is a real non-increasing cap: the baseline is the honest current count,
and a new mutable module global anywhere in `src/` fails the row. It
counts globals that are not pub, because a global need not be pub to be
shared state. The codegen-surface half of the rule stays in lint rows L3,
which cap the count and hold pub globals to an allowlist.

## How to add a lint row

1. Add the row to the `ROWS` table at the top of `scripts/lint_codegen.sh`:
   `L<n> <name> <threshold>`.
2. In `compute_rows`, write the matching lines to `"$det/<name>.txt"`. Use
   `scan '<perl regex>' "$@"` for a plain grep, or a loop for anything
   more.
3. Prove the row red: put a violation in a throwaway `src/cg_zzz.bl`, run
   the script, and check that the row shows `OVER`. Remove the file.
4. Run `scripts/lint_codegen.sh --update` to add the row to the baseline.
   The previous-commit check does not apply to a row that commit did not
   define, so a new row with a nonzero count does not fail on its first
   commit.
5. Add the row to the table above.

To allow a new pub mutable global, add a line to
`scripts/lint_pub_let_mut_allow.txt`: the name, then its role. The count
row still holds every global, pub or not, and its cap stays 8. The list names globals that EXIST: a stage that has not landed
adds its line in the commit that adds the global, so the file can never
pre-approve a name nobody has had to justify yet.
