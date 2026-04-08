//===- FullyInline.cpp - Aggressive function inlining --------------------===//
//
// This pass inlines all function calls found in the module, walking all
// nested regions. It performs a single pass (one level of inlining).
// External declarations (functions without bodies) are left as-is.
// Any non-external call that cannot be inlined produces an error.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Transforms/Passes.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/IRMapping.h"
#include "mlir/Transforms/InliningUtils.h"

using namespace mlir;

namespace {

struct FullyInlinePass
    : public PassWrapper<FullyInlinePass, OperationPass<ModuleOp>> {

  StringRef getArgument() const override { return "fully-inline"; }
  StringRef getDescription() const override {
    return "Inline all function calls (one level)";
  }

  void runOnOperation() override {
    ModuleOp module = getOperation();
    SymbolTableCollection symbolTable;
    auto *ctx = &getContext();

    InlinerInterface inlinerIface(ctx);

    // Collect all call ops, walking all nested regions.
    SmallVector<func::CallOp> calls;
    module.walk([&](func::CallOp call) { calls.push_back(call); });

    for (func::CallOp call : calls) {
      // Skip if already erased by a prior inlining in this pass.
      if (!call->getParentOp())
        continue;

      auto callee = dyn_cast_or_null<func::FuncOp>(
          symbolTable.lookupSymbolIn(module, call.getCalleeAttr()));
      if (!callee || callee.isDeclaration())
        continue;

      auto cloneCallback = [](OpBuilder &builder, Region *src,
                              Block *inlineBlock, Block *postInsertBlock,
                              IRMapping &mapper, bool shouldClone) {
        if (shouldClone) {
          src->cloneInto(inlineBlock->getParent(), postInsertBlock->getIterator(),
                         mapper);
        }
      };
      if (failed(inlineCall(inlinerIface, cloneCallback, call,
                            cast<CallableOpInterface>(*callee),
                            callee.getCallableRegion(),
                            /*shouldCloneInlinedRegion=*/true))) {
        call.emitError("failed to inline call to '")
            << call.getCallee() << "'";
        return signalPassFailure();
      }

      if (call->use_empty())
        call->erase();
    }
  }
};

} // namespace

namespace aslkit {

std::unique_ptr<Pass> createFullyInlinePass() {
  return std::make_unique<FullyInlinePass>();
}

} // namespace aslkit
