# AP Dialect -- Arbitrary Precision Arithmetic

The `ap` dialect provides operations on arbitrary-precision integers and reals.
It is the arbitrary-precision analog of MLIR's `arith` dialect: same role, same
conventions, but without fixed-width constraints. It is not specific to any
source language.

## Types

### `!ap.int` -- Arbitrary-precision integer

Represents a mathematical integer (Z). The type itself carries no constraint
information -- constraints are expressed as operations (see
[Constraints](#constraints)).

```mlir
!ap.int
```

All `ap` integer operations accept `!ap.int` via the `APIntLike` type
constraint.

### `!ap.real` -- Arbitrary-precision real

Represents an exact rational number (Q).

```mlir
!ap.real
```

## Attributes

### `#ap.rational` -- Rational number attribute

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

All arithmetic operations are `Pure`. `APIntLike` matches `!ap.int`;
`APRealLike` matches `!ap.real`.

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
distinction -- arbitrary-precision integers are inherently signed.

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

### Constraints

Constraints restrict the set of values an `!ap.int` can hold. They are
expressed as ops rather than type parameters, so constraint bounds can
reference SSA values (e.g., function type parameters).

#### `ap.constrain`

Assert that a value belongs to a set of exact values and/or inclusive ranges.
The result is the same value with the constraint attached for analysis purposes.
Lowers to a runtime check or is elided if provably safe.

Takes one `!ap.int` input, an optional set of exact `!ap.int` values in
braces, and an optional set of `[lo, hi]` inclusive ranges in brackets. At
least one exact value or range must be provided.

```mlir
// Exact values: integer{4, 8}
%x = ap.constrain %v, {%c4, %c8} : !ap.int

// Range: integer{0..255}
%y = ap.constrain %v, [%c0, %c255] : !ap.int

// Mixed: integer{7, 1..5, 20..N}
%z = ap.constrain %v, {%c7}, [%c1, %c5], [%c20, %N] : !ap.int

// Parametric constraint: integer{0..N-1}
%w = ap.constrain %v, [%c0, %n_minus_1] : !ap.int
```

When all bound operands are `ap.constant`, the constraint is statically
known and can be used by analysis passes. When bounds are dynamic (e.g.,
function type parameters), the constraint becomes fully static after
monomorphization resolves the parameters.

## Constant Folding

All integer and real operations fold when all operands are constants. The
canonicalize pass (`--canonicalize`) performs this automatically.

Integer folds use LLVM's `APInt` arithmetic. Real folds use cross-multiplication
on the `RationalAttr` numerator/denominator pairs, with automatic GCD reduction.
Cross-domain folds work: `int_to_real` converts an integer constant to a
rational `n/1`, and `real_to_int` divides numerator by denominator with the
specified rounding mode.

The `constrain` fold emits a compile-time error if a constant provably violates
a fully-static constraint set.

## Constraint Propagation

A dedicated analysis pass (`ap-propagate-constraints`) inserts `ap.constrain`
ops after arithmetic operations based on the constraints of their operands.
It uses interval arithmetic over constraint sets:

```mlir
// Before:
%a = ap.constrain %raw_a, [%c0, %c10] : !ap.int
%b = ap.constrain %raw_b, [%c0, %c20] : !ap.int
%sum = ap.addi %a, %b : !ap.int

// After constraint propagation:
%a = ap.constrain %raw_a, [%c0, %c10] : !ap.int
%b = ap.constrain %raw_b, [%c0, %c20] : !ap.int
%sum_raw = ap.addi %a, %b : !ap.int
%sum = ap.constrain %sum_raw, [%c0, %c30] : !ap.int
```

This enables downstream passes (width selection, `ap-expand-to-index`) to
determine concrete ranges for values.

## Lowering Strategy

1. **Constraint propagation** -- insert `ap.constrain` ops through the IR based
   on arithmetic rules.
2. **Expand to index** (`ap-expand-to-index`) -- for `ap.to_index` with small
   discrete constraint sets, expand to `scf.if` chains yielding constant
   indices.
3. **Monomorphization** -- specialize generic functions for concrete type
   parameter values, making parametric constraints static.
4. **Width selection** -- choose the narrowest `iN` covering each constraint
   range.
5. **Lower to `arith`** -- replace `ap.addi` with `arith.addi` on `iN`, insert
   overflow checks where needed.
6. **Fallback** -- unconstrained integers lower to a runtime bigint library;
   reals lower to a rational arithmetic library.

## Example

```mlir
func.func @add_constrained(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %c32 = ap.constant 32 : !ap.int
  %c64 = ap.constant 64 : !ap.int
  %a_c = ap.constrain %a, {%c32, %c64} : !ap.int
  %c0 = ap.constant 0 : !ap.int
  %c10 = ap.constant 10 : !ap.int
  %b_c = ap.constrain %b, [%c0, %c10] : !ap.int
  %sum = ap.addi %a_c, %b_c : !ap.int
  return %sum : !ap.int
}

// After constraint propagation, an ap.constrain is inserted on %sum
// with the range [32, 74] (= {32,64} + {0..10}).
```
