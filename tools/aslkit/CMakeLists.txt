set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(aslkit
  aslkit.cpp
)

target_link_libraries(aslkit PRIVATE
  ASLParser
  ASLSema
)

llvm_update_compile_flags(aslkit)
