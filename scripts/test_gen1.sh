#!/bin/bash
# Proves scripts/gen1.sh goes red when gen0 cannot build a compiler binary, in both forms: a
# nonzero exit, an `error[` line with exit 0, and an exit 0 with no output. Proves too which form
# each switch and each gate task picks, and that the per-unit form installs the binary of this run and not one that
# an earlier run left. Proves that the source record names a gen1 only while it holds the source as
# it is now. Proves last that the input stamp skips a per-unit build only when each input and
# each output is as that build left it. gen0, cc and cc_unit.sh are fakes, so nothing is compiled.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0
bad() { echo "test_gen1: FAIL $1"; sed 's/^/    /' "$WORK/log"; fail=1; }

T="$WORK/tree"
mkdir -p "$T/scripts" "$T/build/gen0/bin" "$T/build/gen0/share/blink" "$T/lib/std" "$T/lib/pkg" "$T/src" "$T/bootstrap" "$T/tests"
cp scripts/gen1_stamp.sh scripts/gen1_source.sh scripts/gen1.sh scripts/gen1_per_unit.sh scripts/gen1_whole_unit.sh scripts/link_opt.sh scripts/lto_opt.sh "$T/scripts/"
touch "$T/build/gen0/share/blink/libblink_std.a" "$T/build/gen0/share/blink/libblink_std.h"
for s in stage_tls_engine flatten_runtime; do printf '#!/bin/bash\nexit 0\n' > "$T/scripts/$s.sh"; done
printf '#!/bin/bash\necho 2\n' > "$T/scripts/default_jobs.sh"
printf '#!/bin/bash\ncat bootstrap/gc.c > "$1"\n' > "$T/scripts/gen_gc_unity.sh"
for f in src/cli.bl src/blinkc_main.bl lib/std/str.bl lib/pkg/toml.bl bootstrap/gc.c bootstrap/runtime_core.h scripts/gen0_pin.sh tests/test_a.bl CHANGELOG.md; do echo a > "$T/$f"; done
printf 'build/\n*.o\n/blink.lock\n' > "$T/.gitignore"
git -C "$T" init -q && git -C "$T" add -A || exit 2
mkdir "$WORK/bin"
mkdir "$WORK/sys"
echo a > "$WORK/sys/gc.h"
echo a > "$WORK/sys/libgc.so"
echo a > "$WORK/sys/Scrt1.o"
fake_cc() {
    cat > "$WORK/bin/cc" <<E2
#!/bin/bash
case "\$*" in
    -M*) printf -- '-: \\\\\n $WORK/sys/gc.h\n' ;;
    *-Wl,-t*) [ -z "\${FAKE_BAD_TRACE:-}" ] || { [ "\$FAKE_BAD_TRACE" = empty ]; exit; }; echo "$WORK/sys/Scrt1.o"; echo /tmp/gone.o; echo "($WORK/sys/libgc.so)member.o" ;;
    -print-*) echo "\${1#*=}" ;;
    *) echo "fake cc $1" ;;
esac
E2
    chmod +x "$WORK/bin/cc"
}
fake_cc 1

# The binary that either form makes: it builds the stdlib archive as gen1 does, and says which
# form and which run made it.
cat > "$WORK/make_binary" <<'E2'
#!/bin/bash
cat > "$1" <<E3
#!/bin/bash
[ "\$1" = --made-by ] && { echo "$2 $FAKE_RUN"; exit 0; }
[ -z "\${BLINK_ROOT:-}" ] || { echo "the archive build got BLINK_ROOT"; exit 1; }
[ -z "\${FAKE_STOP_ARCHIVE:-}" ] || { kill -9 "\$PPID"; exit 1; }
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
# Kills the gen1.sh that runs this: the topmost ancestor with that name, before the test itself.
stop_gen1() {
    local p=$PPID last=
    while [ "$p" -gt 1 ]; do
        case "$(ps -o args= -p "$p")" in */tree/scripts/gen1.sh) last=$p ;; esac
        p=$(ps -o ppid= -p "$p" | tr -d ' ')
    done
    [ -n "$last" ] && kill -9 "$last"
}
[ -n "${FAKE_DURING:-}" ] && [ "$2" = src/cli.bl ] && eval "$FAKE_DURING"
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
    env -u CI -u BLINK_GEN1_PER_UNIT -u BLINK_GEN1_STAMP -u BLINK_CACHE_DIR -u GEN0_DIR PATH="$WORK/bin:$PATH" FAKE_RUN="run$run" "$@" "$T/scripts/gen1.sh" > "${LOG:-$WORK/log}" 2>&1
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
echo b > "$T/src/cli.bl"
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

