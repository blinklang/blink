[< All Decisions](../DECISIONS.md)

# Uses of `TlsVerify.Insecure` in `blink audit` — Design Rationale

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds. §4.4.6 said that `blink audit` lists each use of
`TlsVerify.Insecure`, and no text said what a use is or what the audit prints.

#### Phase A — Independent proposals

- **Systems:** "*an expression that names the variant `Insecure` of `std.net.TlsVerify`, after typecheck, in code that a normal build includes.*" ... "A function that nothing calls is still listed. A reachability claim must follow function values and trait dispatch, and it would be approximate. A row means "this source can make the value", not "a connection uses it"." ... "The audit-gated list is closed, its members must be warnings, and `Insecure` has no warning." ... "No edit could clear the failure except deleting the use, so each user of a PostgreSQL driver would have a red CI for a line in the driver."
- **Web/Scripting:** "each expression that names `TlsVerify.Insecure` is one row. A pattern is not a row. There are no other exceptions." ... "An audit record states a claim about code that the compiler cannot check. `Insecure` is a setting, and its meaning is already known. A reviewer needs to know where it is." ... "I would not list it, because nobody does this by accident. §9.1 should say that the list covers named uses only."
- **PLT:** "every `Insecure` value that Blink code introduces comes from a listed site. The converse is not claimed: a row does not prove that a connection uses the value." ... "A pattern takes a value apart and cannot make one." ... "`==` counts on purpose. If it were exempt, moving the operand into a `let` would change the inventory." ... "A flow analysis that lists only values that reach `tls_connect` would need approximation, and could not be exact."
- **DevOps:** "a plain inventory with no coverage and no gate." ... "Someone with a red build must have a repair. Here there is no record to write, and if the row is in a driver, no line of their own to change. They would drop `--require-all` and lose the FFI gate too." ... "Hiding it would let the application owner read "none", which is worse."
- **AI/ML:** "an exact list, not a gate" ... ""UNAUDITED" tells an agent to add a record. That is the wrong repair; the right one is `roots`, so the help line says so." ... "It is rare, and a silent gap in a security list is worse than an extra row."
- **Minimalism:** "one plain list of `file:line` rows, one JSON key, no gate and no audit link. Proposal B (strike the promise) is my fallback." ... "An `Insecure` site has no record, so a failure could never be cleared except by deleting the code." ... "The `==` operand chooses nothing either. I list it because an exception costs a rule, and the extra row does little harm."

#### Phase B — Debate highlights

One round. In the quotes, V1 is the point about `from_int`.

- **`TlsVerify.from_int`**
  - **Web/Scripting:** "PLT's contract is better than my stated limit: every `Insecure` value that Blink code introduces comes from a listed site." ... "The row must say `TlsVerify.from_int`, or a reader opens the line and finds no `Insecure`."
  - **Minimalism:** "My "not listed" needed a sentence in the spec to state the limit. The rule that lists the call costs the same one sentence and leaves no known gap."
  - **PLT:** "Without this row, the count `0` does not mean "no source here can make the value". With it, it does."
- **The body of a `test` block**
  - **DevOps:** "A stub-server test beside the code would otherwise fail a team's own `jq` ban, though no shipped binary holds it." ... "A helper fn that only tests call is still listed."
  - **AI/ML:** "This changes my "every expression" rule. §2.20 omits these bodies from every non-test build, so a row would report code that the program does not contain."
- **The row fields**
  - **Web/Scripting:** "my Phase A check, `.summary.tls_insecure == 0`, goes red on a pg driver's row. That is the same fault I raised against `--require-all`."
  - **AI/ML:** "The filter `.dependency == null` works in every repo, while my `package` filter needed the project's name."
  - **Minimalism:** "`form`: no, also with V1 as listed. The source at the location shows which form it is, and no one has shown a consumer that branches on it."
