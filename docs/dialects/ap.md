# AP Dialect — Arbitrary Precision Arithmetic

The `ap` dialect provides operations on arbitrary-precision integers and reals.
It is the arbitrary-precision analog of MLIR's `arith` dialect: same role, same
conventions, but without fixed-width constraints. It is not specific to any
source language.

## Types

### `!ap.int` — Arbitrary-precision integer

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

**Syntax**: bare integers are exact values, `to` denotes inclusive ranges,
commas separate constraint elements.

All `ap` integer operations accept any `!ap.int` variant via an `APIntLike`
type constraint.

### `!ap.real` — Arbitrary-precision real

Represents an exact rational number (Q). No constraint variant.

## Attributes

### `#ap.rational` — Rational number attribute

Stores an exact rational as a reduced `numerator / denominator` pair.
Invariants: denominator is always positive, the fraction is reduced by GCD,
and both APInts use minimum significant bits. This ensures that two
mathematically equal rationals have identical storage representations.

```mlir
#ap.rational<3 / 7>
#ap.rational<-1 / 2>
```

Canonicalization during construction: `6 / 14` becomes `3 / 7`,
`3 / -7` becomes `-3 / 7`, `0 / 5` becomes `0 / 1`.

## Operations

All arithmetic operations are `Pure`. A type constraint `APIntLike` matches
any `!ap.int` regardless of constraints; `APRealLike` matches `!ap.real`.

### Constants

| Op | Signature | Notes |
|---|---|---|
| `ap.constant` | `() -> !ap.int` | `ConstantLike`; integer attribute; folds to itself |
| `ap.rconstant` | `() -> !ap.real` | `ConstantLike`; `RationalAttr` (numerator/denominator); folds to itself |

```mlir
%a = ap.constant 42 : !ap.int
%b = ap.constant -99999999999999999999 : !ap.int
%r = ap.rconstant 3 / 7 : !ap.real
```

### Integer Arithmetic

| Op | Signature | Description |
|---|---|---|
| `ap.addi` | `(int, int) -> int` | Addition |
| `ap.subi` | `(int, int) -> int` | Subtraction |
| `ap.muli` | `(int, int) -> int` | Multiplication |
| `ap.divi` | `(int, int) -> int` | Truncating division (toward zero) |
| `ap.floordivi` | `(int, int) -> int` | Floor division (toward -inf) |
| `ap.ceildivi` | `(int, int) -> int` | Ceiling division (toward +inf) |
| `ap.remi` | `(int, int) -> int` | Remainder (sign follows dividend; pairs with `divi`) |
| `ap.modi` | `(int, int) -> int` | Modulo (always non-negative; pairs with `floordivi`) |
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
distinction — arbitrary-precision integers are inherently signed.

### Real Arithmetic

| Op | Signature | Description |
|---|---|---|
| `ap.addr` | `(real, real) -> real` | Addition |
| `ap.subr` | `(real, real) -> real` | Subtraction |
| `ap.mulr` | `(real, real) -> real` | Multiplication |
| `ap.divr` | `(real, real) -> real` | Division |
| `ap.negr` | `(real) -> real` | Negation |
| `ap.absr` | `(real) -> real` | Absolute value |
| `ap.powr` | `(real, int) -> real` | Exponentiation (integer exponent; exact) |
| `ap.minr` | `(real, real) -> real` | Minimum |
| `ap.maxr` | `(real, real) -> real` | Maximum |

### Real Comparison

```mlir
%r = ap.cmpr lt, %a, %b : !ap.real  // -> i1
```

Same predicates as `ap.cmpi`.

### Arbitrary Values

| Op | Signature | Description |
|---|---|---|
| `ap.arbitrary` | `() -> !ap.int` | Non-deterministic integer; valid but unspecified value |
| `ap.rarbitrary` | `() -> !ap.real` | Non-deterministic real; valid but unspecified value |

```mlir
%x = ap.arbitrary : !ap.int
%r = ap.rarbitrary : !ap.real
```

