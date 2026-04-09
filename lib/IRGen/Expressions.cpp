//===- Expressions.cpp - ASL expression conversion --------------*- C++ -*-===//
//
// Converts ASL AST expressions to MLIR Values using ASL dialect ops.
//
//===----------------------------------------------------------------------===//

#include "IRGenInternals.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"

using namespace aslkit;
using namespace aslkit::ast;
using namespace mlir;

/// Try to determine the static upper-bound width needed to convert an
/// integer to a bitvector before slicing. Returns 0 if non-constant.
static unsigned getSliceStaticWidth(const Slice &s, Context &ctx) {
  if (const auto *range = std::get_if<SliceRange>(&s)) {
    auto hi = ctx.evalConstUInt(*range->hi, ctx.currentParams);
    if (hi)
      return *hi + 1;
  } else if (const auto *len = std::get_if<SliceLength>(&s)) {
    auto start = ctx.evalConstUInt(*len->start, ctx.currentParams);
    auto w = ctx.evalConstUInt(*len->length, ctx.currentParams);
    if (start && w)
      return *start + *w;
    if (w)
      return *w; // conservative: just the width
  } else if (std::holds_alternative<SliceSingle>(s)) {
    return 1;
  }
  return 0;
}

/// Compute the upper-bound width as a runtime !asl.int for
/// integer-to-bitvector conversion before slicing.
static Value getSliceDynWidth(const Slice &s, Context &ctx, Location loc) {
  if (const auto *range = std::get_if<SliceRange>(&s)) {
    auto hi = ctx.convertExpr(*range->hi);
    if (!hi)
      return {};
    return asl::AddIntOp::create(ctx.builder, loc, hi, ctx.makeIntConst(1))
        .getResult();
  }
  if (const auto *len = std::get_if<SliceLength>(&s)) {
    auto start = ctx.convertExpr(*len->start);
    auto w = ctx.convertExpr(*len->length);
    if (!start || !w)
      return {};
    return asl::AddIntOp::create(ctx.builder, loc, start, w).getResult();
  }
  if (std::holds_alternative<SliceSingle>(s))
    return ctx.makeIntConst(1);
  return {};
}

Value Context::makeIntConst(int64_t val) {
  auto intTy = IntegerType::get(mlirCtx, 64);
  auto attr = IntegerAttr::get(intTy, APInt(64, val, /*isSigned=*/true));
  return asl::IntConstantOp::create(builder, unknownLoc, attr).getResult();
}

Value Context::convertLiteral(const Literal &lit, Location loc) {
  if (const auto *i = std::get_if<LitInt>(&lit)) {
    APInt val;
    StringRef(i->value).getAsInteger(10, val);
    unsigned width = std::max(val.getBitWidth(), 64u);
    if (width > val.getBitWidth())
      val = val.zext(width);
    auto intTy = IntegerType::get(mlirCtx, width);
    auto attr = IntegerAttr::get(intTy, val);
    return asl::IntConstantOp::create(builder, loc, attr).getResult();
  }

  if (const auto *b = std::get_if<LitBool>(&lit)) {
    auto attr =
        IntegerAttr::get(IntegerType::get(mlirCtx, 1), b->value ? 1 : 0);
    return arith::ConstantOp::create(builder, loc, attr).getResult();
  }

  if (const auto *bv = std::get_if<LitBitVector>(&lit)) {
    StringRef s = bv->value;
    if (s.starts_with("'") && s.ends_with("'"))
      s = s.drop_front().drop_back();
    unsigned width = s.size();
    APInt val(width, s, 2);
    auto attr = IntegerAttr::get(IntegerType::get(mlirCtx, width), val);
    return arith::ConstantOp::create(builder, loc, attr).getResult();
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
    return asl::RealConstantOp::create(builder, loc, attr).getResult();
  }

  if (const auto *s = std::get_if<LitString>(&lit))
    return asl::StringConstantOp::create(builder, loc, s->value).getResult();

  if (const auto *l = std::get_if<LitLabel>(&lit)) {
    for (const auto &entry : enumLabels) {
      for (const auto &label : entry.second) {
        if (label == l->value) {
          auto ty = asl::EnumType::get(mlirCtx, entry.first());
          return asl::EnumConstantOp::create(builder, loc, ty, l->value)
              .getResult();
        }
      }
    }
    emitError(loc) << "unknown enum label '" << l->value << "'";
    return {};
  }

  return {};
}

Value Context::coerceBits(Value val, Type targetTy, Location loc) {
  Type valTy = val.getType();
  if (valTy == targetTy)
    return val;
  // DynBits -> static IntegerType: narrow with BitsFromDynOp.
  if (mlir::isa<asl::DynBitsType>(valTy) && mlir::isa<IntegerType>(targetTy))
    return asl::BitsFromDynOp::create(builder, loc, targetTy, val).getResult();
  // Static IntegerType -> DynBits: widen with BitsToDynOp.
  if (mlir::isa<IntegerType>(valTy) && mlir::isa<asl::DynBitsType>(targetTy))
    return asl::BitsToDynOp::create(builder, loc, targetTy, val).getResult();
  return val;
}

/// Helper to create a binary op and return its single result.
template <typename OpTy>
static Value createBinop(OpBuilder &builder, Location loc, Value lhs,
                         Value rhs) {
  return OpTy::create(builder, loc, lhs, rhs).getResult();
}

