#!/bin/bash
# Compile and run ONE tests/test_*.bl file in its own sandbox and write a
# one-line JSON record for it. scripts/corpus.sh drives this in parallel.
#
#   scripts/corpus_one.sh <test file> <compiler dir> <results dir> [pm]
#
# pm builds this row on the per-module path whatever mode the sweep runs in:
# BLINK_PER_MODULE=1 for the row's build and every build its test starts
# through the CLI, and no compiler archive. Its sandbox, logs and record are
# keyed <base>.pm, so the same file can also run as an ordinary row of the
# same sweep.
#
# <compiler dir> holds `blink`, `blinkc`, `libblink_std.a`, `libblink_std.h`
# (build/gen0 has them as symlinks into its installed layout; a flat build/
# works too). Only ABSOLUTE paths reach the compiler and the test binary,
# so this runner never depends on a `build/blink` that happens to sit in the
# caller's working directory.
#
# Why a sandbox per file: tests reach the compiler through the RELATIVE
# names `build/blink` and `build/blinkc` (src/compile_test_helpers.bl), and
# the compiler writes the objects of a native dependency under
# `build/native-cache`. Each file therefore runs with its own working directory
# that carries symlinks to the real `tests/`, `src/`, `lib/`, `blink.toml` and `audits.toml`,
# and a private `build/` whose `blink`/`blinkc` point at the compiler under
# test. A private `build/` also means a private object cache, so concurrent
# files cannot poison each other's cache entries. BLINK_ROOT is never exported:
# `blink` finds its archive from realpath(argv[0]).
#
# A test's own scratch files go under $TMPDIR (compile_test_helpers.scratch_root).
# Each file gets a TMPDIR of its own, removed when the file's row ends, so the
# sweep leaves nothing behind and two files never share a scratch directory.
#
# Pass rule: as in `blink test` directory mode, make a --debug test build, then
# run the binary, which runs the tests and never main. One exception, which
# `blink test` does not make: a file with a main and no test blocks is a plain
# program, so build it and run main. A plain program also fails when its run
# prints a line that starts with FAIL, whatever its exit code: the file reports
# its own failures that way. A child process whose output a plain program echoes
# can print such a line too, so a plain program must not do that.
# The build runs with the cc corpus.sh makes first on PATH, which drops the -g
# that --debug passes (see corpus.sh). The run keeps the real PATH, so a test
# that runs a build of its own gets what a user's `blink build --debug` gets.
#
# Known failures: a test.failing row that still fails counts as a pass, so a
# file whose only failing rows are known failures passes. The record carries
# their number as "known_failures", read from the binary's --test-json report
# (rows with expected_fail and status "passed"); corpus_check.sh prints
# the total. Only a passing file with a top-level test.failing row runs that
# second time; any other file has no such row, so its count is 0. The files
# that test test.failing itself hold their rows in source strings, not at top
# level, so they count 0 like any other file. A report
# that does not run or does not parse gives null, never 0. A test.failing row
# that skips has status "skipped", so it is not counted.
#
# The record also says whether the binary linked the prebuilt compiler
# archive ("compiler_archive"), read from the binary's own symbols rather than
# from how the build was asked for: a build that silently falls back to one
# unit must read false, so corpus_check.sh can hold the count to its floor.
#
# The record also says whether the build took the per-module path
# ("per_module"), read from the units directory that path leaves beside the
# binary, for the same reason: a per-module run whose build fell back to one
# unit must read false.
#
# Each build and run is a child of scripts/capped.sh --child: in a gate run
# it gets a memory and process cap of its own, and it gets the time limit when
# a timeout command exists. A child that a cap ends fails as its own row, and
# the line capped.sh reports for that cap is the row's first error, so the row
# names the limit.
#
# Env:
#   CORPUS_BUILD_TIMEOUT  seconds per compile (default 900)
#   CORPUS_RUN_TIMEOUT    seconds per run (default 600)
#   CORPUS_DIR            the sweep's working dir (default build/corpus)
#   CORPUS_PRIVATE_NET    1 runs the test binary in a network of its own
#                         (private_net.sh). corpus.sh sets it when the machine
#                         allows that; a row run by hand defaults to 0.
#   CORPUS_PRELUDE_LIB    lib/ root the sandbox exposes as the prelude
#                         (default: the compiler's own lib/)
#   BLINK_COMPILER_ARCHIVE  the compiler archive corpus.sh built for the run;
#                         a build that imports the modules it holds links it
#   BLINK_PER_MODULE      1 in the per-module mode, for the row's build and
#                         every build its test starts through the CLI
set -u

