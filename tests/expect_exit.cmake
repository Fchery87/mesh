# Runs a command, asserts its exit code, and optionally checks stderr.
# Arguments: -DEXE=<path> "-DARGS=a;b;c" -DEXPECT=<int> [-DNEEDLE=<substring>]
if(NOT DEFINED EXE OR NOT DEFINED EXPECT)
    message(FATAL_ERROR "expect_exit.cmake requires EXE and EXPECT")
endif()

if(DEFINED ARGS)
    set(command_args ${ARGS})
else()
    set(command_args)
endif()

execute_process(
    COMMAND "${EXE}" ${command_args}
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
    TIMEOUT 60
)

if(NOT result MATCHES "^[0-9]+$")
    message(FATAL_ERROR "process did not exit normally: ${result}\nstdout: ${output}\nstderr: ${error}")
endif()

if(NOT result EQUAL EXPECT)
    message(FATAL_ERROR
        "expected exit ${EXPECT}, got ${result}\nstdout: ${output}\nstderr: ${error}")
endif()

if(DEFINED NEEDLE AND NOT "${NEEDLE}" STREQUAL "" AND NOT error MATCHES "${NEEDLE}")
    message(FATAL_ERROR "stderr did not contain '${NEEDLE}'\nstderr: ${error}")
endif()

message(STATUS "exit ${result}; stderr matched '${NEEDLE}'")
