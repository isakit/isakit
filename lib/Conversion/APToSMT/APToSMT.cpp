#include "slkit/Conversion/ConversionPasses.h"
#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APUtils.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SMT/IR/SMTOps.h"
#include "mlir/IR/BuiltinOps.h"

using namespace mlir;
using namespace slkit::ap;

namespace slkit {
#define GEN_PASS_DEF_APTOSMT
#include "slkit/Conversion/Passes.h.inc"
} // namespace slkit

namespace {

// Map an AP comparison predicate to an SMT BV signed comparison predicate.
static smt::BVCmpPredicate mapBVPredicate(Predicate pred) {
  switch (pred) {
  case Predicate::LT: return smt::BVCmpPredicate::slt;
  case Predicate::LE: return smt::BVCmpPredicate::sle;
  case Predicate::GT: return smt::BVCmpPredicate::sgt;
  case Predicate::GE: return smt::BVCmpPredicate::sge;
  default: llvm_unreachable("eq/ne handled separately");
  }
}

// Map an AP comparison predicate to an SMT integer comparison predicate.
static smt::IntPredicate mapIntPredicate(Predicate pred) {
  switch (pred) {
  case Predicate::LT: return smt::IntPredicate::lt;
  case Predicate::LE: return smt::IntPredicate::le;
  case Predicate::GT: return smt::IntPredicate::gt;
  case Predicate::GE: return smt::IntPredicate::ge;
  default: llvm_unreachable("eq/ne handled separately");
  }
}

// Cast a BV value to the target BV type via sign-extend or extract.
static Value castBVToWidth(OpBuilder &builder, Location loc, Value val,
                           smt::BitVectorType targetTy) {
  auto valTy = cast<smt::BitVectorType>(val.getType());
  if (valTy == targetTy)
    return val;
  if (valTy.getWidth() < targetTy.getWidth()) {
    // Sign extend: extract sign bit, repeat, concat.
    unsigned extBits = targetTy.getWidth() - valTy.getWidth();
    auto oneBitTy = smt::BitVectorType::get(builder.getContext(), 1);
    Value signBit = smt::ExtractOp::create(builder, loc, oneBitTy,
                                           valTy.getWidth() - 1, val);
    Value ext = (extBits == 1)
                    ? signBit
                    : (Value)smt::RepeatOp::create(builder, loc, extBits,
                                                   signBit);
    return smt::ConcatOp::create(builder, loc, ext, val);
  }
  // Truncate: extract low bits.
  return smt::ExtractOp::create(builder, loc, targetTy, 0, val);
}

struct APToSMTPass : public slkit::impl::APToSMTBase<APToSMTPass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void APToSMTPass::runOnOperation() {
  auto func = getOperation();
  if (func.isDeclaration())
    return;
  MLIRContext *ctx = func.getContext();
  auto *apDialect = ctx->getLoadedDialect<APDialect>();
  auto smtIntTy = smt::IntType::get(ctx);

  // Check for real types: not supported.
  {
    bool hasReals = false;
    func.walk([&](Operation *op) {
      if (op->getDialect() != apDialect)
        return;
      for (Type t : op->getResultTypes()) {
        if (isa<RealType>(t)) {
          op->emitError("lowering of !ap.real to SMT is not supported");
          hasReals = true;
          return;
        }
      }
      for (Type t : op->getOperandTypes()) {
        if (isa<RealType>(t)) {
          op->emitError("lowering of !ap.real to SMT is not supported");
          hasReals = true;
          return;
        }
      }
    });
    if (hasReals)
      return signalPassFailure();
  }

  // Phase 1: Build width map from ap.constrain ops.
  DenseMap<Value, unsigned> widthMap;

  func.walk([&](ConstrainOp constrainOp) {
    int64_t lo, hi;
    if (!getStaticBounds(constrainOp, lo, hi))
      return;
    unsigned w = getMinWidth(lo, hi);
    widthMap[constrainOp.getResult()] = w;
    auto &inputWidth = widthMap[constrainOp.getInput()];
    inputWidth = std::max(inputWidth, w);
  });

