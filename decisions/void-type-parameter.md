[< All Decisions](../DECISIONS.md)

# A Type Parameter Bound to `Void` — Design Rationale

## The Question

`Void` is well-formed only under `Ptr` (§9.1.1). A generic `fn r[T](p: Ptr[T]) -> T { p.deref() }` called as `r(vp)` with `vp: Ptr[Void]` infers `T := Void`, so the body reads through a `void*`. The panel answered four questions:

- **Q0.** Should anything change?
- **Q1.** Is `is_null_any(vp)` legal, where the body only calls `p.is_null()`? (K: the signature alone decides, E0828 at the call. S: a signature check at the call plus a per-instance body check. M: an opt-in `[T: Pointee]` marker.)
- **Q2.** Is `scope.take(vp)` legal for `vp: Ptr[Void]`?
- **Q3.** Is `Box[Void]` legal for `type Box[T] { p: Ptr[T] }`?

## Result

| Question | Result | Vote |
|---|---|---|
| Q1 | K: a type parameter cannot be `Void`, written or inferred; E0828 where `T := Void` is set; the signature alone decides | 6-0 |
| Q2 | `scope.take(vp)` is legal; the built-ins that accept `Void` are `Ptr[_]`, `null_ptr[T]` and `scope.take[T]` | 6-0 |
| Q3 | `Box[Void]` is E0828; one rule for the type parameters of fns and of types | 6-0 |

Phase A opened 3-3 (K: PLT, Min, AI/ML; S: Sys, DevOps, Web). Sys moved to K in round 1, DevOps in the final positions and Web in the vote, once Q2 kept the sqlite `scope.take` example legal. Phase D did not run.

### Panel Deliberation

Six panelists (systems, web/scripting, PLT, DevOps/tooling, AI/ML, minimalism) deliberated
in independent-proposal → debate → vote rounds.

#### Phase A — Independent proposals

- **Systems:**

