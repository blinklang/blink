# Where `task ci` spends its wall time

All numbers come from `task ci` under blink-gates.slice (12 cores), with the slice empty and the
1-minute load below 3 at the start. Times are seconds from the start of the run.

## The critical path

Taskfile deps run in parallel, so the wall is the longest chain, not the sum of the steps.

| Step | Before (20d86b8d) | After |
|---|---|---|
| gen0 emits blinkc.c and cli.c | 0 - 1.9 | 0 - 1.9 |
| cc links gen1 (cli.c is 11 MB, one C unit) | 1.9 - 13.3 | 1.9 - 7.7 |
| gen1 builds its own stdlib archive (one core) | 13.3 - 15.7 | 7.7 - 10.3 |
| gate self-tests, beside gen1 | 0 - 10.3 | 0 - 13.7 |
| formatter goldens | 118.8 - 122.9 | 10.3 - 14.8 |
| corpus builds the compiler archive (one cc, one core) | 15.7 - 19.5 | 10.3 - 15.2 |
| corpus sweep (12 workers, about 1120 CPU-seconds) | 19.5 - 118.6 | 15.2 - 113.7 |
| corpus-check, slice check, suites-in-corpus | 118.6 - 118.8 | 113.7 - 113.9 |

The sweep is the largest part, and it keeps all 12 cores busy. A cut in the sweep has to remove
CPU work: 12 CPU-seconds give one second of wall. Before the sweep, one core did the work and the
others were idle, so the cuts went there:

1. gen1 links with link-time optimization at the same `-O1` (scripts/gen1_whole_unit.sh). cc splits the
   one C unit into partitions and optimizes them at the same time. The cli.c link took 10.7 s
   alone and now takes about 3.9 s. The corpus CPU time did not go up, so gen1 is not slower. A
   cc that does not accept the flag links as before.
2. ci starts the corpus when gen1 is built. It does not wait for the gate self-tests, because
   the corpus reads nothing that they write.
3. The formatter goldens run beside the corpus, while one core builds the compiler archive. They
   do not run after the sweep. Under blink-gates.slice they now run in the slice. Before, their
   own `systemd-run --scope` moved them out of the slice and its CPU cap.

A failing self-test or formatter golden still fails ci, and fails it at once: the two ci tasks
that hold the corpus set `failfast`. task then sends INT to scripts/corpus.sh and kills it 2 s
later. corpus.sh runs each heavy step in the background, so its handler runs at once. The
handler stops every process under those steps, and every process whose working dir is in
build/corpus/work (a daemon that a row starts leaves the process tree). Then it kills them. With
a self-test that fails at 25 s, ci exits at 25.2 s, and no corpus process is left.

### Link-time optimization: cores, memory, and who gets it

Each link runs `-flto=<default_jobs>`. scripts/default_jobs.sh gives the slice CPU cap under a
slice (12 here), and half of nproc outside one. The blinkc and cli links run at the same time,
so up to 24 jobs run for about 4 s, and the slice holds their CPU to its 12 cores. Both links
together peak at 640 MiB (memory.peak of their scope); one cc process peaks at 340 MB (cli) and
287 MB (blinkc).

| Links | Wall of both, alone in the slice | gen1 built, in ci |
|---|---|---|
| 12 + 12 jobs | 3.8 s | 7.6 s |
| 4 + 8 jobs (12 in all) | 4.0 s | 9.4 s |
| no link-time optimization | 10.7 s (cli alone) | 13.3 s |

In ci the gate self-tests run on the same cores, so a split count gives the links a smaller
share. The 12 + 12 links make byte-equal binaries to the 4 + 8 links.

scripts/lto_opt.sh gives the flag to the two links of scripts/gen1_whole_unit.sh and, at the
`-O2` of scripts/link_opt.sh, to the link of build/blink in `task build-cli` and of build/blinkc in
bootstrap/bootstrap.sh. It prints nothing for a cc that does not take `-flto=<jobs>`.
`task build-binaries` links the release binaries with zig cc, without the flag.

