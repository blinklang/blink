## 8. Tooling & AI Interaction

### 8.1 Philosophy: Tooling IS the Language

Most languages treat tooling as an afterthought — a separate ecosystem of linters, formatters, package managers, and IDE plugins built by third parties, often incompatible, always fragmented. Blink rejects this entirely.

In Blink, the tooling is not adjacent to the language. It is the language. The compiler, formatter, package manager, test runner, and LSP are a single unified system with one dependency graph, one data model, and one structured output format. Every tool is driven by the same daemon process.

This matters for AI-assisted development because:

1. **Zero configuration decisions.** An AI agent never asks "which formatter?", "which test framework?", "which package manager?" There is exactly one answer to every tooling question.

2. **Structured everything.** Every tool produces structured JSON. The AI never parses freeform error strings, never scrapes terminal output, never guesses at formats. Machine-readable in, machine-readable out.

3. **Semantic access.** The AI doesn't read files — it queries the compiler. "Show me everything that writes to the database" is a single command, not a grep across 200 files hoping the naming conventions are consistent.

4. **Sub-second feedback.** The compiler daemon maintains a live dependency graph. Incremental type-checking of a single changed function targets sub-200ms. The AI's generate-compile-fix loop runs at the speed of thought, not the speed of `make`.

The combined effect is transformative: Blink gives an AI agent roughly 8x the effective context capacity of Python with file-based reads. Not through syntax tricks — through architectural decisions about how code is stored, queried, and validated.

---

### 8.2 Compiler as a Service

The Blink compiler is not a batch process. It runs as a persistent daemon for the length of a development session. The daemon keeps a live model of the codebase between commands.

Key properties:

**Fine-grained re-checking.** When you change one function, the daemon re-checks that function and the code that depends on it. It does not re-check the whole file.

**The compiler IS the LSP.** There is no separate LSP implementation that reimplements half the compiler and gets the other half wrong. Completions, hover info, go-to-definition, refactoring, and diagnostics all come from the same checks that produce compilation errors. The CLI and the LSP always give the same diagnostics. Hover, go-to-definition and `blink query` report the entity that a bare name denotes at a site, by the rules of §3.4 *Values come first*: the same entity that the program uses when it runs.

**Structured JSON output.** Every compiler output — errors, warnings, query results, completions — is structured data with stable schemas. AI agents consume compiler output directly, not through regex parsing of terminal text.

**Sub-200ms incremental checking.** The goal is a latency under 200ms for re-checking a single changed function in a 100k-line codebase. This is what makes the AI's tight generate-compile-fix loop viable. The daemon generates code only when you ask for it.

```sh
# The daemon starts automatically on first blink command
blink check              # type-check, daemon stays alive
blink check src/auth.bl  # re-check one file (daemon uses cached results)

# Explicit daemon management
blink daemon start       # start manually
blink daemon status      # show uptime and memory use
blink daemon stop        # shut down
```

---

### 8.3 Layered Inspection Model

This is the single most imblinkful feature for AI context efficiency.

Current AI coding tools read entire files to understand a codebase. A 100-function project might require reading 20 files (~50,000 tokens) just to understand the architecture before making a single change. Most of those tokens are implementation details the AI doesn't need.

Blink's compiler-as-service exposes code at four granularity levels. The AI chooses the level of detail it needs:

```
Layer 0: Intent        ~20 tokens/function    @i annotations only
Layer 1: Signatures    ~40 tokens/function    names + types + effects
Layer 2: Contracts     ~60 tokens/function    + @requires/@ensures
Layer 3: Full          ~200 tokens/function   complete implementation
```

For a 100-function project:

| Layer | Tokens | What you get |
|-------|--------|-------------|
| Intent | ~2,000 | Natural-language map of the entire codebase |
| Signatures | ~4,000 | Full API surface with types and effects |
| Contracts | ~6,000 | Behavioral guarantees on every function |
| Full | ~20,000 | Complete implementation |

Compare to file-based reading: ~50,000 tokens for the same project (imports, boilerplate, formatting, comments, irrelevant functions in the same file).

**Example: AI exploring an unfamiliar codebase**

Step 1 — Get the intent map (~2,000 tokens):

```sh
blink query --layer intent --module auth
```

```json
{
  "module": "auth",
  "functions": [
    {"name": "login", "visibility": "pub", "intent": "Main auth flow: rate check, verify credentials, issue token"},
    {"name": "check_rate", "intent": "Check login attempts, reject if over threshold"},
    {"name": "verify_creds", "intent": "Validate credentials against stored hash"},
    {"name": "issue_token", "intent": "Issue JWT with standard claims"},
    {"name": "refresh_token", "intent": "Reissue token if current one is near expiry"},
    {"name": "revoke_session", "intent": "Invalidate all tokens for a user"}
  ]
}
```

Step 2 — Drill into signatures for the relevant functions (~120 tokens):

```sh
blink query --layer signature --fn auth.login,auth.verify_creds
```

```json
[
  {
    "name": "login",
    "signature": "fn login(email: Str, pwd: Str, ip: Str) -> AuthResult ! IO, DB, Cache",
    "visibility": "pub"
  },
  {
    "name": "verify_creds",
    "signature": "fn verify_creds(email: Str, pwd: Str) -> Result[User, AuthError] ! DB",
    "visibility": "internal"
  }
]
```

Step 3 — Read full implementation only for the function being modified (~200 tokens):

```sh
blink query --layer full --fn auth.verify_creds
```

Total tokens consumed: ~2,320 instead of ~50,000. That is a **20x reduction** for a targeted modification — and the AI had full architectural context the entire time.

---

### 8.4 Intent Declarations (`///`)

The first line of a `///` doc comment serves as the intent declaration — it captures *what* a function does and *why* it exists, in natural language:

```blink pending
/// Validate user credentials against stored hash, returning the user on success
fn verify_creds(email: Str, pwd: Str) -> Result[User, AuthError] ! DB {
    let user = db.query_one(t"SELECT * FROM users WHERE email = {email}")
        ?? return Err(AuthError.NotFound)
    if user.locked {
        return Err(AuthError.Locked)
    }
    if !user.hash.verify(pwd) {
        return Err(AuthError.BadCreds)
    }
    Ok(user)
}
```

Intent declarations are the first line of `///` doc comments. They are:

**Compiler-tracked.** The compiler stores intents in the symbol table alongside types and effects. They participate in the query system and are included in structured compiler output.

**Queryable.** `blink query --intent "authentication"` finds every function whose intent mentions authentication. This is semantic search over the codebase, not string matching — the query engine understands synonyms and related concepts.

**Versioned.** When a `///` first line changes, it shows up in diffs. When an implementation changes but its intent doesn't, the toolchain can flag the drift for review (future: automated drift detection).

**Compressed representation.** The intent layer is the most token-efficient representation of a codebase. An AI can understand the architecture of a 500-function project from ~10,000 tokens of intent declarations — less than a single large source file in most languages.

```blink
/// Main auth flow: rate check, verify credentials, issue token
@requires(email.len() > 0)
@ensures(result.is_ok() => result.unwrap().token.expiry > now())
pub fn login(email: Str, pwd: Str, ip: Str) -> AuthResult ! IO, DB, Cache {
    check_rate(ip)?
    let user = verify_creds(email, pwd)?
    let token = issue_token(user)
    io.log("auth.success", user: user.id, ip: ip)
    Ok(AuthSuccess { user, token })
}
```

The first `///` line answers: "If I had 10 words to describe this function, what would they be?" Every function in a Blink codebase should have one. The AI uses them as a table of contents for the codebase.

---

### 8.5 Semantic Query System

The query system lets AI agents (and humans) search the codebase by meaning, not by text patterns. Queries run against the compiler's live symbol table — they are fast, precise, and always up-to-date.

**Query by effect — find everything that writes to the database:**

```sh
blink query --effect "DB.Write"
```

```json
{
  "matches": [
    {
      "function": "auth.login",
      "effects": ["IO", "DB.Read", "DB.Write", "Cache"],
      "file": "src/auth.bl",
      "line": 42
    },
    {
      "function": "users.update_profile",
      "effects": ["DB.Write", "IO"],
      "file": "src/users.bl",
      "line": 18
    }
  ]
}
```

**Query by type signature — find all functions returning a specific error type:**

```sh
blink query --type "* -> Result[*, AuthError]"
```

```json
{
  "matches": [
    {"function": "auth.login", "signature": "fn(Str, Str, Str) -> AuthResult ! (IO, DB, Cache)"},
    {"function": "auth.verify_creds", "signature": "fn(Str, Str) -> Result[User, AuthError] ! DB"},
    {"function": "auth.check_rate", "signature": "fn(Str) -> Result[Int, AuthError] ! Cache"}
  ]
}
```

**Query by intent — find functions related to rate limiting:**

```sh
blink query --intent "rate limit"
```

```json
{
  "matches": [
    {
      "function": "auth.check_rate",
      "intent": "Check login attempts, reject if over threshold",
      "relevance": 0.95
    },
    {
      "function": "api.throttle",
      "intent": "Enforce per-endpoint request limits",
      "relevance": 0.82
    }
  ]
}
```

**Query by contract — find functions with specific guarantees:**

```sh
blink query --ensures "*.is_sorted"
```

**Query combinations — find pure functions that take a list and return a list:**

```sh
blink query --type "List[*] -> List[*]" --pure
```

The query system replaces the manual "grep, open file, read surrounding context, figure out what it does" loop that dominates current AI coding workflows. One structured query replaces dozens of file reads.

---

### 8.6 Structured Diagnostics with Machine-Applicable Fixes

Every compiler diagnostic is structured JSON with a stable schema. Errors include fixes, and each fix says whether it is machine-applicable. An AI agent can apply a machine-applicable fix directly — no parsing of freeform error messages, no heuristic extraction of fix hints.

```json
{
  "severity": "error",
  "name": "NonExhaustiveMatch",
  "code": "E0004",
  "message": "non-exhaustive match",
  "span": {
    "file": "src/auth.bl",
    "line": 24,
    "col": 5,
    "end_line": 28,
    "end_col": 6
  },
  "labels": [
    {"span": {"line": 24, "col": 11}, "message": "missing variant `Locked`"}
  ],
  "help": "add arm for `Locked` variant",
  "fixes": [
    {
      "description": "Add missing match arm",
      "applicability": "machine-applicable",
      "edits": [
        {
          "span": {"file": "src/auth.bl", "line": 27, "col": 0},
          "insert": "        Locked => Err(AccountLocked)\n"
        }
      ]
    }
  ],
  "related": [
    {
      "message": "`AuthError` variant `Locked` defined here",
      "span": {"file": "src/auth.bl", "line": 5, "col": 5}
    }
  ]
}
```

What this gives the AI:

- **Error name** (`NonExhaustiveMatch`) — stable identifier, can be mapped to fix strategies. See [ERROR_CATALOG.md](../ERROR_CATALOG.md)
- **Error code** (`E0004`) — secondary comblink alias
- **Exact span** — the AI knows precisely which code to modify
- **Fixes** — the `fixes` array lists every fix, preferred first. Each fix has `edits`, insert/replace/delete operations the AI can apply verbatim when the fix is `machine-applicable`
- **Related locations** — where the type/trait/variant was defined, for context
- **No guesswork** — the AI doesn't interpret an English sentence and hope it understands what the compiler meant

**The `fixes` array.** A diagnostic that has a fix has one `fixes` array. A diagnostic with no fix has no `fixes` key: the key is absent, never `null` and never `[]`. Each fix has three keys:

- `description`: text for a person.
- `applicability`: required. Its value is `"machine-applicable"` or `"suggestion"`. There is no other value.
- `edits`: an array with at least one edit (the shape of the example above).

A repair that has no edit is not a fix. Its text stays in `help`.

The fixes of one diagnostic are alternatives. They are in order, and the first is the preferred fix. The rule of each diagnostic sets its order (for example, E0319 in §3.5 puts `..` first). This section sets no rule that puts machine-applicable fixes before suggestions.

**Applicability.** A `machine-applicable` fix is one that the AI can apply verbatim: its edits resolve the problem with no choice left to a person. A `suggestion` has edits that a person must choose or finish, and `blink fix` never applies it. A consumer applies a fix only when `applicability` equals `"machine-applicable"`. A missing or unknown value is not applicable.

```json
{
  "severity": "error",
  "name": "PatternMissingRest",
  "code": "E0319",
  "message": "`Point3` pattern leaves out field `z` (Int) and has no `..`",
  "span": {"file": "src/point.bl", "line": 5, "col": 9, "end_line": 5, "end_col": 15},
  "fixes": [
    {
      "description": "add `..`",
      "applicability": "machine-applicable",
      "edits": [
        {"span": {"file": "src/point.bl", "line": 5, "col": 22, "end_line": 5, "end_col": 22}, "insert": ", .."}
      ]
    },
    {
      "description": "write `z: _` for the left-out field",
      "applicability": "suggestion",
      "edits": [
        {"span": {"file": "src/point.bl", "line": 5, "col": 22, "end_line": 5, "end_col": 22}, "insert": ", z: _"}
      ]
    }
  ]
}
```

Both fixes of this diagnostic insert at one place. They are alternatives, so a tool applies one of them.

**Applying fixes.** `blink fix` applies the machine-applicable fixes in a set of diagnostics. For each diagnostic, it applies the first machine-applicable fix and skips the other fixes of that diagnostic. When two fixes contain the same edit (same span, same text), it applies that edit once. Two different edits whose spans overlap are a conflict: `blink fix` applies neither and reports both diagnostics.

**In an editor.** The language server offers a machine-applicable fix as a `quickfix` code action and a suggestion as a `refactor.rewrite` code action. It marks a code action as preferred only for `fixes[0]`, and only when that fix is machine-applicable. When `fixes[0]` is a suggestion, no code action of that diagnostic is preferred.

**In the terminal.** The terminal prints every fix of a diagnostic, in order, as a `help:` line. There is no limit on the number of lines. Each line names its edit. A suggestion has `(not machine-applicable)` after its description, as in E0521 (§2.19):

```
error[PatternMissingRest]: `Point3` pattern leaves out field `z` (Int) and has no `..`
 --> src/point.bl:5:9
  |
5 |         Point3 { x, y } => x
  |         ^^^^^^
  |
  = help: add `..`:
          Point3 { x, y, .. }
  = help: write `z: _` for the left-out field (not machine-applicable):
          Point3 { x, y, z: _ }
```

**Insertions at one offset.** Two insertions (edits with an empty span) at the same offset do not overlap, so they are not a conflict: `blink fix` applies both. When they come from different parameters of one function, it applies them in parameter order, never in the order of the diagnostics (§3.6 *Mutable Parameters*).

The effect on the generate-compile-fix loop is dramatic. In Python, an AI reads a traceback, infers what went wrong, generates a fix hypothesis, applies it, and hopes. In Blink, the compiler tells the AI exactly what's wrong, exactly where, and often exactly how to fix it. The fix loop becomes mechanical rather than inferential.

---

### 8.7 Alternatives System (`@alt`)

AI agents frequently generate multiple valid solutions to a problem. In current workflows, only one survives — the others are discarded, lost to the chat history. Blink's alternatives system preserves all valid implementations as first-class entities in the codebase.

```blink pending
/// Validate user credentials against stored hash
fn verify_creds(email: Str, pwd: Str) -> Result[User, AuthError] ! DB {
    let user = db.query_one(t"SELECT * FROM users WHERE email = {email}")
        ?? return Err(AuthError.NotFound)
    if !user.hash.verify(pwd) {
        return Err(AuthError.BadCreds)
    }
    Ok(user)
}

@alt("CRED-ALT-001", "Cache-backed credential verification")
/// Verify credentials with cache layer to reduce DB load
fn verify_creds(email: Str, pwd: Str) -> Result[User, AuthError] ! DB, Cache {
    let cached = cache.get("user:{email}")
    let user = match cached {
        Some(u) => u
        None => {
            let u = db.query_one(t"SELECT * FROM users WHERE email = {email}")
                ?? return Err(AuthError.NotFound)
            cache.set("user:{email}", u, ttl: 300)
            u
        }
    }
    if !user.hash.verify(pwd) {
        return Err(AuthError.BadCreds)
    }
    Ok(user)
}
```

Both implementations are type-checked by the compiler. Both are stored in the codebase. The active implementation is selected through configuration, not by deleting code:

```sh
# List alternatives for a function
blink alt list auth.verify_creds
```

```
  primary   verify_creds    "Validate user credentials against stored hash"
  CRED-ALT-001  verify_creds    "Cache-backed credential verification"
    + adds effect: Cache
    + adds dependency: cache module
    tradeoff: lower DB load, stale data risk (300s TTL)
```

```sh
# Select an alternative as the active implementation
blink alt select CRED-ALT-001

# Compare two implementations side-by-side
blink alt compare auth.verify_creds
```

```
  Effect diff:  primary: ! DB
                CRED-ALT-001: ! DB, Cache (+Cache)

  Contract diff:
    Both satisfy @ensures(result.is_ok => result.unwrap().hash.verify(pwd))
    CRED-ALT-001 does NOT satisfy: "always uses latest DB data" (stale cache)
```

Alternatives are selected per-environment via `blink.toml`:

```toml
[alternatives]
"CRED-ALT-001" = { environments = ["production"], enabled = true }
```

This means different alternatives can be active in staging vs production. The selection is a configuration concern, not a source code change — no feature flag `if` statements polluting the implementation.

---

### 8.8 Built-in Formatter

```sh
blink fmt                # format everything
blink fmt src/auth.bl  # format one file
```

There are zero configuration options. The canonical style IS the grammar — there is exactly one valid way to format any Blink program. The formatter is not a tool you run; it is a property of the language.

What this means in practice:

- **AI-generated code is indistinguishable from human code.** No style drift, no "this looks AI-generated" formatting quirks.
- **Diffs are always semantic.** Every line in a diff represents a behavioral change, never a formatting change. No "reformatted the whole file" noise commits.
- **No bikeshedding.** Tabs vs spaces, brace placement, line length — none of these are decisions. They are answered by the grammar itself.
- **One spelling for a one-jump operand.** A `??` right operand that is a block with only one jump (§2.11 *Jumps*) is written without braces: `?? { return e }` becomes `?? return e`. A braceless match arm with one jump (`None => return 0`) stays on one line.
- **One spelling for a one-effect row.** `blink fmt` rewrites `! (A)` to `! A`. It keeps every parenthesis that decides which fn owns a row, so `-> (fn(A) -> B) ! R` and `-> (fn(A) -> B ! R)` stay as written (§4.15.1, *Which fn owns a row*):

  ```blink
  fn a() -> (fn(Int) -> Int ! (IO.Log)) ! FS.Read { ... }   // before
  fn a() -> (fn(Int) -> Int ! IO.Log) ! FS.Read { ... }     // after
  ```
- **Parentheses follow the precedence table.** `blink fmt` rebuilds parentheses from operator precedence and keeps no record of those the author wrote. It drops a parenthesis that does not change the parse (`(lo)..3` becomes `lo..3`, `0..(n + 1)` becomes `0..n + 1`) and keeps one that does (`0..(lim ?? 5)`). It adds parentheses around a bitwise or shift operand of a comparison, equality or range operator, and around a range that is an operand of a comparison or equality operator: `0..n | 1` becomes `0..(n | 1)`, and `r == 0..3` becomes `r == (0..3)` (§2.19)
- **Deterministic output.** Given any syntactically valid Blink program, `blink fmt` produces exactly one output. Two developers formatting the same code always get identical results.
- **Variant order is meaning.** `blink fmt` never reorders the variants of an enum, and no auto-fix or refactor tool does so without a request from the user. Variant order sets `to_int()`, the comparison with `Int` and the enum's `Ord` (§3.4 *Tag Operations*, §3.6 *Enum Ord*).

The formatter runs in the compiler daemon.

---

### 8.9 Built-in Package Manager

```sh
blink add acme/serde       # add a dependency
blink remove acme/serde    # remove a dependency
blink update               # update all deps within constraints
blink update acme/serde    # update one dependency
```

One package manager. Mandatory lockfile. Content-addressed storage. Deterministic resolution.

There is no `blink.lock` vs `package-lock.json` vs `yarn.lock` decision. There is no pip vs pipenv vs poetry vs uv decision. There is no npm vs yarn vs pnpm decision. There is `blink add`.

The lockfile (`blink.lock`) is always committed to version control. Builds without a lockfile are an error — not a warning, an error. Reproducible builds are not optional.

The package manager is integrated with the compiler daemon. When you run `blink add`, the daemon immediately re-checks the dependency graph and reports any type conflicts with the new dependency. You find out about incompatibilities at add time, not at build time.

#### 8.9.1 Registry Model

Blink uses a **hybrid registry model**: a central registry for short-name resolution with git URL fallback for unregistered packages.

- **Central registry** — the default source. `blink add acme/http` resolves to the registry.
- **Git URL fallback** — for unregistered or private packages. `blink add acme/pkg --git https://github.com/acme/pkg.git`.
- **Path dependencies** — for local development. `blink add acme/my_lib --path ../my_lib` writes `path = "../my_lib"` in `blink.toml`.

**Identity invariant:** A registered package has exactly one identity regardless of how it is accessed. If `acme/http` is registered, `https://github.com/acme/http.git` resolves to the same package. The registry is the canonical source of truth; git URLs are aliases, not separate packages.

The identity of a package is its `org/name` (§8.9.2). v1 has no registry (§8.9.7), so no tool verifies who owns an org. When the registry comes, it verifies orgs.

#### 8.9.2 Package Naming

A package states its name in `[package].name`, as one string of the form `org/name`:

```toml
[package]
name = "blinklang/sqlite"
version = "0.1.0"
```

- Each segment matches `[a-z][a-z0-9_]*`: a lowercase letter, then lowercase letters, digits and `_`. A segment has no hyphen and no dot.
- A name has one or two segments. A name with two segments is `org/name`. There is no separate `org` field.
- A bare name (one segment, `name = "myapp"`) is valid, but no other package can use a package with a bare name as a dependency (*Dependencies* below).
- The entry file is `src/<last segment>.bl`. For `blinklang/sqlite` it is `src/sqlite.bl`, not `src/blinklang/sqlite.bl`. For the bare name `myapp`, the one segment is the last segment, so the entry file is `src/myapp.bl`.

The invariant: the last segment of `[package].name` = the directory name = the entry filename stem. There is no transformation table (§10.5 *Package Entry Resolution*).

```
sqlite/
  blink.toml        [package].name = "blinklang/sqlite"
  src/
    sqlite.bl       the entry file
    protocol.bl     a module of the package
```

A hyphen, a dot, an upper-case letter, an empty segment or a third segment is `InvalidPackageName` (E1011, §8.9.8). For a hyphen, the help gives the name with `_`: `acme/web-framework` becomes `acme/web_framework`.

**Import path.** The import path of a dependency is its name with `.` for `/`. The last segment binds the qualifier (§10.1 *Qualified Access*), as `import std.http` binds `http`. A longer path names a module of the package under its `src/` (§10.5):

```toml
# app/blink.toml
[package]
name = "myapp"
version = "0.1.0"

[dependencies]
"blinklang/sqlite" = { git = "https://github.com/blinklang/sqlite.git", tag = "v0.1.0" }
```

```blink pending
// app/src/myapp.bl
import std.db
import blinklang.sqlite               // sqlite/src/sqlite.bl, binds `sqlite`
import blinklang.sqlite.protocol      // sqlite/src/protocol.bl, binds `protocol`

fn setup() -> Result[(), DBError]
    ! FS.Read, FS.Write, FS.Delete, Time.Read, Time.Sleep, Rand, Async {
    with sqlite.connect("app.db")? {
        db.exec(t"CREATE TABLE users (name TEXT)")?
    }
    Ok(())
}
```

A bare import never finds a dependency. `import sqlite` names only a local `src/sqlite.bl`, as `import toml` never finds the stdlib (§10.7). The E1200 help names the dependency that the author can mean (§10.5).

**Dependencies.** Each key in `[dependencies]` and `[dev-dependencies]` is the `org/name` of the dependency. A TOML bare key cannot hold `/`, so the key is quoted: `"blinklang/sqlite" = { ... }`. An unquoted key is `TomlSyntax` (E1024), and its help says to quote the key (§8.9.8). Three rules apply to each dependency:

- The key must be a valid `org/name`. A key that is not is E1011 at the key.
- The `[package].name` of the dependency must be `org/name`. A dependency with a bare name is E1011, reported at the consumer (§8.9.8). No tool knows which packages depend on a package, so the rule is about the dependency, and a package with a bare name builds on its own.
- The key must be equal to the `[package].name` of the dependency. A key that is not equal is `DependencyNameMismatch` (E1026, §8.9.8). `blink add` checks this after it fetches the package, and every build and every lock checks it again.

**Reserved orgs.** Two orgs are reserved: `std`, the bundled standard library (§10.7), and `blink`, the compiler pseudo-modules (§10.7). A package that declares either org (`name = "std/x"`) is E1011, and a dependency key that names either org is E1011. This list is closed. A new reserved org is a change to this specification and needs a panel vote.

**Why the org exists.** The org is part of the identity of a package and of its import path. `acme/json` and `zed/json` are two packages, and one program can use both (§10.5 shows the `as` alias that their imports need). Each import shows the org that the package declares, so a reader sees where a module comes from. v1 does not verify who owns an org: any git or path package can declare any org. The lockfile records the org as data (§8.9.6). A verified trust scope for each org is deferred to the registry (§8.9.1).

#### 8.9.3 `blink.toml` Full Schema

