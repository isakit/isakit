set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(isakit-lean isakit-lean.cpp)
llvm_update_compile_flags(isakit-lean)

target_link_libraries(isakit-lean PRIVATE
  CIRCTComb
  CIRCTHW
  IsakitAP
  IsakitISA
  IsakitLean
  IsakitModel
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRParser
  MLIRSCFDialect
  MLIRUBDialect
)
