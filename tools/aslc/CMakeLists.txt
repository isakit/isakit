set(LLVM_LINK_COMPONENTS
  Support
  BinaryFormat
  Core
)

add_llvm_executable(aslc
  aslc.cpp

  DEPENDS
  MLIRConversionTransformsIncGen
  MLIRVarTransformsIncGen
  MLIRAPTransformsIncGen
)

target_link_libraries(aslc PRIVATE
  SLKitFrontend
  SLKitIRGen

  # SLKit conversion passes
  SLKitECFToCF
  SLKitVarToLLVM
  SLKitHWToEmitC

  # SLKit dialect transforms
  SLKitAPTransforms
  SLKitVarTransforms

  # SLKit dialects
  SLKitAP
  SLKitECF
  SLKitVar

  # CIRCT conversions
  CIRCTCombToArith
  CIRCTCombToLLVM
  CIRCTHWToLLVM

  # MLIR
  MLIRIR
  MLIRPass
  MLIRTransforms
  MLIRArithToLLVM
  MLIRControlFlowToLLVM
  MLIRFuncToLLVM
  MLIRControlFlowToSCF
  MLIRSCFToControlFlow
  MLIRIndexToLLVM
  MLIRReconcileUnrealizedCasts
  MLIRFuncAllExtensions
  MLIRLLVMDialect
  MLIRBuiltinToLLVMIRTranslation
  MLIRLLVMToLLVMIRTranslation
  MLIRTargetLLVMIRExport
)

llvm_update_compile_flags(aslc)
