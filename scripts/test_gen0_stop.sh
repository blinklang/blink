#!/bin/bash
# Proves a stopped scripts/gen0.sh leaves no scratch dir and no git worktree, also
# when a second signal comes in the middle of its cleanup or a cleanup step fails. Runs
# an unmodified copy of the script in a throwaway repository, whose tag has a bootstrap
# that only waits.
set -u
cd "$(dirname "$0")/.."
unset BLINK_GEN0_TAG BLINK_GEN0_WORK

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0

R="$WORK/root"
mkdir -p "$R/scripts" "$R/bootstrap"
cp scripts/gen0.sh "$R/scripts/"
echo 'GEN0_TAG=gen0-selftest' > "$R/scripts/gen0_pin.sh"
echo 0.0.0 > "$R/VERSION"
printf '#!/bin/sh\n: > "$SELFTEST_MARK"\nexec sleep 30\n' > "$R/bootstrap/bootstrap.sh"
chmod +x "$R/bootstrap/bootstrap.sh"
(cd "$R" && git init -q -b main . && git add -A &&
    git -c user.email=t@t -c user.name=t commit -qm root && git tag gen0-selftest) || exit 2

# The git on this PATH sends gen0.sh's process group a second TERM, once, after the first.
mkdir "$WORK/again"
cat > "$WORK/again/git" <<EOF
#!/bin/bash
mv "$WORK/first_sent" "$WORK/second_sent" 2>/dev/null && kill -TERM 0
exec $(type -P git) "\$@"
EOF
# The git on this PATH prunes and then says that it failed.
mkdir "$WORK/prune_fails"
cat > "$WORK/prune_fails/git" <<EOF
#!/bin/bash
$(type -P git) "\$@" || exit
[ "\$1 \$2" != "worktree prune" ] || { : > "$WORK/prune_failed"; exit 1; }
EOF
chmod +x "$WORK/again/git" "$WORK/prune_fails/git"

for times in "one TERM" "a second TERM" "one TERM and a failed prune"; do
    case "$times" in
        "one TERM") path=$PATH seen="" ;;
        "a second TERM") path="$WORK/again:$PATH" seen="$WORK/second_sent" ;;
        *) path="$WORK/prune_fails:$PATH" seen="$WORK/prune_failed" ;;
    esac
    rm -rf "$WORK/tmp" "$WORK/mark" "$WORK/first_sent" "$WORK/second_sent" "$WORK/prune_failed"
    mkdir "$WORK/tmp"
    # Job control gives the job a process group of its own.
    set -m
    (cd "$R" && PATH="$path" TMPDIR="$WORK/tmp" SELFTEST_MARK="$WORK/mark" BLINK_GEN0_SEED="$(type -P true)" \
        exec ./scripts/gen0.sh) > "$WORK/out.log" 2>&1 &
    job=$!
    set +m
    for _ in $(seq 300); do
        [ -e "$WORK/mark" ] && break
        sleep 0.1
    done
    [ -e "$WORK/mark" ] || { echo "FAIL: $times: the bootstrap never ran"; fail=1; }
    : > "$WORK/first_sent"
    kill -TERM -- "-$job" 2>/dev/null
    wait "$job" 2>/dev/null
    rc=$?
    trees=$(git -C "$R" worktree list | wc -l)
    if [ "$rc" = 143 ] && { [ -z "$seen" ] || [ -e "$seen" ]; } && [ "$trees" -eq 1 ] && [ -z "$(ls -A "$WORK/tmp")" ]; then
        echo "PASS: $times leaves no scratch dir and no worktree"
    else
        echo "FAIL: $times: exit $rc, $trees worktrees, temp: $(ls -A "$WORK/tmp")"
        sed 's/^/    /' "$WORK/out.log"
        fail=1
    fi
    git -C "$R" worktree prune
done

if [ "$fail" -ne 0 ]; then
    echo "test_gen0_stop: FAILED"
    exit 1
fi
echo "test_gen0_stop: ok"
