// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/core/BuildInfo.h"

#include "aurora/core/BuildInfoGenerated.h"

namespace aurora::core
{

std::string Version::toString() const
{
    return std::to_string (major) + "." + std::to_string (minor) + "." + std::to_string (patch);
}

const BuildInfo& getBuildInfo() noexcept
{
    static const BuildInfo info {
        "AURORA",
        Version { AURORA_GEN_VERSION_MAJOR, AURORA_GEN_VERSION_MINOR, AURORA_GEN_VERSION_PATCH },
        AURORA_GEN_JUCE_VERSION,
        AURORA_GEN_TRACKTION_VERSION
    };
    return info;
}

std::string makeWindowTitle (const BuildInfo& info)
{
    return std::string (info.productName) + " " + info.version.toString();
}

std::string describeBuild (const BuildInfo& info)
{
    return makeWindowTitle (info)
         + " | JUCE " + std::string (info.juceVersion)
         + " | Tracktion Engine " + std::string (info.tracktionVersion);
}

} // namespace aurora::core
