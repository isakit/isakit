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

2. **Unstructured CF for statements, structured ops for expressions.**
   ASL has no `goto`, but has early returns and exceptions that can exit
   from any nesting depth. Statement-level control flow (if/for/while)
   is lowered to unstructured CF (`cf.cond_br` / `cf.br`) so that early
   returns work naturally without restructuring. Expression-level control
   flow (conditional expressions, short-circuit booleans) uses structured
   `scf.if` with `scf.yield`. The built-in `lift-cf-to-scf` pass can
   raise unstructured loops to `scf.while` / `scf.for` when needed
   for loop optimization passes.

3. **Local variables via alloc/read/write, SSA via mem2reg.** Mutable
   local variables are represented as `asl.local` / `asl.local.read` /
   `asl.local.write` operations, similar to LLVM's alloca/load/store
   pattern. MLIR's `mem2reg` pass promotes these to SSA with block
   arguments. Immutable `let` bindings are SSA values directly. Global
   state (registers, memory, global variables) is accessed through
   separate side-effecting operations.

4. **Monomorphization.** ASL type parameters are always supplied as
   concrete values at every call site. The IR monomorphizes all functions:
   each `asl.bits<N>` has a concrete width. When a type parameter depends
   on a runtime value (e.g., `bits(esize)` where `esize` is computed from
   instruction encoding), the `!asl.bits.dyn` type is used instead.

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
`bits(N)` type when the width is statically known. Used when type
parameters resolve to compile-time constants during monomorphization.

### `!asl.bits.dyn`

Bitvector with a runtime-determined width. Used when ASL type parameters
depend on runtime values and cannot be resolved at compile time.

```
let len = HighestSetBitNZ(immN::NOT(imms));  // runtime value
levels = ZeroExtend{6}(Ones{len});            // Ones{len}: runtime-width bitvector
let esize = 1 << len;                        // runtime
let welem : bits(esize) = ZeroExtend{}(Ones{s + 1});  // runtime-width type
```

The type carries no width parameter; width is tracked at runtime.
Operations that produce width-dependent results have `.dyn` variants:

```mlir
%w = asl.const.int 6
%z = asl.zeros.dyn %w : !asl.bits.dyn
%o = asl.ones.dyn %w : !asl.bits.dyn
%ext = asl.zero_extend.dyn %x, %w : !asl.bits.dyn, !asl.int -> !asl.bits.dyn
%rep = asl.replicate.dyn %x, %w : !asl.bits.dyn, !asl.int -> !asl.bits.dyn
%sl = asl.slice.dyn %x, %lo, %w : !asl.bits.dyn, !asl.int, !asl.int -> !asl.bits.dyn
```

Standard bitvector operations (`asl.add_bits`, `asl.and_bits`, etc.)
accept `!asl.bits.dyn` operands as well as `!asl.bits<N>`.

Conversions between static and dynamic widths:

```mlir
// Static to dynamic (always safe)
%d = asl.bits.to_dyn %x : !asl.bits<32> -> !asl.bits.dyn

// Dynamic to static (asserts width matches at runtime)
%s = asl.bits.from_dyn %x : !asl.bits.dyn -> !asl.bits<32>
```

For C lowering, `!asl.bits.dyn` maps to a `bv_t` with a runtime length
field.

### `!asl.real`

Arbitrary-precision rational number. Corresponds to ASL's `real` type,
which represents exact mathematical rationals with no bound on precision.
This is not IEEE 754 floating point.

Lowered to exact rationals per backend: GMP `mpq_t` for C, `Real` for
SMT-LIB, `Rat` for Lean.

### `!asl.string`

String type. Used for print statements and diagnostic operations.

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

### `!asl.ref<T>`

Reference to a mutable local variable of element type `T`. Created by
`asl.local`, read by `asl.local.read`, written by `asl.local.write`.
These are promoted to SSA values (block arguments) by MLIR's `mem2reg`
pass. After mem2reg, no `!asl.ref` values remain in the IR.

### `!asl.tuple<T1, T2, ...>`

