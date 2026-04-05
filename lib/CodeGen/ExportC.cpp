//===- ExportC.cpp - Export ASL IR to C code ------------------------------===//
//
// This file implements C code emission from the ASL MLIR dialect.
//
//===----------------------------------------------------------------------===//

#include "aslkit/CodeGen/ExportC.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Operation.h"
#include "mlir/Support/LogicalResult.h"
#include "llvm/ADT/TypeSwitch.h"
#include "llvm/Support/raw_ostream.h"

using namespace mlir;
using namespace aslkit::asl;

//===----------------------------------------------------------------------===//
// CEmitter
//===----------------------------------------------------------------------===//

namespace {

/// Main emitter class. Walks the ASL IR and produces C code.
class CEmitter {
public:
  explicit CEmitter(llvm::raw_ostream &os) : os(os) {}

  /// Emit a complete C header with type declarations and function prototypes.
  LogicalResult emitHeader(ModuleOp module);

  /// Emit function definitions for all functions in the module.
  LogicalResult emitDefinitions(ModuleOp module);

  /// Emit function definitions for a subset of functions (for split output).
  LogicalResult emitDefinitions(ModuleOp module, unsigned splitIndex,
                                unsigned splitCount);

private:
  llvm::raw_ostream &os;

  /// Current indentation level.
  unsigned indentLevel = 0;

  /// Counter for generating unique temporary variable names.
  unsigned nextTempId = 0;

  /// Map from SSA values to their C variable names.
  llvm::DenseMap<Value, std::string> valueNames;

  /// Generate a fresh temporary name.
  std::string freshName() { return "v" + std::to_string(nextTempId++); }

  /// Get or assign a name for an SSA value.
  std::string getName(Value val);

  /// Assign a specific name to an SSA value.
  void setName(Value val, const std::string &name);

  /// Emit current indentation.
  void indent();

  /// RAII helper for indentation.
  struct IndentScope {
    CEmitter &emitter;
    IndentScope(CEmitter &e) : emitter(e) { ++emitter.indentLevel; }
    ~IndentScope() { --emitter.indentLevel; }
  };
};

} // namespace

//===----------------------------------------------------------------------===//
// Helpers
//===----------------------------------------------------------------------===//

std::string CEmitter::getName(Value val) {
  auto it = valueNames.find(val);
  if (it != valueNames.end())
    return it->second;
  std::string name = freshName();
  valueNames[val] = name;
  return name;
}

void CEmitter::setName(Value val, const std::string &name) {
  valueNames[val] = name;
}

void CEmitter::indent() {
  for (unsigned i = 0; i < indentLevel; ++i)
    os << "  ";
}

//===----------------------------------------------------------------------===//
// Header emission
//===----------------------------------------------------------------------===//

LogicalResult CEmitter::emitHeader(ModuleOp module) {
  // TODO: emit #pragma once, #include "aslrt.h", type decls, prototypes.
  return success();
}

//===----------------------------------------------------------------------===//
// Definition emission
//===----------------------------------------------------------------------===//

LogicalResult CEmitter::emitDefinitions(ModuleOp module) {
  // TODO: emit function definitions.
  return success();
}

LogicalResult CEmitter::emitDefinitions(ModuleOp module, unsigned splitIndex,
                                        unsigned splitCount) {
  // TODO: emit function definitions for split index.
  return success();
}

//===----------------------------------------------------------------------===//
// Public API
//===----------------------------------------------------------------------===//

namespace aslkit {

LogicalResult exportCHeader(ModuleOp module, llvm::raw_ostream &os) {
  CEmitter emitter(os);
  return emitter.emitHeader(module);
}

LogicalResult
exportC(ModuleOp module,
        llvm::function_ref<llvm::raw_ostream &(unsigned splitIndex)> getStream,
        const ExportCOptions &options) {
  for (unsigned i = 0; i < options.splitCount; ++i) {
    llvm::raw_ostream &os = getStream(i);
    os << "#include \"aslgen.h\"\n\n";
    CEmitter emitter(os);
    if (failed(emitter.emitDefinitions(module, i, options.splitCount)))
      return failure();
  }
  return success();
}

LogicalResult exportC(ModuleOp module, llvm::raw_ostream &os) {
  CEmitter emitter(os);
  if (failed(emitter.emitHeader(module)))
    return failure();
  if (failed(emitter.emitDefinitions(module)))
    return failure();
  return success();
}

} // namespace aslkit
