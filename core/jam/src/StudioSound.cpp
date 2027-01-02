// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/StudioSound.h"

#include <algorithm>
#include <cmath>

namespace aurora::jam
{
int velocityOf (float level, bool solo) noexcept
{
    const auto v = std::isfinite (level) ? 127.0f * std::sqrt (std::clamp (level, 0.0f, 1.0f)) : 0.0f;
    // The nearest odd or even number.
    const auto odd = solo ? 1.0f : 0.0f;
    return std::clamp ((int) (2.0f * std::round ((v - odd) / 2.0f) + odd), solo ? 1 : 2, solo ? 127 : 126);
}

float levelOf (int velocity) noexcept
{
    const auto v = (float) std::clamp (velocity, 0, 127) / 127.0f;
    return v * v;
}

StudioEcho studioEcho() noexcept
{
    // In the studio the echo is mixed with the players, at 0.8 of the voice (LightInstrument::renderBlock).
    return { 1000.0f * Echo::seconds, 20.0f * std::log10 (Echo::feedback), std::atan (0.8f * Echo::level) * 2.0f / 3.14159265f };
}

void StudioSound::prepare (StudioPart p, double rate)
{
    part = p;
    sampleRate = std::isfinite (rate) && rate > 1000.0 ? rate : 48000.0;
    sounds = {};
    hands = {};
    for (auto& h : hands)
        h.voice.setKind (p == StudioPart::violin ? VoiceKind::violin : p == StudioPart::lowVoice ? VoiceKind::bass : VoiceKind::human);
}

void StudioSound::noteOn (int pitch, int velocity, double sixteenth, int step) noexcept
{
    const auto level = levelOf (velocity);
    if (isHand())
    {
        // A hand that moves on takes its voice along, so that it glides. Otherwise the one that rested longest.
        auto* best = &hands[0];
        for (auto& h : hands)
            if (h.pitch < 0 && (best->pitch >= 0 || h.freeFor == 0 || (best->freeFor != 0 && h.freeFor > best->freeFor)))
                best = &h;
        best->pitch = pitch;
        best->last = (float) pitch;
        best->voice.sing (best->last, 0.5f, level);
        return;
    }

    using K = Sound::Kind;
    const bool solo = velocity % 2 != 0;
    const auto six = (float) std::clamp (sixteenth, 0.01, 2.0);
    const auto play = [&] (K kind, float seconds, bool held) { sounds.play ({ kind, pitch, seconds, level }, (float) sampleRate, held); };
    switch (part)
    {
        case StudioPart::drums:
            if (pitch == 35 || pitch == 36)                        play (K::kick, 0.28f, false);
            else if (pitch >= 42 && pitch != 43 && pitch != 45 && pitch != 47 && pitch != 48 && pitch != 50) play (K::hat, 0.05f, false);
            else                                                   play (K::snare, solo ? 0.05f : 0.16f, false);
            break;
        case StudioPart::bass:      play (solo ? K::soloBass : K::bass, six * (solo ? 3.0f : step % 8 != 0 ? 2.0f : 5.0f), true); break;
        case StudioPart::piano:     play (solo ? K::soloPiano : K::piano, six * (solo ? 3.0f : step != 0 ? 4.0f : 8.0f), true); break;
        case StudioPart::strings:   play (solo ? K::soloStrings : K::pad, six * (solo ? 3.0f : 16.0f), true); break;
        case StudioPart::guitar:    play (K::soloGuitar, six * 8.0f, true); break;
        case StudioPart::human:
        case StudioPart::violin:
        case StudioPart::lowVoice:  break;
    }
}

void StudioSound::noteOff (int pitch) noexcept
{
    if (! isHand())
    {
        sounds.release (pitch);
        return;
    }
    for (auto& h : hands)
        if (h.pitch == pitch)
        {
            h.pitch = -1;
            h.freeFor = 0;
            h.voice.sing (h.last, 0.5f, 0.0f);
        }
}

void StudioSound::silence() noexcept
{
    sounds.silence();
    for (auto& h : hands)
    {
        h.pitch = -1;
        h.voice.sing (h.last, 0.5f, 0.0f);
    }
}

void StudioSound::render (float* mono, std::size_t count) noexcept
{
    // As loud as in the studio, where all of them share one mixture (LightInstrument::renderBlock).
    constexpr auto mine = 0.9f, theirs = 0.9f * 0.8f;
    while (count > 0)
    {
        const auto n = std::min (count, dry.size());
        std::fill_n (dry.begin(), n, 0.0f);
        std::fill_n (wet.begin(), n, 0.0f);
        if (isHand())
        {
            for (auto& h : hands)
            {
                h.voice.render (dry.data(), n, (float) sampleRate);
                if (h.pitch < 0)
                    h.freeFor += n;
            }
        }
        else
            sounds.render (wet.data(), n, (float) sampleRate);
        for (std::size_t i = 0; i < n; ++i)
            mono[i] += mine * dry[i] + theirs * wet[i];
        mono += n;
        count -= n;
    }
}
} // namespace aurora::jam
