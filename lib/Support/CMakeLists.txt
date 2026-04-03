add_library(ASLSupport
  SourceLocation.cpp
)

target_include_directories(ASLSupport PUBLIC
  ${ASLKIT_INCLUDE_DIR}
)
