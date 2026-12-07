include(Catch)

add_executable(aurora_tests
    core/BuildInfoTests.cpp
    commands/CommandBusTests.cpp
    project/ProjectSettingsTests.cpp
    project/ProjectFileTests.cpp)

target_link_libraries(aurora_tests PRIVATE
    aurora::foundation
    aurora::commands
    aurora::project
    Catch2::Catch2WithMain)

# Lets the test compare against the version CMake configured.
target_compile_definitions(aurora_tests PRIVATE
    AURORA_TEST_EXPECTED_VERSION="${PROJECT_VERSION}"
    AURORA_TEST_EXPECTED_TRACKTION="${AURORA_TRACKTION_TAG}")

aurora_set_warnings(aurora_tests)
set_target_properties(aurora_tests PROPERTIES FOLDER "tests")

catch_discover_tests(aurora_tests)
