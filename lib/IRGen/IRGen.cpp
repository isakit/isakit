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

  // Pass 2: convert all declarations to MLIR ops.
  if (failed(ctx.convertDecls(ast)))
    return failure();

  return success();
}
