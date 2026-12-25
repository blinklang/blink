# Sourced by gen1.sh, which sets $gen0, $out, $archive_h and $archive_a: builds
# $out/bin/{blinkc,blink}, each from one C file, or exits.

# compile_src <source> <c output>; returns 1 when gen0 does not compile it.
compile_src() {
    src="$1"; cfile="$2"
    log="$out/$(basename "$cfile" .c).log"
    (unset BLINK_ROOT; "$gen0/blinkc" --link-archive "$archive_h" "$src" "$cfile") > "$log" 2>&1
    rc=$?
    errs=$(grep -c 'error\[' "$log" || true)
    if [ "$rc" -ne 0 ] || [ "$errs" -ne 0 ] || [ ! -s "$cfile" ]; then
        echo "gen1: FAIL gen0 does not compile $src (exit $rc, $errs error line(s)); see $log"
        grep -m5 'error\[' "$log" | sed 's/^/  /'
        return 1
    fi
    echo "gen1: ok gen0 compiles $src"
}
# The two compiles share nothing but their inputs, so they run side by side. Each
# PID is waited on by itself: a bare `wait` returns 0 and would hide a failure.
compile_src src/blinkc_main.bl "$out/blinkc.c" & blinkc_pid=$!
compile_src src/cli.bl "$out/cli.c" & cli_pid=$!
fail=0
wait "$blinkc_pid" || fail=1
wait "$cli_pid" || fail=1
[ "$fail" -eq 0 ] || exit 1

. scripts/link_opt.sh
# Each link takes all the jobs that scripts/lto_opt.sh allows one link. The two run at once,
# and the cgroup holds their CPU to the cap; splitting the count between them instead made gen1
# 1.7 s slower in ci, where the gate self-tests take a share of the same cores. Both links
# together peak at about 640 MiB.
# link_bin <binary> <c file>
link_bin() {
    if ! scripts/cc_unit.sh "$gen0/blinkc" cc $BLINK_GEN1_LINK_OPT $(scripts/lto_opt.sh) -I"$out/share/blink" -- "$out/$2" -- \
            -o "$out/bin/$1" "$archive_a" -lm -lgc -pthread -Wl,--gc-sections $BLINK_BUILD_ID_OPT > "$out/link-$1.log" 2>&1; then
        echo "gen1: FAIL cc could not link $out/bin/$1; see $out/link-$1.log"
        head -20 "$out/link-$1.log"
        exit 1
    fi
}
link_bin blinkc blinkc.c & blinkc_pid=$!
link_bin blink cli.c & cli_pid=$!
fail=0
wait "$blinkc_pid" || fail=1
wait "$cli_pid" || fail=1
[ "$fail" -eq 0 ] || exit 1
