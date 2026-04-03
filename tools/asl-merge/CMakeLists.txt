add_executable(asl-merge
  asl-merge.cpp
)

target_link_libraries(asl-merge PRIVATE ASLParser)
