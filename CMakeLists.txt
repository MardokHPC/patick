cmake_minimum_required(VERSION 3.24)

project(patick
    VERSION 0.1.0
    DESCRIPTION "Measure a C++20 function on the CPU and return a verdict, or refuse"
    HOMEPAGE_URL "https://github.com/MardokHPC/patick"
    LANGUAGES CXX
)

# ---------------------------------------------------------------------------
# Options
#
# No _WITH_CUDA: this library is CPU-only by contract (§10 of the contract).
# ---------------------------------------------------------------------------
option(PATICK_BUILD_TESTS "Build the host test suite (fetches GoogleTest)" OFF)
option(PATICK_BUILD_TOOLS "Build the host command line tools" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# Warnings: fatal, CXX only, one generator expression per flag.
#
# `$<...:-Wall -Wextra>` would be a single malformed option with some
# generators: a genex result is not split on spaces.
# ---------------------------------------------------------------------------
function(patick_warnings target)
    target_compile_options(${target} PRIVATE
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>>:-Wall>
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>>:-Wextra>
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>>:-Wpedantic>
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>>:-Werror>
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:MSVC>>:/W4>
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:MSVC>>:/WX>
    )
endfunction()

# ---------------------------------------------------------------------------
# INTERFACE target (header-only)
#
#   add_subdirectory(patick) / FetchContent -> patick::patick
#   find_package(patick CONFIG)             -> patick::patick
#
# Warnings are not attached here: an INTERFACE requirement would impose this
# project's flags on every consumer.
# ---------------------------------------------------------------------------
add_library(patick INTERFACE)
add_library(patick::patick ALIAS patick)

# Before the target: the install interface must name the same directory the
# install below uses, or a multiarch includedir exports a path that does not
# exist.
include(GNUInstallDirs)

target_include_directories(patick INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_compile_features(patick INTERFACE cxx_std_20)

# ---------------------------------------------------------------------------
# Tools
#
# The `patick` CLI (doctor | run | compare) lands in M3 as tools/CMakeLists.txt.
# The option is declared now so the build shape does not change later.
# ---------------------------------------------------------------------------
if(PATICK_BUILD_TOOLS)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/CMakeLists.txt)
        add_subdirectory(tools)
    endif()
endif()

# ---------------------------------------------------------------------------
# Tests
#
# include(CTest) and enable_testing() are conditional: with tests off, a
# consumer that does `add_subdirectory(patick)` must not find a
# CTestTestfile.cmake for a library it did not ask to test.
# ---------------------------------------------------------------------------
if(PATICK_BUILD_TESTS)
    include(CTest)
    enable_testing()

    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    # Pinned by hash, not only by tag: a tag can be moved, and then somebody
    # else's commit decides whether this suite is green.
    FetchContent_Declare(googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
        URL_HASH SHA256=f179ec217f9b3b3f3c6e8b02d3e7eda997b49e4ce26d6b235c9053bec9c0bf9f
        DOWNLOAD_EXTRACT_TIMESTAMP OFF
    )
    # Keep `cmake --install` of patick clean and skip gmock (unused).
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    function(patick_add_test name)
        add_executable(${name} ${ARGN} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_main.cpp)
        target_link_libraries(${name} PRIVATE patick::patick GTest::gtest)
        patick_warnings(${name})
        add_test(NAME ${name} COMMAND ${name})
        # 77 means "this hardware cannot run the test". ctest reports it SKIPPED
        # and still exits 0, so a green job does not prove the path ran; what it
        # does prove is that a failing test never turns into a skip.
        set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77)
    endfunction()

    patick_add_test(patick_test_clock tests/test_clock.cpp)
endif()

# ---------------------------------------------------------------------------
# Install + export for find_package(patick CONFIG)
# ---------------------------------------------------------------------------
include(CMakePackageConfigHelpers)

install(DIRECTORY include/patick
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.hpp"
)

install(TARGETS patick EXPORT patickTargets)

install(EXPORT patickTargets
    FILE patickTargets.cmake
    NAMESPACE patick::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/patick
)

configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/patick-config.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/patick-config.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/patick
)

write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/patick-config-version.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/patick-config.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/patick-config-version.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/patick
)
