# ASL Dialect

The ASL (Architecture Specification Language) dialect is a frontend dialect that
mirrors the ASL AST produced by aslref. It follows the CIRCT convention of
representing source language constructs as MLIR ops, preserving the structure of
the original program for analysis before progressively lowering to core
dialects.

The dialect models ASL's imperative, mutable-variable semantics using
ref-based SSA values (following the pattern established by CIRCT's Moore
dialect for SystemVerilog). Variables produce `!asl.ref<T>` values, reads are
explicit ops with `MemRead` effects, and assignments write through refs with
`MemWrite` effects. This enables standard MLIR analyses to work correctly
on ASL programs.

## File Organization

```
include/slkit/Dialect/ASL/
  ASLDialect.td          -- dialect definition, base op classes
  ASLTypes.td            -- custom ASL types
  ASLAttributes.td       -- enum attributes, complex attributes
  ASLStructure.td        -- top-level: func, global, type_decl, pragma
  ASLExpressions.td      -- expression ops
  ASLStatements.td       -- statement ops
  ASLLExpressions.td     -- l-expression ops (assignment targets)
  ASLOps.td              -- umbrella include
```

## Dialect Definition

```tablegen
def ASL_Dialect : Dialect {
  let name = "asl";
  let summary = "ASL (Architecture Specification Language) dialect";
  let cppNamespace = "::slkit::asl";

  let useDefaultTypePrinterParser = 1;
  let useDefaultAttributePrinterParser = 1;
  let hasConstantMaterializer = 1;
  let dependentDialects = ["mlir::BuiltinDialect"];
}

class ASL_Op<string mnemonic, list<Trait> traits = []>
    : Op<ASL_Dialect, mnemonic, traits>;
```

## Types

| Type | Mnemonic | Parameters | Notes |
|---|---|---|---|
| `IntType` | `int` | `ConstraintKindAttr` | Arbitrary-precision integer with constraints |
| `BitsType` | `bits` | `IntegerAttr width`, `ArrayAttr bitfields` | Fixed-width bitvector |
| `BitsDynType` | `bits.dyn` | *(none)* | Dynamically-sized bitvector |
| `RealType` | `real` | *(none)* | Exact rational |
| `StringType` | `string` | *(none)* | |
| `LabelType` | `label` | *(none)* | Enum label values |
| `EnumType` | `enum` | `ArrayAttr labels` | |
| `TupleType` | `tuple` | `ArrayAttr types` | |
| `ArrayType` | `array` | `TypeAttr element`, `ArrayIndexAttr index` | |
| `RecordType` | `record` | `ArrayAttr fields` | |
| `ExceptionType` | `exception` | `ArrayAttr fields` | |
| `CollectionType` | `collection` | `ArrayAttr fields` | |
| `NamedType` | `named` | `StringAttr name` | Type alias, resolved during canonicalization |
| `RefType` | `ref` | `Type inner` | Reference for mutable variables |
| `SliceType` | `slice` | *(none)* | Slice descriptor |

Boolean is MLIR's builtin `i1`.

### RefType

`!asl.ref<T>` models mutable storage. Variable declarations produce a ref,
reads consume a ref and produce the inner type, and assignments write through
a ref. This follows the same pattern as Moore's `!moore.ref<T>` and enables
correct side-effect tracking:

- `asl.read` carries `MemRead` — the optimizer knows reads depend on prior writes
- `asl.assign` carries `MemWrite` — the optimizer knows assignments affect subsequent reads

