#include "slkit/Dialect/AP/APUtils.h"

using namespace mlir;
using namespace slkit::ap;

std::optional<int64_t> slkit::ap::getConstantInt(Value v) {
  auto constOp = v.getDefiningOp<ConstantOp>();
  if (!constOp)
    return std::nullopt;
  APInt val = constOp.getValue();
  if (val.getSignificantBits() > 64)
    return std::nullopt;
  return val.getSExtValue();
}

bool slkit::ap::getStaticBounds(ConstrainOp constrainOp,
                                 int64_t &lo, int64_t &hi) {
  lo = INT64_MAX;
  hi = INT64_MIN;
  for (Value v : constrainOp.getExactValues()) {
    auto c = getConstantInt(v);
    if (!c)
      return false;
    lo = std::min(lo, *c);
    hi = std::max(hi, *c);
  }
  auto rangeBounds = constrainOp.getRangeBounds();
  for (unsigned i = 0; i < rangeBounds.size(); i += 2) {
    auto rlo = getConstantInt(rangeBounds[i]);
    auto rhi = getConstantInt(rangeBounds[i + 1]);
    if (!rlo || !rhi)
      return false;
    lo = std::min(lo, *rlo);
    hi = std::max(hi, *rhi);
  }
  return lo <= hi;
}

unsigned slkit::ap::getMinWidth(int64_t lo, int64_t hi) {
  unsigned loBits = APInt(64, lo, true).getSignificantBits();
  unsigned hiBits = APInt(64, hi, true).getSignificantBits();
  return std::max(std::max(loBits, hiBits), 1u);
}

bool slkit::ap::enumerateConstrainValues(ConstrainOp constrainOp,
                                          unsigned maxValues,
                                          SmallVectorImpl<int64_t> &values) {
  for (Value v : constrainOp.getExactValues()) {
    auto c = getConstantInt(v);
    if (!c)
      return false;
    values.push_back(*c);
    if (values.size() > maxValues)
      return false;
  }
  auto rangeBounds = constrainOp.getRangeBounds();
  for (unsigned i = 0; i < rangeBounds.size(); i += 2) {
    auto lo = getConstantInt(rangeBounds[i]);
    auto hi = getConstantInt(rangeBounds[i + 1]);
    if (!lo || !hi)
      return false;
    for (int64_t v = *lo; v <= *hi; ++v) {
      values.push_back(v);
      if (values.size() > maxValues)
        return false;
    }
  }
  return !values.empty();
}
