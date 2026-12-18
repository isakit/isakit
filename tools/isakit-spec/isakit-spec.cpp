//===- isakit-spec.cpp - Specialize the dynamic IR ------------------------===//
//
// Reads a module of the dynamic IR and a configuration, specializes every
// root of the configuration to static IR, simplifies it, and prints it.
// With --check, it also compares each specialization with interpreter mode
// on random inputs.
//
//===----------------------------------------------------------------------===//

#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"
#include "isakit/Specialize/Config.h"
#include "isakit/Specialize/Encodings.h"
#include "isakit/Specialize/PartialEvaluator.h"

#include "circt/Dialect/Comb/CombDialect.h"
#include "circt/Dialect/HW/HWDialect.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlow.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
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

static cl::opt<std::string> configFilename("config", cl::Required,
                                           cl::desc("Configuration file"),
                                           cl::value_desc("filename"));

static cl::opt<std::string> encodingsFilename(
    "encodings",
    cl::desc("Encoding tree for the roots of the configuration without a "
             "function"),
    cl::value_desc("filename"), cl::init(""));

static cl::opt<std::string> outputFilename("o", cl::desc("Output filename"),
                                           cl::value_desc("filename"),
                                           cl::init("-"));

static cl::opt<bool> noSimplify("no-simplify",
                                cl::desc("Print the static IR as built"));

static cl::opt<unsigned>
    check("check",
          cl::desc("Compare each root with interpreter mode on this "
                   "many random inputs"),
          cl::init(0));

static cl::opt<uint64_t> seed("seed", cl::desc("Seed of the random inputs"),
                              cl::init(1));

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "isakit specializer\n");

  Expected<isakit::spec::Config> config =
      isakit::spec::readConfig(configFilename);
  if (!config) {
    WithColor::error(errs(), "isakit-spec")
        << toString(config.takeError()) << "\n";
    return 1;
  }
  if (Error e = isakit::spec::expandRoots(*config, encodingsFilename)) {
    WithColor::error(errs(), "isakit-spec") << toString(std::move(e)) << "\n";
    return 1;
  }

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
  if (!module)
    return 1;
  if (failed(isakit::spec::prepareModule(*module, *config)))
    return 1;

  isakit::spec::EvaluatorOptions options;
  mlir::OwningOpRef<mlir::ModuleOp> result =
      isakit::spec::specialize(*module, *config, options, errs());
  if (!result)
    return 1;
  if (!noSimplify && failed(isakit::spec::simplify(*result)))
    return 1;

  std::error_code ec;
  ToolOutputFile output(outputFilename, ec, sys::fs::OF_None);
  if (ec) {
    WithColor::error(errs(), "isakit-spec") << ec.message() << "\n";
    return 1;
  }
  result->print(output.os());
  output.keep();

  if (check && failed(isakit::spec::checkSpecialization(
                   *module, *result, *config, check, seed, errs())))
    return 2;
  return 0;
}
