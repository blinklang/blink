#!/bin/bash
# Proves scripts/prune_test_outputs.sh removes the C files and binaries of a test run and
# nothing else, and that `task test` calls it after blink test, so only after a pass.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0
flunk() { echo "test_prune_test_outputs: $1"; fail=1; }

T=$WORK/tests
mkdir -p "$T/sub" "$T/test_a.units" "$WORK/elsewhere"
for f in test_a.c sub/test_b.c test_a.units/u.c test_a.units/bin notes.log; do echo x > "$T/$f"; done
echo x > "$WORK/elsewhere/keep.c"
for f in test_a sub/test_b test_a.units/bin; do echo x > "$T/$f"; chmod +x "$T/$f"; done
ln -s "$WORK/elsewhere" "$T/link"

scripts/prune_test_outputs.sh "$T" || flunk "exit $?"
left=$(cd "$T" && find . ! -type d | sort | tr '\n' ' ')
[ "$left" = "./link ./notes.log ./test_a.units/bin ./test_a.units/u.c " ] || flunk "left: $left"
[ -f "$WORK/elsewhere/keep.c" ] || flunk "removed a file through a symlink"

# A dir that is itself a symlink, or that is not there, is left alone.
echo x > "$WORK/elsewhere/bin" && chmod +x "$WORK/elsewhere/bin"
ln -s "$WORK/elsewhere" "$WORK/linked"
scripts/prune_test_outputs.sh "$WORK/linked" || flunk "linked dir: exit $?"
[ -f "$WORK/elsewhere/bin" ] || flunk "removed through a linked dir"
scripts/prune_test_outputs.sh "$WORK/none" || flunk "no dir: exit $?"

# Task runs a cmd with errexit, so a line after blink test runs only when it passed.
sed -n '/^  __test:$/,/^  build-cli:$/p' Taskfile.yml |
    awk '/blink_test_capped\.sh .* test tests\//{seen=1} seen && /scripts\/prune_test_outputs\.sh build\/tests/{ok=1} END{exit !ok}' ||
    flunk "task test does not prune build/tests after blink test"

[ "$fail" -eq 0 ] && echo "test-prune-test-outputs: ok"
exit "$fail"