- **The help line about `roots`**
  - **Systems:** "For a driver's `sslmode` mapping, the advice to set `roots` is wrong. That help belongs in the `Untrusted` and `NoTrustRoots` messages."
  - **AI/ML:** "I withdraw it. It is wrong advice for a driver row, where the mapping is correct, and an agent could "fix" the driver because of it."
- **The row order**
  - **DevOps:** "The rows that the reader can edit come first. The order also does not depend on where a machine stores its dependencies, so output from two CI runners has the same row order."
  - **Minimalism:** "The `dependency` field already lets a reader group rows, so a package order is an extra rule with no gain."

No panelist asked for a ballot line for the other proposals: to list patterns too, to list the root package only, an audit id with a gate, a flag `--deny-insecure-tls`, and to delete the sentence from §4.4.6.

#### Phase C — Final vote

Silent vote. Each entry is the full ballot text. A is the text of the question. In Q6, Q8 and Q9, B is "no".

- **Q1: §9.1 shows the section; no audit id, ratio, status word or help line; exit code 0, also with `--require-all`** (6-0)
  - **Systems:** **A.** Reasoning: The audit can compute where the source makes the value, and it can state that exactly. A status word or a non-zero exit would claim a judgement that it has no data for. Concern: A team may read exit 0 under `--require-all` as "no insecure TLS here".
  - **Web/Scripting:** **A.** Reasoning: A list gives the reviewer the location with nothing to configure or paste to get a green build. If `--require-all` failed, pg users would be blocked by a line in a package they do not own. Concern: Some teams will assume that `--require-all` covers `Insecure` and never add the `jq` check.
  - **PLT:** **A.** Reasoning: `@trusted(audit: K)` acts on a closed list that only a warning can join, and `Insecure` has no warning. A status word or a failing gate would name a state that no program can change. Concern: A team may read exit 0 from `--require-all` as "no `Insecure` in this program".
  - **DevOps:** **A.** Reasoning: Someone with a red build needs a repair, and no record or annotation could clear one of these rows. `--require-all` therefore keeps one meaning: every foreign claim has a record. Concern: A new `Insecure` in the user's own code passes CI unless the team adds a `jq` check.
  - **AI/ML:** **A.** Reasoning: An agent cannot derive the section or its JSON key from the §4.4.6 sentence. A status word such as `UNAUDITED` would lead it to add a record instead of fixing the TLS setup. Concern: An agent may read exit 0 from `--require-all` as "no insecure TLS".
  - **Minimalism:** **A.** Reasoning: The section reports locations and claims no approval state, so it adds no id, flag or gate. An exit code that no edit can clear would block each user of a pg driver. Concern: A new `Insecure` site passes CI unless the team writes its own `jq` check.
- **Q2: a row is an expression that names the variant, by checked type; one row for each source site; the same rule in dependencies and std** (6-0)
  - **Systems:** **A.** Reasoning: One walk over the checked tree gives an exact answer, with no data flow and no call graph. Std needs no path exemption, so a real site in std would show. Concern: A reader may take a row in a function that nothing calls, or an `==` operand, as proof of an unverified connection.
  - **Web/Scripting:** **A.** Reasoning: "Expressions yes, patterns no" is one sentence, and it holds everywhere, with no exemption for std or dependencies. Concern: Someone will ask why `v == TlsVerify.Insecure` is listed when the same test in a `match` is not.
  - **PLT:** **A.** Reasoning: The rule is a property of the checked program, so aliases, renamed imports and extraction to a `let` do not change what counts. A pattern takes a value apart and cannot make one, so std needs no exemption. Concern: The `==` operand gives a row that turns nothing off, and readers may ask for an exception that breaks the rule.
  - **DevOps:** **A.** Reasoning: Expressions count and patterns do not. That rule is exact, needs no data flow, and gives no std row today without a path exemption. Concern: A harmless `==` operand gives a row, and a reader may take a driver's row to mean that a connection is unverified.
  - **AI/ML:** **A.** Reasoning: "Expressions yes, patterns no" is one rule that can be learned from the spec alone. It needs no exception for std, dependencies or aliases. Concern: A harmless `v == TlsVerify.Insecure` gets a row, and an agent may try to "fix" it.
  - **Minimalism:** **A.** Reasoning: "Expressions yes, patterns no" is one rule with no path exemption. Std needs no special case, because its only mention outside the declaration is a pattern. Concern: Readers can take a `==` row or an unused driver row as proof of an insecure connection.
