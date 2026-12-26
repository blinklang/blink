# A cache of checked imported modules across builds

Status: decided on 2026-12-25: do not build step 2. The new measurement and the reason are in
[Decision](#decision). No code exists. The sections before it are the design as first written,
with line numbers and counts at commit 1b0dc998.

Each claim has a tag:
- **[measured]**: a number from a run that this note names.
- **[code]**: read from the source at 1b0dc998.
- **[estimate]**: a guess from the figures above it.

## Why

`task ci` takes about 469 s. The target is under 300 s. Many corpus rows import compiler
modules. Each build of such a row lexes, parses, resolves, checks, stamps and analyses
the whole compiler again in its own process. This note asks if a cache on disk can let a
later build skip that work. It also gives cheaper steps that get part of the gain.

A separate effort makes the hot paths faster. This note is about structure.

**Given inputs** (from the task request, not measured here):
- 981 corpus rows import compiler modules, at about 1.4 s CPU each, so up to about
  110 s of ci wall.
- A profile of one such row, 1.37 s in process: typecheck 57% (`tc_check_fn` 25%,
  `resolve_names` 17%, `tc_stamp_program` 7%), build analyses 17.5% (mutation, escape,
  mono), module load 14.6% (lex, parse, comment attach).

## 0. How much time a cache can save

**Which rows pay.** The cost depends on what a row loads, not only on whether it links
the compiler archive.
- `build/corpus.json` at 1b0dc998: 3188 rows, 1910 link the compiler archive
  **[measured]**.
- `blink check` on 1 row in 80 of those 1910 rows (23 rows), with the gen1 blink of
  1b0dc998 and `GC_MARKERS=1` **[measured]**:
  - 7 rows load the closure of `typecheck` (48 to 62 sources, 706k to 943k tokens).
    Their check takes 0.91 to 1.31 s CPU, mean about 1.0 s.
  - 1 row loads 22 sources and 136k tokens and takes 0.12 s.
  - 15 rows load 23 to 26 sources and about 35k tokens (prelude and std) and take 0.02
    to 0.04 s. These light rows spend their time in builds of small snippets that they
    start, which load no compiler module.
- A static walk of `import` lines from each test (src/ and tests/ helpers) finds 627
  tests whose import closure holds `typecheck` **[measured]**. The walk can count too
  many (it also matches `import` lines inside probe strings) or too few (it does not see
  imports that the loader adds).
- The sample alone (7 of 23) does not give a tight count: it fits about 300 to 970 rows.
  The static walk is the better figure, about 600 heavy rows. That is well below the
  given 981. This note did not find where 981 comes from.

**One heavy row** (`tests/test_typecheck_an_ffi_scope_read_outside_a_receiver_is_e0819.bl`, now a section of
`tests/test_typecheck_ffi_ptr_and_trusted.bl`)
loads 48 sources and 706k tokens. The entry is 1123 of them (0.16%) **[measured]**. So
nearly all front-end work in a heavy row is on modules that are the same in every row.

**Ceiling.** If a hit cost nothing, each heavy row would save its check time less the
light floor: about 1.0 - 0.03 = 0.97 s. Over 600 rows that is about 580 CPU-s. The sweep
keeps 12 cores busy, so 12 CPU-s give 1 s of wall (`docs/build/ci-wall-time.md`). The
ceiling is about **48 s of wall** **[estimate]**. If the load of the sweep makes each
check nearer the given 1.37 s, the ceiling is nearer 65 s. The given 110 s assumes 981
rows at 1.4 s.

**Prior art.** Commit 7beff655 reverted a shared object cache for the sweep. It saved no
time: the 1910 archive rows skip the object cache, and other rows' C is unique, so few
entries were hit. A front-end cache is different: every heavy row reads the same compiler
modules, so nearly every lookup of a compiler module would hit. But that revert is the
reason each step below must be measured in the sweep before it lands.

## 1. Today's pipeline for an imported module

A build runs `compile_front_end` (`src/cli.bl:625`): load (`:626`), `check_types`
(`:629`), `check_unused_imports` (`:631`), then `run_build_analyses` (`:654`). A check runs
the same stages from `check_source_once` (`src/check_pipeline.bl:102`) **[code]**.

| stage | where | state it writes | per module or whole program |
|---|---|---|---|
| load | `compile_entry_to_program`, `src/compiler.bl:610` | the entry is parsed first (`:634`), then its imports (`collect_imports`, `:644`; `load_module`, `:1988`), then the prelude (`:646`) | one node arena for all modules: `columns` (`src/parser.bl:149`), `sublists` (`:165`), `node_sides` (`:233`). Node ids follow load order, so the entry holds ids 0..k and every import's ids move with the entry's size |
| per-source record | `record_source_nodes`, `src/compiler.bl:1775` | node range and interface text of each source | per module; the only per-module record |
| merge | `merge_programs`, `src/compiler.bl:1314` | one program node whose lists hold all fns, types, impls, traits, lets, tests and effects of all modules | whole program; module stamps written onto nodes |
| typecheck | `check_types`, `src/typecheck.bl:22699` | 167 module-level `let mut` and `pub let mut` globals in typecheck.bl. Types are interned in check order (`ty_pool`, `:167`). Per-node tids sit in `tc_node_tid` (`:173`), sized to `node_count()` (`init_types`, `:22469`). Signatures sit in `fnsig_pool` (`:403`), filed by declaration (`fnsig_decls`, `ModuleNames.sigs`) and, for the ones the compiler makes, in `builtin_sigs`. Bare-name maps: `tc_symbol_module` (`:2303`), `nr_decls_by_name` (`:25753`). Callee ids: `tc_call_decl` (`:26595`) | whole program. Every pass walks the merged lists: register all types, then all fn signatures, all traits, all impl signatures; then `resolve_names` (`:23094`), `tc_infer_program` (`:23111`), `tc_stamp_program` (`:23122`) |
| mutation, save/restore | `analyze_mutations`, `src/mutation_analysis.bl:491`; `analyze_save_restore`, `:1496` | write sets keyed by bare fn name (`fn_name_map`, `:42`), closed over call edges (`propagate_writes`, `:374`) | whole program |
| escape | `analyze_escapes`, `src/escape.bl:2949` | per-fn facts and promote nodes | per fn, reads callee facts from typecheck tables |
| mono | `run_mono`, `src/mono.bl:316` | instance table from `walk_roots` over all fns | whole program |
| diagnostics | `diag_filter.seen`, `src/diagnostics.bl:654` | repeat filter over all entries | whole program |

`docs/build/daemon-recheck-reuse.md` sections 1 and 2 give a longer list of what crosses
modules. Its line numbers are older than this note's.

**Where the compiler archive enters.** A build that finds `BLINK_COMPILER_ARCHIVE` reads
the held module keys after the whole front end has run (`src/cli.bl:947`-`:955`).
`compiler_archive_skip_keys` (`src/build_compiler_archive.bl:169`) checks that each held
module's bytes equal the copy in the archive, and that the archive was built against the
same stdlib archive. The stdlib `.archive-id` holds the compiler identity
(`src/diagnostics.bl:2472`), so this also pins the compiler. Codegen then leaves the held
modules out of the user unit (`kept_for_user`, `src/cg.bl:525`). Today the archive saves
cc time only. The front end still checks every held body **[code]**.

## 2. What a cached module must hold, and what blocks it

To skip the front end of module M, a build must get back everything that later stages
read about M:
- M's nodes, with stable ids, and its side tables and interface text;
- M's registered types, signatures, traits and impls, as tids in this build's `ty_pool`;
- per-node tids and callee ids for M's bodies that mono or codegen reads;
- M's entries in the bare-name maps and in the effect tables;
- M's mutation write sets and escape facts;
- M's diagnostics, to print in cold order;
- the generic instances that M's bodies reach.

Each of these blocks a cache today:

1. **Ids are global.** Node ids follow load order, with the entry first. Tids follow
   check order. Nothing in a cached M can name a node or a type by number unless the
   build puts it at the same number. Slice 1 of the daemon work already made walk order
   independent of node ids (`parser_set_load_order`, `parser_live_ranges`), which helps
   for nodes. Tids have no such layer **[code]**.
2. **State has no per-module shape.** The 167 typecheck globals (plus 16 in
   compiler.bl, 14 in mono.bl, 26 in escape.bl, 14 in mutation_analysis.bl, 14 in
   diagnostics.bl) are keyed by bare name, node id or tid. No serializer exists for any of
   them. A cache must save and load each one, and one missed table gives a wrong build,
   not a miss **[code]**.
3. **The entry can change M's results.** Method lookup takes candidates from every impl
   in the type's package whose trait is visible (`sections/03c_protocols.md:758`). Corpus
   tests and src/ share one package. So a test can add an impl that changes how a
   compiler body resolves, or makes it ambiguous. Bare-name maps and write sets also mix
   same-named items of two modules. A cache keyed only on M and its import closure is
   therefore not sound **[code]**. A key that holds the entry's interface is sound but
   gives no hits, since each test is a new entry.
4. **Loaded sets differ.** The 627 heavy tests load 39 distinct sets of src/ modules
   (top three: 161, 136 and 119 tests) **[measured, static walk]**. One snapshot of
   "the whole compiler" does not fit them, since loading a module that cold would not
   load can change results (point 3). Removing a module can too: the daemon note's test
   is clean with module `b` loaded and gives `UnresolvedMethod` without it.
5. **Whole-program passes.** Registration runs over all modules before any body.
   Mutation write sets close over all fns. Mono walks from every root. These must run
   again over the whole program, or be split.
6. **Instances.** `kept_for_user` keeps every per-instance decl for the user unit
   (`src/cg.bl:527`). So the user unit emits each instance that held bodies reach, and
   mono finds those by walking held bodies. A skipped held body hides the instances it
   needs. The likely result is a link error, not a wrong binary. This is not confirmed
   **[code, then estimate]**.
7. **In-place writes.** The desugar rewrite and module stamps write to nodes. A cached
   node range must be the parsed form, before those writes **[code]**.
8. **Diagnostics.** A held module may warn. Its entries must print in cold order, through
   the program-wide repeat filter (daemon note section 4) **[code]**.

Because of points 1, 2 and 3, this note does not recommend a full per-module cache now.

## 3. Cache key

A key must cover each input that can change the result. The table is a design. Each
"reads" or "exists" entry is **[code]**; the rest is proposed.

| input | parse cache (step 1) | trusted held bodies (step 2) | full cache (step 3) |
|---|---|---|---|
| module bytes | SHA-256 of the source | byte compare with the archive copy (exists) | SHA-256 |
| import closure | not needed: a parse reads only its own bytes and the annotations handed to it (`parse_source`, `src/compiler.bl:1890`) | the archive's closure covers it | interface text of every module in the program, since impls cross (point 3) |
| the entry and other modules | not needed | a guard, below | interface text of every module |
| compiler identity | `compiler_identity` of the running blink binary (its linker build-id, or the UUID of a macOS binary that zig linked, else its SHA), read once per process | the stdlib `.archive-id` already holds the compiler identity | the same identity |
| flags | the parser flags that change nodes: interface text wanted or deferred, `parse_desugar_enabled` | strict, test build, debug: only diagnostics differ, so record the archive's flags and compare | every flag that the front end reads |
| target | the parser reads no env and no target (`rg 'env\.var'` in parser.bl, lexer.bl, comment_attach.bl finds none) **[code]** | codegen only | every probe answer (`CheckedInputs`, `src/check_pipeline.bl:48`) |
| prelude | each prelude source is a module with its own key; embedded sources come with the compiler identity | same | same |
| handed-on annotations | `anns_in` of `parse_source` (`:1891`) | n/a | n/a |
| path | not in nodes. The loader registers file ranges after the parse. Each corpus sandbox links `src/` at the same relative path (`scripts/corpus_one.sh:134`) | n/a | in diagnostics text |
| schema | a version number, so a format change misses | a version in the archive meta | a version number |

**Miss detection.** The key names a file. No file, a bad header, a bad length or a bad
checksum is a miss. A miss runs the cold path for that module.

**Guard for step 2.** Before it skips held bodies, the build checks the program's
declarations. It runs a full check if any non-held module declares an impl whose trait
or target type a held module declares. It also runs a full check if the program declares
an effect that the archive does not hold, since the build then falls back to one unit
(`compiler_archive_holds_effects`, `src/cli.bl:992`) and needs every body. Both checks
read declarations only, so they can run after load and before `check_types`. Today the
effect check runs after the front end (`src/cli.bl:947`-`:955`), so step 2 must move it
**[code]**. The guard is a proposal; it may miss a cross-module effect that the verify
mode then finds **[estimate]**.

## 4. Proof that a hit equals a cold check

Each step gets a verify mode and a differential test. A step does not land until both
pass on the full corpus.

- **Step 1.** `BLINK_DEV_FE_CACHE_VERIFY=1`: on a hit, the build also parses the source
  cold at the end of the arena. It then compares the two ranges column by column, after
  it maps the ids. It compares the sublists, side tables, interface text and parts. A
  difference is an ICE that names the column and node. Differential test: for a sample of
  corpus files, build with the cache off, cold and warm. Compare stdout, stderr, exit
  code and `--emit c` output, byte for byte. Assert a hit counter above zero, so a cache
  that always misses fails the test.
- **Step 2.** Output differs by design: held bodies give no diagnostics. The proof has
  three parts.
  1. `BLINK_DEV_FE_TRUST_VERIFY=1` runs the full check too. It must find zero
     diagnostics in held modules, an equal mono instance table, and byte-equal user-unit
     C. Any difference names the row.
  2. A corpus mode runs every heavy row in verify mode. This runs in `task ci-release`,
     not in `task ci`.
  3. Rows for each guard: an entry with an impl on a held type runs the full check; an
     entry with its own effect runs the full check; a held module edited after the
     archive build stops with the stale error that exists today.
- **Step 3.** The daemon note's differential harness and mutation table (its section
  5), run across processes.