Tuple type for multiple return values and destructuring. Tuples are
constructed with `asl.tuple` and elements are extracted with
`asl.tuple.get`. At function boundaries, tuple return types are expanded
to multiple results on `func.func` / `func.call`; the tuple is packed
from call results and unpacked at `return` statements.

```mlir
// Construct a tuple
%t = asl.tuple(%a, %b) : !asl.tuple<!asl.bits<32>, !asl.bits<4>>

// Extract an element
%x = asl.tuple.get %t[0] : !asl.tuple<!asl.bits<32>, !asl.bits<4>> -> !asl.bits<32>
```

A canonicalization fold eliminates `tuple.get(tuple(...))` by forwarding
the operand directly.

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
are promoted from the stdlib because they are pervasive.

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

These are used primarily in the floating-point pseudocode subsystem.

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

Statement-level control flow is lowered to unstructured CF using
`cf.cond_br` and `cf.br` from the `cf` dialect. This allows early
returns and exceptions to work naturally without restructuring passes.
Mutable variables are handled through `asl.local` read/write ops rather
than iter_args/yields.

Expression-level control flow (conditional expressions, short-circuit
booleans) uses `scf.if` with `scf.yield` from the SCF dialect, since
these always produce values and never contain early returns.

#### If (statement)

```mlir
// ASL: if cond then A(); else B(); end;
  cf.cond_br %cond, ^then, ^else
^then:
  func.call @A() : () -> ()
  cf.br ^merge
^else:
  func.call @B() : () -> ()
  cf.br ^merge
^merge:
  // continues here
```

Mutations to local variables in either branch are visible after the merge
through `asl.local.read`, with no need for iter_args or yield.

#### If (expression)

```mlir
// ASL: if x > y then x else y
%r = scf.if %cond -> (!asl.int) {
  scf.yield %x : !asl.int
} else {
  scf.yield %y : !asl.int
}
```

`scf.if` is used for conditional expressions and short-circuit boolean
desugaring, where a value must be produced.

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

**Exact value patterns:**
```mlir
asl.when ["val1", "val2"]             // enum labels
asl.when [0, 1, 5]                    // integer values
asl.when [0b0110, 0b1010]            // exact bitvector values
```

**Bitmask patterns** (bitvector scrutinees only):
```mlir
asl.when [mask(0b110000, 0b010000)]  // mask=0b110000, value=0b010000
                                      // matches 'xx1010' where x = don't-care
```

A bitmask pattern `mask(m, v)` matches when `(scrutinee AND m) == v`.
Multiple patterns per arm are disjunctive (match any).

**Guarded patterns:**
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
chained with `scf.if`.

#### Loops

Loops (`for`, `while`, `repeat`) are lowered to unstructured CF:

```mlir
// ASL: for i = 0 to n do sum = sum + i; end;
  cf.br ^header(%lb, %init)
^header(%i, %sum):
  %cond = asl.le_int %i, %n
  cf.cond_br %cond, ^body, ^exit
^body:
  %new_sum = asl.add_int %sum, %i
  %next = asl.add_int %i, %c1
  cf.br ^header(%next, %new_sum)
^exit:
  // %sum is available as the last value passed to ^header
```

After mem2reg, mutable loop-carried state becomes block arguments on the
header block. The built-in `lift-cf-to-scf` pass can raise these back to
`scf.while` / `scf.for` for loop optimization passes if needed.

### Early Return

Because statement-level control flow uses unstructured CF (`cf.cond_br` /
`cf.br`), early returns work naturally. An `return` inside an if branch
or loop body simply terminates its block -- no restructuring is needed.

```mlir
  cf.cond_br %cond, ^then, ^else
^then:
  return %val : !asl.bits<32>   // early return, no branch to merge
^else:
  // ... continues ...
```

### Functions

Functions use the standard `func` dialect (`func.func`, `func.call`,
`return`). No custom function ops are needed.

```mlir
func.func private @AddWithCarry_32(%x : !asl.bits<32>, %y : !asl.bits<32>,
                                    %carry_in : !asl.bits<1>)
    -> (!asl.bits<32>, !asl.bits<4>) {
  ...
  return %result, %nzcv : !asl.bits<32>, !asl.bits<4>
}

%r:2 = call @AddWithCarry_32(%x, %y, %cin)
    : (!asl.bits<32>, !asl.bits<32>, !asl.bits<1>)
    -> (!asl.bits<32>, !asl.bits<4>)
```

