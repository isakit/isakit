# RISC-V system configuration and refinement of system state

## Summary

Adds configurations for a RISC-V hart running a whole system, and four
changes to the specializer that remove residual code that no valid state
reaches. The two parts are meant as two commits.

With the configurations alone, every root of `linux-system.yaml` specialized
and passed `--check=100`, but most system roots carried dead code: about 700
roots compared pinned `mstatus` bits at run time behind an `Unpinned` exit,
and every `match` on the privilege, and on the access type of a CSR
instruction, kept a match failure (`Error_UNR`). The specializer changes
remove all of those except where noted under Limitations.

## Configurations (`spec/riscv`)

* `hart.yaml` (new): the hart description that `user.yaml` held, which is
  every configuration value, `misa`, `hcounteren`, the record of the last
  event CSR, `elp`, the implementation choices, and the cuts. It differs from
  `user.yaml` in three ways: `config.extensions.V.support_level` is
  `Disabled` and `config.base.mstatus.vs_legal_states` is `ExtContext_Off`,
  since the hart has no vector unit but the default configuration enabled
  Zve32x whenever `mstatus.VS` is not off, every `mutable_misa` is `false`, so
  that `misa` is read-only on a hart whose extensions are fixed, and
  `hstatus` is pinned to its reset value (VSXL of 64 bits), which it keeps
  without H although SRET writes its SPV field.
* `user.yaml`: includes `hart.yaml` and pins only the user-mode state
  (privilege, `mstatus`, `satp`, `menvcfg`, `senvcfg`, `mcounteren`,
  `scounteren`).
* `system.yaml` (new): the privilege is pinned to
  `'User | Supervisor | Machine'`, and `mstatus`, `satp`, `menvcfg`, and
  `senvcfg` are partially pinned to the bits that `legalize_mstatus`,
  `legalize_satp`, `legalize_menvcfg`, and `legalize_senvcfg` keep constant
  on this hart. `mseccfg` is pinned to zero, since without Zkr, Zicfilp, or
  pointer masking it has no writable field. Cuts `translateAddr` and
  `flush_TLB`, the only TLB function an instruction reaches once translation
  is cut.
* `linux-system.yaml` (new): the instruction groups of `integer.yaml`, `FD`,
  and six Zicsr roots (`csrrw_<csr>` and so on) for each of the 125 CSRs that
  the hart implements. The list comes from specializing a CSRRS root for each
  of the 400 CSRs that `csr_name_map` names on `system.yaml` and keeping
  those that can retire. `SFENCE_VMA` is excluded, since the `vmid` operand
  of `flush_TLB` is `None()` without a hypervisor and its payload has no
  residual type.
* Docs: `docs/ai/develop/Frontends.md`, `docs/ai/using/Configuration.md`.
* Test: a `SYSTEM` run in `test/SailImport/riscv.test` over
  `Inputs/riscv-system.yaml` (LD, SD, LR.D, AMOADD.D, MRET, SRET, WFI,
  ECALL, and CSRRW of `mstatus` and `satp`) with `--check 50`.

The static IR of `linux-user.yaml` is byte-identical with the split alone,
and also with the vector change. The `misa` change does not affect user mode,
which cannot write `misa`, and neither does the `hstatus` pin, which user mode
cannot reach.

## Specializer (`lib/Specialize`)

* `mergedBits`: a bitvector that copies merge into a block argument keeps as
  constants the bits that every copy holds as the same constant. Unspecified
  copies do not constrain the constants. The merged value records the block
  argument in the new `Dyn::whole`, which `materialize` returns for the whole
  value instead of reassembling the segments, unless a copy is unspecified
  without being poison, since such a copy reaches the argument as zero. Only
  `mergedBits` sets `whole`, and every operation on the value builds a new `Dyn`
  through `bitsValue`, so `whole` never describes other bits.
