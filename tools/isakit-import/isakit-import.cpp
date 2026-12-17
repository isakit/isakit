//===- isakit-import.cpp - Import serialized ASL ASTs into MLIR -----------===//
//
// Reads a typed ASL AST serialized by `aslref --serialize-bin`, imports it
// into the dynamic IR, verifies the result, and prints it.
//
//===----------------------------------------------------------------------===//

#include "isakit/ASL/Import.h"
#include "isakit/ASL/Reader.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"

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

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "isakit ASL importer\n");

  Expected<std::unique_ptr<isakit::asl::Program>> program =
      isakit::asl::readProgramFile(inputFilename);
  if (!program) {
    WithColor::error(errs(), "isakit-import")
        << toString(program.takeError()) << "\n";
    return 1;
  }

  mlir::MLIRContext context;
  SourceMgr sourceMgr;
  mlir::SourceMgrDiagnosticHandler diagnostics(sourceMgr, &context);
  context.loadDialect<mlir::arith::ArithDialect, mlir::cf::ControlFlowDialect,
                      mlir::func::FuncDialect, mlir::ub::UBDialect,
                      circt::hw::HWDialect, isakit::ap::APDialect,
                      isakit::isa::ISADialect, isakit::var::VarDialect>();
  isakit::asl::ImportResult result =
      isakit::asl::importProgram(**program, context);
  bool verified = succeeded(mlir::verify(*result.module));

  std::error_code ec;
  ToolOutputFile output(outputFilename, ec, sys::fs::OF_None);
  if (ec) {
    WithColor::error(errs(), "isakit-import") << ec.message() << "\n";
    return 1;
  }
  result.module->print(output.os());
  output.keep();

  if (result.failures)
    WithColor::error(errs(), "isakit-import")
        << result.failures << " declarations could not be imported\n";
  return result.failures || !verified ? 1 : 0;
}