Value Context::convertBinop(BinOp op, Value lhs, Value rhs, Location loc) {
  Type ty = lhs.getType();

  // Integer operations.
  if (mlir::isa<asl::IntType>(ty)) {
    switch (op) {
    case BinOp::ADD:
      return createBinop<asl::AddIntOp>(builder, loc, lhs, rhs);
    case BinOp::SUB:
      return createBinop<asl::SubIntOp>(builder, loc, lhs, rhs);
    case BinOp::MUL:
      return createBinop<asl::MulIntOp>(builder, loc, lhs, rhs);
    case BinOp::DIV:
      return createBinop<asl::DivIntOp>(builder, loc, lhs, rhs);
    case BinOp::DIVRM:
      return createBinop<asl::FDivIntOp>(builder, loc, lhs, rhs);
    case BinOp::MOD:
      return createBinop<asl::FRemIntOp>(builder, loc, lhs, rhs);
    case BinOp::POW:
      return createBinop<asl::ExpIntOp>(builder, loc, lhs, rhs);
    case BinOp::SHL:
      return createBinop<asl::ShlIntOp>(builder, loc, lhs, rhs);
    case BinOp::SHR:
      return createBinop<asl::ShrIntOp>(builder, loc, lhs, rhs);
    case BinOp::EQ:
      return createBinop<asl::EqIntOp>(builder, loc, lhs, rhs);
    case BinOp::NE:
      return createBinop<asl::NeIntOp>(builder, loc, lhs, rhs);
    case BinOp::LT:
      return createBinop<asl::LtIntOp>(builder, loc, lhs, rhs);
    case BinOp::LE:
      return createBinop<asl::LeIntOp>(builder, loc, lhs, rhs);
    case BinOp::GT:
      return createBinop<asl::GtIntOp>(builder, loc, lhs, rhs);
    case BinOp::GE:
      return createBinop<asl::GeIntOp>(builder, loc, lhs, rhs);
    default:
      return {};
    }
  }

  // Bitvector operations (includes i1 for bit/bits(1) and !asl.bits.dyn).
  if (mlir::isa<IntegerType>(ty) || mlir::isa<asl::DynBitsType>(ty)) {
    Type rhsTy = rhs.getType();
    // Coerce mismatched static/dynamic bitvector types.
    auto dynTy = asl::DynBitsType::get(mlirCtx);
    if (mlir::isa<IntegerType>(ty) && mlir::isa<asl::DynBitsType>(rhsTy)) {
      lhs = asl::BitsToDynOp::create(builder, loc, dynTy, lhs).getResult();
      ty = dynTy;
    } else if (mlir::isa<asl::DynBitsType>(ty) && mlir::isa<IntegerType>(rhsTy)) {
      rhs = asl::BitsToDynOp::create(builder, loc, dynTy, rhs).getResult();
      rhsTy = dynTy;
    }
    switch (op) {
    case BinOp::ADD:
      if (mlir::isa<asl::IntType>(rhsTy))
        return asl::AddBitsIntOp::create(builder, loc, lhs, rhs).getResult();
      return createBinop<asl::AddBitsOp>(builder, loc, lhs, rhs);
    case BinOp::SUB:
      if (mlir::isa<asl::IntType>(rhsTy))
        return asl::SubBitsIntOp::create(builder, loc, lhs, rhs).getResult();
      return createBinop<asl::SubBitsOp>(builder, loc, lhs, rhs);
    case BinOp::AND:
      return createBinop<asl::AndBitsOp>(builder, loc, lhs, rhs);
    case BinOp::OR:
      return createBinop<asl::OrBitsOp>(builder, loc, lhs, rhs);
    case BinOp::XOR:
      return createBinop<asl::XorBitsOp>(builder, loc, lhs, rhs);
    case BinOp::EQ:
      return createBinop<asl::EqBitsOp>(builder, loc, lhs, rhs);
    case BinOp::NE:
      return createBinop<asl::NeBitsOp>(builder, loc, lhs, rhs);
    case BinOp::BEQ:
      return arith::CmpIOp::create(builder, loc, arith::CmpIPredicate::eq, lhs,
                                   rhs)
          .getResult();
    case BinOp::BV_CONCAT: {
      auto hiTy = mlir::dyn_cast<IntegerType>(lhs.getType());
      auto loTy = mlir::dyn_cast<IntegerType>(rhs.getType());
      Type resTy;
      if (hiTy && loTy)
        resTy = IntegerType::get(mlirCtx, hiTy.getWidth() + loTy.getWidth());
      else
        resTy = asl::DynBitsType::get(mlirCtx);
      return asl::ConcatOp::create(builder, loc, resTy, lhs, rhs).getResult();
    }
    default:
      return {};
    }
  }

  // Real operations.
  if (mlir::isa<asl::RealType>(ty)) {
    switch (op) {
    case BinOp::ADD:
      return createBinop<asl::AddRealOp>(builder, loc, lhs, rhs);
    case BinOp::SUB:
      return createBinop<asl::SubRealOp>(builder, loc, lhs, rhs);
    case BinOp::MUL:
      return createBinop<asl::MulRealOp>(builder, loc, lhs, rhs);
    case BinOp::RDIV:
      return createBinop<asl::DivRealOp>(builder, loc, lhs, rhs);
    case BinOp::POW:
      return asl::ExpRealOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::EQ:
      return createBinop<asl::EqRealOp>(builder, loc, lhs, rhs);
    case BinOp::NE:
      return createBinop<asl::NeRealOp>(builder, loc, lhs, rhs);
    case BinOp::LT:
      return createBinop<asl::LtRealOp>(builder, loc, lhs, rhs);
    case BinOp::LE:
      return createBinop<asl::LeRealOp>(builder, loc, lhs, rhs);
    case BinOp::GT:
      return createBinop<asl::GtRealOp>(builder, loc, lhs, rhs);
    case BinOp::GE:
      return createBinop<asl::GeRealOp>(builder, loc, lhs, rhs);
    default:
      return {};
    }
  }

  // Enum operations.
  if (mlir::isa<asl::EnumType>(ty)) {
    switch (op) {
    case BinOp::EQ:
      return createBinop<asl::EqEnumOp>(builder, loc, lhs, rhs);
    case BinOp::NE:
      return createBinop<asl::NeEnumOp>(builder, loc, lhs, rhs);
    default:
      return {};
    }
  }

  // String operations.
  if (mlir::isa<asl::StringType>(ty)) {
    switch (op) {
    case BinOp::EQ:
      return createBinop<asl::EqStringOp>(builder, loc, lhs, rhs);
    case BinOp::NE:
      return createBinop<asl::NeStringOp>(builder, loc, lhs, rhs);
    case BinOp::STR_CONCAT:
      return createBinop<asl::ConcatStringOp>(builder, loc, lhs, rhs);
    default:
      return {};
    }
  }

  return {};
}

Value Context::convertUnop(UnOp op, Value operand, Location loc) {
  Type ty = operand.getType();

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
    if (mlir::isa<IntegerType>(ty) || mlir::isa<asl::DynBitsType>(ty))
      return asl::NotBitsOp::create(builder, loc, operand).getResult();
    return {};
  }
  return {};
}

