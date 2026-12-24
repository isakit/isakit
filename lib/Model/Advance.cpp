//===- Advance.cpp - How a step advances the PC ---------------------------===//
//
// Decides how the step of a model advances the PC past an instruction that
// retires without branching, which the backends that run programs share.
//
//===----------------------------------------------------------------------===//

#include "isakit/Model/Model.h"

using namespace mlir;
using namespace isakit::model;
namespace ISA = isakit::isa;

func::FuncOp isakit::model::decodedRoot(ArrayRef<func::FuncOp> roots,
                                        const llvm::APInt &window) {
  for (func::FuncOp func : roots) {
    std::optional<Encoding> encoding = encodingOf(func);
    if (encoding && encoding->mask.getBitWidth() == window.getBitWidth() &&
        encoding->matches(window))
      return func;
  }
  return {};
}

llvm::APInt Instruction::fieldMask() const {
  llvm::APInt mask(window.getBitWidth(), 0);
  if (relocation)
    for (const Relocation::Field &field : relocation->fields)
      mask.setBits(field.bit, field.bit + field.width);
  return mask;
}

/// Returns whether a root writes a field of the state.
static bool writes(func::FuncOp func, const Interface &iface,
                   StringRef field) {
  for (unsigned i = 0; i < func.getNumResults(); ++i) {
    auto output = func.getResultAttrOfType<StringAttr>(i, "isa.output");
    if (output && output.getValue().starts_with("global:") &&
        iface.placeOf(output.getValue()).field == field)
      return true;
  }
  return false;
}

/// Returns whether a root has the outcome Retired.
static bool retires(func::FuncOp func) {
  auto outcome =
      func.getNumResults()
          ? dyn_cast<ISA::EnumType>(func.getFunctionType().getResult(0))
          : ISA::EnumType();
  return outcome &&
         llvm::is_contained(outcome.getLabels(),
                            StringAttr::get(outcome.getContext(), "Retired"));
}

Advance isakit::model::advanceOf(ModuleOp module, const Interface &iface) {
  auto hasField = [&](StringRef name) {
    return llvm::any_of(iface.fields,
                        [&](const StateField &f) { return f.name == name; });
  };
  Advance result;
  for (StringRef name : {"PC", "RIP"})
    if (hasField(name)) {
      result.pc = name.str();
      break;
    }
  if (result.pc.empty() || !llvm::is_contained(iface.outcomes, "Retired"))
    return result;
  // The roots of a Sail specification that retire write the PC, as the roots
  // of spec/riscv/isakit.sail do through tick_pc, and so do those of the SDM,
  // whose step writes RIP.
  auto frontend = module->getAttrOfType<StringAttr>("isa.frontend");
  if (frontend &&
      (frontend.getValue() == "sail" || frontend.getValue() == "intel") &&
      llvm::all_of(iface.roots, [&](func::FuncOp func) {
        return !retires(func) || writes(func, iface, result.pc);
      })) {
    result.kind = Advance::Kind::Self;
    return result;
  }
  if (iface.window != 32 || result.pc != "PC")
    return result;
  // Every branch writes Branchtypetaken through Hint_Branch, so a label that
  // no branch writes shows that the instruction did not branch. A root that
  // writes the PC without the field is a branch that the model cannot tell
  // apart, as when Hint_Branch is cut.
  bool marked = hasField("Branchtypetaken");
  for (func::FuncOp func : iface.roots)
    if (writes(func, iface, "PC") &&
        !(marked && writes(func, iface, "Branchtypetaken"))) {
      result.reason =
          "the root " + func.getSymName().str() + " writes the PC and " +
          (marked ? "not" : "the state has no") + " Branchtypetaken";
      return result;
    }
  if (marked) {
    auto enumType = dyn_cast<ISA::EnumType>(iface.field("Branchtypetaken").type);
    if (!enumType ||
        !llvm::is_contained(enumType.getLabels(),
                            StringAttr::get(module.getContext(),
                                            "BranchType_UNKNOWN"))) {
      result.reason = "BranchType has no label BranchType_UNKNOWN";
      return result;
    }
    result.kind = Advance::Kind::Marker;
    return result;
  }
  result.kind = Advance::Kind::Plain;
  return result;
}
