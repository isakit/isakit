#include "ASTStats.h"
#include "aslkit/CodeGen/ExportASL.h"
#include "aslkit/CodeGen/ExportC.h"
#include "aslkit/CodeGen/ExportSMTLIB.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "aslkit/Frontend/AST.h"
#include "aslkit/Frontend/MsgPackReader.h"
#include "aslkit/IRGen/IRGen.h"
#include "aslkit/Transforms/Passes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/Extensions/InlinerExtension.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/Conversion/ControlFlowToSCF/ControlFlowToSCF.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/Verifier.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Support/FileUtilities.h"
#include "mlir/Transforms/Passes.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/ErrorOr.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/ToolOutputFile.h"
#include "llvm/Support/raw_ostream.h"
#include <string>
#include <vector>

using namespace llvm;

static cl::opt<bool> parseOnly("parse", cl::desc("Parse ASL files"),
                               cl::init(false));
static cl::opt<bool> semaOnly("sema", cl::desc("Type-check ASL files"),
                              cl::init(false));
static cl::opt<bool> noTypeCheck("no-type-check",
                                 cl::desc("Skip type-checking"),
                                 cl::init(false));
static cl::opt<bool> dumpASTStats("dump-ast-stats",
                                  cl::desc("Dump AST construct usage statistics"),
                                  cl::init(false));
static cl::opt<bool> emitASLIR("emit-aslir",
                               cl::desc("Emit ASL MLIR dialect output"),
                               cl::init(false));
static cl::opt<bool> printAfterFailure("print-after-failure",
                                       cl::desc("Print IR even after errors"),
                                       cl::init(false));
static cl::opt<bool> emitC("emit-c", cl::desc("Emit C code"), cl::init(false));
static cl::opt<bool> emitSMTLIB("emit-smtlib", cl::desc("Emit SMT-LIB code"),
                                cl::init(false));
static cl::opt<bool> emitASL("emit-asl", cl::desc("Emit ASL code"),
                             cl::init(false));
static cl::opt<unsigned>
    splitCount("split", cl::desc("Number of files to split C output into"),
               cl::value_desc("N"), cl::init(1));
static cl::opt<std::string>
    outputDir("output-dir",
              cl::desc("Output directory for split files (used with --split)"),
              cl::value_desc("dir"), cl::init("."));
static cl::opt<bool> optimize("O", cl::desc("Run optimizations"),
                              cl::init(false));
static cl::opt<bool> builtins("fbuiltins",
                              cl::desc("Recognize stdlib functions as IR ops (default)"),
                              cl::init(true));
static cl::opt<bool> noBuiltins("fno-builtins",
                                cl::desc("Do not recognize stdlib functions as IR ops"),
                                cl::init(false));
static cl::opt<bool> partialEval("pe",
                                 cl::desc("Partially evaluate (inline + optimize to fixpoint)"),
                                 cl::init(false));

static cl::opt<std::string> outputFile("o", cl::desc("Output file"),
                                       cl::value_desc("filename"));

static cl::list<std::string>
    entryPoints("entry", cl::CommaSeparated,
                cl::desc("Entry point functions (public visibility)"),
                cl::value_desc("name"));

static cl::opt<bool> gcFunctions("gc-functions",
                                 cl::desc("Remove unused functions"),
                                 cl::init(false));

