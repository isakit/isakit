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
# Directory setup
#-------------------------------------------------------------------------------

set(ASLKIT_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(ASLKIT_BINARY_DIR ${CMAKE_CURRENT_BINARY_DIR})
set(ASLKIT_INCLUDE_DIR ${ASLKIT_SOURCE_DIR}/include)

include_directories(${ASLKIT_INCLUDE_DIR})

#-------------------------------------------------------------------------------
# Subdirectories
#-------------------------------------------------------------------------------

add_subdirectory(lib)
add_subdirectory(tools)
add_subdirectory(test)
