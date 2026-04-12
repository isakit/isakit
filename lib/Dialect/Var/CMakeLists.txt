add_llvm_library(SLKitVar
  VarDialect.cpp
  VarOps.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/Var

  DEPENDS
  MLIRVarIncGen

  LINK_LIBS
  MLIRIR
  MLIRControlFlowInterfaces
  MLIRMemorySlotInterfaces
  MLIRSideEffectInterfaces
  MLIRUBDialect
  CIRCTHW
)

add_subdirectory(Transforms)
