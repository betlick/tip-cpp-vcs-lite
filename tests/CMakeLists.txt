add_test(NAME cli_help COMMAND vcslite --help)
set_tests_properties(cli_help PROPERTIES
    PASS_REGULAR_EXPRESSION "vcslite checkout <id>"
)

add_test(NAME cli_invalid_command
    COMMAND "${CMAKE_COMMAND}"
        "-DVCSLITE_EXECUTABLE=$<TARGET_FILE:vcslite>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_invalid_command.cmake"
)
add_test(NAME cli_argument_matrix
    COMMAND "${CMAKE_COMMAND}"
        "-DVCSLITE_EXECUTABLE=$<TARGET_FILE:vcslite>"
        "-DVCSLITE_TEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/cli_argument_matrix"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_cli_arguments.cmake"
)
add_test(NAME repository_metadata_smoke
    COMMAND "${CMAKE_COMMAND}"
        "-DVCSLITE_EXECUTABLE=$<TARGET_FILE:vcslite>"
        "-DVCSLITE_TEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/repository_metadata_smoke"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_repository_metadata.cmake"
)

add_executable(file_store_checks check_file_store.cpp)
target_link_libraries(file_store_checks PRIVATE vcslite_core)
if(MSVC)
    target_compile_options(file_store_checks PRIVATE /W4 /utf-8 /permissive-)
else()
    target_compile_options(file_store_checks PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_test(NAME file_store_checks COMMAND file_store_checks)

add_test(NAME repository_smoke
    COMMAND "${CMAKE_COMMAND}"
        "-DVCSLITE_EXECUTABLE=$<TARGET_FILE:vcslite>"
        "-DVCSLITE_TEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/repository_smoke"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_repository_smoke.cmake"
)
add_test(NAME repository_files
    COMMAND "${CMAKE_COMMAND}"
        "-DVCSLITE_EXECUTABLE=$<TARGET_FILE:vcslite>"
        "-DVCSLITE_TEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/repository_files"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_repository_files.cmake"
)

add_executable(core_checks check_core.cpp)
target_link_libraries(core_checks PRIVATE vcslite_cli)
target_include_directories(core_checks PRIVATE "${PROJECT_SOURCE_DIR}/src")
if(MSVC)
    target_compile_options(core_checks PRIVATE /W4 /utf-8 /permissive-)
else()
    target_compile_options(core_checks PRIVATE -Wall -Wextra -Wpedantic)
endif()

foreach(scenario IN ITEMS json_strings json_errors state_errors metadata_errors history cli_output)
    add_test(NAME ${scenario} COMMAND core_checks ${scenario})
endforeach()
set_tests_properties(json_strings json_errors file_store_checks PROPERTIES LABELS "unit")
set_tests_properties(state_errors metadata_errors history cli_output
    cli_help cli_invalid_command cli_argument_matrix repository_smoke
    repository_metadata_smoke repository_files PROPERTIES LABELS "integration")
if(UNIX)
    add_test(NAME rollback COMMAND core_checks rollback)
    set_tests_properties(rollback PROPERTIES LABELS "acceptance" SKIP_REGULAR_EXPRESSION "SKIP:")
endif()
