//===- asl-translate.cpp - ASL translation driver -------------------------===//
//
// Main entry point for the asl-translate tool, which translates MLIR to
// target languages (currently C).
//
//===----------------------------------------------------------------------===//

#include "aslkit/CodeGen/ExportASL.h"
#include "aslkit/CodeGen/ExportC.h"
#include "aslkit/CodeGen/ExportSMTLIB.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/Tools/mlir-translate/MlirTranslateMain.h"
#include "mlir/Tools/mlir-translate/Translation.h"

static void registerExportCTranslation() {
  static mlir::TranslateFromMLIRRegistration toC(
      "export-c", "Emit C code from ASL IR",
      [](mlir::ModuleOp module, llvm::raw_ostream &output) {
        return aslkit::exportC(module, output);
      },
      [](mlir::DialectRegistry &registry) {
        registry.insert<aslkit::asl::ASLDialect, mlir::arith::ArithDialect,
                        mlir::cf::ControlFlowDialect, mlir::func::FuncDialect,
                        mlir::scf::SCFDialect, mlir::ub::UBDialect>();
      });
}

static void registerExportSMTLIBTranslation() {
  static mlir::TranslateFromMLIRRegistration toSMTLIB(
      "export-smtlib", "Emit SMT-LIB code from ASL IR",
      [](mlir::ModuleOp module, llvm::raw_ostream &output) {
        return aslkit::exportSMTLIB(module, output);
      },
      [](mlir::DialectRegistry &registry) {
        registry.insert<aslkit::asl::ASLDialect, mlir::arith::ArithDialect,
                        mlir::cf::ControlFlowDialect, mlir::func::FuncDialect,
                        mlir::scf::SCFDialect, mlir::ub::UBDialect>();
      });
}

static void registerExportASLTranslation() {
  static mlir::TranslateFromMLIRRegistration toASL(
      "export-asl", "Emit ASL code from ASL IR",
      [](mlir::ModuleOp module, llvm::raw_ostream &output) {
        return aslkit::exportASL(module, output);
      },
      [](mlir::DialectRegistry &registry) {
        registry.insert<aslkit::asl::ASLDialect, mlir::arith::ArithDialect,
                        mlir::cf::ControlFlowDialect, mlir::func::FuncDialect,
                        mlir::scf::SCFDialect, mlir::ub::UBDialect>();
      });
}

int main(int argc, char **argv) {
  registerExportASLTranslation();
  registerExportCTranslation();
  registerExportSMTLIBTranslation();
  return failed(
      mlir::mlirTranslateMain(argc, argv, "ASL translation driver\n"));
}
