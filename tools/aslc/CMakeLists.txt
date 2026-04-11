set(LLVM_LINK_COMPONENTS
  Support
  BinaryFormat
)

add_llvm_executable(aslc
  aslc.cpp

  DEPENDS
  MLIRASLIncGen
)

target_link_libraries(aslc PRIVATE
  SLKitFrontend
  SLKitIRGen
  SLKitASL
  MLIRIR
)

llvm_update_compile_flags(aslc)
