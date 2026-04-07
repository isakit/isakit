add_library(ASLCodeGen
  ExportC.cpp
)

target_link_libraries(ASLCodeGen PUBLIC
  ASLASL
  MLIRIR
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRSCFDialect
  MLIRSupport
)
