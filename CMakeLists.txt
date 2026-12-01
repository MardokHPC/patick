cmake_minimum_required(VERSION 3.24)

project(patick
    VERSION 0.1.0
    DESCRIPTION "Measure a C++20 function on the CPU and return a verdict, or refuse"
    HOMEPAGE_URL "https://github.com/MardokHPC/patick"
    LANGUAGES CXX
)

option(PATICK_BUILD_TESTS "Build the host test suite (fetches GoogleTest)" OFF)
option(PATICK_BUILD_TOOLS "Build the host command line tools" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# One generator expression per flag: a genex result is not split on spaces.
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

# Header-only: warnings stay off the INTERFACE target, they would leak into consumers.
add_library(patick INTERFACE)
add_library(patick::patick ALIAS patick)

include(GNUInstallDirs)

target_include_directories(patick INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_compile_features(patick INTERFACE cxx_std_20)

if(PATICK_BUILD_TOOLS OR PATICK_BUILD_TESTS)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tools/CMakeLists.txt)
        add_subdirectory(tools)
    endif()
    # The examples must not build inside a consumer's project that does add_subdirectory(patick).
    if(PROJECT_IS_TOP_LEVEL AND PATICK_BUILD_TOOLS AND
       EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/examples/CMakeLists.txt)
        add_subdirectory(examples)
    endif()
endif()

if(PATICK_BUILD_TESTS)
    include(CTest)
    enable_testing()

    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    # Pinned by hash as well as tag: a tag can be moved.
    FetchContent_Declare(googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
        URL_HASH SHA256=f179ec217f9b3b3f3c6e8b02d3e7eda997b49e4ce26d6b235c9053bec9c0bf9f
        DOWNLOAD_EXTRACT_TIMESTAMP OFF
    )
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    function(patick_add_test name)
        add_executable(${name} ${ARGN} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_main.cpp)
        target_link_libraries(${name} PRIVATE patick::patick GTest::gtest)
        patick_warnings(${name})
        add_test(NAME ${name} COMMAND ${name})
        # 77 is "this hardware cannot run the test", and ctest exits 0 on a skip.
        set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77)
    endfunction()

    patick_add_test(patick_test_clock tests/test_clock.cpp)
    patick_add_test(patick_test_protocol tests/test_protocol.cpp)
    patick_add_test(patick_test_stats tests/test_stats.cpp)
    patick_add_test(patick_test_scope tests/test_scope.cpp)
    patick_add_test(patick_test_json tests/test_json.cpp)
    patick_add_test(patick_test_fingerprint tests/test_fingerprint.cpp)
    patick_add_test(patick_test_report tests/test_report.cpp)
    patick_add_test(patick_test_verdict_report tests/test_verdict_report.cpp)
    patick_add_test(patick_test_evaluate tests/test_evaluate.cpp)
    target_include_directories(patick_test_evaluate PRIVATE ${CMAKE_SOURCE_DIR}/tools)
    patick_add_test(patick_test_verdict_rules tests/test_verdict_rules.cpp)
    target_include_directories(patick_test_verdict_rules PRIVATE ${CMAKE_SOURCE_DIR}/tools)
    patick_add_test(patick_test_cpuinfo tests/test_cpuinfo.cpp)
    target_include_directories(patick_test_cpuinfo PRIVATE ${CMAKE_SOURCE_DIR}/tools)

    # A real benchmark with the misbehaving modes the process test needs.
    add_executable(patick_bench_fixture tests/bench_fixture.cpp)
    target_link_libraries(patick_bench_fixture PRIVATE patick::patick)
    patick_warnings(patick_bench_fixture)

    patick_add_test(patick_test_process tests/test_process.cpp)
    target_link_libraries(patick_test_process PRIVATE patick_process)
    target_compile_definitions(patick_test_process PRIVATE
        PATICK_BENCH_FIXTURE="$<TARGET_FILE:patick_bench_fixture>")
    add_dependencies(patick_test_process patick_bench_fixture)

    # The CLI smoke test runs the binary, so it exists only when the tools are built.
    if(TARGET patick_cli)
        add_test(NAME patick_cli_doctor
            COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:patick_cli>
                -DEXPECT=doctor
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_expect.cmake)

        set(PATICK_FIXTURES ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures)

        function(patick_compare_case name current expected key value)
            add_test(NAME ${name}
                COMMAND ${CMAKE_COMMAND}
                    -DEXE=$<TARGET_FILE:patick_cli>
                    -DEXPECT=compare
                    -DBASELINE=${PATICK_FIXTURES}/baseline.json
                    -DCURRENT=${PATICK_FIXTURES}/${current}
                    -DEXIT=${expected}
                    -DNEEDLE_KEY=${key}
                    -DNEEDLE_VALUE=${value}
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_expect.cmake)
        endfunction()

        patick_compare_case(patick_cli_compare_pass current_pass.json 0 verdict pass)
        patick_compare_case(patick_cli_compare_regression current_regression.json 1 verdict regression)
        patick_compare_case(patick_cli_compare_fingerprint current_fingerprint.json 2 reason_code
            BASELINE_FINGERPRINT_MISMATCH)
        patick_compare_case(patick_cli_compare_spread current_spread.json 2 reason_code SPREAD_TOO_WIDE)
        patick_compare_case(patick_cli_compare_drift current_drift.json 2 reason_code TSC_DRIFT)
        patick_compare_case(patick_cli_compare_governor current_governor.json 2 reason_code
            GOVERNOR_NOT_PERFORMANCE)
        patick_compare_case(patick_cli_compare_noisy current_noisy.json 2 reason_code NOISY_NEIGHBOR)
        patick_compare_case(patick_cli_compare_no_clock current_no_clock.json 3 error_code
            PROTOCOL_VIOLATION)
        patick_compare_case(patick_cli_compare_short_runs current_short.json 3 error_code
            PROTOCOL_VIOLATION)
        patick_compare_case(patick_cli_compare_improvement_drifting improvement_drifting.json 2
            reason_code TSC_DRIFT)
        patick_compare_case(patick_cli_compare_broken broken.json 3 error_code
            BENCHMARK_OUTPUT_INVALID)
        patick_compare_case(patick_cli_compare_schema2 schema2.json 3 error_code
            BENCHMARK_OUTPUT_INVALID)

        add_test(NAME patick_cli_compare_missing
            COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:patick_cli>
                -DEXPECT=compare
                -DBASELINE=${PATICK_FIXTURES}/not_here.json
                -DCURRENT=${PATICK_FIXTURES}/current_pass.json
                -DEXIT=3
                -DNEEDLE_KEY=error_code
                -DNEEDLE_VALUE=BASELINE_UNREADABLE
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_expect.cmake)

        add_test(NAME patick_cli_usage_no_arguments
            COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:patick_cli>
                -DEXPECT=usage
                -DARGS=
                -DEXIT=3
                -DNEEDLE=usage:
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_expect.cmake)

        add_test(NAME patick_cli_usage_run_without_command
            COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:patick_cli>
                -DEXPECT=usage
                -DARGS=run
                -DEXIT=3
                -DNEEDLE=benchmark command
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_expect.cmake)

        add_test(NAME patick_cli_run_smoke
            COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:patick_cli>
                -DEXPECT=run
                -DBENCH=$<TARGET_FILE:patick_bench_fixture>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_expect.cmake)

        add_test(NAME patick_cli_run_default_label
            COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:patick_cli>
                -DEXPECT=run-default-label
                -DBENCH=$<TARGET_FILE:patick_bench_fixture>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_expect.cmake)

        add_test(NAME patick_cli_run_one_sample_child
            COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:patick_cli>
                -DEXPECT=run-bad-child
                -DBENCH=$<TARGET_FILE:patick_bench_fixture>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_expect.cmake)
    endif()
endif()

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
