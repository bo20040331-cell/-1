# aurora_engine: everything that talks to Tracktion Engine.
# EngineHost owns the one tracktion::Engine; EditSession wraps the Edit of the
# open project; the commands here change the Edit through the CommandBus.
# Built only with AURORA_BUILD_APP because it needs JUCE and Tracktion.
#
# JUCE and Tracktion modules are compiled once, inside this library, and
# their include paths and definitions are passed on to whoever links it
# (the pattern from JUCE's docs/CMake API.md, "shared code" static library).
# The desktop app and the engine tests link aurora::engine only, never the
# JUCE modules directly, so no module is compiled twice.

add_library(aurora_engine STATIC
    include/aurora/engine/EngineHost.h
    include/aurora/engine/AudioFileDecoding.h
    include/aurora/engine/EditSession.h
    include/aurora/engine/AudioClipCommands.h
    include/aurora/engine/MixerCommands.h
    include/aurora/engine/EffectCommands.h
    include/aurora/engine/AutomationCommands.h
    include/aurora/engine/MidiCommands.h
    include/aurora/engine/MidiFileIO.h
    include/aurora/engine/TrackCommands.h
    include/aurora/engine/testing/HostedAudio.h
    src/EngineHostImpl.h
    src/SafeFileReplace.h
    src/EngineHost.cpp
    src/EditSession.cpp
    src/AudioClipCommands.cpp
    src/MixerCommands.cpp
    src/EffectCommands.cpp
    src/AutomationCommands.cpp
    src/MidiCommands.cpp
    src/MidiFileIO.cpp
    src/TrackCommands.cpp
    src/HostedAudio.cpp
    src/AudioFileDecoding.cpp)
add_library(aurora::engine ALIAS aurora_engine)

target_include_directories(aurora_engine
    PUBLIC include
    INTERFACE $<TARGET_PROPERTY:aurora_engine,INCLUDE_DIRECTORIES>)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(aurora_plugin_host_definition JUCE_PLUGINHOST_VST3=0)
else()
    set(aurora_plugin_host_definition JUCE_PLUGINHOST_VST3=1)
endif()

target_compile_definitions(aurora_engine
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        JUCE_MODAL_LOOPS_PERMITTED=0
        JUCE_STANDALONE_APPLICATION=1   # AURORA and the tests are standalone programs, not plugins
        ${aurora_plugin_host_definition} # M4d: VST3 is available on desktop platforms only
        JUCE_USE_MP3AUDIOFORMAT=1       # Decode MP3 with JUCE's built-in MP3 audio format
    INTERFACE
        $<TARGET_PROPERTY:aurora_engine,COMPILE_DEFINITIONS>)

target_link_libraries(aurora_engine
    PUBLIC
        aurora::commands
        aurora::project
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
    PRIVATE
        tracktion::tracktion_core
        tracktion::tracktion_graph
        tracktion::tracktion_engine
        juce::juce_audio_devices
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_gui_extra)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Tracktion Engine needs libatomic on Linux (cloud dev check only).
    target_link_libraries(aurora_engine PUBLIC atomic)
endif()

target_compile_features(aurora_engine PUBLIC cxx_std_20)
set_target_properties(aurora_engine PROPERTIES FOLDER "core")
