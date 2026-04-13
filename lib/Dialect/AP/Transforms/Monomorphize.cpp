#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APPasses.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/SymbolTable.h"
#include "mlir/Transforms/GreedyPatternRewriteDriver.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringMap.h"

using namespace mlir;
using namespace slkit::ap;

namespace slkit {
namespace ap {
#define GEN_PASS_DEF_APMONOMORPHIZE
#include "slkit/Dialect/AP/Passes.h.inc"
} // namespace ap
} // namespace slkit

namespace {

// Describes what is known about one argument at a call site.
struct ArgSpec {
  enum Kind { Unknown, ConstAPInt };
  Kind kind = Unknown;
  // For ConstAPInt: the constant value attribute.
  IntegerAttr attr;
};

// Build a mangled name for a specialization.
static std::string buildMonoName(StringRef baseName, ArrayRef<ArgSpec> args) {
  std::string name = (baseName + "$").str();
  bool first = true;
  for (auto &arg : args) {
    if (arg.kind == ArgSpec::Unknown)
      continue;
    if (!first)
      name += "_";
    first = false;
    llvm::raw_string_ostream os(name);
    arg.attr.getValue().print(os, /*isSigned=*/true);
  }
  return name;
}

// Analyze a call site and determine which arguments are specializable.
static SmallVector<ArgSpec> analyzeCallArgs(func::CallOp call,
                                           func::FuncOp callee) {
  SmallVector<ArgSpec> specs;
  for (auto [i, arg] : llvm::enumerate(call.getOperands())) {
    ArgSpec spec;
    Type paramTy = callee.getArgumentTypes()[i];

    if (isa<IntType>(paramTy)) {
      if (auto constOp = arg.getDefiningOp<ConstantOp>()) {
        spec.kind = ArgSpec::ConstAPInt;
        spec.attr = constOp.getValueAttr();
      }
    }

    specs.push_back(spec);
  }
  return specs;
}

// Check if any argument is specializable.
static bool hasSpecializableArg(ArrayRef<ArgSpec> args) {
  return llvm::any_of(args,
                      [](const ArgSpec &a) { return a.kind != ArgSpec::Unknown; });
}

// Create a specialized clone of the callee.
static func::FuncOp createSpecializedClone(func::FuncOp callee,
                                           ArrayRef<ArgSpec> args,
                                           StringRef newName,
                                           SymbolTable &symbolTable) {
  OpBuilder builder(callee);
  auto clone = cast<func::FuncOp>(callee->clone());
  clone.setSymName(newName);
  clone.setPrivate();

  Block &entryBlock = clone.getBody().front();
  OpBuilder entryBuilder = OpBuilder::atBlockBegin(&entryBlock);
  Location loc = clone.getLoc();

  // Track which block args to erase (highest index first so that erasing
  // doesn't invalidate earlier indices).
  SmallVector<unsigned> argsToErase;

  for (int i = args.size() - 1; i >= 0; --i) {
    const ArgSpec &spec = args[i];
    if (spec.kind != ArgSpec::ConstAPInt)
      continue;

    BlockArgument blockArg = entryBlock.getArgument(i);

    // Insert ap.constant and replace uses.
    Value cst = ConstantOp::create(entryBuilder, loc, blockArg.getType(),
                                   spec.attr);
    blockArg.replaceAllUsesWith(cst);
    argsToErase.push_back(i);
  }

  // Erase specialized args from the signature (reverse order).
  for (unsigned idx : argsToErase)
    entryBlock.eraseArgument(idx);

  // Update the function type.
  SmallVector<Type> newArgTypes;
  for (auto arg : entryBlock.getArguments())
    newArgTypes.push_back(arg.getType());
  clone.setFunctionType(FunctionType::get(clone.getContext(), newArgTypes,
                                          clone.getFunctionType().getResults()));

  symbolTable.insert(clone);
  return clone;
}

// Rewrite a call site to use the specialized clone.
static void rewriteCallSite(func::CallOp call, func::FuncOp specializedFunc,
                             ArrayRef<ArgSpec> args) {
  OpBuilder builder(call);

  // Build the new argument list, skipping specialized ap.int args.
  SmallVector<Value> newArgs;
  for (auto [i, spec] : llvm::enumerate(args)) {
    if (spec.kind == ArgSpec::ConstAPInt)
      continue;
    newArgs.push_back(call.getOperand(i));
  }

  auto newCall =
      func::CallOp::create(builder, call.getLoc(), specializedFunc, newArgs);

  for (auto [oldResult, newResult] :
       llvm::zip(call.getResults(), newCall.getResults()))
    oldResult.replaceAllUsesWith(newResult);

  call.erase();
}

// Collect all functions in bottom-up call graph order.
static SmallVector<func::FuncOp> getBottomUpOrder(ModuleOp module) {
  DenseMap<StringAttr, func::FuncOp> funcMap;
  DenseMap<StringAttr, int> depth;

  for (auto func : module.getOps<func::FuncOp>())
    funcMap[func.getSymNameAttr()] = func;

  std::function<int(StringAttr)> computeDepth = [&](StringAttr name) -> int {
    auto it = depth.find(name);
    if (it != depth.end())
      return it->second;
    depth[name] = 0; // Cycle breaker.
    auto funcOp = funcMap.lookup(name);
    if (!funcOp)
      return 0;
    int maxCalleeDepth = -1;
    funcOp.walk([&](func::CallOp call) {
      auto calleeName = call.getCalleeAttr().getAttr();
      if (funcMap.count(calleeName))
        maxCalleeDepth = std::max(maxCalleeDepth, computeDepth(calleeName));
    });
    depth[name] = maxCalleeDepth + 1;
    return maxCalleeDepth + 1;
  };

  for (auto &[name, _] : funcMap)
    computeDepth(name);

  SmallVector<func::FuncOp> result;
  for (auto func : module.getOps<func::FuncOp>())
    result.push_back(func);

  llvm::sort(result, [&](func::FuncOp a, func::FuncOp b) {
    return depth[a.getSymNameAttr()] < depth[b.getSymNameAttr()];
  });
  return result;
}

struct MonomorphizePass
    : public slkit::ap::impl::APMonomorphizeBase<MonomorphizePass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void MonomorphizePass::runOnOperation() {
  ModuleOp module = getOperation();
  SymbolTable symbolTable(module);

  // Track specialization counts per original function.
  DenseMap<StringAttr, unsigned> specCount;
  // Deduplication: mangled name -> specialized func.
  llvm::StringMap<func::FuncOp> specCache;

  // Iterate until no more specializations are created (handles transitive
  // specialization through call chains).
  bool changed = true;
  while (changed) {
    changed = false;

    // Collect all call sites that need specialization.
    struct CallSpec {
      func::CallOp call;
      func::FuncOp callee;
      SmallVector<ArgSpec> args;
      std::string mangledName;
    };
    SmallVector<CallSpec> callSpecs;

    for (auto func : getBottomUpOrder(module)) {
      func.walk([&](func::CallOp call) {
        auto calleeName = call.getCalleeAttr().getAttr();
        auto callee = symbolTable.lookup<func::FuncOp>(calleeName);
        if (!callee || callee.isDeclaration())
          return;

        auto args = analyzeCallArgs(call, callee);
        if (!hasSpecializableArg(args))
          return;

        std::string name = buildMonoName(callee.getSymName(), args);
        callSpecs.push_back(
            {call, callee, std::move(args), std::move(name)});
      });
    }

    for (auto &cs : callSpecs) {
      // Check dedup cache.
      func::FuncOp specialized;
      auto cacheIt = specCache.find(cs.mangledName);
      if (cacheIt != specCache.end()) {
        specialized = cacheIt->second;
      } else {
        // Check specialization limit.
        if (specCount[cs.callee.getSymNameAttr()] >=
            maxSpecializationsPerFunction)
          continue;

        specialized = createSpecializedClone(cs.callee, cs.args,
                                             cs.mangledName, symbolTable);
        specCache[cs.mangledName] = specialized;
        specCount[cs.callee.getSymNameAttr()]++;
        changed = true;
      }

      rewriteCallSite(cs.call, specialized, cs.args);
    }

    // Fold constants exposed by substitution so the next iteration can see
    // constant arguments at transitive call sites.
    if (changed) {
      RewritePatternSet patterns(&getContext());
      for (RegisteredOperationName op : getContext().getRegisteredOperations())
        op.getCanonicalizationPatterns(patterns, &getContext());
      (void)applyPatternsGreedily(module, std::move(patterns));
    }
  }
}
