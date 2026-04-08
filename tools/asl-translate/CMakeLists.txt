set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(asl-translate
  asl-translate.cpp

  DEPENDS
  MLIRASLIncGen
)

target_link_libraries(asl-translate PRIVATE
  ASLCodeGen
  ASLASL
  MLIRIR
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRSCFDialect
  MLIRUBDialect
  MLIRParser
  MLIRSupport
  MLIRTranslateLib
)

llvm_update_compile_flags(asl-translate)
