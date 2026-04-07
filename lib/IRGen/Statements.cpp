//===- Statements.cpp - ASL statement conversion ----------------*- C++ -*-===//
//
// Converts ASL AST statements to MLIR ops using ASL dialect ops.
//
//===----------------------------------------------------------------------===//

#include "IRGenInternals.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "llvm/ADT/StringSet.h"

using namespace aslkit;
using namespace aslkit::ast;
using namespace mlir;

/// Collect all variable names assigned (not declared) in a statement subtree.
static void collectModifiedVars(const Stmt &stmt, llvm::StringSet<> &modified) {
  if (const auto *seq = std::get_if<SSeq>(&stmt.desc)) {
    collectModifiedVars(*seq->s1, modified);
    collectModifiedVars(*seq->s2, modified);
  } else if (const auto *assign = std::get_if<SAssign>(&stmt.desc)) {
    if (const auto *var = std::get_if<LEVar>(&assign->lexpr->desc))
      modified.insert(var->name);
  } else if (const auto *cond = std::get_if<SCond>(&stmt.desc)) {
    collectModifiedVars(*cond->thenS, modified);
    collectModifiedVars(*cond->elseS, modified);
  } else if (const auto *forS = std::get_if<SFor>(&stmt.desc)) {
    collectModifiedVars(*forS->body, modified);
  } else if (const auto *whileS = std::get_if<SWhile>(&stmt.desc)) {
    collectModifiedVars(*whileS->body, modified);
  } else if (const auto *repeatS = std::get_if<SRepeat>(&stmt.desc)) {
    collectModifiedVars(*repeatS->body, modified);
  } else if (const auto *tryS = std::get_if<STry>(&stmt.desc)) {
    collectModifiedVars(*tryS->body, modified);
  }
}

