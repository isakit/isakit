set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(sl-opt
  sl-opt.cpp

  DEPENDS
  MLIRConversionTransformsIncGen
  MLIRAPIncGen
  MLIRAPTransformsIncGen
  MLIRECFIncGen
  MLIRVarIncGen
  MLIRVarTransformsIncGen
)

target_link_libraries(sl-opt PRIVATE
  SLKitECFToCF
  SLKitHWToEmitC
  SLKitSCFToComb
  SLKitVarToEmitC
  SLKitVarToLLVM
  SLKitAP
  SLKitAPTransforms
  SLKitECF
  SLKitVar
  SLKitVarTransforms
  MLIRIR
  MLIRArithDialect
  MLIREmitCDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRFuncInlinerExtension
  MLIRSCFDialect
  MLIRUBDialect
  MLIRParser
  MLIRPass
  MLIROptLib
  MLIRTransforms
  MLIRSupport
  CIRCTComb
  CIRCTHW
)

llvm_update_compile_flags(sl-opt)
