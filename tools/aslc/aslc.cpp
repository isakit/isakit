#include "slkit/Frontend/AST.h"
#include "slkit/Frontend/ASTDump.h"
#include "slkit/Frontend/ASTPrint.h"
#include "slkit/Frontend/MsgPackReader.h"
#include "slkit/IRGen/IRGen.h"
#include "slkit/Conversion/ConversionPasses.h"
#include "slkit/Dialect/AP/Passes.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "slkit/Dialect/Var/Passes.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Verifier.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Pass/PassRegistry.h"
#include "mlir/Transforms/Passes.h"
#include "circt/Conversion/Passes.h"
#include "mlir/Conversion/Passes.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/Func/Extensions/AllExtensions.h"
#include "mlir/Transforms/InliningUtils.h"
#include "circt/Dialect/Comb/CombDialect.h"
#include "mlir/Target/LLVMIR/Dialect/Builtin/BuiltinToLLVMIRTranslation.h"
#include "mlir/Target/LLVMIR/Dialect/LLVMIR/LLVMToLLVMIRTranslation.h"
#include "mlir/Target/LLVMIR/Export.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/ADT/StringSet.h"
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
                               cl::desc("Emit MLIR"),
                               cl::init(false));
static cl::opt<bool> emitLLVM("emit-llvm",
                               cl::desc("Emit LLVM IR"),
                               cl::init(false));
static cl::opt<bool> optimize("O",
                               cl::desc("Enable optimizations"),
                               cl::init(false));
static cl::opt<std::string> outputFile("o", cl::desc("Output file (default: stdout)"),
                                       cl::value_desc("file"));

static cl::list<std::string>
    inputFiles(cl::Positional, cl::desc("<input ASL files>"), cl::OneOrMore);

static cl::list<std::string>
    patchFiles("patch", cl::desc("Patch file to pass to aslref"),
               cl::value_desc("file"));

static cl::list<std::string>
    aslrefFlags("Wa,", cl::CommaSeparated, cl::Prefix,
                cl::desc("Pass comma-separated flags to aslref"));

static cl::list<std::string>
    publicSymbols("public", cl::desc("Symbols to mark public (others are private)"),
                  cl::value_desc("name"), cl::CommaSeparated);

static cl::list<std::string>
    externFuncs("extern",
                cl::desc("Functions to treat as external (declaration only, public)"),
                cl::value_desc("name"), cl::CommaSeparated);

static cl::opt<bool> warnUnconstrained(
    "warn-unconstrained",
    cl::desc("Warn about unconstrained !ap.int/!ap.bits values after "
             "constraint lowering"),
    cl::init(false));

static cl::opt<bool> verbose("v", cl::desc("Display subcommands"),
                             cl::init(false));
static cl::alias verboseAlias("verbose", cl::aliasopt(verbose));

// Walk the module and print a warning for every SSA value with an
// unconstrained !ap.int or !ap.bits type.
static void warnUnconstrainedValues(mlir::ModuleOp module) {
  auto warn = [](mlir::Location loc, StringRef kind) {
    errs() << "warning: unconstrained " << kind;
    if (auto fileLoc = mlir::dyn_cast<mlir::FileLineColLoc>(loc))
      errs() << " at " << fileLoc.getFilename() << ":"
             << fileLoc.getLine() << ":" << fileLoc.getColumn();
    errs() << "\n";
  };

  module.walk([&](mlir::Operation *op) {
    for (mlir::Value result : op->getResults()) {
      mlir::Type ty = result.getType();
      if (auto intTy = mlir::dyn_cast<slkit::ap::IntType>(ty)) {
        if (!intTy.isConstrained())
          warn(op->getLoc(), "!ap.int");
      } else if (auto bitsTy = mlir::dyn_cast<slkit::ap::BitsType>(ty)) {
        if (!bitsTy.isConstrained())
          warn(op->getLoc(), "!ap.bits");
      }
    }
    for (mlir::Region &region : op->getRegions()) {
      for (mlir::Block &block : region) {
        for (mlir::BlockArgument arg : block.getArguments()) {
          mlir::Type ty = arg.getType();
          if (auto intTy = mlir::dyn_cast<slkit::ap::IntType>(ty)) {
            if (!intTy.isConstrained())
              warn(op->getLoc(), "!ap.int block argument");
          } else if (auto bitsTy = mlir::dyn_cast<slkit::ap::BitsType>(ty)) {
            if (!bitsTy.isConstrained())
              warn(op->getLoc(), "!ap.bits block argument");
          }
        }
      }
    }
  });
}

