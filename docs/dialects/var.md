# `var` Dialect -- Mutable Variables

The `var` dialect provides operations for mutable local and global variables.
It is not specific to any source language -- any imperative frontend can use it
to represent mutable state before promoting to SSA.

Local variable ops implement MLIR's `PromotableAllocationOpInterface` and
`PromotableMemOpInterface`, enabling the built-in `mem2reg` pass to promote
locals to SSA values automatically.

## Types

### `!var.ref<T>` -- Reference to mutable storage

A reference to a mutable local variable holding a value of type `T`. Produced
by `var.local`, consumed by `var.local.read` and `var.local.write`. Eliminated
by mem2reg.

```mlir
!var.ref<i32>
!var.ref<!hw.struct<"N": i1, "Z": i1>>
!var.ref<!ap.int>
```

## Operations

All read ops carry `MemRead` effects and all write ops carry `MemWrite`
effects, ensuring correct ordering by the MLIR side-effect system.

### Local Variables

Local variables model mutable storage within a function body. After mem2reg,
these are promoted to SSA values with block arguments at control flow merge
points.

#### `var.local`

Allocate a mutable local variable, optionally with an initial value. Returns
a `!var.ref<T>`.

```mlir
%x = var.local "x" : !var.ref<i32>
%y = var.local "y" = %init : !var.ref<i32>
```

| Argument | Kind      | Description                          |
|----------|-----------|--------------------------------------|
| `name`   | attribute | Variable name (for debugging)        |
| `init`   | operand   | Optional initial value               |

**Traits**: `PromotableAllocationOpInterface`.

#### `var.local.read`

Read the current value from a local variable reference.

```mlir
%val = var.local.read %ref : !var.ref<i32> -> i32
```

**Traits**: `PromotableMemOpInterface`, `MemRead`.

#### `var.local.write`

Write a value to a local variable reference.

```mlir
var.local.write %ref, %val : !var.ref<i32>, i32
```

**Traits**: `PromotableMemOpInterface`, `MemWrite`.

### Ref Narrowing (for SROA)

Ref narrowing ops return a reference to a sub-element of an aggregate-typed
local variable. They implement `DestructurableAccessorOpInterface`, enabling
MLIR's built-in SROA pass to decompose aggregate locals into per-element
scalar locals.

`LocalOp` implements `DestructurableAllocationOpInterface` and `RefType`
implements `DestructurableTypeInterface` (delegating to the inner type), so
SROA works automatically for any inner type that supports destructuring
(e.g., `!hw.struct`, `!hw.array`).

#### `var.field_ref`

Narrow a struct ref to a single field ref.

```mlir
%n_ref = var.field_ref %r, "N"
    : !var.ref<!hw.struct<"N": i1, "Z": i1>> -> !var.ref<i1>
%val = var.local.read %n_ref : !var.ref<i1> -> i1
var.local.write %n_ref, %new_val : !var.ref<i1>, i1
```

**Traits**: `Pure`, `DestructurableAccessorOpInterface`.

#### `var.array_ref`

Narrow an array ref to a single element ref. SROA applies when the index is
a constant.

```mlir
%elem_ref = var.array_ref %arr, %idx
    : !var.ref<!hw.array<4xi32>>, i2 -> !var.ref<i32>
```

**Traits**: `Pure`, `DestructurableAccessorOpInterface`.

### Global Variables

Global variables model mutable state that persists across function calls.
These cannot be promoted by mem2reg and are lowered to backend-specific
representations (e.g., LLVM globals, SMT state variables).

#### `var.global`

Declare a global variable with a name, type, and optional initializer.

```mlir
var.global @counter : i32
var.global @PSTATE : !hw.struct<"N": i1, "Z": i1, "C": i1, "V": i1>
var.global @config_value : !ap.int = {
  %c = ap.constant 64 : !ap.int
  var.yield %c : !ap.int
}
```

| Argument  | Kind      | Description                              |
|-----------|-----------|------------------------------------------|
| `name`    | symbol    | Global variable name                     |
| `type`    | attribute | Type of the stored value                 |
| `init`    | region    | Optional initializer region              |

**Traits**: `Symbol`, `IsolatedFromAbove`.

#### `var.global.read`

Read the current value of a global variable.

```mlir
%val = var.global.read @PSTATE : !hw.struct<"N": i1, "Z": i1, "C": i1, "V": i1>
```

**Effects**: `MemRead`.

#### `var.global.write`

Write a value to a global variable.

```mlir
var.global.write @PSTATE, %val : !hw.struct<"N": i1, "Z": i1, "C": i1, "V": i1>
```

**Effects**: `MemWrite`.

#### `var.yield`

Yield a value from a global initializer region.

```mlir
var.yield %val : !ap.int
```

**Traits**: `Terminator`, `ReturnLike`.

## mem2reg

The local variable ops are designed to work with MLIR's built-in `mem2reg`
pass. The pass identifies `var.local` allocations whose references are only
used by `var.local.read` and `var.local.write`, and promotes them to SSA
values.

Before mem2reg:

```mlir
func.func @example(%cond: i1, %a: i32, %b: i32) -> i32 {
  %x = var.local "x" = %a : !var.ref<i32>
  cf.cond_br %cond, ^then, ^else
^then:
  var.local.write %x, %b : !var.ref<i32>, i32
  cf.br ^merge
^else:
  cf.br ^merge
^merge:
  %result = var.local.read %x : !var.ref<i32> -> i32
  return %result : i32
}
```

After mem2reg:

```mlir
func.func @example(%cond: i1, %a: i32, %b: i32) -> i32 {
  cf.cond_br %cond, ^then, ^else
^then:
  cf.br ^merge(%b : i32)
^else:
  cf.br ^merge(%a : i32)
^merge(%result: i32):
  return %result : i32
}
```

## SROA

MLIR's built-in SROA pass decomposes aggregate-typed locals into per-element
scalar locals when accessed through `var.field_ref` or `var.array_ref`.

Before SROA:

```mlir
func.func @example(%n: i1, %z: i1) {
  %r = var.local "r" : !var.ref<!hw.struct<"N": i1, "Z": i1>>
  %n_ref = var.field_ref %r, "N"
      : !var.ref<!hw.struct<"N": i1, "Z": i1>> -> !var.ref<i1>
  %z_ref = var.field_ref %r, "Z"
      : !var.ref<!hw.struct<"N": i1, "Z": i1>> -> !var.ref<i1>
  var.local.write %n_ref, %n : !var.ref<i1>, i1
  var.local.write %z_ref, %z : !var.ref<i1>, i1
  return
}
```

After SROA:

```mlir
func.func @example(%n: i1, %z: i1) {
  %r_N = var.local "r.N" : !var.ref<i1>
  %r_Z = var.local "r.Z" : !var.ref<i1>
  var.local.write %r_N, %n : !var.ref<i1>, i1
  var.local.write %r_Z, %z : !var.ref<i1>, i1
  return
}
```

After subsequent mem2reg, the scalar locals are promoted to SSA values.

## Lowering

### Locals

After mem2reg, no `var.local` ops remain in well-formed IR (all locals have
been promoted to SSA). Any remaining locals (e.g., address-taken variables in
languages that support that) can be lowered to `memref.alloca` +
`memref.load`/`memref.store`.

### Globals

Two primary lowering paths:

* **LLVM**: `var.global` becomes `llvm.mlir.global`, reads/writes become
  `llvm.load`/`llvm.store` through `llvm.mlir.addressof`.
* **SMT**: Globals become state variables threaded through the function as
  additional arguments and return values (state-passing style).
