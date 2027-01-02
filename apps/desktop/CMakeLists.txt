# AURORA desktop application (Windows first; macOS build check arrives in M0b).

juce_add_gui_app(AuroraDesktop
    PRODUCT_NAME "AURORA"
    COMPANY_NAME "AURORA Project"
    BUNDLE_ID    "org.aurora-daw.desktop"
    VERSION      ${PROJECT_VERSION})

target_sources(AuroraDesktop PRIVATE
    Source/Main.cpp
    Source/AppController.h
    Source/AppController.cpp
    Source/Theme.h
    Source/Theme.cpp
    Source/ParticleOrb.h
    Source/ParticleOrb.cpp
    Source/BubbleHand.h
    Source/BubbleHand.cpp
    Source/HandControl.h
    Source/HandControl.cpp
    Source/LightView.h
    Source/LightView.cpp
    Source/NotebookView.cpp
    Source/NotebookView.h
    Source/BandCaller.h
    Source/BandCaller.cpp
    Source/BrainCaller.h
    Source/BrainCaller.cpp
    Source/VoiceChat.h
    Source/VoiceChat.cpp
    Source/ChildProgram.h
    Source/ChildProgram.cpp
    Source/MidiBandOutput.h
    Source/MidiBandOutput.cpp
    Source/AuroraPresence.h
    Source/PlanetList.h
    Source/PlanetList.cpp
    Source/AgentPlanets.h
    Source/AgentPlanets.cpp
    Source/HomeScreen.h
    Source/HomeScreen.cpp
    Source/AssistantPopup.h
    Source/AssistantPopup.cpp
    Source/TransportBar.h
    Source/TransportBar.cpp
    Source/Workspaces.h
    Source/Workspaces.cpp
    Source/ArrangeView.h
    Source/ArrangeView.cpp
    Source/PianoRollView.h
    Source/PianoRollView.cpp
    Source/MixView.h
    Source/MixView.cpp
    Source/AutomationLane.h
    Source/AutomationLane.cpp
    Source/AssistantPanel.h
    Source/AssistantPanel.cpp
    Source/MainWindow.h
    Source/MainWindow.cpp
    Source/MainComponent.h
    Source/MainComponent.cpp
    Source/AIStudioView.h
    Source/DrummerStrip.h
    Source/DrummerStrip.cpp
    Source/AIStudioView.cpp
    Source/ClipAnalyser.h
    Source/ClipAnalyser.cpp
    Source/AudioSettingsDialog.h
    Source/AudioSettingsDialog.cpp
    Source/SoundCheck.h
    Source/SoundCheck.cpp
    Source/SmokeTest.h
    Source/SmokeTest.cpp)

# JUCE/Tracktion definitions (JUCE_WEB_BROWSER=0 etc.) come from aurora::engine,
# which also compiles the JUCE and Tracktion modules once for the whole app.
# Which function is at which address, to read a crash dump by. Changes nothing in the program.
if(MSVC)
    target_link_options(AuroraDesktop PRIVATE "/MAP:${CMAKE_CURRENT_BINARY_DIR}/AURORA.map")
endif()

# Which source this is, for the record of operations. Taken when CMake configures;
# on CI it is the commit in the artifact's name.
execute_process(COMMAND git rev-parse --short=12 HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE AURORA_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
set_source_files_properties(Source/AppController.cpp PROPERTIES COMPILE_DEFINITIONS AURORA_COMMIT="${AURORA_COMMIT}")

target_compile_definitions(AuroraDesktop PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:AuroraDesktop,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:AuroraDesktop,JUCE_VERSION>")

target_link_libraries(AuroraDesktop
    PRIVATE
        aurora::foundation
        aurora::project
        aurora::analysis
        aurora::body_server
        aurora::hand
        aurora::jam
        aurora::notebook
        aurora::voice
        aurora::engine
        aurora::agent_daw
    PUBLIC
        juce::juce_recommended_warning_flags)

set_target_properties(AuroraDesktop PROPERTIES FOLDER "apps")

# Hand control with the camera: the two models are built in; the library that
# runs them goes next to AURORA, with the licences that travel with it.
if(TARGET aurora_hand_vision)
    juce_add_binary_data(aurora_hand_models SOURCES ${AURORA_PALM_MODEL} ${AURORA_HANDPOSE_MODEL})
    set_target_properties(aurora_hand_models PROPERTIES FOLDER "apps" POSITION_INDEPENDENT_CODE ON)
    target_sources(AuroraDesktop PRIVATE Source/HandCamera.h Source/HandCamera.cpp)
    target_link_libraries(AuroraDesktop PRIVATE aurora::hand_vision aurora_hand_models)
    target_compile_definitions(AuroraDesktop PRIVATE AURORA_HAND_VISION=1)
    add_custom_command(TARGET AuroraDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${AURORA_ORT_LIBRARY} $<TARGET_FILE_DIR:AuroraDesktop>
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:AuroraDesktop>/licenses
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${AURORA_ORT_DIR}/LICENSE $<TARGET_FILE_DIR:AuroraDesktop>/licenses/onnxruntime-LICENSE.txt
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${AURORA_ORT_DIR}/ThirdPartyNotices.txt $<TARGET_FILE_DIR:AuroraDesktop>/licenses/onnxruntime-ThirdPartyNotices.txt
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PROJECT_SOURCE_DIR}/docs/licenses/hand-models-Apache-2.0.txt $<TARGET_FILE_DIR:AuroraDesktop>/licenses/hand-models-Apache-2.0.txt
        VERBATIM)
endif()

# M6d: the AI assistant's local language model (llama.cpp), unless built without it.
if(TARGET aurora_agent_llm)
    target_link_libraries(AuroraDesktop PRIVATE aurora::agent_llm)
endif()

# M6c: aurora-mcp (the program AI apps start to reach AURORA over MCP) goes
# next to AURORA, where "Copy setup" in AI Studio expects it.
add_dependencies(AuroraDesktop aurora_mcp)
add_custom_command(TARGET AuroraDesktop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:aurora_mcp> $<TARGET_FILE_DIR:AuroraDesktop>
    VERBATIM)
