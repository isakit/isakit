configure_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/lit.site.cfg.py.in
  ${CMAKE_CURRENT_BINARY_DIR}/lit.site.cfg.py
  @ONLY
)

add_custom_target(check
  COMMAND ${ASLKIT_SOURCE_DIR}/.venv/bin/lit
    ${CMAKE_CURRENT_BINARY_DIR}
    -v
    --path ${CMAKE_CURRENT_BINARY_DIR}/Output
  DEPENDS asl-compile asl-parse asl-merge
  COMMENT "Running ASLKit tests"
)

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/Output)
