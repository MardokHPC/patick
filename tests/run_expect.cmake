# The CLI smoke test: doctor emits a patick/1 document and run is refused with 3.
# Usage: cmake -DEXE=<path to patick> [-DEXPECT=doctor] -P tests/run_expect.cmake

if(NOT DEFINED EXE)
    message(FATAL_ERROR "EXE is required")
endif()
if(NOT DEFINED EXPECT)
    set(EXPECT doctor)
endif()

if(NOT EXPECT STREQUAL "doctor")
    message(FATAL_ERROR "unknown EXPECT '${EXPECT}'")
endif()

execute_process(
    COMMAND "${EXE}" doctor --json
    RESULT_VARIABLE doctor_code
    OUTPUT_VARIABLE doctor_out
    ERROR_VARIABLE doctor_err
)
# 0 is trusted and 2 is a refusal: a machine the doctor cannot certify is not a bug here.
if(NOT doctor_code EQUAL 0 AND NOT doctor_code EQUAL 2)
    message(FATAL_ERROR "doctor --json exited ${doctor_code}, expected 0 or 2\n${doctor_err}")
endif()

# Bracket arguments: the fragments are literal JSON, so no quoting rules apply to them.
string(FIND "${doctor_out}" [["schema":"patick/1"]] position)
if(position EQUAL -1)
    message(FATAL_ERROR "doctor --json stdout has no schema\n${doctor_out}")
endif()

string(FIND "${doctor_out}" [["kind":"doctor"]] position)
if(position EQUAL -1)
    message(FATAL_ERROR "doctor --json stdout has no doctor kind\n${doctor_out}")
endif()

string(FIND "${doctor_out}" [["checks":[{"name":"clock"]] position)
if(position EQUAL -1)
    message(FATAL_ERROR "doctor --json stdout does not start its checks with clock\n${doctor_out}")
endif()

string(FIND "${doctor_out}" [["trusted":]] position)
if(position EQUAL -1)
    message(FATAL_ERROR "doctor --json stdout has no trusted field\n${doctor_out}")
endif()

string(FIND "${doctor_out}" [["next_action":]] position)
if(position EQUAL -1)
    message(FATAL_ERROR "doctor --json stdout has no next_action field\n${doctor_out}")
endif()

execute_process(
    COMMAND "${EXE}" run
    RESULT_VARIABLE run_code
    OUTPUT_VARIABLE run_out
    ERROR_VARIABLE run_err
)
if(NOT run_code EQUAL 3)
    message(FATAL_ERROR "run exited ${run_code}, expected 3\n${run_out}${run_err}")
endif()
