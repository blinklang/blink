#!/bin/sh
# Golden test: format input, compare against expected output
input="$1"
blinkc="$2"
name=$(basename "$input" .bl | sed 's/^input_//')
expected="tests/fmt/expected_${name}.bl"
[ ! -f "$expected" ] && exit 0
work=$(mktemp -d "${TMPDIR:-/tmp}/fmt-golden-XXXXXX") || exit 2
# A second signal must not end the cleanup: see scripts/run_fmt_semantic.sh.
cleanup() { trap '' HUP INT TERM; rm -rf "$work"; }
stop() { cleanup; trap - EXIT; exit "$1"; }
trap cleanup EXIT
trap 'stop 129' HUP
trap 'stop 130' INT
trap 'stop 143' TERM
actual="$work/actual"
# child <command...>: run the command as a capped child (scripts/capped.sh
# --child). When a cap ends it, $limit_file holds the line that names the cap,
# so a runaway file fails as itself and names the limit.
capped="$(dirname "$0")/capped.sh"
limit_file="$work/limit"
child() { "$capped" --child --report "$limit_file" "$@"; }
if ! child "$blinkc" "$input" "$actual" --emit blink 2>/dev/null; then
  limit=$(cat "$limit_file")
  echo "FAIL (${limit:-format}) golden_${name}"
  exit 1
fi
if diff -u "$expected" "$actual" >/dev/null 2>&1; then
  echo "PASS golden_${name}"
else
  diff -u "$expected" "$actual" | head -20 >&2
  echo "FAIL (golden) ${name}"
  exit 1
fi
