// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/Synth.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace aurora::jam
{
namespace
{
    constexpr float twoPi = 2.0f * std::numbers::pi_v<float>;

    float hertz (float midi) noexcept { return 440.0f * std::exp2 ((midi - 69.0f) / 12.0f); }
    float mix (float a, float b, float t) noexcept { return a + (b - a) * t; }
    float approach (float seconds, float dt) noexcept { return 1.0f - std::exp (-dt / seconds); }

    /** A sawtooth without the hiss of its corners (PolyBLEP). Moves the phase on. */
    float saw (float& phase, float step) noexcept
    {
        phase += step;
        if (phase >= 1.0f)
            phase -= 1.0f;
        auto v = 2.0f * phase - 1.0f;
        if (phase < step)              { const auto t = phase / step;           v -= t + t - t * t - 1.0f; }
        else if (phase > 1.0f - step)  { const auto t = (phase - 1.0f) / step;  v -= t * t + t + t + 1.0f; }
        return v;
    }

    float sine (float& phase, float step) noexcept
    {
        phase += step;
        if (phase >= 1.0f)
            phase -= 1.0f;
        return std::sin (twoPi * phase);
    }

    float triangle (float phase) noexcept { return 4.0f * std::abs (phase - 0.5f) - 1.0f; }

    float whiteNoise (std::uint32_t& state) noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state >> 8) / 8388608.0f - 1.0f;
    }
}

int lowestNoteOf (VoiceKind k) noexcept
{
    switch (k)
    {
        case VoiceKind::violin: return 67;
        case VoiceKind::bass:   return 28;
        case VoiceKind::human:  break;
    }
    return 55;
}

//==============================================================================
void MovingFilter::set (float hz, float q, float sampleRate) noexcept
{
    g = std::tan (std::numbers::pi_v<float> * std::clamp (hz, 20.0f, sampleRate * 0.45f) / sampleRate);
    k = 1.0f / q;
    a = 1.0f / (1.0f + g * (g + k));
}

MovingFilter::Out MovingFilter::next (float in) noexcept
{
    const auto high = (in - s2 - (g + k) * s1) * a;
    const auto band = g * high + s1;
    s1 = g * high + band;
    const auto low = g * band + s2;
    s2 = g * band + low;
    return { low, band * k };   // the band's peak is 1 whatever q is
}

//==============================================================================
void SingingVoice::sing (float p, float b, float l) noexcept
{
    if (! std::isfinite (p) || ! std::isfinite (b) || ! std::isfinite (l))
        return;
    targetPitch = std::clamp (p, 12.0f, 108.0f);
    targetBright = std::clamp (b, 0.0f, 1.0f);
    targetLoud = std::clamp (l, 0.0f, 1.0f);
}

void SingingVoice::render (float* mono, std::size_t count, float rate) noexcept
{
    if (isSilent())
    {
        level = 0.0f;
        if (kind != wanted || heldSeconds > 0.0f)
            for (auto& f : filters)
                f.reset();
        kind = wanted;
        heldSeconds = 0.0f;
        return;
    }
    if (level < 1.0e-4f)
    {
        pitch = targetPitch;      // a note begins where it is meant, without a glide from the last one
        bright = targetBright;
    }

    const auto dt = 1.0f / rate;
    const auto glide = approach (0.035f, dt), colour = approach (0.05f, dt);
    const bool changing = kind != wanted;       // the old voice fades out before the new one comes
    const auto goal = changing ? 0.0f : targetLoud;
    const auto swell = approach (goal > 0.0f ? (kind == VoiceKind::bass ? 0.02f : 0.045f) : changing ? 0.02f : 0.07f, dt);
    constexpr std::array<float, 3> detune { 1.0f, 1.00289f, 0.99654f }, share { 0.5f, 0.25f, 0.25f };
    const auto depth = kind == VoiceKind::human ? 0.22f : kind == VoiceKind::violin ? 0.26f : 0.06f;

    auto hz = 0.0f;
    for (std::size_t i = 0; i < count; ++i)
    {
        pitch += (targetPitch - pitch) * glide;
        bright += (targetBright - bright) * colour;
        level += (goal - level) * swell;
        heldSeconds += dt;
        const auto wobble = depth * std::clamp ((heldSeconds - 0.25f) / 0.6f, 0.0f, 1.0f) * sine (tremble, 5.4f * dt);

        if (i % 16 == 0)   // the ear does not notice; the processor does
        {
            hz = hertz (pitch + wobble);
            switch (kind)
            {
                case VoiceKind::human:   // three resonances of a mouth, from "oo" to "ah"
                    filters[0].set (std::max (mix (330.0f, 820.0f, bright), hz * 1.02f), 7.0f, rate);
                    filters[1].set (mix (760.0f, 1200.0f, bright), 9.0f, rate);
                    filters[2].set (mix (2600.0f, 2900.0f, bright), 10.0f, rate);
                    filters[3].set (700.0f, 0.6f, rate);
                    break;
                case VoiceKind::violin:
                    filters[0].set (1500.0f + 5000.0f * bright, 0.7f, rate);
                    filters[1].set (480.0f, 2.0f, rate);
                    filters[2].set (1300.0f, 2.0f, rate);
                    filters[3].set (3000.0f, 1.5f, rate);
                    break;
                case VoiceKind::bass:
                    filters[0].set (hz * 3.0f + 200.0f + 1500.0f * bright, 1.6f, rate);
                    break;
            }
        }

        auto in = 0.0f;
        for (std::size_t o = 0; o < phases.size(); ++o)
            in += share[o] * saw (phases[o], hz * detune[o] * dt);

        auto out = 0.0f;
        switch (kind)
        {
            case VoiceKind::human:
                out = 1.35f * filters[0].next (in).band + 0.84f * filters[1].next (in).band
                    + 0.35f * filters[2].next (in).band + 0.20f * filters[3].next (in).low;
                break;
            case VoiceKind::violin:
            {
                const auto body = filters[0].next (in).low;
                out = 0.62f * (body + 0.78f * filters[1].next (body).band + 0.58f * filters[2].next (body).band + 1.0f * filters[3].next (body).band);
                break;
            }
            case VoiceKind::bass:
                out = 1.2f * filters[0].next (in).low;
                break;
        }
        mono[i] += 0.42f * level * out;
    }
}

