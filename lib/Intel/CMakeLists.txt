add_llvm_library(IsakitIntel
  Printer.cpp
  Reader.cpp

  LINK_COMPONENTS
  BinaryFormat
  Support
)
