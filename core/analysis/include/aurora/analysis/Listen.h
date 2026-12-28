// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <atomic>
#include <cstdint>
#include <span>
#include <vector>

/** Hearing back what was just played: a memory of the last seconds of the
    output, and a description of a stretch of sound in numbers, for AIs that
    cannot hear. Plain C++. */
namespace aurora::analysis
{

struct StereoAudio
{
    double sampleRate = 0.0;          ///< 0: nothing yet
    std::vector<float> left, right;   ///< equally long
};

/** The last seconds that went to the speakers. One audio thread writes, one
    other thread reads; neither waits. Two seconds after the music ends it
    stops recording, so silence does not wipe out what was played. */
class OutputHistory
{
public:
    static constexpr std::size_t capacity = 1u << 21;   ///< about 43 s at 48 kHz

    OutputHistory();

    /** Before the audio starts (may not run at the same time as push). Another rate forgets the past. */
    void prepare (double sampleRate) noexcept;

    /** Audio thread: no lock, no memory. right may equal left (mono). */
    void push (const float* left, const float* right, std::size_t numSamples) noexcept;

    /** Any other thread: the last seconds, at most 30, shorter if there are not that many. */
    StereoAudio read (double seconds) const;

    void clear() noexcept;

private:
    std::vector<std::atomic<float>> left, right;
    std::atomic<std::uint64_t> written { 0 }, begin { 0 };
    std::atomic<double> rate { 0.0 };
    std::uint64_t quietSamples = 0;   // audio thread
};

struct SoundReport
{
    bool   silent = true;
    double seconds = 0.0;
    double loudnessDb = -120.0;       ///< RMS of both channels, dBFS
    double peakDb = -120.0;
    int    clippedSamples = 0;        ///< at or over full scale
    double lowShare = 0.0, midShare = 0.0, highShare = 0.0;   ///< of the energy: below 200 Hz, to 2.5 kHz, above; sum 1
    double balance = 0.0;             ///< -1 all left .. 1 all right
    std::vector<double> stepDb;       ///< loudness of every stepSeconds
    double stepSeconds = 0.5;
};

SoundReport describeSound (std::span<const float> left, std::span<const float> right, double sampleRate, double stepSeconds = 0.5);

} // namespace aurora::analysis
