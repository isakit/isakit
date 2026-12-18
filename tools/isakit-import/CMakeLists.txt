set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(isakit-import isakit-import.cpp)
llvm_update_compile_flags(isakit-import)

target_link_libraries(isakit-import PRIVATE
  CIRCTHW
  IsakitAP
  IsakitASL
  IsakitASLImport
  IsakitIntel
  IsakitIntelImport
  IsakitISA
  IsakitSail
  IsakitSailImport
  IsakitVar
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRUBDialect
)
