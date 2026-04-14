add_llvm_library(SLKitAPTransforms
  ExpandConstraints.cpp
  Lower.cpp
  Monomorphize.cpp
  PropagateConstraints.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/AP

  DEPENDS
  MLIRAPTransformsIncGen

  LINK_LIBS
  SLKitAP
  CIRCTComb
  MLIRArithDialect
  MLIRFuncDialect
  MLIRIR
  MLIRPass
  MLIRSCFDialect
  MLIRTransformUtils
)
