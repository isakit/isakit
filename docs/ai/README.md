# ISAKit documentation

These docs are meant to be read by AI agents. See [docs/human](../human/) for the
human documentation.

---

ISAKit compiles vendor ISA specifications (Arm ASL for AArch64, Intel ISL for
x86-64, and Sail for RISC-V) into small, specialized models. A configuration
describes the machine and selects instructions, the partial evaluator reduces
the specification to exactly those instructions on that machine, and a backend
emits Lean 4 for proofs, SMT-LIB for solvers, or C for simulators.

```
spec (.msgpack) --isakit-import--> dynamic IR --isakit-spec--> static IR --> Lean / SMT-LIB / C
                                                  (config + encoding tree)
```

The `isakit` driver runs the whole pipeline in one process. The developer tools
(`isakit-import`, `isakit-spec`, `isakit-lean`, and the others) run one stage
each, and `isakit --###` prints the commands that reproduce a driver run with
them.

These documents describe the current code. `README.md` at the repository root
is the user-facing introduction, including the build instructions and a worked
Lean proof.

## Using ISAKit

| Task | Read |
|---|---|
| Run the driver, find specifications, list and select encodings | [using/CLI.md](using/CLI.md) |
| Write or change a configuration | [using/Configuration.md](using/Configuration.md) |
| Understand a generated Lean model, including models of ELF functions | [using/Lean.md](using/Lean.md) |
| Structure and write proofs about machine code | [using/Proofs.md](using/Proofs.md) |
| Build and run a C simulator | [using/Simulation.md](using/Simulation.md) |
| Use the SMT-LIB output, including relations of ELF functions | [using/SMT.md](using/SMT.md) |

## Developing ISAKit

| Task | Read |
|---|---|
| Find your way around the source tree and the pipeline | [develop/Architecture.md](develop/Architecture.md) |
| Build, test, regenerate specifications, cut a release | [develop/Workflow.md](develop/Workflow.md) |
| Work on the `ap`, `var`, and `isa` dialects or the importers' output | [develop/IR.md](develop/IR.md) |
| Work on the interpreter, partial evaluator, encoding trees, or reals | [develop/Specialization.md](develop/Specialization.md) |
| Work on the ASL, Intel, or Sail frontends and their spec inputs | [develop/Frontends.md](develop/Frontends.md) |
| Work on the Lean, SMT, or C emitters and the C runtime | [develop/Backends.md](develop/Backends.md) |
| Known gaps and larger projects | [Roadmap.md](Roadmap.md) |

`../human/` holds documents written for human readers.

## Conventions

The source files carry LLVM-style header comments that describe each file, and
these are usually the quickest way to learn what a file does. `CLAUDE.md` gives
the rules for comments and commits. Root-level `PATCH-*.md` files are
git-ignored records of individual changes, and describe the code at the time of
that change.