//==============================================================================
void PlayerSounds::play (const Sound& s, float rate, bool held) noexcept
{
    if (! (s.level > 0.0f) || ! std::isfinite (s.level) || ! std::isfinite (s.seconds) || rate <= 0.0f)
        return;
    auto* place = &notes[0];
    auto best = 1.0e9f;
    for (auto& n : notes)
    {
        // A free place, else the note that has the least left to say.
        const auto worth = n.active ? 1.0f + n.level * std::max (0.05f, 1.0f - n.age / (n.length + 0.3f)) : 0.0f;
        if (worth < best)
        {
            best = worth;
            place = &n;
        }
    }
    *place = {};
    auto& n = *place;
    n.active = true;
    n.kind = s.kind;
    n.hz = hertz ((float) std::clamp (s.pitch, 0, 127));
    n.level = std::min (s.level, 1.0f);
    n.shape = std::clamp (s.seconds, 0.02f, 12.0f);
    n.length = held ? 600.0f : n.shape;
    n.held = held;
    n.pitch = s.pitch;
    seed = seed * 1664525u + 1013904223u;
    n.noise = seed | 1u;
    n.phases = { 0.0f, 0.37f };
    if (s.kind == Sound::Kind::pad)
        n.filter.set (1500.0f, 0.5f, rate);
    else if (s.kind == Sound::Kind::soloStrings)
        n.filter.set (std::min (6000.0f, n.hz * 5.0f), 0.7f, rate);
    else
        n.filter.set (std::min (3200.0f, n.hz * 7.0f), 0.7f, rate);
}

