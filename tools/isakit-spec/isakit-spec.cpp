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
#include "mlir/IR/SymbolTable.h"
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

static cl::opt<std::string> configFilename("config",
                                           cl::desc("Configuration file"),
                                           cl::value_desc("filename"));

static cl::list<std::string>
    selections("select",
               cl::desc("Select the encodings of a pattern or a name, besides "
                        "those of the configuration"),
               cl::value_desc("pattern or name"));

static cl::list<std::string>
    only("only",
         cl::desc("Specialize only the root of this name, among the roots of "
                  "the configuration and --select"),
         cl::value_desc("name"));

static cl::opt<std::string> encodingsFilename(
    "encodings",
    cl::desc("Encoding tree for the selections of the configuration"),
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

static cl::opt<bool>
    keepGoing("keep-going",
              cl::desc("Leave out the roots that fail to specialize after "
                       "reporting them, and specialize the others"));

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "isakit specializer\n");

  if (configFilename.empty() && selections.empty()) {
    WithColor::error(errs(), "isakit-spec") << "pass --config or --select\n";
    return 1;
  }
  Expected<isakit::spec::Config> config =
      configFilename.empty() ? isakit::spec::Config()
                             : isakit::spec::readConfig(configFilename);
  if (!config) {
    WithColor::error(errs(), "isakit-spec")
        << toString(config.takeError()) << "\n";
    return 1;
  }
  for (const std::string &selector : selections)
    config->selections.push_back({selector, ""});
  if (Error e = isakit::spec::expandRoots(*config, encodingsFilename)) {
    WithColor::error(errs(), "isakit-spec") << toString(std::move(e)) << "\n";
    return 1;
  }
  if (!only.empty()) {
    for (const std::string &name : only)
      if (llvm::none_of(config->roots, [&](const isakit::spec::Root &r) {
            return r.name == name;
          })) {
        WithColor::error(errs(), "isakit-spec")
            << "no root is named " << name << "\n";
        return 1;
      }
    llvm::erase_if(config->roots, [&](const isakit::spec::Root &r) {
      return !llvm::is_contained(only, r.name);
    });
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
  options.keepGoing = keepGoing;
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

  // The roots that the specializer left out have nothing to check.
  if (keepGoing) {
    mlir::SymbolTable specialized(*result);
    llvm::erase_if(config->roots, [&](const isakit::spec::Root &r) {
      return !specialized.lookup(r.name);
    });
  }
  if (check && failed(isakit::spec::checkSpecialization(
                   *module, *result, *config, check, seed, errs())))
    return 2;
  return 0;
}
