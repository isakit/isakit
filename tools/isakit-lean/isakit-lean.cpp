//===- isakit-lean.cpp - Emit a Lean model of the static IR ---------------===//
//
// Reads the static IR that isakit-spec prints and writes a Lean 4 model of
// its roots. With --tests, the model ends with checks that compare it with
// the static IR on random inputs.
//
//===----------------------------------------------------------------------===//

#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"
#include "isakit/Lean/Emitter.h"
#include "isakit/Model/Model.h"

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

static cl::opt<std::string> ns("namespace", cl::desc("Namespace of the model"),
                               cl::init("Model"));

static cl::opt<std::string>
    state("state",
          cl::desc("Take the state from this Lean module, which --state-only "
                   "writes with a namespace of the same name"),
          cl::value_desc("module"), cl::init(""));

static cl::opt<bool>
    stateOnly("state-only", cl::desc("Write the module of the state that the "
                                     "configuration declares"));

static cl::opt<unsigned>
    tests("tests", cl::desc("Append this many checks against the static IR"),
          cl::init(0));

static cl::opt<uint64_t> seed("seed", cl::desc("Seed of the random inputs"),
                              cl::init(1));

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "isakit Lean backend\n");

  mlir::MLIRContext context;
  context.loadDialect<mlir::arith::ArithDialect, mlir::cf::ControlFlowDialect,
                      mlir::func::FuncDialect, mlir::scf::SCFDialect,
                      mlir::ub::UBDialect, circt::comb::CombDialect,
                      circt::hw::HWDialect, isakit::ap::APDialect,
                      isakit::isa::ISADialect, isakit::var::VarDialect>();
  SourceMgr sourceMgr;
  mlir::SourceMgrDiagnosticHandler diagnostics(sourceMgr, &context);
  mlir::OwningOpRef<mlir::ModuleOp> original =
      mlir::parseSourceFile<mlir::ModuleOp>(inputFilename, sourceMgr, &context);
  if (!original)
    return 1;
  mlir::OwningOpRef<mlir::ModuleOp> prepared(original->clone());
  if (failed(isakit::model::prepare(*prepared, "Lean")))
    return 1;

  std::error_code ec;
  ToolOutputFile output(outputFilename, ec, sys::fs::OF_None);
  if (ec) {
    WithColor::error(errs(), "isakit-lean") << ec.message() << "\n";
    return 1;
  }
  isakit::lean::EmitOptions options;
  options.ns = ns;
  options.tests = tests;
  options.seed = seed;
  options.state = state;
  if (failed(stateOnly ? isakit::lean::emitState(*prepared, options,
                                                 output.os(), errs())
                       : isakit::lean::emit(*prepared, *original, options,
                                            output.os(), errs())))
    return 1;
  output.keep();
  return 0;
}
