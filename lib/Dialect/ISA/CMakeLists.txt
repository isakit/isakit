add_mlir_dialect_library(IsakitISA
  ISA.cpp

  DEPENDS
  IsakitISAIncGen

  LINK_LIBS PUBLIC
  CIRCTHW
  IsakitAP
  MLIRCallInterfaces
  MLIRControlFlowInterfaces
  MLIRFunctionInterfaces
  MLIRIR
  MLIRSideEffectInterfaces
  MLIRTransformUtils
)
