# aurora_body is plain C++ (messages, beat clock, scheduler): it tests fast.
add_library(aurora_body STATIC
    include/aurora/body/BeatSource.h
    include/aurora/body/BodyLink.h
    include/aurora/body/LatencyMeasurement.h
    include/aurora/body/Drummer.h
    src/BodyLink.cpp
    src/Drummer.cpp)
add_library(aurora::body ALIAS aurora_body)
target_include_directories(aurora_body PUBLIC include)
target_compile_features(aurora_body PUBLIC cxx_std_20)
aurora_set_warnings(aurora_body)
set_target_properties(aurora_body PROPERTIES FOLDER "core")

# The local connection uses JUCE sockets. JUCE is compiled once, inside
# aurora_engine, so this links that and never a juce:: module itself.
if(AURORA_BUILD_APP)
    add_library(aurora_body_server STATIC
        include/aurora/body/BodyServer.h
        src/BodyServer.cpp)
    add_library(aurora::body_server ALIAS aurora_body_server)
    target_link_libraries(aurora_body_server PUBLIC aurora::body aurora::engine)
    aurora_set_warnings(aurora_body_server)
    set_target_properties(aurora_body_server PROPERTIES FOLDER "core")
endif()
