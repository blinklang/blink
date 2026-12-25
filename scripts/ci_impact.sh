#!/bin/bash
# The mid-loop gate's corpus part: pick the corpus rows a branch's diff can reach and run
# only those. `task ci-impact` runs this beside the gate rows that always run. `task ci`
# stays the land gate.
#
#   scripts/ci_impact.sh [--plan] [--changed <list file>]
#
# --plan prints the selection and exits: no row runs. --changed names a file with one
# changed path per line, in place of git.
#
# Changed files: `git diff --name-only $BASE...HEAD` plus uncommitted and untracked files.
#
# What a changed path selects:
#   src/, bootstrap/, Taskfile.yml, scripts/ (but scripts/test_*.sh), a lib/ file that is
#   no .bl module, a prelude module, a path no rule here names
#                         fallback: the corpus sample + the always rows + the changed tests
#   lib/std or lib/pkg module (.bl)
#                         each tests/test_*.bl whose module closure holds it (as
#                         `blink __module-deps` prints it: the resolver the build uses), and
#                         each whose text names it (a program held in a string has no closure)
#   any lib/ change       also each test that reads a whole lib dir (its text names lib/std or
#                         lib/pkg as a dir, or lib/std/audits.toml): no closure shows that read
#   lib/ file that is no .bl module (a data file)
#                         fallback, and each test whose text names the path
#   no changed file       fallback: an empty diff is no proof that nothing is reached
#   tests/test_*.bl       that test
#   other tests/ file     each test whose text names its path
#   examples/             no row: check-clean builds each example, and it always runs
#   sections/, docs/, decisions/, *.md, .github/, .claude/, scripts/test_*.sh
#                         no corpus row
# The always rows are the three whole-library tests below; the Taskfile adds the gate rows.
# A row the fixed lists name (always, sample) that is missing, a sample under its floor, and a
# resolver that gives an embedded path, no lib/ file or an empty prelude are exit 2, not a
# smaller run.
#
# Env:
#   BASE               ref the diff starts from (default main)
#   CI_IMPACT_BLINK    compiler that prints the closures (default build/gen1/bin/blink)
#   CI_IMPACT_DIR      output dir (default build/ci-impact). The sweep runs in its corpus/
#                      dir, which `task ci` neither clears nor reads.
#   CI_IMPACT_JOBS     parallel __module-deps processes (default scripts/default_jobs.sh at 2G each)
# Exit: 0 pass, 1 a row failed, 2 the run cannot be trusted.
set -u
cd "$(dirname "$0")/.." || exit 2

plan_only=0
changed_file=""
while [ $# -gt 0 ]; do
    case "$1" in
        --plan) plan_only=1; shift ;;
        --changed)
            changed_file="${2:-}"
            [ -n "$changed_file" ] || { echo "ci-impact: --changed needs a file" >&2; exit 2; }
            shift 2 ;;
        *) echo "ci-impact: unknown argument $1" >&2; exit 2 ;;
    esac
done

base="${BASE:-main}"
blink="${CI_IMPACT_BLINK:-build/gen1/bin/blink}"
dir="${CI_IMPACT_DIR:-build/ci-impact}"
ALWAYS_ROWS=(
    tests/test_typecheck_every_std_type_is_clone.bl
    tests/test_no_std_archive_member_calls_a_kept_fn_or_a_blink_symbol_the_archive_lacks.bl
    tests/test_a_builtin_decl_names_its_table.bl
)

mkdir -p "$dir" || exit 2
tmp=$(mktemp -d "$dir/plan.XXXXXX") || exit 2
trap 'rm -rf "$tmp"' EXIT

# ---- the changed files
if [ -n "$changed_file" ]; then
    [ -f "$changed_file" ] || { echo "ci-impact: no such file: $changed_file" >&2; exit 2; }
    grep -v '^$' "$changed_file" | LC_ALL=C sort -u > "$tmp/changed"
else
    git rev-parse --verify --quiet "$base^{commit}" > /dev/null \
        || { echo "ci-impact: no such ref: $base (set BASE=<ref>)" >&2; exit 2; }
    git diff --name-only "$base...HEAD" > "$tmp/c1" || exit 2
    git diff --name-only HEAD > "$tmp/c2" || exit 2
    git ls-files --others --exclude-standard > "$tmp/c3" || exit 2
    cat "$tmp/c1" "$tmp/c2" "$tmp/c3" | grep -v '^$' | LC_ALL=C sort -u > "$tmp/changed"
