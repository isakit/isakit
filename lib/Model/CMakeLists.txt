add_llvm_library(IsakitModel
  Advance.cpp
  Interface.cpp
  Prepare.cpp

  LINK_COMPONENTS
  Support

  LINK_LIBS
  CIRCTComb
  CIRCTHW
  IsakitAP
  IsakitISA
  MLIRControlFlowToSCF
  MLIRFuncDialect
  MLIRIR
  MLIRPass
  MLIRTransforms
  MLIRUBDialect
)
