// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/body/Drummer.h"

#include <algorithm>
#include <cmath>

namespace aurora::body
{
namespace
{
    constexpr float minimumConfidence = 0.3f;
    constexpr double oldestSeconds = 2.0, furthestSeconds = 4.0;
    constexpr double maxNudge = 0.08;          ///< at most this much faster or slower while catching up
    constexpr double maxTempoStep = 0.10;      ///< at most this much tempo change per beat
    constexpr std::size_t chunkSize = 64;      ///< so that the device's buffer size makes no difference
    constexpr double twoPi = 6.283185307179586;

    int positiveModulo (std::int64_t a, int b) noexcept
    {
        const auto m = static_cast<int> (a % b);
        return m < 0 ? m + b : m;
    }
}

//==============================================================================
void BeatFollower::reset() noexcept { *this = {}; }

void BeatFollower::sourceChanged() noexcept { hasPrevious = false; }

void BeatFollower::deviceRestarted (std::uint64_t now) noexcept
{
    validFrom = now;
    hasPrevious = false;
    correction = 0.0;
}

int BeatFollower::beatInBar (std::int64_t beat) const noexcept { return positiveModulo (beat + barOffset, beatsPerBar); }

bool BeatFollower::follow (const Beat& b, std::uint64_t now, double rate, double latency) noexcept
{
    if (! isUsable (b) || b.confidence < minimumConfidence || b.inputSample < validFrom)
        return false;

    // How long ago the beat was heard; negative for a beat still to come.
    const auto age = b.inputSample <= now ? static_cast<double> (now - b.inputSample) : -static_cast<double> (b.inputSample - now);
    if (age > oldestSeconds * rate || age < -furthestSeconds * rate)
        return false;

    const auto beatsPerSample = b.bpm / (60.0 * rate);
    if (hasPrevious && (b.sequence <= previousSequence
                         || static_cast<double> (b.inputSample) < static_cast<double> (previousSample) + 0.25 / beatsPerSample))
        return false;   // the same beat again, or an earlier one

    const auto sinceBeat = (age + latency) * beatsPerSample;

    if (! started)
    {
        position = sinceBeat;
        bpm = targetBpm = b.bpm;
        beatsPerBar = b.beatsPerBar;
        barOffset = wantedBarOffset = b.beatInBar - 1;
        started = true;
    }
    else
    {
        // Join the nearest beat. Small differences are partly the brain's own
        // unsteadiness, so only a part of them is followed.
        auto error = sinceBeat - position;
        error -= std::round (error);
        const auto errorSeconds = std::abs (error) * 60.0 / b.bpm;
        correction = errorSeconds > 0.025 ? error : 0.35 * error;

        const auto tempoError = b.bpm - bpm;
        targetBpm = std::abs (tempoError) > 0.01 * bpm ? b.bpm : bpm + 0.25 * tempoError;

        // Which beat is "one" changes only when two beats in a row say so.
        const auto index = std::llround (position + error - sinceBeat);
        if (b.beatsPerBar != beatsPerBar)
        {
            beatsPerBar = b.beatsPerBar;
            barOffset = positiveModulo (b.beatInBar - 1 - index, beatsPerBar);
            wantedBarOffset = barOffset;
        }
        else
        {
            const auto offset = positiveModulo (b.beatInBar - 1 - index, beatsPerBar);
            if (offset == wantedBarOffset)
                barOffset = offset;
            wantedBarOffset = offset;
        }
    }

    hasPrevious = true;
    previousSequence = b.sequence;
    previousSample = b.inputSample;
    return true;
}

double BeatFollower::nudge (double step) const noexcept { return std::clamp (correction, -maxNudge * step, maxNudge * step); }

double BeatFollower::increment (std::size_t numSamples, double rate) const noexcept
{
    const auto step = static_cast<double> (numSamples) * bpm / (60.0 * rate);
    return (step + nudge (step)) / static_cast<double> (numSamples);
}

void BeatFollower::advance (std::size_t numSamples, double rate) noexcept
{
    const auto step = static_cast<double> (numSamples) * bpm / (60.0 * rate);
    const auto n = nudge (step);
    position += step + n;
    correction -= n;
    const auto limit = maxTempoStep * bpm * step;
    bpm += std::clamp (targetBpm - bpm, -limit, limit);
}

//==============================================================================
void Drummer::setStartBpm (double bpm) noexcept
{
    if (std::isfinite (bpm))
        startBpm.store (std::clamp (bpm, 40.0, 240.0), std::memory_order_relaxed);
}

void Drummer::failOver() noexcept
{
    auto expected = Source::externalBrain;
    if (source.compare_exchange_strong (expected, Source::fakeBrain, std::memory_order_acq_rel) && isEnabled())
        failovers.fetch_add (1, std::memory_order_relaxed);
}

void Drummer::beatReceived (const Beat& b) noexcept
{
    remote.push (b);
    if (remote.isBroken())
        failOver();
}

void Drummer::brainDisconnected() noexcept
{
    remote.connectionChanged();
    failOver();
}

void Drummer::startFakeBrain (std::uint64_t now, double rate) noexcept
{
    if (! follower.hasStarted())
    {
        fake.start (static_cast<double> (now) + 0.1 * rate, startBpm.load (std::memory_order_relaxed), rate);
        return;
    }

    // Carry on from where the drummer is, at the speed it has.
    const auto nextBeat = static_cast<std::int64_t> (std::floor (follower.getPosition())) + 1;
    const auto samples = (static_cast<double> (nextBeat) - follower.getPosition()) * 60.0 * rate / follower.getBpm();
    fake.start (static_cast<double> (now) + samples, std::clamp (follower.getBpm(), 40.0, 240.0), rate,
                follower.beatInBar (nextBeat) + 1, follower.getBeatsPerBar());
}

void Drummer::render (float* mono, std::size_t count, std::uint64_t now, double rate) noexcept
{
    if (mono == nullptr || count == 0 || ! std::isfinite (rate) || rate < 8000.0)
        return;

    const bool on = isEnabled();
    const bool deviceChanged = restarted.exchange (false, std::memory_order_acq_rel) || (lastRate > 0.0 && lastRate != rate);
    lastRate = rate;

    if (! on)
    {
        wasEnabled = false;
        shownBpm.store (0.0, std::memory_order_relaxed);
        if (std::none_of (voices.begin(), voices.end(), [] (const Voice& v) { return v.active; }))
            return;
    }
    else
    {
        const auto wanted = getSource();
        if (! wasEnabled)
        {
            follower.reset();
            stepsReady = false;
            remote.clear();
            playing = wanted;
            wasEnabled = true;
            if (playing == Source::fakeBrain)
                startFakeBrain (now, rate);
        }
        else if (wanted != playing)
        {
            playing = wanted;
            remote.clear();
            follower.sourceChanged();
            if (playing == Source::fakeBrain)
                startFakeBrain (now, rate);
        }
        if (deviceChanged)
        {
            remote.clear();
            follower.deviceRestarted (now);
            if (playing == Source::fakeBrain)
                startFakeBrain (now, rate);
        }

        // The fake brain's beats are where they should be rendered; a real one's are where they were heard.
        BeatSource& beats = playing == Source::fakeBrain ? static_cast<BeatSource&> (fake) : remote;
        const auto late = playing == Source::fakeBrain ? 0.0 : latency.load (std::memory_order_relaxed);
        Beat b;
        while (beats.next (now, b))
            if (! follower.follow (b, now, rate, late))
                refused.fetch_add (1, std::memory_order_relaxed);
        if (playing == Source::fakeBrain)
            remote.clear();
    }

    for (std::size_t done = 0; done < count;)
    {
        const auto n = std::min (chunkSize, count - done);
        renderChunk (mono + done, n, now + done, rate);
        done += n;
    }

    if (on)
        shownBpm.store (follower.hasStarted() ? follower.getBpm() : 0.0, std::memory_order_relaxed);
}

void Drummer::renderChunk (float* mono, std::size_t count, std::uint64_t, double rate) noexcept
{
    const bool drumming = wasEnabled && follower.hasStarted();
    const auto start = follower.getPosition();
    const auto increment = drumming ? follower.increment (count, rate) : 0.0;

    if (drumming && ! stepsReady)
    {
        nextStep = 2 * static_cast<std::int64_t> (std::ceil (start - 1.0e-9));   // come in on a beat
        stepsReady = true;
    }

    for (std::size_t i = 0; i < count; ++i)
    {
        if (drumming && start + static_cast<double> (i) * increment >= 0.5 * static_cast<double> (nextStep) - 1.0e-9)
        {
            hit (Sound::hat, rate);
            if (nextStep % 2 == 0)
            {
                const auto beat = follower.beatInBar (nextStep / 2);
                const bool kick = beat == 0 || (follower.getBeatsPerBar() % 2 == 0 && beat % 2 == 0);
                hit (kick ? Sound::kick : Sound::snare, rate);
            }
            ++nextStep;
        }

        for (const auto sound : { Sound::kick, Sound::snare, Sound::hat })
            if (voices[static_cast<std::size_t> (sound)].active)
                mono[i] += sample (sound, rate);
    }

    if (drumming)
        follower.advance (count, rate);
}

void Drummer::hit (Sound sound, double rate) noexcept
{
    const auto decay = [rate] (double seconds) { return std::exp (-1.0 / (seconds * rate)); };
    auto& v = voices[static_cast<std::size_t> (sound)];
    v = {};
    v.active = true;
    v.noise = 0x9e3779b9u;   // the same every time, so that a take can be repeated exactly
    v.body = v.sweep = v.tone = 1.0;

    switch (sound)
    {
        case Sound::kick:  v.length = static_cast<std::uint32_t> (0.45 * rate); v.bodyDecay = decay (0.08); v.sweepDecay = decay (0.025); break;
        case Sound::snare: v.length = static_cast<std::uint32_t> (0.35 * rate); v.bodyDecay = decay (0.055); v.toneDecay = decay (0.04); break;
        case Sound::hat:   v.length = static_cast<std::uint32_t> (0.12 * rate); v.bodyDecay = decay (0.018); break;
    }
}

float Drummer::sample (Sound sound, double rate) noexcept
{
    auto& v = voices[static_cast<std::size_t> (sound)];
    v.noise ^= v.noise << 13;
    v.noise ^= v.noise >> 17;
    v.noise ^= v.noise << 5;
    const auto noise = static_cast<float> (v.noise) / 2147483648.0f - 1.0f;

    double out = 0.0;
    switch (sound)
    {
        case Sound::kick:
            v.phase += twoPi * (48.0 + 120.0 * v.sweep) / rate;
            out = 0.5 * std::sin (v.phase) * v.body;
            v.sweep *= v.sweepDecay;
            break;
        case Sound::snare:
            v.phase += twoPi * 190.0 / rate;
            out = 0.2 * static_cast<double> (noise) * v.body + 0.16 * std::sin (v.phase) * v.tone;
            v.tone *= v.toneDecay;
            break;
        case Sound::hat:
            out = 0.05 * static_cast<double> (noise - v.lastNoise) * v.body;   // the difference keeps only the highs
            v.lastNoise = noise;
            break;
    }
    v.body *= v.bodyDecay;

    // The last few milliseconds fade, so the end cannot click.
    const auto left = v.length - v.age;
    out *= std::min (1.0, static_cast<double> (left) / (0.005 * rate));
    if (++v.age >= v.length)
        v.active = false;
    return static_cast<float> (out);
}
} // namespace aurora::body
