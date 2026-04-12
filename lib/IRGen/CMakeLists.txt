add_llvm_library(SLKitIRGen
  IRGen.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/IRGen

  LINK_LIBS
  SLKitFrontend
  MLIRIR
)
