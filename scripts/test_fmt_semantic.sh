#!/bin/bash
# Proves scripts/run_fmt_semantic.sh fails a file only when the formatted
# program behaves differently from the original: a test that fails on its own,
# or prints FAIL inside a passing run, is not a formatter bug. Also proves the
# test binary finds the prelude, which a probe suite needs to compile programs
# in process. Proves both scripts/run_fmt_semantic.sh and
# scripts/run_fmt_idempotent.sh fail a file the formatter cannot format, so a
# formatter abort never reads as a skip. Proves a test that names its own file
# keeps passing in the formatted copy. Proves a formatter or test binary that
# runs past the child time limit fails the file with the limit named, in all
# three fmt scripts. Runs unmodified copies of the scripts
# in a throwaway root with a fake compiler whose C output acts on markers in
# the source.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0

R="$WORK/root"
mkdir -p "$R/scripts" "$R/tests" "$R/lib/std" "$R/fake"
mkdir -p "$R/tests/fmt"
# The runners get a TMPDIR of their own, which they must leave empty.
RUN_TMP="$WORK/tmp"
mkdir -p "$RUN_TMP"
cp scripts/capped.sh scripts/run_fmt_semantic.sh scripts/run_fmt_idempotent.sh scripts/run_fmt_golden.sh "$R/scripts/"

# The fake formatter turns SELFTEST_FMT_BREAKS_RUN into SELFTEST_FAILS and adds
# a line, so line numbers in the formatted copy differ from the original. It
# aborts on SELFTEST_FMT_ABORTS, and turns SELFTEST_FMT_OUTPUT_ABORTS into
# SELFTEST_FMT_ABORTS, so the second pass of the idempotency check aborts.
# The fake C takes no guard flags, so --build-probe-flags prints none; the usage text names the
# flag, as cc_unit.sh checks for it.
cat > "$R/fake/blinkc" <<'EOF'
#!/bin/bash
[ $# -eq 0 ] && { echo "usage: blinkc [--build-probe-flags <c> <cc words>] <in> <out>"; exit 1; }
[ "$1" = "--build-probe-flags" ] && exit 0
if [ "$3" = "--emit" ]; then
    grep -q SELFTEST_FMT_HANGS "$1" && { [ -n "${SELFTEST_MARK:-}" ] && : > "$SELFTEST_MARK"; exec sleep 30; }
    grep -q SELFTEST_FMT_ABORTS "$1" && exit 101
    if grep -q SELFTEST_FMT_OUTPUT_ABORTS "$1"; then
        sed 's/SELFTEST_FMT_OUTPUT_ABORTS/SELFTEST_FMT_ABORTS/' "$1" > "$2"
        exit 0
    fi
    { echo "// formatted"; sed -e 's/SELFTEST_FMT_BREAKS_RUN/SELFTEST_FAILS/' -e 's/SELFTEST_FMT_BREAKS_COMPILE/SELFTEST_FRONT_FAILS/' "$1"; } > "$2"
    exit 0
fi
test_build=0
[ "$1" = "--test-build" ] && { test_build=1; shift; }
[ "$1" = "--link-archive" ] && shift 2
src="$1"; out="$2"
{
    echo '#include <stdio.h>'
    echo '#include <stdlib.h>'
    echo '#include <string.h>'
    echo '#include <unistd.h>'
    echo 'int main(int argc, char **argv) {'
    printf '    printf("  --> %s:3:1\\n");\n' "$src"
    if grep -q SELFTEST_NEEDS_PRELUDE "$src"; then
        echo '    const char *r = getenv("BLINK_ROOT"); char p[4096];'
        echo '    if (!r) { printf("test probe ... FAIL\n\n0 passed, 1 failed (of 1)\n"); return 1; }'
        echo '    snprintf(p, sizeof p, "%s/lib/std", r);'
        echo '    if (access(p, F_OK) != 0) { printf("test probe ... FAIL\n\n0 passed, 1 failed (of 1)\n"); return 1; }'
    fi
    # Only a test build runs the tests; any other build of a file with a main runs main.
    if grep -q SELFTEST_MAIN_AND_TESTS "$src" && [ "$test_build" = 0 ]; then
        echo '    printf("main ran\n"); return 0;'
    fi
    # A test that pins its own file name, as a panic location match does, fails
    # unless the source it was built from keeps that name.
    if grep -q SELFTEST_NAMES_ITS_FILE "$src"; then
        case "$src" in
            *_test_names_its_file.bl|tests/test_names_its_file.bl) ;;
            *) echo '    printf("test probe ... FAIL\n\n0 passed, 1 failed (of 1)\n"); return 1;' ;;
        esac
    fi
    # A native object that only `blink build` links in; a bare cc link of this C cannot resolve it.
    if grep -q SELFTEST_NEEDS_NATIVE "$src"; then
        echo '    extern int selftest_native_value(void); if (selftest_native_value() != 7) return 3;'
    fi
    if grep -q SELFTEST_RUN_HANGS "$src"; then
        echo '    const char *m = getenv("SELFTEST_MARK"); if (m) { FILE *h = fopen(m, "w"); if (h) fclose(h); }'
        echo '    sleep(30);'
    fi
    if grep -q SELFTEST_FAILS "$src"; then
        echo '    printf("test probe ... \033[31mFAIL\033[0m\n\n0 passed, 1 failed (of 1)\n"); return 1;'
    fi
    if grep -q SELFTEST_PRINTS_FAIL "$src"; then
        echo '    printf("FAIL: this probe no longer needs to allow one\n");'
    fi
    echo '    printf("test probe ... \033[32mok\033[0m\n\n1 passed, 0 failed (of 1)\n"); return 0;'
    echo '}'
} > "$out"
EOF
chmod +x "$R/fake/blinkc"

