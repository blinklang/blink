#!/bin/sh
# Prints the link-time optimization flag for a one-unit cc link of a compiler binary,
# -flto=<jobs>, or nothing when cc does not take it; the link then runs without it.
# scripts/link_opt.sh names the -O level, and this flag does not change it.
#
# Each binary is one C unit, which cc optimizes on one core while the build waits. With the
# flag cc splits the unit into partitions and optimizes them at once. The job count changes
# no byte of the binary. It is default_jobs, the CPU and memory share of a gate.
cd "$(dirname "$0")/.." || exit 1
jobs=$(./scripts/default_jobs.sh) || exit 1
probe=$(mktemp -d) || exit 1
trap 'rm -rf "$probe"' EXIT
printf 'int main(void) { return 0; }\n' > "$probe/p.c"
if cc -flto="$jobs" -o "$probe/p" "$probe/p.c" > /dev/null 2>&1; then echo "-flto=$jobs"; fi
