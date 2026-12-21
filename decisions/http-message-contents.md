[< All Decisions](../DECISIONS.md)

# HTTP Message Contents — Design Rationale

What a handler can read from an HTTP `Request`, and what an HTTP message can hold: route parameters, the query string, the path, header lines, a body of bytes, cookies, and the checks that run when a message is sent. This decision changes the `body` and `headers` fields of the earlier 5-0 vote on the `Response` type.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated in independent-proposal → debate → vote rounds.

#### Phase A — Independent proposals

- **Systems:** One proposal, 17 separable decisions. The design rule: **the message holds what the wire holds, and a read does the work only when a handler asks for it.** A request that reads no parameter pays for one scan of the URL, and no allocation or lookup table. **This opens the 5-0 vote on `Response` again** (`body: Str`, `headers: Map[Str, Str]`). Reason: both types lose data that HTTP permits. A PNG does not fit in `Str`, and two `Set-Cookie` lines do not fit in `Map[Str, Str]`. No method on top can bring lost data back. The other parts of that vote (transparent struct, trait methods) stay. […]
- **Web/Scripting:** Goal: an Express, Flask or fetch user guesses each name right the first time. **web-Q0.1** Yes. The examples call methods that nobody declared, and login cookies, image bodies and `?page=2` do not work. […]
- **PLT:** Principle: a field holds what the wire carries. A reader is a total function of the message. No reader changes or drops data silently. **This opens the 5-0 `Response` vote again**, for the types of `body` and `headers` only (PLT-Q3.1, PLT-Q4.1). The reason: neither type can hold all legal messages. `Map[Str, Str]` cannot hold two `Set-Cookie` lines, and `Str` cannot hold a PNG. The struct stays transparent. […]
- **DevOps:** **devops-Q0: yes, the spec must say more.** Its own examples do not compile: `req.path` gives `NoSuchField`, `req.param("id")` gives `UnresolvedMethod` (measured on gen1). […] A field default must be const. Measured on gen1: `[]` and `Headers {}` pass; `Map.new()` and `Bytes.new()` give `NonConstExpr`. So `params` is a list, not a `Map`. […]
- **AI/ML:** Two goals: one rule for all reads, and mistakes that show at compile time or as a 400, not as wrong data. Q3.1 and Q4.1 **open the 5-0 `Response` field vote again**. All other labels hold if the panel keeps `Map` and `Str`. […] **aiml-Q0.1** Yes. The spec's own examples call names that no section declares, so a model that learns from the spec writes code that does not compile. […]
- **Minimalism:** Budget: 3 fields change type or appear, 2 fields go, 5 read methods and 1 constructor are added. No new type, no new error variant, no cookie API, no codec API. **min-Q0.** Yes, the spec must say more. Two things cannot be expressed now: a binary body, and two `Set-Cookie` lines. The other gaps are names that examples call and no section declares. […]

#### Phase B — Debate highlights

One round of open debate. The ballot then held eighteen items that no seat objected to (U1–U18), eleven items on which all six round 1 positions agreed, and fifteen contested items.

- **Systems:** **Part 1.** No objection to U1 to U18. **D1: A (changed from B).** plt is right: with a public list, a hand-written loop compares by exact case and is wrong with no error. An opaque type around one list adds no run-time cost, and std can change the layout later. **D1a:** `Headers.new()`, `get`, `get_all`, `entries()`. No mutating methods: a write to `self` does not reach the caller in Blink (gen1 gives `ParamAssign` for `self.items = keep`), and the builders do the job. No `Headers.of`: a chain of `with_added_header` covers it. Give the field an empty default on **both** messages. Whether it is spelled `Headers.EMPTY` or `Headers {}` is wording, if `EMPTY` is not public. […]
- **Web/Scripting:** No objection to U1 to U18. […] Only wording: D10 A against B is a name choice, with the same behavior. No other D item is only wording. STABLE, ready to vote […]
- **PLT:** Part 1: no objection. […] Only wording: D10, C against D in D12, and the spelling of the empty default in D1a. STABLE, ready to vote […]
- **DevOps:** **Part 1.** No objection to U1 to U18. **D1 A.** A list needs no new type, but `for (k, v) in r.headers { if k == "content-type" .. }` compiles, is wrong, and no tool can find it. **D1a.** `new`, `get`, `get_all`, `entries`. No mutating methods: `with_header` and `with_added_header` do that. No `Headers.of`: no example needs it. **Amended:** the field has an empty default on both messages, not on `Request` only. F2 is settled: I ran `headers: Headers = Headers {}` on gen1 with a plain struct whose own field defaults to `[]`, and it compiles and runs. No public `Headers.EMPTY`: `Headers.new()` gives the same value. […]
- **AI/ML:** No objection to U1-U18. **D1 A.** `r.headers.get("Content-Type")` is what a model writes first. On `Headers` it is right; on a list it is a type error that leads to a hand-written loop with an exact `==`. That loop compiles and misses `content-type`. Sys expects this to be rare; in generated code it will not be. **D1a.** `new`, `get`, `get_all`, `entries`. No mutating methods: `with_header` and `with_added_header` do that job. No `of`: a chain builds the same value. Field default: **yes, on both messages** (changed). My "cannot have a default" was wrong; I measured `Headers.new()`, not `Headers {}`. So `Response { status: 200, body: raw }` compiles. […]
- **Minimalism:** My rule for the builder items: a method must do more than set one public field. `with_header` replaces without case, `with_query` encodes, `with_body` converts. The rest is copy-update. **D1: B (unchanged).** The strongest point against me is that a program misses a header because it compares with case. For `Map` that is true and silent. For a list I measured it: `headers.get("Content-Type")` is a compile error (`List.get expects Int, got Str`). Only a hand-written loop can go wrong, and with `header` and `header_all` nobody needs that loop. `Headers` adds a type, a constructor and three methods, and gives each read two spellings: `r.header(n)` and `r.headers.get(n)`. **D1a (only if A wins):** `Headers.new()`, `get`, `get_all`, `entries`, and nothing else. Both messages get a field default. […]

