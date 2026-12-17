//===- Emitter.h - SMT backend ----------------------------------*- C++ -*-===//
//
// Emits an SMT-LIB relation from the static IR of isakit-spec, as specified
// in docs/SMT.md.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SMT_EMITTER_H
#define ISAKIT_SMT_EMITTER_H

#include "mlir/IR/BuiltinOps.h"
#include "llvm/Support/raw_ostream.h"

#include <string>

namespace isakit::smtlib {

struct EmitOptions {
  /// The root of the relation, which may be empty when the module has one.
  std::string root;
};

/// Emits the relation of a root of a module of static IR. The module is
/// prepared and converted in place.
mlir::LogicalResult emit(mlir::ModuleOp module, const EmitOptions &options,
                         llvm::raw_ostream &os, llvm::raw_ostream &err);

} // namespace isakit::smtlib

#endif // ISAKIT_SMT_EMITTER_H
