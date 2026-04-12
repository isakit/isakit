add_llvm_library(SLKitDyn
  DynDialect.cpp
  DynOps.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/Dyn

  DEPENDS
  MLIRDynIncGen

  LINK_LIBS
  SLKitAP
  MLIRArithDialect
  MLIRIR
  MLIRSideEffectInterfaces
)

add_subdirectory(Transforms)
