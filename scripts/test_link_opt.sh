#!/bin/bash
# Proves the link lines of build/blink and build/blinkc get the opt level that
# scripts/link_opt.sh names, and stop when it is empty. The Taskfile expands an
# undefined name to nothing, and cc with no -O links a compiler that works but is slow.
# A Linux release link must also ask for a build-id: with none, blink works but hashes its
# whole binary in each process. The links of build/blink, build/blinkc and gen1 take -flto
# from scripts/lto_opt.sh where cc has it, and run without it where cc does not.
set -u
cd "$(dirname "$0")/.."
unset BLINK_LINK_OPT BLINK_GEN1_LINK_OPT
fail=0

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
mkdir "$WORK/takes" "$WORK/refuses"
printf '#!/bin/bash\nexit 0\n' > "$WORK/takes/cc"
printf '#!/bin/bash\ncase "$*" in *-flto*) exit 1 ;; esac\n' > "$WORK/refuses/cc"
chmod +x "$WORK"/*/cc

# expand SETTING LINE: the words of a link line after link_opt.sh, with nothing run.
expand() {
    env ROOT_DIR="$PWD" ${1:+"$1"} bash -c '. scripts/link_opt.sh; eval "echo $1"' _ "$2" 2>&1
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

# lto NAME LINE
lto() {
    local want got
    want="-flto=$(scripts/default_jobs.sh)"
    got=$(expand "PATH=$WORK/takes:$PATH" "$2")
    case "$got" in
        *" cc -O"[0-9]" $want "*) echo "ok: $1 links with $want" ;;
        *) echo "FAIL: $1 does not link with $want: $got"; fail=1 ;;
    esac
    got=$(expand "PATH=$WORK/refuses:$PATH" "$2")
    case "$got" in
        *-flto*) echo "FAIL: $1 passes -flto to a cc that refuses it: $got"; fail=1 ;;
        *" cc -O"[0-9]" "*) echo "ok: $1 links without -flto where cc refuses it" ;;
        *) echo "FAIL: $1 has no link where cc refuses -flto: $got"; fail=1 ;;
    esac
}

lines=$(grep -n 'cc_unit\.sh .*-o {{\.BUILD_DIR}}/blink {{\.BUILD_DIR}}/libblink_std\.a' Taskfile.yml)
[ -n "$lines" ] || { echo "FAIL: no link line of build/blink in Taskfile.yml"; fail=1; }
while IFS=: read -r at line; do
    [ -n "$at" ] || continue
    check -O2 "Taskfile.yml:$at" "$line"
    refuses "Taskfile.yml:$at" "$line"
    lto "Taskfile.yml:$at" "$line"
done <<< "$lines"

line=$(grep 'cc_unit\.sh.* cc .*blinkc_gen1\.c' bootstrap/bootstrap.sh | sed 's/ *\\$//; s/"//g')
check -O2 bootstrap/bootstrap.sh "$line"
refuses bootstrap/bootstrap.sh "$line"
lto bootstrap/bootstrap.sh "$line"

# Each of these lines runs in a shell of its own, so it must source link_opt.sh itself: the
# line runs as it stands here, with an echo of the link in place of the link.
cross=$(grep -n 'cc_unit\.sh .*zig cc .*-target [a-z0-9_]*-\(linux-gnu\|macos\) -- [^ ]*/cli\.c' Taskfile.yml | tr -d '"' | sed 's/: *- */:/; s/: */:/; s/scripts\/cc_unit\.sh/echo &/')
linux=0
while IFS=: read -r at line; do
    [ -n "$at" ] || continue
    target="${line#*-target }"; target="${target%% *}"
    got=$(bash -c "$line" 2>&1)
    case "$target" in
        *-linux-gnu)
            linux=$((linux + 1))
            case "$got " in
                *" -Wl,--build-id=sha1 "*) echo "ok: Taskfile.yml:$at gives $target a sha1 build-id" ;;
                *) echo "FAIL: Taskfile.yml:$at gives $target no sha1 build-id: $got"; fail=1 ;;
            esac ;;
        *)
            case "$got" in
                *--build-id*) echo "FAIL: Taskfile.yml:$at passes --build-id, which the $target linker does not take: $got"; fail=1 ;;
                *) echo "ok: Taskfile.yml:$at passes no --build-id for $target" ;;
            esac ;;
    esac
done <<< "$cross"
[ "$linux" -ge 3 ] || { echo "FAIL: found $linux zig link(s) of a Linux blink in Taskfile.yml, not 3 or more"; fail=1; }

# gen1 is linked in every gate run, where the longer -O2 link costs more than it gives.
line=$(grep 'cc_unit\.sh.* cc ' scripts/gen1_whole_unit.sh | sed 's/.*\(scripts\/cc_unit\)/\1/; s/ *\\$//; s/"//g')
check -O1 scripts/gen1_whole_unit.sh "$line"
lto scripts/gen1_whole_unit.sh "$line"

exit "$fail"
