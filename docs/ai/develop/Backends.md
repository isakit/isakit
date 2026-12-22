# Backends

The backends read static IR and need no configuration, since the attributes of
the static IR (see [IR.md](IR.md)) name every input, output, and encoding.
The user-facing shape of each output is in [../using/Lean.md](../using/Lean.md)
and [../using/Simulation.md](../using/Simulation.md).

## Shared model interface

`lib/Model` (`include/isakit/Model/Model.h`) computes what the backends share:
the state (every global path any root reads or writes, with a bounded integer
at the widest width any root uses, and an array as one field when its length is
known), the outcomes and payload types, the names of cuts (`cutName`), and the
preparation passes that the Lean and SMT emitters run first. Lean and SMT
therefore agree on the state by construction. Generated names must not collide
with reserved names of the outputs, and the emitters quote or number names
where needed.

## Lean

`lib/Lean/Emitter.cpp`. Preparation turns `isa.unreachable` exits into
returns, lifts `cf` to `scf`, and runs canonicalize and cse. The emitter then
writes structured `let`/`if` code per root, the `State`, `Outcome`, `Env`, and
`Result` declarations, `step` and `stepAdvance`, the `memoryEnv` instance when
the cuts allow it, and in program mode the program definitions and per-program
`isakit_exec` lemmas (`program_length` and `fetch_*` by `rfl`, and `step_*`
by `simp [step]`, so that the kernel does not unfold the roots). `--tests N`
appends `#guard` checks that run each root on an `Isakit.Tape` environment against results computed by
the interpreter. Lean output tests are in `test/Lean`.

## SMT-LIB

`lib/SMT`. `Conversion.cpp` converts each root of the relation to CIRCT's
`smt` dialect, with cuts as uninterpreted functions (one per result plus one
for the next environment), or with `--flat-memory` as reads and writes of an
array of bytes for the memory accesses and uninterpreted results for the
others. `Emitter.cpp` selects the roots (one root, every root with an encoding,
or the roots that decode the instructions of a program), records their ports
before conversion, and inlines their bodies into a solver scope whose declared
constants stand for the states, environments, instructions, outcomes, payloads,
and implementation choices of each step. A step selects among the roots with
`ite` by their encodings, or in a program by the offset of the PC, applies the
advance of the PC that `advanceOf` in `lib/Model/Advance.cpp` shares with
the Lean `stepAdvance`, retires Arm NOPs that end early, and keeps the state
after a step that does not retire. ExportSMTLIB prints the scope after a
header with the logic and enumeration labels. The user-facing shape is in
[../using/SMT.md](../using/SMT.md). Tests in `test/SMT` check the relations
with Z3, and the program tests in `test/isakit` prove `sum_pair` on each
architecture.

## C

`lib/C/Emitter.cpp` works on the static IR directly, without structuring
control flow.

* `model.h` declares the types (`_BitInt` for bitvectors), the state struct,
  the outcomes, the cuts, and the roots. `model.c` holds `isakit_step` and the
  decoder, and `model-N.c` holds the roots when `--parts` is given. With
  `EmitOptions::inlineHeader`, which `-o -` sets, the source starts with the
  text of the header in place of including it, so the model is one file with
  one part and no checks.
* Each root is `isakit_root_<name>(struct isakit_state *s, W instr)`, where `W`
  is the type of the instruction window, and returns its outcome. A root that
  takes arguments, which `isa.typed` marks, is `isakit_root_<name>(struct
  isakit_state *s, const struct isakit_root_<name>_args *a, struct
  isakit_root_<name>_result *r)`, with a field for each `argument:` input and
  each `result` output, named after its path and unique in its structure, and
  is not decoded. An integer output holds the two's complement of its value,
  whose bounds its `isa.range` gives. The Lean and SMT-LIB backends reject such a root. Blocks are
  labels in reverse post-order, block arguments are locals assigned before each `goto`, and arrays of the state
  are updated in place when that preserves value semantics, which is when one
  version is current at each point and no cut runs after an update. Otherwise
  the root copies the array.
* `isakit_decode` returns the root of an instruction, so the runtime can cache
  decoding, and `isakit_step` runs the decoded root. For a 32-bit window the
  decoder is a decision tree over free bits. For a wider window it is a table
  bucketed by the first byte and searched in module order.
* A cut is `isakit_cut_<name>(state, a0, a1, ...)`, defined by the runtime
  using the macro `ISAKIT_CUT_<name>` as its head, so the runtime does not
  name generated types and can test with `#ifdef` whether a model has the cut.
  When roots narrow the fields of a structure argument differently, the cut
  takes the widest version and calls convert.
* Division guards and the zero value of `isa.arbitrary` keep the output free
  of undefined behavior and consistent with the interpreter.