Value Context::convertPattern(const Expr &scrutinee,
                              const ast::Pattern &pattern) {
  Location loc = this->loc(pattern.posStart);
  auto &desc = pattern.desc;

  // PatAll: always matches.
  if (std::holds_alternative<PatAll>(desc)) {
    auto attr = IntegerAttr::get(IntegerType::get(mlirCtx, 1), 1);
    return arith::ConstantOp::create(builder, loc, attr).getResult();
  }

  // PatSingle: equality check.
  if (const auto *single = std::get_if<PatSingle>(&desc)) {
    auto lhs = convertExpr(scrutinee);
    auto rhs = convertExpr(*single->expr);
    if (!lhs || !rhs)
      return {};
    return convertBinop(BinOp::EQ, lhs, rhs, loc);
  }

  // PatMask: (scrutinee AND mask) == value.
  if (const auto *mask = std::get_if<PatMask>(&desc)) {
    auto lhs = convertExpr(scrutinee);
    if (!lhs)
      return {};
    StringRef s = mask->mask;
    if (s.starts_with("'") && s.ends_with("'"))
      s = s.drop_front().drop_back();
    unsigned width = s.size();
    APInt maskBits(width, 0);
    APInt valBits(width, 0);
    for (unsigned i = 0; i < width; i++) {
      char c = s[i]; // MSB first
      unsigned bitIdx = width - 1 - i;
      if (c == '1') {
        maskBits.setBit(bitIdx);
        valBits.setBit(bitIdx);
      } else if (c == '0') {
        maskBits.setBit(bitIdx);
      }
    }
    auto intTy = IntegerType::get(mlirCtx, width);
    auto maskConst = arith::ConstantOp::create(
        builder, loc, IntegerAttr::get(intTy, maskBits));
    auto valConst = arith::ConstantOp::create(
        builder, loc, IntegerAttr::get(intTy, valBits));
    Value maskVal = maskConst.getResult();
    Value valVal = valConst.getResult();
    // Coerce constants to dynamic bitvector if the scrutinee is dynamic.
    if (mlir::isa<asl::DynBitsType>(lhs.getType())) {
      auto dynTy = asl::DynBitsType::get(mlirCtx);
      maskVal = asl::BitsToDynOp::create(builder, loc, dynTy, maskVal).getResult();
      valVal = asl::BitsToDynOp::create(builder, loc, dynTy, valVal).getResult();
    }
    auto masked =
        asl::AndBitsOp::create(builder, loc, lhs, maskVal);
    return asl::EqBitsOp::create(builder, loc, masked.getResult(),
                                 valVal)
        .getResult();
  }

  // PatNot: negate the inner pattern.
  if (const auto *notPat = std::get_if<PatNot>(&desc)) {
    auto inner = convertPattern(scrutinee, *notPat->pattern);
    if (!inner)
      return {};
    auto trueVal = arith::ConstantOp::create(
        builder, loc, IntegerAttr::get(IntegerType::get(mlirCtx, 1), 1));
    return arith::XOrIOp::create(builder, loc, inner, trueVal.getResult())
        .getResult();
  }

  // PatAny: disjunction -- match if any sub-pattern matches.
  if (const auto *any = std::get_if<PatAny>(&desc)) {
    if (any->patterns.empty()) {
      auto attr = IntegerAttr::get(IntegerType::get(mlirCtx, 1), 0);
      return arith::ConstantOp::create(builder, loc, attr).getResult();
    }
    Value result = convertPattern(scrutinee, *any->patterns[0]);
    if (!result)
      return {};
    for (size_t i = 1; i < any->patterns.size(); i++) {
      auto next = convertPattern(scrutinee, *any->patterns[i]);
      if (!next)
        return {};
      result = arith::OrIOp::create(builder, loc, result, next).getResult();
    }
    return result;
  }

  // PatRange: lo <= scrutinee <= hi.
  if (const auto *range = std::get_if<PatRange>(&desc)) {
    auto scrut = convertExpr(scrutinee);
    auto lo = convertExpr(*range->lo);
    auto hi = convertExpr(*range->hi);
    if (!scrut || !lo || !hi)
      return {};
    auto geq = convertBinop(BinOp::GE, scrut, lo, loc);
    auto leq = convertBinop(BinOp::LE, scrut, hi, loc);
    if (!geq || !leq)
      return {};
    return arith::AndIOp::create(builder, loc, geq, leq).getResult();
  }

  // PatGeq: scrutinee >= expr.
  if (const auto *geq = std::get_if<PatGeq>(&desc)) {
    auto lhs = convertExpr(scrutinee);
    auto rhs = convertExpr(*geq->expr);
    if (!lhs || !rhs)
      return {};
    return convertBinop(BinOp::GE, lhs, rhs, loc);
  }

  // PatLeq: scrutinee <= expr.
  if (const auto *leq = std::get_if<PatLeq>(&desc)) {
    auto lhs = convertExpr(scrutinee);
    auto rhs = convertExpr(*leq->expr);
    if (!lhs || !rhs)
      return {};
    return convertBinop(BinOp::LE, lhs, rhs, loc);
  }

  // PatTuple: match each element of a tuple scrutinee.
  if (std::holds_alternative<PatTuple>(desc)) {
    emitError(loc) << "PatTuple not yet supported";
    return {};
  }

  emitError(loc) << "unsupported pattern";
  return {};
}

Value Context::convertShortCircuit(Value cond, const Expr &rhsExpr,
                                   bool thenIsConst, bool constVal,
                                   Location loc) {
  auto i1Ty = IntegerType::get(mlirCtx, 1);
  auto ifOp =
      scf::IfOp::create(builder, loc, TypeRange{i1Ty}, cond,
                         /*withElseRegion=*/true);

  auto emitConst = [&] {
    auto attr = IntegerAttr::get(i1Ty, constVal ? 1 : 0);
    return arith::ConstantOp::create(builder, loc, attr).getResult();
  };

  auto emitRHS = [&]() -> Value { return convertExpr(rhsExpr); };

  // Then region.
  builder.setInsertionPointToStart(&ifOp.getThenRegion().front());
  Value thenVal = thenIsConst ? emitConst() : emitRHS();
  if (!thenVal)
    return {};
  scf::YieldOp::create(builder, loc, ValueRange{thenVal});

  // Else region.
  builder.setInsertionPointToStart(&ifOp.getElseRegion().front());
  Value elseVal = thenIsConst ? emitRHS() : emitConst();
  if (!elseVal)
    return {};
  scf::YieldOp::create(builder, loc, ValueRange{elseVal});

  builder.setInsertionPointAfter(ifOp);
  return ifOp.getResult(0);
}