## 5. Failure modes

The handling below is a design. It copies the object cache's write protocol
(`docs/build/per-module-o-cache.md`) **[code]**.

| failure | effect | handling |
|---|---|---|
| corrupt entry (disk error, wrong length) | wrong nodes if trusted | header with magic, schema, payload length and SHA-256; any check fails: miss, cold path |
| partly written entry | as above | write to `tmp/` in the cache dir, `fsync`, then `rename` into place. A reader sees a whole file or none |
| stale entry | wrong build | the key holds every input in section 3; a changed input is a new key. No entry is ever updated in place |
| 12 workers miss the same key | 12 writes | each writes its own temp file and renames. The files are equal, so the last rename wins harmlessly. No lock |
| disk full, no write permission | no cache | a failed write is ignored; the build goes on cold |
| cache grows | disk use | a size cap and an mtime sweep, as the object cache has (`docs/build/per-module-o-cache.md`) |
| reader on an older schema | wrong decode | the schema is in the key and the header |
| entry from another compiler | wrong build | compiler identity in the key |

**For the corpus, avoid concurrent writes.** `__build-compiler-archive` already loads
every held module once before the sweep (`scripts/corpus.sh:301`-`:318`) **[code]**. It
can fill the cache then, and the sweep only reads. That removes the 12-writer case for
ci. The rename protocol is still needed for user builds.

