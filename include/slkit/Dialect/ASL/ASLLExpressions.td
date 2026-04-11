#ifndef SLKIT_DIALECT_ASL_ASLLEXPRESSIONS_TD
#define SLKIT_DIALECT_ASL_ASLLEXPRESSIONS_TD

include "slkit/Dialect/ASL/ASLDialect.td"
include "slkit/Dialect/ASL/ASLTypes.td"

def LExprDiscardOp : ASL_LExprOp<"lexpr.discard"> {
  let summary = "Write-only sink (discard assignment target)";
  let results = (outs ASL_RefType:$result);
  let assemblyFormat = "attr-dict `:` type($result)";
}

def LExprSliceOp : ASL_LExprOp<"lexpr.slice"> {
  let summary = "Narrow ref to a bitslice";
  let arguments = (ins ASL_RefType:$ref, Variadic<ASL_SliceType>:$slices);
  let results = (outs ASL_RefType:$result);
  let assemblyFormat = "$ref `[` $slices `]` attr-dict `:` functional-type(operands, results)";
}

def LExprSetArrayOp : ASL_LExprOp<"lexpr.set_array"> {
  let summary = "Index into an array ref";
  let arguments = (ins ASL_RefType:$ref, AnyType:$index);
  let results = (outs ASL_RefType:$result);
  let assemblyFormat = "$ref `[` $index `]` attr-dict `:` functional-type(operands, results)";
}

def LExprSetEnumArrayOp : ASL_LExprOp<"lexpr.set_enum_array"> {
  let summary = "Enum-index into an array ref";
  let arguments = (ins ASL_RefType:$ref, AnyType:$key);
  let results = (outs ASL_RefType:$result);
  let assemblyFormat = "$ref `[` $key `]` attr-dict `:` functional-type(operands, results)";
}

def LExprSetFieldOp : ASL_LExprOp<"lexpr.set_field"> {
  let summary = "Field of a record ref";
  let arguments = (ins ASL_RefType:$ref, StrAttr:$field);
  let results = (outs ASL_RefType:$result);
  let assemblyFormat = "$ref `,` $field attr-dict `:` functional-type(operands, results)";
}

def LExprSetFieldsOp : ASL_LExprOp<"lexpr.set_fields"> {
  let summary = "Multiple fields of a record ref";
  let arguments = (ins ASL_RefType:$ref, ArrayAttr:$fields);
  let results = (outs ASL_RefType:$result);
  let assemblyFormat = "$ref `,` $fields attr-dict `:` functional-type(operands, results)";
}

def LExprSetCollectionFieldsOp : ASL_LExprOp<"lexpr.set_collection_fields"> {
  let summary = "Global collection field access";
  let arguments = (ins StrAttr:$name, ArrayAttr:$fields);
  let results = (outs ASL_RefType:$result);
  let assemblyFormat = "$name `,` $fields attr-dict `:` type($result)";
}

def LExprDestructureOp : ASL_LExprOp<"lexpr.destructure"> {
  let summary = "Tuple destructuring into multiple refs";
  let arguments = (ins ASL_RefType:$ref);
  let results = (outs Variadic<ASL_RefType>:$results);
  let assemblyFormat = "$ref attr-dict `:` functional-type(operands, results)";
}

#endif // SLKIT_DIALECT_ASL_ASLLEXPRESSIONS_TD