# The fake blink CLI beside the fake blinkc: `blink build <src> -o <bin>` and
# `blink __test-build <src> -o <bin>` compile and link in one step, as the real
# one does. It links a native object that a bare cc link of the generated C lacks.
cat > "$R/fake/blink" <<'EOF'
#!/bin/bash
mode="$1"; src="$2"
[ "$3" = "-o" ] || { echo "fake blink: want -o" >&2; exit 64; }
out="$4"
case "$mode" in
    build) flag= ;;
    __test-build) flag=--test-build ;;
    *) echo "fake blink: unknown mode $mode" >&2; exit 64 ;;
esac
if grep -q SELFTEST_FRONT_FAILS "$src"; then
    echo "error[E0001]: the compiler rejects this program" >&2
    exit 1
fi
if grep -q SELFTEST_LINK_FAILS "$src"; then
    echo "error[LinkFailed]: linking failed: undefined reference to \`selftest_missing'" >&2
    exit 1
fi
here=$(dirname "$0")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"$here/blinkc" $flag "$src" "$tmp/out.c" || exit 1
printf 'int selftest_native_value(void) { return 7; }\n' > "$tmp/native.c"
# As the real build does, leave the C file and the units dir beside the binary.
mkdir -p "$out.units" && : > "$out.units/entry.o"
cp "$tmp/out.c" "$out.c"
cc -o "$out" "$tmp/out.c" "$tmp/native.c" || exit 1
EOF
chmod +x "$R/fake/blink"

fixture() { printf 'test "probe" {\n    // %s\n}\n' "$2" > "$R/tests/$1.bl"; }
fixture test_plain_pass "nothing"
fixture test_fails_on_its_own SELFTEST_FAILS
fixture test_prints_fail_in_a_pass SELFTEST_PRINTS_FAIL
fixture test_needs_prelude SELFTEST_NEEDS_PRELUDE
fixture test_fmt_breaks_run SELFTEST_FMT_BREAKS_RUN
fixture test_fmt_aborts SELFTEST_FMT_ABORTS
fixture test_fmt_output_aborts SELFTEST_FMT_OUTPUT_ABORTS
fixture test_names_its_file SELFTEST_NAMES_ITS_FILE
fixture test_fmt_hangs SELFTEST_FMT_HANGS
fixture test_run_hangs SELFTEST_RUN_HANGS
fixture test_needs_native_object SELFTEST_NEEDS_NATIVE
fixture test_front_end_fails_in_both SELFTEST_FRONT_FAILS
fixture test_link_fails_in_both SELFTEST_LINK_FAILS
fixture test_fmt_breaks_compile SELFTEST_FMT_BREAKS_COMPILE
fixture input_hangs SELFTEST_FMT_HANGS
mv "$R/tests/input_hangs.bl" "$R/tests/fmt/input_hangs.bl"
fixture expected_hangs nothing
mv "$R/tests/expected_hangs.bl" "$R/tests/fmt/expected_hangs.bl"
# A file with a main and test blocks runs its tests; the main would hide the
# formatted copy's failing test.
printf 'test "probe" {\n    // SELFTEST_MAIN_AND_TESTS SELFTEST_FMT_BREAKS_RUN\n}\n\nfn main() {\n}\n' > "$R/tests/test_main_and_tests.bl"

