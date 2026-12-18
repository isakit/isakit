add_llvm_library(IsakitSail
  Printer.cpp
  Reader.cpp

  LINK_COMPONENTS
  BinaryFormat
  Support
)
