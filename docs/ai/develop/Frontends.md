# Frontends

Each specification is parsed and type-checked by its vendor's tool, which writes
a typed AST in MessagePack. A C++ reader (`lib/ASL`, `lib/Intel`, `lib/Sail`)
reads it into an arena-allocated AST that mirrors the tool's own, and an
importer (`lib/*Import`) lowers that AST to the dynamic IR. `isakit-import`
detects the format from the header. `isakit-ast` and `isakit-sail-ast` print
the ASTs, which is how the readers are tested against the tools' own printers.

| | AArch64 | x86-64 | RISC-V |
|---|---|---|---|
| Language | Arm ASL | Intel ISL | Sail |
| Tool | `aslref` from the fork `isakit/herdtools7` | `iii-serialize`, built against `IntelLabs/isa-tools` | `sail` 0.20.3 with `sail-plugin/` |
| Setup | `setup-aslref.sh` | `setup-intel.sh` | `setup-sail.sh` |
| Output in `external/` | `aarch64.msgpack`, `aarch64-encodings.json` | `x86_64.msgpack`, `x86_64-encodings.json` | `sail-riscv.msgpack`, `sail-riscv-encodings.json`, `sail-riscv32-encodings.json` |
| Floating point | in the specification | cut, computed by SoftFloat | cut, computed by SoftFloat |

Each setup script pins the commits it uses and writes the license notices of
the sources to `external/notices/<arch>`.

## Arm ASL

The specification is the A-profile release that herdtools7 supports (2026-06).
herdtools7's bundler extracts the shared pseudocode, instruction pseudocode, and
system registers as ASL (indexed system registers become arrays),
`spec/aarch64/generate.sh` corrects errors in it with
`spec/aarch64/shared_pseudocode.patch`, and `aslref` type-checks it. The fork
adds `--serialize-bin FILE`. The stream starts with `["aslref-ast", 5]`, whose
version `lib/ASL/Reader.h` checks, and continues with entries that define file
names, define structurally deduplicated types, or hold top-level declarations.
Annotated nodes carry positions, and expressions carry the index of their
inferred type. `isakit-ast` prints the AST in the format of `aslref
--serialize-typed`, and the output is byte-identical to aslref's.

`spec/aarch64/encodings.py` writes the encoding tree from the A64 XML, and
`spec/aarch64/sweep.py` specializes encodings in bulk to measure coverage.

The pseudocode leaves the functions that execute `MRS`, `MSR`, `SYS`, and their
relatives unimplemented, while the System register XML gives the pseudocode of
each access with its encoding. `spec/aarch64/sysregs.py` writes them as ASL,
with one function for each access, such as `AArch64_SysRegRead_TTBR0_EL1`, and
implementations of the unimplemented functions that select on the encoding. An
encoding that no access has is UNDEFINED, unless it is reserved for an
identification register, which reads as zero, and so is an access whose
condition in the XML does not hold. The operations of FEAT_S1POE2, the registers
of the System PMUs, and `ERRGSR`, which the release does not define as ASL, end
with the exception `UNIMPLEMENTED`. The GIC features are not in the list of
features, so they are the implementation choices `FEAT_GICv3` and
`FEAT_GICv3_NMI`.

`spec/aarch64/isakit.asl` joins the specification too. It implements physical
memory with `isakit_read_physical` and `isakit_write_physical`, which a
configuration cuts, gives the sizes of the register arrays, and defines
`isakit_translate_<access>`, which return the physical address of an access or
take the exception of one that faults. It also adds effects that the XML states
only in text: `RNDR` and `RNDRRS` set the condition flags, the unimplemented
bits of `FPCR` and `ICC_PMR_EL1` are RES0, most fields of `ICC_CTLR_EL1` are
read-only, and the binary point registers have a minimum. Some other effects of that kind are not modeled. A
write to `OSLAR_EL1` does not change `OSLSR_EL1`, `CCSIDR_EL1` does not depend
on `CSSELR_EL1`, `DBGCLAIMSET_EL1` and `DBGCLAIMCLR_EL1` hold what was written,
`DZP` of `DCZID_EL0` does not depend on `SCTLR_EL1`, and a runtime has to keep
`ISR_EL1` current.

`spec/aarch64/system.yaml` configures a processor that runs at EL0 and EL1 with
the translation controls that Linux uses. `system-roots.yaml` adds to it the
roots around an instruction, and `linux-system.yaml` the instructions, with one
root for each System register access and System instruction that is not
UNDEFINED at both levels. The features of `linux-user.yaml` and
`linux-system.yaml` are in `linux-features.yaml`. No breakpoint or watchpoint
matches in `system.yaml`, since matching a watchpoint against each byte of an
access makes the translation roots too large.

`system-el2.yaml` adds EL2 to this processor, without the virtualization host
extensions, and `system-el2-roots.yaml` and `linux-system-el2.yaml` add the
roots and the System register accesses of EL2. They are separate since a second
stage of translation makes the translation roots about six times as large.
Software leaves the translation controls of a disabled stage at any value, so
this configuration does not pin them. Instead, `isakit_s1_walk_params` and
`isakit_s2_walk_params` replace the functions that read the parameters of a
walk, assert that those of an enabled stage are within the limits of the pins,
and give them the pinned bits.

