// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <string>
#include <string_view>

namespace aurora::core
{

/** Semantic version of the AURORA application. */
struct Version
{
    int major = 0;
    int minor = 0;
    int patch = 0;

    [[nodiscard]] std::string toString() const;

    friend bool operator== (const Version&, const Version&) = default;
};

/** Facts about this build, fixed at configure time by CMake. */
struct BuildInfo
{
    std::string_view productName;   ///< "AURORA"
    Version          version;       ///< from project(VERSION ...) in CMakeLists.txt
    std::string_view juceVersion;   ///< pinned JUCE version label
    std::string_view tracktionVersion; ///< pinned Tracktion Engine tag
};

/** Returns the build info of the running binary. */
[[nodiscard]] const BuildInfo& getBuildInfo() noexcept;

/** Main window title, e.g. "AURORA 0.0.1". */
[[nodiscard]] std::string makeWindowTitle (const BuildInfo&);

/** One-line description for the status bar / bug reports,
    e.g. "AURORA 0.0.1 | JUCE 8.0.6 | Tracktion Engine v3.2.0". */
[[nodiscard]] std::string describeBuild (const BuildInfo&);

} // namespace aurora::core
