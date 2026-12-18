set(LLVM_LINK_COMPONENTS
  Support
)

add_llvm_executable(isakit-ast isakit-ast.cpp)
llvm_update_compile_flags(isakit-ast)

target_link_libraries(isakit-ast PRIVATE
  IsakitASL
  IsakitIntel
)
