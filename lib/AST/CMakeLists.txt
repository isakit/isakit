add_library(ASLAST
  AST.cpp
  ASTPrinter.cpp
)

target_link_libraries(ASLAST PUBLIC ASLSupport)