// High-level optimization and lowering of SLKit dialects. Shared between
// --emit-mlir -O and --emit-llvm pipelines.
static void buildHighLevelPipeline(mlir::PassManager &pm, bool opt) {
  // SROA: decompose aggregate locals via var.field_ref/var.array_ref.
  pm.addPass(mlir::createSROA());
  // mem2reg: promote var.local to SSA values.
  pm.addPass(mlir::createMem2Reg());

  if (opt) {
    pm.addPass(mlir::createCanonicalizerPass());
    pm.addPass(mlir::createCSEPass());
    pm.addPass(mlir::createSCCPPass());
  }

  // Recover structured control flow before monomorphization, so that
  // APMonomorphize can see scf.if patterns for intra-function specialization.
  pm.addPass(mlir::createLiftControlFlowToSCFPass());

  // -- Monomorphization --

  // Expand ap.constrain on small constraint sets into scf.if chains,
  // enabling monomorphization to see constant widths per branch.
  pm.addNestedPass<mlir::func::FuncOp>(slkit::ap::createAPExpandConstraints());
  // Specialize functions for constant constraints at call sites.
  pm.addPass(slkit::ap::createAPMonomorphize());
  pm.addPass(mlir::createSymbolDCEPass());
  // Lower ap.constrain / ap.bits.constrain ops to constrained type parameters.
  pm.addPass(slkit::ap::createAPLowerConstraints());
  // TODO: APPropagateConstraints -- propagate integer range and bitvector width constraints.
  // TODO: APLower -- lower constrained !ap.int and !ap.bits to iN + arith/comb ops.

  if (opt) {
    pm.addPass(mlir::createCanonicalizerPass());
    pm.addPass(mlir::createCSEPass());
    pm.addPass(mlir::createSCCPPass());
    // Inline after lowering so we inline already-static iN + arith/comb code
    // rather than generic !ap.bits bodies.
    pm.addPass(mlir::createInlinerPass());
    pm.addPass(mlir::createCanonicalizerPass());
    pm.addPass(mlir::createCSEPass());
    pm.addPass(mlir::createSCCPPass());
  }

  // -- Lower SLKit dialects to standard MLIR/CIRCT --

  // ECFToCF: lower ecf.try/ecf.throw to cf branches + var globals.
  pm.addPass(slkit::createECFToCF());
  // GlobalSROA: decompose struct-typed globals into per-field globals.
  pm.addPass(slkit::var::createVarGlobalSROA());

  if (opt) {
    // GlobalToLocal: promote single-function globals to locals.
    pm.addPass(slkit::var::createVarGlobalToLocal());
    // Another round of SROA + mem2reg for newly created locals.
    pm.addPass(mlir::createSROA());
    pm.addPass(mlir::createMem2Reg());
    // GlobalDSE: eliminate dead global stores.
    pm.addPass(slkit::var::createVarGlobalDSE());
    pm.addPass(mlir::createCanonicalizerPass());
    pm.addPass(mlir::createCSEPass());
    pm.addPass(mlir::createSymbolDCEPass());
  }

  // Recover structured control flow from cf.br/cf.cond_br patterns.
  // Benefits both MLIR output readability and LLVM backend optimization.
  pm.addPass(mlir::createLiftControlFlowToSCFPass());
}

// Lower from core dialects (comb, hw, arith, cf, scf, func, var) to LLVM.
static void buildLLVMLoweringPipeline(mlir::PassManager &pm, bool opt) {
  // VarToLLVM: lower remaining var.global/var.global.read/var.global.write.
  pm.addPass(slkit::createVarToLLVM());
  // SCF to CF: lower scf.if (used for conditional expressions) to cf branches.
  pm.addPass(mlir::createSCFToControlFlowPass());
  // CombToArith: lower comb ops to arith ops.
  pm.addPass(circt::createConvertCombToArithPass());
  // HW to LLVM: lower hw struct/array types and ops.
  pm.addPass(circt::createConvertHWToLLVM());
  // Arith to LLVM.
  pm.addPass(mlir::createArithToLLVMConversionPass());
  // Index to LLVM.
  pm.addPass(mlir::createConvertIndexToLLVMPass());
  // CF to LLVM.
  pm.addPass(mlir::createConvertControlFlowToLLVMPass());
  // Func to LLVM.
  pm.addPass(mlir::createConvertFuncToLLVMPass());
  // Reconcile casts left by the individual conversion passes.
  pm.addPass(mlir::createReconcileUnrealizedCastsPass());

  if (opt) {
    pm.addPass(mlir::createCanonicalizerPass());
    pm.addPass(mlir::createCSEPass());
    pm.addPass(mlir::createSymbolDCEPass());
  }
}

