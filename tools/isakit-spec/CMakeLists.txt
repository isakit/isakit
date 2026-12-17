set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(isakit-spec isakit-spec.cpp)
llvm_update_compile_flags(isakit-spec)

target_link_libraries(isakit-spec PRIVATE
  CIRCTComb
  CIRCTHW
  IsakitAP
  IsakitISA
  IsakitSpecialize
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRParser
  MLIRPass
  MLIRTransforms
  MLIRUBDialect
)
