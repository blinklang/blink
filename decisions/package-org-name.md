[< All Decisions](../DECISIONS.md)

# Package Name Grammar and Import: `org/name` Is the Identity and the Import Path — Design Rationale

The gap: two parts of the spec gave two rules for a package name.

- §8.9.2 and §8.9.3 said a package name is `org/name` (`std/http`, `acme/web-framework`), with hyphens allowed, and that the org sets the capability audit scope.
- §10.5 *Package Entry Resolution* (then under §10.1) said `[package].name` must match `[a-z][a-z0-9_]*` (E1011), with no hyphen, no dot and no `/`, so that the name, the directory and the entry filename stem are one string.

The compiler followed the second rule. So the driver help that the 6-0 *Database driver package* vote locked in (`blink add blinklang/sqlite --git ...`, then `import blinklang.sqlite`) named an add and an import that did not resolve. The §8.9.3 example also did not parse: a TOML bare key cannot hold `/`.

The ticket asked: Q0, does the spec need to change? Q1, what is a package name? Q2, how does a program import a package whose name has an org, and what binds the qualifier? Q3, what does `blink add blinklang/sqlite --git <url>` write as the key? Q4, where does the org enter the audit scope? Q5, are hyphens allowed?

Facts the moderator gave the panel (facts, not votes):

1. gen1: a library with `name = "blinklang/sqlite"` is E1011.
2. gen1: a library with `name = "sqlite"`, an app key `blinklang/sqlite = { path = "../lib" }` and `import blinklang.sqlite` is ModuleNotFound; the compiler looked for a local `src/blinklang/sqlite.bl`.
3. gen1: a library with `name = "sqlite"`, the key `sqlite` and `import sqlite` builds and runs.
4. `blink add <pkg>` writes `<pkg>` as the key, as typed.
5. The real packages pg, redis, wink and sqlite all have bare names. No registry exists; only path and git dependencies work.
6. Already decided: *Package naming* (4-1, AI/ML dissent for flat names), *MVP dependency sources* (5-0), *Package entry-point convention* (5-0), the mandatory `std.` prefix (§10.7), *Database driver package* (6-0), and the pre-1.0 rule that a breaking change ships at once with a CHANGELOG line.
7. §4.9 defines no per-org policy. A search for "per-org" or "audit scope" finds only the §8.9.2 paragraph.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds. One debate round was enough: all six replies said "ready to vote". There was no Phase D.

#### Phase A — Independent proposals

Excerpts, quoted as written. `[...]` marks text left out.

- **Systems:**

> [...]
>
> ## Q0: the spec must change
>
> Neither rule governs alone. §8.9.3 is stale on three points: hyphens, unquoted `/` keys (not valid TOML), and a name with no rule for the entry file. §10.1 is stale on one point: it forbids `/`, so no package can carry the org that 8.9.2, the lockfile, and the 6-0 driver decision need. Merge them into one rule. Keep the §10.1 aim (no transformation table) and the 8.9.2 aim (org = identity = audit scope).
>
> ## Proposal S1: one identity string, two segments, mechanical maps
>
> A package identity is `org/name`. Each segment matches `[a-z][a-z0-9_]*`. Nothing else: no hyphens, no dots, no third segment.
>
> ```toml
> # ../sqlite/blink.toml
> [package]
> name = "blinklang/sqlite"
> ```
> Entry file: `src/sqlite.bl` (the segment after `/`). The four-way invariant becomes: name segment = directory name = entry stem. The org is not a directory.
>
> [...]
>
> Every map is a character swap or a split, no table:
> - import path = identity with `/` changed to `.`: `blinklang/sqlite` -> `import blinklang.sqlite`.
> - qualifier = last segment, as for every import today (`import std.panic` binds `panic`). So `sqlite` binds.
> - `import blinklang.sqlite.protocol` -> `<root>/src/protocol.bl`.
> - lockfile `name = "blinklang/sqlite"`, the same string.
> - audit scope = text before `/`.
>
> `blink add blinklang/sqlite --git <url>` writes the quoted key `"blinklang/sqlite"` verbatim. It then fetches the package and checks that its `[package].name` equals the key. A mismatch is an error (new code in the E10xx block, "dependency key `x/y` names a package whose name is `p/q`"). That check is what makes the identity invariant of §8.9.1 hold for git and path deps with no registry: the key cannot lie about the org.
>
> Errors:
> - `[package].name` with no `/`, a hyphen, an upper-case letter, a dot, or three segments: E1011, with help that shows `org/name`.
> - dep key that is not a valid identity: E1011 on the key.
> - two deps whose last segments match (`acme/json`, `zed/json`) both imported bare in one file: the existing duplicate-binding error; help shows `import zed.json as zjson`.
> - `import sqlite` with no local `src/sqlite.bl`: ModuleNotFound, help "did you mean `import blinklang.sqlite`?". No short form. One spelling per package.
>
> Std: the bundled stdlib keeps identity `std/<name>` with no blink.toml. The org `std` and `blink` are reserved; a user package that claims either is E1011.
>
> Q5: no hyphens in org or name. A hyphen is not an identifier character, so `import acme.web-framework` cannot parse, and a swap `-` -> `_` is the table §10.1 forbids. `acme/web_framework` costs nothing.
>
> Q4: the org lives in `[package].name`, the dep key and the lockfile entry. A per-org policy reads the lockfile only; it never parses source.
>
> [...]
>
> ## Proposal S2 (fallback): allow a bare name for a root app only
>
> Same as S1, but a package that no other package depends on (an app) may write `name = "myapp"`. It has no audit scope beyond "root". A bare-named package used as a dep is E1011. This matches the §8.9.7 example. I prefer S1: one rule, and a later `blink publish` never has to rename the app.

- **Web/Scripting:**

