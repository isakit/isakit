add_llvm_library(SLKitAPTransforms
  ExpandToIndex.cpp
  PropagateConstraints.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/AP

  DEPENDS
  MLIRAPTransformsIncGen

  LINK_LIBS
  SLKitAP
  MLIRArithDialect
  MLIRIR
  MLIRPass
  MLIRSCFDialect
)