- **Q3: `TlsVerify.from_int(n)` is listed, with any argument** (6-0)
  - **Systems:** **A.** Reasoning: `from_int` is the one other expression that makes the value, so the list is complete only with it. Concern: `from_int` is not in the compiler yet, so this rule can be forgotten when it ships unless a test is tied to that ticket.
  - **Web/Scripting:** **A.** Reasoning: The call is rare, so the row costs users almost nothing, and the list then has no gap that needs a footnote. Concern: `TlsVerify.from_int(0)` also gives a row, although it can never give `Insecure`.
  - **PLT:** **A.** Reasoning: With `from_int` listed, every `Insecure` value that Blink code introduces comes from a listed site. Without it, that statement is false. Concern: `from_int` is not built yet, so the audit can ship without this case and nobody would notice until `from_int` lands.
  - **DevOps:** **A.** Reasoning: Without this row, an empty list does not mean that no source here can make the value. Concern: `TlsVerify.from_int(0)` gives a row though it never makes `Insecure`, so it can trip a team's own ban.
  - **AI/ML:** **A.** Reasoning: With this row, an empty list means that no listed source site can introduce the value, and no footnote about a gap is needed. Concern: `TlsVerify.from_int(0)` also gives a row, although it makes `Full`.
  - **Minimalism:** **A.** Reasoning: To list the call costs the same one sentence as to state the gap, and the list then has no known hole. Concern: `TlsVerify.from_int(0)` gives a row though it never makes `Insecure`.
- **Q4: an expression in the body of a `test` block is not listed** (6-0)
  - **Systems:** **A.** Reasoning: Every non-test build omits test bodies, so a row there would describe code that is not in the binary. Concern: Today's FFI body walk enters test blocks, so an implementer who reuses it will list these sites by mistake.
  - **Web/Scripting:** **A.** Reasoning: A test against a self-signed local stub is the most ordinary use of `Insecure`, and it does not ship. It must not turn a team's own check red. Concern: A test helper fn outside the block is still a row, so moving test code into a helper changes the count.
  - **PLT:** **A.** Reasoning: §2.20 omits test bodies from every non-test build, and the audit describes that program. Concern: Today's FFI body walk enters test blocks, so an implementation that reuses it would list these sites by mistake.
  - **DevOps:** **A.** Reasoning: A test against a local stub is ordinary code that no normal build contains, and it must not trip a team's CI check. Concern: Someone who audits a test file by name may read the missing section as "no `Insecure` in this file".
  - **AI/ML:** **A.** Reasoning: §2.20 leaves test bodies out of every non-test build, so the list matches the program. A test against a local stub also does not fail a team's own check. Concern: Someone who audits a test file by name may take the empty list to mean that its tests never use `Insecure`.
  - **Minimalism:** **A.** Reasoning: §2.20 already omits test bodies from every non-test build, so this follows an existing rule. Concern: A helper fn that only tests call is still a row, and that can surprise a user whose test body has none.
