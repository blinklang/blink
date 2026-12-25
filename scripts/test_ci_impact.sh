#!/bin/bash
# Proves scripts/ci_impact.sh picks the rows a diff can reach: module users by closure and by
# text, the fallback for a compiler change or a prelude module, a changed test, and the always
# rows alone for a docs diff. Runs --plan in a throwaway root with a stub compiler, so it takes
# a second, needs no gen1, and runs no row.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0

R="$WORK/root"
mkdir -p "$R/scripts" "$R/tests" "$R/lib/std" "$R/lib/pkg" "$R/examples" "$R/bin"
cp scripts/ci_impact.sh scripts/default_jobs.sh "$R/scripts/"
cp scripts/corpus_sample_floor.sh "$R/scripts/"
printf '# floor: 1\ntests/test_sample_row.bl\n' > "$R/scripts/corpus_sample.txt"

printf 'fn main() {\n}\n' > "$R/tests/test_sample_row.bl"
printf 'fn main() {\n}\n' > "$R/tests/test_plain_program.bl"
printf 'import std.path\n\nfn main() {\n}\n' > "$R/tests/test_reads_path.bl"
printf 'import std.fs\n\nfn main() {\n}\n' > "$R/tests/test_reads_fs_which_reads_path.bl"
# The only mention of std.path is inside a string, so no closure holds it.
printf 'fn main() {\n    let p = "fn main() {} // import std.path"\n}\n' > "$R/tests/test_path_only_in_a_string.bl"
printf 'import pkg.lockfile\n\nfn main() {\n}\n' > "$R/tests/test_reads_lockfile.bl"
mkdir -p "$R/src"
printf 'import std.path\n\npub fn helper() {}\n' > "$R/src/helper.bl"
printf 'import local.helper\n\nfn main() {\n}\n' > "$R/tests/test_reads_path_through_a_src_module.bl"
for t in test_typecheck_every_std_type_is_clone test_no_std_archive_member_calls_a_kept_fn_or_a_blink_symbol_the_archive_lacks test_a_builtin_decl_names_its_table; do
    printf 'fn main() {\n}\n' > "$R/tests/$t.bl"
done
printf 'import std.path\n\nfn main() {\n}\n' > "$R/examples/demo.bl"
printf 'pub fn join() {}\n' > "$R/lib/std/path.bl"
printf 'import std.path\n\npub fn open() {}\n' > "$R/lib/std/fs.bl"
printf 'pub fn len() {}\n' > "$R/lib/std/str.bl"
printf 'pub fn read() {}\n' > "$R/lib/pkg/lockfile.bl"
# Readers of a whole library dir, and of one named non-module file.
printf 'fn main() {\n    let names = fs.list_dir("lib/std")\n}\n' > "$R/tests/test_reads_the_std_dir.bl"
printf 'fn main() {\n    let t = fs.read("lib/std/audits.toml")\n}\n' > "$R/tests/test_reads_the_audit_file.bl"
printf 'fn main() {\n    let t = fs.read("lib/std/pins.toml")\n}\n' > "$R/tests/test_reads_only_the_pins_file.bl"
printf '[A-1]\n' > "$R/lib/std/audits.toml"
printf '[x]\n' > "$R/lib/std/pins.toml"

# A stub for `blink __module-deps`: an entry's closure is itself, the prelude (str), and each
# `import std.X` / `import pkg.X` line followed through lib/.
cat > "$R/bin/blink" <<'STUB'
#!/bin/bash
root="$(cd "$(dirname "$0")/.." && pwd)"
[ "$1" = "__module-deps" ] || exit 2
shift
# A run records the BLINK_ROOT it saw, so a test can see the resolver ran without one.
echo "${BLINK_ROOT-unset}" >> "$root/blink_root.seen"
closure() {
    local f="$1" m
    grep -E '^import local\.' "$f" 2>/dev/null | sed -E 's/^import local\.([a-z_]+).*/\1/' | while read -r m; do
        echo "src/$m.bl"
        closure "$root/src/$m.bl"
    done
    grep -E '^import (std|pkg)\.' "$f" 2>/dev/null | sed -E 's/^import (std|pkg)\.([a-z_]+).*/\1 \2/' | while read -r k m; do
        echo "$root/lib/$k/$m.bl"
        closure "$root/lib/$k/$m.bl"
    done
}
for e in "$@"; do
    printf '%s\t%s\n' "$e" "$e"
    if [ "$(basename "$e")" = empty.bl ]; then
        [ -n "${STUB_FAIL_PROBE:-}" ] && exit 3
        [ -n "${STUB_EMPTY_PROBE:-}" ] && continue
    fi
    [ -n "${STUB_NO_LIB:-}" ] && continue
    if [ -n "${STUB_EMBEDDED:-}" ]; then
        printf '%s\t%s\n' "$e" "<embedded:std/path.bl>"
        continue
    fi
    printf '%s\t%s\n' "$e" "/stub/build/gen1/bin/lib/std/str.bl"
    closure "$e" | sort -u | while read -r f; do printf '%s\t%s\n' "$e" "$f"; done
