//===- ASLTypes.td - ASL type definitions -------------------*- tablegen -*-===//
//
// This file defines the types for the ASL dialect.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_DIALECT_ASL_ASLTYPES
#define ASLKIT_DIALECT_ASL_ASLTYPES

include "aslkit/Dialect/ASL/ASLDialect.td"
include "mlir/IR/AttrTypeBase.td"
include "mlir/IR/BuiltinTypeInterfaces.td"

// Base class for ASL types.
class ASL_Type<string name, list<Trait> traits = []>
    : TypeDef<ASLDialect, name, traits> {
}

//===----------------------------------------------------------------------===//
// Singleton types (no parameters)
//===----------------------------------------------------------------------===//

def ASL_IntType : ASL_Type<"Int"> {
  let mnemonic = "int";
  let summary = "ASL arbitrary-precision integer type";
  let description = [{
    Represents ASL's `integer` type. Arbitrary-precision, no fixed width.
    Constrained integer types (`integer{0..3}`) are erased to `!asl.int`
    at the IR level; integer range analysis derives bounds independently.
  }];
}

def ASL_RealType : ASL_Type<"Real"> {
  let mnemonic = "real";
  let summary = "ASL arbitrary-precision rational type";
  let description = [{
    Represents ASL's `real` type: exact mathematical rationals with no
    bound on precision. Not IEEE 754 floating point.
  }];
}

def ASL_StringType : ASL_Type<"String"> {
  let mnemonic = "string";
  let summary = "ASL string type";
  let description = [{
    String type used for print statements and diagnostic operations.
  }];
}

//===----------------------------------------------------------------------===//
// Parameterized types
//===----------------------------------------------------------------------===//

def ASL_BitsType : ASL_Type<"Bits"> {
  let mnemonic = "bits";
  let summary = "ASL bitvector type";
  let description = [{
    Bitvector of width `N`. Corresponds to ASL's `bits(N)`. The width is
    always statically known due to monomorphization. Zero-width bitvectors
    are permitted by the spec.
  }];
  let parameters = (ins "unsigned":$width);
  let assemblyFormat = "`<` $width `>`";
}

def ASL_EnumType : ASL_Type<"Enum"> {
  let mnemonic = "enum";
  let summary = "ASL enumeration type";
  let description = [{
    Named enumeration type. Values are represented as `asl.enum_constant`
    operations.
  }];
  let parameters = (ins StringRefParameter<"enum name">:$name);
  let assemblyFormat = "`<` $name `>`";
}

def ASL_RecordType : ASL_Type<"Record"> {
  let mnemonic = "record";
  let summary = "ASL record (struct) type";
  let description = [{
    Named record type with typed fields. Corresponds to ASL's record types.
    Syntax: `!asl.record<"Name", {field1 : T1, field2 : T2}>`.
  }];
  let parameters = (ins
    StringRefParameter<"record name">:$name,
    ArrayRefParameter<"::aslkit::asl::FieldInfo", "record fields">:$fields
  );
  let hasCustomAssemblyFormat = 1;
  let genVerifyDecl = 1;
}

def ASL_ExceptionType : ASL_Type<"Exception"> {
  let mnemonic = "exception";
  let summary = "ASL exception type";
  let description = [{
    Named exception type with typed fields. Distinct from records --
    exception types have their own subtype hierarchy for catch matching.
    Syntax: `!asl.exception<"Name", {field1 : T1, field2 : T2}>`.
  }];
  let parameters = (ins
    StringRefParameter<"exception name">:$name,
    ArrayRefParameter<"::aslkit::asl::FieldInfo", "exception fields">:$fields
  );
  let hasCustomAssemblyFormat = 1;
  let genVerifyDecl = 1;
}

def ASL_ArrayType : ASL_Type<"Array"> {
  let mnemonic = "array";
  let summary = "ASL fixed-length array type";
  let description = [{
    Fixed-length array of `N` elements of type `T`. Corresponds to ASL's
    `array [[N]] of T` with integer indexing.
  }];
  let parameters = (ins "uint64_t":$size, "::mlir::Type":$elementType);
  let assemblyFormat = "`<` $size `,` $elementType `>`";
}

