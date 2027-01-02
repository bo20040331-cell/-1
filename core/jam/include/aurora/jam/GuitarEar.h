// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/Harmony.h"

#include <array>
#include <cstddef>
#include <optional>

namespace aurora::jam
{
/** Hears which single note a guitar plays, E2..E6, from its sound.

    Made for one string at a time: a strummed chord is mostly left out rather
    than guessed. A note begins with a pick or by changing into another one, and
    ends when it has faded to a fifth, or after a while even if it still rings:
    whoever lets his last note ring has finished his phrase.

    Audio thread. No allocation, no locks. About 45 ms behind the string. */
class GuitarEar
{
public:
    struct Heard
    {
        int note = -1;                  ///< MIDI, or -1: nothing that could be told
        float loudness = 0.0f;          ///< 0..1, against the loudest of late: the input's gain does not matter
        bool picked = false;            ///< begins here, even if it is the same note again
    };

    void prepare (double sampleRate) noexcept;
    void reset() noexcept;

    /** What the speakers play meanwhile, as many samples as go into process(): if a
        microphone picks that up, it is not you. */
    void hearOwn (const float* mono, std::size_t count) noexcept;

    /** Calls `tell (Heard, seconds)` about every 8 ms while a note sounds;
        seconds count from the first sample given here. */
    template <typename Tell>
    void process (const float* mono, std::size_t count, Tell&& tell) noexcept
    {
        process (mono, count, tell, [] (double) noexcept {});
    }

    /** Calls `struck (seconds)` too: when a string was struck, also a chord that is not told.
        Known a little later, so the seconds may be before the first sample given here. */
    template <typename Tell, typename Struck>
    void process (const float* mono, std::size_t count, Tell&& tell, Struck&& struck) noexcept
    {
        for (std::size_t i = 0; i < count; ++i)
            if (take (mono[i]))
            {
                const auto h = look();
                const auto now = (double) i / rate;
                if (strokeHops > 0)
                    struck (now - (double) ((float) ((std::size_t) strokeHops * hop) / slowRate) - 0.008);
                if (h.note >= 0)
                    tell (h, now);
            }
    }

    float getLevel() const noexcept                     { return levels[0]; }   ///< RMS
    bool isLoud() const noexcept;       ///< something is played, also a chord that is not told

    static constexpr int lowest = 40, highest = 88;
    static constexpr double longestNote = 1.2;          ///< seconds; what rings on is not playing

private:
    static constexpr std::size_t window = 512, longestLag = 224, hop = 128, size = window + longestLag;

    struct Filter
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        float next (float x) noexcept
        {
            const auto y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    bool take (float) noexcept;         ///< @return true: time to look
    Heard look() noexcept;
    struct Pitch { float midi = 0.0f, clarity = 0.0f; };
    Pitch findPitch() noexcept;
    bool isOwn() const noexcept;

    double rate = 48000.0;
    float slowRate = 16000.0f;
    int every = 3, skipped = 0;
    std::array<Filter, 3> filters;
    std::array<Filter, 2> crispFilters;
    float crispSum = 0.0f;              ///< how much there is above the strings' own notes: a pick
    std::array<float, size> ring {}, line {};
    std::size_t at = 0, sinceLook = 0;

    std::array<float, 6> crisps {}, levels {};     ///< of the last hops, newest first
    float loudest = 0.0f, peak = 0.0f;
    int note = -1, candidate = -1, agreed = 0, sincePick = 1000, age = 0;
    bool pickTold = true, own = false, strokeWaits = false;
    int sinceStroke = 1000;
    int strokeHops = 0;                 ///< just told: a stroke, this many hops ago

    static constexpr std::size_t ownSize = 4096;    ///< a quarter of a second: through the speakers, the air and two buffers
    std::array<Filter, 3> ownFilters;
    std::array<float, ownSize> ownRing {};
    std::size_t ownAt = 0;
    int ownSkipped = 0;
};

/** Which key the notes of late belong to. Audio thread; no allocation. */
class KeyEar
{
public:
    void reset() noexcept                               { *this = {}; }
    void hear (int note, bool begins, double seconds) noexcept;
    /** Nothing until enough has been played. Stays with a key until another one fits clearly better. */
    std::optional<Key> get() const noexcept             { return key; }

private:
    void think() noexcept;
    std::array<float, 12> lengths {};
    int notes = 0;
    std::optional<Key> key;
};
} // namespace aurora::jam
