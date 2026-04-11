add_llvm_library(SLKitIRGen
  IRGen.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/IRGen

  DEPENDS
  MLIRASLIncGen

  LINK_LIBS
  SLKitFrontend
  SLKitASL
  MLIRIR
)
