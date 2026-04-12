add_llvm_library(SLKitVarTransforms
  GlobalDSE.cpp
  GlobalSROA.cpp
  GlobalToLocal.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Dialect/Var

  DEPENDS
  MLIRVarTransformsIncGen

  LINK_LIBS
  SLKitVar
  MLIRIR
  MLIRPass
  MLIRFuncDialect
  CIRCTHW
)
