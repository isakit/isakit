# Architecture

ISAKit is an MLIR-based compiler built on LLVM, MLIR, and CIRCT (a submodule
in `circt/`, which carries LLVM in `circt/llvm`). Parsing and type checking of
specifications come from the vendors' own tools. Generic transformations come
from upstream MLIR, and bitvector canonicalization and SMT lowering come from
CIRCT.

## Principles

* Import faithfully, decide representations later. The importers never choose
  bit widths or encodings, and every bitvector in the dynamic IR has a runtime
  width. The specializer makes widths concrete.
* Specialization is total or it fails loudly. After specialization every
  bitvector has a concrete width and every integer a proven range, or an error
  names the problem.
* Every semantic step is checked against an interpreter. The interpreter is the
  same evaluation core that the partial evaluator extends.

## Pipeline

```
vendor tool + isakit serializer
  aslref (herdtools7 fork)   iii-serialize (isa-tools)   sail -plugin (sail-plugin/)
            \                        |                        /
             +---------- serialized typed AST (.msgpack) ----+
                                     |
          lib/ASL, lib/Intel, lib/Sail     readers into C++ ASTs
          lib/ASLImport, lib/IntelImport, lib/SailImport
                                     v
                 dynamic IR (ap, var, isa, func, cf, hw.struct)
                                     |
          lib/Specialize      configuration + encoding tree
                              partial evaluation, then canonicalize and cse
                                     v
            static IR (func, cf, arith, comb, hw, isa.cut, isa.enum)
                                     |
          lib/Model           shared state, outcomes, and preparation
                                     |
          lib/Lean            lib/SMT              lib/C
                v                v                   v
          Model.lean        relation.smt2     model.c + runtime/
```

## Source layout

| Path | Contents |
|---|---|
| `include/isakit/`, `lib/` | headers and libraries, one directory per component |
| `lib/ASL`, `lib/Intel`, `lib/Sail` | MessagePack readers and AST printers |
| `lib/ASLImport`, `lib/IntelImport`, `lib/SailImport` | importers from ASTs to the dynamic IR |
| `lib/Dialect/{AP,Var,ISA}` | the dialects, with exact arithmetic in `AP/Arith.cpp` |
| `lib/Specialize` | configurations, encoding trees, the interpreter, and the partial evaluator |
| `lib/Model` | preparation and the state and outcome interface shared by the backends |
| `lib/Lean`, `lib/SMT`, `lib/C` | emitters |
| `tools/isakit` | the driver, including program mode and x86-64 length decoding |
| `tools/isakit-*` | developer tools, one stage each |
| `lean/` | the `Isakit` Lean support library |
| `runtime/` | the C user-mode and system-mode runtimes and SoftFloat |
| `spec/{aarch64,riscv,x86_64}` | configurations, encoding-tree generators, Sail roots, and the x86-64 supplement and extraction scripts |
| `sail-plugin/` | OCaml Sail plugin that serializes the AST and encoding tree |
| `setup-*.sh` | scripts that build each frontend and serialized specification into `external/` |
| `dist/` | toolchain, sysroot, and release scripts |
| `test/` | lit tests, one directory per component |
| `external/` | git-ignored checkouts and serialized specifications |

## Developer tools

| Tool | Stage |
|---|---|
| `isakit-ast` | print a serialized ASL or Intel AST |
| `isakit-sail-ast` | print a serialized Sail AST |
| `isakit-import` | serialized AST to dynamic IR, format detected from the header |
| `isakit-run` | run `main` of dynamic IR in interpreter mode (exit 1 dynamic error, 3 internal error, 4 resource error) |
| `isakit-spec` | dynamic IR and configuration to static IR (`--only`, `--keep-going`, `--check`) |
| `isakit-opt` | `mlir-opt` with the ISAKit and CIRCT dialects registered |
| `isakit-lean`, `isakit-smt`, `isakit-c` | static IR to a model |

`isakit --###` prints the sequence of these tools equivalent to a driver run.
