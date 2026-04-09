add_library(ASLTransforms
  FullyInline.cpp
  GlobalConstProp.cpp
  GlobalSRA.cpp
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
