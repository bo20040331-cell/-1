// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

/** Symbolic music theory core: notes and clips counted in beats, beat and
    bar arithmetic, key-aware note spelling, scale degrees, key detection
    from notes, clip validation and a compact text form.

    Plain C++20, no JUCE, no Tracktion, no network, no model. Everything here
    runs offline and is deterministic. Not for the audio thread: functions
    may allocate (strings, vectors).

    Conventions: middle C = C4 = MIDI 60. Pitch classes are 0..11 with C = 0.
    Beats are quarter-note beats unless the time signature says otherwise.

    The ideas (beat-based clips, key-aware spelling, Krumhansl-Schmuckler key
    finding, clip validation) follow the "symbolic MIDI and theory" skill of
    Google Creative Lab's GemJam (Apache-2.0); this file is an independent
    C++ implementation, see docs/THEORY.md and docs/THIRD_PARTY_LICENSES.md. */

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aurora::theory
{

//==============================================================================
// Notes and clips

struct Note
{
    int    pitch         = 60;   ///< MIDI 0..127
    double startBeat     = 0.0;  ///< from the clip start, >= 0
    double durationBeats = 1.0;  ///< > 0
    int    velocity      = 100;  ///< 1..127
};

struct TimeSignature
{
    int numerator   = 4;  ///< beats per bar, 1..32
    int denominator = 4;  ///< 1, 2, 4, 8, 16 or 32
};

struct Clip
{
    double            bpm = 120.0;           ///< 20..999, like the body's tempo range
    TimeSignature     timeSignature;
    std::vector<Note> notes;
    double            lengthBeats = 0.0;     ///< 0 = as long as its notes
};

//==============================================================================
// Beats, bars and seconds

/** Length of one bar in quarter-note beats (6/8 -> 3.0, 3/4 -> 3.0). */
double beatsPerBar (const TimeSignature&) noexcept;

/** Quarter-note beats -> seconds at a tempo given in quarter notes per minute. */
double beatsToSeconds (double beats, double bpm) noexcept;
double secondsToBeats (double seconds, double bpm) noexcept;

struct BarPosition
{
    int    bar  = 1;    ///< 1-based
    double beat = 1.0;  ///< 1-based, in quarter-note beats inside the bar
};

BarPosition beatsToBarPosition (double beats, const TimeSignature&) noexcept;
double      barPositionToBeats (BarPosition, const TimeSignature&) noexcept;

/** Clip length: lengthBeats if set, else the end of its last note. */
double clipLengthBeats (const Clip&) noexcept;

//==============================================================================
// Keys

enum class Mode
{
    major,
    naturalMinor,
    harmonicMinor,        ///< raised 7th
    melodicMinor,         ///< ascending form: raised 6th and 7th
};

struct Key
{
    int  tonic = 0;           ///< pitch class 0..11
    Mode mode  = Mode::major;

    bool isMinor() const noexcept { return mode != Mode::major; }
    bool operator== (const Key&) const = default;
};

/** Sharps (> 0) or flats (< 0) in the key signature, -6..6.
    Pitch class 6 major is F# (+6); Eb minor (-6) is used over D# minor. */
int keySignatureFifths (Key) noexcept;

/** "Eb major", "F# major", "A minor" (the minor forms all read "minor"). */
std::string keyName (Key);

/** Spelling of a pitch class in a key, without octave: "Eb", "E#", "G#". */
std::string spellPitchClass (int pitchClass, Key);

/** Spelling with octave, C4 = MIDI 60: Eb major, 63 -> "Eb4"; F# major, 65 -> "E#4". */
std::string spellPitch (int midiPitch, Key);

/** Scale degree label relative to the key's own scale family: a major key
    counts against the major scale, every minor form against the natural
    minor scale. Chromatic notes get "#" or "b": A minor, G# -> "#7". */
std::string scaleDegree (int midiPitch, Key);

/** Degree label against the parallel major scale (jazz / lead-sheet habit):
    A minor, C -> "b3", G# -> "7". */
std::string degreeFromMajor (int midiPitch, Key);

//==============================================================================
// Key detection from notes

struct KeyEstimate
{
    Key    key;
    double score      = 0.0;  ///< higher is better; not a probability
    double confidence = 0.0;  ///< 0..1, margin over the runner-up in the other key
};

/** Krumhansl-Kessler profile correlation on a duration-weighted pitch-class
    histogram, plus two melodic cues for short phrases: a phrase usually
    starts and ends on the tonic, and few notes fall outside the scale
    (minor allows its raised 6th and 7th). Returns nullopt with no notes.
    Reports major or naturalMinor; use refineMinorForm to name the minor form. */
std::optional<KeyEstimate> detectKey (const std::vector<Note>&);

/** The same key scoring on a pitch-class weight profile (index 0 = C), for
    audio, where there are no notes, only how strongly each pitch class
    sounds. firstPc / lastPc: pitch classes of the first and last chord roots,
    or -1 when unknown. nullopt if all weights are 0. */
std::optional<KeyEstimate> detectKeyFromProfile (const std::array<double, 12>& weights,
                                                 int firstPc = -1, int lastPc = -1);

/** In a minor key: harmonicMinor if the raised 7th appears and the raised
    6th does not, melodicMinor if both appear, otherwise naturalMinor. */
Key refineMinorForm (Key, const std::vector<Note>&);

//==============================================================================
// Validation

struct ClipIssue
{
    std::string field;    ///< "bpm", "notes[2].pitch", ...
    std::string message;  ///< plain English, for logs and the agent
};

/** Every rule a clip breaks; empty means the clip is valid. */
std::vector<ClipIssue> validateClip (const Clip&);

struct ParsedClip
{
    std::optional<Clip>    clip;    ///< set only when there are no issues
    std::vector<ClipIssue> issues;
};

/** Reads a clip from JSON shaped like
    {"bpm":120,"timeSignature":[4,4],"lengthBeats":8,
     "notes":[{"pitch":60,"startBeat":0,"durationBeats":1,"velocity":100}]}
    timeSignature, lengthBeats and velocity are optional. Rejects what a
    typed Clip cannot even hold (pitch 60.5, a string tempo) as well as
    everything validateClip rejects. Never throws. */
ParsedClip parseClipJson (std::string_view json);

//==============================================================================
// Compact text form, for logs, prompts and tests

/** "bpm=120 ts=4/4 len=4 | 60@0+1v100 64@1+1v100". Round-trips through
    parseCompactClip. Numbers use the shortest form that reads back exactly. */
std::string toCompactString (const Clip&);

ParsedClip parseCompactClip (std::string_view text);

} // namespace aurora::theory
