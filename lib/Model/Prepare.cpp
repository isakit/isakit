//===- Prepare.cpp - Structured control flow for the backends -------------===//
//
// A poison value of the static IR becomes the default value of its type, so
// that both backends agree on outputs such as the payload of an exit without
// an exception. The partial evaluator proves the exits that end with
// isa.unreachable infeasible, so they return poison values instead, and
// every exit of a residual function returns. The acyclic control flow then
// becomes scf.if and scf.index_switch with results.
//
//===----------------------------------------------------------------------===//

#include "isakit/Model/Model.h"

#include "circt/Dialect/Comb/CombOps.h"
#include "circt/Dialect/HW/HWOps.h"

#include "mlir/Conversion/ControlFlowToSCF/ControlFlowToSCF.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Transforms/Passes.h"

using namespace mlir;
namespace ISA = isakit::isa;
namespace comb = circt::comb;
namespace hw = circt::hw;

/// Builds the default value of a type, or returns null when the type has
/// none.
static Value buildDefault(OpBuilder &b, Location loc, Type type) {
  if (auto integer = dyn_cast<IntegerType>(type))
    return hw::ConstantOp::create(b, loc, APInt(integer.getWidth(), 0));
  if (auto enumType = dyn_cast<ISA::EnumType>(type)) {
    SmallVector<StringRef> labels;
    for (Attribute label : enumType.getLabels())
      labels.push_back(cast<StringAttr>(label).getValue());
    // The interface sorts the labels of Outcome.
    if (enumType.getName().getValue() == "Outcome")
      llvm::sort(labels);
    return ISA::EnumConstantOp::create(b, loc, type, labels.front());
  }
  SmallVector<Value> elements;
  if (auto structType = dyn_cast<hw::StructType>(type)) {
    for (auto field : structType.getElements()) {
      elements.push_back(buildDefault(b, loc, field.type));
      if (!elements.back())
        return {};
    }
    return hw::StructCreateOp::create(b, loc, structType, elements);
  }
  if (auto array = dyn_cast<hw::ArrayType>(type)) {
    Value element = buildDefault(b, loc, array.getElementType());
    if (!element)
      return {};
    elements.assign(array.getNumElements(), element);
    return hw::ArrayCreateOp::create(b, loc, elements);
  }
  return {};
}

/// Replaces each ub.poison of a type with a default value by that value, so
/// that canonicalization does not fold it into another value.
static void replacePoison(ModuleOp module) {
  SmallVector<ub::PoisonOp> poisons;
  module.walk([&](ub::PoisonOp op) { poisons.push_back(op); });
  for (ub::PoisonOp op : poisons) {
    OpBuilder b(op);
    if (Value value = buildDefault(b, op.getLoc(), op.getType())) {
      op.replaceAllUsesWith(value);
      op.erase();
    }
  }
}

LogicalResult isakit::model::prepare(ModuleOp module, StringRef backend) {
  if (ISA::getStage(module) == ISA::Stage::Dynamic)
    return module.emitError("the " + backend +
                            " backend requires static IR, but the module is "
                            "dynamic IR");
  replacePoison(module);
  SmallVector<ISA::UnreachableOp> exits;
  module.walk([&](ISA::UnreachableOp op) { exits.push_back(op); });
  for (ISA::UnreachableOp op : exits) {
    auto func = op->getParentOfType<func::FuncOp>();
    OpBuilder b(op);
    SmallVector<Value> values;
    for (Type t : func.getResultTypes())
      values.push_back(ub::PoisonOp::create(b, op.getLoc(), t));
    func::ReturnOp::create(b, op.getLoc(), values);
    op.erase();
  }
  PassManager pm(module.getContext());
  pm.addPass(createLiftControlFlowToSCFPass());
  pm.addPass(createCanonicalizerPass());
  pm.addPass(createCSEPass());
  if (failed(pm.run(module)))
    return failure();
  // The canonicalizer turns the exclusive or of every bit of a value into a
  // parity, which the backends compute as that exclusive or again.
  SmallVector<comb::ParityOp> parities;
  module.walk([&](comb::ParityOp op) { parities.push_back(op); });
  for (comb::ParityOp op : parities) {
    OpBuilder b(op);
    Location loc = op.getLoc();
    unsigned width = op.getInput().getType().getIntOrFloatBitWidth();
    Value acc = hw::ConstantOp::create(b, loc, APInt(1, 0));
    for (unsigned i = 0; i < width; ++i) {
      Value bit = width == 1 ? op.getInput()
                             : comb::ExtractOp::create(b, loc, b.getI1Type(),
                                                       op.getInput(), i)
                                   .getResult();
      acc = comb::XorOp::create(b, loc, acc, bit);
    }
    op.replaceAllUsesWith(acc);
    op.erase();
  }
  return success();
}

void isakit::model::expandClmul(ModuleOp module) {
  SmallVector<ISA::ClmulOp> products;
  module.walk([&](ISA::ClmulOp op) { products.push_back(op); });
  for (ISA::ClmulOp op : products) {
    OpBuilder b(op);
    Location loc = op.getLoc();
    unsigned m = op.getLhs().getType().getIntOrFloatBitWidth();
    unsigned w = op.getType().getIntOrFloatBitWidth();
    Value wide = comb::createZExt(b, loc, op.getRhs(), w);
    Value zero = hw::ConstantOp::create(b, loc, APInt(w, 0));
    Value acc = zero;
    for (unsigned i = 0; i < m; ++i) {
      Value bit = op.getLhs();
      if (m > 1)
        bit = comb::ExtractOp::create(b, loc, b.getI1Type(), op.getLhs(), i);
      Value shifted =
          i == 0
              ? wide
              : comb::ShlOp::create(b, loc, wide,
                                    hw::ConstantOp::create(b, loc, APInt(w, i)))
                    .getResult();
      Value term = comb::MuxOp::create(b, loc, bit, shifted, zero);
      acc = comb::XorOp::create(b, loc, acc, term);
    }
    op.replaceAllUsesWith(acc);
    op.erase();
  }
}
