#!/bin/bash
# Lint rows L1-L12 for the new codegen modules. Each row counts a construct
# that the codegen rewrite forbids (see docs/codegen-rewrite/harness.md for
# what each row means and how to add one). The scanned modules are only the
# new-codegen files:
#
#   src/layout.bl src/cname.bl src/mono.bl src/ir.bl src/cg.bl src/cg_*.bl
#
# src/cg.bl is named on its own: the `cg_*.bl` glob does not match it, and a
# driver outside the scope escapes every row.
#
# L12 also reads src/builtin_methods.bl for the payload enums of BuiltinHand.
#
# L7 and L10 read all of src/*.bl: a twin producer or a ticket id is as wrong
# outside the codegen layer as inside it.
#
# Files that do not exist yet contribute nothing. tests/ and docs/ are never
# scanned for violations; L11 reads tests/ only to find references.
#
# Gate rule, per row: now <= max(threshold, baseline), and a row above its
# threshold is also bound by now <= previous commit. A row above its
# threshold is DEBT: it may not grow and must reach the threshold before the
# release gate. A row at or under its threshold may grow up to the threshold
# and never past it. Every row is therefore a ratchet with a floor, and no
# commit can raise a row that is in debt.
#
#   scripts/lint_codegen.sh            gate
#   scripts/lint_codegen.sh --update   rewrite the baseline from the current counts
#   scripts/test_lint_codegen.sh       self-test: each row goes red on a fixture
#
# Previous-commit reference: HEAD when src/ or tests/ or scripts/ has
# uncommitted changes (the run precedes the commit that lands them), else
# HEAD~1. Override with LINT_HEAD1_REF.
#
# Every commit on the branch is also held to the previous-commit rule against
# its parents: in LINT_BASE_REF..HEAD (default main), no commit may raise a row
# in debt. A tip-only compare lets a mid-branch rise through when a later
# commit pays it back. A merge commit rises only when it passes every parent.
#
# Env overrides (used by scripts/test_lint_codegen.sh):
#   LINT_SRC_DIR    root standing in for the repo (has src/ and tests/). Default: .
#   LINT_BASELINE   baseline file. Default: scripts/lint_codegen_baseline.txt
#   LINT_ALLOWLIST  pub let mut allowlist. Default: scripts/lint_pub_let_mut_allow.txt
#   LINT_HEAD1_DIR  root standing in for the previous commit (bypasses git)
#   LINT_HEAD1_REF  git ref to materialize when LINT_HEAD1_DIR is unset
#   LINT_BASE_REF   the ref the branch walk starts from. Default: main. The walk
#                   is skipped when LINT_HEAD1_DIR is set
#   BR_IDS_FILE     the ids L10 looks for, one per line. Default: ask br
#                   through scripts/br_ids.sh
set -u
cd "$(dirname "$0")/.." || exit 2

update_flag="${1:-}"
now_root="${LINT_SRC_DIR:-.}"
baseline="${LINT_BASELINE:-scripts/lint_codegen_baseline.txt}"
allowlist="${LINT_ALLOWLIST:-scripts/lint_pub_let_mut_allow.txt}"

case "$now_root" in *[[:space:]]*)
    echo "lint_codegen: root '$now_root' contains whitespace; rerun from a path without spaces" >&2
    exit 2 ;;
esac

# Row name, threshold. Order is the report order.
ROWS="
L1 ct_or_string_types 0
L2 sentinel_answers 0
L3 module_let_mut 8
L3 pub_let_mut_unlisted 0
L4 typename_compares 0
L5 no_infer 0
L6 layout_outside_layer 0
L7 single_producer 0
L8 import_dag 0
L9 fn_length 0
L10 br_ids_in_source 0
L11 untested_pub_fns 0
L12 hand_match_wildcards 0
"

