//===- Expressions.cpp - ASL expression conversion --------------*- C++ -*-===//
//
// Converts ASL AST expressions to MLIR Values using ASL dialect ops.
//
//===----------------------------------------------------------------------===//

#include "IRGenInternals.h"
#include "mlir/Dialect/Arith/IR/Arith.h"

using namespace aslkit;
using namespace aslkit::ast;
using namespace mlir;

Value Context::convertLiteral(const Literal &lit) {
  if (const auto *i = std::get_if<LitInt>(&lit)) {
    APInt val;
    StringRef(i->value).getAsInteger(10, val);
    unsigned width = std::max(val.getBitWidth(), 64u);
    if (width > val.getBitWidth())
      val = val.sext(width);
    auto intTy = IntegerType::get(mlirCtx, width);
    auto attr = IntegerAttr::get(intTy, val);
    return asl::IntConstantOp::create(builder, unknownLoc, attr).getResult();
  }

  if (const auto *b = std::get_if<LitBool>(&lit)) {
    auto attr = IntegerAttr::get(IntegerType::get(mlirCtx, 1), b->value ? 1 : 0);
    return arith::ConstantOp::create(builder, unknownLoc, attr).getResult();
  }

  if (const auto *bv = std::get_if<LitBitVector>(&lit)) {
    StringRef s = bv->value;
    if (s.starts_with("'") && s.ends_with("'"))
      s = s.drop_front().drop_back();
    unsigned width = s.size();
    APInt val(width, s, 2);
    auto ty = asl::BitsType::get(mlirCtx, width);
    auto attr = IntegerAttr::get(IntegerType::get(mlirCtx, width), val);
    return asl::BitsConstantOp::create(builder, unknownLoc, ty, attr)
        .getResult();
  }

  if (const auto *r = std::get_if<LitReal>(&lit)) {
    StringRef s = r->value;
    APInt num, den;
    auto [numStr, denStr] = s.split('/');
    numStr.getAsInteger(10, num);
    if (denStr.empty())
      den = APInt(64, 1);
    else
      denStr.getAsInteger(10, den);
    auto attr = asl::RationalAttr::getNormalized(mlirCtx, num, den);
    return asl::RealConstantOp::create(builder, unknownLoc, attr).getResult();
  }

  if (const auto *s = std::get_if<LitString>(&lit))
    return asl::StringConstantOp::create(builder, unknownLoc, s->value)
        .getResult();

  if (const auto *l = std::get_if<LitLabel>(&lit)) {
    for (const auto &entry : enumLabels) {
      for (const auto &label : entry.second) {
        if (label == l->value) {
          auto ty = asl::EnumType::get(mlirCtx, entry.first());
          return asl::EnumConstantOp::create(builder, unknownLoc, ty, l->value)
              .getResult();
        }
      }
    }
    emitError(unknownLoc) << "unknown enum label '" << l->value << "'";
    return {};
  }

  return {};
}

/// Helper to create a binary op and return its single result.
template <typename OpTy>
static Value createBinop(OpBuilder &builder, Location loc, Value lhs,
                         Value rhs) {
  return OpTy::create(builder, loc, lhs, rhs).getResult();
}

