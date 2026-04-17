#include "IRGenInternals.h"
#include "circt/Dialect/HW/HWTypes.h"

using namespace slkit;
using namespace slkit::ast;
using namespace mlir;

// Returns true if the block needs a terminator (is empty or has no terminator).
static bool needsTerminator(Block *block) {
  return block->empty() ||
         !block->back().hasTrait<OpTrait::IsTerminator>();
}

Value IRGen::emitConstraint(Value val, const Ty &astTy, Location loc) {
  if (isa<ap::BitsType>(val.getType())) {
    if (auto *bits = std::get_if<TBits>(&astTy.desc)) {
      auto widthOrErr = convertExpr(*bits->width);
      if (widthOrErr) {
        Value widthIdx = *widthOrErr;
        if (isa<ap::IntType>(widthIdx.getType()))
          widthIdx = ap::ToIndexOp::create(builder, loc,
              builder.getIndexType(), widthIdx);
        return ap::BitsConstrainOp::create(builder, loc,
            ap::BitsType::get(builder.getContext()), val, widthIdx);
      } else {
        llvm::consumeError(widthOrErr.takeError());
      }
    }
  } else if (isa<ap::IntType>(val.getType())) {
    if (auto *intTy = std::get_if<TInt>(&astTy.desc)) {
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
        if (allOk && (!exactVals.empty() || !rangeBounds.empty()))
          return ap::ConstrainOp::create(builder, loc,
              ap::IntType::get(builder.getContext()), val,
              exactVals, rangeBounds);
      }
    }
  }
  return val;
}

LogicalResult IRGen::convertStmt(const Stmt &stmt) {
  auto location = loc(stmt.posStart, stmt.posEnd);

  return std::visit(
      [&](const auto &s) -> LogicalResult {
        using T = std::decay_t<decltype(s)>;
        if constexpr (std::is_same_v<T, SPass>)
          return success();
        else if constexpr (std::is_same_v<T, SSeq>)
          return success(succeeded(convertStmt(*s.s1)) &&
                         succeeded(convertStmt(*s.s2)));
        else if constexpr (std::is_same_v<T, SDecl>)
          return convertSDecl(s, location);
        else if constexpr (std::is_same_v<T, SAssign>)
          return convertSAssign(s, location);
        else if constexpr (std::is_same_v<T, SCall>)
          return convertSCall(s, location);
        else if constexpr (std::is_same_v<T, SReturn>)
          return convertSReturn(s, location);
        else if constexpr (std::is_same_v<T, SCond>)
          return convertSCond(s, location);
        else if constexpr (std::is_same_v<T, SAssert>)
          return convertSAssert(s, location);
        else if constexpr (std::is_same_v<T, SFor>)
          return convertSFor(s, location);
        else if constexpr (std::is_same_v<T, SWhile>)
          return convertSWhile(s, location);
        else if constexpr (std::is_same_v<T, SRepeat>)
          return convertSRepeat(s, location);
        else if constexpr (std::is_same_v<T, SThrow>)
          return convertSThrow(s, location);
        else if constexpr (std::is_same_v<T, STry>)
          return convertSTry(s, location);
        else if constexpr (std::is_same_v<T, SPrint>) {
          emitWarning(location) << "print statement not yet supported";
          return success();
        } else if constexpr (std::is_same_v<T, SUnreachable>) {
          emitWarning(location) << "unreachable statement not yet supported";
          return success();
        } else if constexpr (std::is_same_v<T, SPragma>)
          return success();
        else
          return failure();
      },
      stmt.desc);
}

