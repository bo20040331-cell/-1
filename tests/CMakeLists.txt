include(Catch)

add_executable(aurora_tests
    core/BuildInfoTests.cpp
    commands/CommandBusTests.cpp
    project/ProjectSettingsTests.cpp
    project/ProjectFileTests.cpp
    project/AutosaveTests.cpp
    analysis/TestSignals.h
    analysis/TempoDetectorTests.cpp
    analysis/KeyDetectorTests.cpp)

target_link_libraries(aurora_tests PRIVATE
    aurora::foundation
    aurora::commands
    aurora::project
    aurora::analysis
    Catch2::Catch2WithMain)

# Lets the test compare against the version CMake configured.
target_compile_definitions(aurora_tests PRIVATE
    AURORA_TEST_EXPECTED_VERSION="${PROJECT_VERSION}"
    AURORA_TEST_EXPECTED_TRACKTION="${AURORA_TRACKTION_TAG}")

aurora_set_warnings(aurora_tests)
set_target_properties(aurora_tests PROPERTIES FOLDER "tests")

catch_discover_tests(aurora_tests)

# Engine tests need JUCE and Tracktion, so they only exist when the app is built.
if(AURORA_BUILD_APP)
    add_executable(aurora_engine_tests
        engine/EngineTestMain.cpp
        engine/EngineTestHost.h
        engine/EditSessionTests.cpp
        engine/ExportAndVolumeTests.cpp
        engine/RecordingTests.cpp
        engine/TrackTests.cpp
        engine/ClipEditTests.cpp
        engine/MidiTests.cpp
        engine/MixerTests.cpp
        engine/EffectTests.cpp
        engine/EngineTestUtils.h)

    # Own main(): JUCE and the engine must outlive the tests (EngineTestMain.cpp).
    target_link_libraries(aurora_engine_tests PRIVATE
        aurora::engine
        Catch2::Catch2)

    aurora_set_warnings(aurora_engine_tests)
    set_target_properties(aurora_engine_tests PROPERTIES FOLDER "tests")

    catch_discover_tests(aurora_engine_tests)
endif()
