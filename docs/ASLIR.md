# ASL IR Design

This document describes the design of the ASL MLIR dialect (`asl`), an
intermediate representation for ASL1 programs. The dialect sits between the
ASLKit frontend (parser + type checker) and multiple backends (C, SMT, Lean,
ASL round-trip). Its purpose is to provide a single place for analysis,
optimization, and partial evaluation before lowering to target-specific
representations.

## Design Principles

1. **Preserve ASL semantics.** The dialect represents ASL operations directly
   (bitvector arithmetic, slicing, structured control flow) rather than
   immediately lowering to generic integer or memory operations. This keeps
   the IR close to the spec and makes it natural to lower to any target.

2. **AST-level structured control flow.** ASL has no `goto`. All control
   flow is structured (if/case/for/while/repeat) with early return. The
   IR uses MLIR regions to represent this directly as an AST-level
   dialect -- structured ops accept both `asl.yield` and `asl.return` as
   terminators, unlike `scf` which enforces single-exit regions. A
   restructuring pass eliminates early returns before lowering to
   backends or applying analyses that require `RegionBranchOpInterface`.

3. **SSA for locals, side effects for state.** Local variables become SSA
   values. Global state (registers, memory, global variables) is accessed
   through side-effecting operations. This matches the natural split in ASL
   between pure computation and architectural state mutation.

4. **Monomorphization.** ASL requires bitvector widths to be symbolically
   evaluable, and type parameters are always supplied as concrete values at
   every call site. The IR monomorphizes all functions: each `asl.bits<N>`
   has a concrete width, and there is no polymorphic bitvector type. This
   simplifies the type system and eliminates the need for a width resolution
   pass.

## Types

### `!asl.int`

Arbitrary-precision integer. Corresponds to ASL's `integer` type.

ASL also has constrained integer types (`integer{2,4,8}`,
`integer{0..3}`). These constraints are a type-checking concern and are
not represented in the IR. A constrained integer is just `!asl.int` at the
IR level; integer range analysis can derive bounds independently.

### `!asl.bits<N>`

Bitvector of width `N`, where `N` is a non-negative integer attribute
(zero-width bitvectors are permitted by the spec). Corresponds to ASL's
`bits(N)` type. The width is always statically known due to
monomorphization.

### `!asl.real`

Arbitrary-precision rational number. Corresponds to ASL's `real` type,
which represents exact mathematical rationals with no bound on precision.
This is not IEEE 754 floating point.

Lowered to exact rationals per backend: GMP `mpq_t` for C, `Real` for
SMT-LIB, `Rat` for Lean. Rarely used outside of floating-point pseudocode.

### `!asl.string`

String type. Used for print statements and a few diagnostic operations in
the spec. Not performance-critical.

### Standard MLIR types used directly

| ASL type   | MLIR type      | Notes                    |
|------------|----------------|--------------------------|
| `boolean`  | `i1`           | Standard MLIR integer    |
| `bit`      | `!asl.bits<1>` | Collapsed into bits      |

### `!asl.enum<"Name">`

Named enumeration type. Values are represented as `asl.enum_constant`
operations. Lowered to integers for C, symbolic constants for SMT/Lean.

### `!asl.record<"Name", {field1 : T1, field2 : T2, ...}>`

Named record (struct) type with typed fields. Lowered to C structs, SMT
datatypes, or Lean structures.

### `!asl.exception<"Name", {field1 : T1, field2 : T2, ...}>`

Named exception type with typed fields. Distinct from records -- exception
types have their own subtype hierarchy used for catch matching. Lowered
to C structs, SMT datatypes, or Lean structures (same representation as
records, but semantically separate for type checking).

### `!asl.array<N, T>`

Fixed-length array of `N` elements of type `T`. Corresponds to ASL's
`array [[N]] of T` with integer indexing. Lowered to C arrays, SMT arrays
(`Array Int T`), or Lean `Vector`.

### `!asl.enum_array<"EnumName", T>`

Array indexed by enumeration labels rather than integers. Corresponds to
ASL's `array [[EnumName]] of T`. The size is determined by the number of
labels in the enumeration. Lowered to C arrays (with enum-to-int index),
SMT arrays, or Lean functions.

### Tuples

ASL tuples (used for multiple return values) are represented as multiple
SSA results on the defining operation, following standard MLIR convention.
No separate tuple type is needed.

## Operations

### Constants

```mlir
%c = asl.const.int 42
%b = asl.const.bits 0xFF : !asl.bits<8>
%s = asl.const.string "hello"
%e = asl.enum_constant "AccType_NORMAL" : !asl.enum<"AccType">
%t = arith.constant true
%r = asl.const.real 157 / 50             // represents 3.14 exactly
```

