#!/bin/bash
# Input stamp for the per-unit gen1: `check` lets scripts/gen1.sh keep build/gen1 when no input
# and no output changed since the build that made it. Only the per-unit form of the edit loop
# reads or writes a stamp; a whole-unit build, which the land and release gates take, always
# builds and drops it.
#
#   inputs  print each input: a hash and a path per file, then the tools and the variables
#   drop    remove the stamp
#   begin   drop the stamp and record the inputs before the build
#   commit  write the stamp, unless an input changed since begin
#   check   exit 0 only if the inputs and the outputs are those of the stamp
#
# Every doubt means a build: an input that cannot be read, or a tool that is not there, gives
# no key and so no stamp. The file list leaves out only what no build reads, so an input of a
# new kind counts before anyone lists it.
set -u -o pipefail
cd "$(dirname "$0")/.." || exit 2

out=build/gen1
STAMP=$out/.stamp
PENDING=build/gen1.pending
gen0="${GEN0_DIR:-build/gen0}"
if command -v sha256sum > /dev/null 2>&1; then SHA=(sha256sum); else SHA=(shasum -a 256); fi

# NUL-separated, each path that git tracks and is there, each untracked one, and gen0's files.
input_files() {
    {
        git ls-files -z -c -o --exclude-standard &&
            # An ignored file in these dirs can still be read by the build.
            git ls-files -z -o -- src lib bootstrap blink.lock
    } | sort -zu | while IFS= read -r -d '' f; do
        case "$f" in
            tests/*|sections/*|decisions/*|docs/*|panel_proposals/*|DECISIONS.md|OPEN_QUESTIONS.md) continue ;;
            bench/*|benchmarks/*|examples/*|samples/*|assets/*|.github/*) continue ;;
        esac
        # A tracked file that is deleted leaves the list, which changes the key.
        [ -e "$f" ] || [ -L "$f" ] || continue
        printf '%s\0' "$f"
    done && find -L "$gen0" -type f -print0 | sort -z
}

# The compiler, the programs, libraries and system headers that it uses, by content.
tools() {
    local t p
    cc --version || return 1
    for t in cc ar as ld; do
        p=$(command -v "$t") || return 1
        "${SHA[@]}" -- "$p" || return 1
    done
    for t in cc1 collect2 lto1 lto-wrapper as ld; do
        p=$(cc -print-prog-name="$t" 2> /dev/null)
        [ ! -f "$p" ] || "${SHA[@]}" -- "$p" || return 1
    done
    # The linker names each file that it reads; a member of an archive is `(<archive>)<member>`.
    # The object that cc makes for this program is gone by now, and is no input.
    p=$(cc -x c - -o /dev/null -Wl,-t -lm -lgc -pthread <<< 'int main(void) { return 0; }') || return 1
    p=$(printf '%s\n' "$p" | sed -n 's/^(\(.*\)).*/\1/; /^\//p' | sort -u | while IFS= read -r t; do
        [ ! -e "$t" ] || "${SHA[@]}" -- "$t" || exit 1
    done) || return 1
    [ -n "$p" ] || { echo "gen1_stamp: the linker names no file that it reads" >&2; return 1; }
    printf '%s\n' "$p"
    p=$(./scripts/flatten_runtime.sh /dev/stdout | cc -M -x c -) || return 1
    printf '%s\n' "$p" | tr -s ' \\' '\n' | sed -n '/^\//p' | sort -u | tr '\n' '\0' | xargs -0 -r "${SHA[@]}" --
}

# Every BLINK_ variable counts, less those that only set how many processes run, under
# which caps, or how a gate prints.
variables() {
    env -0 | LC_ALL=C sort -z | while IFS= read -r -d '' v; do
        case "$v" in
            BLINK_JOBS=*|BLINK_GATE_*|BLINK_CHILD_*|BLINK_CACHE_SIZE_MB=*) ;;
            BLINK_GEN1_STAMP=*|BLINK_QUIET_ACTIVE=*|BLINK_OWN_CGROUP=*) ;;
            BLINK_*|GC_*|LD_*|LC_*|LANG=*|HOME=*|SOURCE_DATE_EPOCH=*) printf '%s\n' "$v" ;;
            CC=*|AR=*|CFLAGS=*|CPPFLAGS=*|LDFLAGS=*|CPATH=*|C_INCLUDE_PATH=*) printf '%s\n' "$v" ;;
            LIBRARY_PATH=*|COMPILER_PATH=*|GCC_EXEC_PREFIX=*) printf '%s\n' "$v" ;;
        esac
    done
}

inputs() {
    # The binaries and links hold the root's path.
    pwd && echo "gen0: $gen0" && input_files | xargs -0 "${SHA[@]}" -- && tools && variables
}

# Each file and link of build/gen1, and what gen1.sh puts beside it in build/. A link counts
# with its target and the bytes behind it.
outputs() {
    [ -x "$out/bin/blink" ] && [ -x "$out/bin/blinkc" ] && [ -f "$out/share/blink/libblink_std.a" ] || return 1
    {
        find "$out" \( -type f -o -type l \) ! -path "$STAMP*" -print0 | sort -z
        printf 'build/%s\0' libblink_std.a libblink_std.h skip_modules.txt .archive-id monolith.c \
            libblink_tls.a tls_engine_source gc_unity.c
    } | while IFS= read -r -d '' f; do
        [ ! -L "$f" ] || printf '%s -> %s\n' "$f" "$(readlink "$f")"
        if [ -d "$f" ]; then continue; fi
        if [ -e "$f" ]; then "${SHA[@]}" -- "$f" || exit 1; else echo "$f: none"; fi
    done
}

key() { "$1" | "${SHA[@]}" | cut -d' ' -f1; }

# True when an input was written after begin, even if its bytes are the same again. A
# directory counts too: a module that came and went can be in the archive, and in no list.
written_since_begin() {
    local newer
    newer=$({ input_files && find src lib bootstrap -type d -print0; } | xargs -0 sh -c 'find -L "$@" -maxdepth 0 -cnewer "$0"' "$PENDING") || return 0
    [ -n "$newer" ]
}

case "${1:-}" in
    inputs)
        inputs
        ;;
    drop)
        rm -f "$STAMP" "$PENDING" "$PENDING.key"
        ;;
    begin)
        mkdir -p build
        rm -f "$STAMP" "$PENDING" "$PENDING.key"
        # The file exists before the first hash, so a later write to any input is newer.
        : > "$PENDING"
        if ! key inputs > "$PENDING.key"; then
            rm -f "$PENDING" "$PENDING.key"
            echo "gen1_stamp: cannot read every input, so the stamp is off and the next run builds again" >&2
        fi
        ;;
    commit)
        [ -f "$PENDING" ] || exit 0
        if written_since_begin || ! k=$(key inputs) || [ "$k" != "$(cat "$PENDING.key")" ]; then
            echo "gen1_stamp: an input changed during the build, so the next run builds again"
        elif o=$(key outputs); then
            printf '%s\n%s\n' "$k" "$o" > "$STAMP.new" && mv "$STAMP.new" "$STAMP"
        fi
        rm -f "$PENDING" "$PENDING.key"
        ;;
    check)
        [ -f "$STAMP" ] || exit 1
        k=$(key inputs 2> /dev/null) && o=$(key outputs 2> /dev/null) || exit 1
        [ "$(cat "$STAMP")" = "$k
$o" ]
        ;;
    *)
        echo "usage: gen1_stamp.sh inputs|drop|begin|commit|check" >&2
        exit 2
        ;;
esac
