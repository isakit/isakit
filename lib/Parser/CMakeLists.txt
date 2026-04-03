add_library(ASLParser
  Parser.cpp
)

target_link_libraries(ASLParser PUBLIC ASLLexer ASLAST)
