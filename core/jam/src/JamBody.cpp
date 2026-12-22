// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/JamBody.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace aurora::jam
{

namespace
{
    constexpr double shortestPeriod = 0.32, longestPeriod = 1.03;   // 187 to 58 BPM
    constexpr double pi = 3.14159265358979323846;

    /** The simplest rock kit, made here so that no sample files are needed. */
    std::vector<float> makeSound (int which, double rate)
    {
        const double length = which == 0 ? 0.28 : which == 1 ? 0.22 : 0.09;
        std::vector<float> out (static_cast<std::size_t> (length * rate));
        std::uint32_t seed = 12345;
        double phase = 0.0, last = 0.0, lastDifference = 0.0, loudest = 1.0e-9;

        for (std::size_t i = 0; i < out.size(); ++i)
        {
            const double t = static_cast<double> (i) / rate;
            seed = seed * 1664525u + 1013904223u;
            const double noise = static_cast<double> (seed) / 2147483648.0 - 1.0;
            const double difference = noise - last;
            double v = 0.0;

            if (which == 0)
            {
                phase += 2.0 * pi * (55.0 + 95.0 * std::exp (-t / 0.03)) / rate;
                v = std::sin (phase) * std::exp (-t / 0.09);
            }
            else if (which == 1)
                v = 0.6 * difference * std::exp (-t / 0.055) + 0.5 * std::sin (2.0 * pi * 190.0 * t) * std::exp (-t / 0.04);
            else
                v = (difference - lastDifference) * std::exp (-t / 0.022);

            last = noise;
            lastDifference = difference;
            const double fadeOut = std::min (1.0, (length - t) / 0.01);
            out[i] = static_cast<float> (v * std::max (0.0, fadeOut));
            loudest = std::max (loudest, std::abs (static_cast<double> (out[i])));
        }

        for (auto& v : out)
            v = static_cast<float> (v / loudest);
        return out;
    }

    bool isUsable (const Beat& b) noexcept
    {
        return std::isfinite (b.time) && std::isfinite (b.period)
            && b.time >= 0.0 && b.period >= shortestPeriod && b.period <= longestPeriod;
    }
}

JamBody::JamBody (std::unique_ptr<BeatSource> source, Settings settings)
    : sampleRate (settings.sampleRate),
      brain (std::move (source)),
      guitar (std::size_t { 1 } << 20),   // 10.9 s at 96 kHz
      answers (256),
      taps (16),
      latency (settings.latencySeconds)
{
    for (int i = 0; i < numSounds; ++i)
        sounds[static_cast<std::size_t> (i)] = makeSound (i, sampleRate);

    if (settings.ownThread)
        worker = std::thread ([this]
        {
            while (! stopping)
                if (! serveBrainOnce())
                    std::this_thread::sleep_for (std::chrono::milliseconds (2));
        });
}

JamBody::~JamBody()
{
    stopping = true;
    if (worker.joinable())
        worker.join();
}

//==============================================================================
bool JamBody::serveBrainOnce()
{
    std::array<float, 512> block {};

    double time = 0.0;
    while (taps.pop (&time, 1) == 1)
        brain->tap (time);

    const auto count = guitar.pop (block.data(), block.size());
    if (count == 0)
        return false;

    for (const auto& beat : brain->process (block.data(), static_cast<int> (count)))
        answers.push (&beat, 1);
    shownTaps.store (brain->tapsHeard(), std::memory_order_relaxed);
    return true;
}

void JamBody::serveBrain()
{
    while (serveBrainOnce()) {}
}

void JamBody::tap() noexcept
{
    const double now = clock.load (std::memory_order_relaxed);
    taps.push (&now, 1);
}

JamBody::Status JamBody::getStatus() noexcept
{
    Status s;
    s.tapsHeard = shownTaps.load (std::memory_order_relaxed);
    s.bpm = shownBpm.load (std::memory_order_relaxed);
    s.beatsPlayed = played.load (std::memory_order_relaxed);
    s.beatsCountedAlone = alone.load (std::memory_order_relaxed);
    s.answersRejected = rejected.load (std::memory_order_relaxed);
    s.inputPeak = peak.exchange (0.0f, std::memory_order_relaxed);
    s.brainLost = lost.load (std::memory_order_relaxed);
    return s;
}

//==============================================================================
void JamBody::takeAnswer (const Beat& beat) noexcept
{
    const auto reject = [this] { rejected.fetch_add (1, std::memory_order_relaxed); };

    if (! isUsable (beat))
        return reject();

    if (! started)
    {
        const double now = static_cast<double> (samplesSeen) / sampleRate;
        if (beat.time > now + 4.0 * beat.period)
            return reject();   // nobody counts in that far ahead
        started = waitingForFirst = true;
        period = beat.period;
        queued[0] = beat.time;
        numQueued = 1;
        return;
    }

    if (numQueued == static_cast<int> (queued.size()))
        return reject();

    const double previous = numQueued > 0 ? queued[static_cast<std::size_t> (numQueued - 1)] : lastBeat;
    const double distance = beat.time - previous;
    const double difference = distance - period;

    if (distance < 0.5 * period)
        return reject();   // late or repeated: that beat has already been counted

    double accepted = beat.time;

    if (std::abs (difference) > 0.25 * period)
    {
        // The brain is somewhere else (it was away for a while). Join it at the
        // start of a bar, never in the middle of one.
        if ((beatInBar + numQueued) % 4 != 0)
            return reject();
        accepted = previous + 0.5 * period + std::fmod (distance - 0.5 * period, period);
        if (accepted - previous < 0.75 * period)
            accepted += period;   // rather a long beat than a stumble
    }
    else if (std::abs (difference) > 0.12 * period)
        accepted = previous + period + 0.5 * difference;   // move there in steps

    period = beat.period;
    queued[static_cast<std::size_t> (numQueued++)] = accepted;
}

void JamBody::trigger (Sound sound, float gain, std::int64_t offsetInBlock) noexcept
{
    auto* chosen = &voices[0];
    for (auto& v : voices)
    {
        if (v.sound < 0) { chosen = &v; break; }
        if (v.position > chosen->position) chosen = &v;   // all busy: take the oldest
    }
    *chosen = { sound, -offsetInBlock, gain };
}

void JamBody::renderVoices (float* const* outputs, int numOutputs, int numSamples) noexcept
{
    const float gain = drumGain.load (std::memory_order_relaxed);

    for (auto& v : voices)
    {
        if (v.sound < 0)
            continue;
        const auto& sound = sounds[static_cast<std::size_t> (v.sound)];
        const auto length = static_cast<std::int64_t> (sound.size());
        const auto first = std::max<std::int64_t> (0, -v.position);
        const auto end = std::min<std::int64_t> (numSamples, length - v.position);

        for (int channel = 0; channel < numOutputs; ++channel)
            if (auto* out = outputs[channel])
                for (auto i = first; i < end; ++i)
                    out[i] += sound[static_cast<std::size_t> (v.position + i)] * v.gain * gain;

        v.position += numSamples;
        if (v.position >= length)
            v.sound = -1;
    }
}

void JamBody::audioBlock (const float* input, float* const* outputs, int numOutputs, int numSamples) noexcept
{
    if (numSamples <= 0)
        return;

    // 1. Pass the guitar on. The brain's clock is the number of samples it got,
    //    so after a gap nothing more is sent and the body goes on alone.
    if (! dropping)
    {
        constexpr std::array<float, 64> silence {};
        bool ok = true;
        if (input != nullptr)
            ok = guitar.push (input, static_cast<std::size_t> (numSamples));
        else
            for (int done = 0; ok && done < numSamples; done += 64)
                ok = guitar.push (silence.data(), static_cast<std::size_t> (std::min (64, numSamples - done)));
        if (! ok)
        {
            dropping = true;
            lost.store (true, std::memory_order_relaxed);
        }
    }

    if (input != nullptr)
    {
        float loudest = peak.load (std::memory_order_relaxed);
        for (int i = 0; i < numSamples; ++i)
            loudest = std::max (loudest, std::abs (input[i]));
        peak.store (loudest, std::memory_order_relaxed);
    }

    // 2. New answers.
    Beat beat;
    while (answers.pop (&beat, 1) == 1)
        if (! dropping)
            takeAnswer (beat);

    // 3. Whatever is due in this block, moved forward by the sound card's delay.
    const double ahead = latency.load (std::memory_order_relaxed);
    const auto offsetOf = [&] (double time)
    {
        return static_cast<std::int64_t> (std::llround ((time - ahead) * sampleRate)) - samplesSeen;
    };

    while (started)
    {
        const bool answered = numQueued > 0;
        const double next = answered ? queued[0] : lastBeat + period;
        const auto beatOffset = offsetOf (next);

        if (nextHat >= 0.0 && nextHat < next)
        {
            const auto hatOffset = offsetOf (nextHat);
            if (hatOffset >= numSamples)
                break;
            trigger (hat, 0.2f, std::max<std::int64_t> (0, hatOffset));
            nextHat = -1.0;
            continue;
        }

        if (beatOffset >= numSamples)
            break;

        // Only the very first beat can already be over; it is counted but not played.
        if (beatOffset >= 0 || ! waitingForFirst)
        {
            const auto at = std::max<std::int64_t> (0, beatOffset);
            trigger (beatInBar % 2 == 0 ? kick : snare, beatInBar % 2 == 0 ? 0.9f : 0.65f, at);
            trigger (hat, 0.3f, at);
            played.fetch_add (1, std::memory_order_relaxed);
        }

        if (answered)
        {
            for (int i = 1; i < numQueued; ++i)
                queued[static_cast<std::size_t> (i - 1)] = queued[static_cast<std::size_t> (i)];
            --numQueued;
        }
        else
            alone.fetch_add (1, std::memory_order_relaxed);

        waitingForFirst = false;
        lastBeat = next;
        nextHat = next + 0.5 * period;
        beatInBar = (beatInBar + 1) % 4;
        shownBpm.store (60.0 / period, std::memory_order_relaxed);
    }

    renderVoices (outputs, numOutputs, numSamples);
    samplesSeen += numSamples;
    clock.store (static_cast<double> (samplesSeen) / sampleRate, std::memory_order_relaxed);
}

} // namespace aurora::jam
