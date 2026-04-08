//===- ASLDialect.td - ASL dialect definition ---------------*- tablegen -*-===//
//
// This file defines the ASL dialect.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_DIALECT_ASL_ASLDIALECT
#define ASLKIT_DIALECT_ASL_ASLDIALECT

include "mlir/IR/OpBase.td"

def ASLDialect : Dialect {
  let name = "asl";
  let cppNamespace = "::aslkit::asl";

  let summary = "ASL architecture specification language dialect";
  let description = [{
    The `asl` dialect is an MLIR representation of Arm's Architecture
    Specification Language (ASL1). It preserves ASL semantics directly
    (bitvector arithmetic, slicing, structured control flow) and serves
    as the bridge between the ASLKit frontend and multiple backends
    (C, SMT-LIB, Lean 4, ASL round-trip).
  }];

  let useDefaultTypePrinterParser = 1;
  let useDefaultAttributePrinterParser = 1;
  let hasConstantMaterializer = 1;
  let dependentDialects = ["::mlir::arith::ArithDialect"];

  let hasCanonicalizer = 1;

  let extraClassDeclaration = [{
    /// Register all ASL types.
    void registerTypes();
    /// Register all ASL attributes.
    void registerAttributes();
  }];
}

// Base class for operations in this dialect.
class ASLOp<string mnemonic, list<Trait> traits = []> :
    Op<ASLDialect, mnemonic, traits>;

#endif // ASLKIT_DIALECT_ASL_ASLDIALECT
