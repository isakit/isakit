#ifndef SLKIT_DIALECT_ASL_ASLSTRUCTURE_TD
#define SLKIT_DIALECT_ASL_ASLSTRUCTURE_TD

include "slkit/Dialect/ASL/ASLDialect.td"
include "slkit/Dialect/ASL/ASLTypes.td"
include "slkit/Dialect/ASL/ASLAttributes.td"
include "mlir/IR/SymbolInterfaces.td"

def ModuleOp : ASL_Op<"module", [
    IsolatedFromAbove, SymbolTable, SingleBlock, NoTerminator
]> {
  let summary = "Top-level container for an ASL program";
  let regions = (region AnyRegion:$body);
  let assemblyFormat = "$body attr-dict";
}

def FuncOp : ASL_Op<"func", [
    Symbol, IsolatedFromAbove, HasParent<"ModuleOp">
]> {
  let summary = "Function, procedure, getter, or setter declaration";
  let description = [{
    Parameters (type parameters) and arguments (value parameters) are both
    block arguments; `params_count` indicates how many of the leading arguments
    are type parameters. Functions with `primitive = true` have an empty body.
  }];
  let arguments = (ins
    SymbolNameAttr:$sym_name,
    TypeAttrOf<FunctionType>:$function_type,
    I64Attr:$params_count,
    SubprogramTypeAttr:$subprogram_type,
    OptionalAttr<FuncQualifierAttr>:$qualifier,
    OptionalAttr<OverrideInfoAttr>:$override_info,
    OptionalAttr<UnitAttr>:$primitive,
    OptionalAttr<UnitAttr>:$builtin
  );
  let regions = (region AnyRegion:$body);
  let hasCustomAssemblyFormat = 1;
}

def GlobalOp : ASL_Op<"global", [
    Symbol, HasParent<"ModuleOp">
]> {
  let summary = "Global storage declaration (constant, config, let, or var)";
  let arguments = (ins
    SymbolNameAttr:$sym_name,
    GlobalDeclKeywordAttr:$keyword,
    TypeAttr:$type
  );
  let assemblyFormat = "$keyword $sym_name attr-dict `:` $type";
}

def TypeDeclOp : ASL_Op<"type_decl", [
    Symbol, HasParent<"ModuleOp">
]> {
  let summary = "Type alias declaration with optional subtype info";
  let arguments = (ins
    SymbolNameAttr:$sym_name,
    TypeAttr:$type
  );
  let assemblyFormat = "$sym_name attr-dict `:` $type";
}

def TopPragmaOp : ASL_Op<"pragma", [HasParent<"ModuleOp">]> {
  let summary = "Top-level pragma declaration";
  let arguments = (ins StrAttr:$name, Variadic<AnyType>:$args);
  let assemblyFormat = "$name `(` $args `)` attr-dict `:` `(` type($args) `)`";
}

#endif // SLKIT_DIALECT_ASL_ASLSTRUCTURE_TD
