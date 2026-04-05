//===- asl-translate.cpp - ASL IR translation driver ----------------------===//
//
// Main entry point for the asl-translate tool, which translates ASL MLIR
// to target languages (currently C).
//
//===----------------------------------------------------------------------===//

#include "aslkit/CodeGen/ExportC.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/DialectRegistry.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/Parser/Parser.h"
#include "mlir/Support/FileUtilities.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/ToolOutputFile.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;
using namespace mlir;

static cl::opt<std::string> inputFilename(cl::Positional,
                                          cl::desc("<input .mlir file>"),
                                          cl::init("-"));

static cl::opt<std::string> outputFilename("o", cl::desc("Output filename"),
                                           cl::value_desc("filename"),
                                           cl::init("-"));

static cl::opt<unsigned>
    splitCount("split", cl::desc("Number of files to split output into"),
               cl::value_desc("N"), cl::init(1));

static cl::opt<std::string>
    outputDir("output-dir",
              cl::desc("Output directory for split files (used with --split)"),
              cl::value_desc("dir"), cl::init("."));

static cl::opt<std::string>
    headerFilename("header", cl::desc("Output filename for header"),
                   cl::value_desc("filename"), cl::init(""));

int main(int argc, char **argv) {
  InitLLVM y(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "ASL IR to C translator\n");

  DialectRegistry registry;
  registry.insert<aslkit::asl::ASLDialect>();

  MLIRContext context(registry);

  // Parse input MLIR.
  auto sourceMgr = std::make_shared<SourceMgr>();
  auto fileOrErr = MemoryBuffer::getFileOrSTDIN(inputFilename);
  if (auto ec = fileOrErr.getError()) {
    errs() << "Could not open input file: " << ec.message() << "\n";
    return 1;
  }
  sourceMgr->AddNewSourceBuffer(std::move(*fileOrErr), SMLoc());

  auto module = parseSourceFile<ModuleOp>(sourceMgr, &context);
  if (!module) {
    errs() << "Failed to parse input\n";
    return 1;
  }

  // Single-file mode.
  if (splitCount == 1 && headerFilename.empty()) {
    std::string errorMessage;
    auto output = openOutputFile(outputFilename, &errorMessage);
    if (!output) {
      errs() << errorMessage << "\n";
      return 1;
    }
    if (failed(aslkit::exportC(*module, output->os())))
      return 1;
    output->keep();
    return 0;
  }

  // Split-file mode: emit header + N definition files.
  std::string hdrFile =
      headerFilename.empty() ? outputDir.getValue() + "/aslgen.h"
                             : headerFilename.getValue();
  {
    std::string errorMessage;
    auto output = openOutputFile(hdrFile, &errorMessage);
    if (!output) {
      errs() << errorMessage << "\n";
      return 1;
    }
    if (failed(aslkit::exportCHeader(*module, output->os())))
      return 1;
    output->keep();
  }

  aslkit::ExportCOptions options;
  options.splitCount = splitCount;
  if (failed(aslkit::exportC(
          *module,
          [&](unsigned idx) -> raw_ostream & {
            // We create files lazily; store them to keep them alive.
            // For simplicity, use stdout sequentially if no output dir.
            static SmallVector<std::unique_ptr<ToolOutputFile>> files;
            std::string name = outputDir.getValue() + "/aslgen_" +
                               std::to_string(idx) + ".c";
            std::string errorMessage;
            auto f = openOutputFile(name, &errorMessage);
            if (!f) {
              errs() << errorMessage << "\n";
              // Return errs as a fallback; the caller will see the failure.
              return errs();
            }
            auto &os = f->os();
            f->keep();
            files.push_back(std::move(f));
            return os;
          },
          options)))
    return 1;

  return 0;
}
