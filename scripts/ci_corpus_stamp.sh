#!/bin/bash
# Input stamp for the corpus sweep in `task ci`. The sweep takes minutes and
# its result is a pure function of the tree, the pinned compiler, the C
# compiler, the CORPUS_* settings and whether the machine gives a test binary
# a network of its own, so `check` lets ci skip it when none of
# them changed since a sweep that passed through ci's own begin/commit pair.
# Run from the repo root.
#
#   key     print the sha256 of every input
#   begin   drop the stamp, record the key before the sweep
#   gen1    record the compiler that the sweep is about to run under
#   commit  fail if gen1 is another one now: a `task gen1` beside the sweep
#           replaced it, so part of the rows ran under a compiler that ci did
#           not build. Else keep that key as the stamp only if the tree is
#           unchanged since begin, so an edit made mid-run never earns a stamp,
#           and the checks ci runs on the outputs pass. A sweep with failing rows still exits
#           0 (corpus-check fails on them later), and a failure can come from
#           the machine, not the tree, so it must run again next time
#   check   exit 0 only if the stamp matches the key now and no output file
#           was rewritten after it (another corpus run does that)
#
# The tree hash is a deny-list: a new kind of input that nobody listed still
# busts the stamp. Only paths no corpus test reads are left out. sections/ is
# one: the spec leads the compiler, so a corpus test may not read it, and the
# ratchet, which runs on every ci, holds the spec checks.
set -u

STAMP=build/ci_corpus.stamp
PENDING=build/ci_corpus.pending
GEN1=build/ci_corpus.gen1
OUTPUTS=${CI_STAMP_OUTPUTS:-"build/corpus.json build/corpus_per_module_slice.json"}

key() {
    {
        git ls-files -z -c -o --exclude-standard | sort -zu | while IFS= read -r -d '' f; do
            case "$f" in
                sections/*|decisions/*|docs/*|DECISIONS.md|OPEN_QUESTIONS.md) continue ;;
            esac
            [ -f "$f" ] || continue
            printf '%s\0' "$f"
        done | xargs -0 -r sha256sum --
        for f in build/gen0/bin/blinkc build/gen0/bin/blink; do
            [ -f "$f" ] && sha256sum -- "$f"
        done
        cc --version 2>&1
        echo "BLINK_GEN0_SEED=${BLINK_GEN0_SEED-}"
        env | grep '^CORPUS_' | LC_ALL=C sort
        # corpus.sh drops the private network when the machine refuses it, and
        # the rows then run on the machine's own.
        if [ "${CORPUS_PRIVATE_NET:-1}" = 0 ]; then
            echo "private network: off"
        elif ./scripts/private_net.sh true >/dev/null 2>&1; then
            echo "private network: on"
        else
            echo "private network: refused"
        fi
        # A row's caps decide whether it passes. The cgroup path and the mode
        # capped.sh exports change each run, so only the knobs count; a row's
        # time limit is its CORPUS_*_TIMEOUT, not BLINK_CHILD_TIMEOUT.
        env | grep -E '^BLINK_CHILD_(CAP|MEMORY_MAX|TASKS_MAX|SWAP_MAX|KILL_AFTER)=' | LC_ALL=C sort
    } | sha256sum | cut -d' ' -f1
}

gen1_key() {
    sha256sum -- build/gen1/bin/blinkc build/gen1/bin/blink build/gen1/share/blink/libblink_std.a
}

# The same checks __ci runs after the sweep, so a stamp means ci passed them.
outputs_pass() {
    ./scripts/corpus_check.sh >/dev/null 2>&1 &&
        ./scripts/corpus_per_module_check.sh --slice scripts/corpus_per_module_slice.txt >/dev/null 2>&1
}

case "${1:-}" in
    key)
        key
        ;;
    begin)
        mkdir -p build
        rm -f "$STAMP" "$GEN1"
        key > "$PENDING"
        ;;
    gen1)
        gen1_key > "$GEN1"
        ;;
    commit)
        if ! [ -f "$GEN1" ] || [ "$(cat "$GEN1")" != "$(gen1_key)" ]; then
            rm -f "$PENDING" "$STAMP" "$GEN1"
            echo "ci_corpus_stamp: FAIL build/gen1 was replaced during the sweep; run no other gen1 build in this tree beside ci" >&2
            exit 1
        fi
        if ! [ -f "$PENDING" ] || [ "$(cat "$PENDING")" != "$(key)" ]; then
            rm -f "$PENDING" "$STAMP"
            echo "ci_corpus_stamp: tree changed during the run, no stamp written"
        elif ! outputs_pass; then
            rm -f "$PENDING" "$STAMP"
            echo "ci_corpus_stamp: the corpus checks failed, no stamp written"
        else
            # The sweep wrote the outputs after begin; the stamp must be newer.
            mv "$PENDING" "$STAMP"
            touch "$STAMP"
        fi
        exit 0
        ;;
    check)
        [ -f "$STAMP" ] || exit 1
        [ "$(cat "$STAMP")" = "$(key)" ] || exit 1
        for out in $OUTPUTS; do
            [ -f "$out" ] || exit 1
            ! [ "$out" -nt "$STAMP" ] || exit 1
        done
        exit 0
        ;;
    *)
        echo "usage: ci_corpus_stamp.sh key|begin|gen1|commit|check" >&2
        exit 2
        ;;
esac