Value Context::tryConvertStdlibCall(const Call &call, Location loc) {
  if (!options.builtins)
    return {};

  // Helper: resolve a single type parameter to a concrete uint.
  auto getParam = [&](unsigned idx) -> std::optional<uint64_t> {
    if (idx >= call.params.size())
      return std::nullopt;
    return evalConstUInt(*call.params[idx], currentParams);
  };

  // Helper: convert the single argument.
  auto getArg = [&](unsigned idx) -> Value {
    if (idx >= call.args.size())
      return {};
    return convertExpr(*call.args[idx]);
  };

  StringRef name = call.name;

  // UInt{N}(x) → cvt_bits_uint
  if (name == "UInt") {
    Value x = getArg(0);
    if (!x) return {};
    return asl::CvtBitsUIntOp::create(builder, loc,
                                       asl::IntType::get(mlirCtx), x)
        .getResult();
  }

  // SInt{N}(x) → cvt_bits_sint
  if (name == "SInt") {
    Value x = getArg(0);
    if (!x) return {};
    return asl::CvtBitsSIntOp::create(builder, loc,
                                       asl::IntType::get(mlirCtx), x)
        .getResult();
  }

  // Zeros{N}() → const.bits 0 : bits<N>
  if (name == "Zeros") {
    auto N = getParam(0);
    if (!N) return {};
    auto attr = IntegerAttr::get(IntegerType::get(mlirCtx, *N),
                                 APInt(*N, 0));
    return arith::ConstantOp::create(builder, loc, attr).getResult();
  }

  // Ones{N}() → const.bits -1 : bits<N>
  if (name == "Ones") {
    auto N = getParam(0);
    if (!N) return {};
    auto attr = IntegerAttr::get(IntegerType::get(mlirCtx, *N),
                                 APInt::getAllOnes(*N));
    return arith::ConstantOp::create(builder, loc, attr).getResult();
  }

  // IsZero{N}(x) → eq_bits x, 0
  if (name == "IsZero") {
    Value x = getArg(0);
    if (!x) return {};
    auto intTy = mlir::dyn_cast<IntegerType>(x.getType());
    if (!intTy) return {};
    auto zeroAttr = IntegerAttr::get(
        IntegerType::get(mlirCtx, intTy.getWidth()),
        APInt(intTy.getWidth(), 0));
    auto zero = arith::ConstantOp::create(builder, loc, zeroAttr);
    return asl::EqBitsOp::create(builder, loc, x, zero).getResult();
  }

  if (name == "IsOnes") {
    Value x = getArg(0);
    if (!x) return {};
    auto intTy = mlir::dyn_cast<IntegerType>(x.getType());
    if (!intTy) return {};
    auto onesAttr = IntegerAttr::get(
        IntegerType::get(mlirCtx, intTy.getWidth()),
        APInt::getAllOnes(intTy.getWidth()));
    auto ones = arith::ConstantOp::create(builder, loc, onesAttr);
    return asl::EqBitsOp::create(builder, loc, x, ones).getResult();
  }

  // Len{N}(x) → const.int N
  if (name == "Len") {
    auto N = getParam(0);
    if (!N) return {};
    return makeIntConst(*N);
  }

  // ZeroExtend{N,M}(x) → zero_extend or truncate
  if (name == "ZeroExtend") {
    auto N = getParam(0);
    if (!N) return {};
    Value x = getArg(0);
    if (!x) return {};
    auto resTy = IntegerType::get(mlirCtx, *N);
    // If input is wider than output, truncate instead.
    if (auto inTy = mlir::dyn_cast<IntegerType>(x.getType()))
      if (inTy.getWidth() > *N)
        return asl::TruncateOp::create(builder, loc, resTy, x).getResult();
    return asl::ZeroExtendOp::create(builder, loc, resTy, x).getResult();
  }

  // SignExtend{N,M}(x) → sign_extend
  if (name == "SignExtend") {
    auto N = getParam(0);
    if (!N) return {};
    Value x = getArg(0);
    if (!x) return {};
    auto resTy = IntegerType::get(mlirCtx, *N);
    return asl::SignExtendOp::create(builder, loc, resTy, x).getResult();
  }

  // Replicate{N,M}(x) → replicate
  if (name == "Replicate") {
    auto N = getParam(0);
    if (!N) return {};
    Value x = getArg(0);
    if (!x) return {};
    auto resTy = IntegerType::get(mlirCtx, *N);
    Value count = makeIntConst(*N);
    return asl::ReplicateOp::create(builder, loc, resTy, x, count).getResult();
  }

  // ReplicateBit{N}(isZero) → replicate of 1-bit value
  if (name == "ReplicateBit") {
    auto N = getParam(0);
    if (!N) return {};
    Value isZero = getArg(0);
    if (!isZero) return {};
    // ReplicateBit(isZero) = if isZero then Zeros{N} else Ones{N}
    // For simplicity, emit as a conditional.
    // Actually, isZero is a bool. We can emit:
    //   bit = if isZero then 0 else 1; replicate(bit, N)
    auto bit1Ty = IntegerType::get(mlirCtx, 1);
    auto zeroAttr = IntegerAttr::get(IntegerType::get(mlirCtx, 1), 0);
    auto oneAttr = IntegerAttr::get(IntegerType::get(mlirCtx, 1), 1);
    auto zero = arith::ConstantOp::create(builder, loc, zeroAttr);
    auto one = arith::ConstantOp::create(builder, loc, oneAttr);
    // isZero is true when the bit should be zero.
    auto ifOp = scf::IfOp::create(builder, loc, TypeRange{bit1Ty}, isZero,
                                   /*withElseRegion=*/true);
    builder.setInsertionPointToStart(&ifOp.getThenRegion().front());
    scf::YieldOp::create(builder, loc, ValueRange{zero});
    builder.setInsertionPointToStart(&ifOp.getElseRegion().front());
    scf::YieldOp::create(builder, loc, ValueRange{one});
    builder.setInsertionPointAfter(ifOp);
    Value bit = ifOp.getResult(0);
    auto resTy = IntegerType::get(mlirCtx, *N);
    Value count = makeIntConst(*N);
    return asl::ReplicateOp::create(builder, loc, resTy, bit, count)
        .getResult();
  }

  // LSL{N}(x, shift) → lsl
  if (name == "LSL") {
    Value x = getArg(0);
    Value shift = getArg(1);
    if (!x || !shift) return {};
    return asl::LSLOp::create(builder, loc, x.getType(), x, shift).getResult();
  }

  // LSR{N}(x, shift) → lsr
  if (name == "LSR") {
    Value x = getArg(0);
    Value shift = getArg(1);
    if (!x || !shift) return {};
    return asl::LSROp::create(builder, loc, x.getType(), x, shift).getResult();
  }

  // ASR{N}(x, shift) → asr
  if (name == "ASR") {
    Value x = getArg(0);
    Value shift = getArg(1);
    if (!x || !shift) return {};
    return asl::ASROp::create(builder, loc, x.getType(), x, shift).getResult();
  }

  // ROR{N}(x, shift) → ror
  if (name == "ROR") {
    Value x = getArg(0);
    Value shift = getArg(1);
    if (!x || !shift) return {};
    return asl::ROROp::create(builder, loc, x.getType(), x, shift).getResult();
  }

  // Not a recognized stdlib builtin.
  return {};
}

Value Context::tryConvertStdlibCallDyn(const Call &call, Location loc) {
  if (!options.builtins)
    return {};

  // Helper: get a type parameter as a runtime !asl.int SSA value.
  auto getParamValue = [&](unsigned idx) -> Value {
    if (idx >= call.params.size())
      return {};
    return convertExpr(*call.params[idx]);
  };

  auto getArg = [&](unsigned idx) -> Value {
    if (idx >= call.args.size())
      return {};
    return convertExpr(*call.args[idx]);
  };

  StringRef name = call.name;

  // UInt/SInt are width-independent — already handled by static path.
  // LSL/LSR/ASR/ROR are width-independent — already handled by static path.

  // Zeros{N}() → zeros.dyn
  if (name == "Zeros") {
    Value w = getParamValue(0);
    if (!w) return {};
    return asl::ZerosDynOp::create(builder, loc, w).getResult();
  }

  // Ones{N}() → ones.dyn
  if (name == "Ones") {
    Value w = getParamValue(0);
    if (!w) return {};
    return asl::OnesDynOp::create(builder, loc, w).getResult();
  }

  // IsZero{N}(x) → cvt_bits_uint(x) == 0
  if (name == "IsZero") {
    Value x = getArg(0);
    if (!x) return {};
    auto uint = asl::CvtBitsUIntOp::create(builder, loc,
                                            asl::IntType::get(mlirCtx), x);
    auto zero = makeIntConst(0);
    return asl::EqIntOp::create(builder, loc, uint, zero).getResult();
  }

  // IsOnes{N}(x) → cvt_bits_uint(NOT(x)) == 0
  if (name == "IsOnes") {
    Value x = getArg(0);
    if (!x) return {};
    auto notX = asl::NotBitsOp::create(builder, loc, x);
    auto uint = asl::CvtBitsUIntOp::create(builder, loc,
                                            asl::IntType::get(mlirCtx), notX);
    auto zero = makeIntConst(0);
    return asl::EqIntOp::create(builder, loc, uint, zero).getResult();
  }

  // Len{N}(x) → bits.width for dyn, or param value
  if (name == "Len") {
    Value x = getArg(0);
    if (x && mlir::isa<asl::DynBitsType>(x.getType()))
      return asl::BitsWidthOp::create(builder, loc, x).getResult();
    Value w = getParamValue(0);
    if (!w) return {};
    return w;
  }

  // ZeroExtend{N,M}(x) → zero_extend.dyn
  if (name == "ZeroExtend") {
    Value x = getArg(0);
    Value w = getParamValue(0);
    if (!x || !w) return {};
    return asl::ZeroExtendDynOp::create(builder, loc, x, w).getResult();
  }

  // SignExtend{N,M}(x) → sign_extend.dyn
  if (name == "SignExtend") {
    Value x = getArg(0);
    Value w = getParamValue(0);
    if (!x || !w) return {};
    return asl::SignExtendDynOp::create(builder, loc, x, w).getResult();
  }

  // Replicate{N,M}(x) → replicate.dyn
  if (name == "Replicate") {
    Value x = getArg(0);
    Value w = getParamValue(0);
    if (!x || !w) return {};
    return asl::ReplicateDynOp::create(builder, loc, x, w).getResult();
  }

  // ReplicateBit{N}(isZero) → conditional bit + replicate.dyn
  if (name == "ReplicateBit") {
    Value isZero = getArg(0);
    if (!isZero) return {};
    auto bit1Ty = IntegerType::get(mlirCtx, 1);
    auto zeroAttr = IntegerAttr::get(IntegerType::get(mlirCtx, 1), 0);
    auto oneAttr = IntegerAttr::get(IntegerType::get(mlirCtx, 1), 1);
    auto zero = arith::ConstantOp::create(builder, loc, zeroAttr);
    auto one = arith::ConstantOp::create(builder, loc, oneAttr);
    auto ifOp = scf::IfOp::create(builder, loc, TypeRange{bit1Ty}, isZero,
                                   /*withElseRegion=*/true);
    builder.setInsertionPointToStart(&ifOp.getThenRegion().front());
    scf::YieldOp::create(builder, loc, ValueRange{zero});
    builder.setInsertionPointToStart(&ifOp.getElseRegion().front());
    scf::YieldOp::create(builder, loc, ValueRange{one});
    builder.setInsertionPointAfter(ifOp);
    Value bit = ifOp.getResult(0);
    Value w = getParamValue(0);
    if (!w) return {};
    return asl::ReplicateDynOp::create(builder, loc, bit, w).getResult();
  }

  return {};
}