The build/blink link, on a loaded machine: 89 s and 106 s wall without the flag, 26 s and 39 s
with it, for the same CPU time. It peaks at 830 MiB, and at 1,090 MiB without it. The binary runs as
fast: `blink build --emit c src/cli.bl` takes 31.5 G instructions in place of 31.3 G.
The build/blinkc link takes 34 s and 36 s wall in place of 131 s and 137 s, and peaks at 750 MiB
in place of 915 MiB.

gen1 with and without it emits byte-equal C for src/cli.bl, src/blinkc_main.bl
and 20 corpus files.

### gen1 in the edit loop: one C file per module

`task gen1`, `task ci-impact` and `task ci-fast` build gen1 per unit (scripts/gen1_per_unit.sh).
gen0's `blink build` emits one C file per module and takes each unchanged object from the object
cache. `task ci` and `task ci-release` keep the whole-unit form above, so no land depends on a
cached object. After an edit of one function in src/typecheck.bl, median of 3 alternating runs on
a shared machine, the gen1 stdlib archive included:

| gen1 | Instructions | CPU | Wall |
|---|---|---|---|
| whole unit | 802 G | 135 s | 60 s |
| per unit | 286 G | 36 s | 32 s |
| per unit, no cached object | 1081 G | 193 s | 77 s |

An empty cache makes the per-unit form a third dearer, so a run with `CI` set takes the whole
unit: a runner starts with an empty cache. The per-unit gen1 is as fast as the whole-unit one: `blink
check src/cli.bl` takes 24.4 G instructions in place of 24.3 G.

When no input changed since the last per-unit build, gen1.sh keeps build/gen1 and builds nothing
(scripts/gen1_stamp.sh). The run takes 1.5 G instructions and 0.46 s of CPU in place of 228 G and
29 s. The stamp holds the content of each file in the tree but the ones no build reads (tests/,
docs/, sections/ and the like), of gen0, of cc and the programs, libraries and system headers it uses, and
each variable that can change the result. It holds the outputs too, so a replaced binary or archive
builds again. A build that fails or stops, or a file written during the build, leaves no stamp. Two
gen1 runs in one tree wait for each other.
`BLINK_GEN1_STAMP=0` turns the stamp off. A whole-unit build never reads one and removes the one
that is there, so `task ci` and `task ci-release` always build.

Each gen1 build, `task ci`'s too, records the hash of the source it built and of its blink
(scripts/gen1_source.sh). tests/test_mono_per_module_emit_runs.bl takes that blink as its driver
when both match the tree, and builds src/cli.bl itself when they do not. `BLINK_GEN1_SOURCE=0` makes
it always build.

A `task gen1` beside `task ci` in one tree still replaces the compiler that ci tests, so ci
compares gen1 before and after the corpus sweep and fails when it changed.

## Median of 3, alternating runs

| Commit | Runs | Median |
|---|---|---|
| 20d86b8d (base) | 122.59, 122.77, 122.94 | 122.77 |
| 5a50a05b (cuts 1 to 3) | 113.86, 114.03, 114.33, 114.57 | 114.18 |
| 20d86b8d (base), second set | 124.07, 123.68, 123.39 | 123.68 |
| 0a79aca8 (cuts and the fail-fast trap) | 117.78, 117.56, 117.44 | 117.56 |

The second set ran at start loads 2.3 to 3.0. At 0a79aca8 the branch holds 8 commits, and
scripts/ratchet.sh computes its rows once for each commit in main..HEAD, so the gate
self-tests end about 3 s later than at 5a50a05b (16.8 s against 13.7 s). On main that cost
is gone.

## What grew since the 117.6 s baseline

At 8b877a81 the sweep took 90 s (2059 files, 156 slice rows, 1013 CPU-seconds). At 20d86b8d it
takes 99 s (2136 files, 184 slice rows, 1125 CPU-seconds). The 77 files and 28 slice rows added
since then account for 129.6 row-seconds, or about 10.8 s at 12 workers. The largest rows are
the daemon tests (test_daemon_builds_cold_for_a_same_size_compiler_with_the_same_mtime 13.5 s,
test_daemon_builds_cold_for_a_client_with_another_environment_or_compiler 7.5 s) and
test_mono_per_module_emit_runs (14.5 s, plus 19.5 s for its per-module slice row).
