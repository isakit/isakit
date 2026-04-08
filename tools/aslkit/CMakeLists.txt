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
  ASLTransforms
  ASLASL
  MLIRControlFlowDialect
  MLIRControlFlowToSCF
  MLIRFuncDialect
  MLIRFuncInlinerExtension
  MLIRSCFDialect
  MLIRUBDialect
  MLIRPass
  MLIRTransforms
)
llvm_update_compile_flags(aslkit)
