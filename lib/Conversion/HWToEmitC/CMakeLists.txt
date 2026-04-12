add_llvm_library(SLKitHWToEmitC
  HWToEmitC.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Conversion

  DEPENDS
  MLIRConversionTransformsIncGen

  LINK_LIBS
  CIRCTHW
  MLIRIR
  MLIRArithDialect
  MLIREmitCDialect
  MLIRFuncDialect
  MLIRPass
)