- **Q5: the JSON row fields `file`, `line`, `col` and `dependency`; no `item`** (6-0)
  - **Systems:** **A.** Reasoning: `file`, `line` and `col` make each row distinct within a package, and `dependency` says whose file it is. `null` for the root package works in every repo and for a file with no package. Concern: Two versions of one dependency in a program, if that is possible, would give rows that `dependency` cannot tell apart.
  - **Web/Scripting:** **A.** Reasoning: `select(.dependency == null)` means "my code" in every project, with no project name to fill in. `col` separates two uses on one line. Concern: `null` for "my own package" is not obvious, so the §9.1 sample should include a dependency row.
  - **PLT:** **A.** Reasoning: A path alone does not identify a site when two packages both have `src/main.bl`. `null` has a meaning also for a file with no package. Concern: A dependency package that is named `std` would be confused with the standard library, unless that name is reserved.
  - **DevOps:** **A.** Reasoning: `select(.dependency == null)` works unchanged in every repo, and `col` keeps two uses on one line distinct. Concern: The FFI rows have no `col` or `dependency`, so one report has two row shapes until they catch up.
  - **AI/ML:** **A.** Reasoning: The filter `.dependency == null` works in every repo without the project's name. `file:line:col` takes an agent straight to the expression. Concern: A script that ignores `dependency` will try to edit a driver's source.
  - **Minimalism:** **A.** Reasoning: `col` keeps two sites on one line distinct. `dependency` with `null` lets one `jq` filter select a team's own rows in every project. Concern: The FFI rows have no `dependency` field, so the categories in one JSON object now differ.
- **Q6: a `form` field, and the same mark in the text row** (5-1, Minimalism dissent)
  - **Systems:** **A.** Reasoning: The two kinds of row make different claims. A `variant` row always makes `Insecure`, but a `from_int` row may make `Full` or nothing. The tool already knows which one it found, so dropping that fact makes the output less exact and saves nothing. Concern: Until `from_int` ships, the field has one value in every row and looks like noise.
  - **Web/Scripting:** **A.** Reasoning: The section is about `TlsVerify.Insecure`, so a row whose line does not contain that word looks like a tool bug. The mark answers the question before anyone asks it. It also lets a script tell a certain `Insecure` from a possible one. Concern: Nearly every row will say `"variant"`, so the field is noise for most readers.
  - **PLT:** **A.** Reasoning: The two kinds of row make different claims. A `variant` row always evaluates to `Insecure`, and a `from_int` row only may. Without the field, the JSON merges them, and a reader of the row cannot tell which claim it makes. Concern: If no program uses `from_int`, the field has one value in practice.
  - **DevOps:** **A.** Reasoning: A `from_int` row may not make `Insecure` at all, so the output must say which kind it is. A CI script that wants to ban only named uses, or to send `from_int` rows to a person, cannot do so from the location without parsing source. In text, a reader who opens the line and finds no `Insecure` will think that the tool is wrong. Concern: The field is `"variant"` on nearly every row, so most consumers will never read it.
  - **AI/ML:** **A.** Reasoning: The array is called `tls_insecure`, so a `from_int` row with no mark claims something that may be false. An agent that reads only the JSON would report "`Insecure` at this line" and be wrong. The field costs a few tokens per row and saves opening the file. Concern: Almost every row will say `"variant"`, so the field is mostly repeated text.
  - **Minimalism:** *(dissent)* **B.** Reasoning: Almost every row would say `"variant"`, so each consumer reads a field that is constant in practice. gen1 does not build `from_int` yet, and no one has shown a caller that uses it on `TlsVerify`. The location leads to the source, which shows the form. The field can be added when a consumer needs it. Concern: If A wins, as I expect, the field stays for good to mark a case that may never occur.
- **Q7: the array `tls_insecure`, always present** (6-0)
  - **Systems:** **A.** Reasoning: An array that is always present lets a script tell "none" from "this tool does not check". Concern: The tool's early path for a program with no FFI fns builds its JSON separately, so it can miss the key.
  - **Web/Scripting:** **A.** Reasoning: The key follows the order of the name in source, and an array that is always present needs no missing-key check. Concern: If a later audit covers other TLS settings, the key is too narrow for them.
  - **PLT:** **A.** Reasoning: The key follows the order of `TlsVerify.Insecure`, and an array that is always present separates "none" from "not checked". Concern: The name does not say that `from_int` rows are in the array too.
  - **DevOps:** **A.** Reasoning: An array that is always present lets a script tell "none" from "this tool version does not check". Concern: A script that uses `.tls_insecure[]?` still hides a missing key from an older tool.
  - **AI/ML:** **A.** Reasoning: The key follows the word order of `TlsVerify.Insecure`, and `[]` separates "none" from "this tool does not report it". Concern: The name suggests that each row is an insecure connection, when it is only a place that can make the value.
  - **Minimalism:** **A.** Reasoning: The name follows `TlsVerify.Insecure`, and an array that is always present needs no key check. Concern: A script run against an older tool gets `null` for the missing key, and a careless `jq` filter can read that as "none".
