//===- GlobalConstProp.cpp - Promote unwritten globals to constants -------===//
//
// If a global has an initializer and is never written in the module,
// replace all read_global ops with a copy of the initializer.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Transforms/Passes.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/IRMapping.h"
#include "llvm/ADT/StringSet.h"

using namespace mlir;

namespace {

struct GlobalConstPropPass
    : public PassWrapper<GlobalConstPropPass, OperationPass<ModuleOp>> {

  StringRef getArgument() const override { return "asl-global-const-prop"; }
  StringRef getDescription() const override {
    return "Promote never-written globals to constants";
  }

  void runOnOperation() override {
    ModuleOp module = getOperation();

    // Collect all globals that are written.
    llvm::StringSet<> writtenSet;
    module.walk([&](aslkit::asl::WriteGlobalOp op) {
      writtenSet.insert(op.getGlobalName());
    });

    // Collect globals with initializers that are never written.
    llvm::StringMap<aslkit::asl::GlobalOp> constGlobals;
    module.walk([&](aslkit::asl::GlobalOp op) {
      if (op.getInitializer().empty())
        return;
      if (writtenSet.count(op.getSymName()))
        return;
      constGlobals[op.getSymName()] = op;
    });

    if (constGlobals.empty())
      return;

    // Replace read_global ops with cloned initializer values.
    OpBuilder builder(&getContext());
    module.walk([&](aslkit::asl::ReadGlobalOp readOp) {
      auto it = constGlobals.find(readOp.getGlobalName());
      if (it == constGlobals.end())
        return;

      auto globalOp = it->second;
      auto &initRegion = globalOp.getInitializer();
      auto &initBlock = initRegion.front();

      // Find the yield op.
      auto yieldOp =
          cast<aslkit::asl::GlobalYieldOp>(initBlock.getTerminator());

      // Clone the initializer ops before the read_global.
      IRMapping mapping;
      builder.setInsertionPoint(readOp);
      for (auto &op : initBlock.without_terminator())
        builder.clone(op, mapping);

      // Replace the read with the yielded value (mapped through clone).
      Value replacement = mapping.lookupOrDefault(yieldOp.getValue());
      readOp.replaceAllUsesWith(replacement);
      readOp.erase();
    });
  }
};

} // namespace

std::unique_ptr<Pass> aslkit::createGlobalConstPropPass() {
  return std::make_unique<GlobalConstPropPass>();
}
