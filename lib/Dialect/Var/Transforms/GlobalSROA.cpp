#include "slkit/Dialect/Var/VarOps.h"
#include "slkit/Dialect/Var/VarPasses.h"
#include "circt/Dialect/HW/HWOps.h"
#include "mlir/IR/IRMapping.h"
#include "mlir/IR/SymbolTable.h"

using namespace mlir;
using namespace slkit::var;

namespace slkit {
namespace var {
#define GEN_PASS_DEF_VARGLOBALSROA
#include "slkit/Dialect/Var/Passes.h.inc"
} // namespace var
} // namespace slkit

namespace {
struct GlobalSROAPass
    : public slkit::var::impl::VarGlobalSROABase<GlobalSROAPass> {
  using Base::Base;
  void runOnOperation() override;
};
} // namespace

// Build per-field values from an aggregate value. For struct types, emits
// hw.struct_extract per field. For array types, emits hw.array_get per element.
static SmallVector<Value>
extractFields(OpBuilder &builder, Location loc, Value aggregate,
              circt::hw::StructType structTy) {
  SmallVector<Value> fields;
  for (auto [i, field] : llvm::enumerate(structTy.getElements()))
    fields.push_back(circt::hw::StructExtractOp::create(
        builder, loc, field.type, aggregate, static_cast<uint32_t>(i)));
  return fields;
}

// Reconstruct an aggregate value from per-field values.
static Value createAggregate(OpBuilder &builder, Location loc,
                             circt::hw::StructType structTy,
                             ValueRange fields) {
  return circt::hw::StructCreateOp::create(builder, loc, structTy, fields);
}

void GlobalSROAPass::runOnOperation() {
  ModuleOp module = getOperation();
  SymbolTable symbolTable(module);

  SmallVector<GlobalOp> toDecompose;
  for (auto global : module.getOps<GlobalOp>()) {
    if (!global.isPrivate())
      continue;
    auto structTy =
        dyn_cast<circt::hw::StructType>(global.getTypeAttr().getValue());
    if (!structTy)
      continue;
    toDecompose.push_back(global);
  }

  for (auto global : toDecompose) {
    auto structTy =
        cast<circt::hw::StructType>(global.getTypeAttr().getValue());
    auto fields = structTy.getElements();
    StringRef baseName = global.getSymName();

    // Create per-field globals.
    OpBuilder builder(global);
    SmallVector<GlobalOp> fieldGlobals;
    for (auto &field : fields) {
      std::string name =
          (baseName + "." + field.name.getValue()).str();
      auto fieldGlobal =
          GlobalOp::create(builder, global.getLoc(),
                           builder.getStringAttr(name),
                           TypeAttr::get(field.type));
      SymbolTable::setSymbolVisibility(
          fieldGlobal, SymbolTable::Visibility::Private);

      // If the original global has an initializer, clone it and extract
      // the field.
      if (!global.getInitRegion().empty()) {
        Block &origBlock = global.getInitRegion().front();
        Region &newRegion = fieldGlobal.getInitRegion();
        Block *newBlock = new Block();
        newRegion.push_back(newBlock);

        IRMapping mapping;
        OpBuilder initBuilder = OpBuilder::atBlockEnd(newBlock);
        for (auto &op : origBlock.without_terminator())
          initBuilder.clone(op, mapping);

        auto origYield = cast<YieldOp>(origBlock.getTerminator());
        Value origVal = mapping.lookupOrDefault(origYield.getResult());
        uint32_t idx = *structTy.getFieldIndex(field.name);
        Value extracted = circt::hw::StructExtractOp::create(
            initBuilder, origYield.getLoc(), field.type, origVal, idx);
        YieldOp::create(initBuilder, origYield.getLoc(), extracted);
      }

      symbolTable.insert(fieldGlobal);
      fieldGlobals.push_back(fieldGlobal);
    }

    // Replace reads: var.global.read @G -> per-field reads + struct_create.
    // Replace writes: var.global.write @G, %v -> struct_extract + per-field
    // writes. Collect uses first to avoid modifying while iterating.
    auto uses = SymbolTable::getSymbolUses(global, module);
    SmallVector<Operation *> users;
    if (uses) {
      for (auto &use : *uses)
        users.push_back(use.getUser());
    }

    for (auto *user : users) {
      if (auto readOp = dyn_cast<GlobalReadOp>(user)) {
        OpBuilder b(readOp);
        SmallVector<Value> fieldValues;
        for (auto [i, field] : llvm::enumerate(fields)) {
          auto fieldRead = GlobalReadOp::create(
              b, readOp.getLoc(),
              field.type,
              FlatSymbolRefAttr::get(fieldGlobals[i].getSymNameAttr()));
          fieldValues.push_back(fieldRead);
        }
        Value aggregate =
            createAggregate(b, readOp.getLoc(), structTy, fieldValues);
        readOp.getResult().replaceAllUsesWith(aggregate);
        readOp.erase();
      } else if (auto writeOp = dyn_cast<GlobalWriteOp>(user)) {
        OpBuilder b(writeOp);
        auto fieldValues =
            extractFields(b, writeOp.getLoc(), writeOp.getValue(), structTy);
        for (auto [i, field] : llvm::enumerate(fields)) {
          GlobalWriteOp::create(
              b, writeOp.getLoc(),
              FlatSymbolRefAttr::get(fieldGlobals[i].getSymNameAttr()),
              fieldValues[i]);
        }
        writeOp.erase();
      }
    }

    global.erase();
  }
}
