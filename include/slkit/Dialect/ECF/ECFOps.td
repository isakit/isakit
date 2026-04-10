#ifndef SLKIT_DIALECT_ECF_ECFOPS_TD
#define SLKIT_DIALECT_ECF_ECFOPS_TD

include "slkit/Dialect/ECF/ECFDialect.td"
include "mlir/Interfaces/ControlFlowInterfaces.td"
include "mlir/Interfaces/SideEffectInterfaces.td"
include "mlir/IR/OpBase.td"
include "mlir/IR/SymbolInterfaces.td"

def ThrowOp : ECFOp<"throw", [
    Terminator,
    DeclareOpInterfaceMethods<RegionBranchTerminatorOpInterface,
                              ["getMutableSuccessorOperands"]>
]> {
  let summary = "Throw a named exception with a payload";
  let description = [{
    Terminates the current block by throwing a named exception with a payload
    value. Control transfers to the nearest enclosing `ecf.try` whose catch
    list includes a matching exception type name.

    Example:
    ```mlir
    ecf.throw @ExceptionName(%payload : !hw.struct<code: i32>)
    ```
  }];

  let arguments = (ins
    FlatSymbolRefAttr:$name,
    AnyType:$payload
  );

  let assemblyFormat = "$name `(` $payload `:` type($payload) `)` attr-dict";
}

def TryOp : ECFOp<"try", [
    DeclareOpInterfaceMethods<RegionBranchOpInterface,
                              ["getSuccessorInputs"]>,
    RecursiveMemoryEffects
]> {
  let summary = "Try-catch-otherwise exception handling construct";
  let description = [{
    Region-based try-catch construct. Contains a body region and zero or more
    catch handler regions, each guarded by an exception type name. An optional
    `otherwise` region catches any exception not matched by a named handler.

    Example:
    ```mlir
    ecf.try {
      ...
      ecf.yield
    } catch @ExcType1(%e : !hw.struct<code: i32>) {
      ...
      ecf.yield
    } otherwise {
      ...
      ecf.yield
    }
    ```
  }];

  let arguments = (ins
    ArrayAttr:$catch_types,
    OptionalAttr<UnitAttr>:$has_otherwise
  );
  let results = (outs Variadic<AnyType>:$results);
  let regions = (region
    AnyRegion:$body,
    VariadicRegion<AnyRegion>:$handlers
  );

  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
}

def YieldOp : ECFOp<"yield", [Pure, ReturnLike, Terminator,
    ParentOneOf<["TryOp"]>]> {
  let summary = "Terminate a region within ecf.try";
  let description = [{
    Terminates a region within `ecf.try`, optionally yielding results to the
    parent operation. Analogous to `scf.yield`.

    Example:
    ```mlir
    ecf.yield
    ecf.yield %val : i32
    ```
  }];

  let arguments = (ins Variadic<AnyType>:$results);
  let builders = [OpBuilder<(ins), [{ /* nothing to do */ }]>];
  let assemblyFormat = "attr-dict ($results^ `:` type($results))?";
}

#endif // SLKIT_DIALECT_ECF_ECFOPS_TD