# The producers rule 7 names, with the file that must define each. A name
# defined twice anywhere in src/ is a twin; a name missing while its owner
# exists is an unported producer.
#
# The evidence-vector family (c_ev_*, c_effect_default_op_name,
# c_builtin_effect_slot) is listed together: the perform half and the handler
# half each spell the same words, so a name that loses its producer must be
# named here rather than re-spelled at the second reader.
#
# These are cname.bl's own spellings, not the pre-rewrite ones. Three old names
# have no successor and are gone for a reason: c_fn_name_in and c_type_c_name_in
# took an explicit mangling module, which cname.bl now derives unconditionally
# from node_source_module, and mangle_from_method folded into the qualified
# impl-method namer.
PRODUCERS="
c_fn_decl_name cname
c_global_name cname
c_type_decl_name cname
c_type_decl_tag cname
c_typedef_name cname
c_mono_fn_name cname
c_mono_type_c_name cname
c_poly_method_name cname
c_impl_method_name cname
c_impl_method_name_q cname
c_display_dispatch_name cname
c_derive_method_name cname
c_variant_discriminant cname
c_vtable_type_name cname
c_ev_type_name cname
c_ev_current cname
c_ev_param_name cname
c_ev_field_name cname
c_effect_default_op_name cname
c_builtin_effect_slot cname
c_kops_table_name cname
c_vtable_userdata_member cname
c_vtable_promoter_name cname
td_guard_name cname
c_mint_local cname
c_ensures_result_name cname
c_old_snapshot_name cname
c_tuple_member cname
c_type_of layout
carrier_tag_of layout
ensure_typedef_for layout
child_tid layout
tid_of_node layout
tid_of_binder layout
nominal_name_of layout
layout_of layout
"

# Files in scope under a root, as paths. Missing files are simply absent.
scope_files() {
    root="$1"
    for f in "$root"/src/layout.bl "$root"/src/cname.bl "$root"/src/mono.bl "$root"/src/ir.bl "$root"/src/cg.bl "$root"/src/cg_*.bl; do
        [ -f "$f" ] && echo "$f"
    done
}

