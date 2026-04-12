#include "slkit/Dialect/ASL/ASLDialect.h"
#include "slkit/Frontend/AST.h"
#include "slkit/Frontend/ASTDump.h"
#include "slkit/Frontend/ASTPrint.h"
#include "slkit/Frontend/MsgPackReader.h"
#include "slkit/IRGen/IRGen.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/BuiltinOps.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/ErrorOr.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/raw_ostream.h"
#include <string>
#include <vector>

using namespace llvm;

static cl::opt<bool> parseOnly("parse", cl::desc("Parse ASL files"),
                               cl::init(false));
static cl::opt<bool> typeCheckOnly("type-check-only",
                                  cl::desc("Type-check ASL files"),
                                  cl::init(false));
static cl::opt<bool> noTypeCheck("no-type-check",
                                 cl::desc("Skip type-checking"),
                                 cl::init(false));
static cl::opt<bool> dumpAST("dump-ast",
                              cl::desc("Dump the parsed AST"),
                              cl::init(false));
static cl::opt<bool> emitASL("emit-asl",
                              cl::desc("Pretty-print ASL source"),
                              cl::init(false));
static cl::opt<bool> emitMLIR("emit-mlir",
                               cl::desc("Emit MLIR (ASL dialect)"),
                               cl::init(false));

static cl::list<std::string>
    inputFiles(cl::Positional, cl::desc("<input ASL files>"), cl::OneOrMore);

static cl::list<std::string>
    patchFiles("patch", cl::desc("Patch file to pass to aslref"),
               cl::value_desc("file"));

static cl::list<std::string>
    aslrefFlags("Wa,", cl::CommaSeparated, cl::Prefix,
                cl::desc("Pass comma-separated flags to aslref"));

static cl::opt<bool> verbose("v", cl::desc("Display subcommands"),
                             cl::init(false));
static cl::alias verboseAlias("verbose", cl::aliasopt(verbose));

int main(int argc, char **argv) {
  cl::ParseCommandLineOptions(argc, argv, "ASL compiler\n");

  ErrorOr<std::string> aslref = sys::findProgramByName("aslref");
  if (!aslref) {
    errs() << "error: could not find 'aslref' in PATH\n";
    return 1;
  }

  // --parse / --type-check-only: run aslref directly without serialization.
  if (parseOnly || typeCheckOnly) {
    std::vector<StringRef> args;
    args.emplace_back(*aslref);
    args.emplace_back("--no-exec");
    if (parseOnly || noTypeCheck)
      args.emplace_back("--no-type-check");
    for (const auto &f : aslrefFlags)
      args.emplace_back(f);
    for (const auto &f : inputFiles)
      args.emplace_back(f);
    for (const auto &f : patchFiles) {
      args.emplace_back("--patch");
      args.emplace_back(f);
    }
    if (verbose) {
      errs() << " ";
      for (const auto &a : args)
        errs() << a << " ";
      errs() << "\n";
    }
    return sys::ExecuteAndWait(*aslref, args, /*env=*/std::nullopt);
  }

  // Create a temporary file for the binary AST output.
  SmallString<128> tmpPath;
  int tmpFD;
  if (auto ec =
          sys::fs::createTemporaryFile("aslc", "msgpack", tmpFD, tmpPath)) {
    errs() << "error: could not create temporary file: " << ec.message()
           << "\n";
    return 1;
  }
  // Close the FD; aslref will write to the file by path.
  { raw_fd_ostream closer(tmpFD, /*shouldClose=*/true); }

  std::vector<StringRef> args;
  args.emplace_back(*aslref);
  args.emplace_back("--serialize-bin");
  args.emplace_back(StringRef(tmpPath));
  args.emplace_back("--no-exec");
  if (noTypeCheck)
    args.emplace_back("--no-type-check");

  for (const auto &f : aslrefFlags)
    args.emplace_back(f);

  for (const auto &f : inputFiles)
    args.emplace_back(f);

  for (const auto &f : patchFiles) {
    args.emplace_back("--patch");
    args.emplace_back(f);
  }

  if (verbose) {
    errs() << " ";
    for (const auto &a : args)
      errs() << a << " ";
    errs() << "\n";
  }

  int rc = sys::ExecuteAndWait(*aslref, args, /*env=*/std::nullopt);
  if (rc != 0) {
    sys::fs::remove(tmpPath);
    return rc;
  }

  // Load the binary AST.
  auto astOrErr = slkit::readMsgPackAST(StringRef(tmpPath));
  sys::fs::remove(tmpPath);

  if (!astOrErr) {
    errs() << "error: failed to read AST: " << toString(astOrErr.takeError())
           << "\n";
    return 1;
  }

  auto &ast = *astOrErr;

  if (dumpAST) {
    slkit::ast::dump(ast, outs());
    return 0;
  }

  if (emitASL) {
    slkit::ast::print(ast, outs());
    return 0;
  }

  if (emitMLIR) {
    mlir::DialectRegistry registry;
    registry.insert<slkit::asl::ASLDialect>();

    mlir::MLIRContext ctx(registry);
    ctx.loadDialect<slkit::asl::ASLDialect>();

    auto moduleOrErr = slkit::convertASTToMLIR(ctx, ast);
    if (!moduleOrErr) {
      errs() << "error: IRGen failed: "
             << toString(moduleOrErr.takeError()) << "\n";
      return 1;
    }

    (*moduleOrErr)->print(outs());
    outs() << "\n";
    return 0;
  }

  // Default: print summary.
  outs() << "loaded " << ast.size() << " declarations\n";
  size_t funcs = 0, globals = 0, types = 0, pragmas = 0;
  for (const auto &decl : ast) {
    if (std::holds_alternative<slkit::ast::Func>(decl.desc))
      funcs++;
    else if (std::holds_alternative<slkit::ast::GlobalStorage>(decl.desc))
      globals++;
    else if (std::holds_alternative<slkit::ast::TypeDecl>(decl.desc))
      types++;
    else if (std::holds_alternative<slkit::ast::Pragma>(decl.desc))
      pragmas++;
  }
  outs() << "  functions: " << funcs << "\n";
  outs() << "  globals:   " << globals << "\n";
  outs() << "  types:     " << types << "\n";
  outs() << "  pragmas:   " << pragmas << "\n";
  return 0;
}
