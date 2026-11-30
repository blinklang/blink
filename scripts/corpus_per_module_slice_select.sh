#!/bin/bash
# Print the test files the per-module slice rule picks, one path per line,
# sorted. scripts/corpus_per_module_slice.txt holds these; refresh it from
# this output.
#
#   scripts/corpus_per_module_slice_select.sh
#
# A tests/test_*.bl file is a candidate when it
#   (a) imports a module that is neither std nor part of the compiler: a
#       helper module beside the compiler sources, or a lib/pkg module;
#   (b) builds a program of more than one module through the CLI: it runs
#       the CLI on a source it writes that imports such a module, calls an
#       _xmod helper of compile_test_helpers, or names a tests/multifile* or
#       tests/zz*_calls program;
#   (c) runs `blink test` through the CLI; or
#   (d) tests the per-module build, its emit or unit reuse, or the obj cache:
#       its name says per_module, objcache or obj_cache, or it is a candidate
#       by (a)-(c) and its name says unit, units, chunk, chunks, recompile(s)
#       or split_module.
# A file in more than one of (a)-(c) counts in the last. The rule picks every
# (d) and every (a) file. Of the (b) and (c) files it picks a fixed sample of
# each, about one in SAMPLE_EVERY_B or SAMPLE_EVERY_C, by a hash of the path.
# The per-module build is blink's default, and the (d) files guard it best. An
# (a) row builds its own program in several units, so it checks cross-unit
# emit, and costs little. The full per-module corpus in `task ci-release` runs
# every file, so ci needs only a sample of the rest. A hash of each path, not a
# rank, decides, so a test that is added, renamed or removed moves no other
# test into or out of the sample.
#
# "Part of the compiler" is the import closure of src/blinkc_main.bl and
# src/cli.bl, plus the test helpers that drive it (compile_test_helpers and
# the cg, lower, cname, removed-fn and typecheck probe helpers). std and the blink.*
# pseudo-modules count the same, as no second module is built for them. A
# file that imports only those is one program over the compiler, which the
# full per-module corpus in ci-release covers; in units it costs several
# seconds a file.
set -u
cd "$(dirname "$0")/.." || exit 2

# One in this many of each sampled bucket. (c) has the fewer files, so it
# draws more often to keep a few rows.
SAMPLE_EVERY_B=8
SAMPLE_EVERY_C=5

imports_of() { sed -n 's/^import \([a-z_][a-z_0-9]*\).*/\1/p' "$1" | sort -u; }

compiler=$(mktemp)
queue="blinkc_main cli compile_test_helpers cg_test_helpers lower_test_helpers cname_test_helpers removed_fn_test_helpers typecheck_probe_helpers"
while [ -n "$queue" ]; do
    set -- $queue
    m=$1; shift; queue="$*"
    grep -qx "$m" "$compiler" && continue
    echo "$m" >> "$compiler"
    for i in $(imports_of "src/$m.bl"); do
        [ -f "src/$i.bl" ] && ! grep -qx "$i" "$compiler" && queue="$queue $i"
    done
done
printf "std\nblink\n" >> "$compiler"

# One grep per test over the whole tree, not several per file: ci runs this
# beside the gen1 build, and forking per file cost it seconds.
work=$(mktemp -d)
trap 'rm -f "$compiler"; rm -rf "$work"' EXIT
ls src/*.bl | sed 's|^src/||; s|\.bl$||' > "$work/src"
for d in lib/*/; do [ -d "$d" ] && basename "$d"; done > "$work/lib"
grep -oHE '^import [a-z_][a-z_0-9]*' tests/test_*.bl | sed 's/:import /\t/' > "$work/imports"
grep -lE 'build/blink|blink_bin|"blink"' tests/test_*.bl > "$work/cli"
# The imports of the sources a test writes, from its string literals.
grep -oHE '(^|\\n|")import [a-z_][a-z_0-9]*' tests/test_*.bl | sed 's/:.*import /\t/' > "$work/staged"
grep -lE '_xmod\(|tests/(multifile|zz[a-z]*_calls)' tests/test_*.bl > "$work/multi"
grep -lE '\["test"|blink test ' tests/test_*.bl > "$work/test"
ls tests/test_*.bl | grep -E '/[^/]*(per_module|objcache|obj_cache)[^/]*$' > "$work/named"

# The hash is integer arithmetic over the ASCII codes of the path, under the C
# locale, so every awk draws the same sample.
LC_ALL=C awk -F'\t' -v every_b="$SAMPLE_EVERY_B" -v every_c="$SAMPLE_EVERY_C" '
    BEGIN { for (i = 1; i < 128; i++) ord[sprintf("%c", i)] = i }
    function hash(s,    h, i) {
        h = 0
        for (i = 1; i <= length(s); i++) h = (h * 31 + ord[substr(s, i, 1)]) % 1000003
        return h
    }
    FILENAME == ARGV[1] { compiler[$1] = 1; next }
    FILENAME == ARGV[2] { src[$1] = 1; next }
    FILENAME == ARGV[3] { lib[$1] = 1; next }
    FILENAME == ARGV[4] { if (!($2 in compiler) && (($2 in src) || ($2 in lib))) bucket[$1] = "a"; next }
    FILENAME == ARGV[5] { cli[$1] = 1; next }
    FILENAME == ARGV[6] { if (($1 in cli) && !($2 in compiler)) multi[$1] = 1; next }
    FILENAME == ARGV[7] { multi[$1] = 1; next }
    FILENAME == ARGV[8] { test[$1] = 1; next }
    { named[$1] = 1 }
    END {
        for (f in multi) bucket[f] = "b"
        for (f in test) bucket[f] = "c"
        for (f in named) print f
        for (f in bucket) {
            if (f in named) continue
            n = f; sub(/^.*\/test_/, "", n); sub(/\.bl$/, "", n)
            if (n ~ /(^|_)(units?|chunks?|recompiles?|split_module)(_|$)/) print f
            else if (bucket[f] == "a") print f
            else if (hash(f) % (bucket[f] == "b" ? every_b : every_c) == 0) print f
        }
    }
' "$compiler" "$work/src" "$work/lib" "$work/imports" "$work/cli" "$work/staged" \
    "$work/multi" "$work/test" "$work/named" | LC_ALL=C sort
