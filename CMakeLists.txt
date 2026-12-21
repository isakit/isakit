cmake_minimum_required(VERSION 3.20)
project(isakit VERSION 0.1.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17 CACHE STRING "C++ standard to conform to")
set(CMAKE_CXX_STANDARD_REQUIRED YES)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(MLIR REQUIRED CONFIG)
find_package(CIRCT REQUIRED CONFIG)

message(STATUS "Using MLIRConfig.cmake in: ${MLIR_DIR}")
message(STATUS "Using LLVMConfig.cmake in: ${LLVM_DIR}")
message(STATUS "Using CIRCTConfig.cmake in: ${CIRCT_DIR}")

set(LLVM_RUNTIME_OUTPUT_INTDIR ${CMAKE_BINARY_DIR}/bin)
set(LLVM_LIBRARY_OUTPUT_INTDIR ${CMAKE_BINARY_DIR}/lib)
set(MLIR_BINARY_DIR ${CMAKE_BINARY_DIR})
set(LLVM_LIT_ARGS "-sv" CACHE STRING "Default options for lit")
set(LLVM_EXTERNAL_LIT "${LLVM_TOOLS_BINARY_DIR}/llvm-lit" CACHE STRING "Path to llvm-lit")

list(APPEND CMAKE_MODULE_PATH "${MLIR_CMAKE_DIR}" "${LLVM_CMAKE_DIR}" "${CIRCT_CMAKE_DIR}")

# LLVM_DEFINITIONS is a space-separated string and is overwritten by
# HandleLLVMOptions, so it is applied first.
separate_arguments(LLVM_DEFINITIONS_LIST NATIVE_COMMAND ${LLVM_DEFINITIONS})
add_definitions(${LLVM_DEFINITIONS_LIST})

include(TableGen)
include(AddLLVM)
include(AddMLIR)
include(HandleLLVMOptions)

set(ISAKIT_SOURCE_DIR ${PROJECT_SOURCE_DIR})
set(ISAKIT_BINARY_DIR ${PROJECT_BINARY_DIR})

file(STRINGS ${ISAKIT_SOURCE_DIR}/lean/lean-toolchain ISAKIT_LEAN_TOOLCHAIN
     LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             ${ISAKIT_SOURCE_DIR}/lean/lean-toolchain)
configure_file(${ISAKIT_SOURCE_DIR}/include/isakit/Support/Config.h.cmake
               ${ISAKIT_BINARY_DIR}/include/isakit/Support/Config.h)

include_directories(${LLVM_INCLUDE_DIRS})
include_directories(${MLIR_INCLUDE_DIRS})
include_directories(${CIRCT_INCLUDE_DIRS})
include_directories(${ISAKIT_SOURCE_DIR}/include)
include_directories(${ISAKIT_BINARY_DIR}/include)
link_directories(${LLVM_BUILD_LIBRARY_DIR})

# The libraries are linked into the tools statically and are not installed.
set(LLVM_INSTALL_TOOLCHAIN_ONLY ON)

add_subdirectory(include/isakit)
add_subdirectory(lib)
add_subdirectory(tools)
# The tests use the specifications that dist generates.
add_subdirectory(dist)
add_subdirectory(test)
