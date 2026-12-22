// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/BeatSource.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

namespace aurora::jam
{

/** One writer thread, one reader thread, no locks, no allocation after construction.
    `capacity` must be a power of two. */
template <typename T>
class SpscQueue
{
public:
    explicit SpscQueue (std::size_t capacity) : items (capacity), mask (capacity - 1) {}

    /** All or nothing. */
    bool push (const T* source, std::size_t count) noexcept
    {
        const auto w = written.load (std::memory_order_relaxed);
        if (items.size() - (w - read.load (std::memory_order_acquire)) < count)
            return false;
        for (std::size_t i = 0; i < count; ++i)
            items[(w + i) & mask] = source[i];
        written.store (w + count, std::memory_order_release);
        return true;
    }

    std::size_t pop (T* destination, std::size_t maximum) noexcept
    {
        const auto r = read.load (std::memory_order_relaxed);
        const auto count = std::min (maximum, written.load (std::memory_order_acquire) - r);
        for (std::size_t i = 0; i < count; ++i)
            destination[i] = items[(r + i) & mask];
        read.store (r + count, std::memory_order_release);
        return count;
    }

private:
    std::vector<T> items;
    std::size_t mask;
    std::atomic<std::size_t> written { 0 }, read { 0 };
};

/** The body: passes the guitar to a brain and plays drums on the beats it decides.

    Audio thread: audioBlock() only. It never waits for the brain. When the
    brain is slow or silent it counts on at the last speed by itself.
    Worker thread (owned): runs the brain.
    Everything else: the thread that created it.

    Times are seconds of input since the first block (docs/JAM.md). */
class JamBody
{
public:
    struct Settings
    {
        double sampleRate = 48000.0;
        /** Input latency + output latency + the user's correction. */
        double latencySeconds = 0.0;
        /** Tests switch this off and call serveBrain() themselves. */
        bool ownThread = true;
    };

    struct Status
    {
        int tapsHeard = 0;
        double bpm = 0.0;          ///< 0 until the count-in is complete
        int beatsPlayed = 0;
        int beatsCountedAlone = 0; ///< beats without an answer from the brain
        int answersRejected = 0;   ///< late, repeated or impossible answers
        float inputPeak = 0.0f;    ///< since the last getStatus()
        bool brainLost = false;    ///< fell so far behind that sound had to be dropped
    };

    JamBody (std::unique_ptr<BeatSource>, Settings);
    ~JamBody();

    JamBody (const JamBody&) = delete;
    JamBody& operator= (const JamBody&) = delete;

    /** Real-time safe. Adds the drums to `outputs`; `input` may be null (silence). */
    void audioBlock (const float* input, float* const* outputs, int numOutputs, int numSamples) noexcept;

    /** Counts one beat by button instead of by guitar. */
    void tap() noexcept;
    void setLatency (double seconds) noexcept   { latency.store (seconds, std::memory_order_relaxed); }
    void setDrumGain (float gain) noexcept      { drumGain.store (gain, std::memory_order_relaxed); }
    Status getStatus() noexcept;

    /** Gives the brain all sound that is waiting. Only for tests without ownThread. */
    void serveBrain();

private:
    enum Sound { kick, snare, hat, numSounds };
    struct Voice { int sound = -1; std::int64_t position = 0; float gain = 0.0f; };

    bool serveBrainOnce();
    void takeAnswer (const Beat&) noexcept;
    void trigger (Sound, float gain, std::int64_t offsetInBlock) noexcept;
    void renderVoices (float* const* outputs, int numOutputs, int numSamples) noexcept;

    const double sampleRate;
    std::unique_ptr<BeatSource> brain;
    std::array<std::vector<float>, numSounds> sounds;

    SpscQueue<float> guitar;
    SpscQueue<Beat> answers;
    SpscQueue<double> taps;

    // Audio thread only.
    std::int64_t samplesSeen = 0;
    std::array<Voice, 16> voices;
    std::array<double, 4> queued {};   // decided beats that have not been played yet
    int numQueued = 0;
    double lastBeat = -1.0, period = 0.5, nextHat = -1.0;
    int beatInBar = 0;
    bool started = false, waitingForFirst = false, dropping = false;

    std::atomic<double> latency, clock { 0.0 }, shownBpm { 0.0 };
    std::atomic<float> drumGain { 0.8f }, peak { 0.0f };
    std::atomic<int> shownTaps { 0 }, played { 0 }, alone { 0 }, rejected { 0 };
    std::atomic<bool> lost { false }, stopping { false };
    std::thread worker;
};

} // namespace aurora::jam
