#ifndef SLKIT_DIALECT_VAR_VAROPS_TD
#define SLKIT_DIALECT_VAR_VAROPS_TD

include "slkit/Dialect/Var/VarDialect.td"
include "slkit/Dialect/Var/VarTypes.td"
include "mlir/Interfaces/ControlFlowInterfaces.td"
include "mlir/Interfaces/MemorySlotInterfaces.td"
include "mlir/Interfaces/SideEffectInterfaces.td"
include "mlir/IR/OpBase.td"
include "mlir/IR/SymbolInterfaces.td"

// Local variable operations

def LocalOp : VarOp<"local", [
    DeclareOpInterfaceMethods<PromotableAllocationOpInterface>,
    DeclareOpInterfaceMethods<DestructurableAllocationOpInterface>
]> {
  let summary = "Allocate a mutable local variable";
  let description = [{
    Allocate a mutable local variable, optionally with an initial value.
    Returns a `!var.ref<T>`.

    Examples:
    ```mlir
    %x = var.local "x" : !var.ref<i32>
    %y = var.local "y" = %init : !var.ref<i32>
    ```
  }];
  let arguments = (ins
    StrAttr:$name,
    Optional<AnyType>:$init
  );
  let results = (outs Var_RefOf:$result);
  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
}

def LocalReadOp : VarOp<"local.read", [
    DeclareOpInterfaceMethods<PromotableMemOpInterface>,
    DeclareOpInterfaceMethods<MemoryEffectsOpInterface>
]> {
  let summary = "Read the current value from a local variable reference";
  let description = [{
    Read the current value from a local variable reference.

    Example:
    ```mlir
    %val = var.local.read %ref : !var.ref<i32> -> i32
    ```
  }];
  let arguments = (ins Var_RefOf:$ref);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$ref attr-dict `:` type($ref) `->` type($result)";
  let hasVerifier = 1;
}

def LocalWriteOp : VarOp<"local.write", [
    DeclareOpInterfaceMethods<PromotableMemOpInterface>,
    DeclareOpInterfaceMethods<MemoryEffectsOpInterface>
]> {
  let summary = "Write a value to a local variable reference";
  let description = [{
    Write a value to a local variable reference.

    Example:
    ```mlir
    var.local.write %ref, %val : !var.ref<i32>, i32
    ```
  }];
  let arguments = (ins Var_RefOf:$ref, AnyType:$value);
  let assemblyFormat = "$ref `,` $value attr-dict `:` type($ref) `,` type($value)";
  let hasVerifier = 1;
}

// Ref narrowing operations (for SROA)

def FieldRefOp : VarOp<"field_ref", [
    Pure,
    DeclareOpInterfaceMethods<DestructurableAccessorOpInterface>
]> {
  let summary = "Narrow a struct ref to a field ref";
  let description = [{
    Returns a reference to a single field of a struct-typed local variable.
    Enables SROA to decompose struct locals into per-field scalar locals.

    Example:
    ```mlir
    %n_ref = var.field_ref %r, "N"
        : !var.ref<!hw.struct<"N": i1, "Z": i1>> -> !var.ref<i1>
    ```
  }];
  let arguments = (ins Var_RefOf:$input, StrAttr:$fieldName);
  let results = (outs Var_RefOf:$result);
  let assemblyFormat = "$input `,` $fieldName attr-dict `:` type($input) `->` type($result)";
  let hasVerifier = 1;
}

def ArrayRefOp : VarOp<"array_ref", [
    Pure,
    DeclareOpInterfaceMethods<DestructurableAccessorOpInterface>
]> {
  let summary = "Narrow an array ref to an element ref";
  let description = [{
    Returns a reference to a single element of an array-typed local variable.
    Enables SROA to decompose array locals into per-element scalar locals
    when the index is constant.

    Example:
    ```mlir
    %elem_ref = var.array_ref %arr, %idx
        : !var.ref<!hw.array<4xi32>>, i2 -> !var.ref<i32>
    ```
  }];
  let arguments = (ins Var_RefOf:$input, AnyType:$index);
  let results = (outs Var_RefOf:$result);
  let assemblyFormat = "$input `,` $index attr-dict `:` type($input) `,` type($index) `->` type($result)";
  let hasVerifier = 1;
}

// Global variable operations

def GlobalOp : VarOp<"global", [Symbol, IsolatedFromAbove]> {
  let summary = "Declare a global variable";
  let description = [{
    Declare a global variable with a name, type, and optional initializer.

    Examples:
    ```mlir
    var.global @counter : i32
    var.global @config_value : !ap.int = {
      %c = ap.constant 64 : !ap.int
      var.yield %c : !ap.int
    }
    ```
  }];
  let arguments = (ins
    SymbolNameAttr:$sym_name,
    TypeAttr:$type
  );
  let regions = (region AnyRegion:$init_region);
  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
}

def GlobalReadOp : VarOp<"global.read", [
    DeclareOpInterfaceMethods<MemoryEffectsOpInterface>
]> {
  let summary = "Read the current value of a global variable";
  let description = [{
    Read the current value of a global variable.

    Example:
    ```mlir
    %val = var.global.read @PSTATE : i32
    ```
  }];
  let arguments = (ins FlatSymbolRefAttr:$name);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$name attr-dict `:` type($result)";
}

def GlobalWriteOp : VarOp<"global.write", [
    DeclareOpInterfaceMethods<MemoryEffectsOpInterface>
]> {
  let summary = "Write a value to a global variable";
  let description = [{
    Write a value to a global variable.

    Example:
    ```mlir
    var.global.write @PSTATE, %val : i32
    ```
  }];
  let arguments = (ins FlatSymbolRefAttr:$name, AnyType:$value);
  let assemblyFormat = "$name `,` $value attr-dict `:` type($value)";
}

def YieldOp : VarOp<"yield", [Pure, ReturnLike, Terminator,
    HasParent<"GlobalOp">]> {
  let summary = "Yield a value from a global initializer region";
  let description = [{
    Yield a value from a global variable initializer region.

    Example:
    ```mlir
    var.yield %val : !ap.int
    ```
  }];
  let arguments = (ins AnyType:$result);
  let assemblyFormat = "$result attr-dict `:` type($result)";
}

#endif // SLKIT_DIALECT_VAR_VAROPS_TD
