//===- Model.h - The interface of residual functions ------------*- C++ -*-===//
//
// The parts of the backends that depend only on the static IR: the
// preparation of the residual functions, the processor state that holds what
// the roots read and write, the outcomes and payloads of the roots, their
// encodings, and the names of cuts.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_MODEL_MODEL_H
#define ISAKIT_MODEL_MODEL_H

#include "isakit/Dialect/ISA/ISA.h"

#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/BuiltinOps.h"
#include "llvm/ADT/APInt.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringMap.h"

#include <cassert>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace isakit::model {

/// Turns the control flow of the residual functions into structured control
/// flow. Poison values of the static IR become default values, and the exits
/// that end with isa.unreachable return poison values. A module of dynamic IR
/// is an error that names the backend.
mlir::LogicalResult prepare(mlir::ModuleOp module, llvm::StringRef backend);

/// Replaces each isa.clmul with the exclusive or of the shifted copies of its
/// right operand that the bits of its left operand select, for backends that
/// have no carry-less multiplication.
void expandClmul(mlir::ModuleOp module);

/// Returns the width of an index into an array of `length` elements.
unsigned indexWidth(uint64_t length);

/// Returns whether a root takes the instruction, which it does when it has
/// an encoding or reads bits of one.
bool takesInstruction(mlir::func::FuncOp func);

/// The fixed bits of the encoding of a root, and those of the patterns of
/// its isa.exclude, which its instructions do not match.
struct Encoding {
  llvm::APInt mask;
  llvm::APInt value;
  llvm::SmallVector<std::pair<llvm::APInt, llvm::APInt>> exclude;

  bool matches(const llvm::APInt &instruction) const {
    if ((instruction & mask) != value)
      return false;
    return llvm::none_of(exclude, [&](const auto &e) {
      return (instruction & e.first) == e.second;
    });
  }
};

/// Returns the fixed bits of the isa.encoding and isa.exclude of a root, if
/// it has an encoding.
std::optional<Encoding> encodingOf(mlir::func::FuncOp func);

/// Returns the name of a cut from its callee, the setter flag, and its static
/// parameters. Cuts with the same name may differ in their types.
std::string cutName(isakit::isa::CutOp cut);

using Bounds = std::pair<llvm::APInt, llvm::APInt>;

/// A field of the state, named by its access path from the state, such as
/// PSTATE.N for the field N of the nested structure PSTATE.
struct StateField {
  std::string name;
  mlir::Type type;
  /// The range of a bounded integer, from isa.range.
  std::optional<Bounds> range;
};

/// Where a global of an input or output lives in the state.
struct Place {
  std::string field;
  /// The index of an element of an array field.
  std::optional<uint64_t> index;
  unsigned indexWidth = 0;
};

/// How a backend names the parts of the state.
struct Naming {
  /// Returns a valid name for a part of a path.
  std::function<std::string(llvm::StringRef)> identifier;
  /// Returns whether a name may not be used in the structure at an access
  /// path, where the state itself has the empty path.
  std::function<bool(llvm::StringRef, llvm::StringRef)> reserved;
};

/// The state, outcomes, and payloads of the roots of a module of residual
/// functions.
class Interface {
public:
  using FailFn = std::function<void(mlir::Location, const llvm::Twine &)>;

  /// Collects the interface of every function of a module. Each error is
  /// reported through `fail`.
  static mlir::FailureOr<Interface> get(mlir::ModuleOp module,
                                        const Naming &naming, FailFn fail);

  /// The residual functions in the order of the module.
  llvm::SmallVector<mlir::func::FuncOp> roots;
  /// The fields of the state in order of first use. A bounded integer that
  /// roots hold at different widths has the widest.
  std::vector<StateField> fields;
  /// The access paths of the nested structures of the state.
  std::vector<std::string> interiors;
  /// The labels of the outcomes of every root, sorted, followed by
  /// Undecoded.
  llvm::SmallVector<std::string> outcomes;
  /// The type of the payload of each exception type that some root raises.
  llvm::MapVector<llvm::StringRef, mlir::Type> payloads;
  /// The width in bits of the instruction window that the roots take, from
  /// the length of their encodings, or 32 when no root has one.
  unsigned window = 32;

  /// Returns the field at an access path.
  const StateField &field(llvm::StringRef access) const {
    auto it = fieldIndex.find(access);
    assert(it != fieldIndex.end() && "no field at this access path");
    return fields[it->second];
  }

  /// Returns where the global of an input or output name lives, which must
  /// be a global of some root.
  const Place &placeOf(llvm::StringRef name) const;

  /// Returns the type of the value at a place, which is the element type for
  /// an element of an array field.
  mlir::Type typeAt(const Place &place) const;

private:
  struct Entry;
  class Builder;

  llvm::StringMap<unsigned> fieldIndex;
  llvm::StringMap<Place> places;
};

} // namespace isakit::model

#endif // ISAKIT_MODEL_MODEL_H
