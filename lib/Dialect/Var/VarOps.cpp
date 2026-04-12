#include "slkit/Dialect/Var/VarOps.h"
#include "slkit/Dialect/Var/VarTypes.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/OpImplementation.h"
#include "mlir/IR/SymbolTable.h"

using namespace slkit;
using namespace slkit::var;
using namespace mlir;

// LocalOpcustom assembly format

ParseResult LocalOp::parse(OpAsmParser &parser, OperationState &result) {
  std::string name;
  if (parser.parseString(&name))
    return failure();
  result.addAttribute("name",
                       StringAttr::get(parser.getContext(), name));

  OpAsmParser::UnresolvedOperand initOperand;
  bool hasInit = succeeded(parser.parseOptionalEqual());
  if (hasInit && parser.parseOperand(initOperand))
    return failure();

  Type resultType;
  if (parser.parseColon() || parser.parseType(resultType))
    return failure();
  result.addTypes(resultType);

  if (hasInit) {
    auto refType = dyn_cast<RefType>(resultType);
    if (!refType)
      return parser.emitError(parser.getNameLoc(), "expected !var.ref type");
    if (parser.resolveOperand(initOperand, refType.getInner(),
                              result.operands))
      return failure();
  }

  return parser.parseOptionalAttrDict(result.attributes);
}

void LocalOp::print(OpAsmPrinter &printer) {
  printer << ' ';
  printer.printAttribute(getNameAttr());
  if (getInit()) {
    printer << " = ";
    printer.printOperand(getInit());
  }
  printer << " : ";
  printer.printType(getResult().getType());
  printer.printOptionalAttrDict(getOperation()->getAttrs(), {"name"});
}

LogicalResult LocalOp::verify() {
  auto refType = cast<RefType>(getResult().getType());
  if (getInit() && getInit().getType() != refType.getInner())
    return emitOpError("init type ")
           << getInit().getType() << " must match ref inner type "
           << refType.getInner();
  return success();
}

// LocalOpPromotableAllocationOpInterface

SmallVector<MemorySlot> LocalOp::getPromotableSlots() {
  return {MemorySlot{getResult(),
                     cast<RefType>(getResult().getType()).getInner()}};
}

Value LocalOp::getDefaultValue(const MemorySlot &slot, OpBuilder &builder) {
  if (getInit())
    return getInit();
  return ub::PoisonOp::create(builder, getLoc(), slot.elemType);
}

void LocalOp::handleBlockArgument(const MemorySlot &slot,
                                  BlockArgument argument,
                                  OpBuilder &builder) {}

std::optional<PromotableAllocationOpInterface>
LocalOp::handlePromotionComplete(const MemorySlot &slot, Value defaultValue,
                                 OpBuilder &builder) {
  getOperation()->erase();
  return std::nullopt;
}

// LocalReadOpverifier

LogicalResult LocalReadOp::verify() {
  auto refType = cast<RefType>(getRef().getType());
  if (refType.getInner() != getResult().getType())
    return emitOpError("result type ")
           << getResult().getType() << " must match ref inner type "
           << refType.getInner();
  return success();
}

// LocalReadOpPromotableMemOpInterface

bool LocalReadOp::loadsFrom(const MemorySlot &slot) {
  return getRef() == slot.ptr;
}

bool LocalReadOp::storesTo(const MemorySlot &slot) { return false; }

Value LocalReadOp::getStored(const MemorySlot &slot, OpBuilder &builder,
                             Value reachingDef,
                             const DataLayout &dataLayout) {
  llvm_unreachable("local.read does not store");
}

bool LocalReadOp::canUsesBeRemoved(
    const MemorySlot &slot,
    const SmallPtrSetImpl<OpOperand *> &blockingUses,
    SmallVectorImpl<OpOperand *> &newBlockingUses,
    const DataLayout &dataLayout) {
  return blockingUses.count(&getRefMutable());
}

DeletionKind
LocalReadOp::removeBlockingUses(const MemorySlot &slot,
                                const SmallPtrSetImpl<OpOperand *> &blockingUses,
                                OpBuilder &builder, Value reachingDefinition,
                                const DataLayout &dataLayout) {
  getResult().replaceAllUsesWith(reachingDefinition);
  return DeletionKind::Delete;
}

// LocalReadOpMemoryEffectsOpInterface

void LocalReadOp::getEffects(
    SmallVectorImpl<SideEffects::EffectInstance<MemoryEffects::Effect>>
        &effects) {
  effects.emplace_back(MemoryEffects::Read::get(),
                       &getRefMutable());
}

// LocalWriteOpverifier

