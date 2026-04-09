//===- GlobalSRA.cpp - Scalar replacement of aggregate globals -----------===//
//
// Splits record-typed globals into per-field scalar globals when all
// accesses are field-by-field (read_global + get_field, or
// read_global + set_field + write_global).
//
//===----------------------------------------------------------------------===//

#include "aslkit/Transforms/Passes.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/IRMapping.h"

using namespace mlir;
using namespace aslkit;

namespace {

struct GlobalSRAPass
    : public PassWrapper<GlobalSRAPass, OperationPass<ModuleOp>> {

  StringRef getArgument() const override { return "asl-global-sra"; }
  StringRef getDescription() const override {
    return "Split record globals into per-field scalar globals";
  }

  void runOnOperation() override {
    ModuleOp module = getOperation();
    OpBuilder builder(&getContext());

    // Collect candidate globals: record-typed globals where all uses are
    // field-by-field access patterns.
    SmallVector<asl::GlobalOp> candidates;
    for (auto globalOp : module.getOps<asl::GlobalOp>()) {
      auto recTy = dyn_cast<asl::RecordType>(globalOp.getType());
      if (!recTy)
        continue;
      if (isSplittable(module, globalOp.getSymName(), recTy))
        candidates.push_back(globalOp);
    }

    for (auto globalOp : candidates)
      splitGlobal(module, globalOp, builder);
  }

private:
  /// Check if a global can be split: must be never written, and all reads
  /// must flow only to get_field ops.
  bool isSplittable(ModuleOp module, StringRef name, asl::RecordType recTy) {
    // Reject if there are any writes.
    bool hasWrites = false;
    module.walk([&](asl::WriteGlobalOp op) {
      if (op.getGlobalName() == name)
        hasWrites = true;
    });
    if (hasWrites)
      return false;

    // All read_global uses must flow only to get_field ops.
    bool valid = true;
    module.walk([&](asl::ReadGlobalOp readOp) {
      if (readOp.getGlobalName() != name)
        return;
      for (auto *user : readOp.getResult().getUsers()) {
        if (!isa<asl::GetFieldOp>(user)) {
          valid = false;
          return;
        }
      }
    });
    return valid;
  }

  /// Split a record global into per-field globals and rewrite accesses.
  void splitGlobal(ModuleOp module, asl::GlobalOp globalOp,
                   OpBuilder &builder) {
    auto recTy = cast<asl::RecordType>(globalOp.getType());
    StringRef globalName = globalOp.getSymName();
    auto fields = recTy.getFields();

    // Create per-field globals.
    builder.setInsertionPoint(globalOp);
    llvm::StringMap<StringRef> fieldGlobalNames;
    SmallVector<std::string> nameStorage;
    for (const auto &fi : fields) {
      nameStorage.push_back(
          (globalName + "." + fi.name.getValue()).str());
    }
    for (size_t i = 0; i < fields.size(); i++) {
      auto fieldGlobal = asl::GlobalOp::create(
          builder, globalOp.getLoc(), nameStorage[i], fields[i].type);
      // Copy initializer for this field from the original global.
      if (!globalOp.getInitializer().empty()) {
        auto &initBlock = globalOp.getInitializer().front();
        auto yieldOp =
            cast<asl::GlobalYieldOp>(initBlock.getTerminator());
        Value initVal = yieldOp.getValue();
        if (auto recCreate =
                initVal.getDefiningOp<asl::RecordCreateOp>()) {
          // Record constructor: extract the i-th field value.
          Value fieldVal = recCreate.getFields()[i];
          auto &fieldRegion = fieldGlobal.getInitializer();
          auto *block = new Block();
          fieldRegion.push_back(block);
          builder.setInsertionPointToStart(block);
          // Clone all ops in the init block up to and including the
          // field value's definition.
          IRMapping mapping;
          for (auto &op : initBlock.without_terminator()) {
            builder.clone(op, mapping);
          }
          Value mapped = mapping.lookupOrDefault(fieldVal);
          asl::GlobalYieldOp::create(builder, globalOp.getLoc(), mapped);
          builder.setInsertionPoint(globalOp);
        }
      }
      fieldGlobalNames[fields[i].name.getValue()] = nameStorage[i];
    }

    // Rewrite read_global + get_field → read_global of field global.
    SmallVector<asl::ReadGlobalOp> reads;
    module.walk([&](asl::ReadGlobalOp op) {
      if (op.getGlobalName() == globalName)
        reads.push_back(op);
    });

    for (auto readOp : reads) {
      SmallVector<Operation *> toErase;
      for (auto *user : llvm::make_early_inc_range(readOp.getResult().getUsers())) {
        if (auto getField = dyn_cast<asl::GetFieldOp>(user)) {
          StringRef fieldName = getField.getFieldName();
          auto it = fieldGlobalNames.find(fieldName);
          if (it == fieldGlobalNames.end())
            continue;
          builder.setInsertionPoint(getField);
          auto newRead = asl::ReadGlobalOp::create(
              builder, getField.getLoc(), getField.getType(), it->second);
          getField.replaceAllUsesWith(newRead.getResult());
          toErase.push_back(getField);
        }
      }
      for (auto *op : toErase)
        op->erase();
      if (readOp.getResult().use_empty())
        readOp.erase();
    }

    // All uses have been rewritten (no writes exist). Erase the original.
    globalOp.erase();
  }
};

} // namespace

std::unique_ptr<Pass> aslkit::createGlobalSRAPass() {
  return std::make_unique<GlobalSRAPass>();
}
