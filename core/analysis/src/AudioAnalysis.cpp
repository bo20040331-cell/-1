// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/analysis/AudioAnalysis.h"

#include <array>

namespace aurora::analysis
{

const char* describe (AnalysisStatus status) noexcept
{
    switch (status)
    {
        case AnalysisStatus::ok:            return "ok";
        case AnalysisStatus::invalidInput:  return "invalid input";
        case AnalysisStatus::tooShort:      return "audio too short";
        case AnalysisStatus::silent:        return "audio is silent";
        case AnalysisStatus::noClearResult: return "no clear result";
        case AnalysisStatus::cancelled:     return "cancelled";
    }
    return "unknown";
}

std::string tonicName (int pitchClass, KeyMode mode)
{
    // Conventional key-signature spellings: flats for F, Bb, Eb, Ab, Db majors
    // and their relative minors; sharps otherwise.
    static constexpr std::array<const char*, 12> majorNames { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    static constexpr std::array<const char*, 12> minorNames { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "G#", "A", "Bb", "B" };

    const auto pc = static_cast<std::size_t> (((pitchClass % 12) + 12) % 12);
    return mode == KeyMode::major ? majorNames[pc] : minorNames[pc];
}

std::string KeyEstimate::name() const
{
    if (status != AnalysisStatus::ok)
        return {};

    return tonicName (tonic, mode) + (mode == KeyMode::major ? " major" : " minor");
}

} // namespace aurora::analysis
