# ASL IR Implementation Plan

This document summarizes the implementation work required to realize the
ASL MLIR dialect described in [ASLIR.md](ASLIR.md).

## Scope

| Component | Count |
|---|---|
| Custom types | 9 |
| Operations | 108 |
| Transforms/passes | 8 |
| Backend lowerings | 4 |

## Phases

### Phase 1: Dialect Core (~5,800 lines)

Define all types and operations in TableGen with C++ verifiers and
builders. No dependencies beyond MLIR.

**Types (9):** `!asl.int`, `!asl.bits<N>`, `!asl.real`, `!asl.string`,
`!asl.enum<"Name">`, `!asl.record<"Name", {fields}>`,
`!asl.exception<"Name", {fields}>`, `!asl.array<N, T>`,
`!asl.enum_array<"EnumName", T>`.

**Operations (108):**

| Category | Ops | Notes |
|---|---|---|
| Constants | 2 | `constant`, `enum_constant` |
| Integer arithmetic | 10 | add/sub/mul/div/fdiv/frem/exp/neg/shl/shr |
| Integer comparisons | 6 | eq/ne/lt/le/gt/ge |
| Bitvector arithmetic | 6 | add/sub/and/or/xor/not |
| Mixed bits-int | 2 | add/sub_bits_int |
| Bitvector comparisons | 2 | eq/ne |
| Bitvector shifts | 4 | lsl/lsr/asr/ror (promoted stdlib) |
| Slicing | 7 | slice/slice_width/slice_elem/set_slice/set_slice_width/get_bit/set_bit |
| Concat/replicate | 4 | concat/replicate/zeros/ones |
| Conversions | 6 | cvt_bits_uint/sint, cvt_int_bits, zero/sign_extend, truncate |
| Real arithmetic | 8 | add/sub/mul/div/exp/neg, mul_int_real, mul_real_int |
| Real conversions | 5 | cvt_int_real, round_down/up, abs_real, sqrt_real |
| Real comparisons | 6 | eq/ne/lt/le/gt/ge |
| Enum comparisons | 2 | eq/ne |
| String ops | 4 | eq/ne/concat_string, to_string |
| Arrays | 4 | array_get/set, enum_array_get/set |
| Control flow | 10 | if, yield, case, when, otherwise, guard, for, while, condition, repeat |
| Functions | 3 | func, call, return |
| State access | 6 | read/write_reg, read/write_mem, read/write_global |
| Records | 3 | record, get_field, set_field |
| Misc | 4 | assert, unreachable, print, arbitrary |
| Exception handling | 3 | try, exception, throw |
| Type assertion | 1 | assert_type |

~70 ops are simple arithmetic/comparison (boilerplate TableGen + fold).
~10 are region-bearing control flow ops (complex verifiers and builders).
~28 are mid-complexity (records, arrays, state, exceptions).

The dialect is an AST-level dialect: structured ops use custom verifiers
(not `SingleBlockImplicitTerminator`) and do not implement
`RegionBranchOpInterface`. Regions accept `asl.yield`, `asl.return`,
or `asl.throw` as terminators.

### Phase 2: IRGen (~1,800 lines)

AST-to-MLIR lowering pass. Walks the typed AST and emits ASL dialect
ops. Handles SSA construction (mutable locals to SSA values with
structured yields), all frontend desugarings (bitfields, multi-field
access, mask comparisons, accessors, named types, collections,
short-circuit booleans, `IN` operator, discard patterns, bitvector
negation, uninitialized var defaults), and monomorphization of type
parameters.

Depends on Phase 1.

### Phase 3: Transforms (~3,700 lines)

| Pass | Est. lines | Notes |
|---|---|---|
| Early return restructuring | ~400 | Eliminates `asl.return`/`asl.throw` from inside structured ops. Enables `RegionBranchOpInterface`. |
| Constant folding | ~1,500 | `fold` methods on ~70 arithmetic ops. |
| Inlining | ~200 | Wire `CallableOpInterface`/`CallOpInterface` to MLIR's inliner. |
| DCE | ~100 | Standard MLIR DCE after restructuring adds `RegionBranchOpInterface`. |
| Partial evaluation | ~200 | Orchestrates inlining + folding + DCE with known constants. |
| Loop unrolling | ~300 | Unroll `asl.for` with constant bounds. Required for SMT/Lean. |
| Integer range analysis | ~600 | Custom dataflow analysis on `!asl.int` values. |
| State explicitation | ~500 | Convert implicit state ops to explicit state-passing for SMT/Lean. |

Depends on Phase 1 + 2.

### Phase 4: Backend Lowerings (~3,400 lines)

| Backend | Est. lines | Notes |
|---|---|---|
| C | ~1,200 | Emit C linking against `aslrt.h`. Replaces existing CEmitter. |
| SMT-LIB | ~800 | QF_BV formulas. Requires loop unrolling + state explicitation. |
| Lean 4 | ~800 | `BitVec` terms. Requires loop unrolling + state explicitation. |
| ASL round-trip | ~600 | Pretty-print IR back to ASL. Lowest priority. |

Depends on Phase 1. C backend also needs Phase 2.

## Estimated Total

~14,700 lines of new code (TableGen + C++), roughly 3x the existing
codebase (~4,700 lines).

## Suggested Implementation Order

1. Phase 1 types + a subset of ops sufficient for one simple instruction
   (arithmetic, comparisons, slicing, concat, conversions, if, for,
   func/call/return, constants)
2. Phase 2 IRGen for that subset
3. Phase 4 C backend (validate end-to-end on one instruction)
4. Fill out remaining ops in Phase 1
5. Phase 3 transforms (inlining first, then partial eval, then the rest)
6. Phase 4 remaining backends