#### Phase C — Final vote

- **Part A: U1–U18 as one block** (6-0). Each seat voted YES to all eighteen.
- **Part B: D1a, D1c, D2, D3, D5, D6, D7, D7b, D11a, D12, D13** (each 6-0, YES).

- **D1: Type of `headers`** (5-1 for A, Minimalism dissent)
  - **Systems:** A — An opaque ordered type costs the same as the list it holds, and std can change the storage later without a break. A public list lets a hand-written `==` loop compile and miss `content-type`. Concern: a program that only wants to walk the lines must learn `entries()`.
  - **Web/Scripting:** A — Reasoning: `r.headers.get("Content-Type")` is the first thing a fetch or `requests` user types, and with A it is correct. With B it is a type error, and the usual repair is a loop with `==`, which compiles and misses `content-type`. One small type costs less than that fault. Concern: there are two spellings of one read, `r.header(n)` and `r.headers.get(n)`, and users will ask which to use.
  - **PLT:** A — On a public list, a loop that compares names with `==` compiles and is wrong. An opaque type puts the comparison rule in the type. Std can also change the layout later. Concern: one more type to learn, and `r.header(n)` and `r.headers.get(n)` give the same result.
  - **DevOps:** A — On a public list, a loop with `k == "content-type"` compiles, is wrong, and no tool can report it. With `Headers`, the first method that completion offers is the correct one. Concern: `r.header(n)` and `r.headers.get(n)` are two spellings of one read.
  - **AI/ML:** A — Reasoning: Generated code often loops over a list of pairs and compares with `==`. That compiles and misses `content-type`. With `Headers`, the read that a model writes first, `r.headers.get("Content-Type")`, is correct. Concern: There are two spellings of one read, `r.header(n)` and `r.headers.get(n)`, so the examples must use one of them all the time.
  - **Minimalism:** *(dissent)* B — `header`, `header_all` and `with_added_header` do each read and write that a handler needs, with no new type. The best point against me is the hand-written loop with an exact `==`. The same loop over `entries()` compiles too, so A makes the fault less likely but does not remove it. Concern: I expect A to win; `r.headers.get(n)` and `r.header(n)` are then two spellings of one read.
- **D1a-of: If D1 A wins: a constructor from a list** (5-1 for NO, PLT dissent)
  - **Systems:** NO — A chain of `with_added_header` builds the same value. A constructor can be added later with no break. Concern: a chain that copies the list at each step is quadratic in the number of headers; the number is small.
  - **Web/Scripting:** NO — Reasoning: A chain of `with_added_header` builds the same value. No example needs a constructor from a list. It can be added later with no break. Concern: a program that has its headers in a list must write a loop.
  - **PLT:** *(dissent)* YES — `Headers` has no mutating method, so without `of` a program can make only an empty `Headers` by itself; each other value must come out of a message. `entries()` gives a list, and `of` is its inverse. To remove a header, a program filters `entries()` and calls `of`; without it, the program must fold `with_added_header` over an empty message. Concern: if NO wins, removal of a header in a proxy is a clumsy loop.
  - **DevOps:** NO — No example needs it, and a chain of `with_added_header` builds the same value. It can be added later with no break. Concern: code that converts a long list of pairs needs a loop.
  - **AI/ML:** NO — Reasoning: A chain of `with_added_header` does the same job, and no example needs a list. A second way to build is one more choice for each author. Concern: A program that has a list of pairs must write a fold.
  - **Minimalism:** NO — A chain of `with_added_header` builds the same value. No example needs a list constructor, and one can be added later with no break. Concern: a program that already has a list must write a loop.
- **D1b: If D1 A wins: `header_all(name) -> List[Str]` on the messages** (6-0 for B)
  - **Systems:** B — `headers.get_all(name)` is the same scan. A second name adds no ability. Concern: a user who finds `header` can expect `header_all` beside it and not look on `headers`.
  - **Web/Scripting:** B — Reasoning: `resp.headers.get_all("set-cookie")` is the same read. A repeated header is rare outside `Set-Cookie`, so a second name does not pay for itself. Concern: a user sees `header` and `query_all`, guesses `header_all`, and gets an error; the help must name `headers.get_all`.
  - **PLT:** B — `headers.get_all(n)` gives the same list. A second name adds no ability. Concern: a user who knows `header(n)` can look for `header_all` and not find it.
  - **DevOps:** B — `headers.get_all` exists under D1 A, so `header_all` is an alias. Two names for one read make completion longer and add no ability. Concern: a user who knows `req.query_all` can guess `header_all`, so the error for it must name `headers.get_all`.
  - **AI/ML:** B — Reasoning: `resp.headers.get_all("set-cookie")` exists if D1 A wins. `header_all` is an alias with no new behavior. Concern: A user who knows `header(n)` can guess `header_all(n)`, so the unknown-method help must name `headers.get_all`.
  - **Minimalism:** B — With D1 A, `resp.headers.get_all("set-cookie")` is the same read. A second name adds a choice and no ability. Concern: `header` on the message with no `header_all` beside it can surprise a user.
