if(NOT DEFINED VCSLITE_EXECUTABLE OR NOT DEFINED VCSLITE_TEST_DIRECTORY)
    message(FATAL_ERROR "Executable and test directory must be provided")
endif()

file(REMOVE_RECURSE "${VCSLITE_TEST_DIRECTORY}")
file(MAKE_DIRECTORY "${VCSLITE_TEST_DIRECTORY}")

function(check_case name expected_code stdout_pattern stderr_pattern)
    execute_process(
        COMMAND "${VCSLITE_EXECUTABLE}" ${ARGN}
        WORKING_DIRECTORY "${VCSLITE_TEST_DIRECTORY}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors
    )

    if(NOT "${result}" STREQUAL "${expected_code}")
        message(FATAL_ERROR "${name}: expected exit ${expected_code}, got ${result}; stderr: ${errors}")
    endif()
    if(stdout_pattern)
        if(NOT output MATCHES "${stdout_pattern}")
            message(FATAL_ERROR "${name}: unexpected stdout: ${output}")
        endif()
    elseif(NOT output STREQUAL "")
        message(FATAL_ERROR "${name}: expected empty stdout, got: ${output}")
    endif()
    if(stderr_pattern)
        if(NOT errors MATCHES "${stderr_pattern}")
            message(FATAL_ERROR "${name}: unexpected stderr: ${errors}")
        endif()
    elseif(NOT errors STREQUAL "")
        message(FATAL_ERROR "${name}: expected empty stderr, got: ${errors}")
    endif()

    file(GLOB contents RELATIVE "${VCSLITE_TEST_DIRECTORY}"
        "${VCSLITE_TEST_DIRECTORY}/*" "${VCSLITE_TEST_DIRECTORY}/.*")
    if(contents)
        message(FATAL_ERROR "${name}: the skeleton changed the working directory: ${contents}")
    endif()
endfunction()

check_case(no_arguments 0 "vcslite init" "")
check_case(help 0 "vcslite checkout <id>" "" --help)
check_case(help_extra 2 "" "Expected: vcslite --help" --help extra)
check_case(unknown 2 "" "Unknown command" unknown-command)
check_case(init_extra 2 "" "Expected: vcslite init" init extra)
check_case(log_extra 2 "" "Expected: vcslite log" log extra)
check_case(status_extra 2 "" "Expected: vcslite status" status extra)
check_case(commit_missing_message 2 "" "Expected: vcslite commit" commit -m)
check_case(commit_wrong_flag 2 "" "Expected: vcslite commit" commit --message first)
check_case(commit_blank_message 2 "" "non-empty message" commit -m "   ")
check_case(checkout_missing_id 2 "" "Expected: vcslite checkout" checkout)
check_case(checkout_flag_as_id 2 "" "Expected: vcslite checkout" checkout --force)
check_case(checkout_unknown_flag 2 "" "Expected: vcslite checkout" checkout 000001 --unexpected)

