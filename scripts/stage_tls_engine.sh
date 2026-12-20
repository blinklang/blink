#!/bin/bash
# Puts the host TLS engine archive beside a libblink_std.a, where the compiler looks for it.
#
#   scripts/stage_tls_engine.sh <dir>
#
# Builds build/native-cache/tls-host with scripts/build_tls_engine.sh (a no-op when its inputs
# are the same) and links <dir>/libblink_tls.a to it. A program that calls net.tls_connect
# links the engine; every program that uses the HTTP client can, so every dir that holds a
# libblink_std.a needs one.
set -eu
cd "$(dirname "$0")/.."
root="$(pwd)"
[ "$#" -eq 1 ] || { echo "usage: $0 <dir>" >&2; exit 2; }
dest="$1"
engine="$root/build/native-cache/tls-host"
./scripts/build_tls_engine.sh "$engine" ar cc
mkdir -p "$dest"
ln -sfn "$engine/libblink_tls.a" "$dest/libblink_tls.a"
# A cross build (blink build -T) builds the engine for its target from this tree when the
# install ships none for it, as it builds the stdlib archive for that target.
printf '%s\n' "$root" > "$dest/tls_engine_source"
