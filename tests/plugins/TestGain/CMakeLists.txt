# AURORA Test Gain: a one-parameter VST3 effect, built only so the engine
# tests can scan and load a real plug-in file (M4d). Never shipped.
juce_add_plugin(aurora_test_gain
    COMPANY_NAME "AURORA"
    PRODUCT_NAME "AURORA Test Gain"
    PLUGIN_MANUFACTURER_CODE Auro
    PLUGIN_CODE Atgn
    FORMATS VST3
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_AUTO_MANIFEST TRUE)

target_sources(aurora_test_gain PRIVATE TestGainProcessor.cpp)
target_compile_definitions(aurora_test_gain PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(aurora_test_gain PRIVATE
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_recommended_config_flags)
set_target_properties(aurora_test_gain aurora_test_gain_VST3 PROPERTIES FOLDER "tests")
