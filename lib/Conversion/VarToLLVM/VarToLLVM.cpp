#include "slkit/Conversion/ConversionPasses.h"
#include "slkit/Dialect/Var/VarOps.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/LLVMIR/LLVMDialect.h"

using namespace mlir;
using namespace slkit::var;

namespace slkit {
#define GEN_PASS_DEF_VARTOLLVM
#include "slkit/Conversion/Passes.h.inc"
} // namespace slkit

namespace {

struct VarToLLVMPass : public slkit::impl::VarToLLVMBase<VarToLLVMPass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void VarToLLVMPass::runOnOperation() {
  auto module = getOperation();
  bool failed = false;

  // Lower var.global ops to llvm.mlir.global.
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
        globalOp.emitOpError("initializer must be a constant for LLVM "
                             "lowering");
        failed = true;
        continue;
      }
    }

    // Determine linkage based on symbol visibility.
    auto linkage = SymbolTable::getSymbolVisibility(globalOp) ==
                           SymbolTable::Visibility::Private
                       ? LLVM::Linkage::Private
                       : LLVM::Linkage::External;

    LLVM::GlobalOp::create(builder, globalOp.getLoc(), type,
                           /*isConstant=*/false, linkage,
                           globalOp.getSymName(), initialValue,
                           /*alignment=*/0);
    globalOp.erase();
  }

  if (failed)
    return signalPassFailure();

  // Lower var.global.read -> llvm.mlir.addressof + llvm.load.
  SmallVector<GlobalReadOp> readOps;
  module.walk([&](GlobalReadOp op) { readOps.push_back(op); });

  for (auto readOp : readOps) {
    OpBuilder builder(readOp);
    Location loc = readOp.getLoc();
    Type resultType = readOp.getResult().getType();
    auto ptrType = LLVM::LLVMPointerType::get(builder.getContext());

    Value addr = LLVM::AddressOfOp::create(builder, loc, ptrType,
                                            readOp.getNameAttr());
    Value loaded = LLVM::LoadOp::create(builder, loc, resultType, addr);
    readOp.getResult().replaceAllUsesWith(loaded);
    readOp.erase();
  }

  // Lower var.global.write -> llvm.mlir.addressof + llvm.store.
  SmallVector<GlobalWriteOp> writeOps;
  module.walk([&](GlobalWriteOp op) { writeOps.push_back(op); });

  for (auto writeOp : writeOps) {
    OpBuilder builder(writeOp);
    Location loc = writeOp.getLoc();
    auto ptrType = LLVM::LLVMPointerType::get(builder.getContext());

    Value addr = LLVM::AddressOfOp::create(builder, loc, ptrType,
                                            writeOp.getNameAttr());
    LLVM::StoreOp::create(builder, loc, writeOp.getValue(), addr);
    writeOp.erase();
  }

  // Lower var.local -> llvm.alloca.
  SmallVector<LocalOp> localOps;
  module.walk([&](LocalOp op) { localOps.push_back(op); });

  for (auto localOp : localOps) {
    OpBuilder builder(localOp);
    Location loc = localOp.getLoc();
    auto refType = cast<RefType>(localOp.getResult().getType());
    Type innerType = refType.getInner();
    auto ptrType = LLVM::LLVMPointerType::get(builder.getContext());

    Value one = LLVM::ConstantOp::create(builder, loc, builder.getI64Type(),
                                          builder.getI64IntegerAttr(1));
    Value alloca =
        LLVM::AllocaOp::create(builder, loc, ptrType, innerType, one);
    if (localOp.getInit())
      LLVM::StoreOp::create(builder, loc, localOp.getInit(), alloca);
    localOp.getResult().replaceAllUsesWith(alloca);
    localOp.erase();
  }

  // Lower var.local.read -> llvm.load.
  SmallVector<LocalReadOp> localReadOps;
  module.walk([&](LocalReadOp op) { localReadOps.push_back(op); });

  for (auto readOp : localReadOps) {
    OpBuilder builder(readOp);
    Type resultType = readOp.getResult().getType();
    Value loaded =
        LLVM::LoadOp::create(builder, readOp.getLoc(), resultType,
                              readOp.getRef());
    readOp.getResult().replaceAllUsesWith(loaded);
    readOp.erase();
  }

  // Lower var.local.write -> llvm.store.
  SmallVector<LocalWriteOp> localWriteOps;
  module.walk([&](LocalWriteOp op) { localWriteOps.push_back(op); });

  for (auto writeOp : localWriteOps) {
    OpBuilder builder(writeOp);
    LLVM::StoreOp::create(builder, writeOp.getLoc(), writeOp.getValue(),
                           writeOp.getRef());
    writeOp.erase();
  }
}
