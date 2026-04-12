add_llvm_library(SLKitDynTransforms
  Monomorphize.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/Dyn

  DEPENDS
  MLIRDynTransformsIncGen

  LINK_LIBS
  SLKitAP
  SLKitDyn
  MLIRArithDialect
  MLIRFuncDialect
  MLIRIR
  MLIRPass
  MLIRSCFDialect
  MLIRTransformUtils
)
