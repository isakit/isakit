//===- IRGen.cpp - ASL AST to MLIR conversion -------------------*- C++ -*-===//
//
// Entry point for the ASL-to-MLIR conversion.
//
//===----------------------------------------------------------------------===//

#include "aslkit/IRGen/IRGen.h"
#include "IRGenInternals.h"

using namespace aslkit;
using namespace mlir;

LogicalResult aslkit::importASL(const ast::AST &ast, ModuleOp module,
                                const IRGenOptions &options) {
  Context ctx(module);
  ctx.options = options;

  // Pass 1: register all type declarations so that type references can be
  // resolved during conversion.
  if (failed(ctx.registerTypes(ast)))
    return failure();

  // Pass 2: convert declarations to MLIR ops.
  if (options.entryPoints.empty()) {
    // Eager: convert all declarations.
    if (failed(ctx.convertDecls(ast)))
      return failure();
  } else {
    // Lazy: only convert entry point functions. Callees are converted
    // on demand by convertCall when it encounters a missing function.
    for (const auto &name : options.entryPoints) {
      auto it = ctx.funcTable.find(name);
      if (it == ctx.funcTable.end()) {
        mlir::emitError(mlir::UnknownLoc::get(module.getContext()))
            << "entry point '" << name << "' not found";
        return failure();
      }
      if (failed(ctx.convertFunc(*it->second, ctx.unknownLoc)))
        return failure();
    }
  }

  return success();
}
