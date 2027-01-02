// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/** Talking with Aurora: what is needed around the microphone and the loudspeaker.
    Plain C++, no audio device and no model, so that it can be tested with made-up
    sound. Nothing here writes sound to a file. */
namespace aurora::voice
{

/** Samples from one thread to one other, without a lock or memory allocation. */
class SampleRing
{
public:
    static constexpr std::size_t size = 1u << 18;   ///< over 5 s at 48 kHz

    /** Writer. Returns how many fitted; the rest is dropped by the caller. */
    std::size_t push (const float* samples, std::size_t count) noexcept;
    /** Reader. Returns how many there were. */
    std::size_t pop (float* out, std::size_t count) noexcept;
    /** Writer: the reader skips everything pushed so far. */
    void clear() noexcept                      { skipTo.store (written.load (std::memory_order_relaxed), std::memory_order_release); }
    /** Writer: how many are still to be read. */
    std::size_t waiting() const noexcept;

private:
    std::array<float, size> samples {};
    std::atomic<std::uint64_t> written { 0 }, read { 0 }, skipTo { 0 };
};

/** Cuts one sentence out of what the microphone hears: it starts with the first
    sound that stands out from the room and ends after a pause. */
class SentenceCutter
{
public:
    enum class Event { none, started, finished };

    static constexpr double pauseSeconds = 1.0, longestSeconds = 28.0;

    void start (double sampleRate);
    Event push (const float* samples, std::size_t count);
    /** Ends the sentence now (the user pressed); false when nothing was said. */
    bool finish();

    bool isSpeaking() const noexcept           { return speaking; }
    /** 0..1, for a level display. */
    float getLevel() const noexcept            { return level; }
    double getSecondsWaited() const noexcept   { return waited; }
    /** No sound at all so far, not even the room: a microphone that is off. */
    bool isDead() const noexcept               { return loudest < 0.00005f; }
    /** The sentence, with a little before it; then empty again. */
    std::vector<float> take();

private:
    Event frame();
    double rate = 48000.0, waited = 0.0;
    std::size_t frameSize = 960;
    std::vector<float> current, kept;
    float room = 0.01f, level = 0.0f, loudest = 0.0f;
    int loudFrames = 0, quietFrames = 0, frames = 0;
    bool speaking = false, done = false;
};

/** What a musician meant where the ear writes everyday words: "C七F七" is "C7F7", and "大家庭"
    as the whole sentence is "大家停". Everything else stays as it was heard. */
std::string asMusician (const std::string& heard);

/** Another sample rate, without the high tones folding back. Not for the audio thread. */
std::vector<float> resample (const std::vector<float>&, double from, double to);

/** 16-bit mono WAV in memory. */
std::string toWav (const std::vector<float>&, int sampleRate);
/** 16-bit PCM of any rate; several channels become one. */
core::Result fromWav (const std::string& bytes, std::vector<float>& samples, double& sampleRate);

} // namespace aurora::voice