`system-el3.yaml` adds EL3 and the Secure state to the processor with EL2, and
`system-el3-roots.yaml` and `linux-system-el3.yaml` add their roots and accesses.
Firmware selects smaller addresses than Linux does, so its translation roots
accept every size of input and output addresses, with a granule of 4 KiB. The
functions of the specification that locate a table compute with bit widths that
depend on that size, which cannot be specialized, so the configuration replaces
them with functions of `isakit.asl` that use shifts. `isakit_translate_<access>`
returns an address of 64 bits, whose bit 63 is set in the Secure address space.

## Intel ISL

The SDM XML holds instruction operations and shared definitions as fragments of
Intel's ISA language, which derives from ASL. `spec/x86_64/extract.py` turns
them into `.isa` files, `spec/x86_64/sdm.patch` corrects errors in them,
`spec/x86_64/decoder.py` generates the decoder, and `spec/x86_64/serialize.sh`
type-checks them with the isa-tools standard library and serializes the AST with
`spec/x86_64/serialize/` (an OCaml serializer built by `serialize/build.sh`).
`spec/x86_64/encodings.py` writes the encoding tree.

The published specification is incomplete. `spec/x86_64/supplement/` provides
the missing parts: architectural registers and MSRs, the instruction execute
entry `X86::Execute` over a 120-bit window, exception delivery, system and
CPUID behavior, implementation choices, a floating-point library over packed
formats (whose IEEE operations are cut), and replacements for register
accessors and shifts that avoid case splits per register. The privileged
functions that the SDM declares without bodies are in `privileged.isa`: the
writes of control and debug registers, the MSRs, and the return of IRET.
`instructions.isa` has the instructions without a published operation, whose
encodings are in `iforms.json`. Instruction length decoding for program mode is
in `tools/isakit/X86Length.cpp`.

`spec/x86_64/base.yaml` documents how the configurations use the supplement.
`user.yaml` adds to it the state of a Linux program. `system.yaml` runs a
system at every CPL in 64-bit mode, with four-level paging, and
`system-roots.yaml` adds the roots that a simulator calls around an
instruction: the translation of the address of a load, a store, or a fetch, and
the delivery of an exception or an external interrupt (`memory.isa`). An
instruction accesses linear addresses and ends at an exception with
`X86::Event`. The delivery of an event also accesses linear addresses, so that
a page fault or another exception can end it. The simulator delivers such an
exception with `is_nested` and the previous vector when it ended
`take_exception`, and without them when it ended `take_interrupt` or an
instruction such as INT n, which delivers its own event. `linux-user.yaml` and `linux-system.yaml` select the
instructions that Linux needs. `x86-system.test` runs a program on the system
roots, and `x86-translate.test` compares the translation with an independent
page walk.

## Sail

Sail backends are plugins loaded with `sail -plugin`. `sail-plugin/` registers
a target that applies a chosen sequence of Sail rewrites (removing mappings,
string patterns, `undefined`, and compound assignments) and serializes the
rewritten typed AST (`dump.ml`, `encode.ml`). With `--isakit-encodings FILE`
it also writes the encoding tree derived from the decoder (`encodings.ml`,
`decode.ml`), without the encodings that the XLEN of a following
`--isakit-encodings-xlen` does not have. Several of them write several trees,
and `setup-sail.sh` writes one for RV64 and one for RV32. The plugin must be built against the same `libsail` as the
`sail` binary, which the opam switch `isakit-sail` provides. Serialization uses
sail-riscv's strict flags and needs `z3` on the PATH.

`spec/riscv/isakit.sail` (added to the model by `isakit.sail_project`)
defines the roots. `isakit_instruction` executes a 32-bit instruction and
`isakit_compressed` the compressed instruction in the low half of the window.
Both follow the model's step and end non-retiring paths with the cuts
`isakit_trap` (exception code and trap value), `isakit_wait` (the reason of a
wait state), `isakit_model_error`, and `isakit_unretired`. The other roots are
what the step of the model does around an instruction: `isakit_reset`,
`isakit_take_exception`, `isakit_take_interrupt`, which ends through
`isakit_unretired` when the hart takes no interrupt, and `isakit_end_wfi`. The
model is serialized without a configuration, so every
configuration value stays symbolic until a YAML configuration pins it.
`spec/riscv/rv64.yaml` pins the abstract types of the default RV64 configuration,
and `spec/riscv/hart.yaml` describes an RV64GC hart with the scalar RVA23U64
extensions, which `spec/riscv/user.yaml` runs in user mode and
`spec/riscv/system.yaml` in every mode, with the privilege, address
translation, and the implemented fields of the status registers as inputs.
`spec/riscv/system-roots.yaml` adds to it the roots around an instruction and
`translateAddr` for each kind of access.
`linux-user.yaml` and `linux-system.yaml` select the instructions that Linux
runs in each, and for a system the Zicsr instructions on every CSR that the
hart implements.

`spec/riscv/rv32` has the configurations of an RV32GC hart with the same names.
Each includes the one above it and `rv32/hart.yaml`, which replaces the values
that depend on XLEN, as a value has the width of its register. They add the CSRs
that hold the high halves of others, and need the encoding tree for RV32.

The serializer records, for every call, the instantiation of the callee's type
variables that the type checker inferred, and the importer specializes a
polymorphic function per instantiation. Sail library primitives map to `ap`
operations, SoftFloat externs become cuts, tracing callbacks are erased, and
platform functions such as memory accesses and reservations become cuts.