int main(int argc, char **argv) {
  mlir::registerMLIRContextCLOptions();
  mlir::registerPassManagerCLOptions();
  mlir::registerDefaultTimingManagerCLOptions();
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

  // Set up output stream.
  std::unique_ptr<raw_fd_ostream> outputFileStream;
  if (!outputFile.empty()) {
    std::error_code ec;
    outputFileStream =
        std::make_unique<raw_fd_ostream>(outputFile, ec, sys::fs::OF_None);
    if (ec) {
      errs() << "error: could not open output file '" << outputFile
             << "': " << ec.message() << "\n";
      return 1;
    }
  }
  raw_ostream &os = outputFileStream ? *outputFileStream : outs();

  if (dumpAST) {
    slkit::ast::dump(ast, os);
    return 0;
  }

  if (emitASL) {
    slkit::ast::print(ast, os);
    return 0;
  }

  if (emitMLIR || emitLLVM) {
    mlir::DialectRegistry registry;
    mlir::func::registerAllExtensions(registry);
    mlir::registerBuiltinDialectTranslation(registry);
    mlir::registerLLVMDialectTranslation(registry);

    // Register inliner interface for comb dialect (CIRCT doesn't provide one).
    registry.addExtension(
        +[](mlir::MLIRContext *ctx, circt::comb::CombDialect *dialect) {
          struct CombInlinerInterface : public mlir::DialectInlinerInterface {
            using mlir::DialectInlinerInterface::DialectInlinerInterface;
            bool isLegalToInline(mlir::Operation *, mlir::Region *, bool,
                                mlir::IRMapping &) const override {
              return true;
            }
            bool isLegalToInline(mlir::Region *, mlir::Region *, bool,
                                mlir::IRMapping &) const override {
              return true;
            }
          };
          dialect->addInterface<CombInlinerInterface>();
        });

    mlir::MLIRContext ctx(registry);

    auto moduleOrErr = slkit::convertASTToMLIR(ctx, ast);
    if (!moduleOrErr) {
      errs() << "error: IRGen failed: "
             << toString(moduleOrErr.takeError()) << "\n";
      return 1;
    }

    // Verify the module produced by IRGen (warn but don't abort).
    if (mlir::failed(mlir::verify(moduleOrErr->get())))
      errs() << "warning: IRGen produced invalid IR\n";

    // Mark symbol visibility based on --public flag.
    if (!publicSymbols.empty()) {
      llvm::StringSet<> pubSet;
      for (const auto &s : publicSymbols)
        pubSet.insert(s);

      (*moduleOrErr)->walk([&](mlir::Operation *op) {
        if (auto sym = dyn_cast<mlir::SymbolOpInterface>(op)) {
          if (sym->getParentOp() == moduleOrErr->get()) {
            if (pubSet.contains(sym.getName()))
              sym.setVisibility(mlir::SymbolTable::Visibility::Public);
            else
              sym.setVisibility(mlir::SymbolTable::Visibility::Private);
          }
        }
      });
    }

    // Strip function bodies for --extern functions and mark them public.
    if (!externFuncs.empty()) {
      llvm::StringSet<> extSet;
      for (const auto &s : externFuncs)
        extSet.insert(s);

      (*moduleOrErr)->walk([&](mlir::func::FuncOp func) {
        if (extSet.contains(func.getName())) {
          // Delete the body, making it a declaration.
          if (!func.isDeclaration()) {
            func.getBody().dropAllReferences();
            func.getBody().getBlocks().clear();
          }
          // Declarations must be private in MLIR. At the LLVM level,
          // a private declaration becomes an external reference.
          func.setVisibility(mlir::SymbolTable::Visibility::Private);
        }
      });
    }

    // Run high-level optimization pipeline (shared between MLIR and LLVM).
    if (optimize) {
      mlir::PassManager pm(&ctx);
      (void)mlir::applyPassManagerCLOptions(pm);
      buildHighLevelPipeline(pm, /*opt=*/true);
      if (mlir::failed(pm.run(**moduleOrErr))) {
        errs() << "error: optimization pipeline failed\n";
        return 1;
      }
      if (warnUnconstrained)
        warnUnconstrainedValues(**moduleOrErr);
    }

    if (emitLLVM) {
      // Run LLVM lowering pipeline.
      mlir::PassManager pm(&ctx);
      (void)mlir::applyPassManagerCLOptions(pm);
      if (!optimize)
        buildHighLevelPipeline(pm, /*opt=*/false);
      buildLLVMLoweringPipeline(pm, optimize);

      if (mlir::failed(pm.run(**moduleOrErr))) {
        errs() << "error: lowering to LLVM failed\n";
        return 1;
      }
      if (warnUnconstrained)
        warnUnconstrainedValues(**moduleOrErr);

      llvm::LLVMContext llvmCtx;
      auto llvmModule = mlir::translateModuleToLLVMIR(**moduleOrErr, llvmCtx);
      if (!llvmModule) {
        errs() << "error: LLVM IR translation failed\n";
        return 1;
      }

      llvmModule->print(os, nullptr);
    } else {
      (*moduleOrErr)->print(os);
      os << "\n";
    }

    return 0;
  }

  // Default: print summary.
  os << "loaded " << ast.size() << " declarations\n";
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
  os << "  functions: " << funcs << "\n";
  os << "  globals:   " << globals << "\n";
  os << "  types:     " << types << "\n";
  os << "  pragmas:   " << pragmas << "\n";
  return 0;
}
