# The resource directory of the build tree has the layout of share/isakit in
# an installation, so that the driver finds its resources in both. The
# default sysroot is the sysroot directory inside it, with one directory per
# architecture that holds its specifications and configurations.
set(ISAKIT_RESOURCE_DIR ${ISAKIT_BINARY_DIR}/share/isakit)

set(ISAKIT_AARCH64_RELEASE "2026-06" CACHE STRING
    "Release of the AArch64 specification in the default sysroot")
set(ISAKIT_AARCH64_AST "" CACHE FILEPATH
    "Serialized AST of the AArch64 specification, external/aarch64.msgpack by default")
set(ISAKIT_AARCH64_ENCODINGS "" CACHE FILEPATH
    "Encoding tree of the AArch64 specification, external/aarch64-encodings.json by default")

set(resources)

# Adds a file of the resource directory, at a path relative to it, which the
# isakit-resources component installs.
function(isakit_add_resource to)
  get_filename_component(dir ${to} DIRECTORY)
  install(FILES ${ISAKIT_RESOURCE_DIR}/${to} DESTINATION share/isakit/${dir}
          COMPONENT isakit-resources)
  set(resources ${resources} ${ISAKIT_RESOURCE_DIR}/${to} PARENT_SCOPE)
endfunction()

function(isakit_copy_resource from to)
  add_custom_command(OUTPUT ${ISAKIT_RESOURCE_DIR}/${to}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${from}
            ${ISAKIT_RESOURCE_DIR}/${to}
    DEPENDS ${from})
  isakit_add_resource(${to})
  set(resources ${resources} PARENT_SCOPE)
endfunction()