- **Q8: a count, `summary.tls_insecure`** (5-1, Minimalism dissent)
  - **Systems:** **A.** Reasoning: `summary` already holds counts for `byte_pin` and `opaque_handle`, so a reader of `summary` expects one here. The cost is one integer. Concern: The count includes dependency rows, so a CI check on it goes red for a driver's row; the example should filter on `dependency`.
  - **Web/Scripting:** **A.** Reasoning: People look in `summary` for totals, and `byte_pin` and `opaque_handle` already have counts there. A missing count reads as "not checked". One extra integer is cheaper than that confusion. Concern: The count includes driver rows, so a team that gates on `summary.tls_insecure == 0` gets a red build it cannot fix.
  - **PLT:** **A.** Reasoning: `byte_pin` and `opaque_handle` have a count in `summary`, so this category follows the same shape. The count must equal the length of the array. Concern: The count includes dependency rows, so a gate on the count alone fails for each user of a pg driver.
  - **DevOps:** **A.** Reasoning: `summary` is what a CI job prints or graphs, and `byte_pin` and `opaque_handle` already have counts there. The cost is one integer that comes from the array length. Concern: The count includes dependency rows, so a gate on `summary.tls_insecure == 0` goes red for each app that imports a driver with such a mapping.
  - **AI/ML:** **A.** Reasoning: Agents often read `summary` first and stop there. `byte_pin` and `opaque_handle` have counts in it, so a missing count for this category would read as "not found". Concern: The count includes dependency rows, so a gate on it fails for an application that only imports a pg driver.
  - **Minimalism:** *(dissent)* **B.** Reasoning: The array is always present, so its length is the count. A second copy of one fact must be kept equal to the first. `header_values` has no count today, so the tool does not require one for each category. Concern: If A wins, as I expect, teams will gate on the total, which includes driver rows that they cannot clear.
- **Q9: the text form fixes the number of uses and the content of each row** (5-1, Minimalism dissent)
  - **Systems:** **A.** Reasoning: The count lets a person compare two runs without counting rows. The tool has the number already, and the words stay free. Concern: "Content fixed, words free" may lead someone to parse the text form, which can change.
  - **Web/Scripting:** **A.** Reasoning: The number of uses is the first thing a person wants from the section, and it makes a change between two runs easy to see. Free words let the tool improve its layout without a spec change. Concern: Someone will parse the text form anyway, and a layout change will break their script.
  - **PLT:** **A.** Reasoning: The count follows from the rows, so it adds no new fact. It does let a reader see that a log was cut, and it costs one number. The words stay free, and scripts read the JSON. Concern: Someone may still parse the text form, because the fixed content makes it look stable.
  - **DevOps:** **A.** Reasoning: The number of uses is the first thing a person looks for in a long CI log, and it shows whether a pasted section is complete. The words stay free, so this does not limit the layout. Concern: Free wording invites scripts that parse the text and break when it changes.
  - **AI/ML:** **A.** Reasoning: The count lets a reader notice when long output was cut before the last row. It costs a few tokens, and the words stay free. Concern: Free wording lets the text form drift, and agents that parse it instead of the JSON will break.
  - **Minimalism:** *(dissent)* **B.** Reasoning: The rows carry the information, and a reader can count them. Scripts read the JSON, so a required number in the text serves no consumer that the rows do not. A tool may still print it, because the header is free. Concern: If A wins, as I expect, the spec fixes one more detail of a text form that it otherwise leaves free.
