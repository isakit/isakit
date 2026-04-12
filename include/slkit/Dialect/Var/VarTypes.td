#ifndef SLKIT_DIALECT_VAR_VARTYPES_TD
#define SLKIT_DIALECT_VAR_VARTYPES_TD

include "slkit/Dialect/Var/VarDialect.td"
include "mlir/IR/AttrTypeBase.td"
include "mlir/Interfaces/MemorySlotInterfaces.td"

class Var_Type<string name, string typeMnemonic, list<Trait> traits = []>
    : TypeDef<Var_Dialect, name, traits> {
  let mnemonic = typeMnemonic;
}

def Var_RefType : Var_Type<"Ref", "ref", [
    DeclareTypeInterfaceMethods<DestructurableTypeInterface>
]> {
  let summary = "Reference to mutable storage";
  let description = [{
    A reference to a mutable local variable holding a value of type `T`.
    Produced by `var.local`, consumed by `var.local.read` and
    `var.local.write`. Eliminated by mem2reg.

    Examples:
    ```mlir
    !var.ref<i32>
    !var.ref<!hw.struct<"N": i1, "Z": i1>>
    !var.ref<!ap.int>
    ```
  }];
  let parameters = (ins "::mlir::Type":$inner);
  let assemblyFormat = "`<` $inner `>`";
}

def Var_RefOf : Type<
  CPred<"mlir::isa<::slkit::var::RefType>($_self)">,
  "var ref type">;

#endif // SLKIT_DIALECT_VAR_VARTYPES_TD
