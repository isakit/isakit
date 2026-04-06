#include "llvm/Support/CommandLine.h"
#include "llvm/Support/ErrorOr.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/raw_ostream.h"
#include <string>
#include <vector>

using namespace llvm;

enum Action {
  ActionParse,
  ActionSema,
};

static cl::opt<Action> action(cl::desc("Action to perform:"),
                              cl::values(clEnumValN(ActionParse, "parse",
                                                    "Parse ASL files"),
                                         clEnumValN(ActionSema, "sema",
                                                    "Type-check ASL files")));

static cl::list<std::string> inputFiles(cl::Positional,
                                        cl::desc("<input ASL files>"),
                                        cl::OneOrMore);

int main(int argc, char **argv) {
  cl::ParseCommandLineOptions(argc, argv, "ASLKit driver\n");

  ErrorOr<std::string> aslref = sys::findProgramByName("aslref");
  if (!aslref) {
    errs() << "error: could not find 'aslref' in PATH\n";
    return 1;
  }

  // Create a temporary file for aslref's lisp output.
  SmallString<128> tmpPath;
  int tmpFD;
  if (auto ec = sys::fs::createTemporaryFile("aslkit", "lisp", tmpFD, tmpPath)) {
    errs() << "error: could not create temporary file: " << ec.message() << "\n";
    return 1;
  }
  raw_fd_ostream(tmpFD, /*shouldClose=*/true);

  std::vector<StringRef> args;
  args.push_back(*aslref);
  args.push_back("--print-lisp");
  args.push_back("--no-exec");

  if (action == ActionParse)
    args.push_back("--no-type-check");

  for (const auto &f : inputFiles)
    args.push_back(f);

  // Redirect aslref stdout to the temporary file.
  std::optional<StringRef> redirects[] = {
      /*stdin=*/std::nullopt,
      /*stdout=*/StringRef(tmpPath),
      /*stderr=*/std::nullopt,
  };

  int rc = sys::ExecuteAndWait(*aslref, args, /*env=*/std::nullopt, redirects);
  // aslref returns 42 on successful --print-lisp output.
  if (rc == 42)
    rc = 0;

  // TODO: parse the lisp AST from tmpPath

  sys::fs::remove(tmpPath);
  return rc;
}
