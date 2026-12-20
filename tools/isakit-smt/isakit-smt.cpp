//===- isakit-smt.cpp - Emit an SMT-LIB relation of the static IR ---------===//
//
// Reads the static IR that isakit-spec prints and writes an SMT-LIB relation
// between the state before and after a root or a number of steps.
//
//===----------------------------------------------------------------------===//

#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"
#include "isakit/SMT/Emitter.h"

#include "circt/Dialect/Comb/CombDialect.h"
#include "circt/Dialect/HW/HWDialect.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlow.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/Parser/Parser.h"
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

static cl::opt<std::string> root("root", cl::desc("The root of the relation"),
                                 cl::init(""));

static cl::opt<unsigned> steps("steps",
                               cl::desc("The number of steps of the relation"),
                               cl::init(1));

static cl::opt<std::string>
    prefix("prefix",
           cl::desc("A prefix of every symbol of the relation"),
           cl::init(""));

static cl::opt<bool> flatMemory(
    "flat-memory",
    cl::desc("Make the environment a flat memory of bytes that the memory "
             "accesses read and write"));

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "isakit SMT backend\n");

  mlir::MLIRContext context;
  context.loadDialect<mlir::arith::ArithDialect, mlir::cf::ControlFlowDialect,
                      mlir::func::FuncDialect, mlir::scf::SCFDialect,
                      mlir::ub::UBDialect, circt::comb::CombDialect,
                      circt::hw::HWDialect, isakit::ap::APDialect,
                      isakit::isa::ISADialect, isakit::var::VarDialect>();
  SourceMgr sourceMgr;
  mlir::SourceMgrDiagnosticHandler diagnostics(sourceMgr, &context);
  mlir::OwningOpRef<mlir::ModuleOp> module =
      mlir::parseSourceFile<mlir::ModuleOp>(inputFilename, sourceMgr, &context);
  if (!module)
    return 1;

  std::error_code ec;
  ToolOutputFile output(outputFilename, ec, sys::fs::OF_None);
  if (ec) {
    WithColor::error(errs(), "isakit-smt") << ec.message() << "\n";
    return 1;
  }
  isakit::smtlib::EmitOptions options;
  options.root = root;
  options.steps = steps;
  options.flatMemory = flatMemory;
  options.prefix = prefix;
  if (failed(isakit::smtlib::emit(*module, options, output.os(), errs())))
    return 1;
  output.keep();
  return 0;
}
