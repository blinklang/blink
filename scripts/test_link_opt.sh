#!/bin/bash
# Proves the link lines of build/blink and build/blinkc get the opt level that
# scripts/link_opt.sh names, and stop when it is empty. The Taskfile expands an
# undefined name to nothing, and cc with no -O links a compiler that works but is slow.
set -u
cd "$(dirname "$0")/.."
unset BLINK_LINK_OPT BLINK_GEN1_LINK_OPT
fail=0

# expand SETTING LINE: the words of a link line after link_opt.sh, with nothing run.
expand() {
    env ${1:+"$1"} bash -c '. scripts/link_opt.sh; eval "echo $1"' _ "$2" 2>&1
}

# check WANT NAME LINE
check() {
    local got
    got=$(expand "" "$3")
    case "$got" in
        *" cc $1 "*) echo "ok: $2 links at $1" ;;
        *) echo "FAIL: $2 does not link at $1: $got"; fail=1 ;;
    esac
}

# refuses NAME LINE
refuses() {
    local got
    if got=$(expand BLINK_LINK_OPT= "$2"); then
        echo "FAIL: $1 links with an empty BLINK_LINK_OPT: $got"; fail=1
    else
        echo "ok: $1 stops on an empty BLINK_LINK_OPT"
    fi
}

lines=$(grep -n 'cc_unit\.sh .*-o {{\.BUILD_DIR}}/blink {{\.BUILD_DIR}}/libblink_std\.a' Taskfile.yml)
[ -n "$lines" ] || { echo "FAIL: no link line of build/blink in Taskfile.yml"; fail=1; }
while IFS=: read -r at line; do
    [ -n "$at" ] || continue
    check -O2 "Taskfile.yml:$at" "$line"
    refuses "Taskfile.yml:$at" "$line"
done <<< "$lines"

line=$(grep 'cc_unit\.sh.* cc .*blinkc_gen1\.c' bootstrap/bootstrap.sh | sed 's/ *\\$//; s/"//g')
check -O2 bootstrap/bootstrap.sh "$line"
refuses bootstrap/bootstrap.sh "$line"

# gen1 is linked in every gate run, where the longer -O2 link costs more than it gives.
line=$(grep 'cc_unit\.sh.* cc ' scripts/gen1_whole_unit.sh | sed 's/.*\(scripts\/cc_unit\)/\1/; s/ *\\$//; s/"//g')
check -O1 scripts/gen1_whole_unit.sh "$line"

exit "$fail"
