add_llvm_executable(isakit-opt isakit-opt.cpp)
llvm_update_compile_flags(isakit-opt)

target_link_libraries(isakit-opt PRIVATE
  CIRCTComb
  CIRCTCombToSMT
  CIRCTHW
  CIRCTHWToSMT
  IsakitAP
  IsakitISA
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRControlFlowToSCF
  MLIRFuncDialect
  MLIRFuncInlinerExtension
  MLIROptLib
  MLIRSCFDialect
  MLIRSCFToControlFlow
  MLIRSMT
  MLIRTransforms
  MLIRUBDialect
)

mlir_check_all_link_libraries(isakit-opt)
