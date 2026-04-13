#include "slkit/Dialect/Var/VarDialect.h"
#include "slkit/Dialect/Var/VarOps.h"
#include "slkit/Dialect/Var/VarTypes.h"
#include "circt/Dialect/HW/HWTypes.h"
#include "mlir/IR/DialectImplementation.h"
#include "mlir/Transforms/InliningUtils.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace slkit;
using namespace slkit::var;

// RefType: DestructurableTypeInterface

std::optional<mlir::DenseMap<mlir::Attribute, mlir::Type>>
RefType::getSubelementIndexMap() const {
  auto inner = getInner();
  auto destructurable =
      mlir::dyn_cast<mlir::DestructurableTypeInterface>(inner);
  if (!destructurable)
    return std::nullopt;
  auto innerMap = destructurable.getSubelementIndexMap();
  if (!innerMap)
    return std::nullopt;
  mlir::DenseMap<mlir::Attribute, mlir::Type> result;
  for (auto &[key, type] : *innerMap)
    result.insert({key, RefType::get(getContext(), type)});
  return result;
}

mlir::Type RefType::getTypeAtIndex(mlir::Attribute index) const {
  auto inner = getInner();
  auto destructurable =
      mlir::dyn_cast<mlir::DestructurableTypeInterface>(inner);
  if (!destructurable)
    return {};
  mlir::Type subType = destructurable.getTypeAtIndex(index);
  if (!subType)
    return {};
  return RefType::get(getContext(), subType);
}

#define GET_TYPEDEF_CLASSES
#include "slkit/Dialect/Var/VarTypes.cpp.inc"

namespace {
struct VarInlinerInterface : public mlir::DialectInlinerInterface {
  using mlir::DialectInlinerInterface::DialectInlinerInterface;
  bool isLegalToInline(mlir::Operation *, mlir::Region *, bool,
                       mlir::IRMapping &) const override {
    return true;
  }
  bool isLegalToInline(mlir::Region *, mlir::Region *, bool,
                       mlir::IRMapping &) const override {
    return true;
  }
};
} // namespace

void VarDialect::initialize() {
  addOperations<
#define GET_OP_LIST
#include "slkit/Dialect/Var/Var.cpp.inc"
      >();
  addTypes<
#define GET_TYPEDEF_LIST
#include "slkit/Dialect/Var/VarTypes.cpp.inc"
      >();
  addInterfaces<VarInlinerInterface>();
}

#include "slkit/Dialect/Var/VarDialect.cpp.inc"
