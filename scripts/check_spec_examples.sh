#!/bin/bash
# The spec-examples row of `task ci`: each ```blink block in sections/ must be
# what it says it is. Each block runs through gen1 `blink check --json` alone, as
# main.bl in an empty directory outside the tree, so no project file reaches it.
#
# Verdict of one block, by its form:
#   plain                 check accepts it
#   error example         a block that names an `error[X]` in a comment, X a name or
#                         a code, or says `intentional-error example` there. Each
#                         error it names must be reported, and no other error. So a
#                         parse error in the example cannot hide behind the error it
#                         shows, and an example that check accepts is red
#   ```blink fragment     statements, or names that the prose declares. It must
#                         have no lexer or parser error, as it is or as the body
#                         of a fn. Nothing else about it is judged
#   ```blink package=<d>  runs as src/main.bl of a copy of tests/spec_examples/<d>/,
#                         which holds its other modules or its audits.toml. Then
#                         it is judged as a plain block or an error example
#   ```blink pending      the spec leads the compiler: a rule that is not built yet.
#                         It must fail the rule above, and goes red once it
#                         passes, so the word comes off with the feature
# An ICE, a signal or the time limit is red for every form.
# An error[X] after `blink build:` (or `blink build on glibc:`) in a comment is one that
# only a build reports, so it is not an error that the block names here.
#
# The list, scripts/spec_examples_known_failures.txt, holds the blocks that failed
# when the row began, one per line: `<key> <stop>`. The key is the hash of the
# block's text with no fence indent and no info string, so an edit makes a new
# block, which must pass or carry a form above, and a form does not change the
# key. The stop is what the row accepts for it:
#   rejected        a block that check must accept, and check reports an error
#   accepted        an error example, and check reports no error
#   wrong-errors    an error example whose errors are not the ones it names
#   ICE <Name>: ..  that internal compiler error, and the reason after it
# Any other result of a listed block is red, a pass included: take its line off.
# A key that no block has is red too. scripts/check_list_shrink.sh makes a new line
# fail the gate.
#
# Does not cover:
#   - which errors a listed `rejected` block reports;
#   - the prose, and what a comment in a block says a value or a type is;
#   - run-time behaviour, and what `blink build` reports after check;
#   - which line reports an error, or how many times: an error example with two
#     sites for one code passes when one of them reports it;
#   - warnings, and flags other than the default;
#   - an error that `blink check` does not report today. A function-typed value
#     that check does not compare with its signature passes here;
#   - fences with another tag, and blocks outside sections/.
#
#   scripts/check_spec_examples.sh            judge the tree
#   scripts/check_spec_examples.sh --report   one line per block, for a reader:
#                                             <file>:<line> <key> <verdict> <errors>
#
# Env:
#   SPEC_EXAMPLES_BLINK   the compiler (default build/gen1/bin/blink)
#   SPEC_EXAMPLES_ROOT    the tree to judge (default this repo), for the self-test
#   SPEC_EXAMPLES_LIMIT   seconds for one block (default 20), for the self-test
#   SPEC_EXAMPLES_RESULT  a file for the green result line, so that a task that
#                         skips this row can still say what it last proved
#
# Exit 0 green, 1 red, 2 when the row cannot judge.
set -u
script_dir=$(cd "$(dirname "$0")" && pwd) || exit 2
root=$(cd "${SPEC_EXAMPLES_ROOT:-$script_dir/..}" && pwd) || exit 2
blink="${SPEC_EXAMPLES_BLINK:-$root/build/gen1/bin/blink}"
case "$blink" in /*) ;; *) blink="$root/$blink" ;; esac
list="$root/scripts/spec_examples_known_failures.txt"
report=0
[ "${1:-}" = --report ] && report=1
export LC_ALL=C
. "$script_dir/spec_md.sh"

stop() { echo "spec-examples: $*" >&2; exit 2; }
[ -x "$blink" ] || stop "no compiler at $blink (run 'task gen1')"
[ -f "$list" ] || stop "no known-failure list at $list"
command -v jq > /dev/null || stop "jq is not installed"
start=$(date +%s.%N)
work=$(mktemp -d)
cleanup() {
    # A second signal must not end the cleanup.
    trap '' HUP INT TERM
    rm -rf "$work"
}
trap cleanup EXIT

# A line with no known stop cannot say what the row accepts, and a key listed
# twice would let one removal leave it listed.
bad=$(awk '!/^[ \t]*(#|$)/ {
    if ($1 !~ /^[0-9a-f]+$/ || length($1) != 16) print "no key: " $0
    else if (seen[$1]++) print "listed twice: " $1
    else if ($2 == "ICE") { if ($3 !~ /^[A-Za-z0-9_]+:$/ || NF < 4) print "an ICE needs a name and a reason: " $0 }
    else if (NF != 2 || $2 !~ /^(rejected|accepted|wrong-errors)$/) print "no stop: " $0
}' "$list")
[ -z "$bad" ] || stop "malformed list $list:"$'\n'"$bad"
awk '!/^[ \t]*(#|$)/ { s = $2; if (s == "ICE") { s = "ICE " $3; sub(/:$/, "", s) } print $1 "\t" s }' "$list" > "$work/listed"

mkdir "$work/blocks" "$work/runs"
(cd "$root" && md_blink_blocks "$work/blocks" sections/*.md) > "$work/index" || stop "cannot read the blocks of $root/sections"
[ -s "$work/index" ] || stop "no blink block in $root/sections, so the row judged nothing"
(cd "$work/blocks" && find . -name '*.bl' -print0 | sort -z | xargs -0 sha256sum) |
    awk '{ print substr($2, 3, 5) "\t" substr($1, 1, 16) }' > "$work/keys"

bad=$(awk -F'\t' -v root="$root" '{
    n = split($4, w, " "); form = 0
    for (i = 1; i <= n; i++) {
        if (w[i] == "pending") continue
        else if (w[i] == "fragment") form++
        else if (w[i] ~ /^package=[A-Za-z0-9_-]+$/) {
            form++
            d = substr(w[i], 9)
            if (system("test -d \"" root "/tests/spec_examples/" d "\"")) print $2 ":" $3 ": no tests/spec_examples/" d "/"
        } else print $2 ":" $3 ": unknown word `" w[i] "` after ```blink"
    }
    if (form > 1) print $2 ":" $3 ": a block has one of fragment and package="
}' "$work/index")
if [ -n "$bad" ]; then
    sed 's/^/spec-examples: RED /' <<< "$bad"
    echo "spec-examples: FAIL"
    exit 1
fi

# The names and codes of the errors a lexer or a parser reports.
awk -F'|' '/^\| [A-Za-z]+ \| E[0-9]+ \|/ {
    category = $(NF - 2); gsub(/ /, "", category)
    if (category == "Lexer" || category == "Parser") { gsub(/ /, "", $2); print $2 }
}' "$root/ERROR_CATALOG.md" > "$work/syntax"
[ -s "$work/syntax" ] || stop "no lexer or parser error in ERROR_CATALOG.md"

# Runs one block. <dir>/rc is written last, so a run without it did not finish.
run_one() {
    IFS=$'\t' read -r id _ _ info <<< "$1"
    d="$SPEC_EX_WORK/runs/$id"
    entry=main.bl
    case " $info " in
        *" package="*)
            pkg=${info#*package=}; pkg=${pkg%% *}
            cp -r "$SPEC_EX_ROOT/tests/spec_examples/$pkg" "$d" && mkdir -p "$d/src" || return
            entry=src/main.bl
            ;;
        *) mkdir "$d" || return ;;
    esac
    cp "$SPEC_EX_WORK/blocks/$id.bl" "$d/$entry" || return
    check_in "$d" "$entry"
    case " $info " in
        *" fragment "*)
            mkdir "$d-fn" || return
            { echo 'fn fragment() {'; cat "$SPEC_EX_WORK/blocks/$id.bl"; echo '}'; } > "$d-fn/main.bl"
            check_in "$d-fn" main.bl
            ;;
    esac
}
check_in() {
    cd "$1" || return
    "$SPEC_EX_CAPPED" --child --timeout "$SPEC_EX_LIMIT" "$SPEC_EX_BLINK" check --json "$2" > .out 2> .diag
    echo $? > .rc
}
export -f run_one check_in
export SPEC_EX_WORK="$work" SPEC_EX_ROOT="$root" SPEC_EX_BLINK="$blink" SPEC_EX_CAPPED="$script_dir/capped.sh"
export SPEC_EX_LIMIT="${SPEC_EXAMPLES_LIMIT:-20}"
# The row judges the compiler's own defaults, not a mode a caller set.
for v in $(compgen -e | grep '^BLINK_' | grep -vE '^BLINK_(CHILD|GATE)_'); do unset "$v"; done
export BLINK_JOBS=1 GC_MARKERS="${GC_MARKERS:-1}"
workers=$("$script_dir/default_jobs.sh") || exit 2

# As in scripts/check_clean.sh: each child has its cwd under $work.
stop_sweep() {
    # A second signal must not end this before the workers are dead.
    trap '' HUP INT TERM
    for _ in 1 2 3 4 5; do
        pids=$(find /proc/[0-9]*/cwd -maxdepth 0 \( -lname "$work" -o -lname "$work/*" \) 2>/dev/null | awk -F/ '{ print $3 }')
        [ -n "$pids" ] || break
        kill -KILL $pids 2>/dev/null
    done
    cleanup
    exit "$1"
}
trap 'stop_sweep 130' INT
trap 'stop_sweep 143' TERM
(cd "$work" && exec xargs -d '\n' -P "$workers" -n 8 bash -c 'for l; do (run_one "$l"); done' _) < "$work/index" &
wait $!