def ASL_EnumArrayType : ASL_Type<"EnumArray"> {
  let mnemonic = "enum_array";
  let summary = "ASL enumeration-indexed array type";
  let description = [{
    Array indexed by enumeration labels. Corresponds to ASL's
    `array [[EnumName]] of T`. The size is determined by the number of
    labels in the enumeration.
  }];
  let parameters = (ins
    StringRefParameter<"enum name">:$enumName,
    "::mlir::Type":$elementType
  );
  let assemblyFormat = "`<` $enumName `,` $elementType `>`";
}

def ASL_TupleType : ASL_Type<"Tuple"> {
  let mnemonic = "tuple";
  let summary = "ASL tuple type";
  let description = [{
    Tuple of heterogeneous element types. Used for multiple return values
    and destructuring. Constructed with `asl.tuple`, elements extracted
    with `asl.tuple.get`.
  }];
  let parameters = (ins
    ArrayRefParameter<"::mlir::Type", "element types">:$types
  );
  let assemblyFormat = "`<` $types `>`";
}

def ASL_DynBitsType : ASL_Type<"DynBits"> {
  let mnemonic = "bits.dyn";
  let summary = "ASL dynamic-width bitvector type";
  let description = [{
    Bitvector with a runtime-determined width. Used when ASL type
    parameters depend on runtime values and cannot be resolved at
    compile time. Width is tracked at runtime, not in the type.
  }];
}

def ASL_RefType : ASL_Type<"Ref"> {
  let mnemonic = "ref";
  let summary = "Reference to a mutable local variable";
  let description = [{
    A reference to a mutable local variable of the given element type.
    Created by `asl.local`, read by `asl.local.read`, written by
    `asl.local.write`. Promoted to SSA values by the mem2reg pass.
  }];
  let parameters = (ins "::mlir::Type":$elementType);
  let assemblyFormat = "`<` $elementType `>`";
}

//===----------------------------------------------------------------------===//
// Type constraints for use in Op definitions
//===----------------------------------------------------------------------===//

// Any ASL type.
def ASL_AnyType : AnyTypeOf<[
  ASL_IntType, ASL_BitsType, ASL_DynBitsType, ASL_RealType, ASL_StringType,
  ASL_EnumType, ASL_RecordType, ASL_ExceptionType,
  ASL_ArrayType, ASL_EnumArrayType, ASL_TupleType, I1
]>;

// Any ASL bitvector type (static or dynamic width).
def ASL_AnyBits : Type<
  CPred<"::mlir::isa<::aslkit::asl::BitsType, ::aslkit::asl::DynBitsType>($_self)">,
  "ASL bitvector type">;

// Any ASL record type.
def ASL_AnyRecord : Type<
  CPred<"::mlir::isa<::aslkit::asl::RecordType>($_self)">,
  "ASL record type">;

// Any ASL exception type.
def ASL_AnyException : Type<
  CPred<"::mlir::isa<::aslkit::asl::ExceptionType>($_self)">,
  "ASL exception type">;

// Any ASL enum type.
def ASL_AnyEnum : Type<
  CPred<"::mlir::isa<::aslkit::asl::EnumType>($_self)">,
  "ASL enum type">;

// Any ASL array type.
def ASL_AnyArray : Type<
  CPred<"::mlir::isa<::aslkit::asl::ArrayType>($_self)">,
  "ASL array type">;

// Any ASL enum array type.
def ASL_AnyEnumArray : Type<
  CPred<"::mlir::isa<::aslkit::asl::EnumArrayType>($_self)">,
  "ASL enum array type">;

// Any ASL reference type.
def ASL_AnyRef : Type<
  CPred<"::mlir::isa<::aslkit::asl::RefType>($_self)">,
  "ASL reference type">;

#endif // ASLKIT_DIALECT_ASL_ASLTYPES
