set(LLVM_LINK_COMPONENTS
  Support
  BinaryFormat
)

add_llvm_executable(aslkit
  aslkit.cpp
  ASTStats.cpp
)

target_link_libraries(aslkit PRIVATE
  ASLFrontend
  ASLIRGen
  ASLCodeGen
  ASLASL
  MLIRControlFlowDialect
  MLIRControlFlowToSCF
  MLIRFuncDialect
  MLIRFuncInlinerExtension
  MLIRSCFDialect
  MLIRPass
  MLIRTransforms
)
llvm_update_compile_flags(aslkit)