All functions are emitted as `private` by default. Entry points are
marked `public` via the `--entry` flag (e.g., `--entry=Step,Decode`).

Due to monomorphization, functions are emitted once per unique set of type
arguments. A call to `AddWithCarry{32}(x, y, cin)` in ASL produces a
specialized `@AddWithCarry_32` in the IR with all widths resolved. Type
parameters do not appear as function arguments.

Multiple return values use MLIR's native multiple-result mechanism.

### Local Variables

Mutable local variables (`var` declarations) are represented as
alloc/read/write operations on local variable slots. Immutable `let`
bindings remain direct SSA values.

```mlir
// var x : bits(32) = init_val;
%x = asl.local : !asl.ref<!asl.bits<32>>
asl.local.write %x, %init_val : !asl.ref<!asl.bits<32>>, !asl.bits<32>

// reading x
%v = asl.local.read %x : !asl.ref<!asl.bits<32>> -> !asl.bits<32>

// x = new_val;
asl.local.write %x, %new_val : !asl.ref<!asl.bits<32>>, !asl.bits<32>
```

This follows the same pattern as LLVM's `alloca` / `load` / `store`.
MLIR's built-in `mem2reg` pass promotes these to SSA values with block
arguments, eliminating all `!asl.ref` types from the IR.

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
asl.print %a, %b, %c                 // for debugging; lowered to no-ops or printf
%v = asl.arbitrary : !asl.bits<32>   // implementation-defined value
```

ASL's `Unreachable` statement is lowered to `func.return` with `ub.poison`
values for any non-void results, allowing standard MLIR passes to optimize
away branches to unreachable blocks.

`asl.assert` produces a dynamic error (DE_DAF), which is terminal and
non-recoverable -- distinct from exceptions, which can be caught by
`asl.try`. Other dynamic errors (DE_TAF from `asl.assert_type`, DE_BI
from out-of-bounds array access, DE_LE from exceeding a looplimit) are
similarly terminal.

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
behavior is undefined.

### Boolean Operations

Boolean values use `i1`. ASL's `&&`, `||`, and `==>` operators are
short-circuiting: `FALSE && fail()` does not evaluate `fail()`. IRGen
desugars these to `scf.if` following the spec's semantics:

```
a && b   -->  scf.if a { yield b } else { yield FALSE }
a || b   -->  scf.if a { yield TRUE } else { yield b }
a ==> b  -->  scf.if a { yield b } else { yield TRUE }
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
- **Accessor syntax** (getters/setters): Lowered to `func.call` with
  getter/setter function names.
- **Named types**: Erased, replaced with underlying types.
- **Collection types**: Represented as `!asl.record`.
- **Boolean short-circuit** (`&&`, `||`, `==>`): Lowered to `scf.if`.
- **`IN` operator**: Lowered to comparison chains with `scf.if`.
- **Discard patterns** (`- = expr`): Expression is evaluated; result
  is unused in SSA.
- **Bitvector negation** (`-x` on bitvectors): Lowered to
  `asl.sub_bits(Zeros, x)`.
- **`if` statements**: Lowered to `cf.cond_br` / `cf.br`. Only
  conditional expressions use `scf.if`.
- **Uninitialized `var` declarations**: The typechecker rewrites
  `var x: bits(32);` to `var x: bits(32) = Zeros(32);` using
  `base_value`. IRGen emits a deterministic constant initializer
  (zeros for bitvectors, 0 for integers, FALSE for booleans), not
  `asl.arbitrary`.

## SSA Construction and Mutability

ASL has mutable local variables. IRGen handles these in two stages:

**IRGen output:** Mutable variables (`var` declarations) use
`asl.local` / `asl.local.read` / `asl.local.write` ops. Immutable
variables (`let` bindings and function arguments) are direct SSA values.
Control flow uses `cf.cond_br` / `cf.br`, so variable mutations across
branches are handled naturally through reads and writes to the same
local slot.

