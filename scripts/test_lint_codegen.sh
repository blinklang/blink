#!/bin/bash
# Proves scripts/lint_codegen.sh catches each construct it forbids: on a
# clean fixture every row is 0 and the lint passes; each injected violation
# turns exactly its row red. The env overrides (LINT_SRC_DIR, LINT_HEAD1_DIR,
# LINT_BASELINE, LINT_ALLOWLIST) keep this off the real tree and off git,
# so it runs in a few seconds.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0

# The ids L10 knows, in place of br's list: one with a digit, one all letters.
export BR_IDS_FILE="$WORK/br_ids.txt"
printf 'q7tzp2\njkwqzv\n' > "$BR_IDS_FILE"

write_clean() {
    rm -rf "$1"
    mkdir -p "$1/src" "$1/tests"
    printf 'fn ok() -> Int { 1 }\n' > "$1/src/cg_a.bl"
    # scripts/lint_import_dag.sh governs this file, so the fixture has to carry
    # it or its rule is never exercised. layout.bl and cname.bl are deliberately
    # absent: an empty stand-in for either would owe every producer L7 names.
    printf 'import ast.{NodeKind}\nimport parser.{node_kind}\nimport diagnostics.{Diag}\nimport std.str.{str_from_code_point}\n' > "$1/src/unparse.bl"
    : > "$1/tests/test_fixture.bl"
}

CLEAN="$WORK/clean"
write_clean "$CLEAN"
BASELINE="$WORK/baseline.txt"
ALLOW="$WORK/allow.txt"
printf 'cg_out\n' > "$ALLOW"

run_lint() {
    LINT_SRC_DIR="$1" LINT_HEAD1_DIR="$CLEAN" LINT_BASELINE="$BASELINE" LINT_ALLOWLIST="$ALLOW" \
        ./scripts/lint_codegen.sh "${2:-}"
}

# Baseline from the clean fixture: every row 0.
run_lint "$CLEAN" --update > /dev/null
if awk '$2 != 0 { bad = 1 } END { exit bad }' "$BASELINE"; then
    echo "ok   clean fixture: every row is 0"
else
    echo "FAIL clean fixture has a non-zero row:"; cat "$BASELINE"; fail=1
fi
if run_lint "$CLEAN" > "$WORK/clean.out" 2>&1; then
    echo "ok   clean fixture passes the gate"
else
    echo "FAIL clean fixture does not pass:"; cat "$WORK/clean.out"; fail=1
fi

# expect_red <row name> <file under src/> <content>
expect_red() {
    row="$1"; file="$2"; content="$3"
    dir="$WORK/case_$row"
    write_clean "$dir"
    printf '%s\n' "$content" > "$dir/src/$file"
    if run_lint "$dir" > "$dir.out" 2>&1; then
        echo "FAIL $row: lint passed with the violation present"; cat "$dir.out"; fail=1
    elif grep -qE "^L[0-9]+ +$row .*OVER" "$dir.out"; then
        echo "ok   $row goes red"
    else
        echo "FAIL $row: lint failed but not on this row:"; cat "$dir.out"; fail=1
    fi
}

expect_red ct_or_string_types  cg_b.bl 'fn k() -> Int { CT_INT }'
expect_red sentinel_answers    cg_b.bl 'let t = TYPE_UNKNOWN'
expect_red sentinel_answers    cg_b.bl 'let fwd = if th.forward_to >= 0 { th.forward_to } else { 0 }'
expect_red pub_let_mut_unlisted cg_b.bl 'pub let mut stray: Int = 0'
expect_red typename_compares   cg_b.bl 'if name == "Option" { 1 }'
expect_red no_infer            cg_b.bl 'fn infer_kind(x: Int) -> Int { x }'
expect_red layout_outside_layer cg_b.bl 'let s = "int64_t"'
# single_producer: the same producer defined in two files is a twin.
dir="$WORK/case_single_producer"
write_clean "$dir"
printf 'fn c_fn_decl_name(x: Int) -> Str { "" }\n' > "$dir/src/cg_b.bl"
printf 'fn c_fn_decl_name(x: Int) -> Str { "" }\n' >> "$dir/src/cg_a.bl"
if run_lint "$dir" > "$dir.out" 2>&1 || ! grep -qE '^L7 +single_producer .*OVER' "$dir.out"; then
    echo "FAIL single_producer: twin definition not caught:"; cat "$dir.out"; fail=1
