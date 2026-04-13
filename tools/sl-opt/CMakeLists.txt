set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(sl-opt
  sl-opt.cpp

  DEPENDS
  MLIRConversionTransformsIncGen
  MLIRAPIncGen
  MLIRAPTransformsIncGen
  MLIRDynIncGen
  MLIRDynTransformsIncGen
  MLIRECFIncGen
  MLIRVarIncGen
  MLIRVarTransformsIncGen
)

target_link_libraries(sl-opt PRIVATE
  SLKitAPToArith
  SLKitAPToSMT
  SLKitECFToCF
  SLKitHWToEmitC
  SLKitSCFToComb
  SLKitVarToEmitC
  SLKitVarToLLVM
  SLKitAP
  SLKitAPTransforms
  SLKitDyn
  SLKitDynTransforms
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
  MLIRSMT
  CIRCTComb
  CIRCTHW
)

llvm_update_compile_flags(sl-opt)