```toml
[package]
name = "acme/myapp"          # org/name, or a bare name for a package that is not a dependency (required, §8.9.2)
version = "0.1.0"            # semver (required)
edition = "2026"             # language edition (optional, default: latest)
description = "My app"       # human-readable (optional)
license = "MIT"              # SPDX identifier (optional)
repository = "https://..."   # source URL (optional)

[dependencies]
"acme/http" = "1.2"                                       # registry, caret constraint
"acme/json" = "~1.0"                                      # registry, tilde constraint
"acme/auth" = { version = "0.5", features = ["oauth"] }   # registry with features
"internal/lib" = { git = "https://github.com/org/lib.git", tag = "v1.0" }  # git dep
"local/utils" = { path = "../utils" }                     # path dep

[dev-dependencies]
"acme/bench" = "0.3"

[capabilities]
required = ["Net.Connect", "Net.DNS"]         # always needed
optional = ["IO.Log"]                         # only if caller provides handler

[test]                                        # §8.10.7 test runner limits
timeout = "30m"                               # time limit of each test binary (optional, default "10m")

[native-dependencies]                         # §9.1.2 native C library resolution
sodium = { type = "system" }                  # links -lsodium, must be on target
mylib = { type = "vendored", path = "vendor/mylib.c" }  # compiled from source

[alternatives]                                # §4.10 alt-effect registrations
Net.Connect = "mock-http"                     # test alternative
```

**Dependency keys:** Each key in `[dependencies]` and `[dev-dependencies]` is the quoted `org/name` of the dependency, equal to its `[package].name` (§8.9.2).

**Dependency source table:** Each dependency specifies exactly one source — `version` (registry), `git`, or `path`. Combining sources is an error. An entry with no source is an error too (`MissingDependencySource`, §8.9.8).

#### 8.9.4 Version Constraints

| Syntax | Meaning | Example |
|--------|---------|---------|
| `"1.2"` | Caret (default): `>=1.2.0, <2.0.0` | Compatible updates within major |
| `"~1.2"` | Tilde: `>=1.2.0, <1.3.0` | Patch-level updates only |
| `"=1.2.3"` | Exact: only `1.2.3` | Pinned version |
| `">=1.0, <2.0"` | Explicit range | Manual bounds |

**Caret is the default** because it expresses the semver contract directly: "any compatible version." Most dependencies should use bare `"1.2"`.

**Pre-1.0 rule:** For versions `0.x.y`, the minor version is treated as breaking. `"0.2"` means `>=0.2.0, <0.3.0`. This matches the convention that pre-1.0 packages break APIs on minor bumps.

#### 8.9.5 Resolution Algorithm

Blink uses **Minimal Version Selection (MVS)**:

- Given a set of version constraints, MVS selects the **oldest version** that satisfies all constraints.
- Resolution is **deterministic without a lockfile**. The same `blink.toml` always resolves to the same versions, regardless of what versions exist on the registry at resolution time.
- There is **no SAT solver**. MVS resolution is a simple graph walk — O(n) in the dependency graph size. It cannot fail due to solver timeouts or heuristic differences.

**Why oldest, not newest:** Newest-version resolution is non-deterministic — it depends on what versions are published at resolution time. Two developers resolving on different days get different versions. MVS eliminates this: the resolved version depends only on what the dependency *declared*, not on what exists.

`blink update` explicitly upgrades dependencies to the newest version satisfying constraints. This is the only operation that changes resolved versions — it is intentional, not incidental.

`blink update acme/http` upgrades one dependency. `blink update` upgrades all. Both update the lockfile.

#### 8.9.6 `blink.lock` Schema

```toml
[metadata]
lockfile-version = 1
blink-version = "0.1.0"
generated = "2026-01-15T10:30:00Z"

[[package]]
name = "acme/http"
version = "1.2.0"
source = "registry"
hash = "sha256:abc123..."
capabilities = ["Net.Connect", "Net.DNS"]

[[package]]
name = "acme/json"
version = "1.0.3"
source = "registry"
hash = "sha256:def456..."
capabilities = []

[[package]]
name = "internal/lib"
version = "1.0.0"
source = "git:https://github.com/org/lib.git#a1b2c3d"
hash = "sha256:789ghi..."
capabilities = ["FS.Read"]
```

The `name` of each entry is the `org/name` that the package declares (§8.9.2). The lockfile records the org as data. v1 does not verify it.

Git dependencies are **pinned to commit hash** in the lockfile, ensuring reproducibility even if tags or branches move.

The `hash` field is the content hash of the package source. The package manager verifies hashes on every build — a tampered dependency is a build error.

Capability declarations in the lockfile enable `blink audit` to detect capability escalation without fetching package source (§4.9).

#### 8.9.7 MVP Scope

v1 ships with **path and git dependencies only**. No registry infrastructure is required for the initial release.

```toml
# v1 blink.toml — no registry deps
[package]
name = "myapp"
version = "0.1.0"

[dependencies]
"acme/my_lib" = { path = "../my_lib" }
"acme/pkg" = { git = "https://github.com/acme/pkg.git", tag = "v0.1" }
```

The `blink.toml` schema is **forward-compatible**: adding `version = "1.0"` registry deps in v2 requires no schema changes. The registry is an additional source, not a replacement. The schema reserves `version` now; §8.9.8 sets what a toolchain does with a key that this specification does not define.

The import path of a dependency is its `org/name` with `.` for `/`: the package `acme/my_lib` is `import acme.my_lib` (§8.9.2, §10.5). Local modules shadow dependencies with the same path, with compiler warning W1000 (§10.5).

#### 8.9.8 Manifest Diagnostics

**Positions.** Each diagnostic about `blink.toml` gives a line and a column in `blink.toml`. The span depends on what is wrong:

| Fault | Span |
|-------|------|
| A bad value | the value token, quotes included |
| A bad key | the key |
| A bad section | the `[header]` |
| A missing key | the `[header]` of the section that lacks it |
| A missing section (no `[package]`) | line 1, column 1, zero width |
| A dependency with no source | the token that names the dependency: the key for the inline form, the whole `[header]` for the table form (`[dependencies."local/utils"]`, quoted dotted segments included) |
| A TOML syntax error | the first token the parser cannot read (an unclosed string: the opening quote) |
| A table or key defined twice | the second definition, with a `note:` at the first |

There is no fallback position: every manifest diagnostic points at the token at fault, or, when the fault is an absent token, at the position that this table gives.

**Unknown sections.** A top-level section that this specification does not define is the warning `UnknownManifestSection` (W1001). §8.9.3 defines most sections, and §4.16.8 defines `[lints]`. The span is the `[header]`. When a defined section name is close to the unknown one, the help line offers it:

```toml
[dependecies]                # warning[UnknownManifestSection]: help: did you mean `[dependencies]`?
"local/utils" = { path = "../utils" }
```

W1001 is a warning, so a manifest written for a newer toolchain still builds (§8.9.7). `--strict` and a `[lints]` entry can make it an error, as for any warning.

A misspelled section often causes a second error later: the compiler does not see the dependencies in it. When W1001 fired in the same build, `ModuleNotFound` (E1200) and `PackageNotDeclared` (E1052) each add a `note:` that points at the unknown section.

**Unknown keys.** Some tables have keys that this specification fixes. These tables are *closed*: `[package]`, `[capabilities]`, `[test]`, each dependency entry (the inline table of a key in `[dependencies]` or `[dev-dependencies]`) and each native-dependency entry (§9.1.2). Their keys are the keys that §8.9.3 and §9.1.2 list. The keys of `[dependencies]`, `[dev-dependencies]`, `[native-dependencies]`, `[alternatives]` and `[lints]` are names, and the checks for those names apply (for `[lints]`, §4.16.8 and E0842); the rules below do not apply to them.

A field that picks a build input is an error. Other unknown keys are warnings:

- An unknown key in `[package]`, `[capabilities]` or `[test]` is the warning `UnknownManifestKey` (W1002). The toolchain reads the section without the key. `--strict` and a `[lints]` entry can make W1002 an error, as for W1001.
- An unknown field in a dependency entry or a native-dependency entry is the error `UnknownDependencyField` (E1014). No `[lints]` entry changes it. These fields choose what the toolchain fetches, compiles or links, so a field that the toolchain ignores builds a different program. For example, if `tga` stands for `tag`, the toolchain fetches the default branch and `blink.lock` pins it. The message has one `note:` line that gives this reason.

Both diagnostics span the key. The help line offers the nearest key of the same table (ERROR_CATALOG.md, *Conventions*). A key of another table is never a candidate. The exception is a `memory` or `processes` key in `[test]`: its help line names the flag, `--memory <size>` or `--processes <count>` (§8.10.7).

```toml
[package]
name = "x"
version = "0.1.0"
nmae = "y"
```

```
warning[UnknownManifestKey]: `[package]` has no key `nmae`
 --> blink.toml:4:1
  |
4 | nmae = "y"
  | ^^^^
  = help: did you mean `name`?
```

```toml
[dependencies]
"internal/lib" = { git = "https://github.com/org/lib.git", tga = "v1.0" }
```

```
error[UnknownDependencyField]: dependency entry has no field `tga`
 --> blink.toml:2:60
  |
2 | "internal/lib" = { git = "https://github.com/org/lib.git", tga = "v1.0" }
  |                                                            ^^^
  = help: did you mean `tag`?
  = note: an unknown field changes what is built, so it is never ignored
```

W1002 keeps a manifest that a newer toolchain wrote building on an older toolchain, when the new key is metadata (§8.9.7). A new entry field is added to this specification before any toolchain reads it, as `version` was (§8.9.7). An older toolchain stops on a field that it cannot honour.

Each unknown key gets its own diagnostic, in source order. The toolchain checks the whole manifest before the load fails on E1014. The section check comes first: a section that W1001 reports gets no key diagnostic, also when a dotted key at the top level opens that section.

**Edition value.** The `edition` value must name an edition that this toolchain knows (§8.16.1). There is no fallback edition: the toolchain never checks a package under an edition that its manifest does not name. A manifest with no `edition` keeps the default (§8.16.1). The check runs for each package in the dependency graph. The span is the value token. Two errors cover the faults:

| Value | Error | Help |
|-------|-------|------|
| A string of four digits that is a year after the newest edition this toolchain knows (`"2099"`) | `UnsupportedEdition` (E1017) | install a newer `blink`; `blink editions` lists the editions this one knows |
| Any other value: a string that is not a year, a year before the first edition, a year at or below the newest known edition that names no edition, or a value that is not a string | `InvalidEdition` (E1018) | the nearest known edition (ERROR_CATALOG.md, *Conventions*; the candidates are the known editions); `blink editions` lists them |

`UnsupportedEdition` means that the file may be correct and this toolchain is too old. The message names the version of this toolchain and the newest edition that it knows. The help never offers a lower edition, and the error has no machine-applicable fix: a lower edition checks the package under rules that its author did not choose.

`InvalidEdition` means that the file is wrong for every toolchain. A TOML integer that names a known edition (`edition = 2026`) has a machine-applicable fix that quotes it. No other case has a machine-applicable fix.

```toml
[package]
name = "x"
version = "0.1.0"
edition = "2099"
```

```
error[UnsupportedEdition]: this blink does not know edition "2099"
 --> blink.toml:4:11
  |
4 | edition = "2099"
  |           ^^^^^^ blink 0.57.0 knows editions up to 2026
  |
  = help: install a newer `blink`; `blink editions` lists the editions this one knows
```

```toml
[package]
name = "x"
version = "0.1.0"
edition = 2026
```

```
error[InvalidEdition]: `edition` must be a string
 --> blink.toml:4:11
  |
4 | edition = 2026
  |           ^^^^
  |
  = help: write the edition as a string: `"2026"`
```

Neither error is a warning. No `@allow` and no `[lints]` entry lowers it; such an entry is `NotAWarningName` (E0847), as for any error.

When the manifest at fault belongs to a dependency, the error gets the `note:` and the chain of *Dependency manifests* below. The help also offers to pin a release of the dependency that uses an edition this toolchain knows.

```
error[UnsupportedEdition]: this blink does not know edition "2099"
 --> ../vendor/crypto/blink.toml:4:11
  |
4 | edition = "2099"
  |           ^^^^^^ blink 0.57.0 knows editions up to 2026
  |
  = note: `acme/crypto` is a dependency of `acme/auth` (../vendor/auth/blink.toml:9:1); chain: acme/app -> acme/auth -> acme/crypto
  = help: install a newer `blink`, or pin a release of `acme/crypto` that uses an edition this blink knows
```

W1001 and unknown-key diagnostics in the same manifest are still reported. For `UnsupportedEdition` only, each such warning adds a `note:` at the `edition` value. The note states a fact and nothing more: `this manifest names edition 2099, which this blink does not know`. For `InvalidEdition`, the warning has no note.

`blink fmt` still formats a package with an edition error. The language server reports the error and does not type-check that package. `blink migrate --edition <year>` and `blink editions --edition <year>` give the same two errors for a year that names no known edition; the span is the argument (§8.16.3, §8.16.4).

**TOML syntax.** `TomlSyntax` (E1024) is the one code for a TOML file that does not parse. Every TOML file that the toolchain reads uses it: `blink.toml`, `audits.toml` (§9.1) and `blink.lock` (§8.9.6). The message names the file. A file that does not parse gives no data: a `blink.toml` that does not parse stops the load, and an `audits.toml` that does not parse gives no audit records. The build fails. The `.bl` files are still checked in the same run.

A TOML file that is there but cannot be read is a different fault: it is `FileReadFailed` (E1025), for the same three files (§10.5 *Files That Exist but Cannot Be Read*). The diagnostic has no span, and its message names the file. A file that is not there is not E1025.

```
$ chmod 000 blink.toml && blink check src/main.bl
error[FileReadFailed]: read blink.toml: Permission denied
```

The toolchain reports the first syntax error of a file and nothing else about that file. A table or a key that the file defines twice is also `TomlSyntax`, never a merge. The span is the second definition, and a `note:` names the position of the first. The toolchain reports duplicates only when the file has no other syntax error. In a file that parses, it reports every duplicate table and every duplicate key, in source order.

```toml
[package]
name = "app"
name = "app2"
```

```
error[TomlSyntax]: the key `name` is defined twice in the table `package`
 --> blink.toml:3:1
  |
3 | name = "app2"
  | ^^^^ second definition
  |
  = note: first defined at blink.toml:2:1
```

```toml
[package]
name = "app
```

```
error[TomlSyntax]: unclosed string in blink.toml
 --> blink.toml:2:8
  |
2 | name = "app
  |        ^ the string starts here and has no closing `"` on this line
```

A TOML bare key holds only letters, digits, `_` and `-`, so a dependency key with `/` must be quoted (§8.9.2). For an unquoted key that holds `/`, the help says to quote the key:

```toml
[dependencies]
blinklang/sqlite = { git = "https://github.com/blinklang/sqlite.git", tag = "v0.1.0" }
```

```
error[TomlSyntax]: a bare key cannot hold `/` in blink.toml
 --> blink.toml:2:10
  |
2 | blinklang/sqlite = { git = "https://github.com/blinklang/sqlite.git", tag = "v0.1.0" }
  |          ^ a bare key holds only letters, digits, `_` and `-`
  |
  = help: quote the key: `"blinklang/sqlite" = { ... }`
```

**Reporting.** The toolchain checks the whole manifest and reports every manifest error before the load fails. After a manifest error the toolchain prints no further line about the failed load. The toolchain may print one line that gives the count of errors. That line is not a diagnostic: it does not start with `error:` and it names no fault.

**Dependency manifests.** This rule is for every manifest error. When the manifest at fault is a dependency's, the error adds a `note:` with a span on the dependency's entry in the dependent manifest. When the dependency is not direct, the note also gives the chain from the root on one line, for example `myapp -> auth -> crypto`. The chain is the shortest path. Among paths of equal length, it is the first in declaration order.

**Package keys.** `MissingManifestKey` and `InvalidPackageVersion` are errors of category Manifest. No `@allow` entry and no `[lints]` entry lowers them (`NotAWarningName`, E0847, as for any error).

- `MissingManifestKey` (E1019): the manifest has no `[package]` section, or `[package]` lacks `name` or `version`. With no `[package]` section, the toolchain reports one diagnostic, at line 1, column 1. When `[package]` lacks both keys, it reports one diagnostic for each key, each at the `[package]` header. This code covers only these absent keys. An empty value is not this code.
- An empty `name`, a `name` that is not a string, and a `name` that breaks the grammar of §8.9.2 are `InvalidPackageName` (E1011). The span is the value. The message for the empty case says that the package name is empty. *Package names* below gives every case of E1011.
- `InvalidPackageVersion` (E1020): `version` is empty, is not a string, or is not a SemVer 2.0.0 version. The span is the value. The help says that `"1.2"` is a dependency constraint (§8.9.4) and not a package version. For `"1"` and `"1.2"`, the help gives the padded version (`"1.0.0"`, `"1.2.0"`). That edit is not machine-applicable, because the author can mean another version.
- When an unknown-key diagnostic fired in `[package]`, and that unknown key is the nearest-name match (ERROR_CATALOG.md, *Conventions*) for the missing key, `MissingManifestKey` adds a `note:` at the unknown key. Its help then says to rename the key (``rename `nmae` to `name` ``). An unknown key that is not the nearest-name match, such as `homepage`, gets no note. If the renamed key has a bad value, the next run reports `InvalidPackageName` or `InvalidPackageVersion`.

```toml
[package]
version = "0.1.0"
```

```
error[MissingManifestKey]: `[package]` has no `name`
 --> blink.toml:1:1
  |
1 | [package]
  | ^^^^^^^^^ `name` is required
  = help: add `name = "myapp"` under `[package]`
```

```toml
[package]
name = "myapp"
version = "1.2"
```

```
error[InvalidPackageVersion]: `"1.2"` is not a SemVer 2.0.0 version
 --> blink.toml:3:11
  |
3 | version = "1.2"
  |           ^^^^^ expected MAJOR.MINOR.PATCH
  = help: `"1.2"` is a dependency constraint (§8.9.4), not a package version; write `"1.2.0"`
```

**Dependency sources.** An entry takes exactly one source (§8.9.3). Both codes below are errors of category Manifest, and no `@allow` or `[lints]` entry lowers them. A later source kind uses these two codes. There is no third code for a wrong source.

- `MissingDependencySource` (E1021): the entry has no source. The message says that the dependency "has no source". The help lists the sources that this toolchain supports; a v1 toolchain lists `path` and `git` (§8.9.7). Some keys belong to some sources only. Today the only such key is `tag`, and only `git` takes it. When the entry holds such a key, the help names every source that takes the key (today `git` alone). The toolchain checks the whole entry before it reports this error. When an unknown-field diagnostic fired in the same entry, and that field is the nearest-name match for a source key, this error adds a `note:` at that field. The candidates are source keys only. The two errors have one repair: rename the field. The help says so.
- `ConflictingDependencySources` (E1022): the entry has two or more sources. The primary span is the second source key in source order. Each other source key has a label in the same snippet, and the number of labels has no limit. The help says that an entry takes exactly one source and asks the user to keep one. It never picks which source to keep, and the error has no machine-applicable fix.

```toml
[dependencies]
"local/utils" = { path = "../utils", git = "https://example.com/utils.git" }
```

```
error[ConflictingDependencySources]: dependency `local/utils` has two sources
 --> blink.toml:2:38
  |
2 | "local/utils" = { path = "../utils", git = "https://example.com/utils.git" }
  |                   ----               ^^^ second source
  |                   |
  |                   first source
  = help: a dependency takes exactly one source; keep one of `path` and `git`
```

```toml
[dependencies]
"local/utils" = { pth = "../utils" }
```

```
error[MissingDependencySource]: dependency `local/utils` has no source
 --> blink.toml:2:1
  |
2 | "local/utils" = { pth = "../utils" }
  | ^^^^^^^^^^^^^ needs one source
  = note: blink.toml:2:19: the unknown field `pth` may be the misspelled `path`
  = help: rename `pth` to `path`
```

**Package names.** `InvalidPackageName` (E1011) is an error. No `@allow` or `[lints]` entry lowers it. It has four cases:

| Case | Span |
|------|------|
| `[package].name` is empty, is not a string, has a segment that does not match `[a-z][a-z0-9_]*`, or has more than two segments | the value |
| `[package].name` names a reserved org, `std` or `blink` (§8.9.2) | the value |
| A key in `[dependencies]` or `[dev-dependencies]` is not a valid `org/name`, or names a reserved org | the key |
| The `[package].name` of a dependency is a bare name | the key of the dependency in the consumer's `blink.toml` |

For a hyphen, the help gives the name with `_` for each `-`. In `blink add`, this help is a machine-applicable fix.

```toml
[package]
name = "acme/web-framework"
version = "0.1.0"
```

```
error[InvalidPackageName]: `acme/web-framework` is not a valid package name
 --> blink.toml:2:8
  |
2 | name = "acme/web-framework"
  |        ^^^^^^^^^^^^^^^^^^^^ a segment holds `-`
  |
  = help: each segment matches `[a-z][a-z0-9_]*`; write `"acme/web_framework"`
```

```toml
[package]
name = "std/x"
version = "0.1.0"
```

```
error[InvalidPackageName]: the org `std` is reserved
 --> blink.toml:2:8
  |
2 | name = "std/x"
  |        ^^^^^^^ `std` names the standard library
  |
  = help: the orgs `std` and `blink` are reserved; use an org of your own, such as `"you/x"`
```

A bare name on a dependency is reported at the consumer, because only the consumer uses the package as a dependency (§8.9.2). `blink add` reports it after the fetch and writes nothing to `blink.toml` or `blink.lock`. A build reports it too. The message names the path or the URL of the dependency, and the help gives the edit that the author of the dependency makes. When the name of a dependency is bare, the toolchain reports E1011 and not E1026 for that entry.

```toml
[dependencies]
"you/utils" = { path = "../utils" }
```

`../utils/blink.toml` has `name = "utils"`:

```
error[InvalidPackageName]: the dependency at `../utils` has the bare name `utils`
 --> blink.toml:2:1
  |
2 | "you/utils" = { path = "../utils" }
  | ^^^^^^^^^^^ the `[package].name` of this dependency has no org
  |
  = note: ../utils/blink.toml:2:8: name = "utils"
  = help: a dependency's `[package].name` must be `org/name`; in ../utils/blink.toml, write `name = "you/utils"`
```

**Dependency names.** `DependencyNameMismatch` (E1026) is an error of category Manifest. No `@allow` or `[lints]` entry lowers it. A key in `[dependencies]` or `[dev-dependencies]` must be equal to the `[package].name` of the dependency (§8.9.2). The toolchain checks this at three times:

- `blink add` checks it after it fetches the package. On a mismatch it writes nothing to `blink.toml` or `blink.lock`.
- Each lock checks it again, for example `blink update`. A git tag can move to a commit that declares another name.
- Each build checks it again, for example after an edit of a key by hand. The build reads the fetched or locked copy of the dependency. It never reads the network.

The span is the key. The message names the key and the name that the package declares. A `note:` names the source: the path, or the git URL and its ref (`tag`, `branch` or `rev`). The help gives the `blink add` command with the name that the package declares.

```toml
[dependencies]
"blinklang/sqlite" = { git = "https://github.com/acme/sqlite.git", tag = "v0.1.0" }
```

The package at that tag has `name = "acme/sqlite"`:

```
error[DependencyNameMismatch]: dependency key `blinklang/sqlite` is not the package name `acme/sqlite`
 --> blink.toml:2:1
  |
2 | "blinklang/sqlite" = { git = "https://github.com/acme/sqlite.git", tag = "v0.1.0" }
  | ^^^^^^^^^^^^^^^^^^ the package at this source declares `name = "acme/sqlite"`
  |
  = note: source: https://github.com/acme/sqlite.git, tag v0.1.0
  = help: the key must be the name of the package: remove this entry, then run `blink add acme/sqlite --git https://github.com/acme/sqlite.git --tag v0.1.0`
```

---

### 8.10 Built-in Test Runner

Tests in Blink are not a library. They are first-class syntax — `test` blocks are part of the grammar, understood by the parser, type-checked by the compiler, and run by the built-in test runner.

```blink
fn add(a: Int, b: Int) -> Int {
    a + b
}

test "add returns sum" {
    assert_eq(add(1, 2), 3)
    assert_eq(add(-1, 1), 0)
    assert_eq(add(0, 0), 0)
}

test "add is commutative" {
    prop_check(fn(a: Int, b: Int) {
        assert_eq(add(a, b), add(b, a))
    })
}
```

`blink test` builds each file as a test build (§2.20), so the file's tests are in the program that it runs.

**Why first-class syntax, not a library:**

- The compiler knows about tests. It can type-check test bodies against the function under test, catch type mismatches in assertions at compile time, and provide structured test output in the same JSON format as diagnostics.
- `prop_check` for property-based testing is built-in. The AI doesn't need to pick a property testing library, learn its API, or manage its dependency.
- Doc-tests in `///` comments are compiled and run:

```blink
/// Parses a string to an integer.
///
/// ```
/// assert_eq(parse_int("42"), Ok(42))
/// assert_eq(parse_int("nope"), Err(ParseError))
/// ```
fn parse_int(s: Str) -> Result[Int, ParseError] {
    // ...
}
```

**Test output is structured JSON:**

```sh
blink test --json
```

The output is NDJSON: one complete JSON object per line. Each line has a `record` key that names its kind:

| `record` | Written | Carries |
|----------|---------|---------|
| `"test"` | when a test ends | `file`, and the test record described below |
| `"file"` | when a test file ends, or when it does not build | `file`, `outcome`, `summary`, and the fields of its outcome (§8.10.5) |
| `"run"` | last, once | `summary` for all tests, and `files` (§8.10.5) |

```json
{"record": "test", "file": "tests/test_auth.bl", "name": "login succeeds with valid credentials", "status": "passed", "duration_ms": 12}
{"record": "test", "file": "tests/test_db.bl", "name": "connect and query", "status": "failed", "cause": "propagated_error", "error": {"message": "connection refused: 127.0.0.1:5432", "error_type": "pg.ConnectError"}, "span": {"file": "tests/test_db.bl", "line": 12, "col": 21}}
{"record": "test", "file": "tests/test_auth.bl", "name": "login rejects after rate limit", "status": "failed", "cause": "assertion", "assertion": "assert_eq(result, Err(RateLimit))", "expected": "Err(RateLimit)", "actual": "Ok(AuthSuccess { ... })", "introspection": [], "omitted": [], "span": {"file": "src/auth.bl", "line": 58, "col": 5}}
{"record": "test", "file": "tests/test_auth.bl", "name": "session token decodes", "status": "panicked", "message": "unwrap called on None", "span": {"file": "src/auth.bl", "line": 91, "col": 17}}
{"record": "file", "file": "tests/test_db.bl", "outcome": "ran", "summary": {"total": 1, "passed": 0, "failed": 1, "panicked": 0, "skipped": 0, "duration_ms": 31}}
{"record": "file", "file": "tests/test_auth.bl", "outcome": "ran", "summary": {"total": 3, "passed": 1, "failed": 1, "panicked": 1, "skipped": 0, "duration_ms": 340}}
{"record": "run", "summary": {"total": 4, "passed": 1, "failed": 2, "panicked": 1, "skipped": 0, "duration_ms": 352}, "files": {"total": 2, "ran": 2, "build_failed": 0, "aborted": 0}}
```

The AI reads structured test failures the same way it reads structured compiler errors — exact location, expected vs actual values, no string parsing.

**Stream rules.**

- A `test` line is final when it is written. No later line changes or removes it.
- Test files run in parallel, so lines from different files interleave. The lines of one file keep their order, and that file's `file` line comes after all of its `test` lines. A consumer groups `test` lines by `file`, not by position.
- A consumer ignores a line whose `record` value it does not know. This rule applies to `record` only. `status`, `cause` and `outcome` are closed enums.
- `blink test` on one file writes the same lines as on a directory.

**Failure `cause` discriminator.** Records with `"status": "failed"` carry a `cause` field whose value is one of a closed enum:

| `cause` value | Meaning |
|--------------|---------|
| `"assertion"` | An `assert*` built-in failed, or a `debug_assert` failed in a debug build (§2.20 `debug_assert`). The record carries `assertion`, `expected`/`actual`, `introspection` and `omitted` fields (§2.20 Assertion Failure Output, *Sub-expression Values*). On the record for a failed `assert*` call, `introspection` and `omitted` are always present, `[]` when empty. |
| `"propagated_error"` | The test body — **or a `prop_check` property closure** (§2.20 Error Propagation, Property-Based Testing) — returned `Err(TestError { ... })` via `?` propagation. The record carries an `error` object with `message` (the `Display`-rendered error string) and `error_type` (the static name of the source error type at the `?` site). When the failure comes from a property closure, the record *additionally* carries the property failure fields (`seed`, `shrunk_input`, `reproduce`); the `cause` axis (assertion vs propagated error) is orthogonal to whether the test is a property, so no new `cause` value is added. |

`"status": "panicked"` and `"status": "skipped"` records have no `cause` field — the status itself identifies the path. The four top-level statuses (`passed | failed | panicked | skipped`) remain unchanged.

**Panicked records.** A panic that escapes a test body — one that no `assert_panics` catches (§2.20) — gives the test `"status": "panicked"`. The runner records the panic and continues with the next test. `"failed"` means the test found a bug; `"panicked"` means the test itself is broken (§2.20). A `panicked` record carries:

| Field | Meaning |
|-------|---------|
| `message` | The panic message, unchanged. |
| `span` | Where the panic fired, in the same shape as the `span` of a `failed` record. Present only when the runtime knows the location. |

A `panicked` record has no `cause`, no `error` object and no `assertion` fields. It never carries a placeholder location such as `line: 0`: when the location is not known, `span` is absent.

`message` and `span` have one meaning on every status that carries them: `message` is the text of the outcome, and `span` is where the outcome fired.

A `failed` or `panicked` record of a test that calls `for_each` can also carry `case`, the label of the case that supplied the outcome. A `cases` entry carries the payload of its own status. Both rules are in §8.10.2, *Table-driven tests: `for_each`*.

**Summary and exit code.** The `summary` object on every `file` line and on the `run` line always carries all six keys — `total`, `passed`, `failed`, `panicked`, `skipped`, `duration_ms` — even when a count is `0`. The counts partition the `test` lines it covers:

```
total = passed + failed + panicked + skipped
```

A test counts once, under the status of its record. A `file` summary covers the `test` lines of that file; the `run` summary covers all `test` lines. The test binary exits non-zero when `failed + panicked > 0`. An unexpected pass counts as `failed` (§8.10.6). A panic has no exit code of its own: the runner frame takes the panic (§4.7.2), so the exit code 101 of an uncaught panic (§2.20) does not apply, and no panic hook runs. `blink test` exits `1` when `failed + panicked + files.build_failed + files.aborted > 0`, and `0` otherwise. It exits `2` for a usage error, before any file builds. A path that does not exist and a directory with no test file are usage errors (§8.10.5, §8.10.7).

**Human-readable output.** The per-test line for a panicked test uses the word `PANIC`, and the panic message follows it:

```
test session token decodes ... PANIC
  unwrap called on None
  at src/auth.bl:91:17
```

The summary line always shows `passed` and `failed`. It shows `panicked` and `skipped` only when their count is above `0`:

```
11 passed, 2 failed, 1 panicked (of 14)
```

**Cleanup warnings.** A record of any status can carry a `cleanup_warnings` array. Each entry is `{"code": "E0824", "message": <cleanup panic message>}`. When a cleanup (`exit(false)` or `close()`) panics during a catchable unwind, the runner adds an entry and does not change the status (§4.7.2, E0824; cleanup in §5.5). A cleanup that fails an assertion adds an entry only when the unwind already carries a failure (an assertion failure or an E0832 mismatch); the message then holds the full text of the assertion failure. With no earlier failure, the cleanup assertion fails the test and adds no entry (§4.7.2, *Cleanup that fails an assertion*). The test keeps one record. This includes a panic in cleanup while an armed `assert_panics` unwinds: the expected panic sets the status (`passed`, or `failed` under E0832), and the cleanup panic is an E0824 entry on that record, not a separate `panicked` record:

```json
{"name": "rejects bad header", "status": "passed", "duration_ms": 2,
 "cleanup_warnings": [{"code": "E0824", "message": "close on released handle"}]}
```

The human output prints one line per entry under the test's result line, for every status, passing tests included:

```
test rejects bad header ... ok
  warning: E0824 cleanup panicked during unwind: close on released handle
```

A deadlock panic in a cleanup that runs after `?` or `return` is not a cleanup warning. It sets the status to `panicked` (§4.13 *A deadlock in a cleanup*).

**Other panics.** A test can spawn tasks, and more than one of them can panic or fail an assertion. The first one that the runtime records is the result of the test (§4.13 *More than one outcome*). Each later one is an entry in the `other_panics` array, in the order recorded. An entry holds the `message` and, when known, the `span`, as a `panicked` record does. For a failed assertion, `message` holds the full text of the failure. The field is absent when there is no such entry. It can be on a record of any status, and it does not change the status or the exit code:

```blink
test "two bad rows" {
    async.scope {
        async.spawn(fn() { panic("no id") })
        async.spawn(fn() { panic("bad row") })
    }
}
```

If the two tasks panic at the same time, one record holds both:

```json
{"name": "two bad rows", "status": "panicked", "duration_ms": 1,
 "message": "no id", "span": {"file": "t.bl", "line": 3, "col": 28},
 "other_panics": [{"message": "bad row", "span": {"file": "t.bl", "line": 4, "col": 28}}]}
```

```
test two bad rows ... PANIC
  no id
  at t.bl:3:28
  also panicked: bad row at t.bl:4:28
```

On another run `bad row` can be first, or the stop can end one task before it panics, and then the record has no `other_panics`.

`cleanup_warnings` and `other_panics` do not overlap. A fault in `exit()` or `close()` goes in `cleanup_warnings`, also when a stopped task runs that cleanup. A fault in any other code of a task goes in `other_panics`.

A signal crash (for example `SIGSEGV`) is not a Blink panic and gives no `test` line. It ends the test binary, and the `file` line reports it with `outcome: "aborted"` (§8.10.5). A limit that ends the binary (§8.10.7) gives the same `outcome`.

```sh
blink test                       # run all tests
blink test --filter "auth"       # run tests matching pattern
blink test --prop                # run only property tests
blink test --doc                 # run only doc-tests
blink test --coverage            # with coverage report (JSON)
blink test --timeout 30m         # change the time limit of each test binary (§8.10.7)
```

**Which files `blink test <path>` runs.** A path on the command line names a directory or a file. A path that names neither (for example `/dev/null` or a FIFO) is a usage error (§8.10.7). `blink test` searches a directory for test files. It takes a file that you name as given.

- A *test file* is a `.bl` file with a top-level `test` declaration. This is a fact about the syntax of the file. A `test.failing` declaration (§8.10.6) counts as a `test` declaration, so a file whose only test is a `test.failing` is a test file. The word `test` in a string or in a comment does not make a test file.
- A directory walk goes into every subdirectory. It skips two things. It skips a file or directory whose name starts with `.`. It skips the `build/` directory at the project root, where the tool writes its output. These skips apply only to entries that the walk finds. A path that you name is always taken: `blink test .ci/` walks `.ci/`, and `blink test build/` at the project root walks that `build/`. The project root is the package root that §10.5 *Project root discovery* finds for the path. A directory named `build` at any other place is walked like any other directory. When no `blink.toml` is above the path, there is no package root, and the walk skips only the names that start with `.`.
- A file that you name is not searched. It runs even if it has no `test` declaration. It gives one `file` line with `outcome: "ran"` and total `0` (§8.10.5), and the exit code is `0`.

```
app/
  blink.toml
  .git/               skipped: the name starts with "."
  build/              skipped: the build directory at the project root
  src/
    build/            walked: it is not at the project root
      test_gen.bl
    test_main.bl

notests/
  lib.bl              has no test declaration
```

```sh
blink test app/               # runs src/build/test_gen.bl and src/test_main.bl
blink test app/.ci/           # walks .ci/: a named path is always taken
blink test app/build/         # walks the build/ at the project root: a named path is always taken
blink test notests/lib.bl     # exit 0: one file line "ran" with total 0, then the run line
blink test notests/           # exit 2: the directory holds no test file (§8.10.7)
```

#### 8.10.1 Test Effect Handlers: `capture_log`

A test block holds the built-in effects as `main` does (§2.20), so a test needs a handler only to replace one, for example to collect `IO.Log` messages. The `std.testing` module provides `capture_log` — a handler factory that intercepts `io.log()` calls and collects messages into a list for assertion.

```blink
import std.testing.{capture_log}

fn process_order(id: Int) -> Result[Receipt, OrderError] ! DB.Read, DB.Write, IO.Log {
    io.log("Processing order {id}")
    let order = db.read(t"SELECT * FROM orders WHERE id = {id}")?
    let receipt = Receipt { order_id: id, total: order.total }
    db.write(t"INSERT INTO receipts ...", receipt)?
    Ok(receipt)
}

test "process_order logs the order ID" {
    let log_messages: List[Str] = []
    let fake_orders = [Order { id: 42, total: 99.99 }]

    with mock_db(fake_orders), capture_log(log_messages) {
        let result = process_order(42)
        assert(result.is_ok())
    }

    assert_eq(log_messages.len(), 1)
    assert(log_messages.get(0).unwrap().contains("Processing order 42"))
}
```

**Signature:**

```blink
pub fn capture_log(messages: List[Str]) -> Handler[IO.Log]
```

`capture_log` returns a `Handler[IO.Log]` that appends each `io.log(msg)` call's message to the provided list. The handler does not forward to the outer handler — log calls are silently captured.

**Usage patterns:**

```blink
// Capture and ignore logs (satisfy the effect requirement without asserting)
with capture_log([]) {
    do_work()
}

// Capture logs for assertion
let msgs: List[Str] = []
with capture_log(msgs) {
    do_work()
}
assert_eq(msgs.len(), 2)
assert(msgs.get(0).unwrap().contains("started"))

// Compose with other handlers
with mock_db(data), capture_log(msgs) {
    do_work()
}
```

**No special assertion helpers.** Use the existing `assert`, `assert_eq`, and `assert_ne` built-ins with standard `List[Str]` methods:

```blink
assert_eq(msgs.len(), 3)                          // exact count
assert(msgs.get(0).unwrap().contains("order 42"))              // substring match
assert_eq(msgs, ["started", "processing", "done"]) // exact match
assert(msgs.any(fn(m) { m.contains("error") }))  // any-match
```

**`capture_log` handles only `IO.Log`.** If the code under test also uses `IO.Print`, provide a separate handler for that effect. The effect system's handler composition makes this natural:

```blink
let logs: List[Str] = []
let prints: List[Str] = []
with capture_log(logs), capture_print(prints) {
    do_work()  // uses both io.log() and io.println()
}
```

**`capture_print` records messages.** `std.testing` also gives `capture_print(messages: List[Str])`, which follows the same pattern for `IO.Print`. It appends one entry for each `IO.Print` call in its block, with no newline: `io.println`, `io.print`, `io.print_raw` and `io.print_raw_bytes`. It does not forward a call to the outer handler, so no byte reaches the real stdout. For `io.print_raw_bytes(b)` it appends the text of `b`, the same entry that `io.print_raw` with that text gives. If `b` is not valid text (bytes that are not UTF-8, or a NUL byte; a `Str` holds neither, §3), the call panics. The message names the first bad byte, its offset in that one write, and `capture_stdout`. This is the rule of `io.read_all` (§4.4.9): text from bytes is decoded strictly, and nothing is lost or replaced without a failure.

```blink
import std.testing.{capture_print}

test "text written as bytes lands as text" {
    let got: List[Str] = []
    with capture_print(got) {
        io.println("a")
        io.print_raw("b")
        io.print_raw_bytes(Bytes.from_str("c"))
    }
    assert_eq(got, ["a", "b", "c"])
}

test "binary output under capture_print fails the test" {
    let mut frame = Bytes.new()
    frame.push(0xff)
    frame.push(0x41)
    let got: List[Str] = []
    with capture_print(got) {
        io.print_raw_bytes(frame)   // panics here; got stays []
    }
}
```

```
panic: capture_print: io.print_raw_bytes wrote bytes that are not valid text (0xff at offset 0 of this write); capture binary output with capture_stdout
```

**`capture_stdout` records the bytes.** For a test of binary output, `std.testing` gives `capture_stdout`:

```blink
pub fn capture_stdout(out: Bytes) -> Handler[IO.Print]
```

It appends to `out` the bytes that the default `IO.Print` handler would write to stdout for each call in its block, in call order: `io.println(x)` appends the text and a newline byte (`0a`), `io.print` and `io.print_raw` append the text, and `io.print_raw_bytes(b)` appends `b` as it is, NUL and non-UTF-8 bytes included. `out` is one buffer, not one entry per call, so two writes and one write of the same bytes give the same `out`. Like `capture_print`, it forwards nothing to the outer handler.

The two helpers differ on purpose. `capture_print` records the messages, so `io.println("hdr")` gives the entry `"hdr"` with no newline. `capture_stdout` records the stream, so the same call gives the bytes `68 64 72 0a`.

```blink pending
import std.testing.{capture_stdout}

test "a frame after a header line" {
    let mut frame = Bytes.new()
    frame.push(0xff)
    frame.push(0x41)
    let out = Bytes.new()
    with capture_stdout(out) {
        io.println("hdr")
        io.print_raw_bytes(frame)
    }
    assert_eq(out.to_hex(), "6864720aff41")
}
```

`capture_stdout` sees only `IO.Print` operations. Bytes that foreign code (§9.1) or a child process writes to the stdout file descriptor do not reach it, and neither do the runtime writes of §4.4, which go to stderr.

**`capture_eprint` handles only `IO.Eprint`.** Its type is `fn capture_eprint(messages: List[Str]) -> Handler[IO.Eprint]`. It appends the text of each `io.eprintln`, `io.eprint` and `io.eprint_raw` call, with no newline. It sees no text from `io.log`, and `capture_log` sees no text from `io.eprintln`. A panic message does not land in its list, because a panic is a runtime write and not an `IO.Eprint` operation (§4.4). Users can write custom capture handlers for any effect using the standard handler syntax (see §4.7).

**Standard input: `stdin_from`.** `std.testing` also gives a handler that supplies standard input:

```blink
pub fn stdin_from(text: Str) -> Handler[IO.Read]
```

The handler reads the UTF-8 bytes of `text` as the input stream, from the start, and then gives end of input. It keeps the `IO.Read` handler contract (§4.4.9): `read_bytes(n)` returns exactly `n` bytes until fewer are left, and `read_line` and `read_all` give the same results as their derived bodies over those bytes. Each call to `stdin_from` makes a new stream.

```blink
import std.testing.{stdin_from}

fn sum_lines() -> Int ! IO.Read {
    let mut sum = 0
    loop {
        match io.read_line() {
            Some(line) => sum = sum + (line.parse_int().ok() ?? 0)
            None => break
        }
    }
    sum
}

test "sum_lines adds each line" {
    with stdin_from("1\n2\n\n3") {
        assert_eq(sum_lines(), 6)
    }
}
```

**Standard input of a test.** `blink test` gives each test process the null device as its standard input. A test that reads with no `IO.Read` handler sees end of input at the first read: `io.read_line()` gives `None`, `io.read_all()` gives `""` and `io.read_bytes(n)` gives empty `Bytes`. A test never waits for input from the terminal that started the runner.

#### 8.10.2 std.testing — Library API

Beyond the four built-in assertions (§2.20) and the effect-capture handlers (§8.10.1), `std.testing` ships a small set of library helpers for common test-authoring patterns. Everything in this section is plain Blink — no new compiler intrinsics, no new keywords. Each helper is a thin wrapper around the existing built-in assertions so power-assert introspection (§2.20 Assertion Failure Output) renders the failure.

```blink
import std.testing.{assert_close, assert_close_rel, for_each}
```

##### Float comparison: `assert_close` / `assert_close_rel`

Float equality via `assert_eq` is a correctness trap on every platform with an FPU. `0.1 + 0.2 != 0.3` is bit-for-bit true; a test that asserts otherwise is asserting against IEEE-754, not against the code under test. `std.testing` ships two float comparison helpers:

```blink
pub fn assert_close(actual: Float, expected: Float, tol: Float)
pub fn assert_close_rel(actual: Float, expected: Float, rel_tol: Float)
```

`assert_close` is **absolute tolerance** — fails unless `(actual - expected).abs() <= tol`.
`assert_close_rel` is **relative tolerance** — fails unless `(actual - expected).abs() <= rel_tol * actual.abs().max(expected.abs())`.

Both helpers are library functions whose body delegates to the existing `assert(...)` built-in, so failure rendering reuses the same expression-introspection machinery as `assert_eq`:

```blink
test "newton's method converges" {
    let result = newton_sqrt(2.0)
    assert_close(result, 1.41421356, 1e-7)
}

test "scaled measurement matches expected ratio" {
    let measured = simulate_signal(samples)
    assert_close_rel(measured, 1.0e9, 1e-6)
}
```

**Required tolerance.** Neither helper has a default `tol` / `rel_tol`. A default would silently encode an absolute scale that is wrong for values near `1e-12` (looser than `==`) and wrong for values near `1e9` (tighter than the FPU can represent). Tolerance is domain-specific; the caller picks it.

**NaN policy.** Either argument being NaN fails the assertion. This is the IEEE-754 invariant — `NaN <= NaN` is `false`, so `assert_close(NaN, NaN, _)` cannot pass. Use `assert(x.is_nan())` if you specifically want to assert that a value is NaN.

**Inf policy.** `+Inf` and `-Inf` are accepted only when `actual` and `expected` are both the same infinity; mixing finite values with infinities fails the assertion. Use `assert_eq(x, Float.INF)` for explicit infinity checks.

**Why a function pair, not a method.** `assert(x.close_to(y, eps))` would print only `false` on failure — power-assert decomposes call-site operands, not the bodies of called methods. A dedicated `assert_close(actual, expected, tol)` matcher owns its diagnostic and renders `actual`, `expected`, and `tol` at the assertion site. The underlying `Float.close_to` / `Float.close_to_rel` predicate methods are also available on `Float` for non-test use (clamping, convergence loops).

**Why no other matchers.** Power-assert renders both sides of an `assert(...)` call at the call site. `assert(list.contains(x))`, `assert(s.starts_with("/api"))`, and `assert(a < b)` already produce structured failure output naming both operands. A parallel `assert_contains` / `assert_lt` matcher namespace would duplicate that machinery without adding diagnostic value, and would force the test author to recall which matcher name corresponds to which predicate. Float comparison is the one correctness trap that cannot be expressed via the existing built-ins, so it earns its own helper.

**`assert_panics` — asserting expected panics.** Capturing a `panic` from within a test *is* supported, as a compiler-recognized block (§2.20), not as a general recoverable-panic primitive:

```blink
test "unwrap on empty list panics" {
    assert_panics(matching: "unwrap called on None") {
        let xs: List[Int] = []
        let _ = xs.get(0).unwrap()
    }
}
```

The body is a `{ ... }` block (not a closure), the optional `matching:` argument is a literal **substring** test on the panic message, and the construct is test-only and valueless. On failure the runner renders structured output: a body that returns without panicking is **E0831** (`expected the block to panic, but it returned normally`); a panic whose message lacks the `matching:` substring is **E0832**, which prints the expected substring, the **full actual panic message**, and the source location where the panic fired. A passing `assert_panics` consumes the panic — the test status is `"passed"`, not `"panicked"`. In-scope `with`/`Closeable` resources opened inside the block are released on the expected panic (§4.7.2, *armed* catchable unwind). See §2.20 for the full semantics, the test-only (E0833) and no-nesting (E0834) rules, and the R3-fence amendment.

For testing that a *separate binary* exits via panic, continue to isolate the call in a subprocess via `process.run` and inspect `r.end` and `r.err_out` (§4.4.8); `assert_panics` is for in-process expressions within the test itself.

##### Table-driven tests: `for_each`

Many tests have the shape "run the same assertions against many inputs." Looping inside a single `test` block collapses N independent failures into one — the runner sees one failed test instead of three, and the first failure short-circuits the rest. `std.testing.for_each` is a thin helper that runs a block per case and reports each failure independently:

```blink
pub fn for_each[T](cases: List[(Str, T)], body: fn(T) -> Unit)
```

Each case is a `(label, value)` pair. The label is included in the failure message so the runner output identifies which case failed. The body is called for every case — failures do not short-circuit:

```blink
test "add handles signs" {
    testing.for_each([
        ("zero",     (0, 0, 0)),
        ("positive", (1, 2, 3)),
        ("negative", (-1, -2, -3)),
        ("mixed",    (5, -3, 2)),
    ], fn(case) {
        let (a, b, expected) = case
        assert_eq(add(a, b), expected)
    })
}
```

**Label uniqueness.** Duplicate labels within the same `for_each` call panic at the start of the offending iteration with `for_each: duplicate case label "<label>" at indices <j> and <i>`. Uniqueness is checked at runtime — labels are arbitrary `Str` values and may be computed, so static checking would be over-constrained. Empty-string labels are allowed but two empty strings still collide.

**Failure attribution.** The test record carries a `cases` array with one entry for each case that ran. An entry holds the case `label` and its `status`, a value from the closed status enum (`passed | failed | panicked | skipped`). It also holds the payload that a top-level record of that status holds:

| Entry `status` | Payload in the entry |
|----------------|----------------------|
| `passed` | none |
| `failed` | `message`, `span`, `cause`, and the fields of that `cause` (§8.10, *Failure `cause` discriminator*) |
| `panicked` | `message` and, when known, `span` (§8.10, *Panicked records*) |
| `skipped` | `reason` |

An entry also holds the `other_panics` of its own case, if there are any (§8.10, *Other panics*).

A case that fails or panics does not stop the loop. The runner records the case and runs the next one, so every case runs on every invocation.

**The parent record.** The outcomes of a test are its cases and the body's own outcome. The body's own outcome is the result of the code that is outside every case, such as code after the `for_each` call. The parent record reports one outcome:

- The parent `status` is the most severe status among the outcomes, in the order `panicked > failed > passed`.
- The parent takes `message`, `span`, `cause`, every field of that `cause`, and `other_panics` from one outcome: the first outcome, in execution order, that has the parent's status. The parent never takes fields from two outcomes.
- The parent is `skipped` only when at least one case ran, every case skipped, and the body did not fail or panic. Its `reason` is the `reason` of the first skipped case.
- A `for_each` call with an empty case list adds no outcome. If nothing else fails, the test passes.

A duplicate-label panic is a panic: that case records `panicked`.

```blink
// tests/test_table.bl
import std.testing

