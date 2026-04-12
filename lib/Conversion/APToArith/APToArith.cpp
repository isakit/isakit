#include "slkit/Conversion/ConversionPasses.h"
#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"

using namespace mlir;
using namespace slkit::ap;

namespace slkit {
#define GEN_PASS_DEF_APTOARITH
#include "slkit/Conversion/Passes.h.inc"
} // namespace slkit

namespace {

// Compute the minimum signed bit width needed to represent [lo, hi].
static unsigned getMinWidth(int64_t lo, int64_t hi) {
  unsigned loBits = APInt(64, lo, true).getSignificantBits();
  unsigned hiBits = APInt(64, hi, true).getSignificantBits();
  return std::max(std::max(loBits, hiBits), 1u);
}

// Try to extract static [lo, hi] from an ap.constrain op.
static bool getStaticBounds(ConstrainOp constrainOp,
                             int64_t &lo, int64_t &hi) {
  lo = INT64_MAX;
  hi = INT64_MIN;
  auto getConst = [](Value v) -> std::optional<int64_t> {
    auto constOp = v.getDefiningOp<ConstantOp>();
    if (!constOp)
      return std::nullopt;
    APInt val = constOp.getValue();
    if (val.getSignificantBits() > 64)
      return std::nullopt;
    return val.getSExtValue();
  };
  for (Value v : constrainOp.getExactValues()) {
    auto c = getConst(v);
    if (!c)
      return false;
    lo = std::min(lo, *c);
    hi = std::max(hi, *c);
  }
  auto rangeBounds = constrainOp.getRangeBounds();
  for (unsigned i = 0; i < rangeBounds.size(); i += 2) {
    auto rlo = getConst(rangeBounds[i]);
    auto rhi = getConst(rangeBounds[i + 1]);
    if (!rlo || !rhi)
      return false;
    lo = std::min(lo, *rlo);
    hi = std::max(hi, *rhi);
  }
  return lo <= hi;
}

// Map an AP comparison predicate to arith signed comparison.
static arith::CmpIPredicate mapPredicate(Predicate pred) {
  switch (pred) {
  case Predicate::EQ: return arith::CmpIPredicate::eq;
  case Predicate::NE: return arith::CmpIPredicate::ne;
  case Predicate::LT: return arith::CmpIPredicate::slt;
  case Predicate::LE: return arith::CmpIPredicate::sle;
  case Predicate::GT: return arith::CmpIPredicate::sgt;
  case Predicate::GE: return arith::CmpIPredicate::sge;
  }
  llvm_unreachable("unknown predicate");
}

// Ensure a value has the target integer type.
static Value castToWidth(OpBuilder &builder, Location loc,
                          Value val, IntegerType targetTy) {
  auto valTy = cast<IntegerType>(val.getType());
  if (valTy == targetTy)
    return val;
  if (valTy.getWidth() < targetTy.getWidth())
    return arith::ExtSIOp::create(builder, loc, targetTy, val);
  return arith::TruncIOp::create(builder, loc, targetTy, val);
}

struct APToArithPass : public slkit::impl::APToArithBase<APToArithPass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void APToArithPass::runOnOperation() {
  auto func = getOperation();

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

  // Phase 2: Lower in forward passes.

  // Pass A: erase ap.constrain ops.
  SmallVector<ConstrainOp> constrainOps;
  func.walk([&](ConstrainOp op) { constrainOps.push_back(op); });
  for (auto constrainOp : constrainOps) {
    constrainOp.getResult().replaceAllUsesWith(constrainOp.getInput());
    constrainOp.erase();
  }

  // Pass B: convert function arguments with known widths, but only if all
  // users can be lowered (have known widths or are ops handled specially).
  Block &entryBlock = func.getBody().front();
  for (auto arg : entryBlock.getArguments()) {
    auto it = widthMap.find(arg);
    if (it == widthMap.end() || !isa<IntType>(arg.getType()))
      continue;
    bool allUsersLowerable = true;
    for (auto &use : arg.getUses()) {
      Operation *user = use.getOwner();
      if (user->getNumResults() == 0)
        continue;
      if (user->getNumResults() == 1 && widthMap.count(user->getResult(0)))
        continue;
      if (isa<CmpIOp, ToIndexOp, TruncIOp>(user))
        continue;
      allUsersLowerable = false;
      break;
    }
    if (!allUsersLowerable)
      continue;
    arg.setType(IntegerType::get(func.getContext(), it->second));
  }

  // Pass C: lower ap.constant ops.
  SmallVector<ConstantOp> constantOps;
  func.walk([&](ConstantOp op) { constantOps.push_back(op); });
  for (auto constOp : constantOps) {
    auto it = widthMap.find(constOp.getResult());
    if (it == widthMap.end())
      continue;
    unsigned w = it->second;
    auto targetTy = IntegerType::get(func.getContext(), w);
    APInt val = constOp.getValue().sextOrTrunc(w);
    OpBuilder builder(constOp);
    Value newConst = arith::ConstantOp::create(
        builder, constOp.getLoc(), IntegerAttr::get(targetTy, val));
    constOp.getResult().replaceAllUsesWith(newConst);
    constOp.erase();
  }

