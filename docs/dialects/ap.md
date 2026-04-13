# AP Dialect -- Arbitrary Precision Arithmetic and Bitvectors

The `ap` dialect provides operations on arbitrary-precision integers, exact
rationals, and arbitrary-width bitvectors. It serves as the high-level
arithmetic dialect for specification languages, where values are mathematical
objects without fixed-width constraints until lowering.

The dialect unifies integers and bitvectors under a common constraint system:
`ap.constrain` asserts integer ranges, and `ap.bits.constrain` asserts bitvector
widths. Constraint propagation and monomorphization operate on both domains,
enabling progressive lowering from arbitrary precision to fixed-width machine
types.

## Types

### `!ap.int` -- Arbitrary-precision integer

Represents a mathematical integer (Z). Optionally carries a static constraint
set describing the possible values.

```mlir
!ap.int                     // unconstrained
!ap.int<8>                  // exactly 8
!ap.int<32, 64>             // exactly 32 or 64
!ap.int<0 to 255>           // range [0, 255]
!ap.int<0 to 7, 16 to 23>  // disjoint ranges
```

**Internal representation**: sorted, non-overlapping list of `[lo, hi]`
inclusive range pairs. Each bound is an `int64_t`. Exact value N is `[N, N]`.
Canonicalized by merging adjacent/overlapping ranges. Constraint bounds that
exceed `int64_t` range are accepted during parsing but the constraint set is
silently dropped, producing an unconstrained `!ap.int`.

All `ap` integer operations accept any `!ap.int` variant via an `APIntLike`
type constraint.

### `!ap.bits` -- Arbitrary-width bitvector

Represents an unsigned bitvector whose width may or may not be statically
known. This is the dynamic-width counterpart to MLIR's builtin `iN`: where
`iN` encodes width in the type system, `!ap.bits` tracks width via constraints.

```mlir
!ap.bits    // unconstrained width (truly dynamic)
```

Width information is attached via `ap.bits.constrain`:

```mlir
%x_w = ap.bits.constrain %x, %c32 : !ap.bits   // width is 32 bits
```

When the width is statically known, prefer MLIR's builtin `iN` with `comb` ops
instead. Conversion between static and dynamic representations is explicit (see
Conversions).

### `!ap.real` -- Arbitrary-precision real

Represents an exact rational number (Q). No constraint variant.

## Attributes

### `#ap.rational` -- Rational number attribute

Stores an exact rational as a reduced `numerator / denominator` pair.

```mlir
#ap.rational<3 / 7>
#ap.rational<-1 / 2>
```

## Operations

### Constants

| Op | Signature | Notes |
|---|---|---|
| `ap.constant` | `() -> !ap.int` | `ConstantLike`; integer attribute; folds to itself |
| `ap.rconstant` | `() -> !ap.real` | `ConstantLike`; `RationalAttr`; folds to itself |

```mlir
%a = ap.constant 42 : !ap.int
%b = ap.constant -99999999999999999999 : !ap.int
%r = ap.rconstant 3 / 7 : !ap.real
```

### Integer Arithmetic

Mathematical integer operations with no overflow or wrapping.

| Op | Signature | Description |
|---|---|---|
| `ap.addi` | `(int, int) -> int` | Addition |
| `ap.subi` | `(int, int) -> int` | Subtraction |
| `ap.muli` | `(int, int) -> int` | Multiplication |
| `ap.divi` | `(int, int) -> int` | Truncating division (toward zero) |
| `ap.floordivi` | `(int, int) -> int` | Floor division (toward -inf) |
| `ap.ceildivi` | `(int, int) -> int` | Ceiling division (toward +inf) |
| `ap.remi` | `(int, int) -> int` | Remainder (sign follows dividend) |
| `ap.modi` | `(int, int) -> int` | Modulo (always non-negative) |
| `ap.powi` | `(int, int) -> int` | Exponentiation |
| `ap.negi` | `(int) -> int` | Negation |
| `ap.absi` | `(int) -> int` | Absolute value |
| `ap.shli` | `(int, int) -> int` | Left shift (multiply by 2^k) |
| `ap.shri` | `(int, int) -> int` | Arithmetic right shift (floor divide by 2^k) |
| `ap.mini` | `(int, int) -> int` | Minimum |
| `ap.maxi` | `(int, int) -> int` | Maximum |

### Integer Comparison

```mlir
%r = ap.cmpi lt, %a, %b : !ap.int  // -> i1
```

