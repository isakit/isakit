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
  MLIRDynTransformsIncGen
  MLIRAPTransformsIncGen
)

target_link_libraries(aslc PRIVATE
  SLKitFrontend
  SLKitIRGen

  # SLKit conversion passes
  SLKitAPToArith
  SLKitECFToCF
  SLKitVarToLLVM
  SLKitHWToEmitC

  # SLKit dialect transforms
  SLKitAPTransforms
  SLKitDynTransforms
  SLKitVarTransforms

  # SLKit dialects
  SLKitAP
  SLKitDyn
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
