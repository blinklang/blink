#!/bin/bash
# Builds the local TLS test server (tests/tls_fixture/server.c) from the vendored Mbed TLS with the
# test-only config that turns the server side on.
#
#   scripts/build_tls_fixture.sh <out-dir>     (CC overrides the host cc)
#
# Writes <out-dir>/tls_fixture_server. Does nothing when the inputs and the cc line are the same
# as in the last build into <out-dir>. Two runs at once into one <out-dir> are safe: each builds
# in a private directory and renames the result into place.
set -eu
cd "$(dirname "$0")/.."

if [ "$#" -ne 1 ]; then
    echo "usage: $0 <out-dir>" >&2
    exit 2
fi
out="$1"
cc_cmd="${CC:-cc}"

vendor=bootstrap/vendor/mbedtls
fixture=tests/tls_fixture
sources="$vendor/sources.txt"
glue="$vendor/blink_tls_glue.c"
# Library files the server needs and sources.txt (the client build) leaves out.
extra="ssl_tls12_server.c ssl_tls13_server.c"

sha() {
    if command -v sha256sum > /dev/null 2>&1; then sha256sum; else shasum -a 256; fi
}

key=$({
    echo "cc: $cc_cmd"
    echo "extra: $extra"
    cat "$sources" "$glue" "$vendor/blink_mbedtls_config.h" "$fixture/fixture_mbedtls_config.h" \
        "$fixture/server.c" bootstrap/runtime_tls.h "$0"
} | sha | cut -d' ' -f1)

if [ -f "$out/.fixture_stamp" ] && [ -x "$out/tls_fixture_server" ] && [ "$(cat "$out/.fixture_stamp")" = "$key" ]; then
    exit 0
fi

mkdir -p "$out"
work=$(mktemp -d "$out/.build.XXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir "$work/obj"

FIXTURE_FLAGS="-c -O2 -w -DMBEDTLS_CONFIG_FILE=\"fixture_mbedtls_config.h\" -I$fixture -I$vendor -I$vendor/include -I$vendor/library -Ibootstrap"
FIXTURE_OBJ="$work/obj"
export FIXTURE_FLAGS FIXTURE_OBJ
jobs=$(./scripts/default_jobs.sh)

{
    sed "s|^|$vendor/|" "$sources"
    for f in $extra; do echo "$vendor/library/$f"; done
    echo "$glue"
    echo "$fixture/server.c"
} | xargs -P "$jobs" -I{} sh -c '
    src="$1"; shift
    # shellcheck disable=SC2086
    "$@" $FIXTURE_FLAGS -o "$FIXTURE_OBJ/$(basename "$src" .c).o" "$src" || { echo "build_tls_fixture: cc failed on $src" >&2; exit 255; }
' _ {} "$cc_cmd"

"$cc_cmd" -o "$work/tls_fixture_server" "$work"/obj/*.o -pthread -lm || { echo "build_tls_fixture: link failed" >&2; exit 1; }

# A run that lost the race to a finished build leaves the winner's output alone.
if [ -f "$out/.fixture_stamp" ] && [ -x "$out/tls_fixture_server" ] && [ "$(cat "$out/.fixture_stamp")" = "$key" ]; then
    exit 0
fi
echo "$key" > "$work/stamp"
mv -f "$work/tls_fixture_server" "$out/tls_fixture_server"
mv -f "$work/stamp" "$out/.fixture_stamp"
