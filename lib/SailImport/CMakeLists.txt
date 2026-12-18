add_llvm_library(IsakitSailImport
  Import.cpp

  LINK_LIBS
  CIRCTHW
  IsakitAP
  IsakitISA
  IsakitSail
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRUBDialect
)
