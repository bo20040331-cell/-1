# aurora_analysis: offline audio analysis (tempo / BPM and musical key) for
# the MVP's local "AI" features (M5). Plain C++20, no JUCE, no Tracktion, no
# third-party code: callers hand it mono samples, it hands back estimates.
# Never called from the audio thread (it allocates and can take seconds).

add_library(aurora_analysis STATIC
    include/aurora/analysis/AudioAnalysis.h
    include/aurora/analysis/ClipAnalysisStore.h
    include/aurora/analysis/Listen.h
    src/Spectrum.h
    src/Spectrum.cpp
    src/AudioAnalysis.cpp
    src/TempoDetector.cpp
    src/KeyDetector.cpp
    src/ClipAnalysisStore.cpp
    src/Listen.cpp)
add_library(aurora::analysis ALIAS aurora_analysis)

target_include_directories(aurora_analysis PUBLIC include)
target_compile_features(aurora_analysis PUBLIC cxx_std_20)
aurora_set_warnings(aurora_analysis)
set_target_properties(aurora_analysis PROPERTIES FOLDER "core")
