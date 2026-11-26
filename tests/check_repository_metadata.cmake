if(NOT DEFINED VCSLITE_EXECUTABLE OR NOT DEFINED VCSLITE_TEST_DIRECTORY)
    message(FATAL_ERROR "Executable and test directory must be provided")
endif()
file(REMOVE_RECURSE "${VCSLITE_TEST_DIRECTORY}")
file(MAKE_DIRECTORY "${VCSLITE_TEST_DIRECTORY}")

function(check expected_code expected_stdout expected_stderr)
    execute_process(
        COMMAND "${VCSLITE_EXECUTABLE}" ${ARGN}
        WORKING_DIRECTORY "${VCSLITE_TEST_DIRECTORY}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors
    )
    if(NOT "${result}" STREQUAL "${expected_code}" OR
       NOT output MATCHES "${expected_stdout}" OR
       NOT errors MATCHES "${expected_stderr}")
        message(FATAL_ERROR "${ARGN}: exit=${result}, stdout=${output}, stderr=${errors}")
    endif()
endfunction()

check(1 "" "Error:" log)
check(0 "Repository initialized" "" init)
file(READ "${VCSLITE_TEST_DIRECTORY}/.vcslite/state.json" state_before)
check(0 "Repository already exists" "" init)
file(READ "${VCSLITE_TEST_DIRECTORY}/.vcslite/state.json" state_after)
if(NOT state_before STREQUAL state_after OR
   NOT state_after MATCHES "\"head\":null" OR
   NOT state_after MATCHES "\"latest\":null")
    message(FATAL_ERROR "Repeated init changed the initial state")
endif()
check(0 "No commits yet" "" log)