Value Context::convertCall(const Call &call, Location loc) {
  // Try to lower stdlib builtins to IR ops directly.
  if (Value v = tryConvertStdlibCall(call, loc))
    return v;
  // Try dynamic stdlib fallback for runtime type parameters.
  if (Value v = tryConvertStdlibCallDyn(call, loc))
    return v;

  // Look up the function definition.
  auto it = funcTable.find(call.name);
  if (it == funcTable.end()) {
    emitError(loc) << "unknown function '" << call.name << "'";
    return {};
  }
  const Func *callee = it->second;

  // Build parameter bindings and mangled name. If any parameter can't be
  // resolved to a constant, emit a dynamic instance with runtime params.
  ParamBindings params;
  std::string mangledName = call.name;
  bool hasDynParams = false;
  for (size_t i = 0; i < call.params.size(); i++) {
    auto val = evalConstUInt(*call.params[i], currentParams);
    if (!val) {
      hasDynParams = true;
      break;
    }
    if (i < callee->parameters.size())
      params[callee->parameters[i].first] = APInt(64, *val);
    mangledName += "_" + std::to_string(*val);
  }

  SmallVector<Value> args;
  std::vector<std::string> dynParamNames;

  if (hasDynParams) {
    // Dynamic instance: all parameters become runtime !asl.int arguments.
    mangledName = call.name + "_dyn";
    params.clear();
    for (size_t i = 0; i < call.params.size(); i++) {
      auto paramVal = convertExpr(*call.params[i]);
      if (!paramVal)
        return {};
      args.push_back(paramVal);
      if (i < callee->parameters.size())
        dynParamNames.push_back(callee->parameters[i].first);
    }
  }

  // Ensure the callee function has been emitted (lazy compilation).
  StringRef lookupName =
      call.params.empty() ? StringRef(call.name) : StringRef(mangledName);
  if (!module.lookupSymbol<func::FuncOp>(lookupName)) {
    auto savedIP = builder.saveInsertionPoint();
    StringRef nameOverride =
        call.params.empty() ? StringRef{} : StringRef(mangledName);
    if (failed(convertFunc(*callee, loc, nameOverride, params, dynParamNames))) {
      builder.restoreInsertionPoint(savedIP);
      return {};
    }
    builder.restoreInsertionPoint(savedIP);
  }

  // Derive result types from the callee's return type.
  SmallVector<Type> resultTypes;
  asl::TupleType tupRetTy;
  if (callee->returnType) {
    auto retTy = convertType(**callee->returnType, params);
    if (!retTy)
      return {};
    if (auto tup = mlir::dyn_cast<asl::TupleType>(retTy)) {
      resultTypes.append(tup.getTypes().begin(), tup.getTypes().end());
      tupRetTy = tup;
    } else {
      resultTypes.push_back(retTy);
    }
  }

  // Convert arguments (dynamic param values already prepended above).
  for (const auto &arg : call.args) {
    auto val = convertExpr(*arg);
    if (!val)
      return {};
    args.push_back(val);
  }

  // Use the mangled name for parameterized calls, original name otherwise.
  StringRef calleeName =
      call.params.empty() ? StringRef(call.name) : StringRef(mangledName);

  // Coerce arguments to match the callee's parameter types (e.g. static
  // bitvector to !asl.bits.dyn).
  if (auto calleeFn = module.lookupSymbol<func::FuncOp>(calleeName)) {
    auto paramTypes = calleeFn.getArgumentTypes();
    for (size_t i = 0; i < args.size() && i < paramTypes.size(); i++)
      args[i] = coerceBits(args[i], paramTypes[i], loc);
  }

  auto callOp =
      func::CallOp::create(builder, loc, calleeName, resultTypes, args);

  if (callOp.getNumResults() == 0)
    return {};
  if (callOp.getNumResults() == 1)
    return callOp.getResult(0);
  // Pack multiple results into an asl.tuple.
  SmallVector<Value> results(callOp.getResults());
  return asl::TupleCreateOp::create(builder, loc, tupRetTy, results)
      .getResult();
}

