#!/bin/bash
# The call-record gate of `task ci`: lowering builds a call from the callee kind,
# declaration and role typecheck recorded, not by reading the call's spelling
# again. The predicates below are that old reading. Each call of one in
# src/cg_call.bl or src/cg_expr.bl must be on the closed list in
# scripts/call_record_predicates_allow.txt: an agreement check (which compares
# the spelling with the record behind compiler_gates.agreement_checks), or a
# rung that still builds from the spelling, named in words. A new call of a
# predicate fails, and so does a list entry with no call left, so the list
# only shrinks as the rungs move to the record.
#
# A site is one call: (file, predicate, enclosing fn). An entry stands for one
# call, so a fn that calls a predicate twice needs two entries. A comment line
# and the predicate's own `fn` line are not sites. The scan is POSIX awk, as a
# CI runner's awk may be mawk.
#
#   scripts/check_call_record_predicates.sh
#     (env CALL_RECORD_ROOT, default the repo root; CALL_RECORD_ALLOW, default
#     scripts/call_record_predicates_allow.txt under the root)
#
# Exit 0 when the sites and the list agree, 1 when a site has no entry or an
# entry has no site (each printed), 2 when an input cannot be read.
set -u
cd "$(dirname "$0")/.."

ROOT="${CALL_RECORD_ROOT:-.}"
ALLOW="${CALL_RECORD_ALLOW:-$ROOT/scripts/call_record_predicates_allow.txt}"
FILES="src/cg_call.bl src/cg_expr.bl"
PREDICATES="cc_receiver_role is_builtin_namespace is_import_module_name is_intrinsic_method tc_names_a_type tc_names_a_trait cc_tid_declares_variant cc_trait_qualified_impl cc_nominal_method_decl tc_head_decl_tid_at cc_names_variant is_builtin_fn cc_head_runtime_ctor tc_qualified_carrier cc_is_conversion x_bare_variant_decl"

for f in $FILES; do
  if [ ! -f "$ROOT/$f" ]; then
    echo "check_call_record_predicates: cannot read $ROOT/$f" >&2
    exit 2
  fi
done
if [ ! -f "$ALLOW" ]; then
  echo "check_call_record_predicates: cannot read $ALLOW" >&2
  exit 2
fi

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

pat=$(echo "$PREDICATES" | tr ' ' '|')
for f in $FILES; do
  if ! awk -v F="$f" -v PAT="$pat" '
    /^[ \t]*(pub )?fn [a-z_0-9]+/ {
      fn = $0
      sub(/^[ \t]*(pub )?fn /, "", fn)
      sub(/[^a-z_0-9].*$/, "", fn)
    }
    /^[ \t]*\/\// { next }
    {
      line = " " $0
      while (match(line, "[^A-Za-z0-9_](" PAT ")\\(")) {
        name = substr(line, RSTART + 1, RLENGTH - 2)
        if ($0 !~ ("^[ \t]*(pub )?fn " name "\\(")) print F, name, fn, NR
        line = substr(line, RSTART + RLENGTH - 1)
      }
    }' "$ROOT/$f"; then
    echo "check_call_record_predicates: the scan of $ROOT/$f failed" >&2
    exit 2
  fi
done > "$WORK/sites"

# An entry: `<file> <predicate> <fn> | <the rung or check, in words>`. The
# reason runs to the end of the line and may itself hold a `|`.
grep -v '^[[:space:]]*\(#\|$\)' "$ALLOW" > "$WORK/entries"
bad_entry=$(awk '{
    bar = index($0, "|")
    if (bar == 0) { print; next }
    reason = substr($0, bar + 1)
    if (reason ~ /^[ \t]*$/ || split(substr($0, 1, bar - 1), k, " ") != 3) print
  }' "$WORK/entries")
if [ -n "$bad_entry" ]; then
  echo "check_call_record_predicates: an entry needs <file> <predicate> <fn> | <rung>:" >&2
  echo "$bad_entry" >&2
  exit 2
fi
awk '{ split(substr($0, 1, index($0, "|") - 1), k, " "); print k[1], k[2], k[3] }' "$WORK/entries" | LC_ALL=C sort > "$WORK/allowed"
awk '{ print $1, $2, $3 }' "$WORK/sites" | LC_ALL=C sort > "$WORK/found"

# Both lists keep repeats, so comm compares the number of calls per key too.
fail=0
LC_ALL=C comm -23 "$WORK/found" "$WORK/allowed" | LC_ALL=C sort -u | while read -r f p fn; do
  awk -v F="$f" -v P="$p" -v FN="$fn" '$1 == F && $2 == P && $3 == FN {
      print $1 ":" $4 ": " P " in " FN " reads the spelling, and no entry on the call-record list names this call"
    }' "$WORK/sites"
done > "$WORK/unlisted"
LC_ALL=C comm -13 "$WORK/found" "$WORK/allowed" | while read -r f p fn; do
  echo "$ALLOW: stale entry \`$f $p $fn\`: $fn has fewer calls of $p than the list names, so remove the entry"
done > "$WORK/stale"
if [ -s "$WORK/unlisted" ] || [ -s "$WORK/stale" ]; then
  cat "$WORK/unlisted" "$WORK/stale"
  fail=1
fi

if [ "$fail" -ne 0 ]; then
  echo "check_call_record_predicates: FAIL (build the call from the record, or name the rung in $ALLOW)"
  exit 1
fi
exit 0