For step 2 there is nothing new to write during the sweep. The archive is built before
it and is read-only **[code]**.

## 6. Cheaper steps

**Step 1: cache lex, parse and comment attach on disk.**
- `parse_source` already keeps parses in process for the daemon, keyed by path, bytes and
  `anns_in` (`kept_source_index`, `src/compiler.bl:1892`) **[code]**. Step 1 adds a disk
  store behind the same key, plus the compiler identity.
- A hit copies the node range into the arena at the current end and adds the base offset
  to each node and sublist id. That needs a table that marks each column of
  `NodeColumns` (`src/parser.bl:60`, about 70 fields) as a node id, a sublist id or a
  scalar. No such table exists **[code]**. A wrong mark is what the verify mode catches.
- Only clean parses are stored (`cacheable`, `:1909`), so a parse that reports anything
  always runs cold **[code]**.
- Cost: no change to typecheck. Gain is small (section 7).

**Step 2: trust the bodies of modules the build links from the compiler archive.**
- When the guard in section 3 passes, skip `resolve_names`, `tc_check_fn`, stamp, escape
  and mutation for non-generic fn bodies and impl method bodies of held modules. Keep
  registration of all declarations. Keep checking generic fns, generic impl methods and
  trait default bodies, since mono instantiates them in the user unit.