> Sys seat, Phase A: T := Void under Ptr. Recommendation is S1. S2 is an acceptable fallback. Two findings first, because they change what the ballot is about.
>
> ## Finding 1: the interim 6cc5598b rule conflicts with the spec's own built-ins
>
> `null_ptr[T]() -> Ptr[T]` and `alloc_ptr[T]() -> Ptr[T]` are generic functions. `null_ptr[Void]()` writes `T := Void`. The interim text says that is E0828 at the call. But §9.1.1 (line ~2496) and the E0825 catalog row both say `null_ptr[Void]()` "stays legal". The §9.1.1 sqlite example (line ~2134) also uses `alloc_ptr[Void]()`. So today's text either breaks the only way to spell C `NULL` for a `void*`, or it needs a silent exemption for built-ins. Any ruling has to say how built-in generics fit. S1 covers them with the same rule as user code; S2 needs an explicit list of built-in exemptions.
>
> ## Finding 2: gen1 miscompiles today, whatever the ruling
>
> I checked the C from v2.bl (`r(vp)`):
> ```c
> void blink_2r_0Void(void* b_p) { (*(b_p)); }   // *(void*)p: a C constraint violation, dropped silently
> ...
> int64_t b__x = 0;                               // _x becomes an int64 zero
> ```
> `alloc_ptr[Void]()` (written directly, and through `fn mk[T]() -> Ptr[T] { alloc_ptr[T]() }` called as `mk[Void]()`) emits `blink_alloc(sizeof(int64_t))`. Layout falls back to 8 bytes for Void. Both are wrong code with no diagnostic. This needs a type:bug ticket no matter how the panel votes.
>
> What the hardware sees decides the line. An operation on `Ptr[T]` needs nothing from `T` when it is `is_null`, `addr`, `==`, `null_ptr`, passing to C, or `scope.take`. It needs a value or a size of `T` when it is `deref`, `write`, `offset` (`p + i` scales by `sizeof(T)`), `alloc_ptr` / `scope.alloc` / `alloc_n` (`sizeof(T)`), or a local, param or return of type `T`. The first group compiles to the same machine code for `void*` as for any other `T*`. The second group has no meaning for `void`.
>
> ## Proposal S1 (recommended): T := Void is legal when the callee's signature holds T only directly under Ptr; the body side goes on the per-instance list
>
> Rule A, at the call, from the signature only (no body look): binding `T := Void` is legal when each occurrence of `T` in the callee's signature is the direct argument of `Ptr`. Wrappers outside that `Ptr` do not matter: `Option[Ptr[T]]`, `List[Ptr[T]]` and `Ptr[Ptr[T]]` are fine. Any other occurrence makes it E0828 at the call. Written and inferred bindings get the same verdict.
>
> Rule B, a new entry #2 on the closed per-instance list in §3.6: in each instance with `T := Void`, the §9.1.1 Void rules apply to the body as if `Void` were written. Each error keeps its code:
> - `deref` / `write` (and the other size-needing ops) on `Ptr[T]` give E0825.
> - A nested generic call that binds a parameter to `Void` against a signature that has it outside `Ptr` gives E0828.
>
> Both point at the first concrete call, with the existing note chain to the body line.
>
> ```blink
> @trusted(audit: "RAW-1")
> fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }
>
> @trusted(audit: "RAW-1")
> fn r[T](p: Ptr[T]) -> T { p.deref() }
>
> @trusted(audit: "RAW-1")
> fn peek[T](p: Ptr[T]) -> Bool {
>     let _x = p.deref()
>     true
> }
>
> @trusted(audit: "RAW-1")
> fn first_of[T](ps: List[Ptr[T]]) -> Option[Ptr[T]] { ps.get(0) }
>
> @trusted(audit: "RAW-1")
> fn main() {
>     let vp: Ptr[Void] = null_ptr[Void]()   // ok: T only under Ptr in `-> Ptr[T]`
>     is_null_any(vp)                        // ok, prints nothing; C: `return p == NULL;`
>     is_null_any[Void](vp)                  // ok, same instance
>     first_of([vp])                         // ok: T is directly under Ptr inside List
>     r(vp)                                  // E0828 at this call: `-> T` holds T outside Ptr
>     r[Void](vp)                            // E0828 at this call, same report
>     peek(vp)                               // E0825 at this call; note at `p.deref()` in peek
>     let _a = alloc_ptr[Void]()             // E0825: sizeof(void) has no meaning
> }
> ```
>
> Q-by-Q:
> - Q0: yes, change it, because Finding 1 is a real contradiction.
> - Q1: legal.
> - Q2: `r(vp)` is E0828 at the call (Rule A, signature). A body-only use like `peek` is E0825 at the first concrete call, through per-instance entry #2.
> - Q3: no difference. Mono sees one instance either way.
>
> Tradeoffs (Sys):
> - Runtime cost is zero. `is_null_any[Void]` is a `void*` compare, the same code as the `U8*` instance. The checks are compile-time only, at mono, which already walks each instance for E0810.
> - It removes both miscompiles by construction. Codegen never sees a deref of `void*` or `sizeof(void)` from a legal program.
> - It treats built-ins and user generics the same, with no exemption table. `null_ptr[Void]` passes Rule A. `alloc_ptr[Void]` fails Rule B, which is correct: the hardware has no size to allocate.
> - Cost: the closed list goes from 1 entry to 2. A body change can now give a per-instance error. But this is the same kind of fact as E0810 (a property of the pointee type that bounds cannot state), the list already exists for it, and the error location rule already exists.
>
> Cross-language: C++ (`T = void`; `*p` fails at instantiation) and Zig (`*anyopaque` through `comptime T`; deref fails at instantiation) both judge this per instance, which is S1's Rule B. Rust avoids it only because `c_void` is a sized enum, which gives a deref that is formally legal and in practice UB. That is worse.
>
> ## Proposal S2 (fallback): keep the interim rule for user generics; list the built-in exemptions explicitly
>
> `T := Void` stays E0828 at the call for every user-written generic, written or inferred. Built-ins get an explicit allow list. `null_ptr[Void]` is legal. `alloc_ptr` / `scope.alloc` / `alloc_n` with `Void` are E0825, not legal: the sqlite example in §9.1.1 must change, and it is already broken because `.addr()` returns `Int` but the parameter is `Ptr[Ptr[Void]]`.
>
> ```blink
> fn use_it(vp: Ptr[Void]) {
>     is_null_any(vp)          // E0828 at the call
>     vp.is_null()             // ok: write the non-generic form
>     null_ptr[Void]()         // ok: built-in exemption
>     alloc_ptr[Void]()        // E0825
> }
> ```
>
> Tradeoffs: there is no new per-instance entry, and the verdict comes from the signature with no body look. The cost is a built-in exemption table, which is a special case in the spec. Users also cannot write `void*`-accepting generic helpers; they write a second, non-generic copy. That is acceptable, because the surface is `@trusted` FFI code only and small.
>
> ## Rejected: an opt-in bound (Rust `?Sized`-style marker that admits Void)
> It adds a new bound surface for a tiny FFI corner. `?Sized` is the part of Rust that people trip on most, and Blink has no `where` clause to keep it readable.
>
> ## Side findings (out of scope; need tickets)
> 1. `.offset(i)` on `Ptr[Void]` is listed as legal in §9.1.1, but `void* + i` is a GNU extension and a constraint violation in ISO C. Under S1 it is E0825 too. If the panel does not take S1, a separate ticket should still settle it.
> 2. The sqlite example at §9.1.1 line ~2134 is wrong in two ways: `alloc_ptr[Void]` allocates `sizeof(void)`, and `db_ptr.addr()` gives `Int` where the parameter is `Ptr[Ptr[Void]]`. It should be `scope.alloc[Ptr[Void]]()` passed directly. That is a chore.
> 3. The gen1 miscompiles in Finding 2 need a type:bug ticket.
>
> Probe files are in /tmp/claude-1000/-home-nhumrich-blinklang-blink/9fa6b85d-1867-4633-9d69-82ce39638308/scratchpad/void/sys/ (a.bl, v2.bl, build/*.c).

- **Web/Scripting:**

> Web seat, Phase A: allow T := Void when Void never escapes Ptr. Proposal 1 is my first choice; Proposal 2 is the fallback, with a required message fix.
>
> ## Why this matters to a JS/Python developer
>
> The spec's own FFI examples use `Ptr[Void]` for every handle: sqlite `db`, libpq `conn`, curl `handle`. The first generic helper a scripting developer writes for FFI code checks for null:
>
> ```blink
> fn must[T](p: Ptr[T], what: Str) -> Ptr[T] {
>     if p.is_null() { panic("{what} returned null") }
>     p
> }
>
> fn open_db(path: Ptr[U8]) -> Ptr[Void] {
>     let db = must(raw_open_handle(path), "sqlite3_open")   // today (6cc5598b text): E0828
>     db
> }
> ```
>
> Under the interim ruling, this gives E0828 with the message "`Void` as a generic argument outside `Ptr`". From the user's point of view that is false: `T` appears only inside `Ptr`. The user has done nothing wrong and the message says they did. Each one of these becomes a Stack Overflow question. The helper is also the 90% case for generics over pointers: null checks, `.addr()` logging, handle tables (`Map[Int, Ptr[T]]`), equality. None of them reads the pointee.
>
> ## Proposal 1 (preferred): `T := Void` is legal when Void never leaves `Ptr`
>
> Behavior:
> - **Signature check, at the call.** `T := Void` (written or inferred) is legal when every place `T` occurs in the callee's signature is directly under `Ptr`. If `T` occurs anywhere else (a parameter `x: T`, a return `-> T`, `List[T]`, `Option[T]`), the call is E0828 at the call, with a note at that spot in the signature.
> - **Body check, per instance (new entry 2 on the §3.6 list).** If the signature passes but the body (or a generic callee that the body passes `T` to) does `.deref()` or `.write()` on a `Ptr[T]`, the call is E0825 at the first concrete call, with the note chain that already exists down to the body line. Any other use of `T` outside `Ptr` in the body (`let xs: List[T] = []`, a local of type `T`) is E0828, with the same chain.
> - Q3: a written `f[Void](vp)` and an inferred `f(vp)` get the same verdict, the same code and the same location. Users do not think about written and inferred type arguments as different things, and TS, Kotlin and Rust don't treat them differently.
>
> ```blink
> fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }
> fn r[T](p: Ptr[T]) -> T { p.deref() }
> fn copy_one[T](dst: Ptr[T], src: Ptr[T]) {
>     dst.write(src.deref())                  // note (2nd and 3rd calls below): `T := Void` here reads a Void
> }
> fn same[T](a: Ptr[T], b: Ptr[T]) -> Bool { a.addr() == b.addr() }
>
> fn use_it(vp: Ptr[Void], wp: Ptr[Void]) {
>     is_null_any(vp)                         // OK: Q1 yes, prints true for a null vp
>     is_null_any[Void](vp)                   // OK: same verdict, written
>     same(vp, wp)                            // OK
>     must(vp, "open")                        // OK: returns Ptr[Void]
>     r(vp)                                   // E0828 at this call: `r` returns `T`, here `Void`; note at `-> T`
>     r[Void](vp)                             // E0828, same as above (Q3: no difference)
>     copy_one(vp, wp)                        // E0825 at this call; note at the `dst.write(src.deref())` line
>     copy_one[Void](vp, wp)                  // E0825, same
> }
> ```
>
> Q2 answer: `r(vp)` is E0828 at the call, because the signature alone shows that Void leaves `Ptr` (the return type), so the per-instance body check never runs for it. E0825 goes only to bodies whose signatures look clean. One report for each call.
>
> Tradeoffs from my seat:
> - (+) The rule is "Void must stay inside Ptr", the same sentence §9.1.1 already teaches. Users learn one rule, not one rule with a generic exception.
> - (+) The common helpers just work. The error lands only where a Void value would exist, and the message says why ("reads a Void", "returns Void").
> - (+) It fixes today's silent bug: gen1 compiles and runs `r(vp)` with no error. Under this proposal it is E0828.
> - (-) A new entry on the closed per-instance list. The machinery exists (E0810 uses it), and the note chain points at the exact body line, so the cost falls on the compiler, not on the user.
> - (-) A body edit can break a caller far away (a library adds a `.deref()`; a user's `f(vp)` turns red). That is the same contract E0810 already has. I accept it, because the alternative breaks every caller up front.
>
> Cross-language: C's `void*` passes to any generic-ish macro freely. Rust's `*const c_void` is an ordinary type, so `fn is_null<T>(p: *const T)` takes it with no fuss (Rust gets away with it because `c_void` is an enum you can't build). Zig's `*anyopaque` works with generic `ptr: anytype` helpers until something dereferences it, and then gives an error at that point. Users coming from any of these expect Proposal 1.
>
> ## Proposal 2 (fallback): keep the interim ruling, but fix what the user sees
>
> If the panel won't add a list entry: `T := Void` stays E0828 at the call, written or inferred. In that case the message and help must change, or this is a trap:
>
> ```blink
> fn use_it(vp: Ptr[Void]) {
>     is_null_any(vp)
>     // error[E0828]: a type parameter cannot be `Void`
>     //   `is_null_any[T]` would get `T := Void` from `vp: Ptr[Void]`
>     //   help: call `vp.is_null()` directly, or write the helper for `Ptr[Void]`: fn is_null_void(p: Ptr[Void]) -> Bool
> }
> ```
>
> Tradeoffs: one rule with no exceptions, and nothing to explain at the body level. But every FFI user writes each pointer helper twice (generic, then Void), and the cases that get the error are the common harmless ones, not the rare dangerous ones. I vote for 2 only if 1 fails.
>
> ## Q0
> Yes, something must change. Today the spec (E0828 for every binding) and gen1 (accepts all, `r(vp)` runs silently) disagree, and neither one is right for users.

- **PLT:**

> PLT seat, Phase A: two proposals. I vote for P1. P2 is the sound way to make Q1 legal later. I reject a per-instance entry (P3) and say why.
>
> FRAMING. Void is a type with a different KIND. Ptr's argument accepts kind Pointee = {Void} plus every value type. Every other type position, and every user type parameter, has kind Value. "Void only directly under Ptr" is this kinding rule with the kinds left unnamed. The question is whether a user type parameter can have kind Pointee. The answer must come from the SIGNATURE, at the definition, or the "typed once" decision breaks.
>
> Facts found while probing (gen1, files in scratchpad/void/plt/):
> - CONTRADICTION in 6cc5598b. The text "A type parameter bound to Void ... written or inferred, is E0828 at the call" read literally makes `null_ptr[Void]()` E0828. But §9.1.1 and E0825 in the catalog list `null_ptr[Void]()` as legal, and the spec uses it. So the built-ins already have two kinds of T: `null_ptr[T]` must accept Void, and `alloc_ptr[T]` / `scope.alloc[T]` must not (they need sizeof(T)). Whatever we pick, the text must name the built-in exception.
> - a1.bl: `alloc_ptr[Void]()` compiles and runs today (prints `false`; C sizeof(void) is a GNU extension). This is a bug under any proposal.
> - a2.bl: `type Box[T] { p: Ptr[T] }` with `let b: Box[Void] = ...` compiles and runs today. §9.1.1 already makes it E0828 (a generic argument not directly under Ptr). The rule applies to type parameters of types, not only of fns, so the ruling must cover both.
>
> === P1 (my vote): keep the ban as a kind check on the signature; name the built-in exception ===
> Q0: the rule stays, the reason changes from per-instance to kinding, and the built-in table gets fixed. No new entry on the closed §3.6 list.
> Q1: illegal. Q2: E0828 at the call, never E0825. Q3: the same code and location for a written and an inferred binding; only the note differs.
>
> ```blink
> fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }   // ok: T has kind Value
> fn r[T](p: Ptr[T]) -> T { p.deref() }                  // ok: T is never Void, so deref is always legal
>
> type Box[T] {
>     p: Ptr[T]
> }
>
> @trusted(audit: "RAW-1")
> fn use_it(vp: Ptr[Void]) {
>     let a = is_null_any(vp)          // E0828 at the call: `T := Void` inferred from argument 1 (`Ptr[Void]`)
>     let b = is_null_any[Void](vp)    // E0828 at `Void` in the type arguments
>     let c = r(vp)                    // E0828 at the call, the same as `a`; E0825 is never reported
>     let d: Box[Void] = Box { p: vp } // E0828 at `Void` in `Box[Void]`
>     let n = null_ptr[Void]()         // ok: the built-in `null_ptr` accepts Void (kind Pointee)
>     let m = alloc_ptr[Void]()        // E0828: `alloc_ptr` needs a value type (today: compiles; bug)
>     let ok = vp.is_null()            // ok: true
> }
> ```
> The inferred-case note: "`T` is inferred as `Void` from the argument `vp: Ptr[Void]`; a type parameter cannot be `Void`". The help for a user who wanted a generic opaque pointer: declare the parameter as `Ptr[Void]`, or use an `@ffi.opaque` handle type.
>
> The built-in table gets a column or a sentence. Accepts Void: `Ptr[_]` and `null_ptr[T]`. Does not accept Void: `alloc_ptr[T]`, `scope.alloc[T]`, `scope.alloc_n[T]`, and every user type parameter. This is a closed list owned by the language, the same as the Ptr operations table.
>
> Tradeoffs (PLT): sound by construction. A generic body can assume T has a value, so `.deref()` on `Ptr[T]` in a body always type-checks once, at the definition. Parametricity holds: a call's verdict depends only on the callee's signature. Inference stays principal: Void is not in the solution space of a Value-kinded metavariable, so solving `Ptr[?T] = Ptr[Void]` is a kind error at the unification site, not a choice among solutions. Cost: `is_null_any(vp)` is rejected although its body is harmless. The workaround is cheap: `.is_null()` is already a method on every `Ptr`. The only real loss is generic code over "any pointer including void*". That is rare in a language whose FFI style is nominal handles (`@ffi.opaque`).
>
> === P2 (sound extension; I prefer to defer it under YAGNI, but if the panel wants Q1 legal, this is the only form I accept) ===
> An explicit opt-in kind marker on the type parameter, in the bound position, works the same way as Rust's `?Sized`. I give placeholder syntax only (`[T: Pointee]`); a writer or the panel picks the spelling. It is checked once, at the definition:
>
> ```blink
> fn is_null_any[T: Pointee](p: Ptr[T]) -> Bool { p.is_null() }   // ok
> fn bad1[T: Pointee](p: Ptr[T]) -> T { p.deref() }               // E0828 at `-> T`: a Pointee T appears outside Ptr
> fn bad2[T: Pointee](p: Ptr[T]) { let x = p.deref() }            // E0825 at `.deref()`, in the body, judged once
> fn bad3[T: Pointee](p: Ptr[T]) { let xs: List[T] = [] }         // E0828 at `List[T]`
> fn bad4[T: Pointee](p: Ptr[T]) -> Bool { is_null_val(p) }       // E0828 at the call: `is_null_val`'s U has kind Value, and T may be Void
> fn is_null_val[U](p: Ptr[U]) -> Bool { p.is_null() }
>
> @trusted(audit: "RAW-1")
> fn use_it(vp: Ptr[Void], ip: Ptr[I32]) {
>     let a = is_null_any(vp)          // ok: true
>     let b = is_null_any(ip)          // ok: a value type also has kind Pointee (subkinding Value <: Pointee)
>     let c = r(vp)                    // E0828 at the call, as in P1 (r's T has kind Value)
> }
> ```
> Rules: a Pointee-kinded T may appear only directly under Ptr, in the signature and in the body. The body treats `Ptr[T]` exactly as it treats `Ptr[Void]` (deref/write/offset/alloc are rejected; is_null/addr/==/passing to C are allowed). A Pointee T may be passed on only to another Pointee parameter. All of this is judged at the definition. No per-instance entry. Q2 and Q3 answers are the same as in P1. The E0825 location for a deref through a Pointee T is the body line, once, whatever the instances are.
> Tradeoffs: sound and compositional (kinds are part of the signature, so a body edit can never change a caller's verdict). Cost: a new kind of bound that REMOVES a capability, where every other bound adds one. That is a new concept for users and for the trait-bound rules (§3.6 must say that Pointee is not a trait and has no impls). It is worth it only if real code needs generic void* plumbing. I have seen no such code in lib/ or in the tickets. Defer it.
>
> === P3 (REJECT): allow T := Void when the instance does not misuse it (a new per-instance entry, or kind inferred from the body) ===
> Under a signature-only test ("T appears only under Ptr in the signature, so Void is fine"), the type system is UNSOUND unless the body is judged per instance too:
> ```blink
> fn f[T](p: Ptr[T]) -> Bool { let x = p.deref()  true }   // signature mentions T only under Ptr
> // f(vp): with a signature-only test it is accepted, and the body reads a Void (today's gen1 v2.bl behavior)
> ```
> To close the hole, either (a) every instance is judged: E0825/E0828 are added to the closed list, with a transitive note chain through every generic call. That is the C++ template / Zig `comptime` model, where a callee's body is part of its interface. Or (b) the kind of T is inferred from the body. Both make a caller's verdict depend on the callee's BODY, so a library body edit breaks downstream callers with no signature change. That breaks the decided "typed once, at its definition", and it breaks parametricity in the sense the panel made normative. Signature-level kinds (P1/P2) give the same expressive power with modular checking.
>
> Cross-language:
> - Rust: `T: ?Sized` is P2 exactly. `*const T` accepts an unsized T only when the parameter opts out of `Sized`, and the body may not move a T by value. Rust has no void; `c_void` is an ordinary enum, so the problem does not occur.
> - Haskell/GHC: `Ptr ()` stands for void*. The pointee is a value kind, so the problem never comes up. Kinds are checked at the definition.
> - C++: `T*` with T = void works until the template body says `*p` or `sizeof(T)`. Then the error appears at instantiation, deep inside the body. That is P3, and it is the known failure mode.
> - Zig: `*anyopaque` with a comptime T gives errors per instance. The same as P3.
>
> Summary of my position: Q0: change the text only to name the built-in exception (`null_ptr` accepts Void; `alloc_ptr`/`scope.alloc*` do not) and to cover type parameters of types (Box[Void]). Q1: illegal (E0828). Q2: E0828 at the call, never E0825 through a T. Q3: no difference in code or location; the inferred case gets a note naming the argument that fixed T := Void. Also file bugs: alloc_ptr[Void]() compiles (a1.bl), Box[Void] compiles (a2.bl), is_null_any(vp) compiles (v1/v3).

- **DevOps:**

> DevOps seat, Phase A: T := Void under Ptr. I recommend Proposal 1 (signature rule at the call, plus one new per-instance entry). Proposal 2 (keep 6cc5598b) is my second choice. I reject Proposal 3 (per-instance rule only).
>
> Probe note: gen1 at 6cc5598b does not report E0828 anywhere yet. `let o: Option[Void] = None` and `scope.take(vp)` with `vp: Ptr[Void]` both pass `blink check` (devops/t3.bl). So no diagnostic text exists to measure yet. The error texts below are what I want to see.
>
> == Proposal 1 (recommended): judge the signature at the call, and the body for each instance ==
>
> Rule A, at the call, signature only. `T := Void` is legal when every place `T` appears in the callee's signature is directly under `Ptr` (params, return, closure types in the signature). Otherwise the call gets E0828. A written `[Void]` and an inferred one get the same verdict and the same code.
>
> Rule B, a new entry 2 on the closed per-instance list in §3.6. In an instance where `T := Void`:
> - a `.deref()` or `.write(v)` through `Ptr[T]` is E0825;
> - a generic call inside the body that fails Rule A is E0828.
> The report uses the existing per-instance format: primary label at the first concrete call, one note for each generic call in between, one note at the line that holds the rule.
>
> ```blink
> @trusted(audit: "RAW-1")
> fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }
> @trusted(audit: "RAW-1")
> fn r[T](p: Ptr[T]) -> T { p.deref() }
> @trusted(audit: "RAW-1")
> fn peek[T](p: Ptr[T]) { let _x = p.deref() }
> @trusted(audit: "RAW-1")
> fn copy_cell[T](dst: Ptr[T], src: Ptr[T]) { dst.write(src.deref()) }
> @trusted(audit: "RAW-1")
> fn wrap[T](p: Ptr[T]) { peek(p) }
>
> @trusted(audit: "RAW-1")
> fn main() {
>     let vp: Ptr[Void] = null_ptr[Void]()
>     io.println("{is_null_any(vp)}")   // ok, prints "true"
>     io.println("{is_null_any[Void](vp)}") // ok, prints "true"
>     with ffi.scope() as scope {
>         let q = scope.take(vp)        // ok: take[T](self, ptr: Ptr[T]) -> Ptr[T]
>     }
>     r(vp)                             // E0828 at this call (Rule A): `T` is the return type
>     r[Void](vp)                       // E0828, same text minus the "inferred" note
>     peek(vp)                          // E0825 at this call (Rule B), note at `p.deref()` in peek
>     copy_cell(vp, vp)                 // E0825 at this call, note at `src.deref()`
>     wrap(vp)                          // E0825 at this call, note at `peek(p)` in wrap, note at `p.deref()` in peek
> }
> ```
>
> Diagnostic text I want:
> ```
> error[E0828]: `T` cannot be `Void` in this call to `r`
>   --> main.bl:17:5
>    |
> 17 |     r(vp)
>    |       ^^ `T := Void` is inferred from `vp: Ptr[Void]`
>    |
> note: `T` is the return type of `r`, and `Void` has no value
>   --> main.bl:4:26
>    |
>  4 | fn r[T](p: Ptr[T]) -> T { p.deref() }
>    |                       ^
>   help: if the C memory holds bytes, give the pointer a real pointee: `Ptr[U8]`
> ```
> ```
> error[E0825]: `peek` reads a value through `Ptr[T]`, and here `T` is `Void`
>   --> main.bl:19:5
>    |
> 19 |     peek(vp)
>    |     ^^^^^^^^ `T := Void` is inferred from `vp: Ptr[Void]`
> note: the read is here
>   --> main.bl:6:34
>    |
>  6 | fn peek[T](p: Ptr[T]) { let _x = p.deref() }
>    |                                  ^^^^^^^^^
>   help: `Void` has no value to read; give the pointer a real pointee such as `Ptr[U8]`
> ```
>
> Why the per-instance surface stays closed: inside a body, a value of type `T` can come only from (a) a param or return of type `T`, which Rule A blocks; (b) `.deref()` on a `Ptr[T]`, which Rule B blocks; (c) a generic call that returns `T`, which Rule A blocks again at that inner call (Rule B); or (d) a static method from a bound. `Void` implements no trait, so the bound check rejects (d) at the call. Precedence follows "one report for each type": for `[T: Display]` with `T := Void`, the report is E0828, not a second "Void does not implement Display" error.
>
> Answers: Q0 yes. Q1 is_null_any(vp) is legal. Q2 r(vp) is E0828 at the call, with a note at `-> T`. A body that only derefs (peek, copy_cell) is E0825 at the first concrete call, with a note chain. Q3: the verdict and code are the same for written and inferred. The inferred form adds the label "`T := Void` is inferred from `vp: Ptr[Void]`", because a user who never wrote `Void` as a type argument needs to see where it came from.
>
> Tradeoffs (tooling view):
> + Most errors show up at the call from signatures alone. The LSP can flag them while the user types, and hover can show "`T` accepts `Void`", computed from the signature.
> + E0825 keeps one meaning: a read or store through a Void pointer. It is the code the user already knows from writing `vp.deref()`.
> + Real FFI code works: `scope.take(vp)`, null checks, pointer pass-through helpers.
> - The list grows by one entry. Rule B errors are post-instantiation, so the author of a library generic gets no warning from its own signature that `peek(vp)` will fail downstream. The note chain limits the damage, and E0810 already uses the same machinery, so there is no new mechanism.
> - `blink check` must walk instances for Rule B. It already does this for E0810.
> - The help text for the inferred case has to point at the argument, not the signature. Otherwise the user hunts for a `Void` they never wrote.
>
> == Proposal 2 (fallback): keep 6cc5598b as written ==
>
> Any `T := Void` is E0828 at the call. `is_null_any(vp)` is an error, and so are `scope.take(vp)` and every generic `Ptr[T]` helper called with a `void*`.
>
> + One rule and one location, all signature-free. The best possible LSP surface, and the list stays at one entry.
> - This is a false positive on correct code, and the fix is to copy the helper as a non-generic `Ptr[Void]` function. In my experience users hit this, read "E0828: Void outside Ptr", look at `is_null_any(vp)`, see `Void` inside `Ptr`, and file a bug. If we keep it, the message must name the inference ("`T := Void` is inferred from `vp`; a type parameter can never be `Void`"), and the help must offer the non-generic copy.
>
> == Proposal 3 (reject): per-instance only, no signature rule ==
>
> `r(vp)` would get E0825 through the body's `.deref()`. But `fn mk[T](p: Ptr[T]) -> T { panic("x") }` has no read, so a return of type `Void` would need a separate E0828 per-instance entry anyway. The user would also get a body-deep error for a fact the signature already states. That is the C++ template error experience. The signature rule in Proposal 1 is cheaper and points at the right line.
>
> Cross-language: Rust has the same split. `fn f<T: ?Sized>(p: *const T)` is the signature opt-in, and `c_void` is a sized enum so `*const c_void` passes through generics freely. Reads through `*const c_void` type-check and are UB at runtime. Blink can do better than Rust here with Rule B's compile-time E0825. Go's `unsafe.Pointer` is not generic, so Go has no answer. I do not propose a Rust-style `?Sized` marker bound: it would add a new bound kind for one FFI corner, and Rule A derives the same fact from the signature with no new syntax.

- **AI/ML:**

> AI/ML seat, Phase A: keep the interim ruling (Proposal 1). Proposals 2 and 3 are listed so the panel can reject them on the record.
>
> ## Proposal 1 (my pick): T := Void is E0828 at the call, written or inferred
>
> Answers: Q0, change nothing in the rule; only the diagnostic text gets better (below). Q1: `is_null_any(vp)` is E0828. Q2: does not arise; the body never has T := Void, so E0825 stays a fact about a written `Ptr[Void]` only. Q3: no difference; both are E0828 at the call. Only the label text differs.
>
> ```blink
> fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }   // ok
> fn r[T](p: Ptr[T]) -> T { p.deref() }                  // ok: T is never Void
> fn first[T](xs: List[T]) -> Option[T] { xs.get(0) }    // ok
>
> fn use_it(vp: Ptr[Void], ps: List[Ptr[Void]]) {
>     is_null_any(vp)      // E0828 at `vp`: T := Void, inferred from `vp: Ptr[Void]`
>                          //   help: call `vp.is_null()` directly, or write a fn that takes `Ptr[Void]`
>     is_null_any[Void](vp) // E0828 at `Void`: `Void` as the argument of `T`
>     r(vp)                // E0828 at `vp`: T := Void, inferred   (E0825 never fires here)
>     r[Void](vp)          // E0828 at `Void`
>     vp.is_null()         // ok: true
>     vp.deref()           // E0825 (written Ptr[Void], unchanged)
>     first(ps)            // ok: T := Ptr[Void]; Void is directly under Ptr
> }
> ```
>
> Diagnostic requirement for the inferred case: the primary label sits on the argument that drove the inference and names it: "T := Void, inferred from `vp: Ptr[Void]`". The text "Void" may not appear anywhere at the call site, so a label that says only "Void is not a generic argument" sends a model (or a person) hunting. The help names the one fix that always works: a non-generic fn over `Ptr[Void]`, or the method itself when the generic body only calls one.
>
> Tradeoffs from my seat:
> - Fewest decision points. The rule fits in one line: "Void goes only directly under Ptr; a type parameter is never Void." No per-body analysis, no reading the callee's body to predict whether a call compiles. A model can decide legality from the call site and the signature alone, which is all it sees when it generates the call.
> - Errors are local and early. The error sits at the call the model just wrote, with code E0828, which it already knows from every other Void misuse. No note chain into a body that may be in another module. Proposal 2 makes the error point into code the generator did not write.
> - Narrow real cost. `List[Ptr[Void]]`, `Option[Ptr[Void]]`, `Map[Str, Ptr[Void]]` all keep working, because there T := Ptr[Void]. Only a generic over the *pointee* blocks, and the Void-safe operations a generic pointee helper would use (`.is_null()`, `.addr()`) are already methods. Measured spec: no `Ptr` cast exists, so the workaround is one extra non-generic fn. That is a small, mechanical, well-labeled fix: the kind models get right on the first retry.
> - Training-data health: code in the wild never shows `T := Void`, so a model never learns a pattern that compiles for one generic and fails for the next.
> - Cost: a generic pointer-utility library (pointer arithmetic over `Ptr[T]`, say) needs a Void twin. Pre-1.0 we can revisit if real code shows the twin is common; adding permission later is non-breaking, taking it away is breaking.
>
> ## Proposal 2 (reject): allow T := Void; E0825 joins the closed per-instance list
>
> ```blink
> fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }
> fn r[T](p: Ptr[T]) -> T { p.deref() }
> fn use_it(vp: Ptr[Void]) {
>     is_null_any(vp)   // ok: prints true
>     r(vp)             // E0825 at `vp` (first concrete call)
>                       //   note: body line `p.deref()` reads a Void
> }
> ```
> Also needs a rule for `-> T` with T := Void (a Void return type, E0828 per instance?), and for `let x: T` in the body. So it adds two entries, not one.
> Tradeoffs: more programs compile, but whether a call compiles now depends on the callee's body, not its signature. That breaks "read the signature, write the call", which is the main thing that makes generics easy to generate. A library author can change a body (add one `.deref()`) and break callers with no signature change: a silent API break that neither a model nor a reviewer sees in a diff of signatures. Two error codes for one mistake at the call, depending on body contents.
>
> ## Proposal 3 (reject): signature gate
>
> T := Void is legal when T appears in the signature only directly under `Ptr`; E0828 otherwise.
> ```blink
> fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }
> fn r[T](p: Ptr[T]) -> T { p.deref() }
> is_null_any(vp)   // ok
> r(vp)             // E0828: T appears as the return type
> fn peek[T](p: Ptr[T]) -> Bool { let _x = p.deref()  true }
> peek(vp)          // ??? signature passes the gate, body reads a Void
> ```
> It looks clean but leaks: `peek` still needs the per-instance E0825 of Proposal 2, so it has the costs of both. A gate without a body check is unsound; with one it is Proposal 2 plus an extra rule to learn.
>
> ## Cross-language note
> Rust reaches the same shape by a different road: `c_void` is an ordinary type with no constructor, so `fn r<T>(p: *const T) -> T` with T = c_void is a type error at the call (c_void is not Copy / is uninhabited for reads), and pointee-generic helpers in practice cast to `*const u8` first. C++ templates do Proposal 2 (instantiation-time errors deep in the template body), and template error messages are the canonical example of what LLMs and humans both handle worst. Zig's `anyopaque` is accepted under pointers only and comptime-errors per instance, same cost as C++. Proposal 1 is the Rust/Go-style "the signature is the contract" choice, which is also what the already-decided parametricity rule implies.

- **Minimalism:**

> Min seat, Phase A: keep 6cc5598b exactly. Q0 = no change. Q1 = no. Q2 = moot. Q3 = no difference.
>
> PROPOSAL A (my pick): `T := Void` is E0828 at the call, written or inferred. Add nothing to the closed per-instance list.
>
> ```blink
> @trusted(audit: "RAW-1")
> fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }   // ok: the definition is fine
>
> @trusted(audit: "RAW-1")
> fn r[T](p: Ptr[T]) -> T { p.deref() }                  // ok: `T` is never `Void`, so no E0825 here
>
> @trusted(audit: "RAW-1")
> fn use_it(vp: Ptr[Void]) {
>     is_null_any(vp)          // E0828 at the call: `T := Void` is inferred
>     is_null_any[Void](vp)    // E0828 at the call: `Void` as the argument of `T`
>     r(vp)                    // E0828 at the call (same report, same code, same place)
>     r[Void](vp)              // E0828 at the call
>     vp.is_null()             // ok: prints nothing, returns true for null_ptr[Void]()
>     io.println("{vp.addr()}")  // ok: prints 0
> }
> ```
> Fix for the user: call the method on the `Ptr[Void]` directly, or write the helper with a `Ptr[Void]` parameter. The E0828 help can say both.
>
> Why, from the subtraction lens:
> 1. No demand. `Ptr[T]` lives only in `@ffi`/`@trusted` code (E0811). Every operation that is legal on `Ptr[Void]` (`.is_null()`, `.addr()`, passing to C) is already a method or a call you make on the value itself. A generic wrapper around `.is_null()` adds nothing. I could not find a generic helper that needs `void*` and cannot be written as a non-generic `Ptr[Void]` fn.
> 2. One rule, no exceptions. §9.1.1 today: "`Void` is legal only directly under `Ptr`." A type parameter is a generic argument outside `Ptr`. A reader, an LLM, and the checker all apply one sentence. No signature scan, no "where does `T` occur" analysis.
> 3. Allowing it is not one change, it is three: (a) a rule that the binding is legal only if every `T` in the instance's signature sits directly under `Ptr` (else `r(vp)` returns `Void`, which is E0828 anyway, so you still need E0828 at the call for some shapes and not others: Q3 gets complicated fast); (b) a second entry on the closed per-instance list (E0825 for `.deref()`/`.write()` on `Ptr[T]`), with its note chain; (c) a standing tax on every future `Ptr` method: each must declare its `Void` behavior and whether it is a per-instance rule. The list was closed on purpose; this would be the first reopen, for a case with no user.
> 4. It keeps "a generic body is typed once" honest. Today `.deref()` on `Ptr[T]` in a body is fully judged at the definition. A `Void` binding turns it into an instance-time judgment: C++ template-instantiation errors, the exact thing the closed list guards against.
> 5. Pre-1.0: if a real need shows up, adding the binding later is a non-breaking relaxation (errors become ok). Removing it later would be a breaking change. Start strict.
>
> Measured: today gen1 accepts `is_null_any(vp)` and runs `r(vp)` with no error (v1/v2). That is a compiler bug against the 6cc5598b text, not evidence for the feature. Fix the compiler to emit E0828; do not change the spec to match the bug.
>
> PROPOSAL B (fallback only; I vote against it): `T := Void` is legal at a call when every `T` in the callee's signature sits directly under `Ptr`; otherwise E0828 at the call. `.deref()`/`.write()` on a `Ptr[T]` whose instance has `T := Void` becomes per-instance list entry 2, E0825, primary location at the first concrete call, note chain to the body line. Written and inferred behave the same.
> ```blink
> is_null_any(vp)      // ok: prints true
> r(vp)                // E0828 at the call: the return type would be `Void`
> fn peek[T](p: Ptr[T]) -> Bool { let _x = p.deref()
>     true }
> peek(vp)             // E0825 at the call, note at `p.deref()` in `peek`
> ```
> Cost: as in point 3 above. If the panel goes this way, B is the smallest form: no new syntax, no new code, one list entry. Reject any variant that adds a marker such as Rust's `?Sized`.
>
> Cross-language: Rust gets the same thing with an implicit `Sized` bound plus `?Sized` opt-out: a whole feature to serve this edge, and a known learning wall. Go generics cannot name `unsafe.Pointer` pointee types at all and nobody misses it. C++ instantiates `T = void` and fails deep in the template: the warning case. Zig has `anyopaque` and also does not let it stand in for a value type in generic code.
>
> Vote intent: A.

#### Phase B — Debate highlights

Round 1 and final positions, excerpted with attribution.

- **Systems** (moved from S to K in round 1):

> I am changing my position: K is now my first choice, S my second, and I reject M.

> PLT's kinding framing (V5). Under S, a caller's verdict depends on the callee's body. E0810 is not a real precedent: every type that E0810 rejects also fails in the signature (for example `Ptr[Str]` is bad wherever it is written). Under S, the same signature `fn f[T](p: Ptr[T])` accepts Void or rejects it depending on whether the body has a `.deref()`. That is the C++ failure mode, and I said in Phase A that I distrust it.

- **Web/Scripting** (new fact, round 1):

> sections/07 lines 2537 and 2675, the canonical `open_database` example: [...] Under K as written, that line is E0828. This is the first FFI program most users copy. So two of the five built-in pointer generics, `null_ptr[T]` and `scope.take[T]`, must accept `T := Void`, and both have the same shape: `T` appears only directly under `Ptr` and the body never needs a size.

- **PLT** (round 1):

> One concession first: the S seats are right that E0810 already makes a caller's verdict depend on a body that writes `Ptr[T]`. So "typed once" already has one decided hole, and S widens it; S does not create it. With Rule B in the general form, S is SOUND [...] My objection is now about modularity and reversibility, not soundness

> K -> S (or K -> M) later is non-breaking: it only accepts more programs. S -> K is breaking.

- **PLT** (final, on `scope.take`):

> "A scope never owns a `Ptr[Void]`" is wrong, because scope TAGS are inferred by derivation, not by allocation. §9.1.1 Scope tags, table row at sections/07 line 2718: `p.deref()` that gives a pointer-bearing value carries "the tag of `p`". Line 2731: a tagged value that leaves its block is E0601, and "`s.take(p)` is the way out".

> I drop my "under S, Box[Void] is legal when every field is Ptr[T]". I agree with Web, Sys, Min and AI/ML: `Box[Void]` is E0828 at `Void` under every option.

- **Minimalism** (final, withdrew its round 1 claim):

> One change: I was wrong about `scope.take`. First choice stays K.

- **Systems** (final):

> The K allow list is now `Ptr[_]`, `null_ptr[T]` and `scope.take[T]`. The test for a list entry: the built-in needs no size and no value of `T`.

- **DevOps** (moved from S to K in the final positions):

> AI/ML and Sys showed that E0810 is not a precedent for S. `Ptr` alone fixes the set of types E0810 accepts, so no edit to a function body changes which callers fail. Under S, adding one `.deref()` to a library body turns a caller's line red with no change to any signature.

> Wording requirements (writer notes; I need them for my K vote):
> - An E0828 on a type parameter never says "outside `Ptr`".
> - The primary label names the argument that fixed `T := Void`.
> - The help offers the method call or a non-generic `Ptr[Void]` fn.

- **AI/ML** (round 1):

> Under K, a call compiles or fails based on the callee's signature alone, and nothing else in the design gives that. A model that writes a call against a library sees `blink query --fn`, docs or a signature, not the callee's body (or its callees' bodies).

#### Phase C — Final vote

Q1 6-0 for K, Q2 6-0 for A (`scope.take(vp)` legal), Q3 6-0 for A (`Box[Void]` is E0828). Each ballot, verbatim:

- **Systems:**

> Sys seat ballot.
>
> Q1. Vote: K.
> Reasoning: K and S give identical machine code for every program both accept. The only extra programs S admits, such as `is_null_any(vp)`, have a zero-cost non-generic form (`vp.is_null()` or a `Ptr[Void]` parameter), so S buys nothing at the hardware level. In exchange, S makes a caller's verdict depend on the callee's body: the C++ instantiation failure mode, and a per-instance rule that mono must carry. K is checked once from the signature, never lets codegen see a `*(void*)p` or a `sizeof(void)`, and can be relaxed to S or M later without breaking anyone.
> Concern: FFI authors who write generic pointer helpers will hit E0828 and write a duplicate `Ptr[Void]` copy of the fn; if that turns up often in lib/ or in user code, it is the signal to reopen with M.
>
> Q2. Vote: A.
> Reasoning: `take` only takes the pointer off the scope's cleanup list. It needs neither `sizeof(T)` nor a value of `T`, and it compiles to the same pointer move for `void*`. The spec's own sqlite pattern (§9.1.1 lines 2537 and 2675) needs it. Rule for an entry on the allow list: the built-in needs no size and no value of `T`.
> Concern: the closed allow list can grow by precedent without that test being written down; the spec should state the test next to the list.
>
> Q3. Vote: A.
> Reasoning: one rule for type parameters of fns and of types keeps layout simple. A `Box[T]` never has to be laid out with a `Void` member, and the check needs no walk over fields. §9.1.1 already says this; gen1 only fails to enforce it.
> Concern: gen1 accepts `Box[Void]` today (PLT a2.bl), so the enforcement fix will break code that compiles now; it needs a CHANGELOG Breaking Changes line.

- **Web/Scripting:**

> Web seat, Phase C ballot.
>
> Q1. Vote: K.
> Reasoning: I argued for S mainly because K broke the flagship sqlite `scope.take` pattern. Q2-A fixes that, so the case for S is now only user helpers like `adopt`/`must`, which need a 4-line `Ptr[Void]` twin. For a scripting developer, an error that points into a library body and depends on what that body does is harder to follow than one at their own call that names the argument. K→S later is a non-breaking relaxation, so starting with K costs little. I hold this vote on the condition that the writer notes are met: no "outside `Ptr`" text, name the argument that fixed `T := Void`, and offer the method call or the `Ptr[Void]` fn in the help.
> Concern: users will see that `scope.take` accepts their `void*` but their own wrapper with the same signature does not. If real FFI code shows that twin helpers are common, we must reopen this with S rather than grow the built-in list.
>
> Q2. Vote: A.
> Reasoning: The tag rules give `db_ptr.deref()` the scope's tag, and `s.take(p)` is the only way out of E0601. A `take` that rejects Void makes it impossible to wrap any C API that returns a handle through an out-parameter. That is the most common FFI shape, and it is the spec's own example.
> Concern: the accept-Void list (`Ptr[_]`, `null_ptr`, `scope.take`) must be published in the `Ptr`/`FfiScope` ops tables, or users and the LSP can't predict it.
>
> Q3. Vote: A.
> Reasoning: One sentence covers both: "a type parameter cannot be `Void`". `Box[Void]` does nothing that a `Ptr[Void]` field can't, and the type argument is written where the user sees it, so the error is plain.
> Concern: none for users. gen1 accepts `Box[Void]` today, so the bug fix must cover type declarations too, not only fn calls.

- **PLT:**

> PLT seat, Phase C ballot.
>
> Q1. Vote: K.
> Reasoning: Under K a call's verdict depends only on the callee's signature, so a generic body is typed once at its definition and nothing is added to the per-instance list. Inference stays simple: Void is never a solution for a user type parameter, so solving `Ptr[?T] = Ptr[Void]` is a kind error at that site, not a deferred obligation. S is sound in its general form, but it makes the most common body operations (deref/write) able to break far-away callers with no change to the signature. K -> S or K -> M later only accepts more programs; the reverse breaks code.
> Concern: users meet E0828 on harmless helpers such as `is_null_any(vp)`. If the message and help are weak, they read it as a compiler bug and copy helpers into a non-generic form by hand.
>
> Q2. Vote: A.
> Reasoning: The scope tag follows derivation (line 2718: a deref that gives a pointer carries the tag of `p`), so a `Ptr[Void]` read out of a scoped `void**` cell is tagged, and `take` is the only legal exit (line 2731). Without A, no `void*` out-param handle can leave its scope. `take` neither reads, writes nor sizes a T, so this entry states the built-in's semantics, not an exception to a user rule.
> Concern: the closed accept-Void list (`Ptr[_]`, `null_ptr`, `scope.take`) can grow by habit with each new built-in. Each later entry must show it needs no value and no size of T.
>
> Q3. Vote: A.
> Reasoning: One sentence, "a type parameter cannot be `Void`", covers fns and types, and it matches §9.1.1 as written. A type has no body to defer to, and a `Ptr[Void]` field gives the same thing with no new rule.
> Concern: gen1 accepts `Box[Void]` today (a2.bl), so the enforcement must check type arguments in every position (annotations, literals, impl targets, nested generics). Otherwise the rule exists on paper only.

- **DevOps:**

> DevOps seat, Phase C ballot: Q1 K, Q2 A, Q3 A.
>
> Q1. Vote: K
> Reasoning: Under K, the callee's signature alone decides whether a call compiles. The LSP, `blink query --fn` and hover can show the verdict without walking instances. The error sits at the line the user just wrote, and the help gives a one-line fix. Under S, the best error is a chain of notes into a body someone else wrote, and a body edit can break a caller with no change to any signature. Once the message stops saying "outside `Ptr`" and names the argument that gave `T := Void`, K no longer rejects code with a false reason. It is a deliberate rule, and it says so.
> Concern: Writers could ship the E0828 text with only the generic "Void outside Ptr" wording and no inferred-from label. If so, the first FFI user who writes a generic `must[T]` null-check helper hits a message they cannot act on.
>
> Q2. Vote: A
> Reasoning: The spec's own sqlite example calls `scope.take(raw_db)` on a `Ptr[Void]` that C wrote. Option B makes the first FFI program users copy fail with E0828. `take` moves only the pointer and needs no size and no value, the same as `null_ptr`. The allow list must appear as a column in the `Ptr` ops table so the docs and the LSP show it.
> Concern: The closed built-in list could grow quietly with each new pointer built-in, unless the ops table forces a deliberate "accepts `Void`" yes/no on every new row.
>
> Q3. Vote: A
> Reasoning: Type parameters of fns and of types follow one rule and one message, and the error sits at `Void` in `Box[Void]`, where the user wrote it. Option B only made sense under S, and it would add a second field-scan rule that no tool can explain in one line.
> Concern: gen1 accepts `Box[Void]` and `Option[Void]` today. If the enforcement chore slips, users write code that compiles now and breaks at the fix.

- **AI/ML:**

> AI/ML seat, Phase C ballot.
>
> Q1: K
> Reasoning: Under K the callee's signature alone decides if a call compiles. A model generating a call sees only that signature (docs, `blink query --fn`), never the callee's body or its callees' bodies. One sentence covers it: "a type parameter cannot be `Void`", with a fixed three-name built-in list next to it. The one fix (a 4-line `Ptr[Void]` twin, or the method call) is mechanical, and the help text names it. K also leaves S or M open as a later non-breaking relaxation. Taking S back later would break code.
> Concern: The E0828 text on an inferred `T := Void` must name the argument and drop "outside `Ptr`". If the writer misses that, users read a correct-looking helper as wrongly rejected, and models loop on a message that does not tell them the fix.
>
> Q2: A
> Reasoning: Line 2718 gives `db_ptr.deref()` the scope's tag. So the canonical sqlite/libpq out-param pattern makes a scope-tagged `Ptr[Void]` that can leave the `with` block only through `scope.take`. B makes the first FFI program users copy fail with no fix. `take` moves only the pointer and needs no size or value of `T`, so it belongs on the same closed list as `null_ptr[T]`.
> Concern: The writer must put the accept-Void list (`Ptr[_]`, `null_ptr[T]`, `scope.take[T]`) in the §9.1.1 ops table itself, as one visible list. A list spread across prose sentences gets learned wrong.
>
> Q3: A
> Reasoning: One rule for type parameters of fns and of types, with nothing new to learn. `Box[Void]` with a `Ptr[T]` field gains nothing a `Ptr[Void]` field does not give.
> Concern: A user may wrap a `void*` handle in a generic `Handle[T]` and must then write a non-generic handle type. The E0828 help at `Box[Void]` should say so.

- **Minimalism:**

> Min seat, Phase C ballot.
>
> Q1. Vote: K.
> Reasoning: Nobody showed a program that needs a generic `void*` parameter; every example reduces to a method call on the pointer or a non-generic `Ptr[Void]` fn. K keeps one rule, judged on the signature only, and adds nothing to the closed §3.6 list. S adds a second per-instance entry and makes a caller's verdict depend on the callee's body. M adds a bound kind that removes a capability, for zero known users. K leaves both open as later non-breaking relaxations; the reverse would break programs.
> Concern: users who wrap FFI handles in their own generic helpers (Web's `adopt`) hit E0828 and copy the helper once per pointee type, and that duplication grows quietly until someone reopens this.
>
> Q2. Vote: A.
> Reasoning: The spec's main sqlite example needs `scope.take(raw_db)` on a `Ptr[Void]`, and E0601 scope tags make `take` the only exit. A two-name entry in the closed built-in table the language owns costs less than any general rule, and `take` needs no size and no value. I withdrew B in my final position.
> Concern: the built-in allow list becomes the place where every later "just one more" exception lands. Each new name must be a panel decision, not an implementation convenience.
>
> Q3. Vote: A.
> Reasoning: §9.1.1 already says it, and "a type parameter cannot be `Void`" covers fns and types in one sentence. A field-scan rule for types would be S's Rule A again, applied to a second construct.
> Concern: an `@ffi.struct`-style wrapper `type Handle[T] { p: Ptr[T] }` cannot be instantiated over `void*`, so authors write a separate non-generic `Ptr[Void]` handle type. That is the intended result, but it will produce a FAQ entry.

### Final Spec

```blink
type Box[T] {
    p: Ptr[T]
}

@trusted(audit: "RAW-1")
fn is_null_any[T](p: Ptr[T]) -> Bool { p.is_null() }

@trusted(audit: "RAW-1")
fn use_it(vp: Ptr[Void]) {
    is_null_any(vp)                     // E0828 at `vp`: `T := Void` is inferred from `vp`
    is_null_any[Void](vp)               // E0828 at `Void`
    vp.is_null()                        // ok
    let b: Box[Void] = Box { p: vp }    // E0828 at `Void`
    let n = null_ptr[Void]()            // ok: built-in, accepts `Void`
    let m = alloc_ptr[Void]()           // E0828 at `Void`: needs `sizeof(T)`
    with ffi.scope() as scope {
        let cell = scope.alloc[Ptr[Void]]()   // ok: a `void**` cell
        let h = scope.take(cell.deref())      // ok: built-in, accepts `Void`
    }
}
```

- A type parameter of a fn or a type cannot be `Void`, written or inferred. E0828 sits where `T := Void` is set. The signature decides; the body is never read.
- Only built-in operations accept `Void`. The *`T` may be `Void`* column of the §9.1.1 `Ptr` and `FfiScope` tables is the full list. The test for "yes": the operation needs no size and no value of `T`. The list is closed.
- `alloc_ptr[Void]`, `scope.alloc[Void]` and `scope.alloc_n[Void]` are E0828, not E0825. E0825 keeps one meaning: a read or a store through a `Ptr[Void]`.
- `.offset(i)` on a `Ptr[Void]` is E0838.
- The E0828 message never says "outside `Ptr`" for a `T` under `Ptr`. It names the argument that set `T := Void`, and the help offers the method on the pointer, a fn written for `Ptr[Void]`, or (for a type) a handle type with a `Ptr[Void]` field and no type parameter.
- Later: if duplicate `Ptr[Void]` helpers turn out to be common in real FFI code, reopen with S or M. Both are non-breaking relaxations of K.
