add_llvm_library(SLKitASL
  ASLDialect.cpp
  ASLOps.cpp
  ASLTypes.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/ASL

  DEPENDS
  MLIRASLIncGen

  LINK_LIBS
  MLIRIR
  MLIRControlFlowInterfaces
  MLIRInferTypeOpInterface
  MLIRSideEffectInterfaces
)