LogicalResult IRGen::convertSDecl(const SDecl &decl, Location loc) {
  return std::visit(
      [&](const auto &item) -> LogicalResult {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, LDIVar>) {
          if (decl.keyword == DeclKeyword::Var) {
            // Determine the type.
            Type ty;
            if (decl.ty) {
              auto tyOrErr = convertType(**decl.ty);
              if (!tyOrErr) {
                llvm::consumeError(tyOrErr.takeError());
                return failure();
              }
              ty = *tyOrErr;
            }

            Value initVal;
            if (decl.init) {
              auto initOrErr = convertExpr(**decl.init);
              if (!initOrErr) {
                llvm::consumeError(initOrErr.takeError());
                return failure();
              }
              initVal = *initOrErr;

              // If no explicit type, infer from init.
              if (!ty)
                ty = initVal.getType();
            } else {
              if (!ty)
                return emitError(loc) << "var declaration needs type or init";
              // Emit base value. For ap.bits, try to get width.
              Value dynWidth;
              if (isa<ap::BitsType>(ty) && decl.ty) {
                if (auto *bits = std::get_if<TBits>(&(*decl.ty)->desc)) {
                  auto widthOrErr = convertExpr(*bits->width);
                  if (widthOrErr) {
                    if (isa<ap::IntType>((*widthOrErr).getType()))
                      dynWidth =
                          ap::ToIndexOp::create(builder, loc, builder.getIndexType(), *widthOrErr);
                    else
                      dynWidth = *widthOrErr;
                  } else {
                    llvm::consumeError(widthOrErr.takeError());
                  }
                }
              }
              initVal = emitBaseValue(ty, loc, dynWidth);
            }

            // Add constraint for the declared type.
            if (decl.ty)
              initVal = emitConstraint(initVal, **decl.ty, loc);

            initVal = coerceValue(initVal, ty, loc);
            auto refTy = var::RefType::get(builder.getContext(), ty);
            auto localOp = var::LocalOp::create(builder,
                loc, refTy, builder.getStringAttr(item.name), initVal);
            symbolTable.insert(item.name, localOp.getResult());
            return success();
          }

          // Let declaration.
          if (!decl.init)
            return emitError(loc) << "let declaration requires initializer";

          auto initOrErr = convertExpr(**decl.init);
          if (!initOrErr) {
            llvm::consumeError(initOrErr.takeError());
            return failure();
          }
          auto val = *initOrErr;

          // Type conversion and constraint if explicit type specified.
          if (decl.ty) {
            auto tyOrErr = convertType(**decl.ty);
            if (tyOrErr)
              val = coerceValue(val, *tyOrErr, loc);
            else
              llvm::consumeError(tyOrErr.takeError());
            val = emitConstraint(val, **decl.ty, loc);
          }

          symbolTable.insert(item.name, val);
          return success();
        } else if constexpr (std::is_same_v<T, LDITuple>) {
          // Tuple destructuring.
          if (!decl.init)
            return emitError(loc)
                   << "tuple destructuring requires initializer";

          auto initOrErr = convertExpr(**decl.init);
          if (!initOrErr) {
            llvm::consumeError(initOrErr.takeError());
            return failure();
          }
          auto tupVal = *initOrErr;

          for (unsigned i = 0; i < item.names.size(); ++i) {
            if (item.names[i] == "-")
              continue; // Discard.

            auto elemVal = circt::hw::StructExtractOp::create(builder, 
                loc, tupVal, std::to_string(i));

            if (decl.keyword == DeclKeyword::Var) {
              auto refTy = var::RefType::get(builder.getContext(),
                                             elemVal.getType());
              auto localOp = var::LocalOp::create(builder, 
                  loc, refTy, builder.getStringAttr(item.names[i]), elemVal);
              symbolTable.insert(item.names[i], localOp.getResult());
            } else {
              symbolTable.insert(item.names[i], elemVal);
            }
          }
          return success();
        }
        return failure();
      },
      decl.item);
}

LogicalResult IRGen::convertSAssign(const SAssign &assign, Location loc) {
  auto rhsOrErr = convertExpr(*assign.expr);
  if (!rhsOrErr) {
    llvm::consumeError(rhsOrErr.takeError());
    return failure();
  }
  return convertAssign(*assign.lexpr, *rhsOrErr, loc);
}

