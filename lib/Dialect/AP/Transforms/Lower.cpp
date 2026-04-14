#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APPasses.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "slkit/Dialect/AP/APUtils.h"
#include "circt/Dialect/Comb/CombOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/IR/SymbolTable.h"
#include "mlir/Transforms/GreedyPatternRewriteDriver.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"

using namespace mlir;
using namespace slkit::ap;

namespace slkit {
namespace ap {
#define GEN_PASS_DEF_APLOWER
#include "slkit/Dialect/AP/Passes.h.inc"
} // namespace ap
} // namespace slkit

namespace {

struct LowerPass : public slkit::ap::impl::APLowerBase<LowerPass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void LowerPass::runOnOperation() {
  // TODO: Implement APLower pass.
  // See docs/APLower.md for the design.
}