* Enumeration narrowing: `refine` of `isa.enum.eq` turns an unread operand
  into a value with `scalar` before narrowing it, and records the narrowed
  value of an enumeration input in the new `Path::narrowed`, which `scalar`
  returns for later reads of the input. The global itself is not written, so
  it does not become an output. `mergeCluster` keeps an input narrowed where
  every copy narrowed it, to the union of their labels. Narrowing without
  known labels starts from the input's pinned labels.
* `dynamicOp` for `isa.enum.eq` scalarizes its operands, so a comparison sees
  the narrowed or pinned labels of an unread input, folds when both operands
  are then static, and folds to true for an enumeration of one label.
* `refine` of `arith.cmpi eq/ne` between a boolean and a static boolean
  decides the boolean, after refining the condition the boolean holds when it
  is a block argument. `setRefined` (the former `setLabel` lambda, now a
  member) also refines the field of the structure a refined value was
  extracted from, which a later extraction of the same field reads, as in
  Sail matches on tuples.
* Docs: `docs/ai/develop/Specialization.md` (merges and a new Refinement
  paragraph).
* Tests: `write_paths` in `test/Specialize/partial-pin.asl` (merged bits),
  `chain` and `compare` in `test/Specialize/pin-labels.asl` (narrowing across
  reads), `narrowed_merge` in the same file (narrowed labels of paths that
  meet), and `singles` in `test/SailImport/cuts.sail` (an enumeration of one
  label from a cut, and a match on booleans). `write_paths`, `chain`,
  `narrowed_merge`, and `singles` each fail without their change.

## Intended invariants

* Every residual function is correct for every state whose pinned bits and
  labels match. The changes only make values more static where the branches
  or merges of the path determine them.
* A narrowed value of an input is never wider than the input's pinned labels.
* Outputs: a refinement never writes a global, so the outputs of a root are
  the globals it writes, as before.

## Limitations

* `csrrw_satp` and its variants keep a run-time check of the pinned mode bits
  of `satp`. The model decodes the mode into an enumeration before testing it,
  and the decoded paths join first, so the test does not refine the bits.
* Writes of `mhpmevent3` to `mhpmevent31` and `mhpmcounter3` to
  `mhpmcounter31` end with `Unpinned`, since they record the event CSR in
  `written_event_index`, which `hart.yaml` pins to `None`. The model's step
  dispatches and clears it after each instruction, and `isakit_finish` does
  not yet.
* Loads, stores, and atomics carry one copy of the access for each width of
  the first part of an access that crosses a page, since the hart allows
  misaligned accesses. `LW` is 1225 lines on `system.yaml` and 551 on
  `user.yaml`.
* Some roots keep an outcome label (`Error_UNR`) whose path the simplifier
  removed, so no live path ends with it.
* MRET keeps a model error for `mstatus.MPP` holding the reserved value `10`,
  which the model never stores but a pin of bits cannot exclude, and SRET
  keeps one after ruling out one value of the one-bit SPP.
* A value with constant bits from `mergedBits` is not recognized as its block
  argument by `residualOf` in `mergeValuesOf` or by the origin that a
  bitvector comparison records, so a later join may add a block argument.
* `scalar` creates the argument of an input even where the comparison that
  reads it folds, which leaves an unused argument.

## Verification

* `check-isakit`: 159 of 159.
* `linux-system.yaml`: 1623 roots, `--check=100`. Before the specializer
  changes, 104 MB of static IR, with `Unpinned` in 703 roots and `Error_UNR`
  in 918. After them, 100 MB, with live `Unpinned` only in the `satp` and
  HPM roots and `Error_UNR` in none.
* `linux-user.yaml` of each architecture changes with the specializer
  changes (riscv64 37.1 MB to 36.7 MB, aarch64 95.1 MB to 95.1 MB, x86_64
  661 MB to 659 MB), and passes `--check` (riscv64 100 trials, aarch64 20,
  x86_64 10).