```mlir
// ASL: var x = a; if cond then x = b; end; return x;
%ref = asl.local : !asl.ref<!asl.bits<32>>
asl.local.write %ref, %a : !asl.ref<!asl.bits<32>>, !asl.bits<32>
cf.cond_br %cond, ^then, ^merge
^then:
  asl.local.write %ref, %b : !asl.ref<!asl.bits<32>>, !asl.bits<32>
  cf.br ^merge
^merge:
  %x = asl.local.read %ref : !asl.ref<!asl.bits<32>> -> !asl.bits<32>
  return %x : !asl.bits<32>
```

**After mem2reg:** MLIR's `mem2reg` pass promotes locals to SSA with
block arguments, eliminating all `!asl.ref` types:

```mlir
cf.cond_br %cond, ^then, ^merge(%a)
^then:
  cf.br ^merge(%b)
^merge(%x : !asl.bits<32>):
  return %x : !asl.bits<32>
```

**Slice assignment:** `x[hi:lo] = val` is a read-modify-write:
```mlir
%x_old = asl.local.read %x_ref ...
%x_new = asl.set_slice %x_old, %hi, %lo, %val ...
asl.local.write %x_ref, %x_new ...
```

This pattern extends to arbitrary nesting depth (field of array element
of slice, etc.). Each layer reads the current value, modifies the inner
part, and writes back.

## Transforms

The following passes operate on the ASL dialect:

### Inlining

Uses MLIR's `InlinerInterface`. Inlines `func.call` operations, substituting
argument values and remapping types. This is the most important transform:
it collapses the shared pseudocode call tree into self-contained
per-function semantics.

### Constant Folding

Fold operations with constant operands: `asl.add_int(3, 4)` -> `7`,
`asl.slice` with constant indices -> narrower constant, etc. Each operation
implements the `fold` method.

### Mem2Reg

MLIR's built-in `mem2reg` pass. Promotes `asl.local` / `asl.local.read` /
`asl.local.write` operations to SSA values with block arguments,
eliminating all `!asl.ref` types from the IR.

### Dead Code Elimination

MLIR's built-in DCE. After partial evaluation, many branches become dead
(e.g., feature checks that fold to false).

### Partial Evaluation

Combines inlining + constant folding + DCE. Given a set of known constants
(feature configuration, encoding bits), specializes the instruction semantics:

- Feature checks (`HasFeature(FEAT_X)`) fold to true/false.
- Encoding fields extracted from the instruction word become constants.
- Dead branches from false feature checks are eliminated.

### Loop Unrolling

Unroll loops with constant bounds (after raising to `scf.for` via
`lift-cf-to-scf`). Required for SMT and Lean backends, which cannot
represent loops.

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
| `!asl.bits.dyn`          | `bv_t` (with runtime length)          |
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
| `cf.cond_br`/`scf.if`    | `if (...) { ... } else { ... }`       |
| `asl.case`               | `switch (...) { case ...: ... }`      |
| `cf.br`/`cf.cond_br`     | `for`/`while` loops                   |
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
| `scf.if`                 | `ite`                                  |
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
| `scf.if`                 | `if ... then ... else ...`             |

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
func.func @AddWithCarry_32(%x : !asl.bits<32>, %y : !asl.bits<32>,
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
  %z_flag = scf.if %is_zero -> !asl.bits<1> {
    scf.yield %bv1 : !asl.bits<1>
  } else {
    scf.yield %bv0 : !asl.bits<1>
  }

  %nzcv_nz = asl.concat %n_flag, %z_flag
      : !asl.bits<1>, !asl.bits<1> -> !asl.bits<2>
  %zeros2 = asl.constant 0 : !asl.bits<2>
  %nzcv = asl.concat %nzcv_nz, %zeros2
      : !asl.bits<2>, !asl.bits<2> -> !asl.bits<4>

  return %result, %nzcv : !asl.bits<32>, !asl.bits<4>
}
```

After inlining, the `func.call @AddWithCarry_32(...)` is replaced with
the body above, and further constant folding and DCE simplify the result.