- **D4: A bad escape on a request that a program built** (6-0 for A)
  - **Systems:** A — `Some("%zz")` is also the correct result for `%25zz`, so option B makes a wrong value look right. With D3, only a request that a program built can reach this. Concern: in a test, `None` does not tell a bad escape from an absent name.
  - **Web/Scripting:** A — (changed from B). Reasoning: The others are right that `%zz` and `%25zz` would both read as `%zz`, so a wrong value looks correct. A method that promises decoded text must not return raw text in one case. Only a hand-built request reaches this. Concern: a test that fails with `None` does not say that the escape was bad.
  - **PLT:** A — `query` promises decoded text. With B, `%zz` and `%25zz` both give `%zz`, so a wrong value looks correct. Concern: in a test, `None` does not tell that the escape was bad.
  - **DevOps:** A — A method that promises decoded text must not return raw text, because `Some("%zz")` is also the correct result for `%25zz`. Only a hand-built request reaches this case. Concern: a failed test shows `None` and not the bad escape, so the author must look at `url`.
  - **AI/ML:** A — Reasoning: `query` promises decoded text. `Some("%zz")` is also the correct result for `%25zz`, so B gives a wrong value that looks right. This occurs only on a request that a program built. Concern: `None` in a failed test does not say that the escape is bad.
  - **Minimalism:** A — A method that promises decoded text must not return raw text in one case. `%zz` and `%25zz` would read the same. Only a request built by hand can reach this. Concern: a failed assertion shows `None`, which does not name the bad escape.
- **D7a: How a test sets a route parameter** (5-1 for A, Minimalism dissent)
  - **Systems:** A — Copy-update replaces the whole list, so a second parameter drops the first. `with_param` also keeps names unique, which D7b promises for real routes. Concern: it is one more method for each `impl RequestOps`.
  - **Web/Scripting:** A — Reasoning: A handler test is the 90% use, and `Request.new("GET", "/users/7").with_param("id", "7")` reads like the other builders. Copy-update replaces the whole list, so a second parameter set that way drops the first with no error. Concern: a user can take `with_param` for the query builder; the doc text must point to `with_query`.
  - **PLT:** A — `with_param` replaces one name and keeps the others. Copy-update replaces the whole list and permits a name twice. Concern: one more method that each `impl RequestOps` must supply.
  - **DevOps:** A — `with_param` replaces one name and keeps the others. Copy-update drops the other parameters with no message. Concern: a test can set a name that the real route does not have, and pass.
  - **AI/ML:** A — Reasoning: Each handler test needs this step, and `with_param("id", "7")` follows the pattern of the other builders. Copy-update of `params` drops the other parameters with no error. Concern: It is one more method that each `impl RequestOps` must write.
  - **Minimalism:** *(dissent)* B — `Request { params: [("id", "7")], ..r }` works, and a test usually sets all parameters at once. Only the router and tests write this field, so a public method has few callers. Concern: copy-update replaces the whole list, so a second one drops the first parameter.
- **D8: `..` in a path** (6-0 for A)
  - **Systems:** A — Changed from B. devops and web are right that B leaves `/files/:name` open to `..%2Fx`, which is the same file leak. A is one scan of the path at the same place as the D3 check, and it covers `*`, `:name` and a handler that reads `path()`. It also keeps `%2F` usable in an object key, which B refuses. Concern: a route whose parameter can correctly be `..` cannot be served, and A does not protect a file path that comes from the query or the body.
  - **Web/Scripting:** A — Reasoning: One rule covers `*` and `:name`, and the 400 says why. B leaves `/files/:name` open to `..%2Fx`, and its 404 sends the author to look for a routing fault. C protects only the programs that copy the example. Browsers remove plain `..` segments before they send, so little normal traffic is lost. Concern: a legal value such as `encodeURIComponent("../x")` in a `:term` segment gets 400, although the handler never opens a file.
  - **PLT:** A — Changed from B. The rule from devops answers my objection: it decodes each segment and splits again, so it also finds `..%2F` inside a segment. It gives one guarantee for every served request: no path parameter holds a `..` piece. B gives that only for `*` and leaves `/files/:name` open to `..%2Fx`. B also makes a legal key with `%2F` unreachable through `*`. Concern: a route that never touches a file also refuses `..`, and a request built by hand does not pass this check.
  - **DevOps:** A — One check in one place gives a 400 with a body that says why. B gives a 404 with no cause, refuses each `%2F` under `*`, and leaves `/files/:name` with `..%2Fx` open. C protects only the programs that copy the guard line, and we have no lint for the others. Concern: A refuses a legal `..` segment on a route that touches no file, and under B a user sees a 404 for a file that exists, with no reason given.
  - **AI/ML:** A — (changed from B) Reasoning: Models often write `/files/:name` handlers that put the name in a file path, and B leaves `..%2Fx` open there. A protects handlers whose author forgot the check. The 400 can name the cause, but B's 404 looks like a wrong route. The rule from devops is exact and accepts `a..b`. Concern: A legal request with a `..` segment that touches no file is refused, and authors can think that a value from the query or the body is checked too.
  - **Minimalism:** A — (changed from C). devops is right that an example protects only the programs that copy it, and the failure is a file leak. A adds no name and takes a check out of each handler. It also covers `/files/:name`, which B does not. Concern: a `:id` route that never touches a file refuses a legal value that holds `..` as a full piece, and the author can read the 400 as proof that all paths are safe.