fi

# ---- classify
: > "$tmp/fallback"; : > "$tmp/modules"; : > "$tmp/tests"; : > "$tmp/fixtures"
while IFS= read -r p; do
    case "$p" in
        src/*|bootstrap/*|Taskfile.yml) echo "$p" >> "$tmp/fallback" ;;
        scripts/test_*.sh) ;;
        scripts/*) echo "$p" >> "$tmp/fallback" ;;
        lib/std/*.bl|lib/pkg/*.bl) echo "$p" >> "$tmp/modules" ;;
        lib/*)
            echo "$p" >> "$tmp/fallback"
            # A data file (audits.toml) is read by name, so each test that names it runs.
            echo "$p" >> "$tmp/fixtures" ;;
        tests/test_*.bl)
            case "${p#tests/}" in
                */*) echo "$p" >> "$tmp/fixtures" ;;
                *) [ -f "$p" ] && echo "$p" >> "$tmp/tests" ;;
            esac ;;
        tests/*) echo "$p" >> "$tmp/fixtures" ;;
        examples/*|sections/*|docs/*|decisions/*|*.md|.github/*|.claude/*|.gitignore|.gitattributes) ;;
        *) echo "$p" >> "$tmp/fallback" ;;
    esac
done < "$tmp/changed"
grep "^lib/" "$tmp/changed" > "$tmp/libchanged" || true
# No changed file at all (work committed on the base branch, a wrong BASE) must not read as a
# diff that reaches nothing.
[ -s "$tmp/changed" ] || echo "no changed file against $base" >> "$tmp/fallback"

# ---- module users, by the compiler's own closures
: > "$tmp/closure"; : > "$tmp/prelude"
if [ -s "$tmp/modules" ]; then
    if [ ! -x "$blink" ]; then
        echo "ci-impact: no compiler at $blink (run 'task gen1' or set CI_IMPACT_BLINK)" >&2
        exit 2
    fi
    # A process peaks at about 0.6 GB, and the gate's other rows run beside these, so 2G
    # each holds them to about a third of the gate's memory cap.
    jobs="${CI_IMPACT_JOBS:-$(BLINK_GATE_WORKER_MEMORY="${BLINK_GATE_WORKER_MEMORY:-2G}" ./scripts/default_jobs.sh)}"
    mkdir -p "$tmp/deps"
    # One process per batch of files; each batch writes a file of its own, as parallel
    # batches must not interleave lines.
    # BLINK_ROOT would point the resolver at another tree's lib/.
    ls tests/test_*.bl examples/*.bl | xargs -n 150 -P "$jobs" \
        bash -c 'out=$(mktemp "$0/XXXXXX") && env -u BLINK_ROOT "$1" __module-deps "${@:2}" > "$out"' "$tmp/deps" "$blink" \
        || { echo "ci-impact: $blink __module-deps failed" >&2; exit 2; }
    cat "$tmp"/deps/* | sed 's#\t.*/lib/\(std\|pkg\)/#\tlib/\1/#' > "$tmp/closure"
    # A closure without a lib/ file, or with an embedded one, is no closure to select by.
    if grep -q '	<embedded:' "$tmp/closure"; then
        echo "ci-impact: the resolver reports an embedded module, not a lib/ path (build/gen1 lacks lib/?)" >&2
        exit 2
    fi
    if ! grep -q '	lib/' "$tmp/closure"; then
        echo "ci-impact: no closure holds a lib/ file: $blink __module-deps gives no usable answer" >&2
        exit 2
    fi
    # A program with no import loads the prelude, so each program's closure holds it.
    printf 'fn main() {\n}\n' > "$tmp/empty.bl"
    probe=$(env -u BLINK_ROOT "$blink" __module-deps "$tmp/empty.bl") \
        || { echo "ci-impact: the prelude probe failed" >&2; exit 2; }
    printf '%s\n' "$probe" | cut -f2 | sed 's#^.*/lib/\(std\|pkg\)/#lib/\1/#' | { grep '^lib/' || true; } \
        | LC_ALL=C sort -u > "$tmp/prelude"
    [ -s "$tmp/prelude" ] || { echo "ci-impact: the prelude probe names no module" >&2; exit 2; }
    # A prelude module is a user of every program, so it is a fallback and no module of its own.
    : > "$tmp/modules.kept"
    while IFS= read -r m; do
        if grep -qxF "$m" "$tmp/prelude"; then
            echo "prelude module $m" >> "$tmp/fallback"
        else
            echo "$m" >> "$tmp/modules.kept"
        fi
    done < "$tmp/modules"
    mv "$tmp/modules.kept" "$tmp/modules"