export TMPDIR="$RUN_TMP"

# expect <runner> <fixture> <verdict>
expect_run() {
    local runner="$1" name="$2" want="$3" got
    got=$(cd "$R" && "./scripts/$runner" "tests/$name.bl" "$R/fake/blinkc" /dev/null 2>&1 | tail -1)
    if [ "${got%% *}" != "$want" ]; then
        echo "test_fmt_semantic: $runner $name: want $want, got: $got"
        fail=1
    fi
}
expect() { expect_run run_fmt_semantic.sh "$1" "$2"; }
expect test_plain_pass PASS
expect test_fails_on_its_own PASS
expect test_prints_fail_in_a_pass PASS
expect test_needs_prelude PASS
expect test_names_its_file PASS
expect test_fmt_breaks_run FAIL
# An outcome difference leaves a log with both outcomes and each run's own
# output, which the fmt stage prints, as a runner keeps no file after the job.
log="$R/build/logs/fmt-semantic/test_fmt_breaks_run.log"
if ! grep -q '^== outcome of the original' "$log" 2>/dev/null || ! grep -q "^== fmt stdout" "$log"; then
    echo "test_fmt_semantic: test_fmt_breaks_run: want a log with both outcomes at $log"
    fail=1
fi
if [ -e "$R/build/logs/fmt-semantic/test_plain_pass.log" ]; then
    echo "test_fmt_semantic: test_plain_pass: a passing file wrote a semantic log"
    fail=1
fi
expect test_main_and_tests FAIL
expect test_fmt_aborts FAIL
expect test_needs_native_object PASS
expect test_front_end_fails_in_both SKIP
expect test_link_fails_in_both FAIL
expect test_fmt_breaks_compile FAIL
expect_run run_fmt_idempotent.sh test_fmt_aborts FAIL
expect_run run_fmt_idempotent.sh test_fmt_output_aborts FAIL

# No blink beside the blinkc: fail loudly, never fall back to a bare cc link.
mkdir -p "$R/bare"
cp "$R/fake/blinkc" "$R/bare/blinkc"
got=$(cd "$R" && ./scripts/run_fmt_semantic.sh tests/test_plain_pass.bl "$R/bare/blinkc" /dev/null 2>&1; echo "rc=$?")
case "$got" in
    *"no blink beside"*"rc=2") ;;
    *) echo "test_fmt_semantic: missing blink: want a message and exit 2, got: $got"; fail=1 ;;
esac

# expect_limit <runner> <fixture path>: the file fails, names the time limit,
# and ends long before the 30s the fake sleeps.
expect_limit() {
    local runner="$1" path="$2" got start
    start=$EPOCHSECONDS
    got=$(cd "$R" && BLINK_CHILD_TIMEOUT=2 BLINK_CHILD_KILL_AFTER=1 "./scripts/$runner" "$path" "$R/fake/blinkc" /dev/null 2>&1 | tail -1)
    case "$got" in
        "FAIL "*"ran past its time limit (2s)"*)
            if [ $((EPOCHSECONDS - start)) -ge 20 ]; then
                echo "test_fmt_semantic: $runner $path: took $((EPOCHSECONDS - start))s"
                fail=1
            fi
            ;;
        *) echo "test_fmt_semantic: $runner $path: want a FAIL naming the time limit, got: $got"; fail=1 ;;
    esac
}
expect_limit run_fmt_semantic.sh tests/test_fmt_hangs.bl
expect_limit run_fmt_semantic.sh tests/test_run_hangs.bl
expect_limit run_fmt_idempotent.sh tests/test_fmt_hangs.bl
expect_limit run_fmt_golden.sh tests/fmt/input_hangs.bl