# Copies the notices that a setup script wrote to external/notices/ARCH into
# the notices directory of the architecture in the sysroot, or of the one that
# another argument names.
function(isakit_copy_notices arch)
  set(to ${arch} ${ARGN})
  list(GET to -1 to)
  file(GLOB notices CONFIGURE_DEPENDS
       ${ISAKIT_SOURCE_DIR}/external/notices/${arch}/*)
  foreach(file ${notices})
    get_filename_component(name ${file} NAME)
    isakit_copy_resource(${file} sysroot/${to}/notices/${name})
  endforeach()
  set(resources ${resources} PARENT_SCOPE)
endfunction()

# Copies the configurations in a directory of spec.
function(isakit_copy_configs from to)
  file(GLOB files RELATIVE ${ISAKIT_SOURCE_DIR}/spec/${from}
       CONFIGURE_DEPENDS ${ISAKIT_SOURCE_DIR}/spec/${from}/*.yaml)
  foreach(file ${files})
    isakit_copy_resource(${ISAKIT_SOURCE_DIR}/spec/${from}/${file} ${to}/${file})
  endforeach()
  set(resources ${resources} PARENT_SCOPE)
endfunction()

file(GLOB_RECURSE lean_files RELATIVE ${ISAKIT_SOURCE_DIR}/lean
     CONFIGURE_DEPENDS ${ISAKIT_SOURCE_DIR}/lean/Isakit/*.lean)
foreach(file Isakit.lean lakefile.toml lake-manifest.json lean-toolchain
        ${lean_files})
  isakit_copy_resource(${ISAKIT_SOURCE_DIR}/lean/${file} lean/${file})
endforeach()

file(GLOB_RECURSE runtime_files RELATIVE ${ISAKIT_SOURCE_DIR}/runtime
     CONFIGURE_DEPENDS ${ISAKIT_SOURCE_DIR}/runtime/*.c
     ${ISAKIT_SOURCE_DIR}/runtime/*.h ${ISAKIT_SOURCE_DIR}/runtime/*.txt)
foreach(file ${runtime_files})
  isakit_copy_resource(${ISAKIT_SOURCE_DIR}/runtime/${file} runtime/${file})
endforeach()

set(aarch64_dir sysroot/aarch64)
file(GLOB config_files RELATIVE ${ISAKIT_SOURCE_DIR}/spec/aarch64
     CONFIGURE_DEPENDS ${ISAKIT_SOURCE_DIR}/spec/aarch64/*.yaml)
foreach(file ${config_files})
  isakit_copy_resource(${ISAKIT_SOURCE_DIR}/spec/aarch64/${file}
                       ${aarch64_dir}/configs/${file})
endforeach()

# setup-aslref.sh serializes the Arm specification and extracts its encoding
# tree.
set(aarch64_ast ${ISAKIT_AARCH64_AST})
if(NOT aarch64_ast)
  set(aarch64_ast ${ISAKIT_SOURCE_DIR}/external/aarch64.msgpack)
endif()
set(aarch64_tree ${ISAKIT_AARCH64_ENCODINGS})
if(NOT aarch64_tree)
  set(aarch64_tree ${ISAKIT_SOURCE_DIR}/external/aarch64-encodings.json)
endif()
if(EXISTS ${aarch64_ast} AND EXISTS ${aarch64_tree})
  isakit_copy_resource(${aarch64_ast}
    ${aarch64_dir}/aarch64-${ISAKIT_AARCH64_RELEASE}.msgpack)
  isakit_copy_resource(${aarch64_tree}
    ${aarch64_dir}/aarch64-${ISAKIT_AARCH64_RELEASE}-encodings.json)
  isakit_copy_notices(aarch64)
else()
  message(STATUS "The AArch64 specification is not in the default sysroot: "
                 "set ISAKIT_AARCH64_AST and ISAKIT_AARCH64_ENCODINGS or run "
                 "setup-aslref.sh")
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)

set(ISAKIT_RISCV64_RELEASE "2026-12-17" CACHE STRING
    "Release of the RISC-V specification in the default sysroot, the date of the sail-riscv commit that setup-sail.sh pins")
set(ISAKIT_RISCV64_AST "${ISAKIT_SOURCE_DIR}/external/sail-riscv.msgpack"
    CACHE FILEPATH "Serialized AST of the RISC-V specification")
set(ISAKIT_RISCV64_ENCODINGS
    "${ISAKIT_SOURCE_DIR}/external/sail-riscv-encodings.json" CACHE FILEPATH
    "Encoding tree of the RISC-V specification for RV64")
set(ISAKIT_RISCV32_ENCODINGS
    "${ISAKIT_SOURCE_DIR}/external/sail-riscv32-encodings.json" CACHE FILEPATH
    "Encoding tree of the RISC-V specification for RV32")

# setup-sail.sh serializes the sail-riscv model, which RV64 and RV32 share, and
# extracts an encoding tree for each. The configurations of RV32 include those of
# RV64 from the directory above theirs, which is that of the architecture.
isakit_copy_configs(riscv sysroot/riscv64/configs)
isakit_copy_configs(riscv sysroot/riscv32)
isakit_copy_configs(riscv/rv32 sysroot/riscv32/configs)
foreach(xlen 64 32)
  set(dir sysroot/riscv${xlen})
  if(EXISTS ${ISAKIT_RISCV64_AST} AND EXISTS ${ISAKIT_RISCV${xlen}_ENCODINGS})
    set(name riscv${xlen}-${ISAKIT_RISCV64_RELEASE})
    isakit_copy_resource(${ISAKIT_RISCV64_AST} ${dir}/${name}.msgpack)
    isakit_copy_resource(${ISAKIT_RISCV${xlen}_ENCODINGS}
                         ${dir}/${name}-encodings.json)
    isakit_copy_notices(riscv64 riscv${xlen})
  else()
    message(STATUS "The RV${xlen} specification is not in the default sysroot: "
                   "set ISAKIT_RISCV64_AST and ISAKIT_RISCV${xlen}_ENCODINGS or "
                   "run setup-sail.sh")
  endif()
endforeach()

set(ISAKIT_X86_64_RELEASE "1.92.4" CACHE STRING
    "Release of the x86-64 specification in the default sysroot, the ia-spec release of the SDM checkout")
set(ISAKIT_X86_64_AST "" CACHE FILEPATH
    "Serialized AST of the x86-64 specification to install instead of extracting and serializing it")
set(ISAKIT_X86_64_ENCODINGS "" CACHE FILEPATH
    "Encoding tree of the x86-64 specification to install instead of generating it")
set(ISAKIT_SDM_DIR "${ISAKIT_SOURCE_DIR}/external/SDM" CACHE PATH
    "Checkout of the Intel SDM data that the x86-64 specification is extracted from")
set(ISAKIT_ISA_TOOLS_DIR "${ISAKIT_SOURCE_DIR}/external/isa-tools" CACHE PATH
    "isa-tools checkout with the standard library of the ISA language")
set(ISAKIT_III_SERIALIZE
    "${ISAKIT_SOURCE_DIR}/build/iii-serialize/_build/default/serialize/iii_serialize.exe"
    CACHE FILEPATH
    "iii-serialize, which setup-intel.sh builds")

set(x86_64_dir sysroot/x86_64)
file(GLOB config_files RELATIVE ${ISAKIT_SOURCE_DIR}/spec/x86_64
     CONFIGURE_DEPENDS ${ISAKIT_SOURCE_DIR}/spec/x86_64/*.yaml)
foreach(file ${config_files})
  isakit_copy_resource(${ISAKIT_SOURCE_DIR}/spec/x86_64/${file}
                       ${x86_64_dir}/configs/${file})
endforeach()

set(x86_64_ast ${x86_64_dir}/x86_64-${ISAKIT_X86_64_RELEASE}.msgpack)
set(x86_64_tree ${x86_64_dir}/x86_64-${ISAKIT_X86_64_RELEASE}-encodings.json)
if((ISAKIT_X86_64_AST AND NOT ISAKIT_X86_64_ENCODINGS) OR
   (ISAKIT_X86_64_ENCODINGS AND NOT ISAKIT_X86_64_AST))
  message(FATAL_ERROR "Set both ISAKIT_X86_64_AST and ISAKIT_X86_64_ENCODINGS")
elseif(ISAKIT_X86_64_AST AND ISAKIT_X86_64_ENCODINGS)
  isakit_copy_resource(${ISAKIT_X86_64_AST} ${x86_64_ast})
  isakit_copy_resource(${ISAKIT_X86_64_ENCODINGS} ${x86_64_tree})
  isakit_copy_notices(x86_64)
elseif(Python3_FOUND AND EXISTS ${ISAKIT_SDM_DIR}/data/versions.json AND
       EXISTS ${ISAKIT_ISA_TOOLS_DIR}/stdlib.isa AND
       EXISTS ${ISAKIT_III_SERIALIZE})
  # The specification is extracted from the SDM and corrected with sdm.patch,
  # with the decoder and the encoding tree that the scripts of spec/x86_64
  # generate from it, and serialized together with the supplement.
  set(x86_64_work ${CMAKE_CURRENT_BINARY_DIR}/x86_64-spec)
  set(x86_64_scripts extract.py decoder.py encodings.py serialize.sh)
  list(TRANSFORM x86_64_scripts PREPEND ${ISAKIT_SOURCE_DIR}/spec/x86_64/
       OUTPUT_VARIABLE x86_64_script_paths)
  file(GLOB x86_64_supplement CONFIGURE_DEPENDS
       ${ISAKIT_SOURCE_DIR}/spec/x86_64/supplement/*)
  file(GLOB sdm_files CONFIGURE_DEPENDS ${ISAKIT_SDM_DIR}/data/*.gz
       ${ISAKIT_SDM_DIR}/data/versions.json
       ${ISAKIT_SDM_DIR}/data/instruction/*)
  add_custom_command(
    OUTPUT ${ISAKIT_RESOURCE_DIR}/${x86_64_ast}
           ${ISAKIT_RESOURCE_DIR}/${x86_64_tree}
    COMMAND ${CMAKE_COMMAND} -E make_directory
            ${ISAKIT_RESOURCE_DIR}/${x86_64_dir}
    COMMAND ${CMAKE_COMMAND} -E rm -rf ${x86_64_work}
    COMMAND ${Python3_EXECUTABLE}
            ${ISAKIT_SOURCE_DIR}/spec/x86_64/extract.py ${ISAKIT_SDM_DIR}
            ${x86_64_work}
    COMMAND ${CMAKE_COMMAND} -E chdir ${x86_64_work}
            git apply ${ISAKIT_SOURCE_DIR}/spec/x86_64/sdm.patch
    COMMAND ${Python3_EXECUTABLE}
            ${ISAKIT_SOURCE_DIR}/spec/x86_64/decoder.py ${x86_64_work}
    COMMAND ${Python3_EXECUTABLE}
            ${ISAKIT_SOURCE_DIR}/spec/x86_64/encodings.py ${x86_64_work}
            ${ISAKIT_RESOURCE_DIR}/${x86_64_tree} --sdm ${ISAKIT_SDM_DIR}
    COMMAND ${CMAKE_COMMAND} -E env III_SERIALIZE=${ISAKIT_III_SERIALIZE}
            ISA_PATH=${ISAKIT_ISA_TOOLS_DIR}
            sh ${ISAKIT_SOURCE_DIR}/spec/x86_64/serialize.sh ${x86_64_work}
            ${ISAKIT_RESOURCE_DIR}/${x86_64_ast}
    DEPENDS ${x86_64_script_paths} ${ISAKIT_SOURCE_DIR}/spec/x86_64/sdm.patch
            ${x86_64_supplement} ${sdm_files} ${ISAKIT_III_SERIALIZE}
    COMMENT "Extracting and serializing the x86-64 specification")
  isakit_add_resource(${x86_64_ast})
  isakit_add_resource(${x86_64_tree})
  isakit_copy_notices(x86_64)
  # The tests of the x86-64 specification use the extracted specification and
  # its serialization and encoding tree.
  set(ISAKIT_X86_64_EXTRACTED ${x86_64_work} PARENT_SCOPE)
  set(ISAKIT_X86_64_TEST_AST ${ISAKIT_RESOURCE_DIR}/${x86_64_ast} PARENT_SCOPE)
  set(ISAKIT_X86_64_TEST_ENCODINGS ${ISAKIT_RESOURCE_DIR}/${x86_64_tree}
      PARENT_SCOPE)
else()
  message(STATUS "The x86-64 specification is not in the default sysroot: "
                 "set ISAKIT_X86_64_AST and ISAKIT_X86_64_ENCODINGS or run "
                 "setup-intel.sh")
endif()

add_custom_target(isakit-resources ALL DEPENDS ${resources})

# Components of an installation. The driver and the resources form the
# distribution, and the developer tools are installed on request.
install(TARGETS isakit RUNTIME DESTINATION bin COMPONENT isakit)
set(ISAKIT_DEV_TOOLS
  isakit-ast
  isakit-c
  isakit-import
  isakit-lean
  isakit-opt
  isakit-run
  isakit-spec
)
install(TARGETS ${ISAKIT_DEV_TOOLS} RUNTIME DESTINATION bin
        COMPONENT isakit-dev)

set(ISAKIT_DISTRIBUTION_COMPONENTS "isakit;isakit-resources" CACHE STRING
    "Components that install-distribution installs")

set(component_depends_isakit isakit)
set(component_depends_isakit-dev ${ISAKIT_DEV_TOOLS})
set(component_depends_isakit-resources isakit-resources)
foreach(component isakit isakit-dev isakit-resources)
  add_custom_target(install-${component}
    COMMAND ${CMAKE_COMMAND} --install ${ISAKIT_BINARY_DIR}
            --component ${component}
    DEPENDS ${component_depends_${component}}
    USES_TERMINAL)
  add_custom_target(install-${component}-stripped
    COMMAND ${CMAKE_COMMAND} --install ${ISAKIT_BINARY_DIR}
            --component ${component} --strip
    DEPENDS ${component_depends_${component}}
    USES_TERMINAL)
endforeach()

add_custom_target(install-distribution)
add_custom_target(install-distribution-stripped)
foreach(component ${ISAKIT_DISTRIBUTION_COMPONENTS})
  add_dependencies(install-distribution install-${component})
  add_dependencies(install-distribution-stripped install-${component}-stripped)
endforeach()