- **D9: Reading the body as text** (5-1 for B, Web/Scripting dissent)
  - **Systems:** B — `body.to_str()` exists, gives the same result and has the same cost. The pattern `Response { status: 200, body, .. }` needs it in any case. Concern: users of `fetch` will type `text()` first, so the E0505 help must name `body.to_str()`.
  - **Web/Scripting:** *(dissent)* A — Reasoning: `text()` and `json()` are the pair that every fetch user knows, and `json()` is here already. With B, the pair is `r.json()` and `r.body.to_str()`, which a new user does not guess. The operation is the most frequent one on a response. Concern: it is a second spelling of `body.to_str()`; if B wins, the E0505 help for `text` must name `body.to_str()`.
  - **PLT:** B — `text()` only renames `body.to_str()`. The name at the call shows a conversion that can fail. Concern: users of `fetch` will type `text()` first, so the diagnostic must name `to_str()`.
  - **DevOps:** B — `text()` is a second spelling of `body.to_str()`. The type error for a `Bytes` where a `Str` is expected can name `.to_str()` at that expression, also after a destructure. Concern: users of fetch will type `r.text()`, so the E0505 help must name `body.to_str()`.
  - **AI/ML:** B — Reasoning: `body.to_str()` exists, returns the same result, and also works after a destructure. One spelling is easier to learn from the spec. The type error at `r.body` can give the correct call. Concern: Models will write `r.text()` first, from `fetch` and `requests`, so the unknown-method help must name `body.to_str()`.
  - **Minimalism:** B — `body.to_str()` exists, and the pattern `Response { status: 200, body, .. }` needs it in any case. `text()` is a second spelling of the same operation. Concern: users of fetch type `text()` first, so the diagnostic must name `body.to_str()`.
- **D9a: `json()` on `Request`** (6-0 for A)
  - **Systems:** A — It joins the UTF-8 step and the parse step into one error type, so it is not an alias. `Response` has the same method. Concern: a handler that wants a typed value can build a `JsonValue` tree that it does not need, where `json.decode[T]` is cheaper.
  - **Web/Scripting:** A — Reasoning: A JSON POST handler is the most common write handler, and without this it needs two matches with two error types. A reader that exists on `Response` and not on `Request` is a sure question on Stack Overflow. Concern: users can stop at `JsonValue` when `json.decode[T]` is the better tool for a typed handler.
  - **PLT:** A — `Response` already has it. It joins the UTF-8 fault and the parse fault in one error type, so it is not an alias. Concern: a typed handler wants a decode to `T`, and `json()` can lead it to a `JsonValue` first.
  - **DevOps:** A — `Response` has `json()`, and completion on `Request` must not differ with no reason. It also joins the UTF-8 fault and the parse fault in one `JsonError`. Concern: a program that wants a typed value can stop at `JsonValue` and not find the typed decoder.
  - **AI/ML:** A — Reasoning: `resp.json()` that works beside `req.json()` that does not is a sure wrong guess. The method joins the UTF-8 fault and the parse fault in one `JsonError`, so it is not an alias. Concern: Authors can use `JsonValue` where `json.decode[T]` is the better tool.
  - **Minimalism:** A — (changed from B). It is not an alias: it joins the UTF-8 fault and the parse fault in one `JsonError`. The method exists on `Response`, so a reader learns no new idea, and its absence on `Request` would be an exception to learn. Concern: a typed handler wants `json.decode[T]`, and `json()` leads it to a `JsonValue` first.
- **D10: A request body from bytes** (5-1 for A, Minimalism dissent)
  - **Systems:** A — An upload or a proxy sends bytes, and it should not go through `Str`. The name sorts beside `with_body`. Concern: it only sets one public field, so it is close to a second spelling of copy-update.
  - **Web/Scripting:** A — Reasoning: It sits beside `with_body` in completion and says what it sets. A chain that must stop for a copy-update literal is awkward for a file upload. Concern: the name is long, and some users will try `with_body(bytes)` first.
  - **PLT:** A — It pairs with `with_body` and keeps the call chain. Concern: it only sets a public field.
  - **DevOps:** A — `with_body_bytes` appears beside `with_body` in completion, so an upload is easy to find. A struct literal is not found that way. Concern: it is one more method that an `impl RequestOps` must write.
  - **AI/ML:** A — Reasoning: `with_body_bytes` appears beside `with_body` in completion, and an upload stays one chained call. The name says what the bytes are. Concern: It only sets a public field, so it duplicates copy-update.
  - **Minimalism:** *(dissent)* C — `with_body_bytes` sets one public field and does nothing else. `Request { body: raw, ..req }` does that now. Concern: a user who finds `with_body` in completion can convert bytes to `Str` to use it.
- **D11: `Response` constructors besides `Response.new`** (6-0 for A)
  - **Systems:** A — The spec examples call these names now, and each one is a plain function with no runtime cost. `Response.json[T]` is monomorphized for each `T`. The correction does not change my vote: std is the only place for these names, and they are small enough to keep forever. Concern: gen1 rejects `Response.json(value)` beside the method `json()`, so that compiler bug must be fixed before the examples compile.
  - **Web/Scripting:** A — Reasoning: The spec examples call these names now, and they are what a new user copies. `Response.json(value)` is the fetch name, and §2.12.3 permits it beside `r.json()`. By the correction there is no Tier 2, so "leave it to the second tier" is not a reason for C or D. Concern: gen1 rejects the pair `Response.json(v)` and `r.json()`, so that compiler bug must be fixed first.
  - **PLT:** A — The examples already call these names, so they must exist for the examples to compile. "Tier 2" is not a reason to wait, because that concept is gone. §2.12.3 permits `Response.json(v)` beside the method `json()`. Concern: gen1 rejects that pair today, so the compiler fix must come first.
  - **DevOps:** A — The spec's examples call these names now, so C or D leaves work or broken examples behind. The Tier 2 reason for C is gone: std ships with the compiler. By §3.4 and §2.12.3, `Response.json(value)` is legal beside `resp.json()`. Concern: gen1 rejects the pair today, so the compiler bug must be fixed first, and the help for `Response.json(resp)` must name `resp.json()`.
  - **AI/ML:** A — Reasoning: The examples use these names, and models write them with no prompt. All `std.*` is tier 1, so there is no other place for this layer, and the Tier 2 reason for C is gone. By F1, `Response.json(value)` is legal beside `resp.json()`; the gen1 rejection is a bug to fix. Concern: Until that bug is fixed, the spec shows a call that the compiler rejects with a misleading message.
  - **Minimalism:** A — (changed from C). My reason was that a voted Tier 2 layer owned these names. That is not in force. The spec's sections already call these six names 15 times and never call `Response.new`, so the vocabulary is in use and only its declaration is missing. `Response.json` does real work: it serializes and sets the type. Concern: the four error forms are only a status and a text, so there is no clear rule that refuses the next status name.
