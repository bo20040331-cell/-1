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

if(AURORA_BUILD_TESTS)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG        ${AURORA_CATCH2_TAG}
        GIT_SHALLOW    ON
        GIT_PROGRESS   ON)
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
endif()
