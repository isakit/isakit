add_library(ASLSema
  Sema.cpp
)

target_link_libraries(ASLSema PUBLIC ASLAST ASLParser)