// TODO: convertExprType does not cover all expression types. It currently
// handles: ELiteral, EVar, ECond, EBinop, EUnop, EATC, ECall, ESlice,
// EGetField, EGetArray, EPattern, EArbitrary.
// Missing: ETuple, EGetItem, ERecord, EGetFields, EGetCollectionFields,
// EGetEnumArray, EArray, EEnumArray.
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
      return IntegerType::get(mlirCtx, s.size());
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
    if (currentParams.count(var->name))
      return asl::IntType::get(mlirCtx);
    if (dynParamValues.count(var->name))
      return asl::IntType::get(mlirCtx);
    auto val = valueSymbols.lookup(var->name);
    if (val) {
      if (auto refTy = mlir::dyn_cast<asl::RefType>(val.getType()))
        return refTy.getElementType();
      return val.getType();
    }
    auto constIt = constGlobals.find(var->name);
    if (constIt != constGlobals.end())
      return convertExprType(*constIt->second);
    auto it = globalTypes.find(var->name);
    if (it != globalTypes.end())
      return it->second;
    return {};
  }
  if (const auto *condE = std::get_if<ECond>(&expr.desc)) {
    auto ty = convertExprType(*condE->thenE);
    if (ty)
      return ty;
    return convertExprType(*condE->elseE);
  }
  if (const auto *binop = std::get_if<EBinop>(&expr.desc)) {
    // Comparisons always return i1.
    switch (binop->op) {
    case BinOp::EQ:
    case BinOp::NE:
    case BinOp::LT:
    case BinOp::LE:
    case BinOp::GT:
    case BinOp::GE:
    case BinOp::BEQ:
      return IntegerType::get(mlirCtx, 1);
    case BinOp::BV_CONCAT: {
      auto lhsTy = convertExprType(*binop->lhs);
      auto rhsTy = convertExprType(*binop->rhs);
      auto lhsBits = mlir::dyn_cast_or_null<IntegerType>(lhsTy);
      auto rhsBits = mlir::dyn_cast_or_null<IntegerType>(rhsTy);
      if (lhsBits && rhsBits)
        return IntegerType::get(mlirCtx,
                                  lhsBits.getWidth() + rhsBits.getWidth());
      return asl::DynBitsType::get(mlirCtx);
    }
    default:
      return convertExprType(*binop->lhs);
    }
  }
  if (const auto *unop = std::get_if<EUnop>(&expr.desc))
    return convertExprType(*unop->expr);
  if (const auto *atc = std::get_if<EATC>(&expr.desc))
    return convertExprType(*atc->expr);
  if (const auto *getField = std::get_if<EGetField>(&expr.desc)) {
    auto recTy = convertExprType(*getField->expr);
    if (auto rec = mlir::dyn_cast_or_null<asl::RecordType>(recTy)) {
      for (const auto &fi : rec.getFields()) {
        if (fi.name.getValue() == getField->field)
          return fi.type;
      }
    }
    return {};
  }
  if (const auto *getArr = std::get_if<EGetArray>(&expr.desc)) {
    auto arrTy = convertExprType(*getArr->base);
    if (auto arr = mlir::dyn_cast_or_null<asl::ArrayType>(arrTy))
      return arr.getElementType();
    return {};
  }
  if (std::holds_alternative<EPattern>(expr.desc))
    return IntegerType::get(mlirCtx, 1);
  if (const auto *arb = std::get_if<EArbitrary>(&expr.desc))
    return convertType(*arb->ty, currentParams);
  if (const auto *call = std::get_if<ECall>(&expr.desc)) {
    auto it = funcTable.find(call->call.name);
    if (it != funcTable.end() && it->second->returnType) {
      ParamBindings params;
      const Func *callee = it->second;
      for (size_t i = 0;
           i < call->call.params.size() && i < callee->parameters.size(); i++) {
        auto val = evalConstUInt(*call->call.params[i], currentParams);
        if (val)
          params[callee->parameters[i].first] = APInt(64, *val);
      }
      return convertType(**callee->returnType, params);
    }
    return {};
  }
  if (const auto *slice = std::get_if<ESlice>(&expr.desc)) {
    if (slice->slices.size() == 1) {
      const auto &s = slice->slices[0];
      if (const auto *range = std::get_if<SliceRange>(&s)) {
        auto hi = evalConstUInt(*range->hi, currentParams);
        auto lo = evalConstUInt(*range->lo, currentParams);
        if (hi && lo)
          return IntegerType::get(mlirCtx, *hi - *lo + 1);
      } else if (const auto *len = std::get_if<SliceLength>(&s)) {
        auto w = evalConstUInt(*len->length, currentParams);
        if (w)
          return IntegerType::get(mlirCtx, *w);
      } else if (std::holds_alternative<SliceSingle>(s)) {
        return IntegerType::get(mlirCtx, 1);
      }
      return asl::DynBitsType::get(mlirCtx);
    }
    // Multi-slice: sum up all widths.
    unsigned totalWidth = 0;
    for (const auto &s : slice->slices) {
      if (const auto *range = std::get_if<SliceRange>(&s)) {
        auto hi = evalConstUInt(*range->hi, currentParams);
        auto lo = evalConstUInt(*range->lo, currentParams);
        if (hi && lo)
          totalWidth += *hi - *lo + 1;
        else
          return asl::DynBitsType::get(mlirCtx);
      } else if (const auto *len = std::get_if<SliceLength>(&s)) {
        auto w = evalConstUInt(*len->length, currentParams);
        if (w)
          totalWidth += *w;
        else
          return asl::DynBitsType::get(mlirCtx);
      } else if (std::holds_alternative<SliceSingle>(s)) {
        totalWidth += 1;
      } else {
        return asl::DynBitsType::get(mlirCtx);
      }
    }
    return IntegerType::get(mlirCtx, totalWidth);
  }
  return {};
}

Value Context::emitSlice(const ast::Slice &s, Value input, Location loc) {
  if (const auto *range = std::get_if<SliceRange>(&s)) {
    auto hi = convertExpr(*range->hi);
    auto lo = convertExpr(*range->lo);
    if (!hi || !lo)
      return {};
    auto hiVal = evalConstUInt(*range->hi, currentParams);
    auto loVal = evalConstUInt(*range->lo, currentParams);
    if (hiVal && loVal) {
      auto resTy = IntegerType::get(mlirCtx, *hiVal - *loVal + 1);
      return asl::SliceOp::create(builder, loc, resTy, input, hi, lo)
          .getResult();
    }
    // Dynamic: width = hi - lo + 1
    auto diff = asl::SubIntOp::create(builder, loc, hi, lo).getResult();
    auto width = asl::AddIntOp::create(builder, loc, diff, makeIntConst(1))
                     .getResult();
    return asl::SliceDynOp::create(builder, loc, input, lo, width).getResult();
  }
  if (const auto *len = std::get_if<SliceLength>(&s)) {
    auto lo = convertExpr(*len->start);
    auto width = convertExpr(*len->length);
    if (!lo || !width)
      return {};
    auto widthVal = evalConstUInt(*len->length, currentParams);
    if (widthVal) {
      auto resTy = IntegerType::get(mlirCtx, *widthVal);
      return asl::SliceWidthOp::create(builder, loc, resTy, input, lo, width)
          .getResult();
    }
    return asl::SliceDynOp::create(builder, loc, input, lo, width).getResult();
  }
  if (const auto *single = std::get_if<SliceSingle>(&s)) {
    auto idx = convertExpr(*single->index);
    if (!idx)
      return {};
    auto resTy = IntegerType::get(mlirCtx, 1);
    return asl::GetBitOp::create(builder, loc, resTy, input, idx).getResult();
  }
  if (const auto *star = std::get_if<SliceStar>(&s)) {
    auto factor = convertExpr(*star->factor);
    auto width = convertExpr(*star->length);
    if (!factor || !width)
      return {};
    auto widthVal = evalConstUInt(*star->length, currentParams);
    if (widthVal) {
      auto resTy = IntegerType::get(mlirCtx, *widthVal);
      return asl::SliceElemOp::create(builder, loc, resTy, input, factor, width)
          .getResult();
    }
    auto lo = asl::MulIntOp::create(builder, loc, factor, width).getResult();
    return asl::SliceDynOp::create(builder, loc, input, lo, width).getResult();
  }
  emitError(loc) << "unsupported slice kind";
  return {};
}