> [...]
>
> ## Proposal W1: one rule, same as std. "org.name, call through the last part"
>
> The user learns one rule from the stdlib and it works for every package:
>
> | You write | Qualifier |
> |---|---|
> | `import std.http` | `http` |
> | `import blinklang.sqlite` | `sqlite` |
> | `import acme.auth` | `auth` |
>
> **Q1, name.** `[package].name` is `org/name`. Each part matches `[a-z][a-z0-9_]*`. The entry file is `src/<name>.bl`, so the stem rule still holds with no table: split on `/`, take the right part. A library must have an org. An app (no one depends on it) may use a bare name; `name = "myapp"` stays legal. Orgs `std` and `blink` are reserved (E1011).
>
> [...]
>
> **Q3, blink add.** `blink add blinklang/sqlite --git https://github.com/blinklang/sqlite.git` writes a quoted key, the same shape npm uses for `"@scope/name"`:
>
> ```toml
> [dependencies]
> "blinklang/sqlite" = { git = "https://github.com/blinklang/sqlite.git" }
> ```
>
> When the dep is fetched, its `[package].name` must equal the key. A mismatch is an error (new code in the E10xx block; writer picks it) that shows both names. The key is the package identity; it is not a local nickname. Fix the 8.9.3 example to quote its keys.
>
> **Q2, import.** `import blinklang.sqlite` resolves to the dep keyed `"blinklang/sqlite"`, entry `src/sqlite.bl`. The last segment binds the qualifier, as for `std.*` today. `import blinklang.sqlite.protocol` is a sub-module, qualifier `protocol`.
>
> [...]
>
> Two orgs with the same last part: `import a.sqlite` and `import b.sqlite` both bind `sqlite`, so E1012 fires and the help says `import b.sqlite as sqlite2`. Blink already has `as` and the help pattern for it (4.4.7). No rename table in blink.toml.
>
> `import sqlite` (no org) keeps meaning local `src/sqlite.bl` only, the same as `import toml` never finds std. One mental model: no dot prefix means "my code".
>
> **Q4, audit scope.** The org comes from `[package].name` of the dep, checked equal to the key. The lockfile writes `name = "blinklang/sqlite"` with its `capabilities`. A per-org CI policy keys on the left part. An app with a bare name is the root and has no org scope; only deps get one.
>
> **Q5, hyphens.** No hyphens anywhere: not in the org, not in the name. Underscore only. `blink add acme/web-framework` errors with a fix: "did you mean `acme/web_framework`?". 8.9.2 says "plus hyphens"; drop that.

- **PLT:**

> [...]
>
> The two rules mix up three different things. Keep them apart and the conflict goes away:
>
> 1. **Identity**: a global name for the package. The lockfile, the audit and the identity invariant (8.9.1) use it.
> 2. **Import path**: the dotted path that a program writes after `import`.
> 3. **Binder**: the local qualifier in a file. 10.5 already sets this as the last segment or the `as` alias.
>
> ## P1 (my pick): identity is always `org/name`; the path is the identity with `.`; the binder is the leaf
>
> - Package id grammar: `org/name`. Each segment matches `[a-z][a-z0-9_]*`. Exactly two segments. A missing org is E1011 (widen the code to cover the whole id).
> - `[package].name = "blinklang/sqlite"`. The four-way invariant changes to "**last segment** = directory name = entry filename stem". The id maps to the import path one-to-one (swap `/` and `.`), so the rule still needs no transformation table.
> - `blink add blinklang/sqlite --git <url>` writes the quoted TOML key `"blinklang/sqlite" = { git = "..." }`. The key is a claim about identity. The git URL or path only says where to find the package. When the tool fetches the package, the `[package].name` in its blink.toml must equal the key. If it does not, that is a new error (writer picks the code): "dependency key `x/y` names a package whose name is `a/b`". This check makes the identity invariant something the tool can test. Today nothing tests it.
> - `import blinklang.sqlite` resolves like this: local `src/blinklang/sqlite.bl` first (W1000 when it shadows a dependency), then the dependency with id `blinklang/sqlite`, at `<root>/src/sqlite.bl`. `import blinklang.sqlite.protocol` resolves to `<root>/src/protocol.bl`. The parse is unambiguous: segment 1 is the org, segment 2 is the name, and the rest is the sub-path.
> - Binder: `sqlite`, by the 10.5 leaf rule. `import blinklang.sqlite` and `import acme.sqlite` in one file is E1005, and `as` fixes it. No new binding rule.
> - `std` and `blink` are reserved orgs. A package that declares either one is E1011. `std` names the bundled stdlib (10.7), and `blink` names the pseudo-modules.
> - Lockfile `[[package]] name = "blinklang/sqlite"`. **Audit scope = the org segment of the id.** It is a pure function of the id, so it does not depend on how the package was fetched.
>
> [...]
>
> ## P2 (variant of P1): separate `org` field
>
> `[package] org = "blinklang"` plus `name = "sqlite"`. E1011 on `name` stays as it is. Everything else is the same as P1. I rank it below P1: two fields can disagree with the dep key in two ways, and an `org` that is left out needs a default rule. P1 has neither problem.
>
> ## P3 (reject): bare names, `import sqlite`
>
> The org is gone from source, so nobody can see the audit scope at the import site. Two orgs that ship `sqlite` collide at the path level, and `as` cannot fix that: `as` renames the binder, not the path. It also breaks the 10.7 analogy, where `std` is the org and the prefix is required.

- **DevOps/Tooling:**

