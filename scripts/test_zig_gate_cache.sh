#!/bin/bash
# Proves scripts/zig_gate_cache.sh: a gate's zig cache is gone when the gate ends, however
# it ends; only the dirs of dead gates are reaped; a cache the caller chose stays; and the
# gate's exit code passes through. Runs on a copy of the script in a temp tree.
# Linux only (/proc, `env --default-signal`), as are the runners of our gates.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
R=$(cd "$WORK" && pwd -P)/r
mkdir -p "$R/scripts"
cp scripts/zig_gate_cache.sh "$R/scripts/"
gate="$R/scripts/zig_gate_cache.sh"
fail=0
flunk() { echo "test_zig_gate_cache: $1"; fail=1; }

# This test runs inside a gate that already has a cache; each case starts as a top-level run.
run() { env -u ZIG_GLOBAL_CACHE_DIR "$gate" "$@"; }
dirs() { ls -d "$R"/build/zig-gate.* 2>/dev/null; }

# Puts a file in the cache it was given, and reports the dir.
cat > "$WORK/use.sh" <<'SH'
#!/bin/bash
[ -d "$ZIG_GLOBAL_CACHE_DIR" ] && [ ! -L "$ZIG_GLOBAL_CACHE_DIR" ] || exit 99
mkdir -p "$ZIG_GLOBAL_CACHE_DIR/o/x" && echo c > "$ZIG_GLOBAL_CACHE_DIR/o/x/a.o"
echo "$ZIG_GLOBAL_CACHE_DIR"
exit "${1:-0}"
SH
chmod +x "$WORK/use.sh"

for want in 0 7; do
    got=$(run "$WORK/use.sh" "$want")
    rc=$?
    [ "$rc" = "$want" ] || flunk "exit $want: got $rc"
    case "$got" in
        "$R"/build/zig-gate.[0-9]*) ;;
        *) flunk "exit $want: the gate got the cache [$got]" ;;
    esac
    [ -z "$(dirs)" ] || flunk "exit $want: left $(dirs)"
done

got=$(echo from-stdin | run cat)
[ "$got" = from-stdin ] || flunk "stdin did not reach the gate: [$got]"

got=$(ZIG_GLOBAL_CACHE_DIR= "$gate" "$WORK/use.sh")
case "$got" in
    "$R"/build/zig-gate.[0-9]*) ;;
    *) flunk "an empty variable: the gate got the cache [$got]" ;;
esac

# A nested gate uses its parent's cache and leaves it for the parent.
got=$(run bash -c '"$1" "$2" >/dev/null; [ -f "$ZIG_GLOBAL_CACHE_DIR/o/x/a.o" ] && echo kept' _ "$gate" "$WORK/use.sh")
[ "$got" = kept ] || flunk "a nested gate removed its parent's cache"

mkdir -p "$WORK/own"
echo mine > "$WORK/own/keep"
got=$(ZIG_GLOBAL_CACHE_DIR="$WORK/own" "$gate" "$WORK/use.sh")
[ "$got" = "$WORK/own" ] || flunk "a caller's cache: the gate got [$got]"
[ "$(cat "$WORK/own/keep" 2>/dev/null)" = mine ] && [ -f "$WORK/own/o/x/a.o" ] || flunk "a caller's cache lost its content"

sleep 30 &
live=$!
dead=$(bash -c 'echo $$')
mkdir -p "$R/build/zig-gate.$dead/o" "$R/build/zig-gate.$live" "$R/build/zig-gate.${dead}x" "$R/build/zig-gate." "$WORK/target"
echo mine > "$WORK/target/keep"
dead2=$(bash -c 'echo $$')
ln -s "$WORK/target" "$R/build/zig-gate.$dead2"
: > "$R/build/zig-gate.0"
run true
kill "$live" 2>/dev/null
[ ! -e "$R/build/zig-gate.$dead" ] || flunk "the dir of a dead gate stays"
[ -d "$R/build/zig-gate.$live" ] || flunk "the dir of a live gate was reaped"
[ -d "$R/build/zig-gate.${dead}x" ] && [ -d "$R/build/zig-gate." ] || flunk "reaped a name that is not zig-gate.<digits>"
[ -L "$R/build/zig-gate.$dead2" ] && [ -f "$WORK/target/keep" ] || flunk "reaped through or removed a symlink"
[ -f "$R/build/zig-gate.0" ] || flunk "removed a plain file"
rm -rf "$R/build"

