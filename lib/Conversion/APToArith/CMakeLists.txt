add_llvm_library(SLKitAPToArith
  APToArith.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Conversion

  DEPENDS
  MLIRConversionTransformsIncGen

  LINK_LIBS
  SLKitAP
  MLIRIR
  MLIRArithDialect
  MLIRFuncDialect
  MLIRPass
  MLIRTransformUtils
)