Value Context::convertBinop(BinOp op, Value lhs, Value rhs) {
  Type ty = lhs.getType();
  Location loc = unknownLoc;

  // Integer operations.
  if (mlir::isa<asl::IntType>(ty)) {
    switch (op) {
    case BinOp::ADD:  return createBinop<asl::AddIntOp>(builder, loc, lhs, rhs);
    case BinOp::SUB:  return createBinop<asl::SubIntOp>(builder, loc, lhs, rhs);
    case BinOp::MUL:  return createBinop<asl::MulIntOp>(builder, loc, lhs, rhs);
    case BinOp::DIV:  return createBinop<asl::DivIntOp>(builder, loc, lhs, rhs);
    case BinOp::DIVRM:return createBinop<asl::FDivIntOp>(builder, loc, lhs, rhs);
    case BinOp::MOD:  return createBinop<asl::FRemIntOp>(builder, loc, lhs, rhs);
    case BinOp::POW:  return createBinop<asl::ExpIntOp>(builder, loc, lhs, rhs);
    case BinOp::SHL:  return createBinop<asl::ShlIntOp>(builder, loc, lhs, rhs);
    case BinOp::SHR:  return createBinop<asl::ShrIntOp>(builder, loc, lhs, rhs);
    case BinOp::EQ:   return createBinop<asl::EqIntOp>(builder, loc, lhs, rhs);
    case BinOp::NE:   return createBinop<asl::NeIntOp>(builder, loc, lhs, rhs);
    case BinOp::LT:   return createBinop<asl::LtIntOp>(builder, loc, lhs, rhs);
    case BinOp::LE:   return createBinop<asl::LeIntOp>(builder, loc, lhs, rhs);
    case BinOp::GT:   return createBinop<asl::GtIntOp>(builder, loc, lhs, rhs);
    case BinOp::GE:   return createBinop<asl::GeIntOp>(builder, loc, lhs, rhs);
    default: return {};
    }
  }

  // Bitvector operations.
  if (mlir::isa<asl::BitsType>(ty)) {
    switch (op) {
    case BinOp::ADD:  return createBinop<asl::AddBitsOp>(builder, loc, lhs, rhs);
    case BinOp::SUB:  return createBinop<asl::SubBitsOp>(builder, loc, lhs, rhs);
    case BinOp::AND:  return createBinop<asl::AndBitsOp>(builder, loc, lhs, rhs);
    case BinOp::OR:   return createBinop<asl::OrBitsOp>(builder, loc, lhs, rhs);
    case BinOp::XOR:  return createBinop<asl::XorBitsOp>(builder, loc, lhs, rhs);
    case BinOp::EQ:   return createBinop<asl::EqBitsOp>(builder, loc, lhs, rhs);
    case BinOp::NE:   return createBinop<asl::NeBitsOp>(builder, loc, lhs, rhs);
    case BinOp::BV_CONCAT: {
      auto hiW = mlir::cast<asl::BitsType>(lhs.getType()).getWidth();
      auto loW = mlir::cast<asl::BitsType>(rhs.getType()).getWidth();
      auto resTy = asl::BitsType::get(mlirCtx, hiW + loW);
      return asl::ConcatOp::create(builder, loc, resTy, lhs, rhs).getResult();
    }
    default: return {};
    }
  }

  // Real operations.
  if (mlir::isa<asl::RealType>(ty)) {
    switch (op) {
    case BinOp::ADD:  return createBinop<asl::AddRealOp>(builder, loc, lhs, rhs);
    case BinOp::SUB:  return createBinop<asl::SubRealOp>(builder, loc, lhs, rhs);
    case BinOp::MUL:  return createBinop<asl::MulRealOp>(builder, loc, lhs, rhs);
    case BinOp::RDIV: return createBinop<asl::DivRealOp>(builder, loc, lhs, rhs);
    case BinOp::EQ:   return createBinop<asl::EqRealOp>(builder, loc, lhs, rhs);
    case BinOp::NE:   return createBinop<asl::NeRealOp>(builder, loc, lhs, rhs);
    case BinOp::LT:   return createBinop<asl::LtRealOp>(builder, loc, lhs, rhs);
    case BinOp::LE:   return createBinop<asl::LeRealOp>(builder, loc, lhs, rhs);
    case BinOp::GT:   return createBinop<asl::GtRealOp>(builder, loc, lhs, rhs);
    case BinOp::GE:   return createBinop<asl::GeRealOp>(builder, loc, lhs, rhs);
    default: return {};
    }
  }

  // Boolean operations (i1).
  if (ty.isInteger(1)) {
    switch (op) {
    case BinOp::EQ:
    case BinOp::BEQ:
      return arith::CmpIOp::create(builder, loc, arith::CmpIPredicate::eq,
                                   lhs, rhs).getResult();
    case BinOp::NE:
      return arith::CmpIOp::create(builder, loc, arith::CmpIPredicate::ne,
                                   lhs, rhs).getResult();
    // TODO: BAND, BOR, IMPL -> desugar to asl.if (short-circuit)
    default: return {};
    }
  }

  // Enum operations.
  if (mlir::isa<asl::EnumType>(ty)) {
    switch (op) {
    case BinOp::EQ: return createBinop<asl::EqEnumOp>(builder, loc, lhs, rhs);
    case BinOp::NE: return createBinop<asl::NeEnumOp>(builder, loc, lhs, rhs);
    default: return {};
    }
  }

  // String operations.
  if (mlir::isa<asl::StringType>(ty)) {
    switch (op) {
    case BinOp::EQ:         return createBinop<asl::EqStringOp>(builder, loc, lhs, rhs);
    case BinOp::NE:         return createBinop<asl::NeStringOp>(builder, loc, lhs, rhs);
    case BinOp::STR_CONCAT: return createBinop<asl::ConcatStringOp>(builder, loc, lhs, rhs);
    default: return {};
    }
  }

  return {};
}

