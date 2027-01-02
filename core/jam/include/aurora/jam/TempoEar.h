// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <cstddef>
#include <optional>

namespace aurora::jam
{
/** Hears how fast somebody plays, and where his beats are, from when he strikes.

    It looks for the beat whose halves and quarters (or thirds, when it swings)
    meet the last strokes best. Twice or half as fast sounds the same to it: it
    takes what is nearer to the tempo that is asked for or already played.

    Audio thread. No allocation, no locks. */
class TempoEar
{
public:
    void reset() noexcept                               { *this = {}; }

    /** @param when seconds, rising: when the string was struck, not when that was noticed */
    void strike (double when) noexcept;

    std::size_t getCount() const noexcept               { return count; }
    double getFirst() const noexcept                    { return first; }       ///< of this stretch of playing
    double getLast() const noexcept                     { return count > 0 ? times[count - 1] : 0.0; }

    struct Beat { double bpm = 0.0, at = 0.0; };        ///< one of his beats is at this moment

    /** Nobody plays along yet. Nothing until his tempo can be told.
        @param near the tempo to take when two would fit
        @param anyway say the likeliest one, even if it may be wrong */
    std::optional<Beat> find (double near, bool swings, bool anyway = false) noexcept;

    /** Somebody already plays with him. @param now the tempo, and a beat, of those who play
        @return the tempo they should have, and the same beat moved to where he puts it */
    Beat lead (Beat now, bool swings) noexcept;

    static constexpr double pause = 2.0;                ///< seconds: then a new stretch of playing begins
    static constexpr double slowest = 50.0, fastest = 200.0;

private:
    struct Fit { double score = 0.0, beat = 0.0, half = 0.0, beatAt = 0.0, halfAt = 0.0; };
    Fit fit (double bpm, bool swings, double memory = 2.5) const noexcept;
    Beat best (double from, double to, double near, double width, bool swings) const noexcept;

    static constexpr std::size_t capacity = 10;
    std::array<double, capacity> times {};
    std::size_t count = 0;
    double first = 0.0, other = 0.0;                    ///< another tempo that has been heard once
    bool sure = true;                                   ///< the beat is the beat, not the half beat
    double onBeat = 0.0;                                ///< -1: lately everything falls between their beats, 1: on them
    int compared = 0;
};
} // namespace aurora::jam
