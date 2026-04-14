#include "IRGenInternals.h"
#include "slkit/IRGen/IRGen.h"
#include "slkit/Dialect/AP/APAttributes.h"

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
  auto *ctx = builder.getContext();
  ctx->loadDialect<ap::APDialect, ecf::ECFDialect, var::VarDialect,
                    circt::comb::CombDialect, circt::hw::HWDialect,
                    mlir::arith::ArithDialect, mlir::cf::ControlFlowDialect,
                    mlir::scf::SCFDialect, mlir::func::FuncDialect,
                    mlir::math::MathDialect>();

  auto module = ModuleOp::create(builder.getUnknownLoc());
  builder.setInsertionPointToEnd(module.getBody());

  // First pass: register all types, globals, and function signatures.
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
  auto it = funcSignatures.find(func.name);
  if (it == funcSignatures.end())
    return success(); // Skip functions with unsupported types.

  auto funcType = it->second;

  // Save the module body for restoring the insertion point later.
  auto *moduleBody = builder.getBlock()->getParent();

  // Create func.func op.
  auto funcOp = func::FuncOp::create(builder, loc, func.name, funcType);
  funcOp.setPrivate();

  // Set attributes for SubprogramType.
  const char *stName = "function";
  switch (func.subprogramType) {
  case SubprogramType::Procedure:
    stName = "procedure";
    break;
  case SubprogramType::Function:
    stName = "function";
    break;
  case SubprogramType::Getter:
    stName = "getter";
    break;
  case SubprogramType::Setter:
    stName = "setter";
    break;
  }
  funcOp->setAttr("subprogram_type",
                   builder.getStringAttr(stName));

  if (func.qualifier) {
    switch (*func.qualifier) {
    case FuncQualifier::Pure:
      funcOp->setAttr("pure", builder.getUnitAttr());
      break;
    case FuncQualifier::Readonly:
      funcOp->setAttr("readonly", builder.getUnitAttr());
      break;
    case FuncQualifier::Noreturn:
      funcOp->setAttr("noreturn", builder.getUnitAttr());
      break;
    }
  }

  if (func.builtin)
    funcOp->setAttr("builtin", builder.getUnitAttr());

  // For primitive functions, leave as a declaration (no body).
  if (auto *prim = std::get_if<SubprogramBodyPrimitive>(&func.body))
    return success();

  auto *body = std::get_if<SubprogramBodyASL>(&func.body);
  if (!body)
    return success();

  // Create entry block with arguments.
  auto &entryBlock = *funcOp.addEntryBlock();
  builder.setInsertionPointToStart(&entryBlock);

  // Open a symbol scope for the function body.
  SymbolScope scope(symbolTable);

  // Set type parameters for this function.
  typeParams.clear();
  auto &paramNames = funcTypeParamNames[func.name];
  for (const auto &pn : paramNames)
    typeParams.insert(pn);

  // Bind type parameters to block args.
  unsigned argIdx = 0;
  for (const auto &param : func.parameters) {
    symbolTable.insert(param.first, entryBlock.getArgument(argIdx++));
  }

  // Bind value parameters to block args, adding width constraints for
  // !ap.bits arguments whose AST type has a known width expression.
  for (unsigned i = 0; i < func.args.size(); ++i) {
    Value argVal = entryBlock.getArgument(argIdx++);
    if (isa<ap::BitsType>(argVal.getType())) {
      // Look up the original TBits width expression for this argument.
      if (auto *bits = std::get_if<TBits>(&func.args[i].second->desc)) {
        auto widthOrErr = convertExpr(*bits->width);
        if (widthOrErr) {
          Value widthIdx = *widthOrErr;
          if (isa<ap::IntType>(widthIdx.getType()))
            widthIdx = ap::ToIndexOp::create(builder, loc,
                builder.getIndexType(), widthIdx);
          argVal = ap::BitsConstrainOp::create(builder, loc,
              ap::BitsType::get(builder.getContext()), argVal, widthIdx);
        } else {
          llvm::consumeError(widthOrErr.takeError());
        }
      }
    } else if (isa<ap::IntType>(argVal.getType())) {
      // Emit ap.constrain for integer arguments with known constraints.
      if (auto *intTy = std::get_if<TInt>(&func.args[i].second->desc)) {
        if (auto *wc = std::get_if<CKWellConstrained>(&intTy->constraints)) {
          SmallVector<Value> exactVals;
          SmallVector<Value> rangeBounds;
          bool allOk = true;
          for (auto &c : wc->constraints) {
            if (auto *exact = std::get_if<IntConstraintExact>(&c)) {
              auto valOrErr = convertExpr(*exact->value);
              if (valOrErr)
                exactVals.push_back(*valOrErr);
              else {
                llvm::consumeError(valOrErr.takeError());
                allOk = false;
              }
            } else if (auto *range = std::get_if<IntConstraintRange>(&c)) {
              auto loOrErr = convertExpr(*range->lo);
              auto hiOrErr = convertExpr(*range->hi);
              if (loOrErr && hiOrErr) {
                rangeBounds.push_back(*loOrErr);
                rangeBounds.push_back(*hiOrErr);
              } else {
                if (loOrErr) llvm::consumeError(loOrErr.takeError());
                if (hiOrErr) llvm::consumeError(hiOrErr.takeError());
                allOk = false;
              }
            }
          }
          if (allOk && (!exactVals.empty() || !rangeBounds.empty())) {
            argVal = ap::ConstrainOp::create(builder, loc,
                ap::IntType::get(builder.getContext()), argVal,
                exactVals, rangeBounds);
          }
        }
      }
    }
    symbolTable.insert(func.args[i].first, argVal);
  }

  // Save and set the current function type.
  auto savedFuncType = currentFuncType;
  currentFuncType = funcType;

  // Convert the body.
  if (failed(convertStmt(*body->body))) {
    currentFuncType = savedFuncType;
    typeParams.clear();
    // Remove the function since its body is invalid.
    funcOp.erase();
    // Restore insertion point to module body.
    builder.setInsertionPointToEnd(&moduleBody->front());
    return success(); // Don't fail the whole compilation.
  }

  // Clean up: remove empty blocks with no predecessors (dead merge blocks).
  SmallVector<Block *> toErase;
  for (auto &block : funcOp.getBody()) {
    if (&block == &funcOp.getBody().front())
      continue; // Keep entry block.
    if (block.hasNoPredecessors() && block.empty())
      toErase.push_back(&block);
  }
  for (auto *block : toErase)
    block->erase();

  // Ensure every block has a terminator.
  for (auto &block : funcOp.getBody()) {
    if (block.empty() || !block.back().hasTrait<OpTrait::IsTerminator>()) {
      builder.setInsertionPointToEnd(&block);
      if (funcType.getNumResults() == 0) {
        func::ReturnOp::create(builder, loc);
      } else {
        auto baseVal = emitBaseValue(funcType.getResult(0), loc);
        func::ReturnOp::create(builder, loc, ValueRange{baseVal});
      }
    }
  }

  currentFuncType = savedFuncType;
  typeParams.clear();

  // Restore insertion point to module body.
  builder.setInsertionPointToEnd(&moduleBody->front());
  return success();
}

