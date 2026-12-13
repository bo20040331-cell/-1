// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <string>
#include <vector>

namespace aurora::project
{

struct TimeSignature
{
    int numerator = 4;
    int denominator = 4;

    friend bool operator== (const TimeSignature&, const TimeSignature&) = default;
};

/** From `beat` on the tempo is `bpm`, until the next change: a step, not a
    ramp. Beats count from the project start in the unit of the time
    signature's denominator (quarter notes in 4/4, eighths in 6/8), like MIDI
    note positions; the tempo itself is in quarter notes per minute. */
struct TempoChange
{
    double beat = 0.0;
    double bpm = 120.0;

    friend bool operator== (const TempoChange&, const TempoChange&) = default;
};

/** Project-wide settings stored in project.json. */
struct ProjectSettings
{
    std::string   name = "Untitled";
    double        tempoBpm = 120.0;              ///< the tempo at the start (beat 0)
    std::vector<TempoChange> tempoChanges;       ///< later changes, by increasing beat (format version 3)
    TimeSignature timeSignature;
    int           sampleRate = 48000;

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
    inline constexpr std::size_t maxTempoChanges = 1000;
    inline constexpr double maxTempoChangeBeat = 1.0e6;
}

core::Result validateName (const std::string&);
core::Result validateTempo (double bpm);
/** Each beat after 0 and below maxTempoChangeBeat, strictly increasing; each
    tempo valid; at most maxTempoChanges. */
core::Result validateTempoChanges (const std::vector<TempoChange>&);
core::Result validateTimeSignature (TimeSignature);
core::Result validateSampleRate (int);
/** Checks every field; the first problem found is reported. */
core::Result validate (const ProjectSettings&);

/** "120", "128.5" — at most two decimals, no trailing zeros. */
std::string formatTempo (double bpm);
/** "4/4" */
std::string formatTimeSignature (TimeSignature);

/** Beats <-> seconds for a start tempo and step changes (beats as in
    TempoChange). Plain C++, so views and tests can use it without the engine;
    the engine's tempo sequence gives the same times (for 20-300 BPM, the
    range the engine plays). */
class TempoMap
{
public:
    TempoMap() : TempoMap (120.0, {}) {}
    explicit TempoMap (const ProjectSettings& s) : TempoMap (s.tempoBpm, s.tempoChanges, s.timeSignature.denominator) {}
    /** Expects valid values (validateTempo, validateTempoChanges, validateTimeSignature). */
    TempoMap (double startBpm, const std::vector<TempoChange>& changes, int denominator = 4);

    double beatsToSeconds (double beats) const;
    double secondsToBeats (double seconds) const;
    /** The tempo in effect at `beats`. */
    double bpmAtBeat (double beats) const;

    /** The changes, starting with {0, start tempo}. */
    struct Segment { double beat, bpm, seconds; };
    const std::vector<Segment>& getSegments() const noexcept   { return segments; }

private:
    double beatUnit;   ///< one beat in quarter notes (4 / denominator)
    double secondsPerBeat (double bpm) const   { return 60.0 / bpm * beatUnit; }
    std::vector<Segment> segments;
};

} // namespace aurora::project
