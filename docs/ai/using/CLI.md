# The isakit driver

`isakit` (`tools/isakit/isakit.cpp`) runs the pipeline from a specification to a
model in one process. `isakit --help` lists every option.

## Inputs

The specification comes from one of three places.

* `--target=ARCH[-RELEASE]` finds the serialized specification and its encoding
  tree in the sysroot. The architectures are `aarch64`, `x86_64`,
  `riscv64`, and `riscv32`. Without a release, the newest release in the sysroot is used.
* `--spec=FILE` takes a serialized AST (`.msgpack`) or a module of dynamic IR
  (`.mlir`, `.mlirbc`). Selections by encoding then also need
  `--encodings=FILE`.
* A positional argument is a module of static IR, which skips specialization
  and only runs a backend.

## The sysroot

The sysroot has one directory per architecture.

```
sysroot/
  aarch64/
    aarch64-2026-06.msgpack           serialized specification
    aarch64-2026-06-encodings.json    encoding tree
    configs/                          the configurations of spec/aarch64
    notices/                          licenses of the specification sources
  riscv64/ ...
  riscv32/ ...                        the specification of riscv64, with the
                                      encoding tree and configurations of RV32
  x86_64/ ...
```

`isakit` looks for it at `share/isakit/sysroot` next to its installation, or at
`--sysroot` or `$ISAKIT_SYSROOT`. `isakit --print-sysroot` prints the directory
in use, so a shipped configuration is
`$(isakit --print-sysroot)/aarch64/configs/linux-user.yaml`. In a build tree
the sysroot is `build/isakit/share/isakit/sysroot`. The resource directory
(`--print-resource-dir`) also holds the Lean support library and the C runtime
that `--lean-project` and `--c-project` copy.

A release installs `isakit-sysroot`, which generates the AArch64 and x86-64
specifications instead of shipping them. It downloads the Arm XML release from
developer.arm.com and fetches the Intel SDM from GitHub at the revisions the
release pins, runs the bundled frontends (`libexec/isakit/aslref` and
`libexec/isakit/iii-serialize`), and replaces the directory of each
architecture in the sysroot. `isakit-sysroot [--sysroot=DIR] [aarch64|x86_64...]`
writes to the sysroot that `isakit --print-sysroot` reports unless `--sysroot`
names another, and needs curl, git, make, python3, and tar.

## Outputs

The backend is chosen with `--emit=mlir|lean|smt|c` or from the extension of
`-o`.

| Option | Effect |
|---|---|
| `-o FILE.lean`, `--namespace=NS` | Lean model in namespace `NS` (may be dotted) |
| `--lean-project=DIR` | Lake project with the model and the `Isakit` library, built with `lake build` |
| `--emit=lean-state` | Lean module of the state that the configuration declares (see [Lean.md](Lean.md)) |
| `--lean-state=MODULE` | Lean model that imports its state from such a module |
| `--lean-tests=N` | append N `#guard` checks of the model against the interpreter |
| `-o FILE.smt2`, `--root=NAME` | SMT-LIB relation of one root, or of the step of every root without `--root` (see [SMT.md](SMT.md)) |
| `--steps=N` | SMT-LIB step relation over N steps |
| `--flat-memory` | SMT-LIB relation whose environment is a flat memory of bytes |
| `--smt-prefix=P` | SMT-LIB relation whose symbols start with `P` and that sets no logic, for concatenating relations |
| `-o FILE.c`, `--c-parts=N` | C model, with roots spread over N files |
| `--emit=c` without `-o` | C model on standard output, as one source with the header inline |
| `--c-project=DIR` | C model, a runtime, and a Makefile that builds `isakit-user` |
| `--c-runtime=system` | with `--c-project`, the system-mode runtime of AArch64 or RISC-V, which builds `isakit-system` |
| `--c-checks=N` | program that checks the C model against the interpreter |
| `-o FILE.mlir` | static IR |

## Selecting instructions

A configuration (`--config`, see [Configuration.md](Configuration.md))
describes the machine and usually selects the encodings. These options help
with selection.

* `--select=SELECTOR` adds a selection, given as a bit pattern such as
  `'1 0 0 100010 0 xxxxxxxxxxxx 00010 00011'` or as the name of an encoding,
  encoding class, or group of the tree. It may be repeated.
* `--encodings-of=SELECTOR` prints what a selector selects and exits.
* `--list` prints the roots that the configuration and `--select` expand to
  and exits.
* `--program=ELF --symbol=NAME` selects every distinct instruction of a
  function of an AArch64, RISC-V, or x86-64 ELF file and adds the program
  definitions to a Lean model (see [Lean.md](Lean.md)), or makes the steps of
  an SMT-LIB relation fetch the instructions of the program (see
  [SMT.md](SMT.md)). They replace the `encodings` and `functions` of the
  configuration, and `--select` adds other encodings. `--symbol` may be
  repeated for functions of one section.

Marking many encoding bits free gives a larger model. Fix the bits you do not
need to vary.

## Single instructions

`--inst` and `--asm` select instructions of `--target` in place of the
selections of the configuration, so that one command prints the semantics of
an instruction.

```
isakit --target=aarch64 --asm='add x3, x2, #5'
isakit --target=riscv64 --inst=00558513 --emit=smt
isakit --target=x86_64 --inst='48 01 d8' --list
```

* `--inst=HEX` is the value of the instruction word for AArch64 and RISC-V,
  where a RISC-V value whose two lowest bits are not both set is a compressed
  instruction of 16 bits, or the bytes in memory order for x86-64. Spaces and
  underscores are ignored.
* `--asm=TEXT` is assembled by the LLVM assembler of the architecture, and
  each instruction it produces is selected. Statements are separated by `;`
  or newlines. AArch64 accepts every extension LLVM knows, RISC-V accepts the
  extensions of RVA23U64, or for `riscv32` those of the hart of
  `spec/riscv/rv32`, and keeps each instruction in the form written, and
  x86-64 takes Intel syntax unless the text contains `%`, which marks AT&T
  syntax. An instruction that refers to a symbol is an error, so a branch
  takes its offset as a number.

Both options may be repeated, and `--inst` values come before `--asm` ones.
The configuration is `<sysroot>/<arch>/configs/linux-user.yaml` unless
`--config` names another, and only its machine description is used: its
classes and exclusions still apply, so an instruction they leave out, such as
an SVE instruction under the AArch64 linux-user configuration, is an error.
Pass a configuration such as `el0.yaml` to include it. A root takes the name
of its encoding, or the name of its word or bytes when an earlier root has
that encoding. `--list` prints the encoding that each instruction decodes to
without specializing.

## Checking and debugging

* `--check=N` compares each root of the static IR with interpreter mode on N
  random inputs (`--seed` sets the seed).
* `--run` runs `main` of the specification in interpreter mode.
* `--no-simplify` keeps the static IR as built.
* `--save-temps[=DIR]` writes the intermediate modules.
* `-v` prints the resources and the time of each stage.
* `--###` prints the developer-tool commands that reproduce the run. Use this to
  bisect a failure to one stage.

A root that never reaches `Retired` usually needs a feature the configuration
does not implement, or always traps under it. `isakit --list` and the outcomes
of the generated model show which roots are affected.
