# The host CLI: one binary, one platform TU, warnings fatal. Not installed in M3.
# The exe target cannot be called "patick": that name is the header-only interface library.
add_executable(patick_cli main.cpp doctor.cpp)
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

target_link_libraries(patick_cli PRIVATE patick::patick)
patick_warnings(patick_cli)

if(WIN32)
    # RegOpenKeyExW / RegQueryValueExW for the active power plan GUID.
    target_link_libraries(patick_cli PRIVATE advapi32)
endif()
