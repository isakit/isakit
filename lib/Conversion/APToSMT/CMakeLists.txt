add_llvm_library(SLKitAPToSMT
  APToSMT.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Conversion

  DEPENDS
  MLIRConversionTransformsIncGen

  LINK_LIBS
  SLKitAP
  MLIRIR
  MLIRSMT
  MLIRFuncDialect
  MLIRPass
  MLIRTransformUtils
)
