set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(isakit-run isakit-run.cpp)
llvm_update_compile_flags(isakit-run)

target_link_libraries(isakit-run PRIVATE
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
  MLIRUBDialect
)
