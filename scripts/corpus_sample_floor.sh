#!/bin/bash
# Print the pass floor a corpus sample list records on its `# floor: N` line.
#
# usage: scripts/corpus_sample_floor.sh [<list file>]
#
# One reader for the rule, so corpus_sample.sh and ci_impact.sh judge a list alike.
# Exit 2 when the file or the line is missing.
set -u

list="${1:-scripts/corpus_sample.txt}"
if [ ! -f "$list" ]; then
    echo "corpus-sample: no such list file: $list" >&2
    exit 2
fi
floor=$(sed -n 's/^# *floor: *\([0-9][0-9]*\).*/\1/p' "$list" | head -1)
if [ -z "$floor" ]; then
    echo "corpus-sample: $list records no '# floor: N' line" >&2
    exit 2
fi
echo "$floor"
