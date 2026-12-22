# aurora_hand is plain C++: what a hand seen by the camera means. It tests fast.
add_library(aurora_hand STATIC
    include/aurora/hand/HandPose.h
    include/aurora/hand/HandGestures.h
    include/aurora/hand/SamplePoses.h
    src/HandGestures.cpp)
add_library(aurora::hand ALIAS aurora_hand)
target_include_directories(aurora_hand PUBLIC include)
target_compile_features(aurora_hand PUBLIC cxx_std_20)
aurora_set_warnings(aurora_hand)
set_target_properties(aurora_hand PROPERTIES FOLDER "core")