- **D11b: If D11 A wins: which constructors set `Content-Type: text/plain; charset=utf-8`** (5-1 for A, Minimalism dissent)
  - **Systems:** A — `Response.new` takes any status and any text, so it cannot know the type, and `Response.new(204, "")` must not claim one. The named forms carry text. Concern: `Response.new(200, "hello {name}")` has no type, and a browser can guess HTML from reflected input.
  - **Web/Scripting:** A — Reasoning: `ok("hello {name}")` with no type lets a browser guess HTML from user input. `Response.new` takes any status and body, so it cannot know the type, and `Response.new(204, "")` must not claim one. Concern: `Response.new(200, "hello {name}")` keeps the content-sniffing risk.
  - **PLT:** A — `ok` and the four error forms carry text, so the type is known. `Response.new` takes any status and any content, and `Response.new(204, "")` must not claim a type. Concern: `Response.new(200, "hello {name}")` has no type, and a browser can guess HTML.
  - **DevOps:** A — The five named forms carry text, so they can state the type. `Response.new(204, "")` must not claim one, and `Response.new` with JSON or HTML would carry a false type. Concern: `Response.new(200, "hello {name}")` has no type, so a browser can guess HTML.
  - **AI/ML:** A — Reasoning: `ok` and the error forms carry prose, and a type stops a browser from guessing HTML from reflected text. `Response.new` takes any status and any text, so it cannot know the type. Concern: `Response.new(200, "hello {name}")` still has no type, so the content-sniffing risk stays there.
  - **Minimalism:** *(dissent)* B — `Response.new(400, "bad {x}")` reflects input in the same way as `bad_request`, so the content sniffing argument applies to both. One rule for each constructor that takes a `Str` is also less to learn. Concern: `Response.new(204, "")` then claims a type for a body that does not exist.
- **D12a: Which characters are bad in a header value** (6-0 for B)
  - **Systems:** B — It is the HTTP grammar for a field value, and it is one range check for each byte. CR, LF and NUL alone let a value through that a strict peer rejects. Concern: a proxy that receives a value with another control character cannot forward it unchanged.
  - **Web/Scripting:** B — Reasoning: HTTP permits no control character except tab in a value, so B is the rule that a user can look up. It also catches a bad value at the sender, not at a proxy that drops it. Concern: a proxy that accepts a header with another control character then fails when it forwards that header.
  - **PLT:** B — RFC 9110 permits no control character except tab in a value. One rule is simpler than a list of three characters. Concern: a proxy that received such a value cannot forward it, as devops says.
  - **DevOps:** B — Changed from A. The HTTP grammar for a field value permits no control character except tab. One rule that agrees with the standard is easier to state in the message than a list of three. Concern: U14 accepts a received value with such a character, so a proxy that forwards it gets an error; the message must name the header.
  - **AI/ML:** B — Reasoning: RFC 9110 permits no control character except tab in a value. "Control characters except tab" is as short to state as a list of three. Concern: A proxy that forwards a received value with such a character fails at the send.
  - **Minimalism:** B — HTTP permits no control character except tab in a value, so the rule is the protocol's rule and not our own list. Concern: a proxy that receives such a value cannot forward it until it removes the header.
- **D14: Cookies** (5-1 for B, Minimalism dissent)
  - **Systems:** B — Changed from A. My reason was that a Tier 2 package must own cookies, and there is no Tier 2. A read is one scan with no state. The hand-written form is wrong in quiet ways: `contains("sid=")` matches `xsid=`, and `split("=")` cuts a base64 value. Concern: a request can carry more than one `Cookie` line, so the read must scan all of them, and users will ask for the write half next.
  - **Web/Scripting:** B — Reasoning: Reading a session cookie is a first-week task, and hand-written parsing cuts a base64 value at `=` or matches `xsid` for `sid`. The main argument for A was that a Tier 2 package owns cookies, and that tier does not exist. First match, exact name, no decoding is a complete rule for one read method. Concern: users will ask for the write half, and until it exists they write `Set-Cookie` text by hand.
  - **PLT:** B — Changed from A. The correction removes the package that was to own this. My objection was that the rules are open; "first match, exact name, no decoding" closes them, and the method is then a total function. The hand-written form is wrong in ways that compile: `contains("sid=")` also matches `xsid=`. Concern: a reader with no writer can bring requests for attributes, a jar and signing.
  - **DevOps:** B — Changed from A. My reason was that a Tier 2 package owns cookies, and there is no such tier. `header("Cookie")` with `contains("sid=")` also matches `xsid=`, compiles, and no diagnostic reports it. That is the same test that I used for `Headers` and `with_query`. The scope must stay at one read: first match, exact name, value as sent. Concern: a reader with no writer invites requests for attributes, signing and a jar.
  - **AI/ML:** B — Reasoning: Session reads are common, and the hand-written forms are wrong with no error: `contains("sid=")` matches `xsid=`, and `split("=")` cuts a base64 value. There is no Tier 2 package that can own this. One read method with a three-part rule (first match, exact name, no decoding) is small. Concern: There is no matching writer, so authors still write `Set-Cookie` attributes by hand and can omit `HttpOnly` or `Secure`.
  - **Minimalism:** *(dissent)* A — I drop the Tier 2 reason. The other reasons hold: no spec section, std module or example mentions a cookie, and `header("Cookie")` gives the text now. A later ticket can add `cookie(name)` with no break, and can decide quotes and repeated names then. Concern: until then, hand-written code such as `contains("sid=")` also matches `xsid=`.
