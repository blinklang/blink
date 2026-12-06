#!/bin/bash
# Proves scripts/check_call_record_predicates.sh catches what it exists to
# catch: each case edits a small fixture and must get the exit code it names.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0

write_clean() {
  mkdir -p "$WORK/src" "$WORK/scripts"
  cat > "$WORK/src/cg_call.bl" <<'EOF'
fn cc_receiver_role(node: Int) -> Int {
    if tc_names_a_type(node) { return 1 }
    0
}

// cc_receiver_role(node) in a comment is not a call.
fn cc_check_role(node: Int) {
    let _ = cc_receiver_role(node)
}
EOF
  cat > "$WORK/src/cg_expr.bl" <<'EOF'
fn x_lower(node: Int) -> Int { node }
EOF
  cat > "$WORK/scripts/allow.txt" <<'EOF'
# comment
src/cg_call.bl cc_receiver_role cc_check_role | agreement check
src/cg_call.bl tc_names_a_type cc_receiver_role | agreement check
EOF
}

# expect <name> <want-exit>; the fixture is already edited for the case.
expect() {
  CALL_RECORD_ROOT="$WORK" CALL_RECORD_ALLOW="$WORK/scripts/allow.txt" \
    ./scripts/check_call_record_predicates.sh > "$WORK/out" 2>&1
  got=$?
  if [ "$got" -eq "$2" ]; then
    echo "ok $1"
  else
    echo "FAIL $1: want exit $2, got $got"
    cat "$WORK/out"
    fail=1
  fi
}

write_clean
expect "clean fixture passes" 0

write_clean
printf 'fn x_variant_of(node: Int) -> Int { tc_head_decl_tid_at(node, 0) }\n' >> "$WORK/src/cg_expr.bl"
expect "a new call of a predicate with no entry fails" 1

write_clean
printf 'fn lower_other(node: Int) -> Int { cc_receiver_role(node) }\n' >> "$WORK/src/cg_call.bl"
expect "a listed predicate called from another fn fails" 1

write_clean
printf 'fn cc_check_more(node: Int) {\n    let _ = cc_receiver_role(node)\n}\n' >> "$WORK/src/cg_call.bl"
printf 'src/cg_call.bl cc_receiver_role cc_check_more | agreement check | with a bar in the reason\n' >> "$WORK/scripts/allow.txt"
expect "a reason may hold a bar" 0

write_clean
printf 'fn cc_check_role2(node: Int) {\n    let _ = cc_receiver_role(node)\n    let _ = cc_receiver_role(node)\n}\n' >> "$WORK/src/cg_call.bl"
printf 'src/cg_call.bl cc_receiver_role cc_check_role2 | agreement check\n' >> "$WORK/scripts/allow.txt"
expect "a second call in a listed fn fails" 1

write_clean
printf 'impl Probe {\n    fn lower_in_impl(node: Int) -> Int { cc_receiver_role(node) }\n}\n' >> "$WORK/src/cg_call.bl"
printf 'src/cg_call.bl cc_receiver_role lower_in_impl | a rung in an impl method\n' >> "$WORK/scripts/allow.txt"
expect "an indented fn is its own site" 0

write_clean
printf 'src/cg_expr.bl is_intrinsic_method x_lower | a rung that is gone\n' >> "$WORK/scripts/allow.txt"
expect "a stale entry fails" 1

write_clean
printf 'src/cg_call.bl cc_receiver_role cc_check_role | agreement check, listed twice\n' >> "$WORK/scripts/allow.txt"
expect "an entry with no call of its own is stale" 1

write_clean
printf 'src/cg_call.bl cc_names_variant lower_fn_call\n' >> "$WORK/scripts/allow.txt"
expect "an entry that names no rung cannot be read" 2

write_clean
rm "$WORK/src/cg_expr.bl"
expect "a missing source cannot be read" 2

exit "$fail"
