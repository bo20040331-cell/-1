// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/project/ProjectSettings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace aurora::project
{

using core::Result;

Result validateName (const std::string& name)
{
    if (name.find_first_not_of (" \t\r\n") == std::string::npos)
        return Result::fail ("Project name must not be empty");

    if (name.size() > limits::maxNameLength)
        return Result::fail ("Project name is longer than " + std::to_string (limits::maxNameLength) + " characters");

    for (unsigned char c : name)
        if (c < 0x20)
            return Result::fail ("Project name must not contain control characters");

    return Result::ok();
}

Result validateTempo (double bpm)
{
    if (! std::isfinite (bpm) || bpm < limits::minTempoBpm || bpm > limits::maxTempoBpm)
        return Result::fail ("Tempo must be between " + formatTempo (limits::minTempoBpm)
                             + " and " + formatTempo (limits::maxTempoBpm) + " BPM");
    return Result::ok();
}

Result validateTempoChanges (const std::vector<TempoChange>& changes)
{
    if (changes.size() > limits::maxTempoChanges)
        return Result::fail ("At most " + std::to_string (limits::maxTempoChanges) + " tempo changes");

    double previous = 0.0;
    for (const auto& c : changes)
    {
        if (! std::isfinite (c.beat) || c.beat <= previous || c.beat >= limits::maxTempoChangeBeat)
            return Result::fail ("Tempo changes must come after the start, in order, one per position");
        if (auto r = validateTempo (c.bpm); r.failed())
            return r;
        previous = c.beat;
    }
    return Result::ok();
}

Result validateTimeSignature (TimeSignature ts)
{
    if (ts.numerator < 1 || ts.numerator > limits::maxNumerator)
        return Result::fail ("Time signature numerator must be between 1 and " + std::to_string (limits::maxNumerator));

    switch (ts.denominator)
    {
        case 1: case 2: case 4: case 8: case 16: case 32:
            return Result::ok();
        default:
            return Result::fail ("Time signature denominator must be 1, 2, 4, 8, 16 or 32");
    }
}

Result validateLoopRange (LoopRange range)
{
    if (! std::isfinite (range.startBeat) || ! std::isfinite (range.endBeat)
        || range.startBeat < 0.0 || range.endBeat <= range.startBeat)
        return Result::fail ("Loop range must have a non-negative start and a later end");

    return Result::ok();
}

LoopRange defaultLoopRange (std::optional<LoopRange> selectedRange, double beatsPerBar)
{
    if (selectedRange && validateLoopRange (*selectedRange).wasOk())
        return *selectedRange;

    if (! std::isfinite (beatsPerBar) || beatsPerBar <= 0.0)
        beatsPerBar = 4.0;

    return { 0.0, 4.0 * beatsPerBar };
}

Result validateSampleRate (int rate)
{
    if (rate < limits::minSampleRate || rate > limits::maxSampleRate)
        return Result::fail ("Sample rate must be between " + std::to_string (limits::minSampleRate)
                             + " and " + std::to_string (limits::maxSampleRate) + " Hz");
    return Result::ok();
}

Result validate (const ProjectSettings& s)
{
    for (auto r : { validateName (s.name), validateTempo (s.tempoBpm), validateTempoChanges (s.tempoChanges),
                    validateTimeSignature (s.timeSignature), validateSampleRate (s.sampleRate) })
        if (r.failed())
            return r;

    if (s.loopRange)
        if (auto r = validateLoopRange (*s.loopRange); r.failed())
            return r;

    if (s.loopEnabled && ! s.loopRange)
        return Result::fail ("An enabled loop must have a loop range");

    return Result::ok();
}

std::string formatTempo (double bpm)
{
    char buffer[32];
    std::snprintf (buffer, sizeof (buffer), "%.2f", bpm);
    std::string text (buffer);

    if (const auto dot = text.find ('.'); dot != std::string::npos)
    {
        while (text.back() == '0')
            text.pop_back();
        if (text.back() == '.')
            text.pop_back();
    }
    return text;
}

std::string formatTimeSignature (TimeSignature ts)
{
    return std::to_string (ts.numerator) + "/" + std::to_string (ts.denominator);
}

//==============================================================================
TempoMap::TempoMap (double startBpm, const std::vector<TempoChange>& changes, int denominator)
    : quarterNotesPerBeatUnit (quarterNotesPerDenominatorBeat (denominator))
{
    segments.push_back ({ 0.0, startBpm, 0.0 });
    for (const auto& c : changes)
    {
        const auto& last = segments.back();
        segments.push_back ({ c.beat, c.bpm, last.seconds + (c.beat - last.beat) * secondsPerBeat (last.bpm) });
    }
}

double TempoMap::beatsToSeconds (double beats) const
{
    auto it = segments.begin();
    for (auto next = it + 1; next != segments.end() && next->beat <= beats; ++next)
        it = next;
    return it->seconds + (beats - it->beat) * secondsPerBeat (it->bpm);
}

double TempoMap::secondsToBeats (double seconds) const
{
    auto it = segments.begin();
    for (auto next = it + 1; next != segments.end() && next->seconds <= seconds; ++next)
        it = next;
    return it->beat + (seconds - it->seconds) / secondsPerBeat (it->bpm);
}

double TempoMap::quarterNotesToSeconds (double quarterNoteBeats) const
{
    return beatsToSeconds (quarterNoteBeats / quarterNotesPerBeatUnit);
}

double TempoMap::secondsToQuarterNotes (double seconds) const
{
    return secondsToBeats (seconds) * quarterNotesPerBeatUnit;
}

double TempoMap::secondsPerBeat (double bpm) const
{
    const auto playableBpm = std::clamp (bpm, limits::minTempoBpm, limits::maxPlayableTempoBpm);
    return 60.0 / playableBpm * quarterNotesPerBeatUnit;
}

double TempoMap::bpmAtBeat (double beats) const
{
    auto it = segments.begin();
    for (auto next = it + 1; next != segments.end() && next->beat <= beats; ++next)
        it = next;
    return it->bpm;
}

} // namespace aurora::project