else
    echo "ok   single_producer goes red (twin)"
fi
expect_red import_dag          cg_b.bl 'import codegen'
# import_dag also carries scripts/lint_import_dag.sh: layout.bl must import cname.
dir="$WORK/case_import_dag_shared"
write_clean "$dir"
printf 'import typecheck.{tc_x}\npub fn layout_of() -> Int { 1 }\n' > "$dir/src/layout.bl"
printf 'pub fn c_fn_decl_name() -> Str { "" }\n' > "$dir/src/cname.bl"
if run_lint "$dir" > "$dir.out" 2>&1 || ! grep -qE '^L8 +import_dag .*OVER' "$dir.out" || ! grep -q 'must import cname' "$dir.out"; then
    echo "FAIL import_dag: missing layout -> cname edge not caught:"; cat "$dir.out"; fail=1
else
    echo "ok   import_dag goes red through lint_import_dag.sh"
fi
# unparse.bl is held to an allowlist, so both a forbidden edge and an
# unlisted-but-harmless one must go red. std.io vs std.str proves the check
# reads the whole dotted path and not just its first segment.
check_unparse_import() {
    label="$1"; line="$2"
    dir="$WORK/case_unparse_$label"
    write_clean "$dir"
    printf '%s\n' "$line" >> "$dir/src/unparse.bl"
    if run_lint "$dir" > "$dir.out" 2>&1 || ! grep -qE '^L8 +import_dag .*OVER' "$dir.out"; then
        echo "FAIL unparse_import_$label: '$line' was not caught:"; cat "$dir.out"; fail=1
    else
        echo "ok   unparse_import_$label goes red"
    fi
}
check_unparse_import emitter 'import cg_expr.{x_lower}'
check_unparse_import driver  'import typecheck.{tc_tid_name}'
check_unparse_import stdlib  'import std.io'

