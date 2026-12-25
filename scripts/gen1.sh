#!/bin/bash
# Gate (a) of `task ci`, and the compiler the corpus measures: the pinned
# gen0 must compile the current compiler sources. Builds src/blinkc_main.bl and
# src/cli.bl with gen0, links both binaries against gen0's stdlib archive, and
# puts them into build/gen1/ in the installed layout:
#
#   build/gen1/bin/{blinkc,blink}
#   build/gen1/lib -> <repo>/lib        stdlib SOURCES of the current tree
#   build/gen1/bin/lib -> ../lib        blinkc reads <dir of argv[0]>/lib/std
#   build/gen1/share/blink/*            gen1's own archive, header and sidecars
#                                        (runtime.h flattened fresh)
#   build/gen1/{blinkc,blink,libblink_std.a,libblink_std.h,skip_modules.txt}
#
# The installed layout is not cosmetic: `blink` resolves its install root
# two directories up from realpath(argv[0]), so a flat build/gen1/blink
# would resolve to build/ and link whatever archive sits there.
#
# The archive is codegen OUTPUT: once gen1's own blinkc/blink binaries link,
# they build gen1's own archive from the current lib/std, so every corpus
# compile mixes a gen1-emitted user C with a gen1-built archive. This link to
# gen0's archive is cut; see docs/codegen-rewrite/harness.md.
#
# gen0 can exit 0 when it reports errors, so a run passes only when the
# exit code is 0 AND no `error[` line appears in its output.
#
#   scripts/gen1.sh          (env GEN0_DIR, default build/gen0)
set -u
cd "$(dirname "$0")/.." || exit 2
root="$(pwd)"
gen0="${GEN0_DIR:-build/gen0}"
out=build/gen1

if [ ! -x "$gen0/blinkc" ]; then
    echo "gen1: no gen0 compiler at $gen0 (run 'task gen0')" >&2
    exit 2
fi

# Two ways to build the pair, from the same sources with the same gen0 and at the same -O1:
#
#   whole unit (default)    gen0's blinkc emits each binary as one C file, the form a release
#                           ships. The land and release gates build this one, so no land
#                           depends on a cached object.
#   BLINK_GEN1_PER_UNIT=1   gen0's `blink build` emits one C file per module and takes each
#                           unchanged object from the object cache, so an edit to one module
#                           compiles that module and not 50 MB of C. The Taskfile sets it for
#                           the edit loop. BLINK_CACHE_DIR= turns the cache off.
#
# With an empty object cache the per-unit form costs a third more, and a CI runner always
# starts with an empty one, so a run with CI set takes the whole unit.
form=whole_unit
[ "${BLINK_GEN1_PER_UNIT:-}" = 1 ] && [ -z "${CI:-}" ] && form=per_unit

# A per-unit run keeps the last per-unit gen1 when scripts/gen1_stamp.sh finds that no input
# changed. BLINK_GEN1_STAMP=0 turns that off, and so does BLINK_CACHE_DIR=, which asks for a
# build from nothing. A whole-unit run always builds.
stamp=0
[ "$form" = per_unit ] && [ "${BLINK_GEN1_STAMP:-}" != 0 ] && [ -n "${BLINK_CACHE_DIR-on}" ] && stamp=1

# One run at a time: two would mix their files in $out, and one could stamp the other's. The
# processes a run starts hold the lock as well, so what a killed run left behind ends first.
mkdir -p build
if command -v flock > /dev/null 2>&1; then
    exec 9> build/gen1.lock
    flock -n 9 || { echo "gen1: waiting for another gen1 build in this tree"; flock 9; } || exit 2
else
    stamp=0
fi
if [ "$stamp" = 1 ]; then
    if ./scripts/gen1_stamp.sh check; then
        echo "gen1: kept $out/bin/blinkc and $out/bin/blink, no input changed"
        exit 0
    fi
    ./scripts/gen1_stamp.sh begin || exit 2
else
    ./scripts/gen1_stamp.sh drop || exit 2
fi

./scripts/gen1_source.sh begin

# Made again each time: src/cli.bl embeds it, so an old copy hides an edit of the GC sources.
./scripts/gen_gc_unity.sh build/gc_unity.c || exit 2

rm -rf "$out"
mkdir -p "$out/bin" "$out/share/blink"
ln -s "$root/lib" "$out/lib"
ln -s ../lib "$out/bin/lib"

