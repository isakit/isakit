set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(isakit-sail-ast isakit-sail-ast.cpp)
llvm_update_compile_flags(isakit-sail-ast)

target_link_libraries(isakit-sail-ast PRIVATE
  IsakitSail
)