test "signs" {
    testing.for_each([("a", 1), ("b", 2), ("c", 3)], fn(v: Int) {
        assert_eq(v, 1)
    })
}
```

Cases `b` and `c` fail. Both have the status `failed`, and `b` ran first, so the parent reports `b`:

```json
{"record": "test", "file": "tests/test_table.bl", "name": "signs", "status": "failed", "cause": "assertion", "case": "b", "assertion": "assert_eq(v, 1)", "expected": "1", "actual": "2", "introspection": [], "omitted": [], "span": {"file": "tests/test_table.bl", "line": 6, "col": 9},
 "cases": [
   {"label": "a", "status": "passed"},
   {"label": "b", "status": "failed", "cause": "assertion", "assertion": "assert_eq(v, 1)", "expected": "1", "actual": "2", "introspection": [], "omitted": [], "span": {"file": "tests/test_table.bl", "line": 6, "col": 9}},
   {"label": "c", "status": "failed", "cause": "assertion", "assertion": "assert_eq(v, 1)", "expected": "1", "actual": "3", "introspection": [], "omitted": [], "span": {"file": "tests/test_table.bl", "line": 6, "col": 9}}]}
```

The body's own code takes part on equal terms. A panic after the call outranks the failed cases, so the parent is `panicked` with the message of that panic. The panic is not lost:

```blink
test "signs then panic" {
    testing.for_each([("a", 1), ("b", 2), ("c", 3)], fn(v: Int) {
        assert_eq(v, 1)
    })
    panic("after the table")
}
```

A failed `assert_eq` after the call has the same status as case `b`, and `b` ran first, so the parent still reports `b`. The later failure does not appear in the parent.

When every case skips, the first skipped case gives the parent `reason`. Each entry in `cases` keeps its own `reason`:

```blink
test "all skipped" {
    testing.for_each([("a", 1), ("b", 2)], fn(v: Int) {
        if v == 1 {
            skip("no network")
        }
        skip("no disk")
    })
}
```

The parent has `"status": "skipped"` and `"reason": "no network"`. The entry for `a` has `"reason": "no network"`, and the entry for `b` has `"reason": "no disk"`. If the body fails after this loop, the parent is `failed`.

An empty case list passes. It is not `skipped`, because no case ran:

```blink
test "empty table" {
    testing.for_each([], fn(_v: Int) {
        assert(false)
    })
}
```

**The `case` field.** A `failed` or `panicked` parent record carries `case`, the label of the case whose outcome the parent reports. `case` is absent on a `passed` parent and on a `skipped` parent. It is also absent when the body's own code supplied the outcome, as in `signs then panic`.

**Nested `for_each`.** A case body can call `for_each`. The label of an inner case is the outer label, `/`, and the inner label. The outer case also has its own entry in `cases`, and its `status` is the most severe status inside it. When the outcome of the parent comes from a case inside a case, `case` is the path of the innermost one:

```blink
test "nested" {
    testing.for_each([("outer1", 1), ("outer2", 2)], fn(o: Int) {
        testing.for_each([("inner1", 10), ("inner2", 20)], fn(i: Int) {
            assert(o + i == 11)
        })
    })
}
```

The parent is `failed` with `"case": "outer1/inner2"`. The `cases` array has six entries, with the labels `outer1/inner1`, `outer1/inner2`, `outer1`, `outer2/inner1`, `outer2/inner2` and `outer2`. The path is an opaque display key. A tool does not parse it. A `/` inside a label has no special meaning, so a label that holds `/` can give the same key as the path of another case.

**A panic in a case and `assert_panics`.** A case records its own panic. An `assert_panics` block around the `for_each` call does not consume that panic, and the parent is `panicked`:

```blink
test "assert_panics does not see a case panic" {
    assert_panics {
        testing.for_each([("a", 1)], fn(_v: Int) {
            panic("case panics")
        })
    }
}
```

The case `a` records `panicked` with the panic message. The parent is `panicked`. The catch boundary of a case is in §4.7.2, *Catchable unwind*.

**Human output.** The human output for a parent record names the case label of the outcome that it prints. This section does not set the line form, and it does not set how many lines a runner prints for one test.

**Why explicit labels, not auto-generated names.** Two cases that stringify the same way (`(1.0, 1.0)` and `(1.0, 1.0)` from different file lines) would collide if names were auto-generated from `Display`. Forcing a label makes the case identifier deterministic and meaningful in CI logs. The two-token cost (`"label",`) is the price of unambiguous failure attribution.

**Relationship to `prop_check`.** `for_each` is for **deterministic** parameterization — a fixed list of explicit cases, every one run on every test invocation. `prop_check` (§2.20) is for **random** parameterization — the runner generates inputs from the closure's parameter types and runs the body many times. Use `for_each` when the cases are known and small; use `prop_check` when the property should hold for arbitrary inputs.

**Why no `subtest` primitive.** A `testing.subtest(label, fn)` HOF and a compiler-recognized `subtest "label" { }` block were both deliberated and rejected. `for_each` + multiple flat `test` blocks + helper `fn`s cover the parameterized-test design space (see §2.20 *Sub-tests and Parameterized Tests*). See [decisions/sub-tests.md](../decisions/sub-tests.md).

##### Snapshot testing — not in stdlib

`std.testing` does not ship snapshot testing (capture-and-diff a value against a stored golden). Snapshot semantics are policy-heavy: file storage layout, diff algorithm, update workflow, ANSI/whitespace handling, redaction of nondeterministic fields, merge-conflict behavior in `__snapshots__/`. Locking those choices into stdlib at this stage would commit the toolchain to a maintenance burden disproportionate to the value, and would foreclose ecosystem experimentation.

For now, the recommended pattern is `assert_eq` against a `pub const` golden value when the expected output is small, and an ecosystem package (`blink-snapshot` etc.) when the expected output is large or structured. A future `type:spec` deliberation may elevate the eventual community winner into stdlib.

##### Setup, teardown, and fixtures — not in stdlib (yet)

`std.testing` does not ship `setup`/`teardown`/`Fixture[T]` machinery. The current canonical pattern is to factor setup into a helper `fn` called at the top of each test, and to scope effectful resources via `with` handlers (§4.7), which run on pass, fail, *and* skip:

```blink
fn fresh_account() -> Account {
    Account.new("test-user", 100)
}

test "deposit increases balance" {
    let acct = fresh_account()
    let result = deposit(acct, 50)
    assert_eq(result.unwrap().balance, 150)
}

test "withdraw with mocked db" {
    let acct = fresh_account()
    with mock_db(fixtures) {
        let result = withdraw(acct, 25)
        assert(result.is_ok())
    }
}
```

A `defer` keyword for in-test (and general) teardown is being deliberated separately — it covers the gap of "run this on the way out even on panic" that `with` handlers alone do not address for non-effectful cleanup. See the `defer` spec ticket.

**Panel vote: 5-0** for `assert_close` library pair (Round 2; Round 1 was 3-2 with all five voters flagging the float gap). **5-0** for `for_each` library helper. **5-0** rejecting stdlib snapshot testing. **5-0** deferring `assert_panics` to a separate spec deliberation. AI/ML dissented on Q1 form (preferred a method-on-`Float` predicate over the matcher pair) before converging on the library-fn-with-inner-`assert` shape that gives both. PLT dissented on the hypothetical `defer` mechanism (separate ticket). See [DECISIONS.md](../DECISIONS.md) and [decisions/std-testing-user-api.md](../decisions/std-testing-user-api.md).

#### 8.10.3 Effect mocks: `mock_clock` and `mock_env`

Beyond the stateless IO capture handlers (§8.10.1), `std.testing` ships controller-style mocks for the two effects whose default-handler behavior is hostile to tests: `Time` (the real clock is nondeterministic) and `Env` (the real `env.exit` terminates the test runner).

```blink pending
import std.testing.{mock_clock, mock_env}
```

`mock_clock` and `mock_env` return **controller structs**, not bare handlers. Each controller gives `.as_handler()` (to plug into `with`) and methods that read or change the mock's state. This shape is deliberately different from `capture_log` — see the *Two shapes, one rule* note below.

Import only the factory. The controller's methods come from a trait impl in the controller type's own package, so they go with the value (§3.6 *Impl visibility*). An import of `MockClock` or `MockEnv` adds nothing, and W0602 flags it (§10.5 *Unused Imports*).

##### `mock_clock` — deterministic `Time` handler

```blink
pub type MockClock {
    time_handler: Handler[Time]
    advance_fn: fn(Duration) -> ()
    elapsed_fn: fn() -> List[Duration]
}

pub trait MockClockOps {
    fn as_handler(self) -> Handler[Time]
    fn advance(self, d: Duration)
    fn elapsed(self) -> List[Duration]
}

impl MockClockOps for MockClock {
    fn as_handler(self) -> Handler[Time] { self.time_handler }
    fn advance(self, d: Duration) { (self.advance_fn)(d) }
    fn elapsed(self) -> List[Duration] { (self.elapsed_fn)() }
}

pub fn mock_clock(start: Instant) -> MockClock {
    let mut now = start
    let mut slept: List[Duration] = []
    MockClock {
        time_handler: handler Time {
            fn read() -> Instant { now }
            fn monotonic() -> Monotonic { Monotonic.from_offset(now.since(start)) }
            fn sleep(d: Duration) { slept.push(d) }
        },
        advance_fn: fn(d: Duration) {
            if d.to_nanos() < 0 {
                panic("mock_clock.advance: duration must not be negative, got {d}")
            }
            now = now.add(d)
        },
        elapsed_fn: fn() -> List[Duration] { [..slept] },
    }
}
```

The mock's state lives in the factory's `let mut` bindings `now` and `slept`. The monotonic reading comes from `now`, so the two clocks cannot drift apart. The handler and the two closures capture the same bindings, so they share one cell each (§2.8, §4.7). The struct fields are never assigned. A copy of a `MockClock` holds the same handler and closures, so it drives the same clock (§3.6). This is the pattern for every stateful mock in `std.testing`: state in captured `let mut` bindings, methods through a single-type `*Ops` trait.

Construct the controller with a starting instant, plug `.as_handler()` into a `with` block, and (optionally) `.advance(d)` the clock between calls to the code under test to drive time-based control flow:

```blink
import std.testing.{mock_clock}

test "retry backoff sleeps with increasing delay" {
    let mc = mock_clock(Instant.from_epoch_secs(0))
    with mc.as_handler() {
        retry_with_backoff(fn() { Err("transient") })
    }
    assert_eq(mc.elapsed().len(), 3)
    assert_eq(mc.elapsed().get(0).unwrap(), Duration.ms(100))
    assert_eq(mc.elapsed().get(1).unwrap(), Duration.ms(200))
    assert_eq(mc.elapsed().get(2).unwrap(), Duration.ms(400))
}

test "timeout fires after configured interval" {
    let mc = mock_clock(Instant.from_epoch_secs(0))
    with mc.as_handler() {
        let token = start_token(Duration.seconds(30))
        mc.advance(Duration.seconds(29))
        assert(!token.expired())
        mc.advance(Duration.seconds(2))
        assert(token.expired())
    }
}
```

**`time.read()`** returns the current mock instant. **`time.monotonic()`** returns the mock reading: the offset of the mock instant from `start`, so it is zero at `start`. **`time.sleep(d)`** records `d` and does not block. **`.advance(d)`** moves the mock instant and the mock monotonic reading forward by `d` — used by tests that need to drive a timeout, retry loop, or rate-limiter past a threshold without consuming wall-clock time. It panics when `d` is negative, and the message contains the value: `mock_clock.advance: duration must not be negative, got -1s`. **`.elapsed()`** returns the recorded `List[Duration]` of `time.sleep` calls; tests assert on the sequence of sleeps the code under test issued. `.elapsed()` returns a copy: later handler activity does not change it. Call it again to see later sleeps, and call it once after the run, not in a loop, because each call copies the list. `mock_clock` answers the ops of `Time` only. It does not shorten a `ch.recv_timeout(wait)`, and `.advance(d)` does not end one: pass a short `wait` in the test (§4.13, *Testing code that uses a limit*).

Every `std.testing` mock of a `@handle_all` effect implements every primitive operation of the effect, so that no call reaches the root handler of the test (§2.20), which is the real clock for `Time`. A later operation that moves the mock wall clock backward, or jumps it, must keep a separate monotonic reading, because `monotonic` here comes from `now`.

##### `mock_env` — capturing `Env` handler that does not terminate the runner

```blink
pub type MockEnv {
    env_handler: Handler[Env]
    set_fn: fn(Str, Str) -> ()
    writes_fn: fn() -> List[(Str, Str)]
}

pub trait MockEnvOps {
    fn as_handler(self) -> Handler[Env]
    fn set(self, name: Str, value: Str)
    fn writes(self) -> List[(Str, Str)]
}

impl MockEnvOps for MockEnv {
    fn as_handler(self) -> Handler[Env] { self.env_handler }
    fn set(self, name: Str, value: Str) { (self.set_fn)(name, value) }
    fn writes(self) -> List[(Str, Str)] { (self.writes_fn)() }
}

pub fn mock_env(initial: Map[Str, Str]) -> MockEnv
```

`mock_env` follows the `mock_clock` pattern: the environment lives in a `let mut vars` binding and the recorded writes in a `let mut writes` binding, both captured by the handler and the closures.

Construct with the initial environment, plug `.as_handler()` into a `with` block, optionally call `.set(name, value)` to mutate the environment between CUT calls, and inspect `.writes()` afterward to see what the CUT wrote:

```blink
import std.testing.{mock_env}

test "loader reads DATABASE_URL with fallback" {
    let me = mock_env(Map.from([("DATABASE_URL", "postgres://test")]))
    with me.as_handler() {
        let cfg = load_config()
        assert_eq(cfg.db_url, "postgres://test")
    }
}

test "CLI exits 1 on missing argument" {
    let me = mock_env(Map.new())
    assert_panics(matching: "env.exit(1)") {
        with me.as_handler() {
            run_cli([])
        }
    }
}

test "setup writes log path before reload" {
    let me = mock_env(Map.from([("LOG_PATH", "/var/log/old")]))
    with me.as_handler() {
        configure()
        me.set("LOG_PATH", "/var/log/new")
        reload()
    }
    assert_eq(me.writes().len(), 0)  // no env.set_var by CUT itself
}
```

**Important: `mock_env`'s `Env.exit(code)` op panics with the captured code rather than terminating the process.** The real `env.exit` is non-resumable (returns `Never`) — if a test's CUT calls `env.exit(1)` and the handler auto-delegates, the test runner dies. `mock_env` papers over this in one place so every test author does not write the same five-line `let mut exit_code = -1; handler Env { ... fn exit(...) { exit_code = code; panic(...) } }` shim (§4.4.3). The panic message contains `env.exit(`, then the code in decimal with no padding, then `)`: `env.exit(1)` for code `1`, `env.exit(-2)` for code `-2`. This text is stable; the rest of the message is not specified. Because the text includes the closing `)`, `matching: "env.exit(1)"` does not match code `10`. Tests that want to *observe* an exit run the CUT inside `assert_panics(matching: "env.exit(<code>)") { with me.as_handler() { ... } }` (§2.20).

**`env.var(name)`** reads from `vars`. **`env.vars()`** returns a copy of `vars`. **`env.set_var(name, value)`** updates `vars` *and* appends `(name, value)` to `writes` — this lets tests distinguish setup-driven environment state from environment writes performed by the CUT. `.set(name, value)` is the test-author-facing mutation that does **not** record into `.writes`; it is for staging environment changes between calls to the CUT. `.writes()` returns a copy: later handler activity does not change it.

**`mock_env` changes what Blink code reads through `Env`.** A real child that `process.run` starts still inherits the real environment. To control the environment of a child in a test, pass `env:` to the op (§4.4.8) or mock `Process`.

**`mock_env` does not currently mock `env.args()` or `env.cwd()`.** Tests that need `args` or `cwd` should either pass them in as function arguments to the CUT (preferred) or fork the controller after `mock_env`'s implementation lands — a `mock_env(initial, args: List[Str], cwd: Str)` overload is a likely follow-up if the usage signal emerges.

##### Why controller structs, not free-fn factories — two shapes, one rule

`capture_log` is a free-fn factory: `fn capture_log(messages: List[Str]) -> Handler[IO.Log]`. `mock_clock` and `mock_env` are controller structs returned by `mock_clock(start)` / `mock_env(initial)`. **The shapes diverge deliberately:**

- **Free-fn factory for stateless sinks.** `IO.Log`, `IO.Print`, `IO.Eprint` are write-only — the test passes in a `List[Str]`, the handler appends, the test asserts on the list. There is no state to inspect beyond the captured list. The free-fn factory shape is the minimum surface that does the job.
- **Controller struct for stateful mocks.** `Time` and `Env` have mock state that the test wants to read *and* manipulate: `mock_clock` needs `.advance(d)` to drive timeouts past thresholds; `mock_env` needs `.set(name, value)` for mid-test mutation and `.writes()` for CUT-write observation. A free-fn factory such as `frozen_clock(i: Instant) -> Handler[Time]` cannot hold this state safely: nested `with` blocks would share it, and the inner mock would change the time the outer mock reports. Each factory call makes new `let mut` bindings, and the controller's handler and closures capture them (§2.8, §4.7), so nested mocks stay isolated. The state does not live in the controller's fields: the handler and the test hold two values, and a write to a field of one does not change the other (§3.6).

**Rule for AI generation and for adding future mocks:**

> Use a free-fn factory when the mocked effect's user-facing state is exactly the captured list. Use a controller struct when the test needs to *manipulate* mock state (advance the clock, set a variable mid-test) or *observe* mock-driven state (read recorded writes) beyond the simple captured-list shape.

This rule applies forward to `MockFs`, `MockNet`, `MockRand` and any future effect mocks: controllers when the test interacts with the mock during the `with` block; free-fn factories when the test only assembles the list afterward. A controller keeps its state in `let mut` bindings its factory's handler and closures capture, and attaches its methods through a single-type `*Ops` trait, as `MockClock` does.

##### Composing with `capture_log`

The mocks compose with each other and with the IO capture handlers via the standard `with a, b, c` handler chain:

```blink
import std.testing.{mock_clock, mock_env, capture_log}

test "scheduled job logs progress with mocked clock and env" {
    let mc = mock_clock(Instant.from_epoch_secs(1735689600))
    let me = mock_env(Map.from([("BATCH_SIZE", "100")]))
    let logs: List[Str] = []
    with mc.as_handler(), me.as_handler(), capture_log(logs) {
        run_scheduled_job()
        mc.advance(Duration.hours(1))
        run_scheduled_job()
    }
    assert_eq(logs.len(), 2)
    assert(logs.get(0).unwrap().contains("batch_size=100"))
}
```

Each handler intercepts only its own effect; auto-delegation forwards the rest. The handler ordering follows the nesting rule from §4.7: items nest from left to right, so the rightmost item is the innermost, and it takes precedence for any effect operation either could service.

##### `record_calls[E]` — rejected outright

A polymorphic `record_calls[E]() -> (Handler[E], List[OpCall[E]])` was considered and rejected unanimously (6-0). Constraint #9 in `DECISIONS.md` (no effect-kinded generics in v1) makes the polymorphic version literally inexpressible — `Handler[E]` is not a value-kinded generic parameter. Per-effect surrogates (`record_log_calls`, `record_env_calls`, ...) would fragment the API and the inline pattern is shorter than the stdlib call site would be:

```blink
test "logger calls audit hook on warn-or-higher" {
    let mut calls: List[Str] = []
    with handler IO.Log {
        fn log(msg: Str) { calls.push(msg) }
    } {
        warn_about(thing)
    }
    assert_eq(calls.len(), 1)
}
```

Use the inline `handler E { fn op(...) { calls.push(...) } }` pattern at the test site when you need ad-hoc op recording for an effect the stdlib does not (yet) ship a mock for. The pattern is shorter than the corresponding `record_calls` import-and-destructure would be.

**Panel vote: 5-1** for shipping both `mock_clock` and `mock_env` (Round 2; Round 1 was 4-1-1 — minimalism conceded A2→A3 with the `Env.exit` footgun argument). **5-1** for central `std.testing` placement (sys dissent on binary-size compounding). **5-1 R2** for controller-struct shape on `mock_clock` (Round 2 after aiml's nesting concession; min dissent). **4-2 R2** for controller-struct shape on `mock_env` (Round 2 after web's procedural D2 disambiguation and aiml's internal-consistency concession; devops and min held D1). **6-0** rejecting `record_calls[E]`. See [DECISIONS.md](../DECISIONS.md) and [decisions/mocking-helpers-beyond-io.md](../decisions/mocking-helpers-beyond-io.md). A later panel made the controllers expressible: state in captured `let mut` bindings, methods through `*Ops` traits, `.handler()` renamed `.as_handler()` (**6-0**), accessors return a copy (**5-1**). See [decisions/mock-controller-expressibility.md](../decisions/mock-controller-expressibility.md).

#### 8.10.4 Deterministic randomness: `--seed` and `mock_rand`

Tests that call `rand.int`/`rand.float`/`rand.bytes` (the `Rand` effect, §4.4.7), and `prop_check` blocks that generate random inputs, are nondeterministic by default. A failure in CI cannot be reproduced locally without the inputs that triggered it. `std.testing` and the test runner together close this gap with two coupled mechanisms: a runner-level `--seed` flag for reproducing whole runs, and an in-test `mock_rand` controller for asserting on deterministic streams.

##### Runner flag: `blink test --seed <u64>`

```sh
blink test --seed 0xDEADBEEFCAFE1234   # fixed seed
blink test                              # entropy-seeded; seed printed on failure
```

The `--seed` flag accepts either a `0x`-prefixed hex value or a decimal integer, for example `--seed 0x2A` or `--seed 42`. Without `--seed`, the runner picks a fresh seed from OS entropy at the start of each invocation. In both cases the seed is the **suite seed** — it is the root from which every property test's input stream and every effect-handler installation derives a deterministic sub-seed.

**Per-property sub-seed derivation.** Inside a test that uses `prop_check`, the runner does not pass the suite seed directly to the property's RNG. Instead it derives a stable per-property sub-seed. The sub-seed is a deterministic function of the suite seed and the bare property name. The name has no module prefix, so that moving a test between modules does not invalidate a reproducer. Within a binary, two `prop_check` blocks with the same `test "<name>"` are rejected by the runner — the runner emits a diagnostic listing both locations and exits with non-zero status, because this derivation would otherwise have them silently share a stream.

**Runner `Rand` handler.** The runner installs a seeded `Rand` handler around the body of each `test` block. This handler is the outermost one, so every `with` in the test body nests inside it. Its seed is a deterministic function of the suite seed and the bare test name, derived the same way as a property sub-seed. A `rand.*` call in a test therefore never reaches the OS random source. When no handler of the test answers the call, the runner's stream answers it, and `--seed <suite> --filter '<name>'` replays that stream. A `prop_check` block keeps its own per-property stream for its inputs.

Reordering tests, filtering with `--filter`, or running shards in parallel does **not** perturb any test's sub-seed — every test is reproducible in isolation given `--seed <suite> --filter '<name>'`.

##### Failure output (the reproduce line)

Every test failure includes the suite seed and a copy-pasteable rerun command, in both human-readable and JSON output. This is the load-bearing UX property of the design: a flaky CI failure becomes a one-line local reproducer.

Human-readable form:

```
FAIL  tests/test_parser.bl::"reverse is involutive"
  seed: 0xDEADBEEFCAFE1234
  shrunk input: [1, 2, 2, -9]
  rerun: blink test --seed 0xDEADBEEFCAFE1234 --filter 'reverse is involutive'
```

NDJSON form (`blink test --json`):

```json
{"record": "test",
 "file": "tests/test_parser.bl",
 "name": "reverse is involutive",
 "status": "failed",
 "cause": "assertion",
 "seed": "0xDEADBEEFCAFE1234",
 "shrunk_input": "[1, 2, 2, -9]",
 "reproduce": "blink test --seed 0xDEADBEEFCAFE1234 --filter 'reverse is involutive'",
 "introspection": [],
 "omitted": [],
 "span": {"file": "tests/test_parser.bl", "line": 42, "col": 3}}
```

When a property fails because a `?` inside the property closure propagated an `Err` (rather than an assertion failing), the `test` line carries `cause: "propagated_error"` and the `error` object — the property fields and the propagated-error fields co-exist in one record:

```json
{"record": "test",
 "file": "tests/test_net.bl",
 "name": "port strings round-trip",
 "status": "failed",
 "cause": "propagated_error",
 "error": {"message": "invalid port: 70000", "error_type": "net.ParseError"},
 "seed": "0xDEADBEEFCAFE1234",
 "shrunk_input": "70000",
 "reproduce": "blink test --seed 0xDEADBEEFCAFE1234 --filter 'port strings round-trip'",
 "span": {"file": "tests/test_net.bl", "line": 18, "col": 21}}
```

The human-readable form mirrors an assertion failure, with the rendered error directly beneath the shrunk input:

```
FAIL  tests/test_net.bl::"port strings round-trip"
  seed: 0xDEADBEEFCAFE1234
  shrunk input: 70000
  propagated error: invalid port: 70000
    error type: net.ParseError
  rerun: blink test --seed 0xDEADBEEFCAFE1234 --filter 'port strings round-trip'
