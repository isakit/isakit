#include "slkit/Dialect/Dyn/DynOps.h"
#include "slkit/Dialect/Dyn/DynPasses.h"
#include "slkit/Dialect/Dyn/DynTypes.h"
#include "circt/Dialect/Comb/CombOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/IR/PatternMatch.h"

using namespace mlir;
using namespace slkit::dyn;

namespace slkit {
namespace dyn {
#define GEN_PASS_DEF_DYNTOCOMB
#include "slkit/Dialect/Dyn/Passes.h.inc"
} // namespace dyn
} // namespace slkit

namespace {

// Maps !dyn.bits values to their static iN replacements.
class StaticMap {
  DenseMap<Value, Value> map;

public:
  // Look up the static iN value for a !dyn.bits value.
  Value lookup(Value v) const {
    auto it = map.find(v);
    return it != map.end() ? it->second : Value();
  }

  void insert(Value dynVal, Value staticVal) { map[dynVal] = staticVal; }

  // Return the static iN values for all !dyn.bits operands. Returns failure
  // if any !dyn.bits operand has no mapping.
  LogicalResult resolveAll(ValueRange operands,
                           SmallVectorImpl<Value> &result) const {
    for (Value v : operands) {
      if (!isa<BitsType>(v.getType())) {
        result.push_back(v);
        continue;
      }
      Value sv = lookup(v);
      if (!sv)
        return failure();
      result.push_back(sv);
    }
    return success();
  }
};

static std::optional<int64_t> getConstantIndex(Value v) {
  APInt val;
  if (matchPattern(v, m_ConstantInt(&val)))
    return val.getSExtValue();
  return std::nullopt;
}

struct DynToCombPass : public slkit::dyn::impl::DynToCombBase<DynToCombPass> {
  using Base::Base;
  void runOnOperation() override;

private:
  // Try to lower a single dyn op. Returns the static iN result on success,
  // or null if the op cannot be lowered.
  Value lowerOp(Operation *op, OpBuilder &builder, const StaticMap &map);
};

Value DynToCombPass::lowerOp(Operation *op, OpBuilder &builder,
                             const StaticMap &map) {
  Location loc = op->getLoc();

  // from_static: forward the iN input.
  if (auto fromStatic = dyn_cast<FromStaticOp>(op))
    return fromStatic.getInput();

  // constant: emit arith.constant.
  if (auto constant = dyn_cast<ConstantOp>(op))
    return arith::ConstantOp::create(builder, loc, constant.getValueAttr());

  // zeros / ones with constant width.
  if (auto zeros = dyn_cast<ZerosOp>(op)) {
    auto w = getConstantIndex(zeros.getWidth());
    if (!w)
      return {};
    auto intType = builder.getIntegerType(*w);
    return arith::ConstantOp::create(builder, loc,
                                     builder.getIntegerAttr(intType, 0));
  }
  if (auto ones = dyn_cast<OnesOp>(op)) {
    auto w = getConstantIndex(ones.getWidth());
    if (!w)
      return {};
    unsigned width = *w;
    auto intType = builder.getIntegerType(width);
    return arith::ConstantOp::create(
        builder, loc, builder.getIntegerAttr(intType, APInt::getAllOnes(width)));
  }

  // width: replace with constant index.
  if (auto widthOp = dyn_cast<WidthOp>(op)) {
    Value bv = map.lookup(widthOp.getBv());
    if (!bv)
      return {};
    unsigned w = cast<IntegerType>(bv.getType()).getWidth();
    return arith::ConstantOp::create(builder, loc, builder.getIndexAttr(w));
  }

  // Variadic same-type ops.
  if (isa<slkit::dyn::AddOp, slkit::dyn::MulOp, slkit::dyn::AndOp,
          slkit::dyn::OrOp, slkit::dyn::XorOp>(op)) {
    SmallVector<Value> inputs;
    if (failed(map.resolveAll(op->getOperands(), inputs)))
      return {};
    if (isa<slkit::dyn::AddOp>(op))
      return circt::comb::AddOp::create(builder, loc, inputs, false);
    if (isa<slkit::dyn::MulOp>(op))
      return circt::comb::MulOp::create(builder, loc, inputs, false);
    if (isa<slkit::dyn::AndOp>(op))
      return circt::comb::AndOp::create(builder, loc, inputs, false);
    if (isa<slkit::dyn::OrOp>(op))
      return circt::comb::OrOp::create(builder, loc, inputs, false);
    return circt::comb::XorOp::create(builder, loc, inputs, false);
  }

  // Binary same-type ops.
  if (isa<slkit::dyn::SubOp, slkit::dyn::DivUOp, slkit::dyn::DivSOp, slkit::dyn::ModUOp, slkit::dyn::ModSOp>(
          op)) {
    SmallVector<Value> inputs;
    if (failed(map.resolveAll(op->getOperands(), inputs)))
      return {};
    Value lhs = inputs[0], rhs = inputs[1];
    if (isa<slkit::dyn::SubOp>(op))
      return circt::comb::SubOp::create(builder, loc, lhs, rhs);
    if (isa<slkit::dyn::DivUOp>(op))
      return circt::comb::DivUOp::create(builder, loc, lhs, rhs);
    if (isa<slkit::dyn::DivSOp>(op))
      return circt::comb::DivSOp::create(builder, loc, lhs, rhs);
    if (isa<slkit::dyn::ModUOp>(op))
      return circt::comb::ModUOp::create(builder, loc, lhs, rhs);
    return circt::comb::ModSOp::create(builder, loc, lhs, rhs);
  }

  // Shifts.
  if (isa<slkit::dyn::ShlOp, slkit::dyn::LShrOp, slkit::dyn::AShrOp>(op)) {
    Value bv = map.lookup(op->getOperand(0));
    if (!bv)
      return {};
    auto intType = cast<IntegerType>(bv.getType());
    Value amount =
        arith::IndexCastUIOp::create(builder, loc, intType, op->getOperand(1));
    if (isa<slkit::dyn::ShlOp>(op))
      return circt::comb::ShlOp::create(builder, loc, bv, amount);
    if (isa<slkit::dyn::LShrOp>(op))
      return circt::comb::ShrUOp::create(builder, loc, bv, amount);
    return circt::comb::ShrSOp::create(builder, loc, bv, amount);
  }

  // not
  if (auto notOp = dyn_cast<NotOp>(op)) {
    Value sv = map.lookup(notOp.getInput());
    if (!sv)
      return {};
    return circt::comb::createOrFoldNot(builder, loc, sv);
  }

  // icmp
  if (auto icmp = dyn_cast<ICmpOp>(op)) {
    Value lhs = map.lookup(icmp.getLhs());
    Value rhs = map.lookup(icmp.getRhs());
    if (!lhs || !rhs)
      return {};
    auto pred = static_cast<circt::comb::ICmpPredicate>(
        static_cast<int>(icmp.getPredicate()));
    return circt::comb::ICmpOp::create(builder, loc, pred, lhs, rhs);
  }

  // extract
  if (auto extract = dyn_cast<ExtractOp>(op)) {
    Value bv = map.lookup(extract.getBv());
    if (!bv)
      return {};
    auto offset = getConstantIndex(extract.getOffset());
    auto length = getConstantIndex(extract.getLength());
    if (!offset || !length)
      return {};
    return circt::comb::ExtractOp::create(builder, loc, bv, (int32_t)*offset,
                                          (int32_t)*length);
  }

  // inject
  if (auto inject = dyn_cast<InjectOp>(op)) {
    Value bv = map.lookup(inject.getBv());
    Value val = map.lookup(inject.getVal());
    if (!bv || !val)
      return {};
    auto offset = getConstantIndex(inject.getOffset());
    if (!offset)
      return {};
    return circt::comb::createInject(builder, loc, bv, (unsigned)*offset, val);
  }

  // concat
  if (auto concat = dyn_cast<ConcatOp>(op)) {
    SmallVector<Value> inputs;
    if (failed(map.resolveAll(concat.getInputs(), inputs)))
      return {};
    if (inputs.size() == 1)
      return inputs[0];
    return circt::comb::ConcatOp::create(builder, loc, inputs[0],
                                         ArrayRef<Value>(inputs).drop_front());
  }

  // replicate
  if (auto replicate = dyn_cast<ReplicateOp>(op)) {
    Value bv = map.lookup(replicate.getBv());
    if (!bv)
      return {};
    auto count = getConstantIndex(replicate.getCount());
    if (!count)
      return {};
    return circt::comb::ReplicateOp::create(builder, loc, bv, (int32_t)*count);
  }

  // reverse
  if (auto reverse = dyn_cast<ReverseOp>(op)) {
    Value bv = map.lookup(reverse.getBv());
    if (!bv)
      return {};
    unsigned width = cast<IntegerType>(bv.getType()).getWidth();
    SmallVector<Value> bits;
    for (unsigned i = 0; i < width; ++i)
      bits.push_back(
          circt::comb::ExtractOp::create(builder, loc, bv, i, 1));
    return circt::comb::ConcatOp::create(builder, loc, bits[0],
                                         ArrayRef<Value>(bits).drop_front());
  }

  // parity
  if (auto parity = dyn_cast<ParityOp>(op)) {
    Value bv = map.lookup(parity.getBv());
    if (!bv)
      return {};
    return circt::comb::ParityOp::create(builder, loc, bv);
  }

  // zext
  if (auto zext = dyn_cast<ZextOp>(op)) {
    Value bv = map.lookup(zext.getBv());
    if (!bv)
      return {};
    auto w = getConstantIndex(zext.getWidth());
    if (!w)
      return {};
    return circt::comb::createZExt(builder, loc, bv, (unsigned)*w);
  }

  // sext
  if (auto sext = dyn_cast<SextOp>(op)) {
    Value bv = map.lookup(sext.getBv());
    if (!bv)
      return {};
    auto w = getConstantIndex(sext.getWidth());
    if (!w)
      return {};
    return circt::comb::createOrFoldSExt(builder, loc, bv,
                                         builder.getIntegerType(*w));
  }

  // trunc
  if (auto trunc = dyn_cast<TruncOp>(op)) {
    Value bv = map.lookup(trunc.getBv());
    if (!bv)
      return {};
    auto w = getConstantIndex(trunc.getWidth());
    if (!w)
      return {};
    return circt::comb::ExtractOp::create(builder, loc, bv, 0, (int32_t)*w);
  }

  // to_static: forward the resolved value if types match.
  if (auto toStatic = dyn_cast<ToStaticOp>(op)) {
    Value sv = map.lookup(toStatic.getInput());
    if (!sv || sv.getType() != toStatic.getResult().getType())
      return {};
    return sv;
  }

  return {};
}

} // namespace