Bitvector constants carry both the value and the width in the result type.
Boolean constants use `arith.constant` with `i1`. Real constants are
backed by a `#asl.rational` attribute -- a numerator/denominator pair of
arbitrary-precision integers, always stored in reduced form. This
preserves exact arithmetic for expressions like `2.0^-52`. The assembly
format prints the denominator only when it is not 1 (e.g., `asl.const.real 7`
for integer-valued rationals).

### Integer Arithmetic

```mlir
%r = asl.add_int %a, %b : !asl.int
%r = asl.sub_int %a, %b : !asl.int
%r = asl.mul_int %a, %b : !asl.int
%r = asl.div_int %a, %b : !asl.int       // exact division (b > 0, b divides a)
%r = asl.fdiv_int %a, %b : !asl.int      // flooring division (toward -inf, b > 0)
%r = asl.frem_int %a, %b : !asl.int      // flooring remainder: a - fdiv(a,b)*b
%r = asl.exp_int %a, %b : !asl.int       // exponentiation (b >= 0)
%r = asl.neg_int %a : !asl.int
%r = asl.shl_int %a, %b : !asl.int       // a * 2^b (b >= 0)
%r = asl.shr_int %a, %b : !asl.int       // fdiv(a, 2^b) (b >= 0)
```

### Integer Comparisons

```mlir
%r = asl.eq_int %a, %b : !asl.int -> i1
%r = asl.ne_int %a, %b : !asl.int -> i1
%r = asl.lt_int %a, %b : !asl.int -> i1
%r = asl.le_int %a, %b : !asl.int -> i1
%r = asl.gt_int %a, %b : !asl.int -> i1
%r = asl.ge_int %a, %b : !asl.int -> i1
```

### Bitvector Arithmetic

All bitvector binary operations require both operands to have the same type.
The result has the same type as the operands.

```mlir
%r = asl.add_bits %a, %b : !asl.bits<32>
%r = asl.sub_bits %a, %b : !asl.bits<32>
%r = asl.and_bits %a, %b : !asl.bits<32>
%r = asl.or_bits  %a, %b : !asl.bits<32>
%r = asl.xor_bits %a, %b : !asl.bits<32>
%r = asl.not_bits %a     : !asl.bits<32>
```

These are the ASL1 primitive bitvector operations. Note that `mul_bits`
and `neg_bits` are not language primitives -- bitvector multiplication
goes through `cvt_bits_uint` -> `mul_int` -> `cvt_int_bits`, and
bitvector negation is `sub_bits(Zeros, x)`.

### Mixed Bitvector-Integer Arithmetic

ASL allows adding/subtracting an integer to/from a bitvector directly.
The integer is converted to an unsigned value, the operation is performed
modulo 2^N, and the result has the same bitvector type.

```mlir
%r = asl.add_bits_int %bv, %i : !asl.bits<32>, !asl.int
%r = asl.sub_bits_int %bv, %i : !asl.bits<32>, !asl.int
```

### Bitvector Comparisons

```mlir
%r = asl.eq_bits %a, %b : !asl.bits<32> -> i1
%r = asl.ne_bits %a, %b : !asl.bits<32> -> i1
```

Note: ASL does not define ordered comparisons (`<`, `>`) on bitvectors
directly. These go through `UInt`/`SInt` conversion to integers first.

### Bitvector Shifts

Shift operations take a bitvector and an integer shift amount. The result
has the same type as the input bitvector. These are not ASL1 language
primitives (the language only has `shl_int`/`shr_int` on integers), but
are promoted from the AArch64 stdlib because they are pervasive.

```mlir
%r = asl.lsl %x, %shift : !asl.bits<32>, !asl.int
%r = asl.lsr %x, %shift : !asl.bits<32>, !asl.int
%r = asl.asr %x, %shift : !asl.bits<32>, !asl.int
%r = asl.ror %x, %shift : !asl.bits<32>, !asl.int
```

### Slicing

Slicing operations correspond to ASL's slice syntax. These are first-class
operations rather than syntactic sugar because they are pervasive in the spec
and map directly to SMT `extract` / Lean `BitVec.extractLsb`.

