#!/bin/bash
# Proves scripts/build_tls_engine.sh keeps an archive only when nothing that made it changed: each
# vendored source and header, the runtime headers, the script and the compiler, each on its own,
# give a build. cc and ar are fakes in a copy of the tree, so nothing is compiled.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0
bad() { echo "test_build_tls_engine: FAIL $1"; sed 's/^/    /' "$WORK/log"; fail=1; }

T="$WORK/tree"
mkdir -p "$T/scripts" "$T/bootstrap/vendor" "$WORK/bin"
cp scripts/build_tls_engine.sh scripts/default_jobs.sh "$T/scripts/"
cp bootstrap/runtime_tls.h bootstrap/runtime_argon2.h "$T/bootstrap/"
cp -R bootstrap/vendor/mbedtls bootstrap/vendor/argon2 "$T/bootstrap/vendor/"

fake_cc() {
    cat > "$WORK/bin/cc" <<E2
#!/bin/bash
[ "\${*: -1}" = --version ] && { echo "fake cc $1"; exit $2; }
while [ "\$1" != -o ]; do shift; done
echo o > "\$2"
E2
    chmod +x "$WORK/bin/cc"
}
fake_cc 1 0
printf '#!/bin/bash\necho run >> "%s/builds"\necho a > "$2"\n' "$WORK" > "$WORK/bin/ar"
chmod +x "$WORK/bin/ar"

# builds <count> <what> [flag ...]: a run passes, and makes the archive <count> times.
builds() {
    local want="$1" what="$2" got
    shift 2
    : > "$WORK/builds"
    PATH="$WORK/bin:$PATH" "$T/scripts/build_tls_engine.sh" "$T/build/tls" ar cc "$@" > "$WORK/log" 2>&1 || bad "$what: the run did not pass"
    got=$(wc -l < "$WORK/builds")
    [ "$got" -eq "$want" ] || bad "$what: $((got)) builds, not $want"
}
# edited <file>: one more line in the file gives a build, and the run after it gives none.
edited() {
    [ -f "$T/$1" ] || { bad "$1 is not there"; return; }
    echo '/* edited */' >> "$T/$1"
    builds 1 "an edited $1"
    builds 0 "the run after an edited $1"
}

builds 1 "the first run"
builds 0 "no change"
touch "$T/bootstrap/vendor/mbedtls/library/aes.c"
builds 0 "a new time on the same bytes"
edited bootstrap/vendor/mbedtls/library/aes.c
edited bootstrap/vendor/mbedtls/library/common.h
edited bootstrap/vendor/mbedtls/include/mbedtls/ssl.h
edited bootstrap/vendor/mbedtls/blink_mbedtls_config.h
edited bootstrap/vendor/mbedtls/blink_tls_glue.c
edited bootstrap/vendor/argon2/src/core.c
edited bootstrap/vendor/argon2/src/blake2/blake2-impl.h
edited bootstrap/vendor/argon2/include/argon2.h
edited bootstrap/vendor/argon2/blink_argon2_rename.h
edited bootstrap/runtime_tls.h
edited bootstrap/runtime_argon2.h
echo '# edited' >> "$T/scripts/build_tls_engine.sh"
builds 1 "an edited build script"
echo '/* new */' > "$T/bootstrap/vendor/mbedtls/library/new.h"
builds 1 "a new header"
rm "$T/bootstrap/vendor/mbedtls/library/new.h"
builds 1 "a removed header"
fake_cc 2 0
builds 1 "another cc version"
builds 0 "the run after another cc version"
builds 1 "another flag" -g
rm "$T/build/tls/libblink_tls.a"
builds 1 "a removed archive" -g

# With no version there is no key, so the old archive is not taken for a good one.
fake_cc 2 1
PATH="$WORK/bin:$PATH" "$T/scripts/build_tls_engine.sh" "$T/build/tls" ar cc -g > "$WORK/log" 2>&1 && bad "passed when cc cannot give its version"
grep -q 'build_tls_engine: .*--version' "$WORK/log" || bad "a cc that cannot give its version is not named"

[ "$fail" -eq 0 ] && echo "test_build_tls_engine: ok"
exit "$fail"