Value Context::convertUnop(UnOp op, Value operand) {
  Type ty = operand.getType();
  Location loc = unknownLoc;

  switch (op) {
  case UnOp::BNOT: {
    // Boolean NOT: xor with true.
    auto trueVal = arith::ConstantOp::create(
        builder, loc, IntegerAttr::get(IntegerType::get(mlirCtx, 1), 1));
    return arith::XOrIOp::create(builder, loc, operand, trueVal).getResult();
  }
  case UnOp::NEG:
    if (mlir::isa<asl::IntType>(ty))
      return asl::NegIntOp::create(builder, loc, operand).getResult();
    if (mlir::isa<asl::RealType>(ty))
      return asl::NegRealOp::create(builder, loc, operand).getResult();
    return {};
  case UnOp::NOT:
    if (mlir::isa<asl::BitsType>(ty))
      return asl::NotBitsOp::create(builder, loc, operand).getResult();
    return {};
  }
  return {};
}

Value Context::convertShortCircuit(Value cond, const Expr &rhsExpr,
                                   bool thenIsConst, bool constVal) {
  auto i1Ty = IntegerType::get(mlirCtx, 1);

  OperationState state(unknownLoc, asl::IfOp::getOperationName());
  state.addOperands(cond);
  state.addTypes(i1Ty);
  state.addRegion()->emplaceBlock(); // then
  state.addRegion()->emplaceBlock(); // else
  auto ifOp = cast<asl::IfOp>(builder.create(state));

  auto emitConst = [&] {
    auto attr = IntegerAttr::get(i1Ty, constVal ? 1 : 0);
    return arith::ConstantOp::create(builder, unknownLoc, attr).getResult();
  };

  auto emitRHS = [&]() -> Value { return convertExpr(rhsExpr); };

  // Then region.
  builder.setInsertionPointToStart(&ifOp.getThenRegion().front());
  Value thenVal = thenIsConst ? emitConst() : emitRHS();
  if (!thenVal) return {};
  asl::YieldOp::create(builder, unknownLoc, ValueRange{thenVal});

  // Else region.
  builder.setInsertionPointToStart(&ifOp.getElseRegion().front());
  Value elseVal = thenIsConst ? emitRHS() : emitConst();
  if (!elseVal) return {};
  asl::YieldOp::create(builder, unknownLoc, ValueRange{elseVal});

  builder.setInsertionPointAfter(ifOp);
  return ifOp.getResult(0);
}

