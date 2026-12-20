//===- Conversion.h - Static IR to the smt dialect --------------*- C++ -*-===//
//
// The conversion of the residual functions of the static IR to functions
// over the sorts of the smt dialect.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_LIB_SMT_CONVERSION_H
#define ISAKIT_LIB_SMT_CONVERSION_H

#include "isakit/Dialect/ISA/ISA.h"

#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/Builders.h"
#include "mlir/Transforms/DialectConversion.h"

#include <optional>
#include <string>

namespace isakit::smtlib {

/// Converts the types of the static IR to SMT sorts. A structure becomes its
/// fields, an array of structures one array per field, an array of one
/// element its element, and an enumeration the position of its label. The
/// labels of Outcome take their positions from the outcomes of the
/// interface.
class SortConverter : public mlir::TypeConverter {
public:
  explicit SortConverter(llvm::ArrayRef<std::string> outcomes);

  /// Returns the labels of an enumeration.
  llvm::SmallVector<llvm::StringRef> labels(isakit::isa::EnumType type) const;

  /// Returns the width of the bitvector of an enumeration.
  unsigned enumWidth(isakit::isa::EnumType type) const;

  /// Returns the position of a label of an enumeration.
  std::optional<unsigned> labelIndex(isakit::isa::EnumType type,
                                     llvm::StringRef label) const;

  /// Returns the sorts of a type, which are empty when it has none.
  llvm::SmallVector<mlir::Type> sorts(mlir::Type type) const;

  /// Returns the default value of a type, which is zero, the first label,
  /// or an array of default elements.
  llvm::SmallVector<mlir::Value>
  defaults(mlir::OpBuilder &b, mlir::Location loc, mlir::Type type) const;

private:
  llvm::SmallVector<std::string> outcomes;
};

/// The attribute that names the SMT symbols of a cut or a choice.
inline constexpr llvm::StringLiteral symbolAttr = "isakit.smt_symbol";

/// Returns a part of a symbol for a name, keeping letters, digits, and
/// underscores.
std::string symbolPart(llvm::StringRef name);

/// Appends the names of the sorts of a type, in the order of the sorts,
/// where each field of a structure adds its name to the prefix.
void sortNames(mlir::Type type, const std::string &prefix,
               llvm::SmallVectorImpl<std::string> &names);

/// Returns a bitvector truncated or extended to a width.
mlir::Value resize(mlir::OpBuilder &b, mlir::Location loc, mlir::Value v,
                   unsigned width, bool isSigned);

/// Makes the environment explicit in a function with cuts. The function takes
/// the environment as its last argument and returns it as its last result,
/// each isa.cut takes the current environment as its last operand and
/// produces the next one as its last result, and each scf.if and
/// scf.index_switch that contains a cut yields the environment as its last
/// result.
void threadEnvironment(mlir::func::FuncOp func, mlir::Type env);

/// Replaces scf.if and scf.index_switch with selects. The operations of the
/// static IR are pure, so the operations of every branch run.
void flattenControlFlow(mlir::func::FuncOp func);

/// Converts a function without structured control flow to a function over
/// SMT sorts. With a flat memory, the environment is an array of bytes that
/// the memory accesses among the cuts read and write, and the callees of the
/// memory accesses whose signatures are not recognized are appended to
/// `fallbacks`.
mlir::LogicalResult
convertFunction(mlir::func::FuncOp func, SortConverter &converter,
                bool flatMemory, llvm::SmallVectorImpl<std::string> &fallbacks);

} // namespace isakit::smtlib

#endif // ISAKIT_LIB_SMT_CONVERSION_H
