add_llvm_library(SLKitECFToCF
  ECFToCF.cpp

  ADDITIONAL_HEADER_DIRS ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Conversion

  DEPENDS
    MLIRConversionTransformsIncGen

  LINK_LIBS
    SLKitECF
    SLKitVar
    MLIRIR
    MLIRArithDialect
    MLIRControlFlowDialect
    MLIRFuncDialect
    MLIRPass
    MLIRUBDialect
)