gen0_share="$gen0/share/blink"
[ -d "$gen0_share" ] || gen0_share="$gen0"
for f in libblink_std.a libblink_std.h skip_modules.txt runtime.h .archive-id monolith.c; do
    [ -e "$gen0_share/$f" ] && ln -s "$(readlink -f "$gen0_share/$f")" "$out/share/blink/$f"
done
# The TLS engine sits beside the stdlib archive in every dir the compiler reads one from.
./scripts/stage_tls_engine.sh "$out/share/blink" || { echo "gen1: FAIL cannot stage the TLS engine" >&2; exit 2; }
archive_h="$out/share/blink/libblink_std.h"
archive_a="$out/share/blink/libblink_std.a"
if [ ! -f "$archive_h" ] || [ ! -f "$archive_a" ]; then
    echo "gen1: no stdlib archive under $gen0_share (run 'task gen0')" >&2
    exit 2
fi

. "scripts/gen1_$form.sh"

# Compat links for callers that still look for the tools beside the compiler rather
# than under share/blink. Guarded so a sidecar gen0 does not ship never becomes a
# dangling link that a later -e test reads as present.
ln -s bin/blinkc "$out/blinkc"
ln -s bin/blink "$out/blink"
for f in libblink_std.a libblink_std.h skip_modules.txt libblink_tls.a tls_engine_source; do
    [ -e "$out/share/blink/$f" ] && ln -s "share/blink/$f" "$out/$f"
done
echo "gen1: built $out/bin/blinkc and $out/bin/blink"

# The two binaries above are still linked against gen0's archive (fine — that
# link step builds the compiler itself, not a user program). From here on,
# gen1 builds its own archive with its own blink, from the current lib/std.
#
# resolve_runtime_h() walks $BLINK_ROOT, then the install root two
# directories up from argv[0] (build/gen1 here), to share/blink/runtime.h.
# Cut gen0's symlink there first and drop in a fresh flat header built from
# this tree's bootstrap/runtime_*.h, or the archive build below would
# silently pick up gen0's frozen copy through that same lookup (it predates
# the 3-arg blink_map_remove, among other drift). BLINK_ROOT would name another header first.
rm -f "$out/share/blink/runtime.h"
./scripts/flatten_runtime.sh "$out/share/blink/runtime.h" || exit 1

archive_log="$out/archive-build.log"
if ! env -u BLINK_ROOT BLINK_FORCE_STDLIB_REBUILD=1 "$out/bin/blink" __build-stdlib-archive > "$archive_log" 2>&1; then
    echo "gen1: FAIL gen1's own compiler could not build the stdlib archive; see $archive_log" >&2
    tail -20 "$archive_log" >&2
    exit 1
fi

# build_stdlib_archive's relink_archive writes build/{libblink_std.a,libblink_std.h,
# skip_modules.txt,.archive-id,monolith.c} as symlinks into build/std-cache/<hash>/, relative
# to the cwd it ran under ($root, since this script cd's there up top) — not into
# build/gen1/. That is the one place this leaves a side effect outside build/gen1
# and build/std-cache; nothing task ci/ci-fast reads depends on it (fmt-semantic,
# the one gate that reads build/libblink_std.a, runs with FMT_SEMANTIC=0 in both),
# so leaving those top-level links pointed at gen1's cache is harmless.
cache_link="$root/build/libblink_std.a"
if [ ! -L "$cache_link" ]; then
    echo "gen1: FAIL stdlib archive build did not produce $cache_link" >&2
    exit 1
fi
cache_dir="$root/build/$(dirname "$(readlink "$cache_link")")"
if [ ! -f "$cache_dir/libblink_std.a" ]; then
    echo "gen1: FAIL resolved cache dir $cache_dir has no libblink_std.a" >&2
    exit 1
fi
# runtime.h stays the flattened file dropped in above. Only the archive itself
# and its direct sidecars move to gen1's own build.
for f in libblink_std.a libblink_std.h skip_modules.txt .archive-id monolith.c; do
    rm -f "$out/share/blink/$f"
    ln -s "$cache_dir/$f" "$out/share/blink/$f"
done
./scripts/stage_tls_engine.sh "$root/build" || { echo "gen1: FAIL cannot stage the TLS engine in build/" >&2; exit 1; }
echo "gen1: built its own stdlib archive at $cache_dir"
./scripts/gen1_source.sh record
[ "$stamp" = 0 ] || ./scripts/gen1_stamp.sh commit
