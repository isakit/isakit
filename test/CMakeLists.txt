# Generated Lean models are checked when Lake is installed.
find_program(ISAKIT_LAKE lake)
# Generated SMT-LIB relations are checked when Z3 is installed.
find_program(ISAKIT_Z3 z3)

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

# The tests of the RISC-V model share one serialization of it, which the Sail
# plugin that setup-sail.sh builds makes from the sail-riscv checkout.
set(sail_riscv ${ISAKIT_SOURCE_DIR}/external/sail-riscv)
set(sail_plugin
    ${ISAKIT_SOURCE_DIR}/build/sail-plugin/default/sail_plugin_isakit.cmxs)
find_program(ISAKIT_OPAM opam)
set(sail_switch)
if(ISAKIT_OPAM AND EXISTS ${sail_plugin} AND
   EXISTS ${sail_riscv}/model/riscv.sail_project)
  execute_process(COMMAND ${ISAKIT_OPAM} switch list --short
                  OUTPUT_VARIABLE switches ERROR_QUIET)
  string(REPLACE "\n" ";" switches "${switches}")
  if("isakit-sail" IN_LIST switches)
    set(sail_switch ON)
  endif()
endif()
if(sail_switch)
  set(shared ${CMAKE_CURRENT_BINARY_DIR}/Shared)
  set(ISAKIT_RISCV64_TEST_AST ${shared}/riscv64.msgpack)
  set(ISAKIT_RISCV64_TEST_ENCODINGS ${shared}/riscv64-encodings.json)
  set(ISAKIT_RISCV32_TEST_ENCODINGS ${shared}/riscv32-encodings.json)
  file(GLOB_RECURSE sail_model CONFIGURE_DEPENDS ${sail_riscv}/model/*)
  file(GLOB sail_spec CONFIGURE_DEPENDS ${ISAKIT_SOURCE_DIR}/spec/riscv/*.sail
       ${ISAKIT_SOURCE_DIR}/spec/riscv/*.sail_project)
  add_custom_command(
    OUTPUT ${ISAKIT_RISCV64_TEST_AST} ${ISAKIT_RISCV64_TEST_ENCODINGS}
           ${ISAKIT_RISCV32_TEST_ENCODINGS}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${shared}
    COMMAND ${ISAKIT_OPAM} exec --switch=isakit-sail --
            sail -plugin ${sail_plugin}
            --strict-var --strict-bitvector --strict-exponentials
            --memo-z3-path ${ISAKIT_SOURCE_DIR}/external/sail-riscv-z3-cache
            --isakit -o ${ISAKIT_RISCV64_TEST_AST}
            --isakit-encodings ${ISAKIT_RISCV64_TEST_ENCODINGS}
            --isakit-encodings-xlen 64
            --isakit-encodings ${ISAKIT_RISCV32_TEST_ENCODINGS}
            --isakit-encodings-xlen 32 --all-modules riscv.sail_project
            ${ISAKIT_SOURCE_DIR}/spec/riscv/isakit.sail_project
    WORKING_DIRECTORY ${sail_riscv}/model
    DEPENDS ${sail_plugin} ${sail_model} ${sail_spec}
    COMMENT "Serializing the RISC-V model for the tests")
  add_custom_target(isakit-test-riscv64 DEPENDS ${ISAKIT_RISCV64_TEST_AST}
                    ${ISAKIT_RISCV64_TEST_ENCODINGS})
  list(APPEND ISAKIT_TEST_DEPENDS isakit-test-riscv64)
endif()

configure_lit_site_cfg(
  ${CMAKE_CURRENT_SOURCE_DIR}/lit.site.cfg.py.in
  ${CMAKE_CURRENT_BINARY_DIR}/lit.site.cfg.py
  MAIN_CONFIG
  ${CMAKE_CURRENT_SOURCE_DIR}/lit.cfg.py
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
