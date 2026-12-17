//===- Var.cpp - Mutable storage ------------------------------------------===//
//
// Locals implement the memory slot interfaces of mem2reg. A local is a single
// slot holding its whole value, accessed only by loads and stores.
//
//===----------------------------------------------------------------------===//

#include "isakit/Dialect/Var/Var.h"
#include "isakit/Dialect/Visibility.h"

#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"
#include "mlir/Transforms/InliningUtils.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace mlir;
using namespace isakit::var;
using isakit::parseVisibility;
using isakit::printVisibility;

#include "isakit/Dialect/Var/VarDialect.cpp.inc"
#include "isakit/Dialect/Var/VarEnums.cpp.inc"

#define GET_TYPEDEF_CLASSES
#include "isakit/Dialect/Var/VarTypes.cpp.inc"

#define GET_ATTRDEF_CLASSES
#include "isakit/Dialect/Var/VarAttributes.cpp.inc"

namespace {
/// Allows every operation of the dialect to be inlined.
struct VarInlinerInterface : public DialectInlinerInterface {
  using DialectInlinerInterface::DialectInlinerInterface;

  bool isLegalToInline(Operation *, Region *, bool,
                       IRMapping &) const override {
    return true;
  }
};
} // namespace

void VarDialect::initialize() {
  addTypes<
#define GET_TYPEDEF_LIST
#include "isakit/Dialect/Var/VarTypes.cpp.inc"
      >();
  addAttributes<
#define GET_ATTRDEF_LIST
#include "isakit/Dialect/Var/VarAttributes.cpp.inc"
      >();
  addOperations<
#define GET_OP_LIST
#include "isakit/Dialect/Var/VarOps.cpp.inc"
      >();
  addInterfaces<VarInlinerInterface>();
}

//===----------------------------------------------------------------------===//
// LocalOp
//===----------------------------------------------------------------------===//

SmallVector<MemorySlot> LocalOp::getPromotableSlots() {
  return {MemorySlot{getRef(), getRef().getType().getElementType()}};
}

Value LocalOp::getDefaultValue(const MemorySlot &slot, OpBuilder &builder) {
  return ub::PoisonOp::create(builder, getLoc(), slot.valueType);
}

void LocalOp::handleBlockArgument(const MemorySlot &, BlockArgument,
                                  OpBuilder &) {}

std::optional<PromotableAllocationOpInterface>
LocalOp::handlePromotionComplete(const MemorySlot &, Value defaultValue,
                                 OpBuilder &) {
  if (defaultValue && defaultValue.use_empty())
    defaultValue.getDefiningOp()->erase();
  erase();
  return std::nullopt;
}

//===----------------------------------------------------------------------===//
// LoadOp
//===----------------------------------------------------------------------===//

bool LoadOp::loadsFrom(const MemorySlot &slot) { return getRef() == slot.ptr; }

bool LoadOp::storesTo(const MemorySlot &) { return false; }

Value LoadOp::getStored(const MemorySlot &, OpBuilder &, Value,
                        const DataLayout &) {
  llvm_unreachable("a load stores nothing");
}

bool LoadOp::canUsesBeRemoved(const MemorySlot &slot,
                              const SmallPtrSetImpl<OpOperand *> &blockingUses,
                              SmallVectorImpl<OpOperand *> &,
                              const DataLayout &) {
  return blockingUses.size() == 1 &&
         (*blockingUses.begin())->get() == slot.ptr &&
         getResult().getType() == slot.valueType;
}

DeletionKind LoadOp::removeBlockingUses(const MemorySlot &,
                                        const SmallPtrSetImpl<OpOperand *> &,
                                        OpBuilder &, Value reachingDefinition,
                                        const DataLayout &) {
  getResult().replaceAllUsesWith(reachingDefinition);
  return DeletionKind::Delete;
}

//===----------------------------------------------------------------------===//
// StoreOp
//===----------------------------------------------------------------------===//

bool StoreOp::loadsFrom(const MemorySlot &) { return false; }

bool StoreOp::storesTo(const MemorySlot &slot) { return getRef() == slot.ptr; }

Value StoreOp::getStored(const MemorySlot &, OpBuilder &, Value,
                         const DataLayout &) {
  return getValue();
}

bool StoreOp::canUsesBeRemoved(const MemorySlot &slot,
                               const SmallPtrSetImpl<OpOperand *> &blockingUses,
                               SmallVectorImpl<OpOperand *> &,
                               const DataLayout &) {
  return blockingUses.size() == 1 &&
         (*blockingUses.begin())->get() == slot.ptr && getRef() == slot.ptr &&
         getValue() != slot.ptr && getValue().getType() == slot.valueType;
}

DeletionKind StoreOp::removeBlockingUses(const MemorySlot &,
                                         const SmallPtrSetImpl<OpOperand *> &,
                                         OpBuilder &, Value,
                                         const DataLayout &) {
  return DeletionKind::Delete;
}

//===----------------------------------------------------------------------===//
// Globals
//===----------------------------------------------------------------------===//

LogicalResult GlobalOp::verify() {
  for (Block &block : getInitializer()) {
    Operation *last = block.empty() ? nullptr : &block.back();
    if (!last || !last->hasTrait<OpTrait::IsTerminator>())
      return emitOpError("expects every initializer block to end in a "
                         "terminator");
    auto yield = dyn_cast<YieldOp>(last);
    if (!yield) {
      if (last->hasTrait<OpTrait::ReturnLike>())
        return emitOpError("expects the initializer to return through "
                           "var.yield");
      continue;
    }
    if (yield.getValue().getType() != getType())
      return emitOpError("initializer yields ")
             << yield.getValue().getType() << " but the global has type "
             << getType();
  }
  return success();
}

LogicalResult
GlobalRefOp::verifySymbolUses(SymbolTableCollection &symbolTable) {
  auto global =
      symbolTable.lookupNearestSymbolFrom<GlobalOp>(*this, getGlobalAttr());
  if (!global)
    return emitOpError("references an undefined global ") << getGlobalAttr();
  if (getRef().getType().getElementType() != global.getType())
    return emitOpError("has type ")
           << getRef().getType() << " but the global has type "
           << global.getType();
  if (global.getKind() == GlobalKind::var)
    return success();
  for (Operation *user : getRef().getUsers()) {
    auto store = llvm::dyn_cast<StoreOp>(user);
    if (store && store.getRef() == getRef())
      return store.emitOpError("stores to the ")
             << stringifyGlobalKind(global.getKind()) << " global "
             << getGlobalAttr();
  }
  return success();
}

#define GET_OP_CLASSES
#include "isakit/Dialect/Var/VarOps.cpp.inc"