# The source record. A test takes gen1 for a compiler of this source on its word.
# proves [VAR=value ...]: whether the record proves the installed blink, through a link to it.
ln -s gen1/bin/blink "$T/build/blink"
proves() { (cd "$T" && env -u BLINK_GEN1_SOURCE "$@" ./scripts/gen1_source.sh proves build/blink) > "$WORK/log" 2>&1; }
# recorded <what> <per unit>: a build that the record proves.
recorded() { gen1 BLINK_GEN1_PER_UNIT="$2" BLINK_GEN1_STAMP=0 && proves || bad "a build before '$1' is not proved (per unit: '${2:-0}')"; }
# unproved <what> <change> <undo>: the change ends the proof, and the same bytes again bring it back.
unproved() {
    (cd "$T" && eval "$2") || bad "$1: the change itself failed"
    proves && bad "$1 leaves gen1 proved"
    (cd "$T" && eval "$3") || bad "$1: the undo itself failed"
    proves || bad "$1, undone, leaves gen1 without its proof"
}
echo '    const c: Str = #embed("../CHANGELOG.md")' > "$T/src/embeds.bl"
for form in "" 1; do
    recorded "a failed build" "$form"
    gen1 BLINK_GEN1_PER_UNIT="$form" BLINK_GEN1_STAMP=0 FAKE_BAD_SRC=src/cli.bl FAKE_BAD=exit && bad "a failed build passed"
    proves && bad "a failed build is proved (per unit: '${form:-0}')"
    recorded "each change" "$form"
done
for f in src/cli.bl lib/std/str.bl lib/pkg/toml.bl bootstrap/runtime_core.h CHANGELOG.md; do
    unproved "an edited $f" "cp $f x; echo zz >> $f" "mv x $f"
done
unproved "a new source" 'echo a > src/new.bl' 'rm src/new.bl'
unproved "a removed source" 'mv lib/std/str.bl x' 'mv x lib/std/str.bl'
unproved "another binary" 'cp -p build/gen1/bin/blink x; echo "# z" >> build/gen1/bin/blink' 'mv x build/gen1/bin/blink'
unproved "build/blink from another build" 'ln -sfn gen0/bin/blink build/blink' 'ln -sfn gen1/bin/blink build/blink'
# A corpus sandbox links the dirs of the tree, and gen1's own blink.
mkdir -p "$WORK/sandbox/build"
for d in src lib bootstrap scripts; do ln -s "$T/$d" "$WORK/sandbox/$d"; done
ln -s "$T/build/gen1/bin/blink" "$WORK/sandbox/build/blink"
(cd "$WORK/sandbox" && ./scripts/gen1_source.sh proves build/blink) || bad "gen1 is not proved from a corpus sandbox"
proves BLINK_GEN1_SOURCE=0 && bad "BLINK_GEN1_SOURCE=0 leaves gen1 proved"
during() {
    gen1 BLINK_GEN1_PER_UNIT=1 BLINK_GEN1_STAMP=0 FAKE_DURING="$2" || bad "a build with $1 did not pass"
    proves && bad "a build with $1 is proved"
}
during "an edit during it" 'echo z >> lib/std/str.bl'
during "an undone edit during it" 'cp lib/std/str.bl k; echo i > lib/std/str.bl; cat k > lib/std/str.bl; rm k'
rm "$T/build/blink" "$T/src/embeds.bl"

