#include "IRGenInternals.h"
#include "slkit/IRGen/IRGen.h"

using namespace slkit;
using namespace slkit::ast;
using namespace mlir;

Location IRGen::loc(const Position &start, const Position &end) {
  if (start.filename.empty())
    return builder.getUnknownLoc();
  auto fileId = builder.getStringAttr(start.filename);
  return FileLineColLoc::get(fileId, start.line, start.col);
}

llvm::Expected<OwningOpRef<ModuleOp>> IRGen::convert(const AST &ast) {
  auto module = ModuleOp::create(builder.getUnknownLoc());
  builder.setInsertionPointToEnd(module.getBody());

  // First pass: register all types and globals.
  if (failed(registerDecls(ast)))
    return llvm::make_error<llvm::StringError>(
        "failed to register declarations", llvm::inconvertibleErrorCode());

  // Second pass: convert function bodies and global initializers.
  for (const auto &decl : ast) {
    if (failed(convertDecl(decl)))
      return llvm::make_error<llvm::StringError>(
          "failed to convert declaration", llvm::inconvertibleErrorCode());
  }

  return module;
}

LogicalResult IRGen::convertDecl(const Decl &decl) {
  auto location = loc(decl.posStart, decl.posEnd);

  return std::visit(
      [&](const auto &d) -> LogicalResult {
        using T = std::decay_t<decltype(d)>;
        if constexpr (std::is_same_v<T, Func>)
          return convertFunc(d, location);
        else if constexpr (std::is_same_v<T, GlobalStorage>)
          return convertGlobalStorage(d, location);
        else if constexpr (std::is_same_v<T, TypeDecl>)
          return success(); // handled in first pass
        else if constexpr (std::is_same_v<T, Pragma>)
          return success(); // ignored
        else
          return failure();
      },
      decl.desc);
}

LogicalResult IRGen::convertFunc(const Func &func, Location loc) {
  // TODO: Create func.func op.
  // - Type parameters become leading !ap.int arguments.
  // - Value parameters get their converted types.
  // - Parameterized bitvector types use !dyn.bits.
  // - Set SubprogramType/qualifier/override as func attributes.
  // - For non-primitive functions, convert body statements.
  // - For accessors, split getter/setter into separate functions.
  return success();
}

LogicalResult IRGen::convertGlobalStorage(const GlobalStorage &global,
                                          Location loc) {
  // TODO: Create var.global op.
  // - Convert type from globalTypes table.
  // - If initializer exists, create init region with var.yield.
  // - constant/let globals can be folded at use sites.
  return success();
}

// Public API

llvm::Expected<OwningOpRef<mlir::ModuleOp>>
slkit::convertASTToMLIR(MLIRContext &ctx, const ast::AST &ast) {
  IRGen irgen(ctx);
  return irgen.convert(ast);
}