- `tc_should_check_fn` (`src/typecheck.bl:14000`) is a filter of this shape. But it keys
  on bare names, and only `tc_infer_program` calls it (`:50029`, `:50064`). Step 2 must
  key on the declaration node and cover `resolve_names` and the stamp pass, which
  requires a type on every value node **[code]**.
- Escape: codegen asks escape one question per closure (`closure_spawns_unowned`, read
  only from `src/cg_eff.bl`). For a call, escape reads the callee's declared name and effects
  from the typecheck tables, not the callee's body (`src/escape.bl:2172`-`:2193`). So the
  entry's escape results seem not to need held bodies. That comes from a partial read
  and is not confirmed **[code, partial]**.
- Instances (point 6): the archive build has the mono table of the held closure. It writes
  the instances that held bodies reach as spelled types (not tids) into a file beside the
  archive. The user build re-interns them and seeds mono with them. A row that reaches an
  instance not in that list fails the verify mode.
- What it costs in diagnostics and soundness:
  - A warning in a held body no longer prints in that row. The archive build must fail
    on any warning in a held module, not only on errors (`bail_on_diag`,
    `src/build_compiler_archive.bl:37`, stops on errors only). The compiler's own warning
    gate covers src/, but not the test helpers that are archive roots.
  - Save/restore warnings at the entry's calls into held fns need the held fns' write
    sets. Either the archive writes them beside the instances, or those warnings are
    lost. The second choice seems to change no binary: all mutation state in
    `src/mutation_analysis.bl` is private, and its only public reader is
    `ma_state_len`, so codegen reads no write set **[code]**.
  - A cold check of a row that loads a subset of the archive's closure can report an
    error in a held body (point 4) that step 2 does not report. The binary is the same:
    the held code comes from the archive in both cases **[code, then estimate]**.
  - This path is internal and undocumented (`BLINK_COMPILER_ARCHIVE`). Users never take
    it. But a corpus row then checks less than a user build does. That is the owner's
    call (open question 1).

