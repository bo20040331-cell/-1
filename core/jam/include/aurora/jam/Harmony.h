// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>

namespace aurora::jam
{
/** A major or natural minor key. Notes are MIDI numbers. */
struct Key
{
    int tonic = 0;        ///< 0 = C ... 11 = B
    bool minor = false;

    bool operator== (const Key&) const = default;

    const std::array<int, 7>& scale() const noexcept;
    bool contains (int note) const noexcept;
    /** Steps of the scale, counted from the tonic near MIDI 0; and back. */
    int stepOf (int note) const noexcept;
    int noteAt (int step) const noexcept;
    /** The scale note nearest to a height that may lie between two notes. */
    int nearest (float height) const noexcept;
    /** The three notes of the chord on a degree 1..7, in a middle position. */
    std::array<int, 3> chord (int degree) const noexcept;
    /** A bass note for that chord, MIDI 31..43. */
    int root (int degree) const noexcept;
    /** The four chords that go round when nobody asks for others. */
    int loopDegree (int bar) const noexcept;
};
} // namespace aurora::jam