done
STUB
chmod +x "$R/bin/blink"

plan() { # plan <changed paths...>; prints the --plan output
    printf '%s\n' "$@" > "$WORK/changed.txt"
    (cd "$R" && CI_IMPACT_BLINK="$R/bin/blink" CI_IMPACT_JOBS=2 ./scripts/ci_impact.sh --plan --changed "$WORK/changed.txt" 2>&1)
    echo $? > "$WORK/rc"
}
rc() { cat "$WORK/rc"; }
has() { printf '%s\n' "$out" | grep -qxF -- "$1"; }
check() { # check <name> <condition result 0|1>
    if [ "$2" -eq 0 ]; then echo "ok: $1"; else echo "FAIL: $1"; printf '%s\n' "$out" | sed 's/^/    | /'; fail=1; fi
}
yes_row() { has "  $1"; check "$2" $?; }
no_row() { has "  $1"; [ $? -ne 0 ]; check "$2" $?; }
no_line() { printf '%s\n' "$out" | grep -q -- "$1"; [ $? -ne 0 ]; check "$2" $?; }

ALWAYS=tests/test_a_builtin_decl_names_its_table.bl

# The rows beside the plan and the other gates share its memory, so the closure processes
# must not take the full worker count of a machine with many CPUs. The stubs give the CPU
# count and record how many processes xargs may run.
mkdir -p "$WORK/shim"
printf '#!/bin/sh\necho 64\n' > "$WORK/shim/nproc"
cat > "$WORK/shim/xargs" <<STUB
#!/bin/bash
while [ "\$1" != -P ]; do set -- "\${@:2}" "\$1"; done
echo "\$2" >> "$WORK/procs"
STUB
chmod +x "$WORK/shim/nproc" "$WORK/shim/xargs"
procs() { # procs <env...>: how many closure processes a plan may run at once
    : > "$WORK/procs"
    echo lib/std/path.bl > "$WORK/changed.txt"
    (cd "$R" && env -u CI_IMPACT_JOBS -u BLINK_GATE_MEMORY_MAX -u BLINK_GATE_WORKER_MEMORY PATH="$WORK/shim:$PATH" \
        CI_IMPACT_BLINK="$R/bin/blink" "$@" ./scripts/ci_impact.sh --plan --changed "$WORK/changed.txt" > /dev/null 2>&1)
    cat "$WORK/procs"
}
out=$(procs A=1); [ "$out" = 6 ]; check "a 12G gate runs 6 closure processes" $?
out=$(procs BLINK_GATE_MEMORY_MAX=4G); [ "$out" = 2 ]; check "a 4G gate runs 2 closure processes" $?
out=$(procs BLINK_GATE_WORKER_MEMORY=4G); [ "$out" = 3 ]; check "a caller's worker size sets the closure processes" $?
out=$(procs CI_IMPACT_JOBS=3); [ "$out" = 3 ]; check "CI_IMPACT_JOBS sets the closure processes" $?

out=$(plan lib/std/path.bl)
yes_row tests/test_reads_path.bl "path diff selects a direct user"
yes_row tests/test_reads_fs_which_reads_path.bl "path diff selects a user through another module"
yes_row tests/test_reads_path_through_a_src_module.bl "path diff selects a test that reaches it through a src module"
printf '%s\n' "$out" | grep -qF '1 through compiler modules'; check "path diff counts the users that reach it through src modules" $?
yes_row tests/test_path_only_in_a_string.bl "path diff selects a test whose only use is in a string"
no_row tests/test_plain_program.bl "path diff leaves a non-user out"
no_row tests/test_reads_lockfile.bl "path diff leaves a pkg user out"
yes_row "$ALWAYS" "path diff keeps the always rows"
no_line '^ci-impact: fallback' "path diff does not fall back"
no_row tests/test_sample_row.bl "path diff does not run the sample"

out=$(plan lib/pkg/lockfile.bl)
yes_row tests/test_reads_lockfile.bl "pkg diff selects its user"
no_row tests/test_reads_path.bl "pkg diff leaves a std user out"

out=$(plan src/cli.bl)
printf '%s\n' "$out" | grep -qF 'ci-impact: fallback (compiler/runtime change: src/cli.bl)'; check "src diff falls back" $?
yes_row tests/test_sample_row.bl "src diff runs the sample"
yes_row "$ALWAYS" "src diff keeps the always rows"
no_row tests/test_reads_path.bl "src diff selects no module user"