LogicalResult IRGen::convertGlobalStorage(const GlobalStorage &global,
                                          Location loc) {
  auto tyIt = globalTypes.find(global.name);
  if (tyIt == globalTypes.end())
    return success(); // Skip globals with unsupported types.

  auto ty = tyIt->second;

  // Save module body for restoring insertion point.
  auto *moduleBody = builder.getBlock()->getParent();

  auto globalOp = var::GlobalOp::create(builder,
      loc, builder.getStringAttr(global.name), TypeAttr::get(ty));

  if (global.initialValue) {
    // Create initializer region.
    auto &initRegion = globalOp.getInitRegion();
    auto *initBlock = builder.createBlock(&initRegion);
    builder.setInsertionPointToStart(initBlock);

    auto initOrErr = convertExpr(**global.initialValue);
    if (!initOrErr) {
      llvm::consumeError(initOrErr.takeError());
      // Fall back to base value.
      auto baseVal = emitBaseValue(ty, loc);
      var::YieldOp::create(builder, loc, baseVal);
    } else {
      auto initVal = coerceValue(*initOrErr, ty, loc);
      var::YieldOp::create(builder, loc, initVal);
    }

    // Restore insertion point to module body.
    builder.setInsertionPointToEnd(&moduleBody->front());
  }

  return success();
}

// Public API.

llvm::Expected<OwningOpRef<mlir::ModuleOp>>
slkit::convertASTToMLIR(MLIRContext &ctx, const ast::AST &ast) {
  IRGen irgen(ctx);
  return irgen.convert(ast);
}