> [...]
>
> ## Proposal D1: `org/leaf` everywhere, the import is the identity with `.` for `/`
>
> **blink.toml (library):**
> ```toml
> [package]
> name = "blinklang/sqlite"
> ```
> - `name` must match `org/leaf`. Both `org` and `leaf` match `[a-z][a-z0-9_]*` (an extended E1011).
> - The four-way invariant moves to the leaf: leaf = directory name = entry stem (`src/sqlite.bl`).
> - A bare `name = "sqlite"` is an error. It gets E1011 with help: `add an org: name = "you/sqlite"`. One rule means no "with org / without org" branches in tools.
>
> **`blink add blinklang/sqlite --git https://github.com/blinklang/sqlite.git` writes:**
> ```toml
> [dependencies]
> "blinklang/sqlite" = { git = "https://github.com/blinklang/sqlite.git" }
> ```
> The key is quoted (valid TOML). After the fetch, `blink add` reads the dep's own `[package].name`. If it is not the key, the add fails and writes nothing (new code, writer picks):
> ```
> error[E10xx]: dependency key "blinklang/sqlite" does not match the package name "acme/sqlite" at https://github.com/blinklang/sqlite.git
>   help: run `blink add acme/sqlite --git ...`
> ```
> The build checks the same thing, so a key edited by hand cannot point at a different package.
>
> [...]
>
> - `import org.leaf` resolves through the dep key `"org/leaf"` to `<root>/src/<leaf>.bl`. `import blinklang.sqlite.protocol` gives `src/protocol.bl`.
> - The last segment binds the qualifier (`sqlite`), the same as `import std.http` binds `http`. Same-leaf clash (`acme.log` and `blinklang.log`): the existing duplicate-name error, with help `import acme.log as alog`.
> - `import sqlite` when only `"blinklang/sqlite"` is declared: ModuleNotFound with help `did you mean import blinklang.sqlite (dependency "blinklang/sqlite")?`. The tool knows each dep's leaf, so it can say this.
> - This keeps the 6-0 driver decision and its E0505/E1200 help line as they are.
>
> **Lockfile and audit (Q4):** `[[package]] name = "blinklang/sqlite"`, `source = "git+https://...#<sha>"`, `capabilities = [...]`. The org is the text before `/`. CI can write a policy with a prefix match (`jq` on `blink audit --json`, or a later `--org` flag). Reserve the orgs `std` and `blink`: a path or git dep that claims one fails at add and at build. Without this, any git repo can claim the `std/` trust scope. With no registry, the org is a claim, not a proof; the lockfile `source` is what CI must pin.
>
> **Hyphens (Q5): none, in org or leaf.** Both become import segments. A hyphen needs a `-` to `_` table: cargo's `serde-json` / `serde_json` confusion, plus a typosquat pair for each name. `blink add acme/web-framework` fails with `help: acme/web_framework`.
>
> **Migration:** pg, redis, wink, sqlite set `name = "blinklang/<x>"`. Their users change `import pg` to `import blinklang.pg`. Pre-1.0, one CHANGELOG line.
>
> [...]
>
> ## Proposal D2 (weaker, for the record): bare import, org only in the dep key
> Key `"blinklang/sqlite"`, `import sqlite`. Short imports, but two orgs with the same leaf cannot both be imported without a rename field in the toml. The import line also no longer shows the trust scope, so a reviewer must open blink.toml to see whose code runs. It also breaks the 6-0 decision. I vote D1.

- **AI/ML:**

> [...]
>
> ## Proposal A (my pick): org in blink.toml only, bare name everywhere in code
>
> - `[package].name` is bare: `[a-z][a-z0-9_]*` (E1011). It holds no org.
> - The org is a dependency field, set by the consumer: `org = "blinklang"`.
> - Dep key = the dep's `[package].name` = the import name. A mismatch is an error (new E10xx code, writer picks), help: "dep key `x` names package `sqlite`; rename the key to `sqlite`".
> - `import sqlite` binds the qualifier `sqlite` (last segment, same rule as `import std.http` binds `http`).
> - `std` is the one import prefix. It marks the bundled stdlib, and a dep may not claim `org = "std"` (error).
> - `blink add blinklang/sqlite --git <url>` splits on `/` and writes key `sqlite` with `org = "blinklang"`.
> - Lockfile identity is `org/name`: `name = "blinklang/sqlite"`. Audit scope (Q4) reads the lockfile org. A dep with no `org` gets no org scope (audited as unscoped). The v2 registry checks the org claim; v1 git deps take it on trust.
> - Q5: no hyphens in a name or an org. Org uses the same `[a-z][a-z0-9_]*` rule and E1011.
>
> [...]
>
> Wrong guess and its fix: `import blinklang.sqlite` gives ModuleNotFound with help "the org lives in blink.toml; write `import sqlite`". One edit fixes it.
>
> Tradeoffs (my domain):
> - The import line is the line a model writes most. Fewest tokens, zero org recall. Models invent orgs often (hallucinated `blink/sqlite`, `blinklang-dev/sqlite`); the org then lives in one file that `blink add` writes, not in every source file.
> - One rule for code: "import the name, plus `std.` for stdlib". Two decision points total.
> - Matches what works today (pg, redis, wink, sqlite) and today's compiler: least churn, and the corpus of real code already reads this way.
> - Cost: two orgs that ship the same bare name cannot both be deps in v1. A v2 rename field (Cargo `package =`) closes this when a registry makes it real. YAGNI for now.
> - Cost: overturns the 6-0 driver line `import blinklang.sqlite`; it becomes `import sqlite`. It also restates my 2025 dissent, so weigh my bias.
>
> [...]
>
> ## Proposal B (alternative): org in the import path, Go style
>
> - `[package].name` stays bare (E1011). The dep key is the quoted `"blinklang/sqlite"`.
> - `import blinklang.sqlite` resolves the key `blinklang/sqlite` (replace `.` with `/`), entry `src/sqlite.bl`. Qualifier = last segment, `sqlite`.
> - `blink add` writes the key verbatim, quoted. Lockfile and audit read the org from the key. Same hyphen ban.

- **Minimalism:**

