# What an optimizer may assume about a `! ()` foreign call

## Status

No pass uses this today. The compiler does not reuse, move or delete a call because of its row,
and the C printer emits no `__attribute__((const))` or `__attribute__((pure))`. This note holds
the premise that the first such pass must use, so that it does not trust more than the spec
gives. The rule is in sections/07_trust_modules_metadata.md, *Hidden C State — Which Row*
(*Order of calls*). The rationale is in decisions/ffi-hidden-state-rows.md.

## The premise

The compiler cannot check the row of an `@ffi` or `@runtime` decl. The author states it. So a
`! ()` on a foreign decl is a claim, and a pass that acts on it acts on a claim. The spec makes
the claim narrow enough to act on:

1. The result depends only on the argument values, on data that the arguments reach, and on
   facts that Blink never changes.
2. The call writes only data that its arguments reach, or a fresh result.
3. No later call can see a change that the call makes, except a change to data that an argument
   reaches.

Data that an argument reaches: the cells of a `List`, `Set` or `Map`, the bytes of a `Bytes`, the
memory behind a `Ptr`, and the insides of an `@ffi.opaque` handle.

## What a pass may do

With the premise, a pass may treat two `! ()` calls with equal arguments as one call (CSE), move
a `! ()` call, or delete one whose result is not used. Each of these needs the order rule below.

## The order rule

A `! ()` call may not move across a call that can write what its arguments reach. A pass must
count each of these as a write of everything that the argument reaches:

- a call with a non-empty row;
- a call with a `mut` argument;
- a call with a `Ptr` argument;
- a call with an `@ffi.opaque` argument, even when that call is `! ()`.

The last two cases are not visible in the row. `tcp_handle_take(h) ! ()` writes the slot behind
`h`, so `tcp_handle_fd(h)` before it and after it can differ, and the second call may not reuse
the result of the first. A copy of a handle reaches the same object, so a pass must treat any two
values of one `@ffi.opaque` type as possibly the same object.

A `Void` `! ()` call with no `mut`, `Ptr` or handle argument does nothing that Blink can see, so a
pass may delete it. This is why `GC_gcollect` and the other GC switches carry `! State`, not
`! ()`.

## What the premise does not cover

- A false row. A decl that claims `! ()` and reads `errno`, a thread-local buffer, or a C global
  breaks the premise, and a pass that trusts it can miscompile the caller. Examples: an errno
  reader moved above the call that failed, or a stat reader CSE'd across two stat calls. The
  std library has no such reader now: the libc shims return `-errno`, the fs raw ops return
  errno, and the stat producer writes its fields into a `mut out: Bytes`. W0817
  ZeroArgPureForeign flags the zero-arg, non-`Void` `! ()` shape, which is the common form of
  such a reader. A clean W0817 run is not proof that each row is true: hidden state behind an
  argument, such as the cursor of `strtok(NULL, ...)`, has no shape that a lint can see.
- `State`, `Arena` and each other effect in a row. A call with a non-empty row is an ordinary
  call for these passes: it is a write of what its arguments reach, and the pass may not reuse,
  move across or delete it.
