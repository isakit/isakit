//===- Model.h - The interface of residual functions ------------*- C++ -*-===//
//
// The parts of the backends that depend only on the static IR: the
// preparation of the residual functions, the processor state that holds what
// the roots read and write, the outcomes and payloads of the roots, their
// encodings and the root that decodes an instruction, the names of cuts, the
// instructions of programs, and how a step advances the PC.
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

/// Returns whether a root takes arguments other than an instruction, which
/// the specializer marks with isa.typed.
bool takesArguments(mlir::func::FuncOp func);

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

/// A value that a linker writes into fields of an instruction, from the address
/// of a symbol.
struct Relocation {
  enum class Kind {
    /// The address of the symbol with the addend.
    Address,
    /// The distance of that address from the origin.
    Distance,
    /// The distance of the page of that address from the page of the origin,
    /// for pages of 4 KiB.
    PageDistance,
  };
  /// `width` bits of the instruction from `bit`, which hold those of the value
  /// from `shift`.
  struct Field {
    unsigned bit;
    unsigned width;
    unsigned shift;
  };

  Kind kind;
  /// The value is a signed number of `bits` bits and a multiple of 2^`align`.
  unsigned bits;
  unsigned align;
  std::vector<Field> fields;
  std::string symbol = "";
  /// A number that differs for symbols of the same name.
  uint64_t index = 0;
  /// Whether the value refers to the entry of the symbol in the global offset
  /// table and not to the symbol.
  bool got = false;
  int64_t addend = 0;
  /// The origin of a distance, as an offset from the instruction.
  uint64_t origin = 0;
};

/// An instruction of a program that a model runs.
struct Instruction {
  uint64_t offset;
  llvm::APInt window;
  /// The number of low bits of the window that the instruction occupies.
  unsigned bits;
  /// A description of the instruction for the listing of the program.
  std::string comment;
  /// The function that starts at the instruction, in a program of several
  /// functions, or empty.
  std::string label;
  /// The value of the fields that a linker writes, which the window leaves
  /// zero.
  std::optional<Relocation> relocation = std::nullopt;

  /// Returns the bits of the window in the fields of the relocation.
  llvm::APInt fieldMask() const;
};

/// Returns the first root of a module whose encoding an instruction window
/// matches, or null.
mlir::func::FuncOp decodedRoot(llvm::ArrayRef<mlir::func::FuncOp> roots,
                               const llvm::APInt &window);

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
  /// The fields of the state, in the order of the isa.state of the module when
  /// it has one, and in order of first use otherwise. A bounded integer that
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
  /// Whether the module declares the state in isa.state, so that it does not
  /// depend on the roots.
  bool declared = false;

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

/// How a step advances the PC past an instruction that retires without
/// branching, which the Arm pseudocode does outside the instruction.
struct Advance {
  enum class Kind {
    /// The model cannot advance the PC.
    None,
    /// The roots that retire write the PC themselves.
    Self,
    /// No root writes the PC, and the step adds 4 to it after a root that
    /// retires.
    Plain,
    /// Every root that writes the PC writes the field Branchtypetaken, and the
    /// step sets it to the label BranchType_UNKNOWN before the root and adds 4
    /// to the PC after a root that retires and leaves the label.
    Marker,
  };
  Kind kind = Kind::None;
  /// The field of the PC, which is RIP in a model of x86-64 and PC in the
  /// others.
  std::string pc;
  /// Why the model cannot advance the PC, for a model whose state has a PC.
  std::string reason;
};

/// Returns how the step of a model advances the PC.
Advance advanceOf(mlir::ModuleOp module, const Interface &iface);

} // namespace isakit::model

#endif // ISAKIT_MODEL_MODEL_H
