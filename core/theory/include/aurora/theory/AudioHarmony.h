// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

/** Hearing harmony in a recording: key, tempo, first beat and the chords over
    time, from mono audio samples. Lets Aurora answer theory questions about
    what was played (a guitar take, a bounce) instead of only about notes.

    Plain C++20, offline and deterministic, no model and no network. It
    allocates and does a lot of work: run it on a background thread, never on
    the audio thread.

    Method (independent implementation; scope follows the "audio harmonic
    analysis" skill of Google Creative Lab's GemJam, Apache-2.0, nothing
    copied): short-time spectrum -> 12-bin chroma -> chord template scores ->
    Viterbi smoothing; key from the whole-take chroma with the same
    Krumhansl-Kessler scoring as detectKey; tempo from spectral-flux
    autocorrelation. */

#include "aurora/theory/Theory.h"

#include <optional>
#include <string>
#include <vector>

namespace aurora::theory
{

enum class ChordQuality
{
    major,
    minor,
    dominant7,
    major7,
    minor7,
};

struct HeardChord
{
    double startSeconds = 0.0;
    double endSeconds   = 0.0;
    bool   noChord      = true;   ///< silence or no clear harmony ("N.C.")
    int    root         = 0;      ///< pitch class 0..11, when noChord is false
    ChordQuality quality = ChordQuality::major;
    std::string name;             ///< spelled in the heard key: "Am", "Bb", "G7", "N.C."
    std::string roman;            ///< relative to the heard key: "vi", "IV", "V7", "" for N.C.
};

struct HarmonyAnalysis
{
    std::optional<KeyEstimate> key;   ///< nullopt for silence
    double bpm = 0.0;                 ///< 0 when no steady pulse was found
    double firstBeatSeconds = 0.0;
    std::vector<HeardChord> chords;   ///< in time order, adjacent spans merged
    std::vector<double> chroma;       ///< whole-take pitch-class weights, 12 values, sum 1 (empty for silence)
};

struct HarmonyOptions
{
    bool   allowSevenths = true;   ///< else triads only
    double minChordSeconds = 0.4;  ///< shorter changes are smoothed away
    double silenceDb = -50.0;      ///< frames quieter than this are N.C.
};

/** Analyses mono samples in -1..1. Any sample rate from 8 kHz up. */
HarmonyAnalysis analyseHarmony (const float* samples, std::size_t numSamples, double sampleRate,
                                const HarmonyOptions& = {});

/** "Am", "Bb", "G7", "Fmaj7", "Dm7", spelled in the key. */
std::string chordName (int root, ChordQuality, Key);

/** Roman numeral in the key: upper case for major, lower for minor, with
    "7" / "maj7", and b/# for chromatic roots: "V7", "vi", "bVII", "ii7". */
std::string chordRoman (int root, ChordQuality, Key);

} // namespace aurora::theory
