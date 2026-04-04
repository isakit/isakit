# ASLKit

ASLKit is a toolkit for working with Arm's Architecture Specification Language
(ASL1) and the AArch64 instruction set architecture. It provides a complete
frontend for parsing, type-checking, and analyzing ASL1 specifications, along
with multiple backends for compilation, simulation, and formal verification.

The goal is to be the LLVM of architecture specifications: a modular,
reusable infrastructure that enables a wide range of tools to be built on top
of the official machine-readable Arm spec.

## Architecture

```
                    ┌──────────────┐
                    │  Arm ISA XML │
                    │  + SysRegs   │
                    │  + Features  │
                    └──────┬───────┘
                           │
                    ┌──────▼───────┐
                    │ asl-extract  │  (Go)
                    └──────┬───────┘
                           │
                    ┌──────▼───────┐
                    │  .asl files  │
                    │  + overrides │
                    └──────┬───────┘
                           │
                    ┌──────▼───────┐
                    │  asl-merge   │
                    └──────┬───────┘
                           │
              ┌────────────▼────────────┐
              │      ASLKit Frontend    │
              │  Lexer → Parser → Sema  │
              │      (C++ library)      │
              └────────────┬────────────┘
                           │
                     Typed AST
                           │
           ┌───────────┬───┴───┬───────────┐
           ▼           ▼       ▼           ▼
      ┌─────────┐ ┌────────┐ ┌─────┐ ┌─────────┐
      │ C/LLVM  │ │  SMT   │ │ HDL │ │Interp / │
      │ Emitter │ │Emitter │ │ Gen │ │ SymExec  │
      └────┬────┘ └───┬────┘ └──┬──┘ └────┬────┘
           │          │         │          │
           ▼          ▼         ▼          ▼
       Simulator   Proofs   Verilog    Analysis
       JIT / DBT   Verify   CIRCT      Oracle
```

## Components

### Extraction (`tools/asl-extract`)

A Go tool that extracts ASL1 pseudocode from Arm's XML distribution:

- Parses the ISA XML files and extracts instruction decode/execute semantics,
  wrapping each encoding in a proper `func` declaration with bit unpacking
  from the instruction encoding diagram.
- Extracts shared pseudocode (1,769 library functions).
- Extracts system register definitions with typed bitfield layouts.
- Extracts the `Feature` enumeration from Arm's Features.json.

### Merging (`tools/asl-merge`)

Merges multiple ASL files with override support. Later files replace earlier
declarations with the same name. This is how the userspace memory model
overrides are applied on top of the full architectural spec.

### Frontend (`lib/Lexer`, `lib/Parser`, `lib/AST`, `lib/Sema`)

A C++ library implementing the ASL1 frontend:

- **Lexer**: tokenizes ASL1 source per the DDI0626 lexical specification.
- **Parser**: recursive descent parser producing a typed AST. Handles the full
  ASL1 grammar including expressions with Pratt-style precedence climbing,
  statements, declarations, accessors, and type definitions.
- **AST**: tree representation of ASL1 programs. Expression nodes are annotated
  with resolved type information after the Sema pass.
- **Sema**: type checker that builds a global environment (types, functions,
  accessors, globals, enum values) and annotates every expression with its
  resolved type. Handles function overloading, accessor getter/setter
  disambiguation, and type parameter resolution.

### Runtime (`runtime/aslrt.h`)

A C header-only library providing the runtime support for compiled ASL:

- `bv_t`: bitvector type supporting widths up to 64 bits.
- ASL standard library functions (`UInt`, `SInt`, `Zeros`, `ZeroExtend`,
  `AddWithCarry`, shifts, etc.).
- CPU state: flat register file and linear memory model.

### Overrides (`isa/overrides`)

ASL files providing simplified implementations for userspace simulation.
Sourced from herdtools7, these replace the full architectural memory model,
privilege checks, and translation with flat linear equivalents:

- `patches.asl`: core simplifications (no EL2/EL3, little-endian, nop
  alignment checks, flat register file).
- `patches-std.asl`: identity address translation (no MMU).
- `physmem-std.asl`: flat physical memory with exclusive monitor.
- `implementations.asl`: feature configuration, SP accessor, barriers.
- `type-checking-implementations.asl`: stubs for implementation-defined
  functions.

## Planned Backends

### C Emitter

Compile ASL functions to C code linking against `aslrt.h`. Each ASL function
becomes a C function operating on bitvector and integer types. The generated
code is portable, debuggable, and can be compiled with any C compiler.

Use cases: instruction-level simulation, test vector generation, reference
oracle for hardware validation.

### SMT Emitter

Compile individual instruction semantics to SMT-LIB bitvector formulas.
Inlines the transitive closure of shared pseudocode calls, unrolls bounded
loops, and maps ASL operations to SMT bitvector theory.

Use cases: formal verification of user-level and kernel code against the
ISA spec, equivalence checking between instruction encodings, proving
properties of instruction sequences.

### Hardware Generator

Lower ASL instruction semantics to hardware description languages or CIRCT
dialects. Generate synthesizable decode logic from encoding tables and
execution units from the execute pseudocode.

Use cases: processor generation, RTL verification against the spec,
microarchitecture exploration.

### JIT / DBT

Compile ASL instruction semantics to native code via LLVM for dynamic binary
translation. The spec-derived semantics guarantee correctness by construction.

Use cases: verified JIT compilation, cross-ISA dynamic binary translation,
instrumentation.

## Relationship to Other Projects

- **herdtools7/aslref**: Arm's OCaml reference implementation. ASLKit's
  extractor and overrides are compatible with herdtools7's bundler output.
  The ASL1 formal semantics in DDI0626 is the shared specification.
- **CIRCT**: LLVM's hardware compiler infrastructure. ASLKit's hardware
  backend would target CIRCT's dialects for synthesis and verification.
- **Isla**: A symbolic execution engine for Sail. ASLKit's SMT backend
  serves a similar purpose but operates directly on ASL1 rather than
  requiring translation to Sail.

## Building

```sh
# Extract the spec
cd isa && ./extract.sh

# Build the C++ tools
cmake -S . -B build && cmake --build build

# Parse the full spec
build/tools/asl-parse/asl-parse --sema isa/extracted/*.asl isa/overrides/*.asl

# Merge into a single file with userspace overrides
build/tools/asl-merge/asl-merge \
  isa/extracted/features.asl \
  isa/extracted/shared_pseudocode.asl \
  isa/extracted/sysregs.asl \
  isa/overrides/*.asl \
  isa/extracted/instructions/*.asl \
  -o merged.asl
```