Value Context::convertCall(const Call &call) {
  // Look up the function definition.
  auto it = funcTable.find(call.name);
  if (it == funcTable.end()) {
    emitError(unknownLoc) << "unknown function '" << call.name << "'";
    return {};
  }
  const Func *callee = it->second;

  // Build parameter bindings and mangled name.
  ParamBindings params;
  std::string mangledName = call.name;
  for (size_t i = 0; i < call.params.size(); i++) {
    auto val = evalConstUInt(*call.params[i]);
    if (!val) {
      emitError(unknownLoc) << "non-constant type parameter in call to '"
                            << call.name << "'";
      return {};
    }
    if (i < callee->parameters.size())
      params[callee->parameters[i].first] = *val;
    mangledName += "_" + std::to_string(*val);
  }

  // For parameterized calls, instantiate the specialized function if needed.
  if (!call.params.empty()) {
    if (!module.lookupSymbol<asl::FuncOp>(mangledName)) {
      auto savedIP = builder.saveInsertionPoint();
      if (failed(convertFunc(*callee, mangledName, params))) {
        builder.restoreInsertionPoint(savedIP);
        return {};
      }
      builder.restoreInsertionPoint(savedIP);
    }
  }

  // Derive result types from the callee's return type.
  SmallVector<Type> resultTypes;
  if (callee->returnType) {
    auto retTy = convertType(**callee->returnType, params);
    if (!retTy)
      return {};
    if (auto tup = mlir::dyn_cast<TupleType>(retTy))
      resultTypes.append(tup.getTypes().begin(), tup.getTypes().end());
    else
      resultTypes.push_back(retTy);
  }

  // Convert arguments.
  SmallVector<Value> args;
  for (const auto &arg : call.args) {
    auto val = convertExpr(*arg);
    if (!val)
      return {};
    args.push_back(val);
  }

  // Use the mangled name for parameterized calls, original name otherwise.
  StringRef calleeName = call.params.empty() ? StringRef(call.name)
                                             : StringRef(mangledName);
  auto callOp = asl::CallOp::create(builder, unknownLoc,
                                     resultTypes, calleeName, args,
                                     /*arg_attrs=*/nullptr,
                                     /*res_attrs=*/nullptr);

  if (callOp.getNumResults() == 0)
    return {};
  if (callOp.getNumResults() == 1)
    return callOp.getResult(0);
  // TODO: handle multiple results (tuples)
  return callOp.getResult(0);
}

Type Context::convertExprType(const Expr &expr) {
  if (const auto *lit = std::get_if<ELiteral>(&expr.desc)) {
    if (std::holds_alternative<LitInt>(lit->value))
      return asl::IntType::get(mlirCtx);
    if (std::holds_alternative<LitBool>(lit->value))
      return IntegerType::get(mlirCtx, 1);
    if (const auto *bv = std::get_if<LitBitVector>(&lit->value)) {
      StringRef s = bv->value;
      if (s.starts_with("'") && s.ends_with("'"))
        s = s.drop_front().drop_back();
      return asl::BitsType::get(mlirCtx, s.size());
    }
    if (std::holds_alternative<LitReal>(lit->value))
      return asl::RealType::get(mlirCtx);
    if (std::holds_alternative<LitString>(lit->value))
      return asl::StringType::get(mlirCtx);
    if (const auto *l = std::get_if<LitLabel>(&lit->value)) {
      for (const auto &entry : enumLabels)
        for (const auto &label : entry.second)
          if (label == l->value)
            return asl::EnumType::get(mlirCtx, entry.first());
    }
    return {};
  }
  if (const auto *var = std::get_if<EVar>(&expr.desc)) {
    auto val = valueSymbols.lookup(var->name);
    return val ? val.getType() : Type();
  }
  if (const auto *condE = std::get_if<ECond>(&expr.desc))
    return convertExprType(*condE->thenE);
  if (const auto *binop = std::get_if<EBinop>(&expr.desc)) {
    // Comparisons always return i1.
    switch (binop->op) {
    case BinOp::EQ: case BinOp::NE: case BinOp::LT: case BinOp::LE:
    case BinOp::GT: case BinOp::GE: case BinOp::BEQ:
      return IntegerType::get(mlirCtx, 1);
    default:
      return convertExprType(*binop->lhs);
    }
  }
  if (const auto *call = std::get_if<ECall>(&expr.desc)) {
    auto it = funcTable.find(call->call.name);
    if (it != funcTable.end() && it->second->returnType) {
      ParamBindings params;
      const Func *callee = it->second;
      for (size_t i = 0; i < call->call.params.size() && i < callee->parameters.size(); i++) {
        auto val = evalConstUInt(*call->call.params[i]);
        if (val)
          params[callee->parameters[i].first] = *val;
      }
      return convertType(**callee->returnType, params);
    }
    return {};
  }
  if (const auto *slice = std::get_if<ESlice>(&expr.desc)) {
    if (slice->slices.size() == 1) {
      const auto &s = slice->slices[0];
      if (const auto *range = std::get_if<SliceRange>(&s)) {
        auto hi = evalConstUInt(*range->hi);
        auto lo = evalConstUInt(*range->lo);
        if (hi && lo) return asl::BitsType::get(mlirCtx, *hi - *lo + 1);
      }
      if (const auto *len = std::get_if<SliceLength>(&s)) {
        auto w = evalConstUInt(*len->length);
        if (w) return asl::BitsType::get(mlirCtx, *w);
      }
      if (std::holds_alternative<SliceSingle>(s))
        return asl::BitsType::get(mlirCtx, 1);
      if (const auto *star = std::get_if<SliceStar>(&s)) {
        auto w = evalConstUInt(*star->length);
        if (w) return asl::BitsType::get(mlirCtx, *w);
      }
    }
    return {};
  }
  return {};
}