LogicalResult LocalWriteOp::verify() {
  auto refType = cast<RefType>(getRef().getType());
  if (refType.getInner() != getValue().getType())
    return emitOpError("value type ")
           << getValue().getType() << " must match ref inner type "
           << refType.getInner();
  return success();
}

// LocalWriteOpPromotableMemOpInterface

bool LocalWriteOp::loadsFrom(const MemorySlot &slot) { return false; }

bool LocalWriteOp::storesTo(const MemorySlot &slot) {
  return getRef() == slot.ptr;
}

Value LocalWriteOp::getStored(const MemorySlot &slot, OpBuilder &builder,
                              Value reachingDef,
                              const DataLayout &dataLayout) {
  return getValue();
}

bool LocalWriteOp::canUsesBeRemoved(
    const MemorySlot &slot,
    const SmallPtrSetImpl<OpOperand *> &blockingUses,
    SmallVectorImpl<OpOperand *> &newBlockingUses,
    const DataLayout &dataLayout) {
  return blockingUses.count(&getRefMutable());
}

DeletionKind LocalWriteOp::removeBlockingUses(
    const MemorySlot &slot,
    const SmallPtrSetImpl<OpOperand *> &blockingUses, OpBuilder &builder,
    Value reachingDefinition, const DataLayout &dataLayout) {
  return DeletionKind::Delete;
}

// LocalWriteOpMemoryEffectsOpInterface

void LocalWriteOp::getEffects(
    SmallVectorImpl<SideEffects::EffectInstance<MemoryEffects::Effect>>
        &effects) {
  effects.emplace_back(MemoryEffects::Write::get(),
                       &getRefMutable());
}

// GlobalOpcustom assembly format

ParseResult GlobalOp::parse(OpAsmParser &parser, OperationState &result) {
  // Parse optional visibility: "private" or "nested" (default is public).
  StringRef visKw;
  if (succeeded(
          parser.parseOptionalKeyword(&visKw, {"private", "nested", "public"}))) {
    if (visKw != "public")
      result.addAttribute(SymbolTable::getVisibilityAttrName(),
                          parser.getBuilder().getStringAttr(visKw));
  }

  StringAttr nameAttr;
  if (parser.parseSymbolName(nameAttr, SymbolTable::getSymbolAttrName(),
                             result.attributes))
    return failure();

  Type type;
  if (parser.parseColon() || parser.parseType(type))
    return failure();
  result.addAttribute("type", TypeAttr::get(type));

  Region *initRegion = result.addRegion();
  if (succeeded(parser.parseOptionalEqual())) {
    if (parser.parseRegion(*initRegion))
      return failure();
  }

  return parser.parseOptionalAttrDict(result.attributes);
}

void GlobalOp::print(OpAsmPrinter &printer) {
  auto vis = SymbolTable::getSymbolVisibility(getOperation());
  if (vis != SymbolTable::Visibility::Public) {
    printer << ' ';
    if (vis == SymbolTable::Visibility::Private)
      printer << "private";
    else
      printer << "nested";
  }
  printer << ' ';
  printer.printSymbolName(getSymName());
  printer << " : ";
  printer.printType(getTypeAttr().getValue());
  if (!getInitRegion().empty()) {
    printer << " = ";
    printer.printRegion(getInitRegion());
  }
  printer.printOptionalAttrDict(getOperation()->getAttrs(),
                                {SymbolTable::getSymbolAttrName(),
                                 SymbolTable::getVisibilityAttrName(),
                                 "type"});
}

LogicalResult GlobalOp::verify() {
  if (getInitRegion().empty())
    return success();

  if (!getInitRegion().hasOneBlock())
    return emitOpError("initializer region must have exactly one block");

  Block &block = getInitRegion().front();
  if (block.empty())
    return emitOpError("initializer block must not be empty");

  auto yield = dyn_cast<YieldOp>(block.getTerminator());
  if (!yield)
    return emitOpError("initializer must terminate with var.yield");

  if (yield.getResult().getType() != getTypeAttr().getValue())
    return emitOpError("yield type ")
           << yield.getResult().getType() << " must match global type "
           << getTypeAttr().getValue();

  return success();
}

// GlobalReadOpMemoryEffectsOpInterface

void GlobalReadOp::getEffects(
    SmallVectorImpl<SideEffects::EffectInstance<MemoryEffects::Effect>>
        &effects) {
  effects.emplace_back(MemoryEffects::Read::get());
}

// GlobalWriteOpMemoryEffectsOpInterface

void GlobalWriteOp::getEffects(
    SmallVectorImpl<SideEffects::EffectInstance<MemoryEffects::Effect>>
        &effects) {
  effects.emplace_back(MemoryEffects::Write::get());
}

#define GET_OP_CLASSES
#include "slkit/Dialect/Var/Var.cpp.inc"
