// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <atomic>
#include <cstddef>
#include <span>
#include <string>

/** Offline tempo (BPM) and key detection (M5, MVP "local AI analysis").

    Plain C++, no JUCE or Tracktion: the caller decodes the audio (e.g. a clip's
    source file, mixed to mono) and passes the samples here. Every function is
    a pure computation: it allocates and may take a few hundred milliseconds
    for a long song, so call it from a background thread, NEVER from the audio
    callback. Functions are thread-safe (no shared state). */
namespace aurora::analysis
{

/** Why an analysis has, or has no, answer. */
enum class AnalysisStatus
{
    ok,             ///< an estimate is available
    invalidInput,   ///< bad sample rate, or NaN / infinite samples
    tooShort,       ///< not enough audio to judge (see the minimum lengths below)
    silent,         ///< the audio is (near) silence
    noClearResult,  ///< analysed, but no tempo / key stands out (e.g. noise, speech)
    cancelled       ///< AnalysisOptions::cancel was set while running
};

/** Short English description of a status, for logs and tests (the UI translates). */
const char* describe (AnalysisStatus) noexcept;

struct AnalysisOptions
{
    /** Only the first maxSeconds of the audio are analysed (long files stay fast). */
    double maxSeconds = 600.0;

    /** Polled while running; when it becomes true the analysis returns
        AnalysisStatus::cancelled as soon as possible. May be null. */
    const std::atomic<bool>* cancel = nullptr;
};

//==============================================================================
/** Tempo: the steady beat rate of the audio. */
struct TempoEstimate
{
    AnalysisStatus status = AnalysisStatus::noClearResult;
    double bpm = 0.0;          ///< quarter-note beats per minute; 0 unless status == ok
    double confidence = 0.0;   ///< 0..1, how strongly that beat stands out
};

struct TempoOptions : AnalysisOptions
{
    /** The answer is always in [minBpm, maxBpm]. Like every beat tracker this
        one cannot always tell a tempo from its half or double (a 90 BPM groove
        and a 180 BPM one can be the same audio); the range decides which one is
        reported, and the UI lets the user halve or double the result.
        Requires 30 <= minBpm and maxBpm >= 1.9 * minBpm, maxBpm <= 400. */
    double minBpm = 70.0;
    double maxBpm = 180.0;
};

/** Minimum audio length for a tempo estimate. */
inline constexpr double minTempoSeconds = 5.0;

/** Estimates the tempo of mono audio. Works best on music with a steady beat
    (drums, rhythmic instruments); returns noClearResult when nothing repeats. */
TempoEstimate estimateTempo (std::span<const float> monoSamples,
                             double sampleRate,
                             const TempoOptions& options = {});

//==============================================================================
enum class KeyMode { major, minor };

/** Key: the tonic note and major / minor mode the music centres on. */
struct KeyEstimate
{
    AnalysisStatus status = AnalysisStatus::noClearResult;
    int tonic = 0;             ///< pitch class 0..11, 0 = C, 1 = C#/Db, ... 11 = B
    KeyMode mode = KeyMode::major;
    double confidence = 0.0;   ///< 0..1, how much the best key beats the runner-up

    /** e.g. "C major", "F# minor", "Eb major". Empty unless status == ok. */
    std::string name() const;
};

/** Minimum audio length for a key estimate. */
inline constexpr double minKeySeconds = 2.0;

/** Estimates the key of mono audio from its pitch content (chroma), compared
    with the Krumhansl-Kessler major / minor key profiles. Relative keys
    (C major / A minor) share all their notes, so confidence is lower when the
    music does not clearly lean on one tonic. */
KeyEstimate estimateKey (std::span<const float> monoSamples,
                         double sampleRate,
                         const AnalysisOptions& options = {});

/** Spelling used by KeyEstimate::name() for a tonic, e.g. (3, major) -> "Eb",
    (3, minor) -> "Eb", (6, major) -> "F#", (8, minor) -> "G#". */
std::string tonicName (int pitchClass, KeyMode mode);

} // namespace aurora::analysis
