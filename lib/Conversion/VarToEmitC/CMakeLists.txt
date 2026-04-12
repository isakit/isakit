add_llvm_library(SLKitVarToEmitC
  VarToEmitC.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Conversion

  DEPENDS
  MLIRConversionTransformsIncGen

  LINK_LIBS
  SLKitVar
  MLIRIR
  MLIRArithDialect
  MLIREmitCDialect
  MLIRPass
)
