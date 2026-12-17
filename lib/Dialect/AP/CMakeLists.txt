add_mlir_dialect_library(IsakitAP
  AP.cpp
  Arith.cpp

  DEPENDS
  IsakitAPIncGen

  LINK_LIBS PUBLIC
  MLIRArithDialect
  MLIRIR
  MLIRSideEffectInterfaces
  MLIRTransformUtils
)
