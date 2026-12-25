#!/bin/bash
# Proves that Task never skips a heavy step of ci-release: a second run on the same
# tree does the work again, and so does a run after one that was killed. Task records
# the inputs of a task before its first command, so a `sources:` list on such a step
# makes a killed run read as a pass, as does an input that the list leaves out.
# Runs the real Taskfile in a throwaway repo where the compiler, cc and the test
# runner are stubs that log each call.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0
bad() { echo "test_release_steps_run: FAIL $*"; sed 's/^/    /' "$WORK/log" | tail -20; fail=1; }

R="$WORK/repo"
mkdir -p "$R/scripts" "$R/bootstrap" "$R/build/std" "$R/src" "$WORK/bin"
export MARKS="$WORK/marks"

# The leaf tasks that need a real compiler or another tool do nothing here.
awk '
    /^  [^ #]/ { stub = 0 }
    !stub { print }
    /^  (__test-installed|__fmt-goldens|check-stdlib-registry):$/ { stub = 1; print "    cmds: [\"true\"]" }
' Taskfile.yml > "$R/Taskfile.yml"

for s in scripts/*.sh; do printf '#!/bin/sh\nexit 0\n' > "$R/$s"; done
# The steps source this one, so a stub that exits would end them.
cp scripts/link_opt.sh "$R/scripts/"
printf '#!/bin/sh\necho 2\n' | tee "$R/scripts/default_jobs.sh" > "$R/scripts/inner_jobs.sh"
printf '#!/bin/bash\nshift 2\nBLINK_GATE_SCOPE=fake exec "$@"\n' > "$R/scripts/capped.sh"
# KILL_RUN: end the whole run here, as a lost machine or an OOM kill does.
cat > "$R/scripts/blink_test_capped.sh" <<'SH'
#!/bin/bash
echo blink-test >> "$MARKS"
[ -z "${KILL_RUN:-}" ] || { kill -KILL -- -"$(ps -o pgid= $$ | tr -d ' ')"; sleep 5; }
SH
cat > "$R/build/blink" <<'SH'
#!/bin/bash
case "$1" in
    __emit-per-module) echo per-module >> "$MARKS"; echo c > "$3/a.c"; echo h > "$3/a.h" ;;
    __compiler-id) echo smoke >> "$MARKS"; echo buildid:0 ;;
    *) echo "ok: stub" ;;
esac
SH
printf '#!/bin/sh\nexit 0\n' > "$R/build/blinkc"
# The C compiler: the output is the stub compiler.
cat > "$R/scripts/cc_unit.sh" <<'SH'
#!/bin/bash
while [ $# -gt 0 ]; do [ "$1" = -o ] && cp build/blink "$2"; shift; done
exit 0
SH
printf '#!/bin/sh\nexit 0\n' > "$WORK/bin/zig"
printf '#!/bin/sh\necho "Bootstrap verified"\n' > "$R/bootstrap/bootstrap.sh"
echo a > "$R/build/std/libblink_std.a"
ln -s std/libblink_std.a "$R/build/libblink_std.a"
echo 0.0.0 > "$R/VERSION"
echo a > "$R/src/cli.bl"
chmod +x "$R"/scripts/*.sh "$R/bootstrap/bootstrap.sh" "$R/build/blink" "$R/build/blinkc" "$WORK/bin/zig"
git -C "$R" init -q

# run <task> [VAR=value ...]: its exit code, with the log of the run in $WORK/log.
run() {
    local t="$1"
    shift
    : > "$MARKS"
    (cd "$R" && env -u CI -u BLINK_GATE_SCOPE PATH="$WORK/bin:$PATH" "$@" setsid -w task "$t") > "$WORK/log" 2>&1
}
marks() { LC_ALL=C sort -u "$MARKS" | tr '\n' ' '; }

# runs_again <task> <the marks of its steps>
runs_again() {
    local n
    rm -rf "$R/.task"
    for n in first second; do
        run "$1" || bad "$1, $n run: exit $?"
        [ "$(marks)" = "$2 " ] || bad "$1, $n run on the same tree: did [$(marks)], not [$2 ]"
    done
}
runs_again ci-monolith "blink-test smoke"
runs_again ci-per-module-checks "per-module"
runs_again ci-release-rest "per-module smoke"

rm -rf "$R/.task"
{ run ci-monolith KILL_RUN=1; } 2> /dev/null && bad "ci-monolith: a killed run passed"
run ci-monolith || bad "ci-monolith after a killed run: exit $?"
[ "$(marks)" = "blink-test smoke " ] || bad "ci-monolith after a killed run: did [$(marks)]"

[ "$fail" -eq 0 ] && echo "test_release_steps_run: ok"
exit "$fail"
