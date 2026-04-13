# IRGen: ASL AST to MLIR

IRGen converts the aslref binary AST directly to MLIR using core dialects.
There is no intermediate ASL-specific dialect. Every ASL construct maps to ops
from: `var`, `ap`, `ecf`, `comb`, `hw`, `cf`, `scf`, `func`, `arith`, `math`.

## Type Mapping

ASL types map to MLIR types as follows:

| ASL type | MLIR type | Notes |
|---|---|---|
| `bits(N)` (static) | `iN` | Width known at compile time |
| `bits(N)` (parameterized) | `!ap.bits` | Width depends on type parameter |
| `integer` | `!ap.int` | Unconstrained arbitrary-precision |
| `integer{constraints}` | `!ap.int<constraints>` | Constrained AP integer |
| `real` | `!ap.real` | Exact rational |
| `boolean` | `i1` | |
| `bit` | `i1` | Same as `boolean` in MLIR |
| `string` | N/A | Unsupported; print/string ops emit a warning |
| `record{...}` | `!hw.struct<...>` | Named fields with types |
| `array[[N]] of T` | `!hw.array<N x T>` | Integer-indexed array |
| `array[[Enum]] of T` | `!hw.array<|Enum| x T>` | Enum-indexed; enum labels -> integer indices |
| `(T1, T2, ...)` | `!hw.struct<"0": T1, "1": T2, ...>` | Tuples are structs with numeric field names |
| `enumeration{A, B, C}` | `iN` | N = `ceil(log2(count))`, labels get integer values |
| `exception{...}` | `!hw.struct<...>` | Payload is a struct; identity tracked by `@Name` symbol |
| `collection{...}` | `!hw.struct<...>` | Modeled as a global of struct type |
| named type | Resolved to underlying type | Looked up in type table during IRGen |

### Type Parameter Handling

Type parameters (`{N}` in `func Foo{N}(...)`) are treated as runtime values
of type `!ap.int`. Inside parameterized function bodies, all bitvectors whose
width depends on a type parameter use `!ap.bits`. Bitvectors with statically
known widths (even inside parameterized functions) still use `iN`.

At call sites, IRGen inserts conversions at the function boundary:

- **Caller side**: Static `iN` arguments are converted to `!ap.bits` via
  `ap.bits.from_static` before being passed to a parameterized function. The
  `!ap.bits` result is converted back to `iN` via `ap.bits.to_static`.
- **Callee side**: The function body works uniformly with `!ap.bits` for
  parameterized widths. When a type parameter is used as a width (e.g., in
  `ap.bits.zeros`), it is converted from `!ap.int` to `index` first.

```mlir
// Calling ZeroExtend{32}(x) where x: bits(16)
%c32 = ap.constant 32 : !ap.int
%x_dyn = ap.bits.from_static %x : i16 -> !ap.bits
%r_dyn = func.call @ZeroExtend(%c32, %x_dyn) : (!ap.int, !ap.bits) -> !ap.bits
%r = ap.bits.to_static %r_dyn : !ap.bits -> i32
```

Monomorphization is not handled by IRGen. A downstream pass may specialize
parameterized functions for concrete argument types, eliminating `!ap.bits`
where possible. See the Optimization Pipeline section.

### Bitfield Handling

ASL bitvector types can carry named bitfields (e.g.,
`bits(32) { [31] N, [30] Z }`). Since the underlying MLIR type is `iN`,
bitfield information is not encoded in the type. Instead, bitfield accesses
(`x.N`) are resolved during IRGen to `comb.extract` at the known bit position.

### Enum Encoding

Each enumeration type is assigned an integer width based on its label count.
Labels are assigned sequential integer values starting from 0. Enum comparisons
become `arith.cmpi eq`. Enum-indexed array accesses use the integer value
directly as an `hw.array_get` index.

## Expressions

### Literals

| ASL literal | MLIR op |
|---|---|
| `42`, `-7` | `ap.constant 42 : !ap.int` |
| `TRUE`, `FALSE` | `arith.constant true/false : i1` |
| `3.14` (real) | `ap.rconstant N / D : !ap.real` |
| `'1010'` (bitvector) | `arith.constant 10 : i4` |
| `"hello"` (string) | Unsupported (emits warning) |
| `EL0` (enum label) | `arith.constant <label_index> : iN` |

### Variable Read

Local `var` identifiers produce a `var.local.read` on the ref from the symbol
table. Local `let` identifiers are direct SSA values (no read needed).

```
x  (where x is var)  ->  %val = var.local.read %x_ref : !var.ref<i32> -> i32
x  (where x is let)  ->  %val  (direct SSA value from symbol table)
```

