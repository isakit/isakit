//===- aslkit.cpp - ASLKit frontend driver ---------------------------------===//
//
// Main entry point for the aslkit tool. Parses ASL source files and runs
// the frontend pipeline (lexing, parsing, type checking).
//
//===----------------------------------------------------------------------===//

#include "aslkit/Lexer/Lexer.h"
#include "aslkit/Parser/Parser.h"
#include "aslkit/Sema/Sema.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;

//===----------------------------------------------------------------------===//
// Command-line options
//===----------------------------------------------------------------------===//

enum Action {
  ActionParse,
  ActionSema,
};

static cl::OptionCategory aslkitCategory("aslkit options");

static cl::opt<Action> action(
    cl::desc("Action to perform:"),
    cl::values(
        clEnumValN(ActionParse, "parse", "Parse input files"),
        clEnumValN(ActionSema, "sema", "Parse and type-check input files")),
    cl::init(ActionSema), cl::cat(aslkitCategory));

static cl::list<std::string> inputFiles(cl::Positional,
                                        cl::desc("<input files>"),
                                        cl::OneOrMore,
                                        cl::cat(aslkitCategory));

//===----------------------------------------------------------------------===//
// Driver
//===----------------------------------------------------------------------===//

int main(int argc, char **argv) {
  InitLLVM y(argc, argv);

  cl::HideUnrelatedOptions(aslkitCategory);
  cl::ParseCommandLineOptions(argc, argv, "ASLKit frontend driver\n");

  // Parse all input files into a single specification.
  aslkit::Specification spec;
  std::vector<std::string> sources; // keep source text alive

  for (const auto &path : inputFiles) {
    auto bufOrErr = MemoryBuffer::getFile(path);
    if (!bufOrErr) {
      errs() << "error: could not read '" << path
             << "': " << bufOrErr.getError().message() << "\n";
      return 1;
    }
    sources.push_back((*bufOrErr)->getBuffer().str());

    aslkit::Lexer lexer(sources.back(), path.c_str());
    aslkit::Parser parser(lexer);
    if (parser.parseSpecification(spec)) {
      errs() << "error: parse failed: " << path << "\n";
      return 1;
    }
  }

  outs() << "parsed " << inputFiles.size() << " files, " << spec.decls.size()
         << " declarations\n";

  if (action == ActionParse)
    return 0;

  // Type-check.
  aslkit::Sema sema;
  sema.buildGlobalEnv(spec);
  if (!sema.checkAll(spec)) {
    errs() << "error: type check failed\n";
    return 1;
  }

  outs() << "type check OK\n";
  return 0;
}
