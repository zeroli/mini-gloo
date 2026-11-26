cmake_minimum_required(VERSION 3.16)
project(mini_gloo VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(MINI_GLOO_BUILD_TESTS "Build mini-gloo tests" ON)
option(MINI_GLOO_BUILD_EXAMPLES "Build mini-gloo examples" ON)
option(MINI_GLOO_BUILD_BENCHMARK "Build mini-gloo benchmark" ON)

find_package(Threads REQUIRED)

add_subdirectory(mini_gloo)

if(MINI_GLOO_BUILD_TESTS)
  enable_testing()
  add_subdirectory(test)
endif()

if(MINI_GLOO_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

if(MINI_GLOO_BUILD_BENCHMARK)
  add_subdirectory(benchmark)
endif()
