add_llvm_library(ASLFrontend
  MsgPackReader.cpp

  ADDITIONAL_HEADER_DIRS
  ${ASLKIT_MAIN_INCLUDE_DIR}/aslkit/Frontend

  LINK_LIBS
  LLVMBinaryFormat
  LLVMSupport
)
