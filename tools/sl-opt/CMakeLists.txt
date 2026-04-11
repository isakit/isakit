set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(sl-opt
  sl-opt.cpp

  DEPENDS
  MLIRAPIncGen
  MLIRECFIncGen
)

target_link_libraries(sl-opt PRIVATE
  SLKitAP
  SLKitECF
  MLIRIR
  MLIRArithDialect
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
