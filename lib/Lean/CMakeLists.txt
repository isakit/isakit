add_llvm_library(IsakitLean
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
  IsakitSupport
  MLIRArithDialect
  MLIRFuncDialect
  MLIRIR
  MLIRSCFDialect
  MLIRUBDialect
)