```mlir
// x[hi:lo] -- extract bits hi down to lo (inclusive)
%r = asl.slice %x, %hi, %lo : !asl.bits<32> -> !asl.bits<8>

// x[lo +: width] -- extract 'width' bits starting at 'lo'
%r = asl.slice_width %x, %lo, %width : !asl.bits<32> -> !asl.bits<8>

// x[lo *: width] -- extract 'width' bits starting at lo*width
%r = asl.slice_elem %x, %lo, %width : !asl.bits<32> -> !asl.bits<8>

// x[hi:lo] = val -- set bits hi down to lo
%r = asl.set_slice %x, %hi, %lo, %val : !asl.bits<32>, !asl.bits<8> -> !asl.bits<32>

// x[lo +: width] = val
%r = asl.set_slice_width %x, %lo, %width, %val : !asl.bits<32>, !asl.bits<8> -> !asl.bits<32>

// Single bit extraction: x[i]
%r = asl.get_bit %x, %i : !asl.bits<32> -> !asl.bits<1>

// Single bit update: x[i] = b
%r = asl.set_bit %x, %i, %b : !asl.bits<32>, !asl.bits<1> -> !asl.bits<32>
```

`set_slice` returns a new value (SSA). The IRGen pass converts ASL's
mutating slice assignment (`x[hi:lo] = val`) into a `set_slice` producing
a new SSA value that replaces the variable binding.

### Concatenation and Replication

```mlir
%r = asl.concat %hi, %lo : !asl.bits<16>, !asl.bits<16> -> !asl.bits<32>
%r = asl.replicate %x, %count : !asl.bits<8>, !asl.int -> !asl.bits<32>
%r = asl.zeros %width : !asl.int -> !asl.bits<32>
%r = asl.ones %width : !asl.int -> !asl.bits<32>
```

### Conversions

These correspond to ASL's `UInt`, `SInt`, `ZeroExtend`, `SignExtend`, and
cast operations. They are the bridge between the integer and bitvector domains.

```mlir
// Bitvector to integer
%r = asl.cvt_bits_uint %x : !asl.bits<32> -> !asl.int
%r = asl.cvt_bits_sint %x : !asl.bits<32> -> !asl.int

// Integer to bitvector (truncating)
%r = asl.cvt_int_bits %x : !asl.int -> !asl.bits<32>

// Width changes
%r = asl.zero_extend %x : !asl.bits<32> -> !asl.bits<64>
%r = asl.sign_extend %x : !asl.bits<32> -> !asl.bits<64>
%r = asl.truncate %x : !asl.bits<64> -> !asl.bits<32>
```

The target width is encoded in the result type.

### Real Arithmetic

```mlir
%r = asl.add_real %a, %b : !asl.real
%r = asl.sub_real %a, %b : !asl.real
%r = asl.mul_real %a, %b : !asl.real
%r = asl.div_real %a, %b : !asl.real      // exact rational division (b != 0)
%r = asl.exp_real %a, %b : !asl.real, !asl.int  // a^b (a != 0 or b >= 0)
%r = asl.neg_real %a : !asl.real
```

Mixed int-real multiplication (the spec allows `int * real` and
`real * int`):

```mlir
%r = asl.mul_int_real %i, %x : !asl.int, !asl.real
%r = asl.mul_real_int %x, %i : !asl.real, !asl.int
```

### Real Conversions and Misc

```mlir
// Integer to real
%r = asl.cvt_int_real %x : !asl.int -> !asl.real

// Real to integer (floor / ceiling)
%r = asl.round_down %x : !asl.real -> !asl.int    // RoundDown (floor)
%r = asl.round_up %x : !asl.real -> !asl.int      // RoundUp (ceiling)

// Absolute value
%r = asl.abs_real %x : !asl.real

// Square root (rounded to given precision)
%r = asl.sqrt_real %x, %prec : !asl.real, !asl.int -> !asl.real
```

These are used in the floating-point pseudocode subsystem. All
real-number usage in the AArch64 spec is confined to FP helper functions
(`FPRound`, `FPUnpack`, `FPSqrt`, etc.).

### Real Comparisons

```mlir
%r = asl.eq_real %a, %b : !asl.real -> i1
%r = asl.ne_real %a, %b : !asl.real -> i1
%r = asl.lt_real %a, %b : !asl.real -> i1
%r = asl.le_real %a, %b : !asl.real -> i1
%r = asl.gt_real %a, %b : !asl.real -> i1
%r = asl.ge_real %a, %b : !asl.real -> i1
```

### Enum Comparisons

```mlir
%r = asl.eq_enum %a, %b : !asl.enum<"Color"> -> i1
%r = asl.ne_enum %a, %b : !asl.enum<"Color"> -> i1
```

### String Operations

```mlir
%r = asl.eq_string %a, %b : !asl.string -> i1
%r = asl.ne_string %a, %b : !asl.string -> i1
%r = asl.concat_string %a, %b : !asl.string, !asl.string -> !asl.string

// Conversion to string (ASL's ++ operator auto-converts non-string operands)
%s = asl.to_string %x : !asl.int -> !asl.string
%s = asl.to_string %x : !asl.bits<32> -> !asl.string
%s = asl.to_string %x : i1 -> !asl.string
```

### Arrays

