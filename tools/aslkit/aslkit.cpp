#include "aslkit/Frontend/AST.h"
#include "aslkit/Frontend/MsgPackReader.h"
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

static cl::list<std::string>
    aslrefFlags("Wa,", cl::CommaSeparated, cl::Prefix,
                cl::desc("Pass comma-separated flags to aslref"));

int main(int argc, char **argv) {
  cl::ParseCommandLineOptions(argc, argv, "ASLKit driver\n");

  ErrorOr<std::string> aslref = sys::findProgramByName("aslref");
  if (!aslref) {
    errs() << "error: could not find 'aslref' in PATH\n";
    return 1;
  }

  // Create a temporary file for the binary AST output.
  SmallString<128> tmpPath;
  int tmpFD;
  if (auto ec =
          sys::fs::createTemporaryFile("aslkit", "msgpack", tmpFD, tmpPath)) {
    errs() << "error: could not create temporary file: " << ec.message()
           << "\n";
    return 1;
  }
  raw_fd_ostream(tmpFD, /*shouldClose=*/true);

  std::vector<StringRef> args;
  args.push_back(*aslref);
  args.push_back("--serialize-bin");
  args.push_back(StringRef(tmpPath));
  args.push_back("--no-exec");

  if (action == ActionParse)
    args.push_back("--no-type-check");

  for (const auto &f : aslrefFlags)
    args.push_back(f);

  for (const auto &f : inputFiles)
    args.push_back(f);

  int rc = sys::ExecuteAndWait(*aslref, args, /*env=*/std::nullopt);
  if (rc != 0) {
    sys::fs::remove(tmpPath);
    return rc;
  }

  // Load the binary AST.
  auto astOrErr = aslkit::readMsgPackAST(StringRef(tmpPath));
  sys::fs::remove(tmpPath);

  if (!astOrErr) {
    errs() << "error: failed to read AST: "
           << toString(astOrErr.takeError()) << "\n";
    return 1;
  }

  auto &ast = *astOrErr;
  outs() << "loaded " << ast.size() << " declarations\n";

  // Count by kind.
  size_t funcs = 0, globals = 0, types = 0, pragmas = 0;
  for (const auto &decl : ast) {
    if (std::holds_alternative<aslkit::ast::Func>(decl))
      funcs++;
    else if (std::holds_alternative<aslkit::ast::GlobalStorage>(decl))
      globals++;
    else if (std::holds_alternative<aslkit::ast::TypeDecl>(decl))
      types++;
    else if (std::holds_alternative<aslkit::ast::Pragma>(decl))
      pragmas++;
  }
  outs() << "  functions: " << funcs << "\n";
  outs() << "  globals:   " << globals << "\n";
  outs() << "  types:     " << types << "\n";
  outs() << "  pragmas:   " << pragmas << "\n";

  return 0;
}
