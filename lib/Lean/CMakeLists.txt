add_llvm_library(IsakitLean
  Emitter.cpp
  Prepare.cpp

  LINK_COMPONENTS
  Support

  LINK_LIBS
  CIRCTComb
  CIRCTHW
  IsakitAP
  IsakitISA
  IsakitSpecialize
  IsakitSupport
  MLIRArithDialect
  MLIRControlFlowToSCF
  MLIRFuncDialect
  MLIRIR
  MLIRPass
  MLIRSCFDialect
  MLIRTransforms
  MLIRUBDialect
)