Global identifiers use `var.global.read`:

```
PSTATE  ->  %val = var.global.read @PSTATE : !hw.struct<...>
```

### Binary Operators

IRGen dispatches on the operand types to select the right dialect:

| Operand types | Ops | Dialect |
|---|---|---|
| `bits(N), bits(N)` | add, sub, mul | `comb.add`, `comb.sub`, `comb.mul` |
| `bits(N), bits(N)` | and, or, xor | `comb.and`, `comb.or`, `comb.xor` |
| `integer, integer` | add, sub, mul, div, mod, pow, shl, shr | `ap.addi`, `ap.subi`, etc. |
| `real, real` | add, sub, mul | `ap.addr`, `ap.subr`, `ap.mulr` |
| `real, real` | div | `ap.divr` |
| `integer, integer` | divrm | `ap.floordivi` |
| `boolean, boolean` | and, or, eq, impl | See short-circuit section |
| `any, any` | eq, ne | `arith.cmpi` (bitvectors), `ap.cmpi` (integers), `ap.cmpr` (reals) |
| `integer/real, integer/real` | lt, le, gt, ge | `ap.cmpi`/`ap.cmpr` |
| `bits(N), bits(M)` | concat | `comb.concat` |
| `bits(N), integer` | add, sub | Desugar: convert integer to `iN`, then `comb.add`/`comb.sub` |
| `integer, real` or `real, integer` | mul | `ap.mulr` after `ap.int_to_real` |

#### Mixed bits+integer Desugaring

When the AST has `bits(N) + integer`, IRGen desugars:

```mlir
%int_as_bits = ap.trunci %int_val : !ap.int -> iN
%result = comb.add %bv_val, %int_as_bits : iN
```

#### Short-Circuit Boolean Operators

`&&`, `||`, and `==>` use short-circuit evaluation. IRGen emits `scf.if`:

```mlir
// a && b
%result = scf.if %a -> i1 {
  %b_val = ...  // evaluate b
  scf.yield %b_val : i1
} else {
  %false = arith.constant false : i1
  scf.yield %false : i1
}
```

Similarly for `||` (short-circuit on true) and `==>` (short-circuit on false).

Non-short-circuit `<=>` (boolean equivalence) is `arith.cmpi eq`.

### Unary Operators

| ASL op | Operand type | MLIR |
|---|---|---|
| `!x` | boolean | `arith.xori %x, %true : i1` |
| `-x` | integer | `ap.negi` |
| `-x` | real | `ap.negr` |
| `NOT x` | bits(N) | `comb.xor %x, %all_ones : iN` |

### Slicing (Expressions)

Bitvector slices produce `comb.extract` (static) or `ap.bits.extract` (dynamic).

```
x[7:0]      ->  comb.extract %x from 0 : (i32) -> i8
x[lsb +: N] ->  comb.extract %x from <lsb> : (i32) -> iN   (static lsb, N)
x[i]        ->  comb.extract %x from <i> : (i32) -> i1      (static i)
```

Multiple slices `x[s1, s2, ..., sN]` are extracted individually and
concatenated with `comb.concat` (MSB-first):

```
x[15:8, 3:0]  ->  %a = comb.extract %x from 8 : (i32) -> i8
                   %b = comb.extract %x from 0 : (i32) -> i4
                   %result = comb.concat %a, %b : (i8, i4) -> i12
```

For dynamic slices (parameterized widths), use `ap.bits.extract`:

```
x[lsb +: N]  ->  ap.bits.extract %x_dyn, %lsb, %n : !ap.bits  (runtime lsb/N)
```

#### Integer Slicing

Integer slicing (`42[3:0]`) is desugared during IRGen:

```mlir
%width = arith.constant 4 : index   // lsb + len
%bv = ap.bits.from_int %int_val, %width : (!ap.int, index) -> !ap.bits
%result = ap.bits.extract %bv, %lsb, %len : !ap.bits
```

### Conditional Expression

`if t then x else y` maps to `scf.if` with `scf.yield`:

```mlir
%result = scf.if %t -> T {
  %x_val = ...
  scf.yield %x_val : T
} else {
  %y_val = ...
  scf.yield %y_val : T
}
```

### Function Call (Expression)

```mlir
%result = func.call @FunctionName(%arg0, %arg1) : (T0, T1) -> R
```

For parameterized functions, type parameters are prepended as `!ap.int`
arguments:

```
ZeroExtend{32}(x)  ->  func.call @ZeroExtend(%c32, %x) : (!ap.int, !ap.bits) -> !ap.bits
```

