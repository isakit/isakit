add_llvm_library(IsakitSpecialize
  Check.cpp
  Config.cpp
  Configured.cpp
  Evaluator.cpp
  PartialEvaluator.cpp
  Reals.cpp
  Simplify.cpp
  Value.cpp

  LINK_COMPONENTS
  Support

  LINK_LIBS
  CIRCTComb
  CIRCTHW
  IsakitAP
  IsakitISA
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRPass
  MLIRSideEffectInterfaces
  MLIRTransforms
  MLIRUBDialect
)
