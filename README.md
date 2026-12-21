# ISAKit

ISAKit provides scalable compiler infrastructure for doing formal methods work
with authoritative, vendor-supplied instruction set architecture (ISA)
specifications. It is an MLIR-based compiler for ISA specification languages
that can convert semantics into Lean and SMT-LIB for use in interactive and
automated proofs, or C for simulation and testing. ISAKit uses partial
evaluation to reduce large specifications to just the necessary semantics on a
case-by-case basis, making it possible to use official specifications for ISA
semantics in proofs.

ISAKit supports Arm's Architecture Specification Language (ASL), Intel's ISA Specification
Language (ISL), and Sail, and can
process the official specifications for AArch64, x86-64, and RISC-V. It is
built on top of [MLIR](https://mlir.llvm.org/) and
[CIRCT](https://circt.llvm.org/) from the LLVM project.

---

![ISAKit compiler pipeline](assets/pipeline.svg)

---

Now that formal verification of machine code is becoming more widespread thanks
to AI agents, we should be using a standardized set of ISA semantics for our
proofs that are derived from official vendor sources via optimized
tools, and the goal of ISAKit is to provide those tools.

For example, ISAKit's generated Lean semantics of the AArch64 ISA can be used
to prove that a snippet of AArch64 assembly code in a cryptography library
exactly implements a set of mathematical operations specified in Lean.

ISAKit is currently heavily in development and has not been used extensively in
practice. Please use it and report your feedback.

# Features

* Powerful optimizations. ISAKit is built on top of MLIR's built-in
optimization passes, as well as CIRCT's extensive combinational logic
canonicalizations and simplifications.

* First-class partial evaluation. You specify the encodings to evaluate,
including with arbitrary bits marked symbolic, and ISAKit will generate the
semantics based on aggressive partial evaluation of the ISA specification.
This makes it tractable to get small Lean/SMT outputs if you only need a
subset of the specification's semantics.

* Fast compilation (within reason). Generating individual instruction semantics
from the Arm specification takes ~1s. Generating a user-level ISA simulator
from the AArch64 spec takes a minute or two. In general, ISAKit can process and
optimize large ISA specifications at practical speeds.

# Examples

## AWS-LC Lean Proofs and LLVM Equivalence

Beyond some simple examples listed below, we also have some larger demos:
    
1. [isakit/aws-lc-proofs](https://github.com/isakit/aws-lc-proofs): Example
Lean proofs of the correctness of various routines from the
[AWS-LC](https://github.com/aws/aws-lc) cryptography library. This demo
showcases ISAKit on AArch64 and x86-64 production-grade cryptography software.

2. [isakit/llvm-equiv](https://github.com/isakit/llvm-equiv): Example SMT proofs that
perform cross-ISA equivalence checks on LLVM code generation. This demo uses an
SMT solver to prove that the x86-64, AArch64, and RISC-V instructions generated
by LLVM for various functions are all equivalent.

## Simple Queries

You can make simple queries with the `isakit` tool to get familiar with it. As
an example, we'll generate the C semantics of a concrete `add` instruction (use
`--emit=smt` or `--emit=lean` for other backends). The output shown here has
been slightly abbreviated, the full output defines some types for the machine
state, and some helper functions for decoding/execution.

```
$ isakit --target=aarch64 --asm='add x3, x2, #5' --emit=c
```
```c
// ...
isakit_outcome isakit_root_ADD_64_addsub_imm(struct isakit_state *s, uint32_t instr) {
  isakit_b64 a0 = s->R.e[2];
  isakit_b64 v0;
  v0 = (a0 + ((isakit_b64)0x5ULL));
  s->R.e[3] = v0;
  return ISAKIT_OUTCOME_Retired;
}
// ...
```

You can ask for the binary encoding (and additional information):

```
$ isakit --target=aarch64 --asm='add x3, x2, #5' --list
ADD_64_addsub_imm  10010001000000000001010001000011  ADD (immediate), 64-bit  ADD <Xd|SP>, <Xn|SP>, #<imm>{, <shift>}
```

You can ask for the semantics with certain bits in the encoding marked as
symbolic, for example the add instruction from above but with a symbolic
immediate instead of `5`:

```
$ isakit --target=aarch64 --select='1 0 0 100010 0 xxxxxxxxxxxx 00010 00011' --emit=c
```
```c
// ...
isakit_outcome isakit_root_ADD_64_addsub_imm(struct isakit_state *s, uint32_t instr) {
  isakit_b12 a0 = ((isakit_b12)(instr >> 10));
  isakit_b64 a1 = s->R.e[2];
  isakit_b64 v0;
  isakit_b64 v1;
  v0 = ((((isakit_b64)(((isakit_b52)0))) << 12) | ((isakit_b64)(a0)));
  v1 = (a1 + v0);
  s->R.e[3] = v1;
  return ISAKIT_OUTCOME_Retired;
}
// ...
```

You can mark any bit symbolic. If you mark all bits as symbolic, you'll end up
with a [full ISA simulator](#simulation). However, by default `--select` uses
no configuration for setting implementation-defined values from the spec,
preventing the specializer from generating the full model without more
information. We currently provide user-level cuts of the ISA (see the [AArch64
configs](spec/aarch64)), so for example to get a full user-level ISA simulator
you can use the [linux-user](spec/aarch64/linux-user.yaml) config, which sets
the encoding to all `xxx`, but also specifies the implementation-defined values
and features necessary to get usable semantics.

## Lean Proof Example

Here is how you would prove that `ADD X3, X2, #n` results in a machine state of
`X3 = X2 + n`.

<details>
<summary>Show example</summary>

First you start by making a configuration that identifies the specification
state you are interested in.

```yaml
features:
  default: false
pinned:
  PSTATE.nRW: '0'
  PSTATE.EL: '00'
  PSTATE.SP: '0'
encodings:
  - encoding: '1 0 0 100010 0 xxxxxxxxxxxx 00010 00011'
    name: add_x3_x2
```

Be careful, if you mark too much as symbolic you can end up with a full AArch64
ISA simulator in Lean, which would be impractical for this example.

```
isakit --target=aarch64 --config=add.yaml --namespace=A64 -o A64.lean
```

This generates a Lean model.

```lean
structure State where
  R : (BitVec 5 → BitVec 64)

def add_x3_x2 {E : Type} [Env E] (s : State) (e : E) (enc : BitVec 32) : Result E :=
  let x0 : BitVec 12 := enc.extractLsb' 10 12
  let x1 : BitVec 64 := s.R (2#5)
  let x2 : BitVec 64 := (0#52) ++ x0
  let x3 : BitVec 64 := x1 + x2
  { outcome := Outcome.Retired, state := { s with R := (Isakit.update s.R (3#5) x3) }, env := e }

def step {E : Type} [Env E] (s : State) (e : E) (instr : BitVec 32) : Result E :=
  if instr &&& 0xFFC003FF#32 == 0x91000043#32 then A64.add_x3_x2 s e instr else
  { outcome := .Undecoded, state := s, env := e }
```

You can run a command to directly generate a Lean project for this:

```
isakit --target=aarch64 --config=add.yaml --namespace=A64 --lean-project=a64
cd a64 && lake build
```

Then write a proof that, from any state and for any `n`, the instruction sets
`X3` to `X2 + n` and leaves every other register unchanged:

```lean
theorem add_x3_x2_spec {E : Type} [Env E] (s : State) (e : E) (n : BitVec 12) :
    let r := step s e (0x91000043#32 ||| n.setWidth 32 <<< 10)
    r.outcome = .Retired ∧
    r.state.R 3 = s.R 2 + n.setWidth 64 ∧
    ∀ i, i ≠ 3 → r.state.R i = s.R i := by
  have decode : (0x91000043#32 ||| n.setWidth 32 <<< 10) &&& 0xFFC003FF#32 =
      0x91000043#32 := by bv_decide
  have imm : (0x91000043#32 ||| n.setWidth 32 <<< 10).extractLsb' 10 12 = n := by
    bv_decide
  simp [step, add_x3_x2, decode, imm, Isakit.update_apply]
  constructor
  · bv_decide
  · intro i h; simp [h]
```

</details>

## Simulation

ISAKit can also generate a C simulator from the specification. This takes 1m15s
on my desktop and generates ~3.5M lines of C.

<details>
<summary>Show example</summary>

```
isakit --target=aarch64 \
    --config=$(isakit --print-sysroot)/aarch64/configs/linux-user.yaml \
    --c-project=a64-sim
make -C a64-sim -j$(nproc)
```

Building the simulator requires clang 18 or newer for `_BitInt` support (on
AArch64 hosts, with `-Xclang -fexperimental-max-bitint-width=8388608`). The
result is a single executable, `a64-sim/isakit-user`. The simulator uses
a small Linux runtime like `qemu-user` that provides a small set of Linux
system calls so it can run simple Linux binaries.

Now you can compile and run a hello world program as a static AArch64 executable:

```c
#include <stdio.h>

int main(void) {
  printf("Hello, world!\n");
  return 0;
}
```

```
aarch64-linux-gnu-gcc -static -O2 hello.c -o hello
./a64-sim/isakit-user ./hello
```

This should print `Hello, world!`.

</details>

Generated simulators have been tested on the GCC torture suite and a subset of
the LLVM test suite (programs that don't run too long), as well as CoreMark.
See [isakit/isakit-test-suite](https://github.com/isakit/isakit-test-suite) for
details. Once full-system simulation is implemented and tested it will also be
possible to generate a full-system simulator that boots Linux.

# Specifications

Each specification is processed by an official frontend tool
(sometimes with modifications) that emits a serialized AST in the MessagePack
format that is then imported by ISAKit. The specification is also accompanied
by an encoding tree file that specifies how instruction encodings are mapped to
constructs in the specification language.

ISAKit uses a sysroot to manage specifications. You can download a prebuilt
ISAKit sysroot from the releases, which includes the serialized specification
and encoding tree for RISC-V, plus prebuilt tools to build them yourself for
the AArch64 and x86-64 specifications (due to restrictive redistribution terms
from Arm and Intel).

The AArch64 specification is ISAKit's most mature and best-supported
specification.

Support for x86-64 is limited by incomplete parts in Intel's official release
(it is in preview), which does not type-check even with the official tooling.
We provide a supplement to the x86-64 specification (see
`spec/x86_64/supplement`) to make the base ISA and several extensions work (up
to most of x86-64-v3), although we do not provide an Intel ISL implementation of the
floating point core, and there are still missing extensions. Hopefully Intel
will release more in the future, allowing us to delete that code.

Support for RISC-V has not been tested as extensively due to lack of demand
(but we are not opposed to adding more support).

| | AArch64 | x86-64 | RISC-V |
|---|---|---|---|
| Source | [Arm](https://support.arm.com/architectures/a-profile-architecture#Downloads) | [intel/SDM](https://github.com/intel/SDM) | [sail-riscv](https://github.com/riscv/sail-riscv) |
| Language | [Arm ASL](https://developer.arm.com/Architectures/Architecture%20Specification%20Language) | [Intel ISL](https://intel.github.io/SDM/chapter/ISA_LRM.html) | [Sail](https://rems-project.github.io/sail/) |
| Size | 199K lines | 229K lines + 1.7K supplement | 27K lines |
| Frontend | [`aslref`](https://github.com/herd/herdtools7) | [`iii`](https://github.com/IntelLabs/isa-tools) | [Sail](https://github.com/rems-project/sail) |
| Core FP semantics | In the spec | External | External |

The x86-64 and RISC-V specifications do not provide a specification of the core
floating point semantics used to implement floating point instructions. When
generating simulators, ISAKit connects the functionality to an external
SoftFloat library. For Lean/SMT support we would likely need to extend the
specifications with FP semantics or wait for vendors to do this (as Arm has
already done).

# Setup

## Prebuilt release

A prebuilt release of the ISAKit tool is available for download from the GitHub
releases. ISAKit uses a sysroot location to store the serialized
specifications. The sysroot must be in `share/isakit/sysroot` in the downloaded
toolchain directory (or otherwise specified via `--sysroot` or
`ISAKIT_SYSROOT`).

Since the x86-64 and AArch64 specifications are restrictive regarding
redistribution, we provide prebuilt tools to process them into the ISAKit
serialized format instead of providing the prebuilt specifications themselves
(it would be great to get a license from Arm/Intel allowing redistribution of
certain specification snapshots, like Sail appears to have). The
`isakit-sysroot` binary can automatically download the specifications from the
vendor and process them into the ISAKit format.

We recommend downloading the release with curl (at least on macOS, to avoid
binary quarantining).

```sh
curl -LO https://github.com/isakit/isakit/releases/download/TAG/isakit-X-Y-Z.tar.xz
curl -LO https://github.com/isakit/isakit/releases/download/TAG/isakit-X-sysroot.tar.xz
tar -xJf isakit-X-Y-Z.tar.xz
tar -xJf isakit-X-sysroot.tar.xz # contains the RISC-V spec
mv isakit-X-sysroot isakit-X-Y-Z/share/isakit/sysroot
isakit-X-Y-Z/bin/isakit-sysroot # builds the AArch64 and x86-64 specs
```

You can check where `isakit` looks for the sysroot with `isakit
--print-sysroot`.

## Building from source

```
git submodule update --init --recursive
```

### Build the specifications (optional)

To build the default sysroot from source instead of using the prebuilt one,
run the setup scripts before configuring ISAKit.

```
./setup-aslref.sh
./setup-sail.sh
./setup-intel.sh
```

To build the specification processing tools and the sysroot from source and add
it to a prebuilt toolchain, run

```
dist/sysroot.sh isakit-0.1.0-linux-x86_64/share/isakit/sysroot
```

### Build LLVM/MLIR

```
cmake -G Ninja -S circt/llvm/llvm -B build/llvm \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DLLVM_ENABLE_LLD=ON \
    -DLLVM_ENABLE_ASSERTIONS=ON \
    -DLLVM_ENABLE_PROJECTS=mlir \
    -DLLVM_TARGETS_TO_BUILD=host \
    -DLLVM_INCLUDE_TESTS=OFF \
    -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DLLVM_INCLUDE_EXAMPLES=OFF \
    -DMLIR_INCLUDE_TESTS=OFF
cmake --build build/llvm
```

### Build CIRCT

```
cmake -G Ninja -S circt -B build/circt \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DLLVM_ENABLE_LLD=ON \
    -DLLVM_ENABLE_ASSERTIONS=ON \
    -DMLIR_DIR=$PWD/build/llvm/lib/cmake/mlir \
    -DLLVM_DIR=$PWD/build/llvm/lib/cmake/llvm
cmake --build build/circt
```

### Build ISAKit

```
cmake -G Ninja -S . -B build/isakit \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DLLVM_ENABLE_LLD=ON \
    -DMLIR_DIR=$PWD/build/llvm/lib/cmake/mlir \
    -DCIRCT_DIR=$PWD/build/circt/lib/cmake/circt
cmake --build build/isakit
```

# FAQ

## How does this compare with Sail?

Sail is a language for writing ISA specs and a compiler toolchain for that
language. Sail has been a pioneer in the space of formal ISA specification languages and
ISAKit is compiler infrastructure to make use of such languages, namely Arm
ASL, Intel ISL, and Sail.

Sail is overall designed to produce whole-model outputs, where the entire
specification is converted to Lean/Rocq/Isabelle as monadic definitions, though
there is tooling built on Sail such as Isla that can be used to symbolically
evaluate instructions and produce specialized semantic traces. ISAKit
emphasizes partial evaluation as a first-class component and specializes
generated code based on the encodings and pinned state that you select or leave
symbolic.

Sail uses its own compiler and IR, while ISAKit is built on shared
LLVM/MLIR/CIRCT optimization infrastructure. This infrastructure, combined with
aggressive partial evaluation, allows ISAKit to generate very optimized outputs.

## Can it model system mode or the kernel?

Currently ISAKit is built to only handle usermode. We are currently working on expanding support to full-system semantics, starting with RISC-V and AArch64.

## Is there a concurrency or memory model?

Not at the moment. ISAKit models one core running sequentially.

## What is the resulting trusted computing base?

When you write a Lean proof with ISAKit-derived semantics, your TCB includes:
the Lean kernel, the official specification for the ISA, the official frontend
(with ISAKit serialization support added) used to process the specification,
the ISAKit compiler, parts of MLIR/CIRCT, and the supplement for x86-64.
Compared to hand-writing your own Lean semantics, this is a larger TCB.
However, with ISAKit you are putting more of your trust in widely-used
industry-standard sources rather than yourself by relying primarily on the ISA
vendor for semantics, and MLIR for compiler infrastructure. The generated
semantics are also typically small enough that you can hand-inspect them if you
were going to hand-write them anyway, bringing you back to the same TCB size.

We also put significant effort into validating the correctness of ISAKit.
Internal tests compare specialized code against the interpreted spec, and our
generated simulators are tested on the GCC and LLVM test suites. It is a future
project on the roadmap to formally verify ISAKit itself.

# Future Work

* Expand partial evaluation to efficiently handle more extensions like
RVV, FEAT_MOPS, and more. Note that AVX (x86-64) and SVE/SVE2 (AArch64)
already work reasonably well.

* Full system support, for AArch64 and RISC-V, and possibly x86-64 (needs more
supplemental code), so that proofs about kernels or system mode can be written.

* Write a short paper about the design and implementation approach. If you write
a paper about a project that uses ISAKit, please check back here in the future
for the paper PDF and citation instructions.

* Formal verification of the ISAKit compiler via translation-validation or
other approaches.

* New ideas guided by feedback from users of ISAKit!

# AI Assistance

This project has been written with significant AI assistance and review.
