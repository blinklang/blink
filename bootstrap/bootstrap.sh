#!/bin/sh
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$ROOT_DIR/build"

mkdir -p "$BUILD_DIR"
# Copy split runtime headers to build/ for direct #include usage
cp "$SCRIPT_DIR"/runtime_*.h "$BUILD_DIR/"
# Build a flat runtime.h in build/ that user .c files #include directly.
# (Flat so nested #includes inside the split headers are pre-resolved.)
"$ROOT_DIR/scripts/flatten_runtime.sh" "$BUILD_DIR/runtime.h"
# Build gc_unity.c — inline all ../*.c includes from gc/extra/gc.c into a
# single translation unit so the embedded version has no relative .c deps.
GC_EXTRA="$SCRIPT_DIR/vendor/gc/extra"
GC_UNITY="$BUILD_DIR/gc_unity.c"
# Inline all #include "../*.c" directives (POSIX-compatible, no gawk needed)
while IFS= read -r line; do
    inc_path=$(printf '%s\n' "$line" | sed -n 's/^#[[:space:]]*include[[:space:]]*"\(\.\.\/[^"]*\.c\)".*/\1/p')
    if [ -n "$inc_path" ]; then
        echo "/* === inlined: $inc_path === */"
        cat "$GC_EXTRA/$inc_path"
        echo "/* === end: $inc_path === */"
    else
        printf '%s\n' "$line"
    fi
done < "$GC_EXTRA/gc.c" > "$GC_UNITY"

# Remove the old copies first: the compiler resolves std modules from
# build/lib, so a module deleted or renamed under lib/ would stay importable.
# A build/lib that links to lib/ is the source itself and gets no copy.
# std's audits.toml goes with its modules: a std file takes its audit records from
# the lib/std it was loaded from.
for sub in std pkg; do
    if [ "$(readlink -f "$BUILD_DIR/lib/$sub" 2>/dev/null)" != "$(readlink -f "$ROOT_DIR/lib/$sub")" ]; then
        mkdir -p "$BUILD_DIR/lib/$sub"
        rm -f "$BUILD_DIR/lib/$sub/"*.bl "$BUILD_DIR/lib/$sub/"*.toml
        cp "$ROOT_DIR/lib/$sub/"*.bl "$BUILD_DIR/lib/$sub/"
    fi
done
if [ "$(readlink -f "$BUILD_DIR/lib/std")" != "$(readlink -f "$ROOT_DIR/lib/std")" ]; then
    cp "$ROOT_DIR/lib/std/"*.toml "$BUILD_DIR/lib/std/"
fi

# Gen 0 needs both: blinkc (emits gen1.c) and the CLI (runs
# __build-stdlib-archive). Prefer existing build/*; else host `blink`.
GEN0_BLINKC=""
GEN0_BLINK=""
if [ -f "$BUILD_DIR/blinkc" ] && [ -x "$BUILD_DIR/blink" ]; then
    echo "Using existing build/blinkc + build/blink as Gen 0"
    GEN0_BLINKC="$BUILD_DIR/blinkc"
    GEN0_BLINK="$BUILD_DIR/blink"
elif command -v blink > /dev/null 2>&1; then
    echo "Compiling Gen 0 blinkc + blink from installed blink..."
    blink build "$ROOT_DIR/src/blinkc_main.bl" --output "$BUILD_DIR/blinkc_gen0"
    blink build "$ROOT_DIR/src/cli.bl"         --output "$BUILD_DIR/blink_gen0"
    GEN0_BLINKC="$BUILD_DIR/blinkc_gen0"
    GEN0_BLINK="$BUILD_DIR/blink_gen0"
else
    echo "ERROR: No compiler found." >&2
    echo "Either build/blinkc + build/blink must exist, or 'blink' must be on PATH." >&2
    echo "Install blink from: https://github.com/blinklang/blink/releases" >&2
    exit 1
fi

echo "Building stdlib archive..."
"$GEN0_BLINK" __build-stdlib-archive

echo "Self-compiling blinkc (Gen 1)..."
"$GEN0_BLINKC" --link-archive "$BUILD_DIR/libblink_std.h" \
    "$ROOT_DIR/src/blinkc_main.bl" "$BUILD_DIR/blinkc_gen1.c"
. "$ROOT_DIR/scripts/link_opt.sh"
"$ROOT_DIR/scripts/cc_unit.sh" "$GEN0_BLINKC" cc ${BLINK_LINK_OPT:?is empty} $("$ROOT_DIR/scripts/lto_opt.sh") -I"$BUILD_DIR" -- "$BUILD_DIR/blinkc_gen1.c" -- \
    -o "$BUILD_DIR/blinkc_gen1" "$BUILD_DIR/libblink_std.a" -lm -lgc -pthread -Wl,--gc-sections

echo "Self-compiling blinkc (Gen 2)..."
"$BUILD_DIR/blinkc_gen1" --link-archive "$BUILD_DIR/libblink_std.h" \
    "$ROOT_DIR/src/blinkc_main.bl" "$BUILD_DIR/blinkc_gen2.c"

# Compare extracted member bytes — `ar` member timestamps make raw .a
# comparison flaky.
ARCH_CHECK_DIR="$BUILD_DIR/.archive-check"
mkdir -p "$ARCH_CHECK_DIR"
ar p "$BUILD_DIR/libblink_std.a" monolith.o > "$ARCH_CHECK_DIR/mono_gen1.o"
# An archive built before the test runtime had a member of its own has none.
ar p "$BUILD_DIR/libblink_std.a" runtime_test.o > "$ARCH_CHECK_DIR/rt_test_gen1.o" 2>/dev/null || true

BLINK_FORCE_STDLIB_REBUILD=1 "$GEN0_BLINK" __build-stdlib-archive
ar p "$BUILD_DIR/libblink_std.a" monolith.o > "$ARCH_CHECK_DIR/mono_gen2.o"
ar p "$BUILD_DIR/libblink_std.a" runtime_test.o > "$ARCH_CHECK_DIR/rt_test_gen2.o" 2>/dev/null || true

fail=0
if ! diff -q "$BUILD_DIR/blinkc_gen1.c" "$BUILD_DIR/blinkc_gen2.c" > /dev/null 2>&1; then
    echo "  blinkc_gen1.c != blinkc_gen2.c" >&2
    fail=1
fi
if ! cmp -s "$ARCH_CHECK_DIR/mono_gen1.o" "$ARCH_CHECK_DIR/mono_gen2.o"; then
    echo "  libblink_std.a:monolith.o not deterministic" >&2
    fail=1
fi
if ! cmp -s "$ARCH_CHECK_DIR/rt_test_gen1.o" "$ARCH_CHECK_DIR/rt_test_gen2.o"; then
    echo "  libblink_std.a:runtime_test.o not deterministic" >&2
    fail=1
fi
if [ "$fail" -ne 0 ]; then
    echo "ERROR: gen1/gen2 invariant failed" >&2
    exit 1
fi
rm -rf "$ARCH_CHECK_DIR"

echo "Bootstrap verified — (blinkc.c, monolith.o) pair stable across gen1/gen2."
rm -f "$BUILD_DIR/blinkc"
cp "$BUILD_DIR/blinkc_gen1" "$BUILD_DIR/blinkc"
rm -f "$BUILD_DIR/blinkc_gen0" "$BUILD_DIR/blink_gen0" \
    "$BUILD_DIR/blinkc_gen1" "$BUILD_DIR/blinkc_gen1.c" "$BUILD_DIR/blinkc_gen2.c"

echo "Done. Compiler at: $BUILD_DIR/blinkc"
