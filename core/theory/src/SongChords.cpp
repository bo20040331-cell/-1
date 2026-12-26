// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/theory/SongChords.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace aurora::theory
{

namespace
{
    struct Shape { ChordQuality quality; std::array<int, 4> steps; int size; };

    constexpr std::array<Shape, 5> shapes { {
        { ChordQuality::major,     { 0, 4, 7, 0 },  3 },
        { ChordQuality::minor,     { 0, 3, 7, 0 },  3 },
        { ChordQuality::dominant7, { 0, 4, 7, 10 }, 4 },
        { ChordQuality::major7,    { 0, 4, 7, 11 }, 4 },
        { ChordQuality::minor7,    { 0, 3, 7, 10 }, 4 } } };

    constexpr double maxBeats = 100000.0;   // a broken length must not make this run for ever

    /** The chord that explains the span best, or nothing. */
    std::optional<std::pair<int, ChordQuality>> nameSpan (const std::array<double, 12>& weights, int bass)
    {
        double total = 0.0;
        int different = 0;
        for (const auto w : weights)
        {
            total += w;
            different += w > 0.0 ? 1 : 0;
        }
        if (different < 2)
            return std::nullopt;

        double best = 0.0;
        std::optional<std::pair<int, ChordQuality>> answer;
        for (int root = 0; root < 12; ++root)
            for (const auto& shape : shapes)
            {
                const auto weight = [&] (int step) { return weights[static_cast<std::size_t> ((root + step) % 12)] / total; };
                double inside = 0.0;
                int missing = 0;
                for (int i = 0; i < shape.size; ++i)
                {
                    const auto w = weight (shape.steps[static_cast<std::size_t> (i)]);
                    inside += w;
                    missing += w < 0.02 ? 1 : 0;
                }
                const bool third = weight (shape.steps[1]) >= 0.02, rootThere = weight (0) >= 0.02;
                if (! third || ! rootThere || missing > 1 || (shape.size == 4 && weight (shape.steps[3]) < 0.08))
                    continue;   // without its third (or its seventh) it is not that chord

                const auto score = inside - 0.12 * missing + (bass == root ? 0.18 : 0.0) - (shape.size == 4 ? 0.04 : 0.0);
                if (inside >= 0.7 && score > best + 1.0e-9)
                {
                    best = score;
                    answer = { root, shape.quality };
                }
            }
        return answer;
    }
}

SongChords findSongChords (const std::vector<Note>& notes, double beatsPerBar)
{
    SongChords song;
    std::vector<Note> usable;
    double end = 0.0;
    for (const auto& n : notes)
        if (n.pitch >= 0 && n.pitch <= 127 && std::isfinite (n.startBeat) && std::isfinite (n.durationBeats)
            && n.durationBeats > 0.0 && n.startBeat >= 0.0 && n.startBeat + n.durationBeats <= maxBeats)
        {
            usable.push_back (n);
            end = std::max (end, n.startBeat + n.durationBeats);
        }
    if (usable.empty() || ! (beatsPerBar >= 0.5) || ! std::isfinite (beatsPerBar))
        return song;

    std::sort (usable.begin(), usable.end(), [] (const Note& a, const Note& b) { return a.startBeat < b.startBeat; });
    song.key = detectKey (usable);
    const auto key = song.key ? song.key->key : Key {};

    const auto span = std::abs (beatsPerBar / 2.0 - std::round (beatsPerBar / 2.0)) < 1.0e-9 ? beatsPerBar / 2.0 : beatsPerBar;
    std::size_t first = 0;
    double longest = 0.0;
    for (const auto& n : usable)
        longest = std::max (longest, n.durationBeats);

    for (double from = 0.0; from < end - 1.0e-6; from += span)
    {
        const auto to = from + span;
        while (first < usable.size() && usable[first].startBeat + longest <= from)
            ++first;

        std::array<double, 12> weights {};
        int bass = 128;
        for (auto i = first; i < usable.size() && usable[i].startBeat < to; ++i)
        {
            const auto& n = usable[i];
            const auto heard = std::min (to, n.startBeat + n.durationBeats) - std::max (from, n.startBeat);
            if (heard <= 1.0e-6)
                continue;
            weights[static_cast<std::size_t> (n.pitch % 12)] += heard;
            if (heard >= span * 0.1)
                bass = std::min (bass, n.pitch);
        }

        const auto chord = nameSpan (weights, bass < 128 ? bass % 12 : -1);
        if (! chord)
            continue;
        if (! song.chords.empty() && song.chords.back().root == chord->first && song.chords.back().quality == chord->second
            && std::abs (song.chords.back().endBeat - from) < 1.0e-6)
        {
            song.chords.back().endBeat = to;
            continue;
        }
        song.chords.push_back ({ from, to, chord->first, chord->second, chordName (chord->first, chord->second, key),
                                 song.key ? chordRoman (chord->first, chord->second, key) : std::string() });
    }
    return song;
}

} // namespace aurora::theory
