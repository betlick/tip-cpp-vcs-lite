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
