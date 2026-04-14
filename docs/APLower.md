# APLower Pass

The `ap-lower` pass converts constrained `!ap.int` and `!ap.bits` values to
fixed-width `iN` types, replacing AP dialect ops with `arith` and `comb`
equivalents. Unconstrained values remain as `!ap.int`/`!ap.bits` for future
bignum/dynamic lowering.

No separate constraint propagation pass is required. The constraints are
already in the IR from IRGen (`ap.constrain`, `ap.bits.constrain`,
`ap.bits.from_static`) and from monomorphization (constants substituted for
type parameters).

## Phase 1: Type Resolution

Walk each function and resolve AP types to concrete `iN` based on constraints
present in the IR.

### Sources of width information

| Source | Width |
|---|---|
| `ap.constant N` | minimum bits to represent N (signed) |
| `ap.constrain %v, {lo, hi}` | minimum signed iN covering the range (static bounds only) |
| `ap.bits.constrain %v, %cN` | N (constant index only) |
| `ap.bits.from_static %v : iN` | N (from the input type) |

For each source, replace the result value's type with the resolved `iN`.
Dynamic constraints (non-constant bounds or widths) are ignored.

If a value has multiple static constraints that disagree, the pass emits an
error.

### Function signature changes

When a function argument or result type changes from `!ap.int`/`!ap.bits` to
`iN`, all call sites and return statements must be updated:

- **Arguments**: At each call site, insert `ap.bits.to_static` (for `!ap.bits`
  -> `iN`) or `ap.trunci` (for `!ap.int` -> `iN`) before the call to convert
  the caller's value to the new argument type.
- **Results**: At each return statement, insert `ap.bits.from_static` (for
  `iN` -> `!ap.bits`) or `ap.extsi` (for `iN` -> `!ap.int`) after the call
  at the caller to convert the new return type back to the caller's expected
  type.

These bridging ops are cleaned up by Phase 2 if both sides got converted, or
remain as explicit conversions if only one side was converted.

Functions are processed bottom-up in call graph order so that callees have
their final signatures before callers are processed.

### Struct and array types

`!hw.struct` and `!hw.array` types containing AP fields are converted
recursively. A struct type can only be converted if all values of that type
agree on the resolved width for every AP field. If any disagree or are
unresolved, the struct type stays unconverted.

## Phase 2: Op Conversion

Use MLIR's `applyPatternsGreedily` with one rewrite pattern per AP op. Each
pattern checks whether all operands are `iN` (resolved by Phase 1 or already
static from IRGen). If so, it rewrites to the corresponding `arith`/`comb` op.

The greedy driver applies patterns in worklist order: when a pattern rewrites
an op, users of the new result are added to the worklist. This naturally
propagates conversions through the dataflow graph without explicit BFS or
fixpoint iteration.

### Constraint ops (erased)

| AP op | Action |
|---|---|
| `ap.constrain` | Replace uses with input, erase |
| `ap.bits.constrain` | Replace uses with input, erase |
| `ap.relax` | Replace uses with input, erase |

### Constants

| AP op | Target |
|---|---|
| `ap.constant` | `arith.constant` (value sextOrTrunc to target width) |

### Integer arithmetic

| AP op | Target | Notes |
|---|---|---|
| `ap.addi` | `arith.addi` | |
| `ap.subi` | `arith.subi` | |
| `ap.muli` | `arith.muli` | |
| `ap.divi` | `arith.divsi` | |
| `ap.floordivi` | `arith.floordivsi` | |
| `ap.ceildivi` | `arith.ceildivsi` | |
| `ap.remi` | `arith.remsi` | |
| `ap.modi` | `arith.remsi` + select | Adjust for non-negative |
| `ap.powi` | loop or multiply chain | Expand inline |
| `ap.shli` | `arith.shli` | |
| `ap.shri` | `arith.shrsi` | |
| `ap.negi` | `arith.subi(0, x)` | |
| `ap.absi` | select(slt(x,0), sub(0,x), x) | |
| `ap.mini` | `arith.minsi` | |
| `ap.maxi` | `arith.maxsi` | |
| `ap.cmpi` | `arith.cmpi` | Signed predicates |

