// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/body/BodyLink.h"

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>

/** The public interface between a brain that hears the beat and the body that
    drums to it. It says where a beat is, how fast the music goes and how sure
    the brain is, and nothing about how the brain works. */
namespace aurora::body
{
/** Whether a beat's numbers can be believed at all. */
inline bool isUsable (const Beat& b) noexcept
{
    return std::isfinite (b.bpm) && b.bpm >= 40.0 && b.bpm <= 240.0
        && std::isfinite (b.confidence) && b.confidence >= 0.0f && b.confidence <= 1.0f
        && b.beatsPerBar >= 2 && b.beatsPerBar <= 12 && b.beatInBar >= 1 && b.beatInBar <= b.beatsPerBar;
}

/** Where the drummer gets its beats. next() is called on the audio thread: it
    must not wait, lock or allocate. */
class BeatSource
{
public:
    virtual ~BeatSource() = default;

    /** Takes the next beat that is known by now, in order. False when there is none. */
    virtual bool next (std::uint64_t now, Beat&) noexcept = 0;
};

/** Beats from a brain in another program. push() belongs to the connection thread. */
class RemoteBeatSource final : public BeatSource
{
public:
    static constexpr int maxBadInARow = 8;

    /** Drops beats with impossible numbers. */
    bool push (const Beat& b) noexcept
    {
        if (! isUsable (b))
        {
            badInARow.fetch_add (1, std::memory_order_relaxed);
            dropped.fetch_add (1, std::memory_order_relaxed);
            return false;
        }
        badInARow.store (0, std::memory_order_relaxed);
        return beats.push (b);
    }

    bool isBroken() const noexcept               { return badInARow.load (std::memory_order_relaxed) >= maxBadInARow; }
    void connectionChanged() noexcept            { badInARow.store (0, std::memory_order_relaxed); }
    std::uint64_t droppedCount() const noexcept  { return dropped.load (std::memory_order_relaxed) + beats.droppedCount(); }

    bool next (std::uint64_t, Beat& b) noexcept override { return beats.pop (b); }
    /** Audio thread. */
    void clear() noexcept { beats.clear(); }

private:
    SpscFifo<Beat, 64> beats;
    std::atomic<int> badInARow { 0 };
    std::atomic<std::uint64_t> dropped { 0 };
};

/** The built-in fake brain: a steady beat, for trying the body without a brain
    and for carrying on when the real one fails. Audio thread only. */
class FakeBeatSource final : public BeatSource
{
public:
    /** The first beat falls on this sample of the stream. */
    void start (double firstBeatSample, double beatsPerMinute, double sampleRate, int beatInBar = 1, int beatsPerBar = 4) noexcept
    {
        nextSample = firstBeatSample;
        bpm = beatsPerMinute;
        samplesPerBeat = sampleRate * 60.0 / beatsPerMinute;
        inBar = beatInBar;
        perBar = beatsPerBar;
    }

    bool next (std::uint64_t now, Beat& b) noexcept override
    {
        if (samplesPerBeat <= 0.0 || nextSample > static_cast<double> (now) + samplesPerBeat)
            return false;

        b = { ++sequence, static_cast<std::uint64_t> (std::llround (std::max (0.0, nextSample))), bpm, 1.0f,
              static_cast<std::uint8_t> (inBar), static_cast<std::uint8_t> (perBar) };
        nextSample += samplesPerBeat;
        inBar = inBar % perBar + 1;
        return true;
    }

private:
    double nextSample = 0.0, bpm = 120.0, samplesPerBeat = 0.0;
    int inBar = 1, perBar = 4;
    std::uint64_t sequence = 0;
};
} // namespace aurora::body
