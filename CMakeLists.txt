cmake_minimum_required(VERSION 3.22...4.5)

set(BREAKING_WALLS_VERSION 0.6.420)
project(BreakingWalls VERSION ${BREAKING_WALLS_VERSION} LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not supported. Configure with cmake -B <build-directory>.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BREAKING_WALLS_WARNINGS_AS_ERRORS "Treat application compiler warnings as errors" OFF)
option(BREAKING_WALLS_SANITIZE "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(BREAKING_WALLS_THREAD_SANITIZE "Enable ThreadSanitizer" OFF)
option(BREAKING_WALLS_COVERAGE "Enable GCC code coverage instrumentation" OFF)

if(BREAKING_WALLS_SANITIZE AND BREAKING_WALLS_THREAD_SANITIZE)
    message(FATAL_ERROR "AddressSanitizer and ThreadSanitizer cannot be enabled together.")
endif()
if(BREAKING_WALLS_COVERAGE AND (BREAKING_WALLS_SANITIZE OR BREAKING_WALLS_THREAD_SANITIZE))
    message(FATAL_ERROR "Coverage and sanitizers must use separate builds.")
endif()
if(BREAKING_WALLS_SANITIZE OR BREAKING_WALLS_THREAD_SANITIZE OR BREAKING_WALLS_COVERAGE)
    if(EMSCRIPTEN OR NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
        message(FATAL_ERROR "Instrumentation requires a native GCC or Clang build.")
    endif()
    if(BREAKING_WALLS_COVERAGE AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        message(FATAL_ERROR "Coverage instrumentation requires GCC.")
    endif()
endif()

# Emscripten: Enable atomics and bulk-memory for shared memory support
if(EMSCRIPTEN)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -matomics -mbulk-memory")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -matomics -mbulk-memory")
endif()

set(BREAKING_WALLS_APP_NAME "Breaking_Walls_App")

add_subdirectory(Extlibs/bvhv2)
add_subdirectory(Voxels)

include(CTest)
if(BUILD_TESTING AND NOT EMSCRIPTEN)
    add_subdirectory(tests)
endif()