* `--checks N` writes a program whose cuts journal their arguments and answer
  from a tape, and compares outcomes, outputs, and journals with the
  interpreter.

`tools/isakit/isakit.cpp` writes the `--c-project` Makefile and copies the
runtime parts for the architecture (`common`, the architecture directory, and
`softfloat` for RISC-V and x86-64).

## The C runtime

`runtime/common` loads static ELF programs into a guest address space mapped
directly onto a reserved host range and implements Linux system calls on the
host. Each architecture directory has `main.c` (loader, initial stack, step
loop), `cuts.c` (memory, system registers, exception and system call cuts), and
architecture-specific files such as the floating-point cuts (`float.c`), the
x87 operations of x86-64 (`x86_64/x87.c`), and `riscv64/hwprobe.c`. The
simulator tests in `test/C` (`user-mode.test`, `riscv-user.test`,
`x86-user.test`) run programs through generated models.

`--c-runtime=system` selects the system-mode runtime, which consists of
`runtime/system` and a directory for the architecture. `runtime/system` serves
every architecture. `main.c` handles the options, `loader.c` holds the RAM and
loads ELF files and Linux images, and `console.c` connects the serial port to a
terminal. The directory of the architecture defines the `machine_*` functions of
`system.h`.

`runtime/riscv64-system` is the RISC-V part, which also takes `riscv64/float.c`
from the user-mode runtime. It calls the roots of `spec/riscv/system-roots.yaml`
for the architecture, so that traps, interrupts, and page walks are those of the
model:

* `hart.c` runs the step loop. An exception, from a fetch, the `isakit_trap`
  cut, or an instruction that the model does not decode, goes to
  `take_exception`. `take_interrupt` runs only when its inputs may have changed,
  which is after a tick of the timer, a write to a device, a trap, and an
  instruction with the SYSTEM opcode. Time is the count of steps, and a WFI
  advances it to the next timer interrupt.
* `translate.c` defines the cut `translateAddr` as a cache of the translation
  roots, with an entry for each page, kind of access, privilege, and value of
  the SUM and MXR bits. `flush_TLB` and a change of `satp`, `menvcfg`, or
  `senvcfg` empty it. The TLB of the model itself is cut and never hits.
* `devices.c` holds the CLINT, a 16550 serial port without an interrupt line,
  the test finisher that powers the machine off, and the `tohost` word of test
  programs.

`runtime/aarch64-system` is the AArch64 part, which calls the roots of
`spec/aarch64/system-roots.yaml`:

* `cpu.c` initializes the registers, including those that identify the features
  of the model, and runs the step loop. An access that faults abandons its
  instruction with `longjmp`, which is safe since a root writes the state after
  its accesses. The cut `AArch64_TakeException` records an exception, and the
  root `take_exception` takes it. `HVC` and `SMC` are UNDEFINED in the model, so
  the runtime serves the PSCI calls that they make at EL1. While software step is
  enabled, its two roots run around each instruction.
* With `spec/aarch64/system-el2-roots.yaml`, the processor starts at EL2, which
  makes `HVC` an instruction of the model and leaves PSCI calls to `SMC`.
  `cpu.c` routes the physical interrupts by `HCR_EL2`, and takes the virtual
  ones at EL1 and EL0.
* `memory.c` caches the translation roots, with an entry for each page, kind of
  access, and Exception level. A TLBI instruction for an address discards its
  page, or every entry when some entry is a part of a larger block, and a change
  of a register that translation depends on discards every entry. An entry holds
  the result of both stages, so entering or leaving a virtual machine discards
  them all.
* `gic.c` holds the GICv3, whose CPU interface is split between the registers of
  the model and the cuts for the registers that acknowledge, end, and generate
  interrupts.
* `vgic.c` holds the virtual CPU interface of the GICv3. The model has its
  state, in the ICH registers, and the runtime defines the ICV registers, which
  the model accesses instead of the ICC ones while `HCR_EL2` routes interrupts
  to EL2.
* `devices.c` holds the PL011 serial port.
* `cuts.c` defines the other cuts, with the atomic operations of
  `runtime/aarch64/atomic.h`, which the user-mode runtime shares.

`test/C/riscv-system.test`, `test/C/arm-system.test`, and
`test/C/arm-hypervisor.test` run programs of their own, and
`test/C/riscv-tests.test` the programs of riscv-tests. The programs of the
AArch64 tests also run on the `virt` machine of QEMU, whose memory map the
runtime has, so that QEMU can serve as a reference (with
`-M virt,virtualization=on,gic-version=3` for the hypervisor). The
isakit-test-suite repository boots Linux on both architectures (`make
check-linux ARCH=aarch64`), and a virtual machine of KVM on AArch64 (`make
check-kvm`).
