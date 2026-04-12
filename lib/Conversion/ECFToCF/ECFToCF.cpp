#include "slkit/Conversion/ConversionPasses.h"
#include "slkit/Dialect/ECF/ECFOps.h"
#include "slkit/Dialect/Var/VarOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"

using namespace mlir;
using namespace slkit;

namespace slkit {
#define GEN_PASS_DEF_ECFTOCF
#include "slkit/Conversion/Passes.h.inc"
} // namespace slkit

namespace {

// Compute the transitive set of functions that may throw an exception.
// A function may throw if it directly contains an ecf.throw, or if it calls
// a function that may throw.
DenseSet<StringAttr> computeMayThrowSet(ModuleOp module) {
  DenseMap<StringAttr, SmallVector<StringAttr>> callees;
  DenseSet<StringAttr> directlyThrows;

  for (auto func : module.getOps<func::FuncOp>()) {
    auto name = func.getSymNameAttr();
    callees[name] = {};
    func.walk([&](Operation *op) {
      if (isa<ecf::ThrowOp>(op))
        directlyThrows.insert(name);
      if (auto call = dyn_cast<func::CallOp>(op))
        callees[name].push_back(call.getCalleeAttr().getAttr());
    });
  }

  // Fixed-point: propagate may-throw through the call graph.
  DenseSet<StringAttr> mayThrow = directlyThrows;
  bool changed = true;
  while (changed) {
    changed = false;
    for (auto &[funcName, funcCallees] : callees) {
      if (mayThrow.contains(funcName))
        continue;
      for (auto callee : funcCallees) {
        if (mayThrow.contains(callee)) {
          mayThrow.insert(funcName);
          changed = true;
          break;
        }
      }
    }
  }
  return mayThrow;
}

struct ExceptionTypeInfo {
  int32_t tag;
  Type payloadType;
};

// Create a poison or zero value suitable as a placeholder for the given type.
Value createDefaultValue(OpBuilder &builder, Location loc, Type type) {
  if (auto intType = dyn_cast<IntegerType>(type))
    return arith::ConstantOp::create(builder, loc,
                                     builder.getIntegerAttr(intType, 0));
  auto attr = builder.getZeroAttr(type);
  if (attr)
    return arith::ConstantOp::create(builder, loc, attr);
  return ub::PoisonOp::create(builder, loc, type);
}

struct ECFToCFPass : public slkit::impl::ECFToCFBase<ECFToCFPass> {
  using Base::Base;
  void runOnOperation() override;

private:
  DenseMap<StringAttr, ExceptionTypeInfo>
  collectExceptionTypes(ModuleOp module);

  void createExceptionGlobals(
      OpBuilder &builder, ModuleOp module,
      const DenseMap<StringAttr, ExceptionTypeInfo> &excTypes);

  void lowerTryOp(ecf::TryOp tryOp, Block *propagationTarget,
                  const DenseMap<StringAttr, ExceptionTypeInfo> &excTypes,
                  const DenseSet<StringAttr> &mayThrow);

  void lowerTopLevelThrow(
      ecf::ThrowOp throwOp,
      const DenseMap<StringAttr, ExceptionTypeInfo> &excTypes,
      Block *funcExitBlock);

  void insertGuards(ArrayRef<Block *> blocks, Block *guardTarget,
                    const DenseSet<StringAttr> &mayThrow);

  Block *createFuncExitBlock(func::FuncOp func);

  void replaceThrowWithGlobalWrites(
      ecf::ThrowOp throwOp, Block *target,
      const DenseMap<StringAttr, ExceptionTypeInfo> &excTypes);
};

} // namespace

DenseMap<StringAttr, ExceptionTypeInfo>
ECFToCFPass::collectExceptionTypes(ModuleOp module) {
  DenseMap<StringAttr, ExceptionTypeInfo> result;
  int32_t nextTag = 0;

  auto addType = [&](StringAttr name, Type payloadType) {
    if (result.count(name))
      return;
    result[name] = {nextTag++, payloadType};
  };

  module.walk([&](ecf::ThrowOp throwOp) {
    addType(throwOp.getNameAttr().getAttr(), throwOp.getPayload().getType());
  });

  module.walk([&](ecf::TryOp tryOp) {
    ArrayAttr catchTypes = tryOp.getCatchTypes();
    for (unsigned i = 0, n = catchTypes.size(); i < n; ++i) {
      auto name = cast<FlatSymbolRefAttr>(catchTypes[i]).getAttr();
      Type payloadType =
          tryOp.getHandlers()[i].front().getArgument(0).getType();
      addType(name, payloadType);
    }
  });

  return result;
}

