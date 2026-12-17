set(vcs_script "${LLVM_CMAKE_DIR}/GenerateVersionFromVCS.cmake")
set(vcs_header "${ISAKIT_BINARY_DIR}/include/isakit/Support/VCSRevision.h")
find_first_existing_vc_file("${ISAKIT_SOURCE_DIR}" isakit_vc)

# The header is regenerated whenever the revision of the checkout changes.
add_custom_command(OUTPUT "${vcs_header}"
  DEPENDS "${isakit_vc}" "${vcs_script}"
  COMMAND ${CMAKE_COMMAND} "-DNAMES=ISAKIT"
                           "-DISAKIT_SOURCE_DIR=${ISAKIT_SOURCE_DIR}"
                           "-DHEADER_FILE=${vcs_header}"
                           -P "${vcs_script}")
add_custom_target(isakit-vcs-revision DEPENDS "${vcs_header}")

add_llvm_library(IsakitSupport
  Version.cpp

  DEPENDS
  isakit-vcs-revision

  LINK_COMPONENTS
  Support

  LINK_LIBS
  CIRCTSupport
)