Value Context::convertExpr(const Expr &expr) {
  Location loc = this->loc(expr.posStart);

  if (const auto *lit = std::get_if<ELiteral>(&expr.desc))
    return convertLiteral(lit->value, loc);

  if (const auto *var = std::get_if<EVar>(&expr.desc)) {
    // Check type parameters first — they must shadow any outer-scope
    // variables with the same name during lazy compilation.
    auto paramIt = currentParams.find(var->name);
    if (paramIt != currentParams.end()) {
      APInt apVal = paramIt->second;
      unsigned width = std::max(apVal.getBitWidth(), 64u);
      if (width > apVal.getBitWidth())
        apVal = apVal.zext(width);
      auto intTy = IntegerType::get(mlirCtx, width);
      auto attr = IntegerAttr::get(intTy, apVal);
      return asl::IntConstantOp::create(builder, loc, attr).getResult();
    }
    // Check runtime type parameters (dynamic-width function).
    auto dynIt = dynParamValues.find(var->name);
    if (dynIt != dynParamValues.end())
      return dynIt->second;
    auto val = valueSymbols.lookup(var->name);
    if (val) {
      if (auto refTy = mlir::dyn_cast<asl::RefType>(val.getType()))
        return asl::ReadLocalOp::create(builder, loc, refTy.getElementType(),
                                        val)
            .getResult();
      return val;
    }
    // Check if it's a constant global (let).
    auto constIt = constGlobals.find(var->name);
    if (constIt != constGlobals.end())
      return convertExpr(*constIt->second);
    // Check if it's a global variable.
    auto it = globalTypes.find(var->name);
    if (it != globalTypes.end())
      return asl::ReadGlobalOp::create(builder, loc, it->second, var->name)
          .getResult();
    emitError(loc) << "unknown variable '" << var->name << "'";
    return {};
  }

  if (const auto *call = std::get_if<ECall>(&expr.desc))
    return convertCall(call->call, loc);

  if (const auto *slice = std::get_if<ESlice>(&expr.desc)) {
    auto input = convertExpr(*slice->expr);
    if (!input)
      return {};
    // If slicing an integer, convert to bitvector first.
    if (mlir::isa<asl::IntType>(input.getType())) {
      const auto &s0 = slice->slices[0];
      unsigned width = getSliceStaticWidth(s0, *this);
      if (width > 0) {
        auto bvTy = IntegerType::get(mlirCtx, width);
        input =
            asl::CvtIntBitsOp::create(builder, loc, bvTy, input).getResult();
      } else {
        Value dynWidth = getSliceDynWidth(s0, *this, loc);
        if (!dynWidth) {
          emitError(loc) << "cannot determine width for integer slice";
          return {};
        }
        input = asl::CvtIntBitsDynOp::create(builder, loc, input, dynWidth)
                    .getResult();
      }
    }
    if (slice->slices.size() == 1)
      return emitSlice(slice->slices[0], input, loc);

    // Multi-slice: extract each slice and concatenate (first is MSB).
    SmallVector<Value> parts;
    for (const auto &s : slice->slices) {
      Value part = emitSlice(s, input, loc);
      if (!part)
        return {};
      parts.push_back(part);
    }
    Value result = parts[0];
    for (size_t i = 1; i < parts.size(); i++) {
      auto lhsBits = mlir::dyn_cast<IntegerType>(result.getType());
      auto rhsBits = mlir::dyn_cast<IntegerType>(parts[i].getType());
      Type catTy;
      if (lhsBits && rhsBits)
        catTy = IntegerType::get(mlirCtx,
                                    lhsBits.getWidth() + rhsBits.getWidth());
      else
        catTy = asl::DynBitsType::get(mlirCtx);
      result =
          asl::ConcatOp::create(builder, loc, catTy, result, parts[i])
              .getResult();
    }
    return result;
  }

  if (const auto *unop = std::get_if<EUnop>(&expr.desc)) {
    auto operand = convertExpr(*unop->expr);
    if (!operand)
      return {};
    auto val = convertUnop(unop->op, operand, loc);
    if (!val)
      emitError(loc) << "unsupported unop";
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
      if (!lhs)
        return {};
      bool thenConst = (binop->op == BinOp::BOR);
      bool constVal = (binop->op != BinOp::BAND);
      return convertShortCircuit(lhs, *binop->rhs, thenConst, constVal, loc);
    }

    auto lhs = convertExpr(*binop->lhs);
    auto rhs = convertExpr(*binop->rhs);
    if (!lhs || !rhs)
      return {};
    auto val = convertBinop(binop->op, lhs, rhs, loc);
    if (!val)
      emitError(loc) << "unsupported binop";
    return val;
  }

  if (const auto *condE = std::get_if<ECond>(&expr.desc)) {
    auto condVal = convertExpr(*condE->cond);
    if (!condVal)
      return {};

    auto resTy = convertExprType(*condE->thenE);
    if (!resTy) {
      emitError(loc) << "could not determine conditional expression type";
      return {};
    }

    auto ifOp = scf::IfOp::create(builder, loc, TypeRange{resTy}, condVal,
                                   /*withElseRegion=*/true);

    builder.setInsertionPointToStart(&ifOp.getThenRegion().front());
    auto thenVal = convertExpr(*condE->thenE);
    if (!thenVal)
      return {};
    thenVal = coerceBits(thenVal, resTy, loc);
    scf::YieldOp::create(builder, loc, ValueRange{thenVal});

    builder.setInsertionPointToStart(&ifOp.getElseRegion().front());
    auto elseVal = convertExpr(*condE->elseE);
    if (!elseVal)
      return {};
    elseVal = coerceBits(elseVal, resTy, loc);
    scf::YieldOp::create(builder, loc, ValueRange{elseVal});

    builder.setInsertionPointAfter(ifOp);
    return ifOp.getResult(0);
  }

  if (const auto *getArr = std::get_if<EGetArray>(&expr.desc)) {
    auto base = convertExpr(*getArr->base);
    auto idx = convertExpr(*getArr->index);
    if (!base || !idx)
      return {};
    auto arrTy = mlir::cast<asl::ArrayType>(base.getType());
    return asl::ArrayGetOp::create(builder, loc, arrTy.getElementType(), base,
                                   idx)
        .getResult();
  }

  if (const auto *getEArr = std::get_if<EGetEnumArray>(&expr.desc)) {
    auto base = convertExpr(*getEArr->base);
    auto idx = convertExpr(*getEArr->index);
    if (!base || !idx)
      return {};
    auto arrTy = mlir::cast<asl::EnumArrayType>(base.getType());
    return asl::EnumArrayGetOp::create(builder, loc, arrTy.getElementType(),
                                       base, idx)
        .getResult();
  }

  if (const auto *pat = std::get_if<EPattern>(&expr.desc))
    return convertPattern(*pat->expr, *pat->pattern);

  if (const auto *arb = std::get_if<EArbitrary>(&expr.desc)) {
    auto ty = convertType(*arb->ty, currentParams);
    if (!ty)
      return {};
    return asl::ArbitraryOp::create(builder, loc, ty).getResult();
  }

  // Asserting type conversion (expr as ty). Integer constraints are erased
  // at the IR level, so this is currently a no-op.
  // TODO: emit runtime assertions for ATC constraint checks.
  if (const auto *atc = std::get_if<EATC>(&expr.desc))
    return convertExpr(*atc->expr);

  if (const auto *getField = std::get_if<EGetField>(&expr.desc)) {
    auto record = convertExpr(*getField->expr);
    if (!record)
      return {};
    auto recTy = mlir::dyn_cast<asl::RecordType>(record.getType());
    if (!recTy) {
      emitError(loc) << "field access on non-record type";
      return {};
    }
    // Find the field type.
    for (const auto &fi : recTy.getFields()) {
      if (fi.name.getValue() == getField->field)
        return asl::GetFieldOp::create(builder, loc, fi.type, getField->field,
                                       record)
            .getResult();
    }
    emitError(loc) << "unknown field '" << getField->field << "' in record '"
                   << recTy.getName() << "'";
    return {};
  }

  if (const auto *rec = std::get_if<ERecord>(&expr.desc)) {
    auto ty = convertType(*rec->ty, currentParams);
    if (!ty)
      return {};

    // Exception construction.
    if (auto excTy = mlir::dyn_cast<asl::ExceptionType>(ty)) {
      SmallVector<Value> fieldVals;
      for (const auto &fi : excTy.getFields()) {
        Value val;
        for (const auto &[name, expr] : rec->fields) {
          if (name == fi.name.getValue()) {
            val = convertExpr(*expr);
            break;
          }
        }
        if (!val) {
          emitError(loc) << "missing field '" << fi.name.getValue()
                         << "' in exception constructor";
          return {};
        }
        fieldVals.push_back(val);
      }
      return asl::ExceptionOp::create(builder, loc, excTy, excTy.getName(),
                                       fieldVals)
          .getResult();
    }

    auto recTy = mlir::dyn_cast<asl::RecordType>(ty);
    if (!recTy) {
      emitError(loc) << "ERecord type is not a record";
      return {};
    }
    // Build field values in the order defined by the record type.
    SmallVector<Value> fieldVals;
    for (const auto &fi : recTy.getFields()) {
      Value val;
      for (const auto &[name, expr] : rec->fields) {
        if (name == fi.name.getValue()) {
          val = convertExpr(*expr);
          break;
        }
      }
      if (!val) {
        emitError(loc) << "missing field '" << fi.name.getValue()
                       << "' in record constructor";
        return {};
      }
      fieldVals.push_back(val);
    }
    return asl::RecordCreateOp::create(builder, loc, recTy, recTy.getName(),
                                       fieldVals)
        .getResult();
  }

  if (const auto *getFields = std::get_if<EGetCollectionFields>(&expr.desc)) {
    // Collection fields are syntactic sugar: read the global, extract fields.
    auto it = globalTypes.find(getFields->name);
    if (it == globalTypes.end()) {
      emitError(loc) << "unknown collection '" << getFields->name << "'";
      return {};
    }
    auto recTy = mlir::dyn_cast<asl::RecordType>(it->second);
    if (!recTy) {
      emitError(loc) << "collection '" << getFields->name
                     << "' is not a record type";
      return {};
    }
    auto record =
        asl::ReadGlobalOp::create(builder, loc, recTy, getFields->name)
            .getResult();
    if (getFields->fields.size() == 1) {
      for (const auto &fi : recTy.getFields()) {
        if (fi.name.getValue() == getFields->fields[0])
          return asl::GetFieldOp::create(builder, loc, fi.type,
                                         getFields->fields[0], record)
              .getResult();
      }
      emitError(loc) << "unknown field '" << getFields->fields[0] << "'";
      return {};
    }
    // Multi-field access on a collection: concatenate bits fields.
    SmallVector<Value> parts;
    for (const auto &fname : getFields->fields) {
      mlir::Type fieldTy;
      for (const auto &fi : recTy.getFields()) {
        if (fi.name.getValue() == fname) {
          fieldTy = fi.type;
          break;
        }
      }
      if (!fieldTy) {
        emitError(loc) << "unknown field '" << fname << "'";
        return {};
      }
      parts.push_back(
          asl::GetFieldOp::create(builder, loc, fieldTy, fname, record)
              .getResult());
    }
    // Concatenate parts left-to-right (first field is MSB).
    Value result = parts[0];
    for (size_t i = 1; i < parts.size(); i++) {
      auto lhsTy = mlir::dyn_cast<IntegerType>(result.getType());
      auto rhsTy = mlir::dyn_cast<IntegerType>(parts[i].getType());
      Type catTy;
      if (lhsTy && rhsTy)
        catTy = IntegerType::get(mlirCtx, lhsTy.getWidth() + rhsTy.getWidth());
      else
        catTy = asl::DynBitsType::get(mlirCtx);
      result =
          asl::ConcatOp::create(builder, loc, catTy, result, parts[i])
              .getResult();
    }
    return result;
  }

  if (const auto *getFields = std::get_if<EGetFields>(&expr.desc)) {
    auto record = convertExpr(*getFields->expr);
    if (!record)
      return {};
    auto recTy = mlir::dyn_cast<asl::RecordType>(record.getType());
    if (!recTy) {
      emitError(loc) << "multi-field access on non-record type";
      return {};
    }
    SmallVector<Value> parts;
    for (const auto &fname : getFields->fields) {
      mlir::Type fieldTy;
      for (const auto &fi : recTy.getFields()) {
        if (fi.name.getValue() == fname) {
          fieldTy = fi.type;
          break;
        }
      }
      if (!fieldTy) {
        emitError(loc) << "unknown field '" << fname << "'";
        return {};
      }
      parts.push_back(
          asl::GetFieldOp::create(builder, loc, fieldTy, fname, record)
              .getResult());
    }
    Value result = parts[0];
    for (size_t i = 1; i < parts.size(); i++) {
      auto lhsTy = mlir::dyn_cast<IntegerType>(result.getType());
      auto rhsTy = mlir::dyn_cast<IntegerType>(parts[i].getType());
      Type catTy;
      if (lhsTy && rhsTy)
        catTy = IntegerType::get(mlirCtx, lhsTy.getWidth() + rhsTy.getWidth());
      else
        catTy = asl::DynBitsType::get(mlirCtx);
      result =
          asl::ConcatOp::create(builder, loc, catTy, result, parts[i])
              .getResult();
    }
    return result;
  }

  if (const auto *tup = std::get_if<ETuple>(&expr.desc)) {
    SmallVector<Value> elts;
    SmallVector<Type> eltTypes;
    for (const auto &e : tup->exprs) {
      auto val = convertExpr(*e);
      if (!val)
        return {};
      elts.push_back(val);
      eltTypes.push_back(val.getType());
    }
    auto tupTy = asl::TupleType::get(mlirCtx, eltTypes);
    return asl::TupleCreateOp::create(builder, loc, tupTy, elts).getResult();
  }

  if (const auto *item = std::get_if<EGetItem>(&expr.desc)) {
    auto tup = convertExpr(*item->expr);
    if (!tup)
      return {};
    auto tupTy = mlir::dyn_cast<asl::TupleType>(tup.getType());
    if (!tupTy) {
      emitError(loc) << "tuple element access on non-tuple type";
      return {};
    }
    if (item->index < 0 ||
        static_cast<size_t>(item->index) >= tupTy.getTypes().size()) {
      emitError(loc) << "tuple index " << item->index << " out of range";
      return {};
    }
    auto resultTy = tupTy.getTypes()[item->index];
    return asl::TupleGetOp::create(builder, loc, resultTy, tup, item->index)
        .getResult();
  }

  if (const auto *arr = std::get_if<EArray>(&expr.desc)) {
    auto length = convertExpr(*arr->length);
    auto value = convertExpr(*arr->value);
    if (!length || !value)
      return {};
    auto lenVal = evalConstUInt(*arr->length, currentParams);
    if (!lenVal) {
      emitError(loc) << "non-constant array length";
      return {};
    }
    auto arrTy = asl::ArrayType::get(mlirCtx, *lenVal, value.getType());
    return asl::ArrayCreateOp::create(builder, loc, arrTy, length, value)
        .getResult();
  }

  emitError(loc) << "unsupported expression";
  return {};
}

SmallVector<Value> Context::convertExprMulti(const Expr &expr) {
  auto val = convertExpr(expr);
  if (!val)
    return {};
  // If the expression produced a tuple, unpack it.
  if (auto tupTy = mlir::dyn_cast<asl::TupleType>(val.getType())) {
    SmallVector<Value> results;
    Location loc = this->loc(expr.posStart);
    for (size_t i = 0; i < tupTy.getTypes().size(); i++) {
      results.push_back(
          asl::TupleGetOp::create(builder, loc, tupTy.getTypes()[i], val, i)
              .getResult());
    }
    return results;
  }
  return {val};
}