Predicates: `eq`, `ne`, `lt`, `le`, `gt`, `ge`. No signed/unsigned
distinction -- arbitrary-precision integers are inherently signed.

### Bitvector Arithmetic

Modular (wrapping) arithmetic on bitvectors. Results are truncated to the
operand width.

| Op | Signature | Description |
|---|---|---|
| `ap.bits.add` | `(bits, bits) -> bits` | Modular addition |
| `ap.bits.sub` | `(bits, bits) -> bits` | Modular subtraction |
| `ap.bits.mul` | `(bits, bits) -> bits` | Modular multiplication |
| `ap.bits.divu` | `(bits, bits) -> bits` | Unsigned division |
| `ap.bits.divs` | `(bits, bits) -> bits` | Signed division |
| `ap.bits.modu` | `(bits, bits) -> bits` | Unsigned modulo |
| `ap.bits.mods` | `(bits, bits) -> bits` | Signed modulo |

### Bitwise Operations

| Op | Signature | Description |
|---|---|---|
| `ap.bits.and` | `(bits, bits) -> bits` | Bitwise AND |
| `ap.bits.or` | `(bits, bits) -> bits` | Bitwise OR |
| `ap.bits.xor` | `(bits, bits) -> bits` | Bitwise XOR |
| `ap.bits.not` | `(bits) -> bits` | Bitwise complement |

### Shifts

| Op | Signature | Description |
|---|---|---|
| `ap.bits.shl` | `(bits, index) -> bits` | Shift left (zero fill) |
| `ap.bits.lshr` | `(bits, index) -> bits` | Logical shift right (zero fill) |
| `ap.bits.ashr` | `(bits, index) -> bits` | Arithmetic shift right (sign fill) |

### Bitvector Comparison

```mlir
%r = ap.bits.icmp eq, %a, %b : !ap.bits  // -> i1
```

Predicates: `eq`, `ne`, `ult`, `ule`, `ugt`, `uge`, `slt`, `sle`, `sgt`,
`sge`.

### Bit Manipulation

| Op | Signature | Description |
|---|---|---|
| `ap.bits.extract` | `(bits, index, index) -> bits` | Extract contiguous bits (offset, length) |
| `ap.bits.inject` | `(bits, index, bits) -> bits` | Replace contiguous bits (target, offset, value) |
| `ap.bits.concat` | `(bits...) -> bits` | Concatenate (MSB-first) |
| `ap.bits.replicate` | `(bits, index) -> bits` | Replicate N times |
| `ap.bits.reverse` | `(bits) -> bits` | Reverse bit order |
| `ap.bits.parity` | `(bits) -> i1` | XOR reduction |

### Bitvector Construction and Query

| Op | Signature | Description |
|---|---|---|
| `ap.bits.zeros` | `(index) -> bits` | All-zero bitvector of given width |
| `ap.bits.ones` | `(index) -> bits` | All-one bitvector of given width |
| `ap.bits.width` | `(bits) -> index` | Runtime width query |
| `ap.bits.constant` | `() -> bits` | Constant bitvector from attribute |

### Size Changes

| Op | Signature | Description |
|---|---|---|
| `ap.bits.zext` | `(bits, index) -> bits` | Zero-extend to wider width |
| `ap.bits.sext` | `(bits, index) -> bits` | Sign-extend to wider width |
| `ap.bits.trunc` | `(bits, index) -> bits` | Truncate (discard high bits) |

### Real Arithmetic

| Op | Signature | Description |
|---|---|---|
| `ap.addr` | `(real, real) -> real` | Addition |
| `ap.subr` | `(real, real) -> real` | Subtraction |
| `ap.mulr` | `(real, real) -> real` | Multiplication |
| `ap.divr` | `(real, real) -> real` | Division |
| `ap.negr` | `(real) -> real` | Negation |
| `ap.absr` | `(real) -> real` | Absolute value |
| `ap.powr` | `(real, int) -> real` | Exponentiation (integer exponent) |
| `ap.minr` | `(real, real) -> real` | Minimum |
| `ap.maxr` | `(real, real) -> real` | Maximum |

### Real Comparison

```mlir
%r = ap.cmpr lt, %a, %b : !ap.real  // -> i1
```

Same predicates as `ap.cmpi`.

### Conversions

