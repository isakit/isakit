#ifndef SLKIT_DIALECT_ASL_ASLTYPES_TD
#define SLKIT_DIALECT_ASL_ASLTYPES_TD

include "slkit/Dialect/ASL/ASLDialect.td"
include "mlir/IR/AttrTypeBase.td"

class ASL_Type<string name, string typeMnemonic, list<Trait> traits = []>
    : TypeDef<ASL_Dialect, name, traits> {
  let mnemonic = typeMnemonic;
}

// Parameterless types

def ASL_IntType : ASL_Type<"Int", "int"> {
  let summary = "Arbitrary-precision integer type";
  let description = [{
    Represents an ASL integer with optional constraints. In the basic form,
    `!asl.int` represents an unconstrained arbitrary-precision integer.
  }];
}

def ASL_RealType : ASL_Type<"Real", "real"> {
  let summary = "Exact rational type";
}

def ASL_StringType : ASL_Type<"String", "string"> {
  let summary = "String type";
}

def ASL_LabelType : ASL_Type<"Label", "label"> {
  let summary = "Enum label value type";
}

def ASL_SliceType : ASL_Type<"Slice", "slice"> {
  let summary = "Slice descriptor type";
  let description = [{
    First-class type for bitvector/array slice descriptors. Produced by
    slice constructor ops and consumed by `asl.expr.slice` and
    `asl.lexpr.slice`.
  }];
}

// Simple parameterized types

def ASL_BitsType : ASL_Type<"Bits", "bits"> {
  let summary = "Fixed-width bitvector type";
  let description = [{
    Fixed-width bitvector of a statically known width.
  }];
  let parameters = (ins "int64_t":$width);
  let assemblyFormat = "`<` $width `>`";
}

def ASL_BitsDynType : ASL_Type<"BitsDyn", "bits.dyn"> {
  let summary = "Dynamically-sized bitvector type";
  let description = [{
    Bitvector whose width is not statically known. Used for parameterized
    function signatures and operations where the width depends on a runtime
    value.
  }];
}

def ASL_AnyBitsType : AnyTypeOf<[ASL_BitsType, ASL_BitsDynType]>;

def ASL_NamedType : ASL_Type<"Named", "named"> {
  let summary = "Named type alias";
  let description = [{
    References a type by name. Resolved during canonicalization to the
    underlying type.
  }];
  let parameters = (ins "::mlir::StringAttr":$name);
  let assemblyFormat = "`<` $name `>`";
}

def ASL_RefType : ASL_Type<"Ref", "ref"> {
  let summary = "Reference type for mutable variables";
  let description = [{
    `!asl.ref<T>` models mutable storage. Variable declarations produce a ref,
    reads consume a ref and produce the inner type, and assignments write
    through a ref.
  }];
  let parameters = (ins "::mlir::Type":$inner);
  let assemblyFormat = "`<` $inner `>`";
}

// Complex parameterized types (custom assembly format)

def ASL_EnumType : ASL_Type<"Enum", "enum"> {
  let summary = "Enumeration type";
  let parameters = (ins
    ArrayRefParameter<"::mlir::StringAttr", "enum labels">:$labels
  );
  let hasCustomAssemblyFormat = 1;
}

def ASL_TupleType : ASL_Type<"Tuple", "tuple"> {
  let summary = "Tuple type";
  let parameters = (ins
    ArrayRefParameter<"::mlir::Type", "element types">:$types
  );
  let hasCustomAssemblyFormat = 1;
}

def ASL_ArrayType : ASL_Type<"Array", "array"> {
  let summary = "Array type";
  let description = [{
    Array indexed by integer length or enum type.
  }];
  let parameters = (ins
    "::mlir::Type":$elementType,
    "::mlir::Attribute":$index
  );
  let hasCustomAssemblyFormat = 1;
}

def ASL_RecordType : ASL_Type<"Record", "record"> {
  let summary = "Record (struct) type";
  let parameters = (ins
    ArrayRefParameter<"::mlir::StringAttr", "field names">:$fieldNames,
    ArrayRefParameter<"::mlir::Type", "field types">:$fieldTypes
  );
  let hasCustomAssemblyFormat = 1;
}

def ASL_ExceptionType : ASL_Type<"Exception", "exception"> {
  let summary = "Exception type";
  let parameters = (ins
    ArrayRefParameter<"::mlir::StringAttr", "field names">:$fieldNames,
    ArrayRefParameter<"::mlir::Type", "field types">:$fieldTypes
  );
  let hasCustomAssemblyFormat = 1;
}

def ASL_CollectionType : ASL_Type<"Collection", "collection"> {
  let summary = "Collection type";
  let parameters = (ins
    ArrayRefParameter<"::mlir::StringAttr", "field names">:$fieldNames,
    ArrayRefParameter<"::mlir::Type", "field types">:$fieldTypes
  );
  let hasCustomAssemblyFormat = 1;
}

#endif // SLKIT_DIALECT_ASL_ASLTYPES_TD
