# AURORA desktop application (Windows first; macOS build check arrives in M0b).

# iPadOS (M7c): the same app, built for iPad only, landscape, full screen.
# CI build check only (nobody has run it on an iPad yet); the touch-first UI
# comes later. See docs/BUILD_IPADOS.md.
set(aurora_platform_options)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    list(APPEND aurora_platform_options
        TARGETED_DEVICE_FAMILY "2"
        IPAD_SCREEN_ORIENTATIONS UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
        REQUIRES_FULL_SCREEN TRUE
        STATUS_BAR_HIDDEN TRUE
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "AURORA records audio from the microphone or a connected audio interface."
        FILE_SHARING_ENABLED TRUE
        DOCUMENT_BROWSER_ENABLED TRUE)
endif()

juce_add_gui_app(AuroraDesktop
    PRODUCT_NAME "AURORA"
    COMPANY_NAME "AURORA Project"
    BUNDLE_ID    "org.aurora-daw.desktop"
    VERSION      ${PROJECT_VERSION}
    ${aurora_platform_options})

target_sources(AuroraDesktop PRIVATE
    Source/Main.cpp
    Source/AppController.h
    Source/AppController.cpp
    Source/Theme.h
    Source/Theme.cpp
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
    Source/AIStudioView.cpp
    Source/ClipAnalyser.h
    Source/ClipAnalyser.cpp
    Source/AudioSettingsDialog.h
    Source/AudioSettingsDialog.cpp
    Source/SmokeTest.h
    Source/SmokeTest.cpp)

# JUCE/Tracktion definitions (JUCE_WEB_BROWSER=0 etc.) come from aurora::engine,
# which also compiles the JUCE and Tracktion modules once for the whole app.
target_compile_definitions(AuroraDesktop PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:AuroraDesktop,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:AuroraDesktop,JUCE_VERSION>")

target_link_libraries(AuroraDesktop
    PRIVATE
        aurora::foundation
        aurora::project
        aurora::analysis
        aurora::engine
        aurora::agent_daw
    PUBLIC
        juce::juce_recommended_warning_flags)

set_target_properties(AuroraDesktop PROPERTIES FOLDER "apps")

# M6d: the AI assistant's local language model (llama.cpp), unless built without it.
if(TARGET aurora_agent_llm)
    target_link_libraries(AuroraDesktop PRIVATE aurora::agent_llm)
endif()

# M6c: aurora-mcp (the program AI apps start to reach AURORA over MCP) goes
# next to AURORA, where "Copy setup" in AI Studio expects it.
# Not on iPadOS: apps there cannot start other programs, so no AI app can
# start aurora-mcp (and the iOS build of it is an app bundle, not a file).
if(TARGET aurora_mcp)
    add_dependencies(AuroraDesktop aurora_mcp)
    add_custom_command(TARGET AuroraDesktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:aurora_mcp> $<TARGET_FILE_DIR:AuroraDesktop>
        VERBATIM)
endif()