# <run>\tE|I\t<name>\t<code> per error or ICE, then <run>\trc\t<exit status>.
(
    cd "$work/runs" || exit
    find . -name .diag -print0 | xargs -0 jq -rR '
        (fromjson? // empty) | select(.severity == "error" or .severity == "ice")
        | [(input_filename | ltrimstr("./") | rtrimstr("/.diag")), (if .severity == "ice" then "I" else "E" end), .name, .code] | @tsv'
    find . -name .rc -print0 | xargs -0 awk '{ f = FILENAME; sub(/^\.\//, "", f); sub(/\/\.rc$/, "", f); print f "\trc\t" $1 }'
) > "$work/diags"

# The error names and codes a block's comments give, and its marker.
find "$work/blocks" -name '*.bl' -print0 | xargs -0 awk '
    { id = FILENAME; sub(/.*\//, "", id); sub(/\.bl$/, "", id) }
    !match($0, /\/\//) { next }
    {
        s = substr($0, RSTART)
        if (s ~ /intentional-error example/) print id "\tmarked"
        sub(/blink build[^:]*:.*/, "", s)
        while (match(s, /error\[[A-Za-z0-9_]+\]/)) {
            print id "\tnames\t" substr(s, RSTART + 6, RLENGTH - 7)
            s = substr(s, RSTART + RLENGTH)
        }
    }' > "$work/says"

# One line per block: <n> <file>:<line> <key> <verdict> <detail>, where <verdict>
# is pass, rejected, accepted, wrong-errors, `ICE <Name>`, abnormal or unrun, with
# `pending ` before it on a pending block.
awk -F'\t' -v OFS='\t' -v work="$work" '
    function uniq(s, x) { return index(" " s " ", " " x " ") ? s : (s == "" ? x : s " " x) }
    # The errors of a run that are syntax errors.
    function syntax_of(run,   n, i, w, r) {
        n = split(errs[run], w, " ")
        for (i = 1; i <= n; i++) if (w[i] in syn) r = uniq(r, w[i])
        return r
    }
    function abnormal(run) {
        if (!(run in rc)) return "unrun"
        if (rc[run] == 101 && run in ice) return "ICE " ice[run]
        if (rc[run] > 1) return "abnormal"
        # Exit 1 must come with an error, and exit 0 with none.
        if ((rc[run] == 1) != (errs[run] != "")) return "abnormal"
        return ""
    }
    FILENAME == work "/syntax" { syn[$1]; next }
    FILENAME == work "/keys" { key[$1] = $2; next }
    FILENAME == work "/diags" {
        if ($2 == "rc") rc[$1] = $3
        else if ($2 == "I") { if (!($1 in ice)) ice[$1] = $3 }
        else { errs[$1] = uniq(errs[$1], $3); code[$3] = $4 }
        next
    }
    FILENAME == work "/says" {
        if ($2 == "marked") marked[$1]; else names[$1] = uniq(names[$1], $3)
        next
    }
    {
        id = $1; info = " " $4 " "
        v = abnormal(id); detail = "exit " rc[id] (errs[id] == "" ? "" : ": " errs[id])
        if (v == "" && info ~ / fragment /) {
            v = abnormal(id "-fn")
            if (v == "") {
                a = syntax_of(id); b = syntax_of(id "-fn")
                v = (a == "" || b == "") ? "pass" : "rejected"
                detail = "in a fn: " b
            } else detail = "in a fn: exit " rc[id "-fn"]
        } else if (v == "" && (id in marked || id in names)) {
            n = split(names[id], want, " "); miss = ""; left = " " errs[id] " "
            m = split(errs[id], got, " ")
            for (i = 1; i <= n; i++) {
                hit = 0
                for (j = 1; j <= m; j++) if (want[i] == got[j] || want[i] == code[got[j]]) { hit = 1; sub(" " got[j] " ", " ", left) }
                if (!hit) miss = uniq(miss, want[i])
            }
            gsub(/^ +| +$/, "", left)
            if (n == 0) { v = "wrong-errors"; detail = "the marker is there, but no error[X]" }
            else if (errs[id] == "") { v = "accepted"; detail = "check passes, not reported: " miss }
            else if (miss == "" && left == "") v = "pass"
            else { v = "wrong-errors"; detail = "not reported: " (miss == "" ? "none" : miss) "; not named: " (left == "" ? "none" : left) }
        } else if (v == "") {
            v = errs[id] == "" ? "pass" : "rejected"
        }
        if (info ~ / pending /) v = "pending " v
        print id, $2 ":" $3, key[id], v, detail
    }
' "$work/syntax" "$work/keys" "$work/diags" "$work/says" "$work/index" > "$work/verdicts"

[ "$(wc -l < "$work/verdicts")" = "$(wc -l < "$work/index")" ] || stop "a block has no verdict"
if cut -f4 "$work/verdicts" | grep -q 'unrun$'; then
    stop "these blocks did not run:"$'\n'"$(awk -F'\t' '$4 ~ /unrun$/ { print "  " $2 }' "$work/verdicts")"
fi
if [ "$report" = 1 ]; then
    cut -f2- "$work/verdicts"
    exit 0
fi

awk -F'\t' -v work="$work" -v limit="$SPEC_EX_LIMIT" '
    function red(s) { print "spec-examples: RED " s; fail = 1 }
    FILENAME == work "/listed" { want[$1] = $2; next }
    {
        total++
        at = $2; k = $3; v = $4; detail = $5
        here[k]
        pending = sub(/^pending /, "", v)
        if (pending) {
            if (k in want) red(at " " k ": a pending block is on the list; take its line off")
            if (v == "pass") red(at " " k ": pending, but it passes now; take the word off the fence")
            else if (v ~ /^(ICE |abnormal)/) red(at " " k ": " v ": " detail)
            else npending++
        } else if (k in want) {
            if (v == want[k]) known++
            else if (v == "pass") red(at " " k ": on the list, but it passes now; take its line off")
            else red(at " " k ": on the list as " want[k] ", but now " v ": " detail)
        } else if (v == "pass") pass++
        else if (v == "abnormal") red(at " " k ": the check did not run clean (limit " limit "s): " detail)
        else red(at " " k ": " v ": " detail)
    }
    END {
        for (k in want) if (!(k in here)) red(k ": on the list, but no block has this text; take its line off")
        printf "%d %d blocks: %d pass, %d listed, %d pending\n", fail, total, pass, known, npending > (work "/summary")
    }
' "$work/listed" "$work/verdicts" | sort
read -r fail summary < "$work/summary" || exit 2
summary="$summary; $(printf '%.1f' "$(echo "$(date +%s.%N) - $start" | bc)")s"
if [ "$fail" != 0 ]; then
    cat <<'HELP'
spec-examples: to fix a new block: make it pass, or mark what it is. An example of
  an error names each error[X] in a comment, and gives no other. After ```blink,
  `fragment` is text that cannot stand alone, `package=<dir>` gives it other files,
  and `pending` is a rule that the compiler does not have yet.
HELP
    echo "spec-examples: FAIL ($summary)"
    exit 1
fi
echo "spec-examples: ok ($summary)"
[ -z "${SPEC_EXAMPLES_RESULT:-}" ] || echo "spec-examples: ok ($summary)" > "$SPEC_EXAMPLES_RESULT"
