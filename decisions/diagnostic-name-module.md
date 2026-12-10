[< All Decisions](../DECISIONS.md)

# Module Shown in Diagnostic Names — Design Rationale

The question: when does a name in a diagnostic show its module? Rule 3 of §10.6 *Diagnostics that involve a shadowing name* covered only a pair: two different types with one name in one diagnostic print as `Name (module)`. Nothing covered a type that appears alone. The compiler printed three forms for one idea: bare `Box`, the dotted path `a.deep.Box`, and `Box (b)`. §3.5 had a fourth: "The diagnostic names the type as `geo.Shape`".

The panel used one program. `src/a/deep.bl` and `src/b.bl` each declare `pub type Box` and `pub fn mk() -> Box`:

```blink
import a.deep
import b

type Box {
    z: Int
}

fn main() ! IO {
    let x = deep.mk()
    io.println("{x.zzz}")
    let q: Box = b.mk()
    let r = Box { z: 1 }
    io.println("{r.nope}")
}
```

In the "no namesake" form of the program, `b.bl` declares `Crate` in place of `Box`, and `main.bl` declares no `Box`.

Panelist text below is verbatim. Local tracker IDs are replaced by bracketed descriptions.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds. Four questions reached the ballot:

- **Q1**, when a type shows its module. **T-site**: bare when the bare name resolves to that type at the diagnostic's site, else `Name (module)`. **T-visible**: `Name (module)` when the diagnostic names another item of that name, or the site's file can see another item of that name, else bare.
- **Q2**, how a diagnostic names a function. **Fn-call**: as the call site spelled it; the type rule applies only to a function named away from any call. **Fn-same**: by the same rule as types.
- **Q3**, hover. **H-site**: the Q1 rule with the cursor as the site, header included. **H-header**: the same, but the hover header of a declaration always shows its module.
- **Q4**, the §3 sentence "The diagnostic names the type as `geo.Shape`". **S-change**: the message uses the Q1 rule, `Shape (geo)`. **S-keep**: a diagnostic quotes the user's own spelling at the site.

All six agreed on these points before the vote, so they were not on the ballot:

- The dotted full path `a.deep.Box` never prints as a name.
- The entry module has no special case.
- A name with its module prints as `Name (module)`, with the full module path, at every depth, also inside type arguments (`List[Box (a.deep)]`). Rule 3 stays.
- Traits, effects and type aliases follow the type rule.

#### Phase A — Independent proposals

All six said that no rule decided the lone case. Four triggers came in: T-site (DevOps, AI/ML, PLT), T-module (Systems), T-visible (Minimalism) and T-build (Web/Scripting). PLT proposed a path form (`deep.Box`) in place of `Name (module)`.

- **Systems (T-module):** "Whether another module declares the same name has NO effect. The rule depends on two facts only: the diagnostic's file and the item's home module."
- **Web/Scripting (T-build):** "A type, trait or effect name in a diagnostic prints bare (`Box`) when no other module in the program declares a type, trait or effect with that name." On functions: "Most function names (`new`, `mk`, `parse`) have namesakes, so the type rule would put a module on nearly every function name. That is noise, not help."
- **PLT (T-site, path form):** "**Denotation at the site.** Each printed name, read at the diagnostic's primary site, means exactly the entity the compiler means. Two different entities in one diagnostic never print the same text." "A good printer is a function of the site scope and the entity, nothing else."
- **DevOps (T-site):** "A type in a diagnostic prints bare `Name` when the bare name `Name`, at the diagnostic's primary span, resolves to that type. Otherwise it prints `Name (module)`, with the full module path (§10.1)." "A diagnostic with no primary span (link step, whole-build summary): every user type prints `Name (module)`."
- **AI/ML (T-site):** "`a.deep.Box` is not legal Blink spelling. Qualified access uses the leaf: `deep.Box` (§10.1). A model that sees `got a.deep.Box` and writes `let w: a.deep.Box = z` gets an unknown-qualifier error."
- **Minimalism (T-visible):** "I also reject today's dotted form `a.deep.Box` for lone sites. It is a second form for the same job as `Name (module)`. Two forms for one job is surface we must spec, test and teach. One form only."

Three seats also found that rule 3 does not reach inside type arguments today. AI/ML: "The `o` line is a pair (two different `Box`), but it prints the dotted form, not rule 3."

#### Phase B — Debate highlights

One round. Locality decided the main question: a far module must not change the text of an error. Systems moved from T-module to T-site. Web/Scripting moved from T-build to T-visible. Minimalism moved from T-visible to T-site. PLT moved from the path form to `Name (module)`, and to the call-site spelling for functions. DevOps moved to the call-site spelling. AI/ML and Minimalism moved to S-change.