# The input stamp.
# unit [VAR=value ...]: one per-unit run.
unit() { gen1 BLINK_GEN1_PER_UNIT=1 "$@"; }
# stamped: a per-unit build that the next run may skip. A new input forces it to build.
stamped() {
    echo "$run" > "$T/src/fresh.bl"
    unit || bad "a per-unit build before '$1' did not pass"
    made_by per-unit "the build before '$1'"
    built=$run
    skips "the run before '$1'"
}
# skips <what> [VAR=value ...]: the run passes and leaves the binaries of the stamped build.
skips() {
    local what="$1"
    shift
    unit "$@" || bad "$what: the run did not pass"
    [ "$("$T/build/gen1/bin/blink" --made-by 2>&1)" = "per-unit run$built" ] || bad "$what: gen1 was built again"
}
# builds <what> [VAR=value ...]: the run does not take the stamped build.
builds() {
    local what="$1"
    shift
    unit "$@" || bad "$what: the run did not pass"
    made_by per-unit "$what"
    built=$run
}

stamped "no change"
skips "no change"
(cd "$T" && ./scripts/gen1_source.sh proves build/gen1/bin/blink) || bad "a skipped build loses its source record"
grep -q "gen1: .*no input changed" "$WORK/log" || bad "a skipped build does not say so"
echo b > "$T/tests/test_a.bl"
skips "an edited test"
touch "$T/src/cli.bl"
skips "a new time on the same bytes"
skips "another job count" BLINK_JOBS=7 BLINK_GATE_SCOPE=x BLINK_CHILD_CAP=x

# changes <what> <command>: the command runs in the tree when a run would skip, and the next run builds.
changes() {
    skips "the run before '$1'"
    (cd "$T" && eval "$2") || bad "$1: the change itself failed"
    builds "$1"
}
changes "an edited source" 'echo c > src/cli.bl'
changes "a new untracked source" 'echo c > src/new.bl'
changes "a removed source" 'rm src/new.bl'
changes "a source that git ignores" 'echo c > bootstrap/x.o'
changes "an edited stdlib module" 'echo c > lib/std/str.bl'
changes "a new stdlib module" 'echo c > lib/std/new.bl'
changes "an edited package module" 'echo c > lib/pkg/toml.bl'
changes "an edited runtime header" 'echo c > bootstrap/runtime_core.h'
changes "an edited runtime file" 'echo c > bootstrap/gc.c'
grep -q c "$T/build/gc_unity.c" || bad "an edited GC source does not reach build/gc_unity.c"
changes "an edited embedded text" 'echo c > CHANGELOG.md'
for f in gen1.sh gen1_source.sh gen1_stamp.sh gen1_per_unit.sh link_opt.sh lto_opt.sh flatten_runtime.sh gen0_pin.sh; do
    changes "an edited scripts/$f" "echo '# c' >> scripts/$f"
done
changes "a new lock file" 'echo c > blink.lock'
changes "a new gen0 blink" 'echo "# c" >> build/gen0/bin/blink'
changes "a new gen0 blinkc" 'echo "# c" >> build/gen0/bin/blinkc'
changes "a new gen0 archive" 'echo c > build/gen0/share/blink/libblink_std.a'
changes "another cc" 'fake_cc 2'
changes "another system header" 'echo c > "$WORK/sys/gc.h"'
changes "another system library" 'echo c > "$WORK/sys/libgc.so"'
changes "another startup object" 'echo c > "$WORK/sys/Scrt1.o"'
changes "a removed blink" 'rm build/gen1/bin/blink'
changes "a replaced blink" 'cp build/gen1/bin/blink x && echo "# c" >> x && mv x build/gen1/bin/blink'
changes "a replaced blinkc" 'echo "# c" >> build/gen1/bin/blinkc'
changes "a half-written blinkc" 'head -c 20 build/gen1/bin/blinkc > x && cat x > build/gen1/bin/blinkc && rm x'
changes "a blink that cannot run" 'chmod -x build/gen1/bin/blink'
changes "a changed stdlib archive" 'echo c > build/std-cache/k/libblink_std.a'
changes "a removed stdlib archive" 'rm build/std-cache/k/libblink_std.a'
changes "build/ linked to another archive" 'mkdir -p build/std-cache/j && touch build/std-cache/j/libblink_std.a && ln -sfn std-cache/j/libblink_std.a build/libblink_std.a'

