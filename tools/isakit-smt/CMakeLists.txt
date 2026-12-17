set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(isakit-smt isakit-smt.cpp)
llvm_update_compile_flags(isakit-smt)

target_link_libraries(isakit-smt PRIVATE
  CIRCTComb
  CIRCTHW
  IsakitAP
  IsakitISA
  IsakitSMT
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRParser
  MLIRSCFDialect
  MLIRUBDialect
)