LogicalResult Context::convertStmt(const Stmt &stmt) {
  Location loc = this->loc(stmt.posStart);

  if (std::holds_alternative<SPass>(stmt.desc))
    return success();

  if (const auto *seq = std::get_if<SSeq>(&stmt.desc)) {
    if (failed(convertStmt(*seq->s1)))
      return failure();
    return convertStmt(*seq->s2);
  }

  if (const auto *decl = std::get_if<SDecl>(&stmt.desc)) {
    if (const auto *var = std::get_if<LDIVar>(&decl->item)) {
      if (!decl->init) {
        emitError(loc) << "uninitialized declaration '" << var->name << "'";
        return failure();
      }
      auto val = convertExpr(**decl->init);
      if (!val)
        return failure();
      if (decl->keyword == DeclKeyword::Var) {
        // Mutable variable: allocate a local slot and store the initial value.
        auto refTy = asl::RefType::get(mlirCtx, val.getType());
        auto ref = asl::AllocLocalOp::create(builder, loc, refTy).getResult();
        asl::WriteLocalOp::create(builder, loc, ref, val);
        valueSymbols.insert(var->name, ref);
      } else {
        // Immutable let binding: bind the SSA value directly.
        valueSymbols.insert(var->name, val);
      }
      return success();
    }
    // TODO: LDITuple
    return success();
  }

  if (const auto *assign = std::get_if<SAssign>(&stmt.desc)) {
    auto rhs = convertExpr(*assign->expr);
    if (!rhs)
      return failure();
    return convertAssign(*assign->lexpr, rhs);
  }

  if (const auto *call = std::get_if<SCall>(&stmt.desc)) {
    convertCall(call->call, loc);
    return success();
  }

  if (const auto *ret = std::get_if<SReturn>(&stmt.desc)) {
    SmallVector<Value> operands;
    if (ret->expr) {
      auto val = convertExpr(**ret->expr);
      if (val)
        operands.push_back(val);
    }
    asl::ReturnOp::create(builder, loc, operands);
    return success();
  }

  if (const auto *cond = std::get_if<SCond>(&stmt.desc)) {
    auto condVal = convertExpr(*cond->cond);
    if (!condVal)
      return failure();

    bool hasElse = !std::holds_alternative<SPass>(cond->elseS->desc);

    // Create blocks for then, else (optional), and merge.
    Block *thenBlock = new Block();
    Block *elseBlock = hasElse ? new Block() : nullptr;
    Block *mergeBlock = new Block();

    Region *parentRegion = builder.getInsertionBlock()->getParent();
    if (hasElse)
      cf::CondBranchOp::create(builder, loc, condVal, thenBlock, elseBlock);
    else
      cf::CondBranchOp::create(builder, loc, condVal, thenBlock, mergeBlock);

    // Then block.
    parentRegion->push_back(thenBlock);
    builder.setInsertionPointToStart(thenBlock);
    if (failed(convertStmt(*cond->thenS)))
      return failure();
    // Branch to merge if the block isn't already terminated (e.g. by return).
    if (builder.getInsertionBlock()->empty() ||
        !builder.getInsertionBlock()->back().hasTrait<OpTrait::IsTerminator>())
      cf::BranchOp::create(builder, loc, mergeBlock);

    // Else block.
    if (hasElse) {
      parentRegion->push_back(elseBlock);
      builder.setInsertionPointToStart(elseBlock);
      if (failed(convertStmt(*cond->elseS)))
        return failure();
      if (builder.getInsertionBlock()->empty() ||
          !builder.getInsertionBlock()
               ->back()
               .hasTrait<OpTrait::IsTerminator>())
        cf::BranchOp::create(builder, loc, mergeBlock);
    }

    parentRegion->push_back(mergeBlock);
    builder.setInsertionPointToStart(mergeBlock);
    return success();
  }

  if (const auto *assert = std::get_if<SAssert>(&stmt.desc)) {
    auto cond = convertExpr(*assert->expr);
    if (!cond)
      return failure();
    asl::AssertOp::create(builder, loc, cond, "");
    return success();
  }

  if (std::holds_alternative<SUnreachable>(stmt.desc)) {
    asl::UnreachableOp::create(builder, loc);
    return success();
  }

  if (const auto *forS = std::get_if<SFor>(&stmt.desc)) {
    auto lb = convertExpr(*forS->startE);
    auto ub = convertExpr(*forS->endE);
    if (!lb || !ub)
      return failure();

    auto intTy = asl::IntType::get(mlirCtx);
    auto c1 = asl::IntConstantOp::create(
                  builder, loc,
                  IntegerAttr::get(IntegerType::get(mlirCtx, 64), 1))
                  .getResult();

    Region *parentRegion = builder.getInsertionBlock()->getParent();

    // header: check induction var against bound.
    Block *headerBlock = new Block();
    headerBlock->addArgument(intTy, loc); // induction variable
    Block *bodyBlock = new Block();
    Block *exitBlock = new Block();

    // Branch from current block to header with initial value.
    cf::BranchOp::create(builder, loc, headerBlock, ValueRange{lb});

    // Header block: compare and branch.
    parentRegion->push_back(headerBlock);
    builder.setInsertionPointToStart(headerBlock);
    Value iv = headerBlock->getArgument(0);
    Value cond;
    if (forS->dir == ForDirection::Down)
      cond = asl::GeIntOp::create(builder, loc, iv, ub).getResult();
    else
      cond = asl::LeIntOp::create(builder, loc, iv, ub).getResult();
    cf::CondBranchOp::create(builder, loc, cond, bodyBlock, exitBlock);

    // Body block.
    parentRegion->push_back(bodyBlock);
    builder.setInsertionPointToStart(bodyBlock);
    // Bind induction variable as an immutable let.
    valueSymbols.insert(forS->indexName, iv);
    if (failed(convertStmt(*forS->body)))
      return failure();
    // Increment/decrement and branch back to header.
    if (builder.getInsertionBlock()->empty() ||
        !builder.getInsertionBlock()->back().hasTrait<OpTrait::IsTerminator>()) {
      Value next;
      if (forS->dir == ForDirection::Down)
        next = asl::SubIntOp::create(builder, loc, iv, c1).getResult();
      else
        next = asl::AddIntOp::create(builder, loc, iv, c1).getResult();
      cf::BranchOp::create(builder, loc, headerBlock, ValueRange{next});
    }

    // Exit block.
    parentRegion->push_back(exitBlock);
    builder.setInsertionPointToStart(exitBlock);
    return success();
  }

  if (const auto *whileS = std::get_if<SWhile>(&stmt.desc)) {
    Region *parentRegion = builder.getInsertionBlock()->getParent();

    Block *headerBlock = new Block();
    Block *bodyBlock = new Block();
    Block *exitBlock = new Block();

    cf::BranchOp::create(builder, loc, headerBlock);

    // Header: evaluate condition.
    parentRegion->push_back(headerBlock);
    builder.setInsertionPointToStart(headerBlock);
    auto condVal = convertExpr(*whileS->cond);
    if (!condVal)
      return failure();
    cf::CondBranchOp::create(builder, loc, condVal, bodyBlock, exitBlock);

    // Body.
    parentRegion->push_back(bodyBlock);
    builder.setInsertionPointToStart(bodyBlock);
    if (failed(convertStmt(*whileS->body)))
      return failure();
    if (builder.getInsertionBlock()->empty() ||
        !builder.getInsertionBlock()->back().hasTrait<OpTrait::IsTerminator>())
      cf::BranchOp::create(builder, loc, headerBlock);

    // Exit.
    parentRegion->push_back(exitBlock);
    builder.setInsertionPointToStart(exitBlock);
    return success();
  }

  // TODO: SRepeat, SThrow, STry, SPrint, SPragma
  emitError(loc) << "unsupported statement";
  return failure();
}

