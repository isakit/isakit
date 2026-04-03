add_executable(asl-parse
  asl-parse.cpp
)

target_link_libraries(asl-parse PRIVATE ASLParser ASLSema)
