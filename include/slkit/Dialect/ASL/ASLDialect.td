#ifndef SLKIT_DIALECT_ASL_ASLDIALECT_TD
#define SLKIT_DIALECT_ASL_ASLDIALECT_TD

include "mlir/IR/DialectBase.td"
include "mlir/IR/OpBase.td"
include "mlir/Interfaces/SideEffectInterfaces.td"

def ASL_Dialect : Dialect {
  let name = "asl";
  let summary = "ASL (Architecture Specification Language) dialect";
  let description = [{
    The ASL dialect is a frontend dialect that mirrors the ASL AST produced by
    aslref. It follows the CIRCT convention of representing source language
    constructs as MLIR ops, preserving the structure of the original program
    for analysis before progressively lowering to core dialects.

    The dialect models ASL's imperative, mutable-variable semantics using
    ref-based SSA values. Variables produce `!asl.ref<T>` values, reads are
    explicit ops with MemRead effects, and assignments write through refs with
    MemWrite effects.
  }];
  let cppNamespace = "::slkit::asl";

  let useDefaultTypePrinterParser = 1;
  let useDefaultAttributePrinterParser = 1;
  let hasConstantMaterializer = 1;
}

/// Base class for ASL dialect ops.
class ASL_Op<string mnemonic, list<Trait> traits = []>
    : Op<ASL_Dialect, mnemonic, traits>;

/// Base class for expression ops (Pure by default).
class ASL_ExprOp<string mnemonic, list<Trait> traits = []>
    : ASL_Op<mnemonic, traits # [Pure]>;

/// Base class for statement ops.
class ASL_StmtOp<string mnemonic, list<Trait> traits = []>
    : ASL_Op<mnemonic, traits>;

/// Base class for l-expression ops.
class ASL_LExprOp<string mnemonic, list<Trait> traits = []>
    : ASL_Op<mnemonic, traits>;

#endif // SLKIT_DIALECT_ASL_ASLDIALECT_TD