```mlir
// Array element read
%v = asl.array_get %arr, %idx
    : !asl.array<4, !asl.bits<64>>, !asl.int -> !asl.bits<64>

// Array element update (returns new array, SSA)
%arr2 = asl.array_set %arr, %idx, %val
    : !asl.array<4, !asl.bits<64>>, !asl.int, !asl.bits<64>
    -> !asl.array<4, !asl.bits<64>>

// Enum-indexed array access
%v = asl.enum_array_get %arr, %label
    : !asl.enum_array<"Color", !asl.bits<8>>, !asl.enum<"Color">
    -> !asl.bits<8>
%arr2 = asl.enum_array_set %arr, %label, %val
    : !asl.enum_array<"Color", !asl.bits<8>>, !asl.enum<"Color">,
      !asl.bits<8> -> !asl.enum_array<"Color", !asl.bits<8>>
```

### Control Flow

ASL has exclusively structured control flow. The IR preserves this using
regions, following the `scf` dialect's approach but with ASL-specific
semantics.

#### If

```mlir
%results:2 = asl.if %cond -> (!asl.bits<32>, !asl.bits<4>) {
  // then region
  asl.yield %v1, %v2 : !asl.bits<32>, !asl.bits<4>
} else {
  // else region
  asl.yield %v3, %v4 : !asl.bits<32>, !asl.bits<4>
}
```

`asl.if` can optionally yield values (for conditional expressions, for
forwarding mutated variables across branches in SSA, and for short-circuit
boolean desugaring). ASL's conditional expression `if e then a else b` lowers
to the same `asl.if` op with yields. When no values are yielded, the `else`
region may be omitted.

#### Case

```mlir
asl.case %scrutinee : !asl.enum<"AccType"> {
  asl.when ["AccType_NORMAL", "AccType_STREAM"] {
    // body for matching these enum values
    asl.yield
  }
  asl.when ["AccType_VEC"] {
    asl.yield
  }
  asl.otherwise {
    // default body
    asl.yield
  }
}
```

`asl.when` arms carry pattern attributes. Three pattern kinds are supported:

**Exact value patterns** (the common case, ~91% of arms in the AArch64 spec):
```mlir
asl.when ["val1", "val2"]             // enum labels
asl.when [0, 1, 5]                    // integer values
asl.when [0b0110, 0b1010]            // exact bitvector values
```

**Bitmask patterns** (~9% of arms, bitvector scrutinees only):
```mlir
asl.when [mask(0b110000, 0b010000)]  // mask=0b110000, value=0b010000
                                      // matches 'xx1010' where x = don't-care
```

A bitmask pattern `mask(m, v)` matches when `(scrutinee AND m) == v`.
Multiple patterns per arm are disjunctive (match any).

**Guarded patterns** (not used in AArch64, but supported for full ASL):
```mlir
asl.when [0, 1] {
  %guard = ...
  asl.guard %guard   // if guard is false, fall through to next arm
  // body
  asl.yield
}
```

`asl.otherwise` is the default arm. Case can also yield values.

The `IN` operator (`expr IN {patterns}`) is desugared during IRGen to
a combination of equality tests, mask-and-compare, and range checks
chained with `asl.if`, since it is a boolean expression rather than a
control flow construct.

#### For

```mlir
%result = asl.for %i = %lo to %hi iter_args(%acc = %init) -> !asl.bits<32> {
  // %i : !asl.int is the induction variable (immutable)
  %new_acc = ...
  asl.yield %new_acc : !asl.bits<32>
}
```

`asl.for` supports both upward (default) and downward iteration via an
attribute:

```mlir
asl.for %i = %hi downto %lo { ... }
```

`iter_args` carries loop-carried state, following the `scf.for` convention.
ASL `for` loops always have statically-bounded trip counts (the bounds are
integers), which is critical for the loop unrolling pass.

The index variable is immutable (let-bound in the spec -- assigning to it
is a type error). Bounds are evaluated once and must be side-effect-free
(enforced by the typechecker).

An optional `looplimit` attribute caps the number of iterations:

```mlir
asl.for %i = %lo to %hi looplimit %limit { ... }
```

Exceeding the limit is a dynamic error.

#### While / Repeat

```mlir
%result = asl.while iter_args(%acc = %init) -> !asl.bits<32>
    looplimit %limit {
  // condition region -- evaluated each iteration
  %cond = ...
  asl.condition %cond iter_args(%acc)
} do {
  // body region
  %new_acc = ...
  asl.yield %new_acc : !asl.bits<32>
}

asl.repeat looplimit %limit {
  // body
} until %cond
```

All loop ops carry an optional `looplimit` -- an integer expression
evaluated once before the loop begins (must be side-effect-free). The
limit is decremented each iteration; reaching zero is a dynamic error.
Nearly all loops in the AArch64 spec carry looplimits.