float PlayerSounds::sample (Note& n, float rate) noexcept
{
    const auto dt = 1.0f / rate, t = n.age;
    n.age += dt;
    const auto attack = [t] (float seconds) { return std::min (1.0f, t / seconds); };
    using K = Sound::Kind;
    switch (n.kind)
    {
        case K::kick:
        {
            const auto v = std::sin (twoPi * n.phases[0]);
            n.phases[0] += (48.0f + 115.0f * std::exp (-t * 38.0f)) * dt;
            n.phases[0] -= std::floor (n.phases[0]);
            n.active = t < 0.4f;
            return v * attack (0.002f) * std::exp (-t * 13.0f);
        }
        case K::snare:
        {
            const auto w = whiteNoise (n.noise);
            const auto crisp = 0.5f * (w - n.lastNoise);
            n.lastNoise = w;
            const auto body = sine (n.phases[0], 185.0f * dt);
            n.active = t < 0.3f;
            return (0.9f * crisp + 0.35f * body) * attack (0.001f) * std::exp (-t * (n.length > 0.12f ? 22.0f : 34.0f));
        }
        case K::hat:
        {
            const auto w = whiteNoise (n.noise);
            const auto crisp = 0.5f * (w - n.lastNoise);
            n.lastNoise = w;
            n.active = t < 0.12f;
            return crisp * std::exp (-t * 70.0f);
        }
        case K::bass:
        case K::soloBass:
        {
            const auto end = n.length + 0.1f;
            const auto in = saw (n.phases[0], n.hz * dt) + (n.kind == K::soloBass ? 0.4f * std::sin (twoPi * 2.0f * n.phases[0]) : 0.0f);
            n.active = t < end;
            return n.filter.next (in).low * attack (0.008f) * std::exp (-2.2f * t / n.shape) * std::min (1.0f, (end - t) / 0.05f);
        }
        case K::piano:
        case K::soloPiano:
        {
            const auto end = n.length + 0.4f;
            n.phases[0] += n.hz * dt;
            n.phases[0] -= std::floor (n.phases[0]);
            const auto in = triangle (n.phases[0]) + 0.25f * std::sin (2.0f * twoPi * n.phases[0]) * std::exp (-t * 6.0f);
            n.active = t < end;
            return n.filter.next (in).low * attack (0.005f) * std::exp (-3.0f * t / (n.shape + 0.4f)) * std::min (1.0f, (end - t) / 0.08f);
        }
        case K::pad:
        {
            const auto end = n.length * 1.12f;
            const auto in = 0.5f * (saw (n.phases[0], n.hz * 1.0046f * dt) + saw (n.phases[1], n.hz * 0.9954f * dt));
            n.active = t < end;
            return n.filter.next (in).low * std::min ({ 1.0f, t / (n.shape * 0.3f), (end - t) / (n.shape * 0.27f) });
        }
        case K::soloGuitar:
        {
            // A plucked string: its overtones one by one, the high ones gone first.
            constexpr std::array<float, 10> strength { 1.0f, 0.85f, 0.62f, 0.42f, 0.24f, 0.10f, 0.07f, 0.09f, 0.08f, 0.05f };
            const auto end = n.length + 0.12f, x = twoPi * n.phases[0];
            n.phases[0] += n.hz * dt;
            n.phases[0] -= std::floor (n.phases[0]);
            const auto turn = 2.0f * std::cos (x), dull = std::exp (-t * (0.9f + n.hz * 0.004f));
            auto now = std::sin (x), before = 0.0f, still = std::exp (-t * (0.5f + n.hz * 0.0015f)), out = 0.0f;
            for (std::size_t k = 0; k < strength.size() && n.hz * (float) (k + 1) < 0.45f * rate; ++k)
            {
                out += strength[k] * still * now;
                still *= dull;
                const auto next = turn * now - before;
                before = now;
                now = next;
            }
            if (t < 0.012f)
                out += 0.35f * whiteNoise (n.noise) * (1.0f - t / 0.012f);      // the pick
            n.active = t < end;
            return 0.55f * out * attack (0.0015f) * std::min (1.0f, (end - t) / 0.07f);
        }
        case K::soloStrings:
        {
            const auto end = n.length + 0.35f;
            const auto in = 0.55f * (saw (n.phases[0], n.hz * 1.0029f * dt) + saw (n.phases[1], n.hz * 0.9965f * dt));
            n.active = t < end;
            return n.filter.next (in).low * attack (0.05f) * (t < n.length * 0.9f ? 1.0f : std::exp (-(t - n.length * 0.9f) / 0.07f));
        }
    }
    return 0.0f;
}

void PlayerSounds::render (float* mono, std::size_t count, float rate) noexcept
{
    for (auto& n : notes)
        for (std::size_t i = 0; i < count && n.active; ++i)
        {
            mono[i] += n.level * n.fade * sample (n, rate);
            n.fade -= n.fadeStep;
            if (n.fade <= 0.0f)
                n.active = false;
        }
}

void PlayerSounds::release (int pitch) noexcept
{
    for (auto& n : notes)
        if (n.active && n.held && n.pitch == pitch)
        {
            n.held = false;
            // The same end as a note whose length was known, without a jump.
            n.length = n.kind == Sound::Kind::soloStrings ? n.age / 0.9f
                     : n.kind == Sound::Kind::pad         ? (n.age + 0.27f * n.shape) / 1.12f
                                                          : n.age;
        }
}

void PlayerSounds::silence() noexcept
{
    for (auto& n : notes)
        n.fadeStep = 1.0f / 1500.0f;
}

std::size_t PlayerSounds::countSounding() const noexcept
{
    return (std::size_t) std::count_if (notes.begin(), notes.end(), [] (const Note& n) { return n.active; });
}

//==============================================================================
void Echo::prepare (double rate)
{
    delay = (std::size_t) std::max (1.0, (double) seconds * rate);
    line.assign (delay, 0.0f);
    position = 0;
}

void Echo::render (const float* in, float* out, std::size_t count) noexcept
{
    if (line.empty())
        return;
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto old = line[position];
        auto next = in[i] + feedback * old;
        if (std::abs (next) < 1.0e-9f)
            next = 0.0f;
        line[position] = next;
        out[i] += level * old;
        position = position + 1 == delay ? 0 : position + 1;
    }
}
} // namespace aurora::jam