LogicalResult Context::convertAssign(const ast::LExpr &lexpr, Value rhs) {
  Location loc = this->loc(lexpr.posStart);
  if (const auto *var = std::get_if<LEVar>(&lexpr.desc)) {
    // Check if it's a global variable.
    if (globalTypes.count(var->name)) {
      asl::WriteGlobalOp::create(builder, loc, var->name, rhs);
      return success();
    }
    auto ref = valueSymbols.lookup(var->name);
    if (!ref) {
      emitError(loc) << "unknown variable '" << var->name << "'";
      return failure();
    }
    if (!mlir::isa<asl::RefType>(ref.getType())) {
      emitError(loc) << "assignment to immutable variable '" << var->name
                     << "'";
      return failure();
    }
    asl::WriteLocalOp::create(builder, loc, ref, rhs);
    return success();
  }

  if (std::holds_alternative<LEDiscard>(lexpr.desc))
    return success();

  if (const auto *setArr = std::get_if<LESetArray>(&lexpr.desc)) {
    auto idx = convertExpr(*setArr->index);
    if (!idx)
      return failure();
    // Read current array, update element, write back.
    auto arrVal = convertLExprToValue(*setArr->lexpr);
    if (!arrVal)
      return failure();
    auto newArr =
        asl::ArraySetOp::create(builder, loc, arrVal, idx, rhs).getResult();
    return convertAssign(*setArr->lexpr, newArr);
  }

  // TODO: LESlice, LESetField, LESetEnumArray,
  //       LESetCollectionFields, LEDestructuring
  emitError(loc) << "unsupported l-expression";
  return failure();
}

Value Context::convertLExprToValue(const ast::LExpr &lexpr) {
  Location loc = this->loc(lexpr.posStart);
  if (const auto *var = std::get_if<LEVar>(&lexpr.desc)) {
    auto val = valueSymbols.lookup(var->name);
    if (val) {
      if (auto refTy = mlir::dyn_cast<asl::RefType>(val.getType()))
        return asl::ReadLocalOp::create(builder, loc, refTy.getElementType(),
                                        val)
            .getResult();
      return val;
    }
    auto it = globalTypes.find(var->name);
    if (it != globalTypes.end())
      return asl::ReadGlobalOp::create(builder, loc, it->second, var->name)
          .getResult();
    emitError(loc) << "unknown variable '" << var->name << "'";
    return {};
  }
  emitError(loc) << "unsupported l-expression in read";
  return {};
}