```

The seed surfaces in **every** failure output mode — `--quiet`, `--json`, and color-stripped CI logs all include it. The reproduce line uses the suite seed as printed: `0x` + 16 hex digits, zero-padded.

**A panic inside a property.** When a property closure panics, the test record has `"status": "panicked"` (§8.10, *Panicked records*). In this version the runner does not shrink the input after a panic. The record carries `seed`, `reproduce` and `input` — the input the trial ran with, not shrunk — in place of `shrunk_input`. The record never carries `shrunk_input` for a panic, because nothing was shrunk.

```
PANIC  tests/test_parser.bl::"parse never panics"
  seed: 0xDEADBEEFCAFE1234
  input: "{["
  panic: index out of bounds: 3 >= 2
  rerun: blink test --seed 0xDEADBEEFCAFE1234 --filter 'parse never panics'
```

##### In-test seeded RNG: `MockRand` controller

For tests that want to install a deterministic `Rand` handler in a `with` block (independent of the runner's suite seed), `std.testing` exposes a controller struct following the `mock_clock` / `mock_env` shape (§8.10.3):

```blink
pub type MockRand {
    rand_handler: Handler[Rand]
    draws_fn: fn() -> Int
    reseed_fn: fn(U64) -> ()
}

pub trait MockRandOps {
    fn as_handler(self) -> Handler[Rand]
    fn draws(self) -> Int
    fn reseed(self, seed: U64)
}

impl MockRandOps for MockRand {
    fn as_handler(self) -> Handler[Rand] { self.rand_handler }
    fn draws(self) -> Int { (self.draws_fn)() }
    fn reseed(self, seed: U64) { (self.reseed_fn)(seed) }
}

pub fn mock_rand(seed: U64) -> MockRand
```

The PRNG state lives in a `let mut state` binding and the draw counter in a `let mut draw_count` binding inside `mock_rand`, both captured by the handler and the closures.

Usage:

```blink
import std.testing.{mock_rand, MockRand}
import std.random.{shuffle}

test "shuffle preserves length" {
    let r = mock_rand(0x1234)
    with r.as_handler() {
        let ys = shuffle([1, 2, 3, 4, 5])
        assert_eq(ys.len(), 5)
    }
    assert_eq(r.draws(), 4)
}
```

**`.as_handler()` semantics.** `.as_handler()` returns the `Handler[Rand]` that `mock_rand` built. Each `rand.int`/`rand.float`/`rand.bytes` call through it advances the captured `state`. The method is **idempotent**: calling `r.as_handler()` twice on the same `MockRand`, or on a copy of it, returns the same handler value over the same captured state, not two independent streams. A second `with r.as_handler() { ... }` block continues the stream where the first one left off. For an independent stream from the same seed, construct a second `MockRand`.

**`.draws()` semantics.** Returns the number of `rand.*` operations that have been served by this handler since construction or the last `reseed`. **One op call = one draw**, regardless of how many bytes or how many random values the op produces internally (`rand.bytes(64)` counts as one draw). Each `rand.*` wrapper makes exactly one op call (§4.4.7), so `shuffle` on five elements is four draws. The `.draws()` counter is intended as a coarse audit hook — "did this code path reach the RNG?" — and is explicitly **not stable across compiler versions**: a future PRNG-algorithm change or runtime optimization may change how individual ops decompose. Do not commit regression tests that assert exact draw counts as part of the property under test; use it for shape-of-behavior checks only.

**`.reseed(seed)`.** Resets `state` to the given seed and zeroes `draw_count`. Useful for sub-loops in a single test that want fresh streams without constructing a new `MockRand`.

**Why a controller struct, not a free-fn handler factory.** Stateful mocks ship as controller structs in `std.testing` (the mocking-helpers rule, see [decisions/mocking-helpers-beyond-io.md](../decisions/mocking-helpers-beyond-io.md)) — uniform shape across `mock_clock`, `mock_env`, `mock_rand`. A free-fn `mock_rand(seed) -> Handler[Rand]` would lose the `.draws()` audit hook and break the family pattern for one effect. Authors who only want determinism and do not need draw-count introspection write `with mock_rand(seed).as_handler() { ... }` as a single line and discard the controller.

**Why not `seeded_rng`.** The name `mock_rand` parallels `mock_clock` and `mock_env`; a parallel `seeded_rng` free-fn would split the surface across two names for one primitive without removing anything. The mocking-helpers rule already established "one controller per mocked effect" as the consistency invariant — `seeded_rng` is rejected on those grounds.

##### PRNG algorithm

`MockRand` and the runner's per-property RNG are **implementation-defined, deterministic given seed**. The spec names no algorithm. The `Rand` resolution (§4.4.7) names none for the default handler either, and the stdlib has no production seeded handler. If one is added later, it must name its algorithm and keep its stream stable across versions; this testing surface does not change. The reproduce-by-seed contract holds for any single compiler version; the spec does not guarantee bit-identical reproduction across major versions.

##### The `Rand` effect surface

The `Rand` resolution (§4.4.7, [decisions/random-stdlib-module.md](../decisions/random-stdlib-module.md)) confirms the assumption this design rests on. `Rand` has exactly the ops `int` / `float` / `bytes` and no seed, reseed or fork op. Seeding is a handler-installation concern: `mock_rand(seed).as_handler()` and `--seed`-derived runner handlers both install a deterministic interpretation. A `MockRand` handler implements the three ops and nothing else. A handler for `Rand` that omits an op gets the warning `PartialHandler` (§4.7.1): the omitted op reads the runner's stream, not the mock's seed.

##### Out of scope

The following are intentionally out of scope for this subsection and are tracked separately:

- **Persisted counterexamples** (proptest-regressions-style files). A complementary mechanism to `--seed` for shrinking-stable failure replay across compiler versions.
- **`--rerun-failed`**. Re-reads the previous run's NDJSON and replays only the failing tests at their recorded sub-seeds. Distinct from `--seed`.

**Panel vote: 6-0** for the `MockRand` controller struct shape, `mock_rand` naming, resolving now (not deferring on `Rand` effect finalization), and the per-property sub-seed derivation. **5-1** for shipping `--seed` (Minimalism dissent: pure-addition without removal, prefers persisted counterexamples as the reproducibility primitive). See [DECISIONS.md](../DECISIONS.md) and [decisions/test-seed-determinism.md](../decisions/test-seed-determinism.md).

---

#### 8.10.5 File outcomes: files that do not build or do not finish

A test file that does not build is not a test. `blink test` reports it as a build failure for that file and runs the other files. A file that does not build never stops the run: each such file gets its own diagnostics.

The runner has no store, flag or event class for files that do not build.

Every test file gives exactly one `file` line (§8.10). Its `outcome` is one value of a closed enum:

| `outcome` | Meaning | Fields for this outcome |
|-----------|---------|-------------------------|
| `"ran"` | The test binary reported the end of its run and was not ended by a signal or a limit. | — |
| `"build_failed"` | The file did not build. None of its tests ran. | `diagnostics` |
| `"aborted"` | The runner saw no report that the file's run ended. The test binary was ended by a signal, or by a limit of the runner (§8.10.7), or it exited before it reported the end of its run. An exit with code `0` before that point is `aborted` too. The runner itself can also fail: it could not start the test binary, it could not wait for it, or it lost the result of the file. | `signal`, `exit_code`, `limit` (with its `limit_*` key) or `diagnostics`; `running` when known |

Every `file` line carries the six-key `summary`. For `build_failed`, every count is `0`: the file added no tests. For `aborted`, the counts cover the `test` lines that the file wrote before it ended or before the runner failed. Those lines stay in the stream and count in the `run` summary.

```json
{"record": "file", "file": "tests/test_codec.bl", "outcome": "ran", "summary": {"total": 0, "passed": 0, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 1}}
{"record": "file", "file": "tests/test_parse.bl", "outcome": "build_failed", "summary": {"total": 0, "passed": 0, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 0},
 "diagnostics": [{"severity": "error", "name": "TypeError", "code": "E0300", "message": "expected Int, found Str", "span": {"file": "tests/test_parse.bl", "line": 14, "col": 22}}]}
{"record": "file", "file": "tests/test_ffi.bl", "outcome": "aborted", "signal": "SIGSEGV", "running": "reads mapped page", "summary": {"total": 2, "passed": 2, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 9}}
{"record": "file", "file": "tests/test_hang.bl", "outcome": "aborted", "limit": "timeout", "limit_ms": 600000, "running": "hangs", "summary": {"total": 0, "passed": 0, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 602004}}
{"record": "file", "file": "tests/test_net.bl", "outcome": "aborted",
 "diagnostics": [{"severity": "error", "name": "TestBinaryDidNotRun", "code": "E0856", "message": "could not start the test binary: EAGAIN"}],
 "summary": {"total": 0, "passed": 0, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 1}}
{"record": "file", "file": "tests/test_pipe.bl", "outcome": "aborted", "running": "reads socket",
 "diagnostics": [{"severity": "error", "name": "TestBinaryDidNotRun", "code": "E0856", "message": "could not wait for the test binary: ECHILD"}],
 "summary": {"total": 2, "passed": 1, "failed": 1, "panicked": 0, "skipped": 0, "duration_ms": 35}}
{"record": "file", "file": "tests/test_lost.bl", "outcome": "aborted",
 "diagnostics": [{"severity": "ice", "name": "TestResultLost", "code": "I0016", "message": "blink test lost the result of this file"}],
 "summary": {"total": 0, "passed": 0, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 0}}
{"record": "run", "summary": {"total": 4, "passed": 3, "failed": 1, "panicked": 0, "skipped": 0, "duration_ms": 602014}, "files": {"total": 7, "ran": 1, "build_failed": 1, "aborted": 5}}
```

The first line is a file that built and holds no tests. Compare it with the second: the counts are the same, and `outcome` tells the two apart.

The last three `file` lines are runner faults. The first one is a spawn failure: the file built, the runner could not start the test binary, and no `test` line exists, so every count is `0`. The second one is a wait failure: the binary wrote two `test` lines, and then the runner could not wait for it. Those two lines stay in the stream and count in the `file` summary and in the `run` summary. `running` names the test that had no `test` line yet. The third one is a lost result: the runner has no data about the file, so it reports `ice`. All three files count in `files.aborted`, so the run exits `1`. The `run` line above counts `files.aborted` as `5`: the signal, the limit and the three faults.

**`build_failed` fields.**

- `diagnostics` is a list of diagnostic objects in the shape of §8.6. It is never empty.
- A diagnostic with no source location has no `span`. It never carries a placeholder location such as `line: 0`.
- When the front end accepts the file and a later build step fails, `diagnostics` holds one diagnostic for that step:
  - A header that an `@ffi` declaration names is not on the host: `severity: "error"`, `ForeignHeaderNotFound` (E0859), with the span of the `@ffi` line. Before it compiles the unit, `blink test` tests each header that an `@ffi` declaration of the file names, the same way `blink build` does (§9.1 *`@ffi`*). The test uses the C compiler, the target, the include paths and the vendored native directories of the unit compile, so a header that the unit compile finds is never reported missing. The test reads only pass or fail. It does not read the text of the C compiler.
  - A header that an `@ffi` declaration names does not compile alone: `severity: "error"`, `ForeignHeaderDidNotCompile` (E0863), with the span of the first `@ffi` line that names it. `blink test` runs this compile after the header test and before the layout test and the prototype test, as `blink build` does (§9.1 *A header that does not compile alone*). It reads only the exit status. `notes` holds the first 10 lines of the output of the C compiler, and the file is `build_failed` with this one diagnostic for the header.
  - The prototype of an `@ffi` declaration does not match the C call: `severity: "error"`, `ForeignPrototypeMismatch` (E0861), with the span of the `@ffi` line. The test runs after the header test and before the unit compile, and `blink build` runs it the same way (§9.1 *The prototype test*). It reads only pass or fail. The message names each failing slot and gives a help only when a probe proves the fix (§9.1 *What E0861 prints*). The test covers every `@ffi` wrapper of the unit, also one with no `header:` whose symbol another header of the unit declares, and a named header that does not declare the symbol for the target (§9.1 *What the prototype test covers*).
  - An `@ffi.struct` mirror does not match its C struct on the target: `severity: "error"`, `ForeignStructMismatch` (E0862), with the span of the `@ffi.struct` line. The test runs after the header test and before the prototype test, and `blink build` runs it the same way (§9.1.3 *Static layout assertions*). It reads only pass or fail. The message names the kind, the Blink field and the target triple; `related` holds the Blink field.
  - The generated C does not compile: `severity: "ice"` (internal compiler error), `GeneratedCDidNotCompile` (I0017). The probable cause is a compiler bug, not an error in the test file. The C compiler compiled a file that holds only `#include <stdio.h>`; if it cannot, the code is E0865. A header that is missing is E0859 and not this code. If the file has its own `@ffi` declaration or a native dependency, a note names them and says that a wrong `@ffi` prototype that the prototype test does not find can also give this code (§9.1, *The prototype test*). A file with none gets no such note.
  - The C compiler gave no verdict: `severity: "error"`, `CCompilerDidNotRun` (E0860), no span. The tool could not start, or a signal ended it (§6.7.3 *The C compiler that gave no verdict*). A C compiler that ran and exited non-zero, with any status, is never this code. The message is the E0860 message of §6.7.3. It does not carry the I0017 note.
  - The C compiler cannot compile a file that holds only `#include <stdio.h>`: `severity: "error"`, `CCompilerCannotCompile` (E0865), no span (§6.7.3 *The C compiler that cannot compile*). It is the one diagnostic of the file, in place of E0855, E0858, E0859, E0861, E0862, E0863 and I0017. Each file that needed a C compile has it, also when the file has an `@ffi` header. `message` is the E0865 message of §6.7.3, `notes` holds its notes, with the first 10 lines of the output of the C compiler, and `help` holds its help, with the command.
  - The link step or a native-dependency step fails: `severity: "error"`. The cause is the project's setup, for example a missing native library.
  - For I0017, a failed link and a failed native-dependency step, `message` names the step and gives the tool's first error line. `notes` is a list of strings. It holds the notes of the diagnostic, if it has any (§6.7.4 for I0017), and then the tool's full output, one line per entry. The text form of I0017 shows only the first 10 lines of that output. `blink test` may cut `notes` short; when it does, the last entry says that the output was cut.

`blink build` reports a stop for each of these causes with the same code, and E0857, E0858, E0860, E0861, E0862, E0863 and E0865 are among them. A stop with E0857, E0858, E0859, E0860, E0861, E0862, E0863 or E0865 exits `1`; a stop with I0017 exits `101` (§6.7.4). The note that I0017 carries for `@ffi` and the E0859 test apply to `blink build` as they do to `blink test`.

This rule changes an earlier one. Before, a header that the host lacked reached I0017, and the file was an internal error. Now it is an error with its own code at the `@ffi` line.

```json
{"record": "file", "file": "tests/test_codec.bl", "outcome": "build_failed", "summary": {"total": 0, "passed": 0, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 0},
 "diagnostics": [{"severity": "error", "name": "ForeignHeaderNotFound", "code": "E0859", "message": "header `zstd.h` was not found by the C compiler on this host", "span": {"file": "tests/test_codec.bl", "line": 3, "col": 1}}]}
{"record": "file", "file": "tests/test_hello.bl", "outcome": "build_failed", "summary": {"total": 0, "passed": 0, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 0},
 "diagnostics": [{"severity": "error", "name": "CCompilerCannotCompile", "code": "E0865", "message": "the C compiler `cc` cannot compile a file that holds only `#include <stdio.h>`",
  "notes": ["the cause is this C compiler or its host, not your Blink source", "the C compiler said (first 10 lines):", "<stdin>:1:10: fatal error: stdio.h: No such file or directory"],
  "help": "repair or replace this C compiler; this command shows the fault without Blink: echo '#include <stdio.h>' | cc -O1 -x c -c - -o build/stdio_probe.o -Werror=incompatible-pointer-types -Werror=int-conversion"}]}
```

**Panel vote** (header test before the unit compile): **5-1** (Minimalism dissented). See [DECISIONS.md](../DECISIONS.md) and [decisions/check-build-promise.md](../decisions/check-build-promise.md).

**`aborted` fields.**

- Exactly one of `signal`, `exit_code`, `limit` and `diagnostics` is present. The set of these four cause keys is closed. A process that a signal ended has no exit code. A limit end has neither `signal` nor `exit_code`: the runner ended the binary, so the line names the limit and not the signal that the runner sent. A runner fault has none of the three. A consumer that reads only `signal` and `exit_code` can see a line with neither, and must read `limit` and `diagnostics` too.
- `limit` is the name of the limit that ended the binary. It is a closed enum: `"timeout"`, `"memory"` or `"processes"`. A limit end carries one more key, `limit_ms` for `"timeout"`, `limit_bytes` for `"memory"` or `limit_count` for `"processes"`, and never a second `limit_*` key (§8.10.7).
- `signal` is the signal name as a string, for example `"SIGSEGV"`. When the platform has no name for the signal, the value is `"SIG<n>"`, for example `"SIG34"`. A signal number is not portable (`SIGBUS` is 7 on Linux and 10 on macOS), so the record never carries a bare number.
- `exit_code` is the code of a process that exited before it reported the end of its run.
- `diagnostics` marks a runner fault: the runner failed, and the test binary did not report how it ended. It is a list in the shape of §8.6, with the same key and the same element shape as for `build_failed`. On an `aborted` line it always holds exactly one diagnostic, and that diagnostic has no `span`. Two codes occur:
  - E0856 `TestBinaryDidNotRun`, `severity: "error"`: the runner could not start the test binary, or could not wait for it to end. The state of the host causes this, for example no free process slot or no memory. `message` is `could not start the test binary: ...` or `could not wait for the test binary: ...` and ends with the system error.
  - I0016 `TestResultLost`, `severity: "ice"`: the runner lost the result of the file. This is a bug in `blink test`, not a fault of the host or of the test file.
- A consumer tells outcomes apart by `outcome`, not by whether `diagnostics` is present. Both `build_failed` and `aborted` can carry it. On `build_failed` it is a list of any length that is not `0`. On `aborted` it holds one element.
- The `test` lines that the file wrote before the fault stay in the stream and count. A spawn failure has none. `blink test` may retry a start that failed, for example after `EAGAIN`. The stream does not show a retry. It shows only the final result.
- `running` is the name of the test that was running when the binary ended. It is present only when `blink test` knows it, and it is never a guess or a placeholder. When the binary ended outside any test, `running` is absent. A line with `diagnostics` can carry it too.

*Informative.* `blink test` can learn `running` because the test lines are written as each test ends: the running test is the first test, in the file's run order under the same filter, that has no `test` line.

**Run counts and exit code.** The `run` line carries `files`:

```
files.total = files.ran + files.build_failed + files.aborted
```

When `files.aborted > 0`, the test counts are a lower bound: tests of an aborted file that wrote no `test` line are in no count.

`blink test` exits `1` when `failed + panicked + files.build_failed + files.aborted > 0`, and `0` otherwise. It has one other exit code: `2` for a usage error (§8.10.7). A usage error stops the run before any file builds, so it has no `file` line and no `run` line, and the counts above do not apply to it. A runner fault on one file is not a usage error. It is an `aborted` file, so the run exits `1`.

**Human-readable output.** A file that does not build prints `BUILD FAILED` and its diagnostics. A file that aborted prints `ABORTED` and how it ended, with the test name when it is known:

```
BUILD FAILED tests/test_parse.bl
  error[E0300]: expected Int, found Str
  at tests/test_parse.bl:14:22

ABORTED tests/test_ffi.bl
  signal SIGSEGV in test "reads mapped page"

ABORTED tests/test_hang.bl
  timed out after 10m in test "hangs"
  help: raise it with --timeout <duration> or [test] timeout in blink.toml; none turns it off

ABORTED tests/test_net.bl
  error[E0856]: could not start the test binary: EAGAIN

ABORTED tests/test_lost.bl
  ice[I0016]: blink test lost the result of this file
  note: this is a bug in blink test; please report it
```

A runner fault prints the diagnostic in its usual form. For I0016 the output says that the fault is a bug in `blink test` and asks the user to report it. A limit end prints the limit, its value and a `help:` line (§8.10.7).

The summary line adds a file clause for each of these counts only when it is above `0`:

```
2 passed, 0 failed (of 2); 1 file did not build, 2 files aborted
```

*Informative.* To test that a compiler rejects a program, or does not yet accept it, write a test that builds: it passes the program's source as a string to a compile step and asserts the result. The project supplies that compile step; the standard library does not.

**Panel vote: 6-0** to remove the `.tmp/<ticket>/` parking workflow, the `--parked` flag, the `parked_file` NDJSON event and the `.tmp/` lint. **5-1** for the behavioral sentence above and **5-1** for the informative note; Minimalism dissented on both (the build-failure behavior belongs with the separate ticket that specifies its record shape, and the note serves only projects whose tests drive a compiler). This supersedes the 5-1 parking vote of the expected-failure decision. See [DECISIONS.md](../DECISIONS.md) and [decisions/parking-removal-and-xfail-ticket.md](../decisions/parking-removal-and-xfail-ticket.md).

**Panel vote** (file outcomes and the line stream): **6-0** for one `file` line per file with the closed `outcome` enum, the `files` counts, the exit code, the lower-bound rule, and `aborted` on an early exit with no end-of-run report; **6-0** for one line per test (after 3-3 in the first vote) and for ignoring an unknown `record` value; **6-0** for the signal name (after 3-3), with flat keys by user (BDFL) tiebreak after 3-3; **4-2** for the severity split by build step (Systems and DevOps dissented: generated C can fail on a user's header, so they wanted `error` for every step), with the tool output in `notes` by user decision; **5-1** for an all-zero `summary` on `build_failed` (Minimalism dissented); **5-1** for `running` with the method left informative (Minimalism dissented); **5-1** for the word `ABORTED` (Web/Scripting dissented for `CRASHED`/`EXITED`). See [DECISIONS.md](../DECISIONS.md) and [decisions/test-file-outcomes.md](../decisions/test-file-outcomes.md).

---

#### 8.10.6 Expected-failure tests (`test.failing`)

A test that **builds and runs** but is *expected* to be red — because the feature it exercises is deliberately not yet implemented — is registered with `test.failing` instead of `test`:

```blink
test.failing(
  "trait impl resolves through alias chain",
  reason: "Phase 3 trait elaboration not yet implemented",
) {
  // ... test body, expected to fail today
}
```

`reason: Str` is **mandatory** and must be non-empty. It tells *why* the test is expected to fail. A missing or empty `reason:` is error E0835. `test.failing` takes no other arguments. To point at tracked work, write the reference in `reason:`. A `test.failing` test shares the name space of `test` (§2.20).

##### Encoding in the NDJSON record

`test.failing` does **not** add a new top-level status and does **not** add a new `cause` value. The four statuses (`passed | failed | panicked | skipped`) and the two `cause` values (`assertion | propagated_error`, §8.10) remain closed enums. Instead, each test record gains two optional fields:

| Field | Type | Meaning |
|-------|------|---------|
| `expected_fail` | `Bool` | `true` iff the test was registered with `test.failing` |
| `xfail_reason` | `Str` | The `reason` from the registration, unchanged. It appears exactly when `expected_fail` appears |

The **expected** (red) case emits `status: "passed"`:

```json
{ "name": "trait impl resolves through alias chain",
  "status": "passed",
  "expected_fail": true,
  "xfail_reason": "Phase 3 trait elaboration not yet implemented" }
```

The test ran, failed as expected, and the runner counts that as a success — `status: "passed"` reflects the *suite-level* outcome.

A panic is also an expected red. Every expected-red record carries one more field, which names the status the test had before `test.failing` inverted it. An expected-red panic also keeps the panic's `message` and, when known, `span`:

| Field | Type | Meaning |
|-------|------|---------|
| `xfail_observed` | `"failed" \| "panicked"` | The status the test would have had without `test.failing` |

```json
{ "name": "trait impl resolves through alias chain",
  "status": "passed",
  "expected_fail": true,
  "xfail_reason": "Phase 3 trait elaboration not yet implemented",
  "xfail_observed": "panicked",
  "message": "unwrap called on None",
  "span": {"file": "tests/test_traits.bl", "line": 40, "col": 9} }
```

Rules for `xfail_observed`:

- It appears only when `expected_fail` is `true` and `status` is `"passed"`. It never appears on any other record.
- Its value is the status the test would have had without `test.failing`. The values are two members of the status enum, `failed` and `panicked`, and never any other string. It is not a separate enum.
- It agrees with the rest of the record: a record with `xfail_observed: "panicked"` carries the panic's `message`, and `span` when known.

A consumer reads `xfail_observed` to find which kind of red a known failure had. It never needs to search `message` text for this.

An **unexpected pass** (the test was expected to fail but actually passed) becomes a suite failure with `status: "failed"`:

```json
{ "name": "trait impl resolves through alias chain",
  "status": "failed",
  "cause": "assertion",
  "assertion": "expected failure, got pass",
  "expected_fail": true,
  "xfail_reason": "Phase 3 trait elaboration not yet implemented" }
```

The suite-failure rule is mechanical. It reads only `status`:

- `status == "failed"` — the suite fails. When `expected_fail` is absent or `false`, this is an ordinary test failure. When `expected_fail` is `true`, this is an unexpected pass, with `cause: "assertion"` and `assertion: "expected failure, got pass"`.
- `status == "panicked"` — the suite fails.
- `status == "passed"` — the suite does not fail. When `expected_fail` is `true`, this is an expected red (see `xfail_observed`).
- `status == "skipped"` — the suite does not fail.

An unexpected pass is the only record with `expected_fail: true` and `status: "failed"`. A consumer tests the pair, not the `assertion` text. `expected_fail` is never true on a `panicked` record.

A skipped `test.failing` test keeps `expected_fail: true` and `xfail_reason`. It has no `xfail_observed`. The run gave no result: the record is neither an expected red nor an unexpected pass.

```json
{ "name": "trait impl resolves through alias chain",
  "status": "skipped",
  "reason": "env gate",
  "expected_fail": true,
  "xfail_reason": "Phase 3 trait elaboration not yet implemented" }
