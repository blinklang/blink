# Sourced by gen1.sh, which sets $gen0 and $out: builds $out/bin/{blinkc,blink} with gen0's
# `blink build`, or exits.

# Outside $out, which gen1.sh removes: `blink build` keeps the record of its last emit
# beside its output, and takes an unchanged module's C from it.
units=build/gen1-units
mkdir -p "$units"

# build_bin <binary> <source>
build_bin() {
    log="$out/$1.log"
    rm -f "$units/$1"
    (unset BLINK_ROOT; BLINK_JOBS="${BLINK_JOBS:-$(./scripts/default_jobs.sh)}" "$gen0/blink" build "$2" -o "$units/$1") > "$log" 2>&1
    rc=$?
    errs=$(grep -c 'error\[' "$log" || true)
    if [ "$rc" -ne 0 ] || [ "$errs" -ne 0 ] || [ ! -x "$units/$1" ]; then
        echo "gen1: FAIL gen0 does not build $2 (exit $rc, $errs error line(s)); see $log"
        grep -m5 'error\[' "$log" | sed 's/^/  /'
        return 1
    fi
    cp "$units/$1" "$out/bin/$1" || return 1
    echo "gen1: ok gen0 builds $2"
}
# Each PID is waited on by itself: a bare `wait` returns 0 and would hide a failure.
build_bin blinkc src/blinkc_main.bl & blinkc_pid=$!
build_bin blink src/cli.bl & cli_pid=$!
fail=0
wait "$blinkc_pid" || fail=1
wait "$cli_pid" || fail=1
[ "$fail" -eq 0 ] || exit 1
