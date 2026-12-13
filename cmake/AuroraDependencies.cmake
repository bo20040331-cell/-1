# Pinned third-party dependencies.
# Every entry here must also be listed in docs/THIRD_PARTY_LICENSES.md.
# Never track a moving branch: pin a tag or a full commit hash.

include(FetchContent)

# Tracktion Engine v3.2.0 (GPL-3.0-or-later).
set(AURORA_TRACKTION_TAG "v3.2.0")

# JUCE: the exact commit that Tracktion Engine v3.2.0 pins as its
# modules/juce submodule (JUCE 8.0.6 + fixes, 2025-02-03). Using the engine's
# own tested JUCE avoids API mismatches between the two. (AGPL-3.0)
set(AURORA_JUCE_COMMIT "19edd538429c93d277bf95b55aaa7e3eb545f951")
set(AURORA_JUCE_VERSION_LABEL "8.0.6 (commit 19edd53)")

# nlohmann/json v3.12.0 (MIT), used by core/project for project.json.
set(AURORA_JSON_TAG "v3.12.0")

# llama.cpp b13154 (MIT): runs the AI assistant's local language model (M6d).
# Commit 648018d44f316df00e5f3287ef29b25b9bd21491. Only the core library
# (llama + ggml, CPU backend) is built; no tools, server or network code.
set(AURORA_LLAMA_CPP_TAG "b13154")
option(AURORA_WITH_LOCAL_LLM "Build the AI assistant's local language model support (llama.cpp)" ON)

# Catch2 v3.16.1 (BSL-1.0), tests only.
set(AURORA_CATCH2_TAG "v3.16.1")

FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        ${AURORA_JSON_TAG}
    GIT_SHALLOW    ON
    GIT_PROGRESS   ON)
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install    OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(nlohmann_json)

if(AURORA_BUILD_APP)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        ${AURORA_JUCE_COMMIT}
        GIT_PROGRESS   ON)
    FetchContent_MakeAvailable(JUCE)

    # Tracktion's top-level CMakeLists also builds its examples and expects the
    # JUCE submodule, so only fetch the sources and add its modules directory.
    FetchContent_Declare(tracktion_engine
        GIT_REPOSITORY https://github.com/Tracktion/tracktion_engine.git
        GIT_TAG        ${AURORA_TRACKTION_TAG}
        GIT_SHALLOW    ON
        GIT_SUBMODULES ""
        GIT_PROGRESS   ON
        SOURCE_SUBDIR  do-not-add)  # nothing to add automatically
    FetchContent_MakeAvailable(tracktion_engine)
    add_subdirectory(${tracktion_engine_SOURCE_DIR}/modules
                     ${tracktion_engine_BINARY_DIR}/modules)
endif()

if(AURORA_BUILD_APP AND AURORA_WITH_LOCAL_LLM)
    set(LLAMA_BUILD_COMMON   OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_TOOLS    OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_SERVER   OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_APP      OFF CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_HTML     OFF CACHE BOOL "" FORCE)
    set(LLAMA_OPENSSL        OFF CACHE BOOL "" FORCE)
    set(GGML_NATIVE          OFF CACHE BOOL "" FORCE)   # portable binaries (CI builds them for other PCs)
    set(GGML_OPENMP          OFF CACHE BOOL "" FORCE)   # ggml's own thread pool on every platform
    set(GGML_BACKEND_DL      OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS    OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(llama_cpp
        GIT_REPOSITORY https://github.com/ggml-org/llama.cpp.git
        GIT_TAG        ${AURORA_LLAMA_CPP_TAG}
        GIT_SHALLOW    ON
        GIT_PROGRESS   ON)
    # llama.cpp is written for C++17. Under C++20 its u8"" literals become char8_t,
    # and MSVC (whose __cplusplus stays 199711 without /Zc:__cplusplus) misses
    # llama.cpp's own C++20 workaround, so build it as C++17 like upstream does.
    set(AURORA_SAVED_CXX_STANDARD ${CMAKE_CXX_STANDARD})
    set(CMAKE_CXX_STANDARD 17)
    FetchContent_MakeAvailable(llama_cpp)
    set(CMAKE_CXX_STANDARD ${AURORA_SAVED_CXX_STANDARD})
endif()

if(AURORA_BUILD_TESTS)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG        ${AURORA_CATCH2_TAG}
        GIT_SHALLOW    ON
        GIT_PROGRESS   ON)
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
endif()
