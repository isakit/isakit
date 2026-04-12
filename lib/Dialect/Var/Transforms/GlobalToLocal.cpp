#include "slkit/Dialect/Var/VarOps.h"
#include "slkit/Dialect/Var/VarPasses.h"
#include "slkit/Dialect/Var/VarTypes.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/SymbolTable.h"

using namespace mlir;
using namespace slkit::var;

namespace slkit {
namespace var {
#define GEN_PASS_DEF_VARGLOBALTOLOCAL
#include "slkit/Dialect/Var/Passes.h.inc"
} // namespace var
} // namespace slkit

namespace {
struct GlobalToLocalPass
    : public slkit::var::impl::VarGlobalToLocalBase<GlobalToLocalPass> {
  using Base::Base;
  void runOnOperation() override;
};
} // namespace

// Compute which functions transitively access each global. A function
// transitively accesses a global if it contains a global.read/write or calls a
// function that transitively accesses it.
static DenseMap<func::FuncOp, SmallVector<GlobalOp>>
computeFuncGlobals(ArrayRef<GlobalOp> globals, ModuleOp module,
                   SymbolTable &symbolTable) {
  // Direct accessors: global name -> set of functions with read/write ops.
  DenseMap<StringAttr, DenseSet<func::FuncOp>> directAccessors;
  for (auto global : globals) {
    auto uses = SymbolTable::getSymbolUses(global, module);
    if (!uses)
      continue;
    for (auto &use : *uses) {
      if (auto func = use.getUser()->getParentOfType<func::FuncOp>())
        directAccessors[global.getSymNameAttr()].insert(func);
    }
  }

  // Build reverse call graph: callee -> list of callers.
  DenseMap<func::FuncOp, SmallVector<func::FuncOp>> callers;
  for (auto func : module.getOps<func::FuncOp>()) {
    func.walk([&](func::CallOp call) {
      if (auto callee = symbolTable.lookup<func::FuncOp>(call.getCallee()))
        callers[callee].push_back(func);
    });
  }

  // BFS from direct accessors upward through callers.
  DenseMap<func::FuncOp, DenseSet<StringAttr>> funcGlobalSet;
  for (auto global : globals) {
    StringAttr name = global.getSymNameAttr();
    SmallVector<func::FuncOp> worklist;
    for (auto func : directAccessors[name]) {
      funcGlobalSet[func].insert(name);
      worklist.push_back(func);
    }
    while (!worklist.empty()) {
      func::FuncOp func = worklist.pop_back_val();
      auto it = callers.find(func);
      if (it == callers.end())
        continue;
      for (auto caller : it->second) {
        if (funcGlobalSet[caller].insert(name).second)
          worklist.push_back(caller);
      }
    }
  }

  // Build sorted global list per function (sorted because globals is sorted).
  DenseMap<func::FuncOp, SmallVector<GlobalOp>> result;
  for (auto &[func, nameSet] : funcGlobalSet) {
    auto &glist = result[func];
    for (auto global : globals) {
      if (nameSet.contains(global.getSymNameAttr()))
        glist.push_back(global);
    }
  }
  return result;
}

