#include "IRGenInternals.h"
#include "slkit/Dialect/AP/APAttributes.h"
#include "circt/Dialect/HW/HWTypes.h"
#include "mlir/Dialect/LLVMIR/LLVMDialect.h"
#include "mlir/Dialect/LLVMIR/LLVMTypes.h"

using namespace slkit;
using namespace slkit::ast;
using namespace mlir;

// Convert an !ap.int value to index type. If already index, return as-is.
static Value toIndex(OpBuilder &builder, Location loc, Value val) {
  if (val.getType().isIndex())
    return val;
  return ap::ToIndexOp::create(builder, loc, builder.getIndexType(), val);
}

// Convert a static iN value to !ap.bits. If already !ap.bits, return as-is.
static Value toAPBits(OpBuilder &builder, Location loc, Value val) {
  if (isa<ap::BitsType>(val.getType()))
    return val;
  return ap::BitsFromStaticOp::create(builder, loc,
      ap::BitsType::get(builder.getContext()), val);
}

// Emit a binary operation on two !ap.bits values.
static llvm::Expected<Value> emitAPBitsBinop(OpBuilder &builder, Location loc,
                                             BinOp op, Value lhs, Value rhs) {
  auto bitsTy = ap::BitsType::get(builder.getContext());
  switch (op) {
  case BinOp::ADD:
    return ap::BitsAddOp::create(builder, loc, bitsTy, lhs, rhs).getResult();
  case BinOp::SUB:
    return ap::BitsSubOp::create(builder, loc, bitsTy, lhs, rhs).getResult();
  case BinOp::MUL:
    return ap::BitsMulOp::create(builder, loc, bitsTy, lhs, rhs).getResult();
  case BinOp::AND:
    return ap::BitsAndOp::create(builder, loc, bitsTy, lhs, rhs).getResult();
  case BinOp::OR:
    return ap::BitsOrOp::create(builder, loc, bitsTy, lhs, rhs).getResult();
  case BinOp::XOR:
    return ap::BitsXorOp::create(builder, loc, bitsTy, lhs, rhs).getResult();
  case BinOp::BV_CONCAT:
    return ap::BitsConcatOp::create(builder, loc, bitsTy, ValueRange{lhs, rhs})
        .getResult();
  case BinOp::EQ:
    return ap::BitsICmpOp::create(builder, loc, builder.getI1Type(),
                                  ap::ICmpPredicate::EQ, lhs, rhs)
        .getResult();
  case BinOp::NE:
    return ap::BitsICmpOp::create(builder, loc, builder.getI1Type(),
                                  ap::ICmpPredicate::NE, lhs, rhs)
        .getResult();
  default:
    break;
  }
  return llvm::make_error<llvm::StringError>(
      "unsupported ap.bits binop", llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::evaluatePattern(const ast::Pattern &p,
                                              Value matchVal, Location loc) {
  return std::visit(
      [&](const auto &pd) -> llvm::Expected<Value> {
        using T = std::decay_t<decltype(pd)>;
        if constexpr (std::is_same_v<T, PatAll>) {
          return arith::ConstantOp::create(builder, loc, builder.getI1Type(),
                                         builder.getBoolAttr(true))
              .getResult();
        } else if constexpr (std::is_same_v<T, PatSingle>) {
          auto patValOrErr = convertExpr(*pd.expr);
          if (!patValOrErr) return patValOrErr.takeError();
          auto patVal = *patValOrErr;
          if (isa<ap::IntType>(matchVal.getType()))
            return ap::CmpIOp::create(builder, loc, builder.getI1Type(),
                                      ap::Predicate::EQ, matchVal, patVal)
                .getResult();
          if (isa<IntegerType>(matchVal.getType()))
            return circt::comb::ICmpOp::create(builder,
                    loc, circt::comb::ICmpPredicate::eq, matchVal, patVal)
                .getResult();
          return arith::CmpIOp::create(builder, loc, arith::CmpIPredicate::eq,
                                     matchVal, patVal)
              .getResult();
        } else if constexpr (std::is_same_v<T, PatMask>) {
          // Parse mask: '1' and '0' are fixed, 'x' and parens are don't-care.
          std::string maskBits, valueBits;
          for (char c : pd.mask) {
            if (c == '1') { maskBits += '1'; valueBits += '1'; }
            else if (c == '0') { maskBits += '1'; valueBits += '0'; }
            else if (c == 'x' || c == '(' || c == ')') {
              maskBits += '0'; valueBits += '0';
            }
          }
          unsigned w = maskBits.size();
          if (w == 0) w = 1;
          auto maskTy = builder.getIntegerType(w);
          auto maskVal = arith::ConstantOp::create(builder,
              loc, maskTy,
              builder.getIntegerAttr(maskTy, llvm::APInt(w, maskBits, 2)));
          auto expected = arith::ConstantOp::create(builder,
              loc, maskTy,
              builder.getIntegerAttr(maskTy, llvm::APInt(w, valueBits, 2)));
          auto masked = circt::comb::AndOp::create(builder, loc, matchVal,
                                                   maskVal);
          return circt::comb::ICmpOp::create(builder,
                  loc, circt::comb::ICmpPredicate::eq, masked, expected)
              .getResult();
        } else if constexpr (std::is_same_v<T, PatGeq>) {
          auto boundOrErr = convertExpr(*pd.expr);
          if (!boundOrErr) return boundOrErr.takeError();
          return ap::CmpIOp::create(builder, loc, builder.getI1Type(),
                                    ap::Predicate::GE, matchVal, *boundOrErr)
              .getResult();
        } else if constexpr (std::is_same_v<T, PatLeq>) {
          auto boundOrErr = convertExpr(*pd.expr);
          if (!boundOrErr) return boundOrErr.takeError();
          return ap::CmpIOp::create(builder, loc, builder.getI1Type(),
                                    ap::Predicate::LE, matchVal, *boundOrErr)
              .getResult();
        } else if constexpr (std::is_same_v<T, PatRange>) {
          auto loOrErr = convertExpr(*pd.lo);
          auto hiOrErr = convertExpr(*pd.hi);
          if (!loOrErr) return loOrErr.takeError();
          if (!hiOrErr) return hiOrErr.takeError();
          auto geq = ap::CmpIOp::create(builder, loc, builder.getI1Type(),
                                         ap::Predicate::GE, matchVal, *loOrErr);
          auto leq = ap::CmpIOp::create(builder, loc, builder.getI1Type(),
                                         ap::Predicate::LE, matchVal, *hiOrErr);
          return arith::AndIOp::create(builder, loc, geq, leq).getResult();
        } else if constexpr (std::is_same_v<T, PatAny>) {
          Value result;
          for (auto &sub : pd.patterns) {
            auto subOrErr = evaluatePattern(*sub, matchVal, loc);
            if (!subOrErr) return subOrErr.takeError();
            if (!result)
              result = *subOrErr;
            else
              result = arith::OrIOp::create(builder, loc, result, *subOrErr);
          }
          if (!result)
            return arith::ConstantOp::create(builder, loc, builder.getI1Type(),
                                           builder.getBoolAttr(false))
                .getResult();
          return result;
        } else if constexpr (std::is_same_v<T, PatNot>) {
          auto subOrErr = evaluatePattern(*pd.pattern, matchVal,
                                          loc);
          if (!subOrErr) return subOrErr.takeError();
          auto trueVal = arith::ConstantOp::create(builder,
              loc, builder.getI1Type(), builder.getBoolAttr(true));
          return arith::XOrIOp::create(builder, loc, *subOrErr, trueVal)
              .getResult();
        } else if constexpr (std::is_same_v<T, PatTuple>) {
          // Extract each element and match sub-patterns.
          Value result;
          for (unsigned i = 0; i < pd.patterns.size(); ++i) {
            auto elem = circt::hw::StructExtractOp::create(builder,
                loc, matchVal, std::to_string(i));
            auto subOrErr = evaluatePattern(*pd.patterns[i],
                                            elem, loc);
            if (!subOrErr) return subOrErr.takeError();
            if (!result)
              result = *subOrErr;
            else
              result = arith::AndIOp::create(builder, loc, result, *subOrErr);
          }
          return result;
        }
        return llvm::make_error<llvm::StringError>(
            "unsupported pattern kind", llvm::inconvertibleErrorCode());
      },
      p.desc);
}

llvm::Expected<Value> IRGen::convertExpr(const Expr &expr) {
  auto location = loc(expr.posStart, expr.posEnd);

  auto result = std::visit(
      [&](const auto &e) -> llvm::Expected<Value> {
        using T = std::decay_t<decltype(e)>;
        if constexpr (std::is_same_v<T, ELiteral>)
          return convertLiteral(e, location);
        else if constexpr (std::is_same_v<T, EVar>)
          return convertVar(e, location);
        else if constexpr (std::is_same_v<T, EBinop>)
          return convertBinop(e, location);
        else if constexpr (std::is_same_v<T, EUnop>)
          return convertUnop(e, location);
        else if constexpr (std::is_same_v<T, ECall>)
          return convertCall(e, location);
        else if constexpr (std::is_same_v<T, ESlice>)
          return convertSlice(e, location);
        else if constexpr (std::is_same_v<T, ECond>)
          return convertCond(e, location);
        else if constexpr (std::is_same_v<T, EATC>)
          return convertATC(e, location);
        else if constexpr (std::is_same_v<T, EGetField>)
          return convertGetField(e, location);
        else if constexpr (std::is_same_v<T, EGetFields>)
          return convertGetFields(e, location);
        else if constexpr (std::is_same_v<T, EGetArray>)
          return convertGetArray(e, location);
        else if constexpr (std::is_same_v<T, EGetEnumArray>)
          return convertGetEnumArray(e, location);
        else if constexpr (std::is_same_v<T, EGetItem>)
          return convertGetItem(e, location);
        else if constexpr (std::is_same_v<T, EGetCollectionFields>)
          return convertGetCollectionFields(e, location);
        else if constexpr (std::is_same_v<T, ERecord>)
          return convertRecord(e, location);
        else if constexpr (std::is_same_v<T, ETuple>)
          return convertTuple(e, location);
        else if constexpr (std::is_same_v<T, EArray>)
          return convertArray(e, location);
        else if constexpr (std::is_same_v<T, EEnumArray>)
          return convertEnumArray(e, location);
        else if constexpr (std::is_same_v<T, EArbitrary>)
          return convertArbitrary(e, location);
        else if constexpr (std::is_same_v<T, EPattern>)
          return convertPattern(e, location);
        else
          return llvm::make_error<llvm::StringError>(
              "unknown expression kind", llvm::inconvertibleErrorCode());
      },
      expr.desc);

  if (!result) {
    auto err = result.takeError();
    llvm::errs() << location << ": expr error: "
                 << toString(std::move(err)) << "\n";
    return llvm::make_error<llvm::StringError>(
        "expression conversion failed", llvm::inconvertibleErrorCode());
  }
  return result;
}

// Literals

llvm::Expected<Value> IRGen::convertLiteral(const ELiteral &lit, Location loc) {
  auto *ctx = builder.getContext();

  return std::visit(
      [&](const auto &l) -> llvm::Expected<Value> {
        using T = std::decay_t<decltype(l)>;
        if constexpr (std::is_same_v<T, LitBool>) {
          return arith::ConstantOp::create(builder, loc, builder.getI1Type(),
                                         builder.getBoolAttr(l.value))
              .getResult();
        } else if constexpr (std::is_same_v<T, LitInt>) {
          // Parse the integer string. Remove underscores first.
          std::string cleaned;
          for (char c : l.value)
            if (c != '_')
              cleaned += c;
          llvm::StringRef s = cleaned;
          unsigned radix = 10;
          if (s.starts_with("0x") || s.starts_with("0X")) {
            s = s.substr(2);
            radix = 16;
          }
          bool negative = false;
          if (s.starts_with("-")) {
            negative = true;
            s = s.substr(1);
          }
          // Compute the number of bits needed.
          unsigned numBits = std::max(
              64u, (unsigned)llvm::APInt::getBitsNeeded(s, radix));
          llvm::APInt val(numBits, s, radix);
          if (negative)
            val.negate();
          auto attr = IntegerAttr::get(IntegerType::get(ctx, numBits), val);
          return ap::ConstantOp::create(builder, loc, ap::IntType::get(ctx), attr)
              .getResult();
        } else if constexpr (std::is_same_v<T, LitReal>) {
          // Parse "num/den" format.
          llvm::StringRef s = l.value;
          auto slashPos = s.find('/');
          if (slashPos != llvm::StringRef::npos) {
            auto numStr = s.substr(0, slashPos).trim();
            auto denStr = s.substr(slashPos + 1).trim();
            unsigned numBits = std::max(
                64u, (unsigned)llvm::APInt::getBitsNeeded(numStr, 10));
            unsigned denBits = std::max(
                64u, (unsigned)llvm::APInt::getBitsNeeded(denStr, 10));
            llvm::APInt num(numBits, numStr, 10);
            llvm::APInt den(denBits, denStr, 10);
            auto rational = ap::makeRationalAttr(ctx, num, den);
            return ap::RConstantOp::create(builder, loc, ap::RealType::get(ctx), rational)
                .getResult();
          }
          // Decimal form: convert to rational.
          // For "X.Y", multiply to remove decimal point.
          auto dotPos = s.find('.');
          if (dotPos != llvm::StringRef::npos) {
            std::string intPart = s.substr(0, dotPos).str();
            std::string fracPart = s.substr(dotPos + 1).str();
            std::string combined = intPart + fracPart;
            unsigned fracDigits = fracPart.size();
            // denominator = 10^fracDigits
            llvm::APInt num(128, combined, 10);
            llvm::APInt den(128, 1);
            for (unsigned i = 0; i < fracDigits; ++i) {
              den *= llvm::APInt(128, 10);
            }
            auto rational = ap::makeRationalAttr(ctx, num, den);
            return ap::RConstantOp::create(builder, loc, ap::RealType::get(ctx), rational)
                .getResult();
          }
          // Integer-like real.
          unsigned numBits = std::max(
              64u, (unsigned)llvm::APInt::getBitsNeeded(s, 10));
          llvm::APInt num(numBits, s, 10);
          llvm::APInt den(1, 1);
          auto rational = ap::makeRationalAttr(ctx, num, den);
          return ap::RConstantOp::create(builder, loc, ap::RealType::get(ctx), rational)
              .getResult();
        } else if constexpr (std::is_same_v<T, LitBitVector>) {
          // Parse binary string (e.g., "0100") ignoring spaces.
          std::string bits;
          for (char c : l.value)
            if (c == '0' || c == '1')
              bits += c;
          unsigned width = bits.size();
          if (width == 0)
            width = 1;
          llvm::APInt val(width, bits, 2);
          auto ty = builder.getIntegerType(width);
          return arith::ConstantOp::create(builder, loc, ty,
                                         builder.getIntegerAttr(ty, val))
              .getResult();
        } else if constexpr (std::is_same_v<T, LitString>) {
          // Emit a global string constant and return a pointer to it.
          auto ptrTy = LLVM::LLVMPointerType::get(ctx);
          auto arrayTy = LLVM::LLVMArrayType::get(
              IntegerType::get(ctx, 8), l.value.size() + 1);

          // Create a unique global name.
          static unsigned strCounter = 0;
          std::string globalName = ".str." + std::to_string(strCounter++);

          // Save/restore insertion point to create the global at module scope.
          auto savedIP = builder.saveInsertionPoint();
          auto *module = builder.getBlock()
                             ->getParent()
                             ->getParentOfType<ModuleOp>()
                             .getOperation();
          builder.setInsertionPointToStart(
              &module->getRegion(0).front());
          auto global = LLVM::GlobalOp::create(builder, loc, arrayTy,
              /*isConstant=*/true, LLVM::Linkage::Internal,
              globalName, builder.getStringAttr(l.value + '\0'));
          builder.restoreInsertionPoint(savedIP);

          return LLVM::AddressOfOp::create(builder, loc, ptrTy,
                                           global.getSymName()).getResult();
        } else if constexpr (std::is_same_v<T, LitLabel>) {
          // Look up enum label.
          auto it = labelTable.find(l.value);
          if (it == labelTable.end())
            return llvm::make_error<llvm::StringError>(
                "unknown enum label '" + l.value + "'",
                llvm::inconvertibleErrorCode());
          auto &[enumName, idx] = it->second;
          auto tyIt = typeTable.find(enumName);
          if (tyIt == typeTable.end())
            return llvm::make_error<llvm::StringError>(
                "unknown enum type '" + enumName + "'",
                llvm::inconvertibleErrorCode());
          auto ty = tyIt->second;
          return arith::ConstantOp::create(builder, loc, ty,
                                         builder.getIntegerAttr(ty, idx))
              .getResult();
        }
        return llvm::make_error<llvm::StringError>(
            "unknown literal kind", llvm::inconvertibleErrorCode());
      },
      lit.value);
}

// Variable read

llvm::Expected<Value> IRGen::convertVar(const EVar &var, Location loc) {
  auto it = symbolTable.lookup(var.name);
  if (it) {
    // Check if it's a var.local ref or a direct SSA value (let).
    if (isa<slkit::var::RefType>(it.getType())) {
      auto refTy = cast<slkit::var::RefType>(it.getType());
      return slkit::var::LocalReadOp::create(builder, loc, refTy.getInner(), it)
          .getResult();
    }
    return it;
  }

  // Check globals.
  auto gIt = globalTypes.find(var.name);
  if (gIt != globalTypes.end()) {
    return slkit::var::GlobalReadOp::create(builder, 
            loc, gIt->second, builder.getStringAttr(var.name))
        .getResult();
  }

  return llvm::make_error<llvm::StringError>(
      "undefined variable '" + var.name + "'",
      llvm::inconvertibleErrorCode());
}

// Binary operators

llvm::Expected<Value> IRGen::convertBinop(const EBinop &binop, Location loc) {
  // Short-circuit boolean operators need special handling.
  if (binop.op == BinOp::BAND || binop.op == BinOp::BOR ||
      binop.op == BinOp::IMPL) {
    auto lhsOrErr = convertExpr(*binop.lhs);
    if (!lhsOrErr)
      return lhsOrErr.takeError();
    auto lhs = *lhsOrErr;

    if (lhs.getType() == builder.getI1Type()) {
      auto resultTy = builder.getI1Type();
      if (binop.op == BinOp::BAND) {
        // a && b: if a then b else false
        auto ifOp = scf::IfOp::create(builder, 
            loc, TypeRange{resultTy}, lhs, /*withElseRegion=*/true);
        builder.setInsertionPointToStart(
            &ifOp.getThenRegion().front());
        auto rhsOrErr = convertExpr(*binop.rhs);
        if (!rhsOrErr)
          return rhsOrErr.takeError();
        scf::YieldOp::create(builder, loc, ValueRange{*rhsOrErr});
        builder.setInsertionPointToStart(
            &ifOp.getElseRegion().front());
        auto falseVal = arith::ConstantOp::create(builder, 
            loc, resultTy, builder.getBoolAttr(false));
        scf::YieldOp::create(builder, loc, ValueRange{falseVal});
        builder.setInsertionPointAfter(ifOp);
        return ifOp.getResult(0);
      }
      if (binop.op == BinOp::BOR) {
        // a || b: if a then true else b
        auto ifOp = scf::IfOp::create(builder, 
            loc, TypeRange{resultTy}, lhs, /*withElseRegion=*/true);
        builder.setInsertionPointToStart(
            &ifOp.getThenRegion().front());
        auto trueVal = arith::ConstantOp::create(builder, 
            loc, resultTy, builder.getBoolAttr(true));
        scf::YieldOp::create(builder, loc, ValueRange{trueVal});
        builder.setInsertionPointToStart(
            &ifOp.getElseRegion().front());
        auto rhsOrErr = convertExpr(*binop.rhs);
        if (!rhsOrErr)
          return rhsOrErr.takeError();
        scf::YieldOp::create(builder, loc, ValueRange{*rhsOrErr});
        builder.setInsertionPointAfter(ifOp);
        return ifOp.getResult(0);
      }
      if (binop.op == BinOp::IMPL) {
        // a ==> b: if a then b else true
        auto ifOp = scf::IfOp::create(builder, 
            loc, TypeRange{resultTy}, lhs, /*withElseRegion=*/true);
        builder.setInsertionPointToStart(
            &ifOp.getThenRegion().front());
        auto rhsOrErr = convertExpr(*binop.rhs);
        if (!rhsOrErr)
          return rhsOrErr.takeError();
        scf::YieldOp::create(builder, loc, ValueRange{*rhsOrErr});
        builder.setInsertionPointToStart(
            &ifOp.getElseRegion().front());
        auto trueVal = arith::ConstantOp::create(builder, 
            loc, resultTy, builder.getBoolAttr(true));
        scf::YieldOp::create(builder, loc, ValueRange{trueVal});
        builder.setInsertionPointAfter(ifOp);
        return ifOp.getResult(0);
      }
    }
  }

  // Evaluate both sides.
  auto lhsOrErr = convertExpr(*binop.lhs);
  if (!lhsOrErr)
    return lhsOrErr.takeError();
  auto rhsOrErr = convertExpr(*binop.rhs);
  if (!rhsOrErr)
    return rhsOrErr.takeError();

  auto lhs = *lhsOrErr;
  auto rhs = *rhsOrErr;
  auto lhsTy = lhs.getType();
  auto rhsTy = rhs.getType();

  // AP integer operations.
  if (isa<ap::IntType>(lhsTy) && isa<ap::IntType>(rhsTy)) {
    switch (binop.op) {
    case BinOp::ADD:
      return ap::AddIOp::create(builder, loc, lhs.getType(), lhs, rhs).getResult();
    case BinOp::SUB:
      return ap::SubIOp::create(builder, loc, lhs.getType(), lhs, rhs).getResult();
    case BinOp::MUL:
      return ap::MulIOp::create(builder, loc, lhs.getType(), lhs, rhs).getResult();
    case BinOp::DIV:
      return ap::DivIOp::create(builder, loc, lhs.getType(), lhs, rhs).getResult();
    case BinOp::DIVRM:
      return ap::FloorDivIOp::create(builder, loc, lhs.getType(), lhs, rhs).getResult();
    case BinOp::MOD:
      return ap::ModIOp::create(builder, loc, lhs.getType(), lhs, rhs).getResult();
    case BinOp::POW:
      return ap::PowIOp::create(builder, loc, lhs.getType(), lhs, rhs).getResult();
    case BinOp::SHL:
      return ap::ShlIOp::create(builder, loc, lhs.getType(), lhs, rhs).getResult();
    case BinOp::SHR:
      return ap::ShrIOp::create(builder, loc, lhs.getType(), lhs, rhs).getResult();
    case BinOp::EQ:
      return ap::CmpIOp::create(builder, loc, builder.getI1Type(), ap::Predicate::EQ, lhs, rhs)
          .getResult();
    case BinOp::NE:
      return ap::CmpIOp::create(builder, loc, builder.getI1Type(), ap::Predicate::NE, lhs, rhs)
          .getResult();
    case BinOp::LT:
      return ap::CmpIOp::create(builder, loc, builder.getI1Type(), ap::Predicate::LT, lhs, rhs)
          .getResult();
    case BinOp::LE:
      return ap::CmpIOp::create(builder, loc, builder.getI1Type(), ap::Predicate::LE, lhs, rhs)
          .getResult();
    case BinOp::GT:
      return ap::CmpIOp::create(builder, loc, builder.getI1Type(), ap::Predicate::GT, lhs, rhs)
          .getResult();
    case BinOp::GE:
      return ap::CmpIOp::create(builder, loc, builder.getI1Type(), ap::Predicate::GE, lhs, rhs)
          .getResult();
    default:
      break;
    }
  }

  // AP real operations.
  if (isa<ap::RealType>(lhsTy) && isa<ap::RealType>(rhsTy)) {
    switch (binop.op) {
    case BinOp::ADD:
      return ap::AddROp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::SUB:
      return ap::SubROp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::MUL:
      return ap::MulROp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::RDIV:
      return ap::DivROp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::EQ:
      return ap::CmpROp::create(builder, loc, builder.getI1Type(), ap::Predicate::EQ, lhs, rhs)
          .getResult();
    case BinOp::NE:
      return ap::CmpROp::create(builder, loc, builder.getI1Type(), ap::Predicate::NE, lhs, rhs)
          .getResult();
    case BinOp::LT:
      return ap::CmpROp::create(builder, loc, builder.getI1Type(), ap::Predicate::LT, lhs, rhs)
          .getResult();
    case BinOp::LE:
      return ap::CmpROp::create(builder, loc, builder.getI1Type(), ap::Predicate::LE, lhs, rhs)
          .getResult();
    case BinOp::GT:
      return ap::CmpROp::create(builder, loc, builder.getI1Type(), ap::Predicate::GT, lhs, rhs)
          .getResult();
    case BinOp::GE:
      return ap::CmpROp::create(builder, loc, builder.getI1Type(), ap::Predicate::GE, lhs, rhs)
          .getResult();
    default:
      break;
    }
  }

  // Static bitvector (iN) operations.
  if (isa<IntegerType>(lhsTy) && isa<IntegerType>(rhsTy) &&
      lhsTy == rhsTy && !lhsTy.isInteger(1)) {
    switch (binop.op) {
    case BinOp::ADD:
      return circt::comb::AddOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::SUB:
      return circt::comb::SubOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::MUL:
      return circt::comb::MulOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::AND:
      return circt::comb::AndOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::OR:
      return circt::comb::OrOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::XOR:
      return circt::comb::XorOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::BV_CONCAT:
      return circt::comb::ConcatOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::EQ:
      return circt::comb::ICmpOp::create(builder, 
              loc, circt::comb::ICmpPredicate::eq, lhs, rhs)
          .getResult();
    case BinOp::NE:
      return circt::comb::ICmpOp::create(builder, 
              loc, circt::comb::ICmpPredicate::ne, lhs, rhs)
          .getResult();
    case BinOp::BIC: {
      // x BIC y = x AND (NOT y)
      auto allOnes = circt::hw::ConstantOp::create(builder,
          loc, llvm::APInt::getAllOnes(
                           cast<IntegerType>(lhsTy).getWidth()));
      auto notRhs =
          circt::comb::XorOp::create(builder, loc, rhs, allOnes);
      return circt::comb::AndOp::create(builder, loc, lhs, notRhs).getResult();
    }
    default:
      break;
    }
  }

  // Boolean operations (i1).
  if (lhsTy.isInteger(1) && rhsTy.isInteger(1)) {
    switch (binop.op) {
    case BinOp::BEQ:
    case BinOp::EQ:
      return arith::CmpIOp::create(builder, loc, arith::CmpIPredicate::eq, lhs, rhs)
          .getResult();
    case BinOp::NE:
      return arith::CmpIOp::create(builder, loc, arith::CmpIPredicate::ne, lhs, rhs)
          .getResult();
    default:
      break;
    }
  }

  // Mixed bits(N) + integer: convert integer to iN then do comb op.
  if (isa<IntegerType>(lhsTy) && isa<ap::IntType>(rhsTy) &&
      !lhsTy.isInteger(1)) {
    auto truncRhs = ap::TruncIOp::create(builder, loc, lhsTy, rhs);
    switch (binop.op) {
    case BinOp::ADD:
      return circt::comb::AddOp::create(builder, loc, lhs, truncRhs).getResult();
    case BinOp::SUB:
      return circt::comb::SubOp::create(builder, loc, lhs, truncRhs).getResult();
    default:
      break;
    }
  }
  if (isa<ap::IntType>(lhsTy) && isa<IntegerType>(rhsTy) &&
      !rhsTy.isInteger(1)) {
    auto truncLhs = ap::TruncIOp::create(builder, loc, rhsTy, lhs);
    switch (binop.op) {
    case BinOp::ADD:
      return circt::comb::AddOp::create(builder, loc, truncLhs, rhs).getResult();
    case BinOp::SUB:
      return circt::comb::SubOp::create(builder, loc, truncLhs, rhs).getResult();
    default:
      break;
    }
  }

  // Mixed integer * real or real * integer.
  if (isa<ap::IntType>(lhsTy) && isa<ap::RealType>(rhsTy)) {
    auto lhsReal = ap::IntToRealOp::create(builder, loc, ap::RealType::get(builder.getContext()), lhs);
    return ap::MulROp::create(builder, loc, lhsReal, rhs).getResult();
  }
  if (isa<ap::RealType>(lhsTy) && isa<ap::IntType>(rhsTy)) {
    auto rhsReal = ap::IntToRealOp::create(builder, loc, ap::RealType::get(builder.getContext()), rhs);
    return ap::MulROp::create(builder, loc, lhs, rhsReal).getResult();
  }

  // Real ^ integer (exponentiation).
  if (isa<ap::RealType>(lhsTy) && isa<ap::IntType>(rhsTy) &&
      binop.op == BinOp::POW) {
    return ap::PowROp::create(builder, loc, ap::RealType::get(builder.getContext()), lhs, rhs).getResult();
  }

  // AP bitvector operations.
  if (isa<ap::BitsType>(lhsTy) && isa<ap::BitsType>(rhsTy)) {
    auto result = emitAPBitsBinop(builder, loc, binop.op, lhs, rhs);
    if (result)
      return result;
    llvm::consumeError(result.takeError());
  }

  // Enum equality (both same iN from enum).
  if (isa<IntegerType>(lhsTy) && lhsTy == rhsTy) {
    if (binop.op == BinOp::EQ)
      return arith::CmpIOp::create(builder, loc, arith::CmpIPredicate::eq, lhs, rhs)
          .getResult();
    if (binop.op == BinOp::NE)
      return arith::CmpIOp::create(builder, loc, arith::CmpIPredicate::ne, lhs, rhs)
          .getResult();
  }

  // Bitvector concat with different widths.
  if (isa<IntegerType>(lhsTy) && isa<IntegerType>(rhsTy) &&
      binop.op == BinOp::BV_CONCAT) {
    return circt::comb::ConcatOp::create(builder, loc, lhs, rhs).getResult();
  }

  // Mixed ap.bits + ap.int: convert int to ap.bits using the bv's width.
  if (isa<ap::BitsType>(lhsTy) && isa<ap::IntType>(rhsTy)) {
    auto width = ap::BitsWidthOp::create(builder, loc, builder.getIndexType(), lhs);
    rhs = ap::BitsFromIntOp::create(builder, loc, ap::BitsType::get(builder.getContext()), rhs, width);
    rhsTy = rhs.getType();
  } else if (isa<ap::IntType>(lhsTy) && isa<ap::BitsType>(rhsTy)) {
    auto width = ap::BitsWidthOp::create(builder, loc, builder.getIndexType(), rhs);
    lhs = ap::BitsFromIntOp::create(builder, loc, ap::BitsType::get(builder.getContext()), lhs, width);
    lhsTy = lhs.getType();
  }

  // Mixed ap.bits + iN: prefer converting ap.bits down to iN (since ASL
  // bitvector ops require same-width operands, the ap.bits must be the same
  // width as the iN). Only fall back to converting iN up to ap.bits for
  // concat (which allows different widths).
  if (isa<ap::BitsType>(lhsTy) && isa<IntegerType>(rhsTy) &&
      !rhsTy.isInteger(1)) {
    if (binop.op == BinOp::BV_CONCAT) {
      rhs = toAPBits(builder, loc, rhs);
      rhsTy = rhs.getType();
    } else {
      lhs = ap::BitsToStaticOp::create(builder, loc, rhsTy, lhs);
      lhsTy = lhs.getType();
    }
  } else if (isa<IntegerType>(lhsTy) && isa<ap::BitsType>(rhsTy) &&
             !lhsTy.isInteger(1)) {
    if (binop.op == BinOp::BV_CONCAT) {
      lhs = toAPBits(builder, loc, lhs);
      lhsTy = lhs.getType();
    } else {
      rhs = ap::BitsToStaticOp::create(builder, loc, lhsTy, rhs);
      rhsTy = rhs.getType();
    }
  } else if (isa<ap::BitsType>(lhsTy) && isa<IntegerType>(rhsTy)) {
    rhs = toAPBits(builder, loc, rhs);
    rhsTy = rhs.getType();
  } else if (isa<IntegerType>(lhsTy) && isa<ap::BitsType>(rhsTy)) {
    lhs = toAPBits(builder, loc, lhs);
    lhsTy = lhs.getType();
  }

  // Retry with matched types after coercion.
  if (isa<IntegerType>(lhsTy) && lhsTy == rhsTy && !lhsTy.isInteger(1)) {
    switch (binop.op) {
    case BinOp::ADD:
      return circt::comb::AddOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::SUB:
      return circt::comb::SubOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::MUL:
      return circt::comb::MulOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::AND:
      return circt::comb::AndOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::OR:
      return circt::comb::OrOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::XOR:
      return circt::comb::XorOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::EQ:
      return circt::comb::ICmpOp::create(builder, loc,
              circt::comb::ICmpPredicate::eq, lhs, rhs).getResult();
    case BinOp::NE:
      return circt::comb::ICmpOp::create(builder, loc,
              circt::comb::ICmpPredicate::ne, lhs, rhs).getResult();
    default:
      break;
    }
  }

  // i1 AND/OR/XOR: use arith ops (comb doesn't support i1).
  if (lhsTy.isInteger(1) && rhsTy.isInteger(1)) {
    switch (binop.op) {
    case BinOp::AND:
      return arith::AndIOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::OR:
      return arith::OrIOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::XOR:
      return arith::XOrIOp::create(builder, loc, lhs, rhs).getResult();
    case BinOp::EQ:
      return arith::CmpIOp::create(builder, loc,
          arith::CmpIPredicate::eq, lhs, rhs).getResult();
    case BinOp::NE:
      return arith::CmpIOp::create(builder, loc,
          arith::CmpIPredicate::ne, lhs, rhs).getResult();
    default:
      break;
    }
  }

  if (isa<ap::BitsType>(lhsTy) && isa<ap::BitsType>(rhsTy)) {
    auto result = emitAPBitsBinop(builder, loc, binop.op, lhs, rhs);
    if (result)
      return result;
    llvm::consumeError(result.takeError());
  }

  return llvm::make_error<llvm::StringError>(
      "unsupported binop", llvm::inconvertibleErrorCode());
}

// Unary operators

llvm::Expected<Value> IRGen::convertUnop(const EUnop &unop, Location loc) {
  auto exprOrErr = convertExpr(*unop.expr);
  if (!exprOrErr)
    return exprOrErr.takeError();
  auto val = *exprOrErr;
  auto ty = val.getType();

  switch (unop.op) {
  case UnOp::BNOT: {
    // Boolean NOT: xor with true.
    auto trueVal = arith::ConstantOp::create(builder, 
        loc, builder.getI1Type(), builder.getBoolAttr(true));
    return arith::XOrIOp::create(builder, loc, val, trueVal).getResult();
  }
  case UnOp::NEG: {
    if (isa<ap::IntType>(ty))
      return ap::NegIOp::create(builder, loc, val.getType(), val).getResult();
    if (isa<ap::RealType>(ty))
      return ap::NegROp::create(builder, loc, val).getResult();
    return llvm::make_error<llvm::StringError>(
        "NEG on unsupported type", llvm::inconvertibleErrorCode());
  }
  case UnOp::NOT: {
    if (auto intTy = dyn_cast<IntegerType>(ty)) {
      auto allOnes = circt::hw::ConstantOp::create(builder,
          loc, llvm::APInt::getAllOnes(intTy.getWidth()));
      return circt::comb::XorOp::create(builder, loc, val, allOnes).getResult();
    }
    if (isa<ap::BitsType>(ty))
      return ap::BitsNotOp::create(builder, loc, val.getType(), val).getResult();
    return llvm::make_error<llvm::StringError>(
        "NOT on unsupported type", llvm::inconvertibleErrorCode());
  }
  }
  return llvm::make_error<llvm::StringError>(
      "unknown unop", llvm::inconvertibleErrorCode());
}

// Function calls

llvm::Expected<Value> IRGen::convertCall(const ECall &callExpr, Location loc) {
  auto &call = callExpr.call;

  // Intercept known builtins and emit dialect ops directly instead of
  // opaque func.call ops. This lets the optimization pipeline (APToComb,
  // APToArith) specialize them for static bit widths.
  if (call.name == "UInt" || call.name == "SInt") {
    if (call.args.size() != 1)
      return llvm::make_error<llvm::StringError>(
          call.name + " expects 1 argument",
          llvm::inconvertibleErrorCode());
    auto argOrErr = convertExpr(*call.args[0]);
    if (!argOrErr)
      return argOrErr.takeError();
    auto arg = *argOrErr;
    auto intTy = ap::IntType::get(builder.getContext());
    if (isa<ap::BitsType>(arg.getType())) {
      if (call.name == "UInt")
        return ap::BitsToUintOp::create(builder, loc, intTy, arg).getResult();
      return ap::BitsToSintOp::create(builder, loc, intTy, arg).getResult();
    }
    if (isa<IntegerType>(arg.getType())) {
      if (call.name == "UInt")
        return ap::ExtUIOp::create(builder, loc, intTy, arg).getResult();
      return ap::ExtSIOp::create(builder, loc, intTy, arg).getResult();
    }
    return llvm::make_error<llvm::StringError>(
        call.name + ": unsupported argument type",
        llvm::inconvertibleErrorCode());
  }

  auto sigIt = funcSignatures.find(call.name);
  if (sigIt == funcSignatures.end())
    return llvm::make_error<llvm::StringError>(
        "unknown function '" + call.name + "'",
        llvm::inconvertibleErrorCode());

  auto funcType = sigIt->second;

  // Build argument list: type params first, then value args.
  SmallVector<Value> args;

  for (auto &param : call.params) {
    auto pOrErr = convertExpr(*param);
    if (!pOrErr)
      return pOrErr.takeError();
    args.push_back(*pOrErr);
  }

  unsigned paramCount = call.params.size();
  for (unsigned i = 0; i < call.args.size(); ++i) {
    auto argOrErr = convertExpr(*call.args[i]);
    if (!argOrErr)
      return argOrErr.takeError();
    auto argVal = *argOrErr;
    unsigned formalIdx = paramCount + i;

    if (formalIdx < funcType.getNumInputs()) {
      auto expectedTy = funcType.getInput(formalIdx);
      argVal = coerceValue(argVal, expectedTy, loc);
    }
    args.push_back(argVal);
  }

  auto callOp = func::CallOp::create(builder, loc, call.name,
                                              funcType.getResults(), args);

  if (callOp.getNumResults() == 0)
    return llvm::make_error<llvm::StringError>(
        "call to procedure in expression context",
        llvm::inconvertibleErrorCode());

  auto result = callOp.getResult(0);

  // Insert ap.bits.to_static if we got !ap.bits but the context expects iN.
  // (This will be handled by the caller when they know the expected type.)
  return result;
}

// Slicing

llvm::Expected<Value> IRGen::convertSlice(const ESlice &slice, Location loc) {
  auto baseOrErr = convertExpr(*slice.expr);
  if (!baseOrErr)
    return baseOrErr.takeError();
  auto base = *baseOrErr;
  auto baseTy = base.getType();

  // Integer slicing: convert to ap.bits first.
  if (isa<ap::IntType>(baseTy)) {
    // Compute total width needed: max of all slice ranges.
    // For simplicity, evaluate each slice and use ap.bits.from_int + ap.bits.extract.
    auto bitsTy = ap::BitsType::get(builder.getContext());
    SmallVector<Value> parts;
    for (const auto &sl : slice.slices) {
      if (auto *len = std::get_if<SliceLength>(&sl)) {
        auto startOrErr = convertExpr(*len->start);
        auto lengthOrErr = convertExpr(*len->length);
        if (!startOrErr || !lengthOrErr) {
          if (!startOrErr) llvm::consumeError(startOrErr.takeError());
          if (!lengthOrErr) llvm::consumeError(lengthOrErr.takeError());
          return llvm::make_error<llvm::StringError>(
              "failed to evaluate integer slice",
              llvm::inconvertibleErrorCode());
        }
        auto startVal = *startOrErr;
        auto lengthVal = *lengthOrErr;
        auto lenIdx = toIndex(builder, loc, lengthVal);
        auto startIdx = toIndex(builder, loc, startVal);
        auto totalWidth = arith::AddIOp::create(builder, loc, startIdx, lenIdx);
        auto bv = ap::BitsFromIntOp::create(builder, loc, bitsTy, base, totalWidth);
        auto result = ap::BitsExtractOp::create(builder, loc, bitsTy, bv, startIdx, lenIdx);
        parts.push_back(result);
      } else if (auto *range = std::get_if<SliceRange>(&sl)) {
        auto hiOrErr = convertExpr(*range->hi);
        auto loOrErr = convertExpr(*range->lo);
        if (!hiOrErr || !loOrErr) {
          if (!hiOrErr) llvm::consumeError(hiOrErr.takeError());
          if (!loOrErr) llvm::consumeError(loOrErr.takeError());
          return llvm::make_error<llvm::StringError>(
              "failed to evaluate integer slice",
              llvm::inconvertibleErrorCode());
        }
        auto hiIdx = toIndex(builder, loc, *hiOrErr);
        auto loIdx = toIndex(builder, loc, *loOrErr);
        auto one = arith::ConstantIndexOp::create(builder, loc, 1);
        auto hiPlus1 = arith::AddIOp::create(builder, loc, hiIdx, one);
        auto width = arith::SubIOp::create(builder, loc, hiPlus1, loIdx);
        auto totalWidth = hiPlus1;
        auto bv = ap::BitsFromIntOp::create(builder, loc, bitsTy, base, totalWidth);
        auto result = ap::BitsExtractOp::create(builder, loc, bitsTy, bv, loIdx, width);
        parts.push_back(result);
      } else if (auto *single = std::get_if<SliceSingle>(&sl)) {
        auto idxOrErr = convertExpr(*single->index);
        if (!idxOrErr)
          return idxOrErr.takeError();
        auto idx = toIndex(builder, loc, *idxOrErr);
        auto one = arith::ConstantIndexOp::create(builder, loc, 1);
        auto totalWidth = arith::AddIOp::create(builder, loc, idx, one);
        auto bv = ap::BitsFromIntOp::create(builder, loc, bitsTy, base, totalWidth);
        auto result = ap::BitsExtractOp::create(builder, loc, bitsTy, bv, idx, one);
        parts.push_back(result);
      }
    }

    if (parts.size() == 1)
      return parts[0];
    // Concatenate MSB-first.
    return ap::BitsConcatOp::create(builder, loc, bitsTy, parts).getResult();
  }

  // Static bitvector slicing.
  if (auto intTy = dyn_cast<IntegerType>(baseTy)) {
    SmallVector<Value> parts;
    for (const auto &sl : slice.slices) {
      if (auto *single = std::get_if<SliceSingle>(&sl)) {
        auto idxOpt = tryEvalConstWidth(*single->index);
        if (idxOpt) {
          auto result = circt::comb::ExtractOp::create(builder, 
              loc, builder.getI1Type(), base, *idxOpt);
          parts.push_back(result);
        }
      } else if (auto *range = std::get_if<SliceRange>(&sl)) {
        auto hiOpt = tryEvalConstWidth(*range->hi);
        auto loOpt = tryEvalConstWidth(*range->lo);
        if (hiOpt && loOpt) {
          int w = *hiOpt - *loOpt + 1;
          auto result = circt::comb::ExtractOp::create(builder, 
              loc, builder.getIntegerType(w), base, *loOpt);
          parts.push_back(result);
        }
      } else if (auto *len = std::get_if<SliceLength>(&sl)) {
        auto startOpt = tryEvalConstWidth(*len->start);
        auto lenOpt = tryEvalConstWidth(*len->length);
        if (startOpt && lenOpt) {
          auto result = circt::comb::ExtractOp::create(builder, 
              loc, builder.getIntegerType(*lenOpt), base, *startOpt);
          parts.push_back(result);
        } else {
          // Dynamic slice on a static bitvector: convert to ap.bits, then extract.
          auto apBase = toAPBits(builder, loc, base);
          auto startOrErr = convertExpr(*len->start);
          auto lengthOrErr = convertExpr(*len->length);
          if (!startOrErr || !lengthOrErr) {
            if (!startOrErr) llvm::consumeError(startOrErr.takeError());
            if (!lengthOrErr) llvm::consumeError(lengthOrErr.takeError());
            return llvm::make_error<llvm::StringError>(
                "failed to evaluate slice", llvm::inconvertibleErrorCode());
          }
          auto startIdx = toIndex(builder, loc, *startOrErr);
          auto lenIdx = toIndex(builder, loc, *lengthOrErr);
          auto result =
              ap::BitsExtractOp::create(builder, loc, ap::BitsType::get(builder.getContext()), apBase, startIdx, lenIdx);
          parts.push_back(result);
        }
      }
    }
    if (parts.empty())
      return llvm::make_error<llvm::StringError>(
          "empty slice", llvm::inconvertibleErrorCode());
    if (parts.size() == 1)
      return parts[0];
    // Check if any part is ap.bits; if so, convert all to ap.bits and use ap.bits.concat.
    bool hasAPBits = false;
    for (auto &p : parts)
      if (isa<ap::BitsType>(p.getType())) { hasAPBits = true; break; }
    if (hasAPBits) {
      for (auto &p : parts)
        p = toAPBits(builder, loc, p);
      return ap::BitsConcatOp::create(builder, loc,
          ap::BitsType::get(builder.getContext()), parts).getResult();
    }
    return circt::comb::ConcatOp::create(builder, loc, parts).getResult();
  }

  // AP bitvector slicing.
  if (isa<ap::BitsType>(baseTy)) {
    auto *ctx = builder.getContext();
    auto bitsTy = ap::BitsType::get(ctx);
    SmallVector<Value> parts;
    for (const auto &sl : slice.slices) {
      if (auto *len = std::get_if<SliceLength>(&sl)) {
        auto startOrErr = convertExpr(*len->start);
        auto lengthOrErr = convertExpr(*len->length);
        if (!startOrErr || !lengthOrErr) {
          if (!startOrErr) llvm::consumeError(startOrErr.takeError());
          if (!lengthOrErr) llvm::consumeError(lengthOrErr.takeError());
          return llvm::make_error<llvm::StringError>(
              "failed to evaluate ap.bits slice", llvm::inconvertibleErrorCode());
        }
        auto startIdx = toIndex(builder, loc, *startOrErr);
        auto lenIdx = toIndex(builder, loc, *lengthOrErr);
        parts.push_back(
            ap::BitsExtractOp::create(builder, loc, bitsTy, base, startIdx, lenIdx));
      } else if (auto *single = std::get_if<SliceSingle>(&sl)) {
        auto idxOrErr = convertExpr(*single->index);
        if (!idxOrErr)
          return idxOrErr.takeError();
        auto idx = toIndex(builder, loc, *idxOrErr);
        auto one = arith::ConstantIndexOp::create(builder, loc, 1);
        parts.push_back(
            ap::BitsExtractOp::create(builder, loc, bitsTy, base, idx, one));
      } else if (auto *range = std::get_if<SliceRange>(&sl)) {
        auto hiOrErr = convertExpr(*range->hi);
        auto loOrErr = convertExpr(*range->lo);
        if (!hiOrErr || !loOrErr) {
          if (!hiOrErr) llvm::consumeError(hiOrErr.takeError());
          if (!loOrErr) llvm::consumeError(loOrErr.takeError());
          return llvm::make_error<llvm::StringError>(
              "failed to evaluate ap.bits slice range",
              llvm::inconvertibleErrorCode());
        }
        auto hi = toIndex(builder, loc, *hiOrErr);
        auto lo = toIndex(builder, loc, *loOrErr);
        auto one = arith::ConstantIndexOp::create(builder, loc, 1);
        auto hiPlus1 = arith::AddIOp::create(builder, loc, hi, one);
        auto width = arith::SubIOp::create(builder, loc, hiPlus1, lo);
        parts.push_back(
            ap::BitsExtractOp::create(builder, loc, bitsTy, base, lo, width));
      }
    }
    if (parts.empty())
      return llvm::make_error<llvm::StringError>(
          "empty ap.bits slice", llvm::inconvertibleErrorCode());
    if (parts.size() == 1)
      return parts[0];
    return ap::BitsConcatOp::create(builder, loc, bitsTy, parts).getResult();
  }

  return llvm::make_error<llvm::StringError>(
      "unsupported slice base type", llvm::inconvertibleErrorCode());
}

// Conditional expression

llvm::Expected<Value> IRGen::convertCond(const ECond &cond, Location loc) {
  auto condOrErr = convertExpr(*cond.cond);
  if (!condOrErr)
    return condOrErr.takeError();

  // We need the result type before creating scf.if. Evaluate the then-expr
  // in a temporary block, then splice those ops into the then region.
  auto savedIP = builder.saveInsertionPoint();
  auto *currentBlock = builder.getBlock();
  auto *parentRegion = currentBlock->getParent();
  auto *tmpBlock = builder.createBlock(parentRegion);

  auto thenOrErr = convertExpr(*cond.thenE);
  if (!thenOrErr) {
    tmpBlock->erase();
    builder.restoreInsertionPoint(savedIP);
    return thenOrErr.takeError();
  }
  auto resultTy = (*thenOrErr).getType();

  // Restore insertion point and create the scf.if with the known type.
  builder.restoreInsertionPoint(savedIP);
  auto ifOp = scf::IfOp::create(builder,
      loc, TypeRange{resultTy}, *condOrErr, /*withElseRegion=*/true);

  // Move ops from the temp block into the then region instead of re-evaluating.
  auto &thenBlock = ifOp.getThenRegion().front();
  thenBlock.getOperations().splice(thenBlock.end(),
                                   tmpBlock->getOperations());
  tmpBlock->erase();

  // Add yield to the then region.
  builder.setInsertionPointToEnd(&thenBlock);
  scf::YieldOp::create(builder, loc, ValueRange{*thenOrErr});

  // Else region.
  builder.setInsertionPointToStart(&ifOp.getElseRegion().front());
  auto elseOrErr = convertExpr(*cond.elseE);
  if (!elseOrErr)
    return elseOrErr.takeError();
  auto elseVal = coerceValue(*elseOrErr, resultTy, loc);
  scf::YieldOp::create(builder, loc, ValueRange{elseVal});

  builder.setInsertionPointAfter(ifOp);
  return ifOp.getResult(0);
}

// ATC (Asserted Type Conversion)

llvm::Expected<Value> IRGen::convertATC(const EATC &atc, Location loc) {
  auto exprOrErr = convertExpr(*atc.expr);
  if (!exprOrErr)
    return exprOrErr.takeError();
  auto val = *exprOrErr;

  auto tyOrErr = convertType(*atc.ty);
  if (!tyOrErr) {
    llvm::consumeError(tyOrErr.takeError());
    return val; // Pass through on type error.
  }

  auto targetTy = *tyOrErr;

  // If types already match, just return.
  if (val.getType() == targetTy)
    return val;

  // Static to AP bits conversion.
  if (isa<ap::BitsType>(targetTy) && isa<IntegerType>(val.getType()))
    return toAPBits(builder, loc, val);

  // AP bits to static conversion.
  if (isa<IntegerType>(targetTy) && isa<ap::BitsType>(val.getType()))
    return ap::BitsToStaticOp::create(builder, loc, targetTy, val).getResult();

  // For integer constraints, pass through (constraints are value-level).
  return val;
}

// Data access

llvm::Expected<Value> IRGen::convertGetField(const EGetField &gf,
                                             Location loc) {
  auto baseOrErr = convertExpr(*gf.expr);
  if (!baseOrErr)
    return baseOrErr.takeError();
  auto base = *baseOrErr;

  // Struct field access.
  if (auto structTy = dyn_cast<circt::hw::StructType>(base.getType())) {
    return circt::hw::StructExtractOp::create(builder, loc, base, gf.field)
        .getResult();
  }

  // Bitvector bitfield access.
  if (auto intTy = dyn_cast<IntegerType>(base.getType())) {
    // Look up bitfield in the table.
    for (auto &[typeName, fields] : bitfieldTable) {
      for (auto &[name, lo, width] : fields) {
        if (name == gf.field) {
          return circt::comb::ExtractOp::create(builder, 
                  loc, builder.getIntegerType(width), base, lo)
              .getResult();
        }
      }
    }
  }

  return llvm::make_error<llvm::StringError>(
      "get_field: unknown field '" + gf.field + "'",
      llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetFields(const EGetFields &gf,
                                              Location loc) {
  auto baseOrErr = convertExpr(*gf.expr);
  if (!baseOrErr)
    return baseOrErr.takeError();
  auto base = *baseOrErr;

  // Struct field access: extract named fields and concat.
  if (auto structTy = dyn_cast<circt::hw::StructType>(base.getType())) {
    SmallVector<Value> parts;
    for (const auto &field : gf.fields)
      parts.push_back(
          circt::hw::StructExtractOp::create(builder, loc, base, field));
    if (parts.size() == 1)
      return parts[0];
    bool hasAPBits = false;
    for (auto &p : parts)
      if (isa<ap::BitsType>(p.getType())) { hasAPBits = true; break; }
    if (hasAPBits) {
      for (auto &p : parts)
        p = toAPBits(builder, loc, p);
      return ap::BitsConcatOp::create(builder, loc,
          ap::BitsType::get(builder.getContext()), parts).getResult();
    }
    return circt::comb::ConcatOp::create(builder, loc, parts).getResult();
  }

  // Bitvector bitfield access: look up bitfield positions.
  SmallVector<Value> parts;
  for (const auto &field : gf.fields) {
    for (auto &[typeName, fields] : bitfieldTable) {
      for (auto &[name, lo, width] : fields) {
        if (name == field) {
          parts.push_back(circt::comb::ExtractOp::create(builder,
              loc, builder.getIntegerType(width), base, lo));
          break;
        }
      }
    }
  }

  if (parts.size() == 1)
    return parts[0];
  if (!parts.empty())
    return circt::comb::ConcatOp::create(builder, loc, parts).getResult();
  return llvm::make_error<llvm::StringError>(
      "get_fields: no matching fields", llvm::inconvertibleErrorCode());
}

llvm::Expected<Value> IRGen::convertGetArray(const EGetArray &ga,
                                             Location loc) {
  auto baseOrErr = convertExpr(*ga.base);
  auto idxOrErr = convertExpr(*ga.index);
  if (!baseOrErr) return baseOrErr.takeError();
  if (!idxOrErr) return idxOrErr.takeError();

  auto base = *baseOrErr;
  auto idx = *idxOrErr;

  // Convert integer index to the right width for hw.array_get.
  if (isa<ap::IntType>(idx.getType())) {
    auto arrayTy = cast<circt::hw::ArrayType>(base.getType());
    unsigned idxWidth = llvm::Log2_64_Ceil(arrayTy.getNumElements());
    if (idxWidth == 0) idxWidth = 1;
    idx = ap::TruncIOp::create(builder, loc, builder.getIntegerType(idxWidth),
                                       idx);
  }

  return circt::hw::ArrayGetOp::create(builder, loc, base, idx).getResult();
}

llvm::Expected<Value> IRGen::convertGetEnumArray(const EGetEnumArray &ga,
                                                 Location loc) {
  auto baseOrErr = convertExpr(*ga.base);
  auto idxOrErr = convertExpr(*ga.index);
  if (!baseOrErr) return baseOrErr.takeError();
  if (!idxOrErr) return idxOrErr.takeError();

  return circt::hw::ArrayGetOp::create(builder, loc, *baseOrErr, *idxOrErr)
      .getResult();
}

llvm::Expected<Value> IRGen::convertGetItem(const EGetItem &gi, Location loc) {
  auto baseOrErr = convertExpr(*gi.expr);
  if (!baseOrErr)
    return baseOrErr.takeError();
  return circt::hw::StructExtractOp::create(builder, loc, *baseOrErr,
                                          std::to_string(gi.index))
      .getResult();
}

llvm::Expected<Value>
IRGen::convertGetCollectionFields(const EGetCollectionFields &gcf,
                                  Location loc) {
  auto gIt = globalTypes.find(gcf.name);
  if (gIt == globalTypes.end())
    return llvm::make_error<llvm::StringError>(
        "unknown collection '" + gcf.name + "'",
        llvm::inconvertibleErrorCode());

  auto val = slkit::var::GlobalReadOp::create(builder, 
      loc, gIt->second, builder.getStringAttr(gcf.name));

  if (gcf.fields.size() == 1) {
    return circt::hw::StructExtractOp::create(builder, loc, val, gcf.fields[0])
        .getResult();
  }

  // Multiple fields: extract each and concat.
  SmallVector<Value> parts;
  for (const auto &field : gcf.fields)
    parts.push_back(
        circt::hw::StructExtractOp::create(builder, loc, val, field));

  // If any field is !ap.bits, convert all to !ap.bits and use ap.bits.concat.
  bool hasAPBits = false;
  for (auto &p : parts)
    if (isa<ap::BitsType>(p.getType())) { hasAPBits = true; break; }
  if (hasAPBits) {
    for (auto &p : parts)
      p = toAPBits(builder, loc, p);
    return ap::BitsConcatOp::create(builder, loc,
        ap::BitsType::get(builder.getContext()), parts).getResult();
  }
  return circt::comb::ConcatOp::create(builder, loc, parts).getResult();
}

// Constructors

llvm::Expected<Value> IRGen::convertRecord(const ERecord &rec, Location loc) {
  auto tyOrErr = convertType(*rec.ty);
  if (!tyOrErr)
    return tyOrErr.takeError();
  auto structTy = cast<circt::hw::StructType>(*tyOrErr);

  // Evaluate fields in the order of the struct type definition.
  SmallVector<Value> fieldVals;
  for (const auto &field : structTy.getElements()) {
    // Find the matching field in the record expression.
    Value val;
    for (const auto &[name, expr] : rec.fields) {
      if (name == field.name.getValue()) {
        auto valOrErr = convertExpr(*expr);
        if (!valOrErr)
          return valOrErr.takeError();
        val = *valOrErr;
        break;
      }
    }
    if (!val)
      val = emitBaseValue(field.type, loc);
    val = coerceValue(val, field.type, loc);
    fieldVals.push_back(val);
  }

  return circt::hw::StructCreateOp::create(builder, loc, structTy, fieldVals)
      .getResult();
}

llvm::Expected<Value> IRGen::convertTuple(const ETuple &tup, Location loc) {
  SmallVector<Value> elems;
  SmallVector<circt::hw::StructType::FieldInfo> fields;

  for (unsigned i = 0; i < tup.exprs.size(); ++i) {
    auto valOrErr = convertExpr(*tup.exprs[i]);
    if (!valOrErr)
      return valOrErr.takeError();
    elems.push_back(*valOrErr);
    fields.push_back(
        {StringAttr::get(builder.getContext(), std::to_string(i)),
         (*valOrErr).getType()});
  }

  auto structTy = circt::hw::StructType::get(builder.getContext(), fields);
  return circt::hw::StructCreateOp::create(builder, loc, structTy, elems)
      .getResult();
}

llvm::Expected<Value> IRGen::convertArray(const EArray &arr, Location loc) {
  auto lenOpt = tryEvalConstWidth(*arr.length);
  if (!lenOpt)
    return llvm::make_error<llvm::StringError>(
        "non-constant array length", llvm::inconvertibleErrorCode());

  auto valOrErr = convertExpr(*arr.value);
  if (!valOrErr)
    return valOrErr.takeError();

  SmallVector<Value> elems(*lenOpt, *valOrErr);
  return circt::hw::ArrayCreateOp::create(builder, loc, elems).getResult();
}

llvm::Expected<Value> IRGen::convertEnumArray(const EEnumArray &ea,
                                              Location loc) {
  auto valOrErr = convertExpr(*ea.value);
  if (!valOrErr)
    return valOrErr.takeError();

  size_t count = ea.labels.size();
  SmallVector<Value> elems(count, *valOrErr);
  return circt::hw::ArrayCreateOp::create(builder, loc, elems).getResult();
}

// Arbitrary

llvm::Expected<Value> IRGen::convertArbitrary(const EArbitrary &arb,
                                              Location loc) {
  auto tyOrErr = convertType(*arb.ty);
  if (!tyOrErr)
    return tyOrErr.takeError();
  auto ty = *tyOrErr;

  if (isa<ap::IntType>(ty))
    return ap::ArbitraryOp::create(builder, loc, ty).getResult();
  if (isa<ap::RealType>(ty))
    return ap::RArbitraryOp::create(builder, loc, ty).getResult();
  // For boolean and static bitvectors, just return zero.
  if (isa<IntegerType>(ty))
    return arith::ConstantOp::create(builder, loc, ty, builder.getIntegerAttr(ty, 0))
        .getResult();
  if (isa<ap::BitsType>(ty)) {
    // Need the width. Try to get it from the TBits width expression.
    if (auto *bits = std::get_if<TBits>(&arb.ty->desc)) {
      auto widthOrErr = convertExpr(*bits->width);
      if (widthOrErr) {
        auto widthIdx = toIndex(builder, loc, *widthOrErr);
        return ap::BitsArbitraryOp::create(builder, loc, ty, widthIdx).getResult();
      }
      llvm::consumeError(widthOrErr.takeError());
    }
    auto zero = arith::ConstantIndexOp::create(builder, loc, 0);
    return ap::BitsArbitraryOp::create(builder, loc, ty, zero).getResult();
  }

  return emitBaseValue(ty, loc);
}

// Pattern matching

llvm::Expected<Value> IRGen::convertPattern(const EPattern &pat, Location loc) {
  auto exprOrErr = convertExpr(*pat.expr);
  if (!exprOrErr)
    return exprOrErr.takeError();
  return evaluatePattern(*pat.pattern, *exprOrErr, loc);
}
