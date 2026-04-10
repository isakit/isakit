set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(sl-opt
  sl-opt.cpp

  DEPENDS
  MLIRECFIncGen
)

target_link_libraries(sl-opt PRIVATE
  SLKITECF
  MLIRIR
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRFuncInlinerExtension
  MLIRSCFDialect
  MLIRUBDialect
  MLIRParser
  MLIRPass
  MLIROptLib
  MLIRTransforms
  MLIRSupport
  CIRCTComb
  CIRCTHW
)

llvm_update_compile_flags(sl-opt)
