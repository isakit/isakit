set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(aslkit
  aslkit.cpp
)

llvm_update_compile_flags(aslkit)
