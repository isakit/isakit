set(LLVM_LINK_COMPONENTS
  BinaryFormat
  Object
  Support
)

add_llvm_executable(isakit isakit.cpp X86Length.cpp)
llvm_update_compile_flags(isakit)

target_link_libraries(isakit PRIVATE
  CIRCTComb
  CIRCTHW
  IsakitAP
  IsakitASL
  IsakitASLImport
  IsakitISA
  IsakitIntel
  IsakitIntelImport
  IsakitC
  IsakitLean
  IsakitModel
  IsakitSail
  IsakitSailImport
  IsakitSMT
  IsakitSpecialize
  IsakitSupport
  IsakitVar
  MLIRArithDialect
  MLIRBytecodeWriter
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRIR
  MLIRParser
  MLIRSCFDialect
  MLIRUBDialect
)
