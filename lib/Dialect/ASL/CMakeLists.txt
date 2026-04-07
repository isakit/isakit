add_mlir_dialect_library(ASLASL
  ASLAttributes.cpp
  ASLDialect.cpp
  ASLTypes.cpp
  ASLOps.cpp

  ADDITIONAL_HEADER_DIRS
  ${ASLKIT_MAIN_INCLUDE_DIR}/aslkit/Dialect/ASL

  DEPENDS
  MLIRASLIncGen

  LINK_LIBS PUBLIC
  MLIRIR
  MLIRArithDialect
  MLIRFunctionInterfaces
  MLIRCallInterfaces
  MLIRControlFlowInterfaces
  MLIRInferTypeOpInterface
  MLIRMemorySlotInterfaces
  MLIRSideEffectInterfaces
)
