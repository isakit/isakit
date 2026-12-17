add_llvm_library(IsakitASLImport
  Import.cpp

  LINK_LIBS
  CIRCTHW
  IsakitAP
  IsakitASL
  IsakitISA
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRUBDialect
)
