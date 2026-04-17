add_llvm_library(SLKitIRGen
  IRGen.cpp
  Expressions.cpp
  Statements.cpp
  LExpressions.cpp
  Types.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/IRGen

  LINK_LIBS
  SLKitFrontend
  SLKitAP
  SLKitECF
  SLKitVar
  CIRCTComb
  CIRCTHW
  MLIRIR
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRLLVMDialect
  MLIRMathDialect
  MLIRSCFDialect
)
