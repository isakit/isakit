##===- CMakeLists.txt - ASLKit cmake root ---------------------*- cmake -*-===//
##
## Configure the ASLKit build.
##
##===----------------------------------------------------------------------===//

cmake_minimum_required(VERSION 3.20.0)

project(aslkit LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17 CACHE STRING "C++ standard to conform to")
set(CMAKE_CXX_STANDARD_REQUIRED YES)
set(CMAKE_EXPORT_COMPILE_COMMANDS 1)

if (MSVC)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /EHs-c- /GR-")
else()
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fno-exceptions -fno-rtti")
endif()

#-------------------------------------------------------------------------------
# MLIR/LLVM Configuration
#-------------------------------------------------------------------------------

find_package(MLIR REQUIRED CONFIG)

message(STATUS "Using MLIRConfig.cmake in: ${MLIR_DIR}")
message(STATUS "Using LLVMConfig.cmake in: ${LLVM_DIR}")

set(LLVM_RUNTIME_OUTPUT_INTDIR ${CMAKE_BINARY_DIR}/bin)
set(LLVM_LIBRARY_OUTPUT_INTDIR ${CMAKE_BINARY_DIR}/lib)

list(APPEND CMAKE_MODULE_PATH "${MLIR_CMAKE_DIR}")
list(APPEND CMAKE_MODULE_PATH "${LLVM_CMAKE_DIR}")

include(TableGen)
include(AddLLVM)
include(AddMLIR)
include(HandleLLVMOptions)

#-------------------------------------------------------------------------------
# Directory setup
#-------------------------------------------------------------------------------

set(ASLKIT_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(ASLKIT_BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR})
set(ASLKIT_INCLUDE_DIR ${ASLKIT_SOURCE_DIR}/include)
set(ASLKIT_MAIN_INCLUDE_DIR ${ASLKIT_SOURCE_DIR}/include)

include_directories(${ASLKIT_INCLUDE_DIR})
include_directories(${ASLKIT_BINARY_DIR}/include)
include_directories(${LLVM_INCLUDE_DIRS})
include_directories(${MLIR_INCLUDE_DIRS})

#-------------------------------------------------------------------------------
# Subdirectories
#-------------------------------------------------------------------------------

add_subdirectory(include/aslkit)
add_subdirectory(lib)
add_subdirectory(tools)
add_subdirectory(test)
