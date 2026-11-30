# The clock benchmark writes docs/bench/clock-floor.json: a manual command, not a ctest entry.
add_executable(patick_bench_clock bench_clock.cpp)
target_link_libraries(patick_bench_clock PRIVATE patick::patick)
patick_warnings(patick_bench_clock)
if(WIN32)
    # RegOpenKeyExW / RegQueryValueExW for the power plan GUID.
    target_link_libraries(patick_bench_clock PRIVATE advapi32)
endif()
