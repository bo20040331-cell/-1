add_library(aurora_body STATIC
    include/aurora/body/BodyLink.h
    include/aurora/body/LatencyMeasurement.h
    src/BodyLink.cpp)
add_library(aurora::body ALIAS aurora_body)
target_include_directories(aurora_body PUBLIC include)
target_compile_features(aurora_body PUBLIC cxx_std_20)
aurora_set_warnings(aurora_body)
set_target_properties(aurora_body PROPERTIES FOLDER "core")
