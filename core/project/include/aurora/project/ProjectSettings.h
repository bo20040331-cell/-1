// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <optional>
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

/** A cycle range in quarter-note beats from the beginning of the project. */
struct LoopRange
{
    double startBeat = 0.0;
    double endBeat = 16.0;

    friend bool operator== (const LoopRange&, const LoopRange&) = default;
};

/** From `beat` on the tempo is `bpm`, until the next change: a step, not a
    ramp. Beats count from the project start in the unit of the time
    signature's denominator (quarter notes in 4/4, eighths in 6/8); the tempo
    itself is in quarter notes per minute. MIDI note positions use quarter-note
    beats and are converted at the engine boundary. */
struct TempoChange
{
    double beat = 0.0;
    double bpm = 120.0;

    friend bool operator== (const TempoChange&, const TempoChange&) = default;
};

/** Number of engine quarter-note beats in one time-signature denominator beat. */
constexpr double quarterNotesPerDenominatorBeat (int denominator) noexcept
{
    return 4.0 / static_cast<double> (denominator > 0 ? denominator : 4);
}

/** Project-wide settings stored in project.json. */
struct ProjectSettings
{
    std::string   name = "Untitled";
    double        tempoBpm = 120.0;              ///< the tempo at the start (beat 0)
    std::vector<TempoChange> tempoChanges;       ///< later changes, by increasing beat (format version 3)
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
    inline constexpr double maxPlayableTempoBpm = 300.0;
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

/** Project beats <-> seconds for a start tempo and step changes (beats as in
    TempoChange). Plain C++, so views and tests can use it without the engine;
    the engine's tempo sequence gives the same times, including its 300 BPM
    playback ceiling. Also converts quarter-note beat positions used by MIDI
    clips and Cycle into the project's denominator-note beat units. */
class TempoMap
{
public:
    TempoMap() : TempoMap (120.0, {}) {}
    explicit TempoMap (const ProjectSettings& s) : TempoMap (s.tempoBpm, s.tempoChanges, s.timeSignature.denominator) {}
    /** Expects valid values (validateTempo, validateTempoChanges, validateTimeSignature). */
    TempoMap (double startBpm, const std::vector<TempoChange>& changes, int denominator = 4);

    /** These two use denominator-note beats, like TempoChange::beat. */
    double beatsToSeconds (double beats) const;
    double secondsToBeats (double seconds) const;
    /** These two use quarter-note beats, like EditSession, MIDI clips and Cycle. */
    double quarterNotesToSeconds (double quarterNoteBeats) const;
    double secondsToQuarterNotes (double seconds) const;
    /** The tempo in effect at `beats`. */
    double bpmAtBeat (double beats) const;

    /** The changes, starting with {0, start tempo}. */
    struct Segment { double beat, bpm, seconds; };
    const std::vector<Segment>& getSegments() const noexcept   { return segments; }

private:
    double quarterNotesPerBeatUnit;   ///< one denominator-note beat in quarter notes (4 / denominator)
    double secondsPerBeat (double bpm) const;
    std::vector<Segment> segments;
};

} // namespace aurora::project
