#!/bin/bash
# The keyword gate of `task ci`: the keyword table in sections/02_syntax.md (2.23), the
# keyword list in the E1103 explain text (src/diagnostics.bl) and the words that
# `keyword_lookup` (src/tokens.bl) reads as keywords must be the same set. Each side is
# compared with each other side, so a word that one list adds or drops fails here.
# Docs and source only, no compiler.
#
# KNOWN_GAPS lists a word the lexer reads as a keyword that the spec table does not list
# yet. The spec leads, so a gap is never fixed here. A gap that is no longer a gap fails.
set -u
export LC_ALL=C
here=$(cd "$(dirname "$0")" && pwd)
cd "${KEYWORD_TABLE_ROOT:-$here/..}" || exit 2

SPEC=sections/02_syntax.md
DIAG=src/diagnostics.bl
TOKENS=src/tokens.bl
KNOWN_GAPS="assert_matches"

for f in "$SPEC" "$DIAG" "$TOKENS"; do
    if [ ! -r "$f" ]; then
        echo "keyword-table: cannot read $f" >&2
        exit 2
    fi
done

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# The first cell of each row of the table under "#### The Keyword Table".
awk '
    /^#### The Keyword Table/ { on = 1; next }
    on && /^#### / { exit }
    on && /^\| `/ {
        n = split($0, cells, "|")
        cell = cells[2]
        while (match(cell, /`[a-z_]+`/)) {
            print substr(cell, RSTART + 1, RLENGTH - 2)
            cell = substr(cell, RSTART + RLENGTH)
        }
    }
' "$SPEC" | sort -u > "$work/spec"

# The "Keywords:" paragraph of the E1103 explain text: from "Keywords: " to the first "\n\n".
awk '
    /return "E1103 -- KeywordAsIdentifier/ { on = 1 }
    on {
        i = index($0, "Keywords: ")
        if (i > 0) { s = substr($0, i + 10); sub(/\\n\\n.*/, "", s); gsub(/\\n/, " ", s); gsub(/[ ,]+/, "\n", s); print s; exit }
    }
' "$DIAG" | sed '/^$/d' | sort -u > "$work/explain"

# Each `"word" => TokenKind.X` arm of keyword_lookup that does not give an Ident.
awk '
    /^pub fn keyword_lookup/ { on = 1; next }
    on && /^}/ { exit }
    on && /=> TokenKind\./ && !/TokenKind\.Ident/ {
        s = $0
        sub(/^[ ]*"/, "", s); sub(/".*/, "", s)
        print s
    }
' "$TOKENS" | sort -u > "$work/lexer"

for side in spec explain lexer; do
    if [ ! -s "$work/$side" ]; then
        echo "keyword-table: read no keyword from the $side list, so no result can be trusted" >&2
        exit 2
    fi
done

: > "$work/problems"
for g in $KNOWN_GAPS; do echo "$g"; done | sort -u > "$work/gaps"
comm -23 "$work/lexer" "$work/gaps" > "$work/lexer_checked"

comm -23 "$work/lexer_checked" "$work/spec" | sed "s/^/in keyword_lookup, not in the spec table: /" >> "$work/problems"
comm -13 "$work/lexer_checked" "$work/spec" | sed "s/^/in the spec table, not in keyword_lookup: /" >> "$work/problems"
comm -23 "$work/spec" "$work/explain" | sed "s/^/in the spec table, not in the E1103 explain text: /" >> "$work/problems"
comm -13 "$work/spec" "$work/explain" | sed "s/^/in the E1103 explain text, not in the spec table: /" >> "$work/problems"
for g in $KNOWN_GAPS; do
    if ! grep -qx "$g" "$work/lexer"; then
        echo "stale known gap: $g is no longer a keyword in keyword_lookup" >> "$work/problems"
    elif grep -qx "$g" "$work/spec"; then
        echo "stale known gap: $g is in the spec table now" >> "$work/problems"
    fi
done

# The notes of the table: `mod` is reserved and unused; `true` and `false` are literals, so
# neither the table nor the lexer's keywords may hold them.
grep -q '^| `mod` | reserved, unused' "$SPEC" || echo "the spec table row of mod does not say it is reserved, unused" >> "$work/problems"
for w in true false; do
    grep -qx "$w" "$work/spec" && echo "$w is a literal and is in the spec table" >> "$work/problems"
    grep -qx "$w" "$work/lexer" && echo "$w is a literal and is in keyword_lookup" >> "$work/problems"
    grep -qx "$w" "$work/explain" && echo "$w is a literal and is in the E1103 explain text" >> "$work/problems"
done

if [ -s "$work/problems" ]; then
    sed 's/^/  /' "$work/problems"
    echo "keyword-table: FAIL $(grep -c . "$work/problems") difference(s) among the spec table, the E1103 explain text and keyword_lookup"
    exit 1
fi
echo "keyword-table: ok $(grep -c . "$work/spec") keywords in the spec table and the explain text; keyword_lookup reads the same set plus $(grep -c . "$work/gaps") known gap(s)"
