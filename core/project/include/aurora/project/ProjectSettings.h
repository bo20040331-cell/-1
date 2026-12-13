// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <optional>
#include <string>

namespace aurora::project
{

struct TimeSignature
{
    int numerator = 4;
    int denominator = 4;

    friend bool operator== (const TimeSignature&, const TimeSignature&) = default;
};

/** A cycle range in quarter-note beats from the beginning of the project. */
struct LoopRange
{
    double startBeat = 0.0;
    double endBeat = 16.0;

    friend bool operator== (const LoopRange&, const LoopRange&) = default;
};

/** Project-wide settings stored in project.json. */
struct ProjectSettings
{
    std::string   name = "Untitled";
    double        tempoBpm = 120.0;
    TimeSignature timeSignature;
    int           sampleRate = 48000;
    std::optional<LoopRange> loopRange;
    bool loopEnabled = false;

    friend bool operator== (const ProjectSettings&, const ProjectSettings&) = default;
};

namespace limits
{
    inline constexpr double minTempoBpm = 20.0;
    inline constexpr double maxTempoBpm = 999.0;
    inline constexpr int    maxNumerator = 32;
    inline constexpr int    minSampleRate = 8000;
    inline constexpr int    maxSampleRate = 384000;
    inline constexpr std::size_t maxNameLength = 200;
}

core::Result validateName (const std::string&);
core::Result validateTempo (double bpm);
core::Result validateTimeSignature (TimeSignature);
core::Result validateLoopRange (LoopRange);
/** Uses a selected beat range when provided, otherwise bars 1 through 4. */
LoopRange defaultLoopRange (std::optional<LoopRange> selectedRange, double beatsPerBar);
core::Result validateSampleRate (int);
/** Checks every field; the first problem found is reported. */
core::Result validate (const ProjectSettings&);

/** "120", "128.5" — at most two decimals, no trailing zeros. */
std::string formatTempo (double bpm);
/** "4/4" */
std::string formatTimeSignature (TimeSignature);

} // namespace aurora::project
