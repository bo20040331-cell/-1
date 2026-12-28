// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

/** Where the chords change in a song, from its notes: for the chord row over
    the timeline and for AIs that play along. Plain C++20, deterministic. */

#include "aurora/theory/AudioHarmony.h"

#include <optional>
#include <string>
#include <vector>

namespace aurora::theory
{

struct SongChord
{
    double startBeat = 0.0;
    double endBeat   = 0.0;
    int    root      = 0;                          ///< pitch class 0..11
    ChordQuality quality = ChordQuality::major;
    std::string name;                              ///< spelled in the song's key: "Em7"
    std::string roman;                             ///< "i7"; empty without a key
};

struct SongChords
{
    std::optional<KeyEstimate> key;
    std::vector<SongChord> chords;                 ///< in time order; gaps where nothing says a chord
};

/** Notes of all pitched tracks together, in project beats (leave out drums).
    Looks at every half bar (whole bars when a bar has no even half); equal
    neighbours become one chord. A span with fewer than two different notes,
    or that fits no chord, gets none: a gap, not a guess. */
SongChords findSongChords (const std::vector<Note>&, double beatsPerBar);

} // namespace aurora::theory
