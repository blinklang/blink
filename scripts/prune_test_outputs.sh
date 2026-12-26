#!/bin/bash
# Remove the C file and the binary of each test after a run that passed: nothing reads
# them, and they grow to gigabytes. The .units dirs stay: the next build reuses them.
#
#   scripts/prune_test_outputs.sh <dir>
set -u
[ $# -eq 1 ] || { echo "usage: scripts/prune_test_outputs.sh <dir>" >&2; exit 2; }
# find does not enter a start point that is a symlink.
[ -d "$1" ] || exit 0
find "$1" -name '*.units' -prune -o -type f \( -name '*.c' -o -perm -u+x \) -exec rm -f {} +