void GlobalToLocalPass::runOnOperation() {
  ModuleOp module = getOperation();
  SymbolTable symbolTable(module);

  // Collect private globals in deterministic (sorted) order.
  SmallVector<GlobalOp> globals;
  for (auto global : module.getOps<GlobalOp>()) {
    if (global.isPrivate())
      globals.push_back(global);
  }
  if (globals.empty())
    return;
  llvm::sort(globals, [](GlobalOp a, GlobalOp b) {
    return a.getSymName() < b.getSymName();
  });

  auto funcGlobals = computeFuncGlobals(globals, module, symbolTable);

  // Track the argument index for each global per function.
  DenseMap<func::FuncOp, DenseMap<StringAttr, unsigned>> funcGlobalArgIdx;

  // Update function signatures: append args and return values for each global.
  for (auto &[func, glist] : funcGlobals) {
    if (func.isExternal())
      continue;
    unsigned origNumArgs = func.getNumArguments();

    SmallVector<Type> newArgTypes(func.getArgumentTypes());
    SmallVector<Type> newResultTypes(func.getResultTypes());

    for (auto [i, global] : llvm::enumerate(glist)) {
      Type gtype = global.getTypeAttr().getValue();
      newArgTypes.push_back(gtype);
      newResultTypes.push_back(gtype);
      funcGlobalArgIdx[func][global.getSymNameAttr()] = origNumArgs + i;
    }

    func.setFunctionType(
        FunctionType::get(func.getContext(), newArgTypes, newResultTypes));

    Block &entry = func.getBody().front();
    for (auto global : glist)
      entry.addArgument(global.getTypeAttr().getValue(), func.getLoc());
  }

  // Transform function bodies: create locals, replace global ops, update
  // returns. Store local refs so call site update can read/write them.
  DenseMap<func::FuncOp, DenseMap<StringAttr, Value>> allLocalRefs;

  for (auto &[func, glist] : funcGlobals) {
    if (func.isExternal())
      continue;
    Block &entry = func.getBody().front();
    OpBuilder builder = OpBuilder::atBlockBegin(&entry);
    Location loc = func.getLoc();

    // Create a local for each global, initialized from the new argument.
    auto &localRefs = allLocalRefs[func];
    for (auto global : glist) {
      StringAttr name = global.getSymNameAttr();
      Type gtype = global.getTypeAttr().getValue();
      Value initArg = entry.getArgument(funcGlobalArgIdx[func][name]);
      auto refType = RefType::get(func.getContext(), gtype);
      auto local =
          LocalOp::create(builder, loc, refType, global.getSymName(), initArg);
      localRefs[name] = local;
    }

    // Replace global.read/write with local.read/write.
    SmallVector<Operation *> toErase;
    func.walk([&](Operation *op) {
      if (auto readOp = dyn_cast<GlobalReadOp>(op)) {
        StringAttr key = readOp.getNameAttr().getRootReference();
        auto it = localRefs.find(key);
        if (it == localRefs.end())
          return;
        OpBuilder b(readOp);
        Value localRead = LocalReadOp::create(
            b, readOp.getLoc(), readOp.getResult().getType(), it->second);
        readOp.getResult().replaceAllUsesWith(localRead);
        toErase.push_back(readOp);
      } else if (auto writeOp = dyn_cast<GlobalWriteOp>(op)) {
        StringAttr key = writeOp.getNameAttr().getRootReference();
        auto it = localRefs.find(key);
        if (it == localRefs.end())
          return;
        OpBuilder b(writeOp);
        LocalWriteOp::create(b, writeOp.getLoc(), it->second,
                             writeOp.getValue());
        toErase.push_back(writeOp);
      }
    });
    for (auto *op : toErase)
      op->erase();

    // Before each return, read locals and append to return values.
    SmallVector<func::ReturnOp> returns;
    func.walk([&](func::ReturnOp ret) { returns.push_back(ret); });
    for (auto ret : returns) {
      OpBuilder b(ret);
      SmallVector<Value> newRetVals(ret.getOperands());
      for (auto global : glist) {
        Value ref = localRefs[global.getSymNameAttr()];
        Value val = LocalReadOp::create(b, ret.getLoc(),
                                        global.getTypeAttr().getValue(), ref);
        newRetVals.push_back(val);
      }
      func::ReturnOp::create(b, ret.getLoc(), newRetVals);
      ret.erase();
    }
  }

  // Update call sites: pass globals in, write returned globals back.
  for (auto &kv : funcGlobals) {
    func::FuncOp callerFunc = kv.first;
    if (callerFunc.isExternal())
      continue;
    auto &callerRefs = allLocalRefs[callerFunc];

    SmallVector<func::CallOp> calls;
    callerFunc.walk([&](func::CallOp call) { calls.push_back(call); });

    for (auto call : calls) {
      auto callee = symbolTable.lookup<func::FuncOp>(call.getCallee());
      if (!callee)
        continue;
      auto calleeIt = funcGlobals.find(callee);
      if (calleeIt == funcGlobals.end())
        continue;
      auto &calleeGlobals = calleeIt->second;

      OpBuilder b(call);
      unsigned origNumResults = call.getNumResults();

      // Build new argument list: original args + global values read from
      // the caller's locals.
      SmallVector<Value> newArgs(call.getOperands());
      for (auto global : calleeGlobals) {
        Value ref = callerRefs[global.getSymNameAttr()];
        Value val = LocalReadOp::create(b, call.getLoc(),
                                        global.getTypeAttr().getValue(), ref);
        newArgs.push_back(val);
      }

      // Build new result types: original results + global types.
      SmallVector<Type> newResultTypes(call.getResultTypes());
      for (auto global : calleeGlobals)
        newResultTypes.push_back(global.getTypeAttr().getValue());

      auto newCall = func::CallOp::create(b, call.getLoc(), call.getCallee(),
                                          newResultTypes, newArgs);

      for (unsigned i = 0; i < origNumResults; ++i)
        call.getResult(i).replaceAllUsesWith(newCall.getResult(i));

      // Write returned global values back to the caller's locals.
      b.setInsertionPointAfter(newCall);
      for (auto [i, global] : llvm::enumerate(calleeGlobals)) {
        Value ref = callerRefs[global.getSymNameAttr()];
        Value returnedVal = newCall.getResult(origNumResults + i);
        LocalWriteOp::create(b, call.getLoc(), ref, returnedVal);
      }

      call.erase();
    }
  }

  // Erase private global declarations.
  for (auto global : globals)
    global.erase();
}
