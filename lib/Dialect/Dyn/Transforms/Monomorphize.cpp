#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/Dyn/DynOps.h"
#include "slkit/Dialect/Dyn/DynPasses.h"
#include "slkit/Dialect/Dyn/DynTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/IR/IRMapping.h"
#include "mlir/IR/SymbolTable.h"
#include "mlir/Transforms/GreedyPatternRewriteDriver.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringMap.h"

using namespace mlir;
using namespace slkit::dyn;

namespace slkit {
namespace dyn {
#define GEN_PASS_DEF_DYNMONOMORPHIZE
#include "slkit/Dialect/Dyn/Passes.h.inc"
} // namespace dyn
} // namespace slkit

namespace {

// Describes what is known about one argument at a call site.
struct ArgSpec {
  enum Kind { Unknown, ConstIndex, ConstAPInt, StaticBits };
  Kind kind = Unknown;
  // For ConstIndex: the constant value.
  // For ConstAPInt: the constant value (as APInt).
  // For StaticBits: the static width N.
  Attribute attr;
  // For StaticBits: the concrete iN type.
  IntegerType staticType;
};

// Build a mangled name for a specialization.
static std::string buildMonoName(StringRef baseName,
                                 ArrayRef<ArgSpec> args,
                                 ArrayRef<IntegerType> resultStaticTypes) {
  std::string name = (baseName + "$").str();
  bool first = true;
  for (auto &arg : args) {
    if (arg.kind == ArgSpec::Unknown)
      continue;
    if (!first)
      name += "_";
    first = false;
    switch (arg.kind) {
    case ArgSpec::ConstIndex: {
      auto intAttr = cast<IntegerAttr>(arg.attr);
      llvm::raw_string_ostream os(name);
      os << intAttr.getInt();
      break;
    }
    case ArgSpec::ConstAPInt: {
      auto intAttr = cast<IntegerAttr>(arg.attr);
      llvm::raw_string_ostream os(name);
      os << "c";
      intAttr.getValue().print(os, /*isSigned=*/true);
      break;
    }
    case ArgSpec::StaticBits: {
      llvm::raw_string_ostream os(name);
      os << "i" << arg.staticType.getWidth();
      break;
    }
    case ArgSpec::Unknown:
      break;
    }
  }
  // Encode return type specializations when they differ from args.
  for (auto resTy : resultStaticTypes) {
    if (!resTy)
      continue;
    if (!first)
      name += "_";
    first = false;
    llvm::raw_string_ostream os(name);
    os << "r" << resTy.getWidth();
  }
  return name;
}

// Determine per-result static types from dyn.to_static users at a call site.
// Returns a vector parallel to the call's results. Entries are non-null when
// every user of that result is a dyn.to_static to the same iN type.
static SmallVector<IntegerType> analyzeCallResults(func::CallOp call) {
  SmallVector<IntegerType> resultTypes;
  for (auto result : call.getResults()) {
    if (!isa<BitsType>(result.getType())) {
      resultTypes.push_back(IntegerType());
      continue;
    }
    IntegerType staticTy;
    bool allToStatic = !result.use_empty();
    for (auto &use : result.getUses()) {
      auto toStatic = dyn_cast<ToStaticOp>(use.getOwner());
      if (!toStatic) {
        allToStatic = false;
        break;
      }
      auto ty = cast<IntegerType>(toStatic.getResult().getType());
      if (!staticTy) {
        staticTy = ty;
      } else if (staticTy != ty) {
        allToStatic = false;
        break;
      }
    }
    resultTypes.push_back(allToStatic ? staticTy : IntegerType());
  }
  return resultTypes;
}

// Analyze a call site and determine which arguments are specializable.
static SmallVector<ArgSpec> analyzeCallArgs(func::CallOp call,
                                           func::FuncOp callee) {
  SmallVector<ArgSpec> specs;
  for (auto [i, arg] : llvm::enumerate(call.getOperands())) {
    ArgSpec spec;
    Type paramTy = callee.getArgumentTypes()[i];

    if (isa<IndexType>(paramTy)) {
      if (auto constOp = arg.getDefiningOp<arith::ConstantOp>()) {
        spec.kind = ArgSpec::ConstIndex;
        spec.attr = constOp.getValue();
      }
    } else if (isa<slkit::ap::IntType>(paramTy)) {
      if (auto constOp = arg.getDefiningOp<slkit::ap::ConstantOp>()) {
        spec.kind = ArgSpec::ConstAPInt;
        spec.attr = constOp.getValueAttr();
      }
    } else if (isa<BitsType>(paramTy)) {
      if (auto fromStatic = arg.getDefiningOp<FromStaticOp>()) {
        auto inputTy = cast<IntegerType>(fromStatic.getInput().getType());
        spec.kind = ArgSpec::StaticBits;
        spec.staticType = inputTy;
        spec.attr = IntegerAttr::get(
            IndexType::get(call.getContext()), inputTy.getWidth());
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

// Create a specialized clone of the callee. `resultStaticTypes` is parallel
// to the callee's results: non-null entries indicate that the corresponding
// !dyn.bits return should be rewritten to iN.
static func::FuncOp createSpecializedClone(func::FuncOp callee,
                                           ArrayRef<ArgSpec> args,
                                           ArrayRef<IntegerType> resultStaticTypes,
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
    BlockArgument blockArg = entryBlock.getArgument(i);

    switch (spec.kind) {
    case ArgSpec::ConstIndex: {
      // Insert arith.constant and replace uses.
      Value cst = arith::ConstantOp::create(entryBuilder, loc,
                                             cast<IntegerAttr>(spec.attr));
      blockArg.replaceAllUsesWith(cst);
      argsToErase.push_back(i);
      break;
    }
    case ArgSpec::ConstAPInt: {
      // Insert ap.constant and replace uses.
      auto intAttr = cast<IntegerAttr>(spec.attr);
      Value cst = slkit::ap::ConstantOp::create(
          entryBuilder, loc, blockArg.getType(), intAttr);
      blockArg.replaceAllUsesWith(cst);
      argsToErase.push_back(i);
      break;
    }
    case ArgSpec::StaticBits: {
      // Change the param type from !dyn.bits to iN, insert dyn.from_static.
      blockArg.setType(spec.staticType);
      Value dynVal = FromStaticOp::create(
          entryBuilder, loc, BitsType::get(clone.getContext()),
          blockArg);
      blockArg.replaceAllUsesExcept(dynVal, dynVal.getDefiningOp());
      break;
    }
    case ArgSpec::Unknown:
      break;
    }
  }

  // Erase specialized index/ap.int args from the signature (reverse order).
  for (unsigned idx : argsToErase)
    entryBlock.eraseArgument(idx);

  // Rewrite !dyn.bits return types to iN using per-result static types
  // determined from dyn.to_static users at the call site.
  SmallVector<Type> newResultTypes(clone.getFunctionType().getResults());
  bool hasReturnRewrite = false;
  for (auto [i, resTy] : llvm::enumerate(newResultTypes)) {
    if (i < resultStaticTypes.size() && resultStaticTypes[i]) {
      resTy = resultStaticTypes[i];
      hasReturnRewrite = true;
    }
  }
  if (hasReturnRewrite) {
    clone.walk([&](func::ReturnOp ret) {
      OpBuilder retBuilder(ret);
      SmallVector<Value> newOperands;
      for (auto [i, val] : llvm::enumerate(ret.getOperands())) {
        if (i < resultStaticTypes.size() && resultStaticTypes[i]) {
          Value staticVal = ToStaticOp::create(
              retBuilder, ret.getLoc(), resultStaticTypes[i], val);
          newOperands.push_back(staticVal);
        } else {
          newOperands.push_back(val);
        }
      }
      ret.getOperandsMutable().assign(newOperands);
    });
  }

  // Update the function type with new arg and result types.
  SmallVector<Type> newArgTypes;
  for (auto arg : entryBlock.getArguments())
    newArgTypes.push_back(arg.getType());
  clone.setFunctionType(
      FunctionType::get(clone.getContext(), newArgTypes, newResultTypes));

  symbolTable.insert(clone);
  return clone;
}

// Rewrite a call site to use the specialized clone.
static void rewriteCallSite(func::CallOp call, func::FuncOp specializedFunc,
                             ArrayRef<ArgSpec> args) {
  OpBuilder builder(call);

  // Build the new argument list, skipping specialized index/ap.int args
  // and unwrapping dyn.from_static for StaticBits args.
  SmallVector<Value> newArgs;
  for (auto [i, spec] : llvm::enumerate(args)) {
    Value origArg = call.getOperand(i);
    switch (spec.kind) {
    case ArgSpec::ConstIndex:
    case ArgSpec::ConstAPInt:
      // Drop this argument entirely.
      break;
    case ArgSpec::StaticBits: {
      // Pass the iN value directly (the input to dyn.from_static).
      auto fromStatic = origArg.getDefiningOp<FromStaticOp>();
      newArgs.push_back(fromStatic.getInput());
      break;
    }
    case ArgSpec::Unknown:
      newArgs.push_back(origArg);
      break;
    }
  }

  auto newCall = func::CallOp::create(
      builder, call.getLoc(), specializedFunc, newArgs);

  // Handle result type changes. If a result changed from !dyn.bits to iN,
  // insert dyn.from_static for remaining !dyn.bits users, or directly
  // replace dyn.to_static users.
  for (auto [i, oldResult] : llvm::enumerate(call.getResults())) {
    Value newResult = newCall.getResult(i);
    if (oldResult.getType() == newResult.getType()) {
      oldResult.replaceAllUsesWith(newResult);
    } else if (isa<BitsType>(oldResult.getType()) &&
               isa<IntegerType>(newResult.getType())) {
      // The old call returned !dyn.bits, the new one returns iN.
      // Check if users are dyn.to_static -- if so, replace directly.
      // Otherwise, insert dyn.from_static.
      SmallVector<OpOperand *> toStaticUses;
      SmallVector<OpOperand *> otherUses;
      for (auto &use : oldResult.getUses()) {
        if (auto toStatic = dyn_cast<ToStaticOp>(use.getOwner())) {
          if (toStatic.getResult().getType() == newResult.getType())
            toStaticUses.push_back(&use);
          else
            otherUses.push_back(&use);
        } else {
          otherUses.push_back(&use);
        }
      }
      // Replace dyn.to_static users directly.
      for (auto *use : toStaticUses) {
        auto toStatic = cast<ToStaticOp>(use->getOwner());
        toStatic.getResult().replaceAllUsesWith(newResult);
        toStatic.erase();
      }
      // For other users, insert dyn.from_static.
      if (!otherUses.empty()) {
        Value dynVal = FromStaticOp::create(
            builder, call.getLoc(),
            BitsType::get(call.getContext()), newResult);
        for (auto *use : otherUses)
          use->set(dynVal);
      }
    }
  }

  call.erase();
}

// Collect all functions in bottom-up call graph order.
static SmallVector<func::FuncOp>
getBottomUpOrder(ModuleOp module) {
  // Simple approach: count call depth, process deepest first.
  DenseMap<StringAttr, func::FuncOp> funcMap;
  DenseMap<StringAttr, int> depth;

  for (auto func : module.getOps<func::FuncOp>())
    funcMap[func.getSymNameAttr()] = func;

  // Compute depth: functions that call no other SLKit functions have depth 0.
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

// Check if an scf.if result at index i is sinkable: either a constant index
// per branch, or a !dyn.bits from dyn.from_static with different static widths.
static bool isSinkableResult(scf::IfOp ifOp, unsigned i) {
  auto thenYield = cast<scf::YieldOp>(
      ifOp.getThenRegion().front().getTerminator());
  auto elseYield = cast<scf::YieldOp>(
      ifOp.getElseRegion().front().getTerminator());
  Value thenVal = thenYield.getOperand(i);
  Value elseVal = elseYield.getOperand(i);
  Type resultTy = ifOp.getResult(i).getType();

  // Pattern 1: constant index per branch with different values.
  if (isa<IndexType>(resultTy)) {
    auto thenConst = thenVal.getDefiningOp<arith::ConstantOp>();
    auto elseConst = elseVal.getDefiningOp<arith::ConstantOp>();
    if (thenConst && elseConst &&
        thenConst.getValue() != elseConst.getValue())
      return true;
  }

  // Pattern 2: !dyn.bits from dyn.from_static with different static widths.
  if (isa<BitsType>(resultTy)) {
    auto thenFrom = thenVal.getDefiningOp<FromStaticOp>();
    auto elseFrom = elseVal.getDefiningOp<FromStaticOp>();
    if (thenFrom && elseFrom &&
        thenFrom.getInput().getType() != elseFrom.getInput().getType())
      return true;
  }

  return false;
}

// Phase 2: Intra-function monomorphization.
// Detect scf.if ops that yield per-branch constants (index) or per-branch
// known-width bitvectors (dyn.from_static) and sink dependent code into
// each branch.
static void intraFunctionMonomorphize(func::FuncOp func) {
  // Process one candidate at a time and re-walk, since transforming one
  // scf.if invalidates pointers to other ops in the same block.
  bool changed = true;
  while (changed) {
    changed = false;
    scf::IfOp ifOp;
    func.walk([&](scf::IfOp candidate) {
      for (auto [i, result] : llvm::enumerate(candidate.getResults())) {
        if (isSinkableResult(candidate, i)) {
          ifOp = candidate;
          return WalkResult::interrupt();
        }
      }
      return WalkResult::advance();
    });

    if (!ifOp)
      break;

    // Find all sinkable results.
    SmallVector<unsigned> constIndexResults;
    for (auto [i, result] : llvm::enumerate(ifOp.getResults())) {
      if (isSinkableResult(ifOp, i))
        constIndexResults.push_back(i);
    }

    if (constIndexResults.empty())
      continue;

    // Collect all ops that transitively depend on the constant-index results.
    // For v1, we handle the pattern where these ops extend to the return.
    DenseSet<Operation *> dependentOps;
    SmallVector<Value> worklist;
    for (unsigned idx : constIndexResults)
      worklist.push_back(ifOp.getResult(idx));

    while (!worklist.empty()) {
      Value val = worklist.pop_back_val();
      for (auto &use : val.getUses()) {
        Operation *user = use.getOwner();
        if (dependentOps.insert(user).second) {
          for (Value result : user->getResults())
            worklist.push_back(result);
        }
      }
    }

    // Check if the dependent slice ends at a return.
    bool endsAtReturn = false;
    for (auto *op : dependentOps) {
      if (isa<func::ReturnOp>(op)) {
        endsAtReturn = true;
        break;
      }
    }

    if (!endsAtReturn)
      continue;

    // Verify all uses of the specialized index results are in the dependent
    // set. If any use escapes (e.g., a call that doesn't contribute to the
    // return), we can't safely transform.
    bool allUsesCovered = true;
    for (unsigned idx : constIndexResults) {
      for (auto &use : ifOp.getResult(idx).getUses()) {
        if (!dependentOps.contains(use.getOwner())) {
          allUsesCovered = false;
          break;
        }
      }
      if (!allUsesCovered)
        break;
    }

    if (!allUsesCovered)
      continue;

    // Expand the dependent set to include ops after the scf.if that
    // dependent ops use as operands (backward slice). These must also be
    // sunk so their values dominate inside the branch regions.
    SmallVector<Operation *> backwardWorklist(dependentOps.begin(),
                                              dependentOps.end());
    while (!backwardWorklist.empty()) {
      Operation *op = backwardWorklist.pop_back_val();
      for (Value operand : op->getOperands()) {
        auto *defOp = operand.getDefiningOp();
        if (!defOp || defOp->getBlock() != ifOp->getBlock())
          continue;
        if (!ifOp->isBeforeInBlock(defOp))
          continue;
        if (dependentOps.insert(defOp).second)
          backwardWorklist.push_back(defOp);
      }
    }

    // Collect the ops in program order (topological).
    SmallVector<Operation *> opsToSink;
    for (auto &op : *ifOp->getBlock()) {
      if (&op == ifOp.getOperation())
        continue;
      if (ifOp->isBeforeInBlock(&op) && dependentOps.contains(&op))
        opsToSink.push_back(&op);
    }

    if (opsToSink.empty())
      continue;

    // Find the return op in the dependent set.
    func::ReturnOp returnOp = nullptr;
    for (auto *op : opsToSink) {
      if (auto ret = dyn_cast<func::ReturnOp>(op)) {
        returnOp = ret;
        break;
      }
    }

    if (!returnOp)
      continue;

    // Build a new scf.if that yields the return values directly.
    // Each branch gets the original branch content plus cloned dependent ops.
    auto thenYield = cast<scf::YieldOp>(
        ifOp.getThenRegion().front().getTerminator());
    auto elseYield = cast<scf::YieldOp>(
        ifOp.getElseRegion().front().getTerminator());

    // Helper: clone original branch ops + dependent ops into a block,
    // returning the values to yield.
    auto buildBranch = [&](Region &origRegion, scf::YieldOp origYield,
                           OpBuilder &builder) -> SmallVector<Value> {
      IRMapping mapping;
      // Clone original branch ops (before the yield).
      for (auto &op : origRegion.front().without_terminator())
        builder.clone(op, mapping);

      // Map scf.if results to the yielded values from this branch.
      for (auto [i, result] : llvm::enumerate(ifOp.getResults()))
        mapping.map(result,
                    mapping.lookupOrDefault(origYield.getOperand(i)));

      // Clone dependent ops.
      SmallVector<Value> yieldVals;
      for (auto *op : opsToSink) {
        if (isa<func::ReturnOp>(op)) {
          for (Value v : op->getOperands())
            yieldVals.push_back(mapping.lookupOrDefault(v));
        } else {
          builder.clone(*op, mapping);
        }
      }
      return yieldVals;
    };

    OpBuilder ifBuilder(ifOp);
    auto newIf = scf::IfOp::create(
        ifBuilder, ifOp.getLoc(), ifOp.getCondition(),
        [&](OpBuilder &b, Location loc) {
          auto vals = buildBranch(ifOp.getThenRegion(), thenYield, b);
          scf::YieldOp::create(b, loc, vals);
        },
        [&](OpBuilder &b, Location loc) {
          auto vals = buildBranch(ifOp.getElseRegion(), elseYield, b);
          scf::YieldOp::create(b, loc, vals);
        });

    // Create a new return using the new scf.if results.
    OpBuilder retBuilder(returnOp);
    func::ReturnOp::create(retBuilder, returnOp.getLoc(), newIf.getResults());

    // Erase old ops in reverse topological order: return first (no results),
    // then dependent ops from last to first, then the scf.if. Each op's
    // users have already been erased by the time we reach it.
    returnOp.erase();
    for (auto *op : llvm::reverse(opsToSink)) {
      if (op != returnOp.getOperation())
        op->erase();
    }
    ifOp.erase();
    changed = true;
  }
}

struct MonomorphizePass
    : public slkit::dyn::impl::DynMonomorphizeBase<MonomorphizePass> {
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

  // Phase 1: Inter-function monomorphization.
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
      SmallVector<IntegerType> resultStaticTypes;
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
        auto resultTypes = analyzeCallResults(call);
        bool hasResultSpec = llvm::any_of(
            resultTypes, [](IntegerType t) { return !!t; });
        if (!hasSpecializableArg(args) && !hasResultSpec)
          return;

        std::string name =
            buildMonoName(callee.getSymName(), args, resultTypes);
        callSpecs.push_back({call, callee, std::move(args),
                             std::move(resultTypes), std::move(name)});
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

        specialized = createSpecializedClone(
            cs.callee, cs.args, cs.resultStaticTypes, cs.mangledName,
            symbolTable);
        specCache[cs.mangledName] = specialized;
        specCount[cs.callee.getSymNameAttr()]++;
        changed = true;
      }

      rewriteCallSite(cs.call, specialized, cs.args);
    }

    // Fold constants exposed by substitution (e.g., ap.subi of two constants
    // from substituted type parameters) so the next iteration can see constant
    // arguments at transitive call sites.
    if (changed) {
      RewritePatternSet patterns(&getContext());
      for (RegisteredOperationName op : getContext().getRegisteredOperations())
        op.getCanonicalizationPatterns(patterns, &getContext());
      (void)applyPatternsGreedily(module, std::move(patterns));
    }
  }

  // Phase 2: Intra-function monomorphization.
  for (auto func : module.getOps<func::FuncOp>())
    intraFunctionMonomorphize(func);
}
