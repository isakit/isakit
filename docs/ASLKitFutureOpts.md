# ASLKit Future Optimizations

Optimizations to add to ASLKit, roughly ordered by priority.

## Bitvector Canonicalization Patterns

Peephole rewrites for `asl.slice`, `asl.concat`, `asl.zero_extend`, etc:

- Slice/concat cancellation: `slice(concat(a, b), ...) -> a` or `b` when ranges align
- Slice composition: `slice(slice(x, hi1, lo1), hi2, lo2)` -> single slice
- Replicate folding: `replicate(zeros, n) -> zeros`
- Shift-by-zero elimination
- Double negation: `not(not(x)) -> x`
- Extend narrowing: `zero_extend(zero_extend(x, m), n) -> zero_extend(x, n)`
- Truncate after extend: `truncate(zero_extend(x, n), m) -> x` when m equals original width

These are high ROI for ISA semantics where bitvector manipulation dominates.

## Case/Pattern Simplification

Canonicalization patterns for `asl.case`/`asl.when`/`asl.guard`:

- Collapse single-arm cases to their body
- Remove unreachable arms after SCCP proves a guard is always true/false
- Merge adjacent arms with identical bodies
- Fold case over a known constant to the matching arm

## Constant-Bound Loop Unrolling

Unroll `asl.for` loops with statically known bounds. Common in bit-manipulation
code (e.g., `for i = 0 to 31`). Unrolling exposes further constant folding and CSE
opportunities on the unrolled body.

## Loop-Invariant Code Motion

Hoist pure operations out of `asl.for`/`asl.while` loop regions when their operands
are defined outside the loop. The structured loop representation in MLIR makes this
straightforward compared to recovering loop structure from a flat CFG.

## Partial Evaluation / Specialization

Techniques for specializing the ISA specification on known configuration parameters
(feature extensions, exception level) and for extracting per-instruction semantics
(like aslp). The basic approach is: inline decode+execute, set known parameters to
constants, run SCCP + canonicalization + DCE. The techniques below address what
standard MLIR passes can't handle.

### Aggregate/Global Constant Propagation

Standard SCCP works on SSA scalars. It treats global reads, array accesses, and
record field accesses as producing unknown values -- even when the contents are
known. For configuration specialization, ASLKit needs to propagate known values
through:

- `asl.global.read` of a system register with a known configuration value (e.g.,
  `SCTLR_EL1`, `ID_AA64ISAR0_EL1`)
- `asl.array_get(known_array, known_index)` -- e.g., looking up a register bank
- Field access on a known record -- e.g., extracting a feature flag from a
  bitfield struct

This requires either extending SCCP to seed its lattice with externally-provided
known values for specific globals, or running a pre-pass that replaces reads of
configured globals with concrete constants. Without this, every system register
read blocks constant propagation and configuration specialization is impossible.

Inspired by weval's `ConcreteMemory` mechanism, which provides buffer contents at
specialization time so that loads through known pointers resolve to concrete values.

### Polyvariant Function Specialization

Create N specialized copies of a function (or code region) for N possible concrete
values of a parameter, with a dispatch table selecting the right copy at runtime.
This is different from inlining (one copy) and SCCP (one known constant).

Use case: an instruction class decodes to one of several sub-encodings based on a
field. Rather than leaving the case statement generic, clone the execute path for
each possible field value. The result is a jump table where each entry is fully
specialized.

Inspired by weval's `specialize_value(val, lo, hi)` intrinsic, which creates a
specialized context for each value in a range and emits a `Select` terminator to
dispatch between them.

### Context-Sensitive Fixed-Point Evaluation

A worklist-based evaluator that re-evaluates blocks when abstract values change,
converging to a fixed point. Each block is analyzed per-context (e.g., per loop
iteration with different known values for the induction variable), so the same
source block can have different abstract values in different unrolled iterations.

Standard MLIR loop unrolling + SCCP achieves similar results in two phases, but
the interleaved approach handles cases where the unrolling decision depends on
abstract values -- you can't decide how many times to unroll until you've
propagated, but you can't propagate accurately until you've unrolled. Fusing
unrolling and evaluation handles this naturally.

Mostly matters for complex decode logic with data-dependent iteration.

## Exception Path Elimination

After inlining, remove `asl.try`/`asl.throw` blocks when no throw can reach a
given try region. This simplifies control flow and enables further optimization of
the non-exceptional path.

## Dead Global/Register Elimination

Remove global storage that is written but never read. Requires a whole-program
analysis of global read/write sets across all functions.
