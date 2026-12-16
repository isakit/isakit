//===- isakit-ast.cpp - Inspect serialized ASL ASTs -----------------------===//
//
// Reads a typed ASL AST serialized by `aslref --serialize-bin` and prints it.
//
//===----------------------------------------------------------------------===//

#include "isakit/ASL/Printer.h"
#include "isakit/ASL/Reader.h"

#include "llvm/Support/CommandLine.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/WithColor.h"

using namespace llvm;

static cl::opt<std::string> inputFilename(cl::Positional,
                                          cl::desc("<input file>"),
                                          cl::init("-"));

static cl::opt<bool>
    annotate("annotate",
             cl::desc("Print locations, expression types, function "
                      "qualifiers, and builtin flags"));

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv, "isakit serialized ASL AST reader\n");

  Expected<std::unique_ptr<isakit::asl::Program>> program =
      isakit::asl::readProgramFile(inputFilename);
  if (!program) {
    WithColor::error(errs(), "isakit-ast") << toString(program.takeError())
                                           << "\n";
    return 1;
  }
  isakit::asl::PrintOptions options;
  options.annotate = annotate;
  isakit::asl::printSerialized(outs(), **program, options);
  return 0;
}
