# Hand tracking (docs/HAND_CONTROL.md): the ONNX Runtime library and the two
# models. Pinned by version or commit, and by hash; no hash match, no build.
set(AURORA_ORT_VERSION 1.20.1)
if(WIN32)
    set(_ort_name onnxruntime-win-x64-${AURORA_ORT_VERSION})
    set(_ort_file ${_ort_name}.zip)
    set(_ort_hash 78d447051e48bd2e1e778bba378bec4ece11191c9e538cf7b2c4a4565e8f5581)
    set(_ort_library lib/onnxruntime.dll)
else()
    set(_ort_name onnxruntime-linux-x64-${AURORA_ORT_VERSION})
    set(_ort_file ${_ort_name}.tgz)
    set(_ort_hash 67db4dc1561f1e3fd42e619575c82c601ef89849afc7ea85a003abbac1a1a105)
    set(_ort_library lib/libonnxruntime.so.${AURORA_ORT_VERSION})
endif()

include(FetchContent)
FetchContent_Declare(onnxruntime
    URL https://github.com/microsoft/onnxruntime/releases/download/v${AURORA_ORT_VERSION}/${_ort_file}
    URL_HASH SHA256=${_ort_hash}
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(onnxruntime)   # prebuilt: nothing to build
set(AURORA_ORT_LIBRARY ${onnxruntime_SOURCE_DIR}/${_ort_library})

set(_zoo https://media.githubusercontent.com/media/opencv/opencv_zoo/48b10fa505aeb51fbd127fc60a5c660040e823b7/models)
set(AURORA_HAND_MODEL_DIR ${CMAKE_BINARY_DIR}/_deps/hand-models)
set(AURORA_PALM_MODEL ${AURORA_HAND_MODEL_DIR}/palm_detection.onnx)
set(AURORA_HANDPOSE_MODEL ${AURORA_HAND_MODEL_DIR}/hand_pose.onnx)

function(aurora_fetch_model url file hash)
    if(EXISTS ${file})
        file(SHA256 ${file} _have)
        if(_have STREQUAL hash)
            return()
        endif()
    endif()
    file(DOWNLOAD ${url} ${file} EXPECTED_HASH SHA256=${hash} TLS_VERIFY ON STATUS _status)
    list(GET _status 0 _code)
    if(NOT _code EQUAL 0)
        message(FATAL_ERROR "Could not download ${url}: ${_status}")
    endif()
endfunction()

aurora_fetch_model(${_zoo}/palm_detection_mediapipe/palm_detection_mediapipe_2023feb.onnx ${AURORA_PALM_MODEL}
                   78ff51c38496b7fc8b8ebdb6cc8c1abb02fa6c38427c6848254cdaba57fcce7c)
aurora_fetch_model(${_zoo}/handpose_estimation_mediapipe/handpose_estimation_mediapipe_2023feb.onnx ${AURORA_HANDPOSE_MODEL}
                   db0898ae717b76b075d9bf563af315b29562e11f8df5027a1ef07b02bef6d81c)