```

For a `test.failing` test that uses `for_each` (§8.10.2): `cases` entries never carry `expected_fail` or `xfail_reason`. The parent record carries them whatever its status.

*Informative:* the human-readable output may mark a skipped `test.failing` test on its skip line, so the text log shows the same facts as the record. This section does not specify the marker, and its text is not stable. Tools read the NDJSON record, not the human output.

There is **no** soft / "warn-only" mode for unexpected passes. The intent of `test.failing` is to record a known red state; the moment it goes green, the test must be moved back to `test(...)` in the same commit that removes the `test.failing` registration.

##### When to use which mechanism

A four-case decision rule, mechanical enough for AI code generators to apply without judgment:

| Situation | Mechanism |
|-----------|-----------|
| The fixture file **does not build** (uses syntax / feature the compiler does not yet accept) | Not a test (§8.10.5); keep it out of the test tree until it builds |
| The fixture builds, runs red, and the feature it exercises is **deliberately not yet implemented** | `test.failing(..., reason:)` |
| The fixture builds, runs red, and the code under test has a **bug** | Ordinary `test(...)` — the failure is the regression signal |
| The fixture builds but should not run yet (environmental gate, slow, etc.) | `skip(reason:)` |

`test.failing` is reserved for the second row only. It is **not** a debugging tool, not a "mark this red for now" convenience, and not a substitute for fixing a bug.

**Panel vote.** Q1 (`.tmp/<ticket>/` parking workflow with runner integration): **5-1**, PLT dissent. Q2 (ship runtime xfail now, not later): **3-3 → user (BDFL) tiebreak in favor of shipping** — Blink users are actively requesting it. Q3 (encoding under closed-status / closed-cause enums): **4-2** for the boolean `expected_fail` field with paired `xfail_reason` (rejected alternatives: new top-level `xfailed` status, new `cause` value). Mandatory non-empty `reason:` and strict-by-default unexpected-pass semantics are non-negotiable mitigations bundled with shipping. See [DECISIONS.md](../DECISIONS.md) and [decisions/xfail-and-parking.md](../decisions/xfail-and-parking.md).

**Superseded in part.** A later decision removed the parking workflow (Q1 above, §8.10.5) and the `br` coupling: the panel voted to remove parking and the closed-ticket lint (**6-0** each), and the user (BDFL) overruled the panel's optional `ticket:` to remove the argument from the language, so `xfail_reason` holds the reason only. See [decisions/parking-removal-and-xfail-ticket.md](../decisions/parking-removal-and-xfail-ticket.md).

**Rule text fixed.** A later panel fixed the suite-failure rule above to match the unexpected-pass example and the runtime. Rule keyed by `status` alone, over all four statuses: **5-1** (Minimalism dissent, for rules keyed by `status` and `expected_fail` together). The "only record" sentence with "a consumer tests the pair": **5-1** after a second round (Systems dissent, for the first sentence only). "`expected_fail` is never true on a `panicked` record", with no sentence on `xfail_observed`: **3-3 → user (BDFL) tiebreak**. No sentence that `expected_fail` is a property of the test: **3-3 → user tiebreak**. The added sentence in §8.10: **5-1** (Minimalism dissent: two copies can drift). See [decisions/xfail-unexpected-pass-rule.md](../decisions/xfail-unexpected-pass-rule.md).

**Skipped records.** A later panel ruled on a skipped `test.failing` test. Both fields on every record of a `test.failing` test, `skipped` included, with the runtime fixed to match: **6-0**. The `xfail_reason` presence rule in its table row: **5-1** (Systems dissent, for one sentence after the table). The `expected_fail` row unchanged: **5-1** (AI/ML dissent, for a row that also says "absent on all other records"). The sentence on a skipped record: **4-2** in the first round, then **6-0** for a reworded sentence, with the wording chosen by plurality and ranked preference (3 first choices of 6). The informative note on human output: **5-1** (Minimalism dissent). The `cases` line: **5-1** (Minimalism dissent, for one clause). See [decisions/xfail-skipped-record.md](../decisions/xfail-skipped-record.md).

---

#### 8.10.7 Test binary limits: `--timeout`, `--memory`, `--processes`

`blink test` runs each test binary as a child with limits (§4.4.8, *Child limits*). A limit covers the whole binary and the programs it starts. It does not cover one test: the runner has no per-test limit. A limit that a binary reaches ends the binary, and the `file` line reports which limit it was (§8.10.5).

**The limits.** One word names each limit in every place: the flag, the `[test]` key, the `limit` value of a `file` line, and the field of `ChildLimits` (§4.4.8). The flag table is the one list of these spellings. The `help:` lines of the human output (below) use exactly the spellings of this table.

| Flag | Value | Default | What it caps |
|------|-------|---------|--------------|
| `--timeout <duration>` | a duration, or `none` | `10m` | The wall-clock time of the test binary, from its start to its end. |
| `--memory <size>` | a size, or `none` | `none` | The memory of the binary and of the programs it starts. |
| `--processes <count>` | an integer of 1 or more, or `none` | `none` | The number of processes and threads of the binary and of the programs it starts. Threads count as well as processes (§4.4.8). |

The timeout is on by default on every host. `--memory` and `--processes` are off until you give them a value. A plain terminal session has no memory limit and no process limit unless you pass the flag, and a plain terminal session cannot apply them at all (*Hosts that cannot apply a limit*).

```sh
blink test                                    # timeout 10m; no memory or process limit
blink test --timeout 30m                      # a longer timeout
blink test --memory 2G --processes 1024       # also cap memory and process count
```

The runner has no flag for the grace period. It uses the default of `ChildLimits`, 2 seconds (§4.4.8). At the deadline the runner sends SIGTERM, and 2 seconds later it sends SIGKILL.

**Values.** A duration is an integer and a unit: `ms`, `s`, `m` or `h`. A size is an integer and a unit: `K`, `M` or `G`. Each unit is a power of 1024: `1K` is 1024 bytes, `1M` is 1024 × 1024 bytes and `1G` is 1024 × 1024 × 1024 bytes. This is the unit of the `memory` field of `ChildLimits`, which counts bytes (§4.4.8). A count is an integer with no unit. Every number must be above zero.

| You write | The runner does |
|-----------|-----------------|
| `--timeout 90s` | Ends the binary after 90 seconds. |
| `--timeout 90` | Error: a duration needs a unit. |
| `--timeout none` | Sets no timeout. |
| `--timeout 0` | Error: zero is not a limit. Use `none`. |
| `--memory 512M` | Caps memory at 512 × 1024 × 1024 bytes. |
| `--memory 2G` | Caps memory at 2 × 1024 × 1024 × 1024 bytes. |
| `--memory 2048` | Error: a size needs a unit. |
| `--processes 1024` | Ends the binary when it goes past 1024 processes and threads. |
| `--processes 0` | Error: zero is not a limit. Use `none`. |

`none` is the only way to turn a limit off. A value of zero in any unit is an error, because `0` for a memory limit reads as "zero bytes", not as "no limit". The error for a value names the flag and says what to do:

```
error: --timeout 0: zero is not a limit
  help: use none to turn the limit off
```

```
error: --timeout 90: a duration needs a unit
  help: write 90s, 90m or 90h; units are ms, s, m and h
```

```
error: --memory 2048: a size needs a unit
  help: write 2048K, 2048M or 2048G; units are K, M and G
```

**The `[test]` table.** `blink.toml` can set the timeout for all callers of `blink test`, so that a bare `blink test` passes in a project whose test files are slow for a good reason. The table takes one key, `timeout`. Its value is a string in the form of the flag value:

```toml
[test]
timeout = "30m"       # "none" turns the timeout off
```

Memory and the process count are flags only. A limit that only some hosts can apply does not belong in a file that every contributor shares. A project that wants these limits in CI passes the flags in its CI script.

`[test]` is a closed table (§8.9.8). A key other than `timeout` is the warning `UnknownManifestKey` (W1002), and the runner reads the table without that key. A `memory` or a `processes` key gets a help line that names the flag:

```toml
[test]
memory = "2G"
```

```
warning[UnknownManifestKey]: `[test]` has no key `memory`
 --> blink.toml:2:1
  |
2 | memory = "2G"
  | ^^^^^^
  = help: memory is a flag only; use --memory <size>
```

This warning means that no memory limit is in force. `--strict` and a `[lints]` entry can make W1002 an error, as for any manifest key.

A `timeout` value that is not a valid duration, or that is not a string, is a usage error (*Usage errors*). The error span is the value:

```toml
[test]
timeout = 1800
```

```
error: [test] timeout: a duration needs a unit
 --> blink.toml:2:11
  |
2 | timeout = 1800
  |           ^^^^
  = help: write "1800s", "30m" or "1h"; units are ms, s, m and h
```

**Precedence.** A flag beats `[test]`, and `[test]` beats the default:

```toml
[test]
timeout = "30m"
```

```sh
blink test                      # timeout 30m
blink test --timeout 5m         # timeout 5m
blink test --timeout none       # no timeout
```

**Limits apply to each binary.** The runner starts the limits again for every test binary. When it runs four files at the same time, each binary has its own limit, so four binaries together can use up to 4 × the `--memory` value and up to 4 × the `--processes` value. A limit does not cover the build of a file (*Build steps*).

```sh
blink test --memory 2G       # four binaries at once: up to 8G of memory in total
```

**Hosts that cannot apply a limit.** `--memory` and `--processes` need Linux with a delegated cgroup v2 (§4.4.8, *Memory and process count need a delegated cgroup v2*). The timeout works on every host. The runner calls `process.can_limit` (§4.4.8) once for each limit in force, before it builds any file. It does not check for each file. A limit that someone asked for and that the host cannot apply stops the run. The runner never drops the limit and never uses a weaker one in its place. A limit that is off, or set to `none`, needs no check.

The error names the flag and the fact about the host in one line, and a help line says what to do:

```
error: --memory needs Linux with a delegated cgroup v2; this session has none
  help: run under `systemd-run --user --scope -p Delegate=yes blink test ...`, or leave out --memory
```

```
error: --processes needs Linux with a delegated cgroup v2; this session has none
  help: run under `systemd-run --user --scope -p Delegate=yes blink test ...`, or leave out --processes
```

When both flags fail, the runner prints both errors. The help line shows one way to get a delegated cgroup v2; §4.4.8 says which hosts have one.

**Usage errors.** A usage error stops `blink test` before it builds any file. These are usage errors: a bad value for `--timeout`, `--memory` or `--processes`, a bad value of `[test] timeout`, a limit that the host cannot apply, a path that does not exist, a path that is neither a file nor a directory, and a selection that holds no test file (*Paths that select no test file*). The runner prints the error as text on standard error, also with `--json`. It writes no `test`, `file` or `run` line, because no file ran. The exit code is `2`. It differs from the exit code `1` of a run with failures, so a script can tell a bad command from a bad test run. A usage error is not an outcome of a test file (§8.10.5).

**Paths that select no test file.** The runner checks every path before it builds any file (§8.10, *Which files `blink test <path>` runs*).

- A path that does not exist is a usage error.
- A path that exists and is neither a file nor a directory (for example `/dev/null` or a FIFO) is a usage error.
- A directory that holds no test file is a usage error. The skips of §8.10 apply to what the walk finds, never to a path that you name.
- A file that you name is never an empty selection. A named file with no `test` declaration is not a usage error: it runs and gives a `file` line with `outcome: "ran"` and total `0`, and the exit code is `0`.
- With several paths, any path that does not exist gives exit `2`, even when the other paths are fine. When all paths together give no test file, the exit code is `2`. Otherwise the runner runs the files that it found and exits by the formula in §8.10.5.
- The runner names every bad path in one run, not only the first. The message for a directory with no test file says what a test file is.

The rule has one plain statement: a directory is searched for test files, and a named file is taken as given.

```sh
blink test empty/               # exit 2, nothing on stdout
blink test empty/ --json        # the same: exit 2, nothing on stdout
```

```
error: no test files in empty/ (a test file is a .bl file with a test block)
```

```sh
blink test missing/             # exit 2
```

```
error: path not found: missing/
```

```sh
blink test /dev/null            # exit 2
```

```
error: not a file or directory: /dev/null
```

The directory `a/` holds tests. The command below builds nothing, because one path does not exist:

```sh
blink test a/ missing/          # exit 2
```

```
error: path not found: missing/
```

Both bad paths appear in one run:

```sh
blink test src/ tset/ tsets/    # exit 2, even though src/ holds tests
```

```
error: path not found: tset/
error: path not found: tsets/
```

A named file and the directory that holds only that file give different results:

```sh
blink test notests/lib.bl       # exit 0: "ran", total 0
blink test notests/             # exit 2
```

```
error: no test files in notests/ (a test file is a .bl file with a test block)
```

With `--json`, the standard output of each usage error above stays empty.

**What the report shows.** A limit end is an `aborted` file (§8.10.5). The `file` line has a `limit` key that holds `"timeout"`, `"memory"` or `"processes"`, and one key that holds the value of the limit. The unit is in the name of the key, and a line has exactly one of them, the one that matches `limit`:

| `limit` | Value key | Unit |
|---------|-----------|------|
| `"timeout"` | `limit_ms` | milliseconds |
| `"memory"` | `limit_bytes` | bytes |
| `"processes"` | `limit_count` | processes and threads |

```json
{"record": "file", "file": "tests/test_hang.bl", "outcome": "aborted", "limit": "timeout", "limit_ms": 600000, "running": "hangs", "summary": {"total": 0, "passed": 0, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 602004}}
{"record": "file", "file": "tests/test_grow.bl", "outcome": "aborted", "limit": "memory", "limit_bytes": 2147483648, "running": "pushes forever", "summary": {"total": 3, "passed": 3, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 4180}}
{"record": "file", "file": "tests/test_fork.bl", "outcome": "aborted", "limit": "processes", "limit_count": 1024, "running": "forks forever", "summary": {"total": 1, "passed": 1, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 880}}
```

There is no `limit_ms` on a memory end and no fourth `limit_*` key. A limit end has no `signal` key, although the runner ended the binary with SIGTERM or SIGKILL: the signal is the runner's own, and it does not tell the reader the cause. The `run` line does not list the limits that were in force.

A limit end always wins over every other end:

- A binary that exits with code `0` during the grace period is `limit: "timeout"`, not `ran`.
- A binary that writes its end-of-run report and then hangs until the deadline is `limit: "timeout"`, not `ran`.
- The `test` lines that the binary wrote before it ended stay in the stream and count, as for any `aborted` file.

The human output prints the cause, the limit and the test. It then prints a `help:` line with the way to change the limit. The line has the spelling of the flag table and uses `none`, never `0`. The `help:` line for the timeout names the flag and the `[test]` key. The lines for memory and the process count name the flag only, because those limits have no `[test]` key.

```
ABORTED tests/test_hang.bl
  timed out after 10m in test "hangs"
  help: raise it with --timeout <duration> or [test] timeout in blink.toml; none turns it off

ABORTED tests/test_grow.bl
  used more than the 2G memory limit in test "pushes forever"
  help: raise it with --memory <size>; none turns it off

ABORTED tests/test_fork.bl
  went past the 1024 process limit in test "forks forever"
  help: raise it with --processes <count>; none turns it off