These lower per-backend: to a free variable for SMT, `undef` for LLVM, or zero
for simulation.

### Conversions

| Op | Signature | Description |
|---|---|---|
| `ap.int_to_real` | `(!ap.int) -> !ap.real` | Exact conversion |
| `ap.real_to_int` | `(!ap.real) -> !ap.int` | With `rounding_mode` attr: `floor`, `ceil`, `truncate`, `nearest` |
| `ap.extsi` | `(iN) -> !ap.int` | Signed interpretation of fixed-width to AP |
| `ap.extui` | `(iN) -> !ap.int` | Unsigned interpretation of fixed-width to AP |
| `ap.trunci` | `(!ap.int) -> iN` | Modular reduction to N bits |
| `ap.index_cast` | `(index) -> !ap.int` | From MLIR index type |
| `ap.to_index` | `(!ap.int) -> index` | To MLIR index type; runtime error if negative or too large |

```mlir
%x = ap.extsi %hw_val : i32 -> !ap.int
%y = ap.trunci %ap_val : !ap.int -> i16
%r = ap.real_to_int %v {rounding_mode = #ap<rounding_mode floor>}
       : !ap.real -> !ap.int
```

### Constraint Operations

| Op | Signature | Description |
|---|---|---|
| `ap.constrain` | `(!ap.int) -> !ap.int<C>` | Assert value satisfies constraint; lowers to runtime check or is elided if provably safe |
| `ap.relax` | `(!ap.int<C>) -> !ap.int` | Drop constraints (zero cost) |

```mlir
%x = ap.constrain %v : !ap.int to !ap.int<32, 64>
%y = ap.relax %x : !ap.int<32, 64> to !ap.int
```

## Constant Folding

All integer and real operations fold when all operands are constants. The
canonicalize pass (`--canonicalize`) performs this automatically.

Integer folds use LLVM's `APInt` arithmetic. Real folds use cross-multiplication
on the `RationalAttr` numerator/denominator pairs, with automatic GCD reduction.
Cross-domain folds work: `int_to_real` converts an integer constant to a
rational `n/1`, and `real_to_int` divides numerator by denominator with the
specified rounding mode.

The `constrain` fold emits a compile-time error if a constant provably violates
the constraint set.

## Constraint Propagation

Not built into ops — a dedicated analysis pass propagates constraints through
arithmetic using interval arithmetic over constraint sets:

```
addi(!ap.int<0 to 10>, !ap.int<0 to 20>)   -> !ap.int<0 to 30>
muli(!ap.int<-5 to 5>, !ap.int<0 to 10>)   -> !ap.int<-50 to 50>
negi(!ap.int<0 to 255>)                     -> !ap.int<-255 to 0>
addi(!ap.int<32, 64>, !ap.int<0>)           -> !ap.int<32, 64>
```

This pass tightens result types, enabling downstream lowering and
monomorphization to use the minimal set of concrete types.

## Lowering Strategy

1. **Constraint inference** — propagate constraints through the IR.
2. **Monomorphization** — specialize generic functions based on constraint sets.
3. **Width selection** — choose the narrowest `iN` covering each constraint
   range.
4. **Lower to `arith`** — replace `ap.addi` with `arith.addi` on `iN`, insert
   overflow checks where needed.
5. **Fallback** — unconstrained integers lower to a runtime bigint library;
   reals lower to a rational arithmetic library.

## Example

```mlir
func.func @add_constrained(%a: !ap.int<32, 64>, %b: !ap.int<0 to 10>) -> !ap.int {
  %sum = ap.addi %a, %b : !ap.int<32, 64>, !ap.int<0 to 10> -> !ap.int
  return %sum : !ap.int
}

// After constraint inference:
func.func @add_constrained(%a: !ap.int<32, 64>, %b: !ap.int<0 to 10>) -> !ap.int<32 to 74> {
  %sum = ap.addi %a, %b : !ap.int<32, 64>, !ap.int<0 to 10> -> !ap.int<32 to 74>
  return %sum : !ap.int<32 to 74>
}
```
