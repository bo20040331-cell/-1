// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/body/BeatSource.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace aurora::body
{
/** Turns the beats a brain reports into a steady clock for a drummer. Between
    reports, and when they stop, it carries on at the last speed. Its position
    only ever moves forward, so nothing is played twice. Audio thread only. */
class BeatFollower
{
public:
    void reset() noexcept;

    /** `now` is the stream position of the next sample to render. `latency` is the
        way in plus the way out, in samples: a beat heard at sample S has to be
        rendered that much earlier to be heard together with it. False, and
        nothing changes, when the beat is old, repeated or too unsure. */
    bool follow (const Beat&, std::uint64_t now, double sampleRate, double latency) noexcept;

    /** Another source numbers its beats from the start again. */
    void sourceChanged() noexcept;
    /** After the device restarted, positions from before it mean nothing. */
    void deviceRestarted (std::uint64_t now) noexcept;

    void advance (std::size_t numSamples, double sampleRate) noexcept;
    /** Beats per sample over the next samples of a chunk this long. */
    double increment (std::size_t numSamples, double sampleRate) const noexcept;

    bool hasStarted() const noexcept   { return started; }
    double getPosition() const noexcept { return position; }   ///< in beats
    double getBpm() const noexcept     { return bpm; }
    int getBeatsPerBar() const noexcept { return beatsPerBar; }
    /** 0 = the first beat of the bar. */
    int beatInBar (std::int64_t beat) const noexcept;

private:
    double nudge (double step) const noexcept;

    bool started = false, hasPrevious = false;
    double position = 0.0, bpm = 120.0, targetBpm = 120.0, correction = 0.0;
    int beatsPerBar = 4, barOffset = 0, wantedBarOffset = 0;
    std::uint64_t previousSequence = 0, previousSample = 0, validFrom = 0;
};

/** Plays a simple rock beat to a BeatSource. The sounds are worked out while
    they play: no samples, no allocation. */
class Drummer
{
public:
    enum class Source : int { fakeBrain, externalBrain };

    // Any thread.
    void setEnabled (bool shouldPlay) noexcept   { enabled.store (shouldPlay, std::memory_order_release); }
    bool isEnabled() const noexcept              { return enabled.load (std::memory_order_acquire); }
    /** Changes over without a gap: the new source is joined at the present speed and place. */
    void setSource (Source s) noexcept           { source.store (s, std::memory_order_release); }
    Source getSource() const noexcept            { return source.load (std::memory_order_acquire); }
    /** Where the fake brain starts when nothing is playing yet. */
    void setStartBpm (double) noexcept;
    void setLatency (double samples) noexcept    { latency.store (samples > 0.0 ? samples : 0.0, std::memory_order_relaxed); }
    /** 0 while waiting for the first beat, or switched off. */
    double getCurrentBpm() const noexcept        { return shownBpm.load (std::memory_order_relaxed); }
    std::uint64_t droppedBeatCount() const noexcept { return remote.droppedCount() + refused.load (std::memory_order_relaxed); }
    /** How often the external brain failed and the fake one took over. */
    std::uint32_t failoverCount() const noexcept { return failovers.load (std::memory_order_relaxed); }

    // The connection thread.
    void beatReceived (const Beat&) noexcept;
    void brainDisconnected() noexcept;

    /** Tells the next render() that the device was stopped and started. */
    void deviceRestarted() noexcept              { restarted.store (true, std::memory_order_release); }

    /** Audio thread: adds the drums to `mono`, whose first sample has this stream
        position. Leaves it untouched while switched off. */
    void render (float* mono, std::size_t count, std::uint64_t streamPosition, double sampleRate) noexcept;

private:
    enum class Sound { kick, snare, hat };
    struct Voice
    {
        bool active = false;
        std::uint32_t age = 0, length = 0, noise = 1;
        double phase = 0.0, body = 0.0, bodyDecay = 0.0, sweep = 0.0, sweepDecay = 0.0, tone = 0.0, toneDecay = 0.0;
        float lastNoise = 0.0f;
    };

    void failOver() noexcept;
    void startFakeBrain (std::uint64_t now, double sampleRate) noexcept;
    void renderChunk (float*, std::size_t, std::uint64_t now, double sampleRate) noexcept;
    void hit (Sound, double sampleRate) noexcept;
    float sample (Sound, double sampleRate) noexcept;

    std::atomic<bool> enabled { false }, restarted { false };
    std::atomic<Source> source { Source::fakeBrain };
    std::atomic<double> startBpm { 120.0 }, latency { 0.0 }, shownBpm { 0.0 };
    std::atomic<std::uint64_t> refused { 0 };
    std::atomic<std::uint32_t> failovers { 0 };

    RemoteBeatSource remote;
    FakeBeatSource fake;
    BeatFollower follower;
    std::array<Voice, 3> voices {};
    Source playing = Source::fakeBrain;
    bool wasEnabled = false;
    double lastRate = 0.0;
    std::int64_t nextStep = 0;   ///< the next eighth note
    bool stepsReady = false;
};
} // namespace aurora::body