  // Phase 2A: erase ap.constrain ops.
  SmallVector<ConstrainOp> constrainOps;
  func.walk([&](ConstrainOp op) { constrainOps.push_back(op); });
  for (auto constrainOp : constrainOps) {
    constrainOp.getResult().replaceAllUsesWith(constrainOp.getInput());
    constrainOp.erase();
  }

  // Phase 2B: convert function arguments.
  // Compute which !ap.int args are safe to convert. An arg is safe if all its
  // users are AP ops or return ops, AND no AP op co-operand is an
  // unconvertible !ap.int arg. A fixpoint removes args that would leave AP ops
  // with mixed SMT/AP operand types.
  Block &entryBlock = func.getBody().front();
  DenseSet<Value> convertible;
  for (auto arg : entryBlock.getArguments())
    if (isa<IntType>(arg.getType()))
      convertible.insert(arg);

  for (auto arg : entryBlock.getArguments()) {
    if (!convertible.contains(arg))
      continue;
    for (auto *user : arg.getUsers()) {
      if (isa<func::ReturnOp>(user) || user->getDialect() == apDialect)
        continue;
      convertible.erase(arg);
      break;
    }
  }

  bool changed = true;
  while (changed) {
    changed = false;
    for (auto arg : entryBlock.getArguments()) {
      if (!convertible.contains(arg))
        continue;
      bool keep = true;
      for (auto *user : arg.getUsers()) {
        if (user->getDialect() != apDialect)
          continue;
        for (Value operand : user->getOperands()) {
          if (auto ba = dyn_cast<BlockArgument>(operand);
              ba && isa<IntType>(ba.getType()) && !convertible.contains(ba)) {
            keep = false;
            break;
          }
        }
        if (!keep)
          break;
      }
      if (!keep) {
        convertible.erase(arg);
        changed = true;
      }
    }
  }

  for (auto arg : entryBlock.getArguments()) {
    if (!convertible.contains(arg))
      continue;
    auto it = widthMap.find(arg);
    if (it != widthMap.end())
      arg.setType(smt::BitVectorType::get(ctx, it->second));
    else
      arg.setType(smtIntTy);
  }

  // Phase 2C: lower ap.constant ops.
  // Only convert a constant if all its AP op users have convertible operands
  // (no unconvertible !ap.int block args as co-operands).
  SmallVector<ConstantOp> constantOps;
  func.walk([&](ConstantOp op) { constantOps.push_back(op); });
  for (auto constOp : constantOps) {
    bool safe = true;
    for (auto *user : constOp.getResult().getUsers()) {
      if (user->getDialect() != apDialect)
        continue;
      for (Value operand : user->getOperands()) {
        if (auto ba = dyn_cast<BlockArgument>(operand);
            ba && isa<IntType>(ba.getType()) && !convertible.contains(ba)) {
          safe = false;
          break;
        }
      }
      if (!safe)
        break;
    }
    if (!safe)
      continue;

    OpBuilder builder(constOp);
    auto it = widthMap.find(constOp.getResult());
    Value newConst;
    if (it != widthMap.end()) {
      unsigned w = it->second;
      APInt val = constOp.getValue().sextOrTrunc(w);
      newConst = smt::BVConstantOp::create(builder, constOp.getLoc(), val);
    } else {
      newConst =
          smt::IntConstantOp::create(builder, constOp.getLoc(),
                                     constOp.getValueAttr());
    }
    constOp.getResult().replaceAllUsesWith(newConst);
    constOp.erase();
  }

  // Phase 2D: lower arithmetic/conversion ops.
  SmallVector<Operation *> apOps;
  func.walk([&](Operation *op) {
    if (op->getDialect() == apDialect)
      apOps.push_back(op);
  });