fi

dotted() { local m="${1#lib/}"; m="${m%.bl}"; echo "${m//\//.}"; }

# users <kind>: tests/test_*.bl rows for the changed modules under lib/<kind>/
users() {
    local kind="$1" mods=() pats=() m
    while IFS= read -r m; do
        mods+=("$m"); pats+=(-e "$(dotted "$m")" -e "$m")
    done < <(grep "^lib/$kind/" "$tmp/modules")
    [ ${#mods[@]} -gt 0 ] || return 0
    printf '%s\n' "${mods[@]}" > "$tmp/mods.$kind"
    # closure: the entries whose closure lists a changed module
    awk -F'\t' 'NR == FNR { want[$1] = 1; next } ($2 in want) { print $1 }' "$tmp/mods.$kind" "$tmp/closure" \
        | LC_ALL=C sort -u > "$tmp/u.closure.$kind"
    # text: a program held in a string, a path that a test reads
    grep -rlwF --include='test_*.bl' "${pats[@]}" tests/ 2>/dev/null | grep -E '^tests/[^/]+$' \
        | LC_ALL=C sort -u > "$tmp/u.text.$kind" || true
}
users std
users pkg

# fixtures: a test whose text names the changed path
if [ -s "$tmp/fixtures" ]; then
    pats=()
    while IFS= read -r p; do pats+=(-e "$p" -e "${p#tests/}"); done < "$tmp/fixtures"
    grep -rlF --include='test_*.bl' "${pats[@]}" tests/ 2>/dev/null | grep -E '^tests/[^/]+$' \
        | LC_ALL=C sort -u > "$tmp/u.fixtures" || true
fi

# ---- the rows, each file in the first group that names it
: > "$tmp/rows"
declare -A seen=()
group_lines=()
add_group() { # add_group <label> <detail> <file list> [strict]
    local label="$1" detail="$2" list="$3" strict="${4:-}" n=0 f
    : > "$tmp/g.$label"
    if [ -s "$list" ]; then
        while IFS= read -r f; do
            [ -n "${seen[$f]:-}" ] && continue
            if [ ! -f "$f" ]; then
                # A fixed list that names a missing file would shrink the run unseen.
                [ -z "$strict" ] || { echo "ci-impact: $label row is missing: $f" >&2; exit 2; }
                continue
            fi
            seen[$f]=1; echo "$f" >> "$tmp/g.$label"; echo "$f" >> "$tmp/rows"; n=$((n + 1))
        done < "$list"
    fi
    [ "$n" -gt 0 ] || [ -n "$detail" ] || return 0
    group_lines+=("$label|$n|$detail")
}
join_names() { # first 6 names of a file, ", " between
    local out="" n=0 total
    total=$(wc -l < "$1" | tr -d ' ')
    while IFS= read -r x; do
        n=$((n + 1)); [ "$n" -le 6 ] || break
        out="${out:+$out, }$(dotted "$x")"
    done < "$1"
    [ "$total" -le 6 ] || out="$out, +$((total - 6)) more"
    echo "$out"
}

add_group "changed tests" "" "$tmp/tests"
for kind in std pkg; do
    [ -s "$tmp/mods.$kind" ] || continue
    cat "$tmp/u.closure.$kind" "$tmp/u.text.$kind" | grep -E '^tests/[^/]+$' | LC_ALL=C sort -u > "$tmp/u.$kind"
    nclosure=$(grep -cE "^tests/[^/]+$" "$tmp/u.closure.$kind")
    # Entries that reach the module only through the compiler's own src/ modules, so a reader
    # sees why a run is large.
    awk -F"\t" '$2 ~ /^src\// { print $1 }' "$tmp/closure" | LC_ALL=C sort -u > "$tmp/u.src"
    nsrc=$(LC_ALL=C comm -12 "$tmp/u.closure.$kind" "$tmp/u.src" | grep -cE "^tests/[^/]+$")
    why="$nclosure by closure"
    [ "$nsrc" -gt 0 ] && why="$why, $nsrc through compiler modules"
    add_group "$kind users" "$(join_names "$tmp/mods.$kind"); $why" "$tmp/u.$kind"
done
[ -s "$tmp/u.fixtures" ] && add_group "fixture users" "$(wc -l < "$tmp/fixtures" | tr -d ' ') changed" "$tmp/u.fixtures"

# Tests that read a whole lib dir or a lib data file see any lib/ change, so a changed module
# selects them whatever its closure holds.
if [ -s "$tmp/libchanged" ]; then
    grep -lE 'lib/(std|pkg)("|/\{|/audits\.toml|/\*|/\$)' tests/test_*.bl 2>/dev/null \
        | LC_ALL=C sort -u > "$tmp/u.libdir" || true
    add_group "library readers" "tests that read a whole lib dir" "$tmp/u.libdir"
fi

fallback_reason=""
if [ -s "$tmp/fallback" ]; then
    fallback_reason=$(head -1 "$tmp/fallback")
    case "$fallback_reason" in
        prelude\ module*|no\ changed\ file*) ;;
        *) fallback_reason="compiler/runtime change: $fallback_reason" ;;
    esac
    grep -vE '^[[:space:]]*(#|$)' scripts/corpus_sample.txt > "$tmp/sample"
    sample_floor=$(./scripts/corpus_sample_floor.sh) || exit 2
    nsample=$(wc -l < "$tmp/sample" | tr -d ' ')
    if [ "$nsample" -lt "$sample_floor" ]; then
        echo "ci-impact: scripts/corpus_sample.txt lists $nsample rows, under its floor of $sample_floor" >&2
        exit 2
    fi
    add_group "sample" "corpus-sample" "$tmp/sample" strict
