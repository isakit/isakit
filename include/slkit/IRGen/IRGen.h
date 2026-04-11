#ifndef SLKIT_IRGEN_IRGEN_H
#define SLKIT_IRGEN_IRGEN_H

#include "slkit/Frontend/AST.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/MLIRContext.h"
#include "llvm/Support/Error.h"

namespace slkit {

/// Convert a parsed ASL AST into an MLIR module containing ASL dialect ops.
/// The caller is responsible for registering all required dialects on the
/// context before calling this function.
llvm::Expected<mlir::OwningOpRef<mlir::ModuleOp>>
convertASTToMLIR(mlir::MLIRContext &ctx, const ast::AST &ast);

} // namespace slkit

#endif // SLKIT_IRGEN_IRGEN_H
