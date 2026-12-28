# aurora_voice: around the microphone and the loudspeaker when the user talks
# with Aurora. Plain C++20, no JUCE.
add_library(aurora_voice STATIC
    include/aurora/voice/Speech.h
    src/Speech.cpp)
add_library(aurora::voice ALIAS aurora_voice)
target_include_directories(aurora_voice PUBLIC include)
target_link_libraries(aurora_voice PUBLIC aurora::foundation)
target_compile_features(aurora_voice PUBLIC cxx_std_20)
aurora_set_warnings(aurora_voice)
set_target_properties(aurora_voice PROPERTIES FOLDER "core")