> [...]
>
> ## Starting point
>
> The org part of a package name does nothing today. No registry exists. No spec section
> defines a per-org policy: 8.9.2 promises one in a single sentence and §4.9 never delivers it.
> With git and path deps, anyone can write any org in a dep key, so an org is a label the user
> types, not an identity anyone checks. A trust boundary that nobody verifies only makes the audit
> look safer than it is. The bare-name rule (§10.1, E1011) is the one the compiler follows, the
> real packages follow (pg, redis, wink, sqlite) and a 5-0 vote locked in. 8.9.2/8.9.3 and the
> §4.4 help line are the stale side.
>
> ## Proposal M1 (my pick): one name, no org until a registry exists
>
> - Q0: Yes, change the spec, by subtraction. §10.1's grammar governs. Delete the org from
>   8.9.2/8.9.3/8.9.6/8.9.7 and from the §4.4 help. Delete the "org sets audit scope" sentence. Keep
>   `std` as the one reserved namespace: the stdlib ships with the compiler and is not a package.
> - Q1: A package name is a bare name: `[a-z][a-z0-9_]*`, E1011. It is also the dep key, the
>   directory name, the entry stem and the import root. One string, four places, no mapping.
> - Q2: `import sqlite`. The last segment of the import path binds the qualifier, as for every
>   other module, so `sqlite.connect(...)` works. `import sqlite as db` exists for a clash.
> - Q3: `blink add sqlite --git https://github.com/blinklang/sqlite.git` writes
>   `sqlite = { git = "...", ... }`. With no name argument, `blink add --git <url>` fetches the repo
>   and takes the key from its `[package].name`. If the key differs from the dep's
>   `[package].name`, the load fails with a new Manifest error (writer picks the code; the help
>   names the dep's real name). An org-shaped argument (`blinklang/sqlite`) is E1011 on the
>   argument, and the help shows the bare form.
> - Q4: Audit scope is per package, not per org. The lockfile row holds the name, the source (git
>   URL + rev, or path) and the capabilities. The source, not a typed org, says where code came
>   from. `std` is the one fixed scope, because the compiler ships it.
> - Q5: No hyphens anywhere. A hyphen cannot appear in an import path, so it would need a
>   transformation table, which the 5-0 vote rejects.
>
> [...]
>
> Name clash (two git deps both named `sqlite`): an error today, on the duplicate key. A
> rename field (`package = "sqlite"` as in Cargo) waits until a user hits it. YAGNI.
>
> This reverses the naming vote (4-1) and part of the driver vote (6-0, the import line only). Both
> votes assumed a registry. The MVP vote says v1 has none. When the registry arrives, that panel
> can add an org prefix; going from bare names to `org.name` is an addition, and the pre-1.0 rule
> lets it break things then. Adding the org now, with nothing that checks it, is the reverse.
>
> [...]
>
> ## Proposal M2 (fallback, if the panel keeps the org)
>
> The org lives in the dep key only, and the import drops it.
>
> - `[package].name = "sqlite"` (bare, E1011 unchanged).
> - Dep key `"blinklang/sqlite"` (quoted, so the TOML parses). `blink add blinklang/sqlite --git
>   <url>` writes that key. The text after `/` must equal the dep's `[package].name` (new error, as
>   in M1).
> - `import sqlite`, never `import blinklang.sqlite`. The import root is the bare name, so the
>   four-way invariant holds. Qualifier: `sqlite`.
> - The lockfile carries `org = "blinklang"`; an audit tool may group by it.
> - Hyphens: none, in org or name.
>
> I reject `import blinklang.sqlite`: it adds a second path shape for deps, a lookup rule that
> strips the org, and a clash with local `src/blinklang/sqlite.bl`, all for a label nothing checks.
> M2 still costs a quoted key and an org field with no consumer. M1 is cheaper.

