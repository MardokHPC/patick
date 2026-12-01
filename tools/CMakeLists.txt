# The host CLI: one binary, one platform TU, warnings fatal.
# The exe target cannot be called "patick": that name is the header-only interface library.

# Spawning a child is the one thing the CLI and the process test both need: it stays a library.
add_library(patick_process STATIC)
if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    target_sources(patick_process PRIVATE process_win.cpp)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(patick_process PRIVATE process_linux.cpp)
else()
    message(FATAL_ERROR "patick has no process layer for ${CMAKE_SYSTEM_NAME}")
endif()
target_include_directories(patick_process PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(patick_process PUBLIC patick::patick)
patick_warnings(patick_process)

if(PATICK_BUILD_TOOLS)
    add_executable(patick_cli main.cpp doctor.cpp environment.cpp run.cpp compare.cpp)
    set_target_properties(patick_cli PROPERTIES
        OUTPUT_NAME patick
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

    if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
        target_sources(patick_cli PRIVATE env_win.cpp)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_sources(patick_cli PRIVATE env_linux.cpp)
    else()
        message(FATAL_ERROR "patick has no environment collector for ${CMAKE_SYSTEM_NAME}")
    endif()

    target_link_libraries(patick_cli PRIVATE patick::patick patick_process)
    patick_warnings(patick_cli)

    if(WIN32)
        # RegOpenKeyExW / RegQueryValueExW for the active power plan GUID.
        target_link_libraries(patick_cli PRIVATE advapi32)
    endif()
endif()