- **Systems (to T-site):** "T-site gives a stronger guarantee than mine: \"a bare name in a diagnostic is a name you can write at that line.\" I take that." On functions: "I argued in V4 against echoing source spelling for types, so keeping it for functions is two rules for one question."
- **Web/Scripting (to T-visible):** "I concede the locality argument." "What I keep from W1 is the goal: the 90% case stays bare. A program with one `Box` in sight prints `Box`."
- **Minimalism (to T-site):** "T-site is one test: does the bare name resolve to this item here? T-visible needs that scope plus a namesake search over the file's module, its imports and the prelude, and then rule 3 on top. That is two predicates where one does the job. As the minimalism seat, I cannot defend the larger rule."
- **PLT (to `Name (module)` and the call-site spelling):** "My P1 step 3 printed `a.deep.Box`, and Sys and AI/ML are correct that it is a copy trap". "the spelling the user wrote at the site (`deep.mk`) resolves at the site to that function by construction, so it already meets the property." PLT also asked the writer: "the spec should show one nested example so nobody invents a third form inside brackets."
- **DevOps (to the call-site spelling):** "Under T-site the printer would put `mk (a.deep)` next to the source text `deep.mk`. That is two spellings for one thing on one line. A diagnostic that names a function away from a call (duplicate declaration, unused function) is in the function's own module, where both rules print it bare anyway."
- **AI/ML (against T-visible):** "A model that reads `Box` and writes `let x: Box = deep.mk()` or `Box { v: 1 }` gets an unknown-type error and spends a turn on it. T-site prints `Box (a.deep)`, and the import fix is in the text." On hover: "I keep DevOps's addition: the declaration header in hover always shows the module (`type Box (a.deep)`), because that line states identity, not a reference at the site."
- **AI/ML (to S-change):** "I proposed keeping the echo. Systems, DevOps and Minimalism want one form, and I concede."

All six ended Phase B with "stable, ready to vote". No Phase D ran: no question was closer than 5-1.

#### Phase C — Final vote

- **Q1: when a type shows its module** — T-site (5-1)
  - **Systems:** T-site — "the printed text depends only on the scope of the site's file, which the checker already holds: one lookup per name, no build-wide index, the same output in the LSP on one buffer as in `blink check`."
  - **Web/Scripting:** T-visible — "The common case is a program with one `Box` in sight. There the developer should see `Box`, as in TS, Python and Kotlin. T-site adds `(a.deep)` to most cross-module type errors in a program with no namesake, and a newcomer asks what the parens mean."
  - **PLT:** T-site — "The printed name must mean, at the site, the item the compiler means; T-site is exactly that test, computed from the site's scope alone."
  - **DevOps:** T-site — "The text of a diagnostic depends only on the site file's scope and the type, so a far module or a new dependency never changes it."
  - **AI/ML:** T-site — "A bare name under T-site is always legal to write at the site and means that type."
  - **Minimalism:** T-site — "One test, with no exceptions: does the bare name resolve to this type at the site?"
- **Q2: how a diagnostic names a function** — Fn-call (5-1)
  - **Systems:** Fn-same — "one rule for every named item is less to learn and less to implement."
  - **Web/Scripting:** Fn-call — "The developer edits the call, and `deep.mk` is the text they wrote and can search for."
  - **PLT:** Fn-call — "Forcing the type form would replace a legal, resolving spelling with `mk (a.deep)`, a second form for no gain."
  - **DevOps:** Fn-call — "Printing `mk (a.deep)` next to the source `deep.mk` puts two spellings of one thing on one line."
  - **AI/ML:** Fn-call — "The call-site spelling `deep.mk` is legal code at the site already, so it passes the copy test with no extra rule."
  - **Minimalism:** Fn-call — "YAGNI. No seat showed a function name that misleads."
- **Q3: hover** — H-header (5-1)
  - **Systems:** H-header — "a hover on a declaration answers \"where does this live?\", so the module there costs nothing and saves a jump."
  - **Web/Scripting:** H-header — "Hover is something the developer asks for, and \"where does this come from?\" is the first thing they want from it."
  - **PLT:** H-header — "The declaration header names where an item is declared, not a reference read at a site, so showing its module there is information, not a second rule for references."
  - **DevOps:** H-header — "Hover is a lookup of identity that the user asks for, so the module in the declaration header costs nothing and answers the first question."
  - **AI/ML:** H-header — "The declaration header states identity, not a reference at the cursor, so it should always say where the item lives."
  - **Minimalism:** H-site — "Rule 3 already ties hover to diagnostics, and one rule is less spec."
- **Q4: the §3 `geo.Shape` sentence** — S-change (5-1)
  - **Systems:** S-change — "one form for \"a type from another module\" keeps logs greppable; echoing source spelling adds a third form (`geo.Shape`) beside bare and `Shape (geo)`."
  - **Web/Scripting:** S-change — "One form for a printed type name is easier to learn than \"sometimes echo, sometimes rule\"."
  - **PLT:** S-keep — "`geo.Shape` is the user's own spelling at the site and resolves there, so quoting it satisfies the Q1 property." "I accept S-change as sound; it is a uniformity choice, not a soundness one."
  - **DevOps:** S-change — "The caret snippet already echoes the user's spelling `geo.Shape`, so the message loses nothing by printing `Shape (geo)`."
  - **AI/ML:** S-change — "One rule with no echo exception is one less decision point for a model that learns from the spec."
  - **Minimalism:** S-change — "\"Quote what the user wrote\" is a second form, and it is a choice a test cannot pin."