void ECFToCFPass::createExceptionGlobals(
    OpBuilder &builder, ModuleOp module,
    const DenseMap<StringAttr, ExceptionTypeInfo> &excTypes) {
  builder.setInsertionPointToStart(module.getBody());
  Location loc = module.getLoc();

  auto createGlobalWithInit = [&](StringRef name, Type type,
                                   TypedAttr init) {
    auto global = var::GlobalOp::create(builder, loc, name, type);
    SymbolTable::setSymbolVisibility(global, SymbolTable::Visibility::Private);
    OpBuilder::InsertionGuard guard(builder);
    builder.createBlock(&global.getInitRegion());
    Value initVal = arith::ConstantOp::create(builder, loc, init);
    var::YieldOp::create(builder, loc, initVal);
  };

  createGlobalWithInit("__ecf_have_exception", builder.getI1Type(),
                       builder.getBoolAttr(false));
  createGlobalWithInit("__ecf_exception_tag", builder.getI32Type(),
                       builder.getI32IntegerAttr(0));

  for (auto &[name, info] : excTypes) {
    std::string globalName = ("__ecf_payload_" + name.strref()).str();
    auto global = var::GlobalOp::create(builder, loc, globalName,
                                        info.payloadType);
    SymbolTable::setSymbolVisibility(global, SymbolTable::Visibility::Private);
  }
}

void ECFToCFPass::replaceThrowWithGlobalWrites(
    ecf::ThrowOp throwOp, Block *target,
    const DenseMap<StringAttr, ExceptionTypeInfo> &excTypes) {
  OpBuilder builder(throwOp);
  Location loc = throwOp.getLoc();

  auto name = throwOp.getNameAttr().getAttr();
  const ExceptionTypeInfo &info = excTypes.find(name)->second;

  Value trueVal =
      arith::ConstantOp::create(builder, loc, builder.getBoolAttr(true));
  var::GlobalWriteOp::create(builder, loc, "__ecf_have_exception", trueVal);

  Value tagVal = arith::ConstantOp::create(
      builder, loc, builder.getI32IntegerAttr(info.tag));
  var::GlobalWriteOp::create(builder, loc, "__ecf_exception_tag", tagVal);

  std::string payloadGlobalName =
      ("__ecf_payload_" + name.strref()).str();
  var::GlobalWriteOp::create(builder, loc, payloadGlobalName,
                             throwOp.getPayload());

  cf::BranchOp::create(builder, loc, target);
  throwOp.erase();
}

void ECFToCFPass::insertGuards(ArrayRef<Block *> blocks, Block *guardTarget,
                               const DenseSet<StringAttr> &mayThrow) {
  for (Block *block : blocks) {
    SmallVector<func::CallOp> throwingCalls;
    for (auto &op : *block) {
      if (auto call = dyn_cast<func::CallOp>(&op))
        if (mayThrow.contains(call.getCalleeAttr().getAttr()))
          throwingCalls.push_back(call);
    }

    // Process in reverse so earlier calls aren't affected by later splits.
    for (auto call : llvm::reverse(throwingCalls)) {
      Block *callBlock = call->getBlock();
      Block *continueBlock = callBlock->splitBlock(call->getNextNode());

      OpBuilder builder(callBlock, callBlock->end());
      Location loc = call.getLoc();
      Value haveExc = var::GlobalReadOp::create(builder, loc,
                                                builder.getI1Type(),
                                                "__ecf_have_exception");
      cf::CondBranchOp::create(builder, loc, haveExc, guardTarget,
                               continueBlock);
    }
  }
}

Block *ECFToCFPass::createFuncExitBlock(func::FuncOp func) {
  Block *exitBlock = new Block();
  func.getBody().push_back(exitBlock);

  OpBuilder builder(exitBlock, exitBlock->begin());
  Location loc = func.getLoc();

  SmallVector<Value> returnValues;
  for (Type retType : func.getResultTypes())
    returnValues.push_back(createDefaultValue(builder, loc, retType));

  func::ReturnOp::create(builder, loc, returnValues);
  return exitBlock;
}

