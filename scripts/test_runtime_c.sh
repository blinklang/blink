#!/bin/bash
# Builds each tests/runtime_c/*.c against bootstrap/runtime.h with BLINK_DEBUG and runs it with
# no argument. Each file checks its own cases and exits 0 only when all pass. These tests hold
# runtime faults that no Blink program can cause, such as a Str whose bytes a foreign write
# changed, so they cannot be Blink tests.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0
count=0
tls_lib=""
for src in tests/runtime_c/*.c; do
    [ -e "$src" ] || continue
    name=$(basename "$src" .c)
    count=$((count + 1))
    extra=""
    case "$name" in
        tls_*)
            # The engine is a separate archive; only these tests link it.
            if [ -z "$tls_lib" ]; then
                if ! scripts/build_tls_engine.sh "$WORK/tls" ar ${CC:-cc} > "$WORK/tls.log" 2>&1; then
                    echo "FAIL runtime-c $name: engine does not build"
                    cat "$WORK/tls.log"
                    fail=1
                    continue
                fi
                tls_lib="$WORK/tls/libblink_tls.a"
            fi
            extra="$tls_lib"
            ;;
    esac
    if ! ${CC:-cc} -DBLINK_DEBUG -Ibootstrap -o "$WORK/$name" "$src" $extra -lm -lgc -pthread > "$WORK/$name.cc.log" 2>&1; then
        echo "FAIL runtime-c $name: does not compile"
        cat "$WORK/$name.cc.log"
        fail=1
        continue
    fi
    if ! "$WORK/$name" > "$WORK/$name.log" 2>&1; then
        echo "FAIL runtime-c $name"
        cat "$WORK/$name.log"
        fail=1
    fi
done
if [ "$count" -eq 0 ]; then
    echo "FAIL runtime-c: no tests/runtime_c/*.c found"
    exit 1
fi
[ "$fail" -eq 0 ] && echo "runtime-c: ok $count/$count"
exit "$fail"
