add_library(ASLTransforms
  FullyInline.cpp
  LowerAslIntToArith.cpp
  UnrollLoops.cpp
  UpliftWhileToFor.cpp
)

target_link_libraries(ASLTransforms PUBLIC
  ASLASL
  MLIRIR
  MLIRArithDialect
  MLIRFuncDialect
  MLIRSCFDialect
  MLIRSCFUtils
  MLIRSupport
  MLIRTransformUtils
)
