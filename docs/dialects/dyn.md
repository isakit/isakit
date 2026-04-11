# `dyn` Dialect -- Dynamic Bitvectors

The `dyn` dialect provides operations on dynamically-sized bitvectors. It is the
dynamic-width counterpart to CIRCT's `comb` dialect: where `comb` encodes
bitvector width in the MLIR type system (e.g., `i32`), `dyn` tracks width at
runtime.

## Type

The dialect defines a single type:

```mlir
!dyn.bits
```

A bitvector whose width is determined at runtime. If the width is statically
known, prefer MLIR's built-in `iN` with `comb` ops instead. Conversion between
static and dynamic representations is explicit (see [Conversions](#conversions)).

## Operations

All operations are `Pure` (no side effects). Size and count parameters use
`index`. Unless otherwise noted, binary and variadic operations require
same-width operands and produce a result of the same width.

### Construction and Query

#### `dyn.constant`

Create a constant bitvector from an attribute.

```mlir
%0 = dyn.constant dense<[1, 0, 1, 1]> : !dyn.bits
```

#### `dyn.zeros`

Create an all-zero bitvector of the given width.

```mlir
%0 = dyn.zeros %width : !dyn.bits
```

| Operand | Type    |
|---------|---------|
| `width` | `index` |

#### `dyn.ones`

Create an all-one bitvector of the given width.

```mlir
%0 = dyn.ones %width : !dyn.bits
```

| Operand | Type    |
|---------|---------|
| `width` | `index` |

#### `dyn.width`

Return the runtime width of a bitvector.

```mlir
%w = dyn.width %bv : index
```

| Operand | Type        |
|---------|-------------|
| `bv`    | `!dyn.bits` |

#### `dyn.arbitrary`

Create a non-deterministic bitvector. The result is a valid value but which
specific value is unspecified. Has two forms: a dynamic form that takes a runtime
width and returns `!dyn.bits`, and a static form that returns `iN` directly.

```mlir
// Dynamic: arbitrary bitvector of runtime-determined width
%0 = dyn.arbitrary %width : !dyn.bits

// Static: arbitrary bitvector of statically known width
%1 = dyn.arbitrary : i32
```

| Operand | Type    | Notes               |
|---------|---------|---------------------|
| `width` | `index` | Dynamic form only   |

Lowers per-backend: to a free variable for SMT, `undef` for LLVM, or zero for
simulation.

### Arithmetic

Modular arithmetic. Results are truncated to the operand width.

#### `dyn.add`

Addition. Variadic and commutative.

```mlir
%0 = dyn.add %a, %b : !dyn.bits
%1 = dyn.add %a, %b, %c : !dyn.bits
```

#### `dyn.mul`

Multiplication. Variadic and commutative.

```mlir
%0 = dyn.mul %a, %b : !dyn.bits
```

#### `dyn.sub`

Subtraction.

```mlir
%0 = dyn.sub %a, %b : !dyn.bits
```

#### `dyn.divu`

Unsigned division.

```mlir
%0 = dyn.divu %a, %b : !dyn.bits
```

#### `dyn.divs`

Signed division.

```mlir
%0 = dyn.divs %a, %b : !dyn.bits
```

#### `dyn.modu`

Unsigned modulo.

```mlir
%0 = dyn.modu %a, %b : !dyn.bits
```

#### `dyn.mods`

Signed modulo.

```mlir
%0 = dyn.mods %a, %b : !dyn.bits
```

### Bitwise

#### `dyn.and`

Bitwise AND. Variadic and commutative.

```mlir
%0 = dyn.and %a, %b : !dyn.bits
%1 = dyn.and %a, %b, %c : !dyn.bits
```

#### `dyn.or`

Bitwise OR. Variadic and commutative.

```mlir
%0 = dyn.or %a, %b : !dyn.bits
```

#### `dyn.xor`

Bitwise XOR. Variadic and commutative.

```mlir
%0 = dyn.xor %a, %b : !dyn.bits
```

#### `dyn.not`

Bitwise complement. Unary.

```mlir
%0 = dyn.not %a : !dyn.bits
```

### Shifts

The shift amount is `index`. The result has the same width as the input. Bits
shifted out are discarded; bits shifted in are zero-filled (for `shl` and
`lshr`) or sign-filled (for `ashr`).

#### `dyn.shl`

Shift left.

```mlir
%0 = dyn.shl %bv, %amount : !dyn.bits
```

| Operand  | Type        |
|----------|-------------|
| `bv`     | `!dyn.bits` |
| `amount` | `index`     |

#### `dyn.lshr`

Logical shift right.

```mlir
%0 = dyn.lshr %bv, %amount : !dyn.bits
```

| Operand  | Type        |
|----------|-------------|
| `bv`     | `!dyn.bits` |
| `amount` | `index`     |

#### `dyn.ashr`

Arithmetic shift right.

```mlir
%0 = dyn.ashr %bv, %amount : !dyn.bits
```

| Operand  | Type        |
|----------|-------------|
| `bv`     | `!dyn.bits` |
| `amount` | `index`     |

### Comparison

#### `dyn.icmp`

Integer comparison. Returns `i1`. Same-width operands required.

```mlir
%0 = dyn.icmp eq %a, %b : !dyn.bits
%1 = dyn.icmp ult %a, %b : !dyn.bits
```

Predicates: `eq`, `ne`, `ult`, `ule`, `ugt`, `uge`, `slt`, `sle`, `sgt`,
`sge`.

### Bit Manipulation

#### `dyn.extract`

Extract a contiguous range of bits. Both offset and length are dynamic.

```mlir
%0 = dyn.extract %bv, %offset, %length : !dyn.bits
```

| Operand  | Type        | Description                  |
|----------|-------------|------------------------------|
| `bv`     | `!dyn.bits` | Source bitvector              |
| `offset` | `index`     | Low bit position (inclusive)  |
| `length` | `index`     | Number of bits to extract     |

#### `dyn.inject`

Replace a contiguous range of bits starting at a dynamic offset. The result has
the same width as the input.

```mlir
%0 = dyn.inject %bv, %offset, %val : !dyn.bits
```

| Operand  | Type        | Description                            |
|----------|-------------|----------------------------------------|
| `bv`     | `!dyn.bits` | Target bitvector                       |
| `offset` | `index`     | Low bit position to start replacing at |
| `val`    | `!dyn.bits` | Value to inject                        |

#### `dyn.concat`

Concatenate bitvectors. Variadic. The result width is the sum of the input
widths. Operands are ordered MSB-first (matching `comb.concat` convention).

```mlir
%0 = dyn.concat %hi, %lo : !dyn.bits, !dyn.bits
%1 = dyn.concat %a, %b, %c : !dyn.bits, !dyn.bits, !dyn.bits
```

#### `dyn.replicate`

Replicate a bitvector N times. Result width is `width(bv) * count`.

```mlir
%0 = dyn.replicate %bv, %count : !dyn.bits
```

| Operand | Type        |
|---------|-------------|
| `bv`    | `!dyn.bits` |
| `count` | `index`     |

#### `dyn.reverse`

Reverse bit order. Result has the same width.

```mlir
%0 = dyn.reverse %bv : !dyn.bits
```

#### `dyn.parity`

Bitwise parity (XOR reduction). Returns `i1`.

```mlir
%0 = dyn.parity %bv : i1
```

### Size Changes

The target width is `index`.

#### `dyn.zext`

Zero-extend to a wider width.

```mlir
%0 = dyn.zext %bv, %width : !dyn.bits
```

| Operand | Type        |
|---------|-------------|
| `bv`    | `!dyn.bits` |
| `width` | `index`     |

#### `dyn.sext`

Sign-extend to a wider width.

```mlir
%0 = dyn.sext %bv, %width : !dyn.bits
```

| Operand | Type        |
|---------|-------------|
| `bv`    | `!dyn.bits` |
| `width` | `index`     |

#### `dyn.trunc`

Truncate to a narrower width (discard high bits).

```mlir
%0 = dyn.trunc %bv, %width : !dyn.bits
```

| Operand | Type        |
|---------|-------------|
| `bv`    | `!dyn.bits` |
| `width` | `index`     |

### Conversions

#### `dyn.from_static`

Convert a static `iN` value to `!dyn.bits`.

```mlir
%0 = dyn.from_static %val : i32 -> !dyn.bits
```

#### `dyn.to_static`

Convert `!dyn.bits` to a static `iN`. The runtime width must match N.

```mlir
%0 = dyn.to_static %bv : !dyn.bits -> i32
```

#### `dyn.from_int`

Convert an arbitrary-precision integer to a bitvector of the given width. Takes
the low `width` bits of the two's complement representation.

```mlir
%0 = dyn.from_int %val, %width : (!ap.int, index) -> !dyn.bits
```

#### `dyn.to_uint`

Interpret a bitvector as an unsigned arbitrary-precision integer.

```mlir
%0 = dyn.to_uint %bv : !dyn.bits -> !ap.int
```

#### `dyn.to_sint`

Interpret a bitvector as a signed (two's complement) arbitrary-precision
integer.

```mlir
%0 = dyn.to_sint %bv : !dyn.bits -> !ap.int
```

## Lowering

Two primary lowering paths:

* **dyn -> comb**: When width can be statically resolved (via constant
  propagation or other analysis), convert `!dyn.bits` values to `iN` and replace
  `dyn` ops with `comb` equivalents. This is the most important optimization.
* **dyn -> LLVM**: For truly dynamic widths, lower to a runtime library with
  explicit width tracking (bignum-style backing store).
