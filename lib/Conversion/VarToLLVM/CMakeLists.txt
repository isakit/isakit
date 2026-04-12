add_llvm_library(SLKitVarToLLVM
  VarToLLVM.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Conversion

  DEPENDS
  MLIRConversionTransformsIncGen

  LINK_LIBS
  SLKitVar
  MLIRIR
  MLIRArithDialect
  MLIRLLVMDialect
  MLIRPass
)