- **D15: The trait of the new `Request` read methods** (5-1 for A, PLT dissent)
  - **Systems:** A — Dispatch is static in both options, so the cost is the same. One trait gives one list of methods. Concern: `impl RequestOps for Draft` must define reads that it has no use for.
  - **Web/Scripting:** A — Reasoning: One trait gives one page to read. Calls look the same in both options, and very few programs implement the trait. Concern: `impl RequestOps for Draft` must define read methods that a draft does not need.
  - **PLT:** *(dissent)* B — Every method of `RequestOps` today returns a changed `Request`, so the trait means "can build a request". `Draft` fits that meaning; `query` and `param` on `Draft` do not. Calls look the same in both options. Concern: two traits for one struct put the methods in two places in `blink doc`.
  - **DevOps:** A — One trait gives one page in `blink doc` and one place to look. Callers see no difference. Concern: each later method breaks every `impl RequestOps`, and the `Draft` example becomes long.
  - **AI/ML:** A — Reasoning: One trait gives one list to learn and one page in `blink doc`. Calls are the same in both options, so the split helps only the rare type that implements the trait. Concern: A type such as `Draft` must define reads that have little meaning for it.
  - **Minimalism:** A — One trait is one place to look, and calls are the same in both options. Few programs implement the trait. Concern: an `impl RequestOps for Draft` must define reads that have no use there.
- **D16: `Content-Length` and `Transfer-Encoding` in `headers`** (6-0 for A2)
  - **Systems:** A2 — A 304 has no body. Under A the sender writes the length of the real body, so a 304 says `Content-Length: 0`, which is a false statement about the resource. HTTP permits the length on a 304 only when it is the length that the 200 would have. Concern: with no length from the handler, the sender must omit the field on these responses and not write `0`.
  - **Web/Scripting:** A2 — Reasoning: A 304 has no body, so a computed `Content-Length: 0` would state a wrong size for the resource, as it would for HEAD. The handler's value is the only correct one in both cases. Concern: a handler that sets a wrong length on a HEAD or 304 response sends it with no check.
  - **PLT:** A2 — A 304 has an empty body, but its `Content-Length`, if sent, states the length of the 200 response. Option A would write 0 there, which is a false statement. The reason for the HEAD exception applies to 304 in the same way. Concern: the exception trusts the handler's number, and a 204 must send no `Content-Length` at all.
  - **DevOps:** A2 — A 304 has no body by rule, as a response to HEAD has none, so a length from the empty body would be a false `0`. The rule "no body by rule" is one idea with two cases. Concern: a value that the program set is ignored with no message, so the text must state it as an exception to "nothing is stripped".
  - **AI/ML:** A2 — (changed from A) Reasoning: With A, a 304 response gets `Content-Length: 0` from its empty body, which is a false statement about the resource. HEAD and 304 have the same reason, so one rule covers both: a response with no body by rule. Concern: If the handler sets no `Content-Length` on such a response, the sender must omit the line and not write `0`; the text must say this.
  - **Minimalism:** A2 — (changed from A). sys is right: a 304 has no body, but its `Content-Length` describes the body that a 200 would have. With A, the sender would write `Content-Length: 0`, which is false. Concern: the exception has two cases to state and test, and a wrong value from the handler goes out in both.

The user approved the tally.

#### The ballot

The items no proposal contradicts, word for word from the round 1 digest (Part A of the ballot):

##### Part 1. Items that no proposal contradicts

(Seats that state the item are in brackets when it is not all six.) Object by number if you disagree.

- U1. The spec must say more (Q0).
- U2. `param`, `query`, `header` are methods that give `Option[Str]`; absent is `None`; `?q` and `?q=` give `Some("")`. No panic.
- U3. `param` reads route parameters only, `query` reads the query string only.
- U4. `path()` is a method computed from `url`: no scheme, host, query or fragment; an empty path gives `"/"`. (Raw or decoded: see D2.)
- U5. The router matches on the path only: `/health?x=1` matches `/health`.
- U6. Split first, decode once: `/users/a%2Fb` matches `/users/:id` with `id` = `a/b`. `+` is a space in a query and `+` in a path. `url` stays as sent.
- U7. A literal route segment compares with the decoded segment. [sys, min, plt, devops, aiml]
- U8. Header names compare without ASCII case. `header(name)` gives the first line. Lines are never joined. Names keep their spelling. Every received line is kept, in order.
- U9. `with_header` replaces all lines of the name.
- U10. `body: Bytes` on both messages. A body that is not UTF-8 is not a transport failure and not a 400: the client gets `Ok(resp)`, the handler runs, and `json()` gives `Err(JsonError)`. This opens the 5-0 `Response` vote again, for `body` and `headers`.
- U11. `net.post(url, body: Str)`, `put`, `patch` and `with_body(Str)` stay. `Response.new(status: Int, body: Str) -> Response` exists.
- U12. `with_header` accepts any `Str` and cannot fail. The check is at the send, before the first byte. Nothing is stripped. The message names the header and never shows the value. A bad name (empty, or not an HTTP token) fails the same way.
- U13. A `url` with a space or a control character is the present `NetError.InvalidUrl`. [sys, min, plt, devops; aiml for CR and LF]
- U14. A received header value that is not a valid `Str` is `ProtocolError` on the client and 400 from the server. [sys, min, plt, devops]
- U15. A server-parsed request holds `timeout_ms` 30000. `timeout_ms <= 0` gives `Err(NetError.Timeout(msg))` at once, with no connection. No value means "no limit".
- U16. `param_names` and `param_values` go. `param` on a request that no router matched is `None`. One `Request` type.
- U17. The rest that a last `*` matches is `param("*")`, decoded. [sys, web, min, plt, devops]
- U18. No typed readers such as `param_int`. [web, devops, min]

