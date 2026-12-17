add_mlir_dialect_library(IsakitVar
  Var.cpp

  DEPENDS
  IsakitVarIncGen

  LINK_LIBS PUBLIC
  MLIRIR
  MLIRMemorySlotInterfaces
  MLIRSideEffectInterfaces
  MLIRTransformUtils
  MLIRUBDialect
)