file="$1"
comp_dir="$2"
results_dir="$3"
mode="${4:-}"

cd "$(dirname "$0")/.." || exit 2
root="$(pwd)"
case "$root" in *[[:space:]]*) echo "corpus_one: root path has whitespace: $root" >&2; exit 2;; esac

corpdir="${CORPUS_DIR:-build/corpus}"
case "$corpdir" in /*) ;; *) corpdir="$root/$corpdir" ;; esac

comp_dir="$(cd "$comp_dir" && pwd)"
results_dir="$(mkdir -p "$results_dir" && cd "$results_dir" && pwd)"
base="$(basename "$file" .bl)"
key="$base"
case "$mode" in
    "") ;;
    pm)
        key="$base.pm"
        export BLINK_PER_MODULE=1
        unset BLINK_COMPILER_ARCHIVE
        ;;
    *) echo "corpus_one: unknown mode $mode" >&2; exit 2 ;;
esac
build_timeout="${CORPUS_BUILD_TIMEOUT:-900}"
run_timeout="${CORPUS_RUN_TIMEOUT:-600}"
# The build stays on the machine's network: it binds no port.
net=()
[ "${CORPUS_PRIVATE_NET:-0}" = 1 ] && net=("$root/scripts/private_net.sh")

work="$corpdir/work/$key"
log_dir="$corpdir/logs"
lock_dir="$root/build/corpus-locks"
mkdir -p "$log_dir" "$lock_dir"
# A few tests write fixed paths outside their sandbox, under /tmp, so the two
# rows of one file must not run at once, in any sweep: the lock dir does not follow
# CORPUS_DIR, and no sweep clears it, as a held lock must keep its file.
exec 9> "$lock_dir/$base.lock"
flock 9
rm -rf "$work"
mkdir -p "$work/build/native-cache"
# Short, outside the sandbox: a daemon test puts a socket under its scratch dir, and a
# socket path has a length limit the sandbox path would exceed.
if [ -n "${BLINK_CORPUS_SWEEP_TMP:-}" ]; then
    scratch=$(mktemp -d "$BLINK_CORPUS_SWEEP_TMP/XXXXXX") || exit 2
else
    scratch=$(mktemp -d "${TMPDIR:-/tmp}/blink-corpus-XXXXXX") || exit 2
fi
trap 'rm -rf "$scratch"' EXIT
export TMPDIR="$scratch"
# bootstrap/ is for tests that drive cc over the runtime headers directly,
# scripts/ for tests that drive the build's own scripts, and the llms docs for
# tests that hold the doc examples to what the compiler does.
# The spec is not linked: it leads the compiler, so no test may hold the
# compiler to its text.
for d in tests src lib bootstrap scripts llms.md llms-full.md llms-topics.md blink.toml audits.toml; do
    [ -e "$root/$d" ] && ln -s "$root/$d" "$work/$d"
done
# src/cli.bl embeds ../build/gc_unity.c; corpus.sh generates it once.
[ -e "$root/build/gc_unity.c" ] && ln -s "$root/build/gc_unity.c" "$work/build/gc_unity.c"
for f in blink blinkc libblink_std.a libblink_tls.a tls_engine_source libblink_std.h skip_modules.txt runtime.h .archive-id monolith.c; do
    if [ -e "$comp_dir/$f" ]; then
        ln -s "$(readlink -f "$comp_dir/$f")" "$work/build/$f"
    elif [ -e "$comp_dir/share/blink/$f" ]; then
        ln -s "$(readlink -f "$comp_dir/share/blink/$f")" "$work/build/$f"
    fi
done
# blinkc reads its stdlib from <dir of argv[0]>/lib/std, so the sandbox
# build/ needs a lib/ beside the blinkc symlink. A missing one stops the file
# instead of running it: a test binary that compiles a program in process
# resolves the prelude through the same path, and with no prelude it compiles
# nothing and its assertions hold over an empty program.
#
# Which lib/ is a choice the caller makes. The default is the compiler's own,
# which is what a corpus run wants: it measures a compiler against the stdlib
# that compiler ships. A suite whose probes compile programs in process wants
# the opposite — the worktree's lib/, because the probe is testing THIS tree's
# compiler sources and a pinned prelude would make this tree's stdlib changes
# invisible to it. CORPUS_PRELUDE_LIB names that root.
prelude_lib="${CORPUS_PRELUDE_LIB:-$comp_dir/lib}"
if [ ! -d "$prelude_lib/std" ]; then
    echo "corpus_one: no stdlib at $prelude_lib/std" >&2
    exit 2
fi
ln -s "$(readlink -f "$prelude_lib")" "$work/build/lib"
# cc looks for libblink_std.h.gch beside the libblink_std.h it includes.
# corpus.sh keeps its PCH dir under a key of the headers it read, and a
# compiler that ships other headers finds none, so its row reads the header.
# A test's own cc includes the sandbox build/libblink_std.h, so the link serves
# it. The row's own build includes the header from the compiler's install
# dir; CORPUS_STD_PCH_DIR makes the corpus cc search the PCH dir right before it.
pch_key=$(./scripts/corpus_std_pch_key.sh "$comp_dir" | head -1)
pch_dir="$corpdir/pch/$pch_key"
pch_inc=""
if [ -n "$pch_key" ] && [ -d "$pch_dir/libblink_std.h.gch" ]; then
    ln -s "$pch_dir/libblink_std.h.gch" "$work/build/libblink_std.h.gch"
    pch_inc="$pch_dir"
fi
install_dir="$(readlink -f "$comp_dir")"
[ -e "$install_dir/share/blink/libblink_std.h" ] && install_dir="$install_dir/share/blink"
if [ ! -x "$work/build/blink" ]; then
    echo "corpus_one: no blink binary in $comp_dir" >&2
    exit 2
fi

blink_bin="$(readlink -f "$work/build/blink")"
ccdir="$corpdir/cc"
if [ ! -x "$ccdir/cc" ]; then
    echo "corpus_one: no $ccdir/cc; scripts/corpus.sh makes it" >&2
    exit 2
fi
build_log="$log_dir/$key.build.log"
run_log="$log_dir/$key.run.log"
: > "$run_log"

has_tests=0
if grep -qE '^test "|^test\.failing\(' "$root/$file"; then has_tests=1; fi
has_main=0
if grep -q 'fn main(' "$root/$file"; then has_main=1; fi
has_known=0
if grep -qE '^test\.failing\(' "$root/$file"; then has_known=1; fi

json_str() { printf '%s' "$1" | jq -Rs .; }

# child <seconds> <report> <command...>: run the command as a capped child.
# <report> gets the line of the cap that ended it, if one did.
child() {
    local limit=$1 report=$2
    shift 2
    "$root/scripts/capped.sh" --child --timeout "$limit" --report "$report" "$@"
}

# limit_line <report>: the line of the cap that ended the child, if any.
limit_line() {
    cat "$1" 2>/dev/null
    rm -f "$1"
}

# first_line <log> <ERE>: the first line that matches, skipping capped.sh's
# own lines: its notices and cap lines say nothing about the test. It also
# skips the corpus cc's line for each std PCH it drops before the one it reads.
first_line() {
    grep -v -e '^capped.sh: ' -e 'libblink_std\.h\.gch/.*not used because' "$1" | grep -m1 -E "$2"
}

# Only a test build keeps test blocks, and it runs them, never main. A file with a main and
# no test block gets a plain build. A file with no main gets a test build even when the grep
# above finds no test block, so a test the grep misses still runs.
build_cmd=__test-build
if [ "$has_main" -eq 1 ] && [ "$has_tests" -eq 0 ]; then build_cmd=build; fi

start=$(date +%s.%N)
status=""
first_error=""

(
    cd "$work" || exit 2
    unset BLINK_ROOT BLINK_BIN
    export BLINK_CACHE_DIR=""
    export PATH="$ccdir:$PATH"
    export CORPUS_STD_PCH_DIR="$pch_inc" CORPUS_STD_INSTALL_DIR="$install_dir"
    child "$build_timeout" "$build_log.limit" "$blink_bin" "$build_cmd" "tests/$base.bl" -o "build/$base" --debug
) > "$build_log" 2>&1
build_rc=$?
# The compiler archive's globals init fn: main calls it, so a binary that
# linked the archive always keeps it.
compiler_archive=false
if [ -f "$work/build/$base" ] && nm --defined-only "$work/build/$base" 2>/dev/null | grep -q ' __blink_init_compiler_globals$'; then
    compiler_archive=true
fi
per_module=false
[ -d "$work/build/$base.units" ] && per_module=true
build_limit=$(limit_line "$build_log.limit")
if [[ "$build_limit" == *"ran past its time limit"* ]]; then
    status=timeout
    first_error=$build_limit
elif [ "$build_rc" -ne 0 ] || [ ! -x "$work/build/$base" ]; then
    status=compile_fail
    first_error=$build_limit
    [ -z "$first_error" ] && first_error=$(first_line "$build_log" 'error\[|^error|ICE|I[0-9]{4}' || true)
    [ -z "$first_error" ] && first_error=$(first_line "$build_log" '[^[:space:]]' || true)
    [ -z "$first_error" ] && first_error="blink build exited $build_rc with no output"
else
    (
        cd "$work" || exit 2
        unset BLINK_ROOT BLINK_BIN
        export BLINK_CACHE_DIR=""
        child "$run_timeout" "$run_log.limit" "${net[@]}" "./build/$base"
    ) > "$run_log" 2>&1
    run_rc=$?
    run_limit=$(limit_line "$run_log.limit")
    if [[ "$run_limit" == *"ran past its time limit"* ]]; then
        status=timeout
        first_error=$run_limit
    elif [ "$run_rc" -ne 0 ]; then
        status=run_fail
        first_error=$run_limit
        [ -z "$first_error" ] && first_error=$(first_line "$run_log" '\bFAIL\b|\bPANIC\b|panic|Segmentation|Aborted' || true)
        [ -z "$first_error" ] && first_error=$(grep -v '^capped.sh: ' "$run_log" | grep -E 'error|assert' | grep -m1 -vE '\.\.\. .*ok' || true)
        [ -z "$first_error" ] && first_error=$(first_line "$run_log" '[^[:space:]]' || true)
        [ -z "$first_error" ] && first_error="test binary exited $run_rc with no output"
    else
        status=pass
        # A plain program reports a failure by printing a FAIL line, and a
        # return after it exits 0. A file with test blocks may print such a
        # line in a passing run (a test.failing row does), so it is not judged.
        if [ "$has_main" -eq 1 ] && [ "$has_tests" -eq 0 ]; then
            fail_line=$(first_line "$run_log" '^[[:space:]]*FAIL\b' || true)
            if [ -n "$fail_line" ]; then
                status=run_fail
                first_error=$fail_line
            fi
        fi
    fi
fi
known=null
if [ "$status" = pass ]; then
    known=0
    if [ "$has_known" -eq 1 ]; then
        report="$log_dir/$key.report.json"
        (
            cd "$work" || exit 2
            unset BLINK_ROOT BLINK_BIN
            export BLINK_CACHE_DIR=""
            child "$run_timeout" "$report.limit" "${net[@]}" "./build/$base" --test-json
        ) > "$report" 2>/dev/null
        json_rc=$?
        rm -f "$report.limit"
        if [ "$json_rc" -eq 0 ]; then
            known=$(jq -e '[.results[] | select(.expected_fail == true and .status == "passed")] | length' "$report" 2>/dev/null) || known=null
        else
            known=null
        fi
        # A report that reads but holds a failed test is a failure of that
        # test, and the record says which one.
        if [ "$known" = null ]; then
            failed_names=$(jq -r '[.results[] | select(.expected_fail != true and (.status == "failed" or .status == "panicked")) | .name] | .[0:3] | join("; ")' "$report" 2>/dev/null || true)
            [ -n "$failed_names" ] && first_error="the --test-json run failed: $failed_names"
        fi
    fi
fi
end=$(date +%s.%N)
seconds=$(printf '%.2f' "$(echo "$end - $start" | bc)")

# ANSI color codes in the first error line make the JSON hard to read.
first_error=$(printf '%s' "$first_error" | sed 's/\x1b\[[0-9;]*m//g' | cut -c1-300)

printf '{"file":%s,"status":"%s","seconds":%s,"first_error_line":%s,"known_failures":%s,"compiler_archive":%s,"per_module":%s}\n' \
    "$(json_str "$file")" "$status" "$seconds" "$(json_str "$first_error")" "$known" "$compiler_archive" "$per_module" \
    > "$results_dir/$key.json"

# Keep the sandbox small: the binary and C file can be large.
rm -rf "$work/build/$base" "$work/build/$base.c" "$work/build/$base.units" "$work/build/obj-cache"
echo "$status $file"
