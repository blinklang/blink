#!/bin/bash
# Builds the vendored TLS engine, the vendored Argon2 core and their glue into one static archive, with one object for
# each source file, so a program links only the objects it uses. Every object has its own
# function and data sections, so --gc-sections (-dead_strip on macOS) drops what is left over.
#
#   scripts/build_tls_engine.sh <out-dir> <ar command> <cc command and its flags...>
#
# Host:   scripts/build_tls_engine.sh build/tls ar cc
# Target: scripts/build_tls_engine.sh build/tls-x "zig ar" zig cc -target x86_64-macos
#
# Writes <out-dir>/libblink_tls.a. Does nothing when each vendored file, this script, the compiler
# line and the compiler version are the same as in the last build into <out-dir>. docs/build/tls-backend.md describes it.
set -eu -o pipefail
cd "$(dirname "$0")/.."

if [ "$#" -lt 3 ]; then
    echo "usage: $0 <out-dir> <ar command> <cc command and flags...>" >&2
    exit 2
fi
out="$1"
ar_cmd="$2"
shift 2

vendor=bootstrap/vendor/mbedtls
sources="$vendor/sources.txt"
glue="$vendor/blink_tls_glue.c"
argon2=bootstrap/vendor/argon2
argon2_sources="$argon2/sources.txt"
argon2_glue="$argon2/blink_argon2_glue.c"

if command -v sha256sum > /dev/null 2>&1; then sha="sha256sum"; else sha="shasum -a 256"; fi

cc_version=$("$@" --version) || { echo "build_tls_engine: cannot run '$* --version'" >&2; exit 1; }
# Every vendored file counts, so a new header is in the key before anyone lists it.
hashes=$(find "$vendor" "$argon2" bootstrap/runtime_tls.h bootstrap/runtime_argon2.h scripts/build_tls_engine.sh \
    -type f -exec $sha {} + | LC_ALL=C sort) || exit 1

key=$({
    echo "cc: $*"
    echo "ar: $ar_cmd"
    echo "$cc_version"
    echo "$hashes"
} | $sha | cut -d' ' -f1)

if [ -f "$out/.stamp" ] && [ -f "$out/libblink_tls.a" ] && [ "$(cat "$out/.stamp")" = "$key" ]; then
    exit 0
fi

# Built beside <out-dir> and moved in, so two builds of one cache dir never see each other's
# half-written files.
mkdir -p "$(dirname "$out")"
work=$(mktemp -d "$out.tmp.XXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/obj"

# The flags travel in the environment: a quoted -D value must reach cc with its quotes intact.
ENGINE_FLAGS="-c -O2 -w -ffunction-sections -fdata-sections -DMBEDTLS_CONFIG_FILE=\"blink_mbedtls_config.h\" -I$vendor -I$vendor/include -I$vendor/library -Ibootstrap"
ENGINE_OBJ="$work/obj"
export ENGINE_FLAGS ENGINE_OBJ
jobs=$(./scripts/default_jobs.sh)

# One cc process for each file, $jobs at once. A failed file stops the build.
{
    sed "s|^|$vendor/|" "$sources"
    echo "$glue"
} | xargs -P "$jobs" -I{} sh -c '
    src="$1"; shift
    # shellcheck disable=SC2086
    "$@" $ENGINE_FLAGS -o "$ENGINE_OBJ/$(basename "$src" .c).o" "$src" || { echo "build_tls_engine: cc failed on $src" >&2; exit 255; }
' _ {} "$@"

# The Argon2 core: portable C with no threads, and every global symbol renamed by -include.
ARGON2_FLAGS="-c -O2 -w -ffunction-sections -fdata-sections -DARGON2_NO_THREADS -include $argon2/blink_argon2_rename.h -I$argon2/include -I$argon2/src -Ibootstrap"
export ARGON2_FLAGS
{
    sed "s|^|$argon2/|" "$argon2_sources"
    echo "$argon2_glue"
} | xargs -P "$jobs" -I{} sh -c '
    src="$1"; shift
    # shellcheck disable=SC2086
    "$@" $ARGON2_FLAGS -o "$ENGINE_OBJ/$(basename "$src" .c).o" "$src" || { echo "build_tls_engine: cc failed on $src" >&2; exit 255; }
' _ {} "$@"

# shellcheck disable=SC2086
$ar_cmd rcs "$work/libblink_tls.a" "$work"/obj/*.o

# A run that lost the race to a finished build leaves the winner's output alone.
if [ -f "$out/.stamp" ] && [ -f "$out/libblink_tls.a" ] && [ "$(cat "$out/.stamp")" = "$key" ]; then
    exit 0
fi
echo "$key" > "$work/stamp"
mkdir -p "$out"
mv -f "$work/libblink_tls.a" "$out/libblink_tls.a"
mv -f "$work/stamp" "$out/.stamp"