- **Q10: root package, dependencies by name, std; in each by file, line, column** (6-0)
  - **Systems:** **A.** Reasoning: Two packages can both have `src/main.bl`, so an order by file, line and column alone can leave ties and mix their rows. Order by package first is total and does not depend on where a machine stores its dependencies. It costs one more sort key. Concern: The order differs from a plain sort by path, so an implementer may sort by file only and pass a test that has one package.
  - **Web/Scripting:** **A.** Reasoning: I change from B. Rows that the reader can edit should come first, and under B a driver row can sit above the reader's own code. Two packages can also share a path such as `src/main.bl`, and B gives those rows no fixed order. Concern: The order takes a longer sentence to state, and a reader who expects a plain path sort may think the rows are unsorted.
  - **PLT:** **A.** Reasoning: Two packages can share a path, so file, line and column can tie, and the order is then not fixed. With the package first, the order is total. It also does not depend on where a machine stores its dependencies. Concern: The JSON order differs from a plain sort by file, so a consumer that merges reports must sort again.
  - **DevOps:** **A.** Reasoning: Rows that the reader can edit come first. The order is also fixed when two packages both have `src/main.bl`, a case where B leaves ties. It does not depend on where a machine stores its dependencies, so two CI runners print the rows in the same order. Concern: It is one more rule to implement, and a consumer that expects a plain sort by file will find the rows out of order.
  - **AI/ML:** **A.** Reasoning: I change from round 1. Two packages can both have `src/main.bl`, so file, line and column alone can leave ties. DevOps also showed that package order does not depend on where a machine stores its dependencies. The rows that the reader can edit come first, which helps when output is cut. Concern: It is a longer rule, and an implementer may sort by path only and miss it unless a test has two packages.
  - **Minimalism:** **A.** Reasoning: I change from round 1. I called the package order an extra rule with no gain, and that was wrong. Two packages can hold the same file path, so file, line and column alone leave ties. DevOps also notes that a path can depend on where a machine stores its dependencies. An order that differs between two CI runners is a defect, and this rule prevents it. Concern: The other audit sections do not state this order, so one report can have two orders.

No question was closer than 5-1, so Phase D did not run.

#### Writer choices

The writer fixed these points where the votes left them open:

- `file` is the path from the root of the package that holds the file, or the path that the command gives for a file with no package. The votes assume it: two packages can both have `src/main.bl`.
- `line` and `col` are the start of the expression and count from 1.
- `dependency` is `null` for a file with no package, as PLT and Systems said in their reasons.
- `dependency` is the full `org/name` of a package. The org `std` is reserved (§8.9.2) and the name of a dependency has an org, so no dependency has the name `std`.
- The section is in every report that holds the FFI summary. Which commands print that report did not change.

### Final Spec

```blink
import std.net.{TlsOptions, TlsVerify}

const DEV_TLS = TlsOptions { verify: TlsVerify.Insecure }   // a row

fn is_open(v: TlsVerify) -> Bool {
    match v {
        TlsVerify.Insecure => true                          // no row: a pattern
        _ => false
    }
}

fn main() {
    io.println("{is_open(DEV_TLS.verify)}")                 // no row: a read of DEV_TLS
}
```

```json
{"form": "variant", "file": "src/main.bl", "line": 3, "col": 38, "dependency": null}
```

- A row is an expression that names the variant, by its checked type, or a use of `TlsVerify.from_int` with any argument.
- An operand of `==` and a use through an alias are rows. A pattern, the declaration of the variant and a read of a value made elsewhere are not.
- Each place in source is one row, called or not, generic or not. The body of a `test` block gives no row.
- The same rule holds in dependencies and in `std`.
- JSON has the array `tls_insecure`, always present, and the count `summary.tls_insecure`. A row has `form`, `file`, `line`, `col` and `dependency`.
- Text gives the number of uses and the content of each row. Its words and layout are free. With no row it prints no section.
- The order is the root package, the dependencies by name, then `std`; in each, file, line, column.
- There is no audit id, status word, ratio or gate. `--require-all` does not look at these rows.
- A program with a type error gives its type errors, no inventory and a non-zero exit code.
