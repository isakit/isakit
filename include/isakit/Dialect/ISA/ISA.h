//===- ISA.h - Specification language constructs ----------------*- C++ -*-===//
//
// The isa dialect holds dynamic errors, nondeterminism, printing, strings,
// enumerations, arrays with a runtime length, and exceptions.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_DIALECT_ISA_ISA_H
#define ISAKIT_DIALECT_ISA_ISA_H

#include "isakit/Dialect/AP/AP.h"

#include "circt/Dialect/HW/HWDialect.h"
#include "circt/Dialect/HW/HWTypes.h"
#include "mlir/Bytecode/BytecodeOpInterface.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Dialect.h"
#include "mlir/IR/OpDefinition.h"
#include "mlir/IR/SymbolTable.h"
#include "mlir/Interfaces/CallInterfaces.h"
#include "mlir/Interfaces/ControlFlowInterfaces.h"
#include "mlir/Interfaces/InferTypeOpInterface.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"

namespace isakit::isa {
/// The side effect resource of operations producing unspecified values.
struct NondeterminismResource
    : public mlir::SideEffects::Resource::Base<NondeterminismResource> {
  llvm::StringRef getName() const final { return "Nondeterminism"; }
};
} // namespace isakit::isa

#include "isakit/Dialect/ISA/ISADialect.h.inc"
#include "isakit/Dialect/ISA/ISAEnums.h.inc"

#define GET_TYPEDEF_CLASSES
#include "isakit/Dialect/ISA/ISATypes.h.inc"

#define GET_ATTRDEF_CLASSES
#include "isakit/Dialect/ISA/ISAAttributes.h.inc"

#define GET_OP_CLASSES
#include "isakit/Dialect/ISA/ISAOps.h.inc"

namespace isakit::isa {
/// The stage of the pipeline a module belongs to, recorded in the `isa.stage`
/// attribute of the module.
enum class Stage { Unknown, Dynamic, Static };

/// Returns the stage of a module, which is unknown when the module has no
/// `isa.stage` attribute.
Stage getStage(mlir::ModuleOp module);
void setStage(mlir::ModuleOp module, Stage stage);
} // namespace isakit::isa

#endif // ISAKIT_DIALECT_ISA_ISA_H
