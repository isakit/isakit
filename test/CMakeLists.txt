configure_lit_site_cfg(
  ${CMAKE_CURRENT_SOURCE_DIR}/lit.site.cfg.py.in
  ${CMAKE_CURRENT_BINARY_DIR}/lit.site.cfg.py
  MAIN_CONFIG
  ${CMAKE_CURRENT_SOURCE_DIR}/lit.cfg.py
)

set(ISAKIT_TEST_DEPENDS
  isakit-ast
  isakit-import
  isakit-opt
  isakit-run
  isakit-spec
)

add_lit_testsuite(check-isakit "Running the isakit regression tests"
  ${CMAKE_CURRENT_BINARY_DIR}
  DEPENDS ${ISAKIT_TEST_DEPENDS}
)