LogicalResult IRGen::convertSCall(const SCall &call, Location loc) {
  auto sigIt = funcSignatures.find(call.call.name);
  if (sigIt == funcSignatures.end()) {
    emitWarning(loc) << "unknown procedure '" << call.call.name << "'";
    return success();
  }

  auto funcType = sigIt->second;

  SmallVector<Value> args;
  for (auto &param : call.call.params) {
    auto pOrErr = convertExpr(*param);
    if (!pOrErr) {
      llvm::consumeError(pOrErr.takeError());
      return failure();
    }
    args.push_back(*pOrErr);
  }

  unsigned paramCount = call.call.params.size();
  for (unsigned i = 0; i < call.call.args.size(); ++i) {
    auto argOrErr = convertExpr(*call.call.args[i]);
    if (!argOrErr) {
      llvm::consumeError(argOrErr.takeError());
      return failure();
    }
    auto argVal = *argOrErr;
    unsigned formalIdx = paramCount + i;
    if (formalIdx < funcType.getNumInputs())
      argVal = coerceValue(argVal, funcType.getInput(formalIdx), loc);
    args.push_back(argVal);
  }

  func::CallOp::create(builder, loc, call.call.name, funcType.getResults(),
                        args);
  return success();
}

LogicalResult IRGen::convertSReturn(const SReturn &ret, Location loc) {
  if (ret.expr) {
    auto valOrErr = convertExpr(**ret.expr);
    if (!valOrErr) {
      llvm::consumeError(valOrErr.takeError());
      return failure();
    }
    auto val = *valOrErr;
    // Convert type if needed.
    if (currentFuncType.getNumResults() > 0) {
      auto expectedTy = currentFuncType.getResult(0);
      val = coerceValue(val, expectedTy, loc);
    }
    // Emit constraint for the return value based on the ASL return type.
    if (currentReturnASTType)
      val = emitConstraint(val, *currentReturnASTType, loc);
    func::ReturnOp::create(builder, loc, ValueRange{val});
  } else {
    func::ReturnOp::create(builder, loc);
  }
  return success();
}

LogicalResult IRGen::convertSCond(const SCond &cond, Location loc) {
  auto condOrErr = convertExpr(*cond.cond);
  if (!condOrErr) {
    llvm::consumeError(condOrErr.takeError());
    return failure();
  }

  auto *currentBlock = builder.getBlock();
  auto *parentRegion = currentBlock->getParent();

  auto *thenBlock = builder.createBlock(parentRegion);
  auto *elseBlock = builder.createBlock(parentRegion);
  auto *mergeBlock = builder.createBlock(parentRegion);

  // Emit conditional branch from current block.
  builder.setInsertionPointToEnd(currentBlock);
  cf::CondBranchOp::create(builder, loc, *condOrErr, thenBlock, elseBlock);

  // Then block.
  builder.setInsertionPointToStart(thenBlock);
  {
    SymbolScope scope(symbolTable);
    if (failed(convertStmt(*cond.thenS)))
      return failure();
  }
  // Branch to merge if not already terminated.
  if (needsTerminator(builder.getBlock()))
    cf::BranchOp::create(builder, loc, mergeBlock);

  // Else block.
  builder.setInsertionPointToStart(elseBlock);
  {
    SymbolScope scope(symbolTable);
    if (failed(convertStmt(*cond.elseS)))
      return failure();
  }
  if (needsTerminator(builder.getBlock()))
    cf::BranchOp::create(builder, loc, mergeBlock);

  // If merge block has no predecessors, erase it and leave the insertion
  // point in whichever block we ended up in (e.g., the else block).
  if (mergeBlock->hasNoPredecessors()) {
    mergeBlock->erase();
    // Insertion point is already at the end of the last else block.
  } else {
    builder.setInsertionPointToStart(mergeBlock);
  }
  return success();
}

