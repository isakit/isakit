//===- isakit-sail-ast.cpp - Inspect serialized Sail ASTs -----------------===//
//
// Reads a typed Sail AST serialized by the isakit Sail plugin and prints it in
// the dump format of the plugin.
//
//===----------------------------------------------------------------------===//

#include "isakit/Sail/Printer.h"
#include "isakit/Sail/Reader.h"

#include "llvm/Support/CommandLine.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/WithColor.h"

using namespace llvm;

static cl::opt<std::string>
    inputFilename(cl::Positional, cl::desc("<input file>"), cl::init("-"));

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  cl::ParseCommandLineOptions(argc, argv,
                              "isakit serialized Sail AST reader\n");

  Expected<std::unique_ptr<isakit::sail::Program>> program =
      isakit::sail::readProgramFile(inputFilename);
  if (!program) {
    WithColor::error(errs(), "isakit-sail-ast")
        << toString(program.takeError()) << "\n";
    return 1;
  }
  isakit::sail::printDump(outs(), **program);
  return 0;
}
