add_llvm_library(IsakitSMT
  Conversion.cpp
  Emitter.cpp

  LINK_COMPONENTS
  Support

  LINK_LIBS
  CIRCTComb
  CIRCTCombToSMT
  CIRCTHW
  CIRCTHWToSMT
  IsakitAP
  IsakitISA
  IsakitModel
  IsakitSupport
  MLIRArithDialect
  MLIRExportSMTLIB
  MLIRFuncDialect
  MLIRFuncTransforms
  MLIRIR
  MLIRPass
  MLIRSCFDialect
  MLIRSMT
  MLIRTransformUtils
  MLIRTransforms
  MLIRUBDialect
)