fi
printf '%s\n' "${ALWAYS_ROWS[@]}" > "$tmp/always"
add_group "always" "" "$tmp/always" strict

# ---- the plan
nrows=$(wc -l < "$tmp/rows" | tr -d ' ')
echo "ci-impact: $(wc -l < "$tmp/changed" | tr -d ' ') changed files against $base"
[ -n "$fallback_reason" ] && echo "ci-impact: fallback ($fallback_reason)"
for g in "${group_lines[@]}"; do
    IFS='|' read -r label n detail <<< "$g"
    echo "ci-impact: $label $n${detail:+ ($detail)}"
    if [ "$plan_only" -eq 1 ] && [ -s "$tmp/g.$label" ]; then sed 's/^/  /' "$tmp/g.$label"; fi
done
echo "ci-impact: corpus rows $nrows; gate rows: self-tests, ratchet, warning-gate, handle-op-decls, std-homes, check-clean, spec-examples, spec-refs, llms-caps, keyword-table, bytes-table, lint, stdlib registry"
[ "$plan_only" -eq 1 ] && exit 0

# ---- run the rows
cp "$tmp/rows" "$dir/rows.txt"
export BLINK_AGREEMENT_CHECKS="${BLINK_AGREEMENT_CHECKS:-1}"
CORPUS_DIR="$dir/corpus" CORPUS_OUT="$dir/corpus.json" ./scripts/corpus.sh --only "$dir/rows.txt" --no-lint
rc=$?
if [ "$rc" -ne 0 ] && [ "$rc" -ne 1 ]; then
    echo "ci-impact: FAIL the sweep itself failed (exit $rc)" >&2
    exit 2
fi
if [ "$rc" -eq 1 ]; then
    echo "ci-impact: FAIL $(jq -r '"\(.total - .passed) of \(.total)"' "$dir/corpus.json") corpus rows failed:"
    jq -r '.files[] | select(.status != "pass") | "  \(.status) \(.file): \(.first_error_line)"' "$dir/corpus.json"
    exit 1
fi
if [ -n "${sample_floor:-}" ]; then
    # The sample rows that ran must pass as many as the floor, as `task corpus-sample` holds them.
    sample_pass=$(jq -r '.files[] | select(.status == "pass") | .file' "$dir/corpus.json" | LC_ALL=C sort -u \
        | LC_ALL=C comm -12 - <(LC_ALL=C sort -u "$tmp/sample") | wc -l | tr -d ' ')
    if [ "$sample_pass" -lt "$sample_floor" ]; then
        echo "ci-impact: FAIL $sample_pass sample rows passed, the floor is $sample_floor"
        exit 1
    fi
fi
echo "ci-impact: corpus ok $(jq -r '"\(.passed)/\(.total) passed in \(.wall_seconds)s"' "$dir/corpus.json")"
