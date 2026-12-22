# aurora_jam: the body of the live jam (docs/JAM.md). Plays drums on the beats a
# "brain" decides. Plain C++20: no JUCE, no Tracktion, no third-party code.
# Only the interface and a fake brain live here.

find_package(Threads REQUIRED)

add_library(aurora_jam STATIC
    include/aurora/jam/BeatSource.h
    include/aurora/jam/JamBody.h
    src/JamBody.cpp)
add_library(aurora::jam ALIAS aurora_jam)

target_include_directories(aurora_jam PUBLIC include)
target_compile_features(aurora_jam PUBLIC cxx_std_20)
target_link_libraries(aurora_jam PUBLIC Threads::Threads)
aurora_set_warnings(aurora_jam)
set_target_properties(aurora_jam PROPERTIES FOLDER "core")
