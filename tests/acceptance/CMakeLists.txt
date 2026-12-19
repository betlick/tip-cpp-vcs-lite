# Exercise the installed executable in a directory separate from the build tree.
if(NOT IS_ABSOLUTE "${CMAKE_INSTALL_BINDIR}")
    add_test(NAME installed_cli
        COMMAND "${CMAKE_COMMAND}"
            "-DBUILD_DIR=${PROJECT_BINARY_DIR}"
            "-DCONFIG=$<CONFIG>"
            "-DBIN_DIR=${CMAKE_INSTALL_BINDIR}"
            "-DPROGRAM=$<TARGET_FILE_NAME:vcslite>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/installed_cli.cmake")
    set_tests_properties(installed_cli PROPERTIES LABELS "acceptance;install" TIMEOUT 90)
endif()

if(WIN32)
    find_program(POWERSHELL NAMES pwsh powershell REQUIRED)
    add_test(NAME windows_recovery
        COMMAND "${POWERSHELL}" -NoProfile -NonInteractive
            -File "${CMAKE_CURRENT_SOURCE_DIR}/../check_windows_acceptance.ps1"
            -Executable "$<TARGET_FILE:vcslite>" -SkipBenchmark)
    set_tests_properties(windows_recovery PROPERTIES LABELS "acceptance;windows" TIMEOUT 120)
endif()
