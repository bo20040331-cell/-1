// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

// Synthetic audio for the analysis tests. Deterministic (fixed-seed noise).

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace aurora::analysis::testsignals
{

/** Small deterministic noise source in [-1, 1]. */
class Noise
{
public:
    explicit Noise (std::uint32_t seed = 12345) : state (seed) {}

    float next() noexcept
    {
        state = state * 1664525u + 1013904223u;
        return static_cast<float> (static_cast<double> (state) / 2147483648.0 - 1.0);
    }

private:
    std::uint32_t state;
};

inline std::vector<float> silence (double seconds, double sampleRate)
{
    return std::vector<float> (static_cast<std::size_t> (seconds * sampleRate), 0.0f);
}

inline std::vector<float> whiteNoise (double seconds, double sampleRate, float level = 0.3f)
{
    Noise noise;
    std::vector<float> out (static_cast<std::size_t> (seconds * sampleRate));
    for (auto& s : out)
        s = level * noise.next();
    return out;
}

/** Adds a decaying burst at `startSample`: noise (hat/snare-like) or a
    pitch-dropping sine (kick-like). */
inline void addHit (std::vector<float>& out, double sampleRate, std::size_t startSample,
                    float level, double decaySeconds, bool kick, Noise& noise)
{
    const auto length = static_cast<std::size_t> (decaySeconds * 6.0 * sampleRate);
    double phase = 0.0;

    for (std::size_t i = 0; i < length && startSample + i < out.size(); ++i)
    {
        const double t = static_cast<double> (i) / sampleRate;
        const double env = std::exp (-t / decaySeconds);
        double v;

        if (kick)
        {
            const double hz = 50.0 + 100.0 * std::exp (-t / 0.03);
            phase += 2.0 * std::numbers::pi * hz / sampleRate;
            v = std::sin (phase);
        }
        else
        {
            v = noise.next();
        }

        out[startSample + i] += static_cast<float> (level * env * v);
    }
}

/** A click on every beat (accented downbeat every 4 beats). */
inline std::vector<float> clickTrack (double bpm, double seconds, double sampleRate)
{
    std::vector<float> out (static_cast<std::size_t> (seconds * sampleRate), 0.0f);
    Noise noise;
    const double beat = 60.0 / bpm;

    for (int b = 0; b * beat < seconds; ++b)
        addHit (out, sampleRate, static_cast<std::size_t> (b * beat * sampleRate),
                b % 4 == 0 ? 0.8f : 0.5f, 0.01, false, noise);

    return out;
}

/** A drum groove: kick on 1 and 3, snare on 2 and 4, hi-hat on every eighth,
    plus a sustained bass note so the signal is not only drums. */
inline std::vector<float> drumGroove (double bpm, double seconds, double sampleRate)
{
    std::vector<float> out (static_cast<std::size_t> (seconds * sampleRate), 0.0f);
    Noise noise (777);
    const double eighth = 30.0 / bpm;

    for (int e = 0; e * eighth < seconds; ++e)
    {
        const auto at = static_cast<std::size_t> (e * eighth * sampleRate);
        addHit (out, sampleRate, at, 0.15f, 0.015, false, noise);           // hat

        if (e % 4 == 0)
            addHit (out, sampleRate, at, 0.7f, 0.08, true, noise);          // kick on 1, 3
        else if (e % 4 == 2)
            addHit (out, sampleRate, at, 0.4f, 0.05, false, noise);         // snare on 2, 4
    }

    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] += 0.1f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 55.0 * static_cast<double> (i) / sampleRate));

    return out;
}

/** A note with a few harmonics (piano-ish timbre), added into `out`. */
inline void addNote (std::vector<float>& out, double sampleRate, double startSeconds,
                     double lengthSeconds, int midiNote, float level)
{
    const double hz = 440.0 * std::pow (2.0, (midiNote - 69) / 12.0);
    const auto start = static_cast<std::size_t> (startSeconds * sampleRate);
    const auto length = static_cast<std::size_t> (lengthSeconds * sampleRate);

    for (std::size_t i = 0; i < length && start + i < out.size(); ++i)
    {
        const double t = static_cast<double> (i) / sampleRate;
        const double env = std::min (1.0, t / 0.01) * std::exp (-t / 1.5);
        double v = 0.0;

        for (int h = 1; h <= 4; ++h)
            v += std::sin (2.0 * std::numbers::pi * hz * h * t) / (h * h);

        out[start + i] += static_cast<float> (level * env * v);
    }
}

/** I-IV-V-I (major) or i-iv-V-i with a harmonic-minor V (minor), one chord
    per second plus a bass root, repeated to fill `seconds`. tonic: 0 = C. */
inline std::vector<float> chordProgression (int tonic, bool minor, double seconds, double sampleRate)
{
    std::vector<float> out (static_cast<std::size_t> (seconds * sampleRate), 0.0f);
    const int root = 60 + tonic;
    const int third = minor ? 3 : 4;

    // Chords as semitone offsets from the tonic.
    const std::array<std::array<int, 3>, 4> chords {{
        { 0, third, 7 },                    // I / i
        { 5, 5 + (minor ? 3 : 4), 12 },     // IV / iv
        { 7, 11, 14 },                      // V (major in both modes)
        { 0, third, 7 },
    }};

    int index = 0;
    for (double t = 0.0; t < seconds; t += 1.0, ++index)
    {
        const auto& chord = chords[static_cast<std::size_t> (index % 4)];
        for (auto offset : chord)
            addNote (out, sampleRate, t, 1.0, root + offset, 0.15f);

        addNote (out, sampleRate, t, 1.0, root - 24 + chord[0], 0.2f);
    }

    return out;
}

} // namespace aurora::analysis::testsignals
