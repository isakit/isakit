# Generated Lean models are checked when Lake is installed.
find_program(ISAKIT_LAKE lake)
# Generated SMT-LIB relations are checked when Z3 is installed.
find_program(ISAKIT_Z3 z3)

configure_lit_site_cfg(
  ${CMAKE_CURRENT_SOURCE_DIR}/lit.site.cfg.py.in
  ${CMAKE_CURRENT_BINARY_DIR}/lit.site.cfg.py
  MAIN_CONFIG
  ${CMAKE_CURRENT_SOURCE_DIR}/lit.cfg.py
)

set(ISAKIT_TEST_DEPENDS
  isakit
  isakit-ast
  isakit-c
  isakit-import
  isakit-lean
  isakit-opt
  isakit-run
  isakit-sail-ast
  isakit-smt
  isakit-spec
  isakit-resources
)

# The Lean tests build generated models against the support library.
if(ISAKIT_LAKE)
  add_custom_target(isakit-lean-library
    COMMAND ${ISAKIT_LAKE} build
    WORKING_DIRECTORY ${ISAKIT_SOURCE_DIR}/lean
    COMMENT "Building the Isakit Lean library"
  )
  list(APPEND ISAKIT_TEST_DEPENDS isakit-lean-library)
endif()

add_lit_testsuite(check-isakit "Running the isakit regression tests"
  ${CMAKE_CURRENT_BINARY_DIR}
  DEPENDS ${ISAKIT_TEST_DEPENDS}
)