A later lowering pass can promote refs to pure SSA where possible (analogous
to LLVM's mem2reg).

### SliceType

`!asl.slice` is a first-class type for bitvector/array slice descriptors.
Separate slice constructor ops (`asl.slice.single`, `asl.slice.range`, etc.)
produce `!asl.slice` values that are consumed by `asl.expr.slice` and
`asl.lexpr.slice`.

## Attributes

### Enum Attributes

| Attribute | Values | AST Source |
|---|---|---|
| `SubprogramTypeAttr` | procedure, function, getter, setter | `SubprogramType` |
| `DeclKeywordAttr` | var, let | `DeclKeyword` |
| `GlobalDeclKeywordAttr` | constant, config, let, var | `GlobalDeclKeyword` |
| `ForDirectionAttr` | up, down | `ForDirection` |
| `FuncQualifierAttr` | pure, readonly, noreturn | `FuncQualifier` |
| `OverrideInfoAttr` | impdef, implementation | `OverrideInfo` |
| `ConstraintKindTypeAttr` | unconstrained, constrained, pending, parameterized | `ConstraintKind` |
| `PrecisionLossAttr` | full, lost | `PrecisionLoss` |
| `BitFieldKindAttr` | simple, nested, type | `BitField::Kind` |
| `ArrayIndexKindAttr` | int_type, enum_type | `ArrayIndex` |
| `LDIKindAttr` | var, tuple | `LocalDeclItem` |

### Complex Attributes

| Attribute | Description |
|---|---|
| `BitVectorMaskAttr` | String mask for `PatMask` (e.g., `"10xx"`) |
| `ConstraintKindAttr` | Integer constraint info (kind, constraint list, precision loss) |
| `IntConstraintAttr` | Exact or range constraint on integers |
| `BitFieldAttr` | Bitfield definition (name, kind, slices, nested, type) |
| `ArrayIndexAttr` | Array index kind + parameters |
| `RecordFieldAttr` | (name, type) pair for record/exception/collection fields |
| `LDIAttr` | Local declaration item (single var name or tuple of names) |

## Structure Ops

These mirror the top-level `DeclDesc` variants in the AST.

### `asl.module`

Top-level container for an ASL program.

```mlir
asl.module {
  asl.type_decl @ProcState : !asl.record<...>
  asl.global config @PSTATE : !asl.named<"ProcState">
  asl.func @MyFunc(...) -> !asl.bits<4> { ... }
}
```

Traits: `IsolatedFromAbove`, `SymbolTable`, `SingleBlock`, `NoTerminator`.

### `asl.func`

Function, procedure, getter, or setter declaration. Parameters (type
parameters) and arguments (value parameters) are both block arguments;
`params_count` indicates how many of the leading arguments are parameters.
Functions with `primitive = true` have an empty body.

```mlir
asl.func @ZeroExtend(%N: !asl.int, %x: !asl.bits.dyn)
    -> !asl.bits.dyn
    attributes {params_count = 1, subprogram_type = #asl.function,
                qualifier = #asl.pure} {
  // body
  asl.return %result : !asl.bits.dyn
}
```

Traits: `Symbol`, `IsolatedFromAbove`, `HasParent<"ModuleOp">`.

### `asl.global`

Global storage declaration (constant, config, let, or var).

```mlir
asl.global config @PSTATE : !asl.named<"ProcState"> = %init
```

### `asl.type_decl`

Type alias declaration with optional subtype information.

```mlir
asl.type_decl @ProcState : !asl.record<"N": !asl.bits<1>, "Z": !asl.bits<1>>
```

### `asl.pragma`

Top-level pragma declaration.

```mlir
asl.pragma "name"(%args...)
```

## Expression Ops

All expression ops are `Pure` (no side effects) except calls and reads. They
produce SSA values.

```tablegen
class ASL_ExprOp<string mnemonic, list<Trait> traits = []>
    : ASL_Op<mnemonic, traits # [Pure]>;
```

### Literals

One op per literal kind, mirroring the `Literal` variant. Arbitrary-precision
int and real values are stored as `StringAttr` matching aslref's serialization
format.

```mlir
%0 = asl.literal.int "42" : !asl.int
%1 = asl.literal.bool true : i1
%2 = asl.literal.real "3/2" : !asl.real
%3 = asl.literal.bitvector "1010" : !asl.bits<4>
%4 = asl.literal.string "hello" : !asl.string
%5 = asl.literal.label "EL0" : !asl.label
```

### Variable Read

Reads a value from a ref. Not `Pure` -- carries `MemRead` effect since the
result depends on prior writes.

```mlir
%val = asl.read %ref : !asl.ref<!asl.bits<32>>
```

### Binary Ops

Separate ops per operand type, since integer (arbitrary precision, no
overflow), bitvector (fixed-width, wrapping), and real (exact rational)
arithmetic have fundamentally different semantics.

#### Integer arithmetic (arbitrary precision, no overflow)

```mlir
%a = asl.binop.int.add %x, %y : !asl.int
%b = asl.binop.int.sub %x, %y : !asl.int
%c = asl.binop.int.mul %x, %y : !asl.int
```

#### Bitvector arithmetic (unsigned wraparound)

```mlir
%a = asl.binop.bits.add %x, %y : !asl.bits<32>
%b = asl.binop.bits.sub %x, %y : !asl.bits<32>
%c = asl.binop.bits.mul %x, %y : !asl.bits<32>
```

#### Real arithmetic (exact rational)

```mlir
%a = asl.binop.real.add %x, %y : !asl.real
%b = asl.binop.real.sub %x, %y : !asl.real
%c = asl.binop.real.mul %x, %y : !asl.real
```

#### Bitwise (on bitvectors)

```mlir
%a = asl.binop.and %x, %y : !asl.bits<32>
%b = asl.binop.or  %x, %y : !asl.bits<32>
%c = asl.binop.xor %x, %y : !asl.bits<32>
```

#### Boolean (on i1)

```mlir
%a = asl.binop.band %x, %y : i1
%b = asl.binop.bor  %x, %y : i1
%c = asl.binop.beq  %x, %y : i1
%d = asl.binop.impl %x, %y : i1
```

#### Comparison (polymorphic, returns i1)

```mlir
%a = asl.binop.eq  %x, %y : (!asl.int, !asl.int) -> i1
%b = asl.binop.neq %x, %y : (!asl.int, !asl.int) -> i1
%c = asl.binop.lt  %x, %y : (!asl.int, !asl.int) -> i1
%d = asl.binop.leq %x, %y : (!asl.int, !asl.int) -> i1
%e = asl.binop.gt  %x, %y : (!asl.int, !asl.int) -> i1
%f = asl.binop.geq %x, %y : (!asl.int, !asl.int) -> i1
```

#### Other arithmetic

```mlir
%a = asl.binop.div    %x, %y : !asl.int    // exact division
%b = asl.binop.divrm  %x, %y : !asl.int    // floor division
%c = asl.binop.mod    %x, %y : !asl.int    // modulo
%d = asl.binop.rdiv   %x, %y : !asl.real   // real division
%e = asl.binop.pow    %x, %y : !asl.int    // exponentiation
%f = asl.binop.shl    %x, %y : !asl.int    // shift left
%g = asl.binop.shr    %x, %y : !asl.int    // shift right
%h = asl.binop.concat %x, %y : (!asl.bits<4>, !asl.bits<4>) -> !asl.bits<8>
%i = asl.binop.bic    %x, %y : !asl.bits<32>   // bit clear
```

### Unary Ops

```mlir
%a = asl.unop.bnot %x : i1               // boolean NOT
%b = asl.unop.neg  %x : !asl.int         // integer/real negation
%c = asl.unop.not  %x : !asl.bits<32>    // bitwise NOT
```

### Slices

Slice ops produce `!asl.slice` values consumed by `asl.expr.slice` and
`asl.lexpr.slice`.

```mlir
%s0 = asl.slice.single %i          : (!asl.int) -> !asl.slice
%s1 = asl.slice.range  %hi, %lo    : (!asl.int, !asl.int) -> !asl.slice
%s2 = asl.slice.length %start, %n  : (!asl.int, !asl.int) -> !asl.slice
%s3 = asl.slice.star   %factor, %n : (!asl.int, !asl.int) -> !asl.slice

%result = asl.expr.slice %bv[%s0, %s1]
    : (!asl.bits<64>, !asl.slice, !asl.slice) -> !asl.bits.dyn
```

### Call (Expression)

Function call that returns a value. Not `Pure` -- defined directly on
`ASL_Op` since calls can have side effects.

```mlir
%result = asl.expr.call @ZeroExtend(%N, %x)
    {params_count = 1, call_type = #asl.function}
    : (!asl.int, !asl.bits.dyn) -> !asl.bits.dyn
```

### Conditional Expression

Region-based to correctly handle potentially side-effecting branches. Only
the taken branch is evaluated.

```mlir
%result = asl.expr.cond %cond : i1 -> !asl.bits<32> {
  %a = asl.expr.call @Foo() : () -> !asl.bits<32>
  asl.yield %a : !asl.bits<32>
} else {
  %b = asl.literal.bitvector "00000000..." : !asl.bits<32>
  asl.yield %b : !asl.bits<32>
}
```

### Data Access

```mlir
%a = asl.get_array      %base[%idx]       : !asl.array<...>
%b = asl.get_enum_array  %base[%key]      : !asl.array<...>
%c = asl.get_field       %rec, "N"        : !asl.record<...>
%d = asl.get_fields      %rec, ["N", "Z"] : !asl.record<...>
%e = asl.get_collection_fields "PSTATE", ["N", "Z"]
%f = asl.get_item        %tup, 0          : !asl.tuple<...>
```

### Constructors

```mlir
%r = asl.expr.record !asl.named<"ProcState"> {"N": %n, "Z": %z}
%t = asl.expr.tuple(%a, %b)
%a = asl.expr.array[%value, %length]
%e = asl.expr.enum_array "Direction" ["Up", "Down"] = %val
```

### ATC (Asserted Type Conversion)

A family of ops implementing ASL's type assertion/narrowing:

```mlir
// Generic ATC
%a = asl.atc %expr as !asl.named<"T"> : !asl.int -> !asl.named<"T">

// Integer ATC with constraint region
%b = asl.atc.int %expr {
  asl.atc.int.range %expr, %lo, %hi
} : !asl.int -> !asl.int

// Bitvector ATC with width and bitfields
%c = asl.atc.bits %expr, %width, [...bitfields]
    : ... -> !asl.bits.dyn

// Array ATC with length
%d = asl.atc.array %expr, %length : ... -> !asl.array<...>
```

### Arbitrary Value

Non-deterministic value of a given type (UNKNOWN in ASL).

```mlir
%x = asl.arbitrary !asl.bits<32> : !asl.bits<32>
```

## Pattern Ops

Patterns are used in `EPattern` (the ASL `IN` operator) to test whether a
value matches a pattern. All pattern ops take the matched expression and
produce `i1`.

Composite patterns (`pat.any`, `pat.not`, `pat.tuple`) use nested regions to
preserve the tree structure of the AST, enabling pattern-specific analysis
and optimization before lowering.

### Leaf Patterns

```mlir
%m = asl.pat.all    %val               : (T) -> i1
%m = asl.pat.single %val, %cmp         : (T, T) -> i1
%m = asl.pat.mask   %val {mask = "10xx"} : (!asl.bits<4>) -> i1
%m = asl.pat.geq    %val, %bound       : (T, T) -> i1
%m = asl.pat.leq    %val, %bound       : (T, T) -> i1
%m = asl.pat.range  %val, %lo, %hi     : (T, T, T) -> i1
```

### Composite Patterns

Sub-patterns are nested in regions:

```mlir
// PatAny -- matches if any sub-pattern matches (disjunction)
%m = asl.pat.any %val {
  asl.pat.mask %val {mask = "10xx"} : ...
  asl.pat.mask %val {mask = "001x"} : ...
} : (!asl.bits<4>) -> i1

// PatNot -- negation of sub-pattern
%m = asl.pat.not %val {
  asl.pat.single %val, %x : ...
} : (T) -> i1

// PatTuple -- element-wise matching
%m = asl.pat.tuple %tup {
  // sub-patterns for each tuple element
} : (!asl.tuple<...>) -> i1
```

### Pattern Match Expression

`EPattern` wraps a pattern tree in a region:

```mlir
%result = asl.expr.pattern %val match {
  asl.pat.any %val {
    asl.pat.mask %val {mask = "0xx1"} : ...
    asl.pat.mask %val {mask = "001x"} : ...
  } : ...
} : (!asl.bits<4>) -> i1
```

## Statement Ops

Statements produce no SSA results and are side-effecting. They appear as ops
in a flat block within a function body or region.

```tablegen
class ASL_StmtOp<string mnemonic, list<Trait> traits = []>
    : ASL_Op<mnemonic, traits>;
```

### AST Flattening

The AST represents statement sequencing with an explicit `SSeq(s1, s2)` tree
node (necessary in OCaml's tree-structured AST) and no-ops with `SPass`.
Neither produces an MLIR op -- `SSeq` is flattened into sequential ops in
a block, and `SPass` is omitted. This follows the CIRCT convention where
ops in a block are implicitly sequenced.

### Variable Declaration

Returns `!asl.ref<T>`, the SSA value used by subsequent reads and assigns.

```mlir
// var x: bits(32) = init_val;
%x = asl.decl "x" {keyword = #asl.var} = %init : !asl.ref<!asl.bits<32>>

// let y = expr;
%y = asl.decl "y" {keyword = #asl.let} = %init : !asl.ref<!asl.int>

// var z: bits(32);  (no initializer)
%z = asl.decl "z" {keyword = #asl.var} : !asl.ref<!asl.bits<32>>
```

### Assignment

Writes a value to a variable ref. Carries `MemWrite` effect. Assigns always
write to a root variable ref (from `asl.decl`), never to an intermediate
l-expression ref.

```mlir
asl.assign %x_ref, %value : !asl.ref<!asl.bits<32>>, !asl.bits<32>
```

### Procedure Call

```mlir
asl.call_stmt @AArch64_TakeException(%args...)
    {params_count = 0, call_type = #asl.procedure}
    : (!asl.int) -> ()
```

### Return

```mlir
asl.return %val : !asl.bits<64>
asl.return
```

Trait: `Terminator`.

### If/Else

```mlir
asl.if %cond : i1 {
  // then block
} else {
  // else block
}
```

Traits: `NoTerminator`. Two regions (then, else).

### For Loop

The loop index is a ref block argument, readable inside the body. Optional
`limit` operand for iteration limit (raises dynamic error if exceeded).

```mlir
asl.for "i" = %start to %end {dir = #asl.up} : !asl.int {
^entry(%i_ref: !asl.ref<!asl.int>):
  %i = asl.read %i_ref : !asl.ref<!asl.int>
  // body
}
```

### While / Repeat

```mlir
asl.while %cond : i1 {
  // body
}

asl.repeat {
  // body
} until %cond : i1
```

Both support optional `limit` operand.

### Exception Handling

```mlir
asl.throw %expr : !asl.exception<...>
```

Trait: `Terminator`.

```mlir
asl.try {
  // protected body
} catch "e" : !asl.named<"ExceptionType"> {
  // handler
} otherwise {
  // fallback
}
```

### Assert / Print / Unreachable / Pragma

```mlir
asl.assert %expr : i1
asl.print(%a, %b) {newline = true, debug = false}
asl.unreachable
asl.stmt.pragma "name"(%args...)
```

`asl.unreachable` has trait `Terminator`.

## Functional Update Ops

L-expression chains from the AST are desugared during IRGen into
read-modify-write sequences. For example, `x[7:0] = val` becomes:

```mlir
%old = asl.read %x_ref : !asl.ref<!asl.bits<32>> -> !asl.bits<32>
%new = asl.set_slice %old[%s], %val : ...
asl.assign %x_ref, %new : !asl.ref<!asl.bits<32>>, !asl.bits<32>
```

This keeps the IR simple: assigns always write to a root variable ref, and
MLIR's built-in mem2reg can promote refs to SSA values directly (via
`PromotableAllocationOpInterface` on `asl.decl` and
`PromotableMemOpInterface` on `asl.read`/`asl.assign`).

Nested l-expressions are handled recursively during IRGen. For
`r.data[7:0] = val`:

```mlir
%old_r = asl.read %r_ref : ...
%old_data = asl.get_field %old_r, "data" : ...
%new_data = asl.set_slice %old_data[%s], %val : ...
%new_r = asl.set_field %old_r, "data", %new_data : ...
asl.assign %r_ref, %new_r : ...
```

### Update Ops

```mlir
// Replace a bitslice
%new = asl.set_slice %base[%s0, %s1], %val : ...

// Replace a record field
%new = asl.set_field %base, "N", %val : ...

// Replace multiple record fields
%new = asl.set_fields %base, ["N", "Z"], %val : ...

// Replace an array element
%new = asl.set_array %base[%idx], %val : ...

// Replace an enum-indexed array element
%new = asl.set_enum_array %base[%key], %val : ...
```

### Discard

Write-only sink for assignments whose result is unused (e.g., `- = f()`).

```mlir
%d = asl.lexpr.discard : !asl.ref<!asl.bits<32>>
```

## AST Node Mapping

| AST Category | AST Nodes | MLIR Representation |
|---|---|---|
| `SSeq` | Sequencing | Eliminated -- implicit in block ordering |
| `SPass` | No-op | Eliminated -- produces no ops |
| `ExprDesc` (19 variants) | Expressions | ~15 Pure ops + call + read |
| `StmtDesc` (16 variants) | Statements | 14 ops (minus SSeq, SPass) |
| `LExprDesc` (9 variants) | L-expressions | Desugared during IRGen into read-modify-write sequences using functional update ops |
| `DeclDesc` (4 variants) | Top-level decls | 4 structure ops |
| `TypeDesc` (12 variants) | Types | 15 custom MLIR types |
| `PatternDesc` (9 variants) | Patterns | 9 pattern ops |
| `Slice` (4 variants) | Slice descriptors | 4 slice ops |

## Example

ASL source:

```
func AddWithSaturation(x: bits(32), y: bits(32)) => bits(32)
begin
    var result: bits(32) = x + y;
    if result <+ x then
        result = Ones(32);
    end
    return result;
end
```

ASL dialect MLIR:

```mlir
asl.func @AddWithSaturation(%x: !asl.bits<32>, %y: !asl.bits<32>)
    -> !asl.bits<32>
    attributes {params_count = 0, subprogram_type = #asl.function} {
  %sum = asl.binop.bits.add %x, %y : !asl.bits<32>
  %result = asl.decl "result" {keyword = #asl.var} = %sum
      : !asl.ref<!asl.bits<32>>

  %cur = asl.read %result : !asl.ref<!asl.bits<32>>
  %overflow = asl.binop.lt %cur, %x : (!asl.bits<32>, !asl.bits<32>) -> i1
  asl.if %overflow : i1 {
    %n = asl.literal.int "32" : !asl.int
    %ones = asl.expr.call @Ones(%n)
        {params_count = 0, call_type = #asl.function}
        : (!asl.int) -> !asl.bits<32>
    asl.assign %result, %ones : !asl.ref<!asl.bits<32>>, !asl.bits<32>
  } else {
  }

  %ret = asl.read %result : !asl.ref<!asl.bits<32>>
  asl.return %ret : !asl.bits<32>
}
```

## Lowering

The ASL dialect lowers to a combination of core dialects:

- `comb` (from CIRCT) -- static bitvector operations
- `hw` (from CIRCT) -- record/array types
- `scf`/`cf` (from MLIR) -- control flow
- `ap` -- arbitrary precision integers and reals
- `ecf` -- exceptional control flow (throw/try/catch)
- `dyn` -- dynamically sized bitvectors
