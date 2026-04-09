//===- Statements.cpp - ASL statement conversion ----------------*- C++ -*-===//
//
// Converts ASL AST statements to MLIR ops using ASL dialect ops.
//
//===----------------------------------------------------------------------===//

#include "IRGenInternals.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"

using namespace aslkit;
using namespace aslkit::ast;
using namespace mlir;

LogicalResult Context::convertStmt(const Stmt &stmt) {
  Location loc = this->loc(stmt.posStart);

  if (std::holds_alternative<SPass>(stmt.desc))
    return success();

  if (const auto *seq = std::get_if<SSeq>(&stmt.desc)) {
    if (failed(convertStmt(*seq->s1)))
      return failure();
    // Skip unreachable code after a terminator (e.g. throw, return).
    auto *block = builder.getInsertionBlock();
    if (!block->empty() &&
        block->back().hasTrait<OpTrait::IsTerminator>())
      return success();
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
    if (const auto *tup = std::get_if<LDITuple>(&decl->item)) {
      if (!decl->init) {
        emitError(loc) << "uninitialized tuple declaration";
        return failure();
      }
      auto vals = convertExprMulti(**decl->init);
      if (vals.empty())
        return failure();
      if (vals.size() != tup->names.size()) {
        emitError(loc) << "tuple destructuring size mismatch: expected "
                       << tup->names.size() << " but got " << vals.size();
        return failure();
      }
      for (size_t i = 0; i < tup->names.size(); i++) {
        if (tup->names[i] == "-")
          continue; // discard
        if (decl->keyword == DeclKeyword::Var) {
          auto refTy = asl::RefType::get(mlirCtx, vals[i].getType());
          auto ref =
              asl::AllocLocalOp::create(builder, loc, refTy).getResult();
          asl::WriteLocalOp::create(builder, loc, ref, vals[i]);
          valueSymbols.insert(tup->names[i], ref);
        } else {
          valueSymbols.insert(tup->names[i], vals[i]);
        }
      }
      return success();
    }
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
      auto vals = convertExprMulti(**ret->expr);
      if (vals.empty() && ret->expr)
        return failure();
      operands = std::move(vals);
    }
    // Coerce return values to match function result types.
    auto funcOp = builder.getBlock()->getParentOp();
    if (auto fn = mlir::dyn_cast<func::FuncOp>(funcOp)) {
      auto resultTypes = fn.getResultTypes();
      for (size_t i = 0; i < operands.size() && i < resultTypes.size(); i++)
        operands[i] = coerceBits(operands[i], resultTypes[i], loc);
    }
    func::ReturnOp::create(builder, loc, operands);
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
    // Lower to func.return with ub.poison values for any non-void results.
    // This lets standard MLIR passes (canonicalizer, lift-cf-to-scf) optimize
    // away branches to unreachable blocks.
    auto funcOp = builder.getBlock()->getParentOp();
    auto funcType = cast<func::FuncOp>(funcOp).getFunctionType();
    SmallVector<Value> poisonVals;
    for (auto retTy : funcType.getResults())
      poisonVals.push_back(ub::PoisonOp::create(builder, loc, retTy));
    func::ReturnOp::create(builder, loc, poisonVals);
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

  if (const auto *throwS = std::get_if<SThrow>(&stmt.desc)) {
    Value exc = convertExpr(*throwS->expr);
    if (!exc)
      return failure();
    asl::ThrowOp::create(builder, loc, exc);
    return success();
  }

  // TODO: SRepeat, STry, SPrint, SPragma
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
    // Coerce dyn/static bitvector mismatches.
    auto elemTy = mlir::cast<asl::RefType>(ref.getType()).getElementType();
    rhs = coerceBits(rhs, elemTy, loc);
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

  if (const auto *setSlice = std::get_if<LESlice>(&lexpr.desc)) {
    if (setSlice->slices.size() != 1) {
      // Multi-slice assignment: x[s1,s2,...] = val
      // Split rhs bits across slices (first slice gets MSB).
      auto curVal = convertLExprToValue(*setSlice->lexpr);
      if (!curVal)
        return failure();
      // Compute width of each slice and total width.
      SmallVector<unsigned> widths;
      for (const auto &s : setSlice->slices) {
        if (const auto *range = std::get_if<SliceRange>(&s)) {
          auto hi = evalConstUInt(*range->hi, currentParams);
          auto lo = evalConstUInt(*range->lo, currentParams);
          if (!hi || !lo) {
            emitError(loc) << "non-constant multi-slice range";
            return failure();
          }
          widths.push_back(*hi - *lo + 1);
        } else if (const auto *len = std::get_if<SliceLength>(&s)) {
          auto w = evalConstUInt(*len->length, currentParams);
          if (!w) {
            emitError(loc) << "non-constant multi-slice width";
            return failure();
          }
          widths.push_back(*w);
        } else if (std::holds_alternative<SliceSingle>(s)) {
          widths.push_back(1);
        } else {
          emitError(loc) << "unsupported slice kind in multi-slice assignment";
          return failure();
        }
      }
      // Extract each part from rhs (MSB-first) and set each slice.
      Value newVal = curVal;
      unsigned offset = 0;
      for (int i = setSlice->slices.size() - 1; i >= 0; i--)
        offset += widths[i];
      for (size_t i = 0; i < setSlice->slices.size(); i++) {
        offset -= widths[i];
        auto partTy = IntegerType::get(mlirCtx, widths[i]);
        auto lo = makeIntConst(offset);
        auto width = makeIntConst(widths[i]);
        auto part =
            asl::SliceWidthOp::create(builder, loc, partTy, rhs, lo, width)
                .getResult();
        const auto &s = setSlice->slices[i];
        if (const auto *range = std::get_if<SliceRange>(&s)) {
          auto hi = convertExpr(*range->hi);
          auto loE = convertExpr(*range->lo);
          if (!hi || !loE)
            return failure();
          newVal = asl::SetSliceOp::create(builder, loc, newVal, hi, loE, part)
                       .getResult();
        } else if (const auto *len = std::get_if<SliceLength>(&s)) {
          auto loE = convertExpr(*len->start);
          auto widthE = convertExpr(*len->length);
          if (!loE || !widthE)
            return failure();
          newVal = asl::SetSliceWidthOp::create(builder, loc, newVal, loE,
                                                widthE, part)
                       .getResult();
        } else if (const auto *single = std::get_if<SliceSingle>(&s)) {
          auto idx = convertExpr(*single->index);
          if (!idx)
            return failure();
          newVal =
              asl::SetBitOp::create(builder, loc, newVal, idx, part).getResult();
        }
      }
      return convertAssign(*setSlice->lexpr, newVal);
    }
    auto curVal = convertLExprToValue(*setSlice->lexpr);
    if (!curVal)
      return failure();
    const auto &s = setSlice->slices[0];
    Value newVal;
    if (const auto *range = std::get_if<SliceRange>(&s)) {
      auto hi = convertExpr(*range->hi);
      auto lo = convertExpr(*range->lo);
      if (!hi || !lo)
        return failure();
      newVal = asl::SetSliceOp::create(builder, loc, curVal, hi, lo, rhs)
                   .getResult();
    } else if (const auto *len = std::get_if<SliceLength>(&s)) {
      auto lo = convertExpr(*len->start);
      auto width = convertExpr(*len->length);
      if (!lo || !width)
        return failure();
      newVal = asl::SetSliceWidthOp::create(builder, loc, curVal, lo, width, rhs)
                   .getResult();
    } else if (const auto *single = std::get_if<SliceSingle>(&s)) {
      auto idx = convertExpr(*single->index);
      if (!idx)
        return failure();
      newVal =
          asl::SetBitOp::create(builder, loc, curVal, idx, rhs).getResult();
    } else if (const auto *star = std::get_if<SliceStar>(&s)) {
      // Desugar [factor *: width] to [factor * width +: width].
      auto factor = convertExpr(*star->factor);
      auto width = convertExpr(*star->length);
      if (!factor || !width)
        return failure();
      auto lo =
          asl::MulIntOp::create(builder, loc, factor, width).getResult();
      newVal = asl::SetSliceWidthOp::create(builder, loc, curVal, lo, width, rhs)
                   .getResult();
    } else {
      emitError(loc) << "unsupported slice l-expression";
      return failure();
    }
    return convertAssign(*setSlice->lexpr, newVal);
  }

  if (const auto *setField = std::get_if<LESetField>(&lexpr.desc)) {
    // Read-modify-write: read current record, set field, write back.
    auto curVal = convertLExprToValue(*setField->lexpr);
    if (!curVal)
      return failure();
    auto newVal =
        asl::SetFieldOp::create(builder, loc, setField->field, curVal, rhs)
            .getResult();
    return convertAssign(*setField->lexpr, newVal);
  }

  if (const auto *setCol = std::get_if<LESetCollectionFields>(&lexpr.desc)) {
    // Collection field assignment: read global, set fields, write back.
    auto it = globalTypes.find(setCol->name);
    if (it == globalTypes.end()) {
      emitError(loc) << "unknown collection '" << setCol->name << "'";
      return failure();
    }
    auto recTy = mlir::dyn_cast<asl::RecordType>(it->second);
    if (!recTy) {
      emitError(loc) << "collection '" << setCol->name
                     << "' is not a record type";
      return failure();
    }
    Value record =
        asl::ReadGlobalOp::create(builder, loc, recTy, setCol->name)
            .getResult();
    if (setCol->fields.size() == 1) {
      record =
          asl::SetFieldOp::create(builder, loc, setCol->fields[0], record, rhs)
              .getResult();
    } else {
      // Multi-field assignment: split rhs bits across fields.
      // Fields are listed MSB-first; extract from LSB upward.
      unsigned offset = 0;
      for (int i = setCol->fields.size() - 1; i >= 0; i--) {
        mlir::Type fieldTy;
        for (const auto &fi : recTy.getFields()) {
          if (fi.name.getValue() == setCol->fields[i]) {
            fieldTy = fi.type;
            break;
          }
        }
        auto bitsTy = mlir::cast<IntegerType>(fieldTy);
        unsigned w = bitsTy.getWidth();
        auto lo = makeIntConst(offset);
        auto width = makeIntConst(w);
        auto part =
            asl::SliceWidthOp::create(builder, loc, bitsTy, rhs, lo, width)
                .getResult();
        record =
            asl::SetFieldOp::create(builder, loc, setCol->fields[i], record,
                                    part)
                .getResult();
        offset += w;
      }
    }
    asl::WriteGlobalOp::create(builder, loc, setCol->name, record);
    return success();
  }

  if (const auto *destr = std::get_if<LEDestructuring>(&lexpr.desc)) {
    auto tupTy = mlir::dyn_cast<asl::TupleType>(rhs.getType());
    if (!tupTy) {
      emitError(loc) << "destructuring assignment requires tuple value";
      return failure();
    }
    if (destr->lexprs.size() != tupTy.getTypes().size()) {
      emitError(loc) << "destructuring size mismatch";
      return failure();
    }
    for (size_t i = 0; i < destr->lexprs.size(); i++) {
      auto elem =
          asl::TupleGetOp::create(builder, loc, tupTy.getTypes()[i], rhs, i)
              .getResult();
      if (failed(convertAssign(*destr->lexprs[i], elem)))
        return failure();
    }
    return success();
  }

  // TODO: LESetEnumArray, LESetFields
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
  if (const auto *setField = std::get_if<LESetField>(&lexpr.desc)) {
    auto record = convertLExprToValue(*setField->lexpr);
    if (!record)
      return {};
    auto recTy = mlir::dyn_cast<asl::RecordType>(record.getType());
    if (!recTy) {
      emitError(loc) << "field access on non-record type in l-expression";
      return {};
    }
    for (const auto &fi : recTy.getFields()) {
      if (fi.name.getValue() == setField->field)
        return asl::GetFieldOp::create(builder, loc, fi.type, setField->field,
                                       record)
            .getResult();
    }
    emitError(loc) << "unknown field '" << setField->field << "'";
    return {};
  }

  if (const auto *setSlice = std::get_if<LESlice>(&lexpr.desc)) {
    return convertLExprToValue(*setSlice->lexpr);
  }

  if (const auto *setArr = std::get_if<LESetArray>(&lexpr.desc)) {
    auto arrVal = convertLExprToValue(*setArr->lexpr);
    if (!arrVal)
      return {};
    auto idx = convertExpr(*setArr->index);
    if (!idx)
      return {};
    auto arrTy = mlir::cast<asl::ArrayType>(arrVal.getType());
    return asl::ArrayGetOp::create(builder, loc, arrTy.getElementType(), arrVal,
                                   idx)
        .getResult();
  }

  emitError(loc) << "unsupported l-expression in read";
  return {};
}
