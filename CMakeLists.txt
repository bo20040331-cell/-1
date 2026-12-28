# AURORA AI DAW
# SPDX-License-Identifier: AGPL-3.0-only

cmake_minimum_required(VERSION 3.24)

# macOS: std::filesystem needs macOS 10.15+. Must be set before project().
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project(AuroraDAW
    VERSION 0.0.1
    DESCRIPTION "AURORA AI DAW"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(AURORA_BUILD_APP   "Build the desktop application (pulls JUCE + Tracktion Engine)" ON)
option(AURORA_BUILD_TESTS "Build the unit tests" ON)

if(MSVC)
    # Static runtime, matching Tracktion Engine's own examples.
    # Must be set before any dependency target is created.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

include(cmake/AuroraDependencies.cmake)
include(cmake/AuroraWarnings.cmake)

add_subdirectory(core/foundation)
add_subdirectory(core/commands)
add_subdirectory(core/project)
add_subdirectory(core/agent)
add_subdirectory(core/analysis)
add_subdirectory(core/body)

# Camera hand control: Windows, and Linux for the cloud tests (x64 only).
if((WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux") AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|x86_64)$")
    set(AURORA_HAND_VISION ON)
endif()
add_subdirectory(core/hand)
add_subdirectory(core/jam)
add_subdirectory(core/notebook)
add_subdirectory(core/voice)
add_subdirectory(core/theory)
add_subdirectory(apps/mcp-bridge)

if(AURORA_BUILD_APP)
    add_subdirectory(core/engine)
    add_subdirectory(core/agent/daw)
    if(AURORA_WITH_LOCAL_LLM)
        add_subdirectory(core/agent/llm)
    endif()
    add_subdirectory(apps/desktop)
endif()

if(AURORA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
