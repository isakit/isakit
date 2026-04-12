#ifndef SLKIT_DIALECT_ASL_ASLLEXPRESSIONS_TD
#define SLKIT_DIALECT_ASL_ASLLEXPRESSIONS_TD

include "slkit/Dialect/ASL/ASLDialect.td"
include "slkit/Dialect/ASL/ASLTypes.td"

// Functional update ops for compound assignment targets.
//
// L-expression chains are desugared during IRGen into read-modify-write
// sequences using these ops. For example, `x[7:0] = val` becomes:
//
//   %old = asl.read %x_ref
//   %new = asl.set_slice %old, %hi, %lo, %val
//   asl.assign %x_ref, %new
//
// This keeps the IR simple: assigns always write to a root variable ref,
// and mem2reg can promote refs to SSA values directly.

def SetSliceOp : ASL_ExprOp<"set_slice"> {
  let summary = "Functional update: replace a bitslice";
  let arguments = (ins AnyType:$base, Variadic<ASL_SliceType>:$slices,
                       AnyType:$value);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$base `[` $slices `]` `,` $value attr-dict `:` functional-type(operands, results)";
}

def SetFieldOp : ASL_ExprOp<"set_field"> {
  let summary = "Functional update: replace a record field";
  let arguments = (ins AnyType:$base, StrAttr:$field, AnyType:$value);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$base `,` $field `,` $value attr-dict `:` functional-type(operands, results)";
}

def SetFieldsOp : ASL_ExprOp<"set_fields"> {
  let summary = "Functional update: replace multiple record fields";
  let arguments = (ins AnyType:$base, ArrayAttr:$fields, AnyType:$value);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$base `,` $fields `,` $value attr-dict `:` functional-type(operands, results)";
}

def SetArrayOp : ASL_ExprOp<"set_array"> {
  let summary = "Functional update: replace an array element";
  let arguments = (ins AnyType:$base, AnyType:$index, AnyType:$value);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$base `[` $index `]` `,` $value attr-dict `:` functional-type(operands, results)";
}

def SetEnumArrayOp : ASL_ExprOp<"set_enum_array"> {
  let summary = "Functional update: replace an enum-indexed array element";
  let arguments = (ins AnyType:$base, AnyType:$key, AnyType:$value);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$base `[` $key `]` `,` $value attr-dict `:` functional-type(operands, results)";
}

def LExprDiscardOp : ASL_Op<"lexpr.discard"> {
  let summary = "Write-only sink (discard assignment target)";
  let results = (outs ASL_RefType:$result);
  let assemblyFormat = "attr-dict `:` type($result)";
}

#endif // SLKIT_DIALECT_ASL_ASLLEXPRESSIONS_TD