**Step 2b: load held modules as interface only.** Under step 2, the build still lexes
and parses held bodies only to skip them. The parser already records each body's token
range and the interface text (`FnBodies`, `src/parser.bl:178`) **[code]**. Step 2b parses held
modules without their non-generic bodies. This removes most of the load share too. It is
the same idea as a prebuilt package's interface file.

**Outside the compiler: fewer heavy binaries.** Many heavy tests only feed probe sources
to `check_types` in their own binary. Ten such tests in one file pay the front end once,
not ten times **[estimate]**. This is a test layout change, not a compiler change. It is
listed here because its gain per row is the same as a perfect cache's.

**Step 3: the full per-module cache.** Only after these exist:
- one resolution record per node, keyed by declaration (`docs/build/resolution-record.md`);
- declaration keys, not bare names, in the mutation analysis and the bare-name maps;
- tids that can be relocated, or a per-module type table;
- per-item diagnostic buckets (daemon slice 2);
- a rule that bounds which modules an impl can reach, so the key can be the import
  closure and not the whole program (daemon slice 5).

## 7. Effort and expected gain

The gain uses about 600 heavy rows and about 0.97 s of compiler-module work in each
(section 0), in wall seconds at 12 cores. The phase shares come from the given profile:
typecheck 57% (tc_check_fn 25%, resolve_names 17%, stamp 7%), analyses 17.5%, load 14.6%.

| step | effort | share of the 0.97 s saved | wall gain | risk |
|---|---|---|---|---|
| 0. measure the heavy-row count and per-phase CPU inside a real sweep | 0.5 day | none | none | none |
| 1. parse cache on disk | 1.5-2 weeks | 14.6% less the cost of a read, about 7-10% | about 3-5 s | low: the verify mode compares every column |
| 2. trust held bodies | 3-4 weeks, with the instance file and guards | about 45-55%: most of check_fn, resolve and stamp, and most of escape and mutation | about 20-26 s | medium: diagnostics differ by design, and the instance list is new |
| 2b. interface-only load, on top of 2 | 1-2 weeks | another 8-12% | about 4-6 s more | medium |
| 3. full per-module cache | 3-6 months, after the prerequisites | up to about 90% | up to about 43 s | high: one missed table gives a wrong build |
| test layout: group probe tests | depends on how many groups | the same as a perfect cache, for each group | up to the ceiling | low; no compiler change |

All effort and gain figures are **[estimate]**. The ceiling is about 48 s (section 0).
No step alone reaches the 170 s cut that the 300 s target needs. Step 2 with 2b is about
a seventh of that cut.

## 8. Users' incremental builds