# A signal to the gate alone, then to its whole job as a terminal or a cancel sends it.
cat > "$WORK/wait.sh" <<'SH'
#!/bin/bash
: > "$ZIG_GLOBAL_CACHE_DIR/started"
: > "$1"
exec sleep 30
SH
chmod +x "$WORK/wait.sh"
for row in TERM:143 INT:130 HUP:129; do
    sig=${row%:*} want=${row#*:}
    for to in gate job; do
        rm -f "$WORK/mark"
        # Job control gives the job a process group of its own and leaves INT on.
        set -m
        env --default-signal=HUP,INT,TERM -u ZIG_GLOBAL_CACHE_DIR "$gate" "$WORK/wait.sh" "$WORK/mark" >/dev/null 2>&1 &
        job=$!
        set +m
        for _ in $(seq 100); do
            [ -e "$WORK/mark" ] && break
            sleep 0.1
        done
        [ -e "$WORK/mark" ] || flunk "SIG$sig to the $to: the gate never ran"
        start=$SECONDS
        if [ "$to" = gate ]; then kill -"$sig" "$job" 2>/dev/null; else kill -"$sig" -- "-$job" 2>/dev/null; fi
        wait "$job" 2>/dev/null
        rc=$?
        [ "$rc" = "$want" ] || flunk "SIG$sig to the $to: want exit $want, got $rc"
        [ $((SECONDS - start)) -lt 20 ] || flunk "SIG$sig to the $to: the gate ran on"
        [ -z "$(dirs)" ] || flunk "SIG$sig to the $to: left $(dirs)"
        kill -KILL -- "-$job" 2>/dev/null
        rm -rf "$R/build"
    done
done

# A process of the gate that outlives the gate keeps the cache, until a later gate reaps it.
cat > "$WORK/orphan.sh" <<'SH'
#!/bin/bash
bash -c ': > "$1"; sleep 3; [ -d "$ZIG_GLOBAL_CACHE_DIR" ] && : > "$2"' _ "$1" "$2" &
wait
SH
chmod +x "$WORK/orphan.sh"
rm -f "$WORK/mark" "$WORK/kept"
env --default-signal=HUP,INT,TERM -u ZIG_GLOBAL_CACHE_DIR "$gate" "$WORK/orphan.sh" "$WORK/mark" "$WORK/kept" >/dev/null 2>&1 &
job=$!
for _ in $(seq 100); do
    [ -e "$WORK/mark" ] && break
    sleep 0.1
done
kill -TERM "$job" 2>/dev/null
wait "$job" 2>/dev/null
rc=$?
[ "$rc" = 143 ] || flunk "a gate with a process left: want exit 143, got $rc"
run true
for _ in $(seq 100); do
    [ -e "$WORK/kept" ] && break
    sleep 0.1
done
[ -e "$WORK/kept" ] || flunk "the cache went while a process of the gate still used it"
sleep 0.5
run true
[ -z "$(dirs)" ] || flunk "the dir of an ended gate with no process left stays: $(dirs)"
rm -rf "$R/build"

# A signal that arrives before the script knows the pid of the gate still stops the gate.
sed 's/^pid=\$!$/sleep 1; pid=$!/' scripts/zig_gate_cache.sh > "$R/scripts/slow_fork.sh"
chmod +x "$R/scripts/slow_fork.sh"
grep -q '^sleep 1; pid=' "$R/scripts/slow_fork.sh" || flunk "no 'pid=\$!' line to slow down"
env --default-signal=HUP,INT,TERM -u ZIG_GLOBAL_CACHE_DIR "$R/scripts/slow_fork.sh" sleep 30 >/dev/null 2>&1 &
job=$!
sleep 0.4
start=$SECONDS
kill -TERM "$job" 2>/dev/null
wait "$job" 2>/dev/null
rc=$?
[ "$rc" = 143 ] && [ $((SECONDS - start)) -lt 20 ] || flunk "TERM at the fork: want exit 143 at once, got $rc after $((SECONDS - start))s"

# A second signal must not end the wait while the gate runs on.
cat > "$WORK/slow_stop.sh" <<'SH'
#!/bin/bash
trap ':' INT TERM HUP
: > "$1"
for _ in 1 2 3 4 5 6; do sleep 0.5; done
exit 5
SH
chmod +x "$WORK/slow_stop.sh"
rm -f "$WORK/mark"
env --default-signal=HUP,INT,TERM -u ZIG_GLOBAL_CACHE_DIR "$gate" "$WORK/slow_stop.sh" "$WORK/mark" >/dev/null 2>&1 &
job=$!
for _ in $(seq 100); do
    [ -e "$WORK/mark" ] && break
    sleep 0.1
done
kill -TERM "$job" 2>/dev/null
sleep 0.3
kill -TERM "$job" 2>/dev/null
wait "$job" 2>/dev/null
rc=$?
[ "$rc" = 5 ] || flunk "two signals: want the gate's own exit 5, got $rc"
rm -rf "$R/build"

grep -q 'scripts/zig_gate_cache\.sh {{end}}\./scripts/capped\.sh --name' Taskfile.yml ||
    flunk "the capped Taskfile dispatcher does not run through scripts/zig_gate_cache.sh"

[ "$fail" -eq 0 ] && echo "test-zig-gate-cache: ok"
exit "$fail"
