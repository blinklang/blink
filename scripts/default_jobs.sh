#!/bin/sh
# Print the gate's worker budget: the most workers that all of a gate's
# parallel stages may run at once. Each fan-out takes its worker count from
# here, and scripts/inner_jobs.sh splits the count further for the processes
# that each worker starts, so no layer multiplies another. This is the only
# gate script that reads the CPU count. See docs/build/gate-memory-budget.md.
#
# CPUs: on an open machine take half the CPUs, so a sweep that forks
# timeout -> blink -> cc per file leaves room for everything else. When a
# cgroup CPU quota or an affinity mask already holds this process to fewer
# CPUs than the machine has (nproc < nproc --all, as under
# blink-gates.slice), that limit has already set the room aside, and
# halving it again leaves half the allowed CPUs idle.
#
# Memory: no more workers than the gate's memory cap holds at
# BLINK_GATE_WORKER_MEMORY each, so a machine with many CPUs does not run the
# gate into its cap. "infinity" for either size drops this limit.
#
# A stage whose workers are heavier than 1G names itself: `default_jobs.sh test`
# sizes the `blink test` fan-out. Each of its workers is a `blink __test-build`
# (about 620MB at its peak) with a cc1 under it (about 800MB), and the parent
# `blink test` holds its own memory for the whole run, so the stage count is
# (gate cap - parent) / worker. Measured on 2026-12-23, see
# docs/build/gate-memory-budget.md.
#
# Usage: default_jobs.sh [test]
#
# Env:
#   BLINK_GATE_MEMORY_MAX=12G          the gate's memory cap, as scripts/capped.sh sets it
#   BLINK_GATE_WORKER_MEMORY=1G        memory to allow for each worker
#   BLINK_GATE_TEST_WORKER_MEMORY=1400M  memory to allow for each `blink test` worker (stage test)
#   BLINK_GATE_TEST_PARENT_MEMORY=1500M  memory to set aside for the `blink test` parent (stage test)
case "${1:-}" in
    '' | test) stage=${1:-} ;;
    *) echo "usage: default_jobs.sh [test]" >&2; exit 2 ;;
esac
n=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 8)
all=$(nproc --all 2>/dev/null || echo "$n")
if [ "$n" -lt "$all" ]; then
    j=$n
else
    j=$((n / 2))
fi

# kib <systemd size>: KiB, or nothing for infinity or a size with no number.
kib() {
    num=${1%[KkMmGgTt]}
    case "$num" in '' | *[!0-9]*) return ;; esac
    # Shell arithmetic reads a leading 0 as octal.
    num=${num#"${num%%[!0]*}"}
    num=${num:-0}
    case "$1" in
        *[Kk]) echo "$num" ;;
        *[Mm]) echo $((num * 1024)) ;;
        *[Gg]) echo $((num * 1024 * 1024)) ;;
        *[Tt]) echo $((num * 1024 * 1024 * 1024)) ;;
        *) echo $(((num + 1023) / 1024)) ;;
    esac
}
# size <name> <value>: KiB of the value. systemd also takes sizes such as 4.5G
# or 50%, which give no number here; say so, as the gate then caps at that
# size while the workers fill the CPUs.
size() {
    s=$(kib "$2")
    [ -z "$s" ] && [ "$2" != infinity ] &&
        echo "default_jobs: cannot read $1=$2 (use K, M, G or T); the worker budget has no memory limit" >&2
    echo "$s"
}
gate=$(size BLINK_GATE_MEMORY_MAX "${BLINK_GATE_MEMORY_MAX:-12G}")
reserve=0
if [ "$stage" = test ]; then
    worker=$(size BLINK_GATE_TEST_WORKER_MEMORY "${BLINK_GATE_TEST_WORKER_MEMORY:-1400M}")
    reserve=$(size BLINK_GATE_TEST_PARENT_MEMORY "${BLINK_GATE_TEST_PARENT_MEMORY:-1500M}")
    [ -z "$reserve" ] && reserve=0
else
    worker=$(size BLINK_GATE_WORKER_MEMORY "${BLINK_GATE_WORKER_MEMORY:-1G}")
fi
if [ -n "$gate" ] && [ -n "$worker" ] && [ "$worker" -gt 0 ]; then
    m=$(((gate - reserve) / worker))
    [ "$gate" -le "$reserve" ] && m=0
    [ "$m" -lt "$j" ] && j=$m
fi
[ "$j" -lt 1 ] && j=1
echo "$j"
