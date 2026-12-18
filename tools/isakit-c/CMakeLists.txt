set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(isakit-c isakit-c.cpp)
llvm_update_compile_flags(isakit-c)

target_link_libraries(isakit-c PRIVATE
  CIRCTComb
  CIRCTHW
  IsakitAP
  IsakitC
  IsakitISA
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRParser
  MLIRSCFDialect
  MLIRUBDialect
)
