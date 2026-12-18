# The resource directory of the build tree has the layout of share/isakit in
# an installation, so that the driver finds its resources in both.
set(ISAKIT_RESOURCE_DIR ${ISAKIT_BINARY_DIR}/share/isakit)

set(ISAKIT_ARM_RELEASE "2026-06" CACHE STRING
    "Release of the Arm specification in the resource directory")
set(ISAKIT_ARM_AST "" CACHE FILEPATH
    "Serialized AST of the Arm specification to install instead of running aslref")
set(ISAKIT_ARM_ENCODINGS "" CACHE FILEPATH
    "Encoding tree of the Arm specification to install instead of extracting it")
set(ISAKIT_HERDTOOLS7_DIR "${ISAKIT_SOURCE_DIR}/external/herdtools7" CACHE PATH
    "herdtools7 checkout with aslref and the extracted Arm specification")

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

file(GLOB_RECURSE lean_files RELATIVE ${ISAKIT_SOURCE_DIR}/lean
     CONFIGURE_DEPENDS ${ISAKIT_SOURCE_DIR}/lean/Isakit/*.lean)
foreach(file Isakit.lean lakefile.toml lake-manifest.json lean-toolchain
        ${lean_files})
  isakit_copy_resource(${ISAKIT_SOURCE_DIR}/lean/${file} lean/${file})
endforeach()

file(GLOB_RECURSE config_files RELATIVE ${ISAKIT_SOURCE_DIR}/spec
     CONFIGURE_DEPENDS ${ISAKIT_SOURCE_DIR}/spec/*.yaml)
foreach(file ${config_files})
  isakit_copy_resource(${ISAKIT_SOURCE_DIR}/spec/${file} configs/${file})
endforeach()

set(arm_ast spec/arm-${ISAKIT_ARM_RELEASE}.msgpack)
set(aslref ${ISAKIT_HERDTOOLS7_DIR}/_build/default/asllib/aslref.exe)
set(arm_asl ${ISAKIT_HERDTOOLS7_DIR}/herd/libdir/asl-pseudocode)
set(arm_files
  features.asl
  all_system_registers.asl
  all_instructions.asl
  shared_pseudocode.asl
  type-checking-implementations.asl
  pmu_event_types.asl
  trbmpam_el1.asl
)
if(ISAKIT_ARM_AST)
  isakit_copy_resource(${ISAKIT_ARM_AST} ${arm_ast})
elseif(EXISTS ${aslref} AND EXISTS ${arm_asl}/all_instructions.asl)
  list(TRANSFORM arm_files PREPEND ${arm_asl}/ OUTPUT_VARIABLE arm_paths)
  add_custom_command(OUTPUT ${ISAKIT_RESOURCE_DIR}/${arm_ast}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${ISAKIT_RESOURCE_DIR}/spec
    COMMAND ${aslref} --no-exec --version-eac1 --serialize-bin
            ${ISAKIT_RESOURCE_DIR}/${arm_ast} ${arm_files}
    WORKING_DIRECTORY ${arm_asl}
    DEPENDS ${aslref} ${arm_paths}
    COMMENT "Serializing the Arm specification")
  isakit_add_resource(${arm_ast})
else()
  message(STATUS "The Arm specification is not in the resource directory: "
                 "set ISAKIT_ARM_AST or run setup.sh")
endif()

set(arm_tree spec/arm-${ISAKIT_ARM_RELEASE}-encodings.json)
set(arm_xml ${arm_asl}/ISA_A64_xml_A_profile-${ISAKIT_ARM_RELEASE})
find_package(Python3 COMPONENTS Interpreter QUIET)
if(ISAKIT_ARM_ENCODINGS)
  isakit_copy_resource(${ISAKIT_ARM_ENCODINGS} ${arm_tree})
elseif(Python3_FOUND AND EXISTS ${arm_xml}/encodingindex.xml AND
       EXISTS ${arm_asl}/all_instructions.asl)
  file(GLOB arm_xml_files CONFIGURE_DEPENDS ${arm_xml}/*.xml)
  add_custom_command(OUTPUT ${ISAKIT_RESOURCE_DIR}/${arm_tree}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${ISAKIT_RESOURCE_DIR}/spec
    COMMAND ${Python3_EXECUTABLE} -I ${ISAKIT_SOURCE_DIR}/spec/arm/encodings.py
            ${arm_xml} ${ISAKIT_RESOURCE_DIR}/${arm_tree}
            --asl ${arm_asl}/all_instructions.asl
    DEPENDS ${ISAKIT_SOURCE_DIR}/spec/arm/encodings.py ${arm_xml_files}
            ${arm_asl}/all_instructions.asl
    COMMENT "Extracting the encoding tree of the Arm specification")
  isakit_add_resource(${arm_tree})
else()
  message(STATUS "The Arm encoding tree is not in the resource directory: "
                 "set ISAKIT_ARM_ENCODINGS or run setup.sh")
endif()

add_custom_target(isakit-resources ALL DEPENDS ${resources})

# Components of an installation. The driver and the resources form the
# distribution, and the developer tools are installed on request.
install(TARGETS isakit RUNTIME DESTINATION bin COMPONENT isakit)
set(ISAKIT_DEV_TOOLS
  isakit-ast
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
