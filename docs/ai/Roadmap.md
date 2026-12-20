# Roadmap

Known gaps in the current implementation and larger projects.

## Gaps

**Residual loops.** Loops with dynamic conditions are an error. Memory copy and
set, and parts of system behavior, need loops in residual code, and Lean needs a
way to show their termination.

**Memory copy and set (FEAT_MOPS).** The `CPY*` and `SET*` encodings choose
their stage sizes with `ARBITRARY` integers and loop over memory with dynamic
counts. They need either a cut per stage or residual loops.

**Arrays written in full.** The partial evaluator keeps a state array per
element until a dynamic index makes it whole. An instruction that writes every
element at static indices, such as `MSR (immediate)` resetting the SME array
`ZA`, carries every element through its control flow, which exhausts the Lean
elaborator.

**The memory interface.** Memory is cut at `Mem`, non-fault reads at `MemNF`,
and atomics at `MemAtomic`, `MemAtomicRCW`, and the exclusive monitors, so a
model's environment performs the whole read-modify-write of an atomic. A finer
interface would let proofs reason about the parts.

**Refinement through short-circuit conditions.** `a && b` imports as control
flow joining in a block argument, so a branch on it refines neither operand.

**Blind spots of the checker.** A cut without arguments returns the same result
in every trial, so paths that depend on it are checked for one value.

**Fixed choices.** An `ARBITRARY` integer without a range is taken as zero
(`isa.fixed`), so models of such roots are not general over that choice.

**Combined models.** A Lean model of a whole user-space configuration
elaborates, but its `#guard` checks exceed Lean's heartbeat limit.

**Names in Lean.** Generated structures are named `S0`, `S1`, and so on,
because the importers drop record type names.

**Pinned state for EL0.** AArch64 user configurations pin `PSTATE` fields and
read the system registers that decide behavior at EL0 as inputs. A default
pinned set matching Linux would give smaller models.

**Readable lemmas.** Proofs unfold roots directly. Generated lemmas stating each
root's effect on the state in a readable form would make proofs shorter.

## Projects

* Vector and large extensions: SVE and SVE2, RVV, and AVX.
* Whole-system semantics for AArch64 and RISC-V: exception levels, interrupts,
  system registers, and address translation, so that proofs about kernels are
  possible.
* A concurrency and memory model. ISAKit currently models one core running
  sequentially.
* Verification of ISAKit itself, by translation validation or other means.
