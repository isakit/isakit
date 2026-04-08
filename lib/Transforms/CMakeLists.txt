add_library(ASLTransforms
  FullyInline.cpp
)

target_link_libraries(ASLTransforms PUBLIC
  ASLASL
  MLIRIR
  MLIRFuncDialect
  MLIRSupport
  MLIRTransformUtils
)
