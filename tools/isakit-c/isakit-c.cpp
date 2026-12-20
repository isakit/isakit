//===- isakit-c.cpp - Emit a C model of the static IR ---------------------===//
//
// Reads the static IR that isakit-spec prints and writes a C source file and
// its header, or to standard output a single source that holds the header.
// With --checks, it also writes a program that compares the compiled model
// with the static IR on random inputs.
//
//===----------------------------------------------------------------------===//

#include "isakit/C/Emitter.h"
#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"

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
#include "llvm/Support/Path.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/ToolOutputFile.h"
#include "llvm/Support/WithColor.h"

using namespace llvm;

static cl::opt<std::string>
    inputFilename(cl::Positional, cl::desc("<input file>"), cl::init("-"));

static cl::opt<std::string> outputFilename("o", cl::desc("Output source file"),
                                           cl::value_desc("filename"),
                                           cl::Required);

static cl::opt<std::string>
    headerFilename("header",
                   cl::desc("Output header, by default the source file with "
                            "the extension .h"),
                   cl::value_desc("filename"));

static cl::opt<unsigned>
    parts("parts",
          cl::desc("Spread the roots over this many files, named after the "
                   "source file with -1, -2, and so on before its extension"),
          cl::init(1));

static cl::opt<unsigned>
    checks("checks",
           cl::desc("Write a program with this many checks against the "
                    "static IR"),
           cl::init(0));

static cl::opt<std::string> checksFilename(
    "checks-file",
    cl::desc("Output file of the checks, by default the source file with "
             "-checks before its extension"),
    cl::value_desc("filename"));

static cl::opt<uint64_t> seed("seed", cl::desc("Seed of the random inputs"),
                              cl::init(1));

static bool write(StringRef path, StringRef text) {
  std::error_code ec;
  ToolOutputFile output(path, ec, sys::fs::OF_None);
  if (ec) {
    WithColor::error(errs(), "isakit-c")
        << "cannot write " << path << ": " << ec.message() << "\n";
    return false;
  }
  output.os() << text;
  output.keep();
  return true;
}

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "isakit C backend\n");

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

  SmallString<256> header(headerFilename);
  if (header.empty()) {
    header = outputFilename;
    sys::path::replace_extension(header, ".h");
  }
  SmallString<256> checksPath(checksFilename);
  if (checksPath.empty()) {
    checksPath = outputFilename;
    sys::path::replace_extension(checksPath, "");
    checksPath += "-checks.c";
  }

  // A model written to standard output is one file with the header inline.
  bool toStdout = outputFilename == "-";
  if (toStdout && (!headerFilename.empty() || !checksFilename.empty())) {
    WithColor::error(errs(), "isakit-c")
        << "a model written to standard output takes no --header or "
           "--checks-file\n";
    return 1;
  }
  isakit::c::EmitOptions options;
  options.header = sys::path::filename(header).str();
  options.inlineHeader = toStdout;
  options.parts = parts;
  options.checks = checks;
  options.seed = seed;
  isakit::c::Files files;
  if (failed(isakit::c::emit(*module, options, files, errs())))
    return 1;
  if (toStdout)
    return write("-", files.sources.front()) ? 0 : 1;
  if (!write(header, files.header))
    return 1;
  for (auto [i, source] : llvm::enumerate(files.sources)) {
    SmallString<256> path(outputFilename);
    if (i) {
      sys::path::replace_extension(path, "");
      path += "-" + std::to_string(i) + ".c";
    }
    if (!write(path, source))
      return 1;
  }
  if (checks && !write(checksPath, files.checks))
    return 1;
  return 0;
}
