# The CLI cases: the exit code and the document are checked together, so a broken binary cannot
# pass by exiting 3. Every mode reads stdout for the needle, except usage, which is text on stderr.
# A JSON field is named with NEEDLE_KEY/NEEDLE_VALUE ("key":"value"), so no quote crosses -D.
#
# Usage: cmake -DEXE=<patick> -DEXPECT=doctor -P tests/run_expect.cmake
#        cmake -DEXE=<patick> -DEXPECT=compare -DBASELINE=<file> -DCURRENT=<file> \
#              -DEXIT=<n> -DNEEDLE_KEY=<key> -DNEEDLE_VALUE=<value> -P tests/run_expect.cmake
#        cmake -DEXE=<patick> -DEXPECT=usage -DARGS=<list> -DEXIT=<n> [-DNEEDLE=<text>] \
#              -P tests/run_expect.cmake
#        cmake -DEXE=<patick> -DEXPECT=run -DBENCH=<file> -P tests/run_expect.cmake

if(NOT DEFINED EXE)
    message(FATAL_ERROR "EXE is required")
endif()
if(NOT DEFINED EXPECT)
    set(EXPECT doctor)
endif()

set(NEEDLE_JSON "")
if(DEFINED NEEDLE_KEY AND DEFINED NEEDLE_VALUE)
    set(NEEDLE_JSON "\"${NEEDLE_KEY}\":\"${NEEDLE_VALUE}\"")
endif()

if(EXPECT STREQUAL "doctor")
    execute_process(
        COMMAND "${EXE}" doctor --json
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    # 0 is trusted and 2 is a refusal: a machine the doctor cannot certify is not a bug here.
    if(NOT code EQUAL 0 AND NOT code EQUAL 2)
        message(FATAL_ERROR "doctor --json exited ${code}, expected 0 or 2\n${err}")
    endif()

    # Bracket arguments: the fragments are literal JSON, so no quoting rules apply to them.
    string(FIND "${out}" [["schema":"patick/1"]] position)
    if(position EQUAL -1)
        message(FATAL_ERROR "doctor --json stdout has no schema\n${out}")
    endif()

    string(FIND "${out}" [["kind":"doctor"]] position)
    if(position EQUAL -1)
        message(FATAL_ERROR "doctor --json stdout has no doctor kind\n${out}")
    endif()

    string(FIND "${out}" [["checks":[{"name":"clock"]] position)
    if(position EQUAL -1)
        message(FATAL_ERROR "doctor --json stdout does not start its checks with clock\n${out}")
    endif()

    string(FIND "${out}" [["trusted":]] position)
    if(position EQUAL -1)
        message(FATAL_ERROR "doctor --json stdout has no trusted field\n${out}")
    endif()

    string(FIND "${out}" [["next_action":]] position)
    if(position EQUAL -1)
        message(FATAL_ERROR "doctor --json stdout has no next_action field\n${out}")
    endif()
elseif(EXPECT STREQUAL "compare")
    if(NOT DEFINED BASELINE OR NOT DEFINED CURRENT OR NOT DEFINED EXIT)
        message(FATAL_ERROR "compare needs BASELINE, CURRENT and EXIT")
    endif()
    execute_process(
        COMMAND "${EXE}" compare --json --baseline "${BASELINE}" --current "${CURRENT}"
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    if(NOT code EQUAL EXIT)
        message(FATAL_ERROR "compare exited ${code}, expected ${EXIT}\n${out}${err}")
    endif()
    if(NOT NEEDLE_JSON STREQUAL "")
        string(FIND "${out}" "${NEEDLE_JSON}" position)
        if(position EQUAL -1)
            message(FATAL_ERROR "compare stdout has no ${NEEDLE_JSON}\n${out}")
        endif()
    endif()
elseif(EXPECT STREQUAL "usage")
    if(NOT DEFINED EXIT)
        message(FATAL_ERROR "usage needs EXIT")
    endif()
    execute_process(
        COMMAND "${EXE}" ${ARGS}
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    if(NOT code EQUAL EXIT)
        message(FATAL_ERROR "'${EXE} ${ARGS}' exited ${code}, expected ${EXIT}\n${out}${err}")
    endif()
    if(DEFINED NEEDLE)
        # The usage line belongs on stderr, so the needle is searched in both streams.
        string(FIND "${out}${err}" "${NEEDLE}" position)
        if(position EQUAL -1)
            message(FATAL_ERROR "'${EXE} ${ARGS}' says nothing about '${NEEDLE}'\n${out}${err}")
        endif()
    endif()
elseif(EXPECT STREQUAL "run")
    if(NOT DEFINED BENCH)
        message(FATAL_ERROR "run needs BENCH")
    endif()
    execute_process(
        COMMAND "${EXE}" run --json --label smoke -- "${BENCH}" ok
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    # 0 is a pass and 2 is the machine refusing: both are the honest answer on a shared runner.
    if(NOT code EQUAL 0 AND NOT code EQUAL 2)
        message(FATAL_ERROR "run exited ${code}, expected 0 or 2\n${out}${err}")
    endif()
    string(FIND "${out}" [["kind":"verdict"]] position)
    if(position EQUAL -1)
        message(FATAL_ERROR "run --json stdout has no verdict kind\n${out}")
    endif()
    string(FIND "${out}" [["measurement":{"schema":"patick/1"]] position)
    if(position EQUAL -1)
        message(FATAL_ERROR "run --json stdout carries no measurement\n${out}")
    endif()
    # The document has to agree with the exit code, or the gate is green on a lie.
    if(code EQUAL 2)
        string(FIND "${out}" [["verdict":"suspect"]] position)
    else()
        string(FIND "${out}" [["verdict":"baseline"]] position)
    endif()
    if(position EQUAL -1)
        message(FATAL_ERROR "run exited ${code} and its document says otherwise\n${out}")
    endif()
    string(FIND "${err}" "median" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "run says nothing on stderr\n${err}")
    endif()
elseif(EXPECT STREQUAL "run-default-label")
    if(NOT DEFINED BENCH)
        message(FATAL_ERROR "run-default-label needs BENCH")
    endif()
    # The command a refusal prints: no label, so the benchmark's own name has to become one.
    execute_process(
        COMMAND "${EXE}" run --json -- "${BENCH}" ok
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    if(NOT code EQUAL 0 AND NOT code EQUAL 2)
        message(FATAL_ERROR "run without --label exited ${code}, expected 0 or 2\n${out}${err}")
    endif()
    get_filename_component(bench_name "${BENCH}" NAME)
    string(FIND "${out}" "\"label\":\"${bench_name}\"" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "run without --label did not name the benchmark '${bench_name}'\n${out}")
    endif()
elseif(EXPECT STREQUAL "run-bad-child")
    if(NOT DEFINED BENCH)
        message(FATAL_ERROR "run-bad-child needs BENCH")
    endif()
    # A child that claims protocol_ok over one sample: the supervisor has to read the numbers.
    execute_process(
        COMMAND "${EXE}" run --json -- "${BENCH}" onesample
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    if(NOT code EQUAL 3)
        message(FATAL_ERROR "run on a one-sample child exited ${code}, expected 3\n${out}${err}")
    endif()
    string(FIND "${out}" [["error_code":"PROTOCOL_VIOLATION"]] position)
    if(position EQUAL -1)
        message(FATAL_ERROR "run on a one-sample child is not a protocol violation\n${out}")
    endif()
    string(FIND "${err}" "min_samples" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "the refusal does not name the field that broke\n${err}")
    endif()
else()
    message(FATAL_ERROR "unknown EXPECT '${EXPECT}'")
endif()
