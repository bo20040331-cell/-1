// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/Players.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aurora::jam
{
/** The sounds your hands can have. Each keeps to the two octaves that suit it. */
enum class VoiceKind : int { human, violin, bass };
inline constexpr int numVoiceKinds = 3;
int lowestNoteOf (VoiceKind) noexcept;
inline constexpr int voiceRange = 24;   ///< semitones

/** A filter that may be moved while it runs (state variable, trapezoidal). */
class MovingFilter
{
public:
    struct Out { float low, band; };
    void set (float hz, float q, float sampleRate) noexcept;
    Out next (float in) noexcept;
    void reset() noexcept { s1 = s2 = 0.0f; }
private:
    float g = 0.1f, k = 1.0f, a = 1.0f, s1 = 0.0f, s2 = 0.0f;
};

/** One hand's voice: it glides, trembles a little when held, and never clicks. */
class SingingVoice
{
public:
    void setKind (VoiceKind k) noexcept { wanted = k; }
    /** @param pitch MIDI, may lie between two notes; @param bright and loud 0..1, loud 0 is silence */
    void sing (float pitch, float bright, float loud) noexcept;
    void render (float* mono, std::size_t count, float sampleRate) noexcept;   ///< adds
    bool isSilent() const noexcept      { return level < 1.0e-4f && targetLoud <= 0.0f; }

private:
    VoiceKind kind = VoiceKind::human, wanted = VoiceKind::human;
    float pitch = 60.0f, targetPitch = 60.0f, bright = 0.5f, targetBright = 0.5f, level = 0.0f, targetLoud = 0.0f;
    float tremble = 0.0f, heldSeconds = 0.0f;
    std::array<float, 3> phases { 0.0f, 0.33f, 0.71f };
    std::array<MovingFilter, 4> filters;
};

/** Everything the players play: at most 40 notes at a time, worked out while they
    sound; the quietest makes way for a new one. */
class PlayerSounds
{
public:
    /** @param held how long it lasts is only known at release(); Sound::seconds is a guess, for its shape */
    void play (const Sound&, float sampleRate, bool held = false) noexcept;
    void release (int pitch) noexcept;  ///< ends the held notes of this pitch
    void render (float* mono, std::size_t count, float sampleRate) noexcept;   ///< adds
    void silence() noexcept;            ///< lets everything fade in a few milliseconds
    std::size_t countSounding() const noexcept;

private:
    struct Note
    {
        bool active = false, held = false;
        int pitch = 0;
        float shape = 0.0f;             ///< seconds: what its envelope is made for; `length` is when it ends
        Sound::Kind kind = Sound::Kind::kick;
        float hz = 0.0f, level = 0.0f, length = 0.0f, age = 0.0f, fade = 1.0f, fadeStep = 0.0f, lastNoise = 0.0f;
        std::array<float, 2> phases {};
        std::uint32_t noise = 1;
        MovingFilter filter;
    };
    float sample (Note&, float sampleRate) noexcept;
    std::array<Note, 40> notes {};
    std::uint32_t seed = 77;
};

/** A soft echo behind your voice. prepare() allocates; nothing else does.
    On a track it is the ordinary delay effect with the same values, so that it can be seen and taken off. */
class Echo
{
public:
    void prepare (double sampleRate);
    static constexpr float seconds = 0.31f, feedback = 0.34f, level = 0.24f;
    void render (const float* in, float* out, std::size_t count) noexcept;     ///< adds the echoes to out
private:
    std::vector<float> line;
    std::size_t position = 0, delay = 1;
};
} // namespace aurora::jam
