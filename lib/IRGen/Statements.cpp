//===- Statements.cpp - ASL statement conversion ----------------*- C++ -*-===//
//
// Converts ASL AST statements to MLIR ops using ASL dialect ops.
//
//===----------------------------------------------------------------------===//

#include "IRGenInternals.h"
#include "llvm/ADT/StringSet.h"

using namespace aslkit;
using namespace aslkit::ast;
using namespace mlir;

/// Collect all variable names assigned (not declared) in a statement subtree.
static void collectModifiedVars(const Stmt &stmt,
                                llvm::StringSet<> &modified) {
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
      valueSymbols.insert(var->name, val);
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

    // Pre-scan both branches for modified variables.
    llvm::StringSet<> modSet;
    collectModifiedVars(*cond->thenS, modSet);
    collectModifiedVars(*cond->elseS, modSet);

    // Filter to variables that exist in the current scope and collect
    // their types and pre-branch values.
    SmallVector<std::string> modNames;
    SmallVector<Value> preValues;
    SmallVector<Type> yieldTypes;
    for (const auto &entry : modSet) {
      auto val = valueSymbols.lookup(entry.first());
      if (val) {
        modNames.push_back(entry.first().str());
        preValues.push_back(val);
        yieldTypes.push_back(val.getType());
      }
    }

    bool hasElse = !std::holds_alternative<SPass>(cond->elseS->desc);
    // If variables are modified, we always need an else branch to yield
    // the unmodified values.
    bool needsElse = hasElse || !modNames.empty();

    // Create IfOp with result types for modified variables.
    auto ifOp = asl::IfOp::create(builder, loc, condVal, needsElse);
    if (!yieldTypes.empty()) {
      // Recreate with result types — the builder doesn't support them,
      // so we set them manually.
      ifOp->erase();
      OperationState state(loc, asl::IfOp::getOperationName());
      state.addOperands(condVal);
      state.addTypes(yieldTypes);
      auto *thenRegion = state.addRegion();
      thenRegion->emplaceBlock();
      auto *elseRegion = state.addRegion();
      if (needsElse)
        elseRegion->emplaceBlock();
      ifOp = cast<asl::IfOp>(builder.create(state));
    }

    // Convert then branch.
    {
      ValueScope thenScope(valueSymbols);
      builder.setInsertionPointToStart(&ifOp.getThenRegion().front());
      if (failed(convertStmt(*cond->thenS)))
        return failure();
      // Yield modified variable values (or pre-values if unmodified in
      // this branch).
      SmallVector<Value> thenYields;
      for (const auto &name : modNames) {
        auto val = valueSymbols.lookup(name);
        thenYields.push_back(val ? val : Value());
      }
      auto &thenBlock = ifOp.getThenRegion().front();
      if (thenBlock.empty() ||
          !thenBlock.back().hasTrait<OpTrait::IsTerminator>())
        asl::YieldOp::create(builder, loc, thenYields);
    }

    // Convert else branch.
    if (needsElse) {
      ValueScope elseScope(valueSymbols);
      builder.setInsertionPointToStart(&ifOp.getElseRegion().front());
      if (hasElse) {
        if (failed(convertStmt(*cond->elseS)))
          return failure();
      }
      SmallVector<Value> elseYields;
      for (size_t i = 0; i < modNames.size(); i++) {
        auto val = valueSymbols.lookup(modNames[i]);
        // If not modified in else, use the pre-branch value.
        elseYields.push_back(val ? val : preValues[i]);
      }
      auto &elseBlock = ifOp.getElseRegion().front();
      if (elseBlock.empty() ||
          !elseBlock.back().hasTrait<OpTrait::IsTerminator>())
        asl::YieldOp::create(builder, loc, elseYields);
    }

    // Update symbol table with if op results.
    for (size_t i = 0; i < modNames.size(); i++)
      valueSymbols.insert(modNames[i], ifOp.getResult(i));

    builder.setInsertionPointAfter(ifOp);
    return success();
  }

  if (const auto *assert = std::get_if<SAssert>(&stmt.desc)) {
    auto cond = convertExpr(*assert->expr);
    if (!cond) return failure();
    asl::AssertOp::create(builder, loc, cond, "");
    return success();
  }

  if (std::holds_alternative<SUnreachable>(stmt.desc)) {
    asl::UnreachableOp::create(builder, loc);
    return success();
  }

  // TODO: implement statement conversion for each StmtDesc variant.
  // Switch on stmt.desc and emit the corresponding MLIR ops:
  //   SPass        -> no-op
  //   SSeq         -> convert s1, then s2
  //   SDecl        -> convert init expr, bind in valueSymbols
  //   SAssign      -> convert RHS, then convertAssign for LHS
  //   SCall        -> asl.call (as statement, ignore results)
  //   SReturn      -> asl.return
  //   SCond        -> asl.if (with yield for mutated variables)
  //   SAssert      -> asl.assert
  //   SFor         -> asl.for with iter_args for mutated variables
  //   SWhile       -> asl.while
  //   SRepeat      -> asl.repeat
  //   SThrow       -> asl.throw
  //   STry         -> asl.try with catch regions
  //   SPrint       -> asl.print
  //   SUnreachable -> asl.unreachable
  //   SPragma      -> ignored or asl.pragma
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
    valueSymbols.insert(var->name, rhs);
    return success();
  }

  if (std::holds_alternative<LEDiscard>(lexpr.desc))
    return success();

  if (const auto *setArr = std::get_if<LESetArray>(&lexpr.desc)) {
    auto idx = convertExpr(*setArr->index);
    if (!idx) return failure();
    // Read current array, update element, write back.
    auto arrVal = convertLExprToValue(*setArr->lexpr);
    if (!arrVal) return failure();
    auto newArr = asl::ArraySetOp::create(builder, loc, arrVal, idx, rhs)
        .getResult();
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
    if (val) return val;
    auto it = globalTypes.find(var->name);
    if (it != globalTypes.end())
      return asl::ReadGlobalOp::create(builder, loc, it->second,
                                        var->name).getResult();
    emitError(loc) << "unknown variable '" << var->name << "'";
    return {};
  }
  emitError(loc) << "unsupported l-expression in read";
  return {};
}