At call boundaries, `ap.bits.from_static`/`ap.bits.to_static` convert between static
`iN` and `!ap.bits`:

```mlir
%c32 = ap.constant 32 : !ap.int
%x_dyn = ap.bits.from_static %x : i16 -> !ap.bits
%r_dyn = func.call @ZeroExtend(%c32, %x_dyn) : (!ap.int, !ap.bits) -> !ap.bits
%r = ap.bits.to_static %r_dyn : !ap.bits -> i32
```

### Data Access

| ASL expression | MLIR op |
|---|---|
| `rec.field` | `hw.struct_extract %rec["field"]` |
| `rec.[f1, f2]` | extract each field, `comb.concat` the results |
| `arr[[idx]]` | `hw.array_get %arr[%idx]` |
| `tup.itemN` | `hw.struct_extract %tup["N"]` |
| `COLLECTION.fields` | `var.global.read @COLLECTION` + `hw.struct_extract` |

### Constructors

| ASL expression | MLIR op |
|---|---|
| `RecType { f1 = e1, f2 = e2 }` | `hw.struct_create(%e1, %e2)` |
| `(e1, e2, e3)` (tuple) | `hw.struct_create(%e1, %e2, %e3)` |
| array fill | `hw.array_create` with repeated value |

### ATC (Asserted Type Conversion)

`expr as T` is a runtime type assertion. Lowering depends on the target type:

- **Integer constraint**: `ap.constrain %val : !ap.int to !ap.int<C>` (runtime
  check that value satisfies constraints)
- **Bitvector width**: Runtime assertion that `ap.bits.width` matches expected width
- **Named type**: Resolved during IRGen to the underlying type's ATC

TODO: Full ATC lowering is deferred for now.

### Arbitrary Expression

`ARBITRARY : T` produces a non-deterministic value:

| ASL type | MLIR op |
|---|---|
| `integer` | `ap.arbitrary : !ap.int` |
| `real` | `ap.rarbitrary : !ap.real` |
| `bits(N)` static | `ap.bits.arbitrary : iN` |
| `bits(N)` dynamic | `ap.bits.arbitrary %width : !ap.bits` |
| `boolean` | `ap.bits.arbitrary : i1` |

### Pattern Match Expression

`expr IN {pat1, pat2, ...}` is lowered to a chain of comparisons:

```mlir
// expr IN {3, 5..10}
%eq3 = ap.cmpi eq, %val, %c3 : !ap.int
%ge5 = ap.cmpi ge, %val, %c5 : !ap.int
%le10 = ap.cmpi le, %val, %c10 : !ap.int
%range = arith.andi %ge5, %le10 : i1
%result = arith.ori %eq3, %range : i1
```

Bitmask patterns (`'1xx0'`) use bitwise ops:

```mlir
// expr IN {'1xx0'}  (mask: 1001, value: 1000)
%mask = arith.constant 0b1001 : i4
%expected = arith.constant 0b1000 : i4
%masked = comb.and %val, %mask : i4
%match = comb.icmp eq %masked, %expected : i4
```

`expr IN !{...}` (negated) wraps the result with `arith.xori %result, %true`.

## Statements

Statements use unstructured control flow (`cf.cond_br`, `cf.br`) rather than
structured ops. This allows early returns and exceptions to work naturally by
branching to exit/dispatch blocks.

### SPass / SSeq

`SPass` produces no ops. `SSeq(s1, s2)` is flattened: emit ops for `s1`, then
ops for `s2` in the same block.

### Variable Declaration (SDecl)

#### `var` Declaration

```
var x: bits(32) = init;
```

```mlir
%init_val = ...  // evaluate init
%x = var.local "x" = %init_val : !var.ref<i32>
// bind %x in symbol table
```

Without initializer, the variable gets its base value (zeros for bitvectors,
0 for integers, 0/1 for reals, FALSE for booleans):

```
var x: bits(32);
```

```mlir
%zero = arith.constant 0 : i32
%x = var.local "x" = %zero : !var.ref<i32>
```

#### `let` Declaration

```
let x = expr;
```

```mlir
%val = ...  // evaluate expr
// bind %val directly in symbol table (no ref, no var.local)
```

#### Tuple Destructuring

```
var (a, -, c) : (integer, real, boolean) = expr;
```

```mlir
%tup = ...  // evaluate expr -> !hw.struct<"0": !ap.int, "1": !ap.real, "2": i1>
%a_val = hw.struct_extract %tup["0"] : ...
%c_val = hw.struct_extract %tup["2"] : ...
%a = var.local "a" = %a_val : !var.ref<!ap.int>
%c = var.local "c" = %c_val : !var.ref<i1>
// "-" component is discarded
```

