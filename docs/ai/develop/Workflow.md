# Development workflow

## Building

The root `README.md` gives the full commands. In short, LLVM with MLIR is built
into `build/llvm`, CIRCT into `build/circt`, and ISAKit into `build/isakit`.
LLVM needs `-DLLVM_TARGETS_TO_BUILD="AArch64;RISCV;X86"`, since `isakit --asm`
links the assemblers of the three architectures. With fewer targets ISAKit
still builds, and `--asm` reports the missing target.

```
cmake --build build/isakit
```

Binaries go to `build/isakit/bin`, and the installed layout (resource
directory with the sysroot, the Lean library, and the runtime) to
`build/isakit/share/isakit`.

## Testing

Tests are lit tests under `test/`, one directory per component, with suffixes
`.mlir`, `.asl`, `.isa`, `.sail`, and `.test`. `Inputs/` directories are not
run as tests.

```
cmake --build build/isakit --target check-isakit
build/llvm/bin/llvm-lit -v build/isakit/test/Specialize   # a subset
```

Many tests need external tools or specifications and are skipped unless the
corresponding lit feature is available (see `test/lit.cfg.py`).

| Feature | Requires |
|---|---|
| `lean` | `lake` on the PATH. The Lean library is built before the tests. |
| `z3` | `z3` on the PATH |
| `aslref`, `arm-asl` | `setup-aslref.sh` has run |
| `iii`, `iii-serialize`, `intel-sdm` | `setup-intel.sh` has run |
| `sail`, `sail-riscv` | `setup-sail.sh` has run |
| `riscv-tests` | `setup-riscv-tests.sh` has run |
| `c-compiler`, `aarch64-cc`, `riscv-cc`, `x86_64-cc`, `x86_64-linux` | host and cross compilers for runtime and simulator tests |

The main kinds of test are:

* Differential tests of the interpreter against the reference interpreters
  (`aslref`, `iii`) over their test corpora.
* `--check=N` tests that compare specialized roots with interpreter mode on
  random inputs. `--lean-tests` and `--c-checks` do the same for the
  generated Lean and C.
* Lean tests that elaborate models and prove small theorems, and SMT tests
  that check relations with Z3.
* Simulator tests that run real programs on generated C models.

When changing the specializer or a backend, run the tests of that component
first, then the whole suite with every available feature.

## Specifications

`setup-aslref.sh`, `setup-intel.sh`, and `setup-sail.sh` check out each
frontend and specification at pinned commits into `external/`, build the
frontend, and write the serialized specification, its encoding tree, and its
notices there. The AArch64 and x86-64 steps after the frontend build are
`spec/aarch64/generate.sh` and `spec/x86_64/generate.sh`, which
`isakit-sysroot` also runs, and `setup-aslref.sh tools` and
`setup-intel.sh tools` stop after building the frontend. `setup-intel.sh` and
`setup-sail.sh` create their own opam switches, and `setup-aslref.sh` uses the
current opam environment, which needs dune, menhir, zarith, msgpck, and logs. Sail needs `z3` on the PATH. See
[Frontends.md](Frontends.md).

CMake copies the serialized specifications into the build tree's sysroot.
`dist/sysroot.sh DIR [setup|assemble]` builds a standalone sysroot without
building ISAKit. `setup` runs the setup scripts, `assemble` copies the results
from `external/` and the configurations from `spec/`, and both run when no step
is given. `ARCHS` limits both to some of `aarch64`, `riscv64`, `riscv32`, and
`x86_64`.

## Releases

`dist/release.sh STEP...` builds a release. `toolchain` runs
`dist/toolchain.sh` to build LLVM, MLIR, and CIRCT into a prefix, `isakit`
builds and stages ISAKit against it, `frontend` runs `dist/frontend.sh`, and
`package` adds the frontends to the staging directory and writes the toolchain
tarball and the sysroot tarball. The sysroot tarball
holds only the RISC-V specification, because the Arm and Intel licenses do not
allow redistributing theirs, and it is separate from the toolchain because the
specification has its own license. `dist/frontend.sh DIR` collects `aslref` and `iii-serialize`, which
the setup scripts build, with their non-system shared libraries, together with
`isakit-sysroot` and the scripts and committed herdtools7 files it uses, so
that a release generates the AArch64 and x86-64 specifications instead of
shipping them. `dist/smoke-test.sh TARBALL SYSROOT_TARBALL` unpacks both
tarballs in an empty directory, checks that the frontends depend only on
bundled and system libraries and that the sysroot tarball has no AArch64 or
x86-64 specification, runs `isakit-sysroot`, and checks that the driver
assembles an instruction and produces a Lean project for each architecture.
GitHub workflows in `.github/workflows` run CI (`ci.yml`), build the AArch64
specification for CI (`spec.yml`), the RISC-V specification (`riscv-spec.yml`),
the frontends (`frontend.yml`), and the toolchain, and publish releases.

## Conventions

`CLAUDE.md` has the rules for comments, commits, and the review loop. Commits
are title-only, at most 50 characters, prefixed with `[component]`, and go to
`master`.
