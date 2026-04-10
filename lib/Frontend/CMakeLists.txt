add_llvm_library(ASLFrontend
  MsgPackReader.cpp

  ADDITIONAL_HEADER_DIRS
  ${SLKIT_MAIN_INCLUDE_DIR}/slkit/Frontend

  LINK_LIBS
  LLVMBinaryFormat
  LLVMSupport
)
