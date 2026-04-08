set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(asl-opt
  asl-opt.cpp

  DEPENDS
  MLIRASLIncGen
)

target_link_libraries(asl-opt PRIVATE
  ASLTransforms
  ASLASL
  MLIRIR
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRControlFlowToSCF
  MLIRFuncDialect
  MLIRFuncInlinerExtension
  MLIRSCFDialect
  MLIRUBDialect
  MLIRParser
  MLIRPass
  MLIROptLib
  MLIRTransforms
  MLIRFunctionInterfaces
  MLIRSupport
)

llvm_update_compile_flags(asl-opt)
