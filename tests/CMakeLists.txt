include(Catch)

add_executable(aurora_tests
    core/BuildInfoTests.cpp
    core/LaunchOptionsTests.cpp
    commands/CommandBusTests.cpp
    project/ProjectSettingsTests.cpp
    project/ProjectFileTests.cpp
    project/AutosaveTests.cpp
    agent/AgentTests.cpp
    agent/IntentParserTests.cpp
    agent/McpServerTests.cpp
    agent/LlmPromptTests.cpp
    agent/AdapterAgentTests.cpp
    agent/BandRosterTests.cpp
    agent/BrainTalkTests.cpp
    agent/CloudModelTests.cpp
    agent/HelpKnowledgeTests.cpp
    agent/OperationLogTests.cpp
    agent/PartWorkTests.cpp
    agent/SmallTalkTests.cpp
    agent/WebLookupTests.cpp
    agent/StayConnectedTests.cpp
    analysis/TestSignals.h
    analysis/TempoDetectorTests.cpp
    analysis/KeyDetectorTests.cpp
    analysis/ClipAnalysisStoreTests.cpp)
target_sources(aurora_tests PRIVATE body/BodyLinkTests.cpp body/DrummerTests.cpp)
target_link_libraries(aurora_tests PRIVATE aurora::body)
target_sources(aurora_tests PRIVATE hand/HandGesturesTests.cpp)
target_link_libraries(aurora_tests PRIVATE aurora::hand)
target_sources(aurora_tests PRIVATE jam/JamTests.cpp jam/MidiTapTests.cpp jam/JamTapeTests.cpp jam/StudioSoundTests.cpp jam/SongTests.cpp jam/GuitarTests.cpp jam/TempoTests.cpp)
target_link_libraries(aurora_tests PRIVATE aurora::jam)
target_sources(aurora_tests PRIVATE notebook/NotebookTests.cpp)
target_link_libraries(aurora_tests PRIVATE aurora::notebook)
target_sources(aurora_tests PRIVATE voice/SpeechTests.cpp)
target_link_libraries(aurora_tests PRIVATE aurora::voice)
target_sources(aurora_tests PRIVATE theory/TheoryTests.cpp theory/AudioHarmonyTests.cpp theory/SongChordsTests.cpp analysis/ListenTests.cpp)

target_link_libraries(aurora_tests PRIVATE
    aurora::foundation
    aurora::commands
    aurora::project
    aurora::agent
    aurora::mcp_bridge
    aurora::analysis
    aurora::theory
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
    # A real VST3 for the plug-in hosting tests (M4d).
    add_subdirectory(plugins/TestGain)

    add_executable(aurora_engine_tests
        engine/EngineTestMain.cpp
        engine/EngineTestHost.h
        engine/EditSessionTests.cpp
        engine/ExportAndVolumeTests.cpp
        engine/RecordingTests.cpp
        engine/SoundClockTests.cpp
        engine/TrackTests.cpp
        engine/ClipEditTests.cpp
        engine/MidiTests.cpp
        engine/AgentDawToolsTests.cpp
        engine/McpEndToEndTests.cpp
        engine/CloudModelClientTests.cpp
        engine/CloudUsageLedgerTests.cpp
        body/BodyServerTests.cpp
        engine/LocalModelDownloadTests.cpp
        engine/MixerTests.cpp
        engine/EffectTests.cpp
        engine/AutomationTests.cpp
        engine/PluginEffectTests.cpp
        engine/BusTests.cpp
        engine/AudioDecodingTests.cpp
        engine/ThemeTests.cpp
        engine/ParticleOrbTests.cpp
        engine/PlanetTests.cpp
        engine/BrainTests.cpp
        ../apps/desktop/Source/BrainCaller.cpp
        ../apps/desktop/Source/ChildProgram.cpp
        ../apps/desktop/Source/AgentPlanets.cpp
        ../apps/desktop/Source/PlanetList.cpp
        ../apps/desktop/Source/HomeScreen.cpp
        ../apps/desktop/Source/LightView.cpp
        ../apps/desktop/Source/MidiBandOutput.cpp
        ../apps/desktop/Source/ParticleOrb.cpp
        engine/EngineTestUtils.h)

    # Own main(): JUCE and the engine must outlive the tests (EngineTestMain.cpp).
    target_link_libraries(aurora_engine_tests PRIVATE
        aurora::engine
        aurora::agent_daw
        aurora::body_server
        aurora::mcp_bridge
        aurora::analysis
        aurora::jam
        Catch2::Catch2)

    add_dependencies(aurora_engine_tests aurora_test_gain_VST3)
    target_compile_definitions(aurora_engine_tests PRIVATE
        AURORA_TEST_PLUGIN="$<GENEX_EVAL:$<TARGET_PROPERTY:aurora_test_gain_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")

    aurora_set_warnings(aurora_engine_tests)
    set_target_properties(aurora_engine_tests PROPERTIES FOLDER "tests")

    # M6d: local language model tests, with the vocabulary-only Qwen2 file from llama.cpp.
    if(TARGET aurora_agent_llm)
        target_sources(aurora_engine_tests PRIVATE engine/LocalLlmTests.cpp)
        target_link_libraries(aurora_engine_tests PRIVATE aurora::agent_llm)
        target_compile_definitions(aurora_engine_tests PRIVATE
            AURORA_TEST_LLAMA_VOCAB="${llama_cpp_SOURCE_DIR}/models/ggml-vocab-qwen2.gguf")
    endif()

    catch_discover_tests(aurora_engine_tests)
endif()