4 passed, 0 failed (of 4); 3 files aborted
```

The limit in these lines is written in the form that the flag accepts, in the largest unit that has no remainder: `10m`, `90s`, `1500ms`, `2G`, `512M`. When the binary ended outside any test, `running` is absent and the line ends after the limit: `timed out after 10m`. The `help:` line is human output only. It is not in the NDJSON.

**The runner stops its children.** A child that has a limit runs in its own process group, so a terminal Ctrl-C does not reach it (§4.4.8, *Process groups*). `blink test` must therefore send SIGTERM to every live child when it receives SIGINT or SIGTERM. This is a requirement. Without it, Ctrl-C would stop the runner and leave the test binaries running.

**A kill from outside is not a limit.** A kill that the runner did not cause stays `signal: "SIGKILL"`. For example, the memory cap of a container or a service unit ends a binary, and no `--memory` flag was in force. The runner cannot know the cause of that kill, and the report does not guess one:

```json
{"record": "file", "file": "tests/test_big.bl", "outcome": "aborted", "signal": "SIGKILL", "running": "loads the corpus", "summary": {"total": 2, "passed": 2, "failed": 0, "panicked": 0, "skipped": 0, "duration_ms": 31022}}
```

**Build steps.** The limits apply to the test binary only. The build of a file (the compile and link steps of §8.10.5, *`build_failed` fields*) runs with no limit from these flags.

```sh
blink test --timeout 30s    # 30 s for each test binary; the build of a file has no limit
```

**Panel vote: 6-0** for a 10-minute timeout on by default on every host, no runner flag for the grace period, a limit end as `aborted` with exactly one of `signal`, `exit_code`, `limit`, no environment variable, `none` as the only way to turn a limit off, a unit on every duration and size, and one word for each limit in every place. **5-1** for `--memory` and `--processes` in this version (Minimalism dissented: leave them out, and have the repository's own test task route its children through the per-child cap). **5-1** for a `[test]` table with the key `timeout` only (PLT dissented: under this rule a `memory = "2G"` line is a warning, and the run has no cap). **5-1** for one `limit_*` key on a limit `file` line (Minimalism dissented: no value key). **5-1** for no record of the limits in force (PLT dissented: a reader of the NDJSON cannot tell "no memory limit" from "limit set and not reached"). **5-1** for no limits on build steps in this version (Systems dissented: a hung `blinkc` or `cc` blocks the run forever). **6-0** for the `help:` line, after 4-2 in the first vote. See [DECISIONS.md](../DECISIONS.md) and [decisions/test-runner-limits.md](../decisions/test-runner-limits.md).

---

### 8.11 Token Efficiency Analysis

Blink's AI-efficiency gains come from three compounding layers. Each layer delivers real savings; together they are transformative.

#### Layer 1: Syntax (15-25% savings)

Blink's syntax is denser than Python or TypeScript without sacrificing clarity. Token savings from:

| Source | Saving |
|--------|--------|
| No semicolons | ~1 token/statement |
| `fn` vs `function`/`def` | 1 token per declaration |
| `Str` vs `String`, `Int` vs `Integer` | 1 token per type reference |
| No `import` boilerplate (effects provide handles) | 3-10 tokens per file |
| Universal string interpolation (no `f"..."` prefix) | 1 token per interpolated string |
| `T?` vs `Option[T]` in type position | 1-2 tokens per optional |
| `??` vs if-else/ternary for defaults | 2-4 tokens per default |

Cumulative: a typical 50-line function is 15-25% fewer tokens in Blink than the equivalent Python.

#### Layer 2: Structure (25-40% savings)

Blink's design eliminates entire categories of boilerplate:

| Traditional pattern | Blink equivalent | Token savings |
|----|----|----|
| Import statements (5-15 per file) | Effect handles + module system | 80-95% of import tokens |
| Dependency injection setup | Effect handlers | Constructor + binding boilerplate eliminated |
| Class hierarchies for polymorphism | ADTs + traits | No `class`, `extends`, `implements` ceremony |
| Exception handling (try/catch/finally) | `Result[T, E]` + `?` | 60-80% fewer error handling tokens |
| Null checking (`if x is not None`) | `??` and exhaustive matching | 50-70% fewer null-handling tokens |
| Test framework boilerplate | First-class `test` blocks | No `import unittest`, `class TestX`, `def setUp` |

Cumulative: a typical module is 25-40% fewer tokens than equivalent Python including imports, class definitions, and error handling.

#### Layer 3: Access (50-90% savings) — The Transformative Win

This is where Blink pulls away from every other language. The savings come not from syntax but from how the AI accesses code:

| Operation | Traditional (Python + file reads) | Blink (semantic queries) |
|----|----|----|
| Understand project architecture | Read 10-20 files (~50k tokens) | `blink query --layer intent` (~2k tokens) |
| Find all DB-writing functions | grep + manual reading (~5k tokens) | `blink query --effect DB.Write` (~500 tokens) |
| Check a function's contract | Read function + all callers (~3k tokens) | `blink query --layer contract --fn X` (~60 tokens) |
| Understand API surface | Read all public functions (~15k tokens) | `blink query --layer signature --pub` (~4k tokens) |
| Find functions by purpose | grep + reading context (~8k tokens) | `blink query --intent "rate limit"` (~200 tokens) |

The access layer savings compound with the syntax and structure savings. An AI working with Blink uses:
- 15-25% fewer tokens to represent the same code (syntax)
- 25-40% fewer tokens per module due to eliminated boilerplate (structure)
- 50-90% fewer tokens to navigate and understand the codebase (access)

**Combined effect: ~8x effective context capacity vs Python + file-based reads.**

For a 128k-token context window, this means:
- Python + file reads: effectively ~16k tokens of useful code context (rest is boilerplate, imports, irrelevant functions)
- Blink + semantic queries: effectively ~128k tokens of useful code context

The AI can hold an entire medium-sized project in its working memory. It can make cross-cutting changes that require understanding dozens of functions. It can refactor with full architectural context. This is the difference between an AI that edits one function at a time and an AI that understands the system.

---

### 8.12 Semantic Diffs

Standard `git diff` shows textual changes — lines added, lines removed. Blink's `blink diff` understands what changed semantically:

```sh
blink diff HEAD~1
```

```json
{
  "module": "auth",
  "changes": [
    {
      "function": "verify_creds",
      "kind": "implementation_changed",
      "summary": "Added cache lookup before database query",
      "effects_added": ["Cache"],
      "effects_removed": [],
      "contracts": {
        "status": "all_satisfied",
        "reverified": true
      },
      "intent_changed": false
    },
    {
      "function": "revoke_session",
      "kind": "new_function",
      "intent": "Invalidate all tokens for a user",
      "effects": ["DB.Write", "Cache"]
    }
  ]
}
```

Semantic diffs answer the questions humans and AI actually care about:
- Did this change add new effects? (security review concern)
- Are all contracts still satisfied? (correctness concern)
- Did the intent change, or just the implementation? (scope concern)
- What new API surface was added? (review concern)

---

### 8.13 `blink eval` — Fast Interactive Execution

For rapid AI iteration, `blink eval` interprets code with full type checking and effect tracking — no compilation step:

```sh
blink eval "auth.login(\"test@example.com\", \"pass123\", \"127.0.0.1\")"
```

```json
{
  "result": "Ok(AuthSuccess { user: User { id: 7 }, token: Token { exp: \"2026-02-06T12:00:00Z\" } })",
  "type": "AuthResult",
  "effects_observed": ["IO", "DB.Read", "Cache"],
  "contracts": {"satisfied": 4, "total": 4},
  "duration_ms": 183
}
```

The AI gets structured feedback — result value, type, effects actually performed, contract satisfaction — in a single JSON response. This replaces the "run it, read stdout, hope the output makes sense" pattern.

`blink eval` is for development and testing. Production always uses the AOT-compiled binary.

---

### 8.14 Complete CLI Reference

| Command | Description |
|---------|-------------|
| **Build & Run** | |
| `blink build` | Compile to native binary. With no `fn main`, write no binary and exit `0` (§6.7.7) |
| `blink build --target wasm` | Compile to WebAssembly |
| `blink run` | Compile and execute in one step. With no `fn main`, exit `2` before any compile (§6.7.7) |
| `blink run --trace` | Run with full execution tracing (NDJSON to stderr) |
| `blink run --trace=<filter>` | Run with filtered tracing (see §8.15) |
| `blink check` | Check the program. A clean result promises the build (§6.7) |
| `blink fix <file>` | Apply the machine-applicable fixes of a file's diagnostics (§8.6) |
| `blink eval <expr>` | Interpret an expression with full checking |
| **Query & Inspect** | |
| `blink query --layer intent` | Get doc comment summaries for all functions |
| `blink query --layer signature` | Get function signatures with types and effects |
| `blink query --layer contract` | Get signatures + @requires/@ensures |
| `blink query --layer full --fn <name>` | Get complete implementation of a function |
| `blink query --effect <Effect>` | Find functions by effect |
| `blink query --type "<pattern>"` | Find functions by type signature pattern |
| `blink query --intent "<text>"` | Find functions by intent (semantic search) |
| `blink query --ensures "<predicate>"` | Find functions by contract |
| `blink query --pub` | Filter to public API only |
| `blink query --pure` | Filter to pure functions only: the row is empty, or holds only `Arena` (§4.16.3). The output shows the row |
| `blink query --module <name>` | Scope query to a module |
| **Testing** | |
| `blink test` | Run all tests |
| `blink test --filter "<pattern>"` | Run tests matching pattern |
| `blink test --prop` | Run property tests only |
| `blink test --doc` | Run doc-tests only |
| `blink test --coverage` | Run with coverage reporting |
| `blink test --seed <u64>` | Fix the suite seed (hex `0x...` or decimal) for reproducible random tests (§8.10.4) |
| `blink test --json` | Output results as structured JSON |
| **Formatting & Style** | |
| `blink fmt` | Format all files (canonical style) |
| `blink fmt <file>` | Format one file |
| **Dependencies** | |
| `blink add <pkg>` | Add a dependency |
| `blink remove <pkg>` | Remove a dependency |
| `blink update` | Update all dependencies within constraints |
| `blink update <pkg>` | Update one dependency |
| **Alternatives** | |
| `blink alt list` | List all alternatives in the project |
| `blink alt list <fn>` | List alternatives for a specific function |
| `blink alt select <alt-id>` | Activate an alternative implementation |
| `blink alt compare <fn>` | Compare alternatives side-by-side |
| **Diagnostics & Analysis** | |
| `blink diff [ref]` | Semantic diff against a git ref |
| `blink trace <requirement>` | Show all code linked to a requirement ID |
| `blink ast <file>` | Dump AST as JSON |
| **Daemon** | |
| `blink daemon start` | Start compiler daemon explicitly |
| `blink daemon status` | Show daemon status and graph stats |
| `blink daemon stop` | Stop compiler daemon |
| **Language Reference** | |
| `blink llms` | Print the index of the language reference (§8.17) |
| `blink llms --full` | Print the core: the language rules, at most 46,000 bytes |
| `blink llms --topic <name>` | Print one topic, at most 12 KiB |
| `blink llms --list` | List topic names with their sizes in bytes |
| `blink llms --all` | Print the core and every topic |
| **Evolution** | |
| `blink migrate` | Apply deprecation fixes, update edition in blink.toml |
| `blink migrate --dry-run` | Show what `migrate` would change without applying |
| `blink editions` | List all editions with changes and deprecations |
| `blink editions --breaking` | Show only breaking/removal changes per edition |
| `blink editions --json` | Machine-readable edition changelog |

All commands that produce output accept `--json` for structured JSON output. All commands that operate on code use the compiler daemon for incremental performance.

---

### 8.15 Runtime Execution Tracing

The `--trace` flag enables structured runtime tracing of compiled Blink programs. Output is NDJSON (one JSON object per line) to stderr, enabling observation of function calls, state mutations, and effect invocations without modifying source code.

#### 8.15.1 Usage

```sh
blink run app.bl --trace                              # trace everything
blink run app.bl --trace=fn:skip_newlines             # single function
blink run app.bl --trace=fn:Point.norm                # one method
blink run app.bl --trace=fn:main.main.fn@11:25        # one closure (§8.15.8)
blink run app.bl --trace=module:parser,depth:3        # AND composition
blink run app.bl --trace=fn:skip_newlines+parse_block # OR within key
blink run app.bl --trace=effect:FS.Write              # specific effect type
blink run app.bl --trace=event:state                  # only state events
```

Trace output goes to stderr. Program stdout is unaffected. Pipe through `jq` for filtering:

```sh
blink run app.bl --trace 2>trace.ndjson
cat trace.ndjson | jq 'select(.event == "state" and .var == "pending_comments")'
```

#### 8.15.2 Event Types

Four event types form a complete and orthogonal basis for observation of the execution of a program. A fifth type, `note`, does not observe the program. It carries a message that the program wrote with `trace.log` (§8.15.7):

| Event | Observes | Description |
|-------|----------|-------------|
| `enter` | Function application | Function call with arguments and source location |
| `exit` | Function return | Return value and wall-time duration |
| `state` | Store transitions | Mutation of `let mut` bindings |
| `effect` | Effect operations | Algebraic effect invocations (IO, FS, DB, etc.) |
| `note` | A program message | A message from a `trace.log` call (§8.15.7). It is not an effect operation |

Program termination events (`panic`, assertion failures) are not trace events — they produce structured diagnostics through the existing error reporting pipeline (§8.6).

#### 8.15.3 Schema

All events share common fields:

| Field | Type | Present | Description |
|-------|------|---------|-------------|
| `ts_us` | Int | all | Monotonic microseconds since trace start |
| `event` | Str | all | `"enter"` \| `"exit"` \| `"state"` \| `"effect"` \| `"note"` |
| `fn` | Str | all | Name of the frame (§8.15.8): `module.function`, `module.Type.method`, or the name of a closure, a handler body, a default body or a test block |
| `module` | Str | all | Module name |
| `depth` | Int | all | Number of traced frames above this one on the same thread (0 = none). A std fn adds no step (§8.15.8). It is not the depth of the C stack |

Per-event fields:

| Field | Type | Event | Description |
|-------|------|-------|-------------|
| `span` | `{file, line, col}` | `enter` | Source location (same shape as diagnostic spans, §8.6) |
| `args` | `{name: str}` | `enter` | Function arguments as value strings (§8.15.9). Omitted if no args |
| `duration_us` | Int | `exit` | Wall time in function (microseconds) |
| `return` | Str | `exit` | Return value as a value string |
| `var` | Str | `state` | Variable name |
| `op` | Str | `state` | `"assign"`, or the name of the mutating method (§8.15.11) |
| `value` | Str | `state` | New value of the whole binding as a value string (post-mutation) |
| `effect` | Str | `effect` | Effect type. A built-in effect has no module: `"IO.Print"`, `"FS.Write"`. A user effect has its module: `"main.Log"` (§8.15.10) |
| `op` | Str | `effect` | The call as the program writes it (e.g. `"io.println"`, `"log.emit"`) (§8.15.10) |
| `args` | `{name: str}` | `effect` | Every parameter of the operation, by its declared name, as value strings. Omitted if the operation has no parameters |
| `channel` | Str | `note` | The channel name that the `trace.log` call gave |
| `msg` | Str | `note` | The message text. Values longer than 200 characters are truncated, with `"truncated":true` appended |

Design notes:
- **`span` appears only on `enter`** — source location is static per function.
- **`module` is a separate field** despite being derivable from `fn` — enables O(1) module-level filtering without string splitting.
- **`duration_us` on `exit`** — computed by the emitter rather than requiring consumers to maintain an enter-timestamp stack.
- **All values are value strings** (§8.15.9) — bounded serialization cost; values longer than 200 characters are truncated with a `"truncated":true` field appended.

#### 8.15.4 Example

A function that enters, mutates state, performs an effect, and exits. The effect `FS.Write` has the call `fs.write(path: Str, content: Str)`, so its event has one `args` key for each parameter:

```json
{"ts_us":18042,"event":"enter","fn":"parser.write_output","module":"parser","depth":3,"span":{"file":"src/parser.bl","line":142,"col":1},"args":{"path":"out.c"}}
{"ts_us":18044,"event":"state","fn":"parser.write_output","module":"parser","depth":3,"var":"files_written","op":"assign","value":"1"}
{"ts_us":18045,"event":"effect","fn":"parser.write_output","module":"parser","depth":3,"effect":"FS.Write","op":"fs.write","args":{"path":"out.c","content":"int main(void) {}"}}
{"ts_us":18048,"event":"exit","fn":"parser.write_output","module":"parser","depth":3,"duration_us":6,"return":"()"}
```

#### 8.15.5 Filter Syntax

Filters use colon-syntax: `--trace=key:value`. Multiple filters compose with AND (comma-separated). Multiple values for the same key compose with OR (`+` separator).

| Filter | Meaning |
|--------|---------|
| `fn:<name>` | Match the frame name (§8.15.8) by whole dot segments, from the end |
| `module:<name>` | Match module name |
| `depth:<n>` | Events at call depth <= N (`<n>` is ASCII digits only) |
| `event:<type>` | Only emit specified event types (`event:note` selects `note` events) |
| `effect:<name>` | Match effect type (e.g. `FS.Write`) by whole dot segments |
| `state:<var>` | Match state variable name |

Examples:

```sh
blink run app.bl --trace=module:parser,depth:2          # parser module, depth <= 2
blink run app.bl --trace=fn:skip_newlines+parse_block   # two functions (OR)
blink run app.bl --trace=event:state,module:parser      # state events in parser only
```

**Items (changed rule).** The value of `--trace=` and of `BLINK_TRACE` is a list of filters separated by `,`. The value of a filter is a list separated by `+`. The program reads each `,` item and each `+` item with the item rule of `BLINK_TRACE_CHANNELS` (§8.15.7): it trims ASCII space and tab from the two ends of the item, and it skips an item that is empty after the trim. A space inside an item stays, so a space next to the `:` is part of the key or of the value. A runtime that reads each item as exact text, with no trim, does not conform. No valid key and no valid value has a space at an end of the item, so the trim changes the reading only of a value that has a space at an end of an item, or an empty item.

| Value | Filters |
|-------|---------|
| `fn:a,depth:2` | `fn:a` and `depth:2` |
| `fn:a, depth:2` | `fn:a` and `depth:2` |
| `fn:a,,depth:2` | `fn:a` and `depth:2` |
| `fn:a,depth:2,` | `fn:a` and `depth:2` |
| `fn:a + b` | `fn` is `a` or `b` |
| `fn:a++b` | `fn` is `a` or `b` |
| `depth : 2` | not the filter `depth:2`: the key is `depth ` (a space inside the item stays) |

**The key and the value.** The key ends at the first `:` of the item. A later `:` is part of the value, because the name of a closure holds `@` and `:` (§8.15.8).

**`fn:`.** The value matches a frame when the frame name equals the value, or ends with `.` and the value. The match uses whole dot segments. `fn:norm`, `fn:Point.norm` and `fn:main.Point.norm` match the frame `main.Point.norm`. `fn:oint.norm` and `fn:um` do not.

**`effect:`.** The value selects an effect when it names the effect, or a parent of the effect, by whole dot segments. The effect can have its module or not. `effect:FS` selects `FS`, `FS.Write` and `FS.Read`. `effect:F` selects nothing. `effect:FS.Write` does not select `FS.Read`. For the user effect `Log` of the module `p`, both `effect:Log` and `effect:p.Log` select it. `effect:p` alone selects nothing.

**`module:` and `state:`** match the whole text of the module name and of the binding name.

**`depth:`.** The value is one or more ASCII digits `0` to `9` and nothing else, and the number must fit in `Int`. A sign is not a digit, so `depth:-1` and `depth:+3` are bad filters. A number that does not fit in `Int` is a bad filter with the same error shape as a sign. Leading zeros are digits: `depth:03` is `depth:3`. `main` is at depth 0, so `depth:0` selects the events of `main` only.

**The word `all`.** The item `all` selects every event. It is valid only when every item of the list is `all`. `all` beside an item that is not `all` is a bad filter, in any place of the list and also when `all` occurs more than once. An item with no `:` that is not `all` has no key, so it is a bad filter too. Case counts. `all` is a word of the `,` list only: in `fn:all`, the text `all` is a frame name.

`BLINK_TRACE_CHANNELS` is a separate list with a separate rule (§8.15.7). There, `all` in any place of the list turns on every channel. The rule for `all` in a filter list does not change that rule, and that rule does not change this one.

**A list with no items.** If no item is left after the item rule, the list has zero filters, and zero filters select every event. This is the same result as an unset `BLINK_TRACE` and as a bare `--trace`. It holds for `--trace=` and for `BLINK_TRACE`. It is not the empty value of §8.15.12: that is a key with nothing after the `:`, as in `fn:`.

| Value | Result |
|-------|--------|
| `all` | every event |
| `all,` | every event (one item is left: `all`) |
| `all,all` | every event |
| `all,fn:add` | bad filter, exit code 2 |
| `fn:add,all` | bad filter, exit code 2 |
| `all,fn:add,all` | bad filter, exit code 2 (a second `all` does not make the list good) |
| `fn:all` | the filter `fn` with the value `all`: a frame named `all` |
| `add` | bad filter, exit code 2: no `:`, so no key |
| `depth:0` | events at depth 0 |
| `depth:03` | the same as `depth:3` |
| `depth:-1` | bad filter, exit code 2 |
| `depth:+3` | bad filter, exit code 2 |
| `depth:99999999999999999999` | bad filter, exit code 2 (20 digits do not fit in `Int`) |
| `""`, `" "`, `","`, `" , "` | no filters: every event (one case) |
| `fn:` | bad filter, exit code 2 (empty value) |

The quotes in the rows with spaces mark the end spaces; they are not part of the value.

Example output of a bad filter. The words are an example; the spec does not require them. The text must name the source of the value (§8.15.12):

```
$ blink run p.bl --trace=depth:-1
error: bad --trace value "depth:-1": depth takes digits only
$ blink run p.bl --trace=depth:99999999999999999999
error: bad --trace value "depth:99999999999999999999": depth takes digits only, and the number must fit in Int
$ blink run p.bl --trace=fn:add,all
error: bad --trace value "fn:add,all": `all` cannot be used with another filter
$ BLINK_TRACE=depth:-1 ./p                 # a traced binary that a person starts by hand
error: bad BLINK_TRACE value "depth:-1": depth takes digits only
```

Here `p.bl` is `fn add(a: Int, b: Int) -> Int { a + b }` and `fn main() ! IO { io.println("{add(1, 2)}") }`. `blink run p.bl --trace=all,all` and `blink run p.bl --trace=` write every event of `main` and `add`, then `3`.

Bare `--trace` with no value traces all events. The `BLINK_TRACE` environment variable accepts the same filter syntax; a traced binary reads it (§8.15.13), and `blink run` does not read it to decide how to build. A bad filter is an error (§8.15.12). The `fn:`, `module:` and `depth:` filters apply to a `note` event. A `note` event has no effect type and no state variable, so an `effect:` or `state:` filter does not select it.

#### 8.15.6 Timestamp Semantics

`ts_us` is a monotonic microsecond counter relative to trace start (not wall-clock time). Microsecond resolution matches the instrumentation overhead — sub-microsecond precision would measure the tracer, not the program.

#### 8.15.7 Trace Notes: `trace.log`

A program can leave development notes in the trace output. `trace.log(channel: Str, msg: Str)` is a built-in call. It has no row, so a fn that calls it needs no declaration for it, and no handler receives the call. It is trace output (§4.4, *Runtime writes are not operations*), not an `IO.Eprint` operation.

```blink
fn lower(id: Int) -> Int {
    trace.log("mono", "lower {id}")
    id + 1
}
```

`lower` has no row.

**The gate.** The env var `BLINK_TRACE_CHANNELS` turns channels on. Its value is a list of items separated by `,`. The program reads the var once, when it starts. A later `env.set_var` does not change it. It is separate from `BLINK_TRACE` (§8.15.5). No call asks whether a channel is on. With `BLINK_TRACE_CHANNELS=mono`, `lower(4)` writes `[trace:mono] lower 4` to stderr. If the var is unset, or does not name `mono`, `lower(4)` writes nothing.

**The items (changed rule).** The program reads the value in four steps. It splits the value on `,`. It trims ASCII space and tab from the two ends of each item; a space inside an item stays. It skips each item that is empty after the trim. It matches each other item against a channel name by exact text, and case counts. The item `all`, in any place in the list, turns on every channel. There is no warning for any value. A runtime that matches the items with no trim, or that reads `all` only as the whole value, does not conform.

| Value | Channels on |
|-------|-------------|
| `mono` | `mono` |
| `mono, walk` | `mono` and `walk` |
| `mono,,walk,` | `mono` and `walk` |
| `" , "` | none |
| `mono,all` | every channel |
| `all` | every channel |
| `Mono` | none: the channel `mono` stays off (case counts) |
| `mo no` | only the channel `mo no` (a space inside an item stays) |

The quotes in the row `" , "` mark the end spaces; they are not part of the value. With `BLINK_TRACE_CHANNELS="walk, mono"`, `lower(4)` writes `[trace:mono] lower 4` to stderr.

This list is not the list of `BLINK_TRACE`. In `BLINK_TRACE`, `all` beside another item is a bad filter, and a list with no items selects every event (§8.15.5).

**A binding named `trace`.** `trace` is not an effect handle, and a binding may have this name. An effect may not be named `Trace` (E0559, §4.3). A binding named `trace` hides the built-in `trace.log` by lexical scope, as a local named `io` or `env` hides that handle in a fn that does not declare its effect (§3c.4 *Effect Handle Operations*). The binding can be a module-level fn, a parameter or a local. In the scope of that binding, `trace.log` is a method call on the binding. A built-in handle differs here: a module-level fn does not hide it (§3c.4 *The names of the built-in handles*). If the binding has no method `log`, the call is `UnresolvedMethod` (E0505):

```blink
fn trace(phase: Str, msg: Str) { }

fn f() {
    trace.log("c", "x")
}
```

The compiler reports:

```
error[UnresolvedMethod]: unresolved method `.log` on type Fn(Str, Str) -> ()
  help: `trace` here is the fn at line 1, which hides the built-in `trace.log`; rename the fn to use it
```

The `help` line is example output. It shows the hint that a compiler gives; the spec does not require its words. A local `let trace = 5` gives the same error for the type `Int`.

A module-level `trace` hides the built-in only in the module that declares it. In another module, `trace.log` is the built-in:

```blink
// a.bl
pub fn trace(phase: Str, msg: Str) { }

pub fn run() {
    trace.log("c", "x")     // error[UnresolvedMethod]: `trace` here is the fn of this module
}
```

```blink
// b.bl
import a

fn g() {
    trace.log("c", "x")     // accepted: the built-in. `a.trace` does not hide it in `b`
}
```

A binding named `on_panic` hides the built-in panic hook in the same way, and the error at the `with` item has a note of the same shape: it names the hiding binding and says that it hides the built-in (§2.20 *Panic Hook: `on_panic`*). The `trace` note stays an example, as above. The `on_panic` note is required.

**The form.** By default a call writes one text line, `[trace:<channel>] <msg>`, to stderr. When `--trace` is on (§8.15.1), the same call writes a `note` event to the NDJSON stream, in place of the text line, so that each stderr line is valid JSON:

```json
{"ts_us":40,"event":"note","fn":"main.lower","module":"main","depth":1,"channel":"mono","msg":"lower 4"}
```

The `BLINK_TRACE_CHANNELS` gate applies in both forms. The `event:note` filter selects the `note` events.

**`msg` is lazy.** The program does not evaluate `msg` when the channel is off. For this reason `msg` may only read state: it may read a module-level `let` or `let mut` binding directly, and call fns with an empty row (`Arena` does not count, §4.16.3). It adds no `State` to the row of the enclosing fn. A write to state, a call of a fn that has a row, and any handler operation (even a read through a handler, such as `env.cwd()`) in `msg` is `TraceMessageEffect` (E0566):

```blink
let mut depth = 0

fn walk(n: Int) -> Int {
    trace.log("walk", "depth={depth}")           // accepted: a direct read of a module binding
    trace.log("walk", "dir={env.cwd()}")         // error[TraceMessageEffect] E0566: `msg` calls `env.cwd`, a handler operation
    trace.log("walk", "next={next_id()}")        // error[TraceMessageEffect] E0566: `msg` calls `next_id`, which has a row
    trace.log("walk", "d={bump()}")              // error[TraceMessageEffect] E0566: `msg` calls `bump`, which writes `depth`
    n
}
```

**Known limit.** A `msg` that panics does so only when its channel is on, in the same way as a `debug_assert` that is off hides the panic of its condition. A program that is correct with the channel off can panic with it on. Keep `msg` simple.

**A trace call does not keep code alive.** A `trace.log` call is not an observable effect of the program. If the compiler drops a call to a fn that has an empty row and whose result no code uses, the `trace.log` lines in that fn do not appear. A call that does run writes its line once. The program does not reorder or merge the lines of one thread.

```blink
fn cost(n: Int) -> Int {
    trace.log("c", "cost {n}")
    n * 2
}

fn main() ! IO {
    let _ = cost(3)
    io.println("done")
}
```

With `BLINK_TRACE_CHANNELS=c`, stdout is `done`. stderr is `[trace:c] cost 3`, or empty if the compiler dropped the call to `cost`. With the var unset, stderr is empty. stdout is `done` in all cases.

**Order.** The lines of a thread come in program order with the other stderr writes of the same thread (`io.eprintln` and the like). The order against stdout is not specified. A capturing handler (`capture_eprint`) does not see trace lines, so its list is outside this rule:

```blink
fn main() ! IO {
    io.eprintln("a")
    trace.log("t", "b")
    io.eprintln("c")
}
```

With `BLINK_TRACE_CHANNELS=t`, stderr is `a`, `[trace:t] b`, `c`, in this order.

**Panel vote:** **5-1** for a rowless built-in tracer (Minimalism dissented: no tracer). **5-1** for a lazy `msg` (Minimalism dissented: reject any state read). **5-1** that a trace call does not keep code alive (AI/ML dissented: the call keeps code alive). **6-0** for program order. **5-1** for a text line by default and a `note` event under `--trace` (Minimalism dissented: always a text line). See [decisions/panic-hook-and-dev-trace.md](../decisions/panic-hook-and-dev-trace.md).

#### 8.15.8 Frames and Names

A **frame** is a piece of code that writes an `enter` event when it starts and an `exit` event when it ends. The `fn` field of an event holds the name of the innermost frame. These pieces of code are frames:

| Code | Frame? | Name |
|------|--------|------|
| A fn of the program or of a package | yes | `module.function` |
| A method | yes | `module.Type.method` |
| A closure | yes | `<enclosing frame>.fn@L:C` |
| The body of an operation in a `with handler` block | yes | `<enclosing frame>.handler@L:C.<EffectPath>.<op>` |
| The default body of an operation of a user effect | yes | `module.<EffectPath>.<op>` |
| A `test` block that runs traced | yes | `module.test@L:C` |
| A fn of the std library | no | none |
| A method that `@derive` makes | no | none |

**The grammar of a name.** This is the one place that defines the names of frames:

```
name         = function | method | closure | handler-body | default-body | test
function     = module "." ident
method       = module "." Type "." ident
closure      = name "." "fn" "@" position
handler-body = name "." "handler" "@" position "." EffectPath "." ident
default-body = module "." EffectPath "." ident
test         = module "." "test" "@" position
position     = line ":" column
EffectPath   = Effect | Effect "." Sub
```

- `module` is the module that holds the code.
- In `closure` and `handler-body`, the leading `name` is the name of the frame that holds the closure or the `with handler` block.
- `line` and `column` count from 1. They give the place of the keyword (`fn`, `handler` or `test`) in the source file. The `enter` event of such a frame has the same place in its `span`.
- `EffectPath` is the effect that declares the operation, written with its parent, as in `Log` or `Metrics.Emit`. For a built-in effect, it is `IO.Print`, `FS.Write` and so on.
- A name holds no `<`, `>`, space or quote character. A shell needs no quotes for `--trace=fn:main.main.fn@11:25`.
- A type and an effect cannot have the same name in one module (§2.12.1). For this reason `main.Log.emit` names one thing.

Example (the line numbers are in the left column):

```blink
 1  effect Log {
 2      fn write(s: Str)
 3      fn emit(s: Str) { log.write(s) }
 4  }
 5
 6  fn run() ! Log {
 7      log.emit("a")
 8  }
 9
10  fn main() ! IO {
11      let ys = [1, 2].map(fn(x: Int) -> Int { x + 1 })
12      with handler Log {
13          fn write(s: Str) { }
14      } {
15          run()
16      }
17  }
```

| Frame | Name |
|-------|------|
| `main` | `main.main` |
| the closure on line 11 | `main.main.fn@11:25` |
| `run` | `main.run` |
| the default body of `emit` (line 3) | `main.Log.emit` |
| the body of `write` in the handler (line 13) | `main.main.handler@12:10.Log.write` |

A `test` block on line 12, column 1 of the file `main.bl` has the name `main.test@12:1`.

**Test blocks.** A `test` block is a frame at depth 0 when it runs traced. The spec does not say how a test run turns tracing on.

**Depth.** `depth` counts the traced frames above the frame on the same thread. A std fn is not a frame, so a call of a std fn adds no step, and a closure that a std fn calls (such as the closure that `map` calls) has the depth of the frame that called `map`, plus one. A frame of a package is a traced frame. The filter `module:` cuts it out of the output.

#### 8.15.9 Value Strings

The program writes a value as a string in `args`, `return`, `value` and the `args` of an `effect` event. The string is:

1. the `Display` text of the value, if the type has `Display`;
2. else the `Debug` text, if the type has `Debug`;
3. else `<TypeName>`, with the name of the type.

A value is never left out. A type that has a derived `Debug` takes the same chain, also when the type is opaque. `Bytes` takes the same chain. It has no `Display`, so its string is its `Debug` text, the `Bytes` row of *Container Debug Rendering* (§3.6.1), and the cut below applies to it. A call to `Display` or `Debug` that the tracer makes writes no event.

The program cuts a string that is longer than 200 characters and appends `"truncated":true` to the event. The cut is on the text, so a hand-written `Display` or `Debug` impl runs to its end before the cut. The cost of such an impl is the cost of the impl.

**Known limits.**

- A `state` event holds the whole binding. If two changes of a long value differ only after the cut, the two events can look the same.
- A `Display` or `Debug` impl that panics panics only when the program runs traced, as a `msg` that panics does under `trace.log` (§8.15.7). A program that is correct without `--trace` can panic with it.

**Secrets.** A trace shows `Debug` text, and people paste traces into tickets. `@derive(Debug)` on an opaque type shows its hidden fields (§2.12.2). To keep a field out of a trace, write the `Debug` impl by hand. The program does not filter the `args` of an `effect` event: the text that `env.var` returns, and the `content` of `fs.write`, reach stderr.

#### 8.15.10 Effect Events

A call of an effect operation writes one `effect` event. This holds for an operation in any code, also in std code. The program credits the event to the innermost traced frame.

An operation that a handler serves or that falls to a default body writes one event for each dispatch. A default body that calls another operation of the effect is a second dispatch and writes a second event.

| Field | Value |
|-------|-------|
| `effect` | A built-in effect has no module: `IO.Print`. A user effect has its module: `p.Log`. |
| `op` | The call as the program writes it: `io.println`, `io.print`, `io.print_raw`, or `log.emit` for the operation `emit` of the effect `Log`. |
| `args` | Every parameter of the operation, by the declared name. Omitted if the operation has no parameters. |

The `op` string of a user effect is the lowercase handle of the effect, then `.`, then the operation. For the built-in IO operations, the "Called by" column of the table in §4.4 gives the call, and the declared parameter name gives the `args` key: `io.println(x)` has the key `msg`, and `io.print_raw(s)` has the key `s`.

Example. With a handler of `IO.Print` that has no `print_raw`, the call `io.print_raw("c")` is one dispatch of `print_raw`. The default body of `print_raw` then calls `print_no_nl`, which is a second dispatch. Each dispatch writes one event:

```blink
fn main() ! IO {
    with handler IO.Print {
        fn print_no_nl(_msg: Str) { }
    } {
        io.print_raw("c")
    }
}
```

```json
{"ts_us":9,"event":"effect","fn":"main.main","module":"main","depth":0,"effect":"IO.Print","op":"io.print_raw","args":{"s":"c"}}
{"ts_us":11,"event":"effect","fn":"main.main","module":"main","depth":0,"effect":"IO.Print","op":"io.print","args":{"msg":"c"}}
```

The default handler of `IO.Print` serves `print_raw` itself (§4.4). With the default handler, `io.print_raw("c")` writes the first event only.

The `effect:` filter selects an event by the `effect` field (§8.15.5).

#### 8.15.11 State Events

A `state` event reports a change of a `let mut` binding. The binding is the one that the `var` field names.

| Change | `op` |
|--------|------|
| `x = v`, `x += v` and the other compound forms | `assign` |
| A call of a mutating method on the binding, or on a part of it | The name of the method: `push`, `pop`, `insert`, `remove`, `set`, `clear` and so on |
| A write to a field: `p.x = 1` | `assign` |

- A **mutating method** is a method with a `mut self` receiver. The set of names is open: a method that a library adds has its own name as `op`. A consumer that switches on `op` needs a default arm.
- A write to a part of a binding (a field, as in `p.x = 1`) writes one event. `var` is the root binding and `value` is the whole binding after the change. There is no field that names the part.
- A call of a mutating method writes one event, also when it changes nothing (`pop` on an empty list).
- The first `let mut` binding of a value is not a change and writes no event.

```blink
@derive(Debug)
type Point { x: Int, y: Int }