void ECFToCFPass::lowerTryOp(
    ecf::TryOp tryOp, Block *propagationTarget,
    const DenseMap<StringAttr, ExceptionTypeInfo> &excTypes,
    const DenseSet<StringAttr> &mayThrow) {

  Location loc = tryOp.getLoc();
  Block *parentBlock = tryOp->getBlock();
  Region &parentRegion = *parentBlock->getParent();

  // Split the block after the tryOp to create the continuation block.
  Block *continuation = parentBlock->splitBlock(tryOp->getNextNode());

  // If the try produces results, the continuation takes them as block args.
  for (unsigned i = 0; i < tryOp.getNumResults(); ++i)
    continuation->addArgument(tryOp.getResult(i).getType(), loc);

  // Replace uses of tryOp results with continuation block arguments.
  for (unsigned i = 0; i < tryOp.getNumResults(); ++i)
    tryOp.getResult(i).replaceAllUsesWith(continuation->getArgument(i));

  // Create the dispatch block.
  Block *dispatchBlock = new Block();
  parentRegion.push_back(dispatchBlock);

  // Save the body entry block before any nested lowering modifies the region.
  Block *bodyEntry = &tryOp.getBody().front();

  // Recursively lower any nested ecf.try ops in the body.
  SmallVector<ecf::TryOp> nestedTries;
  tryOp.getBody().walk([&](ecf::TryOp nested) {
    nestedTries.push_back(nested);
  });
  for (auto nested : nestedTries)
    lowerTryOp(nested, dispatchBlock, excTypes, mayThrow);

  // Collect ALL body blocks after nested lowering. Nested lowering may have
  // split original blocks (creating new continuations) and added dispatch/
  // handler blocks. We need to process terminators and insert guards in all
  // of them.
  SmallVector<Block *> allBodyBlocks;
  for (Block &b : tryOp.getBody())
    allBodyBlocks.push_back(&b);

  // Splice all body blocks into parent region after parentBlock.
  auto insertPt = std::next(parentBlock->getIterator());
  parentRegion.getBlocks().splice(insertPt, tryOp.getBody().getBlocks());

  // Branch from parentBlock into the body entry.
  {
    OpBuilder builder(parentBlock, parentBlock->end());
    cf::BranchOp::create(builder, loc, bodyEntry);
  }

  // Process ALL body blocks: replace ecf.yield and ecf.throw terminators.
  for (Block *bodyBlock : allBodyBlocks) {
    Operation *terminator = bodyBlock->getTerminator();
    if (auto yieldOp = dyn_cast<ecf::YieldOp>(terminator)) {
      OpBuilder builder(yieldOp);
      SmallVector<Value> yieldValues(yieldOp.getResults());
      cf::BranchOp::create(builder, yieldOp.getLoc(), continuation,
                           yieldValues);
      yieldOp.erase();
    } else if (auto throwOp = dyn_cast<ecf::ThrowOp>(terminator)) {
      replaceThrowWithGlobalWrites(throwOp, dispatchBlock, excTypes);
    }
  }

  // Insert guards in all body blocks. We use allBodyBlocks (not
  // originalBodyBlocks) because nested try lowering may have split original
  // blocks, moving calls into new continuation blocks that also need guards.
  // Blocks produced by the nested try's own lowering (dispatch, handlers)
  // may get redundant guards, but this is harmless.
  insertGuards(allBodyBlocks, dispatchBlock, mayThrow);

  // Build dispatch logic and inline handlers.
  ArrayAttr catchTypes = tryOp.getCatchTypes();
  unsigned numCatch = catchTypes.size();
  bool hasOtherwise = tryOp.getHasOtherwise().has_value();

  SmallVector<Block *> handlerEntries;
  for (unsigned i = 0; i < numCatch + (hasOtherwise ? 1 : 0); ++i) {
    Region &handlerRegion = tryOp.getHandlers()[i];
    bool isOtherwise = hasOtherwise && (i == numCatch);

    // Recursively lower nested ecf.try ops in handler.
    SmallVector<ecf::TryOp> handlerNestedTries;
    handlerRegion.walk([&](ecf::TryOp nested) {
      handlerNestedTries.push_back(nested);
    });
    for (auto nested : handlerNestedTries)
      lowerTryOp(nested, propagationTarget, excTypes, mayThrow);

    // Move handler blocks into parent region.
    SmallVector<Block *> handlerBlocks;
    for (Block &b : handlerRegion)
      handlerBlocks.push_back(&b);

    parentRegion.getBlocks().splice(parentRegion.end(),
                                   handlerRegion.getBlocks());

    // Prepend clear-exception + payload-read to the handler's first block.
    Block *firstBlock = handlerBlocks.front();
    OpBuilder handlerBuilder(firstBlock, firstBlock->begin());

    Value falseVal = arith::ConstantOp::create(handlerBuilder, loc,
                                               handlerBuilder.getBoolAttr(false));
    var::GlobalWriteOp::create(handlerBuilder, loc, "__ecf_have_exception",
                               falseVal);

    if (!isOtherwise) {
      auto excName = cast<FlatSymbolRefAttr>(catchTypes[i]).getAttr();
      const ExceptionTypeInfo &info = excTypes.find(excName)->second;
      std::string payloadGlobalName =
          ("__ecf_payload_" + excName.strref()).str();
      Value payloadVal = var::GlobalReadOp::create(
          handlerBuilder, loc, info.payloadType, payloadGlobalName);
      firstBlock->getArgument(0).replaceAllUsesWith(payloadVal);
      firstBlock->eraseArgument(0);
    }

    handlerEntries.push_back(firstBlock);

    // Process handler terminators.
    for (Block *hBlock : handlerBlocks) {
      Operation *terminator = hBlock->getTerminator();
      if (auto yieldOp = dyn_cast<ecf::YieldOp>(terminator)) {
        OpBuilder builder(yieldOp);
        SmallVector<Value> yieldValues(yieldOp.getResults());
        cf::BranchOp::create(builder, yieldOp.getLoc(), continuation,
                             yieldValues);
        yieldOp.erase();
      } else if (auto throwOp = dyn_cast<ecf::ThrowOp>(terminator)) {
        // Throw in handler propagates to the enclosing try's propagation
        // target (outer dispatch or function exit block).
        replaceThrowWithGlobalWrites(throwOp, propagationTarget, excTypes);
      }
    }

    // Insert guards in handler blocks (targeting propagation).
    insertGuards(handlerBlocks, propagationTarget, mayThrow);
  }

  // Build the dispatch chain in the dispatch block. Each catch handler is
  // checked in order; on no match the exception propagates.
  {
    OpBuilder builder(dispatchBlock, dispatchBlock->begin());

    Value tag;
    if (numCatch > 0)
      tag = var::GlobalReadOp::create(builder, loc, builder.getI32Type(),
                                      "__ecf_exception_tag");

    for (unsigned i = 0; i < numCatch; ++i) {
      auto excName = cast<FlatSymbolRefAttr>(catchTypes[i]).getAttr();
      const ExceptionTypeInfo &info = excTypes.find(excName)->second;

      Value excTag = arith::ConstantOp::create(
          builder, loc, builder.getI32IntegerAttr(info.tag));
      Value isMatch = arith::CmpIOp::create(
          builder, loc, arith::CmpIPredicate::eq, tag, excTag);

      Block *nextCheck = new Block();
      parentRegion.push_back(nextCheck);
      cf::CondBranchOp::create(builder, loc, isMatch, handlerEntries[i],
                               nextCheck);
      builder.setInsertionPointToStart(nextCheck);
    }

    // After all catch checks: otherwise handler or propagation.
    if (hasOtherwise)
      cf::BranchOp::create(builder, loc, handlerEntries[numCatch]);
    else
      cf::BranchOp::create(builder, loc, propagationTarget);
  }

  tryOp.erase();
}