LogicalResult IRGen::convertSFor(const SFor &forStmt, Location loc) {
  auto startOrErr = convertExpr(*forStmt.startE);
  auto endOrErr = convertExpr(*forStmt.endE);
  if (!startOrErr || !endOrErr) {
    if (!startOrErr) llvm::consumeError(startOrErr.takeError());
    if (!endOrErr) llvm::consumeError(endOrErr.takeError());
    return failure();
  }

  auto *currentBlock = builder.getBlock();
  auto *parentRegion = currentBlock->getParent();

  // Header block with index as block argument.
  auto indexTy = (*startOrErr).getType();
  auto *headerBlock = builder.createBlock(parentRegion);
  headerBlock->addArgument(indexTy, loc);

  auto *bodyBlock = builder.createBlock(parentRegion);
  auto *exitBlock = builder.createBlock(parentRegion);

  // Branch from current block to header with start value.
  builder.setInsertionPointToEnd(currentBlock);
  cf::BranchOp::create(builder, loc, headerBlock, ValueRange{*startOrErr});

  // Header: compare index to end.
  builder.setInsertionPointToStart(headerBlock);
  auto indexArg = headerBlock->getArgument(0);
  Value done;
  if (forStmt.dir == ForDirection::Up)
    done = ap::CmpIOp::create(builder, loc, builder.getI1Type(), ap::Predicate::GT, indexArg,
                                      *endOrErr);
  else
    done = ap::CmpIOp::create(builder, loc, builder.getI1Type(), ap::Predicate::LT, indexArg,
                                      *endOrErr);
  cf::CondBranchOp::create(builder, loc, done, exitBlock, bodyBlock);

  // Body.
  builder.setInsertionPointToStart(bodyBlock);
  {
    SymbolScope scope(symbolTable);
    // Bind the loop index as a let (direct SSA value).
    symbolTable.insert(forStmt.indexName, indexArg);
    if (failed(convertStmt(*forStmt.body)))
      return failure();
  }

  // Increment/decrement and branch back to header.
  if (needsTerminator(builder.getBlock())) {
    auto *ctx = builder.getContext();
    auto one =
        ap::ConstantOp::create(builder, 
            loc, ap::IntType::get(ctx),
            IntegerAttr::get(IntegerType::get(ctx, 64), 1));
    Value nextIdx;
    if (forStmt.dir == ForDirection::Up)
      nextIdx = ap::AddIOp::create(builder, loc, indexArg.getType(), indexArg, one);
    else
      nextIdx = ap::SubIOp::create(builder, loc, indexArg.getType(), indexArg, one);
    cf::BranchOp::create(builder, loc, headerBlock, ValueRange{nextIdx});
  }

  builder.setInsertionPointToStart(exitBlock);
  return success();
}

LogicalResult IRGen::convertSWhile(const SWhile &whileStmt, Location loc) {
  auto *currentBlock = builder.getBlock();
  auto *parentRegion = currentBlock->getParent();

  auto *headerBlock = builder.createBlock(parentRegion);
  auto *bodyBlock = builder.createBlock(parentRegion);
  auto *exitBlock = builder.createBlock(parentRegion);

  builder.setInsertionPointToEnd(currentBlock);
  cf::BranchOp::create(builder, loc, headerBlock);

  // Header: evaluate condition.
  builder.setInsertionPointToStart(headerBlock);
  auto condOrErr = convertExpr(*whileStmt.cond);
  if (!condOrErr) {
    llvm::consumeError(condOrErr.takeError());
    return failure();
  }
  cf::CondBranchOp::create(builder, loc, *condOrErr, bodyBlock, exitBlock);

  // Body.
  builder.setInsertionPointToStart(bodyBlock);
  {
    SymbolScope scope(symbolTable);
    if (failed(convertStmt(*whileStmt.body)))
      return failure();
  }
  if (needsTerminator(builder.getBlock()))
    cf::BranchOp::create(builder, loc, headerBlock);

  builder.setInsertionPointToStart(exitBlock);
  return success();
}

LogicalResult IRGen::convertSRepeat(const SRepeat &repeat, Location loc) {
  auto *currentBlock = builder.getBlock();
  auto *parentRegion = currentBlock->getParent();

  auto *bodyBlock = builder.createBlock(parentRegion);
  auto *exitBlock = builder.createBlock(parentRegion);

  builder.setInsertionPointToEnd(currentBlock);
  cf::BranchOp::create(builder, loc, bodyBlock);

  // Body.
  builder.setInsertionPointToStart(bodyBlock);
  {
    SymbolScope scope(symbolTable);
    if (failed(convertStmt(*repeat.body)))
      return failure();
  }

  // Evaluate condition at end of body.
  if (needsTerminator(builder.getBlock())) {
    auto condOrErr = convertExpr(*repeat.cond);
    if (!condOrErr) {
      llvm::consumeError(condOrErr.takeError());
      return failure();
    }
    cf::CondBranchOp::create(builder, loc, *condOrErr, exitBlock, bodyBlock);
  }

  builder.setInsertionPointToStart(exitBlock);
  return success();
}

