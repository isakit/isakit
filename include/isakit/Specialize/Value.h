//===- Value.h - Runtime values of the evaluator ----------------*- C++ -*-===//
//
// A runtime value is one value of the dynamic IR. Aggregates are immutable
// and shared by reference count, and an update copies the elements only when
// they are shared. An unspecified value stands for the result of an
// operation whose precondition does not hold, which is some value of its
// type. A poison value stands for ub.poison, which absorbs every operation
// that consumes it, as the upstream folds treat it.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SPECIALIZE_VALUE_H
#define ISAKIT_SPECIALIZE_VALUE_H

#include "isakit/Dialect/AP/Arith.h"

#include "mlir/IR/BuiltinAttributes.h"
#include "mlir/IR/Types.h"
#include "llvm/ADT/APInt.h"
#include "llvm/Support/raw_ostream.h"

#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace isakit::spec {

class RuntimeValue;
struct Cell;
using Elements = std::vector<RuntimeValue>;

class RuntimeValue {
public:
  enum class Kind : uint8_t {
    Unspecified,
    Poison,
    Int,
    Bits,
    Real,
    Bool,
    String,
    Label,
    Aggregate,
    Exception,
    Ref,
  };

  RuntimeValue() = default;

  static RuntimeValue poison();
  static RuntimeValue integer(llvm::APInt value);
  static RuntimeValue bits(llvm::APInt value);
  static RuntimeValue real(ap::num::Rational value);
  static RuntimeValue boolean(bool value);
  static RuntimeValue string(std::string value);
  static RuntimeValue label(unsigned index);
  static RuntimeValue aggregate(Elements elements);
  static RuntimeValue exception(mlir::StringAttr type, RuntimeValue payload);
  static RuntimeValue ref(std::shared_ptr<Cell> cell);

  Kind getKind() const { return static_cast<Kind>(data.index()); }
  /// Returns whether the value is unspecified or poison, neither of which a
  /// program may observe.
  bool isUnspecified() const {
    return getKind() == Kind::Unspecified || getKind() == Kind::Poison;
  }
  bool isPoison() const { return getKind() == Kind::Poison; }

  const llvm::APInt &getInt() const { return std::get<IntData>(data).value; }
  const llvm::APInt &getBits() const { return std::get<BitsData>(data).value; }
  const ap::num::Rational &getReal() const {
    return std::get<RealData>(data).value;
  }
  bool getBool() const { return std::get<BoolData>(data).value; }
  llvm::StringRef getString() const {
    return *std::get<StringData>(data).value;
  }
  unsigned getLabel() const { return std::get<LabelData>(data).index; }
  llvm::ArrayRef<RuntimeValue> getElements() const {
    return *std::get<AggregateData>(data).elements;
  }
  /// Returns the elements for an update, copying them first when another
  /// value shares them.
  Elements &getMutableElements();
  mlir::StringAttr getExceptionType() const {
    return std::get<ExceptionData>(data).type;
  }
  const RuntimeValue &getPayload() const {
    return *std::get<ExceptionData>(data).payload;
  }
  Cell &getCell() const { return *std::get<RefData>(data).cell; }

private:
  struct PoisonData {};
  struct IntData {
    llvm::APInt value;
  };
  struct BitsData {
    llvm::APInt value;
  };
  struct RealData {
    ap::num::Rational value;
  };
  struct BoolData {
    bool value;
  };
  struct StringData {
    std::shared_ptr<const std::string> value;
  };
  struct LabelData {
    unsigned index;
  };
  struct AggregateData {
    std::shared_ptr<Elements> elements;
  };
  struct ExceptionData {
    mlir::StringAttr type;
    std::shared_ptr<const RuntimeValue> payload;
  };
  struct RefData {
    std::shared_ptr<Cell> cell;
  };

  std::variant<std::monostate, PoisonData, IntData, BitsData, RealData,
               BoolData, StringData, LabelData, AggregateData, ExceptionData,
               RefData>
      data;
};

/// A storage location for a local or a global.
struct Cell {
  RuntimeValue value;
  /// The global stored in the cell, or null for a local.
  mlir::StringAttr global;
  /// The ranges of the integers of a global whose initializer yields an
  /// ARBITRARY value, each with the path of fields to it.
  std::vector<std::pair<llvm::SmallVector<unsigned>,
                        std::pair<llvm::APInt, llvm::APInt>>>
      ranges;
};

/// Returns whether two values are equal, comparing aggregates by their
/// elements. Unspecified and poison values equal only themselves.
bool equal(const RuntimeValue &a, const RuntimeValue &b);

/// Prints a value of a printable type as the reference interpreter does. The
/// type supplies the labels of an enumeration.
void printValue(llvm::raw_ostream &os, const RuntimeValue &value,
                mlir::Type type);

} // namespace isakit::spec

#endif // ISAKIT_SPECIALIZE_VALUE_H
