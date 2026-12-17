add_llvm_library(IsakitSpecialize
  Evaluator.cpp
  Value.cpp

  LINK_LIBS
  CIRCTHW
  IsakitAP
  IsakitISA
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRSideEffectInterfaces
  MLIRUBDialect
)