out=$(plan lib/std/str.bl)
printf '%s\n' "$out" | grep -qF 'ci-impact: fallback (prelude module lib/std/str.bl)'; check "a prelude module falls back" $?
yes_row tests/test_sample_row.bl "a prelude module runs the sample"

out=$(plan tests/test_plain_program.bl)
yes_row tests/test_plain_program.bl "a changed test runs"
yes_row "$ALWAYS" "a changed test keeps the always rows"
no_row tests/test_reads_path.bl "a changed test selects no user"
no_line '^ci-impact: fallback' "a changed test does not fall back"

out=$(plan sections/04_effects.md llms.md docs/build/gate-memory-budget.md decisions/x.md)
yes_row "$ALWAYS" "a docs diff runs the always rows"
printf '%s\n' "$out" | grep -qF 'ci-impact: corpus rows 3;'; check "a docs diff runs only the always rows" $?

out=$(plan examples/demo.bl)
printf '%s\n' "$out" | grep -qF 'ci-impact: corpus rows 3;'; check "an examples diff adds no corpus row (check-clean builds it)" $?

out=$(plan scripts/lint_codegen.sh)
printf '%s\n' "$out" | grep -qF 'ci-impact: fallback'; check "a gate script change falls back" $?

out=$(plan tests/gone.bl lib/std/path.bl)
yes_row tests/test_reads_path.bl "a file the diff deleted does not stop the selection"

# ---- the library readers: a test that reads a whole lib dir runs on any lib/ change
out=$(plan lib/pkg/lockfile.bl)
yes_row tests/test_reads_the_std_dir.bl "a pkg module change selects a test that reads the std dir"
yes_row tests/test_reads_the_audit_file.bl "a lib change selects a test that reads the audit file"
out=$(plan lib/std/path.bl)
yes_row tests/test_reads_the_std_dir.bl "a std module change selects a test that reads the std dir"
out=$(plan src/cli.bl)
no_row tests/test_reads_the_std_dir.bl "a src change leaves a whole-library reader out"
out=$(plan lib/std/audits.toml)
yes_row tests/test_reads_the_audit_file.bl "a changed audits.toml selects the test that reads it"
printf '%s\n' "$out" | grep -qF 'ci-impact: fallback'; check "a changed non-module lib file falls back" $?
out=$(plan lib/std/pins.toml)
yes_row tests/test_reads_only_the_pins_file.bl "a changed lib data file selects the test that names it"

# ---- a missing row is no silent shrink
for row in tests/test_a_builtin_decl_names_its_table.bl tests/test_sample_row.bl; do
    mv "$R/$row" "$R/$row.moved"
    out=$(plan src/cli.bl); r=$(rc)
    mv "$R/$row.moved" "$R/$row"
    [ "$r" -eq 2 ]; check "a missing row ($row) is exit 2, got $r" $?
    printf '%s\n' "$out" | grep -qF "$row"; check "the missing row ($row) is named" $?
done
cp "$R/scripts/corpus_sample.txt" "$WORK/sample.keep"
printf '# floor: 3\ntests/test_sample_row.bl\n' > "$R/scripts/corpus_sample.txt"
out=$(plan src/cli.bl); r=$(rc)
[ "$r" -eq 2 ]; check "a sample under its floor is exit 2, got $r" $?
printf '%s\n' "$out" | grep -qF 'floor'; check "the floor is named" $?
printf 'tests/test_sample_row.bl\n' > "$R/scripts/corpus_sample.txt"
out=$(plan src/cli.bl); r=$(rc)
[ "$r" -eq 2 ]; check "a sample with no floor line is exit 2, got $r" $?
cp "$WORK/sample.keep" "$R/scripts/corpus_sample.txt"

# ---- the resolver is trusted only when it answers whole
out=$(STUB_FAIL_PROBE=1 plan lib/std/path.bl); r=$(rc)
[ "$r" -eq 2 ]; check "a prelude probe that fails is exit 2, got $r" $?
out=$(STUB_EMPTY_PROBE=1 plan lib/std/path.bl); r=$(rc)
[ "$r" -eq 2 ]; check "an empty prelude is exit 2, got $r" $?
out=$(STUB_EMBEDDED=1 plan lib/std/path.bl); r=$(rc)
[ "$r" -eq 2 ]; check "an <embedded: path is exit 2, got $r" $?
out=$(STUB_NO_LIB=1 plan lib/std/path.bl); r=$(rc)
[ "$r" -eq 2 ]; check "a closure with no lib file is exit 2, got $r" $?
rm -f "$R/blink_root.seen"
out=$(BLINK_ROOT=/nonexistent plan lib/std/path.bl)
if [ -s "$R/blink_root.seen" ] && ! grep -qv '^unset$' "$R/blink_root.seen"; then check "the resolver runs without BLINK_ROOT" 0; else check "the resolver runs without BLINK_ROOT" 1; fi

