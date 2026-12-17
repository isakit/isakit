//===- Var.td - Mutable storage ----------------------------*- tablegen -*-===//
//
// The var dialect holds mutable storage. Locals are promoted to SSA values by
// mem2reg. Aggregates are updated as values, by loading, updating, and
// storing the whole value.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_DIALECT_VAR_VAR_TD
#define ISAKIT_DIALECT_VAR_VAR_TD

include "mlir/IR/AttrTypeBase.td"
include "mlir/IR/EnumAttr.td"
include "mlir/IR/OpBase.td"
include "mlir/IR/SymbolInterfaces.td"
include "mlir/Interfaces/ControlFlowInterfaces.td"
include "mlir/Interfaces/InferTypeOpInterface.td"
include "mlir/Interfaces/MemorySlotInterfaces.td"
include "mlir/Interfaces/SideEffectInterfaces.td"

def Var_Dialect : Dialect {
  let name = "var";
  let cppNamespace = "::isakit::var";
  let summary = "Mutable storage";
  let dependentDialects = ["::mlir::ub::UBDialect"];
  let useDefaultTypePrinterParser = 1;
  let useDefaultAttributePrinterParser = 1;
}

def Var_RefType : TypeDef<Var_Dialect, "Ref"> {
  let mnemonic = "ref";
  let summary = "a reference to a location holding a value";
  let parameters = (ins "::mlir::Type":$elementType);
  let assemblyFormat = "`<` $elementType `>`";
}

def Var_GlobalKind : I32EnumAttr<"GlobalKind", "kind of global storage", [
  I32EnumAttrCase<"constant", 0>,
  I32EnumAttrCase<"config", 1>,
  I32EnumAttrCase<"let", 2>,
  I32EnumAttrCase<"var", 3>
]> {
  let cppNamespace = "::isakit::var";
  let genSpecializedAttr = 0;
}

def Var_GlobalKindAttr : EnumAttr<Var_Dialect, Var_GlobalKind, "kind"> {
  let assemblyFormat = "$value";
}

class Var_Op<string mnemonic, list<Trait> traits = []>
    : Op<Var_Dialect, mnemonic, traits>;

def Var_LocalOp : Var_Op<"local", [
    DeclareOpInterfaceMethods<PromotableAllocationOpInterface>]> {
  let summary = "a local location";
  let description = [{
    A new location, holding an unspecified value until the first store.
  }];
  let results = (outs Res<Var_RefType, "",
                          [MemAlloc<AutomaticAllocationScopeResource>]>:$ref);
  let assemblyFormat = "attr-dict `:` qualified(type($ref))";
}

def Var_LoadOp : Var_Op<"load", [
    DeclareOpInterfaceMethods<PromotableMemOpInterface>,
    TypesMatchWith<"the result type is the element type of the reference",
                   "ref", "result",
                   "::llvm::cast<RefType>($_self).getElementType()">]> {
  let summary = "the value held by a location";
  let arguments = (ins Arg<Var_RefType, "", [MemRead]>:$ref);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$ref attr-dict `:` qualified(type($ref))";
}

def Var_StoreOp : Var_Op<"store", [
    DeclareOpInterfaceMethods<PromotableMemOpInterface>,
    TypesMatchWith<"the value type is the element type of the reference",
                   "ref", "value",
                   "::llvm::cast<RefType>($_self).getElementType()">]> {
  let summary = "stores a value in a location";
  let description = [{
    Stores a value. A store through the reference to a global is only valid
    for a `var` global.
  }];
  let arguments = (ins AnyType:$value, Arg<Var_RefType, "", [MemWrite]>:$ref);
  let assemblyFormat = "$value `,` $ref attr-dict `:` qualified(type($ref))";
}

def Var_GlobalOp : Var_Op<"global", [SymbolName, SymbolVisibility, Symbol,
                                     IsolatedFromAbove, NoRegionArguments]> {
  let summary = "a global location";
  let description = [{
    A global location holding a value of the given type. The kind follows
    the ASL keyword. Only `var` globals are written after initialization,
    and `config` globals are inputs that a specialization may fix. The region
    computes the initial value, every exit of the region yields it, and
    initializers run in module order.

    ```mlir
    var.global var @counter : !ap.int {
      %0 = ap.int.constant 0
      var.yield %0 : !ap.int
    }
    ```
  }];
  let arguments = (ins SymbolNameAttr:$sym_name,
                       OptionalAttr<StrAttr>:$sym_visibility,
                       Var_GlobalKindAttr:$kind, TypeAttr:$type);
  let regions = (region MinSizedRegion<1>:$initializer);
  let assemblyFormat = [{
    custom<Visibility>($sym_visibility) `` $kind $sym_name attr-dict `:` $type
    $initializer
  }];
  let hasVerifier = 1;
}

def Var_YieldOp : Var_Op<"yield", [Pure, Terminator, ReturnLike,
                                   HasParent<"GlobalOp">]> {
  let summary = "the initial value of a global";
  let arguments = (ins AnyType:$value);
  let assemblyFormat = "$value attr-dict `:` qualified(type($value))";
}

def Var_GlobalRefOp : Var_Op<"global.ref", [
    Pure, DeclareOpInterfaceMethods<SymbolUserOpInterface>]> {
  let summary = "the reference to a global";
  let arguments = (ins FlatSymbolRefAttr:$global);
  let results = (outs Var_RefType:$ref);
  let assemblyFormat = "$global attr-dict `:` qualified(type($ref))";
}

#endif // ISAKIT_DIALECT_VAR_VAR_TD
