add_llvm_library(SLKitDynTransforms
  DynToComb.cpp
  Monomorphize.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/Dyn

  DEPENDS
  MLIRDynTransformsIncGen

  LINK_LIBS
  SLKitAP
  SLKitDyn
  MLIRIR
  MLIRPass
  MLIRArithDialect
  MLIRFuncDialect
  MLIRSCFDialect
  MLIRTransformUtils
  CIRCTComb
)
