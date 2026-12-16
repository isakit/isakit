add_llvm_library(IsakitASL
  Printer.cpp
  Reader.cpp

  LINK_COMPONENTS
  BinaryFormat
  Support
)
