set(LLVM_LINK_COMPONENTS
  Support
  BinaryFormat
)

add_llvm_executable(aslc
  aslc.cpp
)

target_link_libraries(aslc PRIVATE
  SLKitFrontend
  SLKitIRGen
  MLIRIR
)

llvm_update_compile_flags(aslc)
