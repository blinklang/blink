#!/bin/sh
# Idempotency test: format(format(x)) == format(x)
f="$1"
blinkc="$2"
skip_file="$3"
name=$(basename "$f" .bl)
[ -f "$skip_file" ] && grep -qw "$name" "$skip_file" && { echo "SKIP idem_${name}"; exit 0; }
work=$(mktemp -d "${TMPDIR:-/tmp}/fmt-idem-XXXXXX") || exit 2
# A second signal must not end the cleanup: see scripts/run_fmt_semantic.sh.
cleanup() { trap '' HUP INT TERM; rm -rf "$work"; }
stop() { cleanup; trap - EXIT; exit "$1"; }
trap cleanup EXIT
trap 'stop 129' HUP
trap 'stop 130' INT
trap 'stop 143' TERM
fmt1="$work/first"
fmt2="$work/second"
# child <command...>: run the command as a capped child (scripts/capped.sh
# --child). When a cap ends it, $limit_file holds the line that names the cap,
# so a runaway file fails as itself and names the limit.
capped="$(dirname "$0")/capped.sh"
limit_file="$work/limit"
child() { "$capped" --child --report "$limit_file" "$@"; }
# fail_with <reason>: fail the file, naming the cap a child hit over the reason.
fail_with() {
  limit=$(cat "$limit_file")
  echo "FAIL (${limit:-$1}) ${name}"
  exit 1
}
# A formatter abort on either pass is a formatter bug; only the skip list may
# excuse it.
child "$blinkc" "$f" "$fmt1" --emit blink 2>/dev/null || fail_with "format"
child "$blinkc" "$fmt1" "$fmt2" --emit blink 2>/dev/null || fail_with "formatted output does not re-format"
if diff -q "$fmt1" "$fmt2" >/dev/null 2>&1; then
  echo "PASS idem_${name}"
else
  echo "FAIL (idempotent) ${name}"
  exit 1
fi