last=
for v in BLINK_GEN1_LINK_OPT=-O0 BLINK_TRACE=x BLINK_NEW_SWITCH=1 GC_FREE_SPACE_DIVISOR=9 CPATH=/x LIBRARY_PATH=/x CFLAGS=-g; do
    skips "the run before '$v'" $last
    builds "$v" "$v"
    last=$v
done
cp -a "$T/build/gen0" "$T/build/gen0b"
stamped "another gen0 dir"
builds "another gen0 dir" GEN0_DIR=build/gen0b

stamped "the stamp turned off"
builds "BLINK_GEN1_STAMP=0" BLINK_GEN1_STAMP=0
builds "the run after BLINK_GEN1_STAMP=0"
builds "the object cache turned off" BLINK_CACHE_DIR=
builds "the object cache turned off, again" BLINK_CACHE_DIR=

# A whole-unit gate never takes a stamped build, and never leaves a stamp.
stamped "a whole-unit build"
gen1 || bad "a whole-unit build after a per-unit one did not pass"
made_by whole-unit "a whole-unit build after a per-unit one"
gen1 || bad "a second whole-unit build did not pass"
made_by whole-unit "a second whole-unit build"
builds "a per-unit run after a whole-unit build"
gen1 BLINK_GEN1_PER_UNIT=1 CI=true || bad "a build under CI after a per-unit one did not pass"
made_by whole-unit "a build under CI after a per-unit one"

# A build that failed or stopped leaves no stamp, for the same inputs.
stamped "a failed build"
echo d > "$T/src/cli.bl"
unit FAKE_BAD_SRC=src/cli.bl FAKE_BAD=exit && bad "a failed build passed"
unit FAKE_BAD_SRC=src/cli.bl FAKE_BAD=exit && bad "a failed build passed on its second run"
builds "the run after a failed build"
echo e > "$T/src/cli.bl"
unit FAKE_DURING=stop_gen1 && bad "a stopped build passed"
builds "the run after a stopped build"
echo e2 > "$T/src/cli.bl"
unit FAKE_STOP_ARCHIVE=1 && bad "a build stopped at the archive passed"
builds "the run after a build stopped at the archive"

# An edit during the build earns no stamp, and neither does one that is undone before the end.
echo f > "$T/src/cli.bl"
unit FAKE_DURING='echo g > lib/std/str.bl' || bad "a build with an edit during it did not pass"
builds "the run after an edit during the build"
echo c > "$T/src/gone.bl"
unit FAKE_DURING='rm src/gone.bl' || bad "a build with a removal during it did not pass"
builds "the run after a removal during the build"
echo h > "$T/src/cli.bl"
unit FAKE_DURING='cp lib/std/str.bl k; echo i > lib/std/str.bl; cat k > lib/std/str.bl; rm k' || bad "a build with an undone edit did not pass"
builds "the run after an undone edit during the build"

echo k > "$T/src/cli.bl"
unit FAKE_DURING='echo i > lib/std/tmp.bl; rm lib/std/tmp.bl' || bad "a build with a file that came and went did not pass"
builds "the run after a file that came and went"

# Two runs at once: the second waits, then builds from the edited input.
echo l > "$T/src/cli.bl"
hold="$WORK/hold"
LOG="$WORK/first" gen1 BLINK_GEN1_PER_UNIT=1 FAKE_DURING="touch $hold; while [ -e $hold ]; do sleep 0.05; done" & first=$!
until [ -e "$hold" ]; do sleep 0.05; done
echo m > "$T/src/cli.bl"
run=$((run + 1))
(sleep 1; rm "$hold") &
builds "a run beside another one"
grep -q "waiting for another gen1 build" "$WORK/log" || bad "the second of two runs does not say that it waits"
wait "$first" || bad "the first of two runs did not pass"
skips "the run after two at once"