Concerns recorded with the votes:

- **Systems:** "the scope at the site must be the real scope at print time, also for errors raised late (mono, lowering), or a generic instantiation error could print a bare name that resolves only in the generic's home file."
- **Web/Scripting:** "a newcomer's first errors on a type from `deep.mk()` show `Box (a.deep)` with no second `Box` anywhere, and the reason (bare `Box` does not resolve here) is not in the message."
- **PLT:** "If S-change wins, the spec must state why a call-site function spelling is quoted while a call-site type spelling is rewritten, or the two answers will read as an accident."
- **DevOps:** "One type prints two ways across a build (`Box` in files that import it by name, `Box (a.deep)` elsewhere), so a text grep over a log misses some mentions. The impl should add structured name/module fields to `--json`."
- **AI/ML:** "\"Away from any call\" needs a precise boundary (a fn value, a fn reference in a pipe, a duplicate declaration), or implementers will make inconsistent choices."
- **Minimalism:** "The writer must remove the old sentence in §3 and not leave it beside the new rule, or the spec will hold two rules that conflict."

### Final Spec

`src/a/deep.bl` declares `pub type Box { v: Int }`, `pub fn mk() -> Box` and `pub fn grow(b: Box, n: Int) -> Box`. `src/b.bl` declares `pub type Box { w: Int }` and `pub fn mk() -> Box`.

```blink
import a.deep
import b

type Box {
    z: Int
}

fn swap(x: deep.Box) -> b.Box {
    b.mk()
}

fn main() ! IO {
    let x = deep.mk()
    io.println("{x.zzz}")
    let q: Box = b.mk()
    let r = Box { z: 1 }
    io.println("{r.nope}")
    let l: List[Int] = [deep.mk()]
    let o: Option[b.Box] = Some(deep.mk())
    let g: Int = swap
    let y = deep.grow(x, "two")
}
```

```
error[NoSuchField]: `Box (a.deep)` has no field `zzz`
error[TypeError]: variable `q`: declared type Box (main) but got Box (b)
error[NoSuchField]: `Box` has no field `nope`
error[TypeError]: variable `l`: declared type List[Int] but got List[Box (a.deep)]
error[TypeError]: variable `o`: declared type Option[Box (b)] but got Option[Box (a.deep)]
error[TypeError]: variable `g`: declared type Int but got fn(Box (a.deep)) -> Box (b)
error[TypeError]: argument 2 of `deep.grow` expects Int, got Str
```

Locked points:

- A type, trait, effect or type alias prints bare when its bare name, in the scope at the site of the diagnostic, resolves to that same item. Otherwise it prints `Name (module)`, with the full module path. Namesakes in other modules do not matter.
- Rule 3 stays on top: two different items with one name in one diagnostic each print as `Name (module)`, at every depth.
- The suffix means "this name is not in scope here as written; it lives in module `a.deep`". With no namesake anywhere, `x.zzz` still prints `Box (a.deep)`. After `import a.deep.{Box}` it prints `Box`.
- Compiler-known and prelude types print bare, because their bare names resolve. A user type that shadows one follows the same test.
- The dotted path `a.deep.Box` never prints as a name. The main file has no special case.
- At a call, a diagnostic names a function as the call spells it (`deep.grow`, or `frob` for `x.frob()`). Away from any call (a function value such as `apply(deep.mk)`, a duplicate declaration, a note that names a function the site does not write), a function follows the type rule.
- A diagnostic with no source site prints every user type with its module.
- A diagnostic about a generic function at one type argument uses the scope of the site that it points at, never the scope of the generic's home file.
- Hover follows the rule with the cursor as the site. The one exception: the header of a hover on a declaration always shows its module (`type Box (a.deep)`). Types in the hover body follow the rule.
- §3.5: `geo.Shape { .. }` under the caret, `Shape (geo)` in the message. The old "names the type as `geo.Shape`" sentence is gone.
- A `help:` or `fix:` line that gives code to write keeps source spelling (`import geo.{Shape}`).

### Concerns

- A newcomer sees `Box (a.deep)` with no second `Box` in the program. The spec says what the suffix means. A `help:` line or a docs entry that says it once would close most of the gap (Web/Scripting).
- One type prints two ways across a build: `Box` in files that import it by name, `Box (a.deep)` in other files. A text search over a log misses some mentions. Structured name and module fields in `--json` go to the implementation ticket (DevOps).
- Message goldens change once, for every type that a site reaches only through a qualifier (Minimalism, PLT).
- A test must pin `Shape (geo)`, so the old echo of `geo.Shape` does not come back by accident (Systems). This goes to the implementation ticket.
- The message and the caret show one type in two forms side by side. A reader or a weak model may take them for two types, or "fix" the source to match the message (AI/ML, DevOps, Web/Scripting).