### Early Return

`asl.return` can appear at any nesting depth inside structured control
flow (inside loops, conditionals, case arms). In the spec, this produces
a `Returning` result configuration that propagates upward through all
enclosing structured ops without executing further statements.

The ASL dialect is an AST-level dialect: its structured ops (`asl.if`,
`asl.for`, etc.) do not use `SingleBlockImplicitTerminator` and do not
implement `RegionBranchOpInterface`. Instead, each region accepts
`asl.yield`, `asl.return`, or `asl.throw` as its terminator, enforced
by a custom verifier. This allows early return and throw to appear
naturally inside any structured op, matching ASL's semantics directly.

When lowering to backends, a restructuring pass eliminates early returns:

- **Inside `if`/`case`:** Remaining statements move into an `else`
  branch, converting early returns to tail returns.
- **Inside loops:** A boolean flag and return-value variable are
  introduced. The flag guards subsequent iterations and code after
  the loop.

This follows the standard MLIR pattern used by ClangIR and Flang/FIR:
keep a high-level AST dialect that mirrors the source language, then
progressively lower through restructuring passes. The restructuring
pass runs before any analysis that requires `RegionBranchOpInterface`.

### Functions

```mlir
asl.func @AddWithCarry_32(%x : !asl.bits<32>, %y : !asl.bits<32>,
                           %carry_in : !asl.bits<1>)
    -> (!asl.bits<32>, !asl.bits<4>) {
  ...
  asl.return %result, %nzcv : !asl.bits<32>, !asl.bits<4>
}

%r:2 = asl.call @AddWithCarry_32(%x, %y, %cin)
    : (!asl.bits<32>, !asl.bits<32>, !asl.bits<1>)
    -> (!asl.bits<32>, !asl.bits<4>)
```

Due to monomorphization, functions are emitted once per unique set of type
arguments. A call to `AddWithCarry{32}(x, y, cin)` in ASL produces a
specialized `@AddWithCarry_32` in the IR with all widths resolved. Type
parameters do not appear as function arguments.

Multiple return values use MLIR's native multiple-result mechanism.

#### Attributes

Function attributes from ASL:

```mlir
asl.func @IsZero(%x : !asl.bits<32>) -> i1
    attrs {
      asl.subprogram_type = "function",  // "function", "procedure", "getter", "setter"
      asl.qualifier = "pure"             // "pure", "readonly", "noreturn", or absent
    } { ... }

// Builtin (no body)
asl.func @Len(%x : !asl.bits<32>) -> !asl.int
    attrs { asl.builtin }

// Bounded recursion
asl.func @Walk(...) -> ...
    attrs { asl.recurselimit = 2 } { ... }
```

`subprogram_type` distinguishes functions (return value), procedures (no
return), getters, and setters. Getters/setters are produced by accessor
desugaring at the frontend. `noreturn` means the body may only terminate
via `asl.throw` or `asl.unreachable`.

### State Access

Architectural state (registers, memory, global variables) is accessed through
side-effecting operations. These operations interact with an implicit state
that is not threaded as an SSA value at the ASL dialect level.

```mlir
// Register read/write
%v = asl.read_reg "X"(%width, %n) : (!asl.int, !asl.int) -> !asl.bits<64>
asl.write_reg "X"(%n), %val : (!asl.int), !asl.bits<64>

%sp = asl.read_reg "SP"(%width) : (!asl.int) -> !asl.bits<64>
asl.write_reg "SP"(), %val : !asl.bits<64>

// Memory read/write
%v = asl.read_mem %addr, %size : !asl.bits<64>, !asl.int -> !asl.bits<32>
asl.write_mem %addr, %size, %val : !asl.bits<64>, !asl.int, !asl.bits<32>

// Global variable read/write
%v = asl.read_global "PSTATE" : !asl.record<"ProcState", {...}>
asl.write_global "PSTATE", %v : !asl.record<"ProcState", {...}>
```

These operations carry MLIR memory effects (`MemRead`, `MemWrite`) to ensure
correct ordering. The MLIR pass infrastructure will not reorder or eliminate
them unless it can prove it is safe.

ASL `config` declarations (implementation-defined parameters like
`config MaxMOPSBlockSize : integer = 64`) are read through
`asl.read_global` and can be folded to constants during partial
evaluation when the configuration is known.

For backends that need explicit state threading (SMT, Lean), a transform
pass converts implicit state ops into explicit state-passing style.

### Records

