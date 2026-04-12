#include "slkit/Dialect/Var/VarOps.h"
#include "slkit/Dialect/Var/VarPasses.h"
#include "mlir/IR/SymbolTable.h"

using namespace mlir;
using namespace slkit::var;

namespace slkit {
namespace var {
#define GEN_PASS_DEF_VARGLOBALDSE
#include "slkit/Dialect/Var/Passes.h.inc"
} // namespace var
} // namespace slkit

namespace {
struct GlobalDSEPass : public slkit::var::impl::VarGlobalDSEBase<GlobalDSEPass> {
  using Base::Base;
  void runOnOperation() override;
};
} // namespace

void GlobalDSEPass::runOnOperation() {
  ModuleOp module = getOperation();
  SymbolTable symbolTable(module);

  // Collect private globals that have no reads.
  SmallVector<GlobalOp> deadGlobals;
  for (auto global : module.getOps<GlobalOp>()) {
    if (!global.isPrivate())
      continue;
    auto uses = SymbolTable::getSymbolUses(global, module);
    if (!uses)
      continue;
    bool hasRead = false;
    for (auto &use : *uses) {
      if (isa<GlobalReadOp>(use.getUser())) {
        hasRead = true;
        break;
      }
    }
    if (!hasRead)
      deadGlobals.push_back(global);
  }

  // Remove writes and globals.
  for (auto global : deadGlobals) {
    auto uses = SymbolTable::getSymbolUses(global, module);
    if (uses) {
      for (auto &use : *uses)
        use.getUser()->erase();
    }
    global.erase();
  }
}