  for (auto *op : apOps) {
    if (op->getNumResults() != 1)
      continue;
    // Constants were handled (or deliberately skipped) in Phase 2C.
    if (isa<ConstantOp>(op))
      continue;

    OpBuilder builder(op);
    Location loc = op->getLoc();

    // Determine mode: BV (constrained) or Int (unconstrained).
    bool isBV = false;
    bool isInt = false;
    unsigned w = 0;
    smt::BitVectorType bvTy;

    Type resultType = op->getResult(0).getType();
    if (isa<IntType>(resultType)) {
      auto it = widthMap.find(op->getResult(0));
      if (it != widthMap.end()) {
        isBV = true;
        w = it->second;
        bvTy = smt::BitVectorType::get(ctx, w);
      } else {
        // Result not in width map. Infer mode from operands: use BV only
        // when all converted operands are BV, otherwise use Int.
        for (Value operand : op->getOperands()) {
          if (auto bvt = dyn_cast<smt::BitVectorType>(operand.getType())) {
            isBV = true;
            w = std::max(w, (unsigned)bvt.getWidth());
          } else if (isa<smt::IntType>(operand.getType())) {
            isInt = true;
          }
        }
        if (isBV && !isInt) {
          // All converted operands are BV: stay in BV mode.
          bvTy = smt::BitVectorType::get(ctx, w);
        } else {
          // Mixed BV/Int operands, pure Int, or no converted operands:
          // use Int mode. getIntVal handles BV-to-Int conversion via bv2int.
          isBV = false;
          isInt = true;
        }
      }
    } else if (isa<CmpIOp>(op)) {
      // CmpI result is i1; determine mode from already-converted operands.
      for (Value operand : op->getOperands()) {
        if (auto bvt = dyn_cast<smt::BitVectorType>(operand.getType())) {
          isBV = true;
          w = std::max(w, (unsigned)bvt.getWidth());
        } else if (isa<smt::IntType>(operand.getType())) {
          isInt = true;
        }
      }
      if (isBV && !isInt)
        bvTy = smt::BitVectorType::get(ctx, w);
      else if (isInt)
        isBV = false;
    } else if (isa<TruncIOp, ToIndexOp>(op)) {
      Value input = op->getOperand(0);
      if (auto bvt = dyn_cast<smt::BitVectorType>(input.getType())) {
        isBV = true;
        w = bvt.getWidth();
        bvTy = bvt;
      } else if (isa<smt::IntType>(input.getType())) {
        isInt = true;
      }
    } else if (isa<ExtSIOp, ExtUIOp, IndexCastOp>(op)) {
      auto it = widthMap.find(op->getResult(0));
      if (it != widthMap.end()) {
        isBV = true;
        w = it->second;
        bvTy = smt::BitVectorType::get(ctx, w);
      } else {
        isInt = true;
      }
    }

    if (!isBV && !isInt)
      continue;

    Value replacement;

    if (isBV) {
      // --- BV mode (constrained) ---
      auto getBVVal = [&](Value v) -> std::optional<Value> {
        if (auto t = dyn_cast<smt::BitVectorType>(v.getType()))
          return castBVToWidth(builder, loc, v, bvTy);
        return std::nullopt;
      };

      auto getBVBinOps =
          [&](Value lhs,
              Value rhs) -> std::optional<std::pair<Value, Value>> {
        auto l = getBVVal(lhs);
        auto r = getBVVal(rhs);
        if (!l || !r)
          return std::nullopt;
        return std::make_pair(*l, *r);
      };

      if (auto addi = dyn_cast<AddIOp>(op)) {
        auto ops = getBVBinOps(addi.getLhs(), addi.getRhs());
        if (!ops) continue;
        replacement =
            smt::BVAddOp::create(builder, loc, ops->first, ops->second);
      } else if (auto subi = dyn_cast<SubIOp>(op)) {
        auto ops = getBVBinOps(subi.getLhs(), subi.getRhs());
        if (!ops) continue;
        Value negRhs = smt::BVNegOp::create(builder, loc, ops->second);
        replacement = smt::BVAddOp::create(builder, loc, ops->first, negRhs);
      } else if (auto muli = dyn_cast<MulIOp>(op)) {
        auto ops = getBVBinOps(muli.getLhs(), muli.getRhs());
        if (!ops) continue;
        replacement =
            smt::BVMulOp::create(builder, loc, ops->first, ops->second);
      } else if (auto divi = dyn_cast<DivIOp>(op)) {
        auto ops = getBVBinOps(divi.getLhs(), divi.getRhs());
        if (!ops) continue;
        replacement =
            smt::BVSDivOp::create(builder, loc, ops->first, ops->second);
      } else if (auto fdivi = dyn_cast<FloorDivIOp>(op)) {
        // floordiv(a,b) = sdiv(a,b) - (srem(a,b)!=0 && signs_differ ? 1 : 0)
        auto ops = getBVBinOps(fdivi.getLhs(), fdivi.getRhs());
        if (!ops) continue;
        Value lhs = ops->first, rhs = ops->second;
        Value q = smt::BVSDivOp::create(builder, loc, lhs, rhs);
        Value r = smt::BVSRemOp::create(builder, loc, lhs, rhs);
        Value zero = smt::BVConstantOp::create(builder, loc, APInt(w, 0));
        Value one = smt::BVConstantOp::create(builder, loc, APInt(w, 1));
        Value rNonZero = smt::DistinctOp::create(builder, loc, r, zero);
        Value lhsNeg = smt::BVCmpOp::create(
            builder, loc, smt::BVCmpPredicate::slt, lhs, zero);
        Value rhsNeg = smt::BVCmpOp::create(
            builder, loc, smt::BVCmpPredicate::slt, rhs, zero);
        Value signsDiffer = smt::XOrOp::create(builder, loc, lhsNeg, rhsNeg);
        Value needAdjust =
            smt::AndOp::create(builder, loc, rNonZero, signsDiffer);
        Value negOne = smt::BVNegOp::create(builder, loc, one);
        Value adjusted = smt::BVAddOp::create(builder, loc, q, negOne);
        replacement = smt::IteOp::create(builder, loc, needAdjust, adjusted, q);
      } else if (auto cdivi = dyn_cast<CeilDivIOp>(op)) {
        // ceildiv(a,b) = sdiv(a,b) + (srem(a,b)!=0 && signs_same ? 1 : 0)
        auto ops = getBVBinOps(cdivi.getLhs(), cdivi.getRhs());
        if (!ops) continue;
        Value lhs = ops->first, rhs = ops->second;
        Value q = smt::BVSDivOp::create(builder, loc, lhs, rhs);
        Value r = smt::BVSRemOp::create(builder, loc, lhs, rhs);
        Value zero = smt::BVConstantOp::create(builder, loc, APInt(w, 0));
        Value one = smt::BVConstantOp::create(builder, loc, APInt(w, 1));
        Value rNonZero = smt::DistinctOp::create(builder, loc, r, zero);
        Value lhsNeg = smt::BVCmpOp::create(
            builder, loc, smt::BVCmpPredicate::slt, lhs, zero);
        Value rhsNeg = smt::BVCmpOp::create(
            builder, loc, smt::BVCmpPredicate::slt, rhs, zero);
        Value sameSign = smt::EqOp::create(builder, loc, lhsNeg, rhsNeg);
        Value needAdjust =
            smt::AndOp::create(builder, loc, rNonZero, sameSign);
        Value adjusted = smt::BVAddOp::create(builder, loc, q, one);
        replacement = smt::IteOp::create(builder, loc, needAdjust, adjusted, q);
      } else if (auto remi = dyn_cast<RemIOp>(op)) {
        auto ops = getBVBinOps(remi.getLhs(), remi.getRhs());
        if (!ops) continue;
        replacement =
            smt::BVSRemOp::create(builder, loc, ops->first, ops->second);
      } else if (auto modi = dyn_cast<ModIOp>(op)) {
        auto ops = getBVBinOps(modi.getLhs(), modi.getRhs());
        if (!ops) continue;
        replacement =
            smt::BVSModOp::create(builder, loc, ops->first, ops->second);
      } else if (auto shli = dyn_cast<ShlIOp>(op)) {
        auto ops = getBVBinOps(shli.getLhs(), shli.getRhs());
        if (!ops) continue;
        replacement =
            smt::BVShlOp::create(builder, loc, ops->first, ops->second);
      } else if (auto shri = dyn_cast<ShrIOp>(op)) {
        auto ops = getBVBinOps(shri.getLhs(), shri.getRhs());
        if (!ops) continue;
        replacement =
            smt::BVAShrOp::create(builder, loc, ops->first, ops->second);
      } else if (auto mini = dyn_cast<MinIOp>(op)) {
        auto ops = getBVBinOps(mini.getLhs(), mini.getRhs());
        if (!ops) continue;
        Value cmp = smt::BVCmpOp::create(
            builder, loc, smt::BVCmpPredicate::sle, ops->first, ops->second);
        replacement =
            smt::IteOp::create(builder, loc, cmp, ops->first, ops->second);
      } else if (auto maxi = dyn_cast<MaxIOp>(op)) {
        auto ops = getBVBinOps(maxi.getLhs(), maxi.getRhs());
        if (!ops) continue;
        Value cmp = smt::BVCmpOp::create(
            builder, loc, smt::BVCmpPredicate::sge, ops->first, ops->second);
        replacement =
            smt::IteOp::create(builder, loc, cmp, ops->first, ops->second);
      } else if (auto negi = dyn_cast<NegIOp>(op)) {
        auto v = getBVVal(negi.getInput());
        if (!v) continue;
        replacement = smt::BVNegOp::create(builder, loc, *v);
      } else if (auto absi = dyn_cast<AbsIOp>(op)) {
        auto v = getBVVal(absi.getInput());
        if (!v) continue;
        Value val = *v;
        Value zero = smt::BVConstantOp::create(builder, loc, APInt(w, 0));
        Value neg = smt::BVNegOp::create(builder, loc, val);
        Value isNeg = smt::BVCmpOp::create(
            builder, loc, smt::BVCmpPredicate::slt, val, zero);
        replacement = smt::IteOp::create(builder, loc, isNeg, neg, val);
      } else if (auto cmpi = dyn_cast<CmpIOp>(op)) {
        auto lv = getBVVal(cmpi.getLhs());
        auto rv = getBVVal(cmpi.getRhs());
        if (!lv || !rv) continue;
        Predicate pred = cmpi.getPredicate();
        if (pred == Predicate::EQ)
          replacement = smt::EqOp::create(builder, loc, *lv, *rv);
        else if (pred == Predicate::NE)
          replacement = smt::DistinctOp::create(builder, loc, *lv, *rv);
        else
          replacement = smt::BVCmpOp::create(builder, loc, mapBVPredicate(pred),
                                             *lv, *rv);
      } else if (isa<ArbitraryOp>(op)) {
        replacement = smt::DeclareFunOp::create(builder, loc, bvTy);
      } else if (auto extsi = dyn_cast<ExtSIOp>(op)) {
        auto inputTy = cast<IntegerType>(extsi.getInput().getType());
        auto inputBVTy = smt::BitVectorType::get(ctx, inputTy.getWidth());
        Value bvInput =
            UnrealizedConversionCastOp::create(builder, loc, inputBVTy,
                                               extsi.getInput())
                .getResult(0);
        replacement = castBVToWidth(builder, loc, bvInput, bvTy);
      } else if (auto extui = dyn_cast<ExtUIOp>(op)) {
        auto inputTy = cast<IntegerType>(extui.getInput().getType());
        auto inputBVTy = smt::BitVectorType::get(ctx, inputTy.getWidth());
        Value bvInput =
            UnrealizedConversionCastOp::create(builder, loc, inputBVTy,
                                               extui.getInput())
                .getResult(0);
        if (inputTy.getWidth() < w) {
          unsigned extBits = w - inputTy.getWidth();
          Value zeros =
              smt::BVConstantOp::create(builder, loc, APInt(extBits, 0));
          replacement = smt::ConcatOp::create(builder, loc, zeros, bvInput);
        } else {
          replacement = smt::ExtractOp::create(builder, loc, bvTy, 0, bvInput);
        }
      } else if (auto trunci = dyn_cast<TruncIOp>(op)) {
        auto v = getBVVal(trunci.getInput());
        if (!v) continue;
        auto resultTy = cast<IntegerType>(trunci.getResult().getType());
        auto resultBVTy = smt::BitVectorType::get(ctx, resultTy.getWidth());
        Value bvResult = smt::ExtractOp::create(builder, loc, resultBVTy, 0,
                                                *v);
        replacement =
            UnrealizedConversionCastOp::create(builder, loc, resultTy,
                                               bvResult)
                .getResult(0);
      } else if (auto toIdx = dyn_cast<ToIndexOp>(op)) {
        auto v = getBVVal(toIdx.getInput());
        if (!v) continue;
        replacement =
            UnrealizedConversionCastOp::create(builder, loc,
                                               builder.getIndexType(), *v)
                .getResult(0);
      } else if (auto fromIdx = dyn_cast<IndexCastOp>(op)) {
        replacement =
            UnrealizedConversionCastOp::create(builder, loc, bvTy,
                                               fromIdx.getInput())
                .getResult(0);
      } else {
        op->emitError("unsupported AP op for SMT bitvector lowering");
        return signalPassFailure();
      }
    } else {
      // --- Int mode (unconstrained) ---
      auto getIntVal = [&](Value v) -> std::optional<Value> {
        if (isa<smt::IntType>(v.getType()))
          return v;
        if (isa<smt::BitVectorType>(v.getType())) {
          // Convert BV to int (signed interpretation).
          return (Value)smt::BV2IntOp::create(builder, loc, v,
                                              builder.getUnitAttr());
        }
        return std::nullopt;
      };

      auto getIntBinOps =
          [&](Value lhs,
              Value rhs) -> std::optional<std::pair<Value, Value>> {
        auto l = getIntVal(lhs);
        auto r = getIntVal(rhs);
        if (!l || !r)
          return std::nullopt;
        return std::make_pair(*l, *r);
      };

      auto intZero = [&]() -> Value {
        return smt::IntConstantOp::create(
            builder, loc,
            IntegerAttr::get(IntegerType::get(ctx, 64), 0));
      };

      auto intOne = [&]() -> Value {
        return smt::IntConstantOp::create(
            builder, loc,
            IntegerAttr::get(IntegerType::get(ctx, 64), 1));
      };

      if (auto addi = dyn_cast<AddIOp>(op)) {
        auto ops = getIntBinOps(addi.getLhs(), addi.getRhs());
        if (!ops) continue;
        replacement = smt::IntAddOp::create(builder, loc,
                                            ValueRange{ops->first,
                                                       ops->second});
      } else if (auto subi = dyn_cast<SubIOp>(op)) {
        auto ops = getIntBinOps(subi.getLhs(), subi.getRhs());
        if (!ops) continue;
        replacement =
            smt::IntSubOp::create(builder, loc, ops->first, ops->second);
      } else if (auto muli = dyn_cast<MulIOp>(op)) {
        auto ops = getIntBinOps(muli.getLhs(), muli.getRhs());
        if (!ops) continue;
        replacement = smt::IntMulOp::create(builder, loc,
                                            ValueRange{ops->first,
                                                       ops->second});
      } else if (auto divi = dyn_cast<DivIOp>(op)) {
        // Truncating division: trunc(a/b) = sign * div(|a|, |b|)
        auto ops = getIntBinOps(divi.getLhs(), divi.getRhs());
        if (!ops) continue;
        Value lhs = ops->first, rhs = ops->second;
        Value zero = intZero();
        Value absA = smt::IntAbsOp::create(builder, loc, lhs);
        Value absB = smt::IntAbsOp::create(builder, loc, rhs);
        Value q = smt::IntDivOp::create(builder, loc, absA, absB);
        Value negQ = smt::IntSubOp::create(builder, loc, zero, q);
        Value aLt0 = smt::IntCmpOp::create(builder, loc,
                                            smt::IntPredicate::lt, lhs, zero);
        Value bLt0 = smt::IntCmpOp::create(builder, loc,
                                            smt::IntPredicate::lt, rhs, zero);
        Value signsDiffer = smt::XOrOp::create(builder, loc, aLt0, bLt0);
        replacement = smt::IteOp::create(builder, loc, signsDiffer, negQ, q);
      } else if (auto fdivi = dyn_cast<FloorDivIOp>(op)) {
        // For b > 0: smt.int.div IS floor division.
        // For b < 0: floor(a/b) = -(ceil(a/(-b)))
        //          = -(div(a,-b) + (mod(a,-b) != 0 ? 1 : 0))
        auto ops = getIntBinOps(fdivi.getLhs(), fdivi.getRhs());
        if (!ops) continue;
        Value lhs = ops->first, rhs = ops->second;
        Value zero = intZero();
        Value one = intOne();
        Value posDiv = smt::IntDivOp::create(builder, loc, lhs, rhs);
        Value negB = smt::IntSubOp::create(builder, loc, zero, rhs);
        Value negDivQ = smt::IntDivOp::create(builder, loc, lhs, negB);
        Value negDivR = smt::IntModOp::create(builder, loc, lhs, negB);
        Value rNonZero =
            smt::DistinctOp::create(builder, loc, negDivR, zero);
        Value adjusted =
            smt::IntAddOp::create(builder, loc, ValueRange{negDivQ, one});
        Value adjustedQ =
            smt::IteOp::create(builder, loc, rNonZero, adjusted, negDivQ);
        Value negResult = smt::IntSubOp::create(builder, loc, zero, adjustedQ);
        Value bPos = smt::IntCmpOp::create(builder, loc,
                                           smt::IntPredicate::gt, rhs, zero);
        replacement =
            smt::IteOp::create(builder, loc, bPos, posDiv, negResult);
      } else if (auto cdivi = dyn_cast<CeilDivIOp>(op)) {
        // For b > 0: ceil(a/b) = div(a,b) + (mod(a,b)!=0 ? 1 : 0)
        // For b < 0: ceil(a/b) = -div(a,-b)
        auto ops = getIntBinOps(cdivi.getLhs(), cdivi.getRhs());
        if (!ops) continue;
        Value lhs = ops->first, rhs = ops->second;
        Value zero = intZero();
        Value one = intOne();
        Value posQ = smt::IntDivOp::create(builder, loc, lhs, rhs);
        Value posR = smt::IntModOp::create(builder, loc, lhs, rhs);
        Value posRNonZero = smt::DistinctOp::create(builder, loc, posR, zero);
        Value posAdjusted =
            smt::IntAddOp::create(builder, loc, ValueRange{posQ, one});
        Value posResult =
            smt::IteOp::create(builder, loc, posRNonZero, posAdjusted, posQ);
        Value negB = smt::IntSubOp::create(builder, loc, zero, rhs);
        Value negDivQ = smt::IntDivOp::create(builder, loc, lhs, negB);
        Value negResult = smt::IntSubOp::create(builder, loc, zero, negDivQ);
        Value bPos = smt::IntCmpOp::create(builder, loc,
                                           smt::IntPredicate::gt, rhs, zero);
        replacement =
            smt::IteOp::create(builder, loc, bPos, posResult, negResult);
      } else if (auto remi = dyn_cast<RemIOp>(op)) {
        // rem(a,b) with sign following dividend:
        // r = mod(|a|, |b|); result = a < 0 ? -r : r
        auto ops = getIntBinOps(remi.getLhs(), remi.getRhs());
        if (!ops) continue;
        Value lhs = ops->first, rhs = ops->second;
        Value zero = intZero();
        Value absA = smt::IntAbsOp::create(builder, loc, lhs);
        Value absB = smt::IntAbsOp::create(builder, loc, rhs);
        Value r = smt::IntModOp::create(builder, loc, absA, absB);
        Value negR = smt::IntSubOp::create(builder, loc, zero, r);
        Value aLt0 = smt::IntCmpOp::create(builder, loc,
                                            smt::IntPredicate::lt, lhs, zero);
        replacement = smt::IteOp::create(builder, loc, aLt0, negR, r);
      } else if (auto modi = dyn_cast<ModIOp>(op)) {
        // SMT int.mod is always non-negative, matching ap.modi.
        auto ops = getIntBinOps(modi.getLhs(), modi.getRhs());
        if (!ops) continue;
        replacement =
            smt::IntModOp::create(builder, loc, ops->first, ops->second);
      } else if (auto negi = dyn_cast<NegIOp>(op)) {
        auto v = getIntVal(negi.getInput());
        if (!v) continue;
        Value zero = intZero();
        replacement = smt::IntSubOp::create(builder, loc, zero, *v);
      } else if (auto absi = dyn_cast<AbsIOp>(op)) {
        auto v = getIntVal(absi.getInput());
        if (!v) continue;
        replacement = smt::IntAbsOp::create(builder, loc, *v);
      } else if (auto mini = dyn_cast<MinIOp>(op)) {
        auto ops = getIntBinOps(mini.getLhs(), mini.getRhs());
        if (!ops) continue;
        Value cmp = smt::IntCmpOp::create(builder, loc, smt::IntPredicate::le,
                                          ops->first, ops->second);
        replacement =
            smt::IteOp::create(builder, loc, cmp, ops->first, ops->second);
      } else if (auto maxi = dyn_cast<MaxIOp>(op)) {
        auto ops = getIntBinOps(maxi.getLhs(), maxi.getRhs());
        if (!ops) continue;
        Value cmp = smt::IntCmpOp::create(builder, loc, smt::IntPredicate::ge,
                                          ops->first, ops->second);
        replacement =
            smt::IteOp::create(builder, loc, cmp, ops->first, ops->second);
      } else if (auto cmpi = dyn_cast<CmpIOp>(op)) {
        auto lv = getIntVal(cmpi.getLhs());
        auto rv = getIntVal(cmpi.getRhs());
        if (!lv || !rv) continue;
        Predicate pred = cmpi.getPredicate();
        if (pred == Predicate::EQ)
          replacement = smt::EqOp::create(builder, loc, *lv, *rv);
        else if (pred == Predicate::NE)
          replacement = smt::DistinctOp::create(builder, loc, *lv, *rv);
        else
          replacement = smt::IntCmpOp::create(builder, loc,
                                              mapIntPredicate(pred), *lv, *rv);
      } else if (isa<ArbitraryOp>(op)) {
        replacement = smt::DeclareFunOp::create(builder, loc, smtIntTy);
      } else if (auto extsi = dyn_cast<ExtSIOp>(op)) {
        auto inputTy = cast<IntegerType>(extsi.getInput().getType());
        auto inputBVTy = smt::BitVectorType::get(ctx, inputTy.getWidth());
        Value bvInput =
            UnrealizedConversionCastOp::create(builder, loc, inputBVTy,
                                               extsi.getInput())
                .getResult(0);
        replacement = smt::BV2IntOp::create(builder, loc, bvInput,
                                            builder.getUnitAttr());
      } else if (auto extui = dyn_cast<ExtUIOp>(op)) {
        auto inputTy = cast<IntegerType>(extui.getInput().getType());
        auto inputBVTy = smt::BitVectorType::get(ctx, inputTy.getWidth());
        Value bvInput =
            UnrealizedConversionCastOp::create(builder, loc, inputBVTy,
                                               extui.getInput())
                .getResult(0);
        replacement = smt::BV2IntOp::create(builder, loc, bvInput);
      } else if (auto trunci = dyn_cast<TruncIOp>(op)) {
        auto v = getIntVal(trunci.getInput());
        if (!v) continue;
        auto resultTy = cast<IntegerType>(trunci.getResult().getType());
        auto resultBVTy = smt::BitVectorType::get(ctx, resultTy.getWidth());
        Value bvResult = smt::Int2BVOp::create(builder, loc, resultBVTy, *v);
        replacement =
            UnrealizedConversionCastOp::create(builder, loc, resultTy,
                                               bvResult)
                .getResult(0);
      } else if (auto toIdx = dyn_cast<ToIndexOp>(op)) {
        auto v = getIntVal(toIdx.getInput());
        if (!v) continue;
        replacement =
            UnrealizedConversionCastOp::create(builder, loc,
                                               builder.getIndexType(), *v)
                .getResult(0);
      } else if (auto fromIdx = dyn_cast<IndexCastOp>(op)) {
        replacement =
            UnrealizedConversionCastOp::create(builder, loc, smtIntTy,
                                               fromIdx.getInput())
                .getResult(0);
      } else {
        op->emitError("unsupported AP op for SMT integer lowering");
        return signalPassFailure();
      }
    }

    if (replacement) {
      op->getResult(0).replaceAllUsesWith(replacement);
      op->erase();
    }
  }

  // Phase 2E: update function type.
  SmallVector<Type> argTypes;
  for (auto arg : entryBlock.getArguments())
    argTypes.push_back(arg.getType());

  SmallVector<Type> resultTypes(func.getFunctionType().getResults());
  bool resultChanged = false;
  func.walk([&](func::ReturnOp ret) {
    for (auto [i, val] : llvm::enumerate(ret.getOperands())) {
      if (i < resultTypes.size() && resultTypes[i] != val.getType()) {
        resultTypes[i] = val.getType();
        resultChanged = true;
      }
    }
  });

  if (resultChanged ||
      argTypes != SmallVector<Type>(func.getFunctionType().getInputs()))
    func.setFunctionType(
        FunctionType::get(func.getContext(), argTypes, resultTypes));
}
