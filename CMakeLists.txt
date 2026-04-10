cmake_minimum_required(VERSION 3.20.0)

project(slkit LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17 CACHE STRING "C++ standard to conform to")
set(CMAKE_CXX_STANDARD_REQUIRED YES)
set(CMAKE_EXPORT_COMPILE_COMMANDS 1)

if (MSVC)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /EHs-c- /GR-")
else()
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fno-exceptions -fno-rtti")
endif()

# MLIR/LLVM Configuration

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

# CIRCT Configuration

find_package(CIRCT REQUIRED CONFIG)

message(STATUS "Using CIRCTConfig.cmake in: ${CIRCT_DIR}")

list(APPEND CMAKE_MODULE_PATH "${CIRCT_CMAKE_DIR}")

include(AddCIRCT)

# Directory setup

set(SLKIT_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(SLKIT_BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR})
set(SLKIT_INCLUDE_DIR ${SLKIT_SOURCE_DIR}/include)
set(SLKIT_MAIN_INCLUDE_DIR ${SLKIT_SOURCE_DIR}/include)

include_directories(${SLKIT_INCLUDE_DIR})
include_directories(${SLKIT_BINARY_DIR}/include)
include_directories(${LLVM_INCLUDE_DIRS})
include_directories(${MLIR_INCLUDE_DIRS})
include_directories(${CIRCT_INCLUDE_DIRS})

# Subdirectories

add_subdirectory(include/slkit)
add_subdirectory(lib)
add_subdirectory(tools)
add_subdirectory(test)