long_fn=$(printf 'fn long() -> Int {\n'; for i in $(seq 1 80); do printf '    let v%d = %d\n' "$i" "$i"; done; printf '    1\n}')
expect_red fn_length           cg_b.bl "$long_fn"
expect_red br_ids_in_source    cg_b.bl '// tracked as br abc123'
expect_red br_ids_in_source    cg_b.bl '// q7tzp2: why this is here'
expect_red br_ids_in_source    cg_b.bl '// see bug jkwqzv for why'
expect_red br_ids_in_source    cg_b.bl 'let tag = "q7tzp2_run"'
expect_red br_ids_in_source    cg_b.bl '// audit TEST-JKWQZV-CARRIER'
# L12: a `_ =>` arm in a match over BuiltinLower, BuiltinHand, StdTraitMethod or a payload
# enum of a BuiltinHand variant goes red. The payload enums come from src/builtin_methods.bl, so the
# fixture carries one; a `_` arm in a match over any other enum stays clean.
write_hand_enums() {
    printf 'pub type BuiltinHand {\n    Wrapping(op: WrapOp)\n    Both(pair: Pair, op: WrapOp)\n    IeeeEq\n}\npub type WrapOp { Add  Sub  Mul }\npub type Pair { A  B }\n' > "$1/src/builtin_methods.bl"
}
check_hand_match() {
    label="$1"; want="$2"; content="$3"
    dir="$WORK/case_hand_match_$label"
    write_clean "$dir"
    write_hand_enums "$dir"
    printf '%s\n' "$content" > "$dir/src/cg_b.bl"
    run_lint "$dir" > "$dir.out" 2>&1
    if [ "$want" = red ] && grep -qE '^L12 +hand_match_wildcards .*OVER' "$dir.out"; then
        echo "ok   hand_match_wildcards goes red ($label)"
    elif [ "$want" = clean ] && grep -qE '^L12 +hand_match_wildcards +0 +0 +0 +0$' "$dir.out"; then
        echo "ok   hand_match_wildcards stays clean ($label)"
    else
        echo "FAIL hand_match_wildcards $label: want $want:"; cat "$dir.out"; fail=1
    fi
}
check_hand_match row_lower red 'fn f(row: R) -> Int {
    match row.lower {
        BuiltinLower.Runtime(sym) => 1
        _ => 2
    }
}'
check_hand_match hand_op red 'fn f(op: BuiltinHand) -> Int {
    match op {
        BuiltinHand.IeeeEq => 1
        _ => 2
    }
}'
check_hand_match payload_nested red 'fn f(op: BuiltinHand) -> Int {
    match op {
        BuiltinHand.Wrapping(w) => match w {
            WrapOp.Add => "{1}"
            _ => "}"
        }
        BuiltinHand.IeeeEq => 1
    }
}'
check_hand_match binder_arm red 'fn f(op: BuiltinHand) -> Int {
    match op {
        BuiltinHand.IeeeEq => 1
        other => 2
    }
}'
check_hand_match guarded_wildcard red 'fn f(w: WrapOp, b: Bool) -> Int {
    match w {
        WrapOp.Add => 1
        _ if b => 2
        WrapOp.Sub => 3
        WrapOp.Mul => 4
    }
}'
check_hand_match tuple_scrutinee red 'fn f(op: BuiltinHand, k: Int) -> Int {
    match (op, k) {
        (BuiltinHand.IeeeEq, 0) => 1
        (_, _) => 2
    }
}'
check_hand_match one_line red 'fn f(w: WrapOp) -> Int {
    match w { WrapOp.Add => 1  _ => 2 }
}'
check_hand_match two_field_payload red 'fn f(op: Pair) -> Int {
    match op {
        Pair.A => 1
        _ => 2
    }
}'
check_hand_match std_trait_method red 'fn f(id: StdTraitMethod) -> Int {
    match id {
        StdTraitMethod.Clone => 1
        _ => 2
    }
}'
check_hand_match bool_arms clean 'fn f(b: Bool, w: WrapOp) -> Int {
    match b {
        true => match w {
            WrapOp.Add => 1
            WrapOp.Sub => 2
            WrapOp.Mul => 3
        }
        false => 0
    }
}'
check_hand_match every_arm clean 'fn f(op: BuiltinHand) -> Int {
    match op {
        BuiltinHand.Wrapping(w) => match w {
            WrapOp.Add => 1
            WrapOp.Sub => 2
            WrapOp.Mul => 3
        }
        BuiltinHand.IeeeEq => match other {
            Other.A => 1
            _ => 2
        }
    }
}'
# L10 reads all of src/, not only the codegen layer.
expect_red br_ids_in_source    typecheck.bl '// jkwqzv: why this is here'
# A six-character word or hex token that is no id is not a hit.
dir="$WORK/case_br_ids_words"
write_clean "$dir"
printf '// the parser reads deadbe and cafe12 as a string\nlet tag = "string_run"\n' > "$dir/src/typecheck.bl"
if run_lint "$dir" > "$dir.out" 2>&1 && grep -qE '^L10 +br_ids_in_source +0 +0 +0 +0$' "$dir.out"; then
    echo "ok   br_ids_in_source ignores words and hex that are not ids"
else
    echo "FAIL br_ids_in_source counted a token that is not an id:"; cat "$dir.out"; fail=1
fi
# With no id list, the row still sees the prefixed shape and says what it misses.
dir="$WORK/case_br_ids_no_list"
write_clean "$dir"
printf '// tracked as br abc123\n' > "$dir/src/typecheck.bl"
if env -u BR_IDS_FILE BR_IDS_BR=no-such-br-command LINT_SRC_DIR="$dir" LINT_HEAD1_DIR="$CLEAN" LINT_BASELINE="$BASELINE" \
        LINT_ALLOWLIST="$ALLOW" ./scripts/lint_codegen.sh > "$dir.out" 2>&1 ||
        ! grep -qE '^L10 +br_ids_in_source .*OVER' "$dir.out" || ! grep -q 'misses a bare id' "$dir.out"; then
    echo "FAIL br_ids_in_source without an id list:"; cat "$dir.out"; fail=1
else
    echo "ok   br_ids_in_source without an id list warns and still sees the prefixed shape"
