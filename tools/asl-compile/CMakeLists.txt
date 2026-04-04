add_executable(asl-compile
  asl-compile.cpp
)

target_link_libraries(asl-compile PRIVATE ASLCodeGen ASLParser ASLSema)
