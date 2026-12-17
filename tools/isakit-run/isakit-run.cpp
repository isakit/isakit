//===- isakit-run.cpp - Run a module of the dynamic IR --------------------===//
//
// Runs the global initializers and main of a module in interpreter mode, and
// exits with the result of main. A dynamic error exits with status 1, an
// internal error with status 3, and a resource error with status 4.
//
//===----------------------------------------------------------------------===//

#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"
#include "isakit/Specialize/Evaluator.h"

#include "circt/Dialect/Comb/CombDialect.h"
#include "circt/Dialect/HW/HWDialect.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlow.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/Parser/Parser.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/WithColor.h"

using namespace llvm;

static cl::opt<std::string>
    inputFilename(cl::Positional, cl::desc("<input file>"), cl::init("-"));

static cl::opt<bool> noFacts("no-check-facts",
                             cl::desc("Do not check reached facts"));

static cl::opt<uint64_t>
    seed("seed",
         cl::desc("Choose unspecified values at random with this seed"));

static cl::opt<uint64_t> maxSteps("max-steps",
                                  cl::desc("Operations to execute before "
                                           "stopping with a resource error"),
                                  cl::init(4'000'000'000));

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "isakit interpreter\n");

  mlir::MLIRContext context;
  context.loadDialect<mlir::arith::ArithDialect, mlir::cf::ControlFlowDialect,
                      mlir::func::FuncDialect, mlir::ub::UBDialect,
                      circt::comb::CombDialect, circt::hw::HWDialect,
                      isakit::ap::APDialect, isakit::isa::ISADialect,
                      isakit::var::VarDialect>();
  SourceMgr sourceMgr;
  mlir::SourceMgrDiagnosticHandler diagnostics(sourceMgr, &context);
  mlir::OwningOpRef<mlir::ModuleOp> module =
      mlir::parseSourceFile<mlir::ModuleOp>(inputFilename, sourceMgr, &context);
  if (!module) {
    WithColor::error(errs(), "isakit-run")
        << "cannot read " << inputFilename << "\n";
    return 3;
  }

  isakit::spec::EvaluatorOptions options;
  options.checkFacts = !noFacts;
  if (seed.getNumOccurrences())
    options.seed = seed;
  options.maxSteps = maxSteps;
  isakit::spec::EvaluationResult result =
      isakit::spec::evaluate(*module, options, outs(), errs());
  outs().flush();
  switch (result.outcome) {
  case isakit::spec::Outcome::Exit:
    return static_cast<int>(result.status);
  case isakit::spec::Outcome::DynamicError:
    return 1;
  case isakit::spec::Outcome::InternalError:
  case isakit::spec::Outcome::Stopped:
    return 3;
  case isakit::spec::Outcome::ResourceError:
    return 4;
  }
  return 3;
}