Parts A to C of the ballot, word for word:

##### Part A. One vote for the block

U1 to U18 of the round 1 digest, Part 1 (above). No seat objected in round 1. YES to all, or name each number that you vote NO on.

##### Part B. Items where all six round 1 positions agree. YES or NO for each

| Item | Behavior | Result |
|---|---|---|
| D1a | If D1 A wins: `Headers` has `new`, `get`, `get_all`, `entries`; no mutating method; `headers` has an empty default on both messages | `Response { status: 200, body: png }` compiles |
| D1c | `with_added_header` on both messages | `.with_added_header("Set-Cookie", "a=1").with_added_header("Set-Cookie", "b=2")` sends two lines |
| D2 | `path()` is raw | `assert_eq(s.path(), "/users/a%2Fb")` |
| D3 | A bad escape in a request that the server receives gives 400 before middleware and handler | `GET /users/1?q=100%  400` |
| D5 | `query_all(name) -> List[Str]` | `assert_eq(r.query_all("tag"), ["a b", "c+d"])` for `tag=a+b&tag=c%2Bd` |
| D6 | `with_query(name, value)` encodes and appends to `url` | `Request.new("GET", "https://x.dev/s").with_query("q", "a&b c")   // r.url == "https://x.dev/s?q=a%26b%20c"` |
| D7 | Field `params: List[(Str, Str)] = []` on `Request`, which the router fills | `Request { params: [("id", "7")], ..r }.param("id")` is `Some("7")` |
| D7b | A pattern that has one parameter name twice panics at route registration | ``route "/a/:id/b/:id" has two parameters named "id"`` |
| D11a | No `Response.bytes` | `Response { status: 200, body: png }` |
| D12 | New variant `NetError.InvalidRequest(msg)` for a bad header and for a bad method | `Err(NetError.InvalidRequest(..))` before the first byte |
| D13 | A bad header in a handler's `Response`: the error handler runs with `ServerError.Internal(msg)` and its response is sent; if that one is bad too, the plain 500 | |

##### Part C. Contested items

**D1. Type of `headers`**
- A. Opaque ordered type `Headers`: `r.headers.get_all("set-cookie").len()` is `2`
- B. `List[(Str, Str)]`: `headers: [("Set-Cookie", "a=1; HttpOnly"), ("Set-Cookie", "b=2")]   // two lines`

**D1a-of. If D1 A wins: a constructor from a list** [plt lists it; web, sys, devops, aiml, min do not]
- YES. `Headers.of(lines: List[(Str, Str)]) -> Headers`
- NO. "a chain of `with_added_header` covers it" (sys)

**D1b. If D1 A wins: `header_all(name) -> List[Str]` on the messages**
- A. Yes: `assert_eq(c.header_all("SET-COOKIE"), ["a=1", "b=2"])`
- B. No: `resp.headers.get_all("set-cookie")`

**D4. A bad escape on a request that a program built**
- A. The pair is skipped: `assert_eq(Request.new("GET", "/x?q=%zz").query("q"), None)`
- B. The text as written: "a failed assertion that shows `Some("%zz")` names the fault" (web)

**D7a. How a test sets a route parameter**
- A. `with_param(name, value)`, which replaces a parameter of that name: `r.with_param("id", "7").param("id")` is `Some("7")`
- B. Copy-update only: `Request { params: [("id", "7")], ..r }`

**D8. `..` in a path**
- A. The server answers 400 for every route. Rule from devops: "split the raw path, decode each segment, split the result on `/` again; if any piece is `..`, answer 400."

```blink fragment
// routes "/static/*" and "/files/:name"
// GET /static/css/a.css      handler runs, param("*") is "css/a.css"
// GET /static/%2e%2e/x       400
// GET /files/..%2Fx          400
// GET /files/a..b            handler runs, param("name") is "a..b"
// GET /x?next=../y           handler runs; the query is not checked
```

- B. A `*` route does not match if a decoded segment is `.` or `..`, or holds `/`. Example from sys:

```blink fragment
// route "/static/*"
// GET /static/css/a%20b.css        param("*") == Some("css/a b.css")
// GET /static/../../etc/passwd     404, no match
// GET /static/%2e%2e/x             404
// GET /static/a%2Fb                404
```

- C. No std rule; the `static_files` example rejects it: "answers 404 when `split("/")` of the value holds `".."`"

**D9. Reading the body as text**
- A. `text()` on both messages: `Ok(r) => r.text()`
- B. `body.to_str()` only: `Ok(Response { status: 200, body, .. }) => body.to_str()`