fi
# The id list holds br's ticket ids and its project ids; br may space its JSON.
fake_br="$WORK/fake_br"
cat > "$fake_br" <<'EOF'
#!/bin/sh
case "$1" in
list) echo '[{"id": "q7tzp2", "title": "a ticket"}]' ;;
project) printf 'jkwqzv  a-project  (1/1)  done\n' ;;
esac
EOF
chmod +x "$fake_br"
if [ "$(env -u BR_IDS_FILE BR_IDS_BR="$fake_br" ./scripts/br_ids.sh list | tr '\n' ' ')" = "jkwqzv q7tzp2 " ]; then
    echo "ok   br_ids.sh list gives ticket and project ids"
else
    echo "FAIL br_ids.sh list did not give both the ticket and the project id"; fail=1
fi
# br may print ids as `br-<id>`; the gates still match the bare id.
fake_br_pre="$WORK/fake_br_prefixed"
cat > "$fake_br_pre" <<'EOF2'
#!/bin/sh
case "$1" in
list) echo '[{"id": "br-q7tzp2", "title": "a ticket"}, {"id":"br-m4n8x1"}]' ;;
project) printf 'br-jkwqzv  a-project  (1/1)  done\n' ;;
esac
EOF2
chmod +x "$fake_br_pre"
if [ "$(env -u BR_IDS_FILE BR_IDS_BR="$fake_br_pre" ./scripts/br_ids.sh list | tr '\n' ' ')" = "jkwqzv m4n8x1 q7tzp2 " ]; then
    echo "ok   br_ids.sh list strips the br- prefix from ticket and project ids"
else
    echo "FAIL br_ids.sh list did not give bare ids from prefixed br output"; fail=1
fi
printf '// tracked as br-q7tzp2\n' > "$WORK/prefixed_token.txt"
printf 'q7tzp2\n' > "$WORK/prefixed_ids.txt"
if ./scripts/br_ids.sh scan "$WORK/prefixed_ids.txt" "$WORK/prefixed_token.txt" | grep -q ':q7tzp2$'; then
    echo "ok   br_ids.sh scan finds a br- prefixed id"
else
    echo "FAIL br_ids.sh scan missed a br- prefixed id"; fail=1
fi
: > "$WORK/empty_ids.txt"
if BR_IDS_FILE="$WORK/empty_ids.txt" ./scripts/br_ids.sh list > /dev/null 2>&1; then
    echo "FAIL br_ids.sh list took an empty BR_IDS_FILE as a list"; fail=1
else
    echo "ok   br_ids.sh list refuses an empty BR_IDS_FILE"
fi
expect_red untested_pub_fns    mono.bl 'pub fn mono_orphan() -> Int { 1 }'

# module_let_mut: eight allowlisted globals pass, a ninth is over the cap.
dir="$WORK/case_cap"
write_clean "$dir"
: > "$ALLOW"
for i in 1 2 3 4 5 6 7 8 9; do echo "g$i" >> "$ALLOW"; done
for i in 1 2 3 4 5 6 7 8; do echo "pub let mut g$i: Int = 0" >> "$dir/src/cg_b.bl"; done
if run_lint "$dir" > "$dir.out" 2>&1; then
    echo "ok   module_let_mut: eight allowlisted globals pass"
else
    echo "FAIL module_let_mut: eight allowlisted globals rejected:"; cat "$dir.out"; fail=1
fi
cp "$dir/src/cg_b.bl" "$WORK/eight_globals.bl"
echo "pub let mut g9: Int = 0" >> "$dir/src/cg_b.bl"
if run_lint "$dir" > "$dir.out" 2>&1 || ! grep -qE '^L3 +module_let_mut .*OVER' "$dir.out"; then
    echo "FAIL module_let_mut: ninth global not caught:"; cat "$dir.out"; fail=1
else
    echo "ok   module_let_mut goes red at nine"
fi
# A global need not be pub to be shared state, so a ninth that is not pub
# counts the same.
cp "$WORK/eight_globals.bl" "$dir/src/cg_b.bl"
echo "let mut g9: Int = 0" >> "$dir/src/cg_b.bl"
if run_lint "$dir" > "$dir.out" 2>&1 || ! grep -qE '^L3 +module_let_mut .*OVER' "$dir.out"; then
    echo "FAIL module_let_mut: a ninth global that is not pub not caught:"; cat "$dir.out"; fail=1
else
    echo "ok   module_let_mut counts a global that is not pub"
