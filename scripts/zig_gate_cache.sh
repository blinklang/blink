#!/bin/bash
# Run a gate with a zig cache of its own, and remove that cache when the gate ends. Zig
# keys an entry by the absolute paths of the inputs, and the tests build in new temp
# directories, so a shared cache grows on each run and nearly never hits.
#
#   scripts/zig_gate_cache.sh <command> [<arg> ...]
#
# A ZIG_GLOBAL_CACHE_DIR that is already set is used as it is and nothing is removed: the
# caller chose it, or a parent gate made it and removes it.
set -u

[ $# -gt 0 ] || { echo "usage: scripts/zig_gate_cache.sh <command> [<arg> ...]" >&2; exit 2; }
[ -z "${ZIG_GLOBAL_CACHE_DIR:-}" ] || exec "$@"

root=$(cd "$(dirname "$0")/.." && pwd -P) || exit 2

# Whether a process still has the dir as its cache: a gate that was stopped can leave
# processes behind. env -u, or grep would find itself.
in_use() {
    env -u ZIG_GLOBAL_CACHE_DIR grep -qsxzF -- "ZIG_GLOBAL_CACHE_DIR=$1" /proc/[0-9]*/environ
}

# Every removal goes through this.
remove_ours() {
    case "$1" in "$root"/build/zig-gate.*) ;; *) return ;; esac
    case "${1##*/zig-gate.}" in '' | *[!0-9]*) return ;; esac
    [ -d "$1" ] && [ ! -L "$1" ] && ! in_use "$1" && rm -rf -- "$1"
}

# A gate that was killed left its dir behind. A reused pid only keeps a dir until later.
for d in "$root"/build/zig-gate.*; do
    pid=${d##*.}
    case "$pid" in '' | *[!0-9]*) continue ;; esac
    kill -0 "$pid" 2>/dev/null || [ -e "/proc/$pid" ] || remove_ours "$d"
done

dir=$root/build/zig-gate.$$
# A leftover of this pid belonged to a gate that has ended.
remove_ours "$dir"
if ! mkdir -p "$root/build" || ! mkdir "$dir"; then
    echo "zig_gate_cache.sh: cannot make $dir, so zig uses its default cache" >&2
    exec "$@"
fi
export ZIG_GLOBAL_CACHE_DIR=$dir

got=
hits=0
pid=
forward() {
    got=$1
    hits=$((hits + 1))
    [ -z "$pid" ] || kill -"$1" "$pid" 2>/dev/null
}
trap 'remove_ours "$dir"' EXIT
trap 'forward HUP' HUP
trap 'forward INT' INT
trap 'forward TERM' TERM
# In the background, so that a signal to this script alone reaches the gate at once. It
# stays in this process group, so a signal to the group reaches the gate too.
(trap - INT QUIT; exec "$@") <&0 &
pid=$!
# A signal that arrived before pid was set has not been sent on.
[ -z "$got" ] || kill -"$got" "$pid" 2>/dev/null
while :; do
    seen=$hits
    wait "$pid"
    rc=$?
    # A trapped signal ends the wait early: wait again for the gate's own status.
    [ "$hits" != "$seen" ] && kill -0 "$pid" 2>/dev/null || break
done
# A stopped gate's processes may take a moment to end. One that runs on keeps the dir for
# a later gate to reap.
if [ -n "$got" ]; then
    for _ in $(seq 20); do
        in_use "$dir" || break
        sleep 0.1
    done
fi
remove_ours "$dir"
# A shell that waits for this script stops only when the signal itself killed it.
if [ -n "$got" ] && [ "$rc" = $((128 + $(kill -l "$got"))) ]; then
    trap - "$got"
    kill -"$got" "$$"
fi
exit "$rc"