- **Step 1** serves any user build at once: a source whose bytes did not change parses
  from the cache. For a user program it saves at most the load share, about 15% of the
  front end **[estimate, from the given profile]**. A long-lived daemon gets this
  already in process (daemon slice 1) **[code]**.
- **Steps 2 and 2b** serve a user only through prebuilt dependencies, such as a package
  that ships an archive and an interface. Today only the stdlib ships an archive, and
  its front end is small: about 35k tokens and 0.02 to 0.04 s in the light rows
  **[measured]**. Edits in the user's own modules get nothing from it.
- **Step 3** is the one that serves cross-process incremental builds of the user's own
  modules. It shares every prerequisite with daemon slices 2-5
  (`docs/build/daemon-recheck-reuse.md`). The daemon work should come first: it gets
  the same reuse in one process, with no serializer **[estimate]**.

## Recommendation

1. Do not build the full per-module cache (step 3) now. Its prerequisites are large and
   already on the daemon path, and its ceiling is about 48 s.
2. Do step 0 first. The heavy-row count found here (about 600) is well below the given
   981, and the choice between the steps depends on it.
3. If the owner accepts that a corpus row does not check the held bodies again, do
   step 2 behind its verify mode, then step 2b. Expected gain about 25-30 s of wall.
4. Skip step 1 for ci alone (3-5 s). Build it later only if a user-build need appears.
5. Weigh the test layout change beside step 2. It needs no compiler change, and its gain
   grows with each group of probe tests.

## Decision

Do not build step 2 (or 2b, which needs it). This replaces points 2 and 3 of the recommendation
and closes the open questions below. The gain left is too small for 3 to 4 weeks of work and a
proof that the user's main module can break.

The runs count user instructions, because the machine was shared:

- 243 of 3147 test files at 619ed6bf3 have `src/typecheck.bl` in their import closure (a static
  walk of `import` lines). Section 0 found 627 **[measured]**.
- `blink check` on 25 of them takes 14.5 to 20.4 G instructions, about 17 G each **[measured]**.
- So the front ends of all heavy rows cost about 4200 G of the 51391 G of a full
  corpus run (at e7e5a1a9a): 8%. Step 2 skips about half of a front end, so it can save about 4% **[estimate]**.
- One heavy file, `tests/test_cg_call_builtins_intrinsics_and_ffi.bl`: `blink test` takes 341 G
  and its check takes 20.4 G of that, 6%. Step 2 would save about 3% of the file **[estimate]**.
- Users get little too: `blink check` takes 50 ms on a hello program and 116 ms on one that
  imports `std.http` **[measured]**.

**The rule for any skip of a body check.** A build may skip the bodies of an archived module only
when the archive build ran the full check on that module, with no error and no warning. The key
must hold the module's source, the sources of its import closure and the compiler's identity. A
clean check of a user program is no proof for the modules it imports.

`lib/std/num.bl` shows why. With a scratch switch that skipped the prelude bodies, a type error
put into `lib/std/num.bl` gave no diagnostic: `blink check` on a hello program printed ok
**[measured]**. Without the switch the same check reports the error.

That key is still not enough. The user's program can change the verdict on an imported body: an
`impl` in the main module, whose trait or target type the archived module declares, adds a method
that the body can resolve to. The guard in section 3 must send such a program to the full check.

The prelude skip itself was also dropped. At f598473b2, for `blink check` only, it took a hello
program from 413 M to 267 M instructions and 48 corpus rows from 996 G to 979 G, 1.7%
**[measured]**. For the full corpus that is 1.7% to 3.9% **[estimate]**.

Before anybody opens this again, count the heavy rows first.

## Open questions for the owner

1. May a corpus row that links the compiler archive skip the checks of the held bodies,
   given that the archive build checked them? The binary does not change. Diagnostics in
   held modules then come only from the archive build, and from the verify mode in
   `task ci-release`.
2. Where does 981 come from? This note finds about 600 heavy rows (a 1-in-80 sample and
   a static import walk). Step 0 settles it.
3. Must the archive build fail on warnings in held modules, including the test helpers
   that are archive roots?
4. For step 2, carry the held write sets in the archive, or drop save/restore warnings
   at calls into held fns in those rows?
5. Is grouping probe tests into fewer files acceptable? It changes many test files, and
   one failing probe then fails a larger file.