**D9a. `json()` on `Request`**
- A. Yes: `fn json(self) -> Result[JsonValue, JsonError]  // same as on Response`
- B. No: "A typed handler wants `json.decode[T]` on text, not a `JsonValue`." (min)

**D10. A request body from bytes**
- A. `with_body_bytes(body: Bytes)`
- C. Copy-update only: `Request { body: raw, ..req }`

**D11. `Response` constructors besides `Response.new`**
- A. `ok`, `bad_request`, `unauthorized`, `not_found`, `internal_error` (each `Str`), and `Response.json[T: Serialize](value: T)`
- C. None; the examples change to `Response.new(400, "bad id")`
- D. The same as A, but declared in a separate ticket

**D11b. If D11 A wins: which constructors set `Content-Type: text/plain; charset=utf-8`**
- A. `ok` and the four error forms; `Response.new` sets none
- B. Those five and `Response.new`: `Response.new(200, "hello {name}")` has the header

**D12a. Which characters are bad in a header value**
- A. CR, LF, NUL
- B. Every control character except tab (CR, LF and NUL are in this set)

**D14. Cookies**
- A. No cookie API in std
- B. One read method, `req.cookie(name) -> Option[Str]`. Example from web:

```blink fragment
let r = Request.new("GET", "/").with_header("Cookie", "xsid=9; sid=abc")
r.cookie("sid")     // Some("abc")
r.cookie("SID")     // None: cookie names compare with case
```

"First match, exact name, no decoding." (aiml)

**D15. The trait of the new `Request` read methods**
- A. `RequestOps`; an `impl RequestOps for Draft` must add them
- B. A second trait `RequestReadOps`; `Draft` does not add them

**D16. `Content-Length` and `Transfer-Encoding` in `headers`.** In both options the sender writes them from the real body and ignores both in `headers`. The options differ in the exception, where the handler's `Content-Length` is sent.
- A. Exception: a response to HEAD
- A2. Exception: "a response that has no body by rule (to HEAD, or status 304)" (sys)

##### Writer notes (wording, not votes)

D12 C against D (variant name); D10 A against B (name); the spelling of the empty `Headers` default; the notes in Part 4 of the round 1 digest. From round 1: the E0505 help for `text` names `body.to_str()` (aiml); the help for `Response.json(resp)` names `resp.json()` (devops); D16 is stated as an exception to "nothing is stripped" (devops, aiml).

### Final Spec

```blink
pub type Request {
    method: Str
    url: Str
    headers: Headers = Headers {}
    body: Bytes
    params: List[(Str, Str)] = []
    timeout_ms: Int = 30000
}

pub type Response {
    status: Int
    headers: Headers = Headers {}
    body: Bytes
}

pub opaque type Headers                 // new, get, get_all, entries

// RequestOps: path, param, query, query_all, header, cookie, json, with_body,
//   with_body_bytes, with_header, with_added_header, with_query, with_param, with_timeout
// ResponseOps: header, json, is_ok, with_header, with_added_header
// Response.new, ok, bad_request, unauthorized, not_found, internal_error, json
```

- `param`, `query` and `header` give `Option[Str]`; absent is `None`; `?q` and `?q=` give `Some("")`. No read panics. `param` reads route parameters only, and `query` reads the query string only.
- `path()` is a method that gives the raw path of `url`, with no query or fragment; an empty path gives `"/"`. `url` stays as sent.
- The router matches the path only. It splits the raw path, then decodes each segment once (`/users/a%2Fb` gives `a/b`). `+` is a space in a query and a `+` in a path.
- A bad escape (`%zz`, `100%`, `%FF`, `%00`) gives 400 from the server before middleware and handler. On a request that a program builds, the query pair is skipped.
- `..` rule, for every route: split the raw path, decode each segment, split each result at `/` again; a `..` piece gives 400. The query and the body are not checked.
- `query_all` gives each value in order. `with_query` encodes and appends. `with_param` replaces a route parameter of that name. A pattern with one parameter name twice panics at registration.
- `Headers` is opaque and ordered, with no mutators and no `Headers.of`. Names compare without ASCII case; `get` gives the first line, and lines are never joined. `with_header` replaces all lines of a name and `with_added_header` adds one, on both messages. No `header_all`.
- `body` is `Bytes` on both messages. A body that is not UTF-8 is not a `NetError` and not a 400. `json()` on both messages; text comes from `body.to_str()`. `with_body_bytes` is added on `Request`.
- `Response.new` sets no header. `ok`, `bad_request`, `unauthorized`, `not_found` and `internal_error` set `Content-Type: text/plain; charset=utf-8`. `Response.json[T: Serialize]` gives 200 with `application/json`. No `Response.bytes`.
- The send check runs at send, before the first byte, and removes nothing. A bad value holds a control character other than tab; a bad name is empty or not an HTTP token. The client gets `NetError.InvalidRequest(msg)` (new); the server runs the error handler with `ServerError.Internal(msg)`, then sends the plain 500 if that response is bad too. The message names the header, never the value.
- A received header value that is not a valid `Str` gives `ProtocolError` on the client and 400 on the server.
- `timeout_ms <= 0` gives `NetError.Timeout(msg)` at once. A server-parsed request holds 30000.
- `cookie(name)`: the first exact-name match across all `Cookie` lines, not decoded. Read only.
- All new methods are in `RequestOps`.
- Framing: the sender writes `Content-Length` and `Transfer-Encoding` from the real body and ignores both in `headers`. A response with no body by rule (to `HEAD`, or a 304) sends the handler's `Content-Length`, or none. A 204 sends none.
