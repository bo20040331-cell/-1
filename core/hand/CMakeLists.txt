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

# Finding the hand in a picture. The ONNX Runtime is opened while running, so
# AURORA also starts without it. Windows; Linux only for the cloud tests.
if(AURORA_HAND_VISION)
    include(${PROJECT_SOURCE_DIR}/cmake/AuroraHandVision.cmake)
    set(AURORA_ORT_LIBRARY ${AURORA_ORT_LIBRARY} PARENT_SCOPE)
    set(AURORA_ORT_DIR ${onnxruntime_SOURCE_DIR} PARENT_SCOPE)
    set(AURORA_PALM_MODEL ${AURORA_PALM_MODEL} PARENT_SCOPE)
    set(AURORA_HANDPOSE_MODEL ${AURORA_HANDPOSE_MODEL} PARENT_SCOPE)

    add_library(aurora_hand_vision STATIC
        vision/include/aurora/hand/HandDetector.h
        vision/src/HandDetector.cpp)
    add_library(aurora::hand_vision ALIAS aurora_hand_vision)
    target_include_directories(aurora_hand_vision PUBLIC vision/include)
    target_include_directories(aurora_hand_vision SYSTEM PRIVATE ${onnxruntime_SOURCE_DIR}/include)
    target_link_libraries(aurora_hand_vision PUBLIC aurora::hand PRIVATE ${CMAKE_DL_LIBS})
    aurora_set_warnings(aurora_hand_vision)
    set_target_properties(aurora_hand_vision PROPERTIES FOLDER "core")
endif()