```mlir
// Construct a record
%r = asl.record "ProcState" { N = %n, Z = %z, C = %c, V = %v }
    : !asl.record<"ProcState", {N : !asl.bits<1>, Z : !asl.bits<1>,
                                 C : !asl.bits<1>, V : !asl.bits<1>}>

// Field access
%n = asl.get_field "N" %r : !asl.record<"ProcState", {...}> -> !asl.bits<1>

// Field update (returns new record)
%r2 = asl.set_field "N" %r, %new_n
    : !asl.record<"ProcState", {...}>, !asl.bits<1>
    -> !asl.record<"ProcState", {...}>
```

### Miscellaneous

```mlir
asl.assert %cond, "assertion message"
asl.unreachable
asl.print %a, %b, %c                 // for debugging; lowered to no-ops or printf
%v = asl.arbitrary : !asl.bits<32>   // implementation-defined value
```

`asl.assert` and `asl.unreachable` produce dynamic errors (DE_DAF and
DE_UNR respectively), which are terminal and non-recoverable -- distinct
from exceptions, which can be caught by `asl.try`. Other dynamic errors
(DE_TAF from `asl.assert_type`, DE_BI from out-of-bounds array access,
DE_LE from exceeding a looplimit) are similarly terminal.

### Exception Handling

ASL has structured exception handling with typed exceptions. Exception
types are distinct from records in the spec (they have their own subtype
hierarchy).

```mlir
asl.try {
  // body that may throw
  %exc = asl.exception "ExcType" { msg = %s }
      : !asl.exception<"ExcType", {msg : !asl.string}>
  asl.throw %exc : !asl.exception<"ExcType", {msg : !asl.string}>
} catch %e : !asl.exception<"ExcType1", {...}> {
  // handle ExcType1, %e is bound (immutable) to the exception value
  asl.yield
} catch %e : !asl.exception<"ExcType2", {...}> {
  // handle ExcType2
  asl.yield
} otherwise {
  // default handler
  asl.yield
}
```

Each `catch` region binds the caught exception as an immutable block
argument. Catcher matching uses subtype testing -- the first matching
catcher wins. `otherwise` catches any exception not matched by a prior
`catch`. If no catcher matches and no `otherwise` exists, the exception
propagates. `asl.try` can yield values like other structured control
flow ops.

Side effects from the try body are visible in the catch regions (the
catch executes in the environment from the point of the throw).

### Asserting Type Conversion

ASL's `expr as ty` (ATC) is a runtime-checked type narrowing that throws
a dynamic error if the value does not satisfy the target type's constraints
(e.g., `x as integer{0..255}`).

```mlir
%r = asl.assert_type %x : !asl.int -> !asl.int  // with constraint attribute
```

The constraint is carried as an attribute. If the runtime check fails,
behavior is equivalent to `asl.unreachable`.

### Boolean Operations

Boolean values use `i1`. ASL's `&&`, `||`, and `==>` operators are
short-circuiting: `FALSE && fail()` does not evaluate `fail()`. IRGen
desugars these to `asl.if` following the spec's semantics:

```
a && b   -->  asl.if a { yield b } else { yield FALSE }
a || b   -->  asl.if a { yield TRUE } else { yield b }
a ==> b  -->  asl.if a { yield b } else { yield TRUE }
```

Boolean NOT uses:

```mlir
%r = arith.xori %a, %true : i1
```

The `<=>` (bi-implication) operator is not short-circuiting and maps to
`arith.cmpi eq`.

## Frontend Desugaring

The following ASL constructs are desugared during IRGen and do not appear
in the IR:

- **Bitfield access** (`x.field` on bitvectors): Lowered to `asl.slice`
  ops. Bitfield-to-slice mappings are resolved statically from the type
  environment.
- **Multi-field access** (`x.[f1, f2]`): Lowered to multiple
  `asl.slice` ops followed by `asl.concat`.
- **Mask comparisons** (`expr == 'xx1010'`): Lowered to
  `asl.and_bits` + `asl.eq_bits`.
- **Accessor syntax** (getters/setters): Lowered to `asl.call` with
  getter/setter function names.
- **Named types**: Erased, replaced with underlying types.
- **Collection types**: Represented as `!asl.record`.
- **Boolean short-circuit** (`&&`, `||`, `==>`): Lowered to `asl.if`.
- **`IN` operator**: Lowered to comparison chains with `asl.if`.
- **Discard patterns** (`- = expr`): Expression is evaluated; result
  is unused in SSA.
- **Bitvector negation** (`-x` on bitvectors): Lowered to
  `asl.sub_bits(Zeros, x)`.
- **Uninitialized `var` declarations**: The typechecker rewrites
  `var x: bits(32);` to `var x: bits(32) = Zeros(32);` using
  `base_value`. IRGen emits a deterministic constant initializer
  (zeros for bitvectors, 0 for integers, FALSE for booleans), not
  `asl.arbitrary`.

