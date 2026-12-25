# One resolution record per node

## Context

The design panel chose an annotated AST by a 5-0 vote (DECISIONS.md):
typecheck decorates nodes with resolution results, and codegen reads the
decorations. Today the decorations exist, but they are eighteen tables (see
[Inventory](#inventory)) with different keys and value types.
Some readers decide the same fact again by spelling, by name, or by a second
solver. A record that stops this must meet three requests:

- **Callee kind.** Typecheck writes, for each call and name, the callee kind and
  the declaration or the built-in. Lowering switches on this record.
  Typecheck, the arity check and lowering read one built-in method table. An
  entry with no lowering then fails a gate. The user does not get an internal
  error.
- **Name meaning.** After the name pass, each name node has a declaration, a local
  binder, a built-in role, or an error that typecheck already reported. One
  verifier enforces this. Declaration ids are the keys, not spellings. The
  receiver role of `a.f(..)` is decided once, in the name pass, and codegen
  reads it.
- **Binder tids.** A table keyed by call or reference node holds the binder tids
  in binder order, impl binders included. Typecheck fills it. At
  finalization, each entry resolves or is E0301. Mono substitutes the binds of
  the instance into the entry, and does not solve again. Callee identity
  (a declaration node) goes in the same record.

This note designs one record that serves the three requests. It names each
slot, the writer, the readers, the phase where a verifier asserts that the
record is complete, and
the internal error when a reader finds a slot empty. It also names the current
code that each slot replaces. It changes no code and no spec text. The open
design choices are in [Questions](#questions).

Line numbers are at commit fc83d455.

## The record

The record has five slots. A node gets only the slots that apply to its kind
(see [Which nodes have a record](#which-nodes-have-a-record)).

| Slot | Holds | Written in | Readable from |
|---|---|---|---|
| `decl` | a declaration node, a local binder node, or a built-in (a constructor, an intrinsic form, or a method-table row) | name pass, then inference for method calls | end of the name pass for names; end of inference for method calls |
| `role` | the receiver role of `obj` in `obj.f(..)` and `obj.f` | name pass | end of the name pass |
| `kind` | the callee kind of a call or a value reference | inference | end of inference (before the flush) |
| `binds` | binder tids in binder order: fn binders, then impl binders | inference | after the finalization flush |
| `self_target` | the target tid that `Self` names at this node | name pass | end of the name pass |

### Slot `decl`: what the name means

**Holds.** One of:

- a declaration node (fn, let, type, variant, trait, effect, method, op),
- a local binder node (a parameter, a `let`, a pattern binder, a closure
  parameter),
- a built-in, as a value that names its table: a constructor (`Map`, `Some`,
  `Err`, ...), an intrinsic form (`old`, `trace.log`, ...), or a row of the
  built-in method table. It is for a name or a method that no source
  declaration answers, such as `xs.len()` on a `List` or `io.println(..)`.

For a read of a leaf of a module-level destructuring `let`, the declaration is
the leaf pattern node, and lowering does not build that read yet. This is also
true for a `module.name` field access, so the declaration of a field access can
be a leaf.

An error that typecheck already reported is a fourth state. It is not an empty
slot. Readers do not see it, because lowering does not run on a program with
errors.

**Writer.** The name pass (`resolve_names`, `src/typecheck.bl:32019`) for
identifiers, qualified paths and static calls. Inference for method calls on
a value, because the receiver type decides the method.

**Readers.**

- mono: `discover_call` and `discover_module_call` find the callee by this
  slot, and not by name.
- lowering: `lower_ident` (`src/cg_expr.bl:579`), `lower_fn_value`
  (`src/cg_call.bl:2159`), and the call lowering.
- the effect walkers, through `tc_call_facts`.
- import use and E1005, which derive their answers from the record.
- tools (`blink query`, go-to-definition).

**Replaces.**

| Today | Site | Readers today |
|---|---|---|
| `tc_call_decl` / `tc_call_decl_node` | `src/typecheck.bl:25888`, `:25892` | typecheck, mono (6), cg_call (4), cg_eff (2), escape (3), mutation_analysis (2) |
| `tc_global_read_decl` / `tc_global_decl_node` | `src/typecheck.bl:26016`, `:26025` | typecheck, cg_expr, cg_stmt, escape, mutation_analysis |
| `tc_module_global_decl` | `src/typecheck.bl` | typecheck, cg_expr |
| `tc_fn_value_decl_node` | `src/typecheck.bl:26048` | typecheck, mono, cg_expr |
| `tc_local_binder` / `tc_ident_binder_node` | `src/typecheck.bl:26074`, `:26078` | typecheck, escape, mutation_analysis |
| `tc_intrinsic_calls` | `src/typecheck.bl:43413` | typecheck, codegen |
| `tc_call_declared_name` (a name, not a node) | `src/typecheck.bl` | mono, cg_call, cg_stmt, escape, mutation_analysis |
| the binder lookup by name in lowering (`x_is_local`, `binder_c_local_name`) | `src/cg_expr.bl:586`, `:592`, `:641`; `src/cg_stmt.bl:189`; `src/cg_eff.bl:597`, `:1629` | lowering |
| the receiver pick in mono for a call through a bound: `own_generic_methods.by_name`, `poly_methods.by_recv` | `src/mono.bl` (`own_generic_method_at`, `own_generic_method_for`) | mono |
| `nr_resolve_qualified_decl`, which returns -1; `nr_note_call_decl` then records nothing and goes on | `src/typecheck.bl:26414`, `:25998` | name pass |

**Empty slot.** A name or call node that reaches mono or lowering with no
`decl` and no reported error. Today a non-local name read shows this as
`CallRecordIncomplete` (`lower_ident` in `src/cg_expr.bl`, I0027), a binder
the statement stage lost as `NameNotBound` (I0004), and a call in mono as a
by-name miss.

### Slot `role`: what the receiver is

**Holds.** One value of the `Receiver` enum that is now in
`src/cg_call.bl:6720`: `Value`, `Namespace`, `Module`, `TypeOwner`,
`TraitOwner`, `EffectHandle`, `BuiltinDefault`. The enum moves to typecheck.

**Writer.** The name pass, at the `obj` of each method call and field read.
The receiver-role work sets the order of the rules. It uses the spec order
and the handle rule. This note defines only the slot, its values and its
writer.

**Readers.** `lower_method_call`, which builds the head by it.
mono (`tc_mc_obj_is_value` has 5 reads in `src/mono.bl`). The effect
walkers.

**Replaces.** Two ordered chains of tests that decide the role, each by
spelling:

- codegen: `cc_receiver_role` (`src/cg_call.bl:6739`). Its order is
  `cc_is_free_name`, `tc_mc_obj_is_value`, `tc_call_user_effect`,
  `tc_call_builtin_default`, `tc_namespace_call_reads_module`,
  `is_builtin_namespace`, `is_import_module_name`, `tc_call_trait_head`,
  `tc_names_a_type`, `tc_names_a_trait`, then `Value`.
- typecheck: the same tests, spread over the name pass and inference.
  `is_builtin_namespace` alone has eleven call sites in
  `src/typecheck.bl` (for example `:22906`, `:27196`, `:30620`, `:31175`,
  `:31401`, `:33860`, `:34069`, `:47523`, `:47582`).

This slot also replaces the tables that the codegen chain reads:
`tc_mc_obj_value_marks` (`src/typecheck.bl:176`, read through
`tc_mc_obj_is_value` `:38389`), `tc_call_user_effect` (`:22691`),
`tc_call_builtin_default` (`:23374`), `tc_namespace_call_reads_module`
(`:22722`), `tc_call_trait_head` (`:29847`), `builtin_heads` and
`trait_heads` in `CallFacts` (`:3673`, `:3679`).

**Empty slot.** A method call or field read whose `obj` reaches lowering with
no role.

### Slot `kind`: what kind of callee

**Holds.** The callee kind, and for a built-in callee the id of its entry in
one built-in table. The `CallReach` enum (`src/typecheck.bl:51629`) is the
nearest thing today: `HandleOp`, `UserOp`, `DefaultOp`, `TraitImpl`,
`TraitBound`, `Fn`, `LetValue`, `Variant`, `Value`, `Builtin`,
`BuiltinMethod`, `Derived`, `BuiltinRecvImpl`, `Poison`, `Unknown`.

The built-in table is the one list of built-in methods and calls: its key is
the receiver kind and the method, and each entry has its typecheck answer, its
arity and its lowering. Typecheck writes the entry id into the record.
Lowering reads the id and does not look at the method string.

**Writer.** Inference. The kind of a method call depends on the receiver
type.

**Readers.**

- lowering: the tests of `lower_method_call` after the role tests
  (`src/cg_call.bl:4100`-`:4142`) and the owner step `cc_impl_owner`.
- the two effect walkers, `tc_check_trace_messages`
  (`src/typecheck.bl:44141`) and `tc_check_effect_rows` (`:52623`), which
  read `tc_call_facts` today (`:44302`, `:44432`, `:51795`), before the
  flush.
- arity checks.

**Replaces.**

- the `(kind, method string)` tests of `lower_method_call`: 93 lines of
  `method == "..."` in `src/cg_call.bl`, `cc_intrinsic_callee` (`:6155`) and
  its per-kind tables, `cc_runtime_method` and `cc_runtime_method_arity`
  (`:4596`, `:4614`), `cc_method_not_built` (`:6530`).
- `is_intrinsic_method` (`src/typecheck.bl:51030`). It must be a superset of
  what lowering builds, and nothing checks that.
- `tc_call_facts` (`src/typecheck.bl:51664`), `tc_call_decl_facts` and
  `tc_call_kind_no_decl`. These compute `CallReach` again at each read, and
  `tc_call_kind_no_decl` reads `static_owners` and `builtin_heads` by
  spelling.
- `tc_call_trait`, `tc_call_bound_trait_args`, `tc_call_reaches_user_trait`,
  `tc_call_reaches_trait_method`, `tc_method_value_trait` (`:29836`), as far
  as they say which kind of callee a call reaches.

**Empty slot.** Today: `CALL_ROW_UNKNOWN` I0025
(`tc_report_call_row_unknown`, `src/typecheck.bl:51784`) in the effect
walkers, and `UnresolvedMethodAtCodegen` I0022 (`src/cg_call.bl:237`, `:244`)
or `cc_method_not_built` in lowering. With the record, a built-in table entry
that has no lowering fails a gate, not a user build.

### Slot `binds`: the binder tids

**Holds.** A list of tids in binder order: the binders of the callee fn, then
the binders of its impl. One list for each generic call, each generic static
call through a type head, each method call through an impl with binders, and
each reference to a generic fn or method as a value. Explicit type arguments
(`f[Int](..)`) fill the same list.

A tid in the list can hold a type parameter of the enclosing declaration
(the I0024 rule allows this). The list is keyed by the node, not by the node
and an instance. Mono gets the list for one instance by substituting the
binds of that instance into it.

**Writer.** Inference, at each call it checks. Today this is
`tc_note_generic_call` (`src/typecheck.bl:4182`) for fn binders,
`tc_calls.static_head_binders` (`:3631`, written at `:19915`) for a static
call through a type head, `tc_calls.impl_bound_binds` (`:3636`) for calls
through an impl with binders, `tc_generic_fn_value_tid` (`:7115`) for fn
values, and `tc_seed_mint_group` (`:42477`) for explicit type arguments.

**Readers.** mono: `instance_for_call`, `reference_decl`, `binder_args`,
`recorded_impl_tids`, `discover_call`, `discover_fn_value`,
`discover_module_call`, `discover_method_call` and
`discover_instance_conversion` (all `src/mono.bl`). The bound judge at finalization
(`tc_check_fn_value_bounds` `:5175`, `tc_ud_flush_calls` `:4926`).

**Replaces.**

- Done: `solve_call_binds` and `unify` as a binder solver in mono, which
  solved the binders a second time from the stamped tids, are gone. Mono
  reads the record (see "Mono reads the record" below).
- Done: mono no longer reads `tc_ret_mint_at`. `tc_ret_mint_start` and
  `tc_ret_mint_tids` stay as typecheck's own memo of the metavars it mints
  for a call, so a re-walk of the call reuses them.
- `tc_calls.open_tids`. `tc_note_generic_call` (`:4182`) writes it only
  when `tc_boundary_check_active != 0`. `tc_note_void_return` (`:4630`) and
  `tc_note_fn_value` (`:4670`) write it with no such check. The E0301 / Hash
  flush reads it. Inference also reads it in `tc_generic_fn_value_tid`
  (`:7117`), and so do `tc_ud_blame_call_after_error` (`:3866`),
  `tc_check_fn_value_bounds` (`:5177`), `tc_defer_assoc_fn_ref` (`:30866`)
  and `tc_flush_assoc_fn_refs` (`:30886`). `tc_drop_open_calls` (`:5432`)
  drops it before mono.
- `static_head_binders` and `impl_bound_binds`: the impl part of the list
  replaces them. Mono reads `static_head_binders` today
  (`tc_static_head_binders` in `src/mono.bl`).
- Done: the fn value re-solve in `discover_fn_value`. It reads the record now.

**Empty slot.** Today: `MonoUnsolvedTypeParam` (`binder_args`,
`conversion_impl_tids` and `recorded_impl_tids` in `src/mono.bl`) and `MonoInstanceNotRegistered` (`src/cg_call.bl:444`, `:941`, `:2356`;
`src/cg_eff.bl:290`), both under I0001.

### Slot `self_target`: what `Self` names

**Holds.** The target tid that `Self` names at a node in an impl body, at the
binders of the impl.

**Writer.** The name pass, in the walk of an impl body.

**Readers.** typecheck after the name pass and mono. Lowering builds `Self.V`
from the variant declaration the access records, and reads the `Self` target
(`tc_head_decl_tid_at`) only in the agreement check `x_check_variant_value`.

**Replaces.** `self_heads` (keyed by the `obj` node) and the `Self` entries in
`static_owners` (keyed by the call node, written at `src/typecheck.bl:15120`),
both in `CallFacts`. A separate request already asks for a table of `Self`
targets keyed by node. This slot is that table.

**Empty slot.** A `Self` head in an impl body that reaches lowering with no
target.

## Which nodes have a record

| Node | `decl` | `role` | `kind` | `binds` | `self_target` |
|---|---|---|---|---|---|
| identifier as a value | yes | | yes when it names a fn | yes when it names a generic fn | |
| identifier in a type, trait, effect or impl head | yes | | | | |
| `Self` in an impl body | | | | | yes |
| qualified path `A.b` | yes | yes | | | |
| call `f(..)` | yes | | yes | yes when generic | |
| method call `o.m(..)` | yes | yes | yes | yes when generic or through an impl with binders | |
| method read `o.m` / `T.m` as a value | yes | yes | yes | yes when generic | |
| payload-free variant as a value (`Colour.Red`, `Self.Red`) | yes | | yes (`Variant`) | | |
| bare unit variant as a value (`Pending`) | yes | | | | |
| pattern head (variant, `Self.V`) | yes | | | | yes when `Self` |

Names in type annotations, trait references, effect references, patterns
and impl heads also need the `decl` slot. Today `tc_call_decl` covers only
calls.

## Assertions

There are two kinds of assertion. Keep them apart.

### Completeness

One verifier runs at the end of typecheck, in `tc_stamp_program`
(`src/typecheck.bl:50967`). This is after the finalization flush
(`tc_flush_program_deferrals`, `:49002`, called at `:48992`). The verifier
walks each node. It checks that each slot that applies to the node kind holds
a value. It runs next to the `NodeCarriesNoType` (I0001, `:50465`) and
`OpenTypeAfterCheck` (I0024, `:50478`) checks in `tc_stamp_assert`
(`:50404`).

- It runs in each build and in `blink check`, not only in the gate.
- It does not run when the program has an error, as `tc_stamp_program` does
  today. A node with a reported error is complete.
- For `binds`, each entry resolves or has an E0301. This is the one bound
  judge at finalization.

### Agreement (temporary)

While the old code is still there, mono and lowering check that the old code
and the record give the same answer:

1. mono: where an instance's receiver picks the impl (a call through a
   bound), the impl mono reaches is of the trait the record names, and a
   linked impl's binders equal the record. Only this comparison waits for
   the switch below. The checks that mono reads a record at all (missing,
   another callee or impl, a wrong count of binders) are not agreement
   checks: they always run (see "Mono reads the record").
2. lowering: `lower_method_call` builds the head by the `role` slot, and
   `cc_receiver_role`, the old reading, equals it. The arm it takes agrees
   with the `kind` slot.
3. lowering: `lower_ident` finds the same binder or declaration as the `decl`
   slot.

Each check goes away with the old code it compares. Its first job is to
measure whether the two sides ever disagree.

**Switch.** The checks run only when the compiler starts with
`BLINK_AGREEMENT_CHECKS=1`; `blinkc` and `blink` read it next to
`BLINK_TRACE_CHANNELS` (`ast.compiler_gates.agreement_checks`). `task ci` sets it for the
corpus sweep and `task ci-fast` for the corpus sample (the `AGREEMENT_CHECKS`
var of `__corpus` and `__corpus-sample`). User builds never run them. Under the
switch, an impl that the receiver picks of another trait, or with other binders,
is the internal error `MonoBinderRecordDisagrees` (I0001), which names both
sides. The record reads that fire with the switch off are listed under "Mono
reads the record". The channel `blink.binder-record` names each reference that agrees.

**Binder record today.** `tc_calls.binder_records` (`src/typecheck.bl`), keyed by
node, holds `BinderRecord { decl, own, im, impl_tids, trait_key, bound_args, conv_sides }`:
the callee's own binders in signature order, and the binders of the impl it
reaches in impl header order. A call whose impl each instance of a generic body
picks (a call through a bound, a conversion with an unsettled side) has no impl
yet: it records the trait key the impl must be of, and for a bound the bound's
trait arguments, which `tc_call_bound_trait_args` reads. A conversion records
`conv_sides` too, its source and its target, written by
`tc_record_conversion_sides`. The two fields stay apart: `bound_args` is always
the bound trait's arguments (through `T: From[S]` only `[S]`, through `Into[U]`
only `[U]`), which effect reach and dispatch match impls of that trait against.

At each instance mono substitutes the instance's binders into `conv_sides` and
matches each `From` or `TryFrom` impl's header against the two types, by the
rule typecheck uses for a settled conversion. It reads no type off the call's
nodes. No impl, or two impls, that answer at an instance is the user's error
`NoConversionImpl` or `CannotInferType` at that instance: typecheck could not
see it in the generic body, so it is not an internal error. A conversion left to
the instance with no `conv_sides` is the internal error `MonoBinderRecordMissing`. Its writers are
`tc_note_generic_call` (on each walk, not only under the boundary check),
`tc_explicit_type_binds`, `tc_generic_fn_value_tid`,
`tc_check_impl_bounds_at_call`, `tc_record_route_binders` (a built-in method
that `tc_stdlib_route` maps to a std generic, as `xs.map(f)` to `list_map`) and
`tc_record_instance_trait` (the four bound-call sites, the three conversion
sites and a trait method named as a value). Mono reads own binders in
`binder_args` and a linked impl's binders in `recorded_impl_tids`. It takes the std
generic itself from the recorded row (`recorded_std_generic`), never from the
instance's receiver: a call through a bound reaches the trait's method, also
where the receiver has a built-in method of that name. The gated
comparison runs in `register_poly_instance` (`check_impl_binders_agree`: the
impl binders, or the trait of the impl an instance picks).

### Phase where each slot is readable

| Slot | Readable from | Early readers |
|---|---|---|
| `decl` (names) | end of the name pass | inference |
| `role` | end of the name pass | inference, effect walkers |
| `decl` (method calls), `kind` | end of inference for the fn body | the two effect walkers (`tc_check_trace_messages`, `tc_check_effect_rows`), before the flush |
| `binds` | after the finalization flush | mono only |
| `self_target` | end of the name pass | inference |

A read before the slot is readable is a bug in the reader. The note does not
say if the record checks this at run time (see Questions).

## Late writes

### A node inferred two times

Inference can check one node more than once. A later walk mints new
metavariables. Today `tc_note_generic_call` unifies the old group with the
new group (`src/typecheck.bl:4182`). The `binds` slot needs the same rule, or
a rule that replaces the old list. The rule must be the same for all writers
of `binds` (see Questions).

### Nodes that change after typecheck

The name pass rewrites a sealed ops qualified call such as `StrOps.len(s)`
into `s.len()` (`nr_rewrite_sealed_ops_call`, `src/typecheck.bl`) before
inference reads it, in every pipeline that runs `check_types`. The node keeps
its id. The rewrite sets the `obj` value mark and the receiver role `Value`,
and for an identifier receiver the name-position mark. It keeps the head in
`MethodCallFacts.sealed_heads` so diagnostics name the qualified spelling. A
call that reaches inference in the qualified shape is I0009.

Typecheck adds a `NamedArg` node for each default argument that a call does
not write (made at `src/typecheck.bl:9313`; `tc_is_default_fill`, `:9326`,
tests for it). Its value is the
default expression of the callee, one node for all calls. Lowering reads it
in the instance of the callee (`cc_default_fill_instance`,
`src/cg_call.bl:6992`). So the records inside a default expression are like
the records inside a generic body: the callee writes them once, and mono
substitutes. The fill node itself needs a record only if a reader asks for
one (see Questions).

## Inventory

Each per-node table today, and the slot that replaces it.

| Table today | Key | Value | Slot |
|---|---|---|---|
| `tc_call_decl` | call node, a std trait method or payload-free variant read as a value | decl node | `decl` |
| `tc_global_read_decl` | ident / field / call-through-value node | decl node | `decl` |
| `tc_local_binder` | ident node | binder node | `decl` |
| `tc_intrinsic_calls` | call node | `IntrinsicForm` | `kind`, `decl` |
| `tc_mc_obj_value_marks` | call node | 0 / 1 | `role` |
| `tc_name_position_is_value` | ident node | 0 / 1 | `role` |
| `CallFacts.static_owners` | call node | type name (Str) | `decl`, `self_target` |
| `CallFacts.self_heads` | `obj` node | tid | `self_target` |
| `CallFacts.builtin_heads` | node | (set) | `role` |
| `CallFacts.trait_heads` | node | trait name (Str) | `role`, `decl` |
| `CallFacts.static_head_insts` | call node | instance tid | `binds` |
| `CallFacts.static_head_binders` | call node | tid list | `binds` |
| `CallFacts.impl_bound_binds` | call node | `ImplBoundCall` | `binds` |
| `CallFacts.method_values` | node | `MethodValueRef` | `kind`, `binds` |
| `CallFacts.method_reads` | node | `MethodRead` | `kind`, `binds` |
| `tc_calls.open_tids` | group list | tids | `binds` |
| `tc_ret_mint_tids` | (by start) | tids | typecheck-internal; mono no longer reads it |

The tables that hold a name (`static_owners`, `trait_heads`,
`tc_call_declared_name`) hold a declaration node in the record. A built-in
with no declaration holds the built-in (`Ctor`, `Intrinsic` or `Row`).

**Mono reads the record.** Mono solves no binder again. Every reference it
instances reads its callee through one accessor, `reference_decl()`
(`src/mono.bl`), and its binders through `binder_args` (own binders) and
`recorded_impl_tids` (a linked conversion's impl binders). Each substitutes the
instance's binds into the recorded tids. One local matcher stays:
`bind_default_typevars`. It binds the type variables of a default's declared
type to the type the call gives that default, for `register_default_fill_instances`.
A default's own expression is the one place no call argument fixes, so
typecheck records no binders for it.

What mono does with the record:

- No record, a record of no callee or impl, a record of another callee or
  impl, or a count of binders the callee or impl does not have is an internal
  error (`MonoBinderRecordMissing`, `MonoBinderRecordDisagrees`,
  `MonoBinderRecordMisshapen`). These fire with the agreement checks off.
- A recorded binder still open at an instance is `MonoUnsolvedTypeParam`.
- A call through a bound records the trait and its arguments, not an impl.
  There the instance's receiver picks the impl (`own_generic_methods.by_name`,
  `poly_methods.by_recv`), by the rule codegen lowers the call through. That
  dispatch is receiver resolution, not binder solving, and stays.
- A conversion left to the instance is matched against `conv_sides`. No impl
  or two impls is the user's error, as above. A record with no `conv_sides` is
  an internal error. One gap stays: typecheck writes no binder record for a
  conversion it settles with no binders (a built-in one, the identity). Mono
  cannot tell that conversion from one whose record is missing, so a
  conversion with no binder record is not an error yet. The call's own record
  can tell them apart (kind `BuiltinMethod` for the identity, see "Static
  conversions"), but mono does not read it yet.

Two record writers were open to doubt. A later walk that moves a call to a
method of another impl drops the earlier walk's `im` (`tc_record_own_binders`),
so a merged record never keeps a stale impl. A re-walk that errors keeps the
route record of the earlier walk (`tc_record_route_binders` returns early on
`tc_calls.errored`); the error stops the build before mono, so mono never reads
that record.

## What the record makes possible

- Lowering has no chain of tests for dispatch: it switches on `role` and
  `kind`.
- No built-in spelling takes over a user name: `role` and `decl` come from
  the name pass in spec order, and lowering does not test spelling.
- Done: `solve_call_binds`, `mono.unify`, mono's read of `tc_ret_mint` and the
  by-name lookup of generic fns are gone: mono reads `binds` and `decl`.

## Step 1 as built

### Storage

Each slot is one `Map` keyed by node (answer to question 1), held in
`LocalBinders` in `src/typecheck.bl`:

| Slot | Storage | Writer |
|---|---|---|
| `decl` | read through `tc_decl_of(node) -> Option[Decl]` over `tc_call_decl`, `tc_local_binder.of_ident`, `tc_global_read_decl`, `tc_fn_value_decl`, `tc_intrinsic_calls`, `tc_local_binder.builtin_ctor` and `tc_local_binder.builtin_method`, the row index of a built-in method call or of an enum head's member named as a value; a payload-free variant read as a value has its variant in `tc_call_decl` (question 3: the tables stay until step 3) | name pass, inference |
| `role` | `head_role: Map[Int, Receiver]` | inference, at the rung that decides how it reads the head |
| `kind` | `call_kind: Map[Int, CallReach]` (question 5: `CallReach` is the enum) | inference, at the type stamp of each call, and again after the late std-method judge |
| `self_target` | `self_target: Map[Int, Int]`, keyed by the `Self` head | the walk of an impl body |

`Decl` is `Node(Int)`, `Binder(Int)`, `Ctor(BuiltinCtor)`,
`Intrinsic(IntrinsicForm)` or `Row(Int)` (question 2). A built-in holds its
table and its entry, not a spelling, so a reader needs no `kind` to read it. The `binds`
slot is not part of step 1: `BinderRecord` holds it (see above).
No reader uses `self_target` in step 1, and no check compares it: lowering
and mono still read `CallFacts.self_heads` and `static_owners`. Step 2 moves
them onto the slot.

A walk of a generic body for a later instance writes the slot again. The last
walk wins (question 7 for these slots).

The fill node of a default argument gets no record (question 13).

### Role shapes

Inference writes `head_role` where it decides how to read the head of
`obj.m(..)`. The name pass writes `receiver_role` only where `obj` could name
a module, a namespace or an effect handle. Lowering checks that the two agree
where both are present.

| Role | Shape | Why this role |
|---|---|---|
| `Value` | `x.m()` where `x` is a binder or an expression; a sealed-ops call after the rewrite | the head is a value, and the method is the receiver type's |
| `Namespace` | `io.println(..)`, `rand.int(..)`, `async.spawn(..)` | a built-in namespace, with no declaration |
| `Module` | `num.parse_int(..)` where `num` is an import | the head names a module, and the call reaches its declaration |
| `TypeOwner` | `Coin.Heads(4)`, `Map.new()`, `StringBuilder.new()`, `Char.from_code_point(..)`, a static method `Sq.make(..)` | the head names a type, and the method is its own or a variant |
| `TypeParam` | `T.mk(n)` in a body with `T: Mk` | the head is a type parameter, and the call goes through its bound |
| `TraitOwner` | `Clone.clone(x)`, `Display.display(x)` | the head names a trait, and the call reaches the impl of its first argument's type |
| `EffectHandle` | `zq.ping(2)`, and `default.op(..)` in a handler of a user effect | the head is the handle of a user effect; `default` performs on the outer handler of that effect |
| `BuiltinDefault` | `default.op(..)` in a handler of a built-in effect | the outer handler is the built-in default |

The record of a qualified trait call that inference turns into a method call
on its receiver (`Display.display(x)` read as `x.display()`) is `Value`,
because lowering then reads a value.

### Kind and the arms of lowering

`cc_check_reach` (`src/cg_call.bl`) maps each arm of the lowering ladder to
the kinds it accepts (`lower_arm_allows`). Three arms need a note.

- `OpWrapper`: an op that its std wrapper runs (`rand.int(..)`) is
  `HandleOp`. The head is the handle, not a module.
- `ImplDecl`: a call that typecheck recorded at the method of the impl (a
  `with` resource's generated `Closeable.close(self)`) reaches a declaration,
  so its kind is `Fn`.
- `Conversion`: a static conversion that runs no impl node typecheck saw
  (`Int.from(i)`, `Cv.from(x)` through `T: Into[Cv]`, `T.from(u)` through
  `T: From[U8]`). Lowering takes this arm from the recorded declaration, not
  from the head's role, and it allows `TraitBound` (each instance picks) and
  `BuiltinMethod` (the identity the compiler answers). See "Static
  conversions" below.

**`ImplFallback`.** Lowering takes this arm when the receiver type has no impl
that holds the method. It then builds, in the order typecheck resolves:

| Kind | What the arm builds | Why the kind is legal |
|---|---|---|
| `BuiltinMethod` | the sealed `Display` synthesis, a scalar `display`, `to_json`, an `Instant` runtime method, the static identity conversion (`Int.from(i)`) | a built-in answer with no impl node |
| `TraitBound` | `into` or `try_into` through an `Into` or `TryInto` bound, read from the target's `From` or `TryFrom`; a static conversion left to the instance (`Cv.from(x)` through `T: Into[Cv]`, `T.from(u)`) | the instance's own impl answers the bound |
| `Derived` | the compiler's `to_json` of a built-in type, through a bound | the member names the compiler's answer at that instance |
| `Fn` | a nominal free fn named after the receiver's declared type | the call reaches that fn declaration |
| `Value` | a struct field of a closure type, called as a method | the call runs the value the field holds |

**`LeftOutDefault`.** Lowering takes this arm when the receiver's impl leaves
out a method that the trait gives a body. The call runs that body's instance for
the receiver. It allows `TraitImpl` (a dotted call on the type, or a static call
through its concrete head) and `TraitBound` (a call through a bound, at an
instance). A static call through a type parameter keeps `TparamCall`.

**`DerivedMethod`.** Lowering takes this arm when the receiver type has no impl
that holds the method and its declaration derives the trait the record names.
It allows `TraitImpl` (a dotted or late-filled call on the type), `TraitBound`
(a call through a bound, at an instance) and `Derived` (`to_json`, which no
trait declares yet). `Derived` stays only for such a member: `to_json`,
`from_json` and the made enum members `to_int` and `to_str`. An enum's
`T.from_str`, as a call or named as a value, is `BuiltinMethod`: its `decl`
holds the index of the head row `EnumFromStr`. A call through a built-in type's
head (`Bytes.new()`, `List.with_capacity(n)`, `Char.from_code_point(n)`) is
`BuiltinMethod` too: its `decl` holds the index of that type's head row, and
lowering builds the call from that row. The same static named as a value
(`List.new`, `Char.from_code_point`) records the same row and kind, and its
thunk is built from that row.

**`TraitBound` at an instance.** The record is keyed by node, not by node and
instance. A generic body is typed with a type parameter receiver, so the call
records `TraitBound`. Each instance lowers with its own type argument. That
type can be a built-in type, which takes the `BuiltinMethod` arm, a type with
no impl that the compiler answers, which takes `ImplFallback`, or a type with a
derive and no impl, which takes `DerivedMethod` (that arm allows `TraitBound`
on its own). The bound tells that each instance has the method, so
`cc_check_reach` accepts `TraitBound` at the first two arms. It logs each case on `blink.call-record`. No other arm gets
this exception.

### Checks

- **Agreement (item 2).** `cc_check_reach` and `cc_check_role` report
  `LoweringRecordDisagrees` (I0001). `cc_check_role` also checks that the
  name pass role equals the inference role (`head_role == receiver_role`).
- **Agreement (item 3).** `x_check_binder` (`src/cg_expr.bl`) runs in
  `lower_ident`. Each lowering binder carries the node that bound it
  (`BinderEntry.node`, read by `binder_node_of`). A closure thunk carries the
  binder node of each capture (`PendingThunk.cap_nodes`, filled only when
  the switch is on), so its rebound capture answers the binder outside. A read where `tc_decl_of` is
  `Decl.Binder(b)` must reach the lowering binder bound at `b`. A read that
  lowering finds as a local must not have a `Decl.Node`. Either mismatch is
  `LoweringRecordDisagrees`. A local read with no record, or a bare variant
  read with no record, is `CallRecordIncomplete`. A read through a lowering
  binder with no node (`-1`) is `LoweringRecordDisagrees` too: the record is
  there, and lowering lost the node to compare it with. The statement stage
  and a thunk's captures bind each local with its node; the one-expression
  test harness binds with `-1`, and a test row plants the check that way.
- **Completeness.** `tc_verify_record` runs at the end of `tc_stamp_program`.
  It checks that each call has a kind and each method call has a role.
  `Unknown` and `Poison` count as no kind. The report is
  `CallRecordIncomplete` (I0027), and it waits on the switch until the corpus
  has a full record. The channel `blink.record` names each missing slot.
  With the switch and the channel off, it returns at once. The walk does not
  reach every node lowering builds, and it does not check the binder or
  variant declaration slots, so lowering is the complete check: with the
  switch on, each kind, role, binder or variant declaration slot it reads and
  finds empty (or a kind of `Unknown` or `Poison`) is `CallRecordIncomplete`
  at that node. Lowering builds a method call by its `role`, so a method call
  with no role is `CallRecordIncomplete` with the switch off too. The same
  holds for seven more reads that build by the record. A carrier built
  through its type, an alias of it or a renamed core import (`Option.Some(1)`,
  `OI.Some(1)`, `Opt.Some(4)`) builds the carrier its `decl` constructor
  names: a constructor of a builtin that builds no carrier, of the other
  carrier, or that takes another number of arguments than the call gives is
  `LoweringRecordDisagrees`, and a `Builtin` static call with no constructor
  and no row is `CallRecordIncomplete`. With the switch on,
  `cc_check_carrier_spelling` reports a spelling that names another constructor
  of the same carrier. A carrier's `None` read as a value through its type,
  an alias of it or a renamed core import (`Option.None`, `OI.None`,
  `O.None`) records the `None` constructor in its `decl` and the kind
  `Builtin`, and builds from that constructor. A payload constructor, a
  constructor of a builtin that builds no carrier, or `None` at a value not
  typed as an Option is `LoweringRecordDisagrees`, and an access with the
  `Builtin` kind and no constructor is `CallRecordIncomplete`. A bare call past the
  `Fn` rung builds a variant by its `kind` and its `decl`. A field access
  that reads a payload-free variant (`Colour.Red`, `Self.Red`) builds it by
  its `decl` when either slot says variant, and needs both: no `Variant` kind
  or no `decl` is `CallRecordIncomplete`, and a `decl` that is no variant of
  the enum the access is typed at is `LoweringRecordDisagrees`. With the
  switch on, `x_check_variant_value` reads the variant off the spelled head,
  on both paths, and reports a variant the record lacks or names otherwise. A
  bare user variant (`Pending` for `JobState.Pending`) is error E0554 in typecheck, so
  lowering has no arm that builds one: a bare call whose record says variant is
  `LoweringRecordDisagrees`, and a bare read that reaches lowering is an internal error. A built-in type's static named as a
  value builds its thunk from the head row in its `decl`. No row is
  `CallRecordIncomplete`. A row of no built-in type's head, or a head row
  whose type or arity differs from the value's function, is
  `LoweringRecordDisagrees`. A namespace head
  (`env.args()`) builds an op only for a `kind` the `NamespaceCall` arm
  takes; another kind is `LoweringRecordDisagrees`. A module call under that
  name has the role `Module` and never reaches it, so `is_intrinsic_method`
  and `is_import_module_name` are off the build path (`cc_receiver_role`
  still reads them, with the switch on). The backstop for a call no arm of
  inference claimed names the head by its `role`. Each with no kind, or no
  role, is `CallRecordIncomplete`. A call of a built-in handle op
  (`io.println`, `fs.read`, `default.print` in a handler) builds from the
  handle-op row in its `decl`. No row is `CallRecordIncomplete`. A row of
  another arity or of another handler root is `LoweringRecordDisagrees`.
  With the switch on, a row of another namespace or caller than the call
  spells is `LoweringRecordDisagrees` too.
- **Still read from the spelling.** These reads have no slot yet: the
  built-in free fn rung of `lower_fn_call` and the bare carriers in
  `lower_call_expr`.
- **Switch.** `BLINK_AGREEMENT_CHECKS=1`, which `task ci` sets for the corpus
  sweep (`AGREEMENT_CHECKS`). The ICE is live there.

### Disagreements fixed in step 1

The first corpus run with the switch on found five classes. Each fix has its
own commit and a row in `tests/test_lowering_agrees_with_the_call_record.bl`
or its own test file.

| Class | Shape | Fix |
|---|---|---|
| a | `T.mk(n)`: the record read the impl of the first argument's type (`TraitImpl`), not the bound | the kind is `TraitBound` when the head is a type parameter. The effect check had the same wrong fact: it charged the row of the first argument's impl. It now charges the row the bound's trait declares (a new error, see CHANGELOG), and the trace message walk reads the impl of `T`'s instance |
| b | `rand.int(..)` through its std wrapper | the `OpWrapper` arm, reading the head as the handle |
| c | a std trait method (`eq`, `cmp`, `clone`, `debug`, `hash`) on a fieldless enum or on a receiver a later fill types | the kind reads the owner lowering reads (`tc_std_trait_owns`): a fieldless enum's `eq` and `cmp` are `BuiltinMethod`, a type parameter is `TraitBound`, and a written impl or a derive is `TraitImpl`. The `decl` slot is the trait's own method (see below), so the owner step, not the kind, names the derive |
| d | `default.op(..)` in a handler of a user effect | the role is `EffectHandle` |
| e | `Map()` and `Set()` where a variant of the same name is in scope (the compiler's own `TyKind`) | name resolution records the variant. The kind is `Builtin` when the call does not build the variant, as lowering decides, and the `decl` slot is `Ctor` with the constructor of that builtin (see below) |

Std trait methods the compiler answers. A dotted call of an open std trait
method that the compiler answers on its receiver (`x.cmp(y)` on an Int,
`s.debug()`, a fieldless enum's `eq`) records the method as `lib/std/traits.bl`
declares it, as the trait-qualified call and the call through a bound do. The
kind stays `BuiltinMethod`. Lowering does not read the call's method name: it maps
the declaration to a `StdTraitMethod` (`tc_std_trait_method_id`, which tests
the declaration's trait and module, so a program trait named `Ord` has none),
asks `tc_std_trait_owns` at the receiver type, and builds the answer in a
`match` over the id with no catch-all arm (lint L12). A `BuiltinMethod` call
recorded at any other declaration is `CallRecordIncomplete`. A dotted
`.into()` or `.try_into()` read from its target records `Into.into` or
`TryInto.try_into` the same way, and lowering takes the method and its trait from that
declaration, not from the spelling; on a type parameter, which converts only
through its `Into` bound, the kind is `TraitBound`, as for any bound call. A method named as a value
(`xs.map(Clone.clone)`) has no call record yet: lowering looks up the trait's
declaration of it by the trait and method names. `Display` and `Eq.ne` are
still answered by name.

Static conversions. A static conversion that runs no impl node typecheck saw
records `From.from` or `TryFrom.try_from` as `lib/std/traits.bl` declares it:
the identity (`Int.from(i)`, `Foo.from(foo)`, an alias head `N.from(i)`), which
`sections/03c_protocols.md` gives every type as a compiler-provided impl, and a
pick each instance makes (`Cv.from(x)` through `T: Into[Cv]`, `T.from(u)`
through `T: From[U8]`). `tc_decl_conversion_trait` answers the trait from the
declaration's trait block and module, so a program trait named `From` has
none. The kind is `TraitBound` where the head is a type parameter or typecheck
left the pick to the instance (it recorded `conv_sides`), and `BuiltinMethod`
for the identity. The call gets no `builtin_method` row, since `tc_decl_of`
reads a row before the declaration. A static conversion whose types settle on
a written impl records that impl's method with kind `Fn` and never reaches the
`Conversion` arm. The arm picks the impl at each instance from the node types
with `tc_conversion_impl_for`, as typecheck does. With the agreement checks
off, a missing declaration is `CallRecordIncomplete` where the head's arm
takes the kind (the identity). A bound form with no declaration reaches the
static-call arm, which does not take `TraitBound`, so it is
`LoweringRecordDisagrees`. Another kind, an
answer no conversion of the recorded trait gives, or a `BuiltinMethod` record
whose pick is a written impl is `LoweringRecordDisagrees`. With them on, the
spelling must name the recorded trait and the recorded `conv_sides` must be the
node types at the instance. Matching a conversion's impl reads `conv_sides`,
never `bound_args`: through `T: Into[Cv]` the bound's argument is the target,
and a `From` impl's trait argument is the source.

Owner order. Lowering finds the owner of a std trait method call at the
receiver's instance type in one order, for the dotted call, the
trait-qualified call and the call through a bound:

1. a program trait the call reaches (`tc_call_reaches_user_trait`);
2. the compiler (`tc_std_trait_owns`);
3. a written impl (the owner step `cc_impl_owner`, over `cc_impl_for`);
4. a derive of the type's declaration (`tc_type_derives`, keyed by the
   `StdTraitMethod`; lowering maps the id to the derive's C symbol in a
   `match` with no catch-all arm);
5. none: `CallRecordIncomplete`, never a lookup by the method's name.

A derived std trait method on a value of its type records the trait's method
(`Decl.Node`), where typecheck accepts the derive's made signature, and in
the late judge for a receiver a later fill types. Its kind is `TraitImpl`.
`to_json` and `from_json` have no trait declaration in `lib/std` yet, so the
call records the derived member (`tc_derived_member`: `ToJson` or
`FromJson`) and keeps the kind `Derived`. Lowering matches the member: the
compiler answers `to_json` for a type in the closed list of §3.6.2, a derive
answers it for a struct or an enum, and any other case is
`CallRecordIncomplete`.

Class e and the spec. A bare name in an expression never reaches a user
variant (§3.4 *Values come first*), so the variant that name resolution
records for `Map()` is wrong, and lowering, which builds the builtin, is the
side to keep. The spec removes `Map()`, `Set()` and `Bytes()` as forms
(§3.2 *Removed empty forms*, E0504), and a bare user variant is E0554. Each
of those is open work for the compiler and outside step 1. Until it lands,
the record says what the compiler builds today.

The `decl` slot of such a call is `Decl.Ctor(c)`, not the variant. Inference
records it for every bare built-in call, with or without a variant of the same
name: the constructor (`BuiltinCtor`, one variant for each builtin that
`is_builtin_fn` spells with an uppercase letter) goes in
`tc_local_binder.builtin_ctor`, and a built-in fn of no constructor (`panic`,
`todo`, `unreachable`, `null_ptr`, `alloc_ptr`, the four asserts and `skip`)
goes in `tc_local_binder.builtin_fn` as a `BuiltinFn` member, read as
`Decl.BuiltinFn(f)`. At the type stamp, `tc_note_call_kind` writes the kind and
keeps those entries only for a bare call of kind `Builtin`, and for
`testing.skip(r)`. The statement stage builds an assert or a skip from that
member, and checks it against the call's type only: an assert is `Void`, a skip
is `Never`. Each form of skip records `BuiltinFn.Skip` with kind `Builtin`: a
bare `skip(r)`, `testing.skip(r)`, and `skip(r)` after `import
std.testing.{skip}`. The stub that the last two name has a placeholder body, so
`tc_call_is_skip_intrinsic`, the one typecheck test of which call is the skip,
feeds both the kind and the decl, and lowering reads only the record. A local, a
parameter or a module `let` named `skip` is a value, and a user module's own
`skip` is a fn.
A carrier call has no declaration of its own: the name pass resolves no
variant for `OI.Some`, and for a bare `Ok(5)` it can resolve a user variant
`Ok` that inference does not pick. So the inference arm that takes the carrier
pick, bare or through the carrier's type, puts the constructor in
`CallFacts.carrier_calls`, and removes it when a later walk picks a variant.
`tc_call_decl_facts` reads that table first and gives the call the kind
`Builtin`, and `tc_note_call_kind` copies the constructor to `builtin_ctor`.
A bare `None` read is no call, so its inference arm puts the constructor in
`builtin_ctor` and the kind `Builtin` on the read itself, and `tc_decl_of`
gives that constructor before any declaration of the name. Lowering builds
each of them from the constructor alone.
That table is apart from `tc_intrinsic_calls`, because other readers take
each entry of `tc_intrinsic_calls` as an intrinsic form (the stamp assert
skips its callee). Each walk removes the call's entry before it writes the
kind, so a later walk that reads the call another way leaves no stale entry.
`tc_decl_of` reads `tc_intrinsic_calls`, `builtin_ctor`, `builtin_fn` and `builtin_method` before `tc_call_decl`: a call that typecheck
read as a builtin reaches no declaration. Lowering builds a bare built-in call
from that record: a call with none is `CallRecordIncomplete`, and a record of
another shape, or one that builds a type other than the call's, is
`LoweringRecordDisagrees`. Neither check needs the switch.

The `for` binder. The name pass scopes a `for` binder at the `ForIn` node,
because its shadow and unused-variable warnings point there. Inference
scopes it at the binder's own node (`node_for_binder`), and lowering binds
it there. Either pass can write a read's entry in `of_ident` last.
`tc_decl_of` answers the binder's own node for a `ForIn` entry with a simple
binder. `of_ident` itself is unchanged, because its other readers (the
escape check, the held-row walk, the mutable-root checks) already accept
both nodes.

## Order of work

1. Write the record (all slots), with the completeness verifier and the
   agreement checks. Do not change a reader in this step.
2. Move the readers onto the record: mono for `binds` and `decl`, lowering
   for `role`, `kind` and `decl`, the effect walkers for `kind`.
3. Delete the old code and the agreement checks: the codegen chain of
   tests, the re-solve, the name fallbacks, the replaced tables.

## Questions

1. **Key and storage.** One `List[Record]` indexed by node id (as
   `tc_node_tid` is), one `Map[Int, Record]`, or one parallel list for each
   slot?
2. **Value of `decl`.** One `Int` with a separate tag (declaration, binder,
   built-in), or an enum with a payload? Answered: an enum with a payload. A
   built-in names its table (`Ctor`, `Intrinsic`, `Row`), so no reader reads
   `kind` to know what an id means.
3. **Fold or keep.** Do `tc_call_decl`, `tc_global_read_decl` and
   `tc_local_binder` move into `decl` in step 1, or stay and get read through
   the record until step 3?
4. **Is `role` a slot?** Or does a reader derive it from the `decl` of the
   `obj` (a module, a type, a trait, an effect handle)? `Value` and
   `BuiltinDefault` do not have a declaration of their own.
5. **Is `CallReach` the `kind` enum?** Or is `kind` a smaller enum for
   lowering, with the effect walkers keeping `CallReach` derived from it?
6. **The built-in table.** Is the one built-in method table part of this
   work, or a separate step that the `kind` slot waits for? Today there are
   at least three lists: `is_intrinsic_method`, `cc_intrinsic_callee` with its
   per-kind tables, and `cc_runtime_method`.
7. **Re-inference rule for `binds`.** When inference checks a node again:
   unify the new list with the old one (as `tc_note_generic_call` does), or
   replace it?
8. **Always on.** `tc_note_generic_call` writes only when
   `tc_boundary_check_active != 0`. Does the `binds` writer run on each walk,
   and what does it cost in check time?
9. **Typevars in `binds`.** Does an entry inside a generic body hold the
   binder tids of the enclosing declaration, and does mono substitute with
   the instance's binds? Or does mono key by (node, instance)?
10. **Fn values.** `tc_generic_fn_value_tid` mints once for each reference
    node and keeps the result in `open_tids` until the flush. Does a fn value
    get one `binds` list, written once?
11. **Internal error codes.** A new I-code for each slot (the highest today is
    I0025), one new I-code for the record, or reuse of I0001, I0004 and
    I0022?
12. **Phase checks.** Does the record check at run time that a reader does
    not read a slot before it is readable?
13. **Default fills.** Does the `NamedArg` node that typecheck adds for a
    default argument get a record of its own, or do readers go on with
    `tc_is_default_fill`?
14. **Exit from typecheck globals.** Is the record a typecheck global that
    mono and lowering read, or does typecheck hand it to mono as a value?
