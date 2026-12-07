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
    Source/TransportBar.h
    Source/TransportBar.cpp
    Source/Workspaces.h
    Source/Workspaces.cpp
    Source/MainWindow.h
    Source/MainWindow.cpp
    Source/MainComponent.h
    Source/MainComponent.cpp
    Source/EngineHost.h
    Source/EngineHost.cpp
    Source/SmokeTest.h
    Source/SmokeTest.cpp)

target_compile_definitions(AuroraDesktop PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:AuroraDesktop,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:AuroraDesktop,JUCE_VERSION>"
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    JUCE_MODAL_LOOPS_PERMITTED=0)

target_link_libraries(AuroraDesktop
    PRIVATE
        aurora::foundation
        aurora::project
        tracktion::tracktion_core
        tracktion::tracktion_graph
        tracktion::tracktion_engine
        juce::juce_audio_devices
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Tracktion Engine needs libatomic on Linux (cloud dev check only).
    target_link_libraries(AuroraDesktop PRIVATE atomic)
endif()

set_target_properties(AuroraDesktop PROPERTIES FOLDER "apps")