### Assignment (SAssign)

Assignment uses a recursive read-modify-write pattern. IRGen walks the
l-expression chain, and the base case writes to the root variable.

#### Simple Variable

```
x = val;
```

```mlir
var.local.write %x_ref, %val : !var.ref<i32>, i32
```

#### Field Assignment

```
r.field = val;
```

```mlir
%old = var.local.read %r_ref : !var.ref<!hw.struct<...>> -> !hw.struct<...>
%new = hw.struct_inject %old["field"], %val : !hw.struct<...>
var.local.write %r_ref, %new : !var.ref<!hw.struct<...>>, !hw.struct<...>
```

With SROA enabled (using `var.field_ref`):

```mlir
%field_ref = var.field_ref %r_ref, "field" : ... -> !var.ref<T>
var.local.write %field_ref, %val : !var.ref<T>, T
```

#### Slice Assignment

```
x[7:0] = val;
```

```mlir
%old = var.local.read %x_ref : !var.ref<i32> -> i32
%hi = comb.extract %old from 8 : (i32) -> i24
%new = comb.concat %hi, %val : i24, i8
var.local.write %x_ref, %new : !var.ref<i32>, i32
```

#### Array Element Assignment

```
arr[[idx]] = val;
```

```mlir
%old = var.local.read %arr_ref : !var.ref<!hw.array<...>> -> !hw.array<...>
%new = hw.array_inject %old[%idx], %val : !hw.array<...>
var.local.write %arr_ref, %new : !var.ref<!hw.array<...>>, !hw.array<...>
```

#### Nested L-Expression Chains

`r.data[7:0] = val` recurses: field access produces an intermediate value,
slice produces the updated field, then the record is reconstructed:

```mlir
%old_r = var.local.read %r_ref : ...
%old_data = hw.struct_extract %old_r["data"] : ... -> i32
%hi = comb.extract %old_data from 8 : (i32) -> i24
%new_data = comb.concat %hi, %val : i24, i8
%new_r = hw.struct_inject %old_r["data"], %new_data : ...
var.local.write %r_ref, %new_r : ...
```

#### Discard

```
- = SideEffecting();
```

The return value is evaluated (for side effects) but the result is unused.

#### Collection Field Assignment

```
PSTATE.N = '1';
```

```mlir
%old = var.global.read @PSTATE : !hw.struct<...>
%new = hw.struct_inject %old["N"], %val : !hw.struct<...>
var.global.write @PSTATE, %new : !hw.struct<...>
```

### Procedure Call

```
Foo(args);
```

```mlir
func.call @Foo(%arg0, %arg1) : (T0, T1) -> ()
```

### Return

```
return expr;   ->  func.return %val : T
return;        ->  func.return
```

Since statements use unstructured CF, a return in the middle of an if block
simply branches (via `func.return`) out of the current block. No special
handling needed.

### If/Elsif/Else

```
if cond1 then s1; elsif cond2 then s2; else s3; end
```

Lowered to unstructured CF:

```mlir
  %c1 = ...  // evaluate cond1
  cf.cond_br %c1, ^then1, ^elsif2
^then1:
  ...  // s1
  cf.br ^merge
^elsif2:
  %c2 = ...  // evaluate cond2
  cf.cond_br %c2, ^then2, ^else
^then2:
  ...  // s2
  cf.br ^merge
^else:
  ...  // s3
  cf.br ^merge
^merge:
  ...  // continuation
```

### For Loop

```
for i = start to end do body; end
```

```mlir
  %start = ...
  %end = ...
  cf.br ^header(%start : !ap.int)
^header(%i: !ap.int):
  %done = ap.cmpi gt, %i, %end : !ap.int
  cf.cond_br %done, ^exit, ^body
^body:
  // body (i is immutable SSA value %i)
  %i_next = ap.addi %i, %c1 : !ap.int, !ap.int -> !ap.int
  cf.br ^header(%i_next : !ap.int)
^exit:
  ...
```

`downto` variant uses `ap.cmpi lt` and `ap.subi`.

### While Loop

```
while cond do body; end
```

```mlir
  cf.br ^header
^header:
  %c = ...  // evaluate cond
  cf.cond_br %c, ^body, ^exit
^body:
  ...  // body
  cf.br ^header
^exit:
  ...
```

### Repeat-Until Loop

```
repeat body; until cond;
```

```mlir
  cf.br ^body
^body:
  ...  // body
  %c = ...  // evaluate cond
  cf.cond_br %c, ^exit, ^body
^exit:
  ...
```

