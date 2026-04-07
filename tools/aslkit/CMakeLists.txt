set(LLVM_LINK_COMPONENTS
  Support
  BinaryFormat
)

add_llvm_executable(aslkit
  aslkit.cpp
)

target_link_libraries(aslkit PRIVATE
  ASLFrontend
  ASLIRGen
  ASLASL
  MLIRControlFlowDialect
  MLIRSCFDialect
  MLIRPass
  MLIRTransforms
)
llvm_update_compile_flags(aslkit)
