#include "slkit/Dialect/ECF/ECFDialect.h"
#include "slkit/Dialect/ECF/ECFOps.h"
#include "mlir/Transforms/InliningUtils.h"

using namespace slkit;
using namespace slkit::ecf;

namespace {
struct ECFInlinerInterface : public mlir::DialectInlinerInterface {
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

void ECFDialect::initialize() {
  addOperations<
#define GET_OP_LIST
#include "slkit/Dialect/ECF/ECF.cpp.inc"
      >();
  addInterfaces<ECFInlinerInterface>();
}

#include "slkit/Dialect/ECF/ECFDialect.cpp.inc"
