configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/lit.site.cfg.py.in
  ${CMAKE_CURRENT_BINARY_DIR}/lit.site.cfg.py
  @ONLY
)

add_custom_target(check
  COMMAND ${LLVM_TOOLS_BINARY_DIR}/llvm-lit
    ${CMAKE_CURRENT_BINARY_DIR}
    -v
    --path ${CMAKE_CURRENT_BINARY_DIR}/Output
  DEPENDS aslkit asl-opt asl-translate
  COMMENT "Running ASLKit tests"
)

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/Output)