## SSA Construction and Mutability

ASL has mutable local variables. The IRGen pass converts these to SSA form:

**Straight-line code:** Track the current SSA value for each variable in a
symbol table. An assignment `x = expr` simply updates the table entry. A
use of `x` reads the current entry.

**Slice assignment:** `x[hi:lo] = val` becomes:
```mlir
%x_new = asl.set_slice %x_old, %hi, %lo, %val
// symbol table: x -> %x_new
```

**Nested LHS assignment:** `x.fld[3:0] = val` is a read-modify-write
chain:
```mlir
%old_fld = asl.get_field "fld" %x_old
%new_fld = asl.set_slice %old_fld, %hi, %lo, %val
%x_new = asl.set_field "fld" %x_old, %new_fld
// symbol table: x -> %x_new
```

This pattern extends to arbitrary nesting depth (field of array element
of slice, etc.). Each layer reads the current value, modifies the inner
part, and writes back a new value.

**Structured control flow with mutations:** When a variable is modified
inside an `asl.if` or `asl.for`, the operation yields the modified value:

```mlir
// ASL: if cond then x = a; else x = b;
%x_new = asl.if %cond -> !asl.bits<32> {
  asl.yield %a : !asl.bits<32>
} else {
  asl.yield %b : !asl.bits<32>
}
```

This is the same approach used by `scf.if` and `scf.for`. Because ASL's
control flow is always structured, we never need explicit phi nodes or
block arguments for local variables.

## Transforms

The following passes operate on the ASL dialect:

### Inlining

Uses MLIR's `InlinerInterface`. Inlines `asl.call` operations, substituting
argument values and remapping types. This is the most important transform:
it collapses the ~1,700 shared pseudocode functions into self-contained
per-instruction semantics.

### Constant Folding

Fold operations with constant operands: `asl.add_int(3, 4)` -> `7`,
`asl.slice` with constant indices -> narrower constant, etc. Each operation
implements the `fold` method.

### Early Return Restructuring

Eliminates `asl.return` and `asl.throw` from inside structured ops by
converting early returns to tail-position returns (nesting subsequent
code into `else` branches) and introducing flag variables for loops.
After this pass, all regions terminate with `asl.yield`, and structured
ops can implement `RegionBranchOpInterface` to enable standard MLIR
analyses.

### Dead Code Elimination

MLIR's built-in DCE, enabled after the restructuring pass adds
`RegionBranchOpInterface` to structured ops. After partial evaluation,
many branches become dead (e.g., feature checks for AArch32 in a
userspace-only context).

### Partial Evaluation

Combines inlining + constant folding + DCE. Given a set of known constants
(feature configuration, encoding bits), specializes the instruction semantics:

- Feature checks (`HasFeature(FEAT_X)`) fold to true/false.
- Encoding fields extracted from the instruction word become constants.
- Dead branches from false feature checks are eliminated.

### Loop Unrolling

Unroll `asl.for` loops with constant bounds. Required for SMT and Lean
backends, which cannot represent loops.

### Integer Range Analysis

Track value ranges for `!asl.int` values. Used to verify that integer
operations stay within bounds and to enable further constant folding.

### State Explicitation

Convert implicit state operations (`asl.read_reg`, `asl.write_reg`, etc.)
into explicit state-passing style for backends that need it (SMT, Lean).
Each function takes and returns a state value, and register/memory operations
become pure functions on the state.

## Lowering

### To C

Lower the ASL dialect to C code linking against `aslrt.h`:

| ASL IR                   | C                                     |
|--------------------------|---------------------------------------|
| `!asl.int`               | `int64_t`                             |
| `!asl.bits<N>`           | `bv_t`                                |
| `!asl.real`              | `mpq_t` or `double` (approximate)     |
| `!asl.record<"R", ...>`  | `struct R { ... }`                   |
| `!asl.exception<"E", ...>` | `struct E { ... }`                 |
| `!asl.array<N, T>`       | `T arr[N]`                            |
| `!asl.enum_array<"E", T>` | `T arr[NUM_E_LABELS]`               |
| `asl.add_bits`           | `bv_add()`                            |
| `asl.add_bits_int`       | `bv_add(x, bv(x.len, i))`            |
| `asl.slice`              | `bv_slice()`                          |
| `asl.cvt_bits_uint`      | `asl_UInt()`                          |
| `asl.div_int`            | exact division (assert `a%b==0`)      |
| `asl.fdiv_int`           | flooring division                     |
| `asl.frem_int`           | `a - fdiv(a,b)*b`                     |
| `asl.cvt_int_real`       | `mpq_set_si()` or `(double)x`         |
| `asl.round_down`         | `mpq_floor()` or `floor()`            |
| `asl.round_up`           | `mpq_ceil()` or `ceil()`              |
| `asl.if`                 | `if (...) { ... } else { ... }`       |
| `asl.case`               | `switch (...) { case ...: ... }`      |
| `asl.for`                | `for (int64_t i = ...; ...; i++) { }` |
| `asl.read_reg "X"`       | `aslrt_X(s, ...)`                    |
| `asl.write_reg "X"`      | `aslrt_X_set(s, ...)`               |