  // Pass D: lower arithmetic/conversion ops.
  SmallVector<Operation *> apOps;
  func.walk([&](Operation *op) {
    if (op->getDialect() ==
        op->getContext()->getLoadedDialect<APDialect>())
      apOps.push_back(op);
  });

  for (auto *op : apOps) {
    if (op->getNumResults() != 1)
      continue;

    // Determine target width.
    unsigned w = 0;
    IntegerType targetTy;
    if (isa<IntType>(op->getResult(0).getType())) {
      auto it = widthMap.find(op->getResult(0));
      if (it == widthMap.end())
        continue;
      w = it->second;
      targetTy = IntegerType::get(func.getContext(), w);
    } else if (isa<CmpIOp>(op)) {
      for (Value operand : op->getOperands()) {
        if (auto intTy = dyn_cast<IntegerType>(operand.getType()))
          w = std::max(w, intTy.getWidth());
        else if (auto it = widthMap.find(operand); it != widthMap.end())
          w = std::max(w, it->second);
      }
      if (w == 0)
        continue;
      targetTy = IntegerType::get(func.getContext(), w);
    } else if (isa<ToIndexOp, TruncIOp>(op)) {
      Value input = op->getOperand(0);
      if (auto intTy = dyn_cast<IntegerType>(input.getType()))
        w = intTy.getWidth();
      else if (auto it = widthMap.find(input); it != widthMap.end())
        w = it->second;
      if (w == 0)
        continue;
      targetTy = IntegerType::get(func.getContext(), w);
    } else {
      continue;
    }

    OpBuilder builder(op);
    Location loc = op->getLoc();

    // Get operand as iN, inserting casts if needed. Returns std::nullopt
    // if the value is still !ap.int and can't be converted.
    auto getVal = [&](Value v) -> std::optional<Value> {
      if (auto intTy = dyn_cast<IntegerType>(v.getType()))
        return castToWidth(builder, loc, v, targetTy);
      return std::nullopt;
    };

    Value replacement;

    // Helper: get both binary operands, skip the op if either is unconverted.
    auto getBinOps = [&](Value lhs, Value rhs)
        -> std::optional<std::pair<Value, Value>> {
      auto l = getVal(lhs);
      auto r = getVal(rhs);
      if (!l || !r)
        return std::nullopt;
      return std::make_pair(*l, *r);
    };

    if (auto addi = dyn_cast<AddIOp>(op)) {
      auto ops = getBinOps(addi.getLhs(), addi.getRhs());
      if (!ops) continue;
      replacement = arith::AddIOp::create(builder, loc, ops->first, ops->second);
    } else if (auto subi = dyn_cast<SubIOp>(op)) {
      auto ops = getBinOps(subi.getLhs(), subi.getRhs());
      if (!ops) continue;
      replacement = arith::SubIOp::create(builder, loc, ops->first, ops->second);
    } else if (auto muli = dyn_cast<MulIOp>(op)) {
      auto ops = getBinOps(muli.getLhs(), muli.getRhs());
      if (!ops) continue;
      replacement = arith::MulIOp::create(builder, loc, ops->first, ops->second);
    } else if (auto divi = dyn_cast<DivIOp>(op)) {
      auto ops = getBinOps(divi.getLhs(), divi.getRhs());
      if (!ops) continue;
      replacement = arith::DivSIOp::create(builder, loc, ops->first, ops->second);
    } else if (auto fdivi = dyn_cast<FloorDivIOp>(op)) {
      auto ops = getBinOps(fdivi.getLhs(), fdivi.getRhs());
      if (!ops) continue;
      replacement = arith::FloorDivSIOp::create(builder, loc,
          ops->first, ops->second);
    } else if (auto cdivi = dyn_cast<CeilDivIOp>(op)) {
      auto ops = getBinOps(cdivi.getLhs(), cdivi.getRhs());
      if (!ops) continue;
      replacement = arith::CeilDivSIOp::create(builder, loc,
          ops->first, ops->second);
    } else if (auto remi = dyn_cast<RemIOp>(op)) {
      auto ops = getBinOps(remi.getLhs(), remi.getRhs());
      if (!ops) continue;
      replacement = arith::RemSIOp::create(builder, loc, ops->first, ops->second);
    } else if (auto modi = dyn_cast<ModIOp>(op)) {
      auto ops = getBinOps(modi.getLhs(), modi.getRhs());
      if (!ops) continue;
      Value lhs = ops->first, rhs = ops->second;
      Value rem = arith::RemSIOp::create(builder, loc, lhs, rhs);
      Value zero = arith::ConstantOp::create(builder, loc,
          IntegerAttr::get(targetTy, 0));
      Value remNonZero = arith::CmpIOp::create(builder, loc,
          arith::CmpIPredicate::ne, rem, zero);
      Value lhsNeg = arith::CmpIOp::create(builder, loc,
          arith::CmpIPredicate::slt, lhs, zero);
      Value rhsNeg = arith::CmpIOp::create(builder, loc,
          arith::CmpIPredicate::slt, rhs, zero);
      Value signsDiffer = arith::XOrIOp::create(builder, loc, lhsNeg, rhsNeg);
      Value needAdjust = arith::AndIOp::create(builder, loc,
          remNonZero, signsDiffer);
      Value adjusted = arith::AddIOp::create(builder, loc, rem, rhs);
      replacement = arith::SelectOp::create(builder, loc,
          needAdjust, adjusted, rem);
    } else if (auto shli = dyn_cast<ShlIOp>(op)) {
      auto ops = getBinOps(shli.getLhs(), shli.getRhs());
      if (!ops) continue;
      replacement = arith::ShLIOp::create(builder, loc, ops->first, ops->second);
    } else if (auto shri = dyn_cast<ShrIOp>(op)) {
      auto ops = getBinOps(shri.getLhs(), shri.getRhs());
      if (!ops) continue;
      replacement = arith::ShRSIOp::create(builder, loc,
          ops->first, ops->second);
    } else if (auto mini = dyn_cast<MinIOp>(op)) {
      auto ops = getBinOps(mini.getLhs(), mini.getRhs());
      if (!ops) continue;
      replacement = arith::MinSIOp::create(builder, loc, ops->first, ops->second);
    } else if (auto maxi = dyn_cast<MaxIOp>(op)) {
      auto ops = getBinOps(maxi.getLhs(), maxi.getRhs());
      if (!ops) continue;
      replacement = arith::MaxSIOp::create(builder, loc, ops->first, ops->second);
    } else if (auto negi = dyn_cast<NegIOp>(op)) {
      auto v = getVal(negi.getInput());
      if (!v) continue;
      Value zero = arith::ConstantOp::create(builder, loc,
          IntegerAttr::get(targetTy, 0));
      replacement = arith::SubIOp::create(builder, loc, zero, *v);
    } else if (auto absi = dyn_cast<AbsIOp>(op)) {
      auto v = getVal(absi.getInput());
      if (!v) continue;
      Value val = *v;
      Value zero = arith::ConstantOp::create(builder, loc,
          IntegerAttr::get(targetTy, 0));
      Value neg = arith::SubIOp::create(builder, loc, zero, val);
      Value isNeg = arith::CmpIOp::create(builder, loc,
          arith::CmpIPredicate::slt, val, zero);
      replacement = arith::SelectOp::create(builder, loc, isNeg, neg, val);
    } else if (auto cmpi = dyn_cast<CmpIOp>(op)) {
      auto lv = getVal(cmpi.getLhs());
      auto rv = getVal(cmpi.getRhs());
      if (!lv || !rv) continue;
      replacement = arith::CmpIOp::create(builder, loc,
          mapPredicate(cmpi.getPredicate()), *lv, *rv);
    } else if (auto extsi = dyn_cast<ExtSIOp>(op)) {
      replacement = castToWidth(builder, loc, extsi.getInput(), targetTy);
    } else if (auto extui = dyn_cast<ExtUIOp>(op)) {
      auto inputTy = cast<IntegerType>(extui.getInput().getType());
      if (inputTy.getWidth() < w)
        replacement = arith::ExtUIOp::create(builder, loc, targetTy,
                                              extui.getInput());
      else
        replacement = arith::TruncIOp::create(builder, loc, targetTy,
                                               extui.getInput());
    } else if (auto trunci = dyn_cast<TruncIOp>(op)) {
      auto v = getVal(trunci.getInput());
      if (!v) continue;
      auto resultTy = cast<IntegerType>(trunci.getResult().getType());
      replacement = castToWidth(builder, loc, *v, resultTy);
    } else if (auto toIdx = dyn_cast<ToIndexOp>(op)) {
      auto v = getVal(toIdx.getInput());
      if (!v) continue;
      replacement = arith::IndexCastOp::create(builder, loc,
          builder.getIndexType(), *v);
    } else if (auto fromIdx = dyn_cast<IndexCastOp>(op)) {
      replacement = arith::IndexCastOp::create(builder, loc,
          targetTy, fromIdx.getInput());
    } else {
      continue;
    }

    if (replacement) {
      op->getResult(0).replaceAllUsesWith(replacement);
      op->erase();
    }
  }

  // Pass E: update function type.
  SmallVector<Type> argTypes;
  for (auto arg : entryBlock.getArguments())
    argTypes.push_back(arg.getType());

  SmallVector<Type> resultTypes(func.getFunctionType().getResults());
  bool resultChanged = false;
  func.walk([&](func::ReturnOp ret) {
    for (auto [i, val] : llvm::enumerate(ret.getOperands())) {
      if (i < resultTypes.size() && isa<IntType>(resultTypes[i]) &&
          isa<IntegerType>(val.getType())) {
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