Value Context::convertExpr(const Expr &expr) {
  if (const auto *lit = std::get_if<ELiteral>(&expr.desc))
    return convertLiteral(lit->value);

  if (const auto *var = std::get_if<EVar>(&expr.desc)) {
    auto val = valueSymbols.lookup(var->name);
    if (val) return val;
    // Check if it's a global variable.
    auto it = globalTypes.find(var->name);
    if (it != globalTypes.end())
      return asl::ReadGlobalOp::create(builder, unknownLoc, it->second,
                                        var->name).getResult();
    emitError(unknownLoc) << "unknown variable '" << var->name << "'";
    return {};
  }

  if (const auto *call = std::get_if<ECall>(&expr.desc))
    return convertCall(call->call);

  if (const auto *slice = std::get_if<ESlice>(&expr.desc)) {
    auto input = convertExpr(*slice->expr);
    if (!input)
      return {};
    if (slice->slices.size() == 1) {
      const auto &s = slice->slices[0];
      if (const auto *range = std::get_if<SliceRange>(&s)) {
        auto hi = convertExpr(*range->hi);
        auto lo = convertExpr(*range->lo);
        if (!hi || !lo) return {};
        auto hiVal = evalConstUInt(*range->hi);
        auto loVal = evalConstUInt(*range->lo);
        if (!hiVal || !loVal) {
          emitError(unknownLoc) << "non-constant slice range";
          return {};
        }
        auto resTy = asl::BitsType::get(mlirCtx, *hiVal - *loVal + 1);
        return asl::SliceOp::create(builder, unknownLoc, resTy, input, hi, lo)
            .getResult();
      }
      if (const auto *len = std::get_if<SliceLength>(&s)) {
        auto lo = convertExpr(*len->start);
        auto width = convertExpr(*len->length);
        if (!lo || !width) return {};
        auto widthVal = evalConstUInt(*len->length);
        if (!widthVal) {
          emitError(unknownLoc) << "non-constant slice width";
          return {};
        }
        auto resTy = asl::BitsType::get(mlirCtx, *widthVal);
        return asl::SliceWidthOp::create(builder, unknownLoc, resTy, input, lo, width)
            .getResult();
      }
      if (const auto *single = std::get_if<SliceSingle>(&s)) {
        auto idx = convertExpr(*single->index);
        if (!idx) return {};
        auto resTy = asl::BitsType::get(mlirCtx, 1);
        return asl::GetBitOp::create(builder, unknownLoc, resTy, input, idx)
            .getResult();
      }
      if (const auto *star = std::get_if<SliceStar>(&s)) {
        auto factor = convertExpr(*star->factor);
        auto width = convertExpr(*star->length);
        if (!factor || !width) return {};
        auto widthVal = evalConstUInt(*star->length);
        if (!widthVal) {
          emitError(unknownLoc) << "non-constant slice_elem width";
          return {};
        }
        auto resTy = asl::BitsType::get(mlirCtx, *widthVal);
        return asl::SliceElemOp::create(builder, unknownLoc, resTy, input, factor, width)
            .getResult();
      }
    }
    // TODO: multi-slice
    emitError(unknownLoc) << "unsupported slice expression";
    return {};
  }

  if (const auto *unop = std::get_if<EUnop>(&expr.desc)) {
    auto operand = convertExpr(*unop->expr);
    if (!operand) return {};
    auto val = convertUnop(unop->op, operand);
    if (!val)
      emitError(unknownLoc) << "unsupported unop";
    return val;
  }

  if (const auto *binop = std::get_if<EBinop>(&expr.desc)) {
    // Short-circuit boolean ops: desugar to asl.if.
    //   a && b   --> if a then b else FALSE
    //   a || b   --> if a then TRUE else b
    //   a ==> b  --> if a then b else TRUE
    if (binop->op == BinOp::BAND || binop->op == BinOp::BOR ||
        binop->op == BinOp::IMPL) {
      auto lhs = convertExpr(*binop->lhs);
      if (!lhs) return {};
      bool thenConst = (binop->op == BinOp::BOR);
      bool constVal = (binop->op != BinOp::BAND);
      return convertShortCircuit(lhs, *binop->rhs, thenConst, constVal);
    }

    auto lhs = convertExpr(*binop->lhs);
    auto rhs = convertExpr(*binop->rhs);
    if (!lhs || !rhs)
      return {};
    auto val = convertBinop(binop->op, lhs, rhs);
    if (!val)
      emitError(unknownLoc) << "unsupported binop";
    return val;
  }

  if (const auto *condE = std::get_if<ECond>(&expr.desc)) {
    auto condVal = convertExpr(*condE->cond);
    if (!condVal)
      return {};

    auto resTy = convertExprType(*condE->thenE);
    if (!resTy) {
      emitError(unknownLoc) << "could not determine conditional expression type";
      return {};
    }

    OperationState state(unknownLoc, asl::IfOp::getOperationName());
    state.addOperands(condVal);
    state.addTypes(resTy);
    auto *thenRegion = state.addRegion();
    thenRegion->emplaceBlock();
    auto *elseRegion = state.addRegion();
    elseRegion->emplaceBlock();
    auto ifOp = cast<asl::IfOp>(builder.create(state));

    builder.setInsertionPointToStart(&ifOp.getThenRegion().front());
    auto thenVal = convertExpr(*condE->thenE);
    if (!thenVal) return {};
    asl::YieldOp::create(builder, unknownLoc, ValueRange{thenVal});

    builder.setInsertionPointToStart(&ifOp.getElseRegion().front());
    auto elseVal = convertExpr(*condE->elseE);
    if (!elseVal) return {};
    asl::YieldOp::create(builder, unknownLoc, ValueRange{elseVal});

    builder.setInsertionPointAfter(ifOp);
    return ifOp.getResult(0);
  }

  if (const auto *getArr = std::get_if<EGetArray>(&expr.desc)) {
    auto base = convertExpr(*getArr->base);
    auto idx = convertExpr(*getArr->index);
    if (!base || !idx) return {};
    auto arrTy = mlir::cast<asl::ArrayType>(base.getType());
    return asl::ArrayGetOp::create(builder, unknownLoc, arrTy.getElementType(),
                                    base, idx).getResult();
  }

  if (const auto *getEArr = std::get_if<EGetEnumArray>(&expr.desc)) {
    auto base = convertExpr(*getEArr->base);
    auto idx = convertExpr(*getEArr->index);
    if (!base || !idx) return {};
    auto arrTy = mlir::cast<asl::EnumArrayType>(base.getType());
    return asl::EnumArrayGetOp::create(builder, unknownLoc,
                                        arrTy.getElementType(),
                                        base, idx).getResult();
  }

  // TODO: EGetField, ERecord, ETuple, EATC, EArbitrary, EPattern
  emitError(unknownLoc) << "unsupported expression";
  return {};
}