# grep -nP over the scope files, printing file:line:text. Empty scope => no output.
scan() {
    pattern="$1"; shift
    [ $# -eq 0 ] && return 0
    grep -nHP -- "$pattern" "$@" 2>/dev/null || true
}

# compute_rows <root> <detail dir>: prints "name count" per row and writes
# the matching lines for each row to <detail dir>/<name>.txt.
compute_rows() {
    root="$1"
    det="$2"
    mkdir -p "$det"
    files=$(scope_files "$root")
    # shellcheck disable=SC2086
    set -- $files

    # L1: CT_* constants, type_from_name, the tp_* twin pool, sv_tp, ScopeVar.ctype/sname.
    scan '\bCT_[A-Z_]+\b|\btype_from_name(_tag)?\(|\btp_[a-z][a-z_0-9]*\(|\bsv_tp\(|\.(ctype|sname)\b' "$@" > "$det/ct_or_string_types.txt"

    # L2: a guessed answer where an ICE belongs: TYPE_UNKNOWN, the flat
    # fallback idiom (a field path too), and a tid coalesced onto a default.
    scan '\bTYPE_UNKNOWN\b|if ([a-z_][a-z_0-9.]*) >= 0 \{ \1 \} else|\b[a-z_0-9]*tid[a-z_0-9]*\s*\?\?\s' "$@" > "$det/sentinel_answers.txt"

    # L3: mutable module globals, pub or not: a global need not be pub to be
    # shared state. The allowlist names the pub ones, which other modules
    # reach; the count row holds the rest.
    scan '^(pub )?let mut [a-z_][a-z_0-9]*' "$@" > "$det/module_let_mut.txt"
    : > "$det/pub_let_mut_unlisted.txt"
    allowed=$(grep -vE '^[[:space:]]*(#|$)' "$allowlist" 2>/dev/null | awk '{print $1}')
    grep -P '^[^:]*:[0-9]+:pub let mut ' "$det/module_let_mut.txt" | while IFS= read -r line; do
        name=$(printf '%s' "$line" | sed -E 's/^.*pub let mut ([a-z_][a-z_0-9]*).*$/\1/')
        if ! printf '%s\n' "$allowed" | grep -qx -- "$name"; then
            echo "$line" >> "$det/pub_let_mut_unlisted.txt"
        fi
    done

    # L4: dispatch on a type's NAME as a string.
    scan '[=!]= "[A-Z][A-Za-z_0-9]*"|\btk_name\([^)]*\)\s*[=!]=|\.(starts_with|ends_with)\("(Option|Result|List|Map|Set|Tuple|Fn|Str|Int|Float|Bool|Bytes|Char)\b' "$@" > "$det/typename_compares.txt"

    # L5: a second inference engine.
    scan '\binfer_[a-z_0-9]+\(' "$@" > "$det/no_infer.txt"

    # L6: a C type spelling decided outside layout.bl (the record), cname.bl
    # (the C-symbol producer layout asks for every name) and cg_print.bl
    # (the printer), or a TyKind test inside the printer.
    : > "$det/layout_outside_layer.txt"
    for f in "$@"; do
        case "$f" in */layout.bl|*/cname.bl|*/cg_print.bl) continue ;; esac
        scan '"(int64_t|int32_t|uint8_t|uint64_t|double|float|void|char|bool|_Bool|blink_(str|list|map|set|bytes|closure|option|result|tuple|ev|kops|Option|Result|Tuple)[A-Za-z_0-9]*)\**"' "$f" >> "$det/layout_outside_layer.txt"
    done
    for f in "$@"; do
        case "$f" in */cg_print.bl) scan '\bTyKind\.|\btc_tid_kind\(|\btype_kind\(' "$f" >> "$det/layout_outside_layer.txt" ;; esac
    done

    # L7: one definition per producer across ALL of src/, and no pub fn of
    # cname.bl/layout.bl defined a second time elsewhere.
    : > "$det/single_producer.txt"
    printf '%s\n' "$PRODUCERS" | while read -r name owner; do
        [ -z "$name" ] && continue
        defs=$(grep -lP -- "^(pub )?fn $name\(" "$root"/src/*.bl 2>/dev/null | tr '\n' ' ')
        n=$(printf '%s' "$defs" | wc -w | tr -d ' ')
        if [ "$n" -gt 1 ]; then
            echo "$name: defined $n times: $defs" >> "$det/single_producer.txt"
        elif [ "$n" -eq 0 ] && [ -f "$root/src/$owner.bl" ]; then
            echo "$name: src/$owner.bl exists but does not define it" >> "$det/single_producer.txt"
        fi
    done
    for f in "$root"/src/cname.bl "$root"/src/layout.bl; do
        [ -f "$f" ] || continue
        grep -oP '^pub fn \K[a-z_][a-z_0-9]*' "$f" | while read -r name; do
            others=$(grep -lP -- "^(pub )?fn $name\(" "$root"/src/*.bl 2>/dev/null | grep -v "^$f\$" | tr '\n' ' ')
            [ -n "$others" ] && echo "$name: also defined in $others" >> "$det/single_producer.txt"
        done
    done

    # L8: import DAG. The layout/cname/unparse edges belong to
    # scripts/lint_import_dag.sh (and the printer's to
    # scripts/lint_print_imports.sh once it exists); their violation lines count
    # here. That script checks each module it governs on its own and says so when
    # one is absent, so nothing is gated on a module being present: a guard here
    # would skip every rule in the file for the want of one of them.
    : > "$det/import_dag.txt"
    for dag in scripts/lint_import_dag.sh scripts/lint_print_imports.sh; do
        [ -x "$dag" ] || continue
        LINT_SRC_DIR="$root/src" "./$dag" 2>/dev/null | grep -E 'must (not )?import' >> "$det/import_dag.txt" || true
    done
    for f in "$@"; do
        fb=$(basename "$f" .bl)
        imports=$(grep -oP '^import \K[a-z_][a-z_0-9]*' "$f" 2>/dev/null)
        for m in $imports; do
            bad=""
            case "$fb" in layout|cname) ;; *) case "$m" in codegen*|lowering) bad="old codegen module" ;; esac ;; esac
            case "$fb" in
                ir)     case "$m" in cg_*|mono|cg) bad="ir.bl imports only layout and below" ;; esac ;;
                mono)   case "$m" in cg_*|cg) bad="mono never imports an emitter" ;; esac ;;
                cg_print) case "$m" in typecheck|layout|mono|ast|parser|cname) bad="the printer may not reason about types" ;; esac ;;
                cg_*)   case "$m" in cg_emit) bad="only cg_print may import cg_emit" ;; esac ;;
            esac
            case "$fb" in cg_*) case "$m" in cg) bad="the driver is the top of the DAG" ;; esac ;; esac
            [ -n "$bad" ] && echo "$f: import $m ($bad)" >> "$det/import_dag.txt"
        done
    done

    # L9: functions over 80 lines (signature line to the closing brace at column 0).
    : > "$det/fn_length.txt"
    for f in "$@"; do
        awk -v file="$f" '
            /^(pub )?fn / { start = NR; sig = $0 }
            /^}/ { if (start && NR - start + 1 > 80) printf "%s:%d: %d lines: %s\n", file, start, NR - start + 1, sig; start = 0 }
        ' "$f" >> "$det/fn_length.txt"
    done

    # L10: a br ticket id anywhere in src/: any token br knows as an id, bare or
    # not, plus the prefixed shapes, which also catch an id br no longer lists.
    # The shape alone needs a digit, as most six-letter tokens are words.
    # shellcheck disable=SC2086
    {
        scan '\bbr [0-9a-z]{6}\b|\b(ticket|bug|task|issue|fixes|closes)[: ]+#?(?=[0-9a-z]{6}\b)(?=[a-z]*[0-9])[0-9a-z]{6}\b|#(?=[0-9a-z]{6}\b)(?=[a-z]*[0-9])[0-9a-z]{6}\b' "$root"/src/*.bl
        ./scripts/br_ids.sh scan "$br_ids" "$root"/src/*.bl
    } | awk -F: '!seen[$1 ":" $2]++' > "$det/br_ids_in_source.txt"

    # L11: every pub fn of the reading layer and mono must be named in some test.
    : > "$det/untested_pub_fns.txt"
    for f in "$root"/src/layout.bl "$root"/src/cname.bl "$root"/src/ir.bl "$root"/src/mono.bl; do
        [ -f "$f" ] || continue
        grep -oP '^pub fn \K[a-z_][a-z_0-9]*' "$f" | while read -r name; do
            if ! grep -qw -- "$name" "$root"/tests/test_*.bl 2>/dev/null; then
                echo "$f: pub fn $name has no test reference" >> "$det/untested_pub_fns.txt"
            fi
        done
    done

    # L12: a catch-all arm (`_`, a bare binder, or a tuple of them, with or without a guard)
    # in a match over how a built-in method call lowers: BuiltinLower, BuiltinHand, BuiltinRecv, the
    # payload enum of a BuiltinHand variant, or StdTraitMethod. Such a match must name every
    # arm, so a new row op or std trait method cannot fall into a catch-all and lower by its
    # name.
    hand_enums="BuiltinLower BuiltinHand BuiltinRecv StdTraitMethod"
    if [ -f "$root/src/builtin_methods.bl" ]; then
        hand_enums="$hand_enums $(awk '
            /^pub type BuiltinHand \{/ { inside = 1; next }
            inside && /^\}/ { inside = 0 }
            inside { while (match($0, /: *[A-Z][A-Za-z0-9_]*[,)]/)) { t = substr($0, RSTART, RLENGTH); gsub(/[: ),]/, "", t); print t; $0 = substr($0, RSTART + RLENGTH) } }
        ' "$root/src/builtin_methods.bl" | sort -u | tr '\n' ' ')"
    fi
    : > "$det/hand_match_wildcards.txt"
    for f in "$@"; do
        awk -v file="$f" -v enums="$hand_enums" '
            BEGIN { n = split(enums, e, " "); for (i = 1; i <= n; i++) if (e[i] != "") hand[e[i]] = 1 }
            # True when the text names a variant of a hand enum (`Enum.`).
            function names_hand(t,    h) {
                while (match(t, /[A-Z][A-Za-z0-9_]*\./)) {
                    h = substr(t, RSTART, RLENGTH - 1)
                    if ((RSTART == 1 || substr(t, RSTART - 1, 1) !~ /[A-Za-z0-9_.]/) && (h in hand)) return 1
                    t = substr(t, RSTART + RLENGTH)
                }
                return 0
            }
            # True when an arm pattern takes every value: `_`, a bare binder, or a tuple of
            # those, before an optional guard.
            function catch_all(pat) {
                sub(/[ \t]+if([ \t(].*)?$/, "", pat)
                gsub(/[ \t]/, "", pat)
                if (pat == "true" || pat == "false") return 0
                return pat ~ /^(_|[a-z][A-Za-z0-9_]*)$/ || pat ~ /^\((_|[a-z][A-Za-z0-9_]*)(,(_|[a-z][A-Za-z0-9_]*))*\)$/
            }
            {
                line = $0
                gsub(/\\./, "", line)
                gsub(/"[^"]*"/, "\"\"", line)
                gsub(/'"'"'[^'"'"']*'"'"'/, "0", line)
                sub(/\/\/.*$/, "", line)
                if (top > 0 && depth == fd[top]) {
                    arm = line
                    sub(/^[ \t]+/, "", arm)
                    if (index(arm, "=>") > 0) {
                        pat = substr(arm, 1, index(arm, "=>") - 1)
                        if (catch_all(pat)) wild[top] = FNR
                        if (names_hand(pat)) handm[top] = 1
                    }
                }
                # A match written on one line: its arms sit between the braces.
                if (match(line, /(^|[^A-Za-z0-9_])match [^{]*\{.*=>.*\}/)) {
                    body = substr(line, RSTART, RLENGTH)
                    sub(/^[^{]*\{/, "", body)
                    if (names_hand(body) && body ~ /(^|[ \t])(_|[a-z][A-Za-z0-9_]*)[ \t]*=>/) printf "%s:%d: catch-all arm in a match over a built-in row lowering (match at line %d)\n", file, FNR, FNR
                }
                opens = gsub(/\{/, "{", line)
                closes = gsub(/\}/, "}", line)
                depth += opens - closes
                while (top > 0 && depth < fd[top]) {
                    if (handm[top] && wild[top]) printf "%s:%d: catch-all arm in a match over a built-in row lowering (match at line %d)\n", file, wild[top], fl[top]
                    top--
                }
                if (line ~ /(^|[^A-Za-z0-9_])match [^{]*\{[ \t]*$/) {
                    top++; fd[top] = depth; fl[top] = FNR; wild[top] = 0; handm[top] = 0
                }
            }
        ' "$f" >> "$det/hand_match_wildcards.txt"
    done

    printf '%s\n' "$ROWS" | while read -r _id name _thr; do
        [ -z "$name" ] && continue
        n=$(grep -c . "$det/$name.txt" 2>/dev/null || true)
        echo "$name ${n:-0}"
    done
}

# A plain copy of src/, tests/ and scripts/ as they stood at a ref.
materialize_ref() {
    rm -rf "$2"
    mkdir -p "$2"
    git archive "$1" src tests scripts 2>/dev/null | tar -x -C "$2"
}

# Row names the lint_codegen.sh at $1 defined, space-separated, or a lone
# space when that commit had no lint script (every row new).
tracked_rows_at() {
    if script=$(git show "$1:scripts/lint_codegen.sh" 2>/dev/null); then
        printf ' %s' $(printf '%s\n' "$script" | sed -n 's/^L[0-9]* \([a-z_][a-z_0-9]*\) [0-9]*$/\1/p')
    else
        echo " "
    fi
}

# Writes $work/walk/<ref>.rows for each commit in $1..HEAD and each parent.
# Each ref's rows read only that ref's own copy, so they compute at once, and
# beside the current and previous-commit rows; one at a time, a branch of a
# few commits cost more than the rest of ci's first stage.
walk_rows() {
    walk="$work/walk"
    mkdir -p "$walk"
    jobs=$(./scripts/default_jobs.sh)
    running=0
    for r in $(git rev-list --parents "$1..HEAD" | awk 'NF > 1' | tr ' ' '\n' | sort -u); do
        (
            materialize_ref "$r" "$walk/$r"
            compute_rows "$walk/$r" "$walk/$r.det" > "$walk/$r.rows"
            rm -rf "$walk/$r" "$walk/$r.det"
        ) &
        running=$((running + 1))
        if [ "$running" -ge "$jobs" ]; then
            wait -n
            running=$((running - 1))
        fi
    done
    wait
}

# Prints one line per debt row a commit in $1..HEAD raised above its parents.
walk_branch() {
    walk="$work/walk"
    mkdir -p "$walk"
    git rev-list --reverse --parents "$1..HEAD" | while read -r c parents; do
        [ -n "$parents" ] || continue
        for r in $c $parents; do
            if [ ! -f "$walk/$r.rows" ]; then
                materialize_ref "$r" "$walk/$r"
                compute_rows "$walk/$r" "$walk/$r.det" > "$walk/$r.rows"
                rm -rf "$walk/$r" "$walk/$r.det"
            fi
        done
        tracked=""
        for p in $parents; do tracked="$tracked$(tracked_rows_at "$p")"; done
        subject=$(git log -1 --format='%h %s' "$c")
        while read -r _id name thr; do
            [ -z "$name" ] && continue
            case " $tracked " in *" $name "*) ;; *) continue ;; esac
            n=$(awk -v n="$name" '$1==n{print $2}' "$walk/$c.rows")
            before=0
            for p in $parents; do
                v=$(awk -v n="$name" '$1==n{print $2}' "$walk/$p.rows")
                [ "${v:-0}" -gt "$before" ] && before="$v"
            done
            if [ "${n:-0}" -gt "$thr" ] && [ "${n:-0}" -gt "$before" ]; then
                echo "$subject: $name $before -> $n"
            fi
        done <<ROWLIST
$ROWS
ROWLIST
    done
}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Asked once here, not per ref: the walk computes every ref's rows at once.
br_ids="$work/br_ids.txt"
if ! ./scripts/br_ids.sh list > "$br_ids"; then
    : > "$br_ids"
    echo "lint_codegen: warning: no ticket id list, so L10 sees only the prefixed shapes (\`br <id>\`) and misses a bare id" >&2
fi

base_ref="${LINT_BASE_REF:-main}"
walk_pid=""
if [ "$update_flag" != "--update" ] && [ -f "$baseline" ] && [ -z "${LINT_HEAD1_DIR:-}" ] &&
        git rev-parse --verify --quiet "${base_ref}^{commit}" >/dev/null 2>&1; then
    walk_rows "$base_ref" &
    walk_pid=$!
fi

rows_now=$(compute_rows "$now_root" "$work/now")

if [ "$update_flag" = "--update" ]; then
    printf '%s\n' "$rows_now" > "$baseline"
    echo "lint_codegen: baseline written"
    printf '%s\n' "$rows_now"
    exit 0
fi

[ -f "$baseline" ] || { echo "lint_codegen: no baseline; run scripts/lint_codegen.sh --update"; exit 1; }

if [ -z "$(git status --porcelain -- src tests scripts 2>/dev/null)" ]; then
    default_ref=HEAD~1
else
    default_ref=HEAD
fi
head1_ref="${LINT_HEAD1_REF:-$default_ref}"

head1_tracked=""
if [ -n "${LINT_HEAD1_DIR:-}" ]; then
    rows_head1=$(compute_rows "$LINT_HEAD1_DIR" "$work/head1")
elif git rev-parse --verify --quiet "${head1_ref}^{commit}" >/dev/null 2>&1; then
    materialize_ref "$head1_ref" "$work/head1_tree"
    rows_head1=$(compute_rows "$work/head1_tree" "$work/head1")
    # A row this script gained since that commit has no previous count; its
    # baseline, written in the same commit, is its first reference.
    # When that commit had no lint script at all, every row is new.
    if head1_script=$(git show "${head1_ref}:scripts/lint_codegen.sh" 2>/dev/null); then
        head1_tracked=$(printf '%s\n' "$head1_script" |
            sed -n 's/^L[0-9]* \([a-z_][a-z_0-9]*\) [0-9]*$/\1/p' | tr '\n' ' ')
    else
        head1_tracked=" "
    fi
else
    echo "lint_codegen: warning: '$head1_ref' does not resolve; skipping the previous-commit comparison" >&2
    rows_head1="$rows_now"
fi

fail=0
printf '%-4s %-22s %5s %8s %8s %8s\n' row metric thr baseline 'head~1' now
while read -r id name thr; do
    [ -z "$name" ] && continue
    now=$(printf '%s\n' "$rows_now" | awk -v n="$name" '$1==n{print $2}')
    base=$(awk -v n="$name" '$1==n{print $2}' "$baseline")
    [ -z "$base" ] && base=0
    h1=$(printf '%s\n' "$rows_head1" | awk -v n="$name" '$1==n{print $2}')
    [ -z "$h1" ] && h1=0
    if [ -n "$head1_tracked" ]; then
        case " $head1_tracked " in *" $name "*) ;; *) h1="$now" ;; esac
    fi
    limit="$thr"
    [ "$base" -gt "$limit" ] && limit="$base"
    mark=""
    [ "$now" -gt "$limit" ] && mark="$mark OVER(limit=$limit)"
    # Under the threshold a row may grow up to it; the previous-commit rule
    # only binds a row that is already in debt.
    [ "$now" -gt "$thr" ] && [ "$now" -gt "$h1" ] && mark="$mark UP(head~1)"
    [ -z "$mark" ] && [ "$now" -gt "$thr" ] && mark=" DEBT"
    printf '%-4s %-22s %5s %8s %8s %8s%s\n' "$id" "$name" "$thr" "$base" "$h1" "$now" "$mark"
    case "$mark" in
        *OVER*|*UP*)
            fail=1
            sed 's/^/       /' "$work/now/$name.txt"
            ;;
    esac
done <<EOF
$ROWS
EOF

if [ -z "${LINT_HEAD1_DIR:-}" ]; then
    if [ -n "$walk_pid" ]; then
        wait "$walk_pid"
        raised=$(walk_branch "$base_ref")
        if [ -n "$raised" ]; then
            echo "lint_codegen: a commit on this branch raised a row in debt above its parent, even if a later commit paid it back:"
            printf '%s\n' "$raised" | sed 's/^/       /'
            fail=1
        fi
    else
        echo "lint_codegen: warning: '$base_ref' does not resolve; skipping the branch walk" >&2
    fi
fi

if [ "$fail" -ne 0 ]; then
    echo "lint_codegen: FAIL. A row rose above its limit or above the previous commit. Remove the construct; the lint never gets an exception."
    exit 1
fi
echo "lint_codegen: ok"