static cl::list<std::string>
    externFuncs("extern", cl::CommaSeparated,
                cl::desc("Externally provided functions (emit as declarations)"),
                cl::value_desc("name"));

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
  cl::ParseCommandLineOptions(argc, argv, "ASLKit driver\n");

  ErrorOr<std::string> aslref = sys::findProgramByName("aslref");
  if (!aslref) {
    errs() << "error: could not find 'aslref' in PATH\n";
    return 1;
  }

  // --parse / --sema: run aslref directly without serialization.
  if (parseOnly || semaOnly) {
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
          sys::fs::createTemporaryFile("aslkit", "msgpack", tmpFD, tmpPath)) {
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
    for (const auto &a : args) {
      errs() << a << " ";
    }
    errs() << "\n";
  }

  int rc = sys::ExecuteAndWait(*aslref, args, /*env=*/std::nullopt);
  if (rc != 0) {
    sys::fs::remove(tmpPath);
    return rc;
  }

  // Load the binary AST.
  auto astOrErr = aslkit::readMsgPackAST(StringRef(tmpPath));
  sys::fs::remove(tmpPath);

  if (!astOrErr) {
    errs() << "error: failed to read AST: " << toString(astOrErr.takeError())
           << "\n";
    return 1;
  }

  auto &ast = *astOrErr;

  if (dumpASTStats) {
    aslkit::ASTStats stats;
    stats.walk(ast);
    stats.print(outs());
    return 0;
  }

  // Buffer output so that -o only produces a file on success.
  std::string outputBuf;
  raw_string_ostream bufStream(outputBuf);
  raw_ostream *os = &bufStream;

  auto writeOutput = [&]() -> int {
    if (outputFile.empty()) {
      outs() << outputBuf;
    } else {
      std::error_code ec;
      raw_fd_ostream out(outputFile, ec, sys::fs::OF_None);
      if (ec) {
        errs() << "error: could not open output file '" << outputFile
               << "': " << ec.message() << "\n";
        return 1;
      }
      out << outputBuf;
    }
    return 0;
  };

  if (emitASLIR || emitC || emitSMTLIB || emitASL) {
    mlir::DialectRegistry registry;
    registry.insert<aslkit::asl::ASLDialect>();
    registry.insert<mlir::arith::ArithDialect>();
    registry.insert<mlir::cf::ControlFlowDialect>();
    registry.insert<mlir::func::FuncDialect>();
    registry.insert<mlir::scf::SCFDialect>();
    registry.insert<mlir::ub::UBDialect>();
    mlir::func::registerInlinerExtension(registry);
    mlir::MLIRContext mlirCtx(registry);
    mlirCtx.loadAllAvailableDialects();
    mlir::DiagnosticEngine &diagEngine = mlirCtx.getDiagEngine();
    diagEngine.registerHandler([](mlir::Diagnostic &diag) {
      if (auto fileLoc =
              mlir::dyn_cast<mlir::FileLineColLoc>(diag.getLocation()))
        llvm::errs() << fileLoc.getFilename().getValue() << ":"
                     << fileLoc.getLine() << ":" << fileLoc.getColumn() << ": ";
      llvm::errs() << diag << "\n";
    });

    auto module = mlir::ModuleOp::create(mlir::UnknownLoc::get(&mlirCtx));
    aslkit::IRGenOptions irgenOpts;
    irgenOpts.builtins = builtins && !noBuiltins;
    irgenOpts.entryPoints.assign(entryPoints.begin(), entryPoints.end());
    if (mlir::failed(aslkit::importASL(ast, module, irgenOpts))) {
      errs() << "error: IRGen failed\n";
      return 1;
    }

    // Mark entry points as public.
    for (const auto &name : entryPoints) {
      if (auto fn = module.lookupSymbol<mlir::func::FuncOp>(name))
        fn.setPublic();
    }

    // Strip bodies from externally provided functions.
    for (const auto &name : externFuncs) {
      if (auto fn = module.lookupSymbol<mlir::func::FuncOp>(name)) {
        fn.getBody().getBlocks().clear();
      }
    }

    auto configurePM = [&](mlir::PassManager &pm) {
      if (printAfterFailure) {
        mlirCtx.disableMultithreading();
        pm.enableIRPrinting(
            /*shouldPrintBeforePass=*/[](mlir::Pass *, mlir::Operation *) {
              return false;
            },
            /*shouldPrintAfterPass=*/
            [](mlir::Pass *, mlir::Operation *) { return true; },
            /*printModuleScope=*/true, /*printAfterOnlyOnChange=*/false,
            /*printAfterOnlyOnFailure=*/true, llvm::errs());
      }
    };

    // Always run mem2reg to promote local variables to SSA.
    {
      mlir::PassManager pm(&mlirCtx);
      configurePM(pm);
      pm.addPass(mlir::createMem2Reg());
      if (mlir::failed(pm.run(module))) {
        errs() << "error: mem2reg failed\n";
        return 1;
      }
      // Verify all local ops were eliminated.
      bool hasLocals = false;
      module->walk([&](mlir::Operation *op) {
        if (mlir::isa<aslkit::asl::AllocLocalOp, aslkit::asl::ReadLocalOp,
                      aslkit::asl::WriteLocalOp>(op)) {
          op->emitError("local variable was not promoted by mem2reg");
          hasLocals = true;
        }
      });
      if (hasLocals)
        return 1;
    }

    if (optimize) {
      constexpr unsigned inlineOpThreshold = 50;
      constexpr unsigned maxInlineIterations = 5;

      // Initial simplification pass.
      {
        mlir::PassManager pm(&mlirCtx);
        configurePM(pm);
        pm.addPass(aslkit::createGlobalSRAPass());
        pm.addPass(aslkit::createGlobalConstPropPass());
        pm.addPass(mlir::createLiftControlFlowToSCFPass());
        pm.addPass(mlir::createCanonicalizerPass());
        pm.addPass(mlir::createCSEPass());
        pm.addPass(mlir::createSCCPPass());
        pm.addPass(mlir::createLoopInvariantCodeMotionPass());
        if (mlir::failed(pm.run(module))) {
          errs() << "error: optimization failed\n";
          return 1;
        }
      }

      // Iteratively inline small functions and simplify until fixpoint.
      for (unsigned iter = 0; iter < maxInlineIterations; ++iter) {
        // Re-evaluate function sizes and mark no_inline.
        bool anyChanged = false;
        module.walk([&](mlir::func::FuncOp fn) {
          if (fn.isDeclaration()) return;
          unsigned count = 0;
          fn.walk([&](mlir::Operation *) { ++count; });
          bool tooLarge = count > inlineOpThreshold;
          if (fn.getNoInline() != tooLarge)
            anyChanged = true;
          fn.setNoInline(tooLarge);
        });
        if (!anyChanged && iter > 0)
          break;

        mlir::PassManager pm(&mlirCtx);
        configurePM(pm);
        pm.addPass(mlir::createInlinerPass());
        pm.addPass(aslkit::createGlobalSRAPass());
        pm.addPass(aslkit::createGlobalConstPropPass());
        pm.addPass(mlir::createCanonicalizerPass());
        pm.addPass(mlir::createCSEPass());
        pm.addPass(mlir::createSCCPPass());
        pm.addPass(mlir::createSymbolDCEPass());
        if (mlir::failed(pm.run(module))) {
          errs() << "error: optimization failed\n";
          return 1;
        }
      }

      if (gcFunctions) {
        mlir::PassManager pm(&mlirCtx);
        configurePM(pm);
        pm.addPass(mlir::createSymbolDCEPass());
        if (mlir::failed(pm.run(module))) {
          errs() << "error: symbol DCE failed\n";
          return 1;
        }
      }
    }

    if (partialEval) {
      // Inline + simplify in a loop until fixpoint.
      constexpr unsigned maxIterations = 100;
      for (unsigned i = 0; i < maxIterations; ++i) {
        // Check if any non-external calls remain.
        bool hasCalls = false;
        module.walk([&](mlir::func::CallOp call) {
          auto callee = module.lookupSymbol<mlir::func::FuncOp>(
              call.getCalleeAttr());
          if (callee && !callee.isDeclaration())
            hasCalls = true;
        });
        if (!hasCalls)
          break;

        mlir::PassManager pm(&mlirCtx);
        configurePM(pm);
        pm.addPass(mlir::createInlinerPass());
        pm.addPass(mlir::createCanonicalizerPass());
        pm.addPass(mlir::createCSEPass());
        pm.addPass(mlir::createSCCPPass());
        pm.addPass(mlir::createSymbolDCEPass());
        if (mlir::failed(pm.run(module))) {
          errs() << "error: partial evaluation failed at iteration " << i << "\n";
          return 1;
        }
      }

      // Uplift while loops to for loops and run LICM.
      {
        mlir::PassManager pm(&mlirCtx);
        configurePM(pm);
        pm.addPass(aslkit::createUpliftWhileToForPass());
        pm.addPass(mlir::createLoopInvariantCodeMotionPass());
        pm.addPass(mlir::createCanonicalizerPass());
        pm.addPass(mlir::createCSEPass());
        pm.addPass(mlir::createSCCPPass());
        if (mlir::failed(pm.run(module))) {
          errs() << "error: loop optimization failed\n";
          return 1;
        }
      }
    }

    if (mlir::failed(mlir::verify(module)))
      return 1;

    if (emitSMTLIB) {
      if (mlir::failed(aslkit::exportSMTLIB(module, *os)))
        return 1;
      return writeOutput();
    }

    if (emitASL) {
      if (mlir::failed(aslkit::exportASL(module, *os)))
        return 1;
      return writeOutput();
    }

    if (emitC) {
      // Split-file mode.
      if (splitCount > 1) {
        std::string hdrFile = outputDir.getValue() + "/aslgen.h";
        std::string errorMessage;
        auto hdrOutput = mlir::openOutputFile(hdrFile, &errorMessage);
        if (!hdrOutput) {
          errs() << errorMessage << "\n";
          return 1;
        }
        if (mlir::failed(aslkit::exportCHeader(module, hdrOutput->os())))
          return 1;
        hdrOutput->keep();

        aslkit::ExportCOptions options;
        options.splitCount = splitCount;
        SmallVector<std::unique_ptr<llvm::ToolOutputFile>> files;
        if (mlir::failed(aslkit::exportC(
                module,
                [&](unsigned idx) -> raw_ostream & {
                  std::string name = outputDir.getValue() + "/aslgen_" +
                                     std::to_string(idx) + ".c";
                  std::string err;
                  auto f = mlir::openOutputFile(name, &err);
                  if (!f) {
                    errs() << err << "\n";
                    return errs();
                  }
                  auto &stream = f->os();
                  f->keep();
                  files.push_back(std::move(f));
                  return stream;
                },
                options)))
          return 1;
        return 0;
      }

      // Single-file mode.
      if (mlir::failed(aslkit::exportC(module, *os)))
        return 1;
      return writeOutput();
    }

    module->print(*os);
    *os << "\n";
    return writeOutput();
  }

  // Default: print summary.
  *os << "loaded " << ast.size() << " declarations\n";
  size_t funcs = 0, globals = 0, types = 0, pragmas = 0;
  for (const auto &decl : ast) {
    if (std::holds_alternative<aslkit::ast::Func>(decl.desc))
      funcs++;
    else if (std::holds_alternative<aslkit::ast::GlobalStorage>(decl.desc))
      globals++;
    else if (std::holds_alternative<aslkit::ast::TypeDecl>(decl.desc))
      types++;
    else if (std::holds_alternative<aslkit::ast::Pragma>(decl.desc))
      pragmas++;
  }
  *os << "  functions: " << funcs << "\n";
  *os << "  globals:   " << globals << "\n";
  *os << "  types:     " << types << "\n";
  *os << "  pragmas:   " << pragmas << "\n";
  return writeOutput();
}