fi
# The allowlist names pub globals only; one that is not pub is held by the
# count row and never owes a line there.
dir="$WORK/case_unlisted_private"
write_clean "$dir"
echo "let mut private_state: Int = 0" >> "$dir/src/cg_b.bl"
if run_lint "$dir" > "$dir.out" 2>&1 && grep -qE '^L3 +pub_let_mut_unlisted +0 +0 +0 +0$' "$dir.out"; then
    echo "ok   pub_let_mut_unlisted ignores a global that is not pub"
else
    echo "FAIL pub_let_mut_unlisted counted a global that is not pub:"; cat "$dir.out"; fail=1
fi
printf 'cg_out\n' > "$ALLOW"

# Debt semantics: a row above its threshold in the baseline may stay flat
# (DEBT, pass) but may not rise above the previous commit (UP, fail).
dir="$WORK/case_debt"
write_clean "$dir"
printf '// br abc123\n' > "$dir/src/cg_b.bl"
LINT_SRC_DIR="$dir" LINT_HEAD1_DIR="$dir" LINT_BASELINE="$BASELINE" LINT_ALLOWLIST="$ALLOW" \
    ./scripts/lint_codegen.sh --update > /dev/null
if LINT_SRC_DIR="$dir" LINT_HEAD1_DIR="$dir" LINT_BASELINE="$BASELINE" LINT_ALLOWLIST="$ALLOW" \
    ./scripts/lint_codegen.sh > "$dir.out" 2>&1 && grep -qE '^L10 +br_ids_in_source .*DEBT' "$dir.out"; then
    echo "ok   flat debt passes and is marked DEBT"
else
    echo "FAIL flat debt:"; cat "$dir.out"; fail=1
fi
# Baseline with headroom (2) but the previous commit had 1: rising to 2 is UP.
printf 'br_ids_in_source 2\n' > "$BASELINE"
dir2="$WORK/case_up"
write_clean "$dir2"
printf '// br abc123\n// br def456\n' > "$dir2/src/cg_b.bl"
if LINT_SRC_DIR="$dir2" LINT_HEAD1_DIR="$dir" LINT_BASELINE="$BASELINE" LINT_ALLOWLIST="$ALLOW" \
    ./scripts/lint_codegen.sh > "$dir2.out" 2>&1 || ! grep -qE '^L10 +br_ids_in_source .*UP' "$dir2.out"; then
    echo "FAIL rise above previous commit not caught:"; cat "$dir2.out"; fail=1
else
    echo "ok   rise above the previous commit fails as UP"
fi

# Git-backed checks. Everything above bypasses git through LINT_HEAD1_DIR,
# so it never exercises materialize_ref or the new-row exemption that reads
# the lint script as it stood in the previous commit. Run a copy inside a
# throwaway repo so its own `cd "$(dirname "$0")/.."` lands there.
GITWORK="$WORK/gitrepo"
mkdir -p "$GITWORK/scripts" "$GITWORK/src" "$GITWORK/tests"
cp ./scripts/lint_codegen.sh ./scripts/br_ids.sh "$GITWORK/scripts/"
cp ./scripts/lint_pub_let_mut_allow.txt "$GITWORK/scripts/lint_pub_let_mut_allow.txt"
: > "$GITWORK/tests/test_fixture.bl"
printf '// br abc123\n' > "$GITWORK/src/cg_a.bl"
(
    cd "$GITWORK" || exit 1
    git init -q .
    git config user.email t@example.com
    git config user.name t
    git add -A && git commit -qm base
)
# Case 1: the previous commit has no lint script at all. Every row is new,
# so a row already in debt in the baseline written now must pass.
(cd "$GITWORK" && git rm -q --cached scripts/lint_codegen.sh && git commit -qm "no lint" && git add scripts/lint_codegen.sh)
(cd "$GITWORK" && ./scripts/lint_codegen.sh --update > /dev/null)
if (cd "$GITWORK" && ./scripts/lint_codegen.sh > "$WORK/git1.out" 2>&1) && grep -qE '^L10 +br_ids_in_source .*DEBT' "$WORK/git1.out"; then
    echo "ok   git: first commit with a lint script treats every row as new"
else
    echo "FAIL git: first commit with a lint script:"; cat "$WORK/git1.out"; fail=1
