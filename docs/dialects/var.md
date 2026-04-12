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
