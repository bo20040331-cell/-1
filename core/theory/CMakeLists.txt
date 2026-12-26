# aurora_theory: symbolic music theory (notes in beats, key-aware spelling,
# scale degrees, key detection from notes, clip validation, compact text).
# Plain C++20, no JUCE, no Tracktion, no network, no model. Not for the
# audio thread (it allocates).

add_library(aurora_theory STATIC
    include/aurora/theory/Theory.h
    include/aurora/theory/AudioHarmony.h
    include/aurora/theory/SongChords.h
    src/Theory.cpp
    src/AudioHarmony.cpp
    src/SongChords.cpp)
add_library(aurora::theory ALIAS aurora_theory)

target_include_directories(aurora_theory PUBLIC include)
target_compile_features(aurora_theory PUBLIC cxx_std_20)
target_link_libraries(aurora_theory PRIVATE nlohmann_json::nlohmann_json)
aurora_set_warnings(aurora_theory)
set_target_properties(aurora_theory PROPERTIES FOLDER "core")
