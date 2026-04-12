#include "slkit/Conversion/ConversionPasses.h"
#include "slkit/Dialect/Var/VarOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/EmitC/IR/EmitC.h"

using namespace mlir;
using namespace slkit::var;

namespace slkit {
#define GEN_PASS_DEF_VARTOEMITC
#include "slkit/Conversion/Passes.h.inc"
} // namespace slkit

namespace {

struct VarToEmitCPass : public slkit::impl::VarToEmitCBase<VarToEmitCPass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void VarToEmitCPass::runOnOperation() {
  auto module = getOperation();
  bool failed = false;

  // Lower var.global ops to emitc.global.
  SmallVector<GlobalOp> globalOps;
  module.walk([&](GlobalOp op) { globalOps.push_back(op); });

  for (auto globalOp : globalOps) {
    OpBuilder builder(globalOp);
    Type type = globalOp.getType();

    // Extract initial value if the initializer region is present.
    Attribute initialValue;
    if (!globalOp.getInitRegion().empty()) {
      Block &block = globalOp.getInitRegion().front();
      auto yieldOp = cast<YieldOp>(block.getTerminator());
      if (auto constOp =
              yieldOp.getResult().getDefiningOp<arith::ConstantOp>()) {
        initialValue = constOp.getValue();
      } else {
        globalOp.emitOpError("initializer must be a constant for EmitC "
                             "lowering");
        failed = true;
        continue;
      }
    }

    auto newGlobal = emitc::GlobalOp::create(
        builder, globalOp.getLoc(), globalOp.getSymName(), type, initialValue,
        /*extern_specifier=*/false,
        /*static_specifier=*/false,
        /*const_specifier=*/false);
    SymbolTable::setSymbolVisibility(
        newGlobal, SymbolTable::getSymbolVisibility(globalOp));
    globalOp.erase();
  }

  if (failed)
    return signalPassFailure();

  // Lower var.global.read -> emitc.get_global + emitc.load.
  SmallVector<GlobalReadOp> readOps;
  module.walk([&](GlobalReadOp op) { readOps.push_back(op); });

  for (auto readOp : readOps) {
    OpBuilder builder(readOp);
    Location loc = readOp.getLoc();
    Type resultType = readOp.getResult().getType();
    auto lvalueType = emitc::LValueType::get(resultType);

    Value lvalue = emitc::GetGlobalOp::create(builder, loc, lvalueType,
                                               readOp.getNameAttr());
    Value loaded = emitc::LoadOp::create(builder, loc, resultType, lvalue);
    readOp.getResult().replaceAllUsesWith(loaded);
    readOp.erase();
  }

  // Lower var.global.write -> emitc.get_global + emitc.assign.
  SmallVector<GlobalWriteOp> writeOps;
  module.walk([&](GlobalWriteOp op) { writeOps.push_back(op); });

  for (auto writeOp : writeOps) {
    OpBuilder builder(writeOp);
    Location loc = writeOp.getLoc();
    Type valueType = writeOp.getValue().getType();
    auto lvalueType = emitc::LValueType::get(valueType);

    Value lvalue = emitc::GetGlobalOp::create(builder, loc, lvalueType,
                                               writeOp.getNameAttr());
    emitc::AssignOp::create(builder, loc, lvalue, writeOp.getValue());
    writeOp.erase();
  }

  // Lower var.local -> emitc.variable.
  SmallVector<LocalOp> localOps;
  module.walk([&](LocalOp op) { localOps.push_back(op); });

  for (auto localOp : localOps) {
    OpBuilder builder(localOp);
    Location loc = localOp.getLoc();
    auto refType = cast<RefType>(localOp.getResult().getType());
    Type innerType = refType.getInner();
    auto lvalueType = emitc::LValueType::get(innerType);

    Attribute initAttr = builder.getZeroAttr(innerType);
    if (!initAttr)
      initAttr = emitc::OpaqueAttr::get(builder.getContext(), "");
    Value var = emitc::VariableOp::create(builder, loc, lvalueType, initAttr);
    if (localOp.getInit())
      emitc::AssignOp::create(builder, loc, var, localOp.getInit());
    localOp.getResult().replaceAllUsesWith(var);
    localOp.erase();
  }

  // Lower var.local.read -> emitc.load.
  SmallVector<LocalReadOp> localReadOps;
  module.walk([&](LocalReadOp op) { localReadOps.push_back(op); });

  for (auto readOp : localReadOps) {
    OpBuilder builder(readOp);
    Type resultType = readOp.getResult().getType();
    Value loaded =
        emitc::LoadOp::create(builder, readOp.getLoc(), resultType,
                               readOp.getRef());
    readOp.getResult().replaceAllUsesWith(loaded);
    readOp.erase();
  }

  // Lower var.local.write -> emitc.assign.
  SmallVector<LocalWriteOp> localWriteOps;
  module.walk([&](LocalWriteOp op) { localWriteOps.push_back(op); });

  for (auto writeOp : localWriteOps) {
    OpBuilder builder(writeOp);
    emitc::AssignOp::create(builder, writeOp.getLoc(), writeOp.getRef(),
                             writeOp.getValue());
    writeOp.erase();
  }
}
