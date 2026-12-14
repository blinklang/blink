#!/bin/bash
# Proves scripts/check_llms_caps.sh passes a file at its cap, fails one byte
# over it, counts bytes and not characters, lists the sections largest first,
# and exits 2 (not 0) when a file is missing. Runs the script against a canned
# tree in a temp directory, so it never reads the real reference.
set -u
cd "$(dirname "$0")/.."
script="$PWD/scripts/check_llms_caps.sh"

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0

# fill FILE BYTES: a file of exactly BYTES bytes, a title line and "x" lines.
fill() {
    local file=$1 bytes=$2 head="# T"$'\n'
    printf '%s' "$head" > "$file"
    local need=$((bytes - ${#head}))
    if [ "$need" -gt 0 ]; then
        head -c "$need" /dev/zero | tr '\0' 'x' >> "$file"
    fi
}

reset() {
    rm -rf "$WORK/t"
    mkdir -p "$WORK/t"
    fill "$WORK/t/llms.md" 6144
    fill "$WORK/t/llms-full.md" 46000
    printf '# Topics\n\n## One\n\nsmall\n\n## Two\n\nsmall\n' > "$WORK/t/llms-topics.md"
}

# section_of_size BYTES: a topics file whose second section is BYTES bytes
# from its "## " to the byte before the next "## " (or the end of the file).
topics_with_section() {
    local bytes=$1 head="## Big"$'\n'
    {
        printf '# Topics\n\n## Small\n\nsmall\n\n'
        printf '%s' "$head"
        head -c "$((bytes - ${#head}))" /dev/zero | tr '\0' 'x'
    } > "$WORK/t/llms-topics.md"
}

# expect STATUS LABEL [TEXT...]: run the script, check its exit status and that
# each TEXT is in its output.
expect() {
    local want=$1 label=$2; shift 2
    local out status
    out=$(LLMS_CAPS_ROOT="$WORK/t" "$script" 2>&1)
    status=$?
    local ok=1
    [ "$status" -eq "$want" ] || ok=0
    local t
    for t in "$@"; do
        case "$out" in *"$t"*) ;; *) ok=0 ;; esac
    done
    if [ "$ok" -eq 1 ]; then
        echo "ok: $label"
    else
        echo "FAIL: $label (exit $status, want $want; texts: $*)"
        echo "$out" | sed 's/^/    /'
        fail=1
    fi
}

reset
expect 0 "every file at its cap passes" "llms-caps: ok"

reset; printf 'x' >> "$WORK/t/llms-full.md"
expect 1 "the core one byte over 46000 fails" "llms-full.md" "cap 46000" "46001 bytes" "llms-caps: FAIL"

reset; printf 'x' >> "$WORK/t/llms.md"
expect 1 "the index one byte over 6144 fails" "llms.md" "cap 6144" "6145 bytes" "llms-caps: FAIL"

reset; topics_with_section 12288
expect 0 "a topic section at 12288 bytes passes" "llms-caps: ok"

reset; topics_with_section 12289
expect 1 "a topic section one byte over 12288 fails" "llms-topics.md" "section \"Big\"" "cap 12288" "12289 bytes"

reset; topics_with_section 12289
expect 1 "a failure lists the sections, largest first" "bytes per section" "12289  Big"

# Two bytes per character: 6144 bytes is 3072 characters, so a count in
# characters would pass the file below.
reset
{ printf '# T\n'; for _ in $(seq 1 3070); do printf 'é'; done; printf 'x'; } > "$WORK/t/llms.md"
sz=$(wc -c < "$WORK/t/llms.md")
if [ "$sz" -eq 6145 ]; then
    expect 1 "bytes are counted, not characters" "6145 bytes"
else
    echo "FAIL: test fixture for multibyte text is $sz bytes, not 6145"; fail=1
fi

for f in llms.md llms-full.md llms-topics.md; do
    reset; rm "$WORK/t/$f"
    expect 2 "a missing $f is an error, not a pass" "cannot read $f"
done

[ "$fail" -eq 0 ] && echo "test_check_llms_caps: ok"
exit "$fail"
