add_llvm_library(SLKitAPTransforms
  ExpandConstraints.cpp
  ExpandToIndex.cpp
  Monomorphize.cpp
  PropagateConstraints.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/AP

  DEPENDS
  MLIRAPTransformsIncGen

  LINK_LIBS
  SLKitAP
  MLIRArithDialect
  MLIRFuncDialect
  MLIRIR
  MLIRPass
  MLIRSCFDialect
  MLIRTransformUtils
)
