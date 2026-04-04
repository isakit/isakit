add_library(ASLSema
  Env.cpp
  Sema.cpp
)

target_link_libraries(ASLSema PUBLIC ASLAST ASLParser)
