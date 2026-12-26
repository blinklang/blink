#!/bin/bash
# Proves that Task never skips a heavy step of ci-release: a second run on the same
# tree does the work again, and so does a run after one that was killed. Task records
# the inputs of a task before its first command, so a `sources:` list on such a step
# makes a killed run read as a pass, as does an input that the list leaves out.
# Runs the real Taskfile in a throwaway repo where the compiler, cc and the test
# runner are stubs that log each call.
set -u
cd "$(dirname "$0")/.."

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fail=0
bad() { echo "test_release_steps_run: FAIL $*"; sed 's/^/    /' "$WORK/log" | tail -20; fail=1; }

R="$WORK/repo"
mkdir -p "$R/scripts" "$R/bootstrap" "$R/build/std" "$R/src" "$WORK/bin"
export MARKS="$WORK/marks"

# The leaf tasks that need a real compiler or another tool only log their name here. They keep
# each other key, so a `sources:` list on one of them still counts.
awk '
    /^  [^ #]/ { leaf = 0; cut = 0 }
    leaf && /^    [^ #]/ { cut = /^    (cmds|deps):/ }
    !cut { print }
    /^  (__test-installed|__fmt-goldens|check-stdlib-registry):$/ {
        leaf = 1
        name = $1
        gsub(/[_:]/, "", name)
        print "    cmds: [\"echo " name " >> $MARKS\"]"
    }
' Taskfile.yml > "$R/Taskfile.yml"

for s in scripts/*.sh; do printf '#!/bin/sh\nexit 0\n' > "$R/$s"; done
# The steps source this one, so a stub that exits would end them.
cp scripts/link_opt.sh "$R/scripts/"
# Each gate runs its command through this one, so a stub that exits would skip the gate.
cp scripts/zig_gate_cache.sh "$R/scripts/"
printf '#!/bin/sh\necho 2\n' | tee "$R/scripts/default_jobs.sh" > "$R/scripts/inner_jobs.sh"
printf '#!/bin/bash\nshift 2\nBLINK_GATE_SCOPE=fake exec "$@"\n' > "$R/scripts/capped.sh"
printf '#!/bin/sh\necho corpus >> "$MARKS"\n' > "$R/scripts/corpus.sh"
printf '#!/bin/sh\necho corpus-check >> "$MARKS"\n' > "$R/scripts/corpus_per_module_check.sh"
# KILL_RUN: end the whole run here, as a lost machine or an OOM kill does.
cat > "$R/scripts/blink_test_capped.sh" <<'SH'
#!/bin/bash
echo blink-test >> "$MARKS"
[ -z "${KILL_RUN:-}" ] || { kill -KILL -- -"$(ps -o pgid= $$ | tr -d ' ')"; sleep 5; }
SH
cat > "$R/build/blink" <<'SH'
#!/bin/bash
case "$1" in
    __emit-per-module) echo per-module >> "$MARKS"; echo c > "$3/a.c"; echo h > "$3/a.h" ;;
    __compiler-id) echo smoke >> "$MARKS"; echo buildid:0 ;;
    *) echo "ok: stub" ;;
esac
SH
printf '#!/bin/sh\nexit 0\n' > "$R/build/blinkc"
# The C compiler: the output is the stub compiler.
cat > "$R/scripts/cc_unit.sh" <<'SH'
#!/bin/bash
while [ $# -gt 0 ]; do [ "$1" = -o ] && cp build/blink "$2"; shift; done
exit 0
SH
printf '#!/bin/sh\nexit 0\n' > "$WORK/bin/zig"
# MARK_BUILD: log a build too. KILL_BUILD: end the whole run in that build.
cat > "$R/scripts/stub_build.sh" <<'SH'
#!/bin/bash
[ -z "${MARK_BUILD:-}" ] || echo "$1" >> "$MARKS"
[ "${KILL_BUILD:-}" != "$1" ] || { kill -KILL -- -"$(ps -o pgid= $$ | tr -d ' ')"; sleep 5; }
SH
printf '#!/bin/sh\nscripts/stub_build.sh bootstrap\necho "Bootstrap verified"\n' > "$R/bootstrap/bootstrap.sh"
printf '#!/bin/sh\nscripts/stub_build.sh build-cli\n' > "$R/scripts/stage_tls_engine.sh"
echo a > "$R/build/std/libblink_std.a"
ln -s std/libblink_std.a "$R/build/libblink_std.a"
echo 0.0.0 > "$R/VERSION"
echo a > "$R/src/cli.bl"
chmod +x "$R"/scripts/*.sh "$R/bootstrap/bootstrap.sh" "$R/build/blink" "$R/build/blinkc" "$WORK/bin/zig"
git -C "$R" init -q

# Every task that ci-release reaches, read from the Taskfile, so a new step is covered.
# Prints each one that has a `sources:` or `status:` list, and each call that it cannot read;
# "reached <n>" comes last.
steps_with_a_list() {
    awk '
        function report() { unread[t] = unread[t] "unread:" t ":" $0 "\n" }
        /^  [^ #][^ ]*:$/ { t = $1; sub(/:$/, "", t); known[t] = 1; in_deps = 0; dispatcher = 0; next }
        /^  [^ #]/ { t = "" }
        t == "" { next }
        /^    (sources|status):/ { list[t] = 1; in_deps = 0; next }
        /^ *#/ { next }
        # The body behind *capped, which the line below reads. The first of its two commands runs
        # outside a gate only, the second inside one only.
        /^      - task: .__\{\{\.TASK\}\}.$/ { calls[t] = calls[t] " __" t; next }
        /^    cmds: \*capped$/ { calls[t] = calls[t] " __" t; next }
        /^    cmds: &capped$/ { dispatcher = 1; next }
        dispatcher && (/^        if: .\[ -z "\$BLINK_GATE_SCOPE" \].$/ || /\{\{\.TASK_EXE\}\}/) { next }
        /^        if: .\[ -n "\$BLINK_GATE_SCOPE" \].$/ { next }
        /^    deps: \[[a-z0-9_, -]*\]$/ { d = $0; sub(/^[^[]*\[/, "", d); gsub(/[],]/, " ", d); calls[t] = calls[t] " " d; next }
        /^ +- task: [a-z0-9_-]+$/ { calls[t] = calls[t] " " $3; next }
        /^    deps:$/ { in_deps = 1; next }
        /^    cmds:$/ { in_deps = 0; next }
        # A precondition that does not hold fails the task; it is no skip.
        /^    preconditions: \*[a-z0-9_]+$/ { in_deps = 0; next }
        # Text for the reader that names a task.
        $0 == "          echo \"Run: task gen-stdlib-registry, then commit.\" >&2" { next }
        # From here a line that can call a task, or let Task skip one, is one that no rule read.
        in_deps && /^ *-/ { report(); next }
        /^    [^ ]/ { in_deps = 0 }
        /(^ *(- *)?|[{,] *)["\047]?(cmds|deps|sources|status|if|platforms)["\047]? *:/ { report(); next }
        /(^|[^A-Za-z_])["\047]?task["\047]? *:/ { report(); next }
        /<<["\047]? *:/ || /(^ *|- *|: *)\*[A-Za-z_]/ { report(); next }
        /(^|[^A-Za-z_.])task([ \t]|$)/ || /TASK_EXE/ || /quiet\.sh/ { report() }
        END {
            todo[n = 1] = "__ci-release"
            for (i = 1; i <= n; i++) {
                if (seen[todo[i]]++) continue
                reached++
                if (!(todo[i] in known)) print "unknown:" todo[i]
                if (todo[i] in list) print todo[i]
                printf "%s", unread[todo[i]]
                k = split(calls[todo[i]], next_ones, " ")
                for (j = 1; j <= k; j++) todo[++n] = next_ones[j]
            }
            print "reached " reached
        }
    ' "$1"
}
steps_with_a_list Taskfile.yml > "$WORK/log"
reached=$(sed -n 's/^reached //p' "$WORK/log")
[ "${reached:-0}" -ge 20 ] || bad "the walk of ci-release found only ${reached:-0} tasks"
# These two are builds: a killed one leaves no mark, and the gates remove it first (below).
extra=$(grep -v -e '^reached ' -e '^__bootstrap$' -e '^__build-cli$' "$WORK/log" | tr '\n' ' ')
[ -z "$extra" ] || bad "steps of ci-release that Task can skip: $extra"

# The walk reports a line that can call a task, or let Task skip a call, in a form that it does
# not read. Out of scope: `run: once`, `for: []`, `ignore_error: true`, `- ? task`, an edited dispatcher.
while IFS= read -r call; do
    awk -v call="$call" '
        { print }
        /^  __ci-monolith:$/ { into = 1 }
        into && /^    cmds:$/ { gsub(/@/, "\n", call); print call; into = 0 }
    ' Taskfile.yml > "$WORK/odd.yml"
    steps_with_a_list "$WORK/odd.yml" > "$WORK/log"
    grep -q '^unread:__ci-monolith:' "$WORK/log" || bad "the walk of ci-release does not report [$call]"
done <<'CALLS'
      - task: "lint"
      - task: 'lint'
      - { task: lint }
      - vars: { A: b }@        task: lint
      - task:@          lint
    deps:@      - lint
    deps: [{ task: lint }]
    deps: ["lint"]
    cmds: *other
    deps:@    - lint
    deps:@        - lint
    "deps": [lint]
      - "task": lint
      - task : lint
    "sources": [VERSION]
      - task lint
      - '{{.TASK_EXE}} lint'
      - *other
      - <<: *other
      - task: lint@        if: "false"
      - task: lint@        if: '[ -z "$BLINK_GATE_SCOPE" ]'
      - task: lint@        platforms: [windows]
      - { cmd: x, if: "false" }
      - { cmd: x, platforms: [windows] }
      - task "$t"
      - task $STEP
      - ./scripts/quiet.sh lint
CALLS

# run <task> [VAR=value ...]: its exit code, with the log of the run in $WORK/log.
run() {
    local t="$1"
    shift
    : > "$MARKS"
    (cd "$R" && env -u CI -u BLINK_GATE_SCOPE -u BLINK_GEN1_PER_UNIT PATH="$WORK/bin:$PATH" "$@" setsid -w task "$t") > "$WORK/log" 2>&1
}
marks() { LC_ALL=C sort -u "$MARKS" | tr '\n' ' '; }

# runs_again <task> <the marks of its steps>
runs_again() {
    local n
    rm -rf "$R/.task"
    for n in first second; do
        run "$1" || bad "$1, $n run: exit $?"
        [ "$(marks)" = "$2 " ] || bad "$1, $n run on the same tree: did [$(marks)], not [$2 ]"
    done
}
runs_again ci-monolith "blink-test check-stdlib-registry fmt-goldens smoke test-installed"
runs_again ci-per-module-checks "per-module"
runs_again corpus-per-module "corpus corpus-check"
runs_again ci-release-rest "per-module smoke test-installed"

rm -rf "$R/.task"
{ run ci-monolith KILL_RUN=1; } 2> /dev/null && bad "ci-monolith: a killed run passed"
run ci-monolith || bad "ci-monolith after a killed run: exit $?"
[ "$(marks)" = "blink-test check-stdlib-registry fmt-goldens smoke test-installed " ] || bad "ci-monolith after a killed run: did [$(marks)]"

# A build that was killed runs again; one that ended does not.
for step in bootstrap build-cli; do
    rm -rf "$R/.task"
    [ "$step" = bootstrap ] || run bootstrap || bad "bootstrap: exit $?"
    { run "$step" KILL_BUILD="$step"; } 2> /dev/null && bad "$step: a killed run passed"
    for want in "$step " ""; do
        run "$step" MARK_BUILD=1 || bad "$step after a killed run: exit $?"
        [ "$(marks)" = "$want" ] || bad "$step after a killed run: did [$(marks)], not [$want]"
    done
done

# Each of these gates builds the compiler and the CLI too. A build that one of them left
# half done is not up to date for a later `task bootstrap` or `task build-cli`.
callers="ci-monolith regen"
if [ -x /usr/bin/time ]; then callers="$callers ci-profile"; else echo "test_release_steps_run: no GNU time, so no row for ci-profile"; fi
rm -rf "$R/.task"
run build-cli || bad "build-cli: exit $?"
cp -r "$R/.task" "$WORK/task"
# The state after a green build-cli.
fresh() { rm -rf "$R/.task"; cp -r "$WORK/task" "$R/.task"; touch "$R/build/bootstrap.done" "$R/build/build-cli.done"; }
for caller in $callers; do
    for step in bootstrap build-cli; do
        fresh
        { run "$caller" KILL_BUILD="$step"; } 2> /dev/null && bad "$caller: a run killed in $step passed"
        run "$step" MARK_BUILD=1 || bad "$step after a killed $caller: exit $?"
        case " $(marks)" in *" $step "*) ;; *) bad "$step after a $caller killed in it: did [$(marks)]" ;; esac
    done
done

# On an unchanged tree they still build, the fixed point once, and leave no build for later.
# After an edit is taken back, the compiler of the edited source is not up to date.
for caller in ci-monolith regen; do
    fresh
    run "$caller" MARK_BUILD=1 || bad "$caller: exit $?"
    [ "$(grep -cx bootstrap "$MARKS")" = 1 ] || bad "$caller after build-cli: $(grep -cx bootstrap "$MARKS") runs of bootstrap, not 1"
    # The last step of regen makes the same mark as a build of the CLI.
    [ "$caller" = regen ] && want=2 || want=1
    n=$(grep -cx build-cli "$MARKS")
    [ "$n" = "$want" ] || bad "$caller after build-cli: $n build-cli marks, not $want"
    run build-cli MARK_BUILD=1 || bad "build-cli after $caller: exit $?"
    [ -z "$(marks)" ] || bad "build-cli after $caller: did [$(marks)] again"
    echo b > "$R/src/cli.bl"
    run "$caller" || bad "$caller after an edit: exit $?"
    echo a > "$R/src/cli.bl"
    run bootstrap MARK_BUILD=1 || bad "bootstrap after the edit is taken back: exit $?"
    [ "$(marks)" = "bootstrap " ] || bad "bootstrap after $caller on an edit that is taken back: did [$(marks)]"
done

[ "$fail" -eq 0 ] && echo "test_release_steps_run: ok"
exit "$fail"
