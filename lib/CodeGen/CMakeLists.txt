add_library(ASLCodeGen
  CEmitter.cpp
)

target_link_libraries(ASLCodeGen PUBLIC ASLAST ASLSema)
