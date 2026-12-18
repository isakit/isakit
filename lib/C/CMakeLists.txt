add_llvm_library(IsakitC
  Emitter.cpp

  LINK_COMPONENTS
  Support

  LINK_LIBS
  CIRCTComb
  CIRCTHW
  IsakitAP
  IsakitISA
  IsakitModel
  IsakitSpecialize
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRUBDialect
)
