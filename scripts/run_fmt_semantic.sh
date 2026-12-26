#!/bin/sh
# Semantic test: the formatted program behaves like the original. Both are
# compiled and run the same way, and only a difference counts as a failure,
# so a test that fails on its own does not read as a formatter bug.
f="$1"
blinkc="$2"
skip_file="$3"
name=$(basename "$f" .bl)
[ -f "$skip_file" ] && grep -qw "$name" "$skip_file" && { echo "SKIP sem_${name}"; exit 0; }
src_dir=$(dirname "$f")
# A build leaves a C file and a units dir beside its -o path, so every path the
# run writes outside tests/ lies in one dir, which goes on each way out.
work=$(mktemp -d "${TMPDIR:-/tmp}/fmt-sem-XXXXXX") || exit 2
# The formatted copy ends in the original file name, so a test that matches its
# own file name in a panic location or diagnostic still matches. The name is known
# before the file exists: a signal that ends a mktemp leaves a file with no known name.
fmt_src="$src_dir/fmt-sem-$$_$name.bl"
# A second signal in the middle of the cleanup would run its trap and end the script
# there, so the cleanup ignores signals from its start, and so do the rm it runs. The
# second one needs no second sender: a bash that SIGHUP ends in a command substitution
# sends SIGHUP to the whole process group.
cleanup() { trap '' HUP INT TERM; rm -rf "$work"; rm -f "$fmt_src"; }
stop() { cleanup; trap - EXIT; exit "$1"; }
trap cleanup EXIT
trap 'stop 129' HUP
trap 'stop 130' INT
trap 'stop 143' TERM
fmt_bin="$work/fmt"
orig_bin="$work/orig"
# child <command...>: run the command as a capped child (scripts/capped.sh
# --child). When a cap ends it, $limit_file holds the line that names the cap,
# so a runaway file fails as itself and names the limit.
capped="$(dirname "$0")/capped.sh"
limit_file="$work/limit"
child() { "$capped" --child --report "$limit_file" "$@"; }
# check_limit: fail the file when a cap ended the last child. A step that a
# cap killed says nothing about the formatter, so no later verdict may stand
# in for it.
check_limit() {
  limit=$(cat "$limit_file")
  [ -z "$limit" ] && return
  echo "FAIL ($limit) ${name}"
  exit 1
}
# A file the formatter cannot format is a formatter bug; only the skip list
# may excuse it.
if ! child "$blinkc" "$f" "$fmt_src" --emit blink 2>/dev/null; then
  check_limit
  echo "FAIL (format) ${name}"
  exit 1
fi

# Both copies build through the blink CLI beside blinkc, as `blink test` and the
# corpus do. Only that path compiles and links the native C a program needs
# (vendored argon2, TLS flags, ...); a bare cc link of blinkc's C cannot.
blink="$(dirname "$blinkc")/blink"
if [ ! -x "$blink" ]; then
  echo "run_fmt_semantic: no blink beside $blinkc (want $blink)" >&2
  exit 2
fi

# Only a test build keeps test blocks, and it runs them, never main. A file with a main and
# no test block gets a plain build, as in the corpus.
build_mode=__test-build
if grep -q 'fn main(' "$f" && ! grep -qE '^test "|^test\.failing\(' "$f"; then
  build_mode=build
fi

# build_ok <source> <binary> <log>: compile and link in one step. The log keeps
# what the build printed, so a failure can be told apart by its kind.
build_ok() { child "$blink" "$build_mode" "$1" -o "$2" >"$3" 2>&1; }
# backend_failed <log>: the build got past the compiler front end and then failed
# in C compile, link or native dependency steps. A program that fails there is a
# problem with the build setup, not one that the compiler rejects, so it must
# fail the file and never read as a skip.
backend_failed() {
  grep -qE 'error\[(LinkFailed|NativeDependencyBuildFailed|ForeignHeaderNotFound|ForeignHeaderDidNotCompile)\]|GeneratedCDidNotCompile|I0017' "$1"
}
fmt_log="$work/fmt.log"
orig_log="$work/orig.log"

# A formatted file that no longer builds is a formatter bug only when the
# original builds; when neither builds, the compiler cannot build this program
# yet, unless the failure is a backend one (see backend_failed).
build_ok "$fmt_src" "$fmt_bin" "$fmt_log"; fmt_rc=$?
check_limit
build_ok "$f" "$orig_bin" "$orig_log"; orig_rc=$?
check_limit
if [ "$fmt_rc" != 0 ] || [ "$orig_rc" != 0 ]; then
  if [ "$fmt_rc" != 0 ] && [ "$orig_rc" = 0 ]; then
    verdict="FAIL (fmt breaks compile) ${name}"
  elif [ "$fmt_rc" = 0 ]; then
    verdict="FAIL (fmt makes a failing compile pass) ${name}"
  elif backend_failed "$fmt_log" || backend_failed "$orig_log"; then
    verdict="FAIL (cc) ${name}"
  else
    echo "SKIP sem_${name}"
    exit 0
  fi
  echo "$verdict"
  exit 1
fi

# outcome <binary>: the exit status plus each test's verdict and the summary
# line, colour stripped. Other output names the source file and its line
# numbers, which formatting changes by design. A file with no test blocks
# keeps its whole stdout.
#
# The binary sits in the scratch dir, which has no lib/ beside it, so a test that
# compiles a program in process finds the prelude through BLINK_ROOT.
# Both runs share one scratch path, emptied between them: a test that prints a
# path under it must print the same text from the original and the formatted copy.
# Each run's whole stdout and stderr are kept in raw_dir, so a difference can be
# shown with the test's own messages, which the outcome leaves out.
scratch="$work/blink-test"
raw_dir="$work/raw"
mkdir "$raw_dir"
# outcome <binary> <tag>
outcome() {
  rm -rf "$scratch" && mkdir -m 700 "$scratch"
  out=$(child env BLINK_TEST_SCRATCH_DIR="$scratch" BLINK_ROOT="$(pwd)" "$1" 2>"$raw_dir/$2.err")
  rc=$?
  printf '%s\n' "$out" > "$raw_dir/$2.out"
  out=$(printf '%s\n' "$out" | sed 's/\x1b\[[0-9;]*m//g')
  if printf '%s\n' "$out" | grep -qE '^test .* \.\.\. '; then
    out=$(printf '%s\n' "$out" | grep -E '^test .* \.\.\. (ok|FAIL|PANIC|SKIP|skipped|xfail|XPASS)|^[0-9]+ passed, ')
  fi
  printf 'exit %s\n%s\n' "$rc" "$out"
}
orig_outcome=$(outcome "$orig_bin" orig)
check_limit
fmt_outcome=$(outcome "$fmt_bin" fmt)
check_limit
if [ "$orig_outcome" = "$fmt_outcome" ]; then
  echo "PASS sem_${name}"
else
  # A runner keeps no file after the job, so the fmt stage prints this log when
  # it fails: the two outcomes, then the end of each run's own output.
  log_dir="${FMT_SEM_LOG_DIR:-build/logs/fmt-semantic}"
  mkdir -p "$log_dir"
  {
    printf '== outcome of the original\n%s\n== outcome of the formatted copy\n%s\n' "$orig_outcome" "$fmt_outcome"
    for tag in orig fmt; do
      for s in out err; do
        printf '== %s std%s (last 60 lines)\n' "$tag" "$s"
        tail -n 60 "$raw_dir/$tag.$s" | sed 's/\x1b\[[0-9;]*m//g'
      done
    done
  } > "$log_dir/$name.log"
  echo "FAIL (outcome differs) fmt_${name}"
  exit 1
fi