### To SMT-LIB

Lower to QF_BV (quantifier-free bitvector) formulas. Requires all loops
unrolled.

| ASL IR                   | SMT-LIB                               |
|--------------------------|----------------------------------------|
| `!asl.bits<N>`           | `(_ BitVec N)`                         |
| `!asl.int`               | `Int`                                  |
| `asl.add_bits`           | `bvadd`                                |
| `asl.slice`              | `((_ extract hi lo) x)`                |
| `asl.concat`             | `concat`                               |
| `asl.zero_extend`        | `((_ zero_extend k) x)`               |
| `asl.cvt_bits_uint`      | `bv2nat` or `bv2int`                   |
| `asl.if`                 | `ite`                                  |
| `asl.eq_bits`            | `(= x y)`                             |
| State ops                | Uninterpreted functions or array theory |

### To Lean 4

Lower to Lean 4 `BitVec` terms.

| ASL IR                   | Lean 4                                 |
|--------------------------|----------------------------------------|
| `!asl.bits<N>`           | `BitVec N`                             |
| `!asl.int`               | `Int`                                  |
| `asl.add_bits`           | `BitVec.add`                           |
| `asl.slice`              | `BitVec.extractLsb`                    |
| `asl.zero_extend`        | `BitVec.zeroExtend`                    |
| `asl.if`                 | `if ... then ... else ...`             |

### To ASL (round-trip)

Pretty-print the IR back to ASL source. Useful for debugging and for
generating simplified/specialized ASL from the original spec.

## Example

ASL source (simplified AddWithCarry):

```
func AddWithCarry{N}(x : bits(N), y : bits(N), carry_in : bits(1))
    => (bits(N), bits(4))
begin
    let unsigned_sum = UInt(x) + UInt(y) + UInt(carry_in);
    let result = unsigned_sum[N-1:0];
    let n_flag = result[N-1];
    let z_flag = if IsZero(result) then '1' else '0';
    return (result, n_flag : z_flag : '0' : '0');
end
```

After IRGen (monomorphized at a call site with N=32):

```mlir
asl.func @AddWithCarry_32(%x : !asl.bits<32>, %y : !asl.bits<32>,
                           %carry_in : !asl.bits<1>)
    -> (!asl.bits<32>, !asl.bits<4>) {
  %ux = asl.cvt_bits_uint %x : !asl.bits<32> -> !asl.int
  %uy = asl.cvt_bits_uint %y : !asl.bits<32> -> !asl.int
  %uc = asl.cvt_bits_uint %carry_in : !asl.bits<1> -> !asl.int
  %s1 = asl.add_int %ux, %uy : !asl.int
  %unsigned_sum = asl.add_int %s1, %uc : !asl.int
  %result = asl.cvt_int_bits %unsigned_sum : !asl.int -> !asl.bits<32>

  %c31 = asl.constant 31 : !asl.int
  %n_flag = asl.get_bit %result, %c31 : !asl.bits<32> -> !asl.bits<1>

  %zeros32 = asl.constant 0 : !asl.bits<32>
  %is_zero = asl.eq_bits %result, %zeros32 : !asl.bits<32> -> i1
  %bv1 = asl.constant 1 : !asl.bits<1>
  %bv0 = asl.constant 0 : !asl.bits<1>
  %z_flag = asl.if %is_zero -> !asl.bits<1> {
    asl.yield %bv1 : !asl.bits<1>
  } else {
    asl.yield %bv0 : !asl.bits<1>
  }

  %nzcv_nz = asl.concat %n_flag, %z_flag
      : !asl.bits<1>, !asl.bits<1> -> !asl.bits<2>
  %zeros2 = asl.constant 0 : !asl.bits<2>
  %nzcv = asl.concat %nzcv_nz, %zeros2
      : !asl.bits<2>, !asl.bits<2> -> !asl.bits<4>

  asl.return %result, %nzcv : !asl.bits<32>, !asl.bits<4>
}
```

After inlining at the call site within an instruction's semantics, the
`asl.call @AddWithCarry_32(...)` is replaced with the body above, and
further constant folding and DCE simplify the result. The final IR for a
single instruction is a self-contained, loop-free, call-free sequence of
bitvector and integer operations ready for lowering to any backend.
