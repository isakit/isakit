add_library(ASLCodeGen
  ExportASL.cpp
  ExportC.cpp
  ExportSMTLIB.cpp
)

target_link_libraries(ASLCodeGen PUBLIC
  ASLASL
  MLIRIR
  MLIRArithDialect
  MLIRControlFlowDialect
  MLIRFuncDialect
  MLIRSCFDialect
  MLIRUBDialect
  MLIRSupport
)