fn main() {
    let mut xs = [3, 1, 2]
    xs.push(4)
    xs.set(0, 9)
    let mut p = Point { x: 0, y: 0 }
    p.x = 1
}
```

```json
{"ts_us":5,"event":"state","fn":"main.main","module":"main","depth":0,"var":"xs","op":"push","value":"[3, 1, 2, 4]"}
{"ts_us":6,"event":"state","fn":"main.main","module":"main","depth":0,"var":"xs","op":"set","value":"[9, 1, 2, 4]"}
{"ts_us":7,"event":"state","fn":"main.main","module":"main","depth":0,"var":"p","op":"assign","value":"Point { x: 1, y: 0 }"}
```

#### 8.15.12 Errors in a Filter

A bad trace filter is a usage error (*Usage errors*, §8.10.7): the program prints text on stderr, writes no trace event, and exits with code `2` before `main` starts. These are bad filters: a key that is not in §8.15.5 (an item with no `:` has no key, unless it is the word `all`), an empty value, `all` beside an item that is not `all`, a `depth:` value that is not ASCII digits or does not fit in `Int`, and an `event:` value that is not an event type. A list with no items is not a bad filter: it selects every event (§8.15.5). `BLINK_TRACE` and `--trace=` have the same rule. `blink run` finds the error before it builds the program.

**The source of the value.** The text of the error names where the bad value came from: `--trace` when `blink run` got it as a flag, `BLINK_TRACE` when a traced binary read it from its environment. The spec requires the source in the text and requires no other words. `blink run` passes the value of `--trace` to the child in `BLINK_TRACE` (§8.15.13), but the text does not relabel it: a value that came from `--trace` is named `--trace` in every message of `blink run`.

Example output. The words are an example; the spec does not require them:

```
error: bad --trace value "event:stat": unknown event type `stat`; did you mean `state`?
error: bad BLINK_TRACE value "event:stat": unknown event type `stat`; did you mean `state`?
```

The first line is the output of `blink run p.bl --trace=event:stat`. The second line is the output of `BLINK_TRACE=event:stat ./p`, where `./p` is a traced binary that a person starts by hand.

**Names that no code declares.** Under `blink run`, the check goes one step further. After the typecheck and before the program starts, `blink run` checks each `fn:`, `module:`, `effect:` and `state:` value. A value that matches no declaration is the same usage error, with exit code `2`:

```
error: bad --trace value "fn:skip_newlinez": no function named `skip_newlinez`; did you mean `skip_newlines`?
```

- The check matches with the rule of §8.15.5, over every name in the program: frames (with the names of §8.15.8), modules, effects and the names of `let mut` bindings.
- A name that the build drops is still a declaration. A name of code that never runs is not an error.
- Std fns are not frames, so `fn:` with the name of a std fn is an error.
- A binary that a person starts by hand does not run this check. A name that matches nothing there gives an empty trace. An empty trace means that the filter matched nothing.

#### 8.15.13 The Traced Binary

A traced binary reads `BLINK_TRACE` and nothing else. Its argv and `env.args()` are never changed by tracing. `blink run --trace[=filter]` sets `BLINK_TRACE` for the child process. A bare `--trace` sets `all`. The flag replaces a value that the shell had set. A binary with `BLINK_TRACE` unset traces everything. A binary with `BLINK_TRACE` set to the empty text or to a list with no items (§8.15.5) also traces everything: `BLINK_TRACE=` is not "no trace". No value of `BLINK_TRACE` turns tracing off; to run with no trace, run an untraced build. `BLINK_TRACE=1` is not a value: the word `all` is.

**Only `--trace` builds traced.** `blink run` builds the program traced only when its command has `--trace` or `--trace=filter`. It does not read `BLINK_TRACE` to decide. `BLINK_TRACE=fn:add blink run p.bl` builds an untraced program: it prints `3` and writes no trace event. An untraced program does not read `BLINK_TRACE`. The text of `blink run --help` states that only `--trace` builds the program traced.

**The note.** `blink run` prints one note line when both of these hold: the command has no `--trace`, and `BLINK_TRACE` is not empty after the item rule (§8.15.5). `blink run` prints the line itself, on stderr, before it builds; the program does not print it. The note changes no exit code. If `BLINK_TRACE` is unset, is empty text, or is a list with no items (`BLINK_TRACE=" , "`), `blink run` prints no note. If the command has `--trace`, `blink run` prints no note. Example output; the words are an example, and the spec does not require them:

```
$ BLINK_TRACE=fn:add blink run p.bl
note: BLINK_TRACE is set, but `blink run` builds traced only with --trace; use --trace=fn:add
3
```

There is no limit on the number of events. The flag `--trace-limit` and the variable `BLINK_TRACE_LIMIT` do not exist.

If the stream of the trace closes (for example, a reader of the pipe exits), the program stops writing trace events and runs to its end with its own exit code. Only the trace writes stop. A write by the program to its own stdout or stderr keeps the behavior of that stream, also when `2>&1` puts both in one pipe.

**Panel vote (filter edge cases):** **6-0** that `all` beside an item that is not `all` is a bad filter, and a lone `all`, `all,` and `all,all` trace everything (**4-2** in the first vote). **6-0** that `depth:` takes ASCII digits that fit in `Int`. **6-0** that a list with no items selects every event. **6-0** that only `--trace` makes `blink run` build traced. **4-2** for the note of `blink run` (Systems and Minimalism dissented: no note). **5-1** that the error names the source of the value (Minimalism dissented: not a rule). See [decisions/trace-filter-edge-cases.md](../decisions/trace-filter-edge-cases.md).

**Panel vote:** **5-1** that a `test` block is a frame (Minimalism dissented: no rule until `blink test --trace` is in the spec). **5-1** that the `op` of an `effect` event is the call (Programming Language Theory dissented: the handler operation). **5-1** that a user effect has its module in `effect` (Minimalism dissented: no module). **5-1** for the check of filter names under `blink run` (Minimalism dissented: no check). **6-0** for the names of closures, handler bodies, default bodies and tests, for one event for each dispatch, for `assign` or the method name in `op`, for no `path` field, for the value chain, for the stream rules and for the removal of `--trace-limit`. See [decisions/runtime-trace-open-points.md](../decisions/runtime-trace-open-points.md) and [decisions/trace-ndjson-format.md](../decisions/trace-ndjson-format.md).

---

### 8.16 Language Evolution

Blink evolves without breaking existing programs. The mechanism is **editions** — a per-package declaration that opts into a set of stdlib changes, keyword reservations, and lint severity upgrades. Combined with a rich `@deprecated` annotation and automated migration tooling, editions let the language improve continuously while maintaining infinite backward compatibility.

#### 8.16.1 Editions

An edition is a named yearly snapshot of language-surface defaults. Each package declares its edition in `blink.toml`:

```toml
[package]
name = "acme/myapp"
version = "1.0.0"
edition = "2026"
```

**Semantics:**

- **Per-package.** Each package in a dependency graph can use a different edition. A 2026-edition library compiles alongside a 2028-edition application with no friction.
- **Scope.** Editions gate three things:
  1. **Stdlib API** — deprecated functions become errors, new defaults take effect
  2. **Keywords** — a new edition can reserve identifiers (e.g., promoting a soft keyword to a keyword; §2.23 *Soft Keywords*)
  3. **Lint severity** — warnings in edition N can become errors in edition N+1

  The manifest schema does not depend on the edition: the toolchain alone decides which sections and keys it knows. This rule is for spec authors. A section or key that changes what a package builds to — which code it compiles, which code it resolves, or which rules check it — enters the schema only together with a new edition. The change that adds the first such section also adds the error for a package whose edition is too old to use it. A section or key that does not change what the program does when it runs (metadata, tool hints, a setting that changes only speed or size) can enter in any `blink` release. This is why it is safe for an older toolchain to skip an unknown section with W1001 (§8.9.8).
- **NOT core syntax.** Editions never change the grammar of `fn`, `match`, `let`, `if`, braces, or any core construct. An edition cannot make previously-valid syntax invalid (except for newly reserved keywords). The AST structure is eternal.
- **Infinite compatibility.** Every edition is supported forever. The compiler never drops support for an older edition. A `edition = "2026"` package compiles with the 2035 compiler. There is no "upgrade or die" — upgrading editions is always voluntary.
- **Default.** When `edition` is omitted from `blink.toml`, the compiler uses the latest stable edition at the time the compiler was built. For new projects, `blink init` writes the current edition explicitly. An `edition` that the toolchain does not know is an error (§8.9.8).

**Rollout of a new error.** A new error carries a machine-applicable fix where one exists that keeps the program's meaning, so `blink fix` can migrate the code. Where no such fix exists, it carries help only. A section that adds an error points to this rule and keeps no copy of it.

*Before 1.0.* A new error that rejects a program that an earlier release built and ran is an error in the first release that has it. There is no warning release. The *Breaking Changes* section of that release's CHANGELOG lists each such error, with its fix. The error keeps its name and its code from the first release on.

*From 1.0 on.* A new error that rejects a program that compiled and ran as written ships first as a warning with the fix, and becomes an error in the next release. The diagnostic keeps its name and code when it becomes an error. A new error for a program that had no meaning is an error from the first release that has it. A program has no meaning if it ICEs or miscompiles, or if the spec never allowed it.

The warning and the error have one code when only the severity changes. They have two codes when the warning and the error name different properties: `W0731` and `E0731` (§3.6 *Migration: `@deprecate_override` warning hop*) are two codes because an override of a deprecated default and an override of a sealed method are two different faults. This paragraph governs the rule for 1.0 and later.

Before 1.0, `Ok()` at the success type `()` is an error at once, with the fix `Ok(())`:

```blink
fn ok_now() -> Result[(), Str] { Ok(()) }     // ok
fn breaks() -> Result[(), Str] { Ok() }       // error[VariantArgumentCount] at once; blink fix writes Ok(())
fn never() -> Result[Int, Str] { Ok() }       // error[VariantArgumentCount] at once, no fix: it has no meaning
```

From 1.0 on, the middle line is the one that changes:

```blink
fn warns() -> Result[(), Str] { Ok() }        // warning[VariantArgumentCount], error in the next release: Ok() compiled and ran
```

**How editions interact with dependencies:** The compiler resolves each package's edition independently. If package A (edition 2028) depends on package B (edition 2026), the compiler checks A against 2028 rules and B against 2026 rules. No edition leaks across package boundaries. This is why editions can only gate per-package concerns (stdlib, keywords, lint) — they cannot change type system semantics or effect resolution, which are cross-package.

**Editions vs. the language version.** The cross-package type-system constants that editions cannot reach are fixed by the **language version** — the compiler/spec revision reported by `blink --version` (§9.1.3, line `blink 0.3.0 (stdlib 0.3.0)`), not the per-package `edition` and not package semver. The bridge alphabet (§9.1.3.2) is the first such constant: the set of element types `T` that flow through the byte-bridge primitives is identical for every package in a build regardless of any package's edition. Your edition does not and cannot change it — there is no per-package opt-in. The language version is not a third versioning *knob*: it is simply which `blink` binary you are running, the way `node`/`python` version is fixed by the interpreter you invoke, never declared in a manifest.

#### 8.16.2 `@deprecated` Semantics

The `@deprecated` annotation marks functions, types, and methods for eventual removal. It carries structured metadata enabling automated migration:

```blink
@deprecated(
    since: "2026",
    removal: "2028",
    replacement: "login_v2",
    fix: "replace"
)
pub fn login(email: Str, pwd: Str) -> Result[Session, AuthError] ! DB, Crypto {
    login_v2(email, pwd)
}
```

**Fields:**

| Field | Type | Required | Meaning |
|-------|------|----------|---------|
| `since` | `Str` (edition) | Yes | Edition in which the deprecation was introduced |
| `removal` | `Str` (edition) | No | Edition in which usage becomes a compile error |
| `replacement` | `Str` | No | Qualified name of the replacement API |
| `fix` | `Str` | No | Machine-applicable fix strategy: `"replace"`, `"inline"`, or `"manual"` |

**Warning/error behavior:**

- **Current edition < `removal`:** Usage emits warning W2000 (DeprecatedUsage). The program compiles successfully.
- **Current edition >= `removal`:** Usage emits error E2001 (RemovedAPI). The program does not compile.
- **No `removal` field:** The item is deprecated indefinitely — always W2000, never E2001.

```json
{
  "severity": "warning",
  "name": "DeprecatedUsage",
  "code": "W2000",
  "message": "use of deprecated function `login`",
  "span": {"file": "src/auth.bl", "line": 42, "col": 5},
  "labels": [
    {"span": {"line": 42, "col": 5}, "message": "deprecated since edition 2026, removal in edition 2028"}
  ],
  "help": "use `login_v2` instead",
  "fixes": [
    {
      "description": "Replace `login` with `login_v2`",
      "applicability": "machine-applicable",
      "edits": [
        {
          "span": {"file": "src/auth.bl", "line": 42, "col": 5, "end_col": 10},
          "replace": "login_v2"
        }
      ]
    }
  ]
}
```

When `fix` is `"replace"` and `replacement` is provided, the compiler emits a machine-applicable fix in structured diagnostics (§8.6). When `fix` is `"manual"`, the diagnostic includes `help` text but no automatic edit. When `fix` is `"inline"`, the compiler suggests inlining the replacement expression.

The `@deprecated` annotation is the canonical mechanism for all API lifecycle communication — stdlib changes, user library evolution, and cross-package migration all use the same annotation with the same structured diagnostic output. See §11.1 for annotation catalog placement.

#### 8.16.3 `blink migrate`

The `blink migrate` command applies all machine-applicable deprecation fixes and advances the package's edition:

```sh
blink migrate
```

**What it does:**

1. Compiles the package at the current edition, collecting all W2000 warnings with `fix` fields
2. Applies all machine-applicable fixes (those with `fix: "replace"` or `fix: "inline"`)
3. Updates `edition` in `blink.toml` to the next edition
4. Re-compiles to verify the migration succeeded
5. Reports any remaining manual migrations

**Structured output:**

```json
{
  "command": "migrate",
  "from_edition": "2026",
  "to_edition": "2027",
  "fixes_applied": 12,
  "fixes_manual": 2,
  "files_modified": ["src/auth.bl", "src/users.bl"],
  "manual_actions": [
    {
      "code": "W2000",
      "function": "db.raw_query",
      "message": "Replace with db.query() using Template[C] parameterization",
      "span": {"file": "src/db.bl", "line": 18, "col": 5}
    }
  ],
  "success": true
}
```

**Flags:**

- `--dry-run` — show what would change without modifying files
- `--edition <year>` — migrate to a specific edition (skipping intermediate editions is allowed; all fixes from intermediate editions are applied cumulatively). A year that names no known edition is `UnsupportedEdition` or `InvalidEdition` (§8.9.8), with the span on the argument
- `--json` — structured JSON output (default when piped)

The `blink migrate` command is idempotent. Running it on a package that is already at the target edition produces no changes.

#### 8.16.4 `blink editions`

The `blink editions` command displays a changelog of all editions. No network access required — the changelog is always available offline.

```sh
blink editions
```

```
Edition 2027 (released 2027-01-15)
  Deprecated:
    - List.get() now returns Option[T] (was raw T) [since 2026, removal 2028]
    - Str.find() renamed to Str.index_of() [since 2027, removal 2029]
  New:
    - std.bytes module (Tier 1)
    - Pattern matching: nested OR-patterns

Edition 2026 (released 2026-06-01)
  Initial edition. No deprecations.
```

**Flags:**

- `--breaking` — show only items with a `removal` edition (items that will become compile errors)
- `--json` — structured JSON output for tooling and AI consumption
- `--edition <year>` — show changes for a specific edition only. A year that names no known edition is `UnsupportedEdition` or `InvalidEdition` (§8.9.8), with the span on the argument

The changelog is also exposed in the `llms.txt` header (§8.3) as an edition-specific API change summary, giving AI agents immediate awareness of what has changed between the edition a project uses and the current edition.

#### 8.16.5 Edition Cadence

- **At most one edition per year.** Editions are not releases — they are compatibility snapshots. Most years will have zero or one edition.
- **Names increase.** Each new edition is named for a year after the newest existing edition.
- **2+ year deprecation window.** Any item deprecated in edition N cannot have `removal` earlier than edition N+2. This gives downstream consumers at minimum two years to migrate.
- **Infinite backward compatibility.** The compiler never drops edition support. Edition 2026 code compiles with the 2040 compiler.
- **Enforced semver (v2).** In v2, the package manager enforces that `removal` editions align with major version bumps of the package. A library cannot remove a deprecated API within the same major version. This is not enforced in v1 (path + git deps only, no registry infrastructure).
- **No flag days.** Because editions are per-package and compatibility is infinite, there is never a moment where the ecosystem must upgrade in lockstep. Each package migrates on its own schedule.

---

### 8.17 In-Context Language Reference

An agent writes correct Blink only when the rules it must obey are in its context. The full specification is about 245k tokens, and no agent can hold that. So Blink defines a **core**: a subset of this specification that fits one context budget and is enough to write correct programs. `blink llms --full` prints it.

**Panel vote: 6-0** on every point in this section except the topic cap (5-1, §8.17.2). See [decisions/reference-context-budget.md](../decisions/reference-context-budget.md).

#### 8.17.1 The Core

**One source.** The core is made of marked blocks inside this specification. It is not a second text. This specification is the only normative source. The generator builds the core text and the `blink llms` output from it, and nobody edits that output by hand. If the committed core text is not equal to what the generator prints for the current specification, the build fails.

**Reference files in the repository.** `llms.md` and `llms-full.md` are reference files. They state no more and no less than this specification. The `Option` and `Result` method names in their tables, and in the compiler help text, match the tables in §7.6. A `blink` code block in a reference file, and each program in `examples/`, must pass `blink check`. A known failure goes on a list that has an entry for each failure, with the change that clears it. The list can only get shorter.

**Core blocks.** A core block is a marked span of a section:

```
<!-- core:types.match.exhaustive -->
Rule text, with its examples as fenced `blink` code.
<!-- /core -->
```

- Each block has a **semantic ID**: lowercase words joined by dots. The ID stays the same when sections are renumbered. Each ID is unique in the specification.
- A block must be correct when it is the only text the reader has. It names what it uses and does not depend on prose outside the block.
- Examples go inside the block as fenced `blink` code. A block can also hold a derivation line (`e? ≡ match e { ... }`) beside its example.
- A block states rules. Rationale stays outside core blocks.

**Byte cap.** The generated core is at most **46,000 bytes**. At the measured 2.3 bytes per token, that is about 20k tokens. The cap is in bytes so that the check is the same on each machine and needs no tokenizer. A core over the cap fails the build, and there is no allowlist. Only a panel vote can raise the cap. Each release reports the measured bytes per token. That figure is information, not a check.

**What the core holds.**

- The language: the rules a program must obey, in specification order.
- The names of the prelude types and traits, and one line for each prelude trait.
- One pointer line for each topic that holds content outside the core, for example:

  ```
  FFI: `blink llms --topic ffi`
  ```

**What the core does not hold.** Method tables, install steps, CLI and build flags, emit modes, the daemon, FFI detail and arena detail. These are topics (§8.17.2).

**Head and tail lists.** The core starts with a **divergence list**: the facts where Blink differs from what a capable model assumes. The core ends with a **common-errors list**. These lists are core blocks too. Each bullet in them cites the ID of the core block that states the rule.

**API-shape divergences.** Sometimes a model guesses the shape of a standard-library method wrong, for example its return type or how to call it. That fact goes in the divergence list as a core block. lib/std gets no marker for it. The block's examples must pin the shape so that a change in lib/std makes them fail: an annotated binding for the type, and an error example for the form that does not compile.

```blink
fn main() ! IO {
    let mut m = Map.new[Str, Int]()
    m.insert("k", 1)
    let v: Option[Int] = m.remove("k")    // remove returns the old value, not Bool
    io.println("{v ?? 0}")
}
```

```blink
fn main() {
    let mut m = Map.new[Str, Int]()
    m["k"] = 1                            // error[NoIndexOperator] -- intentional-error example
}
```

**Closure.** The core is closed under its own references. Each ID or `§` reference in the generated core names a core block, or is written as an explicit `--topic` pointer. Prelude names and keywords count as defined. Words in the prose are not checked.

#### 8.17.2 Topics

All content outside the core is served as topics. `blink llms --topic <name>` prints one topic.

- Each topic is at most **12 KiB** (12,288 bytes), so one topic is one small fetch. (Panel vote: 5-1. Minimalism dissented: add a topic cap only when a topic grows too large.)
- The index that `blink llms` prints with no flag is at most **6 KiB** (6,144 bytes).
- Standard-library API topics are generated from the lib/std declarations, the same data that `blink doc` reads. Nobody writes a method table by hand.
- CLI and build-flag topics are generated from the CLI's command and flag registrations.

A topic name is what an agent would guess: `ffi`, `build`, `cli`, or a type or module name.

#### 8.17.3 `blink llms`

| Command | Prints | Size limit |
|---------|--------|------------|
| `blink llms` | The index: what Blink is, the commands below, and the topic names | 6 KiB |
| `blink llms --full` | The core | 46,000 bytes |
| `blink llms --topic <name>` | One topic | 12 KiB |
| `blink llms --list` | Each topic name with its size in bytes | — |
| `blink llms --all` | The core and every topic | None |

`--full` is the core with a size limit. `blink init` writes `blink llms --full` into a project's agent instructions, so the meaning of `--full` does not change. `--all` makes no size promise. With the sizes from `--list`, an agent can choose what to fetch.

#### 8.17.4 Checks

The build fails unless each of these is true:

1. The core is at most 46,000 bytes, each topic is at most 12 KiB, and the index is at most 6 KiB.
2. Each `blink` fence in the core and in the topics compiles. An intentional-error example fails with exactly the code that it names.
3. The committed generated reference is equal to the generator output.
4. Each ID is unique, and each ID reference resolves.
5. The core is closed (§8.17.1 *Closure*).
6. Each diagnostic code in the core is in the diagnostic catalog.

Two properties have no check: that a block is correct alone, and that a rule earns its place in the core. Review enforces them.

#### 8.17.5 Authoring Rules

- **What goes in the core.** Put a rule in the core when a capable model with no Blink knowledge would probably get it wrong. Leave out what such a model gets right, and what it can fetch when a compile error tells it to look.
- **A closure failure.** The usual fix is a `--topic` pointer, not a larger core. Move a block into the core only when the rule above puts it there.
- **Rationale labels.** A paragraph either states a rule or explains one. A paragraph that explains a rule has the label `*Rationale.*` and never a label that calls it normative.

---

### 8.18 Summary

The tooling story is not a feature list — it is the thesis of the language:

1. **The compiler is a service,** not a batch job. It runs continuously, maintains a live model, and responds in milliseconds.
2. **Code is queryable,** not just readable. Semantic access to the codebase by effect, type, intent, and contract.
3. **Inspection is layered.** The AI chooses the granularity it needs — from 20-token intent summaries to full implementations.
4. **Diagnostics are structured.** Errors include machine-applicable fixes. The AI's fix loop is mechanical, not inferential.
5. **Alternatives are preserved.** Multiple valid implementations coexist, type-checked, selectable by configuration.
6. **There is one tool for each job.** One formatter, one package manager, one test runner, one way to do everything.

The result: an AI agent working with Blink has roughly 8x the effective context capacity, sub-second feedback loops, and structured machine-readable access to every aspect of the codebase. This is the difference between AI as a code completion engine and AI as a software engineering partner.