### Bitvector arithmetic

| AP op | Target |
|---|---|
| `ap.bits.add` | `comb.add` |
| `ap.bits.sub` | `comb.sub` |
| `ap.bits.mul` | `comb.mul` |
| `ap.bits.divu` | `comb.divu` |
| `ap.bits.divs` | `comb.divs` |
| `ap.bits.modu` | `comb.modu` |
| `ap.bits.mods` | `comb.mods` |

### Bitwise

| AP op | Target |
|---|---|
| `ap.bits.and` | `comb.and` |
| `ap.bits.or` | `comb.or` |
| `ap.bits.xor` | `comb.xor` |
| `ap.bits.not` | `comb.xor(x, all_ones)` |

### Shifts

| AP op | Target | Notes |
|---|---|---|
| `ap.bits.shl` | `comb.shl` | Amount cast from index to iN |
| `ap.bits.lshr` | `comb.shru` | |
| `ap.bits.ashr` | `comb.shrs` | |

### Bit manipulation

| AP op | Target | Notes |
|---|---|---|
| `ap.bits.extract` | `comb.extract` | Offset and length must be constant |
| `ap.bits.concat` | `comb.concat` | |
| `ap.bits.inject` | extract + concat | Decompose |
| `ap.bits.replicate` | `comb.replicate` | Count must be constant |
| `ap.bits.reverse` | bit-reversal pattern | Expand inline |
| `ap.bits.parity` | `comb.parity` | |

### Comparison

| AP op | Target |
|---|---|
| `ap.bits.icmp` | `comb.icmp` |

### Construction

| AP op | Target |
|---|---|
| `ap.bits.zeros` | `arith.constant 0 : iN` |
| `ap.bits.ones` | `arith.constant -1 : iN` |
| `ap.bits.constant` | `arith.constant` |
| `ap.bits.width` | `arith.constant N : index` |

### Size changes

| AP op | Target |
|---|---|
| `ap.bits.zext` | `comb.concat(zeros, x)` |
| `ap.bits.sext` | sign-extension via concat |
| `ap.bits.trunc` | `comb.extract x from 0` |

### Conversions

| AP op | Target | Notes |
|---|---|---|
| `ap.bits.from_static` | identity | Both sides iN after Phase 1 |
| `ap.bits.to_static` | identity | Both sides iN after Phase 1 |
| `ap.bits.from_int` | `arith.trunci` | !ap.int -> iN |
| `ap.bits.to_uint` | `arith.extui` | iN -> iM |
| `ap.bits.to_sint` | `arith.extsi` | iN -> iM |
| `ap.extsi` | identity or `arith.extsi` | |
| `ap.extui` | identity or `arith.extui` | |
| `ap.trunci` | `arith.trunci` | |
| `ap.to_index` | `arith.index_cast` | |
| `ap.index_cast` | `arith.index_cast` | |

### Arbitrary values

| AP op | Target |
|---|---|
| `ap.arbitrary` | `ub.poison : iN` or `arith.constant 0` |
| `ap.bits.arbitrary` | `ub.poison : iN` or `arith.constant 0` |

### Unconverted

All real ops (`ap.addr`, `ap.subr`, etc.) and ops with `!ap.int`/`!ap.bits`
operands that were not resolved stay in the IR unchanged.

## Example

```mlir
// Before APLower:
func.func @add(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  %c32 = arith.constant 32 : index
  %a_w = ap.bits.constrain %a, %c32 : !ap.bits
  %b_w = ap.bits.constrain %b, %c32 : !ap.bits
  %sum = ap.bits.add %a_w, %b_w : !ap.bits
  return %sum : !ap.bits
}

// After Phase 1 (type resolution):
//   %a_w and %b_w resolved to i32
//   Function signature updated: (i32, i32) -> i32
//   ap.bits.constrain ops erased
//   ap.bits.add operands are now i32
//
// After Phase 2 (op conversion):
func.func @add(%a: i32, %b: i32) -> i32 {
  %sum = comb.add %a, %b : i32
  return %sum : i32
}
```
