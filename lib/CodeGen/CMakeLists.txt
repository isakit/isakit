add_library(ASLCodeGen
  ExportC.cpp
)

target_link_libraries(ASLCodeGen PUBLIC
  ASLASL
  MLIRIR
  MLIRArithDialect
  MLIRFuncDialect
  MLIRSupport
)