void ECFToCFPass::lowerTopLevelThrow(
    ecf::ThrowOp throwOp,
    const DenseMap<StringAttr, ExceptionTypeInfo> &excTypes,
    Block *funcExitBlock) {
  replaceThrowWithGlobalWrites(throwOp, funcExitBlock, excTypes);
}

void ECFToCFPass::runOnOperation() {
  ModuleOp module = getOperation();

  // Step 1: Throwing-effect analysis.
  DenseSet<StringAttr> mayThrow = computeMayThrowSet(module);

  // Step 2: Collect exception types and create globals.
  auto excTypes = collectExceptionTypes(module);
  if (excTypes.empty())
    return;

  {
    OpBuilder builder(module);
    createExceptionGlobals(builder, module, excTypes);
  }

  // Step 3: Lower each function.
  for (auto func : module.getOps<func::FuncOp>()) {
    if (func.isDeclaration())
      continue;

    // Find top-level ecf.try ops (direct children of func body blocks).
    SmallVector<ecf::TryOp> topTries;
    for (Block &block : func.getBody())
      for (auto &op : block)
        if (auto tryOp = dyn_cast<ecf::TryOp>(&op))
          topTries.push_back(tryOp);

    // Create function exit block for propagation (lazily).
    Block *funcExitBlock = nullptr;
    auto ensureFuncExitBlock = [&]() -> Block * {
      if (!funcExitBlock)
        funcExitBlock = createFuncExitBlock(func);
      return funcExitBlock;
    };

    // Lower top-level try ops.
    for (auto tryOp : topTries)
      lowerTryOp(tryOp, ensureFuncExitBlock(), excTypes, mayThrow);

    // Lower remaining top-level ecf.throw ops.
    SmallVector<ecf::ThrowOp> topThrows;
    func.walk([&](ecf::ThrowOp throwOp) { topThrows.push_back(throwOp); });
    for (auto throwOp : topThrows)
      lowerTopLevelThrow(throwOp, excTypes, ensureFuncExitBlock());
  }
}