void DynToCombPass::runOnOperation() {
  Operation *module = getOperation();
  StaticMap map;
  SmallVector<Operation *> toErase;

  module->walk([&](Operation *op) {
    if (!isa<DynDialect>(op->getDialect()))
      return;

    OpBuilder builder(op);
    Value result = lowerOp(op, builder, map);
    if (!result)
      return;

    // Record the mapping for each !dyn.bits result.
    for (Value r : op->getResults()) {
      if (isa<BitsType>(r.getType()))
        map.insert(r, result);
    }

    // For ops whose result is NOT !dyn.bits (width, icmp, parity, to_static),
    // replace uses directly.
    for (Value r : op->getResults()) {
      if (!isa<BitsType>(r.getType()))
        r.replaceAllUsesWith(result);
    }

    toErase.push_back(op);
  });

  // Materialize dyn.from_static at boundaries where a converted op's
  // !dyn.bits result is still used by an unconverted op. This must happen
  // before erasure so that getNextNode() is valid.
  DenseSet<Operation *> eraseSet(toErase.begin(), toErase.end());
  for (auto *op : toErase) {
    for (Value r : op->getResults()) {
      if (!isa<BitsType>(r.getType()))
        continue;
      bool hasExternalUse = llvm::any_of(r.getUses(), [&](OpOperand &use) {
        return !eraseSet.contains(use.getOwner());
      });
      if (!hasExternalUse)
        continue;
      OpBuilder builder(op->getNextNode());
      Value sv = map.lookup(r);
      Value mat = FromStaticOp::create(builder, r.getLoc(),
                                       BitsType::get(&getContext()), sv);
      r.replaceUsesWithIf(mat, [&](OpOperand &use) {
        return !eraseSet.contains(use.getOwner());
      });
    }
  }

  // Erase converted ops in reverse order (consumers before producers).
  for (auto *op : llvm::reverse(toErase))
    op->erase();
}
