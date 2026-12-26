#!/bin/bash
# Proves scripts/check_spec_examples.sh goes red on each broken promise, accepts
# only what it should, and exits 2 when it cannot judge; and that the list's
# shrink check, which has hash keys and no files, refuses a new key. The row runs
# against a fake blink that reads each block's own `// fake` line for what to do,
# so this takes seconds and never touches build/.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0
script="$(pwd)/scripts/check_spec_examples.sh"

# `// fake rc=<n> err=<Name/CODE,..> ice=<Name> need=<path> hang=1`. A fragment
# runs a second time as the body of a fn: there `infn=<rc>:<Name/CODE,..>` applies.
# A setting that the row must set or clear stops the fake with an ICE, so each row
# below also proves the setup.
cat > "$WORK/blink" <<'FAKE'
#!/bin/bash
bad=""
for v in BLINK_ROOT BLINK_COMPILER_ARCHIVE BLINK_PER_MODULE; do
    [ -n "${!v+x}" ] && bad="$v is set"
done
[ "${BLINK_JOBS:-}" = 1 ] || bad="BLINK_JOBS is ${BLINK_JOBS:-unset}"
[ "$1 $2" = "check --json" ] || bad="args $*"
git rev-parse --show-toplevel > /dev/null 2>&1 && bad="runs in a git tree"
line=$(grep -m 1 '// fake' "$3")
get() { sed -n "s/.* $1=\([^ ]*\).*/\1/p" <<< "$line"; }
rc=$(get rc); err=$(get err); ice=$(get ice); need=$(get need)
if [ "$(head -n 1 "$3")" = 'fn fragment() {' ] && [ -n "$(get infn)" ]; then
    rc=$(get infn); err=${rc#*:}; rc=${rc%%:*}
fi
[ -z "$bad" ] || { rc=101; ice=FakeSetup; echo "$bad" >&2; }
[ -z "$need" ] || [ -e "$need" ] || { rc=1; err=NoModule/E0500; }
if [ "$(get hang)" = 1 ]; then
    [ -z "${FAKE_PIDS:-}" ] || echo "$$" >> "$FAKE_PIDS"
    exec sleep 30
fi
for e in ${err//,/ }; do
    printf '{"severity":"error","name":"%s","code":"%s","message":"m"}\n' "${e%/*}" "${e#*/}" >&2
done
[ "$(get warn)" != 1 ] || echo '{"severity":"warning","name":"Unused","code":"W0001","message":"m"}' >&2
[ -z "$ice" ] || printf '{"severity":"ice","name":"%s","code":"I0001","message":"m"}\n' "$ice" >&2
echo '{"status":"x"}'
exit "${rc:-0}"
FAKE
chmod +x "$WORK/blink"

T="$WORK/tree"
LIST="$T/scripts/spec_examples_known_failures.txt"
reset() {
    rm -rf "$T"
    mkdir -p "$T/sections" "$T/scripts" "$T/tests/spec_examples"
    : > "$LIST"
    printf '%s\n' '| UnexpectedToken | E1100 | x | Parser | §2 |' '| BadChar | E1000 | x | Lexer | §2 |' \
        '| TypeError | E0300 | x | Type checking | §3 |' > "$T/ERROR_CATALOG.md"
    printf '# T\n' > "$T/sections/a.md"
    block '' '// fake rc=0'
}
# block <info string> <line>...
block() {
    info=$1; shift
    { echo; echo "\`\`\`blink${info:+ $info}"; printf '%s\n' "$@"; echo '```'; } >> "$T/sections/a.md"
}
key() { printf '%s\n' "$@" | sha256sum | cut -c1-16; }
list() { printf '%s\n' "$1" >> "$LIST"; }
E='// intentional-error example'

expect() {
    want=$1; label=$2; shift 2
    out=$(SPEC_EXAMPLES_ROOT="$T" SPEC_EXAMPLES_BLINK="$WORK/blink" "$script" 2>&1)
    rc=$?
    ok=1
    [ "$rc" = "$want" ] || ok=0
    for pat in "$@"; do grep -qF -- "$pat" <<< "$out" || ok=0; done
    if [ "$ok" = 1 ]; then
        echo "PASS: $label"
    else
        echo "FAIL: $label (want exit $want, got $rc)"
        sed 's/^/    /' <<< "$out"
        fail=1
    fi
}

# --- plain blocks
reset
expect 0 "a block that check accepts is green" "ok (1 blocks: 1 pass, 0 listed, 0 pending"

reset; block '' '// fake rc=0 warn=1'
expect 0 "a warning is not an error" "2 pass"

reset; block '' '// fake rc=1 err=TypeError/E0300'
expect 1 "a plain block with an error goes red at its fence" "RED sections/a.md:7 $(key '// fake rc=1 err=TypeError/E0300'): rejected: exit 1: TypeError"

reset; printf '\n```rust\n// fake rc=1 err=TypeError/E0300\n```\n\n```blinkx\n// fake rc=1\n```\n\n````md\n```blink\n// fake rc=1\n```\n````\n' >> "$T/sections/a.md"
expect 0 "another tag, and a fence shown inside a longer fence, are not blocks" "1 blocks: 1 pass"

reset; printf '\n1. item\n\n   ```blink\n   // fake rc=1 err=TypeError/E0300\n   ```\n' >> "$T/sections/a.md"
list "$(key '// fake rc=1 err=TypeError/E0300') rejected"
expect 0 "a block in a list item loses the fence's indent" "1 pass, 1 listed"

reset; printf '\n```blink\n// fake rc=0\n' >> "$T/sections/a.md"
expect 2 "a fence with no end stops the row" "cannot read the blocks"

reset; block '' '// fake rc=0' '// blink build: error[LinkFailed]' '// blink build on glibc: error[LinkFailed]'
expect 0 "an error that only a build reports is not one for check" "2 pass"

reset; block '' '// fake rc=1 err=TypeError/E0300' '// blink build: error[TypeError]'
expect 1 "an error named for a build does not accept it from check" "rejected: exit 1: TypeError"

# --- error examples
reset; block '' "$E" '// fake rc=1 err=TypeError/E0300' 'f()  // error[TypeError]'
expect 0 "an error example that gives its named error is green" "2 pass"

reset; block '' '// fake rc=1 err=TypeError/E0300' 'f()  // error[TypeError]'
expect 0 "a block that names an error needs no marker" "2 pass"

reset; block '' '// fake rc=0' 'f()  // error[TypeError]'
expect 1 "a block that names an error and passes goes red" "accepted: check passes, not reported: TypeError"

reset; block '' "$E" '// fake rc=1 err=TypeError/E0300' 'f()  // error[E0300]'
expect 0 "an error example can name the code" "2 pass"

reset; block '' "$E" '// fake rc=1 err=TypeError/E0300,UnexpectedToken/E1100,TypeError/E0300' '// error[E0300] error[UnexpectedToken]'
expect 0 "an error example can name two errors on one line, and report one twice" "2 pass"

reset; block '' "$E" '// fake rc=0' 'f()  // error[TypeError]'
expect 1 "an error example that passes goes red" "accepted: check passes, not reported: TypeError"

reset; block '' "$E" '// fake rc=1 err=TypeError/E0300,UndefinedVariable/E0506' 'f()  // error[TypeError]'
expect 1 "an error example with a second error goes red" "wrong-errors: not reported: none; not named: UndefinedVariable"

reset; block '' "$E" '// fake rc=1 err=UnexpectedToken/E1100' 'f()  // error[TypeError]'
expect 1 "a parse error does not stand for the named error" "not reported: TypeError; not named: UnexpectedToken"

reset; block '' "$E" '// fake rc=1 err=TypeError/E0300'
expect 1 "an error example that names no error goes red" "the marker is there, but no error[X]"

reset; block '' '// fake rc=0' 'let a = "intentional-error example"' 'let b = "error[TypeError]"'
expect 0 "only a comment can mark or name" "2 pass"

# --- a check that does not run clean
reset; block '' '// fake rc=101 ice=NoTypeForNode'
expect 1 "an ICE goes red" "ICE NoTypeForNode"

reset; block '' "$E" '// fake rc=101 ice=NoTypeForNode err=TypeError/E0300' '// error[TypeError]'
expect 1 "an ICE in an error example goes red" "ICE NoTypeForNode"

reset; block '' '// fake rc=139'
expect 1 "a signal goes red" "the check did not run clean" "exit 139"

reset; block '' '// fake rc=1'
expect 1 "exit 1 with no error goes red" "the check did not run clean"

reset; block '' '// fake rc=0 err=TypeError/E0300'
expect 1 "exit 0 with an error goes red" "the check did not run clean"

reset; block '' '// fake hang=1'; list "$(key '// fake hang=1') rejected"
SPEC_EXAMPLES_LIMIT=1 expect 1 "a block that hangs goes red, and the list cannot hide it" "now abnormal: exit 124"

reset; block '' '// fake hang=1'
SPEC_EXAMPLES_LIMIT=1 expect 1 "a new block that hangs goes red" "the check did not run clean (limit 1s)"

# --- the words after the tag
reset; block fragment '// fake rc=1 err=UnexpectedToken/E1100 infn=1:UndefinedVariable/E0506'
expect 0 "a fragment that parses as the body of a fn is green" "2 pass"

reset; block fragment '// fake rc=1 err=TypeError/E0300 infn=1:UnexpectedToken/E1100'
expect 0 "a fragment that parses as it is is green" "2 pass"

reset; block fragment '// fake rc=1 err=UnexpectedToken/E1100 infn=1:BadChar/E1000'
expect 1 "a fragment that parses in neither form goes red" "rejected: in a fn: BadChar"

reset; block fragment '// fake rc=1 err=TypeError/E0300 infn=139:'
expect 1 "a fragment that crashes as the body of a fn goes red" "the check did not run clean"

mkpkg() { mkdir -p "$T/tests/spec_examples/two/src"; echo 'pub fn f() { }' > "$T/tests/spec_examples/two/src/other.bl"; }
reset; mkpkg; block package=two '// fake rc=0 need=src/other.bl'
expect 0 "a package block finds the other files" "2 pass"

reset; mkpkg; block package=two "$E" '// fake rc=1 err=TypeError/E0300 need=src/other.bl' '// error[TypeError]'
expect 0 "a package block can be an error example" "2 pass"

reset; block package=none '// fake rc=0'
expect 1 "a package that does not exist goes red" "no tests/spec_examples/none/"

reset; block fragmnet '// fake rc=0'
expect 1 "an unknown word goes red" 'unknown word `fragmnet`'

reset; mkpkg; block 'fragment package=two' '// fake rc=0'
expect 1 "fragment and package= together go red" "one of fragment and package="

reset; block pending '// fake rc=1 err=TypeError/E0300'
expect 0 "a pending block that fails is green and counted" "1 pass, 0 listed, 1 pending"

reset; block pending "$E" '// fake rc=0' '// error[TypeError]'
expect 0 "a pending error example that check accepts is green" "1 pending"

reset; block pending "$E" '// fake rc=1 err=TypeError/E0300' '// error[TypeError]'
expect 1 "a pending block that passes goes red" "pending, but it passes now"

reset; block pending '// fake rc=101 ice=NoTypeForNode'
expect 1 "pending does not accept an ICE" "ICE NoTypeForNode"

reset; block pending '// fake rc=139'
expect 1 "pending does not accept a signal" "abnormal: exit 139"

reset; block pending '// fake rc=1 err=TypeError/E0300'; list "$(key '// fake rc=1 err=TypeError/E0300') rejected"
expect 1 "a pending block on the list goes red" "take its line off"

# --- the list
B='// fake rc=1 err=TypeError/E0300'
reset; block '' "$B"; list "$(key "$B") rejected"
expect 0 "a listed block stays green" "1 pass, 1 listed"

reset; block '' "$B" '// edited'; list "$(key "$B") rejected"
expect 1 "an edit to a listed block goes red twice: a new block, and a key with no block" \
    "$(key "$B" '// edited'): rejected" "$(key "$B"): on the list, but no block has this text"

reset; block '' '// fake rc=0' '// was bad'; list "$(key '// fake rc=0' '// was bad') rejected"
expect 1 "a listed block that passes goes red until its line leaves" "on the list, but it passes now"

reset; block '' "$B"; list "$(key "$B") accepted"
expect 1 "a listed block with another stop goes red" "on the list as accepted, but now rejected"

I='// fake rc=101 ice=NoTypeForNode'
reset; block '' "$I"; list "$(key "$I") ICE NoTypeForNode: the reason"
expect 0 "an ICE with its own name and reason can be listed" "1 listed"

reset; block '' "$I"; list "$(key "$I") ICE LayoutDeclined: the reason"
expect 1 "a listed ICE with another name goes red" "on the list as ICE LayoutDeclined, but now ICE NoTypeForNode"

reset; block '' "$I"; list "$(key "$I") rejected"
expect 1 "a block listed as rejected that ICEs goes red" "on the list as rejected, but now ICE NoTypeForNode"

reset; block '' "$I"; list "$(key "$I") ICE NoTypeForNode"
expect 2 "a listed ICE with no reason is malformed" "an ICE needs a name and a reason"

reset; list "$(key x) abnormal"
expect 2 "a hang or a signal cannot be listed" "no stop"

reset; list "sections/a.md:3 rejected"
expect 2 "a line number is not a key" "no key"

reset; block '' "$B"; list "$(key "$B") rejected"; list "$(key "$B") rejected"
expect 2 "a key listed twice is malformed" "listed twice"

# --- cannot judge
reset; rm "$LIST"
expect 2 "a missing list stops the row" "no known-failure list"

reset; printf '# T\n' > "$T/sections/a.md"
expect 2 "a tree with no block does not pass" "judged nothing"

reset; : > "$T/ERROR_CATALOG.md"
expect 2 "a catalog with no parser error stops the row" "no lexer or parser error"

reset
BLINK_ROOT=x BLINK_COMPILER_ARCHIVE=x BLINK_PER_MODULE=1 BLINK_JOBS=64 \
    expect 0 "a caller's compiler settings do not reach the row" "1 pass"

out=$(SPEC_EXAMPLES_ROOT="$T" SPEC_EXAMPLES_BLINK="$WORK/none" "$script" 2>&1); rc=$?
if [ "$rc" = 2 ]; then echo "PASS: no compiler stops the row"; else echo "FAIL: no compiler: exit $rc"; echo "$out"; fail=1; fi

# TERM, as a shell's background job ignores INT and cannot trap it.
reset; block '' '// fake hang=1'
# The find on this PATH sends the row a second TERM, once, after the first one.
mkdir "$WORK/again"
cat > "$WORK/again/find" <<EOF
#!/bin/bash
mv "$WORK/again_to" "$WORK/again_sent" 2>/dev/null && kill -TERM "\$(cat "$WORK/again_sent")"
exec $(type -P find) "\$@"
EOF
chmod +x "$WORK/again/find"
for times in one "a second"; do
    path=$PATH
    [ "$times" = one ] || path="$WORK/again:$PATH"
    rm -rf "$WORK/tmp" "$WORK/again_to" "$WORK/again_sent"
    mkdir "$WORK/tmp"; : > "$WORK/pids"
    PATH="$path" TMPDIR="$WORK/tmp" FAKE_PIDS="$WORK/pids" SPEC_EXAMPLES_ROOT="$T" SPEC_EXAMPLES_BLINK="$WORK/blink" "$script" > /dev/null 2>&1 &
    row=$!
    for _ in $(seq 1 100); do [ -s "$WORK/pids" ] && break; sleep 0.1; done
    echo "$row" > "$WORK/again_to"
    kill -TERM "$row"
    wait "$row"; rc=$?
    # A zombie that systemd has yet to reap does not run.
    alive() {
        local st
        st=$(ps -o stat= -p "$1" 2> /dev/null) && [ "${st#Z}" = "$st" ]
    }
    worker=$(cat "$WORK/pids")
    for _ in $(seq 1 20); do alive "$worker" || break; sleep 0.1; done
    if [ "$rc" = 143 ] && { [ "$times" = one ] || [ -e "$WORK/again_sent" ]; } && [ -n "$worker" ] && ! alive "$worker" && [ -z "$(ls -A "$WORK/tmp")" ]; then
        echo "PASS: $times TERM stops the sweep's workers and removes its temp dir"
    else
        echo "FAIL: $times TERM stops the sweep (exit $rc, pids $worker, temp: $(ls -A "$WORK/tmp"))"
        fail=1
    fi
done

reset
# A HUP to the whole group while the row removes its temp dir at a normal end. The rm on
# this PATH sends it, once, when the row's own temp dir is what it must remove.
mkdir "$WORK/hup"
cat > "$WORK/hup/rm" <<EOF
#!/bin/bash
case "\$*" in
    "-rf $WORK/tmp/"*/*) ;;
    "-rf $WORK/tmp/"*) [ -e "$WORK/hup_sent" ] || { : > "$WORK/hup_sent"; kill -HUP 0; } ;;
esac
exec $(type -P rm) "\$@"
EOF
chmod +x "$WORK/hup/rm"
rm -rf "$WORK/tmp"; mkdir "$WORK/tmp"
# A test that starts with HUP ignored hands that on to the row, and then the HUP does nothing.
if env --default-signal=HUP true 2> /dev/null; then
    # Job control gives the job a process group of its own.
    set -m
    PATH="$WORK/hup:$PATH" TMPDIR="$WORK/tmp" SPEC_EXAMPLES_ROOT="$T" SPEC_EXAMPLES_BLINK="$WORK/blink" env --default-signal=HUP "$script" > /dev/null 2>&1 &
    row=$!
    set +m
    wait "$row" 2> /dev/null; rc=$?
    if [ "$rc" = 0 ] && [ -e "$WORK/hup_sent" ] && [ -z "$(ls -A "$WORK/tmp")" ]; then
        echo "PASS: a HUP in the cleanup of a green row keeps exit 0 and removes its temp dir"
    else
        echo "FAIL: a HUP in the cleanup of a green row (exit $rc, temp: $(ls -A "$WORK/tmp"))"
        fail=1
    fi
else
    echo "SKIP: env has no --default-signal; the HUP case did not run"
fi

# --- the shrink check, with keys that are no files. test_check_clean.sh proves the rest.
R="$WORK/repo"
L=scripts/spec_examples_known_failures.txt
shrink_expect() {
    want=$1; label=$2; pat=$3; now=$4
    rm -rf "$R"; mkdir -p "$R/scripts"
    cp scripts/check_list_shrink.sh "$R/scripts/"
    out=$(
        cd "$R" && git init -q -b main . && git config user.email t@t && git config user.name t
        git commit -q --allow-empty -m root
        printf 'aa rejected\nbb rejected\n' > "$L" && git add -A && git commit -qm base && git checkout -qb work
        printf "$now" > "$L" && git commit -qam change
        env -u LIST_SHRINK_BASE_REF ./scripts/check_list_shrink.sh spec-examples "$L" 2>&1
    )
    rc=$?
    if [ "$rc" = "$want" ] && grep -qF -- "$pat" <<< "$out"; then
        echo "PASS: $label"
    else
        echo "FAIL: $label (want exit $want, got $rc)"; sed 's/^/    /' <<< "$out"; fail=1
    fi
}
shrink_expect 1 "a longer list goes red" "adds cc" 'aa rejected\nbb rejected\ncc rejected\n'
shrink_expect 1 "a swap of one key for another goes red" "adds cc" 'aa rejected\ncc rejected\n'
shrink_expect 0 "a key whose block is gone can leave" "spec-examples-shrink: ok" 'aa rejected\n'

if [ "$fail" -ne 0 ]; then
    echo "test_check_spec_examples: FAIL"
    exit 1
fi
echo "test_check_spec_examples: ok"
