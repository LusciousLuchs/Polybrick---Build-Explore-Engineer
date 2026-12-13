cmake_minimum_required(VERSION 3.24)
project(PolyBrick VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(POLYBRICK_BUILD_TESTS "Build PolyBrick tests" ON)

# Foundry engine, as a git submodule.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/external/foundry/CMakeLists.txt)
  message(FATAL_ERROR "Foundry is missing. Run: git submodule update --init")
endif()
set(FOUNDRY_BUILD_TESTS OFF CACHE BOOL "Build Foundry's own tests" FORCE)
add_subdirectory(external/foundry)

# pb_core: the construction core (lattice, parts, assemblies...). Pure C++; it must not depend on world or survival code.
add_library(pb_core INTERFACE)
target_include_directories(pb_core INTERFACE src)
target_link_libraries(pb_core INTERFACE foundry_core)

if(POLYBRICK_BUILD_TESTS)
  enable_testing()
  add_executable(core_tests tests/core_tests.cpp)
  target_link_libraries(core_tests PRIVATE pb_core)
  add_test(NAME core_tests COMMAND core_tests)
endif()
