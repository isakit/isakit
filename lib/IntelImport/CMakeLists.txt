add_llvm_library(IsakitIntelImport
  Import.cpp

  LINK_LIBS
  CIRCTHW
  IsakitAP
  IsakitIntel
  IsakitISA
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRUBDialect
)
