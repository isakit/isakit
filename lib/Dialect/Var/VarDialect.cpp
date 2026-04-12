#include "slkit/Dialect/Var/VarDialect.h"
#include "slkit/Dialect/Var/VarOps.h"
#include "slkit/Dialect/Var/VarTypes.h"
#include "circt/Dialect/HW/HWTypes.h"
#include "mlir/IR/DialectImplementation.h"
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

void VarDialect::initialize() {
  addOperations<
#define GET_OP_LIST
#include "slkit/Dialect/Var/Var.cpp.inc"
      >();
  addTypes<
#define GET_TYPEDEF_LIST
#include "slkit/Dialect/Var/VarTypes.cpp.inc"
      >();
}

#include "slkit/Dialect/Var/VarDialect.cpp.inc"