gen1 BLINK_ROOT="$T" || bad "an exported BLINK_ROOT reaches the archive build"

# An input that cannot be read earns no stamp.
if [ "$(id -u)" -ne 0 ]; then
    stamped "an input that cannot be read"
    echo j > "$T/lib/std/secret.bl"
    chmod 000 "$T/lib/std/secret.bl"
    builds "an input that cannot be read"
    builds "an input that cannot be read, again"
    rm -f "$T/lib/std/secret.bl"
fi

# So does a compiler whose link names no file, or fails because a library is not there.
for how in empty broken; do
    stamped "a link trace that is $how"
    builds "a link trace that is $how" FAKE_BAD_TRACE=$how
    grep -q "gen1_stamp: .*the stamp is off" "$WORK/log" || bad "a link trace that is $how: the run does not say that the stamp is off"
    builds "a link trace that is $how, again" FAKE_BAD_TRACE=$how
done

# Every file that the sources embed is an input, less build/gc_unity.c, which is made from inputs.
./scripts/gen1_stamp.sh inputs > "$WORK/inputs" 2> "$WORK/log" || bad "the inputs of this tree cannot be listed"
embeds=$(grep -rhoE '^[^/]*#embed\("\.\./[^"]+"\)' src/*.bl | sed 's/.*("\.\.\///; s/")$//' | grep -v '^build/gc_unity\.c$')
[ -n "$embeds" ] || bad "found no #embed in src/"
while IFS= read -r f; do
    grep -qF "  $f" "$WORK/inputs" || bad "src/ embeds $f, and the stamp does not cover it"
done <<< "$embeds"

# The form each gate gives gen1.sh, through the real Taskfile. Every script is a stub, and
# gen1.sh writes the form it was asked for and stops the run.
G="$WORK/gates"
mkdir -p "$G/scripts"
cp Taskfile.yml "$G/"
for s in scripts/*.sh; do printf '#!/bin/bash\nexit 0\n' > "$G/$s"; done
printf '#!/bin/bash\necho 2\n' > "$G/scripts/default_jobs.sh"
printf '#!/bin/bash\nshift 2\nBLINK_GATE_SCOPE=fake exec "$@"\n' > "$G/scripts/capped.sh"
printf '#!/bin/bash\necho "form=${BLINK_GEN1_PER_UNIT:-whole}" >> form\nexit 1\n' > "$G/scripts/gen1.sh"
# Real, because each gate runs its command through it.
cp scripts/zig_gate_cache.sh "$G/scripts/"
# What the release gate runs before it reaches gen1.
mkdir -p "$G/bootstrap" "$G/build"
printf '#!/bin/bash\necho "Bootstrap verified"\n' > "$G/bootstrap/bootstrap.sh"
for f in build/blink build/blinkc; do printf '#!/bin/bash\nexit 0\n' > "$G/$f"; done
echo 0.0.0 > "$G/VERSION"
git -C "$G" init -q
chmod +x "$G"/scripts/*.sh "$G/bootstrap/bootstrap.sh" "$G/build/blink" "$G/build/blinkc"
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
# The parts of ci-release that release.yml runs on their own.
for t in ci-release-prepare ci-release-corpus-shard; do
    gate form=whole "task $t" "$t"
    gate "" "task $t with the switch exported" BLINK_GEN1_PER_UNIT=1 "$t"
done
# The step through which ci-release reaches gen1.
gate form=whole "task corpus-per-module" corpus-per-module
gate "" "task corpus-per-module with the switch exported" BLINK_GEN1_PER_UNIT=1 corpus-per-module

[ "$fail" -eq 0 ] && echo "test_gen1: ok"
exit "$fail"
