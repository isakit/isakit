//===- Configured.h - Calls decided by a configuration ----------*- C++ -*-===//
//
// The parts of a configuration that the partial evaluator and the checker
// apply the same way: the values of features and implementation choices, the
// pinned state, and the parsing of the values written in a configuration.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_LIB_SPECIALIZE_CONFIGURED_H
#define ISAKIT_LIB_SPECIALIZE_CONFIGURED_H

#include "isakit/Specialize/Config.h"
#include "isakit/Specialize/Evaluator.h"
#include "isakit/Specialize/Value.h"

#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/BuiltinOps.h"

#include "llvm/Support/Error.h"

namespace isakit::spec {

/// Returns the name of a function without the suffix that the ASL type checker
/// gives overloads or the tag that the Intel importer gives functions.
llvm::StringRef baseName(llvm::StringRef symbol);

/// Returns the function of a name, or the one function whose name is that
/// name followed by a suffix of baseName, or null.
mlir::func::FuncOp lookupFunction(mlir::ModuleOp module, llvm::StringRef name);

/// Parses a value written in a configuration for a value of the given type.
/// A bitvector takes its width from the number of digits, and `like` gives
/// the width it must have when present.
std::optional<RuntimeValue> parseValue(llvm::StringRef text, mlir::Type type,
                                       const RuntimeValue *like = nullptr);

/// How a call is decided by the configuration.
struct ConfiguredCall {
  enum class Kind {
    /// The call is evaluated normally.
    None,
    /// The configuration gives the result.
    Value,
    /// An implementation choice without a value, which is an input.
    Choice,
    /// The callee is a cut.
    Cut,
    /// The configuration gives a value that the result type does not allow.
    Invalid,
  };
  Kind kind = Kind::None;
  RuntimeValue value;
  /// The string naming the choice.
  std::string choice;
};

/// Decides a call from its callee and its static arguments. An argument the
/// decision needs that is not static is null.
ConfiguredCall decideCall(const Config &config, mlir::func::FuncOp callee,
                          llvm::ArrayRef<const RuntimeValue *> args);

/// Returns the result that the configuration gives a call in the initializer of
/// a global, or nothing when it gives none. Sets `problem` to the reason when
/// the call cannot be evaluated either.
std::optional<llvm::SmallVector<RuntimeValue>>
configuredValue(const Config &config, mlir::func::FuncOp callee,
                llvm::ArrayRef<RuntimeValue> args,
                std::string *problem = nullptr);

/// A global or a field of one, named by a path of element positions.
struct StatePath {
  mlir::StringAttr global;
  llvm::SmallVector<unsigned> path;
  mlir::Type type;
};

/// Resolves a path such as `PSTATE.EL` or `_R[3]` against the globals of a
/// module.
std::optional<StatePath> resolvePath(mlir::ModuleOp module,
                                     llvm::StringRef text);

/// Formats a path as written in a configuration.
std::string formatPath(mlir::ModuleOp module, const StatePath &path);

/// An argument of a root or a field of one, named by a path of element
/// positions.
struct ArgumentPath {
  unsigned index;
  llvm::SmallVector<unsigned> path;
  mlir::Type type;
};

/// Resolves the fields and elements of a path such as `.a.b[2]` from a type,
/// which becomes the type of the leaf.
std::optional<llvm::SmallVector<unsigned>> resolveFields(mlir::Type &type,
                                                         llvm::StringRef text);

/// Formats the fields and elements of a path from a type.
std::string formatFields(mlir::Type type, llvm::ArrayRef<unsigned> path);

/// Returns the integers of the variables of a module whose range the roots
/// assume and the language does not check when it assigns them, which only the
/// ISA language of Intel leaves unchecked.
llvm::SmallVector<std::pair<StatePath, std::pair<llvm::APInt, llvm::APInt>>>
uncheckedRanges(mlir::ModuleOp module, Machine &machine);

/// Resolves a path such as `gva.Virtaddr` against the arguments of a root,
/// which the importer names with isa.name.
std::optional<ArgumentPath> resolveArgument(mlir::func::FuncOp root,
                                            llvm::StringRef text);

/// Formats a path of an argument of a root.
std::string formatArgument(mlir::func::FuncOp root, const ArgumentPath &path);

/// A value with the shape of an argument of a root, and the bounds that the
/// types of its integers give them.
struct ArgumentShape {
  RuntimeValue value;
  llvm::SmallVector<IntegerBounds> integers;
};

/// Calls the function that gives the arguments of a root their shapes with a
/// machine. It takes the parameters of the root, whose values the
/// configuration gives. Returns the shape of each argument, or an error
/// message.
llvm::Expected<llvm::SmallVector<ArgumentShape>>
argumentShapes(const Root &root, mlir::func::FuncOp source, Machine &machine);

/// The bounds of a range of integers.
using IntegerRange = std::pair<llvm::APInt, llvm::APInt>;

/// Returns the range of the integer at a path of an argument. It is the value
/// or the range that the configuration gives it, written as a value or as
/// bounds separated by `..`, which must be within one interval of its type, or
/// that of its type. An integer whose type has no bounds, or allows values with
/// gaps between them, has no range of its own. The message of an error follows
/// the name of the argument.
llvm::Expected<std::optional<IntegerRange>>
argumentRange(const ArgumentShape &argument, llvm::ArrayRef<unsigned> path,
              const std::string *text);

/// Returns whether a root without an encoding takes the unit value of Sail,
/// the empty structure, as its one argument.
bool takesUnit(mlir::func::FuncOp root);

/// The fixed bits of a bitvector pinned with free bits, written as `x` in its
/// value, and the mask of the fixed bits.
struct BitPattern {
  llvm::APInt value;
  llvm::APInt mask;
};

/// Parses a pinned value of a bitvector type with at least one free bit.
std::optional<BitPattern> parsePattern(llvm::StringRef text, mlir::Type type,
                                       const RuntimeValue *like = nullptr);

/// Parses a pinned value of an enumeration type that allows several labels,
/// written as the labels separated by `|`, and returns their indices in
/// order.
std::optional<llvm::SmallVector<unsigned>> parseLabels(llvm::StringRef text,
                                                       mlir::Type type);

/// Returns whether a value matches the fixed bits of a pattern.
bool matchesPattern(const RuntimeValue &value, const BitPattern &pattern);

/// Returns whether a pinned value fits the leaf at a path of an initial
/// value: a bitvector must have the width of a bitvector leaf.
bool fitsLeaf(const RuntimeValue &base, llvm::ArrayRef<unsigned> path,
              const RuntimeValue &pin);

/// Returns a value of a type with the leaf at a path replaced. A structure
/// along the path that is not yet an aggregate becomes one whose other
/// fields are unspecified.
RuntimeValue withPinnedLeaf(const RuntimeValue &base, mlir::Type type,
                            llvm::ArrayRef<unsigned> path,
                            const RuntimeValue &leaf);

} // namespace isakit::spec

#endif // ISAKIT_LIB_SPECIALIZE_CONFIGURED_H