fi
(cd "$GITWORK" && git add -A && git commit -qm "lint lands")
# Case 2: the previous commit tracked the row at 1; rising to 2 with a
# baseline of 2 is UP against the previous commit.
printf '// br abc123\n// br def456\n' > "$GITWORK/src/cg_a.bl"
printf 'br_ids_in_source 2\n' > "$GITWORK/scripts/lint_codegen_baseline.txt"
if (cd "$GITWORK" && ./scripts/lint_codegen.sh > "$WORK/git2.out" 2>&1) || ! grep -qE '^L10 +br_ids_in_source .*UP' "$WORK/git2.out"; then
    echo "FAIL git: rise above a tracked previous-commit row not caught:"; cat "$WORK/git2.out"; fail=1
else
    echo "ok   git: rise above a tracked previous-commit row fails as UP"
fi
# Case 3: a row the previous commit's script did not have is exempt from UP.
(cd "$GITWORK" && git checkout -q -- src scripts && sed -i '/^L10 br_ids_in_source 0$/d' scripts/lint_codegen.sh && git add -A && git commit -qm "drop row")
cp ./scripts/lint_codegen.sh "$GITWORK/scripts/lint_codegen.sh"
printf '// br abc123\n// br def456\n' > "$GITWORK/src/cg_a.bl"
(cd "$GITWORK" && ./scripts/lint_codegen.sh --update > /dev/null)
if (cd "$GITWORK" && ./scripts/lint_codegen.sh > "$WORK/git3.out" 2>&1) && grep -qE '^L10 +br_ids_in_source .*DEBT' "$WORK/git3.out"; then
    echo "ok   git: a row new in this commit is exempt from the previous-commit rule"
else
    echo "FAIL git: new-row exemption:"; cat "$WORK/git3.out"; fail=1
fi

# The branch walk: every commit in main..HEAD against its parents. The tip
# compare alone cannot see a rise that a later commit on the branch paid back.
WALKWORK="$WORK/walkrepo"
mkdir -p "$WALKWORK/scripts" "$WALKWORK/src" "$WALKWORK/tests"
cp ./scripts/lint_codegen.sh ./scripts/br_ids.sh "$WALKWORK/scripts/"
cp ./scripts/lint_pub_let_mut_allow.txt "$WALKWORK/scripts/lint_pub_let_mut_allow.txt"
: > "$WALKWORK/tests/test_fixture.bl"
printf '// br abc123\n' > "$WALKWORK/src/cg_a.bl"
(
    cd "$WALKWORK" || exit 1
    git init -q -b main .
    git config user.email t@example.com
    git config user.name t
    ./scripts/lint_codegen.sh --update > /dev/null
    git add -A && git commit -qm base
    git checkout -q -b paid_back
    printf '// br def456\n' >> src/cg_a.bl
    git commit -qam "raise a debt row"
    printf '// br abc123\n' > src/cg_a.bl
    git commit -qam "pay it back"
)
if (cd "$WALKWORK" && ./scripts/lint_codegen.sh > "$WORK/walk1.out" 2>&1) || ! grep -qE 'raise a debt row: br_ids_in_source 1 -> 2$' "$WORK/walk1.out"; then
    echo "FAIL git: a mid-branch rise paid back by a later commit not caught:"; cat "$WORK/walk1.out"; fail=1
else
    echo "ok   git: a mid-branch rise in a debt row fails although the tip paid it back"
fi
# A row under its threshold may grow up to it on any commit.
(
    cd "$WALKWORK" || exit 1
    git checkout -q main
    git checkout -q -b under_threshold
    printf 'pub let mut em_indent: Int = 0\n' > src/cg_emit.bl
    git add -A && git commit -qm "grow a row under its threshold"
)
if (cd "$WALKWORK" && ./scripts/lint_codegen.sh > "$WORK/walk2.out" 2>&1) && grep -qE '^L3 +module_let_mut +8 +0 +0 +1$' "$WORK/walk2.out"; then
    echo "ok   git: a branch commit may grow a row up to its threshold"
else
    echo "FAIL git: growth under the threshold was failed by the branch walk:"; cat "$WORK/walk2.out"; fail=1
fi

if [ "$fail" -ne 0 ]; then
    echo "test_lint_codegen: FAIL"
    exit 1
fi
echo "test_lint_codegen: all checks pass"