### Exception Handling

```
throw ExcType { field = val };
```

```mlir
%payload = hw.struct_create(%val) : !hw.struct<"field": T>
ecf.throw @ExcType(%payload : !hw.struct<"field": T>)
```

```
try body; catch e: ExcType => handler; otherwise => fallback; end
```

```mlir
ecf.try {
  ...  // body
  ecf.yield
} catch @ExcType(%e : !hw.struct<...>) {
  ...  // handler (e is block argument)
  ecf.yield
} otherwise {
  ...  // fallback
  ecf.yield
}
```

### Assert

Unsupported for now. IRGen emits a warning and skips the assertion.

### Print

Unsupported for now. IRGen emits a warning and skips the print statement.

### Unreachable

Unsupported for now. IRGen emits a warning and skips the statement.

## Top-Level Declarations

### Functions

```
func Foo{N}(x: bits(N), y: integer) => bits(N)
```

```mlir
func.func private @Foo(%N: !ap.int, %x: !ap.bits, %y: !ap.int) -> !ap.bits {
  ...
}
```

- Type parameters become leading `!ap.int` arguments.
- `SubprogramType` (procedure/function/getter/setter) is encoded as an
  attribute on `func.func`.
- Qualifiers (`pure`, `readonly`, `noreturn`) are encoded as attributes.
- Primitive functions (no body) get an empty body or are left as declarations.
- Accessor getter/setter pairs are split into separate functions.

### Global Storage

```
constant X = 64;
config PSTATE : ProcState;
var counter : integer = 0;
```

```mlir
var.global @X : !ap.int = {
  %v = ap.constant 64 : !ap.int
  var.yield %v : !ap.int
}
var.global @PSTATE : !hw.struct<...>
var.global @counter : !ap.int = {
  %v = ap.constant 0 : !ap.int
  var.yield %v : !ap.int
}
```

`constant` and `let` globals with known initializers can be folded at use
sites (replace `var.global.read` with the constant value).

### Type Declarations

Type declarations are not emitted as ops. Instead, IRGen builds a type table
mapping type names to their resolved MLIR types. When a `TNamed` type is
encountered, it is resolved through this table.

## IRGen State

IRGen maintains:

- **OpBuilder**: MLIR op construction.
- **Symbol table** (`ScopedHashTable<StringRef, Value>`): Maps variable names
  to SSA values (for `let`) or `!var.ref<T>` values (for `var`). Scoped to
  handle nested blocks.
- **Type table** (`StringMap<Type>`): Maps ASL type names to resolved MLIR
  types. Populated in a first pass over type declarations.
- **Enum table** (`StringMap<SmallVector<StringAttr>>`): Maps enum type names
  to their label lists, for enum-to-integer conversion.
- **Global types** (`StringMap<Type>`): Maps global variable names to their
  MLIR types.

## Optimization Pipeline

After IRGen, the following passes may be run:

1. **SROA** (`mlir::createSROAPass()`): Decomposes aggregate-typed locals
   accessed via `var.field_ref`/`var.array_ref` into scalar locals.
2. **mem2reg** (`mlir::createMem2RegPass()`): Promotes `var.local` ops to SSA
   values with block arguments.
3. **Canonicalize / CSE / SCCP**: Standard cleanup passes.
4. **AP constraint propagation**: Propagate integer ranges and bitvector widths
   through arithmetic ops.
5. **Inter-procedural monomorphization**: Specialize functions based on constant
   constraints at call sites. Creates specialized clones with resolved widths
   and ranges. Runs canonicalization internally to fold constants exposed by
   substitution.
6. **APToComb**: Width-constrained `!ap.bits` with constant widths are lowered
   to `iN` + `comb` ops. This runs on the monomorphized clones, so each
   specialization is lowered once.
7. **APToArith**: Range-constrained `!ap.int` are lowered to the narrowest
   `iN` + `arith` ops.
8. **Inlining**: Inline the now-static specialized functions. Since the clones
   are already lowered to `iN` + `comb`/`arith`, the inlined code is efficient
   static ops -- no constraint propagation needed at each call site.
9. **Canonicalize / CSE / SCCP**: Clean up after inlining.
10. **ECFToCF**: Lower exception handling to CF branches + var globals.
11. **Global opts**: GlobalSROA, GlobalToLocal, GlobalDSE.
12. **LiftControlFlowToSCF**: Recover structured control flow.
13. **Lower to LLVM**: VarToLLVM, SCFToCF, CombToArith, HWToLLVM, etc.
