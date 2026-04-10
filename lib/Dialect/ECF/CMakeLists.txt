add_llvm_library(SLKITECF
  ECFDialect.cpp
  ECFOps.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/ECF

  DEPENDS
  MLIRECFIncGen

  LINK_LIBS
  MLIRIR
  MLIRControlFlowInterfaces
  MLIRSideEffectInterfaces
)