# left_behind <what ran>: nothing is left in tests/ or in the runners' TMPDIR.
left_behind() {
    local left
    left=$({ ls "$R/tests" | grep fmt-sem-; ls -A "$RUN_TMP"; } 2>/dev/null)
    [ -z "$left" ] && return
    echo "test_fmt_semantic: $1 left these behind:"
    printf '%s\n' "$left" | sed 's/^/    /' | head -20
    fail=1
    rm -rf "$R"/tests/fmt-sem-* "$RUN_TMP"
    mkdir -p "$RUN_TMP"
}
left_behind "a run that ended"

# A runner that starts this test in the background without job control makes
# it ignore SIGINT, and a shell cannot trap a signal ignored at its start, so
# each job starts with both signals at their default where env can do that.
defsig=()
env --default-signal=HUP,INT true 2>/dev/null && defsig=(--default-signal=HUP,INT)

# Stand-ins on the PATH of a job. This rm sends the job's group the signal again before
# it removes anything, but only after the first signal: a runner also calls rm before.
# This mktemp stops between the file it makes and the name it prints.
mkdir -p "$WORK/again" "$WORK/slow_mktemp"
cat > "$WORK/again/rm" <<EOF
#!/bin/bash
[ -e "$WORK/first_sent" ] && { : > "$WORK/second_sent"; kill -"\$SELFTEST_SIG" 0; }
exec $(type -P rm) "\$@"
EOF
cat > "$WORK/slow_mktemp/mktemp" <<EOF
#!/bin/bash
made=\$($(type -P mktemp) "\$@") || exit
[ -d "\$made" ] || { : > "\$SELFTEST_MARK"; sleep 30; }
echo "\$made"
EOF
chmod +x "$WORK/again/rm" "$WORK/slow_mktemp/mktemp"

# kill_job <signal> <status> <runner> <fixture path> [<stand-in dir>]: a signal to the
# whole job, as a cancelled gate sends, once the child says it runs.
kill_job() {
    local sig="$1" want="$2" runner="$3" path="$4" standin="${5:-}" job rc
    local mark="$WORK/mark"
    rm -f "$mark" "$WORK/first_sent" "$WORK/second_sent"
    # Job control gives the job a process group of its own.
    set -m
    (cd "$R" && PATH="${standin:+$WORK/$standin:}$PATH" SELFTEST_SIG="$sig" SELFTEST_MARK="$mark" BLINK_CHILD_CAP=0 BLINK_CHILD_TIMEOUT=0 exec env ${defsig[@]+"${defsig[@]}"} "./scripts/$runner" "$path" "$R/fake/blinkc" /dev/null >/dev/null 2>&1) &
    job=$!
    set +m
    for _ in $(seq 600); do
        [ -e "$mark" ] && break
        sleep 0.1
    done
    if [ ! -e "$mark" ]; then
        echo "test_fmt_semantic: $runner $path: the child never ran"
        fail=1
    fi
    : > "$WORK/first_sent"
    kill -"$sig" -- "-$job" 2>/dev/null
    wait "$job" 2>/dev/null
    rc=$?
    if [ "$rc" -ne "$want" ]; then
        echo "test_fmt_semantic: $runner $path: want exit $want after SIG$sig, got $rc"
        fail=1
    fi
    if [ "$standin" = again ] && [ ! -e "$WORK/second_sent" ]; then
        echo "test_fmt_semantic: $runner $path: no second SIG$sig came in the cleanup"
        fail=1
    fi
    left_behind "$runner after SIG$sig${standin:+ ($standin)}"
}
rows=TERM:143
if [ ${#defsig[@]} -gt 0 ]; then
    rows="TERM:143 INT:130 HUP:129"
else
    echo "SKIP: env has no --default-signal; the SIGINT and SIGHUP cases did not run"
fi
for row in $rows; do
    for standin in "" again; do
        kill_job "${row%:*}" "${row#*:}" run_fmt_semantic.sh tests/test_run_hangs.bl $standin
        kill_job "${row%:*}" "${row#*:}" run_fmt_idempotent.sh tests/test_fmt_hangs.bl $standin
        kill_job "${row%:*}" "${row#*:}" run_fmt_golden.sh tests/fmt/input_hangs.bl $standin
    done
    kill_job "${row%:*}" "${row#*:}" run_fmt_semantic.sh tests/test_run_hangs.bl slow_mktemp
done

if [ "$fail" -eq 0 ]; then
    echo "test-fmt-semantic: ok"
fi
exit "$fail"