LogicalResult IRGen::convertSAssert(const SAssert &assert, Location loc) {
  emitWarning(loc) << "assert statement not yet supported";
  return success();
}

LogicalResult IRGen::convertSThrow(const SThrow &thr, Location loc) {
  auto exprOrErr = convertExpr(*thr.expr);
  if (!exprOrErr) {
    llvm::consumeError(exprOrErr.takeError());
    return failure();
  }

  // Determine exception type name from the type annotation.
  std::string excName = "UnknownException";
  if (thr.ty) {
    if (auto *named = std::get_if<TNamed>(&(*thr.ty)->desc))
      excName = named->name;
  }

  ecf::ThrowOp::create(builder, loc, builder.getStringAttr(excName),
                                *exprOrErr);
  return success();
}

LogicalResult IRGen::convertSTry(const STry &tryStmt, Location loc) {
  // Build catch types array.
  SmallVector<Attribute> catchTypes;
  for (const auto &catcher : tryStmt.catchers) {
    std::string excName = "UnknownException";
    if (auto *named = std::get_if<TNamed>(&catcher.ty->desc))
      excName = named->name;
    catchTypes.push_back(FlatSymbolRefAttr::get(builder.getContext(), excName));
  }

  bool hasOtherwise = tryStmt.otherwise.has_value();

  unsigned handlersCount = 1 + tryStmt.catchers.size() + (hasOtherwise ? 1 : 0);
  auto tryOp = ecf::TryOp::create(builder,
      loc, TypeRange{}, builder.getArrayAttr(catchTypes),
      hasOtherwise ? builder.getUnitAttr() : UnitAttr(), handlersCount);

  // Body region.
  auto &bodyRegion = tryOp.getBody();
  auto *bodyBlock = builder.createBlock(&bodyRegion);
  builder.setInsertionPointToStart(bodyBlock);
  {
    SymbolScope scope(symbolTable);
    if (failed(convertStmt(*tryStmt.body)))
      return failure();
  }
  if (needsTerminator(builder.getBlock()))
    ecf::YieldOp::create(builder, loc);

  // Catch regions.
  for (unsigned i = 0; i < tryStmt.catchers.size(); ++i) {
    auto &catcher = tryStmt.catchers[i];
    auto &handlerRegion = tryOp.getHandlers()[i + 1]; // +1 because body is 0
    auto catchTyOrErr = convertType(*catcher.ty);
    Type payloadTy;
    if (catchTyOrErr)
      payloadTy = *catchTyOrErr;
    else {
      llvm::consumeError(catchTyOrErr.takeError());
      payloadTy = builder.getI1Type(); // fallback
    }

    auto *catchBlock = builder.createBlock(&handlerRegion);
    catchBlock->addArgument(payloadTy, loc);
    builder.setInsertionPointToStart(catchBlock);
    {
      SymbolScope scope(symbolTable);
      if (catcher.name)
        symbolTable.insert(*catcher.name, catchBlock->getArgument(0));
      if (failed(convertStmt(*catcher.stmt)))
        return failure();
    }
    if (needsTerminator(builder.getBlock()))
      ecf::YieldOp::create(builder, loc);
  }

  // Otherwise region.
  if (hasOtherwise) {
    unsigned otherwiseIdx = tryStmt.catchers.size() + 1;
    auto &otherwiseRegion = tryOp.getHandlers()[otherwiseIdx];
    auto *otherwiseBlock = builder.createBlock(&otherwiseRegion);
    builder.setInsertionPointToStart(otherwiseBlock);
    {
      SymbolScope scope(symbolTable);
      if (failed(convertStmt(**tryStmt.otherwise)))
        return failure();
    }
    if (needsTerminator(builder.getBlock()))
      ecf::YieldOp::create(builder, loc);
  }

  builder.setInsertionPointAfter(tryOp);
  return success();
}
