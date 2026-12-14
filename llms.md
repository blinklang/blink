# Blink

> Blink is a statically-typed, effect-tracked programming language that compiles to C. Designed for AI-first development: minimal syntax, no semicolons, universal string interpolation, algebraic effects, and contracts.

Targets native binaries via C codegen.

## Install

**Binary** (Linux/macOS): download from [GitHub Releases](https://github.com/blinklang/blink/releases/latest) and place on PATH.

**Docker**:
```
docker pull ghcr.io/blinklang/blink:latest
docker run --rm -v "$PWD":/workspace ghcr.io/blinklang/blink run myfile.bl
```

Tags: `latest`, `0.64`, `0.64.0` (semver). Image is `debian:bookworm-slim` with `gcc`, `zig`, `blink`, and `libgc-dev`.

## Read the Reference

Read the reference before you write Blink code. Blink differs from other languages, and the reference lists where.

- `blink llms --full`: the core reference. Read it first. It holds the syntax, the types, the type rules, the effects and the common errors.
- `blink llms --list`: print the title of every topic.
- `blink llms --topic <name>`: print the topics whose title holds the name. For example `blink llms --topic ffi`, `--topic list`, `--topic json`, `--topic arena`, `--topic breaking`.
- `blink query <file> --fn <name>`: print the signature of one function.
- `blink doc <module>`: print the API of a standard library module.

## Topics

Core reference: syntax, types, type rules, operators, imports, annotations, effects, `with`, traits, common errors.

Topics: `ffi`, `build`, `emit`, `daemon`, `trace`, `arena`, `generics`, `patterns`, `literals`, `state`, `imports`, `annotations`, `effects`, `closeable`, `builtin`, `namespace`, `string`, `list`, `map`, `set`, `bytes`, `char`, `float`, `option`, `result`, `iterator`, `stringbuilder`, `template`, `integer`, `duration`, `instant`, `monotonic`, `date`, `process`, `json`, `cli`, `standard`, `facts`, `breaking`, `new`.

## Docs

- [Full LLM Reference](llms-full.md): the core reference
- [Language Topics](llms-topics.md): the topics `blink llms --topic` prints
- [Language Spec Index](SPEC.md): Design decisions, philosophy, detailed specification
- [Syntax & Closures](sections/02_syntax.md): fn, let, match, strings, closures, annotations
- [Types & Generics](sections/03_types.md): Structs, enums, generics, traits, tuples
- [Effects & Concurrency](sections/04_effects.md): Effect system, handlers, capabilities, async
- [Modules & FFI](sections/07_trust_modules_metadata.md): Imports, modules, all 15 annotations

## Examples

- [Hello World](examples/hello.bl): CLI args, string interpolation, effects
- [Todo App](examples/todo.bl): Structs, enums, traits, Result, pattern matching, tests
- [Calculator](examples/calculator.bl): Recursive ADTs, contracts, refinement types
- [FizzBuzz](examples/fizzbuzz.bl): Basic control flow
- [Web API](examples/web_api.bl): HTTP server with effects

## Optional

- [Tooling](sections/06_tooling.md): Compiler daemon, LSP, formatter, test framework, package manager
- [Contracts](sections/03b_contracts.md): Refinement types, @requires/@ensures, verification
- [Memory & Errors](sections/05_memory_compile_errors.md): GC, arenas, compilation, diagnostics