| Op | Signature | Description |
|---|---|---|
| `ap.int_to_real` | `(int) -> real` | Exact conversion |
| `ap.real_to_int` | `(real) -> int` | With `rounding_mode` attr |
| `ap.extsi` | `(iN) -> int` | Signed fixed-width to AP |
| `ap.extui` | `(iN) -> int` | Unsigned fixed-width to AP |
| `ap.trunci` | `(int) -> iN` | Modular reduction to N bits |
| `ap.index_cast` | `(index) -> int` | From MLIR index type |
| `ap.to_index` | `(int) -> index` | To MLIR index (runtime bounds check) |
| `ap.bits.from_static` | `(iN) -> bits` | Static to dynamic bitvector |
| `ap.bits.to_static` | `(bits) -> iN` | Dynamic to static (asserts width) |
| `ap.bits.from_int` | `(int, index) -> bits` | Integer to bitvector (low N bits) |
| `ap.bits.to_uint` | `(bits) -> int` | Unsigned interpretation |
| `ap.bits.to_sint` | `(bits) -> int` | Signed (two's complement) interpretation |

### Constraints

| Op | Signature | Description |
|---|---|---|
| `ap.constrain` | `(int) -> int<C>` | Assert integer range; runtime check or elided |
| `ap.relax` | `(int<C>) -> int` | Drop constraints (zero cost) |
| `ap.bits.constrain` | `(bits, index) -> bits` | Assert bitvector width |

```mlir
%x = ap.constrain %v : !ap.int to !ap.int<32, 64>
%y = ap.relax %x : !ap.int<32, 64> to !ap.int
%bv = ap.bits.constrain %raw, %c32 : !ap.bits  // assert width is 32
```

`ap.bits.constrain` takes the width as an `index` SSA value. When the width is
a constant, downstream passes can resolve the bitvector to `iN`.

### Arbitrary Values

| Op | Signature | Description |
|---|---|---|
| `ap.arbitrary` | `() -> int` | Non-deterministic integer |
| `ap.rarbitrary` | `() -> real` | Non-deterministic real |
| `ap.bits.arbitrary` | `(index) -> bits` | Non-deterministic bitvector of given width |
| `ap.bits.arbitrary_static` | `() -> iN` | Non-deterministic static bitvector |

## Constant Folding

All integer, real, and bitvector operations fold when all operands are
constants. The canonicalize pass performs this automatically.

Integer folds use LLVM's `APInt` arithmetic. Real folds use cross-multiplication
on the `RationalAttr` numerator/denominator pairs. Bitvector folds use `APInt`
with the appropriate width.

## Constraint Propagation

A dedicated analysis pass propagates constraints through arithmetic:

**Integer range propagation**:
```
addi(!ap.int<0 to 10>, !ap.int<0 to 20>)   -> !ap.int<0 to 30>
muli(!ap.int<-5 to 5>, !ap.int<0 to 10>)   -> !ap.int<-50 to 50>
```

**Bitvector width propagation**:
```
ap.bits.add(constrain(a, 32), constrain(b, 32)) -> constrain(result, 32)
ap.bits.concat(constrain(a, 11), constrain(b, 21)) -> constrain(result, 32)
ap.bits.extract(constrain(a, 32), 0, 8) -> constrain(result, 8)
```

## Lowering Strategy

1. **Constraint propagation** -- propagate integer ranges and bitvector widths.
2. **Inter-procedural monomorphization** -- specialize functions based on
   constant constraints at call sites.
3. **APToComb** -- width-constrained `!ap.bits` with constant widths are lowered
   to `iN` + `comb` ops.
4. **APToArith** -- range-constrained `!ap.int` are lowered to the narrowest
   `iN` + `arith` ops.
5. **Inlining** -- inline the now-static specialized functions.
6. **Fallback** -- unconstrained integers lower to a runtime bignum library;
   unconstrained bitvectors lower to a runtime dynamic bitvector library;
   reals lower to a rational arithmetic library.

## Example

```mlir
func.func @add_bits(%a: !ap.bits, %b: !ap.bits, %w: !ap.int) -> !ap.bits {
  %idx = ap.to_index %w : !ap.int -> index
  %a_w = ap.bits.constrain %a, %idx : !ap.bits
  %b_w = ap.bits.constrain %b, %idx : !ap.bits
  %sum = ap.bits.add %a_w, %b_w : !ap.bits
  return %sum : !ap.bits
}

// After constraint propagation + monomorphization with w=32:
func.func @add_bits$w32(%a: i32, %b: i32) -> i32 {
  %sum = comb.add %a, %b : i32
  return %sum : i32
}
```
