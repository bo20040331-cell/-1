// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/core/BuildInfo.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora::core;

TEST_CASE ("Version formats as major.minor.patch", "[core][build-info]")
{
    CHECK (Version { 0, 0, 1 }.toString() == "0.0.1");
    CHECK (Version { 12, 3, 45 }.toString() == "12.3.45");
}

TEST_CASE ("Build info matches the CMake project configuration", "[core][build-info]")
{
    const auto& info = getBuildInfo();

    CHECK (info.productName == "AURORA");
    CHECK (info.version.toString() == AURORA_TEST_EXPECTED_VERSION);
    CHECK (info.tracktionVersion == AURORA_TEST_EXPECTED_TRACKTION);
    CHECK_FALSE (info.juceVersion.empty());
}

TEST_CASE ("Window title and build description", "[core][build-info]")
{
    const BuildInfo info { "AURORA", { 1, 2, 3 }, "8.0.6", "v3.2.0" };

    CHECK (makeWindowTitle (info) == "AURORA 1.2.3");
    CHECK (describeBuild (info) == "AURORA 1.2.3 | JUCE 8.0.6 | Tracktion Engine v3.2.0");
}