# ---- an empty diff runs the sample, and says why
out=$(plan); r=$(rc)
[ "$r" -eq 0 ]; check "an empty diff plans, got $r" $?
printf '%s\n' "$out" | grep -qF 'ci-impact: fallback (no changed file against'; check "an empty diff names its reason" $?
yes_row tests/test_sample_row.bl "an empty diff runs the sample"

# ---- the Taskfile runs what the summary line names, and forwards BASE
out=$(plan sections/04_effects.md)
gates=$(printf '%s\n' "$out" | sed -n 's/^ci-impact: corpus rows [0-9]*; gate rows: //p')
body=$(awk '/^  __ci-impact:/ { on = 1; next } on && /^  [_a-z]/ { exit } on { print }' Taskfile.yml)
for g in ratchet warning-gate handle-op-decls std-homes check-clean spec-examples spec-refs llms-caps keyword-table bytes-table lint; do
    case ", $gates," in *", $g,"*) ;; *) continue ;; esac
    case "$g" in
        spec-refs|llms-caps|keyword-table|bytes-table) # run by __gate-selftests
            continue ;;
    esac
    printf '%s\n' "$body" | grep -q "task: $g\$"; check "the Taskfile runs gate row $g that the summary names" $?
done
grep -q 'BASE={{.BASE | shellQuote}}' Taskfile.yml; check "the capped re-run forwards BASE" $?

# ---- a run judges the sample against its floor
# A stub sweep: it writes the report a run reads, one row per line of --only, each passing or
# failing as STUB_STATUS says.
cat > "$R/scripts/corpus.sh" <<'STUB'
#!/bin/bash
only=""
while [ $# -gt 0 ]; do case "$1" in --only) only="$2"; shift 2 ;; *) shift ;; esac; done
rows=$(while read -r f; do printf '{"file":"%s","status":"%s","first_error_line":"x"},' "$f" "${STUB_STATUS:-pass}"; done < "$only")
n=$(wc -l < "$only")
printf '{"total":%d,"passed":%d,"wall_seconds":1,"files":[%s{"file":"end","status":"pass","first_error_line":""}]}\n' \
    "$n" "$([ "${STUB_STATUS:-pass}" = pass ] && echo "$n" || echo 0)" "$rows" > "$CORPUS_OUT"
[ "${STUB_STATUS:-pass}" = pass ] || exit 1
STUB
chmod +x "$R/scripts/corpus.sh"
run() { # run <changed paths...>
    printf '%s\n' "$@" > "$WORK/changed.txt"
    (cd "$R" && CI_IMPACT_BLINK="$R/bin/blink" CI_IMPACT_JOBS=2 ./scripts/ci_impact.sh --changed "$WORK/changed.txt" 2>&1)
    echo $? > "$WORK/rc"
}
out=$(run src/cli.bl); r=$(rc)
[ "$r" -eq 0 ]; check "a run whose rows pass is exit 0, got $r" $?
out=$(STUB_STATUS=fail run src/cli.bl); r=$(rc)
[ "$r" -eq 1 ]; check "a run with a failing row is exit 1, got $r" $?
printf '# floor: 1\ntests/test_sample_row.bl\n' > "$R/scripts/corpus_sample.txt"
# The sample row passes in the report, but a changed test that fails does not hide that: the
# floor counts only sample rows.
cat > "$R/scripts/corpus.sh" <<'STUB'
#!/bin/bash
only=""
while [ $# -gt 0 ]; do case "$1" in --only) only="$2"; shift 2 ;; *) shift ;; esac; done
rows=$(while read -r f; do printf '{"file":"%s","status":"pass","first_error_line":""},' "$f"; done < "$only" | sed 's#tests/test_sample_row.bl","status":"pass"#tests/test_sample_row.bl","status":"fail"#')
printf '{"total":1,"passed":1,"wall_seconds":1,"files":[%s{"file":"end","status":"pass","first_error_line":""}]}\n' "$rows" > "$CORPUS_OUT"
STUB
out=$(run src/cli.bl); r=$(rc)
[ "$r" -eq 1 ]; check "a sample below its floor in the report is exit 1, got $r" $?
printf '%s\n' "$out" | grep -qF 'sample rows passed, the floor is 1'; check "the floor failure is named" $?

exit $fail
