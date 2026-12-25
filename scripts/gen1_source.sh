#!/bin/bash
# The record that says which compiler source a gen1 binary holds, by content, so a test that
# needs a compiler built from the current source can take gen1 and not build one more.
#
#   begin            note the source; scripts/gen1.sh runs it before the build
#   record           write build/gen1/.source, unless the source was written since begin
#   proves <blink>   exit 0 only if the record of <blink> names its bytes and the source of
#                    this tree as they are now
#
# scripts/gen1.sh writes the record in both of its forms. No other build writes one, so an
# installed, a gen0 or a `task regen` blink is never proved. No step of a gate skips a build on
# this record. Every doubt means no proof, and BLINK_GEN1_SOURCE=0 proves nothing.
set -u -o pipefail

note=build/gen1_source.begin
if command -v sha256sum > /dev/null 2>&1; then SHA=(sha256sum); else SHA=(shasum -a 256); fi

# NUL-separated: every file under the three dirs, not only the .bl ones, as a build can read
# each of them, and the files that the sources embed from elsewhere. build/gc_unity.c is made
# from bootstrap/. -L, and src/../ for the embedded files: a corpus sandbox holds links to the
# dirs, and not each embedded file.
source_files() {
    [ -f src/cli.bl ] && [ -d lib ] && [ -d bootstrap ] || return 1
    find -L src lib bootstrap -type f -print0 &&
        cat src/*.bl | sed -n 's|^[^/]*#embed("\.\./\([^"]*\)").*|src/../\1|p' | sed '/\/build\/gc_unity\.c$/d' | tr '\n' '\0'
}

source_hash() { source_files | LC_ALL=C sort -zu | xargs -0 "${SHA[@]}" -- | "${SHA[@]}" | cut -d' ' -f1; }

file_hash() { "${SHA[@]}" < "$1" | cut -d' ' -f1; }

case "${1:-}" in
    begin)
        mkdir -p build
        rm -f "$note" "$note.key" build/gen1/.source
        # The file exists before the first hash, so a later write to any source is newer.
        : > "$note"
        source_hash > "$note.key" || rm -f "$note.key"
        exit 0
        ;;
    record)
        [ -s "$note.key" ] || exit 0
        now=$(source_hash) && bin=$(file_hash build/gen1/bin/blink) || exit 0
        # An edit that was taken back during the build leaves the hash as it was.
        written=$(source_files | xargs -0 sh -c 'n=$1; shift; find -L "$@" -newercm "$n" -print' sh "$note") || exit 0
        if [ -z "$written" ] && [ "$now" = "$(cat "$note.key")" ]; then
            printf '%s\n%s\n' "$now" "$bin" > build/gen1/.source.new && mv build/gen1/.source.new build/gen1/.source
        fi
        exit 0
        ;;
    proves)
        [ "${BLINK_GEN1_SOURCE:-}" != 0 ] || exit 1
        real=$(readlink -f "${2:?}") && [ -f "$real" ] || exit 1
        record="$(dirname "$(dirname "$real")")/.source"
        [ -f "$record" ] || exit 1
        now=$(source_hash) && bin=$(file_hash "$real") || exit 1
        [ "$(cat "$record")" = "$now
$bin" ]
        ;;
    *)
        echo "usage: gen1_source.sh begin|record|proves <blink>" >&2
        exit 2
        ;;
esac
