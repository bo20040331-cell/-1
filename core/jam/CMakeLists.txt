# aurora_jam is plain C++: the light instrument the hands play, and the players
# who listen and answer. No JUCE, no platform: it tests fast and can move anywhere.
add_library(aurora_jam STATIC
    include/aurora/jam/Harmony.h
    include/aurora/jam/Players.h
    include/aurora/jam/Synth.h
    include/aurora/jam/GuitarEar.h
    include/aurora/jam/TempoEar.h
    include/aurora/jam/LightInstrument.h
    include/aurora/jam/MidiTap.h
    include/aurora/jam/GuestLink.h
    include/aurora/jam/JamTape.h
    include/aurora/jam/StudioSound.h
    include/aurora/jam/Song.h
    include/aurora/jam/Conductor.h
    src/Harmony.cpp
    src/Players.cpp
    src/Synth.cpp
    src/GuitarEar.cpp
    src/TempoEar.cpp
    src/LightInstrument.cpp
    src/MidiTap.cpp
    src/GuestLink.cpp
    src/JamTape.cpp
    src/StudioSound.cpp
    src/Song.cpp
    src/Conductor.cpp)
add_library(aurora::jam ALIAS aurora_jam)
target_include_directories(aurora_jam PUBLIC include)
target_link_libraries(aurora_jam PUBLIC aurora::analysis)
target_compile_features(aurora_jam PUBLIC cxx_std_20)
aurora_set_warnings(aurora_jam)
set_target_properties(aurora_jam PROPERTIES FOLDER "core")
