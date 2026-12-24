#!/bin/bash
# Proves scripts/check_keyword_table.sh passes three lists that agree, fails on a word that one
# list adds or drops (each pair, both ways), fails on a stale known gap, a literal in a list and
# a missing `mod` note, and exits 2 (not 0) when a list reads empty. Runs against a canned tree.
set -u
cd "$(dirname "$0")/.."
script="$PWD/scripts/check_keyword_table.sh"
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0

reset() {
    rm -rf "$WORK/t"
    mkdir -p "$WORK/t/sections" "$WORK/t/src"
    cat > "$WORK/t/sections/02_syntax.md" <<'SPEC'
#### The Keyword Table

| Keyword | Note |
|---|---|
| `fn`, `let` | declarations |
| `mod` | reserved, unused. Blink has no block. |

#### Members and Bindings
SPEC
    cat > "$WORK/t/src/diagnostics.bl" <<'DIAG'
    if code == KEYWORD_AS_IDENTIFIER {
        return "E1103 -- KeywordAsIdentifier\n\nText.\n\nKeywords: fn, let,\nmod\n\n`true` and `false` are literals."
    }
DIAG
    cat > "$WORK/t/src/tokens.bl" <<'TOK'
pub fn keyword_lookup(name: Str) -> TokenKind {
    match name.byte_len() {
        2 => match name {
            "fn" => TokenKind.Fn
            _ => TokenKind.Ident
        }
        3 => match name {
            "let" => TokenKind.Let
            "mod" => TokenKind.Mod
            "foo" => TokenKind.Ident
            _ => TokenKind.Ident
        }
        14 => match name {
            "assert_matches" => TokenKind.AssertMatches
            _ => TokenKind.Ident
        }
        _ => TokenKind.Ident
    }
}
TOK
}

expect() { # expect CODE LABEL TEXT...
    local want=$1 label=$2; shift 2
    local out rc
    out=$(KEYWORD_TABLE_ROOT="$WORK/t" "$script" 2>&1); rc=$?
    local ok=1
    [ "$rc" -eq "$want" ] || ok=0
    for t in "$@"; do printf '%s\n' "$out" | grep -qF -- "$t" || ok=0; done
    if [ "$ok" -eq 1 ]; then echo "ok   $label"; else echo "FAIL $label (rc $rc)"; printf '%s\n' "$out" | sed 's/^/     /'; fail=1; fi
}

reset; expect 0 "three lists that agree pass" "keyword-table: ok 3 keywords"
reset; sed -i 's/`fn`, `let`/`fn`, `let`, `loop`/' "$WORK/t/sections/02_syntax.md"
expect 1 "a word only in the spec table fails against both other lists" \
    "in the spec table, not in keyword_lookup: loop" "in the spec table, not in the E1103 explain text: loop"
reset; sed -i 's/Keywords: fn, let,/Keywords: fn, let, enum,/' "$WORK/t/src/diagnostics.bl"
expect 1 "a word only in the explain text fails" "in the E1103 explain text, not in the spec table: enum"
reset; sed -i 's/"foo" => TokenKind.Ident/"foo" => TokenKind.Foo/' "$WORK/t/src/tokens.bl"
expect 1 "a word only in keyword_lookup fails" "in keyword_lookup, not in the spec table: foo"
reset; sed -i 's/"let" => TokenKind.Let//' "$WORK/t/src/tokens.bl"
expect 1 "a word the lexer lost fails" "in the spec table, not in keyword_lookup: let"
reset; sed -i 's/^| `fn`, `let` |/| `fn`, `let`, `assert_matches` |/; s/Keywords: fn, let,/Keywords: fn, let, assert_matches,/' "$WORK/t/sections/02_syntax.md" "$WORK/t/src/diagnostics.bl"
expect 1 "a known gap the spec table lists is stale" "stale known gap: assert_matches"
reset; sed -i '/assert_matches/d' "$WORK/t/src/tokens.bl"
expect 1 "a known gap the lexer dropped is stale" "stale known gap: assert_matches"
reset; sed -i 's/reserved, unused/reserved/' "$WORK/t/sections/02_syntax.md"
expect 1 "the mod note must say reserved, unused" "row of mod"
reset; sed -i 's/Keywords: fn, let,/Keywords: fn, let, true,/' "$WORK/t/src/diagnostics.bl"
expect 1 "a literal in the explain text fails" "true is a literal and is in the E1103 explain text"
reset; sed -i 's/^#### The Keyword Table/#### Other/' "$WORK/t/sections/02_syntax.md"
expect 2 "an empty spec list is not a pass" "read no keyword from the spec list"
reset; sed -i 's/Keywords: /Words: /' "$WORK/t/src/diagnostics.bl"
expect 2 "an empty explain list is not a pass" "read no keyword from the explain list"
reset; sed -i 's/pub fn keyword_lookup/pub fn other/' "$WORK/t/src/tokens.bl"
expect 2 "an empty lexer list is not a pass" "read no keyword from the lexer list"
reset; rm "$WORK/t/src/tokens.bl"
expect 2 "a missing file is not a pass" "cannot read src/tokens.bl"

exit $fail
