#!/bin/bash
# Proves scripts/check_bytes_table.sh passes a table and declarations that agree, fails on a
# writer or a *grows* mark that one side adds or drops, fails on a stale by-hand entry, and
# exits 2 (not 0) when a side reads empty. Runs against a canned tree.
set -u
cd "$(dirname "$0")/.."
script="$PWD/scripts/check_bytes_table.sh"
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0
S="$WORK/t/sections/03_types.md"
L="$WORK/t/lib/std/bytes.bl"

reset() {
    rm -rf "$WORK/t"
    mkdir -p "$WORK/t/sections" "$WORK/t/lib/std"
    cat > "$S" <<'SPEC'
| `pop` | `fn(mut self) -> Int` | Another table |

`Bytes` is a contiguous buffer. Text.

| Method | Signature | Notes |
|--------|-----------|-------|
| `len` | `fn(self) -> Int` | Length |
| `set_u16_le` / `set_u16_be` | `fn(mut self, Int, U16) -> Result[(), Str]` | Write |
| `push` | `fn(mut self, Int)` | Append; *grows* |
| `with_mut_ptr` | `fn[R](mut self, fn(Ptr[U8]) -> R ! _) -> R ! _` | Pin |

| `clear` | `fn(mut self)` | A later table |
SPEC
    cat > "$L" <<'LIB'
pub fn bytes_len(b: Bytes) -> Int

@grows
@ffi("push")
pub fn bytes_push(mut b: Bytes, byte: Int)

pub fn bytes_set_u16_le(mut b: Bytes, off: Int, v: U16) -> Result[(), Str] {
}

pub fn bytes_set_u16_be(mut b: Bytes, off: Int, v: U16) -> Result[(), Str] {
}
LIB
}

expect() { # expect CODE LABEL TEXT...
    local want=$1 label=$2; shift 2
    local out rc
    out=$(BYTES_TABLE_ROOT="$WORK/t" "$script" 2>&1); rc=$?
    local ok=1
    [ "$rc" -eq "$want" ] || ok=0
    for t in "$@"; do printf '%s\n' "$out" | grep -qF -- "$t" || ok=0; done
    if [ "$ok" -eq 1 ]; then echo "ok   $label"; else echo "FAIL $label (rc $rc)"; printf '%s\n' "$out" | sed 's/^/     /'; fail=1; fi
}

reset; expect 0 "a table and declarations that agree pass" "bytes-table: ok 3 writers, 1 of them marked *grows*"
reset; sed -i '/^@grows/d' "$L"; sed -i '$a @grows\npub fn bytes_write_u8(mut b: Bytes)' "$L"
expect 1 "a declaration that lost @grows fails" "in the spec table, not in std.bytes: push (mut grows)" "in std.bytes, not in the spec table: push (mut)"
reset; sed -i 's/bytes_set_u16_be(mut b/bytes_set_u16_be(b/' "$L"
expect 1 "a declaration that lost mut fails" "in the spec table, not in std.bytes: set_u16_be (mut)"
reset; sed -i 's/`fn(self) -> Int` | Length/`fn(mut self) -> Int` | Length/' "$S"
expect 1 "a row that gains mut self fails" "in the spec table, not in std.bytes: len (mut)"
reset; printf 'pub fn bytes_fill(mut b: Bytes)\n' >> "$L"
expect 1 "a writer with no row fails" "in std.bytes, not in the spec table: fill (mut)"
reset; sed -i '/with_mut_ptr/d' "$S"
expect 1 "a by-hand writer with no row is stale" "stale by-hand entry: the table has no \`with_mut_ptr\` row"
reset; printf 'pub fn bytes_with_mut_ptr(mut b: Bytes)\n' >> "$L"
expect 1 "a by-hand writer that std.bytes declares is stale" "stale by-hand entry: std.bytes declares bytes_with_mut_ptr"
reset; sed -i 's/^`Bytes` is a contiguous buffer/Bytes/' "$S"
expect 2 "an empty table is not a pass" "from the spec side"
reset; sed -i 's/bytes_/buf_/' "$L"
expect 2 "no declaration is not a pass" "from the lib side"
reset; rm "$L"
expect 2 "a missing file is not a pass" "cannot read lib/std/bytes.bl"

exit $fail