The moderator merged the proposals into three options: **O**, the org is in the import path (Sys, Web, PLT, DevOps, and AI/ML's Proposal B); **B**, the org is only in blink.toml and the import is bare (AI/ML A, Min M2); **M**, no org anywhere until a registry exists (Min M1). The sub-questions were where the dependency states its org, bare names, reserved orgs and when the key is checked.

#### Phase B — Debate (round 1)

AI/ML and Min moved to O. Each seat's reply, quoted in full without its title line.

- **Systems:**

> I back **Option O**.
>
> **Reply to Min (M1).** Min is right that no one checks an org in v1. A git dep can claim `blinklang`. But nobody checks a bare name either, so this is not a reason to pick bare names over orgs. The cost question is when the import line changes. Under M1 every `import sqlite` breaks the day a registry adds orgs. Under O the line never changes; the registry only starts to verify what is already there. Min calls the later move "an addition". It is a rewrite of every import in every program. Pre-1.0 allows that, but it is churn we can see coming now. We should not plan for it.
>
> **Reply to AI/ML (A) and Min (M2).** If the org is only in blink.toml, two orgs that ship `json` cannot both be deps. They bind the same qualifier, and they give the same C symbol prefix (cname must then rename one with no source to go on). Under O both resolve. In one file the clash is E1005 AmbiguousImport, and an `as` alias fixes it. The token cost of `blinklang.` is one word per import. `blink add` writes the org once. A bare `import sqlite` gets "did you mean `import blinklang.sqlite`" help, so a model needs one edit. Min's clash with a local `src/blinklang/sqlite.bl` is the case that W1000 shadowing already covers.
>
> **O-1:** `[package].name = "blinklang/sqlite"` in the dep's own blink.toml. Without it, the O-4 check has nothing to compare the key against: the key would be the one place the org exists, and so not checkable even in principle. I reject PLT P2 (a separate `org` field): it puts one identity in two fields, and that only adds ways for them to disagree.
>
> **O-2:** I prefer no bare names (S1). I accept a bare name for a root app (Web W1 / my S2) if the panel wants the §8.9.7 shape. It is still mechanical: the dep loader gives E1011 when a bare-named package is used as a dependency. I do not block on this.
>
> **O-3:** Reserve `std` and `blink`. Agreed.
>
> **O-4:** Check the key against the fetched `[package].name` with a new E10xx code. I take DevOps's addition: `blink add` writes nothing on a mismatch, and every build checks it again, because someone can edit a key or retag a git ref after the add.
>
> B-1 / B-2: not applicable to my position. If B wins, I prefer Min's quoted key (M2) to AI/ML's `org =` field, because then the key and the lockfile hold the same string.
>
> stable, ready to vote

- **Web/Scripting:**

> **I back Option O.** One correction to my own text: two imports that bind one qualifier is E1005 (AmbiguousImport), not E1012. The help shows `import zed.sqlite as zsqlite`.
>
> **Why O and not B or M.** The 5-minute test. A new user learns `import std.http` then `http.get` on day one. O carries that same shape over to every package: the prefix says where the code comes from, and the last part is what you call. B and M give two rules ("std gets a prefix, deps do not"). They also break §10.7's promise that a bare `import x` means local code. Under B, whether `import sqlite` refers to my file or a dep depends on blink.toml. That is a Stack Overflow question waiting to happen.
>
> **To AI/ML (fewer tokens, models invent orgs).** The model copies the org from the `blink add` line or from blink.toml, the same as Go paths. When the guess is wrong, the error can say "did you mean `import blinklang.sqlite`?", because the key is right there in blink.toml. That fix needs one lookup.
>
> **To Min (the org is an unchecked label).** That is true for git deps today. But the org also gives the reader a cue in the source, and the key-vs-name check (O-4) at least makes the package and the consumer agree. Min says that removing the org now and adding it later is "an addition". It is not. It rewrites every import line in every program and in the training corpus, and adding it later costs more than adding it now. Pre-1.0 is the cheap time, and four packages is the cheapest count we will ever have.
>
> **O-1:** the dep's own blink.toml holds it: `[package].name = "blinklang/sqlite"`. The package owns its identity, so the key check has something to check against. I reject PLT P2's separate `org` field, because it gives one fact two places to drift. AI/ML B (bare name, org only in the key) has nothing to check.
>
> **O-2:** I hold that a root app may keep a bare name. `blink init myapp` should not make a beginner choose an org before their first line of code; that is the 90% first-run case. Sys S2's guard keeps it safe: a bare-named package used as a dep is E1011. If the panel wants a single rule, my second choice is that `blink init` writes an org for you, not that the user must invent one.
>
> **O-3:** reserve `std` and `blink`. Agreed.
>
> **O-4:** check the key against the fetched name with a new E10xx code. I take DevOps's addition: `blink add` fails and writes nothing on a mismatch, and the build checks the same rule.
>
> **B-1, B-2:** not applicable; I oppose B.
>
> Stable, ready to vote.

- **PLT:**

> **I back O, with O-1 = `[package].name = "blinklang/sqlite"`.**
>
> My test: does one package have one identity? 8.9.1 requires exactly one identity "regardless of how it is accessed".
>
> - **O, org in the dep's own `[package].name`**: the author sets the identity once, and every consumer key must match it (O-4). The identity is a property of the package. This passes.
> - **AI/ML A (`org =` on the dep entry), Min M2 (org in the consumer key only), AI/ML B (bare `[package].name`)**: the consumer sets the org. Two apps can give one package two orgs, and nothing catches it, because the package does not state an org. The audit scope then depends on who imports the package. This fails. AI/ML says "v1 git deps take it on trust". O also takes it on trust, but as one claim, made by the author and checked against every key. A, M2 and AI/ML B have N unrelated claims.
> - **Min M1**: the identity is the bare name, so two different `sqlite` packages share one identity in the lockfile and the audit. Min says that going from bare names to `org.name` later is "an addition". It is not: every import line in every user file then changes. An org now costs one key. An org later breaks all source. Min is right that v1 checks no ownership, but ownership is a different property from identity. The registry adds the ownership check later, and this rule does not need to change for that.
>
> Min's clash with local `src/blinklang/sqlite.bl` is the W1000 shadow rule we already have. On AI/ML's recall cost: `blink add` writes the org once, and a bare `import sqlite` gets a help line that shows the full path.
>
> **O-2:** I accept a bare root name, if the rule reads from the consumer side: "a dependency's `[package].name` must be `org/name`" (E1011 at the consumer). "An app may be bare" is not well defined, because no tool knows who depends on a package. This changes my P1.
>
> **O-3:** Yes, reserve `std` and `blink`.
>
> **O-4:** Yes. Run the same check at `blink add` (DevOps: fail, write nothing) and at build and lock time, with one code.
>
> **B-1:** If B wins, I prefer Min M2's key to AI/ML's `org =` field, because the key at least makes the claim the same thing as the lookup name.
>
> stable, ready to vote

- **DevOps/Tooling:**

> I back **Option O**.
>
> **O-1: `[package].name = "blinklang/sqlite"`.** The package must state its own org, or the key check in O-4 has nothing to check. Under AI/ML B, the org exists only in the consumer's key, so two apps can key one repo as `blinklang/sqlite` and `evil/sqlite` and both build. Then the lockfile org is whatever each consumer typed. PLT P2 (separate `org` field) means two fields for tools to join.
>
> **O-2: allow a bare name on a root app (Web W1, Sys S2).** `blink init` writes `name = "myapp"` and nothing asks for an org until someone depends on the package. The error fires at `blink add`, in the consumer, and names the dep's file: `package at <url> has bare name "x"; a dependency needs org/name`. I drop my D1 "always error".
>
> **O-3: reserve `std` and `blink`.** Agreed. It is the one check a v1 tool can enforce.
>
> **O-4: check at add and at build.** `blink add` writes nothing on a mismatch. The build checks again, so a key edited by hand or a moved git tag cannot change the identity without anyone seeing it.
>
> **Fact fix:** the clash of two imports with the same leaf is E1005 AmbiguousImport, not E1012. Help stays `import acme.log as alog`.
>
> **To Min (M1):** "an org nobody checks" is half right. The source pin in the lockfile is the real check, and O keeps it. But M1 defers the org to the registry, and then every `import sqlite` in every user's code must change, at the time when there are most users. Adding the org now costs one CHANGELOG line and four packages. Your local-shadow point (`src/blinklang/sqlite.bl`) is already W1000.
>
> **To AI/ML (A):** a model that invents an org gets ModuleNotFound, and the help names the dep that blink.toml declares: `did you mean import blinklang.sqlite?`. That is one edit, the same cost as your fix for B. The LSP completes `blinklang.` from the dep table, so a model with tools never guesses. You are right about the TOML trap: a parse error on an unquoted `blinklang/sqlite =` key must get help `quote the key: "blinklang/sqlite" = ...`. I add that to O.
>
> **B-1/B-2:** if B wins, I prefer Min M2 (the quoted key) over the `org =` field. The key then matches what `blink add` typed, and one string stays the identity.
>
> Stable, ready to vote.

- **AI/ML:**

> **I move from my A (bare import) to Option O.** M1 is my second choice. I drop A.
>
> Why I moved:
> - Min is right about my A: an `org = "blinklang"` field on the dep that nothing reads or checks is a label with no consumer. If the org is not in the import, M1 is the honest form of A, and A adds only cost.
> - Web's rule "no prefix means my code" is the strongest learnability point in this round. Under A or M1, a model that sees `import sqlite` cannot tell a local file from a dep without opening blink.toml. Under O, the shape of the line tells it: `std.x` and `org.x` are outside code, and a bare `x` is local. That is one rule with no exception, and models learn shape rules well.
> - My token-cost point is small. One extra word per import is cheap. The 6-0 help line gives the exact import, so a model copies the org from the diagnostic and does not recall it.
> - Models already do well on Go, where the import is the full path and the last segment binds. O has the same shape.
>
> Variations:
> - **O-1:** org in `[package].name = "blinklang/sqlite"`. I concede my B variant (bare name, org only in the key) to Sys and PLT. When one string is the same in the key, the name, the lockfile and the import (`/` becomes `.`), a model copies it and does not map it. PLT's P2 (a separate `org` field) adds a decision point and two ways to disagree. Reject P2.
> - **O-2:** always `org/name`, as Sys S1, PLT and DevOps propose. One grammar is easier to learn than "bare only if nothing depends on you", which is a rule a model cannot check from one file. The E1011 help must show the one-edit fix (`name = "you/myapp"`), and `blink init` must write an org so a model does not invent one. If the majority wants W1's bare root app, I can live with it.
> - **O-3:** reserve `std` and `blink`. Yes. DevOps is right that without this, any git repo can claim the `std/` scope.
> - **O-4:** check the key against the dep's `[package].name` at add and at build. `blink add` writes nothing on a mismatch (DevOps). The help names both strings.
>
> Self-correction errors I want the writer to keep, because each lets a model fix its own mistake in one edit:
> 1. Bare `import sqlite` when blink.toml declares `"blinklang/sqlite"`: help "did you mean `import blinklang.sqlite`?" (DevOps D1).
> 2. An unquoted `blinklang/sqlite = ...` key: the manifest parse error says "quote the key". Models will write it unquoted, because the old §8.9.3 example does.
> 3. A hyphen in an org or a name: help that suggests the `_` form.
>
> B-1 and B-2 do not apply now that I back O.
>
> Stable, ready to vote.

- **Minimalism:**

> ## I move from M to O
>
> My Phase A said that adding an org later "is an addition". That was wrong. If we ship
> `import sqlite` now and add orgs with the registry, every import line in every user program
> changes. That is the large break, and it would land when the registry exists, which may be after
> 1.0. If we ship `import blinklang.sqlite` now, the registry adds nothing to source. PLT's P3
> point also holds: two orgs that ship `sqlite` collide on the path, and `as` cannot fix a path.
> Under M, the only answer is a rename field, which is new surface.
>
> O is also the smallest rule on the table. It has one string, `org/name`, and every map is a split
> or a `/` to `.` swap. It matches `std.x`, so std and deps read the same, and it keeps two votes
> (4-1, 6-0). B is the worst: an org that lives in blink.toml but never in source is a field with
> no reader. I drop M2 (B-1). B-2 is moot.
>
> ## Variations
>
> - O-1: the org goes in `[package].name = "blinklang/sqlite"`, as Sys, Web, PLT and DevOps
>   propose. Use one field. PLT is right that a separate `org` field can disagree in two ways and
>   needs a default. AI/ML's bare name plus an org in the key is B by the back door.
> - O-2: yes, a root app may keep a bare name (Web W1, Sys S2). An app is never imported, so its
>   name only names the binary. Forcing `name = "me/hello"` on every first program is ceremony
>   with no reader. A bare-named package used as a dep is E1011 at the dep site. Go allows
>   `go mod init hello` for the same reason. Sys's "a later `blink publish` must rename" is YAGNI.
> - O-3: reserve `std` and `blink`. This is the one part of the org that does real work with no
>   registry: it stops a git repo from claiming the stdlib scope.
> - O-4: check the key against the dep's `[package].name` at add and at build (DevOps). Add
>   writes nothing on a mismatch.
>
> ## One condition: say what the org does not prove
>
> Sys says the check means "the key cannot lie about the org". It cannot, but the dep's author can.
> Anyone can put `name = "blinklang/sqlite"` in their own repo. DevOps says it plainly: "the org is
> a claim, not a proof; the lockfile `source` is what CI must pin". So the spec must not promise
> per-org trust. Delete the 8.9.2 pointer to "per-org capability policies in CI (§4.9)". §4.9
> defines no such policy, and nothing should claim one until a registry can verify orgs. The
> lockfile holds the org as data, and that is all.
>
> stable, ready to vote

#### Phase C — Final vote

The ballot added Q6 (does the spec keep the §8.9.2 promise of per-org trust?), which Min raised in round 1.

| Seat | Q1 (where the org lives) | Q2 (where the dependency states it) | Q3 (bare names) | Q4 (reserved orgs) | Q5 (key check) | Q6 (per-org trust) | Q7 (hyphens) |
|------|----|----|----|----|----|----|----|
| Systems | O | N | A | R2 | AB | D | H0 |
| Web/Scripting | O | N | Y | R2 | AB | D | H0 |
| PLT | O | N | Y | R2 | AB | D | H0 |
| DevOps/Tooling | O | N | Y | R2 | AB | D | H0 |
| AI/ML | O | N | Y | R2 | AB | D | H0 |
| Minimalism | O | N | Y | R2 | AB | D | H0 |

Result: Q1 O 6-0; Q2 N 6-0; Q3 Y 5-1; Q4 R2 6-0; Q5 AB 6-0; Q6 D 6-0; Q7 H0 6-0.

Q3 is the one split. The majority's own concerns name the cost that Systems votes on (an app that later becomes a library must rename), so the moderator ran no Phase D. Each seat's Q3 vote, quoted:

- **Systems:**

> ## Q3: A
> Reasoning: One rule with no context: every `[package].name` is `org/name`, checked in the package itself. Under Y, whether a package is valid depends on who consumes it. An app later split into a lib then fails at the consumer, not where the name was written. `blink init` can write the org once.
> Concern: Every throwaway app has to pick an org, so expect `you/` or `me/` placeholders in the wild.

- **Web/Scripting:**

> ## Q3
> **Vote:** Y
> **Reasoning:** `blink init myapp` must not make a beginner choose an org before their first line of code. That is the 90% first-run case, and an app that nobody depends on needs no identity. The consumer-side E1011 stops a bare-named package from ever being used as a dependency.
> **Concern:** A user who later wants to publish an app as a library must rename it. The E1011 help must show the exact `org/name` edit.

- **PLT:**

> ## Q3: Y
> **Reasoning:** The rule must be checkable, and only the consumer side can check "used as a dependency". So E1011 fires on the dependency at the consumer, at `blink add` and at build. A root package that nothing imports has no identity anyone observes, so an org there carries no meaning.
> **Concern:** A package that starts as an app and later becomes a library needs a rename, and every consumer then sees E1011 until the author adds an org.

- **DevOps/Tooling:**

> ## Q3: Y
> **Reasoning:** `blink init` and scripts stay free of friction. The error fires at the one time an org matters: when something depends on the package. The error names the dep's path, so the fix is clear.
> **Concern:** The consumer sees an error about a file they may not own (a git dep with a bare name), and the only fix is to ask upstream or fork.

- **AI/ML:**

> ## Q3. Vote: Y
> Reasoning: I change from A. The task a model does most often is to write an app, and nothing ever reads an app's org. Under A, a model must invent an org string with no reader, and it will invent a different one every time. Under Y the error comes only when a package becomes a dependency, and the E1011 help there gives the fix in one edit.
> Concern: a library that starts as an app gets the error late, at the first `blink add` from a consumer, not when its author writes it.

- **Minimalism:**

> ## Q3: Y
> Reasoning: nobody imports an app, so its name only names the binary. A forced
> `name = "you/hello"` on every first program is ceremony that no code reads. The rule bites only
> where an org matters: at the dependency site. Go's `go mod init hello` works the same way.
> Concern: a package that starts as an app and later becomes a dependency needs a one-line
> rename. The E1011 help must show the exact edit.

Each seat's Q6 vote, quoted:

- **Systems:**

> ## Q6: D
> Reasoning: With git and path deps, any package can declare any org. The Q5 check makes the key match the package, but nothing checks who owns the org. A spec that calls an unverified label a trust boundary promises more than the build does, and §4.9 has no policy to back it. Record the org in the lockfile as data, and promise per-org trust when a registry can verify it.
> Concern: A later registry panel may treat the deletion as a rejection of per-org policy rather than a deferral, so the CHANGELOG/DECISIONS line should say "deferred to registry".

- **Web/Scripting:**

> ## Q6
> **Vote:** D
> **Reasoning:** Users read "per-org capability policies in CI" and go looking for a feature that does not exist; that becomes a Stack Overflow question with no answer. With git deps nobody checks the org, so promising trust from it oversells safety. The lockfile keeps the org as data, so a registry panel can add real per-org policy later.
> **Concern:** Without a written promise, the registry work may forget why the org exists. The decision record should say the org is kept for a future verified trust scope.

- **PLT:**

> ## Q6: D
> **Reasoning:** In v1 the org is the author's claim, and nothing verifies it. A trust boundary built on a claim that anyone can make is not sound: any package can write `std_like/...` or another author's org. The sentence also cites a §4.9 policy that does not exist, which is a dangling reference. The lockfile still records the org, so an audit tool can group by it as data, and the registry vote can add verified per-org trust later.
> **Concern:** Removing the promise can read as removing the org's purpose. The writer should say that the org is identity now and a verified trust scope once a registry exists.

- **DevOps/Tooling:**

> ## Q6: D
> **Reasoning:** With no registry, any git repo can name itself `blinklang/x`. A CI policy "allow FS for `blinklang/*`" is then a hole an attacker opens by typing one string. A spec that promises per-org trust tells teams to write exactly that policy. Record the org as data in the lockfile, and let the pinned `source` stay the trust anchor until a registry verifies orgs.
> **Concern:** Teams will still group by org in their own scripts, and the spec says nothing to warn them that the grouping is not a trust boundary.

- **AI/ML:**

> ## Q6. Vote: D
> Reasoning: A model that trains on a spec which promises per-org CI policies will write those policies and config keys, and none of them exist. A promise with no definition makes models invent features. Keep the org in the lockfile as data, and let the registry panel define trust when something can verify an org.
> Concern: deleting the sentence may read as if the org has no purpose at all; the spec must say why the org exists today (identity and import path).

- **Minimalism:**

> ## Q6: D
> Reasoning: §4.9 defines no per-org policy, so the sentence points at nothing. Without a registry,
> any author can write `name = "blinklang/sqlite"` in their own repo, so a per-org trust promise is
> false today. Record the org in the lockfile as data. Let the registry panel add trust when it can
> verify orgs.
> Concern: if K wins, the spec promises a CI trust feature that does not exist and could not be
> sound, and users will trust it.

#### AI-First review: 4/5 pass

The moderator recorded a pass on Learnability, Consistency, Generability and Debuggability. Token Efficiency is marginal: each import of a dependency is one word longer (`import blinklang.sqlite`, not `import sqlite`). The help lines below give the full import, so a model copies the org and does not recall it.

### What this amends

- *Package naming* (4-1): the `org/name` form stays. Hyphens are gone. The claim that the org sets the capability audit scope and enables per-org policies in CI is deferred to the registry: v1 records the org as data and verifies nothing.
- *Package entry-point convention* (5-0): the grammar is now `org/name` or a bare name, each segment `[a-z][a-z0-9_]*`. The entry file is `src/<last segment>.bl`, and the invariant is: last segment = directory name = entry filename stem.
- §10.7: a `blink.toml` entry can no longer override a bundled `std` package. A key under the reserved org `std` is E1011.

### Note for the implementation

- Each compiler site that reads `[package].name` as a bare stem (the entry lookup, `blink new`, `blink init`, the C symbol prefix in src/cname.bl) must take the last segment. C symbols must carry the org, or `acme/json` and `zed/json` collide at link time (Systems, Q1 concern).
- `blink add` writes the quoted key, fetches, and checks the key against the fetched `[package].name` before it writes anything. Lock and build check again from the local copy and never read the network.
- Migration: pg, redis, wink and sqlite rename to `blinklang/<x>`. Users change `import pg` to `import blinklang.pg`. The CHANGELOG gets a *Breaking Changes* line.
- The catalog needs a wider E1011 row and a new row for E1026 `DependencyNameMismatch` (category Manifest).

### Final Spec

A library states its name as one string. The entry file is `src/<last segment>.bl`:

```toml
# sqlite/blink.toml
[package]
name = "blinklang/sqlite"
version = "0.1.0"
```

```
sqlite/
  blink.toml        [package].name = "blinklang/sqlite"
  src/
    sqlite.bl       the entry file
    protocol.bl     a module of the package
```

An app may keep a bare name. Its dependency key is quoted and equals the dependency's `[package].name`:

```toml
# app/blink.toml
[package]
name = "myapp"
version = "0.1.0"

[dependencies]
"blinklang/sqlite" = { git = "https://github.com/blinklang/sqlite.git", tag = "v0.1.0" }
```

The import path is the name with `.` for `/`. The last segment binds the qualifier:

```blink
import std.db
import blinklang.sqlite               // sqlite/src/sqlite.bl, binds `sqlite`
import blinklang.sqlite.protocol      // sqlite/src/protocol.bl, binds `protocol`

fn setup() -> Result[(), DBError]
    ! FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand {
    with sqlite.connect("app.db")? {
        db.exec(t"CREATE TABLE users (name TEXT)")?
    }
    Ok(())
}
```

Locked points:

1. **Q1 O.** The import path of a dependency is its name with `.` for `/`. In a longer path, segment 1 is the org, segment 2 is the name, and the rest is the path under `src/`. Resolution checks local `src/` first (a local `src/blinklang/sqlite.bl` shadows the dependency, W1000), then dependencies. A bare `import sqlite` finds local code only; when `blink.toml` declares a dependency with that last segment, the E1200 help names it (``did you mean `import blinklang.sqlite`?``). Two imports with one last segment are the existing E1005; the help gives an `as` alias.
2. **Q2 N.** `[package].name` holds the org: `name = "blinklang/sqlite"`. Each segment matches `[a-z][a-z0-9_]*`. There is no `org` field.
3. **Q3 Y.** A bare name is valid. A dependency's `[package].name` must be `org/name`; a bare-named dependency is E1011, reported at the consumer at `blink add` and at build. The message names the path or URL, and the help gives the author's edit (`name = "you/utils"`).
4. **Q4 R2.** The orgs `std` and `blink` are reserved, in `[package].name` and in dependency keys (E1011). The list is closed; a new reserved org needs a panel vote.
5. **Q5 AB.** The dependency key must equal the dependency's `[package].name`: E1026 `DependencyNameMismatch`. `blink add` checks after the fetch and writes nothing on a mismatch. Each lock and each build checks again from the local copy. An unquoted key with `/` is E1024, and its help says to quote the key.
6. **Q6 D.** The org is part of the identity and of the import path. v1 does not verify orgs. The lockfile records the org as data. A verified trust scope for each org is deferred to the registry.
7. **Q7 H0.** No hyphens in an org or a name. The E1011 help gives the `_` form, and `blink add` can apply it.

Spec text: §8.9.1, §8.9.2, §8.9.3, §8.9.6, §8.9.7, §8.9.8 (*Package names*, *Dependency names*), §10.5 (*External dependencies*, *Package Entry Resolution*, *Import Errors*), §10.7, and the example TOML in §4.4.
