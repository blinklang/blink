#!/bin/bash
# The Bytes gate of `task ci`: the method table of `Bytes` in sections/03_types.md (3.2.3) and
# the declarations in lib/std/bytes.bl must name the same writers. A row with `mut self` is a
# function whose first parameter is `mut b: Bytes`, and a row marked *grows* is a function that
# carries `@grows`, which the no-grow check of a byte pin reads (E0814).
# Docs and source only, no compiler.
#
# BY_HAND lists a writer that the compiler lowers itself, so std.bytes has no declaration of it.
set -u
export LC_ALL=C
here=$(cd "$(dirname "$0")" && pwd)
cd "${BYTES_TABLE_ROOT:-$here/..}" || exit 2

SPEC=sections/03_types.md
LIB=lib/std/bytes.bl
BY_HAND="with_mut_ptr"

for f in "$SPEC" "$LIB"; do
    if [ ! -r "$f" ]; then
        echo "bytes-table: cannot read $f" >&2
        exit 2
    fi
done

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# "name", "name mut", "name grows" or "name mut grows" for each method row of the first table
# after the line that starts the Bytes text. A row may name more than one method.
awk '
    /^`Bytes` is a contiguous buffer\./ { on = 1; next }
    on && /^\|/ { table = 1 }
    on && table && !/^\|/ { exit }
    on && /^\| `/ {
        split($0, cells, "|")
        marks = (cells[3] ~ /fn(\[[A-Z]\])?\(mut self/ ? " mut" : "") ($0 ~ /\*grows\*/ ? " grows" : "")
        cell = cells[2]
        while (match(cell, /`[a-z0-9_]+`/)) {
            print substr(cell, RSTART + 1, RLENGTH - 2) marks
            cell = substr(cell, RSTART + RLENGTH)
        }
    }
' "$SPEC" | sort -u > "$work/spec_all"

awk '
    /^@grows/ { grows = 1; next }
    /^pub fn bytes_/ {
        name = $0
        sub(/^pub fn bytes_/, "", name); sub(/[^a-z0-9_].*/, "", name)
        print name (/\(mut b: Bytes/ ? " mut" : "") (grows ? " grows" : "")
        grows = 0
        next
    }
    /^(pub )?(fn|type|let|const) / { grows = 0 }
' "$LIB" | sort -u > "$work/lib_all"

for side in spec lib; do
    grep ' ' "$work/${side}_all" > "$work/$side"
    if ! grep -q ' mut$' "$work/$side" || ! grep -q ' grows$' "$work/$side"; then
        echo "bytes-table: read no writer or no *grows* mark from the $side side, so no result can be trusted" >&2
        exit 2
    fi
done

: > "$work/problems"
for m in $BY_HAND; do
    if ! grep -qx "$m mut" "$work/spec"; then
        echo "stale by-hand entry: the table has no \`$m\` row that is \`mut self\` and does not grow" >> "$work/problems"
    elif grep -q "^$m\( \|$\)" "$work/lib_all"; then
        echo "stale by-hand entry: std.bytes declares bytes_$m now" >> "$work/problems"
    fi
    grep -v "^$m " "$work/spec" > "$work/rest"
    mv "$work/rest" "$work/spec"
done
comm -23 "$work/spec" "$work/lib" | sed 's/^\([^ ]*\) \(.*\)/in the spec table, not in std.bytes: \1 (\2)/' >> "$work/problems"
comm -13 "$work/spec" "$work/lib" | sed 's/^\([^ ]*\) \(.*\)/in std.bytes, not in the spec table: \1 (\2)/' >> "$work/problems"

if [ -s "$work/problems" ]; then
    sed 's/^/  /' "$work/problems"
    echo "bytes-table: FAIL $(grep -c . "$work/problems") difference(s) between the spec table and lib/std/bytes.bl"
    exit 1
fi
echo "bytes-table: ok $(grep -c . "$work/spec") writers, $(grep -c ' grows$' "$work/spec") of them marked *grows*, and $(echo "$BY_HAND" | wc -w) writer(s) the compiler lowers by hand"
