#!/bin/bash
# The size gate of `task ci`: spec section 8.17 caps the files that `blink llms`
# prints. The core (llms-full.md) and the index (llms.md) have a cap each; each
# `## ` section of llms-topics.md has one. Agents read these files whole, so a
# file that grows past its cap costs every session, and nothing else stops it.
# No allowlist: move text to a topic, or cut it. Sizes are in bytes, not
# characters. A section runs from its `## ` line to the line before the next
# one, the same cut `blink llms --topic` makes.
set -u
export LC_ALL=C
here=$(cd "$(dirname "$0")" && pwd)
cd "${LLMS_CAPS_ROOT:-$here/..}" || exit 2

core_cap=46000
index_cap=6144
section_cap=12288

for f in llms.md llms-full.md llms-topics.md; do
    if [ ! -f "$f" ] || [ ! -r "$f" ]; then
        echo "llms-caps: cannot read $f" >&2
        exit 2
    fi
done

# sections FILE: "bytes<TAB>title" per `## ` section, in file order. The text
# before the first `## ` is the section "(head)".
sections() {
    awk '
        function flush() { if (title != "") print bytes "\t" title }
        BEGIN { title = "(head)"; bytes = 0 }
        /^## / { flush(); title = substr($0, 4); bytes = 0 }
        { bytes += length($0) + 1 }
        END {
            if (last_nl == 0) bytes -= 1
            flush()
        }
    ' last_nl="$(tail -c1 "$1" | wc -l)" "$1"
}

problems=0

list_sections() {
    echo "  bytes per section, largest first:"
    sections "$1" | sort -t"$(printf '\t')" -k1,1nr | awk -F'\t' '{ printf "    %7d  %s\n", $1, $2 }'
}

check_file() {
    local f=$1 cap=$2 size
    size=$(wc -c < "$f")
    if [ "$size" -gt "$cap" ]; then
        echo "llms-caps: $f is $size bytes, cap $cap ($((size - cap)) over)"
        list_sections "$f"
        problems=$((problems + 1))
    fi
}

check_file llms-full.md "$core_cap"
check_file llms.md "$index_cap"

over=$(sections llms-topics.md | awk -F'\t' -v cap="$section_cap" '$1 > cap')
if [ -n "$over" ]; then
    while IFS=$'\t' read -r bytes title; do
        echo "llms-caps: llms-topics.md section \"$title\" is $bytes bytes, cap $section_cap ($((bytes - section_cap)) over)"
        problems=$((problems + 1))
    done <<< "$over"
    list_sections llms-topics.md
fi

if [ "$problems" -gt 0 ]; then
    echo "llms-caps: FAIL $problems"
    exit 1
fi
echo "llms-caps: ok"
