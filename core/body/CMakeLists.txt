add_library(aurora_body STATIC
    include/aurora/body/BodyLink.h
    include/aurora/body/LatencyMeasurement.h
    src/BodyLink.cpp)
if(AURORA_BUILD_APP)
    target_sources(aurora_body PRIVATE
        include/aurora/body/BodyServer.h
        src/BodyServer.cpp)
    target_link_libraries(aurora_body PUBLIC juce::juce_core)
    target_compile_definitions(aurora_body PUBLIC JUCE_MODAL_LOOPS_PERMITTED=0)
endif()
add_library(aurora::body ALIAS aurora_body)
target_include_directories(aurora_body PUBLIC include)
target_compile_features(aurora_body PUBLIC cxx_std_20)
aurora_set_warnings(aurora_body)
set_target_properties(aurora_body PROPERTIES FOLDER "core")
