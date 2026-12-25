#!/bin/bash
# Proves scripts/gen1.sh goes red when gen0 cannot build a compiler binary, in both forms: a
# nonzero exit, an `error[` line with exit 0, and an exit 0 with no output. Proves too which form
# each switch and each gate task picks, and that the per-unit form installs the binary of this run and not one that
# an earlier run left. gen0 and cc_unit.sh are fakes, so nothing is compiled.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0
bad() { echo "test_gen1: FAIL $1"; sed 's/^/    /' "$WORK/log"; fail=1; }

T="$WORK/tree"
mkdir -p "$T/scripts" "$T/build/gen0/bin" "$T/build/gen0/share/blink" "$T/lib"
cp scripts/gen1.sh scripts/gen1_per_unit.sh scripts/gen1_whole_unit.sh scripts/link_opt.sh "$T/scripts/"
touch "$T/build/gc_unity.c" "$T/build/gen0/share/blink/libblink_std.a" "$T/build/gen0/share/blink/libblink_std.h"
for s in stage_tls_engine flatten_runtime; do printf '#!/bin/bash\nexit 0\n' > "$T/scripts/$s.sh"; done
printf '#!/bin/bash\necho 2\n' > "$T/scripts/default_jobs.sh"

# The binary that either form makes: it builds the stdlib archive as gen1 does, and says which
# form and which run made it.
cat > "$WORK/make_binary" <<'E2'
#!/bin/bash
cat > "$1" <<E3
#!/bin/bash
[ "\$1" = --made-by ] && { echo "$2 $FAKE_RUN"; exit 0; }
mkdir -p build/std-cache/k && touch build/std-cache/k/libblink_std.a
ln -sfn std-cache/k/libblink_std.a build/libblink_std.a
E3
chmod +x "$1"
E2
# gen0's blink: `build <src> -o <out>`.
cat > "$T/build/gen0/bin/blink" <<'E2'
#!/bin/bash
[ "$1" = build ] && [ "$3" = -o ] || { echo "fake blink: unexpected args: $*"; exit 9; }
if [ "$2" = "${FAKE_BAD_SRC:-}" ]; then
    [ "$FAKE_BAD" = error-line ] && { echo 'error[TypeError]: no'; "$MAKE_BINARY" "$4" per-unit; exit 0; }
    [ "$FAKE_BAD" = no-output ] && exit 0
    exit 1
fi
"$MAKE_BINARY" "$4" per-unit
E2
# gen0's blinkc: `--link-archive <h> <src> <c>`.
cat > "$T/build/gen0/bin/blinkc" <<'E2'
#!/bin/bash
[ "$1" = --link-archive ] || { echo "fake blinkc: unexpected args: $*"; exit 9; }
if [ "$3" = "${FAKE_BAD_SRC:-}" ]; then
    [ "$FAKE_BAD" = error-line ] && { echo 'error[TypeError]: no'; echo c > "$4"; exit 0; }
    [ "$FAKE_BAD" = no-output ] && exit 0
    exit 1
fi
echo c > "$4"
E2
cat > "$T/scripts/cc_unit.sh" <<'E2'
#!/bin/bash
[ -n "${FAKE_BAD_LINK:-}" ] && exit 1
while [ "$1" != -o ]; do shift; done
"$MAKE_BINARY" "$2" whole-unit
E2
ln -s bin/blink "$T/build/gen0/blink"
ln -s bin/blinkc "$T/build/gen0/blinkc"
chmod +x "$WORK/make_binary" "$T"/scripts/*.sh "$T"/build/gen0/bin/*
export MAKE_BINARY="$WORK/make_binary"

run=0
# gen1 [VAR=value ...]: one run with only the named switches set.
gen1() {
    run=$((run + 1))
    env -u CI -u BLINK_GEN1_PER_UNIT -u GEN0_DIR FAKE_RUN="run$run" "$@" "$T/scripts/gen1.sh" > "$WORK/log" 2>&1
}
# made_by <form> <what>: both installed binaries come from this run, in this form.
made_by() {
    local b
    for b in blinkc blink; do
        [ "$("$T/build/gen1/bin/$b" --made-by 2>&1)" = "$1 run$run" ] || bad "$2: bin/$b is not the $1 build of this run"
    done
}

gen1 || bad "a good whole-unit build did not pass"
made_by whole-unit "no switch"
gen1 BLINK_GEN1_PER_UNIT=1 || bad "a good per-unit build did not pass"
made_by per-unit "BLINK_GEN1_PER_UNIT=1"
gen1 BLINK_GEN1_PER_UNIT=1 || bad "a second per-unit build did not pass"
made_by per-unit "a second run"
gen1 BLINK_GEN1_PER_UNIT=1 CI=true || bad "a build under CI did not pass"
made_by whole-unit "CI=true"

for form in "" 1; do
    for src in src/blinkc_main.bl src/cli.bl; do
        for how in exit error-line no-output; do
            gen1 BLINK_GEN1_PER_UNIT="$form" FAKE_BAD_SRC="$src" FAKE_BAD="$how" \
                && bad "passed when $src fails with '$how' (per unit: '${form:-0}')"
            grep -q "gen1: FAIL gen0 does not .* $src" "$WORK/log" || bad "$src, '$how' (per unit: '${form:-0}'): the output does not name the source"
        done
    done
done
gen1 FAKE_BAD_LINK=1 && bad "passed when the whole-unit link fails"
grep -q "gen1: FAIL cc could not link" "$WORK/log" || bad "a failed link is not named"

# The form each gate gives gen1.sh, through the real Taskfile. Every script is a stub, and
# gen1.sh writes the form it was asked for and stops the run.
G="$WORK/gates"
mkdir -p "$G/scripts"
cp Taskfile.yml "$G/"
for s in scripts/*.sh; do printf '#!/bin/bash\nexit 0\n' > "$G/$s"; done
printf '#!/bin/bash\necho 2\n' > "$G/scripts/default_jobs.sh"
printf '#!/bin/bash\nshift 2\nBLINK_GATE_SCOPE=fake exec "$@"\n' > "$G/scripts/capped.sh"
printf '#!/bin/bash\necho "form=${BLINK_GEN1_PER_UNIT:-whole}" >> form\nexit 1\n' > "$G/scripts/gen1.sh"
chmod +x "$G"/scripts/*.sh
# gate <form> <what> [VAR=value ...] <task>
gate() {
    local want="$1" what="$2"
    shift 2
    rm -rf "$G/form" "$G/.task"
    (cd "$G" && env -u CI -u BLINK_GEN1_PER_UNIT -u BLINK_GATE_SCOPE "${@:1:$#-1}" task "${@: -1}") > "$WORK/log" 2>&1
    [ "$(cat "$G/form" 2>/dev/null)" = "$want" ] || bad "$what: gen1.sh got '$(cat "$G/form" 2>/dev/null)', not '$want'"
}
gate form=1 "task gen1" gen1
gate form=1 "task ci-impact" ci-impact
gate form=1 "task ci-fast" ci-fast
gate form=whole "task ci" ci
gate form=whole "task ci in a scope made by hand" BLINK_GATE_SCOPE=hand ci
gate "" "task ci with the switch exported" BLINK_GEN1_PER_UNIT=1 ci
gate "" "task ci-release with the switch exported" BLINK_GEN1_PER_UNIT=1 ci-release

[ "$fail" -eq 0 ] && echo "test_gen1: ok"
exit "$fail"
