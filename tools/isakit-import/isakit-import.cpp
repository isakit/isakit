//===- isakit-import.cpp - Import serialized ASL ASTs into MLIR -----------===//
//
// Reads a typed ASL AST serialized by `aslref --serialize-bin`, or a typed Sail
// AST serialized by the isakit Sail plugin, imports it into the dynamic IR,
// verifies the result, and prints it.
//
//===----------------------------------------------------------------------===//

#include "isakit/ASL/Import.h"
#include "isakit/ASL/Reader.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"
#include "isakit/Sail/Import.h"
#include "isakit/Sail/Reader.h"

#include "circt/Dialect/HW/HWDialect.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlow.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/Diagnostics.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Verifier.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/ToolOutputFile.h"
#include "llvm/Support/WithColor.h"

using namespace llvm;

static cl::opt<std::string>
    inputFilename(cl::Positional, cl::desc("<input file>"), cl::init("-"));

static cl::opt<std::string> outputFilename("o", cl::desc("Output filename"),
                                           cl::value_desc("filename"),
                                           cl::init("-"));

static cl::list<std::string>
    roots("root",
          cl::desc("Function of a Sail program to import with everything it "
                   "reaches, where every function is imported without one"),
          cl::value_desc("name"));

static cl::list<std::string>
    cuts("cut",
         cl::desc("Function of a Sail program to import as a "
                  "declaration"),
         cl::value_desc("name"));

/// Returns whether a file holds a serialized Sail AST, whose header starts
/// with the string sail-ast.
static bool isSail(StringRef path) {
  ErrorOr<std::unique_ptr<MemoryBuffer>> buffer =
      MemoryBuffer::getFileOrSTDIN(path, false, false);
  return buffer && (*buffer)->getBuffer().take_front(16).contains("sail-ast");
}

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "isakit importer\n");

  mlir::MLIRContext context;
  SourceMgr sourceMgr;
  mlir::SourceMgrDiagnosticHandler diagnostics(sourceMgr, &context);
  context.loadDialect<mlir::arith::ArithDialect, mlir::cf::ControlFlowDialect,
                      mlir::func::FuncDialect, mlir::ub::UBDialect,
                      circt::hw::HWDialect, isakit::ap::APDialect,
                      isakit::isa::ISADialect, isakit::var::VarDialect>();
  mlir::OwningOpRef<mlir::ModuleOp> module;
  unsigned failures = 0;
  if (inputFilename != "-" && isSail(inputFilename)) {
    Expected<std::unique_ptr<isakit::sail::Program>> program =
        isakit::sail::readProgramFile(inputFilename);
    if (!program) {
      WithColor::error(errs(), "isakit-import")
          << toString(program.takeError()) << "\n";
      return 1;
    }
    isakit::sail::ImportOptions options;
    options.roots.assign(roots.begin(), roots.end());
    options.cuts.assign(cuts.begin(), cuts.end());
    isakit::sail::ImportResult result =
        isakit::sail::importProgram(**program, context, options);
    module = std::move(result.module);
    failures = result.failures;
  } else {
    Expected<std::unique_ptr<isakit::asl::Program>> program =
        isakit::asl::readProgramFile(inputFilename);
    if (!program) {
      WithColor::error(errs(), "isakit-import")
          << toString(program.takeError()) << "\n";
      return 1;
    }
    isakit::asl::ImportResult result =
        isakit::asl::importProgram(**program, context);
    module = std::move(result.module);
    failures = result.failures;
  }
  bool verified = succeeded(mlir::verify(*module));

  std::error_code ec;
  ToolOutputFile output(outputFilename, ec, sys::fs::OF_None);
  if (ec) {
    WithColor::error(errs(), "isakit-import") << ec.message() << "\n";
    return 1;
  }
  module->print(output.os());
  output.keep();

  if (failures)
    WithColor::error(errs(), "isakit-import")
        << failures << " declarations could not be imported\n";
  return failures || !verified ? 1 : 0;
}
