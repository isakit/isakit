add_llvm_library(SLKitAP
  APDialect.cpp
  APOps.cpp
  APTypes.cpp
  APUtils.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/AP

  DEPENDS
  MLIRAPIncGen

  LINK_LIBS
  MLIRArithDialect
  MLIRIR
  MLIRSideEffectInterfaces
)

add_subdirectory(Transforms)
