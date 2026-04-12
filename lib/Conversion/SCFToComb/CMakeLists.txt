add_llvm_library(SLKitSCFToComb
  SCFToComb.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Conversion

  DEPENDS
  MLIRConversionTransformsIncGen

  LINK_LIBS
  MLIRIR
  MLIRPass
  MLIRSCFDialect
  CIRCTComb
)
